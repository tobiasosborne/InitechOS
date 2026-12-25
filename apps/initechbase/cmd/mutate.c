/*
 * os/ibase/cmd/mutate.c -- IBASE (InitechBase) record-mutation command module.
 *                           Step S5.5 (Phase 5 interpreter).
 *
 * THE ARTIFACT (CLAUDE.md CLAUDE.md, The constitution): freestanding (-ffreestanding -nostdlib). Uses
 * ONLY <stdint.h> and the ibase/ engine headers. No libc, no int 0x21 -- every
 * byte of OS contact goes through the PAL carried by the interpreter. Memory is
 * fixed/static (no malloc). ASCII-clean (CLAUDE.md, The constitution). Fail loud (CLAUDE.md, The constitution).
 * Reproducible (CLAUDE.md, The constitution): deterministic writes (dbf_flush rewrites the whole
 * image; no clock/host-path/RNG leak).
 *
 * dBASE III PLUS 1.1 ONLY (plan Sec 2.C).
 *
 * WHAT THIS IS (the S5.5 contract): a single xb_cmd_hook registered into the
 * executor's command-hook CHAIN (interp.h xb_interp_add_cmd_hook), exactly the
 * shape query.c (S5.4) uses. It adds the record-MUTATION verbs WITHOUT editing
 * flow.c:
 *
 *   REPLACE [<scope>] <f1> WITH <e1> [, <f2> WITH <e2> ...]
 *           [FOR <cond>] [WHILE <cond>]
 *   APPEND BLANK
 *   DELETE  [<scope>] [FOR <cond>] [WHILE <cond>]
 *   RECALL  [<scope>] [FOR <cond>] [WHILE <cond>]
 *   PACK
 *   ZAP
 *
 * STORE / "<name> = <expr>" (memvar assignment) are NOT here -- they are the
 * S5.3 spine (flow.c). REPLACE writes to FIELDS of the selected table's records;
 * it never touches memvars (plan S5.5: "REPLACE writes to FIELDS").
 *
 * SCOPE / FOR / WHILE (data-definition-and-manipulation.md sec 0 + 8/9):
 *   scope = RECORD <n> | NEXT <n> | REST | ALL.
 *   REPLACE / DELETE / RECALL DEFAULT scope = the CURRENT record only (no FOR/
 *     WHILE/scope) [verified: HELP.DBS:1023 + :555/:988]. With FOR (and no
 *     explicit scope) the scope becomes ALL (implicit GO TOP).
 *   FOR <cond>:   visit EVERY record in scope; process those where cond is .T.
 *                 (does NOT stop at the first false).
 *   WHILE <cond>: process records only WHILE cond is .T.; STOP at the first false.
 *   A <cond> MUST evaluate to Logical (XB_L) -- else fail loud #37 (no
 *   truthiness), the same headline rule as the spine + query module.
 *
 * REPLACE assignment-coercion (spec/ibase/xbase_coercion.json assignment_coercion,
 * applied by dbf_replace -- self-contained in dbf.c, no eval.c dependency):
 *   C <- C : ok (truncate-to-width / space-pad).
 *   N <- N : ok; dec_format -> '*'-fill on width overflow (NOT an error; the
 *            dBASE III+ minted overflow behavior, "on_overflow: stars_fill").
 *   D <- D : ok.   L <- L : ok.   M <- C : ok (memo stores text).
 *   cross-type (C<-N, N<-C, D<-C, L<-N, ...) : fail loud #9 "Data type mismatch."
 *            -- there is NO auto-stringification (use STR()/VAL()/CTOD()/DTOC()).
 *
 * INDEX MAINTENANCE (master-key pointer drift):
 *   On the SINGLE-record (default-scope) REPLACE form, every open .ndx whose key
 *   expression references the table is kept current: the on-disk key bytes are
 *   computed from the index key expression BEFORE and AFTER the field write, and
 *   ndx_update_key(old,new,recno) re-files the entry so a later SEEK still
 *   resolves the record (data-definition-and-manipulation.md sec 8: "Open indexes
 *   whose key references a replaced field ARE updated on the single-record form").
 *   APPEND BLANK inserts the blank record's key into every open index
 *   (ndx_insert_key). The indexes are opened ndx_open_rw by the caller (S5.5
 *   adopts the table writable -- wa_adopt_table -- with ndx_open_rw'd indexes).
 *   PACK physically removes deleted records AND renumbers the survivors, so a
 *   per-recno ndx_delete_key cannot restore consistency (every surviving entry
 *   would still carry a STALE recno). m_pack therefore FULLY REINDEXES every
 *   open .ndx from the freshly-packed table (ndx_rebuild, one call per index,
 *   with a get_key callback that re-evaluates that index's OWN key expression
 *   against physical record N of the packed table via wa_nav_goto + m_encode_key)
 *   -- matching III+ "rebuilds/adjusts all open index files" on PACK
 *   (data-definition-and-manipulation.md sec.10 [ASSIST.HLP:120]). initech-x87g.
 *
 * WRITE MODEL (the writability seam): the dbf mutation verbs require a WRITABLE
 *   table (dbf.h S1.5: writable=1, set only by dbf_create). wa_set_open opens
 *   read-only, so a table the REPLACE/APPEND/DELETE verbs operate on is created
 *   writable and injected into the work area via wa_adopt_table (workarea.h S5.5).
 *   After each verb mutates the in-arena rec_region, this module dbf_flush()es
 *   (deterministic whole-file rewrite) so dbf_read_rec sees the new bytes, then
 *   wa_refresh()es the area's cache + nrec. A NON-writable table -> fail loud #111
 *   "Cannot write to a read-only file." (mapped from the codec's -DBF_ERR_IO).
 *
 * Ref (CLAUDE.md, The constitution):
 *   - ../dbase3-decomp/specs/commands/data-definition-and-manipulation.md
 *     (REPLACE sec 8; APPEND sec 4; DELETE/RECALL sec 9; PACK sec 10; ZAP; the
 *     shared scope/FOR/WHILE grammar sec 0; the type-compatibility rule sec 0).
 *   - spec/ibase/xbase_coercion.json assignment_coercion (the locked contract
 *     dbf_replace implements).
 *   - spec/ibase/dbase_msg_codes.tsv (#9 mismatch, #37 not logical, #111 read-only).
 *   - os/ibase/include/ibase/interp.h (the xb_cmd_hook contract + chain).
 *   - os/ibase/include/ibase/workarea.h (wa_table/wa_recno/wa_nrec/wa_index/
 *     wa_index_count/wa_adopt_table/wa_refresh).
 *   - os/ibase/include/ibase/nav.h (wa_nav_go_top/goto/skip; wa_nav_reset).
 *   - os/ibase/include/ibase/dbf.h (dbf_replace/append_blank/delete/recall/pack/
 *     zap/flush; the assignment-coercion contract).
 *   - os/ibase/include/ibase/ndx.h (ndx_update_key/insert_key/ndx_rebuild/
 *     key_type/key_length/key_expr -- index maintenance).
 *   - os/ibase/include/ibase/dbt.h (dbt_append -- memo writes for M fields).
 *   - os/ibase/include/ibase/eval.h (xb_lex/xb_parse/xb_eval; XBEE_MISMATCH/
 *     XBEE_NOT_LOGICAL; the WITH/FOR/WHILE expression path).
 */

#include <stdint.h>

#include "ibase/interp.h"
#include "ibase/workarea.h"
#include "ibase/nav.h"
#include "ibase/dbf.h"
#include "ibase/dbf_format.h"
#include "ibase/dbt.h"
#include "ibase/ndx.h"
#include "ibase/eval.h"
#include "ibase/value.h"
#include "ibase/rt.h"
#include "ibase/pal.h"
#include "ibase/file_write.h"
#include "ibase/set.h"
#include "ibase/forms.h"
#include "ibase/ovl.h"

/* ===================================================================== */
/* Tunables (bounded -- CLAUDE.md, The constitution fail-loud on overflow, never UB)            */
/* ===================================================================== */

#define M_MAX_TOKS     128   /* per-expression token pool */
#define M_MAX_NODES    128   /* per-expression node pool */
#define M_MAX_EXPR     254   /* one expression / condition working copy */
#define M_MAX_KEY      256   /* on-disk index key bytes (>= ndx_key_length) */

/* dBASE catalog ordinals used by this module (mirrors eval.h XBEE_* where they
 * exist; the read-only code is command-level, not in eval.h). */
#define M_MSG_READONLY     111  /* "Cannot write to a read-only file." (catalog #111;
                                 * #41 is ".DBT file cannot be opened." -- fixed 7az.18) */
/* Catalog #56 and #29 from real DBASE.MSG; #1001 is an internal device
 * failure, authored, no local reference. Keep it outside catalog ordinals. */
static int m_write_error(int rc)
{
    if (rc == -DBF_ERR_NOSPC) return 56;
    if (rc == -DBF_ERR_ACCESS) return 29;
    if (rc == -DBF_ERR_WRITE) return 1001;
    return M_MSG_READONLY;
}

/* XBEE_NOT_LOGICAL (#37) and XBEE_MISMATCH (#9) come from eval.h. */

/* Scope kinds (mirror query.c). */
enum { MS_DEFAULT = 0, MS_ALL, MS_REST, MS_NEXT, MS_RECORD };

/* ===================================================================== */
/* Small ASCII helpers (freestanding; no libc)                            */
/* ===================================================================== */

static char m_up1(char c)
{
    if (c >= 'a' && c <= 'z')
        return (char)(c - 'a' + 'A');
    return c;
}

static int m_isspace(char c) { return c == ' ' || c == '\t'; }

static int m_strlen(const char *s)
{
    int n = 0;
    while (s[n] != '\0') n++;
    return n;
}

static int m_ci_eq(const char *a, const char *b)
{
    int i = 0;
    for (;;) {
        char ca = m_up1(a[i]);
        char cb = m_up1(b[i]);
        if (ca != cb) return 0;
        if (ca == '\0') return 1;
        i++;
    }
}

static const char *m_skip_ws(const char *s)
{
    while (*s != '\0' && m_isspace(*s)) s++;
    return s;
}

/* Recognize a grammar keyword, returning the typed word length. */
static int m_match_kw(const char *s, const char *kw)
{
    return rt_kw_match(s, kw);
}

/* ===================================================================== */
/* On-disk index key encoding (for master-key pointer drift maintenance)  */
/* ===================================================================== */

/*
 * m_encode_key: evaluate the index key expression `key_expr` against the SELECTED
 * area's CURRENT record and render the result into `key_out` (key_len bytes) in
 * the .ndx on-disk encoding (ndx.md ss4.1 char / ss4.2 numeric/date):
 *   key_type 0 (char) : left-justified, space-padded to key_len; longer truncated.
 *   key_type 1 (N/D)  : 8-byte little-endian IEEE-754 double (the JDN for D).
 * Returns INTERP_OK or a negative interp_err (with *ec) on an eval/type fault.
 */
static int m_encode_key(xb_interp *ip, const char *key_expr,
                        uint16_t key_type, uint16_t key_len,
                        uint8_t *key_out, int *ec)
{
    xb_val v;
    int rc;
    uint32_t i;
    double d;

    rc = xb_interp_eval(ip, key_expr, &v, ec);
    if (rc != INTERP_OK)
        return rc;

    if (key_type == 0u) {
        /* char: left-justified, longer truncated. A shorter value ends in
         * a NUL, as real III+ writes it (data-d06 W03 RTRIM 'ABCD\0'); the
         * bytes after it are real III+'s stale key buffer, written 0 here. */
        rt_memset(key_out, 0, (uint32_t)key_len);
        if ((v.t == XB_C || v.t == XB_M) && v.u.c.p) {
            uint32_t n = (uint32_t)v.u.c.len;
            if (n > (uint32_t)key_len) n = (uint32_t)key_len;
            rt_memcpy(key_out, v.u.c.p, n);
        } else {
            if (ec) *ec = XBEE_MISMATCH;   /* char key expr must yield C */
            return -INTERP_ERR_EVAL;
        }
    } else {
        /* numeric/date: 8-byte LE double (JDN for D; the blank date keys as
         * 1E+100, sorting last -- real III+ BLANKDAT.NDX, datatype-mint;
         * audit 2026-10-23-ibase L016, initech-ylqs). */
        if (v.t == XB_N)      d = v.u.n;
        else if (v.t == XB_D) d = xb_date_key(v.u.d);
        else {
            if (ec) *ec = XBEE_MISMATCH;
            return -INTERP_ERR_EVAL;
        }
        {
            uint8_t raw[8];
            rt_memcpy(raw, &d, 8u);        /* host LE; ndx.md ss4.2 raw LE double */
            for (i = 0u; i < 8u && i < (uint32_t)key_len; i++)
                key_out[i] = raw[i];
            for (; i < (uint32_t)key_len; i++)
                key_out[i] = 0u;
        }
    }
    if (ec) *ec = 0;
    return INTERP_OK;
}

/* ===================================================================== */
/* Clause extraction: pull FOR/WHILE and the leading scope off `args`      */
/* (mirrors query.c q_split_clauses, minus OFF/exprlist -- REPLACE keeps    */
/* its own field/WITH list in the head, see m_replace).                     */
/* ===================================================================== */

typedef struct {
    int      scope_kind;     /* MS_DEFAULT/MS_ALL/MS_REST/MS_NEXT/MS_RECORD */
    uint32_t scope_n;        /* NEXT n / RECORD n count */
    char     head[M_MAX_EXPR + 1];   /* text before FOR/WHILE (after the scope) */
    char     forcond[M_MAX_EXPR + 1];
    int      has_for;
    char     whilecond[M_MAX_EXPR + 1];
    int      has_while;
} m_clauses;

/* The end of one "<name> WITH <expr>" at p, with the comma after it, or of
 * the whole text when it is no such pair (m_next_pair then says why). */
static const char *m_pair_end(const char *p)
{
    const char *end = p + m_strlen(p), *q;
    int k;
    while (*p && !m_isspace(*p) && *p != ',') p++;
    p = m_skip_ws(p);
    k = m_match_kw(p, "WITH");
    if (k <= 0) return end;
    q = m_skip_ws(xb_expr_end(p + k, end));
    return *q == ',' ? q + 1 : q;
}

/*
 * m_split_clauses: parse `args` into scope, FOR, WHILE and the head, which is
 * everything else (the "<f> WITH <e>, ..." list of REPLACE; DELETE and RECALL
 * have none). The clauses come in any order, before, after and between the
 * pairs; of two scopes, or two FORs, the later counts (initech-7drnp-scope).
 * Returns 0, or the number of the error.
 */
static int m_split_clauses(xb_interp *ip, const char *args, m_clauses *mc)
{
    const char *p = m_skip_ws(args), *end = p + m_strlen(p);
    uint32_t used = 0u;

    mc->scope_kind = MS_DEFAULT;
    mc->scope_n    = 0u;
    mc->head[0]    = '\0';
    mc->has_for    = 0;
    mc->has_while  = 0;

    while (*p != '\0') {
        int len = 0, n;
        /* ALL REST NEXT RECORD in MS_ALL.. order */
        int k = rt_kw_word(p, "FOR\0WHILE\0ALL\0REST\0NEXT\0RECORD\0", &len);
        const char *q = p, *to;
        /* A field may be called REST or NEXT (real III+ abbrscope mint). */
        if (k < 0 || m_match_kw(m_skip_ws(p + len), "WITH")) {
            to = m_pair_end(p);
            n = (int)(to - p);
            if (used + (uint32_t)n + 1u > M_MAX_EXPR) return 18;
            if (used) mc->head[used++] = ' ';
            rt_memcpy(mc->head + used, p, (uint32_t)n);
            used += (uint32_t)n;
            mc->head[used] = '\0';
            p = m_skip_ws(to);
            continue;
        }
        q = m_skip_ws(p + len);
        if (k == 2 || k == 3) { mc->scope_kind = MS_ALL + k - 2; p = q; continue; }
        to = xb_expr_end(q, end);
        if (k < 2) {
            n = rt_copy_span(k == 0 ? mc->forcond : mc->whilecond, M_MAX_EXPR, q, to);
            if (n <= 0) return n < 0 ? 18 : 10;
            if (k == 0) mc->has_for = 1; else mc->has_while = 1;
        } else {
            char count[M_MAX_EXPR + 1];
            xb_val v;
            int ec = 0;
            n = rt_copy_span(count, M_MAX_EXPR, q, to);
            if (n <= 0) return n < 0 ? 18 : 10;
            if (xb_interp_eval(ip, count, &v, &ec) != INTERP_OK) return ec ? ec : 10;
            if (v.t != XB_N) return 27;
            mc->scope_kind = MS_ALL + k - 2;
            mc->scope_n = v.u.n < 1.0 ? 0u : (uint32_t)v.u.n;
        }
        p = m_skip_ws(to);
        if (*p == ',') return 36;
    }
    return 0;
}

/* ===================================================================== */
/* Field-name -> 0-based field index in the selected table                 */
/* ===================================================================== */

static int m_name_byte(char c)
{ c = m_up1(c); return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }

static int m_field_index(wa_env *env, int area, const char *name, uint32_t nlen)
{
    dbf_table *tbl = wa_table(env, area);
    int nf = tbl ? (int)dbf_nfields(tbl) : 0;
    int fi;
    for (fi = 0; fi < nf; fi++) {
        const dbf_field_t *f = dbf_field(tbl, fi);
        uint32_t i;
        if (!f) continue;
        for (i = 0; i < nlen; i++) {
            if (f->name[i] == '\0') break;
            if (m_up1(f->name[i]) != m_up1(name[i])) break;
        }
        if (i == nlen && f->name[i] == '\0')
            return wa_field_visible(env,area,fi) ? fi : -1;
    }
    return -1;
}

/* Take the next "<name> WITH <expr>" off *pp: the area and field it names
 * and its expression. Genuine III+ looks the name up first (#12, or #13 for
 * an unknown alias), then wants WITH (#36), then an expression (#10); an
 * alias may name a field of another open area (initech-7drnp-replace). */
static int m_next_pair(wa_env *env, const char **pp, int *area, int *field, char *expr, int *ec)
{
    const char *p = m_skip_ws(*pp), *name = p, *end;
    char alias[16];
    uint32_t n = 0u;
    int k, old = wa_selected(env), code = 10;

    *area = old;
    while (m_name_byte(p[n])) n++;
    if (n == 0u || (p[0] >= '0' && p[0] <= '9')) goto fail;
    if (p[n] == '-' && p[n + 1u] == '>') {
        if (n == 1u && m_up1(p[0]) == 'M') goto fail;      /* a memory variable */
        code = 13;
        if (n >= sizeof alias) goto fail;
        rt_memcpy(alias, p, n); alias[n] = '\0';
        k = wa_select_alias(env, alias);
        *area = wa_selected(env);
        (void)wa_select(env, old);
        if (k != WA_OK) goto fail;
        name = p + n + 2u;
        for (n = 0u; m_name_byte(name[n]); n++) { }
    }
    code = 12;
    *field = n ? m_field_index(env, *area, name, n) : -1;
    if (*field < 0) goto fail;
    code = 36;
    p = m_skip_ws(name + n);
    k = m_match_kw(p, "WITH");
    if (k <= 0) goto fail;
    p = m_skip_ws(p + k);
    end = xb_expr_end(p, p + m_strlen(p));
    k = rt_copy_span(expr, M_MAX_EXPR, p, end);
    code = k < 0 ? 18 : 10;
    if (k <= 0) goto fail;
    p = m_skip_ws(end);
    if (*p == ',') { p = m_skip_ws(p + 1); if (*p == '\0' || *p == ',') goto fail; }
    *pp = p;
    return INTERP_OK;
fail:
    if (ec) *ec = code;
    return -INTERP_ERR_EVAL;
}

/* ===================================================================== */
/* Index maintenance: update every open index for the CURRENT record       */
/* ===================================================================== */

/*
 * m_index_after_replace: re-file the CURRENT record's entry in every open index,
 * given the SAVED pre-replace key bytes for each index in old_keys[]. Computes
 * the post-replace key by re-evaluating each index key expression (the record
 * cache was refreshed by the caller), then ndx_update_key(old,new,recno).
 *
 * old_keys: [nidx][M_MAX_KEY] -- the pre-replace key bytes captured by the caller
 *           BEFORE the field write (so the key reflects the OLD field value).
 * Returns INTERP_OK or a negative interp_err (with *ec) on a structural/eval fault.
 */
static int m_index_after_replace(xb_interp *ip, int area, uint32_t recno,
                                 const uint8_t old_keys[][M_MAX_KEY], int *ec)
{
    wa_env *env = xb_interp_env(ip);
    int n = wa_index_count(env, area);
    int i, rc;
    ndx_rebuild_tx pending[NDX_PER_AREA];
    for(i=0;i<n;i++)pending[i].file.pal=0;

    for (i = 0; i < n; i++) {
        ndx_index *ix = wa_index(env, area, i);
        uint8_t newk[M_MAX_KEY];
        uint16_t klen;
        if (!ix) continue;
        klen = ndx_key_length(ix);
        if (klen == 0u || (uint32_t)klen > (uint32_t)M_MAX_KEY) continue;
        rc = m_encode_key(ip, ndx_key_expr(ix), ndx_key_type(ix), klen, newk, ec);
        if (rc != INTERP_OK)
            goto restore;
        if(!rt_memcmp(old_keys[i],newk,klen))continue;
        rc = ndx_update_key_begin(ix, old_keys[i], newk, recno,&pending[i]);
        if (rc != NDX_OK) {
            pending[i].file.pal=0; /* begin already restored its own file */
            /* Real III+: re-keying a record a UNIQUE index omitted is #20
             * "Record is not in index." and the record keeps its value
             * (screen-mint data-d09-uniqueomitted). */
            if (ec) *ec = rc == -NDX_ERR_NOTFOUND ? 20 : 0;
            rc=-INTERP_ERR_EVAL;
            goto restore;
        }
    }
    {
        int moved=0;
        for(i=0;i<n;i++)if(pending[i].file.pal){ibase_file_accept(&pending[i].file);moved=1;}
        /* A changed key moves the record in index order; the materialized
         * order is rebuilt on the next move (data-d01-unique LIST). */
        if(moved)wa_nav_reset(area);
    }
    if (ec) *ec = 0;
    return INTERP_OK;
restore:
    while(i-->0)if(pending[i].file.pal)(void)ndx_rebuild_restore(wa_index(env,area,i),&pending[i]);
    return rc;
}

/* ===================================================================== */
/* REPLACE                                                                 */
/* ===================================================================== */

/*
 * m_apply_replace_one: apply the head's "<f1> WITH <e1>, <f2> WITH <e2> ..." list
 * to the CURRENT record (recno) of the selected area, evaluating each <e> through
 * ctx and dbf_replace'ing the field. Maintains every open index across the change
 * (master-key pointer drift): the per-index OLD key bytes are captured BEFORE the
 * writes, then ndx_update_key is called after.
 *
 * Returns INTERP_OK or a negative interp_err (with *ec). A cross-type assignment
 * is fail-loud #9 (mismatch, from dbf_replace's -DBF_ERR_MISMATCH).
 */
/* A number that does not fit is stored as asterisks. Real III+ says so once,
 * after the command's count, not as a trapped error (no ON ERROR):
 * datatype-mint DT2 F, screen-mint data-d03-overflow, initech-7drnp-replace. */
static int m_overflow;
static void m_talk_count(xb_interp *ip, uint32_t count, const char *action);
static int m_overflows(dbf_table *tbl, int field, const xb_val *v)
{
    const dbf_field_t *f = dbf_field(tbl, field);
    char cell[256];
    if (v->t != XB_N || f->type != 'N' || !f->field_len) return 0;
    dec_format_fit(v->u.n, (int)f->field_len, (int)f->dec_count, cell, 2);
    return cell[0] == '*';
}
static void m_replaced(xb_interp *ip, uint32_t count, const char *action)
{
    m_talk_count(ip, count, action);
    if (m_overflow) xb_interp_output(ip, "\r\nNumeric overflow (data was lost).", 35u);
    m_overflow = 0;
}
/* An error genuine III+ finds in an expression before it runs the command,
 * not one a record's value makes. */
static int m_compile_code(int code)
{ return code == 9 || code == 10 || code == 12 || code == 13 || code == 31 || code == 37; }
/* A wrong condition is refused before the pointer moves. */
static int m_check_cond(xb_interp *ip, const char *cond, int *ec)
{
    int t, code = 0;
    if (xb_interp_cond(ip, cond, &t, &code) == INTERP_OK || !m_compile_code(code)) return INTERP_OK;
    if (ec) *ec = code;
    return -INTERP_ERR_EVAL;
}
/* A REPLACE that reached no record is still refused for a name or a type its
 * expressions get wrong; genuine III+ checks them before it starts. */
static int m_check_pairs(xb_interp *ip, const char *p, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    while (*p != '\0') {
        char expr[M_MAX_EXPR + 1];
        xb_val v;
        int at, field, code = 0, rc = m_next_pair(env, &p, &at, &field, expr, ec);
        char type;
        if (rc != INTERP_OK) return rc;
        type = dbf_field(wa_table(env, at), field)->type;
        if (xb_interp_eval(ip, expr, &v, &code) != INTERP_OK) {
            if (!m_compile_code(code)) continue;
        } else if (type != (v.t == XB_N ? 'N' : v.t == XB_D ? 'D' : v.t == XB_L ? 'L' : v.t == XB_C ? 'C' : type) &&
                   !(type == 'M' && v.t == XB_C)) code = XBEE_MISMATCH;
        if (code) { if (ec) *ec = code; return -INTERP_ERR_EVAL; }
    }
    return INTERP_OK;
}

static int m_apply_replace_one(xb_interp *ip, int area, uint32_t recno,
                               const char *head, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    dbf_table *tbl = wa_table(env, area);
    const char *p = head;
    int rc;

    /* Capture each open index's OLD key bytes for THIS record before any write
     * (so ndx_update_key removes the correct stale entry). */
    int nidx = wa_index_count(env, area);
    static uint8_t old_keys[NDX_PER_AREA][M_MAX_KEY];
    int i;

    if (!tbl)
        return -INTERP_ERR_EVAL;

    for (i = 0; i < nidx; i++) {
        ndx_index *ix = wa_index(env, area, i);
        uint16_t klen;
        if (!ix) continue;
        klen = ndx_key_length(ix);
        if (klen == 0u || (uint32_t)klen > (uint32_t)M_MAX_KEY) continue;
        rc = m_encode_key(ip, ndx_key_expr(ix), ndx_key_type(ix), klen,
                          old_keys[i], ec);
        if (rc != INTERP_OK)
            return rc;
    }

    /* Walk the comma-separated "<field> WITH <expr>" pairs. */
    p = m_skip_ws(p);
    if (*p == '\0') { if (ec) *ec = 0; return -INTERP_ERR_SYNTAX; }

    while (*p != '\0') {
        int field_idx, at;
        char exprbuf[M_MAX_EXPR + 1];
        xb_val v;

        rc = m_next_pair(env, &p, &at, &field_idx, exprbuf, ec);
        if (rc != INTERP_OK)
            goto reject;

        /* evaluate the WITH expression. */
        rc = xb_interp_eval(ip, exprbuf, &v, ec);
        if (rc != INTERP_OK)
            goto reject;

        if (at != area) {
            /* Another area's field: its current record, through its own
             * indexes, at once. At its end of file nothing is written. */
            if (wa_eof(env, at) || wa_nrec(env, at) == 0u) continue;
            m_overflow |= m_overflows(wa_table(env, at), field_idx, &v);
            if (v.t == XB_C) {
                rt_memcpy(exprbuf, v.u.c.p, v.u.c.len);
                v.u.c.p = exprbuf;
            }
            (void)wa_select(env, at);
            rc = ibase_write_field(ip, at, wa_recno(env, at), field_idx, &v, ec);
            (void)wa_select(env, area);
            if (rc != INTERP_OK)
                goto reject;
            continue;
        }

        /* write the field (assignment-coercion happens in dbf_replace). */
        rc = dbf_replace(tbl, recno, field_idx, &v);
        if (rc != DBF_OK) {
            if (rc == -DBF_ERR_MISMATCH) { if (ec) *ec = XBEE_MISMATCH; }
            else if (rc == -DBF_ERR_IO)  { if (ec) *ec = M_MSG_READONLY; }
            else { if (ec) *ec = 0; }
            rc = -INTERP_ERR_EVAL;
            goto reject;
        }
        m_overflow |= m_overflows(tbl, field_idx, &v);
    }

    /* Persist + refresh so the new bytes are visible to resolve + the index key
     * re-evaluation reflects the NEW field value. */
    {
        dbf_flush_tx tx;
        rc=dbf_flush_begin(tbl,&tx);
        if(rc!=DBF_OK){
            (void)dbf_reload_records(tbl);(void)wa_refresh(env,area,recno);
            if(ec)*ec=m_write_error(rc);
            return -INTERP_ERR_EVAL;
        }
        rc=wa_refresh(env,area,recno);
        if(!rc)rc=m_index_after_replace(ip,area,recno,(const uint8_t (*)[M_MAX_KEY])old_keys,ec);
        if(rc){
            (void)dbf_flush_restore(tbl,&tx);(void)wa_refresh(env,area,recno);
            return rc;
        }
        ibase_file_accept(&tx.file);
    }

    if (ec) *ec = 0;
    return INTERP_OK;
reject:
    /* A failed pair rejects every earlier pair of THIS record: genuine III+
     * capture tests/conformance C38 shows the first field unchanged on disk
     * and in the index after a later #9, even after a later successful write.
     * Reloading discards only unflushed arena edits; records already
     * completed by a scoped REPLACE are on disk and reload as written. A
     * memo pair already applied leaves its appended DBT block unreferenced;
     * its pointer is discarded with the arena, so no record names it. */
    (void)dbf_reload_records(tbl);
    (void)wa_refresh(env,area,recno);
    (void)wa_nav_reset(area);
    return rc;
}

/* One-field write for @...GET write-back (initech-p3nn0): the single-pair
 * version of m_apply_replace_one's transaction, so a confirmed GET field
 * publishes through the same staged flush and index maintenance as REPLACE. */
static int m_write_field(xb_interp *ip, int area, uint32_t recno,
                         int field_idx, const xb_val *v, int raw, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    dbf_table *tbl = wa_table(env, area);
    static uint8_t old_keys[NDX_PER_AREA][M_MAX_KEY];
    int nidx = wa_index_count(env, area), i, rc;
    dbf_flush_tx tx;
    if (!tbl) return -INTERP_ERR_EVAL;
    for (i = 0; i < nidx; i++) {
        ndx_index *ix = wa_index(env, area, i);
        uint16_t klen;
        if (!ix) continue;
        klen = ndx_key_length(ix);
        if (klen == 0u || (uint32_t)klen > (uint32_t)M_MAX_KEY) continue;
        rc = m_encode_key(ip, ndx_key_expr(ix), ndx_key_type(ix), klen,
                          old_keys[i], ec);
        if (rc != INTERP_OK) return rc;
    }
    rc = raw ? dbf_replace_bytes(tbl, recno, field_idx, v) : dbf_replace(tbl, recno, field_idx, v);
    if (rc != DBF_OK) {
        if (ec) *ec = rc == -DBF_ERR_MISMATCH ? XBEE_MISMATCH :
                      rc == -DBF_ERR_IO ? M_MSG_READONLY : 0;
        (void)dbf_reload_records(tbl); (void)wa_refresh(env, area, recno);
        (void)wa_nav_reset(area);
        return -INTERP_ERR_EVAL;
    }
    rc = dbf_flush_begin(tbl, &tx);
    if (rc != DBF_OK) {
        (void)dbf_reload_records(tbl); (void)wa_refresh(env, area, recno);
        if (ec) *ec = m_write_error(rc);
        return -INTERP_ERR_EVAL;
    }
    rc = wa_refresh(env, area, recno);
    if (!rc) rc = m_index_after_replace(ip, area, recno,
                                        (const uint8_t (*)[M_MAX_KEY])old_keys, ec);
    if (rc) {
        (void)dbf_flush_restore(tbl, &tx); (void)wa_refresh(env, area, recno);
        return rc;
    }
    ibase_file_accept(&tx.file);
    if (ec) *ec = 0;
    return INTERP_OK;
}

int ibase_write_field(xb_interp *ip, int area, uint32_t recno,
                      int field_idx, const xb_val *v, int *ec)
{ return m_write_field(ip, area, recno, field_idx, v, 0, ec); }
int ibase_write_field_raw(xb_interp *ip, int area, uint32_t recno,
                          int field_idx, const xb_val *v, int *ec)
{ return m_write_field(ip, area, recno, field_idx, v, 1, ec); }

/* The III+ phase 4 alternate-output captures show a seven-column count,
 * a singular label for one, and "No records" for zero. */
static void m_talk_count(xb_interp *ip, uint32_t count, const char *action)
{
    char number[12];
    const char *label = count == 1u ? " record " : " records ";
    if (!set_get_talk(ip)) return;
    xb_interp_output(ip, "\r\n", 2);
    if (count) {
        dec_format((double)count, 7, 0, number);
        xb_interp_output(ip, number, 7);
    } else {
        xb_interp_output(ip, "No", 2);
    }
    xb_interp_output(ip, label, rt_strlen(label));
    xb_interp_output(ip, action, rt_strlen(action));
}

/* RECORD n still applies its WHILE and FOR conditions to that one record:
 * review capture record-for leaves a rejected row live and unchanged. */
static int m_record_matches(xb_interp *ip, const m_clauses *mc, int *match, int *ec)
{
    int rc;
    *match = 1;
    if (mc->has_while) {
        rc = xb_interp_cond(ip, mc->whilecond, match, ec);
        if (rc != INTERP_OK || !*match) return rc;
    }
    if (mc->has_for) return xb_interp_cond(ip, mc->forcond, match, ec);
    return INTERP_OK;
}

static int m_replace_impl(xb_interp *ip, const m_clauses *mc, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    int area = wa_selected(env);
    int kind, rc;
    uint32_t replaced = 0;
    const char *p;

    if (!wa_is_open(env, area)) { if (ec) *ec = 0; return -INTERP_ERR_SYNTAX; }
    if (mc->head[0] == '\0') { if (ec) *ec = 0; return -INTERP_ERR_SYNTAX; }
    /* The whole list is read before any record is touched. */
    m_overflow = 0;
    for (p = mc->head; *p != '\0'; ) {
        char expr[M_MAX_EXPR + 1];
        int at, field;
        rc = m_next_pair(env, &p, &at, &field, expr, ec);
        if (rc != INTERP_OK) return rc;
    }

    kind = mc->scope_kind;

    /* FOR with no explicit scope -> ALL (implicit GO TOP). A WHILE
     * without a scope is REST: review capture while-display leaves the
     * records before the current one untouched. */
    if (kind == MS_DEFAULT && (mc->has_for || mc->has_while))
        kind = mc->has_while ? MS_REST : MS_ALL;

    if (kind == MS_DEFAULT) {
        /* default: the CURRENT record only (data-definition sec 8). */
        uint32_t recno = wa_recno(env, area);
        /* C04: real III+ fills a declared but physically missing row after
         * GO BOTTOM reports EOF, without appending a new record number. */
        if (wa_nrec(env, area) == 0u || (wa_eof(env, area) &&
            (!wa_missing_recno(env,area) || wa_missing_recno(env,area)>wa_nrec(env,area)))) {
            rc = m_check_pairs(ip, mc->head, ec);
            if (rc != INTERP_OK) return rc;
            if (ec) *ec = 0;
            m_replaced(ip, 0, "replaced");
            return INTERP_OK;                    /* nothing to replace */
        }
        rc = m_apply_replace_one(ip, area, recno, mc->head, ec);
        if (!rc) m_replaced(ip, 1, "replaced");
        return rc;
    }

    if (kind == MS_RECORD) {
        int match = 0;
        rc = wa_nav_goto(env, area, mc->scope_n);
        if (rc != NAV_OK) { if (ec) *ec = wa_view_error(env); return -INTERP_ERR_EVAL; }
        rc = m_record_matches(ip, mc, &match, ec);
        if (rc != INTERP_OK) return rc;
        if (match) {
            rc = m_apply_replace_one(ip, area, mc->scope_n, mc->head, ec);
            if (rc) return rc;
        } else if ((rc = m_check_pairs(ip, mc->head, ec)) != INTERP_OK) return rc;
        m_replaced(ip, (uint32_t)match, "replaced");
        return INTERP_OK;
    }

    /* multi-record scopes: ALL (GO TOP) / REST / NEXT n. */
    if (kind == MS_ALL) {
        rc = wa_nav_go_top(env, area);
        if (rc != NAV_OK) { if (ec) *ec = wa_view_error(env); return -INTERP_ERR_EVAL; }
    }
    {
        uint32_t visited = 0u;
        uint32_t limit = (kind == MS_NEXT) ? mc->scope_n : 0u;  /* 0 = unbounded */

        while (!wa_eof(env, area)) {
            rc=wa_visible(env,area);
            if(rc<0) { if(ec) *ec=wa_view_error(env); return -INTERP_ERR_EVAL; }
            if(!rc) {
                rc=wa_nav_skip(env,area,1);
                if(rc) { if(ec) *ec=wa_view_error(env); return -INTERP_ERR_EVAL; }
                continue;
            }
            uint32_t recno = wa_recno(env, area);
            if (kind == MS_NEXT && visited >= limit)
                break;
            visited++;

            if (mc->has_while) {
                int t = 0;
                rc = xb_interp_cond(ip, mc->whilecond, &t, ec);
                if (rc != INTERP_OK) return rc;
                if (!t) break;                 /* WHILE false: STOP */
            }
            {
                int match = 1;
                if (mc->has_for) {
                    rc = xb_interp_cond(ip, mc->forcond, &match, ec);
                    if (rc != INTERP_OK) return rc;
                }
                if (match) {
                    rc = m_apply_replace_one(ip, area, recno, mc->head, ec);
                    if (rc != INTERP_OK) return rc;
                    replaced++;
                }
            }
            /* III+ phase 4 cursor capture: NEXT n stops on its nth row.
             * A larger bound still advances until it reaches EOF. */
            if (kind == MS_NEXT && visited == limit) break;
            rc=wa_nav_skip(env, area, 1);
            if(rc) { if(ec) *ec=wa_view_error(env); return -INTERP_ERR_EVAL; }
        }
    }
    if (!replaced && (rc = m_check_pairs(ip, mc->head, ec)) != INTERP_OK) return rc;
    if (ec) *ec = 0;
    m_replaced(ip, replaced, "replaced");
    return INTERP_OK;
}

/* ===================================================================== */
/* APPEND BLANK                                                            */
/* ===================================================================== */

/* Reported failure must not leave rejected arena edits for a later command.
 * Reload failure latches the codec against writes until recovery succeeds.
 * Policy: operator failed-save ruling; initech-rvfta reviewer reproducer. */
static void m_reject_records(wa_env *env,int area,uint32_t recno)
{
    dbf_table *tbl=wa_table(env,area);
    if(tbl){
        (void)dbf_reload_records(tbl);
        (void)wa_refresh(env,area,recno);
        (void)wa_nav_reset(area);
    }
}

/* Fills a new blank record. Returns 0, M_DROP to leave the record out (the
 * FOR of APPEND FROM), or an error number. */
#define M_DROP (-1)
typedef int (*m_fill_fn)(xb_interp *ip,void *user,dbf_table *tbl,uint32_t rec);
/* Complete one new row before releasing its DBF/NDX predecessors.
 * The operator's failure guarantee applies to this record; previously
 * completed records remain committed (Using III+ U5-28; DML-08 capture). */
static int m_append_record(xb_interp *ip,m_fill_fn fill,void *user,int *ec)
{
    wa_env *env=xb_interp_env(ip);int area=wa_selected(env);
    dbf_table *tbl=wa_table(env,area);dbf_flush_tx table_tx;
    ndx_rebuild_tx pending[NDX_PER_AREA];
    uint32_t keep=wa_recno(env,area),rec;
    int rc,i,nidx=wa_index_count(env,area),published=0,failure=0;
    for(i=0;i<nidx;i++)pending[i].file.pal=0;
    rc=dbf_append_blank(tbl);
    if(rc){failure=rc==-DBF_ERR_NOMEM?43:m_write_error(rc);goto restore;}
    rec=dbf_nrec(tbl);
    if(fill){
        rc=fill(ip,user,tbl,rec);
        if(rc==M_DROP){dbf_drop_last(tbl);if(ec)*ec=0;return INTERP_OK;}
        if(rc){failure=rc;goto restore;}
    }
    rc=dbf_flush_begin(tbl,&table_tx);
    if(rc){failure=m_write_error(rc);goto restore;}
    published=1;
    (void)wa_refresh(env,area,rec);(void)wa_nav_reset(area);
    if(wa_goto(env,area,rec)!=WA_OK){failure=29;goto restore;}
    for(i=0;i<nidx;i++){
        ndx_index *ix=wa_index(env,area,i);uint8_t key[M_MAX_KEY];
        uint16_t len=ndx_key_length(ix);
        if(!len || len>M_MAX_KEY){failure=114;goto restore;}
        rc=m_encode_key(ip,ndx_key_expr(ix),ndx_key_type(ix),len,key,ec);
        if(rc){failure=ec && *ec?*ec:114;goto restore;}
        rc=ndx_insert_key_begin(ix,key,rec,&pending[i]);
        if(rc){
            pending[i].file.pal=0;
            failure=rc==-NDX_ERR_IO?1001:rc==-NDX_ERR_OOM?43:rc==-NDX_ERR_READONLY?111:114;
            goto restore;
        }
    }
    if(wa_nav_index_top(env,area)!=NAV_OK || wa_goto(env,area,rec)!=WA_OK){failure=29;goto restore;}
    for(i=0;i<nidx;i++)ibase_file_accept(&pending[i].file);
    ibase_file_accept(&table_tx.file);
    if(ec)*ec=0;
    return INTERP_OK;
restore:
    for(i=nidx;i-->0;)if(pending[i].file.pal)
        (void)ndx_rebuild_restore(wa_index(env,area,i),&pending[i]);
    if(published)(void)dbf_flush_restore(tbl,&table_tx);
    else (void)dbf_reload_records(tbl);
    /* A refused APPEND leaves no record current, so a program that carries
     * on (ON ERROR, Ignore) cannot REPLACE into the record it was on: the
     * audit's X1 overwrote record 1's LASTNAME (initech-2cebk). */
    (void)wa_refresh(env,area,keep);(void)wa_nav_reset(area);
    if(!dbf_nrec(tbl) || wa_nav_go_bottom(env,area)!=NAV_OK ||
       wa_nav_skip(env,area,1)!=NAV_OK || !wa_eof(env,area))
        wa_nav_set_eof(env,area,1);
    wa_nav_set_bof(env,area,0);
    if(ec)*ec=failure?failure:1001;
    return -INTERP_ERR_EVAL;
}

typedef struct {
    uint32_t previous;
    const uint32_t *memo;
    int deleted;
} m_carried_form;

/* The preceding row's fields as stored, including the memo block pointers,
 * followed by the operator's changes (forms-carry-a and forms-carry-b). */
static int m_fill_carried(xb_interp *ip,void *user,dbf_table *tbl,uint32_t rec)
{
    const m_carried_form *form=user;
    const xb_ctx *ctx=xb_interp_ctx(ip);
    int area=wa_selected(xb_interp_env(ip));
    xb_val source[DBF_MAX_FIELDS];
    int rc;
    if(dbf_read_rec(tbl,form->previous,source,0))return 29;
    for(int i=0;i<dbf_nfields(tbl);i++) {
        const dbf_field_t *field=dbf_field(tbl,i);
        if(field->type=='M') {
            uint32_t block=form->memo?form->memo[i]:0;
            if(!block && source[i].t==XB_M)
                block=(uint32_t)dec_parse(source[i].u.c.p,source[i].u.c.len);
            if(!block)continue;
            rc=dbf_memo_point(tbl,rec,i,block);
        } else {
            const uint8_t *raw;
            uint16_t len;
            xb_val value;
            if(dbf_field_bytes(tbl,form->previous,field,&raw,&len))return 29;
            value=xb_c((const char *)raw,len);
            rc=dbf_replace_bytes(tbl,rec,i,&value);
        }
        if(rc)return m_write_error(rc);
    }
    for(unsigned i=0;i<ctx->ngets;i++) {
        const xb_get *g=&ctx->gets[i];
        xb_val value;
        if(!g->changed || g->area!=area || (g->kind!=1 && g->kind!=5) ||
           !ibase_get_value(ip,g,&value))continue;
        if(g->type==XB_L) {
            value=xb_c(g->buf,1);
            rc=dbf_replace_bytes(tbl,rec,g->field,&value);
        } else rc=dbf_replace(tbl,rec,g->field,&value);
        if(rc)return m_write_error(rc);
    }
    rc=form->deleted?dbf_delete(tbl,rec):DBF_OK;
    return rc?m_write_error(rc):0;
}

int ibase_append_carried(xb_interp *ip,uint32_t previous,const uint32_t *memo,int deleted,int *ec)
{
    m_carried_form form={previous,memo,deleted};
    return m_append_record(ip,m_fill_carried,&form,ec);
}

int ibase_fill_carried(xb_interp *ip,uint32_t previous,uint32_t recno,const uint32_t *memo)
{
    wa_env *env=xb_interp_env(ip);
    m_carried_form form={previous,memo,0};
    return m_fill_carried(ip,&form,wa_table(env,wa_selected(env)),recno);
}

static int m_append(xb_interp *ip, const char *args, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    int area = wa_selected(env);
    dbf_table *tbl = wa_table(env, area);
    const char *s = m_skip_ws(args);

    if (!tbl) { if (ec) *ec = 0; return -INTERP_ERR_SYNTAX; }

    /* III+ programmatic insert is APPEND BLANK; bare APPEND drops into the
     * full-screen editor (no terminal here) -- we accept BLANK only. */
    if (m_match_kw(s, "BLANK") <= 0) { if (ec) *ec = *s ? 36 : 0; return -INTERP_ERR_SYNTAX; }

    /* The same complete-record boundary as APPEND FROM, without source
     * fields. On success the cursor remains on the new physical record. */
    return m_append_record(ip,0,0,ec);
}

/* ===================================================================== */
/* DELETE / RECALL (scope/FOR/WHILE; default = current record)            */
/* ===================================================================== */

/*
 * m_delete_recall: shared engine for DELETE and RECALL. `want_delete`=1 sets the
 * delete flag (dbf_delete); 0 clears it (dbf_recall). Default scope = the current
 * record only; FOR (no explicit scope) -> ALL.
 */
/* Review 7 probes p4/p7 (genuine III+): SET TALK counts records whose mark
 * changes. DELETE of a deleted record and RECALL of a live one print
 * "No records ...", and DELETE ALL over one deleted of four prints 3.
 * Returns 1 when the current record needs the change, 0 when it already has
 * it, or -1 with *ec set. */
static int m_mark_changes(wa_env *env, int area, int want_delete, int *ec)
{
    int deleted = wa_record_deleted(env, area);
    if (deleted < 0) { if (ec) *ec = 29; return -1; }
    return (deleted != 0) != (want_delete != 0);
}

static int m_delete_recall_impl(xb_interp *ip, const m_clauses *mc, int want_delete, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    int area = wa_selected(env);
    dbf_table *tbl = wa_table(env, area);
    int kind, rc;
    uint32_t changed = 0;
    /* Review capture relation-sort: SET TALK ON counts DELETE and RECALL
     * as it counts REPLACE ("      1 record deleted", "... recalled"). */
    const char *action = want_delete ? "deleted" : "recalled";

    if (!tbl || !wa_is_open(env, area)) { if (ec) *ec = 0; return -INTERP_ERR_SYNTAX; }

    kind = mc->scope_kind;
    if (kind == MS_DEFAULT && (mc->has_for || mc->has_while))
        kind = mc->has_while ? MS_REST : MS_ALL;   /* as REPLACE */

    if (kind == MS_DEFAULT) {
        uint32_t recno = wa_recno(env, area);
        if (wa_nrec(env, area) == 0u || wa_eof(env, area)) {
            if (ec) *ec = 0;
            m_talk_count(ip, 0, action);
            return INTERP_OK;
        }
        rc = m_mark_changes(env, area, want_delete, ec);
        if (rc < 0) return -INTERP_ERR_EVAL;
        if (!rc) { if (ec) *ec = 0; m_talk_count(ip, 0, action); return INTERP_OK; }
        rc = want_delete ? dbf_delete(tbl, recno) : dbf_recall(tbl, recno);
        if (rc != DBF_OK) {
            if (rc == -DBF_ERR_IO) { if (ec) *ec = M_MSG_READONLY; }
            else { if (ec) *ec = 0; }
            return -INTERP_ERR_EVAL;
        }
        rc = dbf_flush(tbl);
        if (rc != DBF_OK) { if (ec) *ec = m_write_error(rc); return -INTERP_ERR_EVAL; }
        (void)wa_refresh(env, area, recno);
        if (ec) *ec = 0;
        m_talk_count(ip, 1, action);
        return INTERP_OK;
    }

    if (kind == MS_RECORD) {
        int match = 0;
        rc = wa_nav_goto(env, area, mc->scope_n);
        if (rc != NAV_OK) { if (ec) *ec = wa_view_error(env); return -INTERP_ERR_EVAL; }
        rc = m_record_matches(ip, mc, &match, ec);
        if (rc != INTERP_OK) return rc;
        if (match) {
            match = m_mark_changes(env, area, want_delete, ec);
            if (match < 0) return -INTERP_ERR_EVAL;
        }
        if (!match) { if (ec) *ec = 0; m_talk_count(ip, 0, action); return INTERP_OK; }
        rc = want_delete ? dbf_delete(tbl, mc->scope_n) : dbf_recall(tbl, mc->scope_n);
        if (rc != DBF_OK) { if (ec) *ec = (rc == -DBF_ERR_IO) ? M_MSG_READONLY : 0; return -INTERP_ERR_EVAL; }
        rc = dbf_flush(tbl);
        if (rc != DBF_OK) { if (ec) *ec = m_write_error(rc); return -INTERP_ERR_EVAL; }
        (void)wa_refresh(env, area, mc->scope_n);
        if (ec) *ec = 0;
        m_talk_count(ip, 1, action);
        return INTERP_OK;
    }

    /* multi-record scopes: ALL (GO TOP) / REST / NEXT n. */
    if (kind == MS_ALL) {
        rc = wa_nav_go_top(env, area);
        if (rc != NAV_OK) { if (ec) *ec = wa_view_error(env); return -INTERP_ERR_EVAL; }
    }
    {
        uint32_t visited = 0u;
        uint32_t limit = (kind == MS_NEXT) ? mc->scope_n : 0u;

        while (!wa_eof(env, area)) {
            rc=wa_visible(env,area);
            if(rc<0) { if(ec) *ec=wa_view_error(env); return -INTERP_ERR_EVAL; }
            if(!rc) {
                rc=wa_nav_skip(env,area,1);
                if(rc) { if(ec) *ec=wa_view_error(env); return -INTERP_ERR_EVAL; }
                continue;
            }
            uint32_t recno = wa_recno(env, area);
            if (kind == MS_NEXT && visited >= limit)
                break;
            visited++;

            if (mc->has_while) {
                int t = 0;
                rc = xb_interp_cond(ip, mc->whilecond, &t, ec);
                if (rc != INTERP_OK) return rc;
                if (!t) break;
            }
            {
                int do_it = 1;
                if (mc->has_for) {
                    int t = 0;
                    rc = xb_interp_cond(ip, mc->forcond, &t, ec);
                    if (rc != INTERP_OK) return rc;
                    do_it = t;
                }
                if (do_it) {
                    do_it = m_mark_changes(env, area, want_delete, ec);
                    if (do_it < 0) return -INTERP_ERR_EVAL;
                }
                if (do_it) {
                    rc = want_delete ? dbf_delete(tbl, recno)
                                     : dbf_recall(tbl, recno);
                    if (rc != DBF_OK) { if (ec) *ec = (rc == -DBF_ERR_IO) ? M_MSG_READONLY : 0; return -INTERP_ERR_EVAL; }
                    changed++;
                }
            }
            if (kind == MS_NEXT && visited == limit) break;
            rc=wa_nav_skip(env, area, 1);
            if(rc) { if(ec) *ec=wa_view_error(env); return -INTERP_ERR_EVAL; }
        }
        rc = dbf_flush(tbl);
        if (rc != DBF_OK) { if (ec) *ec = m_write_error(rc); return -INTERP_ERR_EVAL; }
        {
            int eof = wa_eof(env, area), bof = wa_bof(env, area);
            (void)wa_refresh(env, area, 0u);
            wa_nav_set_eof(env, area, eof);
            wa_nav_set_bof(env, area, bof);
        }
    }
    if (ec) *ec = 0;
    m_talk_count(ip, changed, action);
    return INTERP_OK;
}

/* ===================================================================== */
/* PACK / ZAP                                                              */
/* ===================================================================== */

/*
 * m_pack_kp_ctx / m_pack_get_key: the ndx_key_provider (ndx.h) that
 * ndx_rebuild drives once per open index during PACK's full REINDEX
 * (initech-x87g).
 *
 * PACK renumbers survivors, so the ONLY correct per-index maintenance is a
 * fresh rebuild from the packed table (ndx_rebuild), not a per-recno
 * delete. ndx_rebuild calls get_key(user, recno, key_out, key_len) for
 * recno = 1..nrec of the ALREADY-packed table (fs/ndx.c never evaluates
 * expressions itself -- the DECOUPLING note in ndx.h -- so the caller, here,
 * owns evaluating THIS index's key_expr). The callback positions the work
 * area's cursor at the PHYSICAL record `recno` (wa_goto, without consulting
 * the old index sequence) so wa_resolve/m_eval read the right
 * record's fields, then renders the on-disk key bytes with m_encode_key --
 * the exact same encoder used by REPLACE/APPEND for index maintenance.
 *
 * On any failure (bad GOTO or an eval/type fault) `failed` is set and the
 * catalog code (if any) captured in `ec`, and the callback returns -1 to
 * abort ndx_build/ndx_rebuild (fail loud; CLAUDE.md, The constitution).
 */
typedef struct {
    xb_interp  *ip;
    wa_env     *env;
    int         area;
    const char *key_expr;
    uint16_t    key_type;
    int         failed;
    int         ec;
} m_pack_kp_ctx;

static IBASE_OVL_TEXT(file) int m_pack_get_key(void *user, uint32_t recno,
                          uint8_t *key_out, uint16_t key_len)
{
    m_pack_kp_ctx *c = (m_pack_kp_ctx *)user;
    int rc;

    rc = wa_goto(c->env, c->area, recno);
    if (rc != WA_OK) { c->failed = 1; c->ec = 29; return -1; }

    rc = m_encode_key(c->ip, c->key_expr, c->key_type, key_len, key_out, &c->ec);
    if (rc != INTERP_OK) { c->failed = 1; return -1; }

    return 0;
}

static IBASE_OVL_TEXT(file) void d_talk_progress(xb_interp *ip,uint32_t count,const char *verb,const char *done);
/* REINDEX and PACK under SET TALK ON name each index, then count it as INDEX
 * does (genuine III+ 1.1, audit-captures/initech-zzobo-pack). */
static IBASE_OVL_TEXT(file) void d_talk_rebuild(xb_interp *ip,int count,uint32_t records)
{
    xb_ctx *x=xb_interp_ctx(ip);
    char name[272];
    if(!set_get_talk(ip))return;
    for(int i=1;i<=count;i++) {
        int n=x->dbcur && x->dbcur->index_name?x->dbcur->index_name(x->dbcur_user,i,name,sizeof name):0;
        xb_interp_output(ip,"\r\nRebuilding index - ",21);
        if(n>0 && (uint32_t)n<sizeof name) {
            ibase_pal_t *pal=xb_interp_pal(ip);
            int drive=pal->curdrive?pal->curdrive(pal):-1;
            char prefix[2]={(char)drive,':'};
            if(drive>0 && name[1]!=':')xb_interp_output(ip,prefix,2);
            xb_interp_output(ip,name,(uint32_t)n);
        }
        d_talk_progress(ip,records,"indexed","indexed");
    }
}
static IBASE_OVL_TEXT(file) int m_pack(xb_interp *ip, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    int area = wa_selected(env);
    dbf_table *tbl = wa_table(env, area);
    uint32_t new_nrec,old_recno=wa_recno(env,area);
    int rc,i,nidx=wa_index_count(env,area),failure=0;
    int old_eof=wa_eof(env,area),old_bof=wa_bof(env,area);
    dbf_flush_tx table_tx;
    ndx_rebuild_tx pending[NDX_PER_AREA];

    if (!tbl) { if (ec) *ec = 0; return -INTERP_ERR_SYNTAX; }
    rc = dbf_pack(tbl);
    if (rc != DBF_OK) {
        if (rc == -DBF_ERR_IO) { if (ec) *ec = M_MSG_READONLY; }
        else { if (ec) *ec = rc==-DBF_ERR_NOMEM?43:1001; }
        return -INTERP_ERR_EVAL;
    }
    rc = dbf_flush_begin(tbl,&table_tx);
    if (rc != DBF_OK) { m_reject_records(env,area,old_recno); if (ec) *ec = m_write_error(rc); return -INTERP_ERR_EVAL; }
    new_nrec = dbf_nrec(tbl);
    for(i=0;i<nidx;i++)pending[i].file.pal=0;

    /* Refresh the work area's nrec + record cache BEFORE reindexing: the
     * get_key callback below drives wa_goto over the FULL packed range
     * 1..new_nrec, which wa_goto bounds-checks against the area's (still
     * stale, pre-refresh) nrec. */
    (void)wa_refresh(env, area, 1u);

    /* PACK renumbers survivors -- a per-deleted-recno ndx_delete_key is
     * INSUFFICIENT (every surviving entry would still carry its OLD recno).
     * FULLY REINDEX every open .ndx from the freshly-packed table, matching
     * III+ "rebuilds/adjusts all open index files" on PACK. Ref:
     * ../dbase3-decomp/specs/commands/data-definition-and-manipulation.md
     * sec.10 [ASSIST.HLP:120]. initech-x87g. */
    {
        for (i = 0; i < nidx; i++) {
            ndx_index *ix = wa_index(env, area, i);
            m_pack_kp_ctx kctx;

            if (!ix) continue;

            kctx.ip       = ip;
            kctx.env      = env;
            kctx.area     = area;
            kctx.key_expr = ndx_key_expr(ix);
            kctx.key_type = ndx_key_type(ix);
            kctx.failed   = 0;
            kctx.ec       = 0;

            rc = ndx_rebuild_begin(ix, new_nrec, m_pack_get_key, &kctx,&pending[i]);
            if (rc != NDX_OK) {
                pending[i].file.pal=0; /* begin restores its own failed file */
                failure=kctx.ec?kctx.ec:rc==-NDX_ERR_IO?1001:rc==-NDX_ERR_OOM?43:114;
                goto restore;
            }
        }
    }

    /* PACK rewinds to record 1 (data-definition sec 10). The reindex loop
     * above (get_key) walked the cursor across every packed record; restore
     * the documented end position + drop the now-stale materialised nav
     * sequence. */
    (void)wa_refresh(env, area, 1u);
    (void)wa_nav_reset(area);
    /* Keep all predecessors through the last fallible navigation check.
     * Policy: operator preservation ruling; initech-6sqtx. */
    if(wa_nav_index_top(env,area)!=NAV_OK ||
       (new_nrec && wa_goto(env,area,1u)!=WA_OK)){
        failure=29;goto restore;
    }
    /* Genuine III+ 1.1 leaves a PACK under a controlling index at EOF
     * (RECNO() = RECCOUNT()+1, SKIP -1 reaches the last key); with SET
     * ORDER TO 0 or no index, at record 1 (tests/native/capacity CAP.REF
     * line I; initech-2cebk PK capture P1/P3/P4). */
    if(new_nrec && wa_master_order(env,area)>0 &&
       (wa_nav_go_bottom(env,area)!=NAV_OK || wa_nav_skip(env,area,1)!=NAV_OK)){
        failure=29;goto restore;
    }
    for(i=0;i<nidx;i++)if(pending[i].file.pal)ibase_file_accept(&pending[i].file);
    ibase_file_accept(&table_tx.file);
    m_talk_count(ip,new_nrec,"copied");
    d_talk_rebuild(ip,nidx,new_nrec);
    if (ec) *ec = 0;
    return INTERP_OK;
restore:
    for(i=nidx;i-->0;)if(pending[i].file.pal)
        (void)ndx_rebuild_restore(wa_index(env,area,i),&pending[i]);
    (void)dbf_flush_restore(tbl,&table_tx);
    (void)wa_refresh(env,area,old_recno);
    (void)wa_nav_reset(area);
    wa_nav_set_eof(env,area,old_eof);wa_nav_set_bof(env,area,old_bof);
    if(ec)*ec=failure;
    return -INTERP_ERR_EVAL;
}

/* Ref: Ashton-Tate Using dBase III Plus.pdf U5-284 (ZAP prompt) and
 * U5-257 (SAFETY defaults ON). Real III+ 1.1 forms-f33-zap-ask: the question
 * takes its own line below the command, names the table as DBF() does
 * ("Zap C:parts.dbf? (Y/N) "), and one key answers it: Y or y prints Yes,
 * any other key (x, Enter, Esc) prints No; the next dot prompt follows on
 * its own line. A redirected (not console) answer is read as one line of
 * the same cooked input as the REPL; empty/error/EOF there is No. */
static IBASE_OVL_TEXT(file) int m_confirm_file(xb_interp *ip,const char *verb,const dbf_table *tbl)
{
    ibase_pal_t *pal=xb_interp_pal(ip);
    xb_ctx *x=xb_interp_ctx(ip);
    char answer[272];const char *s;uint32_t len;int n=-1;int32_t key;
    if (!set_get_safety(ip)) return 1;
    pal->conout(pal,"\r\n",2u);
    pal->conout(pal,verb,rt_strlen(verb));pal->conout(pal," ",1u);
    if (x->dbcur && x->dbcur->dbf_name) n=x->dbcur->dbf_name(x->dbcur_user,answer,sizeof answer);
    if (n>0 && (uint32_t)n<sizeof answer) pal->conout(pal,answer,(uint32_t)n);
    else pal->conout(pal,dbf_name(tbl),rt_strlen(dbf_name(tbl)));
    pal->conout(pal,"? (Y/N) ",8u);
    if (pal_console_attached(pal) && pal->conin_char) {
        key=pal->conin_char(pal);
        if (key==0) (void)pal->conin_char(pal);
        if (key=='Y' || key=='y') { pal->conout(pal,"Yes",3u);return 1; }
        pal->conout(pal,"No",2u);return 0;
    }
    if (!pal->conin_line || pal->conin_line(pal,answer,sizeof answer)<0) {
        pal->conout(pal,"\n",1u);return 0;
    }
    pal->conout(pal,"\n",1u);
    s=m_skip_ws(answer);len=rt_strlen(s);
    while(len && (s[len-1]==' ' || s[len-1]=='\t'))len--;
    return len==1u && (s[0]=='Y' || s[0]=='y');
}

static IBASE_OVL_TEXT(file) int m_zap(xb_interp *ip, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    int area = wa_selected(env);
    dbf_table *tbl = wa_table(env, area);
    uint32_t old_recno=wa_recno(env,area);
    int rc,i,nidx=wa_index_count(env,area),failure=0;
    int old_eof=wa_eof(env,area),old_bof=wa_bof(env,area);
    dbf_flush_tx table_tx;
    ndx_rebuild_tx pending[NDX_PER_AREA];

    if (!tbl) { if (ec) *ec = 0; return -INTERP_ERR_SYNTAX; }
    if (!m_confirm_file(ip,"Zap",tbl)) { if(ec)*ec=0;return INTERP_OK; }
    rc = dbf_zap(tbl);
    if (rc != DBF_OK) {
        if (rc == -DBF_ERR_IO) { if (ec) *ec = M_MSG_READONLY; }
        else { if (ec) *ec = 0; }
        return -INTERP_ERR_EVAL;
    }
    /* ZAP empties every open index file. Ref: dbase3-decomp specs/commands/
     * data-definition-and-manipulation.md sec.11, HELP.DBS:1206 ("equivalent
     * to DELETE ALL followed by PACK", "empties all open index files"), and
     * genuine III+ capture tests/conformance C37 (SEEK of a zapped key is
     * .F.). Stage the table and each emptied index, and accept none of them
     * until all are staged, so a failed ZAP retains every predecessor. */
    rc = dbf_flush_begin(tbl,&table_tx);
    if (rc != DBF_OK) { m_reject_records(env,area,old_recno); if (ec) *ec = m_write_error(rc); return -INTERP_ERR_EVAL; }
    for(i=0;i<nidx;i++)pending[i].file.pal=0;
    (void)wa_refresh(env, area, 0u);   /* empty -> EOF */
    for (i = 0; i < nidx; i++) {
        ndx_index *ix = wa_index(env, area, i);
        m_pack_kp_ctx kctx;
        if (!ix) continue;
        kctx.ip       = ip;
        kctx.env      = env;
        kctx.area     = area;
        kctx.key_expr = ndx_key_expr(ix);
        kctx.key_type = ndx_key_type(ix);
        kctx.failed   = 0;
        kctx.ec       = 0;
        rc = ndx_rebuild_begin(ix, 0u, m_pack_get_key, &kctx,&pending[i]);
        if (rc != NDX_OK) {
            pending[i].file.pal=0; /* begin restores its own failed file */
            failure=kctx.ec?kctx.ec:rc==-NDX_ERR_IO?1001:rc==-NDX_ERR_OOM?43:114;
            goto restore;
        }
    }
    (void)wa_refresh(env, area, 0u);
    (void)wa_nav_reset(area);
    if(wa_nav_index_top(env,area)!=NAV_OK){ failure=29;goto restore; }
    for(i=0;i<nidx;i++)if(pending[i].file.pal)ibase_file_accept(&pending[i].file);
    ibase_file_accept(&table_tx.file);
    if (ec) *ec = 0;
    return INTERP_OK;
restore:
    for(i=nidx;i-->0;)if(pending[i].file.pal)
        (void)ndx_rebuild_restore(wa_index(env,area,i),&pending[i]);
    (void)dbf_flush_restore(tbl,&table_tx);
    (void)wa_refresh(env,area,old_recno);
    (void)wa_nav_reset(area);
    wa_nav_set_eof(env,area,old_eof);wa_nav_set_bof(env,area,old_bof);
    if(ec)*ec=failure;
    return -INTERP_ERR_EVAL;
}

/* ===================================================================== */
/* The command hook (the S5.5 module entry point)                         */
/* ===================================================================== */

/*
 * mutate_cmd_hook: an xb_cmd_hook (interp.h). Dispatches the mutation verbs;
 * returns CMD_UNKNOWN for anything else so the chain can try the next module.
 */

/* DML-04/05, Using III+ U5-131/132/172. Command adapters retain
 * NDX's independent codec and evaluate keys through the same resolver as SEEK. */
static IBASE_OVL_TEXT(file) int d_fail(int *ec,int code) { if(ec)*ec=code;return -INTERP_ERR_EVAL; }
/* SET TALK lines of INDEX, SORT and TOTAL: DBASE.OVL "   00% indexed",
 * "  100% indexed     ", " Records indexed" (and Sorted), " Record(s)
 * totalled", " Records generated". Genuine III+ 1.1 writes each after a
 * CR LF, the 100% line over the 00% one (audit-captures/initech-z4ou4). */
static IBASE_OVL_TEXT(file) void d_talk_count(xb_interp *ip,uint32_t count,const char *text)
{
    char number[12];
    xb_interp_output(ip,"\r\n",2);
    dec_format((double)count,7,0,number);
    xb_interp_output(ip,number,7);
    xb_interp_output(ip,text,rt_strlen(text));
}
static IBASE_OVL_TEXT(file) void d_talk_progress(xb_interp *ip,uint32_t count,const char *verb,const char *done)
{
    char number[12];
    if(!set_get_talk(ip))return;
    xb_interp_output(ip,"\r\n   00% ",9);
    xb_interp_output(ip,verb,rt_strlen(verb));
    xb_interp_output(ip,"\r  100% ",8);
    xb_interp_output(ip,verb,rt_strlen(verb));
    xb_interp_output(ip,"     ",5);
    dec_format((double)count,7,0,number);
    xb_interp_output(ip,number,7);
    xb_interp_output(ip," Records ",9);
    xb_interp_output(ip,done,rt_strlen(done));
}
static IBASE_OVL_TEXT(file) const char *d_kw(const char *s,const char *kw)
{
    char quote=0;
    for(const char *p=s;*p;p++) {
        if(quote) { if(*p==quote)quote=0;continue; }
        if(*p=='\'' || *p=='"' || *p=='[') {quote=*p=='['?']':*p;continue;}
        if((p==s || m_isspace(p[-1])) && m_match_kw(p,kw))return p;
    }
    return 0;
}
static IBASE_OVL_TEXT(file) int d_word(const char **p,char *out,unsigned cap)
{
    unsigned n=0;const char *s=m_skip_ws(*p);char quote=0;
    if(*s=='\'' || *s=='"') quote=*s++;
    while(*s && (quote?*s!=quote:!m_isspace(*s))) {
        if(n+1>=cap) return 0;
        out[n++]=*s++;
    }
    if(quote) { if(*s!=quote)return 0;s++; }
    out[n]=0;*p=m_skip_ws(s);return n!=0;
}
/* Ask for a name the command left out: the answer's first word. 0 cancels. */
static IBASE_OVL_TEXT(file) int d_ask(xb_interp *ip,const char *prompt,char *name,unsigned cap)
{
    char answer[255];const char *p=answer;
    return xb_interp_ask(ip,prompt,answer,sizeof answer)>0 && d_word(&p,name,cap);
}
static IBASE_OVL_TEXT(file) int d_name(char *name,unsigned cap,const char *ext)
{
    unsigned i,n=rt_strlen(name);int dot=0;
    for(i=0;i<n;i++) { name[i]=m_up1(name[i]);if(name[i]=='.')dot=1; }
    if(!dot) { if(n+rt_strlen(ext)>=cap)return 0;rt_memcpy(name+n,ext,rt_strlen(ext)+1); }
    return 1;
}
/* Preserve the supplied display spelling before normalizing the I/O name.
 * Ref: III+ ndx/GOLD.OUT: bare -> C:bare.ndx; MiXeD.nDx -> C:MiXeD.nDx. */
static int d_index_name(char *name, char *display, unsigned cap, int *defaulted)
{
    unsigned i, n = rt_strlen(name), dot = n;
    for (i = 0; i < n; i++) {
        if (name[i] == '/' || name[i] == '\\' || name[i] == ':') dot = n;
        else if (name[i] == '.' && dot == n) dot = i;
    }
    *defaulted = dot == n;
    if (*defaulted) {
        if (n + 5u > cap) return 0;
        rt_memcpy(name + n, ".NDX", 5u);
    }
    rt_memcpy(display, name, rt_strlen(name) + 1u);
    ndx_io_name(name);
    return 1;
}
/* Existing destinations stay intact under SAFETY until an independently
 * minted overwrite-prompt extension is available. No guessed prompt bytes. */
static IBASE_OVL_TEXT(file) int d_destination(xb_interp *ip,const char *name,int *ec)
{
    ibase_pal_t *p=xb_interp_pal(ip);pal_fd fd;
    wa_env *env=xb_interp_env(ip);
    if(wa_output_is_open(env,name))return d_fail(ec,3);
    fd=p->open(p,name,PAL_RD);
    if(fd>=0) { if(p->close(p,fd))return d_fail(ec,29);if(set_get_safety(ip))return d_fail(ec,7); }
    else if(fd!=-PAL_ENOENT)return d_fail(ec,29);
    return 0;
}
typedef struct { xb_interp *ip;const char *expr;uint16_t type;int ec; } d_key_ctx;
static IBASE_OVL_TEXT(file) int d_key(void *user,uint32_t rec,uint8_t *key,uint16_t len)
{
    d_key_ctx *c=user;wa_env *e=xb_interp_env(c->ip);
    /* REINDEX reads physical records without consulting the old sequence it
     * is repairing. Real III+ conformance C21 removes an indexed DBF row. */
    if(wa_goto(e,wa_selected(e),rec)!=WA_OK)return -1;
    return m_encode_key(c->ip,c->expr,c->type,len,key,&c->ec);
}
/* INDEX key width (initech-qvpw). Real III+ fixes a character key's width
 * from the expression itself, never from the record it stands on: a field
 * gives its width, TRIM/RTRIM/LTRIM/UPPER/LOWER keep their argument's,
 * SUBSTR/LEFT/RIGHT/STR/SPACE take their literal length (SUBSTR without one
 * keeps the argument's, STR without one gives 1), REPLICATE and TRANSFORM
 * give 10, CHR 1, DTOC 8, and + or - adds (screen-mint data-d06-keywidth
 * W01-W24, data-d02-indexgeom: an empty table and EOF give the same
 * widths). Anything else is measured on the current record as before;
 * those shapes are uncaptured. Returns -2 for a non-character node and -1
 * when the expression cannot be measured. */
#define D_KW_TOKS 128
#define D_KW_NODES 128
static IBASE_OVL_TEXT(file) int d_kw_name(const xb_node *n,const char *want)
{
    unsigned i,l=rt_strlen(want);
    if(n->u.str.len!=l)return 0;
    for(i=0;i<l;i++)if(m_up1(n->u.str.p[i])!=want[i])return 0;
    return 1;
}
static IBASE_OVL_TEXT(file) int d_kw_eval(xb_interp *ip,const xb_node *pool,int32_t n,xb_val *v)
{
    int ec=0;
    return xb_eval(pool,n,xb_interp_ctx(ip),v,&ec);
}
static IBASE_OVL_TEXT(file) int d_kw_num(xb_interp *ip,const xb_node *pool,int32_t n)
{
    xb_val v;
    if(n<0)return -1;
    if(pool[n].type==XBN_LIT_N)return pool[n].u.num<0?0:(int)pool[n].u.num;
    if(d_kw_eval(ip,pool,n,&v) || v.t!=XB_N)return -1;
    return v.u.n<0?0:(int)v.u.n;
}
static IBASE_OVL_TEXT(file) int d_kw_node(xb_interp *ip,const xb_node *pool,int32_t n,int depth)
{
    const xb_node *x;xb_val v;
    if(n<0 || depth>32)return -1;
    x=&pool[n];
    switch(x->type){
    case XBN_LIT_C: return x->u.str.len;
    case XBN_LIT_N: case XBN_LIT_L: case XBN_UNOP: return -2;
    case XBN_IDENT: {
        dbf_table *t=wa_table(xb_interp_env(ip),wa_selected(xb_interp_env(ip)));
        for(int i=0;t && i<dbf_nfields(t);i++){
            const dbf_field_t *f=dbf_field(t,i);const char *fn=f->name;unsigned k;
            for(k=0;k<x->u.str.len && fn[k] && m_up1(x->u.str.p[k])==fn[k];k++);
            if(k==x->u.str.len && !fn[k])return f->type=='C'?f->field_len:(f->type=='M'?-1:-2);
        }
        break;
    }
    case XBN_BINOP:
        if(x->op==XBT_PLUS || x->op==XBT_MINUS){
            int a=d_kw_node(ip,pool,x->kid[0],depth+1),b=d_kw_node(ip,pool,x->kid[1],depth+1);
            if(a==-2 || b==-2)return -2;
            if(a<0 || b<0)return -1;
            return a+b;
        }
        return -2;
    case XBN_CALL: {
        int32_t arg[XB_FN_MAX_ARGS]={-1,-1,-1,-1};int na=0;
        for(int32_t a=x->kid[0];a>=0 && na<XB_FN_MAX_ARGS;a=pool[a].kid[1])arg[na++]=pool[a].kid[0];
        if(d_kw_name(x,"UPPER") || d_kw_name(x,"LOWER") || d_kw_name(x,"TRIM") ||
           d_kw_name(x,"RTRIM") || d_kw_name(x,"LTRIM"))return na==1?d_kw_node(ip,pool,arg[0],depth+1):-1;
        if(d_kw_name(x,"SUBSTR"))return na==3?d_kw_num(ip,pool,arg[2]):na==2?d_kw_node(ip,pool,arg[0],depth+1):-1;
        if(d_kw_name(x,"LEFT") || d_kw_name(x,"RIGHT"))return na==2?d_kw_num(ip,pool,arg[1]):-1;
        if(d_kw_name(x,"STR"))return na==1?1:na>=2?d_kw_num(ip,pool,arg[1]):-1;
        if(d_kw_name(x,"SPACE"))return na==1?d_kw_num(ip,pool,arg[0]):-1;
        if(d_kw_name(x,"REPLICATE") || d_kw_name(x,"TRANSFORM"))return 10;
        if(d_kw_name(x,"CHR"))return 1;
        if(d_kw_name(x,"DTOC"))return 8;
        break;
    }
    default: break;
    }
    if(d_kw_eval(ip,pool,n,&v))return -1;
    return v.t==XB_C?(int)v.u.c.len:-2;
}
static IBASE_OVL_TEXT(file) int d_key_width(xb_interp *ip,const char *expr)
{
    xb_token toks[D_KW_TOKS];xb_node pool[D_KW_NODES];int ec=0,ntok,root;
    ntok=xb_lex(expr,rt_strlen(expr),toks,D_KW_TOKS,&ec);
    if(ntok<0)return -1;
    root=xb_parse(toks,(uint32_t)ntok,pool,D_KW_NODES,&ec);
    if(root<0)return -1;
    return d_kw_node(ip,pool,root,0);
}
static IBASE_OVL_TEXT(file) int d_index(xb_interp *ip,const char *args,int rebuild,int *ec)
{
    wa_env *env=xb_interp_env(ip);ibase_pal_t *pal=xb_interp_pal(ip);
    int area=wa_selected(env),rc;dbf_table *t=wa_table(env,area);
    uint32_t keep=wa_recno(env,area),count=t?dbf_nrec(t):0;
    int previous_eof=wa_eof(env,area),previous_bof=wa_bof(env,area);
    d_key_ctx ctx={ip,0,0,0};
    if(!t)return rebuild ? INTERP_OK : d_fail(ec,52);    /* cmd-o13-nodb2 */
    if(rebuild) {
        ndx_rebuild_tx pending[NDX_PER_AREA];int done=0;
        if(*m_skip_ws(args))return d_fail(ec,10);
        for(int i=0;i<wa_index_count(env,area);i++) {
            ndx_index *ix=wa_index(env,area,i);ctx.expr=ndx_key_expr(ix);ctx.type=ndx_key_type(ix);
            rc=ndx_rebuild_begin(ix,count,d_key,&ctx,&pending[done]);
            if(rc)goto rebuild_failed;
            done++;
        }
        wa_nav_reset(area);rc=wa_nav_index_top(env,area);
        if(rc)goto rebuild_failed;
        for(int i=0;i<done;i++)ibase_file_accept(&pending[i].file);
        d_talk_rebuild(ip,done,count);
        return INTERP_OK;
rebuild_failed:
        while(done-- >0)(void)ndx_rebuild_restore(wa_index(env,area,done),&pending[done]);
        wa_nav_reset(area);
        if(keep>count)wa_nav_missing(env,area,keep);else (void)wa_goto(env,area,keep);
        wa_nav_set_eof(env,area,previous_eof);wa_nav_set_bof(env,area,previous_bof);
        return d_fail(ec,ctx.ec?ctx.ec:114);
    } else {
        const char *p=m_skip_ws(args),*to;char asked[255],whole[255]="",expr[255],stored[255],name[128],display[128];xb_val v;ndx_index *ix=0;
        ibase_file_write tx;int attached=0,previous_master=wa_master_order(env,area),failure=114;
        unsigned n,raw;int defaulted, unique=0, width, k=m_match_kw(p,"ON");
        /* The expression or the file left out is asked for, the expression
         * tried first (cmd-p01-bare, cmd-p03-index). */
        if(k) {
            p=m_skip_ws(p+k);to=d_kw(p,"TO");
            raw=to?(unsigned)(to-p):rt_strlen(p);
        } else {
            to=m_match_kw(p,"TO")?p:0;
            if(*p && !to)return d_fail(ec,10);
            rc=xb_interp_ask(ip,"Enter index expression: ",asked,sizeof asked);
            if(rc==-PAL_EESC)return xb_interp_line_escape(ip);
            if(rc<=0)return INTERP_OK;
            /* What follows a complete expression is the file (cmd-p06-esc). */
            rt_memcpy(whole,asked,(unsigned)rc+1u);
            for(raw=(unsigned)rc;(rc=xb_interp_eval(ip,asked,&v,ec))!=0 && ec && *ec==36 && raw>1u;)
                asked[--raw]=0;
            if(rc) {
                extern void wa_close_indexes(wa_env *,int);
                /* III+ has closed the area's indexes by then (cmd-p03-index: SEEK, TOTAL). */
                wa_close_indexes(env,area);wa_nav_reset(area);
                return ec?xb_interp_say(ip,*ec):rc;
            }
            p=asked;
        }
        n=raw;while(n && m_isspace(p[n-1]))n--;
        if(!n || n>220)return d_fail(ec,10);
        rt_memcpy(expr,p,n);expr[n]=0;
        /* The header keeps the text as typed up to TO, with its blank: real
         * III+ stores 'FC ' for INDEX ON FC TO (forms-f13a, initech-5s3t4). */
        rt_memcpy(stored,p,raw);stored[raw]=0;
        p=to?m_skip_ws(to+2):k?"":m_skip_ws(whole+raw);
        if(k && !*p && (rc=xb_interp_eval(ip,expr,&v,ec))!=0)return rc;
        if(!*p) {
            if(!d_ask(ip,"Enter destination index file: ",name,sizeof name))return INTERP_OK;
        } else if(!d_word(&p,name,sizeof name))return d_fail(ec,10);
        /* Optional UNIQUE keyword; SET UNIQUE ON implies it (real III+ uniquerebuild). */
        {const set_state *ss=set_get_state(ip);unique=ss && ss->unique;}
        if(m_match_kw(p,"UNIQUE")>0) {unique=1;p=m_skip_ws(p+6);}
        if(*p || !d_index_name(name,display,sizeof name,&defaulted))return d_fail(ec,10);
        if(wa_index_count(env,area)>=NDX_PER_AREA)return d_fail(ec,28);
        if(d_destination(ip,name,ec))return -INTERP_ERR_EVAL;
        /* At EOF (e.g. after LIST) a character field evaluates empty, which has no
         * key width; measure on record 1 (set-mint/unique: INDEX after LIST). */
        if(count && wa_eof(env,area))wa_nav_goto(env,area,1);
        rc=xb_interp_eval(ip,expr,&v,ec);if(rc)return rc;
        ctx.expr=expr;ctx.type=v.t==XB_C?0:1;
        if(v.t!=XB_C && v.t!=XB_N && v.t!=XB_D)return d_fail(ec,9);
        width=8;
        if(v.t==XB_C){
            width=d_key_width(ip,expr);
            if(width<0)width=(int)v.u.c.len;
            /* #23 before any file exists (data-d06 W20: no W20.NDX). */
            if(width>100){wa_nav_goto(env,area,keep);return d_fail(ec,23);}
        }
        rc=ndx_build_begin(pal,name,ctx.type,(uint16_t)width,stored,count,d_key,&ctx,unique,&tx);
        if(rc) { wa_nav_goto(env,area,keep);return d_fail(ec,ctx.ec?ctx.ec:29); }
        rc=ndx_open_rw(pal,name,&ix);
        if(rc)goto index_failed;
        ndx_set_name_defaulted(ix,defaulted);
        if(ndx_set_display_name(ix,display)!=NDX_OK)goto index_failed;
        if(wa_attach_index(env,area,ix)!=WA_OK){failure=28;goto index_failed;}
        attached=1;
        wa_nav_reset(area);rc=wa_nav_index_top(env,area);
        if(rc)goto index_failed;
        ibase_file_accept(&tx);
        d_talk_progress(ip,count,"indexed","indexed");
        return INTERP_OK;
index_failed:
        if(attached)wa_detach_index(env,area,ix,previous_master);
        if(ix)ndx_close(ix);
        (void)ibase_file_restore(&tx);
        wa_nav_reset(area);
        if(keep>count)wa_nav_missing(env,area,keep);else (void)wa_goto(env,area,keep);
        wa_nav_set_eof(env,area,previous_eof);wa_nav_set_bof(env,area,previous_bof);
        return d_fail(ec,failure);
    }
}

/* SORT/TOTAL: Using III+ U5-269/270/276; real DML-06 tie order and
 * DML-07 consecutive groups (non-numeric fields come from the first row). */
/* `from`, when given, names each output field's source field and leaves
 * memo fields out: genuine III+ TOTAL of TRAVEL writes PLANS.DBF with every
 * field but NOTES (audit-captures/initech-z4ou4; initech-mpf1f). SORT
 * keeps them (cmd-p08-sort). */
static IBASE_OVL_TEXT(file) int d_schema(dbf_table *t,dbf_field_spec *s,int *from,int *ec)
{
    int n=dbf_nfields(t),k=0;
    if(n>128)return d_fail(ec,43);
    for(int i=0;i<n;i++) {
        const dbf_field_t *f=dbf_field(t,i);
        if(f->type=='M' && from)continue;
        s[k].name=f->name;s[k].type=f->type;s[k].field_len=f->field_len;s[k].dec=f->dec_count;
        if(from)from[k]=i;
        k++;
    }
    if(!k)return d_fail(ec,34);
    return k;
}
static IBASE_OVL_TEXT(file) int d_field(dbf_table *t,const char *name)
{ for(int i=0;i<dbf_nfields(t);i++)if(m_ci_eq(name,dbf_field(t,i)->name))return i;return -1; }
/* SORT keys: Using III+ U5-269 and review captures scope-sort and
 * relation-sort. A comma list of fields, each with one optional slash and
 * the letters A (ascending), D (descending) and C (case ignored), as /D,
 * /C or /AC. A second slash (CODE/A/C) is a syntax error in III+ too. Each
 * row holds its record number and its key values at fixed offsets. */
#define D_SORT_KEYS 10
typedef struct {int field;uint8_t descending,caseless,character;uint32_t offset,width;} d_sort_key;
/* `falling` is the order of a field without /A or /D; *stop is where the
 * reading ended, for the mark under a mistake. */
static IBASE_OVL_TEXT(file) int d_sort_keys(dbf_table *src,const char *p,int falling,d_sort_key *keys,
                                            int *nkeys,uint32_t *stride,const char **stop,int *ec)
{
    int n=0;uint32_t offset=(uint32_t)sizeof(uint32_t);
    for(;;) {
        char field[32];unsigned len=0;int fi,ascending=0,descending=0,caseless=0;
        const dbf_field_t *f;
        p=m_skip_ws(p);
        while(*p && *p!=',' && *p!='/' && !m_isspace(*p)) {
            if(len+1>=sizeof field)return d_fail(ec,10);
            field[len++]=*p++;
        }
        field[len]=0;*stop=p;
        if(!len || n>=D_SORT_KEYS)return d_fail(ec,10);
        p=m_skip_ws(p);
        if(*p=='/') {
            for(p++;*p && *p!=',' && !m_isspace(*p);p++) {
                char letter=m_up1(*p);
                if(letter=='A')ascending++;
                else if(letter=='D')descending++;
                else if(letter=='C')caseless++;
                else return d_fail(ec,10);
            }
            if(ascending+descending>1 || caseless>1 || ascending+descending+caseless==0)
                return d_fail(ec,10);
            p=m_skip_ws(p);
        }
        fi=d_field(src,field);if(fi<0)return d_fail(ec,48);
        f=dbf_field(src,fi);
        if(f->type=='M' || f->type=='L')return d_fail(ec,9);
        keys[n].field=fi;keys[n].descending=(uint8_t)(descending || (falling && !ascending));
        keys[n].caseless=(uint8_t)caseless;keys[n].character=f->type=='C';
        keys[n].width=keys[n].character?f->field_len:(uint32_t)sizeof(double);
        if(keys[n].width>100)return d_fail(ec,23);
        keys[n].offset=offset;offset+=keys[n].width;n++;
        if(*p==',') {p++;continue;}
        *stop=p;
        if(*p)return d_fail(ec,10);
        break;
    }
    *nkeys=n;*stride=(offset+7u)&~7u;
    return 0;
}
static IBASE_OVL_TEXT(file) int d_sort_cmp(const d_sort_key *keys,int nkeys,
                                           const uint8_t *a,const uint8_t *b)
{
    for(int k=0;k<nkeys;k++) {
        const uint8_t *x=a+keys[k].offset,*y=b+keys[k].offset;int cmp=0;
        if(keys[k].character) {
            for(uint32_t i=0;!cmp && i<keys[k].width;i++) {
                uint8_t cx=x[i],cy=y[i];
                if(keys[k].caseless) {cx=(uint8_t)m_up1((char)cx);cy=(uint8_t)m_up1((char)cy);}
                cmp=(cx>cy)-(cx<cy);
            }
        } else {
            double dx,dy;rt_memcpy(&dx,x,sizeof dx);rt_memcpy(&dy,y,sizeof dy);
            cmp=(dx>dy)-(dx<dy);
        }
        if(cmp)return keys[k].descending?-cmp:cmp;
    }
    return 0;
}
/* Genuine III+ 1.1 does not keep tied keys in source order (audit-captures/
 * initech-5bpat). It fills a buffer of 64,000 bytes with whole records, at
 * most 901 of them (measured on records of 9 to 4,000 bytes), quicksorts it
 * around the middle row, leaves parts of nine rows or fewer to an insertion
 * sort, and merges the runs, the earlier run first. */
#define D_SORT_BUFFER 64000u
#define D_SORT_ROWS 901u
static IBASE_OVL_TEXT(file) void d_sort_run(const d_sort_key *keys,int nkeys,
                                            uint8_t *rows,uint32_t n,uint32_t stride)
{
    struct {uint32_t lo,hi;} part[32];
    uint8_t hold[4+D_SORT_KEYS*100+8];
    uint32_t lo=0,hi=n-1u;int depth=0;
#define ROW(i) (rows+(i)*stride)
#define MOVE(to,from) rt_memcpy(ROW(to),ROW(from),stride)
    for(;;) {
        while(hi-lo>=9u) {
            uint32_t i=lo,j=hi,mid=lo+(hi-lo)/2u;
            rt_memcpy(hold,ROW(mid),stride);
            if(mid!=lo)MOVE(mid,lo);
            while(i<j) {
                while(i<j && d_sort_cmp(keys,nkeys,ROW(j),hold)>=0)j--;
                if(i<j) {MOVE(i,j);i++;}
                while(i<j && d_sort_cmp(keys,nkeys,ROW(i),hold)<=0)i++;
                if(i<j) {MOVE(j,i);j--;}
            }
            rt_memcpy(ROW(i),hold,stride);
            /* The larger part waits, so 32 levels always suffice. */
            if(i-lo>hi-i) {
                part[depth].lo=lo;part[depth++].hi=i-1u;lo=i+1u;
                if(lo>hi)break;
            } else {
                if(i<hi) {part[depth].lo=i+1u;part[depth++].hi=hi;}
                if(i==lo) {lo=hi+1u;break;}
                hi=i-1u;
            }
        }
        for(uint32_t i=lo+1u;i<=hi && lo<=hi;i++) {
            uint32_t j=i;
            rt_memcpy(hold,ROW(i),stride);
            while(j>lo && d_sort_cmp(keys,nkeys,ROW(j-1u),hold)>0) {MOVE(j,j-1u);j--;}
            rt_memcpy(ROW(j),hold,stride);
        }
        if(!depth)break;
        depth--;lo=part[depth].lo;hi=part[depth].hi;
    }
#undef MOVE
#undef ROW
}
/* Take the smallest first row of the runs, the earliest on a tie. The row
 * number is cleared once taken; record numbers start at one. */
static IBASE_OVL_TEXT(file) uint32_t d_sort_next(const d_sort_key *keys,int nkeys,uint8_t *rows,
                                                 uint32_t n,uint32_t run,uint32_t stride)
{
    uint8_t *best=0;uint32_t r=0,zero=0;
    for(uint32_t i=0;i<n;i+=run) {
        /* Rows are taken in order, so the untaken rest of a run is a tail. */
        uint32_t lo=i,hi=n-i<run?n:i+run;
        while(lo<hi) {
            uint32_t mid=lo+(hi-lo)/2u,taken;
            rt_memcpy(&taken,rows+mid*stride,sizeof taken);
            if(taken)hi=mid;else lo=mid+1u;
        }
        if(lo==n || lo==i+run)continue;
        if(!best || d_sort_cmp(keys,nkeys,rows+lo*stride,best)<0)best=rows+lo*stride;
    }
    if(best) {rt_memcpy(&r,best,sizeof r);rt_memcpy(best,&zero,sizeof zero);}
    return r;
}

/* ===================================================================== */
/* COUNT, SUM, AVERAGE (GOLDEN-MASTER item 5, operator 2026-12-06)        */
/* ===================================================================== */
/* Genuine dBASE III PLUS 1.1 on DOS 3.30 (audit-captures/initech-gm5-tally
 * and its README): clauses come in any order; the default scope is ALL and
 * a WHILE without a scope is REST; NEXT n leaves the pointer on its nth row.
 * REST and NEXT take the current record even when SET DELETED hides it, and
 * later rows only when visible. TALK prints "<n> records [summed|averaged]";
 * SUM and AVERAGE then print one heading (unless HEADING is OFF) and one row
 * of values, each column as wide as the larger of the expression's width
 * and its typed text, plus three for SUM, columns one blank apart. */
#define D_TALLY_MAX 32
/* Clause words: FOR, WHILE and the scope first, then the command's own. */
enum { D_CL_FOR, D_CL_WHILE, D_CL_ALL, D_CL_REST, D_CL_NEXT, D_CL_RECORD,
       D_CL_TO = 6, D_CL_FIELDS = 6, D_CL_SDF, D_CL_DELIMITED, D_CL_DIF, D_CL_SYLK, D_CL_WKS,
       D_CL_TYPE, D_CL_STRUCTURE, D_CL_MAX };
#define D_TALLY_KWS "FOR\0WHILE\0ALL\0REST\0NEXT\0RECORD\0TO\0"
#define D_COPY_KWS "FOR\0WHILE\0ALL\0REST\0NEXT\0RECORD\0FIELDS\0SDF\0DELIMITED\0DIF\0SYLK\0WKS\0TYPE\0STRUCTURE\0"
typedef struct { const char *at[D_CL_MAX], *end[D_CL_MAX]; const char *head, *head_end; int stray; } d_clause;
/* Past DELIMITED WITH <c>: the character is data even when it is a quote,
 * a bracket or a parenthesis (audit-captures/initech-5esqf). 0 elsewhere. */
static IBASE_OVL_TEXT(file) const char *d_past_delimiter(const char *p)
{
    int n=m_match_kw(p,"DELIMITED");
    if(!n)return 0;
    p=m_skip_ws(p+n);
    if(!(n=m_match_kw(p,"WITH")))return 0;
    p=m_skip_ws(p+n);
    return *p?p+1:0;
}
/* Split args at top-level clause keywords (outside literals and parentheses,
 * each preceded by a blank). Of two scopes, FORs or WHILEs the later counts
 * (audit-captures/initech-7drnp-scope), else the first; a clause's text runs
 * to the next keyword. A scope keyword (ALL..RECORD) owns only its count
 * (NEXT 5, RECORD 3); text after it is the head when the head is still empty
 * (SUM ALL N3), else stray. */
static IBASE_OVL_TEXT(file) void d_clauses(const char *args,const char *kws,d_clause *c)
{
    const char *s=m_skip_ws(args),*p=s,*orphan=0;char quote=0,prev=' ';int depth=0,last=-1;
    for(int i=0;i<D_CL_MAX;i++)c->at[i]=c->end[i]=0;
    c->head=s;c->head_end=0;c->stray=0;
    for(;;prev=*p,p++) {
        int len=0,k=-1;
        if(*p && rt_literal_byte(*p,&quote))continue;
        if(*p=='(')depth++;
        else if(*p==')' && depth)depth--;
        if(*p && (depth || !m_isspace(prev) || (k=rt_kw_word(p,kws,&len))<0 || (k>D_CL_RECORD && c->at[k])))continue;
        if(orphan) {
            if(m_skip_ws(orphan)<p) {
                if(c->head_end==c->head && c->head==s) { c->head=m_skip_ws(orphan);c->head_end=p; }
                else c->stray=1;
            }
            orphan=0;
        } else if(last>=0)c->end[last]=p;
        else c->head_end=p;
        if(!*p)break;
        if(k>=D_CL_ALL && k<=D_CL_RECORD)for(int i=D_CL_ALL;i<=D_CL_RECORD;i++)c->at[i]=0;
        c->at[k]=m_skip_ws(p+len);last=k;
        if(k>=D_CL_ALL && k<=D_CL_RECORD) {
            const char *e=c->at[k];
            if(k>=D_CL_NEXT)while(*e && !m_isspace(*e))e++;
            c->end[k]=e;orphan=e;last=-1;
        }
        { const char *past=d_past_delimiter(p);
          if(past)p=past-1;else p+=len-1; }
    }
}
/* TYPE is a word to be passed over, but only in front of a format's name. */
static IBASE_OVL_TEXT(file) int d_type_word(const d_clause *c)
{
    return !c->at[D_CL_TYPE] || (c->at[D_CL_TYPE]==c->end[D_CL_TYPE] &&
        rt_kw_word(c->at[D_CL_TYPE],"SDF\0DELIMITED\0DIF\0SYLK\0WKS\0",(int *)0)>=0);
}
/* A clause's text, trailing blanks dropped; *ok=0 when it does not fit. */
static IBASE_OVL_TEXT(file) int d_span(char *dst,const char *from,const char *to)
{ return rt_copy_span(dst,M_MAX_EXPR,from,to); }
static IBASE_OVL_TEXT(file) int d_ident(const char *s,unsigned n)
{
    if(!n || n>10)return 0;
    for(unsigned i=0;i<n;i++) {
        char c=m_up1(s[i]);
        if(!((c>='A'&&c<='Z')||c=='_'||(i&&c>='0'&&c<='9')))return 0;
    }
    return 1;
}
/* Walk the scope; call visit on each matching record. */

typedef int (*d_visit_fn)(xb_interp *ip,void *user,int match,int *ec);
static IBASE_OVL_TEXT(file) int d_walk(xb_interp *ip,const d_clause *c,d_visit_fn visit,void *user,int *ec)
{
    wa_env *env=xb_interp_env(ip);int area=wa_selected(env),rc,first=1;
    char forc[M_MAX_EXPR+1],whilec[M_MAX_EXPR+1];
    int has_for=0,has_while=0,kind=D_CL_ALL;uint32_t n=0,visited=0;
    if(c->at[D_CL_FOR] && (has_for=d_span(forc,c->at[D_CL_FOR],c->end[D_CL_FOR]))<=0)return d_fail(ec,has_for<0?18:10);
    if(c->at[D_CL_WHILE] && (has_while=d_span(whilec,c->at[D_CL_WHILE],c->end[D_CL_WHILE]))<=0)return d_fail(ec,has_while<0?18:10);
    if(has_for && (rc=m_check_cond(ip,forc,ec))!=INTERP_OK)return rc;
    if(has_while && (rc=m_check_cond(ip,whilec,ec))!=INTERP_OK)return rc;
    if(has_while)kind=D_CL_REST;
    for(int k=D_CL_ALL;k<=D_CL_RECORD;k++)if(c->at[k]) {
        const char *q=c->at[k];
        kind=k;
        if(k>=D_CL_NEXT) {
            xb_val v;char e[M_MAX_EXPR+1];
            if(d_span(e,q,c->end[k])<=0)return d_fail(ec,10);
            rc=xb_interp_eval(ip,e,&v,ec);if(rc!=INTERP_OK)return rc;
            if(v.t!=XB_N)return d_fail(ec,27);
            n=v.u.n<1.0?0u:(uint32_t)v.u.n;
        } else if(q!=c->end[k])return d_fail(ec,36);
        break;
    }
    if(kind==D_CL_RECORD) {
        if(!n || n>wa_nrec(env,area))return d_fail(ec,5);
        rc=wa_nav_goto(env,area,n);if(rc!=NAV_OK)return d_fail(ec,5);
        n=1;kind=D_CL_NEXT;
    } else if(kind==D_CL_ALL) {
        if(wa_nav_go_top(env,area)!=NAV_OK)return d_fail(ec,wa_view_error(env)?wa_view_error(env):29);
        first=0;
    }
    if(kind==D_CL_NEXT && !n)return INTERP_OK;
    while(!wa_eof(env,area)) {
        int t=1;
        if(!first) {
            rc=wa_visible(env,area);
            if(rc<0)return d_fail(ec,wa_view_error(env));
            if(!rc) { if(wa_nav_skip(env,area,1)!=NAV_OK)return d_fail(ec,wa_view_error(env));continue; }
        }
        first=0;visited++;
        if(has_while) { rc=xb_interp_cond(ip,whilec,&t,ec);if(rc!=INTERP_OK)return rc;if(!t)break; }
        if(has_for) { rc=xb_interp_cond(ip,forc,&t,ec);if(rc!=INTERP_OK)return rc; }
        if((rc=visit(ip,user,t,ec))!=INTERP_OK)return rc;
        if(kind==D_CL_NEXT && visited>=n)break;
        if(wa_nav_skip(env,area,1)!=NAV_OK)return d_fail(ec,wa_view_error(env));
    }
    return INTERP_OK;
}
#define D_TOTAL_KWS "FOR\0WHILE\0ALL\0REST\0NEXT\0RECORD\0TO\0ON\0FIELDS\0"
enum { D_CL_ON = 7, D_CL_TOTAL_FIELDS = 8, D_CL_ASC = 8, D_CL_DESC };

typedef struct {
    dbf_table *src, *out;
    xb_val row[128], group[128], put[128], key;
    char strings[4000];
    int from[128], nf, key_field, overflow;
    uint8_t sum[128];
    uint32_t totalled, generated;
} d_totalling;

static IBASE_OVL_TEXT(file) int d_total_emit(d_totalling *t,int *ec)
{
    int rc;
    for(int i=0;i<t->nf;i++) {
        t->put[i]=t->group[t->from[i]];
        if(t->sum[t->from[i]])t->overflow|=m_overflows(t->out,i,&t->put[i]);
    }
    rc=dbf_append_rec(t->out,t->put,0);
    if(rc)return d_fail(ec,rc==-DBF_ERR_NOMEM?43:29);
    t->generated++;
    return INTERP_OK;
}

static IBASE_OVL_TEXT(file) int d_total_row(xb_interp *ip,void *user,int match,int *ec)
{
    d_totalling *t=user;
    wa_env *env=xb_interp_env(ip);
    const xb_val *key=&t->row[t->key_field];
    int ns=dbf_nfields(t->src),rc;
    unsigned used=0;
    if(!match)return INTERP_OK;
    if(dbf_read_rec(t->src,wa_recno(env,wa_selected(env)),t->row,0))return d_fail(ec,29);
    if(!t->totalled || !xb_eq(&t->key,key)) {
        if(t->totalled && (rc=d_total_emit(t,ec))!=INTERP_OK)return rc;
        for(int i=0;i<ns;i++) {
            t->group[i]=t->row[i];
            if(t->row[i].t==XB_C) {
                unsigned n=t->row[i].u.c.len;
                if(n>sizeof t->strings-used)return d_fail(ec,43);
                rt_memcpy(t->strings+used,t->row[i].u.c.p,n);
                t->group[i].u.c.p=t->strings+used;
                used+=n;
            }
        }
        t->key=t->group[t->key_field];
    } else {
        for(int i=0;i<ns;i++)if(t->sum[i])t->group[i].u.n+=t->row[i].u.n;
    }
    t->totalled++;
    return INTERP_OK;
}

/* Return the field number for a plain name, leaving the diagnostic marker
 * at the next token, as in cmd-q01-total and cmd-q02-total-fields. */
static IBASE_OVL_TEXT(file) int d_total_field(dbf_table *src,const char **p,const char *end,int *ec)
{
    const char *s=*p;
    char name[11];
    int fi;
    while(*p<end && **p!=',' && **p!='(' && !m_isspace(**p))(*p)++;
    if(!d_ident(s,(unsigned)(*p-s)))return d_fail(ec,10);
    rt_memcpy(name,s,(unsigned)(*p-s));name[*p-s]=0;
    *p=m_skip_ws(*p);
    if(*p<end && **p!=',') {
        if(**p=='(')(*p)++;
        return d_fail(ec,10);
    }
    fi=d_field(src,name);
    return fi<0?d_fail(ec,12):fi;
}

/* TOTAL walks the source in its current order and groups consecutive equal
 * keys. FIELDS names the numbers to add, without projecting the output
 * schema. The other fields come from the group's first included record,
 * with memos omitted (cmd-q01-total to cmd-q03-total-scope). */
static IBASE_OVL_TEXT(file) int d_total(xb_interp *ip,const char *args,int *ec)
{
    static d_totalling t;
    wa_env *env=xb_interp_env(ip);
    ibase_pal_t *pal=xb_interp_pal(ip);
    dbf_field_spec schema[128];
    d_clause c;
    char name[128]="";
    const char *p,*end;
    int rc;
    t.src=wa_table(env,wa_selected(env));
    if(!t.src)return d_fail(ec,52);
    d_clauses(args,D_TOTAL_KWS,&c);
    if(c.stray || c.head!=c.head_end || !c.at[D_CL_ON])return d_fail(ec,10);
    p=c.at[D_CL_ON];end=c.end[D_CL_ON];
    rc=d_total_field(t.src,&p,end,ec);
    if(rc<0)goto bad_field;
    if(p<end) {rc=d_fail(ec,10);goto bad_field;}
    t.key_field=rc;
    if(dbf_field(t.src,rc)->type=='M' || dbf_field(t.src,rc)->type=='L') {
        rc=d_fail(ec,9);goto bad_field;
    }
    t.nf=d_schema(t.src,schema,t.from,ec);
    if(t.nf<0)return t.nf;
    rt_memset(t.sum,0,sizeof t.sum);
    if((p=c.at[D_CL_TOTAL_FIELDS])!=0) {
        end=c.end[D_CL_TOTAL_FIELDS];
        for(;;) {
            rc=d_total_field(t.src,&p,end,ec);
            if(rc<0)goto bad_field;
            if(dbf_field(t.src,rc)->type!='N') {rc=d_fail(ec,9);goto bad_field;}
            t.sum[rc]=1;
            if(p>=end)break;
            p=m_skip_ws(p+1);
        }
    } else {
        for(int i=0;i<t.nf;i++)t.sum[t.from[i]]=schema[i].type=='N';
    }
    if((p=c.at[D_CL_TO])!=0 && p<c.end[D_CL_TO] && (!d_word(&p,name,sizeof name) || p<c.end[D_CL_TO]))
        return d_fail(ec,10);
    if(!*name && !d_ask(ip,"Enter destination file name: ",name,sizeof name))return INTERP_OK;
    if(!d_name(name,sizeof name,".DBF"))return d_fail(ec,10);
    if(d_destination(ip,name,ec))return -INTERP_ERR_EVAL;
    if(dbf_create(pal,name,schema,t.nf,&t.out))return d_fail(ec,29);
    t.totalled=t.generated=0;t.overflow=0;
    rc=d_walk(ip,&c,d_total_row,&t,ec);
    if(rc==INTERP_OK && t.totalled)rc=d_total_emit(&t,ec);
    if(rc==INTERP_OK && dbf_flush(t.out))rc=d_fail(ec,56);
    dbf_close(t.out);
    if(rc!=INTERP_OK)return rc;
    if(set_get_talk(ip)) {
        d_talk_count(ip,t.totalled," Record(s) totalled");
        d_talk_count(ip,t.generated," Records generated");
    }
    if(t.overflow)xb_interp_output(ip,"\r\nNumeric overflow (data was lost).",35u);
    return INTERP_OK;
bad_field:
    xb_interp_ctx(ip)->error_tail=(uint16_t)rt_strlen(p);
    return rc;
}
/* SORT TO <file> ON <fields> [<scope>] [FOR] [WHILE] [ASCENDING|DESCENDING],
 * the clauses in any order. DESCENDING is for the fields without a letter of
 * their own (cmd-p08-sort and its files). */
#define D_SORT_KWS "FOR\0WHILE\0ALL\0REST\0NEXT\0RECORD\0TO\0ON\0ASCENDING\0DESCENDING\0"
typedef struct {
    dbf_table *src;const d_sort_key *keys;uint8_t *rows;
    int nkeys;uint32_t stride,n,count;
} d_sorting;
static IBASE_OVL_TEXT(file) int d_sort_row(xb_interp *ip,void *user,int match,int *ec)
{
    static xb_val row[128];
    d_sorting *s=user;wa_env *env=xb_interp_env(ip);
    uint32_t r=wa_recno(env,wa_selected(env));uint8_t *at=s->rows+s->n*s->stride;int del;
    if(!match)return INTERP_OK;
    if(s->n>=s->count || dbf_read_rec(s->src,r,row,&del))return d_fail(ec,29);
    rt_memcpy(at,&r,sizeof r);
    for(int k=0;k<s->nkeys;k++) {
        const d_sort_key *key=&s->keys[k];const xb_val *v=&row[key->field];
        if(key->character) {
            uint32_t len=v->u.c.len<key->width?v->u.c.len:key->width;
            rt_memset(at+key->offset,' ',key->width);
            rt_memcpy(at+key->offset,v->u.c.p,len);
        } else {
            double number=v->t==XB_D?v->u.d:v->u.n;
            rt_memcpy(at+key->offset,&number,sizeof number);
        }
    }
    s->n++;
    return INTERP_OK;
}
static IBASE_OVL_TEXT(file) void d_memo_name(char *dbt,const char *name)
{
    unsigned n=rt_strlen(name),dot=n;
    for(unsigned i=0;i<n;i++) { if(name[i]=='.')dot=i;else if(name[i]=='\\'||name[i]==':')dot=n; }
    rt_memcpy(dbt,name,dot);rt_memcpy(dbt+dot,".DBT",5);
}
/* Genuine SORT copies the memo file whole, with 1Ah after it, and leaves the
 * records their block numbers (cmd-p08-sort S3.DBF, S3.DBT). 0 or a message
 * number. */
static IBASE_OVL_TEXT(file) int d_copy_memos(ibase_pal_t *pal,const char *from,const char *to)
{
    char name[132],buf[512];pal_fd in;int32_t n;int rc=0;ibase_file_write tx;
    d_memo_name(name,from);in=pal->open(pal,name,PAL_RD);if(in<0)return 41;
    d_memo_name(name,to);
    if(ibase_file_begin(&tx,pal,name)) { pal->close(pal,in);return 29; }
    while(!rc && (n=pal->read(pal,in,buf,sizeof buf))!=0)
        if(n<0)rc=29;else if(pal->write(pal,tx.fd,buf,(uint32_t)n)!=n)rc=56;
    if(!rc && pal->write(pal,tx.fd,"\x1a",1)!=1)rc=56;
    if(pal->close(pal,in) && !rc)rc=29;
    if(rc)ibase_file_abort(&tx);else if(ibase_file_commit(&tx,0))rc=29;
    return rc;
}
static IBASE_OVL_TEXT(file) int d_sort(xb_interp *ip,const char *args,int *ec)
{
    wa_env *env=xb_interp_env(ip);int area=wa_selected(env),rc=0,nf,nkeys,asked=0,memo=0,del;
    ibase_pal_t *pal=xb_interp_pal(ip);dbf_table *src=wa_table(env,area),*out=0;
    static xb_val row[128];
    dbf_field_spec schema[128];char name[128]="",list[M_MAX_EXPR+1]="";
    d_sort_key keys[D_SORT_KEYS];d_clause c;d_sorting s;const char *p,*stop=list;
    uint8_t *rows;uint32_t stride,run,length=1;
    if(!src)return d_fail(ec,52);
    d_clauses(args,D_SORT_KWS,&c);
    if(c.stray || c.head!=c.head_end)return d_fail(ec,10);
    for(int k=D_CL_ASC;k<=D_CL_DESC;k++)if(c.at[k]!=c.end[k])return d_fail(ec,36);
    if((p=c.at[D_CL_TO])!=0 && p<c.end[D_CL_TO] && (!d_word(&p,name,sizeof name) || p<c.end[D_CL_TO]))
        return d_fail(ec,10);
    if(c.at[D_CL_ON] && d_span(list,c.at[D_CL_ON],c.end[D_CL_ON])<0)return d_fail(ec,18);
    /* What is left out is asked for, the fields before the file
     * (cmd-p01-bare, cmd-p03-index). */
    if(!*list) {
        if(xb_interp_ask(ip,"Enter list of fields to sort: ",list,sizeof list)<=0)return INTERP_OK;
        asked=1;
    }
    if(d_sort_keys(src,list,c.at[D_CL_DESC]!=0,keys,&nkeys,&stride,&stop,ec)) {
        if(asked && ec)return xb_interp_say(ip,*ec);
        xb_interp_ctx(ip)->error_tail=(uint16_t)rt_strlen(c.at[D_CL_ON]+(stop-list));
        return -INTERP_ERR_EVAL;
    }
    if(!*name && !d_ask(ip,"Enter destination file name: ",name,sizeof name))return INTERP_OK;
    if(!d_name(name,sizeof name,".DBF"))return d_fail(ec,10);
    nf=d_schema(src,schema,0,ec);if(nf<0)return nf;
    for(int i=0;i<nf;i++)if(schema[i].type=='M')memo=1;
    if(d_destination(ip,name,ec))return -INTERP_ERR_EVAL;
    s.count=dbf_nrec(src);
    if(s.count>0x1000000u/stride)return d_fail(ec,43);
    rows=pal->acquire(pal,(s.count?s.count:1)*stride);if(!rows)return d_fail(ec,43);
    s.src=src;s.keys=keys;s.nkeys=nkeys;s.rows=rows;s.stride=stride;s.n=0;
    /* Review capture relation-sort: SET DELETED ON hides a deleted row from
     * SORT as from any scan; with it OFF the copy keeps the row marked. */
    if((rc=d_walk(ip,&c,d_sort_row,&s,ec))!=INTERP_OK) { pal->release(pal,rows);return rc; }
    for(int i=0;i<dbf_nfields(src);i++)length+=dbf_field(src,i)->field_len;
    run=D_SORT_BUFFER/length;
    if(run>D_SORT_ROWS)run=D_SORT_ROWS;
    for(uint32_t i=0;i<s.n;i+=run)d_sort_run(keys,nkeys,rows+i*stride,s.n-i<run?s.n-i:run,stride);
    if(dbf_create(pal,name,schema,nf,&out))rc=29;
    for(uint32_t i=0;!rc && i<s.n;i++) {
        uint32_t r=d_sort_next(keys,nkeys,rows,s.n,run,stride);
        if(dbf_read_rec(src,r,row,&del))rc=29;
        else if((rc=dbf_append_copy(out,src,r))!=0)rc=rc==-DBF_ERR_NOMEM?43:29;
    }
    if(!rc && dbf_flush(out))rc=56;
    if(out)dbf_close(out);
    pal->release(pal,rows);
    if(!rc) {
        d_talk_progress(ip,s.n,"Sorted","sorted");
        if(memo && set_get_talk(ip))xb_interp_output(ip," ... Copying text file.",23);
        if(memo && (rc=d_copy_memos(pal,dbf_name(src),name))!=0)(void)pal->remove(pal,name);
    }
    return rc?d_fail(ec,rc):INTERP_OK;
}
typedef struct {
    int n,kind,probed;uint32_t count;
    char text[D_TALLY_MAX][M_MAX_EXPR+1];
    uint16_t width[D_TALLY_MAX],dec[D_TALLY_MAX];
    double sum[D_TALLY_MAX];
} d_tally;
/* Each expression's type and picture, taken on the first record the scope
 * visits (a field at end of file has no descriptor picture), else here. */
static IBASE_OVL_TEXT(file) int d_tally_probe(xb_interp *ip,d_tally *t,int *ec)
{
    xb_ctx *ctx=xb_interp_ctx(ip);
    for(int i=0;i<t->n;i++) {
        xb_val v;unsigned w,len=rt_strlen(t->text[i]);
        int rc=xb_interp_eval(ip,t->text[i],&v,ec);if(rc!=INTERP_OK)return rc;
        if(v.t!=XB_N)return d_fail(ec,27);
        xb_fixed_picture(ctx,&v);
        w=v.num_width?v.num_width:10;if(len>w)w=len;
        t->width[i]=(uint16_t)(w+(t->kind==1?3u:0u));t->dec[i]=v.num_dec;
    }
    t->probed=1;
    return INTERP_OK;
}
static IBASE_OVL_TEXT(file) int d_tally_visit(xb_interp *ip,void *user,int match,int *ec)
{
    d_tally *t=user;
    if(!t->probed) { int rc=d_tally_probe(ip,t,ec);if(rc!=INTERP_OK)return rc; }
    if(!match)return INTERP_OK;
    for(int i=0;i<t->n;i++) {
        xb_val v;int rc=xb_interp_eval(ip,t->text[i],&v,ec);
        if(rc!=INTERP_OK)return rc;
        if(v.t!=XB_N)return d_fail(ec,27);
        t->sum[i]+=v.u.n;
    }
    t->count++;
    return INTERP_OK;
}
/* kind: 0 COUNT, 1 SUM, 2 AVERAGE */
static IBASE_OVL_TEXT(file) int d_tally_run(xb_interp *ip,int kind,const char *args,int *ec)
{
    static d_tally t;
    d_clause c;char names[D_TALLY_MAX][12];int nnames=0,rc;
    wa_env *env=xb_interp_env(ip);int area=wa_selected(env);
    xb_ctx *ctx=xb_interp_ctx(ip);
    d_clauses(args,D_TALLY_KWS,&c);
    if(c.stray)return d_fail(ec,36);
    t.n=0;t.count=0;t.kind=kind;t.probed=0;
    for(int i=0;i<D_TALLY_MAX;i++)t.sum[i]=0.0;
    if(kind==0) {
        if(c.head!=c.head_end)return d_fail(ec,36);
    } else if(c.head!=c.head_end) {
        const char *p=c.head;char list[M_MAX_EXPR+1];
        if(d_span(list,c.head,c.head_end)<0)return d_fail(ec,18);
        p=list;
        while(*p) {
            if(t.n>=D_TALLY_MAX)return d_fail(ec,10);
            if(rt_copy_expr(&p,t.text[t.n],M_MAX_EXPR)<0)return d_fail(ec,18);
            { char *d=t.text[t.n];const char *b=m_skip_ws(d);while(b!=d && (*d++=*b++)!=0) {} }
            if(!t.text[t.n][0])return d_fail(ec,10);
            t.n++;
            if(*p==',' && !*++p)return d_fail(ec,10);
        }
    } else {
        dbf_table *tbl=wa_table(env,area);
        for(int i=0;tbl && i<dbf_nfields(tbl);i++) {
            const dbf_field_t *f=dbf_field(tbl,i);
            if(f->type!='N' || t.n>=D_TALLY_MAX)continue;
            rt_memcpy(t.text[t.n],f->name,rt_strlen(f->name)+1);t.n++;
        }
    }
    if(c.at[D_CL_TO]) {
        const char *p=c.at[D_CL_TO];
        if(p==c.end[D_CL_TO])return d_fail(ec,kind?10:36);
        for(;;) {
            const char *b=m_skip_ws(p),*e=b;unsigned len;
            while(e<c.end[D_CL_TO] && *e!=',' && !m_isspace(*e))e++;
            len=(unsigned)(e-b);
            if(!d_ident(b,len))return d_fail(ec,kind?10:36);
            p=m_skip_ws(e);
            if(p<c.end[D_CL_TO] && *p!=',')return d_fail(ec,36);
            if(nnames>=D_TALLY_MAX)return d_fail(ec,10);
            rt_memcpy(names[nnames],b,len);names[nnames++][len]=0;
            if(p>=c.end[D_CL_TO])break;
            p++;
        }
        if(kind==0 ? nnames!=1 : nnames!=t.n)return d_fail(ec,kind?10:36);
    }
    /* A wrong expression is refused before the pointer moves. */
    rc=d_tally_probe(ip,&t,ec);if(rc!=INTERP_OK)return rc;
    t.probed=0;
    rc=d_walk(ip,&c,d_tally_visit,&t,ec);if(rc!=INTERP_OK)return rc;
    if(!t.probed) {
        /* Genuine III+ takes a field's picture from its descriptor even at
         * end of file (NC5: "No records summed", N3 six wide); the phantom
         * record here has none, so probe on record 1 and return to EOF. */
        if(wa_eof(env,area) && wa_nrec(env,area) && wa_nav_goto(env,area,1u)==NAV_OK) {
            rc=d_tally_probe(ip,&t,ec);
            if(wa_nav_go_bottom(env,area)==NAV_OK && !wa_eof(env,area))wa_nav_skip(env,area,1);
        } else rc=d_tally_probe(ip,&t,ec);
        if(rc!=INTERP_OK)return rc;
    }
    m_talk_count(ip,t.count,kind==0?"":kind==1?"summed":"averaged");
    for(int i=0;i<t.n;i++)if(kind==2)t.sum[i]=t.count?t.sum[i]/(double)t.count:0.0;
    if(kind && set_get_talk(ip)) {
        char cell[256];
        for(int row=ctx->set_heading?0:1;row<2;row++) {
            xb_interp_output(ip,"\r\n",2);
            for(int i=0;i<t.n;i++) {
                unsigned w=t.width[i],len=row?(unsigned)dec_format_display(t.sum[i],(int)(w>255?255:w),t.dec[i],cell):rt_strlen(t.text[i]);
                if(i)xb_interp_output(ip," ",1);
                for(unsigned k=len;k<w;k++)xb_interp_output(ip," ",1);
                xb_interp_output(ip,row?cell:t.text[i],len);
            }
        }
    }
    if(c.at[D_CL_TO]) for(int i=0;i<nnames;i++) {
        xb_val v=xb_n(kind?t.sum[i]:(double)t.count);
        v.num_dec=kind?t.dec[i]:0;
        if(xb_interp_store(ip,names[i],&v)!=INTERP_OK)return d_fail(ec,21);
    }
    return INTERP_OK;
}

/* COPY TO and COPY STRUCTURE, genuine dBASE III PLUS 1.1 (audit-captures/
 * initech-gm5-copy): COPY TO <file> [FIELDS <list>] [<scope>] [FOR] [WHILE]
 * [SDF | DELIMITED [WITH <c> | WITH BLANK]]; COPY STRUCTURE TO <file>
 * [FIELDS <list>], also spelled COPY TO <file> STRUCTURE. A table copy keeps
 * deleted rows marked (SET DELETED ON leaves them out) and writes the memos
 * to a new .DBT. SDF writes each field's bytes, DELIMITED trims them and
 * quotes character fields; both leave memos out, end each row with CR LF
 * and the file with 1A, and default the extension to .TXT. TALK prints
 * "<n> records copied" for a copy, nothing for a structure.
 * [TYPE] DIF | SYLK | WKS (audit-captures/initech-7drnp-export) write the
 * field names as a first row and then the records: DIF (.DIF) trims the
 * values, SYLK (no extension) and the Lotus worksheet (.WKS) keep dates and
 * logicals as text, and all three carry the row and column counts in front.
 * COPY STRUCTURE EXTENDED TO, or COPY TO <file> STRUCTURE EXTENDED, writes a
 * table of FIELD_NAME, FIELD_TYPE, FIELD_LEN and FIELD_DEC, one record for
 * each field, which CREATE <file> FROM <it> turns back into an empty table
 * (initech-7drnp-extended). */
typedef struct {
    dbf_table *src,*out;dbt_file *memo,*dbt;
    int nf,from[128],mode;char delim;uint32_t count;
    ibase_file_write tx;
    xb_val row[128],put[128];
} d_copy;
static IBASE_OVL_TEXT(file) int d_copy_put(d_copy *c,const void *b,uint32_t n,int *ec)
{
    ibase_pal_t *pal=c->tx.pal;
    if(pal->write(pal,c->tx.fd,b,n)!=(int32_t)n)return d_fail(ec,56);
    return INTERP_OK;
}
/* The bytes the record just read holds for field fi, padded with blanks. */
static IBASE_OVL_TEXT(file) int d_raw(dbf_table *src,uint32_t rec,int fi,char *out)
{
    const dbf_field_t *f=dbf_field(src,fi);const uint8_t *b;uint16_t len;
    rt_memset(out,' ',f->field_len);
    if(dbf_field_bytes(src,rec,f,&b,&len))return -1;
    rt_memcpy(out,b,len);
    return 0;
}
/* Copy field fi of src's record rec into field i of out's last record as it
 * stands: an empty numeric field stays empty in genuine COPY TO, an empty
 * logical one becomes F (audit-captures/initech-204m7, N1.DBF). Memos keep
 * the pointer they were given. */
static IBASE_OVL_TEXT(file) int d_put_raw(dbf_table *out,int i,dbf_table *src,uint32_t rec,int fi)
{
    char text[256];xb_val v;
    if(dbf_field(src,fi)->type=='M')return 0;
    if(d_raw(src,rec,fi,text))return -DBF_ERR_IO;
    if(dbf_field(src,fi)->type=='L' && text[0]==' ')text[0]='F';
    v=xb_c(text,dbf_field(src,fi)->field_len);
    return dbf_replace_bytes(out,dbf_nrec(out),i,&v);
}
/* s, then v in decimal, blanks up to `width` columns, and CR LF. */
static IBASE_OVL_TEXT(file) unsigned d_line(char *out,const char *s,uint32_t v,unsigned width)
{
    unsigned n=rt_strlen(s),k=0;char digit[10];
    rt_memcpy(out,s,n);
    do digit[k++]=(char)('0'+v%10u); while((v/=10u)!=0);
    while(k)out[n++]=digit[--k];
    while(n<width)out[n++]=' ';
    out[n++]='\r';out[n++]='\n';
    return n;
}
/* The counts in front of a DIF, SYLK or WKS file, for `rows` records. */
static IBASE_OVL_TEXT(file) int d_sheet_head(d_copy *c,uint32_t rows,int *ec)
{
    char b[160],x[24];unsigned n=0,k;
    if(c->mode==3) {
        rt_memcpy(b,"TABLE\r\n0,1\r\n\"\"\r\nTUPLES\r\n",24);n=24;
        n+=d_line(b+n,"0,",rows+1u,22);
        rt_memcpy(b+n,"\"\"\r\nVECTORS\r\n",13);n+=13;
        n+=d_line(b+n,"0,",(uint32_t)c->nf,22);
        rt_memcpy(b+n,"\"\"\r\nDATA\r\n0,0\r\n\"\"\r\n",19);n+=19;
    } else if(c->mode==4) {
        rt_memcpy(b,"ID;PDB3\r\nF;DG0G10\r\nB;Y",22);
        k=d_line(x,"",rows+1u,0)-2u;rt_memcpy(b+22,x,k);n=22+k;
        rt_memcpy(b+n,";X",2);n+=2;b[n]=0;
        k=d_line(x,"",(uint32_t)c->nf,0)-2u;rt_memcpy(b+n,x,k);n+=k;
        while(n<59)b[n++]=' ';
        b[n++]='\r';b[n++]='\n';
    } else {
        static const char head[14]={0,0,2,0,4,4,6,0,8,0,0,0,0,0};
        rt_memcpy(b,head,14);
        b[14]=(char)(c->nf-1);b[15]=0;b[16]=(char)rows;b[17]=(char)(rows>>8);n=18;
    }
    return d_copy_put(c,b,n,ec);
}
/* One cell of row `row` (0 the names) and column i. */
static IBASE_OVL_TEXT(file) int d_sheet_cell(d_copy *c,uint32_t row,int i,char type,const char *text,unsigned n,double value,int *ec)
{
    char b[300],x[24];unsigned k=0,m;
    if(c->mode!=4 && type=='C')while(n && text[n-1]==' ')n--;
    if(c->mode==3) {
        if(type=='N')while(n && *text==' '){text++;n--;}
        if(type=='D' && *text==' ')n=0;
        if(type=='L') {
            int yes=text[0]=='T'||text[0]=='t'||text[0]=='Y'||text[0]=='y';
            return yes?d_copy_put(c,"0,1\r\nTRUE\r\n",11,ec):d_copy_put(c,"0,0\r\nFALSE\r\n",12,ec);
        }
        if(type=='C') { rt_memcpy(b,"1,0\r\n\"",6);k=6; } else { b[0]='0';b[1]=',';k=2; }
        rt_memcpy(b+k,text,n);k+=n;
        if(type=='C')b[k++]='"';
        else { rt_memcpy(b+k,"\r\nV",3);k+=3; }
        b[k++]='\r';b[k++]='\n';
    } else if(c->mode==4) {
        rt_memcpy(b,"C;",2);k=2;
        if(!i) { m=d_line(x,"Y",row+1u,0)-2u;rt_memcpy(b+k,x,m);k+=m;b[k++]=';'; }
        m=d_line(x,"X",(uint32_t)i+1u,0)-2u;rt_memcpy(b+k,x,m);k+=m;
        b[k++]=';';b[k++]='K';
        if(type!='N')b[k++]='"';
        rt_memcpy(b+k,text,n);k+=n;
        if(type!='N')b[k++]='"';
        b[k++]='\r';b[k++]='\n';
    } else {
        /* LABEL (0Fh) with the left-aligned prefix, or NUMBER (0Eh). */
        m=type=='N'?13u:n+7u;
        b[0]=type=='N'?14:15;b[1]=0;b[2]=(char)m;b[3]=(char)(m>>8);
        b[4]=type=='N'?(char)0x80:(char)0xff;
        b[5]=(char)i;b[6]=0;b[7]=(char)row;b[8]=(char)(row>>8);k=9;
        if(type=='N') { rt_memcpy(b+k,&value,8);k+=8; }
        else { b[k++]='\'';rt_memcpy(b+k,text,n);k+=n;b[k++]=0; }
    }
    return d_copy_put(c,b,k,ec);
}
static IBASE_OVL_TEXT(file) int d_sheet_row(d_copy *c,uint32_t row,uint32_t rec,int *ec)
{
    char text[256];int rc=c->mode==3?d_copy_put(c,"-1,0\r\nBOT\r\n",11,ec):INTERP_OK;
    for(int i=0;rc==INTERP_OK && i<c->nf;i++) {
        const dbf_field_t *f=dbf_field(c->src,c->from[i]);
        const xb_val *v=&c->row[c->from[i]];
        if(!row) { rc=d_sheet_cell(c,0,i,'C',f->name,rt_strlen(f->name),0,ec);continue; }
        if(d_raw(c->src,rec,c->from[i],text))return d_fail(ec,29);
        rc=d_sheet_cell(c,row,i,f->type,text,f->field_len,v->t==XB_N?v->u.n:0.0,ec);
    }
    return rc;
}
static IBASE_OVL_TEXT(file) int d_sheet_begin(d_copy *c,int *ec)
{
    int rc=d_sheet_head(c,0,ec);
    if(c->mode==5)for(int i=0;rc==INTERP_OK && i<c->nf;i++) {
        char w[7]={8,0,3,0,0,0,0};
        w[4]=(char)i;w[6]=(char)dbf_field(c->src,c->from[i])->field_len;
        rc=d_copy_put(c,w,7,ec);
    }
    return rc==INTERP_OK?d_sheet_row(c,0,0,ec):rc;
}
static IBASE_OVL_TEXT(file) int d_sheet_end(d_copy *c,int *ec)
{
    int rc=c->mode==3?d_copy_put(c,"-1,0\r\nEOD\r\n",11,ec):
           c->mode==4?d_copy_put(c,"W;N1;A1 1\r\nE\r\n",14,ec):d_copy_put(c,"\1\0\0",4,ec);
    if(rc==INTERP_OK)rc=d_copy_put(c,"\x1a",1,ec);
    if(rc!=INTERP_OK)return rc;
    if(c->tx.pal->seek(c->tx.pal,c->tx.fd,0,PAL_SEEK_SET)<0)return d_fail(ec,29);
    return d_sheet_head(c,c->count,ec);
}
/* COPY STRUCTURE EXTENDED's four fields. */
static IBASE_OVL_TEXT(file) void d_extended(dbf_field_spec *f)
{
    f[0].name="FIELD_NAME";f[0].type='C';f[0].field_len=10;
    f[1].name="FIELD_TYPE";f[1].type='C';f[1].field_len=1;
    f[2].name="FIELD_LEN";f[2].type='N';f[2].field_len=3;
    f[3].name="FIELD_DEC";f[3].type='N';f[3].field_len=3;
    for(int i=0;i<4;i++)f[i].dec=0;
}
static IBASE_OVL_TEXT(file) int d_copy_extended(ibase_pal_t *pal,dbf_table *src,const char *name,int *ec)
{
    dbf_field_spec spec[4];dbf_table *out=0;int rc=0;
    d_extended(spec);
    if(dbf_create(pal,name,spec,4,&out))return d_fail(ec,29);
    for(int i=0;!rc && i<dbf_nfields(src);i++) {
        const dbf_field_t *f=dbf_field(src,i);xb_val put[4];
        put[0]=xb_c(f->name,(uint16_t)rt_strlen(f->name));put[1]=xb_c(&f->type,1);
        put[2]=xb_n(f->field_len);put[3]=xb_n(f->dec_count);
        rc=dbf_append_rec(out,put,0);
    }
    if(!rc)rc=dbf_flush(out);
    dbf_close(out);
    return rc?d_fail(ec,56):INTERP_OK;
}
/* CREATE <file> FROM <structure extended file>. The area is closed first.
 * A bad row is a line of its own, not an ON ERROR, and leaves no table. A
 * name ends at a blank; D, L and M take their own widths, a C its length. */
static IBASE_OVL_TEXT(file) int d_create_from(xb_interp *ip,const char *args,int *ec)
{
    static char names[128][11];
    wa_env *env=xb_interp_env(ip);int area=wa_selected(env),rc=0,del,memo=0,nf=0,typed=0;
    ibase_pal_t *pal=xb_interp_pal(ip);dbf_table *src=0,*out=0;dbt_file *m=0;
    dbf_field_spec spec[128],want[4];char name[128],from[128],dbt[132];
    const char *p=m_skip_ws(args),*bad=0;xb_val row[4];
    if(!d_word(&p,name,sizeof name) || !m_match_kw(p,"FROM"))return CMD_UNKNOWN;
    p=m_skip_ws(p+m_match_kw(p,"FROM"));
    if(!d_word(&p,from,sizeof from))return CMD_UNKNOWN;
    if(*p)return d_fail(ec,36);
    for(const char *q=name;*q;q++)if(*q=='.')typed=1;
    if(!d_name(name,sizeof name,".DBF") || !d_name(from,sizeof from,".DBF"))return d_fail(ec,10);
    wa_close(env,area);
    if(wa_output_is_open(env,from))return d_fail(ec,3);
    rc=dbf_open(pal,from,&src);
    if(rc)return d_fail(ec,rc==-DBF_ERR_NOENT?1:15);
    d_extended(want);
    rc=dbf_nfields(src)!=4 || !dbf_nrec(src) || dbf_nrec(src)>128u?33:0;
    for(int i=0;!rc && i<4;i++)
        if(d_field(src,want[i].name)!=i || dbf_field(src,i)->type!=want[i].type)rc=33;
    for(nf=0;!rc && !bad && nf<(int)dbf_nrec(src);nf++) {
        dbf_field_spec *f=&spec[nf];unsigned n=0,k;double len,dec;
        if(dbf_read_rec(src,(uint32_t)nf+1u,row,&del)) { rc=29;break; }
        while(n<10u && n<row[0].u.c.len && row[0].u.c.p[n]!=' ') { names[nf][n]=m_up1(row[0].u.c.p[n]);n++; }
        names[nf][n]=0;f->name=names[nf];
        f->type=m_up1(row[1].u.c.len?row[1].u.c.p[0]:' ');
        len=row[2].t==XB_N?row[2].u.n:0;dec=f->type=='N' && row[3].t==XB_N?row[3].u.n:0;
        if(!d_ident(names[nf],n))bad="Illegal field name";
        for(k=0;!bad && k<(unsigned)nf;k++)if(m_ci_eq(names[k],names[nf]))bad="Field name is already in use.";
        if(bad)break;
        if(f->type=='D')len=8;
        else if(f->type=='L')len=1;
        else if(f->type=='M') { len=10;memo=1; }
        else if(f->type=='C') { if(len<1 || len>254)bad="Illegal Character data length"; }
        else if(f->type!='N')bad="Illegal field type";
        else if(len<1 || len>19)bad="Illegal Numeric data length";
        else if(dec<0 || (dec>0 && dec>len-2))bad="Illegal Decimal length";
        if(bad)break;
        f->field_len=(uint8_t)len;f->dec=(uint8_t)dec;
    }
    if(rc) { dbf_close(src);return d_fail(ec,rc); }
    if(d_destination(ip,name,ec)) { dbf_close(src);return -INTERP_ERR_EVAL; }
    if(bad) {
        char line[64];unsigned n=rt_strlen(bad);
        dbf_close(src);
        if(pal->remove)(void)pal->remove(pal,name);
        xb_interp_output(ip,"\r\n",2);xb_interp_output(ip,bad,n);
        xb_interp_output(ip,"-- detected on field ",21);
        dec_format((double)(nf+1),5,0,line);xb_interp_output(ip,line,5);
        return CMD_OK;
    }
    if(dbf_create(pal,name,spec,nf,&out))rc=29;
    if(!rc && dbf_flush(out))rc=56;
    if(out)dbf_close(out);
    dbf_close(src);
    if(!rc && memo) {
        d_memo_name(dbt,name);
        if(dbt_create(pal,dbt,&m) || dbt_flush(m))rc=29;
        if(m)dbt_close(m);
    }
    if(!rc && wa_set_open_rw(env,area,name,0,0))rc=29;
    if(rc)return d_fail(ec,rc);
    wa_note_default_ext(env,area,!typed);
    return CMD_OK;
}
static IBASE_OVL_TEXT(file) int d_copy_visit(xb_interp *ip,void *user,int match,int *ec)
{
    d_copy *c=user;wa_env *env=xb_interp_env(ip);int area=wa_selected(env),del,rc;
    uint32_t r=wa_recno(env,area);
    if(!match)return INTERP_OK;
    if(dbf_read_rec(c->src,r,c->row,&del))return d_fail(ec,29);
    if(c->mode>2) {
        if((rc=d_sheet_row(c,c->count+1u,r,ec)))return rc;
    } else if(c->mode) {
        char text[256];
        for(int i=0,first=1;i<c->nf;i++) {
            const dbf_field_t *f=dbf_field(c->src,c->from[i]);
            uint32_t n,b=0;
            if(d_raw(c->src,r,c->from[i],text))return d_fail(ec,29);
            n=f->field_len;
            /* SDF gives an empty logical field as F, DELIMITED as nothing. */
            if(c->mode==1 && f->type=='L' && text[0]==' ')text[0]='F';
            if(c->mode==2) {
                if(!first && (rc=d_copy_put(c,c->delim?",":" ",1,ec)))return rc;
                if(f->type!='C')while(b<n && text[b]==' ')b++;
                while(n>b && text[n-1]==' ')n--;
                if(f->type=='C' && c->delim && (rc=d_copy_put(c,&c->delim,1,ec)))return rc;
            }
            if((rc=d_copy_put(c,text+b,n-b,ec)))return rc;
            if(c->mode==2 && f->type=='C' && c->delim && (rc=d_copy_put(c,&c->delim,1,ec)))return rc;
            first=0;
        }
        if((rc=d_copy_put(c,"\r\n",2,ec)))return rc;
    } else {
        for(int i=0;i<c->nf;i++) {
            const dbf_field_t *f=dbf_field(c->src,c->from[i]);
            c->put[i]=c->row[c->from[i]];
            if(f->type=='M') {
                const xb_val *raw=&c->row[c->from[i]];
                uint32_t block=raw->t==XB_M?(uint32_t)dec_parse(raw->u.c.p,(int)raw->u.c.len):0u,len=0,at=0;
                uint8_t *text=0;void *owner=0;ibase_pal_t *pal=xb_interp_pal(ip);
                /* Genuine T1: a row without a memo copies as block 0. */
                c->put[i]=xb_m("         0",10);
                if(!block || !c->memo || !c->dbt)continue;
                if(dbt_read_into(c->memo,block,&owner,&text,&len)) { pal_owned_free(pal,&owner);return d_fail(ec,29); }
                rc=dbt_append(c->dbt,text,len,&at);
                pal_owned_free(pal,&owner);
                if(rc)return d_fail(ec,56);
                c->put[i]=xb_n((double)at);
            }
        }
        rc=dbf_append_rec(c->out,c->put,del);
        for(int i=0;!rc && i<c->nf;i++)rc=d_put_raw(c->out,i,c->src,r,c->from[i]);
        if(rc)return d_fail(ec,rc==-DBF_ERR_NOMEM?43:29);
    }
    c->count++;
    return INTERP_OK;
}
/* structure: 1 COPY STRUCTURE TO, 0 COPY TO (STRUCTURE may still follow). */
static IBASE_OVL_TEXT(file) int d_copy_run(xb_interp *ip,int structure,const char *args,int *ec)
{
    static d_copy c;
    ibase_file_write memo_tx={0};
    wa_env *env=xb_interp_env(ip);int area=wa_selected(env),rc=0,memo=0,extended=0;
    ibase_pal_t *pal=xb_interp_pal(ip);
    dbf_field_spec schema[128];char name[128],dbt[132];
    d_clause cl;const char *p;
    c.src=wa_table(env,area);c.out=0;c.dbt=0;c.memo=wa_memo(env,area);
    c.count=0;c.mode=0;c.delim='"';c.nf=0;
    if(!c.src)return d_fail(ec,52);
    p=m_skip_ws(args);
    if(structure && m_match_kw(p,"EXTENDED")) { extended=1;p=m_skip_ws(p+m_match_kw(p,"EXTENDED")); }
    if(!m_match_kw(p,"TO")) {
        /* Genuine III+ 1.1 takes the clauses before TO as well
         * (audit-captures/initech-gm5-copy2: COPY NEXT 2 TO K1, COPY FIELDS
         * AGENT TO K5, COPY NEXT 1 STRUCTURE TO K8). Read it as TO <rest>
         * <lead>; a lead that is no clause is then stray text, #36. */
        static char moved[512];
        const char *q=p,*to=0;char quote=0;unsigned depth=0,n=0,i;
        for(;*q;q++) {
            const char *past=quote||depth?0:d_past_delimiter(q);
            if(past && (q==p || m_isspace(q[-1]))) { q=past-1;continue; }
            if(rt_literal_byte(*q,&quote))continue;
            if(*q=='(')depth++;
            if(*q==')'&&depth)depth--;
            if(!depth && q>p && m_isspace(q[-1]) && m_match_kw(q,"TO")) { to=q;break; }
        }
        if(!to) {
            /* No TO: the clauses must be good before the file is asked for
             * (cmd-p01-bare, cmd-p05-more). */
            d_clauses(p,D_COPY_KWS,&cl);
            if(cl.stray || cl.head!=cl.head_end) {
                xb_interp_ctx(ip)->error_tail=(uint16_t)rt_strlen(cl.head);
                return d_fail(ec,36);
            }
            to=p+rt_strlen(p);
        }
        for(q=to;*q && n+2<sizeof moved;q++)moved[n++]=*q;
        moved[n++]=' ';
        for(i=0;p+i<to && n+1<sizeof moved;i++)moved[n++]=p[i];
        if(n+1>=sizeof moved)return d_fail(ec,36);
        moved[n]=0;p=moved;
    }
    d_clauses(p+m_match_kw(p,"TO"),D_COPY_KWS,&cl);
    if(cl.stray)return d_fail(ec,36);
    p=cl.head;*name=0;
    if(p!=cl.head_end && !d_word(&p,name,sizeof name))return d_fail(ec,10);
    if(p<cl.head_end)return d_fail(ec,36);
    for(const char *q=name;*q;q++)if(*q==',')return d_fail(ec,36);
    if(cl.at[D_CL_STRUCTURE]) {
        const char *w=cl.at[D_CL_STRUCTURE];
        if(w!=cl.end[D_CL_STRUCTURE]) {
            if(!m_match_kw(w,"EXTENDED") || m_skip_ws(w+m_match_kw(w,"EXTENDED"))<cl.end[D_CL_STRUCTURE])return d_fail(ec,36);
            extended=1;
        }
        structure=1;
    }
    if(extended && cl.at[D_CL_FIELDS])return d_fail(ec,36);
    if(!d_type_word(&cl))return d_fail(ec,36);
    for(int k=D_CL_DIF;k<=D_CL_WKS;k++)if(cl.at[k]) {
        if(c.mode || cl.at[k]!=cl.end[k])return d_fail(ec,36);
        c.mode=3+k-D_CL_DIF;
    }
    if(c.mode && (cl.at[D_CL_SDF] || cl.at[D_CL_DELIMITED]))return d_fail(ec,36);
    if(cl.at[D_CL_SDF]) { if(cl.at[D_CL_SDF]!=cl.end[D_CL_SDF])return d_fail(ec,36);c.mode=1; }
    if(cl.at[D_CL_DELIMITED]) {
        const char *w=cl.at[D_CL_DELIMITED];
        c.mode=2;
        if(w!=cl.end[D_CL_DELIMITED]) {
            if(!m_match_kw(w,"WITH"))return d_fail(ec,36);
            w=m_skip_ws(w+m_match_kw(w,"WITH"));
            if(w>=cl.end[D_CL_DELIMITED])return d_fail(ec,10);
            if(rt_kw_word(w,"BLANK\0",(int *)0)==0)c.delim=0;
            else if(m_skip_ws(w+1)<cl.end[D_CL_DELIMITED])return d_fail(ec,36);
            else c.delim=*w;
        }
    }
    /* A scope, FOR or WHILE does not matter to a structure copy (genuine
     * COPY NEXT 1 STRUCTURE TO K8 writes the empty table). */
    if(structure && c.mode)return d_fail(ec,36);
    if(cl.at[D_CL_FIELDS]) {
        const char *q=cl.at[D_CL_FIELDS];
        for(;;) {
            char field[16];unsigned len=0;int fi;
            q=m_skip_ws(q);
            while(q<cl.end[D_CL_FIELDS] && *q!=',' && !m_isspace(*q)) { if(len+1>=sizeof field)return d_fail(ec,12);field[len++]=*q++; }
            field[len]=0;q=m_skip_ws(q);
            if(!len)return d_fail(ec,c.nf?10:12);
            /* alias->field names the selected table's field too. */
            fi=d_field(c.src,field);
            if(fi<0 || !wa_field_visible(env,area,fi))return d_fail(ec,12);
            if(c.nf>=128)return d_fail(ec,43);
            c.from[c.nf++]=fi;
            if(q>=cl.end[D_CL_FIELDS])break;
            if(*q!=',')return d_fail(ec,36);
            q++;
        }
    } else for(int i=0;i<dbf_nfields(c.src) && i<128;i++)
        if(extended || wa_field_visible(env,area,i))c.from[c.nf++]=i;
    if(!c.nf)return d_fail(ec,138);
    if(c.mode) {
        int kept=0;
        for(int i=0;i<c.nf;i++)if(dbf_field(c.src,c.from[i])->type!='M')c.from[kept++]=c.from[i];
        c.nf=kept;
        if(!kept)return d_fail(ec,138);
    }
    if(!*name && !d_ask(ip,"Enter destination file name for copy: ",name,sizeof name))return INTERP_OK;
    if(!d_name(name,sizeof name,c.mode==3?".DIF":c.mode==4?"":c.mode==5?".WKS":c.mode?".TXT":".DBF"))return d_fail(ec,10);
    if(d_destination(ip,name,ec))return -INTERP_ERR_EVAL;
    if(extended)return d_copy_extended(pal,c.src,name,ec);
    if(c.mode) {
        if(ibase_file_begin(&c.tx,pal,name))return d_fail(ec,29);
        if(c.mode>2)rc=d_sheet_begin(&c,ec);
    } else {
        for(int i=0;i<c.nf;i++) {
            const dbf_field_t *f=dbf_field(c.src,c.from[i]);
            schema[i].name=f->name;schema[i].type=f->type;schema[i].field_len=f->field_len;schema[i].dec=f->dec_count;
            if(f->type=='M')memo=1;
        }
        if(memo) {
            d_memo_name(dbt,name);
            if(d_destination(ip,dbt,ec))return -INTERP_ERR_EVAL;
            if(ibase_file_stage_closed(&c.tx,pal,name))return d_fail(ec,29);
            if(ibase_file_stage_closed(&memo_tx,pal,dbt)) {
                ibase_file_abort(&c.tx);
                return d_fail(ec,29);
            }
        }
        if(dbf_create(pal,memo?c.tx.stage:name,schema,c.nf,&c.out) ||
           (memo && dbt_create(pal,memo_tx.stage,&c.dbt)))rc=d_fail(ec,29);
    }
    if(!structure && rc==INTERP_OK)rc=d_walk(ip,&cl,d_copy_visit,&c,ec);
    if(c.mode) {
        if(rc==INTERP_OK && (rc=c.mode>2?d_sheet_end(&c,ec):d_copy_put(&c,"\x1a",1,ec))==INTERP_OK && ibase_file_commit(&c.tx,0))rc=d_fail(ec,29);
        else if(rc!=INTERP_OK)ibase_file_abort(&c.tx);
    } else {
        if(rc==INTERP_OK && dbf_flush(c.out))rc=d_fail(ec,56);
        if(c.out)dbf_close(c.out);
        if(c.dbt) { if(rc==INTERP_OK && dbt_flush(c.dbt))rc=d_fail(ec,56);dbt_close(c.dbt); }
        if(memo) {
            if(rc!=INTERP_OK) {
                ibase_file_abort(&memo_tx);
                ibase_file_abort(&c.tx);
            } else if(ibase_file_install(&c.tx,0)) {
                ibase_file_abort(&memo_tx);
                rc=d_fail(ec,56);
            } else if(ibase_file_install(&memo_tx,0)) {
                (void)ibase_file_restore(&c.tx);
                rc=d_fail(ec,56);
            } else {
                ibase_file_accept(&memo_tx);
                ibase_file_accept(&c.tx);
            }
        }
    }
    if(rc==INTERP_OK && !structure)m_talk_count(ip,c.count,"copied");
    return rc;
}

/* JOIN and UPDATE, genuine dBASE III PLUS 1.1 (audit-captures/
 * initech-gm5-join). JOIN WITH <alias> TO <file> FOR <cond> [FIELDS <list>]
 * pairs every record of the selected table with every record of the other
 * in their orders and writes a row for each pair whose condition is .T.; a
 * condition that is not Logical counts as .F. The default fields are the
 * selected table's, then the other's not already named (memos left out);
 * FIELDS takes names of either table and alias->name. UPDATE ON <key> FROM
 * <alias> REPLACE <field> WITH <expr> [, ...] [RANDOM] applies the list to
 * the first selected-table record (in its order) whose key equals each
 * source record's, so several source records accumulate; RANDOM needs the
 * selected table indexed (#26). Both leave the selected table at EOF and
 * talk "<n> records joined|updated". */
#define D_JOIN_KWS "FOR\0WHILE\0ALL\0REST\0NEXT\0RECORD\0WITH\0TO\0FIELDS\0"
#define D_UPDATE_KWS "FOR\0WHILE\0ALL\0REST\0NEXT\0RECORD\0ON\0FROM\0REPLACE\0RANDOM\0"
static IBASE_OVL_TEXT(file) int d_other_area(wa_env *env,const char *from,const char *to,int *ec)
{
    char alias[16];unsigned n=0;int old=wa_selected(env),area;
    from=m_skip_ws(from);
    while(from<to && !m_isspace(*from)) { if(n+1>=sizeof alias)return d_fail(ec,13);alias[n++]=*from++; }
    alias[n]=0;
    if(!n)return d_fail(ec,10);
    if(m_skip_ws(from)<to)return d_fail(ec,36);
    if(wa_select_alias(env,alias)!=WA_OK) { wa_select(env,old);return d_fail(ec,13); }
    area=wa_selected(env);wa_select(env,old);
    return area;
}
static IBASE_OVL_TEXT(file) int d_join(xb_interp *ip,const char *args,int *ec)
{
    static xb_val ra[128],rb[128],put[128];
    static int src_area[128],src_field[128];
    wa_env *env=xb_interp_env(ip);ibase_pal_t *pal=xb_interp_pal(ip);
    int a=wa_selected(env),b,nf=0,rc=0,del;uint32_t joined=0;
    dbf_table *ta=wa_table(env,a),*tb,*out=0;
    dbf_field_spec schema[128];char name[128],cond[M_MAX_EXPR+1];
    d_clause c;const char *p;
    if(!ta)return d_fail(ec,52);
    d_clauses(args,D_JOIN_KWS,&c);
    if(c.stray || c.head!=c.head_end)return d_fail(ec,36);
    if(c.at[6] && c.at[6]==c.end[6])return d_fail(ec,13);         /* JOIN WITH alone: cmd-p11-nooperand */
    if(!c.at[6] || !c.at[7] || !c.at[D_CL_FOR])return d_fail(ec,10);
    if(c.at[D_CL_WHILE]||c.at[D_CL_ALL]||c.at[D_CL_REST]||c.at[D_CL_NEXT]||c.at[D_CL_RECORD])return d_fail(ec,36);
    if((b=d_other_area(env,c.at[6],c.end[6],ec))<0)return b;
    tb=wa_table(env,b);if(!tb)return d_fail(ec,13);
    p=c.at[7];
    if(!d_word(&p,name,sizeof name))return d_fail(ec,10);
    if(p<c.end[7])return d_fail(ec,36);
    rc=d_span(cond,c.at[D_CL_FOR],c.end[D_CL_FOR]);
    if(rc<=0)return d_fail(ec,rc<0?18:10);
    rc=0;
    if(c.at[8]) {
        const char *q=c.at[8];
        for(;;) {
            char item[32];unsigned len=0;int area=a,fi;const char *arrow;
            q=m_skip_ws(q);
            while(q<c.end[8] && *q!=',' && !m_isspace(*q)) { if(len+1>=sizeof item)return d_fail(ec,12);item[len++]=*q++; }
            item[len]=0;q=m_skip_ws(q);
            if(!len)return d_fail(ec,10);
            arrow=item;while(*arrow && !(arrow[0]=='-' && arrow[1]=='>'))arrow++;
            if(*arrow) {
                int area2=d_other_area(env,item,arrow,ec);
                if(area2<0)return area2;
                area=area2;arrow+=2;
                if(area!=a && area!=b)return d_fail(ec,13);
                fi=d_field(area==a?ta:tb,arrow);
            } else {
                arrow=item;fi=d_field(ta,item);
                if(fi<0) { area=b;fi=d_field(tb,item); }
            }
            if(fi<0)return d_fail(ec,12);
            if(dbf_field(area==a?ta:tb,fi)->type=='M')return d_fail(ec,34);
            if(nf>=128)return d_fail(ec,43);
            src_area[nf]=area;src_field[nf++]=fi;
            if(q>=c.end[8])break;
            if(*q!=',')return d_fail(ec,36);
            q++;
        }
    } else {
        for(int i=0;i<dbf_nfields(ta) && nf<128;i++)if(dbf_field(ta,i)->type!='M') { src_area[nf]=a;src_field[nf++]=i; }
        for(int i=0;i<dbf_nfields(tb) && nf<128;i++) {
            const dbf_field_t *f=dbf_field(tb,i);
            if(f->type!='M' && d_field(ta,f->name)<0) { src_area[nf]=b;src_field[nf++]=i; }
        }
    }
    if(!nf)return d_fail(ec,10);
    for(int i=0;i<nf;i++) {
        const dbf_field_t *f=dbf_field(src_area[i]==a?ta:tb,src_field[i]);
        schema[i].name=f->name;schema[i].type=f->type;schema[i].field_len=f->field_len;schema[i].dec=f->dec_count;
    }
    if(!d_name(name,sizeof name,".DBF"))return d_fail(ec,10);
    if(d_destination(ip,name,ec))return -INTERP_ERR_EVAL;
    if(dbf_create(pal,name,schema,nf,&out))return d_fail(ec,29);
    if(wa_nav_go_top(env,a)!=NAV_OK)rc=29;
    while(!rc && !wa_eof(env,a)) {
        if(wa_nav_go_top(env,b)!=NAV_OK) { rc=29;break; }
        while(!rc && !wa_eof(env,b)) {
            xb_val v;
            rc=xb_interp_eval(ip,cond,&v,ec);
            if(rc!=INTERP_OK) { dbf_close(out);return rc; }
            if(v.t==XB_L && v.u.l) {
                if(dbf_read_rec(ta,wa_recno(env,a),ra,&del) || dbf_read_rec(tb,wa_recno(env,b),rb,&del)) { rc=29;break; }
                for(int i=0;i<nf;i++)put[i]=src_area[i]==a?ra[src_field[i]]:rb[src_field[i]];
                rc=dbf_append_rec(out,put,0);
                for(int i=0;!rc && i<nf;i++)rc=d_put_raw(out,i,src_area[i]==a?ta:tb,wa_recno(env,src_area[i]),src_field[i]);
                if(rc) { rc=rc==-DBF_ERR_NOMEM?43:29;break; }
                joined++;
            }
            if(wa_nav_skip(env,b,1)!=NAV_OK && !rc)rc=29;
        }
        if(!rc && wa_nav_skip(env,a,1)!=NAV_OK)rc=29;
    }
    if(!rc && dbf_flush(out))rc=56;
    dbf_close(out);
    if(rc)return d_fail(ec,rc);
    m_talk_count(ip,joined,"joined");
    return INTERP_OK;
}
static IBASE_OVL_TEXT(file) int d_update(xb_interp *ip,const char *args,int *ec)
{
    wa_env *env=xb_interp_env(ip);
    int a=wa_selected(env),b,rc,random;uint32_t updated=0;
    char key[16],cond[64],list[M_MAX_EXPR+1];unsigned n=0;
    d_clause c;const char *p;
    if(!wa_table(env,a))return d_fail(ec,52);
    d_clauses(args,D_UPDATE_KWS,&c);
    if(c.stray || c.head!=c.head_end)return d_fail(ec,36);
    if(!c.at[6] || !c.at[7] || !c.at[8])return d_fail(ec,10);
    if(c.at[D_CL_FOR]||c.at[D_CL_WHILE]||c.at[D_CL_ALL]||c.at[D_CL_REST]||c.at[D_CL_NEXT]||c.at[D_CL_RECORD])return d_fail(ec,36);
    random=c.at[9]!=0;
    if(random && c.at[9]!=c.end[9])return d_fail(ec,36);
    if((b=d_other_area(env,c.at[7],c.end[7],ec))<0)return b;
    if(!wa_table(env,b))return d_fail(ec,13);
    p=c.at[6];
    while(p<c.end[6] && !m_isspace(*p)) { if(n+1>=sizeof key)return d_fail(ec,10);key[n++]=*p++; }
    key[n]=0;
    if(!d_ident(key,n) || m_skip_ws(p)<c.end[6])return d_fail(ec,10);
    if(d_span(list,c.at[8],c.end[8])<=0)return d_fail(ec,10);
    if(random && !wa_master_order(env,a))return d_fail(ec,26);
    /* key = X->key, X the source area's letter. */
    {
        unsigned k=0;
        rt_memcpy(cond,key,n);k=n;
        rt_memcpy(cond+k," = ",3);k+=3;
        cond[k++]=(char)('A'+b-1);cond[k++]='-';cond[k++]='>';
        rt_memcpy(cond+k,key,n+1);
    }
    m_overflow=0;
    if(wa_nav_go_top(env,b)!=NAV_OK)return d_fail(ec,29);
    while(!wa_eof(env,b)) {
        int t=0;
        if(wa_nav_go_top(env,a)!=NAV_OK)return d_fail(ec,29);
        while(!wa_eof(env,a)) {
            rc=xb_interp_cond(ip,cond,&t,ec);if(rc!=INTERP_OK)return rc;
            if(t)break;
            if(wa_nav_skip(env,a,1)!=NAV_OK)return d_fail(ec,29);
        }
        if(t) {
            rc=m_apply_replace_one(ip,a,wa_recno(env,a),list,ec);
            if(rc!=INTERP_OK)return rc;
            updated++;
        }
        if(wa_nav_skip(env,b,1)!=NAV_OK)return d_fail(ec,29);
    }
    if(wa_nav_go_bottom(env,a)==NAV_OK && !wa_eof(env,a))wa_nav_skip(env,a,1);
    m_replaced(ip,updated,"updated");
    return INTERP_OK;
}

/* Closed ASCII file verbs. Using III+ U5-59/121/175/278;
 * real DML-11..14: TYPE stops at DOS EOF, COPY FILE preserves every byte. */
/* TYPE shows whole lines, up to 1Ah: a line ends at LF, CR is ignored, a zero
 * byte hides the rest of its line and a last line without LF is not shown
 * (cmd-p09-typebytes; COPY FILE's zero padding, cmd-p06-esc). Tabs stop every
 * eight columns (cmd-p10-typetabs). 0 or a message number. */
static IBASE_OVL_TEXT(file) int d_type(xb_interp *ip,pal_fd in)
{
    ibase_pal_t *pal=xb_interp_pal(ip);
    char buf[512];int32_t n=0,at=0,end=0,left;int hidden=0;uint32_t col=0;
    while((n=pal->read(pal,in,buf,sizeof buf))>0) {
        int32_t i=0;
        for(;i<n && buf[i]!=26;i++)if(buf[i]=='\n')end=at+i+1;
        if(i<n)break;
        at+=n;
    }
    if(n<0 || pal->seek(pal,in,0,PAL_SEEK_SET)<0)return 29;
    xb_interp_output(ip,"\r\n",2);
    for(left=end;left>0;left-=n) {
        int32_t from=0,i;
        n=pal->read(pal,in,buf,sizeof buf);if(n<=0)return 29;
        if(n>left)n=left;
        for(i=0;i<n;i++) {
            char c=buf[i];
            if(c && c!='\r' && c!='\n' && c!='\t' && !hidden) { col+=c!=7;continue; }
            if(!hidden && i>from)xb_interp_output(ip,buf+from,(uint32_t)(i-from));
            if(c=='\n') { xb_interp_output(ip,"\r\n",2);hidden=0;col=0; }
            else if(!c)hidden=1;
            else if(c=='\t' && !hidden) { xb_interp_output(ip,"        ",8u-col%8u);col=(col|7u)+1u; }
            from=i+1;
        }
        if(!hidden && i>from)xb_interp_output(ip,buf+from,(uint32_t)(i-from));
    }
    return 0;
}
/* kind: 0 TYPE, 1 RENAME, 2 ERASE, 3 COPY (mutate_cmd_hook's table order). */
static IBASE_OVL_TEXT(file) int d_file(xb_interp *ip,int kind,const char *args,int *ec)
{
    const char *p=m_skip_ws(args);char src[128],dst[128],buf[512];int copy=kind==3;
    int type=kind==0,erase=kind==2,rc=0;
    ibase_pal_t *pal=xb_interp_pal(ip);pal_fd in,out=-1;int32_t n;uint32_t total=0;
    ibase_file_write tx;
    if(copy) {if(!m_match_kw(p,"FILE"))return CMD_UNKNOWN;p=m_skip_ws(p+4);}
    /* A name left out is asked for (cmd-p01-bare, cmd-p02-answers). */
    if(!*p) {
        static const char *const ask[]={"Enter file name to type: ","Enter old file name: ",
                                        "Enter file name to erase: ","Enter file name to copy from: "};
        if(!d_ask(ip,ask[kind],src,sizeof src))return INTERP_OK;
    } else if(!d_word(&p,src,sizeof src))return d_fail(ec,10);
    if(!d_name(src,sizeof src,""))return d_fail(ec,10);
    if(!erase && !type) {
        int to=m_match_kw(p,"TO");
        /* COPY FILE A B: genuine #36 for the word where TO belongs. */
        if(*p && !to)return d_fail(ec,copy ? 36 : 10);
        p=m_skip_ws(p+to);
        if(!*p) {
            if(!d_ask(ip,copy?"Enter destination file name for copy: ":"Enter name of the new file: ",dst,sizeof dst))
                return INTERP_OK;
        } else if(!d_word(&p,dst,sizeof dst))return d_fail(ec,10);
        if(!d_name(dst,sizeof dst,""))return d_fail(ec,10);
    }
    if(*p)return d_fail(ec,10);
    if(erase) {
        /* ERASE and DELETE FILE report under SET TALK ON and raise no error
         * (genuine III+ 1.1, audit-captures/initech-zzobo-erase). */
        const char *said="\r\nFile has been deleted.";
        if(wa_output_is_open(xb_interp_env(ip),src))said="\r\nCannot erase a file which is open.";
        else if((in=pal->open(pal,src,PAL_RD))<0)said="\r\nFile does not exist.";
        else {
            pal->close(pal,in);
            if(pal->remove(pal,src))return d_fail(ec,29);
        }
        if(set_get_talk(ip))xb_interp_output(ip,said,rt_strlen(said));
        return INTERP_OK;
    }
    for(int a=1;a<=WA_NAREAS;a++) {
        dbf_table *t=wa_table(xb_interp_env(ip),a);
        if(t && m_ci_eq(src,dbf_name(t)))return d_fail(ec,3);
    }
    in=pal->open(pal,src,PAL_RD);
    if(in==-PAL_ENOENT && copy)return xb_interp_say(ip,1);     /* cmd-p07-missing */
    if(in<0)return d_fail(ec,in==-PAL_ENOENT?1:29);
    if(!copy && !type) {
        pal->close(pal,in);
        out=pal->open(pal,dst,PAL_RD);if(out>=0){pal->close(pal,out);return d_fail(ec,7);}
        rc=pal->rename(pal,src,dst);return rc?d_fail(ec,29):INTERP_OK;
    }
    if(copy) {
        if(d_destination(ip,dst,ec)) {pal->close(pal,in);return -INTERP_ERR_EVAL;}
        if(ibase_file_begin(&tx,pal,dst)){pal->close(pal,in);return d_fail(ec,29);}
        out=tx.fd;
    } else {
        rc=d_type(ip,in);
        if(pal->close(pal,in) && !rc)rc=29;
        return rc?d_fail(ec,rc):INTERP_OK;
    }
    while((n=pal->read(pal,in,buf,sizeof buf))>0) {
        if(pal->write(pal,out,buf,(uint32_t)n)!=n){rc=56;break;}
        total+=(uint32_t)n;
    }
    if(n<0)rc=29;
    /* DML-11 real COPY FILE rounds the DOS block copy to 512 bytes,
     * zero-filling its final short block; the source is left byte-identical. */
    if(copy && !rc && total%512) {
        uint32_t pad=512-total%512;rt_memset(buf,0,pad);
        if(pal->write(pal,out,buf,pad)!=(int32_t)pad)rc=56;
    }

    if(pal->close(pal,in) && !rc)rc=29;
    if(out>=0){
        if(rc)ibase_file_abort(&tx);
        else if(ibase_file_commit(&tx,0))rc=29;
    }
    if(!rc && set_get_talk(ip)) {                              /* cmd-p02-answers */
        xb_interp_output(ip,"\r\n",2);dec_format((double)((total+511u)&~511u),7,0,buf);
        xb_interp_output(ip,buf,rt_strlen(buf));xb_interp_output(ip," bytes copied",13);
    }
    return rc?d_fail(ec,rc):INTERP_OK;
}

/* RUN / ! <system command> (initech-n8q8). HELP.DBS _RUN/! via dbase3-decomp
 * specs/commands/programming-and-io.md Sec 16: the rest of the line goes
 * LITERALLY to a second COMMAND.COM, which owns any `> file` redirection;
 * control then returns to dBASE. Real III+ DML-16 (mint/golden/run/GOLD.OUT):
 * RUN puts two CR LF pairs in the ALTERNATE transcript and RECNO()/RECCOUNT()
 * survive it (the table is never closed). The golden cannot show which side of
 * the child each pair falls on (the child's output went to its own file);
 * one before and one after is AUTHORED. Error 92 "Unable to load COMMAND.COM."
 * (spec/ibase/dbase_msg_codes.tsv) when the PAL has no processor. */
static IBASE_OVL_TEXT(file) int d_run(xb_interp *ip,const char *args,int *ec)
{
    ibase_pal_t *pal=xb_interp_pal(ip);
    xb_interp_output(ip,"\r\n",2);
    if(!pal->exec || pal->exec(pal,args)<0)return d_fail(ec,92);
    xb_interp_output(ip,"\r\n",2);
    return INTERP_OK;
}

/* APPEND FROM DBF: Using III+ U5-28 (name matching, differing field order,
 * deleted-row rules and per-field truncation); DML-08 is the independent file.
 * Each record is persisted before proceeding. Previously appended records are
 * never rolled back if a later input/write fails; there is no invented batch
 * transaction. Data and all indexes complete together for each source row. */
/* APPEND FROM <file> [FOR <cond>] [SDF | DELIMITED [WITH <c> | WITH BLANK]],
 * genuine dBASE III PLUS 1.1 (audit-captures/initech-204m7, initech-204m7-text).
 * A table gives the fields the two have in common, converted where the types
 * differ and with memos copied to this table's .DBT; with none in common
 * nothing is added. Deleted source rows come in unmarked (SET DELETED ON
 * leaves them out). SDF copies each line's bytes over the fields; DELIMITED
 * reads comma (or, WITH BLANK, blank) separated values. In text a line ends
 * at LF, CR is ignored, 1A ends the file, and a last line cut off by the end
 * of the file without either is not added. FOR is asked of the new record.
 * The pointer ends on the last record; TALK prints "<n> records added". */
#define D_IN_EOF (-1)
#define D_IN_MARK (-2)
enum { D_APP_DIF=3, D_APP_SYLK, D_APP_WKS };
enum { D_CELL_TEXT, D_CELL_NUMBER, D_CELL_LOGICAL };

typedef struct {
    char text[256];
    double number;
    unsigned row,col,len;
    int kind;
} d_import_cell;

typedef struct {
    dbf_table *src;dbt_file *memo;
    int mode,map[128],error,has_for,for_failed,kept;char delim;uint32_t r;
    char forc[M_MAX_EXPR+1];xb_val in[128];
    ibase_pal_t *pal;pal_fd fd;int32_t n,at;int c;uint8_t buf[512];
    d_import_cell sheet;
    unsigned sheet_rows,sheet_cols;
    int sheet_ready;
} d_append;
static IBASE_OVL_TEXT(file) int d_in_byte(d_append *a)
{
    if(a->at>=a->n) {
        a->at=0;a->n=a->pal->read(a->pal,a->fd,a->buf,sizeof a->buf);
        if(a->n<=0) { if(a->n<0)a->error=29;return D_IN_EOF; }
    }
    return a->buf[a->at++];
}
static IBASE_OVL_TEXT(file) void d_in_next(d_append *a)
{
    if(a->c<0)return;
    do { a->c=d_in_byte(a); } while(a->c=='\r');
    if(a->c==0x1a)a->c=D_IN_MARK;
}
static IBASE_OVL_TEXT(file) int d_in_line(const d_append *a) { return a->c>=0 && a->c!='\n'; }
/* The next DELIMITED value; -1 when the line has no more. Only a value for a
 * field that is not Numeric is taken out of its quotes. */
static IBASE_OVL_TEXT(file) int d_in_value(d_append *a,char type,char *out)
{
    int n=0,sep=a->delim?',':' ';
    if(!d_in_line(a))return -1;
    while(a->c==' ')d_in_next(a);
    if(type!='N' && a->delim && a->c==(uint8_t)a->delim) {
        for(d_in_next(a);d_in_line(a) && a->c!=(uint8_t)a->delim;d_in_next(a))if(n<255)out[n++]=(char)a->c;
        while(d_in_line(a) && (d_in_next(a),a->c!=sep)) { }
    } else for(;d_in_line(a) && a->c!=sep;d_in_next(a))if(n<255)out[n++]=(char)a->c;
    if(a->c==sep)d_in_next(a);
    return n;
}
static IBASE_OVL_TEXT(file) int d_call(xb_interp *ip,const char *fn,const xb_val *args,int n,xb_val *out)
{
    int code=0;
    return xb_call_builtin(fn,(uint16_t)rt_strlen(fn),args,n,xb_interp_ctx(ip),out,&code)?(code?code:9):0;
}
/* One value of another table into field i; types that do not convert leave
 * it blank. */
static IBASE_OVL_TEXT(file) int d_append_value(xb_interp *ip,d_append *a,dbf_table *tbl,uint32_t rec,int i)
{
    const dbf_field_t *f=dbf_field(tbl,i),*from=dbf_field(a->src,a->map[i]);
    const xb_val *v=&a->in[a->map[i]];
    xb_val w=*v,args[3];char letter[256];int rc=0;
    if(f->type=='L') {
        if(from->type=='L')w=xb_c(v->t==XB_L && v->u.l?"T":"F",1);
        else if(from->type!='C')return 0;
        else w.u.c.len=1;
        rc=dbf_replace_bytes(tbl,rec,i,&w);
        return rc?m_write_error(rc):0;
    }
    if(f->type!=from->type) {
        args[0]=*v;
        if(f->type=='C' && from->type=='N') {
            args[1]=xb_n(f->field_len);args[2]=xb_n(from->dec_count);
            rc=d_call(ip,"STR",args,3,&w);
        } else if(f->type=='C' && from->type=='D')rc=d_call(ip,"DTOC",args,1,&w);
        else if(f->type=='C' && from->type=='L') {
            /* the stored letter, blank when it is */
            if(d_raw(a->src,a->r,a->map[i],letter))return 29;
            w=xb_c(letter,1);
        }
        else if(f->type=='N' && from->type=='C')w=xb_n(dec_parse(v->u.c.p,(int)v->u.c.len));
        else if(f->type=='D' && from->type=='C')rc=d_call(ip,"CTOD",args,1,&w);
        else return 0;
        if(rc)return rc;
    }
    rc=dbf_replace(tbl,rec,i,&w);
    return rc?m_write_error(rc):0;
}
static IBASE_OVL_TEXT(file) int d_sheet_line(d_append *a,char *out,unsigned cap)
{
    unsigned n=0;
    while(d_in_line(a)) {
        if(n+1==cap)return -18;
        out[n++]=(char)a->c;
        d_in_next(a);
    }
    out[n]=0;
    if(a->c!='\n')return -(a->error?a->error:4);
    d_in_next(a);
    return (int)n;
}
static IBASE_OVL_TEXT(file) unsigned d_sheet_uint(const char *s)
{
    unsigned n=0;
    while(*s>='0' && *s<='9' && n<=65535u)n=n*10u+(unsigned)(*s++-'0');
    return n;
}
static IBASE_OVL_TEXT(file) int d_dif_open(d_append *a)
{
    char label[32],pair[64],text[256];
    unsigned vectors=0;
    int table=0,tuples=0;
    if(a->c<0)return a->error?a->error:4;
    while(d_sheet_line(a,label,sizeof label)>=0 &&
          d_sheet_line(a,pair,sizeof pair)>=0 &&
          d_sheet_line(a,text,sizeof text)>=0) {
        if(pair[0]!='0' || pair[1]!=',')break;
        if(!table) {
            if(!m_ci_eq(label,"TABLE") || d_sheet_uint(pair+2)!=1)break;
            table=1;
        } else if(m_ci_eq(label,"TUPLES"))tuples=1;
        else if(m_ci_eq(label,"VECTORS"))vectors=d_sheet_uint(pair+2);
        else if(m_ci_eq(label,"DATA")) {
            if(!tuples || !vectors || vectors>65535u)break;
            a->sheet_cols=vectors;
            return 0;
        }
    }
    return a->error?a->error:115;
}
static IBASE_OVL_TEXT(file) int d_dif_ready(d_append *a)
{
    char pair[24],marker[16];
    if(d_sheet_line(a,pair,sizeof pair)<0 || d_sheet_line(a,marker,sizeof marker)<0)return -(a->error?a->error:4);
    if(!m_ci_eq(pair,"-1,0"))return -116;
    if(m_ci_eq(marker,"EOD"))return 0;
    return m_ci_eq(marker,"BOT")?1:-116;
}
static IBASE_OVL_TEXT(file) int d_dif_cell(d_append *a,d_import_cell *v)
{
    char pair[260];
    int n=d_sheet_line(a,pair,sizeof pair),len;
    if(n<0)return a->error?a->error:116;
    len=d_sheet_line(a,v->text,sizeof v->text);
    if(len<0)return a->error?a->error:116;
    v->kind=D_CELL_TEXT;
    if(!m_ci_eq(pair,"1,0")) {
        if(n<2 || pair[0]!='0' || pair[1]!=',')return pair[0]=='-'?116:117;
        if(!pair[2])return 116;          /* COPY's blank date in cmd-q08-dif */
        if(m_ci_eq(v->text,"TRUE") || m_ci_eq(v->text,"FALSE")) {
            v->kind=D_CELL_LOGICAL;
            v->number=m_ci_eq(v->text,"TRUE");
        } else if(!m_ci_eq(v->text,"V"))return 118;
        len=n-2;
        if((unsigned)len>=sizeof v->text)return 116;
        rt_memcpy(v->text,pair+2,(unsigned)len);
    } else {
        if(len<2 || v->text[0]!='"' || v->text[len-1]!='"')return 118;
        len-=2;
        for(int i=0;i<len;i++)v->text[i]=v->text[i+1];
    }
    v->len=(unsigned)len;
    return 0;
}

static IBASE_OVL_TEXT(file) int d_sylk_open(d_append *a)
{
    char line[256];
    int len=d_sheet_line(a,line,sizeof line);
    return len>=3 && a->c>=0 && line[0]=='I' && line[1]=='D' && line[2]==';'?0:a->error?a->error:119;
}
static IBASE_OVL_TEXT(file) int d_sylk_value(d_import_cell *v,const char **token)
{
    const char *p=*token;
    unsigned len=0;
    v->kind=D_CELL_TEXT;
    if(*p=='"') {
        p++;
        for(;;) {
            char c=*p++;
            if(!c)return 121;
            if(c=='"') {
                if(*p!='"')break;
                p++;
            }
            if(len<sizeof v->text)v->text[len++]=c;
        }
    } else {
        while(*p==' ')p++;
        while(*p && *p!=';') {
            if(len<sizeof v->text)v->text[len++]=*p;
            p++;
        }
        v->kind=D_CELL_NUMBER;
        v->number=dec_parse(v->text,(int)len);
    }
    v->len=len;
    *token=p;
    return 0;
}
static IBASE_OVL_TEXT(file) int d_sylk_next(d_append *a)
{
    d_import_cell *v=&a->sheet;
    char line[1024];
    int n;
    while((n=d_sheet_line(a,line,sizeof line))>=0) {
        int kind=line[0],value=0;
        const char *p=line+1;
        if(kind=='E' && !*p)return 0;
        if(kind!='C' && kind!='B')continue;
        if(*p!=';')return -121;
        while(*p==';') {
            int k=*++p;
            if(!k)break;
            p++;
            if(k=='Y' || k=='X') {
                unsigned n=d_sheet_uint(p);
                if(!n || n>65535u)return kind=='B'?-120:-121;
                if(kind=='B') {
                    if(k=='X')a->sheet_cols=n;
                    else a->sheet_rows=n;
                } else if(k=='Y')v->row=n;
                else v->col=n;
            }
            if(k=='K' && kind=='C') {
                int rc=d_sylk_value(v,&p);
                if(rc)return -rc;
                if(*p && *p!=';')return -121;
                value=1;
            } else while(*p && *p!=';')p++;
        }
        if(kind=='B')continue;
        if(!value || !v->row || !v->col ||
           (a->sheet_rows && v->row>a->sheet_rows) ||
           (a->sheet_cols && v->col>a->sheet_cols))return -121;
        return 1;
    }
    return a->error?-a->error:n==-4?-121:n;
}

static IBASE_OVL_TEXT(file) int d_wks_bytes(d_append *a,uint8_t *out,unsigned n)
{
    for(unsigned i=0;i<n;i++) {
        int c=d_in_byte(a);
        if(c<0)return a->error?a->error:4;
        if(out)out[i]=(uint8_t)c;
    }
    return 0;
}
static IBASE_OVL_TEXT(file) unsigned d_wks_u16(const uint8_t *b)
{
    return (unsigned)b[0]|(unsigned)b[1]<<8;
}
static IBASE_OVL_TEXT(file) int d_wks_open(d_append *a)
{
    uint8_t bof[6];
    int rc=d_wks_bytes(a,bof,sizeof bof);
    if(rc)return rc;
    return d_wks_u16(bof)==0 && d_wks_u16(bof+2)==2?0:4;
}
static IBASE_OVL_TEXT(file) int d_wks_next(d_append *a)
{
    d_import_cell *v=&a->sheet;
    uint8_t header[4],cell[13];
    for(;;) {
        int rc=d_wks_bytes(a,header,4);
        unsigned type,len;
        if(rc)return -rc;
        type=d_wks_u16(header);len=d_wks_u16(header+2);
        if(type==1)return len?-4:0;
        if(type<12 || type>16) {
            rc=d_wks_bytes(a,0,len);
            if(rc)return -rc;
            continue;
        }
        if(len<5)return -4;
        rc=d_wks_bytes(a,cell,5);
        if(rc)return -rc;
        v->col=d_wks_u16(cell+1)+1;v->row=d_wks_u16(cell+3)+1;
        len-=5;
        v->kind=D_CELL_TEXT;
        v->len=0;
        if(type==15) {
            int c;
            if(!len)return -4;
            rc=d_wks_bytes(a,cell,1);       /* label alignment prefix */
            if(rc)return -rc;
            for(unsigned i=1;i<len;i++) {
                c=d_in_byte(a);
                if(c<0)return -(a->error?a->error:4);
                if(!c) {
                    rc=d_wks_bytes(a,0,len-i-1);
                    return rc?-rc:1;
                }
                if(v->len<sizeof v->text)v->text[v->len++]=(char)c;
            }
            return -4;
        }
        if(type==12) {
            rc=d_wks_bytes(a,0,len);
            return rc?-rc:1;
        }
        v->kind=D_CELL_NUMBER;
        unsigned n=type==13?2:8;
        if(len<n)return -4;
        rc=d_wks_bytes(a,cell,n);
        if(rc)return -rc;
        if(type==13)v->number=(double)(int16_t)d_wks_u16(cell);
        else rt_memcpy(&v->number,cell,8);
        rc=d_wks_bytes(a,0,len-n);
        return rc?-rc:1;
    }
}

static IBASE_OVL_TEXT(file) int d_sheet_next(d_append *a)
{ return a->mode==D_APP_SYLK?d_sylk_next(a):d_wks_next(a); }

static IBASE_OVL_TEXT(file) int d_sheet_write_value(d_append *a,dbf_table *tbl,uint32_t rec,
                                                     unsigned column,const d_import_cell *cell)
{
    const dbf_field_t *field;
    xb_val value;
    char text[256];
    unsigned len=cell->len;
    int rc;
    if(column>=dbf_nfields(tbl))return 0;
    field=dbf_field(tbl,(int)column);
    if(field->type=='M')return 0;
    if(field->type=='L' && a->mode!=D_APP_SYLK) {
        int yes=cell->kind==D_CELL_LOGICAL && cell->number!=0;
        value=xb_c(yes?"T":"F",1);
    } else if(field->type=='C' && a->mode==D_APP_WKS && cell->kind==D_CELL_NUMBER) {
        unsigned first=0;
        /* III+ moves the rounded number to the start of its ten-cell
         * conversion buffer and leaves the old trailing bytes (q13, q14). */
        dec_format_even(cell->number,10,0,text);
        while(first<10 && text[first]==' ')first++;
        for(unsigned i=0;i+first<10;i++)text[i]=text[i+first];
        value=xb_c(text,10);
    } else if(field->type=='N' && (a->mode==D_APP_WKS ||
                                  (a->mode==D_APP_SYLK && cell->kind==D_CELL_NUMBER))) {
        double n=cell->kind==D_CELL_NUMBER?cell->number:dec_parse(cell->text,(int)len);
        value=xb_n(n);
        rc=dbf_replace(tbl,rec,(int)column,&value);
        return rc?m_write_error(rc):0;
    } else if(field->type=='N' && a->mode==D_APP_DIF && len<field->field_len) {
        unsigned pad=field->field_len-len;
        rt_memset(text,' ',pad);
        rt_memcpy(text+pad,cell->text,len);
        value=xb_c(text,field->field_len);
    } else value=xb_c(cell->text,(uint16_t)len);
    rc=dbf_replace_bytes(tbl,rec,(int)column,&value);
    return rc?m_write_error(rc):0;
}
static IBASE_OVL_TEXT(file) int d_sheet_fill(d_append *a,dbf_table *tbl,uint32_t rec)
{
    int rc;
    if(a->mode==D_APP_DIF) {
        for(unsigned i=0;i<a->sheet_cols;i++) {
            if((rc=d_dif_cell(a,&a->sheet))!=0)return rc;
            if((rc=d_sheet_write_value(a,tbl,rec,i,&a->sheet))!=0)return rc;
        }
    } else {
        unsigned row=a->sheet.row,previous=0;
        do {
            if(!a->sheet.col || a->sheet.col<=previous)return a->mode==D_APP_SYLK?121:4;
            previous=a->sheet.col;
            if((rc=d_sheet_write_value(a,tbl,rec,a->sheet.col-1,&a->sheet))!=0)return rc;
            a->sheet_ready=d_sheet_next(a);
        } while(a->sheet_ready>0 && a->sheet.row==row);
        if(a->sheet_ready==-4 && a->mode==D_APP_WKS) {
            a->sheet_ready=0;
            if(a->sheet.row==row)return M_DROP;
        }
        if(a->sheet_ready<0 && a->sheet.row==row && previous<dbf_nfields(tbl))return -a->sheet_ready;
        if(a->sheet_ready>0 && a->sheet.row<row)return a->mode==D_APP_SYLK?121:4;
    }
    return 0;
}
static IBASE_OVL_TEXT(file) int d_append_fill(xb_interp *ip,void *user,dbf_table *tbl,uint32_t rec)
{
    d_append *a=user;wa_env *env=xb_interp_env(ip);int area=wa_selected(env),rc,nf=dbf_nfields(tbl);
    char text[256];
    a->kept=0;
    if(a->mode>=D_APP_DIF && (rc=d_sheet_fill(a,tbl,rec))!=0)return rc;
    for(int i=0;a->mode<D_APP_DIF && i<nf;i++) {
        const dbf_field_t *f=dbf_field(tbl,i);
        if(f->type=='M')continue;
        if(!a->mode) {
            if(a->map[i]>=0 && dbf_field(a->src,a->map[i])->type!='M' &&
               (rc=d_append_value(ip,a,tbl,rec,i))!=0)return rc;
        } else {
            xb_val v;int n=0;
            if(a->mode==1)for(;n<f->field_len && d_in_line(a);d_in_next(a))text[n++]=(char)a->c;
            else n=d_in_value(a,f->type,text);
            if(n<0)continue;
            if(a->mode==2 && f->type=='N') { v=xb_n(dec_parse(text,n));rc=dbf_replace(tbl,rec,i,&v); }
            else { v=xb_c(text,(uint16_t)n);rc=dbf_replace_bytes(tbl,rec,i,&v); }
            if(rc)return m_write_error(rc);
        }
    }
    if(a->mode && a->mode<D_APP_DIF) {
        while(d_in_line(a))d_in_next(a);
        if(a->error)return a->error;
        if(a->c==D_IN_EOF)return M_DROP;
        if(a->c=='\n')d_in_next(a);
    }
    if(a->has_for) {
        int match=0,code=0;
        (void)wa_refresh(env,area,rec);(void)wa_nav_reset(area);
        if(wa_goto(env,area,rec)!=WA_OK)return 29;
        if(xb_interp_cond(ip,a->forc,&match,&code)!=INTERP_OK) { a->for_failed=1;return code?code:10; }
        if(!match)return M_DROP;
    }
    /* Memos last: a record its FOR refuses leaves no block behind. */
    if(!a->mode && a->memo)for(int i=0;i<nf;i++) {
        const xb_val *raw;uint32_t block,len=0,at=0;uint8_t *memo=0;void *owner=0;
        if(dbf_field(tbl,i)->type!='M' || a->map[i]<0 || dbf_field(a->src,a->map[i])->type!='M')continue;
        raw=&a->in[a->map[i]];
        block=raw->t==XB_M?(uint32_t)dec_parse(raw->u.c.p,(int)raw->u.c.len):0u;
        if(!block)continue;
        if(dbt_read_into(a->memo,block,&owner,&memo,&len)) { pal_owned_free(a->pal,&owner);return 29; }
        rc=dbf_memo_copy(tbl,memo,len,&at);
        pal_owned_free(a->pal,&owner);
        if(!rc)rc=dbf_memo_point(tbl,rec,i,at);
        if(rc)return m_write_error(rc);
    }
    a->kept=1;
    return 0;
}
/* Open the table and pair its fields with this table's by name. */
static IBASE_OVL_TEXT(file) int d_append_open(d_append *a,dbf_table *out,const char *name)
{
    char dbt[132];unsigned n=0,dot;int common=0,memo=0,nf=dbf_nfields(out),rc;
    rc=dbf_open(a->pal,name,&a->src);
    if(rc)return rc==-DBF_ERR_NOENT?1:15;
    if(nf>128 || dbf_nfields(a->src)>128)return 43;
    for(int i=0;i<nf;i++) {
        a->map[i]=d_field(a->src,dbf_field(out,i)->name);
        if(a->map[i]<0)continue;
        common=1;
        if(dbf_field(out,i)->type=='M' && dbf_field(a->src,a->map[i])->type=='M')memo=1;
    }
    if(!common)return M_DROP;
    if(!memo)return 0;
    for(dot=0;name[n];n++) { dbt[n]=name[n];if(name[n]=='.')dot=n;else if(name[n]=='\\'||name[n]==':')dot=0; }
    rt_memcpy(dbt+(dot?dot:n),".DBT",5);
    return dbt_open(a->pal,dbt,0,&a->memo)?41:0;
}
/* On a spreadsheet error III+ writes the completed-row count to the
 * console, but ALTERNATE gets just its line break (q08, q09). */
static IBASE_OVL_TEXT(file) void d_sheet_partial_count(xb_interp *ip,uint32_t added)
{
    ibase_pal_t *pal=xb_interp_pal(ip);
    xb_ctx *ctx=xb_interp_ctx(ip);
    const char *suffix=added==1?" record added":" records added";
    char text[24];
    unsigned n=rt_strlen(suffix),offset=added?7:2;
    xb_interp_output(ip,"\r\n",2);
    if(!xb_interp_console_visible(ip) || !pal->conout)return;
    if(added)dec_format((double)added,7,0,text);
    else rt_memcpy(text,"No",2);
    rt_memcpy(text+offset,suffix,n);
    rt_cursor_advance(&ctx->screen_row,&ctx->screen_col,text,offset+n,1);
    pal->conout(pal,text,offset+n);
}
static IBASE_OVL_TEXT(file) int d_append_from(xb_interp *ip,const char *args,int *ec)
{
    static d_append a;
    wa_env *env=xb_interp_env(ip);int area=wa_selected(env),rc=0,del,batch,code=0;
    dbf_table *out=wa_table(env,area);uint32_t keep=wa_recno(env,area),added=0;
    int eof=wa_eof(env,area),bof=wa_bof(env,area),sheet_body=0;
    char name[128];d_clause cl;const char *p=m_skip_ws(args),*sdf;
    static char head[M_MAX_EXPR+1];
    if(!out)return d_fail(ec,52);
    a.src=0;a.memo=0;a.mode=0;a.delim='"';a.error=0;a.for_failed=0;a.r=0;
    a.pal=xb_interp_pal(ip);a.fd=-1;a.n=a.at=0;a.c=0;
    d_clauses(p+4,D_COPY_KWS,&cl);
    if((sdf=cl.at[D_CL_SDF])!=0) {
        /* Genuine III+ stops reading at SDF: a FOR after it is not applied,
         * one before it is (audit-captures/initech-204m7 B4, B3). */
        a.mode=1;
        if(d_span(head,p+4,sdf)<=0)return d_fail(ec,18);
        d_clauses(head,D_COPY_KWS,&cl);
    }
    p=cl.head;
    if(!*p && !a.mode) {
        if(!d_ask(ip,"Enter file name to append from: ",name,sizeof name))return INTERP_OK;
    } else if(p==cl.head_end) {      /* FOR FN>0 is a file FOR and then text (cmd-p05-more) */
        p=m_skip_ws(m_skip_ws(args)+4);
        (void)d_word(&p,name,sizeof name);
        xb_interp_ctx(ip)->error_tail=(uint16_t)rt_strlen(p);
        return d_fail(ec,36);
    } else if(!d_word(&p,name,sizeof name))return d_fail(ec,10);
    if(p<cl.head_end || cl.stray)return d_fail(ec,36);
    for(int k=D_CL_WHILE;k<=D_CL_FIELDS;k++)if(cl.at[k])return d_fail(ec,36);
    if(cl.at[D_CL_STRUCTURE])return d_fail(ec,36);
    if(cl.at[D_CL_TYPE] && !*cl.at[D_CL_TYPE] && !a.mode)return d_fail(ec,10);
    if(!a.mode && !d_type_word(&cl))return d_fail(ec,36);
    for(int k=D_CL_DIF;k<=D_CL_WKS;k++)if(cl.at[k]) {
        if(a.mode || cl.at[k]!=cl.end[k])return d_fail(ec,36);
        a.mode=D_APP_DIF+k-D_CL_DIF;
    }
    if(cl.at[D_CL_DELIMITED]) {
        const char *w=cl.at[D_CL_DELIMITED],*end=cl.end[D_CL_DELIMITED];
        if(a.mode>=D_APP_DIF)return d_fail(ec,36);
        if(!a.mode)a.mode=2;
        if(w!=end) {
            if(!m_match_kw(w,"WITH"))return d_fail(ec,36);
            w=m_skip_ws(w+m_match_kw(w,"WITH"));
            if(w>=end)return d_fail(ec,36);
            if(rt_kw_word(w,"BLANK\0",(int *)0)==0)a.delim=0;
            else if(m_skip_ws(w+1)<end)return d_fail(ec,36);
            else a.delim=*w;
        }
    }
    a.has_for=0;
    if(cl.at[D_CL_FOR] && (a.has_for=d_span(a.forc,cl.at[D_CL_FOR],cl.end[D_CL_FOR]))<=0)return d_fail(ec,a.has_for<0?18:10);
    {
        static const char *const extension[]={".DBF",".TXT",".TXT",".DIF","",".WKS"};
        if(!d_name(name,sizeof name,extension[a.mode]))return d_fail(ec,10);
    }
    if(wa_output_is_open(env,name))return d_fail(ec,3);
    if(a.mode) {
        a.fd=a.pal->open(a.pal,name,PAL_RD);
        if(a.fd<0)return d_fail(ec,a.fd==-PAL_ENOENT?1:29);
        if(a.mode!=D_APP_WKS)d_in_next(&a);
        a.sheet_ready=0;a.sheet_rows=0;a.sheet_cols=0;
        a.sheet.row=0;a.sheet.col=0;
        if(a.mode==D_APP_DIF)rc=d_dif_open(&a);
        else if(a.mode==D_APP_SYLK)rc=d_sylk_open(&a);
        else if(a.mode==D_APP_WKS)rc=d_wks_open(&a);
        else rc=a.error;
        if(!rc && a.mode>D_APP_DIF)a.sheet_ready=d_sheet_next(&a);
    } else rc=d_append_open(&a,out,name);
    /* Without an index the new records are published together: one table
     * write instead of one for each record. What was completed before a
     * failure is still written, as record by record. */
    batch=wa_index_count(env,area)==0;
    while(!rc) {
        if(a.mode>=D_APP_DIF) {
            int ready=a.mode==D_APP_DIF?d_dif_ready(&a):a.sheet_ready;
            if(ready<=0) {rc=-ready;break;}
            sheet_body=1;
        } else if(a.mode?a.c<0:a.r>=dbf_nrec(a.src))break;
        if(!a.mode) {
            if(dbf_read_rec(a.src,++a.r,a.in,&del)) { rc=29;break; }
            if(del && wa_get_deleted(env))continue;
        }
        if(!batch) {
            if(m_append_record(ip,d_append_fill,&a,&code))rc=code?code:1001;
            else if(a.kept)added++;
            continue;
        }
        rc=dbf_append_blank(out);
        if(rc) { rc=rc==-DBF_ERR_NOMEM?43:m_write_error(rc);break; }
        rc=d_append_fill(ip,&a,out,dbf_nrec(out));
        if(rc) { dbf_drop_last(out);if(rc==M_DROP)rc=0; }
        else added++;
    }
    if(rc==M_DROP)rc=0;
    dbt_close(a.memo);if(a.src)dbf_close(a.src);
    if(a.fd>=0)a.pal->close(a.pal,a.fd);
    if(batch && added && (code=dbf_flush(out))!=0) {
        rc=m_write_error(code);(void)dbf_reload_records(out);
    }
    (void)wa_refresh(env,area,keep);(void)wa_nav_reset(area);
    if(a.for_failed || (rc && !added && !a.r && !a.mode)) {
        /* A refused FOR leaves the pointer where it was. */
        if(keep && keep<=dbf_nrec(out))(void)wa_nav_goto(env,area,keep);
        wa_nav_set_eof(env,area,eof);wa_nav_set_bof(env,area,bof);
    } else if(rc || !dbf_nrec(out)) {
        /* A refused APPEND leaves no record current (initech-2cebk). */
        if(!dbf_nrec(out) || wa_nav_go_bottom(env,area)!=NAV_OK || wa_nav_skip(env,area,1)!=NAV_OK || !wa_eof(env,area))
            wa_nav_set_eof(env,area,1);
        wa_nav_set_bof(env,area,0);
    } else (void)wa_nav_goto(env,area,dbf_nrec(out));
    if(rc) {
        if(sheet_body && set_get_talk(ip))d_sheet_partial_count(ip,added);
        return d_fail(ec,rc);
    }
    m_talk_count(ip,added,"added");
    return INTERP_OK;
}

/* Overlay FILE (initech-5etom.1; docs/design/ibase-overlays.md Sec 3): the
 * cold mutation verbs. `k` is a MUT_OP_* operation id -- stable numbers owned by
 * this overlay, NOT the row position in mutate_verbs.def (initech-1x6x2.4);
 * each case returns exactly what the hook returned for that verb before the split. */
enum { MUT_OP_TYPE = 0, MUT_OP_RENAME = 1, MUT_OP_ERASE = 2, MUT_OP_COPY = 3,
       MUT_OP_RUN = 4, MUT_OP_BANG = 5, MUT_OP_SORT = 6, MUT_OP_TOTAL = 7,
       MUT_OP_INDEX = 8, MUT_OP_REINDEX = 9, MUT_OP_APPEND_FROM = 11,
       MUT_OP_PACK = 14, MUT_OP_ZAP = 15,
       MUT_OP_COUNT = 16, MUT_OP_SUM = 17, MUT_OP_AVERAGE = 18,
       MUT_OP_COPY_TO = 19, MUT_OP_COPY_STRUCTURE = 20,
       MUT_OP_JOIN = 21, MUT_OP_UPDATE = 22, MUT_OP_CREATE_FROM = 23 };
static IBASE_OVL_TEXT(file) int mutate_ovl_entry(int k, xb_interp *ip, const char *args, int *ec)
{
    int rc;
    switch (k) {
    case MUT_OP_TYPE: case MUT_OP_RENAME: case MUT_OP_ERASE: case MUT_OP_COPY: /* TYPE RENAME ERASE COPY FILE */
        return d_file(ip,k,args,ec);
    case MUT_OP_RUN: case MUT_OP_BANG:          /* RUN ! */
        return d_run(ip,args,ec);
    case MUT_OP_SORT:  return d_sort(ip,args,ec);
    case MUT_OP_TOTAL: return d_total(ip,args,ec);
    case MUT_OP_INDEX: case MUT_OP_REINDEX: {   /* INDEX REINDEX */
        wa_env *env=xb_interp_env(ip);int old=wa_bypass_fields(env,1);
        rc=d_index(ip,args,k==MUT_OP_REINDEX,ec);wa_bypass_fields(env,old);
        return rc;
    }
    case MUT_OP_APPEND_FROM: rc = d_append_from(ip,args,ec); break;   /* APPEND FROM */
    case MUT_OP_PACK: rc = m_pack(ip, ec); break;
    case MUT_OP_ZAP: rc = m_zap(ip, ec); break;
    case MUT_OP_COUNT: case MUT_OP_SUM: case MUT_OP_AVERAGE:
        rc = d_tally_run(ip, k - MUT_OP_COUNT, args, ec); break;
    case MUT_OP_COPY_TO: case MUT_OP_COPY_STRUCTURE:
        rc = d_copy_run(ip, k == MUT_OP_COPY_STRUCTURE, args, ec); break;
    case MUT_OP_JOIN: rc = d_join(ip, args, ec); break;
    case MUT_OP_UPDATE: rc = d_update(ip, args, ec); break;
    case MUT_OP_CREATE_FROM: return d_create_from(ip, args, ec);
    default: return CMD_UNKNOWN;
    }
    return (rc == INTERP_OK) ? CMD_OK : rc;
}
IBASE_OVL_HEADER(file, IBASE_OVL_FILE, mutate_ovl_entry);

static int m_replace(xb_interp *ip, const char *args, int *ec)
{
    m_clauses mc;
    wa_env *env=xb_interp_env(ip);
    int old,rc;
    if((rc=m_split_clauses(ip,args,&mc))!=0) { if(ec) *ec=rc; return -INTERP_ERR_EVAL; }
    if ((rc = xb_interp_ensure_table(ip, ec)) <= 0) return rc;
    if (mc.has_for && (rc = m_check_cond(ip, mc.forcond, ec)) != INTERP_OK) return rc;
    if (mc.has_while && (rc = m_check_cond(ip, mc.whilecond, ec)) != INTERP_OK) return rc;
    old=wa_include_deleted(env,mc.scope_kind==MS_RECORD || mc.scope_kind==MS_NEXT || (mc.scope_kind==MS_DEFAULT && !mc.has_for && !mc.has_while));
    rc=m_replace_impl(ip,&mc,ec);
    wa_include_deleted(env,old);
    return rc;
}

static int m_delete_recall(xb_interp *ip, const char *args, int want_delete, int *ec)
{
    m_clauses mc;
    wa_env *env=xb_interp_env(ip);
    int area=wa_selected(env);
    uint32_t recno;
    int old,rc;
    if((rc=m_split_clauses(ip,args,&mc))!=0 || (mc.head[0] && (rc=36)!=0)) { if(ec) *ec=rc; return -INTERP_ERR_EVAL; }
    if ((rc = xb_interp_ensure_table(ip, ec)) <= 0) return rc;
    if (mc.has_for && (rc = m_check_cond(ip, mc.forcond, ec)) != INTERP_OK) return rc;
    if (mc.has_while && (rc = m_check_cond(ip, mc.whilecond, ec)) != INTERP_OK) return rc;
    recno=wa_recno(env,area);
    old=wa_include_deleted(env,mc.scope_kind==MS_RECORD || mc.scope_kind==MS_NEXT || (mc.scope_kind==MS_DEFAULT && !mc.has_for && !mc.has_while));
    rc=m_delete_recall_impl(ip,&mc,want_delete,ec);
    if(rc)m_reject_records(env,area,recno);
    wa_include_deleted(env,old);
    return rc;
}
/* Verb handlers, one per row of mutate_verbs.def (initech-1x6x2.4). Each
 * returns the hook's final code (CMD_OK == INTERP_OK == 0). */
/* One shared overlay call site (a per-verb IBASE_OVL_CALL expansion costs ~30 B each). */
static __attribute__((noinline)) int mutate_cold(xb_interp *ip, const char *args, int *ec, int op)
{ return IBASE_OVL_CALL(IBASE_OVL_FILE, mutate_ovl_entry, op, ip, args, ec); }
#define MUT_COLD(name, op) \
    static int name(xb_interp *ip, const char *args, int *ec) \
    { return mutate_cold(ip, args, ec, op); }
MUT_COLD(mv_type, MUT_OP_TYPE)
MUT_COLD(mv_rename, MUT_OP_RENAME)
MUT_COLD(mv_erase, MUT_OP_ERASE)
MUT_COLD(mv_run, MUT_OP_RUN)
MUT_COLD(mv_bang, MUT_OP_BANG)
MUT_COLD(mv_sort, MUT_OP_SORT)
MUT_COLD(mv_total, MUT_OP_TOTAL)
MUT_COLD(mv_index, MUT_OP_INDEX)
MUT_COLD(mv_reindex, MUT_OP_REINDEX)
MUT_COLD(mv_zap, MUT_OP_ZAP)
#undef MUT_COLD

static int mv_pack(xb_interp *ip, const char *args, int *ec)
{
    int rc = xb_interp_ensure_table(ip, ec);
    if (rc <= 0) return rc;
    return mutate_cold(ip, args, ec, MUT_OP_PACK);
}

/* COUNT, SUM, AVERAGE ask for a table first, as genuine III+ does. */
static int mv_tally(xb_interp *ip, const char *args, int *ec, int op)
{
    int rc = xb_interp_ensure_table(ip, ec);
    if (rc <= 0) return rc;
    return mutate_cold(ip, args, ec, op);
}
static int mv_count(xb_interp *ip, const char *args, int *ec) { return mv_tally(ip, args, ec, MUT_OP_COUNT); }
static int mv_sum(xb_interp *ip, const char *args, int *ec) { return mv_tally(ip, args, ec, MUT_OP_SUM); }
static int mv_average(xb_interp *ip, const char *args, int *ec) { return mv_tally(ip, args, ec, MUT_OP_AVERAGE); }
static int mv_join(xb_interp *ip, const char *args, int *ec) { return mv_tally(ip, args, ec, MUT_OP_JOIN); }
/* CREATE <file> FROM <file>; every other CREATE belongs to struct.c, report.c. */
static int mv_create(xb_interp *ip, const char *args, int *ec)
{
    const char *s = m_skip_ws(args);
    while (*s && !m_isspace(*s)) s++;
    s = m_skip_ws(s);
    if (!m_match_kw(s, "FROM") || !*m_skip_ws(s + m_match_kw(s, "FROM"))) return CMD_UNKNOWN;
    return mutate_cold(ip, args, ec, MUT_OP_CREATE_FROM);
}
static int mv_update(xb_interp *ip, const char *args, int *ec) { return mv_tally(ip, args, ec, MUT_OP_UPDATE); }

static inline __attribute__((always_inline)) int mv_copy(xb_interp *ip, const char *args, int *ec)
{
    /* COPY FILE, COPY [clauses] TO and COPY STRUCTURE [EXTENDED] TO; other
     * phrases are genuine III+'s #36 (initech-y29t4-paths, -gm5-copy2). */
    const char *s = m_skip_ws(args);
    int rc;
    if (m_match_kw(s, "FILE")) return mutate_cold(ip, args, ec, MUT_OP_COPY);
    rc = xb_interp_ensure_table(ip, ec);
    if (rc <= 0) return rc;
    if (!m_match_kw(s, "STRUCTURE")) return mutate_cold(ip, args, ec, MUT_OP_COPY_TO);
    return mutate_cold(ip, m_skip_ws(s + m_match_kw(s, "STRUCTURE")), ec, MUT_OP_COPY_STRUCTURE);
}
static inline __attribute__((always_inline)) int mv_replace(xb_interp *ip, const char *args, int *ec)
{
    int rc = m_replace(ip, args, ec);
    return (rc == INTERP_OK) ? CMD_OK : rc;
}
static inline __attribute__((always_inline)) int mv_append(xb_interp *ip, const char *args, int *ec)
{
    int rc;
    if (m_match_kw(m_skip_ws(args),"FROM"))  /* APPEND FROM is cold */
        return mutate_cold(ip, args, ec, MUT_OP_APPEND_FROM);
    rc = m_append(ip, args, ec);
    return (rc == INTERP_OK) ? CMD_OK : rc;
}
static inline __attribute__((always_inline)) int mv_delete(xb_interp *ip, const char *args, int *ec)
{
    int rc;
    if (rt_kw_word(args, "FILE\0", (int *)0) == 0) return mv_erase(ip, m_skip_ws(args + 4), ec);
    rc = m_delete_recall(ip, args, /*want_delete=*/1, ec);
    return (rc == INTERP_OK) ? CMD_OK : rc;
}
static inline __attribute__((always_inline)) int mv_recall(xb_interp *ip, const char *args, int *ec)
{
    int rc = m_delete_recall(ip, args, /*want_delete=*/0, ec);
    return (rc == INTERP_OK) ? CMD_OK : rc;
}

/* Rows come from mutate_verbs.def: MUTATE_VERB(KEYWORD, handler). Row order is
 * the 4-letter-abbreviation tie-break (earlier row wins, as rt_kw_index). */
#define MUTATE_VERB(kw, fn) kw "\0"
static const char __attribute__((aligned(1))) mutate_verb_kw[] =
#include "mutate_verbs.def"
    ;
#undef MUTATE_VERB

static int mutate_cmd_hook(void *user, xb_interp *ip,
                           const char *verb, const char *args, int *err_code)
{
    int k;
    (void)user;
    if (err_code) *err_code = 0;
    if (!ip || !verb)
        return CMD_UNKNOWN;

    k = rt_kw_index(verb, mutate_verb_kw);
    {
        enum { MV_BASE = __COUNTER__ + 1 };
#define MUTATE_VERB(kw, fn) case __COUNTER__ - MV_BASE: return fn(ip, args, err_code);
        switch (k) {
#include "mutate_verbs.def"
        default: break;
        }
#undef MUTATE_VERB
    }
    return CMD_UNKNOWN;
}

/* ===================================================================== */
/* Public registration                                                    */
/* ===================================================================== */

/*
 * mutate_register: install the mutation module into ip's command-hook chain.
 * The interpreter / REPL / oracle calls this once after xb_interp_make. Returns
 * INTERP_OK or a negative interp_err (chain full). Mirrors query_register.
 */
int mutate_register(xb_interp *ip);

int mutate_register(xb_interp *ip)
{
    return xb_interp_add_cmd_hook(ip, mutate_cmd_hook, (void *)0);
}
