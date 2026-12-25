/*
 * os/ibase/cmd/query.c -- IBASE (InitechBase) query / display command module.
 *                          Step S5.4 (Phase 5 interpreter).
 *
 * THE ARTIFACT (CLAUDE.md CLAUDE.md, The constitution): freestanding (-ffreestanding -nostdlib). Uses
 * ONLY <stdint.h> and the ibase/ engine headers. No libc, no int 0x21 -- every
 * byte of OS contact goes through the PAL carried by the interpreter (console
 * output via pal->conout). Memory is fixed/static (no malloc). ASCII-clean
 * (CLAUDE.md, The constitution). Fail loud (CLAUDE.md, The constitution). Reproducible (CLAUDE.md, The constitution).
 *
 * dBASE III PLUS 1.1 ONLY (plan Sec 2.C).
 *
 * WHAT THIS IS (the S5.4 contract): a single xb_cmd_hook registered into the
 * executor's command-hook CHAIN (interp.h xb_interp_add_cmd_hook). It adds the
 * QUERY/DISPLAY verbs without editing flow.c:
 *
 *   LIST    [<scope>] [<expr list>] [FOR <cond>] [WHILE <cond>] [OFF]
 *   DISPLAY [<scope>] [<expr list>] [FOR <cond>] [WHILE <cond>] [OFF]
 *   ?  [<expr list>]      (leading CR/LF, then the values, then a newline)
 *   ?? [<expr list>]      (no leading CR/LF)
 *   LOCATE [<scope>] [FOR <cond>] [WHILE <cond>]   (first match; sets RECNO+FOUND)
 *   CONTINUE                                        (re-applies the LOCATE FOR only)
 *   SEEK <expr>           (indexed search on the master index; sets RECNO+FOUND)
 *   FIND <literal>        (legacy indexed search; argument is an unquoted literal)
 *
 * SCOPE / FOR / WHILE (navigation-query-display.md "Scope, FOR, and WHILE"):
 *   scope = RECORD <n> | NEXT <n> | REST | ALL.
 *   LIST default scope = ALL (implicit GO TOP); DISPLAY default = current record.
 *   LOCATE default scope = ALL (implicit GO TOP).
 *   FOR <cond>:   visit EVERY record in scope; process those where cond is .T.
 *                 (does NOT stop at the first false).
 *   WHILE <cond>: process records only WHILE cond is .T.; STOP at the first false.
 *   A <cond> MUST evaluate to Logical (XB_L) -- else fail loud #37 (no truthiness).
 *
 * LOCATE / CONTINUE (the headline S5.4 rule):
 *   LOCATE FOR <cond> [scope] finds the FIRST matching record (sets RECNO, FOUND
 *   .T., EOF .F.); on no match the area is at EOF, FOUND .F., EOF .T.
 *   CONTINUE re-applies ONLY the stored FOR condition (NOT the WHILE, NOT the
 *   scope) from the record AFTER the current one, forward to the next match or
 *   EOF. CONTINUE with no prior LOCATE in this area is fail loud #42 "CONTINUE
 *   without LOCATE." [navigation-query-display.md CONTINUE: "re-applies only the
 *   FOR condition ... does NOT re-apply the original scope ... or the WHILE".]
 *
 * SEEK / FIND:
 *   Resolve through the master (controlling) index via ndx_seek; set RECNO to the
 *   landing recno and FOUND per the match, EOF on no match. No master index =>
 *   fail loud #26 "Database is not indexed." SEEK takes an EXPRESSION (evaluated;
 *   its type must match the key type); FIND takes a bare unquoted literal char
 *   string. SET EXACT (ctx->set_exact) governs the char begins-with vs exact rule
 *   inside ndx_seek (III+ default OFF).
 *
 * FOUND() (un-gating S3.6b): every SEEK/FIND/LOCATE/CONTINUE calls wa_set_found
 * so the FOUND() built-in (read through the DB-cursor vtable wac_found) reflects
 * the last search. GO/SKIP/LIST/DISPLAY/? do NOT touch FOUND().
 *
 * GATED (loud-skip; plan Sec 7 / GAPS secP): SET FILTER / SET DELETED interaction
 *   with scope (SET FILTER/DELETED are S5.6 -- not yet implemented; the walk sees
 *   every physical record), and any mint-only transcript edge. The oracle prints
 *   a loud skip for those, never a silent pass.
 *
 * Ref (CLAUDE.md, The constitution):
 *   - ../dbase3-decomp/specs/commands/navigation-query-display.md (LIST/DISPLAY,
 *     ?/??, LOCATE, CONTINUE, SEEK, FIND; the scope/FOR/WHILE grammar; pointer +
 *     FOUND/EOF effects; the CONTINUE FOR-only rule).
 *   - spec/ibase/dbase_msg_codes.tsv (#26 not indexed, #37 not logical, #42
 *     CONTINUE without LOCATE).
 *   - os/ibase/include/ibase/interp.h (the xb_cmd_hook contract + chain).
 *   - os/ibase/include/ibase/workarea.h (wa_recno/wa_nrec/wa_eof/wa_goto/
 *     wa_table/wa_index/wa_master_order/wa_set_found).
 *   - os/ibase/include/ibase/nav.h (wa_nav_go_top/goto/skip).
 *   - os/ibase/include/ibase/ndx.h (ndx_seek on the master index).
 *   - os/ibase/include/ibase/eval.h (xb_lex/xb_parse/xb_eval; xb_ctx; set_exact).
 *   - os/ibase/include/ibase/pal.h (conout -- the only OS surface here).
 */

#include "ibase/lifetime.h"
#include <stdint.h>

#include "ibase/interp.h"
#include "ibase/workarea.h"
#include "ibase/nav.h"
#include "ibase/dbf.h"
#include "ibase/ndx.h"
#include "ibase/eval.h"
#include "ibase/value.h"
#include "ibase/rt.h"
#include "ibase/pal.h"
#include "ibase/set.h"
#include "ibase/ovl.h"
#include "ibase/forms.h"
#include "ibase/format.h"
#include "ibase/screen.h"

/* ===================================================================== */
/* Tunables (bounded -- CLAUDE.md, The constitution fail-loud on overflow, never UB)            */
/* ===================================================================== */

#define Q_MAX_TOKS     128   /* per-expression token pool */
#define Q_MAX_NODES    128   /* per-expression node pool */
#define Q_MAX_EXPR     254   /* one expression / condition working copy */
#define Q_MAX_FORLEN   254   /* stored LOCATE FOR condition text */
#define Q_MAX_FIELDS   128   /* III+ field cap (for the default LIST field list) */
#define Q_LINEBUF      512   /* one rendered LIST/? output line */
#define Q_REGISTRY     16    /* concurrent interpreters with query state */

/* dBASE catalog ordinals used by this module (mirrors eval.h XBEE_* where they
 * exist; the two below are not in eval.h -- they are command-level codes). */
#define Q_MSG_NOT_INDEXED  26   /* "Database is not indexed." */
#define Q_MSG_NO_LOCATE    42   /* "CONTINUE without LOCATE." */
/* XBEE_NOT_LOGICAL (#37) and XBEE_MISMATCH (#9) come from eval.h. */

/* ===================================================================== */
/* Per-interpreter query state (the LOCATE FOR memory for CONTINUE).       */
/* Kept in a bounded static registry, same idiom as flow.c -- the engine   */
/* is single-threaded cooperative; no malloc.                              */
/* ===================================================================== */

typedef struct {
    int      have_locate;            /* 1 once a LOCATE has run in some area */
    int      locate_area;            /* the area the last LOCATE was run in */
    char     for_text[Q_MAX_FORLEN + 1]; /* the stored FOR condition, NUL-term */
    int      has_for;                /* 1 if the stored LOCATE had a FOR clause */
    int      bounded;                /* LOCATE NEXT n: CONTINUE stays inside it */
    uint32_t left;                   /* records of that scope still to visit */
} query_state;

static xb_interp   *g_key[Q_REGISTRY];
static query_state  g_val[Q_REGISTRY];
static int          g_n;

static query_state *query_state_for(xb_interp *ip)
{
    IBASE_RETAIN(ip);
    int i;
    if (!ip)
        return (query_state *)0;
    for (i = 0; i < g_n; i++) {
        if (g_key[i] == ip)
            return &g_val[i];
    }
    if (g_n >= Q_REGISTRY)
        return (query_state *)0;        /* too many live interpreters: fail loud */
    IBASE_RETAIN(ip);
    g_key[g_n] = ip;
    g_val[g_n].have_locate = 0;
    g_val[g_n].locate_area = 0;
    g_val[g_n].for_text[0] = '\0';
    g_val[g_n].has_for     = 0;
    return &g_val[g_n++];
}

/* ===================================================================== */
/* Small ASCII helpers (freestanding; no libc)                            */
/* ===================================================================== */

static char q_up1(char c)
{
    if (c >= 'a' && c <= 'z')
        return (char)(c - 'a' + 'A');
    return c;
}

static int q_isspace(char c) { return c == ' ' || c == '\t'; }

static int q_strlen(const char *s)
{
    int n = 0;
    while (s[n] != '\0') n++;
    return n;
}

/* case-insensitive equality of two NUL-terminated strings. */
static int q_ci_eq(const char *a, const char *b)
{
    int i = 0;
    for (;;) {
        char ca = q_up1(a[i]);
        char cb = q_up1(b[i]);
        if (ca != cb) return 0;
        if (ca == '\0') return 1;
        i++;
    }
}

/* skip leading blanks; return pointer past them. */
static const char *q_skip_ws(const char *s)
{
    while (*s != '\0' && q_isspace(*s)) s++;
    return s;
}

/* write n bytes to the console. */
/* The 80-column rows written so far, for DISPLAY's pages. */
static struct { uint32_t rows, col; } q_out;
static void q_putn(xb_interp *ip, const char *s, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        if (s[i] == '\r') q_out.col = 0;
        else if (s[i] == '\n' || ++q_out.col == 80u) { q_out.rows++; if (s[i] != '\n') q_out.col = 0; }
    }
    xb_interp_output(ip,s,n);
}

/* ===================================================================== */
/* Value -> display text rendering (for LIST/DISPLAY/? )                   */
/* ===================================================================== */

/* append `n` bytes of `s` to buf[*pos], bounded by cap. */
static void q_append(char *buf, uint32_t *pos, uint32_t cap, const char *s, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n && *pos < cap; i++)
        buf[(*pos)++] = s[i];
}

static void q_append_cstr(char *buf, uint32_t *pos, uint32_t cap, const char *s)
{
    q_append(buf, pos, cap, s, (uint32_t)q_strlen(s));
}

/* format an unsigned integer right-justified in `width` (space-padded) into
 * buf[*pos]. If the number is wider than `width` it is written in full. */
static void q_append_uint_rj(char *buf, uint32_t *pos, uint32_t cap,
                             uint32_t v, int width)
{
    char tmp[12];
    int n = 0, i, pad;
    if (v == 0u) {
        tmp[n++] = '0';
    } else {
        char rev[12];
        int r = 0;
        while (v > 0u && r < (int)sizeof(rev)) {
            rev[r++] = (char)('0' + (v % 10u));
            v /= 10u;
        }
        for (i = r - 1; i >= 0; i--)
            tmp[n++] = rev[i];
    }
    pad = width - n;
    for (i = 0; i < pad; i++)
        q_append(buf, pos, cap, " ", 1u);
    q_append(buf, pos, cap, tmp, (uint32_t)n);
}

/* SET MEMOWIDTH wrap. Ref: real III+ 1.1 set-mint/memowidth GOLD.OUT and
 * W2-mint probes: lines are at most W bytes and padded to W; a break falls after
 * the last blank inside the W-byte window (kept on the line), or at W when the
 * next byte is a blank (that blank is consumed), else the word is split at W.
 * CR/LF bytes inside a memo are NOT given line-break meaning here (unminted). */
static uint32_t q_mw(const xb_ctx *ctx)
{
    return (ctx && ctx->memo_width1) ? (uint32_t)(ctx->memo_width1 - 1u) : 50u;
}
/* A LIST memo column's width keeps the whole operand (real III+
 * base-caps/initech-1x6x2.14-res: TO 257 wraps at 1, the next column starts
 * 257 on; TO 256 prints nothing in a 256-column cell). The cell itself is
 * padded only to the wrap width (set-mint/memowidth, TO 263 and TO 300). */
static uint32_t q_mcol(const xb_ctx *ctx)
{
    return (ctx && ctx->memo_width1) ? ctx->memo_column : 50u;
}
/* Length of the next line starting at t+*off; advances *off past it. */
static uint32_t q_memo_next(const char *t, uint32_t len, uint32_t *off, uint32_t w)
{
    uint32_t o = *off, k;
    if (w == 0u) { *off = len; return 0u; }  /* width 0 (256): one empty line */
    if (len - o <= w) { *off = len; return len - o; }
    if (t[o + w] == ' ') { *off = o + w + 1u; return w; }
    for (k = w; k > 0u; k--)
        if (t[o + k - 1u] == ' ') { *off = o + k; return k; }
    *off = o + w;
    return w;
}
/* Append one padded memo line (w bytes) taken from t at *off. */
static void q_memo_line(char *buf, uint32_t *pos, uint32_t cap,
                        const char *t, uint32_t len, uint32_t *off, uint32_t w)
{
    uint32_t st = *off, n = q_memo_next(t, len, off, w);
    q_append(buf, pos, cap, t + st, n);
    for (; n < w && *pos < cap; n++) buf[(*pos)++] = ' ';
}

/* The III+ phase 4 memo listings preserve hard CR/LF, including empty
 * lines, and rewrap across the soft 8D/LF marks from the memo editor. */
void q_listing_memo_line(char *buf, uint32_t *pos, uint32_t cap,
                         const char *t, uint32_t len, uint32_t *off, uint32_t w);
void q_listing_memo_line(char *buf, uint32_t *pos, uint32_t cap,
                               const char *t, uint32_t len, uint32_t *off, uint32_t w)
{
    char window[256];               /* maximum SET MEMOWIDTH plus lookahead */
    uint32_t cursor = *off, count = 0u, used = 0u;

    if (w == 0u) { *off = len + 1u; return; }
    while (count <= w && cursor < len) {
        if (cursor + 1u < len && t[cursor + 1u] == '\n') {
            if (t[cursor] == '\r') break;
            if ((uint8_t)t[cursor] == 0x8du) { cursor += 2u; continue; }
        }
        window[count++] = t[cursor++];
    }
    q_memo_line(buf, pos, cap, count ? window : "", count, &used, w);
    if (used == count) {
        /* Real III+ base-caps/initech-1x6x2.14-mw: a full line whose next
         * blank was consumed has ended; the hard CR/LF after that blank then
         * ends an empty line of its own ("Approval: JK \r\n" at width 4). A
         * full line directly followed by CR/LF ends there (TO 10, "Date:
         * 5/86\r\n\r\n" in initech-1x6x2.14). */
        if (count == w + 1u && window[w] == ' ' && cursor + 1u < len &&
            t[cursor] == '\r' && t[cursor + 1u] == '\n') { *off = cursor; return; }
        if (cursor == len) cursor++;
        else if (cursor + 1u < len && t[cursor] == '\r' && t[cursor + 1u] == '\n')
            cursor += 2u;
    } else {
        /* Translate the wrap point in the logical window back to DBT bytes. */
        cursor = *off;
        while (used) {
            if (cursor + 1u < len && (uint8_t)t[cursor] == 0x8du &&
                t[cursor + 1u] == '\n') cursor += 2u;
            else { cursor++; used--; }
        }
    }
    *off = cursor;
}

/* ? and ?? print a memo as LIST does (hard CR/LF kept, the editor's soft
 * 8D/LF rewrapped), each line padded to the width and each continuation
 * indented to the column where the memo began. Genuine III+ 1.1,
 * base-caps bcore-tgv2o: TRAVEL records 1 and 2 at widths 50, 20 and 13,
 * ? "TWO",NOTES and ?? NOTES (initech-tgv2o). Returns the bytes needed. */
static uint32_t q_question_memo(char *buf, uint32_t *pos, uint32_t cap,
                                const char *t, uint32_t len, uint32_t w,
                                uint32_t indent)
{
    uint32_t off = 0u, lines = 0u, i;
    for (;;) {
        if (buf) q_listing_memo_line(buf, pos, cap, t, len, &off, w);
        else { char none[1]; uint32_t n = 0u; q_listing_memo_line(none, &n, 0u, t, len, &off, w); }
        lines++;
        if (off > len) break;
        if (buf) {
            q_append(buf, pos, cap, "\r\n", 2u);
            for (i = 0u; i < indent && *pos < cap; i++) buf[(*pos)++] = ' ';
        }
    }
    return lines * w + (lines - 1u) * (2u + indent);
}

/* Shared value printer. Using III+ U5-15 and real PROG-01..07/DML
 * transcripts: numeric widths/decimals are carried with values; fields use
 * their descriptors in q_render_field. Character bytes, date formats and
 * dotted Logical output retain their separate, period-defined forms. */
void q_render_val(char *buf, uint32_t *pos, uint32_t cap,
                  const xb_val *v, const xb_ctx *ctx, int logical_dotted);
void q_render_val(char *buf, uint32_t *pos, uint32_t cap,
                  const xb_val *v, const xb_ctx *ctx, int logical_dotted)
{
    switch (v->t) {
    case XB_M: {
        uint32_t w = q_mw(ctx), off = 0u, len = v->u.c.len;
        const char *t = v->u.c.p ? v->u.c.p : "";
        for (;;) {
            q_memo_line(buf, pos, cap, t, len, &off, w);
            if (off >= len) break;
            q_append(buf, pos, cap, "\r\n", 2u);
        }
        break;
    }
    case XB_C:
        q_append(buf, pos, cap, v->u.c.p ? v->u.c.p : "", (uint32_t)v->u.c.len);
        break;
    case XB_N: {
        char cell[256];
        int width=v->num_width?v->num_width:10,dec=v->num_dec;
        if(width>255)width=255;
        int n=dec_format_display(v->u.n,width,dec,cell);
        q_append(buf,pos,cap,cell,(uint32_t)n);
        break;
    }
    case XB_D: {
        /* Render the Date per SET DATE (ctx->set_date_fmt) + SET CENTURY
         * (ctx->set_century). The stored value is a format-independent day
         * number; SET DATE governs only field ORDER + SEPARATOR, SET CENTURY
         * only the year WIDTH (2 vs 4 digits). Mirrors DTOC (fn_builtins.c) so
         * `?`/LIST and DTOC agree, exactly as III+ requires. The prior code
         * hardcoded AMERICAN mm/dd/yy CENTURY-OFF and read NEITHER field
         * (initech-ue7y).
         * Ref (CLAUDE.md, The constitution): ../dbase3-decomp/specs/runtime/dates-and-century.md
         *   "The six III+ formats" (order/separator table) + "SET CENTURY ON/OFF"
         *   (2- vs 4-digit year; display format is not part of the value). */
        char dt[10];
        unsigned fmt = ctx ? ctx->set_date_fmt : XB_DATE_AMERICAN;
        int century = ctx ? ctx->set_century != 0 : 0;
        uint32_t k = rt_date_format(v->u.d, fmt, century, dt, 1);
        q_append(buf, pos, cap, dt, (uint32_t)k);
        break;
    }
    case XB_L:
        /* Two DISTINCT III+ presentation rules (CLAUDE.md, The constitution -- corpus):
         *   logical_dotted (? / ??):  echo ".T." / ".F." (dotted)  [nav-query L.803]
         *   else (LIST/DISPLAY col):  print bare "T" / "F"         [nav-query L.689]
         * The prior code emitted bare T/F on BOTH paths -- the Law-2 heresy the
         * test_ibase_repl.c oracle agreed with by construction (initech-3p9e). */
        if (logical_dotted)
            q_append(buf, pos, cap, v->u.l ? ".T." : ".F.", 3u);
        else
            q_append(buf, pos, cap, v->u.l ? "T" : "F", 1u);
        break;
    case XB_U:
    default:
        /* blank */
        break;
    }
}

/* ===================================================================== */
/* The LIST/DISPLAY <expression list> parser                              */
/*                                                                        */
/* An expression list is comma-separated; commas inside string literals    */
/* and parens are NOT separators. We split into individual expression       */
/* strings, evaluate each per record, and render with one space between.    */
/* ===================================================================== */

/*
 * q_next_expr: copy the next top-level comma-delimited expression from *p into
 * `dst` (cap bytes, NUL-terminated), trimming surrounding blanks, and advance *p
 * past the comma. Returns 1 if an expression was produced, 0 at end of list.
 * Sets *ok=0 (and returns 0) on overflow (fail loud at the caller).
 */
static int q_next_expr(const char **p, char *dst, uint32_t cap, int *ok)
{
    const char *s = q_skip_ws(*p);
    *ok = 1;
    if (*s == '\0') { *p = s; return 0; }
    if (rt_copy_expr(&s, dst, cap - 1u) < 0) { *ok = 0; return 0; }
    /* advance past the comma if present */
    if (*s == ',') s++;
    *p = s;
    return 1;
}

/* ===================================================================== */
/* Clause extraction: pull FOR/WHILE/OFF and the leading scope off `args`  */
/* ===================================================================== */

/*
 * A LIST/DISPLAY/LOCATE argument string is:
 *   [<scope>] [<expr list>] [FOR <cond>] [WHILE <cond>] [OFF]
 * We locate top-level options and conditions (whole words, outside literals
 * and parentheses), and recover the expression list between them. The clause
 * keywords never appear inside a field/expr name as a whole word
 * at the top level in the corpus idioms, so whole-word top-level matching is safe.
 */

typedef struct {
    /* scope */
    int      scope_kind;     /* QS_DEFAULT / QS_ALL / QS_REST / QS_NEXT / QS_RECORD */
    uint32_t scope_n;        /* NEXT n / RECORD n count */
    /* clauses (pointers into a working copy, NUL-terminated each) */
    char     exprlist[Q_MAX_EXPR + 1];
    int      has_exprlist;
    char     forcond[Q_MAX_EXPR + 1];
    int      has_for;
    char     whilecond[Q_MAX_EXPR + 1];
    int      has_while;
    int      off;            /* OFF -> suppress the recno column */
} query_clauses;

enum { QS_DEFAULT = 0, QS_ALL, QS_REST, QS_NEXT, QS_RECORD };
/* the scope keywords in QS_ALL.. order (rt_kw_word index + QS_ALL) */
#define Q_SCOPE_KWS "ALL\0REST\0NEXT\0RECORD\0"

/* Recognize a grammar keyword, returning the typed word length. */
static int q_match_kw(const char *s, const char *kw)
{
    return rt_kw_match(s, kw);
}

/* parse an unsigned integer at *s; advance *s past it; return the value. */
static uint32_t q_parse_uint(const char **s)
{
    uint32_t v = 0;
    const char *p = *s;
    while (*p >= '0' && *p <= '9') {
        v = v * 10u + (uint32_t)(*p - '0');
        p++;
    }
    *s = p;
    return v;
}

/*
 * q_split_clauses: parse `args` into scope + expr-list + FOR + WHILE + OFF.
 * Returns 0 on success, non-zero on overflow (fail loud at the caller).
 *
 * Strategy: walk the string token by token at the top level (outside string
 * literals/parentheses), recording the first FOR / WHILE / OFF and scope.
 * OFF and scope may precede or follow the expression list. Ref: real III+
 * docs/research/mints/numlist-v1-2026-10-23 (LIST BAL OFF NEXT 2 at EOF).
 */
static int q_split_clauses(xb_interp *ip, const char *args, query_clauses *qc)
{
    const char *p = q_skip_ws(args), *end = p + q_strlen(p), *to;
    int fields = 0;

    qc->scope_kind   = QS_DEFAULT;
    qc->scope_n      = 0u;
    qc->exprlist[0]  = '\0';
    qc->has_exprlist = 0;
    qc->has_for      = 0;
    qc->has_while    = 0;
    qc->off          = 0;

    while (*p != '\0') {
        int len = 0, n;
        int k = rt_kw_word(p, "FOR\0WHILE\0" Q_SCOPE_KWS "OFF\0FIELDS\0", &len);
        const char *q = q_skip_ws(p + len);
        if (k == 7) {
            /* Real III+ 1.1 LIST/DISPLAY [FIELDS] <list> (audit-captures/
             * initech-wgfht-memo); FIELDS with no list is #10. */
            fields = 1; k = -1; p = q;
        }
        if (k < 0) {
            /* The one list of expressions, commas between them. */
            if (qc->has_exprlist) return 10;
            for (to = p; ; to = q_skip_ws(to + 1)) {
                const char *from = to;
                to = q_skip_ws(xb_expr_end(from, end));
                if (to == from) return 10;
                if (*to != ',') break;
            }
            n = rt_copy_span(qc->exprlist, Q_MAX_EXPR, p, to);
            if (n < 0) return 18;
            qc->has_exprlist = 1;
            p = to;
            continue;
        }
        p = q;
        if (k == 2 || k == 3) { qc->scope_kind = QS_ALL + k - 2; continue; }
        if (k == 6) { qc->off = 1; continue; }
        to = xb_expr_end(q, end);
        if (k < 2) {
            n = rt_copy_span(k == 0 ? qc->forcond : qc->whilecond, Q_MAX_EXPR, q, to);
            if (n <= 0) return n < 0 ? 18 : 10;
            if (k == 0) qc->has_for = 1; else qc->has_while = 1;
        } else {
            char count[Q_MAX_EXPR + 1];
            xb_val v;
            int ec = 0;
            n = rt_copy_span(count, Q_MAX_EXPR, q, to);
            if (n <= 0) return n < 0 ? 18 : 10;
            if (xb_interp_eval(ip, count, &v, &ec) != INTERP_OK) return ec ? ec : 10;
            if (v.t != XB_N) return 27;
            qc->scope_kind = QS_ALL + k - 2;
            qc->scope_n = v.u.n < 1.0 ? 0u : (uint32_t)v.u.n;
        }
        p = q_skip_ws(to);
        if (*p == ',') return 10;
    }
    return fields && !qc->has_exprlist ? 10 : 0;
}

/* Field display uses descriptor precision, independent of SET DECIMALS.
 * Ref: Using III+ U5-144/PDF 256 (UNITCOST N(10,2): 814.00,
 * right edges align). One path for default/explicit LIST and DISPLAY views. */
static const dbf_field_t *q_field_descriptor(xb_interp *ip, const char *expr)
{
    wa_env *env=xb_interp_env(ip);
    dbf_table *t=wa_table(env,wa_selected(env));
    int i;
    for(i=0;t && i<(int)dbf_nfields(t);i++) {
        const dbf_field_t *f=dbf_field(t,i);
        if(f && q_ci_eq(f->name,expr) && wa_field_visible(env, wa_selected(env), i)) return f;
    }
    return (const dbf_field_t *)0;
}
/* Memo cells of one LIST row: the first line is inline, the rest follow. */
#define Q_MEMO_CELLS 4
typedef struct {
    uint32_t n, overflow, col[Q_MEMO_CELLS], len[Q_MEMO_CELLS], off[Q_MEMO_CELLS], w[Q_MEMO_CELLS];
    const char *t[Q_MEMO_CELLS];
    uint32_t pad_to;      /* the memo column's end, reached if a column follows */
    uint32_t scol;        /* the next column's place in the heading's layout */
} q_memocells;
/* Before the next column's separator: a memo cell padded to its wrap width
 * still owns its whole column. */
static void q_memo_pad(char *buf,uint32_t *pos,uint32_t cap,q_memocells *mc)
{
    while(*pos<mc->pad_to && *pos<cap) buf[(*pos)++]=' ';
    mc->pad_to=0u;
}
/* Genuine III+: LIST and DISPLAY without a field list print a blank numeric
 * field as stored, in blanks; named in a list it is the expression 0
 * (audit-captures/initech-zifav and initech-jjpvg). */
static int q_blank_numeric(xb_interp *ip,int area,const dbf_field_t *f)
{
    wa_env *env=xb_interp_env(ip);
    const uint8_t *bytes;uint16_t available,k=0;
    if(f->type!='N' || dbf_field_bytes(wa_table(env,area),wa_recno(env,area),f,&bytes,&available) ||
       available!=f->field_len) return 0;
    while(k<available && bytes[k]==' ') k++;
    return k==available;
}
static void q_render_field(xb_interp *ip,int area,char *buf,uint32_t *pos,uint32_t cap,
                           const xb_val *v,const dbf_field_t *f,
                           const xb_ctx *ctx, uint32_t width, q_memocells *mc)
{
    uint32_t start;
    /* A legal wide record can exceed one line buffer. Stream whole cells,
     * preserving every numeric byte instead of truncating at Q_LINEBUF. */
    if(width+*pos>=cap) { q_putn(ip,buf,*pos);*pos=0; }
    start=*pos;
    if(f){
        wa_env *env=xb_interp_env(ip);const uint8_t *bytes;uint16_t available;
        if(!dbf_field_bytes(wa_table(env,area),wa_recno(env,area),f,&bytes,&available) && available<f->field_len){
            q_append(buf,pos,cap,(const char *)bytes,available);return;
        }
    }
    if(v->t==XB_M) {
        uint32_t off=0u,len=v->u.c.len;
        const char *t=v->u.c.p?v->u.c.p:"";
        uint32_t wrap=q_mw(ctx);
        q_listing_memo_line(buf,pos,cap,t,len,&off,wrap);
        if(mc) mc->pad_to=start+width;
        if(off<=len && mc && mc->n<Q_MEMO_CELLS) {
            uint32_t i=mc->n++;
            /* Real III+ base-caps/initech-1x6x2.14-wide3: continuation lines
             * sit under the heading's column even when a value before the
             * memo overflowed its own column on the record line. */
            mc->col[i]=mc->scol;mc->len[i]=len;mc->off[i]=off;mc->w[i]=wrap;mc->t[i]=t;
        } else if(off<=len) mc->overflow=1u; /* fail loud at the row (CLAUDE.md, The constitution) */
        return;
    }
    if(f && f->type=='N' && v->t==XB_N) {
        char cell[256];
        int dec=f->dec_count;
        if(ctx->set_fixed)dec=ctx->set_decimals; /* SET FIXED ON */
        dec_format_fit(v->u.n,width,dec,cell,0);
        q_append(buf,pos,cap,cell,(uint32_t)width);
    } else {
        /* A numeric expression column right-justifies under a wider heading:
         * real III+ 1.1 SF-exprcol, "LIST NAME, BAL / (52 + 0 + 0)" prints
         * "PESTON                  23.74" under the 18-byte heading. */
        if(v->t==XB_N) {
            char cell[256];uint32_t n;
            /* Real numdisplay D0: the heading's extra column gives a
             * scientific mantissa another digit, rather than blank padding. */
            n=(uint32_t)dec_format_display(v->u.n,(int)width,v->num_dec,cell);
            while(*pos-start+n<width && *pos<cap) buf[(*pos)++]=' ';
            q_append(buf,pos,cap,cell,n);
            return;
        }
        q_render_val(buf,pos,cap,v,ctx,v->t==XB_L);
        while(*pos-start<width && *pos<cap) buf[(*pos)++]=' ';
    }
}

/* Real III+ base-caps/initech-1x6x2.14-expr: LIST sizes an expression
 * column from the expression's static width, not from its first value.
 * TRIM, LTRIM and RTRIM keep their argument's width (TRIM(FIRSTNAME) is 20
 * wide), REPLICATE has none (the heading alone sets the column and a longer
 * value overflows it), STR(n,len) is len wide. -1: the first value's width,
 * which agrees with every other expression captured there. */
static int q_fn_is(const char *s,uint32_t n,const char *name)
{
    uint32_t i;
    for(i=0;i<n;i++) { char c=s[i]; if(c>='a'&&c<='z')c=(char)(c-32); if(c!=name[i]) return 0; }
    return name[n]=='\0';
}
static int q_static_width(xb_interp *ip,const char *expr)
{
    const char *s=q_skip_ws(expr),*arg,*end,*comma[2]={0,0};
    char inner[Q_MAX_EXPR+1],quote=0;
    uint32_t n=0,k; int depth=0,commas=0;
    while((s[n]>='A'&&s[n]<='Z')||(s[n]>='a'&&s[n]<='z')||s[n]=='_'||(n&&s[n]>='0'&&s[n]<='9')) n++;
    if(!n) return -1;
    arg=q_skip_ws(s+n);
    if(*arg!='(') return -1;
    for(end=++arg;*end;end++) {
        if(quote) { if(*end==quote) quote=0; continue; }
        if(*end=='"'||*end=='\'') { quote=*end; continue; }
        if(*end=='[') { quote=']'; continue; }
        if(*end=='(') depth++;
        else if(*end==')') { if(!depth) break; depth--; }
        else if(*end==','&&!depth) { if(commas<2) comma[commas]=end; commas++; }
    }
    if(*end!=')'||*q_skip_ws(end+1)) return -1;   /* not one whole call */
    if(q_fn_is(s,n,"REPLICATE")) return 0;
    if(q_fn_is(s,n,"STR")&&commas>=1) {
        const char *d=q_skip_ws(comma[0]+1),*stop=commas>1?comma[1]:end;
        uint32_t len=0;
        if(*d<'0'||*d>'9') return -1;
        while(*d>='0'&&*d<='9'&&len<1000u) len=len*10u+(uint32_t)(*d++-'0');
        return q_skip_ws(d)==stop ? (int)len : -1;
    }
    if((q_fn_is(s,n,"TRIM")||q_fn_is(s,n,"RTRIM")||q_fn_is(s,n,"LTRIM"))&&!commas) {
        xb_val v; int ec=0,w;
        k=(uint32_t)(end-arg);
        if(k>Q_MAX_EXPR) return -1;
        rt_memcpy(inner,arg,k); inner[k]='\0';
        w=q_static_width(ip,inner);
        if(w>=0) return w;
        if(xb_interp_eval(ip,inner,&v,&ec)!=INTERP_OK||v.t!=XB_C) return -1;
        return (int)v.u.c.len;
    }
    return -1;
}

static uint32_t q_column_width(xb_interp *ip,const dbf_field_t *f,const char *expr,const xb_val *v)
{
    const xb_ctx *ctx=xb_interp_ctx(ip);
    uint32_t width=f ? f->field_len : 0, name=rt_strlen(expr);
    if(f && f->type=='L') width=3; /* real PROG-query .T./.F. columns */
    if(f && f->type=='N' && ctx->set_fixed) { /* SET FIXED ON re-pictures a numeric field column */
        xb_val t=xb_u();t.t=XB_N;t.num_width=f->field_len;t.num_dec=f->dec_count;
        xb_fixed_picture(ctx,&t);width=t.num_width;
    }
    if((f && f->type=='M') || (!f && v->t==XB_M)) return q_mcol(ctx); /* SET MEMOWIDTH */
    if(!f) {
        int sw=q_static_width(ip,expr);
        if(sw>=0) width=(uint32_t)sw;
        else { char b[256]; uint32_t n=0; q_render_val(b,&n,sizeof(b),v,ctx,0); width=n; }
    }
    /* Using III+ U5-235: heading length or field width, whichever is larger. */
    if(ctx->set_heading && name>width) width=name;
    return width;
}
static int q_render_heading(xb_interp *ip,int area,const query_clauses *qc,int *ec)
{
    char line[Q_LINEBUF],expr[Q_MAX_EXPR+1]; uint32_t pos=0,prefix;
    const char *p=qc->exprlist; int first=1,ok=1,fi=-1;
    wa_env *env=xb_interp_env(ip);
    /* Memo headings longer than the wrap width continue under their column. */
    char htext[Q_MEMO_CELLS][Q_MAX_EXPR+1]; uint32_t hcol[Q_MEMO_CELLS],hlen[Q_MEMO_CELLS],hoff[Q_MEMO_CELLS],hn=0;
    if(!xb_interp_ctx(ip)->set_heading) return INTERP_OK;
    if(!qc->off) q_append_cstr(line,&pos,sizeof(line),"Record#  ");
    else q_append_cstr(line,&pos,sizeof(line)," "); /* real PROG-query OFF */
    (void)(prefix=pos); /* the "Record#  " lead is never trimmed (real set-mint/memowidth, width 0) */
    while(qc->has_exprlist ? q_next_expr(&p,expr,sizeof(expr),&ok) : wa_next_field(env,&area,&fi)) {
        const dbf_field_t *f; xb_val v; uint32_t width,n; int rc;
        if(!qc->has_exprlist) { f=dbf_field(wa_table(env,area),fi); rt_memcpy(expr,f->name,rt_strlen(f->name)+1); }
        else f=q_field_descriptor(ip,expr);
        v=xb_u();
        if(!f) { rc=xb_interp_eval(ip,expr,&v,ec); if(rc) return rc; }
        width=q_column_width(ip,f,expr,&v);
        n=rt_strlen(expr);
        /* Real III+ 1.1 (audit-captures/initech-wgfht-memo): the full
         * record shows the word Memo, its column as wide as the name. */
        if(!qc->has_exprlist && f->type=='M') width=n>4u?n:4u;
        if(!first) q_append_cstr(line,&pos,sizeof(line)," ");
        first=0;
        if(pos+width+1>=sizeof(line)) { q_putn(ip,line,pos);pos=0; }
        /* Real III+ base-caps/initech-1x6x2.14-res: at SET MEMOWIDTH TO 257
         * (wrap 1) NOTES stacks down its column one letter a line; at 256
         * (wrap 0) no heading is printed. */
        if(qc->has_exprlist && ((f && f->type=='M') || (!f && v.t==XB_M))) {
            uint32_t off=0u,len=n;
            n=q_memo_next(expr,len,&off,q_mw(xb_interp_ctx(ip)));
            if(off<len) {
                if(hn>=Q_MEMO_CELLS) { if(ec) *ec=46; return -INTERP_ERR_EVAL; }
                rt_memcpy(htext[hn],expr,len+1u);
                hcol[hn]=pos;hlen[hn]=len;hoff[hn]=off;hn++;
            }
        }
        /* Real III+ PROG-query: numeric headings align at the right edge
         * of their column, just like their numeric data (minted QTY N5). */
        /* SF-exprcol: a numeric EXPRESSION heading right-aligns too
         * ("Record#     BAL * 2 NAME" over "2469.00"). */
        if((f && f->type=='N')
           || (!f && v.t==XB_N)
          ) {
            for(uint32_t j=n;j<width;j++) q_append_cstr(line,&pos,sizeof(line)," ");
            q_append(line,&pos,sizeof(line),expr,n);
        } else {
            q_append(line,&pos,sizeof(line),expr,n);
            while(n++<width) q_append_cstr(line,&pos,sizeof(line)," ");
        }
    }
    if(!ok) { if(ec) *ec=10; return -INTERP_ERR_SYNTAX; }
    /* Real III+ 1.1 M005U/M005N: the final heading is not column-padded,
     * unlike the final value (dbase3-decomp/re/mint-results-005.md). */
    while(pos>prefix && line[pos-1]==' ') pos--;
    q_append_cstr(line,&pos,sizeof(line),"\r\n");q_putn(ip,line,pos);
    for(;;) {
        uint32_t i,any=0u;
        for(i=0u;i<hn;i++) any|=hoff[i]<hlen[i];
        if(!any) break;
        pos=0u;
        for(i=0u;i<hn;i++) {
            uint32_t st=hoff[i],k;
            if(st>=hlen[i]) continue;
            while(pos<hcol[i] && pos<sizeof(line)) line[pos++]=' ';
            k=q_memo_next(htext[i],hlen[i],&hoff[i],q_mw(xb_interp_ctx(ip)));
            q_append(line,&pos,sizeof(line),htext[i]+st,k);
        }
        q_append_cstr(line,&pos,sizeof(line),"\r\n");q_putn(ip,line,pos);
    }
    return INTERP_OK;
}

/* ===================================================================== */
/* Rendering one record's output line for LIST/DISPLAY                     */
/* ===================================================================== */

/*
 * q_render_record: render one record (the area's CURRENT record) to a line and
 * conout it. `qc` carries the expr list + OFF flag. With no expr list the default
 * is all fields. Real III+ 1.1 M005ULOG/M005NLOG.TXT use a record number
 * right-justified in 7 columns followed by TWO spaces, unless OFF.
 * Returns 0 or a negative interp_err (with *ec set) on an eval/structural fault.
 */
static int q_render_record(xb_interp *ip, int area, const query_clauses *qc,
                           int *ec)
{
    wa_env *env = xb_interp_env(ip);
    char line[Q_LINEBUF];
    uint32_t pos = 0u;
    int rc;
    const char *marker;
    q_memocells mc;
    mc.n = 0u;
    mc.overflow = 0u;
    mc.pad_to = 0u;
    uint32_t spos;

    /* Phase 4 III+ LIST: the mark occupies the last column of the
     * record-number prefix. Live and deleted records align. */
    rc=wa_record_deleted(env,area);
    if(rc<0) { if(ec) *ec=29; return -INTERP_ERR_EVAL; }
    marker = rc ? "*" : " ";
    if (!qc->off) {
        q_append_uint_rj(line, &pos, sizeof(line), wa_recno(env, area), 7);
        q_append_cstr(line, &pos, sizeof(line), " ");
    }
    /* OFF keeps the one-column deletion field: real SF-listoff/SF-numlist. */
    q_append_cstr(line, &pos, sizeof(line), marker);
    spos = pos;

    if (qc->has_exprlist) {
        const char *p = qc->exprlist;
        char expr[Q_MAX_EXPR + 1];
        int ok = 1, first = 1;
        while (q_next_expr(&p, expr, sizeof(expr), &ok)) {
            xb_val v;
            if (!first) {
                q_memo_pad(line, &pos, sizeof(line), &mc);
                q_append_cstr(line, &pos, sizeof(line), " ");
                spos++;
            }
            first = 0;
            rc = xb_interp_eval(ip, expr, &v, ec);
            if (rc != INTERP_OK)
                return rc;
            const dbf_field_t *f=q_field_descriptor(ip,expr);
            /* The last column is not padded out to its heading: a C field
             * keeps its bytes, an L field its three (initech-wgfht-memo). */
            uint32_t width=(!*q_skip_ws(p) && f && f->type=='C')?f->field_len:
                (!*q_skip_ws(p) && f && f->type=='L')?3u:
                q_column_width(ip,f,expr,&v);
            mc.scol = spos;
            q_render_field(ip,area,line,&pos,sizeof(line),&v,f,xb_interp_ctx(ip),width,&mc);
            spos += width;
        }
        if (!ok) { if (ec) *ec = 0; return -INTERP_ERR_SYNTAX; }
    } else {
        /* default: all fields, separated by a single space. */
        int source_area = area, fi = -1, first = 1;
        int more = wa_next_field(env, &source_area, &fi);
        while (more) {
            int current_area = source_area;
            const dbf_field_t *f = dbf_field(wa_table(env, current_area), fi);
            xb_val v;
            more = wa_next_field(env, &source_area, &fi);
            if (!first) {
                q_memo_pad(line, &pos, sizeof(line), &mc);
                q_append_cstr(line, &pos, sizeof(line), " ");
                spos++;
            }
            first = 0;
            /* Real III+ 1.1 (audit-captures/initech-wgfht-memo): a memo in
             * the full record is the word Memo, as wide as its heading. */
            if (f->type == 'M') {
                uint32_t n = rt_strlen(f->name), w = 4u;
                if (more && xb_interp_ctx(ip)->set_heading && n > w) w = n;
                q_append_cstr(line, &pos, sizeof(line), "Memo");
                for (n = 4u; n < w; n++) q_append_cstr(line, &pos, sizeof(line), " ");
                spos += w;
                continue;
            }
            char qualified[WA_ALIAS_CAP + 16];
            const char *name = f->name;
            if (current_area != area) {
                const char *alias = wa_alias(env, current_area);
                uint32_t len = rt_strlen(alias);
                rt_memcpy(qualified, alias, len);
                rt_memcpy(qualified + len, "->", 2);
                rt_memcpy(qualified + len + 2, f->name, rt_strlen(f->name) + 1);
                name = qualified;
            }
            rc = xb_interp_eval(ip, name, &v, ec);
            if (rc != INTERP_OK)
                return rc;
            if (v.t == XB_N && q_blank_numeric(ip, current_area, f)) v = xb_c("", 0);
            /* Genuine III+ C23: the last character cell retains its field
             * bytes but has no extra padding for a wider column heading. */
            uint32_t width=(!more && f->type=='C')?f->field_len:
                (!more && f->type=='L')?3u:
                q_column_width(ip,f,f->name,&v);
            mc.scol = spos;
            q_render_field(ip,current_area,line,&pos,sizeof(line),&v,f,xb_interp_ctx(ip),width,&mc);
            spos += width;
        }
    }

    /* More wrapped memo columns than Q_MEMO_CELLS: refuse, never drop lines. */
    if (mc.overflow) { if (ec) *ec = 46; return -INTERP_ERR_EVAL; }
    q_append_cstr(line, &pos, sizeof(line), "\r\n");
    q_putn(ip, line, pos);
    /* SET MEMOWIDTH continuation lines: each wrapped memo cell resumes under
     * its own column (real III+ set-mint/memowidth, two-memo-column probe). */
    for (;;) {
        uint32_t i, any = 0u;
        for (i = 0u; i < mc.n; i++) any |= mc.off[i] <= mc.len[i];
        if (!any) break;
        pos = 0u;
        for (i = 0u; i < mc.n; i++) {
            if (mc.off[i] > mc.len[i]) continue;
            while (pos < mc.col[i] && pos < sizeof(line)) line[pos++] = ' ';
            q_listing_memo_line(line, &pos, sizeof(line), mc.t[i], mc.len[i],
                                &mc.off[i], mc.w[i]);
        }
        q_append_cstr(line, &pos, sizeof(line), "\r\n");
        q_putn(ip, line, pos);
    }
    if (ec) *ec = 0;
    return INTERP_OK;
}

/* ===================================================================== */
/* The shared scoped walk (LIST/DISPLAY engine)                           */
/* ===================================================================== */

/* DISPLAY of several records pauses at a full screen (real III+
 * forms-f35-display-all: DISPLAY ALL LASTNAME shows records 1-19, "Press any
 * key to continue...", the heading again and 20-39, then 40-49). The page is
 * 21 rows, 19 under ASSIST, and its first one counts the heading twice: records
 * three rows deep come 5 and then 6 to a page (forms-f36-display-wide; ASSIST
 * forms-a21-pages). A key goes on; Esc or the end of input ends the listing.
 * LIST never pauses, nor does a listing with no keyboard. *used counts the
 * page's rows, *mark is where the last record began. Returns 0 to render, 1 to
 * stop, <0 an error. */
static __attribute__((noinline)) int q_display_page(xb_interp *ip, int area, const query_clauses *qc,
                                                    int display, uint32_t *used, uint32_t *mark, int *ec)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    uint32_t deep = q_out.rows - *mark, page = xb_interp_ctx(ip)->assist ? 19u : 21u;
    int32_t key;
    int rc;
    if (!display || !pal->conin_char || !pal_console_attached(pal)) return 0;
    *used += deep; *mark = q_out.rows;
    if (!deep || *used + deep <= page) return 0;
    /* Each record line ends with its CR LF: the prompt takes the next row. */
    q_putn(ip, "Press any key to continue...", 28);
    key = pal->conin_char(pal);
    if (key == 0) (void)pal->conin_char(pal);
    q_putn(ip, "\r\n", 2);
    if (key < 0 || key == 27) {
        if (key == 27 && !xb_interp_ctx(ip)->assist) q_putn(ip, "\r\n*** INTERRUPTED ***", 21); /* forms-f37-display-esc */
        if (ec) *ec = 0;
        return 1;
    }
    *mark = q_out.rows;
    rc = q_render_heading(ip, area, qc, ec);
    if (rc) return rc;
    *used = q_out.rows - *mark; *mark = q_out.rows;
    return 0;
}

/*
 * q_walk: walk the scope applying FOR/WHILE, calling q_render_record on every
 * processed record. `is_display_default` selects DISPLAY's "current record only"
 * default vs LIST's "ALL" default when scope_kind == QS_DEFAULT.
 *
 * Semantics (navigation-query-display.md evaluation order):
 *   - QS_RECORD n: position at physical record n, process just it (FOR applies).
 *   - QS_ALL / LIST default: GO TOP, walk forward to EOF.
 *   - QS_REST: from the current record to EOF.
 *   - QS_NEXT n: n records from the current record.
 *   - DISPLAY default (QS_DEFAULT): the current record only (no GO TOP, no walk).
 *   - WHILE: stop at the first record where WHILE is .F.
 *   - FOR: render only records where FOR is .T., but keep walking.
 * Leaves the pointer at EOF for ALL/REST, on the n-th record for NEXT n (EOF
 * only if the window runs off the end), on the failing record for WHILE.
 */
static int q_walk_impl(xb_interp *ip, int area, const query_clauses *qc,
                  int is_display_default, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    uint32_t page_mark;
    uint32_t nrec = wa_nrec(env, area);
    int kind = qc->scope_kind;
    int rc;

    if (kind == QS_DEFAULT) {
        /* Real III+ from record 2 (audit-captures/initech-gozkm): WHILE
         * starts at the current record for LIST and DISPLAY, even with FOR;
         * FOR alone scans from TOP; bare DISPLAY stays on its record. */
        if (qc->has_while) kind = QS_REST;
        else if (!is_display_default || qc->has_for) kind = QS_ALL;
        else kind = QS_RECORD;
    }

    if(!wa_is_open(env,area)) { if(ec) *ec=3; return -INTERP_ERR_EVAL; }

    /* Real III+ M005ULOG.TXT starts each table with 0D 0A 52 65 63 6F
     * 72 64 23. Dot Enter only returns the cursor (at-enter/entered);
     * LIST supplies its own CR LF too (boot-list-real/list, rows 19..22).
     * Ref: initech-0spyf/fzsvo; preserve both stream and screen semantics. */
    q_putn(ip,"\r\n",2);

    /* QS_RECORD with scope_n==0 means "current record" (the DISPLAY default). */

    if (nrec == 0u) {
        /* C06: LIST emits its newline but no headings without logical rows. */
        if(is_display_default){rc=q_render_heading(ip,area,qc,ec);if(rc)return rc;}
        if (ec) *ec = 0;
        return INTERP_OK;
    }

    /* ---- single-record scopes ---- */
    if (kind == QS_RECORD) {
        uint32_t target = (qc->scope_kind == QS_RECORD) ? qc->scope_n
                                                        : wa_recno(env, area);
        if (qc->scope_kind == QS_RECORD) {
            rc = wa_nav_goto(env, area, target);
            if (rc != NAV_OK) { if (ec) *ec = Q_MSG_NOT_INDEXED /*range*/; return -INTERP_ERR_SYNTAX; }
        }
        rc=q_render_heading(ip,area,qc,ec);if(rc) return rc;
        /* Real numlist-v1 III+: DISPLAY at EOF emits no synthetic blank
         * record (not even a zero numeric field with SET HEADING OFF). */
        if(wa_eof(env,area)) { if(ec) *ec=0;return INTERP_OK; }
        /* WHILE on a single record: if .F., skip; FOR: if .F., skip. */
        if (qc->has_while) {
            int t = 0;
            rc = xb_interp_cond(ip, qc->whilecond, &t, ec);
            if (rc != INTERP_OK) return rc;
            if (!t) { if (ec) *ec = 0; return INTERP_OK; }
        }
        if (qc->has_for) {
            int t = 0;
            rc = xb_interp_cond(ip, qc->forcond, &t, ec);
            if (rc != INTERP_OK) return rc;
            if (!t) { if (ec) *ec = 0; return INTERP_OK; }
        }
        return q_render_record(ip, area, qc, ec);
    }

    /* ---- multi-record scopes: establish the start record ---- */
    if (kind == QS_ALL) {
        rc = wa_nav_go_top(env, area);
        if (rc != NAV_OK) { if (ec) *ec = wa_view_error(env); return -INTERP_ERR_EVAL; }
    }
    /* Headings for expressions observe the same starting record as the rows. */
    page_mark=q_out.rows;
    rc=q_render_heading(ip,area,qc,ec);if(rc) return rc;
    /* QS_REST / QS_NEXT start at the current record (no GO TOP). */

    {
        uint32_t produced = 0u;
        uint32_t limit = (kind == QS_NEXT) ? qc->scope_n : 0u; /* 0 = unbounded */
        uint32_t visited = 0u;
        uint32_t page = 2u * (q_out.rows - page_mark);
        page_mark = q_out.rows;

        while (!wa_eof(env, area)) {
            rc=wa_visible(env,area);
            if(rc<0) { if(ec) *ec=wa_view_error(env); return -INTERP_ERR_EVAL; }
            if(!rc) {
                rc=wa_nav_skip(env,area,1);
                if(rc) { if(ec) *ec=wa_view_error(env); return -INTERP_ERR_EVAL; }
                continue;
            }
            /* NEXT n bounds the number of records VISITED (not matched). */
            if (kind == QS_NEXT && visited >= limit)
                break;
            visited++;

            if (qc->has_while) {
                int t = 0;
                rc = xb_interp_cond(ip, qc->whilecond, &t, ec);
                if (rc != INTERP_OK) return rc;
                if (!t) break;                 /* WHILE false: STOP the walk */
            }
            if (qc->has_for) {
                int t = 0;
                rc = xb_interp_cond(ip, qc->forcond, &t, ec);
                if (rc != INTERP_OK) return rc;
                if (t) {
                    rc = q_display_page(ip, area, qc, is_display_default, &page, &page_mark, ec);
                    if (rc) return rc > 0 ? INTERP_OK : rc;
                    rc = q_render_record(ip, area, qc, ec);
                    if (rc != INTERP_OK) return rc;
                    produced++;
                }
                /* FOR false: skip this record but KEEP walking. */
            } else {
                rc = q_display_page(ip, area, qc, is_display_default, &page, &page_mark, ec);
                if (rc) return rc > 0 ? INTERP_OK : rc;
                rc = q_render_record(ip, area, qc, ec);
                if (rc != INTERP_OK) return rc;
                produced++;
            }

            /* NEXT n leaves the pointer ON the n-th record (no skip past it):
             * real dBASE III PLUS 1.1 LIST NEXT 4 from the TRIPS top ends on
             * RECNO() 1, GO 5 + LIST NEXT 3 on 7, DISPLAY NEXT 2 on 8; only a
             * window that runs off the end reaches EOF (mint 005 M005N
             * [N1]..[N8], mint-results-005.md; initech-5vmn). */
            if (kind == QS_NEXT && visited >= limit)
                break;
            rc=wa_nav_skip(env, area, 1);
            if(rc) { if(ec) *ec=wa_view_error(env); return -INTERP_ERR_EVAL; }   /* advance in the active order */
        }
        (void)produced;
    }

    if (ec) *ec = 0;
    return INTERP_OK;
}

/* ===================================================================== */
/* ? / ??  (output the expression list)                                   */
/* ===================================================================== */

/*
 * q_question: implement ? / ?? . `leading_nl` is 1 for ? (a leading CR/LF) and
 * 0 for ?? . The expression list is comma-separated; values are separated on
 * output by a single space. Neither verb appends a trailing newline.
 * A bare ? prints a blank line; a bare ?? prints nothing.
 */
static int q_question(xb_interp *ip, const char *args, int leading_nl, int *ec)
{
    const char *p = q_skip_ws(args);
    char small[Q_LINEBUF],*line=small;
    uint32_t capacity=sizeof small;
    uint32_t pos = 0u;
    char expr[Q_MAX_EXPR + 1];
    const char *piece = p;   /* where the expression being evaluated starts */
    int ok = 1, first = 1, any = 0, rc;
    uint32_t indent = 0u;    /* a memo's continuation column */
    ibase_pal_t *pal=xb_interp_pal(ip);

    if (leading_nl) {
        /* Using III+ U5-15; DML-01..03 real alternate streams. */
        q_append_cstr(line, &pos, capacity, "\r\n");
    }

    while (q_next_expr(&p, expr, sizeof(expr), &ok)) {
        xb_val v;
        any = 1;
        if (!first)
            q_append_cstr(line, &pos, capacity, " ");
        first = 0;
        xb_interp_ctx(ip)->ident_failed = 0;
        rc = xb_interp_eval(ip, expr, &v, ec);
        if (rc != INTERP_OK) {
            /* Real III+ forms-diag: ? MISSING+2 marks the column after the
             * unknown name, ahead of the rest of the command line. */
            xb_ctx *ctx = xb_interp_ctx(ip);
            if (ctx->ident_failed && ctx->ident_fail_end <= rt_strlen(piece))
                ctx->error_tail = (uint16_t)rt_strlen(piece + ctx->ident_fail_end);
            goto done;
        }
        if(v.t==XB_N) {
            const dbf_field_t *f=q_field_descriptor(ip,expr);
            if(f){v.num_width=f->field_len;v.num_dec=f->dec_count;xb_fixed_picture(xb_interp_ctx(ip),&v);}
        }
        {
            uint32_t need=v.t==XB_C?v.u.c.len:256u;
            if(v.t==XB_M){
                /* The memo's column: after this line's last CR/LF, or on
                 * from the console column for ?? (COL(), ctx->screen_col). */
                uint32_t k=pos;
                while(k>0u && line[k-1u]!='\n')k--;
                indent=k?pos-k:(uint32_t)xb_interp_ctx(ip)->screen_col+pos;
                need=q_question_memo(0,0,0,v.u.c.p?v.u.c.p:"",v.u.c.len,
                                     q_mw(xb_interp_ctx(ip)),indent);
            }
            if(need>UINT32_MAX-pos-1u){if(ec)*ec=43;rc=-INTERP_ERR_NOMEM;goto done;}
            need+=pos+1u; /* reserve the next expression separator too */
            if(need>capacity){
                char *next=pal->acquire(pal,need);
                if(!next){if(ec)*ec=43;rc=-INTERP_ERR_NOMEM;goto done;}
                rt_memcpy(next,line,pos);if(line!=small)pal->release(pal,line);
                line=next;capacity=need;
            }
        }
        if(v.t==XB_M)
            (void)q_question_memo(line,&pos,capacity,v.u.c.p?v.u.c.p:"",v.u.c.len,
                                  q_mw(xb_interp_ctx(ip)),indent);
        else q_render_val(line,&pos,capacity,&v,xb_interp_ctx(ip),1);
        piece = q_skip_ws(p);
    }
    if (!ok) { if (ec) *ec = 0;rc=-INTERP_ERR_SYNTAX;goto done; }

    /* ? with no expression list still emits the leading newline (a blank line);
     * ?? with no expression list emits nothing. */
    (void)any;
    if (pos > 0u || leading_nl)
        q_putn(ip, line, pos);

    if (ec) *ec = 0;
    rc=INTERP_OK;
done:
    if(line!=small)pal->release(pal,line);
    return rc;
}

/* Printer motion shared by @...SAY and bare @ r,c under SET DEVICE TO PRINT.
 * Harbour doc/en/set.txt SET DEVICE corroborates III+ forms: backwards rows
 * eject a page; emit CR/LF/spaces to position the head. The supplied III+
 * goldens pin forward row 2, column 3 (fns-mint) and at-to-c/TJ (bare @). */
static int forms_ovl_entry(int k, xb_interp *ip, const char *args, int *ec);
static IBASE_OVL_TEXT(forms) int q_printer_at(xb_interp *ip,uint16_t target_row,uint16_t target_col,const char *line,uint32_t n)
{
    xb_ctx *ctx=xb_interp_ctx(ip);ibase_pal_t *pal=xb_interp_pal(ip);
    uint16_t row=ctx->printer_row,col=ctx->printer_col;
    if(!pal->printout)return -1;
    if(row>target_row) { if(pal->printout(pal,"\f",1))return -1;row=col=0; }
    while(row<target_row) { if(pal->printout(pal,"\r\n",2))return -1;row++;col=0; }
    if(col>target_col) { if(pal->printout(pal,"\r",1))return -1;col=0; }
    while(col<target_col) { if(pal->printout(pal," ",1))return -1;col++; }
    if(n && pal->printout(pal,line,n))return -1;
    ctx->printer_row=target_row;ctx->printer_col=target_col;
    rt_cursor_advance(&ctx->printer_row,&ctx->printer_col,line,n,0);
    return 0;
}

/* ===================================================================== */
/* @...GET / READ (initech-p3nn0). Behaviour from the twice-minted real
 * III+ captures in tests/xbase_prog_diff/screen-mint/forms-f01..f17;
 * the frozen surface and refusal list is in this component's README.
 * PICTURE/FUNCTION formatting is stage 5: a character PICTURE operand
 * still refuses #36 here (a non-character one is the captured #45). */
/* ===================================================================== */
/* ibase_gets_clear lives in cmd/workarea.c beside xb_interp_free so every
 * host link that carries the interpreter resolves it. */
static void q_bell(xb_interp *ip)
{
    const set_state *ss=set_get_state(ip);ibase_pal_t *pal=xb_interp_pal(ip);
    /* The engine emits BEL through INT 21h output (README freeze); the
     * speaker itself is graded from port programming on the image. */
    if(ss&&ss->bell&&pal&&pal->conout)pal->conout(pal,"\a",1);
}
/* III+ F16 and F25 continue a GET at its starting column on each row. */
static unsigned q_get_cell(const xb_get *g,unsigned offset)
{
    if(g->col>=80)return 25u*80;
    if(g->view)offset-=g->shift;
    unsigned width=80u-g->col;
    return (g->row+offset/width)*80u+g->col+offset%width;
}
static uint8_t q_quiet; /* ibase_gets_quiet */
void ibase_gets_quiet(int quiet) { q_quiet=(uint8_t)(quiet!=0); }
static void q_get_paint_span(xb_interp *ip,const xb_get *g,unsigned first,unsigned end)
{
    ibase_pal_t *pal=xb_interp_pal(ip);const set_state *ss=set_get_state(ip);
    uint8_t std=ss?(uint8_t)ss->color_standard:0x07;
    uint8_t enh=(ss&&!ss->intensity)?std:(ss?(uint8_t)ss->color_enhanced:0x70);
    if(!pal||!pal->paint||q_quiet)return;
    if(g->view) { /* only the cells shown (forms-phrase-c w5) */
        if(first<g->shift)first=g->shift;
        if(end>(unsigned)g->shift+g->view)end=(unsigned)g->shift+g->view;
    }
    /* A new record's blank logical cell stays blank (real III+
     * forms-fill-append a1, a4). */
    int logical_blank=g->type==XB_L&&g->buf[0]==' '&&g->kind!=5;
    if(logical_blank)end=first+1;
    if(pal->set_attr)pal->set_attr(pal,enh);
    while(first<end) {
        unsigned cell=q_get_cell(g,first),col=cell%80u,n=80u-col;
        if(cell>=25u*80)break;
        if(n>end-first)n=end-first;
        const char *text=logical_blank?"?":g->buf+first;
        (void)pal->paint(pal,(uint8_t)(cell/80u),(uint8_t)col,text,n);
        first+=n;
    }
    if(pal->set_attr)pal->set_attr(pal,std);
}
static void q_get_paint(xb_interp *ip,const xb_get *g)
{
    q_get_paint_span(ip,g,0,g->width);
}
/* Repaint only the cells a key changed: real III+ forms-f20n shows ZBCD
 * after Z is typed into a GET whose buffer READ reloaded as WXYZ. */
static void q_get_paint_changed(xb_interp *ip,const xb_get *g,const char *before)
{
    unsigned i=0;
    while(i<g->width) {
        if(g->buf[i]==before[i]) { i++;continue; }
        unsigned first=i++;
        while(i<g->width&&g->buf[i]!=before[i])i++;
        q_get_paint_span(ip,g,first,i);
    }
}
static void q_get_cursor(xb_interp *ip,int row,int col)
{
    xb_ctx *ctx=xb_interp_ctx(ip);ibase_pal_t *pal=xb_interp_pal(ip);
    ctx->screen_row=(uint16_t)row;ctx->screen_col=(uint16_t)col;
    if(pal&&pal->paint)(void)pal->paint(pal,(uint8_t)row,(uint8_t)(col<79?col:79),"",0);
}
static void q_get_edit_cursor(xb_interp *ip,xb_get *g,unsigned pos)
{
    /* The cells shown move so that the cursor's is the last or the first of
     * them (forms-phrase-a d4, forms-phrase-c w6, w7). */
    if(g->view&&(pos<g->shift||pos>=(unsigned)g->shift+g->view)) {
        g->shift=(uint16_t)(pos<g->shift?pos:pos-g->view+1u);
        q_get_paint(ip,g);
    }
    unsigned cell=q_get_cell(g,pos);
    if(cell<25u*80)q_get_cursor(ip,(int)(cell/80u),(int)(cell%80u));
}
/* Identifier token (dBASE name start/next characters) or digit-led alias. */
static int q_get_ident(const char *p,char *out,int *len,int first_digit_ok)
{
    int n=0;
    if(!((*p>='A'&&*p<='Z')||(*p>='a'&&*p<='z')||*p=='_'||(first_digit_ok&&*p>='0'&&*p<='9')))return 0;
    while((*p>='A'&&*p<='Z')||(*p>='a'&&*p<='z')||(*p>='0'&&*p<='9')||*p=='_') {
        if(n<11)out[n]=q_up1(*p);
        n++;p++;
    }
    if(n>11)return 0;
    out[n]=0;*len=n;return 1;
}
static int q_get_field_index(wa_env *env,int area,const char *name,int *type,int *dec)
{
    dbf_table *t=wa_table(env,area);int i;
    for(i=0;t&&i<(int)dbf_nfields(t);i++) {
        const dbf_field_t *f=dbf_field(t,i);
        if(f&&q_ci_eq(f->name,name)) { *type=f->type;*dec=f->dec_count;return i; }
    }
    return -1;
}
/* First depth-0 PICTURE/FUNCTION keyword at or after p (word start), or with
 * `words` the first of those. */
static const char *q_word_at(const char *p,const char *words)
{
    char quote=0,prev=' ';int depth=0;
    for(;*p;p++) {
        char c=*p;
        if(rt_literal_byte(c,&quote)) { prev=c;continue; }
        if(c=='(')depth++;
        else if(c==')'&&depth)depth--;
        if(!depth&&q_isspace(prev)&&rt_kw_word(p,words,(int *)0)>=0)return p;
        prev=c;
    }
    return (const char *)0;
}
static const char *q_clause_at(const char *p) { return q_word_at(p,"PICTURE\0FUNCTION\0"); }
/* Compose the effective picture from a clause-only tail holding optional
 * PICTURE <expC> and FUNCTION <expC> in either order. Captured rules:
 * non-character operand #45 (F15b); PICTURE with an @ segment plus a
 * separate FUNCTION #36 (F15c); function letters outside ! B C X ( are
 * outside the frozen set #36. Result is NUL-terminated into out[80]. */
static int q_pic_compose(xb_interp *ip,const char *tail,char *out,int *ec)
{
    char pic[80],func[40],expr[Q_MAX_EXPR+1];
    int have_pic=0,have_func=0,rc;
    const char *t=q_skip_ws(tail);
    pic[0]=func[0]=out[0]=0;
    while(*t) {
        int klen=0,kw=rt_kw_word(t,"PICTURE\0FUNCTION\0",&klen);
        const char *e,*next;xb_val v;uint32_t n;
        if(kw<0) { if(ec)*ec=36;return -INTERP_ERR_SYNTAX; }
        if((kw==0&&have_pic)||(kw==1&&have_func)) { if(ec)*ec=36;return -INTERP_ERR_SYNTAX; }
        e=q_skip_ws(t+klen);
        next=q_clause_at(e);
        n=(uint32_t)((next?next:e+rt_strlen(e))-e);
        while(n&&q_isspace(e[n-1]))n--;
        if(!n||n>Q_MAX_EXPR) { if(ec)*ec=10;return -INTERP_ERR_SYNTAX; }
        rt_memcpy(expr,e,n);expr[n]=0;
        rc=xb_interp_eval(ip,expr,&v,ec);if(rc)return rc;
        if(v.t!=XB_C) { if(ec)*ec=45;return -INTERP_ERR_EVAL; }
        {
            char *dst=kw==0?pic:func;uint32_t cap=kw==0?sizeof pic:sizeof func;
            uint32_t vn=v.u.c.len<cap-1?v.u.c.len:cap-1;
            if(v.u.c.len>=cap) { if(ec)*ec=36;return -INTERP_ERR_SYNTAX; }
            rt_memcpy(dst,v.u.c.p,vn);dst[vn]=0;
        }
        if(kw==0)have_pic=1;else have_func=1;
        t=next?q_skip_ws(next):e+rt_strlen(e);
    }
    {
        char flags[16];int nf=0;const char *tmpl=pic;
        flags[0]=0;
        if(have_pic&&pic[0]=='@') {
            const char *s=pic+1;
            if(have_func) { if(ec)*ec=36;return -INTERP_ERR_SYNTAX; }
            while(*s&&*s!=' '&&nf<15)flags[nf++]=*s++;
            flags[nf]=0;
            tmpl=*s==' '?s+1:s;
        } else if(have_func) {
            const char *s=func[0]=='@'?func+1:func;
            while(*s&&nf<15)flags[nf++]=*s++;
            flags[nf]=0;
        }
        { int i;for(i=0;flags[i];i++) {
            char f=q_up1(flags[i]);flags[i]=f;
            if(f!='!'&&f!='B'&&f!='C'&&f!='X'&&f!='(') { if(ec)*ec=36;return -INTERP_ERR_SYNTAX; }
        } }
        {
            uint32_t n=0;
            if(nf){out[n++]='@';rt_memcpy(out+n,flags,(uint32_t)nf);n+=(uint32_t)nf;if(*tmpl)out[n++]=' ';}
            { uint32_t tn=(uint32_t)rt_strlen(tmpl);if(n+tn>79){if(ec)*ec=36;return -INTERP_ERR_SYNTAX;}rt_memcpy(out+n,tmpl,tn);n+=tn; }
            out[n]=0;
        }
    }
    if(ec)*ec=0;
    return INTERP_OK;
}
/* Template part of an effective picture and its flags text. */
static const char *q_pic_template(const char *pic,int *tlen)
{
    const char *t=pic;
    if(t[0]=='@') { while(*t&&*t!=' ')t++;if(*t==' ')t++; }
    *tlen=(int)rt_strlen(t);
    return t;
}
static int q_pic_validate(int type,const char *pic,int is_get,int *ec)
{
    int tl,i;const char *t=q_pic_template(pic,&tl);
    if(!pic[0])return INTERP_OK;
    /* Captured: logical pictures are the one-letter templates L and Y
     * (forms-f18b). A date GET picture is uncaptured; a date SAY picture
     * formats the DTOC text (forms-f18b M3). */
    if(type==XB_L) {
        if(tl==1&&(t[0]=='L'||t[0]=='Y'))return INTERP_OK;
        if(ec)*ec=36;
        return -INTERP_ERR_SYNTAX;
    }
    if(type==XB_D&&is_get) { if(ec)*ec=36;return -INTERP_ERR_SYNTAX; }
    for(i=0;i<tl;i++) {
        char c=t[i];
        if(c=='@') { if(ec)*ec=36;return -INTERP_ERR_SYNTAX; }
        if(type==XB_C) {
            if(!is_get&&(c=='9'||c=='#')) { if(ec)*ec=36;return -INTERP_ERR_SYNTAX; }
        } else { /* XB_N */
            if(c=='A'||c=='N'||c=='X'||c=='L'||c=='Y'||c=='!') { if(ec)*ec=36;return -INTERP_ERR_SYNTAX; }
        }
    }
    return INTERP_OK;
}
/* Display text, width and edit buffer of a GET from its value: at
 * declaration, and again at READ when a field GET is re-resolved against
 * the table and record current then (forms-f20d/f20h/f20i/f20n). */
static int q_get_render(xb_interp *ip,xb_get *g,xb_val v,int *ec)
{
    xb_ctx *ctx=xb_interp_ctx(ip);ibase_pal_t *pal=xb_interp_pal(ip);wa_env *env=xb_interp_env(ip);
    uint32_t cap;int rc;
        char text[Q_LINEBUF];uint32_t n=0;
        if(g->kind==1) {
            dbf_table *t=wa_table(env,g->area);const dbf_field_t *f=dbf_field(t,g->field);
            g->width=f->field_len;
            if(v.t==XB_N){v.num_width=f->field_len;v.num_dec=f->dec_count;xb_fixed_picture(ctx,&v);}
            /* A numeric field GET edits as the picture its structure
             * implies: forms-f20d N(10,2) after Ctrl-Y and 99 shows
             * "99     ." (the point stays, digits fill from the left). */
            if(v.t==XB_N&&(!g->pic[0]||g->implicit)&&f->field_len<sizeof g->pic) {
                uint32_t i,len=f->field_len,dot=f->dec_count?len-f->dec_count-1u:len;
                for(i=0;i<len;i++)g->pic[i]=i==dot?'.':'9';
                g->pic[len]=0;g->implicit=1;
            }
        }
        if(v.t==XB_L) { text[0]=v.u.l?'T':'F';text[1]=0;n=1; }
        else q_render_val(text,&n,sizeof text,&v,ctx,0);
        text[n<sizeof text?n:sizeof text-1]=0;
        if(g->kind==0) {
            g->width=(uint16_t)n;
            if(v.t==XB_N) { uint32_t w=10u+(uint32_t)(g->dec>0?g->dec+1:0);if(w>g->width)g->width=(uint16_t)w; }
        }
        /* A numeric variable edits as the picture of its own width and
         * decimals, as a numeric field does: real III+ forms-f22a/f22i
         * type into cells left to right (N=0 shows "12       0" after 12,
         * Q=12.34 "5.34" after 5 and the point). */
        if(g->kind==0&&v.t==XB_N&&(!g->pic[0]||g->implicit)&&g->width<sizeof g->pic) {
            uint32_t i,len=g->width,dot=g->dec>0?len-(uint32_t)g->dec-1u:len;
            for(i=0;i<len;i++)g->pic[i]=i==dot?'.':'9';
            g->pic[len]=0;g->implicit=1;
        }
        g->srcwidth=g->width;
        if(g->pic[0]&&v.t==XB_L) {
            int tl;const char *tp=q_pic_template(g->pic,&tl);
            text[0]=(tl==1&&tp[0]=='Y')?(v.u.l?'Y':'N'):(v.u.l?'T':'F');
            text[1]=0;n=1;g->width=1;
        } else if(g->pic[0]) {
            xb_val fv;int fec=0;
            rc=xb_picture_format(ctx,&v,g->pic,(uint16_t)rt_strlen(g->pic),&fv,&fec);
            if(rc) { if(ec)*ec=fec;return rc; }
            n=fv.u.c.len<sizeof text?fv.u.c.len:(uint32_t)sizeof text-1;
            rt_memcpy(text,fv.u.c.p,n);text[n]=0;
            /* A character GET keeps the source width: the F10 phone mask
             * "999-9999" over C(7) displays and stores seven cells. */
            g->width=v.t==XB_C?g->srcwidth:(uint16_t)n;
            if(v.t==XB_N) { /* decimals come from the template (F10) */
                int tl,i,dot=-1,d=0;const char *tp=q_pic_template(g->pic,&tl);
                for(i=0;i<tl;i++){if(tp[i]=='.')dot=i;else if(dot>=0&&(tp[i]=='9'||tp[i]=='#'||tp[i]=='$'||tp[i]=='*'))d++;}
                if(dot>=0)g->dec=(int16_t)d;
            }
        }
        /* A date field shows its SET CENTURY width, ten cells under CENTURY
         * ON (forms-f20a `FD: 01/15/1992`), not its eight stored bytes. */
        if(g->kind==1&&v.t==XB_D&&!g->pic[0])g->width=(uint16_t)n;
        if(g->width==0)g->width=1;
        if(g->width>254)g->width=254;
        cap=g->width+1u;
        g->buf=(char *)pal->acquire(pal,cap);
        if(!g->buf) { if(ec)*ec=43;return -INTERP_ERR_NOMEM; }
        rt_memset(g->buf,' ',g->width);g->buf[g->width]=0;g->buflen=g->width;
        if(v.t==XB_N) { /* right-justify the rendered number in the field */
            uint32_t tn=n<g->width?n:g->width;
            rt_memcpy(g->buf+(g->width-tn),text+(n-tn),tn);
        } else {
            uint32_t tn=n<g->width?n:g->width;
            rt_memcpy(g->buf,text,tn);
        }
    if(ec)*ec=0;
    return INTERP_OK;
}
/* READ re-resolves a field GET against the work area as it is now: the
 * binding is the field position, which takes the type and width of the
 * field at that position in the table open there, and the edit starts from
 * the current record's value (real III+ forms-f20d: USE FORM2 after GET FN
 * edits FORM2; f20h/f20i/f20e: the field at that position in OTHER, of its
 * own type; f20n: GO 2 after the GET edits record 2's own bytes). The
 * declared display is not repainted. Returns 1 when the position is gone
 * (forms-f20j: READ then returns at once with READKEY 1), 0 otherwise. */
static int q_get_rebind(xb_interp *ip,xb_get *g,int *ec)
{
    wa_env *env=xb_interp_env(ip);ibase_pal_t *pal=xb_interp_pal(ip);
    dbf_table *t;const dbf_field_t *f;char expr[40];const char *al;
    uint32_t n=0,an;int ftype,rc;xb_val v;xb_get ng;
    if(g->kind!=1)return 0;
    if(!wa_is_open(env,g->area)) { g->kind=2;return 0; } /* forms-f20k: edits go nowhere */
    t=wa_table(env,g->area);
    if(!t||g->field<0||(uint32_t)g->field>=dbf_nfields(t))return 1;
    f=dbf_field(t,g->field);ftype=f->type;
    if(ftype!='C'&&ftype!='N'&&ftype!='D'&&ftype!='L') { if(ec)*ec=34;return -INTERP_ERR_EVAL; }
    al=wa_alias(env,g->area);an=al?(uint32_t)rt_strlen(al):0u;
    if(!an||an+2u+11u>=sizeof expr) { if(ec)*ec=12;return -INTERP_ERR_EVAL; }
    rt_memcpy(expr,al,an);n=an;expr[n++]='-';expr[n++]='>';
    { uint32_t i;for(i=0;i<11u&&f->name[i];i++)expr[n++]=f->name[i]; }
    expr[n]=0;
    rc=xb_interp_eval(ip,expr,&v,ec);if(rc)return rc;
    ng=*g;ng.buf=(char *)0;
    ng.changed=0;ng.started=0; /* a freshly loaded buffer is untouched */
    ng.type=(uint8_t)(ftype=='C'?XB_C:ftype=='N'?XB_N:ftype=='D'?XB_D:XB_L);
    ng.dec=(int16_t)f->dec_count;
    { uint32_t i;for(i=0;i<11u&&f->name[i];i++)ng.name[i]=f->name[i];ng.name[i]=0; }
    if(ng.type!=g->type)ng.pic[0]=0; /* another type's picture never applies */
    if(ng.implicit)ng.pic[0]=0;      /* re-derived from the field now there */
    rc=q_get_render(ip,&ng,v,ec);if(rc)return rc;
    pal->release(pal,g->buf);
    *g=ng;
    return 0;
}
/* RANGE [<exp>],[<exp>]: the last clause of a GET, for a number or a date.
 * The comma is needed, either bound may be left out (forms-r09, forms-r10). */
static int q_get_range(xb_interp *ip,xb_get *g,const char *p,int *ec)
{
    xb_ctx *ctx=xb_interp_ctx(ip);int i;
    for(i=0;i<2;i++) {
        const char *start,*end;char quote=0,expr[Q_MAX_EXPR+1];int depth=0,rc;uint32_t n;xb_val v;
        p=start=q_skip_ws(p);
        ctx->error_tail=(uint16_t)rt_strlen(p);
        if(g->type!=XB_N&&g->type!=XB_D) { if(ec)*ec=10;return -INTERP_ERR_SYNTAX; }
        for(end=p;*end;end++) {
            if(rt_literal_byte(*end,&quote))continue;
            if(*end=='(')depth++;
            else if(*end==')')depth--;
            else if(!depth&&*end==',')break;
            else if(!depth&&end>start&&q_isspace(end[-1])&&rt_kw_word(end,"GET\0PICTURE\0FUNCTION\0RANGE\0",(int *)0)>=0)break;
        }
        n=(uint32_t)(end-start);
        while(n&&q_isspace(start[n-1]))n--;
        if(n>Q_MAX_EXPR) { if(ec)*ec=18;return -INTERP_ERR_SYNTAX; }
        if(n) {
            rt_memcpy(expr,start,n);expr[n]=0;
            rc=xb_interp_eval(ip,expr,&v,ec);if(rc)return rc;
            ctx->error_tail=(uint16_t)rt_strlen(end);
            if(v.t!=g->type) { if(ec)*ec=9;return -INTERP_ERR_EVAL; }
            if(i)g->high=v.t==XB_N?v.u.n:v.u.d;else g->low=v.t==XB_N?v.u.n:v.u.d;
            g->range|=(uint8_t)(1<<i);
        }
        ctx->error_tail=(uint16_t)rt_strlen(end);
        if(i?*end!=0:*end!=',') { if(ec)*ec=i?36:10;return -INTERP_ERR_SYNTAX; }
        p=end+1;
    }
    ctx->error_tail=0;
    return INTERP_OK;
}
static int q_get_resolve(xb_interp *ip,int row,int col,const char *tail,xb_get *out,int *ec)
{
    wa_env *env=xb_interp_env(ip);
    char first[12],name[12],expr[Q_MAX_EXPR+1];int n1=0,n2=0,have_alias=0,rc;
    const char *p=q_skip_ws(tail),*range=0;char clauses[Q_MAX_EXPR+1];int memo=0;
    xb_get g;xb_val v;
    rt_memset(&g,0,sizeof g);g.field=-1;g.area=wa_selected(env);
    /* F15/F19: the question mark follows the token the parser consumed,
     * or marks the start of a token it cannot use. */
    xb_ctx *ctx=xb_interp_ctx(ip);
    ctx->error_tail=(uint16_t)rt_strlen(p);
    if(!q_get_ident(p,first,&n1,0)) { if(ec)*ec=10;return -INTERP_ERR_SYNTAX; }
    p+=n1;
    if(p[0]=='-'&&p[1]=='>') {
        have_alias=1;p+=2;
        if(!q_get_ident(p,name,&n2,0)) { if(ec)*ec=10;return -INTERP_ERR_SYNTAX; }
        p+=n2;
    } else { rt_memcpy(name,first,(uint32_t)n1+1u); }
    ctx->error_tail=(uint16_t)rt_strlen(p);
    /* Trailing PICTURE/FUNCTION clauses are composed after the binding
     * fixes the source type; everything else is the frozen refusal set. */
    {
        const char *t=q_skip_ws(p);
        if(*t&&!q_word_at(t,"PICTURE\0FUNCTION\0RANGE\0")) {
            ctx->error_tail=(uint16_t)rt_strlen(t);
            if(ec)*ec=36;
            return -INTERP_ERR_SYNTAX;
        }
    }
    /* Resolve the binding (F13: field beats a same-named memvar). */
    if(have_alias&&q_ci_eq(first,"M")) {
        g.kind=0;
    } else if(have_alias) {
        int a,found=-1;
        for(a=1;a<=10;a++) {
            if(!wa_is_open(env,a))continue;
            const char *al=wa_alias(env,a);
            if(al&&q_ci_eq(al,first)) { found=a;break; }
        }
        if(found<0&&n1==1&&first[0]>='A'&&first[0]<='J'&&wa_is_open(env,first[0]-'A'+1))found=first[0]-'A'+1;
        if(found<0) { if(ec)*ec=12;return -INTERP_ERR_EVAL; }
        g.kind=1;g.area=(int16_t)found;
    } else if(wa_is_open(env,wa_selected(env))&&q_get_field_index(env,wa_selected(env),name,&rc,&n1)>=0) {
        g.kind=1;g.area=(int16_t)wa_selected(env);
    } else g.kind=0;
    if(g.kind==1) {
        int ftype=0,fdec=0;
        g.field=(int16_t)q_get_field_index(env,g.area,name,&ftype,&fdec);
        if(g.field<0) { if(ec)*ec=12;return -INTERP_ERR_EVAL; }
        g.dec=(int16_t)fdec;
        if(ftype!='C'&&ftype!='N'&&ftype!='D'&&ftype!='L'&&ftype!='M') { if(ec)*ec=34;return -INTERP_ERR_EVAL; }
        memo=ftype=='M';
        g.type=(uint8_t)(ftype=='C'||memo?XB_C:ftype=='N'?XB_N:ftype=='D'?XB_D:XB_L);
    } else {
        if(xb_interp_get_memvar(ip,name,&v)) { if(ec)*ec=12;return -INTERP_ERR_EVAL; }
        if(v.t==XB_M) { if(ec)*ec=34;return -INTERP_ERR_EVAL; }
        if(v.t!=XB_C&&v.t!=XB_N&&v.t!=XB_D&&v.t!=XB_L) { if(ec)*ec=12;return -INTERP_ERR_EVAL; }
        g.type=(uint8_t)v.t;g.dec=v.num_dec;
    }
    rt_memcpy(g.name,name,(uint32_t)rt_strlen(name)+1u);
    ctx->error_tail=0;
    p=q_skip_ws(p);range=q_word_at(p,"RANGE\0");
    if(range) {
        uint32_t n=(uint32_t)(range-p);
        if(n>Q_MAX_EXPR) { if(ec)*ec=18;return -INTERP_ERR_SYNTAX; }
        rt_memcpy(clauses,p,n);clauses[n]=0;p=clauses;
    }
    g.rdec=g.dec;
    rc=q_pic_compose(ip,p,g.pic,ec);if(rc)return rc;
    if(range) { int len=0;(void)rt_kw_word(range,"RANGE\0",&len);rc=q_get_range(ip,&g,range+len,ec);if(rc)return rc; }
    if(memo) {
        /* The word memo, on which the cursor stops (forms-f15b memo,
         * forms-f15d-memorange); a PICTURE changes nothing (forms-r15). */
        const set_state *ss=set_get_state(ip);int area=g.area,field=g.field;
        rc=ibase_get_init(ip,&g,row,col+(ss&&ss->delimiters?1:0),XB_C,4,0,(const char *)0);
        if(rc) { if(ec)*ec=0;return rc; }
        rt_memcpy(g.buf,"memo",4);
        g.kind=4;g.area=(int16_t)area;g.field=(int16_t)field;
        *out=g;
        if(ec)*ec=0;
        return INTERP_OK;
    }
    rc=q_pic_validate(g.type,g.pic,1,ec);if(rc)return rc;
    /* A GET shows and edits its template without the @( wrapping that SAY
     * applies: real III+ forms-f11 declares GET N PICTURE "@( 999.99" with
     * N=-12.5 as the six cells "-12.50" (CURSOR 12 11). */
    if(g.pic[0]=='@') {
        char q[80];uint32_t i=1,n=1;q[0]='@';
        while(g.pic[i]&&g.pic[i]!=' '){if(g.pic[i]!='(')q[n++]=g.pic[i];i++;}
        if(n==1) { if(g.pic[i]==' ')i++; n=0; }
        while(g.pic[i]&&n<79)q[n++]=g.pic[i++];
        q[n]=0;rt_memcpy(g.pic,q,n+1u);
    }
    /* Current value through the ordinary resolver (alias/M-> included). */
    {
        uint32_t n=0;
        if(have_alias) { uint32_t a=(uint32_t)rt_strlen(first);rt_memcpy(expr,first,a);n=a;expr[n++]='-';expr[n++]='>'; }
        rt_memcpy(expr+n,name,(uint32_t)rt_strlen(name)+1u);
        rc=xb_interp_eval(ip,expr,&v,ec);if(rc)return rc;
    }
    rc=q_get_render(ip,&g,v,ec);if(rc)return rc;
    {
        const set_state *ss=set_get_state(ip);
        int delim=ss&&ss->delimiters;
        g.row=(uint8_t)row;g.col=(uint8_t)(col+(delim?1:0));
    }
    *out=g;
    if(ec)*ec=0;
    return INTERP_OK;
}
/* Append a resolved GET, paint it (with delimiter brackets) and leave the
 * cursor after it. Split from resolution so a combined SAY/GET whose GET
 * clause is invalid paints nothing at all (forms-f19 badcombo). */
/* SET DELIMITERS ON: the marks on either side of a GET's cells. */
void ibase_get_delims(xb_interp *ip,const xb_get *g)
{
    ibase_pal_t *pal=xb_interp_pal(ip);const set_state *ss=set_get_state(ip);
    unsigned close=q_get_cell(g,g->width);
    if(!ss||!ss->delimiters||!pal->paint||!g->col)return;
    if(pal->set_attr)pal->set_attr(pal,(uint8_t)ss->color_standard);
    (void)pal->paint(pal,g->row,(uint8_t)(g->col-1),&ss->delim_l,1);
    if(close<25u*80)(void)pal->paint(pal,(uint8_t)(close/80u),(uint8_t)(close%80u),&ss->delim_r,1);
}
static int q_get_commit(xb_interp *ip,xb_get *g,int *ec)
{
    xb_ctx *ctx=xb_interp_ctx(ip);ibase_pal_t *pal=xb_interp_pal(ip);
    const set_state *ss=set_get_state(ip);
    int delim=ss&&ss->delimiters;
    if(ctx->ngets==ctx->gets_cap) {
        uint32_t ncap=ctx->gets_cap?ctx->gets_cap*2u:8u;
        xb_get *next=(xb_get *)pal->acquire(pal,ncap*(uint32_t)sizeof(xb_get));
        if(!next){pal->release(pal,g->buf);if(ec)*ec=43;return -INTERP_ERR_NOMEM;}
        if(ctx->gets){rt_memcpy(next,ctx->gets,ctx->ngets*(uint32_t)sizeof(xb_get));pal->release(pal,ctx->gets);}
        ctx->gets=next;ctx->gets_cap=ncap;
    }
    ctx->gets[ctx->ngets++]=*g;
    q_get_paint(ip,&ctx->gets[ctx->ngets-1]);
    if(!q_quiet)ibase_get_delims(ip,g);
    {
        /* Real III+ forms-get: @ 8,75 GET of ten characters with
         * delimiters continues under column 76, closes at (10,78) and
         * leaves ROW()/COL() at (10,79), the same cells the edit uses. */
        unsigned after=q_get_cell(g,g->width+(delim?1u:0u));
        if(after>=25u*80) {   /* a field starting past column 79 */
            after=g->row*80u+g->col+g->width+(delim?1u:0u);
        }
        ctx->screen_row=(uint16_t)(after/80u);ctx->screen_col=(uint16_t)(after%80u);
    }
    if(ec)*ec=0;
    return INTERP_OK;
}
static int q_get_declare(xb_interp *ip,int row,int col,const char *tail,int *ec)
{
    xb_get g;int rc=q_get_resolve(ip,row,col,tail,&g,ec);
    if(rc)return rc;
    return q_get_commit(ip,&g,ec);
}
int ibase_get_field(xb_interp *ip,int row,int col,const char *name,int *ec)
{
    return q_get_declare(ip,row,col,name,ec);
}
/* Buffer -> value at confirm (stage 3 unformatted conversion). Returns 1 when
 * valid; an invalid date stays in the field (F08b refuses Enter). */
/* Pictured-field geometry: buf may carry a one-cell prefix ('(' from @()
 * before the template field; suffixes (')', " DB", " CR") trail it. */
static int q_pic_off(const xb_get *g)
{
    return (g->pic[0]=='@'&&g->buf[0]=='('&&rt_strlen(g->pic)>1&&
            (g->pic[1]=='('||g->pic[2]=='('))?1:0;
}
static int q_pic_ismask(const xb_get *g,int bufpos)
{
    int tl,ti=bufpos-q_pic_off(g);const char *t=q_pic_template(g->pic,&tl);char tc;
    if(tl==0)return g->type==XB_C; /* function-only picture: free entry */
    if(ti<0||ti>=tl)return 0;
    tc=t[ti];
    if(g->type==XB_N)return tc=='9'||tc=='#'||tc=='$'||tc=='*';
    return tc=='!'||tc=='X'||tc=='A'||tc=='N'||tc=='9'||tc=='#';
}
static int q_pic_next_mask(const xb_get *g,int from)
{
    int i;
    for(i=from;i<g->width;i++)if(q_pic_ismask(g,i))return i;
    return -1;
}
/* A cell the cursor stops on: Left and Right pass a number's point, a date's
 * separators and a picture's literals (real III+ forms-fill-arrows u1, u2,
 * forms-arrow-edit b1, b2). q_get_next and q_get_prev give the next such cell
 * from `from` on, or the last one before it, else -1. */
static int q_get_stop(const xb_get *g,int i)
{
    if(g->type==XB_D)return g->buf[i]!='/'&&g->buf[i]!='-'&&g->buf[i]!='.';
    return g->type==XB_L||!g->pic[0]||q_pic_ismask(g,i)||q_pic_next_mask(g,0)<0;
}
static int q_get_next(const xb_get *g,int from)
{
    for(;from<g->width;from++)if(q_get_stop(g,from))return from;
    return -1;
}
static int q_get_prev(const xb_get *g,int from)
{
    while(--from>=0)if(q_get_stop(g,from))return from;
    return -1;
}
/* Open or close one cell of a number at `pos`, within its whole or its
 * decimal part: Ins and typing push the cells right, Del and Backspace pull
 * them left (real III+ forms-fill-del z1-z4, forms-arrow-back d6). */
static void q_num_shift(xb_get *g,int pos,int open)
{
    int end=pos,i,p;
    while(end+1<g->width&&g->buf[end+1]!='.')end++;
    while(end>pos&&!q_pic_ismask(g,end))end--;
    if(open) {
        for(i=end;i>pos;i=p) { p=q_get_prev(g,i);if(p<pos)break;g->buf[i]=g->buf[p]; }
    } else {
        for(i=pos;i<end;i=p) { p=q_pic_next_mask(g,i+1);if(p<0||p>end)break;g->buf[i]=g->buf[p]; }
        g->buf[end]=' ';
    }
}
/* Enter ends a number at the cursor: the cells from it on are dropped once
 * the number has been typed in (real III+ forms-f22i R 5.00 and S 19,
 * forms-fill-num n2, forms-fill-num3 t1, t3, t6). Any other key that leaves
 * keeps the cells shown (forms-fill-num2 m1, forms-fill-exit x1, x4). A number
 * filled to its last cell has nothing after the cursor. */
static void q_num_enter(xb_get *g,int pos)
{
    int i;
    if(g->type!=XB_N||g->started!=1)return;
    for(i=pos;i<g->width;i++)if(q_pic_ismask(g,i)&&g->buf[i]!=' ') { g->buf[i]=' ';g->changed=1; }
}
static int q_pic_upper(const xb_get *g)
{
    int i;
    if(g->pic[0]!='@')return 0;
    for(i=1;g->pic[i]&&g->pic[i]!=' ';i++)if(g->pic[i]=='!')return 1;
    return 0;
}
static int q_get_parse(xb_interp *ip,const xb_get *g,xb_val *out)
{
    if(g->pic[0]&&g->type==XB_C) {
        /* The stored value is the buffer text, literals included, cut to
         * the source width (F10 phone mask into C(7): "123-457"). */
        uint16_t n=g->srcwidth<g->buflen?(uint16_t)g->srcwidth:(uint16_t)g->buflen;
        *out=xb_c(g->buf,n);return 1;
    }
    if(g->pic[0]&&g->type==XB_N) {
        /* Collect digit slots in template order around its decimal point. */
        int tl,ti,off=q_pic_off(g),dot=-1;const char *t=q_pic_template(g->pic,&tl);
        char num[64];int nn=0,seen_dot=0;
        /* The sign is wherever it was typed; the point key moves it right
         * with the integer digits (forms-f07 -12.345 shows -12.35). */
        { uint32_t i;for(i=0;i<g->buflen;i++)if((g->buf[i]>='0'&&g->buf[i]<='9')||(g->buf[i]=='-'&&q_pic_ismask(g,(int)i)))break;
          if((i<g->buflen&&g->buf[i]=='-')||g->buf[0]=='(')num[nn++]='-'; }
        for(ti=0;ti<tl;ti++)if(t[ti]=='.')dot=ti;
        for(ti=0;ti<tl;ti++) {
            char tc=t[ti];
            if(tc=='.'){num[nn++]='.';seen_dot=1;continue;}
            if(tc!='9'&&tc!='#'&&tc!='$'&&tc!='*')continue;
            { char bc=g->buf[off+ti];
              if(bc>='0'&&bc<='9'&&nn<60)num[nn++]=bc;
              /* A blank after the first digit ends the number, as VAL()
               * reads it: 9  -42.00 is 9 and 134 .50 is 134 (forms-fill-exit
               * x2, forms-fill-del z5). */
              else if(bc==' '&&nn&&num[nn-1]!='-')break; }
        }
        (void)dot;(void)seen_dot;
        /* The variable takes the picture's digit slots and point as its
         * width, commas dropped: forms-f10 M4 and forms-f18b G2 "123.40"
         * (999.99, ###.##), G3 "1234.56" (9,999.99). */
        { int w=0;xb_val v=xb_n(dec_parse(num,nn));
          for(ti=0;ti<tl;ti++)if(t[ti]=='.'||t[ti]=='9'||t[ti]=='#'||t[ti]=='$'||t[ti]=='*')w++;
          v.num_dec=g->dec;v.num_width=(uint16_t)w;*out=v; }
        return 1;
    }
    if(g->type==XB_C) { *out=xb_c(g->buf,(uint16_t)g->buflen);return 1; }
    if(g->type==XB_L) { *out=xb_l(g->buf[0]=='T'||g->buf[0]=='Y');return 1; }
    /* Date: three digit groups in the order SET DATE renders them, the year
     * group four digits under CENTURY ON (forms-f20b: 01151993 -> 1993-01-15;
     * BRITISH 310192 -> 1992-01-31), else 1900+yy, also when an edit retypes
     * part of a later date (forms-f20b G: 0202 over 01/01/02 -> 1902-02-02;
     * the canon two-digit rule, F17). forms-f22b types 010203 under ANSI
     * (1901-02-03), ITALIAN, FRENCH and GERMAN (1903-02-01), and 19920131 /
     * 31011992 under CENTURY ON ANSI / GERMAN. */
    {
        const xb_ctx *ctx=xb_interp_ctx(ip);
        int grp[3]={0,0,0},nd[3]={0,0,0},ng=0,blanks=0,allblank=1;uint32_t i;
        static const int dim[12]={31,28,31,30,31,30,31,31,30,31,30,31};
        int fmt=ctx?ctx->set_date_fmt:0,mm,dd,year,y;
        for(i=0;i<g->buflen;i++) {
            char c=g->buf[i];
            if(c>='0'&&c<='9') { if(ng<3){grp[ng]=grp[ng]*10+(c-'0');nd[ng]++;} allblank=0; }
            else if(c==' ') blanks++;
            else ng++;
        }
        if(allblank) { *out=xb_d(0);return 1; }
        if(blanks||nd[0]==0||nd[1]==0||nd[2]==0)return 0;
        if(fmt==XB_DATE_ANSI||fmt==XB_DATE_JAPAN) { y=grp[0];mm=grp[1];dd=grp[2]; }
        else if(fmt==XB_DATE_AMERICAN||fmt==XB_DATE_USA) { mm=grp[0];dd=grp[1];y=grp[2]; }
        else { dd=grp[0];mm=grp[1];y=grp[2]; }
        year=(ctx&&ctx->set_century)?y:1900+y;
        if(mm<1||mm>12)return 0;
        if(dd<1||dd>dim[mm-1]+(mm==2&&((year%4==0&&year%100!=0)||year%400==0)))return 0;
        *out=xb_d((double)jdn_from_ymd(year,mm,dd));return 1;
    }
}
/* A stored pictured number is shown again in its picture: forms-f20d
 * repaints "99     ." as "     99.00" when Enter leaves the field. */
static void q_get_reshow(xb_interp *ip,xb_get *g,const xb_val *v)
{
    xb_val fv;int fec=0;uint32_t n;
    if(g->type!=XB_N||!g->pic[0])return;
    if(xb_picture_format(xb_interp_ctx(ip),v,g->pic,(uint16_t)rt_strlen(g->pic),&fv,&fec))return;
    n=fv.u.c.len<g->width?fv.u.c.len:g->width;
    rt_memset(g->buf,' ',g->width);rt_memcpy(g->buf+(g->width-n),fv.u.c.p+(fv.u.c.len-n),n);
    q_get_paint(ip,g);
}
/* Only a value that was typed is held to its RANGE (forms-r07). */
static int q_in_range(const xb_get *g,const xb_val *v)
{
    double x=v->t==XB_N?v->u.n:v->t==XB_D?v->u.d:0;
    return !((g->range&1&&x<g->low)||(g->range&2&&x>g->high));
}
static uint8_t q_defer; /* ibase_read_form_run with defer set */
static int q_get_write(xb_interp *ip,xb_get *g,int *ec)
{
    xb_val v;wa_env *env=xb_interp_env(ip);
    /* Only a changed GET is stored. Real III+ leaves an untouched GET's
     * value exactly as it was: forms-f20a (CENTURY ON 1992 field, a 2002
     * date, 10/3, 12.345 under "999.99", BRITISH 31/01/92), forms-f11
     * N=-12.5 and forms-f20l (01 typed over 01/01/02 keeps 2002). */
    if(!g->changed)return 1;
    if(!q_get_parse(ip,g,&v))return -1;
    if(!q_in_range(g,&v)) { q_get_reshow(ip,g,&v);return -1; }
    /* Not stored: its work area was closed (forms-f20k), unbound, or a
     * memo cell. Kind 5, a new record's cell, stores as a field. */
    if(g->kind>=2&&g->kind!=5)return 1;
    /* A record form stores its fields only when the record is left with a
     * save key: Esc abandons every field typed (real III+ forms-edit-move m3). */
    if(q_defer&&g->kind!=0) { q_get_reshow(ip,g,&v);return 1; }
    if(g->kind==0&&g->type==XB_L&&g->buf[0]==' ')return 1; /* forms-f20m M: blank keeps the value */
    if(g->kind==0) {
        char tmp[256];
        if(v.t==XB_C) { uint32_t n=v.u.c.len>255?255:v.u.c.len;rt_memcpy(tmp,v.u.c.p,n);v=xb_c(tmp,(uint16_t)n); }
        if(v.t==XB_N&&g->pic[0]) {
            if(xb_interp_store_width(ip,g->name,&v)!=INTERP_OK)return -2;
            q_get_reshow(ip,g,&v);g->changed=0;return 1;
        }
        if(xb_interp_store(ip,g->name,&v)!=INTERP_OK)return -2;
        g->changed=0;return 1;
    }
    {
        int sel=wa_selected(env),rc;
        if(!wa_is_open(env,g->area)) { if(ec)*ec=12;return -2; }
        if(sel!=g->area)(void)wa_select(env,g->area);
        /* A logical field takes the typed letter itself, or a blank:
         * forms-f20m stores N and Y, forms-f20h N, forms-f20i ' '. */
        if(g->type==XB_L) { xb_val raw=xb_c(g->buf,1);rc=ibase_write_field_raw(ip,g->area,wa_recno(env,g->area),g->field,&raw,ec); }
        else rc=ibase_write_field(ip,g->area,wa_recno(env,g->area),g->field,&v,ec);
        if(sel!=g->area)(void)wa_select(env,sel);
        /* Stored once: the buffer is clean until another key changes it, so
         * leaving the field and then READ's final save never publish the
         * same edit twice (initech-el8uu: a second, failing save would
         * report failure after the first had replaced the file). READKEY's
         * history of changes is kept separately in q_read. */
        if(rc==INTERP_OK) { q_get_reshow(ip,g,&v);g->changed=0; }
        return rc==INTERP_OK?1:-2;
    }
}
/* READ: bounded per-key loop over the pending list (design section 4).
 * Key/exit/write-back facts are the F01-F05/F07-F09 captures named in the
 * README freeze. READ never reports success without consuming its exit
 * key: an exhausted input source fails loud with #29 instead of hanging
 * or silently ending the edit. */
#define QK_ENTER IBASE_KEY_ENTER
#define QK_ESC   IBASE_KEY_ESC
#define QK_UP    IBASE_KEY_UP
#define QK_DOWN  IBASE_KEY_DOWN
#define QK_LEFT  IBASE_KEY_LEFT
#define QK_RIGHT IBASE_KEY_RIGHT
#define QK_HOME  IBASE_KEY_HOME
#define QK_END   IBASE_KEY_END
#define QK_PGUP  IBASE_KEY_PGUP
#define QK_PGDN  IBASE_KEY_PGDN
#define QK_INS   IBASE_KEY_INS
#define QK_DEL   IBASE_KEY_DEL
#define QK_BS    IBASE_KEY_BS
#define QK_CTRLEND IBASE_KEY_CTRLEND
#define QK_TAB   IBASE_KEY_TAB
#define QK_SHTAB IBASE_KEY_SHTAB
#define QK_F1    IBASE_KEY_F1
#define QK_CTRLHOME IBASE_KEY_CTRLHOME
/* READ's per-key body for one GET (include/ibase/forms.h): the record
 * editors and the structure form apply their keys through it, so every
 * full-screen cell edits as READ does. The facts are the captures named at
 * each key; READ adds only the moves between GETs and the exits. */
int ibase_get_key(xb_interp *ip,xb_get *g,ibase_get_edit *st,int k)
{
    const set_state *ss=set_get_state(ip);
    int confirm=ss?ss->confirm:0,pos=st->pos,insert=pal_insert(xb_interp_pal(ip),-1),result=IBASE_GET_DONE;
    char before[256],paintref[256];
    if(!g||!g->buf)return IBASE_GET_OTHER;
    if(g->kind==4) {
        /* A memo cell takes no typing (real III+ forms-edit-memo k1: X leaves
         * memo as it was); Home and End belong to the form's chains. */
        /* Left and Right step through its word (forms-arrow-memo m2, m3). */
        if(k==QK_HOME||k==1||k==QK_END||k==6)return IBASE_GET_OTHER;
        if(k==QK_LEFT||k==19||k==QK_BS) { if(!pos)return IBASE_GET_OTHER;pos--; }
        else if(k==QK_RIGHT||k==4) { if(pos+1>=g->width)return IBASE_GET_OTHER;pos++; }
        else pos=0;
        st->pos=pos;q_get_edit_cursor(ip,g,(unsigned)pos);return IBASE_GET_DONE;
    }
    rt_memcpy(before,g->buf,g->width);rt_memcpy(paintref,g->buf,g->width);
    if(k==QK_HOME||k==1) {
        /* Home and Ctrl-A move a word left: to the start of the word
         * the cursor is in, else to the previous word's start (real
         * III+ forms-f21a: "AB CD EF" from cell 7 to 6, then to 3).
         * At the field start the key belongs to the caller (READ's Home
         * chain, F02/F02c/F18a). */
        if(pos<=0)return IBASE_GET_OTHER;
        if(g->buf[pos]!=' '&&g->buf[pos-1]!=' ') { while(pos>0&&g->buf[pos-1]!=' ')pos--; }
        else {
            int p2=pos-1;
            while(p2>0&&g->buf[p2]==' ')p2--;
            while(p2>0&&g->buf[p2-1]!=' ')p2--;
            pos=p2>0?p2:0;
        }
        st->pos=pos;q_get_edit_cursor(ip,g,(unsigned)pos);
        return IBASE_GET_DONE;
    }
    if(k==QK_END||k==6) {
        /* End and Ctrl-F move a word right: to the next word's start,
         * and from the last word to the end of the content (real III+
         * forms-f21a: "AB CD EF" from 0 to 3, 6, then 7). At the end of
         * the content the key belongs to the caller (READ's End chain,
         * F02d/F18c). */
        int e=g->width-1;while(e>0&&g->buf[e]==' ')e--;
        int epos=(g->buf[e]==' ')?e:(e<g->width-1?e+1:e);
        int p2=pos;
        while(p2<g->width&&g->buf[p2]!=' ')p2++;
        while(p2<g->width&&g->buf[p2]==' ')p2++;
        if(p2<g->width)pos=p2;
        else if(pos<epos)pos=epos;
        else return IBASE_GET_OTHER;
        st->pos=pos;q_get_edit_cursor(ip,g,(unsigned)pos);
        return IBASE_GET_DONE;
    }
    /* Left and Backspace at the first cell and Right at the last belong to
     * the caller: they go on to the next GET (forms-fill-arrows u3, u5, u6). */
    if(k==QK_LEFT||k==19) { int p=q_get_prev(g,pos);if(p<0)return IBASE_GET_OTHER;pos=p; }
    else if(k==QK_RIGHT||k==4) { int p=q_get_next(g,pos+1);if(p<0)return IBASE_GET_OTHER;pos=p; }
    else if(k==QK_INS||k==22) { insert=!insert;(void)pal_insert(xb_interp_pal(ip),insert); }
    else if(k==QK_DEL||k==7) {
        if(g->pic[0]&&g->type==XB_N) { if(q_pic_ismask(g,pos)) { q_num_shift(g,pos,0);g->started=1; } }
        else if(g->pic[0]) { if(q_pic_ismask(g,pos))g->buf[pos]=' '; }
        else if(g->type==XB_C) { int i;for(i=pos;i<g->width-1;i++)g->buf[i]=g->buf[i+1];g->buf[g->width-1]=' '; }
    }
    else if(k==QK_BS) {
        int i=q_get_prev(g,pos);
        if(i<0)return IBASE_GET_OTHER;
        pos=i;
        if(g->type==XB_N&&g->pic[0]) { q_num_shift(g,pos,0);g->started=1; }
        else if(g->type==XB_C&&!g->pic[0]) { for(;i<g->width-1;i++)g->buf[i]=g->buf[i+1];g->buf[g->width-1]=' '; }
        else g->buf[i]=' ';
    }
    else if(k==20) {
        /* Ctrl-T closes up a word and the blanks after it from its first
         * letter, the rest of the word from inside it, or the blanks the
         * cursor is on (forms-keys-c, -d); not past the point, a separator
         * or a picture's literal (forms-keys-a k6, forms-keys-e). */
        int end=pos,n=pos,i,first=g->buf[pos]!=' '&&(pos==0||g->buf[pos-1]==' ');
        while(end<g->width&&q_get_next(g,end)==end)end++;
        while(n<end&&(g->buf[n]==' ')==(g->buf[pos]==' '))n++;
        while(first&&n<end&&g->buf[n]==' ')n++;
        for(i=pos;n>pos&&i<end;i++)g->buf[i]=i+n-pos<end?g->buf[i+n-pos]:' ';
        if(g->pic[0]&&g->type==XB_N)g->started=1;
    }
    else if(k==25) { /* Ctrl-Y: clear from cursor to end (F04) */
        int i;
        if(g->pic[0]) {
            for(i=pos;i<g->width;i++)if(q_pic_ismask(g,i))g->buf[i]=' ';
            if(g->type==XB_N)g->started=1;
        } else {
            /* A date keeps its separator cells (F08 c-blanked "  /  /  "). */
            for(i=pos;i<g->width;i++)
                if(!(g->type==XB_D&&(g->buf[i]=='/'||g->buf[i]=='-'||g->buf[i]=='.')))g->buf[i]=' ';
        }
    }
    else if(k>=32&&k<127) {
        int accepted=0;
        if(g->type==XB_L) {
            char u=q_up1((char)k);
            int tl;const char *tp=q_pic_template(g->pic,&tl);
            int yform=g->pic[0]&&tl==1&&tp[0]=='Y';
            /* The typed letter itself (forms-f20m: n shows N, y shows Y). */
            if(u=='T'||u=='Y'){g->buf[0]=yform?'Y':u;accepted=1;}
            else if(u=='F'||u=='N'){g->buf[0]=yform?'N':u;accepted=1;}
            /* CONFIRM OFF: the one cell is full (forms-fill-read c2, c5;
             * forms-fill-append a2, a3). */
            if(accepted&&!confirm)result=IBASE_GET_FULL;
        } else if(g->pic[0]&&g->type==XB_N) {
            int tl,ti,off=q_pic_off(g),dot=-1;const char *tp=q_pic_template(g->pic,&tl);
            for(ti=0;ti<tl;ti++)if(tp[ti]=='.')dot=off+ti;
            if((k>='0'&&k<='9')||k=='-'||k=='+'||k=='.') {
                /* Typing replaces the cell under the cursor and leaves the
                 * others: real III+ forms-f22i R=12.34 under "999.99" shows
                 * 512.34 after 5, forms-f22a N=0 shows "12       0"; Enter
                 * then drops the rest (q_num_enter). A width typed in the
                 * structure form starts afresh. */
                if(!g->started&&g->kind==3) {
                    int i;for(i=pos;i<g->width;i++)if(q_pic_ismask(g,i)){g->buf[i]=' ';paintref[i]=' ';}
                }
                g->started=1;
                accepted=1;
                if(k=='.') {
                    /* The point right-justifies the integer part and
                     * repaints it (forms-f22i Q: 5 then . shows 5.34 with
                     * the old 34 still on screen; forms-f07 -12.345). With
                     * no decimal places it does nothing (forms-f07 N4). */
                    if(dot>=0) {
                        char ch[64];int nc=0,i,np;
                        for(i=0;i<dot&&i<pos;i++)if(q_pic_ismask(g,i)&&g->buf[i]!=' '&&nc<63)ch[nc++]=g->buf[i];
                        for(i=dot-1;i>=0;i--)if(q_pic_ismask(g,i))g->buf[i]=nc>0?ch[--nc]:' ';
                        for(i=0;i<=dot;i++)paintref[i]=(char)(g->buf[i]^0x7f);
                        np=q_pic_next_mask(g,dot+1);if(np>=0)pos=np;
                    }
                } else {
                    int mp=q_pic_next_mask(g,pos),np;
                    if(mp<0)mp=pos;
                    if(insert&&g->kind!=3)q_num_shift(g,mp,1);
                    g->buf[mp]=(char)k;
                    /* Past the last slot a key overwrites it (forms-f22a
                     * 1234567890 then 12 shows 1234567892; forms-f20f
                     * decimals); a full integer part continues past the
                     * point (forms-f20f 1234567890.15). */
                    np=q_pic_next_mask(g,mp+1);pos=np>=0?np:mp;
                    if(np<0)g->started=2;
                    /* CONFIRM OFF: a full numeric GET goes on to the
                     * next one (forms-f22a K1 1234567890, K2 78). */
                    if(np<0&&!confirm)result=IBASE_GET_FULL;
                }
            }
        } else if(g->pic[0]) { /* pictured character entry (F10) */
            int mp=q_pic_next_mask(g,pos);
            if(mp<0&&confirm) { int i;for(i=g->width-1;i>=0;i--)if(q_pic_ismask(g,i)){mp=i;break;} }
            if(mp>=0) {
                int tl,ti=mp-q_pic_off(g);const char *tp=q_pic_template(g->pic,&tl);char tc=tl?tp[ti]:'X';
                char u=q_up1((char)k);int ok=0;
                if(tc=='X'||tc=='!')ok=1;
                else if(tc=='A')ok=(u>='A'&&u<='Z')||k==' ';
                else if(tc=='N')ok=(u>='A'&&u<='Z')||(k>='0'&&k<='9');
                else if(tc=='9')ok=(k>='0'&&k<='9');
                else if(tc=='#')ok=(k>='0'&&k<='9')||k==' ';
                /* The cursor stays on a full mask's last cell under
                 * CONFIRM ON (forms-f10 M1 CURSOR 05 13, M2 05 16). */
                if(ok){int np;g->buf[mp]=(tc=='!'||q_pic_upper(g))?u:(char)k;np=q_pic_next_mask(g,mp+1);pos=np>=0?np:mp;accepted=1;
                    /* CONFIRM OFF: a full mask goes on (forms-fill-pic p1, p2, p4). */
                    if(np<0&&!confirm)result=IBASE_GET_FULL;}
            }
        } else if(g->type==XB_D) {
            if(k>='0'&&k<='9') {
                while(pos<g->width&&(g->buf[pos]=='/'||g->buf[pos]=='-'||g->buf[pos]=='.'))pos++;
                if(pos<g->width) {
                    g->buf[pos]=(char)k;accepted=1;
                    if(pos<g->width-1)pos++;
                    /* CONFIRM OFF: a full date goes on to the next GET
                     * (forms-fill-read c1, c6; forms-fill-append a1), an
                     * invalid one stays (forms-fill-baddate h1). Under
                     * CONFIRM ON a key overwrites the last cell
                     * (forms-fill-confirm e1). */
                    else if(!confirm)result=IBASE_GET_FULL;
                }
                /* The cursor passes a separator straight after a digit:
                 * forms-f20l 01 over 01/01/02 leaves it on cell 3,
                 * forms-f20b 0202 on cell 6. */
                while(pos<g->width-1&&(g->buf[pos]=='/'||g->buf[pos]=='-'||g->buf[pos]=='.'))pos++;
            }
        } else { /* XB_C */
            if(insert) { int i;for(i=g->width-1;i>pos;i--)g->buf[i]=g->buf[i-1]; }
            g->buf[pos]=(char)k;accepted=1;
            if(pos<g->width-1)pos++;
            /* Full field auto-advances under CONFIRM OFF (F05a). */
            else if(!confirm)result=IBASE_GET_FULL;
        }
        if(!accepted)q_bell(ip); /* refused key: forms-f07 X, forms-f14 */
    }
    else return IBASE_GET_OTHER;
    /* A GET is changed when a key altered its buffer, not merely when a
     * key was accepted: real III+ forms-f20l typing AB over ABCD and 01
     * over 01/01/02 leaves READKEY 15, X then Left A over ABCD gives 271. */
    if(rt_memcmp(before,g->buf,g->width))g->changed=1;
    q_get_paint_changed(ip,g,paintref);
    if(result==IBASE_GET_DONE)q_get_edit_cursor(ip,g,(unsigned)pos);
    st->pos=pos;st->insert=insert;
    return result;
}
/* An unbound GET (include/ibase/forms.h): no field or memory variable
 * behind it; the caller reads the buffer back with ibase_get_value. */
int ibase_get_init(xb_interp *ip,xb_get *g,int row,int col,int type,int width,int dec,const char *text)
{
    ibase_pal_t *pal=xb_interp_pal(ip);uint32_t i,n;
    if(!g||!pal||(type!=XB_C&&type!=XB_N)||width<1||width>254||row<0||row>24||col<0||col>79||
       dec<0||(type==XB_N&&dec&&dec+2>width))return -INTERP_ERR_SYNTAX;
    rt_memset(g,0,sizeof *g);
    g->row=(uint8_t)row;g->col=(uint8_t)col;g->width=(uint16_t)width;g->srcwidth=(uint16_t)width;
    g->type=(uint8_t)type;g->kind=3;g->field=-1;g->dec=(int16_t)(type==XB_N?dec:0);
    if(type==XB_N&&(uint32_t)width<sizeof g->pic) {
        /* The picture of its own width, as a numeric field GET (forms-f20d). */
        uint32_t dot=dec?(uint32_t)(width-dec-1):(uint32_t)width;
        for(i=0;i<(uint32_t)width;i++)g->pic[i]=i==dot?'.':'9';
        g->pic[width]=0;g->implicit=1;
    }
    g->buf=(char *)pal->acquire(pal,(uint32_t)width+1u);
    if(!g->buf)return -INTERP_ERR_NOMEM;
    rt_memset(g->buf,' ',(uint32_t)width);g->buf[width]=0;g->buflen=(uint32_t)width;
    n=text?(uint32_t)rt_strlen(text):0u;
    if(n>(uint32_t)width)n=(uint32_t)width;
    if(n)rt_memcpy(g->buf,text,n);
    q_get_paint(ip,g);
    return INTERP_OK;
}
int ibase_get_value(xb_interp *ip,const xb_get *g,xb_val *out)
{
    return g&&g->buf?q_get_parse(ip,g,out):0;
}
void ibase_get_paint(xb_interp *ip,const xb_get *g)
{
    if(g&&g->buf)q_get_paint(ip,g);
}
void ibase_get_cursor(xb_interp *ip,xb_get *g,int pos)
{
    if(g&&pos>=0)q_get_edit_cursor(ip,g,(unsigned)pos);
}
void ibase_get_free(xb_interp *ip,xb_get *g)
{
    ibase_pal_t *pal=xb_interp_pal(ip);
    if(g&&g->buf&&pal)pal->release(pal,g->buf);
    if(g)g->buf=(char *)0;
}
static void q_get_reshow_valid(xb_interp *ip,xb_get *g)
{
    xb_val v;
    if(q_get_parse(ip,g,&v))q_get_reshow(ip,g,&v);
}
/* An invalid date, or a value outside its RANGE,
 * keeps the cursor in its GET, at the first cell. With the
 * bar (always in BROWSE) row 24 says so, else with SCOREBOARD ON row 0 from
 * column 39, and only a space goes on; without either there is the bell alone
 * (real III+ forms-fill-baddate h1-h4, forms-baddate-dot s1-s4,
 * forms-baddate-browse v1-v5, forms-fill-read c3). */
static int q_bad_date(xb_interp *ip,const ibase_read_form *rf,const xb_get *g)
{
    char say[80];uint32_t len=0;xb_val v;
    ibase_pal_t *pal=xb_interp_pal(ip);const set_state *ss=set_get_state(ip);xb_ctx *ctx=xb_interp_ctx(ip);
    int bar=ctx->set_status||rf->browse;
    if(g->range&&q_get_parse(ip,g,&v)) {
        /* The bounds with the decimals of the field or variable, whatever
         * the PICTURE (forms-r07 g5); "None" for one left out.
         * On row 0 a pair of dates leaves no room for the rest (forms-r09). */
        int i;
        q_append(say,&len,sizeof say,"RANGE is ",9);
        for(i=0;i<2;i++) {
            char one[Q_LINEBUF];uint32_t n=0,k=0;
            if(g->range&(1<<i)) {
                double x=i?g->high:g->low;
                xb_val b=g->type==XB_D?xb_d(x):xb_n(x);
                if(g->type==XB_N) { b.num_width=19;b.num_dec=g->rdec;xb_fixed_picture(ctx,&b); }
                q_render_val(one,&n,sizeof one,&b,ctx,0);
                while(k<n&&one[k]==' ')k++;
            } else { rt_memcpy(one,"None",4);n=4; }
            q_append(say,&len,sizeof say,one+k,n-k);
            if(!i)q_append(say,&len,sizeof say," to ",4);
        }
        if(bar||39u+len+14u<=80u)q_append(say,&len,sizeof say," (press SPACE)",14);
        q_get_cursor(ip,g->row,g->col+g->width);
    } else q_append(say,&len,sizeof say,"Invalid date. (press SPACE)",27);
    q_bell(ip);
    if(pal->paint&&(bar||!ctx->scoreboard_off)) {
        uint8_t row=ctx->screen_row<25?(uint8_t)ctx->screen_row:24,col=ctx->screen_col<79?(uint8_t)ctx->screen_col:79;
        uint8_t at=bar?0:39,n=bar?80:(uint8_t)len;
        char line[80];int k;
        rt_memset(line,' ',sizeof line);rt_memcpy(line+(bar?(79u-len)/2u:0u),say,len);
        if(pal->set_attr)pal->set_attr(pal,ss?(uint8_t)ss->color_standard:0x07);
        (void)pal->paint(pal,bar?24:0,at,line,n);
        (void)pal->paint(pal,row,col,"",0);
        do k=ibase_get_read_key(pal); while(k>=0&&k!=' ');
        rt_memset(line,' ',sizeof line);
        (void)pal->paint(pal,bar?24:0,at,line,n);
    }
    q_get_cursor(ip,g->row,g->col);
    return 0;
}
/* The GET a form's place `i` stands for (ibase_read_form.map). */
static xb_get *q_form_get(xb_ctx *ctx,const ibase_read_form *rf,uint32_t i)
{
    return &ctx->gets[rf->map?rf->map[i]:i];
}
/* READ's key loop over the pending GETs, from GET rf->cur at offset rf->pos
 * (include/ibase/forms.h ibase_read_form_run). In a form (the record editors)
 * F1, Ctrl-Home and Ctrl-U also end it, with rf->code 0 and the key in
 * rf->key; READ itself ignores them. */
static int q_read_loop(xb_interp *ip,ibase_read_form *rf,int form,int *ec)
{
    xb_ctx *ctx=xb_interp_ctx(ip);ibase_pal_t *pal=xb_interp_pal(ip);
    uint32_t cur=rf->cur;int pos=rf->pos,insert=rf->insert,any_change=rf->any_change;
    int code=15,done=0,save_cur=1;
    /* A page of a record form ends where the list would (real III+
     * forms-edit-wide x1-x2, x4). */
    uint32_t lo=(form&&rf->hi)||rf->page?rf->lo:0u,hi=(form&&rf->hi)||rf->page?rf->hi:ctx->ngets;
    rf->key=0;
    while(!done) {
        int k=ibase_get_read_key(pal);
        xb_get *g=lo<hi?q_form_get(ctx,rf,cur):(xb_get *)0;
        if(k<0) { if(ec)*ec=29;ibase_gets_clear(ip);return -INTERP_ERR_EVAL; }
        /* A record form leaves on F1 (help box), Ctrl-Home (memo) and Ctrl-U
         * (delete mark): real III+ forms-edit-nav a2, forms-edit-move m5. */
        if(form&&(k==QK_F1||k==QK_CTRLHOME||k==21||(k==IBASE_KEY_CTRLPGDN&&!rf->browse))) { rf->key=k;code=0;done=1;break; }
        /* BROWSE pans on Ctrl-Left and Ctrl-Right (forms-pan-a a2-a8). */
        if(form&&rf->browse&&g&&(k==IBASE_KEY_CTRLLEFT||k==IBASE_KEY_CTRLRIGHT)) {
            int w=q_get_write(ip,g,ec);
            if(w==-1){pos=q_bad_date(ip,rf,g);continue;}
            if(w==-2)return -INTERP_ERR_EVAL;
            rf->key=k;code=0;done=1;break;
        }
        /* A memo's GET: with a format Ctrl-Home and Ctrl-PgDn edit the memo
         * (forms-r08 m4), without one they leave READ (m1; READKEY 33, 35). */
        if(!form&&g&&g->kind==4&&(k==QK_CTRLHOME||k==IBASE_KEY_CTRLPGDN)) {
            rf->key=k;code=rf->page?0:k==QK_CTRLHOME?33:35;done=1;break;
        }
        if(k==0||k>=QK_F1)continue; /* F1, ^Home, ^Left, ^Right: no READ meaning */
        /* Exit keys shared by empty and active READs (F01/F03). */
        if(k==QK_ESC||k==17) { code=12;save_cur=0;done=1;break; }
        if(g&&(k==QK_PGUP||k==18||k==QK_PGDN||k==3||k==QK_CTRLEND||k==23)) {
            /* A save exit cannot leave an invalid date: real III+ keeps
             * READ with the cursor at the field start, as Enter does
             * (forms-f08), for PgDn (forms-f21c, f22g), PgUp and Ctrl-End
             * (forms-f22c), Ctrl-W and Ctrl-R (forms-f22e), and End
             * (forms-f22g). */
            xb_val probe;
            if(g->changed&&(!q_get_parse(ip,g,&probe)||!q_in_range(g,&probe))) {
                q_get_reshow_valid(ip,g);pos=q_bad_date(ip,rf,g);continue;
            }
        }
        if(k==QK_PGUP||k==18) { code=6;done=1;break; }
        if(k==QK_PGDN||k==3) { code=7;done=1;break; }
        if(k==QK_CTRLEND||k==23) { code=14;done=1;break; }
        if(!g) {
            /* A READ with no pending GET takes exactly one key, whatever it
             * is (forms-f01 OUT.MEM: after READ consumed `R`, the rest of the
             * typed `RK2=READKEY()` ran as the command `K2=...`; forms-f12
             * Enter and forms-f21c X both give READKEY 15). */
            if(k==QK_UP)code=4;
            else if(k==QK_DOWN)code=5;
            else code=15; /* Enter (forms-f12) and X (forms-f21c RK4) */
            done=1;break;
        }
        /* Enter at the start of an untouched blank record ends APPEND
         * (real III+ forms-append-a d4). */
        if(form&&rf->enter_ends&&k==QK_ENTER&&cur==0&&pos==0&&!any_change) { code=15;done=1;break; }
        /* BROWSE: Home and End move to the previous and next field, at its
         * first cell (real III+ forms-browse-a r5); past the record's ends
         * they go to the record above or below (forms-arrow-browse a6,
         * forms-arrow-browse2 e1). */
        if(form&&rf->browse&&(k==QK_HOME||k==1||k==QK_END||k==6)) {
            int w=q_get_write(ip,g,ec);
            if(w==-1){pos=q_bad_date(ip,rf,g);continue;}
            if(w==-2)return -INTERP_ERR_EVAL;
            if(k==QK_HOME||k==1) { if(cur==lo) { code=4;done=1;break; } cur--; }
            else { if(cur+1>=hi) { code=5;done=1;break; } cur++; }
            g=q_form_get(ctx,rf,cur);pos=0;q_get_edit_cursor(ip,g,0u);continue;
        }
        if(k==QK_ENTER||k==QK_DOWN||k==24) {
            int w;
            if(k==QK_ENTER)q_num_enter(g,pos);
            w=q_get_write(ip,g,ec);
            if(w==-1){pos=q_bad_date(ip,rf,g);continue;} /* invalid date stays, cursor home (F08b) */
            if(w==-2)return -INTERP_ERR_EVAL;
            /* BROWSE: Down leaves the record from any field (forms-browse-a r2). */
            if(form&&rf->browse&&k!=QK_ENTER) { code=5;done=1;break; }
            /* BROWSE: Enter on the last field goes to the next record
             * keeping the field too (forms-arrow-browse2 e6). */
            if(cur+1>=hi) { code=(k==QK_ENTER&&!(form&&rf->browse))?15:5;done=1;break; }
            /* Enter starts the next field at its first cell; Down and Ctrl-X
             * keep the cursor's offset (real III+ forms-f21b: cell 2 of C to
             * cell 2 of D and back with Ctrl-E). */
            cur++;g=q_form_get(ctx,rf,cur);
            if(k==QK_ENTER)pos=0; else if(pos>g->width-1)pos=g->width-1;
            q_get_edit_cursor(ip,g,(unsigned)pos);continue;
        }
        if(k==QK_UP||k==5) {
            /* Up and a second Home on an invalid date: real III+ never
             * leaves READ (three debug mints, phase3/base-forms-3-mints/
             * unpinnable-f22f-home-up; it stops taking keys, so no capture
             * can be pinned). The refusal below keeps READ, like Enter. */
            int w=q_get_write(ip,g,ec);
            if(w==-1){pos=q_bad_date(ip,rf,g);continue;}
            if(w==-2)return -INTERP_ERR_EVAL;
            if(cur==lo||(form&&rf->browse)) { code=4;done=1;break; }
            cur--;g=q_form_get(ctx,rf,cur);if(pos>g->width-1)pos=g->width-1;
            q_get_edit_cursor(ip,g,(unsigned)pos);continue;
        }
        /* In a record form End takes a number to its last cell at once
         * (forms-edit-end t7). */
        if(form&&(k==QK_END||k==6)&&g->type==XB_N&&pos<g->width-1) {
            pos=g->width-1;q_get_edit_cursor(ip,g,(unsigned)pos);continue;
        }
        {
            ibase_get_edit st;int r;
            st.pos=pos;st.insert=insert;
            r=ibase_get_key(ip,g,&st,k);
            pos=st.pos;insert=st.insert;
            if(r<0)return r;
            if(g->changed)any_change=1;
            if(r==IBASE_GET_DONE)continue;
            if(r==IBASE_GET_FULL) {
                /* CONFIRM OFF: a full GET goes on to the next one, the
                 * last ends READ (forms-f05a, forms-f22a K1 and K2). */
                int w=q_get_write(ip,g,ec);
                if(w==-2)return -INTERP_ERR_EVAL;
                /* The question is asked with the cursor past the full date
                 * (forms-fill-baddate h1). */
                if(w==-1) { q_get_cursor(ip,g->row,g->col+g->width);pos=q_bad_date(ip,rf,g); }
                /* BROWSE: the last field, full, goes to the next record
                 * keeping the field, as Down does (forms-fill-browse g3). */
                else if(cur+1>=hi){code=form&&rf->browse?5:15;done=1;break;}
                else {
                    /* To its first slot (forms-fill-pic p3: past the bracket). */
                    cur++;g=q_form_get(ctx,rf,cur);pos=q_get_next(g,0);
                    if(pos<0)pos=0;
                }
                q_get_edit_cursor(ip,g,(unsigned)pos);continue;
            }
        }
        if(k==QK_LEFT||k==19||k==QK_BS||k==QK_RIGHT||k==4) {
            /* Past the GET's ends the arrows go on, to the last cell of the
             * GET before or the first of the next (forms-fill-arrows u3, u6;
             * forms-arrow-back d2). Past the list's ends READ leaves with
             * READKEY 0 or 1 (forms-arrow-read c1, c4, c5), a record form
             * goes to the record before or after (forms-arrow-back d1,
             * forms-fill-arrows u5), and BROWSE too, keeping the field
             * (forms-arrow-browse a4, forms-arrow-browse2 e2-e4). */
            int right=k==QK_RIGHT||k==4,w=q_get_write(ip,g,ec);
            if(w==-1){pos=q_bad_date(ip,rf,g);continue;}
            if(w==-2)return -INTERP_ERR_EVAL;
            if(right?cur+1>=hi:cur==lo) {
                code=!form?right:rf->browse?4+right:2+right;done=1;break;
            }
            if(right)cur++;else cur--;
            if(!form)any_change=1; /* READKEY() counts it (forms-arrow-read c4-c7) */
            g=q_form_get(ctx,rf,cur);pos=right?q_get_next(g,0):q_get_prev(g,g->width);
            if(pos<0)pos=0;
            q_get_edit_cursor(ip,g,(unsigned)pos);continue;
        }
        if(k==QK_HOME||k==1) {
            /* Home chain (F02/F02c/F18a): at the start of a later field to
             * the previous field; at the very start of the first GET it
             * exits READ with READKEY 2. */
            int w=q_get_write(ip,g,ec);
            if(w==-1){pos=q_bad_date(ip,rf,g);continue;}
            if(w==-2){ibase_gets_clear(ip);return -INTERP_ERR_EVAL;}
            if(cur==lo){code=2;done=1;break;}
            /* Previous field, at its last cell even when blank
             * (F19 h2 CURSOR 05 13 on a SPACE(4) field). */
            cur--;g=q_form_get(ctx,rf,cur);pos=g->width-1;
            q_get_edit_cursor(ip,g,(unsigned)pos);continue;
        }
        if(k==QK_END||k==6) {
            /* In a record form End stops on the last cell too, then goes to
             * the next field's first (forms-edit-end t1-t8; a memo, forms-edit-memo2 m1). */
            if(form) {
                int w;
                if(pos<g->width-1) { pos=g->width-1;q_get_edit_cursor(ip,g,(unsigned)pos);continue; }
                w=q_get_write(ip,g,ec);
                if(w==-1){pos=q_bad_date(ip,rf,g);continue;}
                if(w==-2)return -INTERP_ERR_EVAL;
                if(cur+1>=hi){code=3;done=1;break;}
                cur++;g=q_form_get(ctx,rf,cur);pos=0;
                q_get_edit_cursor(ip,g,0u);continue;
            }
            /* End chain (F02d/F18c): at the end of the field's content to
             * the next field; at the end of the last GET it exits READ
             * with READKEY 3. */
            int e,w=q_get_write(ip,g,ec);
            if(w==-1){pos=q_bad_date(ip,rf,g);continue;}
            if(w==-2){ibase_gets_clear(ip);return -INTERP_ERR_EVAL;}
            if(cur+1>=hi){code=3;done=1;break;}
            cur++;g=q_form_get(ctx,rf,cur);
            e=g->width-1;while(e>0&&g->buf[e]==' ')e--;
            pos=(g->buf[e]==' ')?e:(e<g->width-1?e+1:e);
            q_get_edit_cursor(ip,g,(unsigned)pos);continue;
        }
        q_get_edit_cursor(ip,g,(unsigned)pos);
    }
    if(lo<hi&&save_cur) {
        int w=q_get_write(ip,q_form_get(ctx,rf,cur),ec);
        if(w==-2)return -INTERP_ERR_EVAL;
        /* A save-exit on an unparseable current field keeps the old value:
         * the buffer is dropped with the list below. */
    }
    rf->cur=cur;rf->pos=pos;rf->insert=insert;rf->any_change=any_change;
    rf->code=code;rf->saved=save_cur;
    return INTERP_OK;
}
int ibase_read_form_run(xb_interp *ip,ibase_read_form *rf,int *ec)
{
    xb_ctx *ctx=xb_interp_ctx(ip);
    if(!ctx->ngets&&!rf->page) { if(ec)*ec=0;return -INTERP_ERR_EVAL; }
    if(rf->page&&rf->hi==rf->lo) { rf->cur=rf->lo;rf->pos=0;return q_read_loop(ip,rf,1,ec); }
    if(rf->cur>=(rf->map?rf->hi:ctx->ngets)) { rf->cur=(rf->map?rf->hi:ctx->ngets)-1u;rf->pos=0; }
    if(rf->pos<0||rf->pos>=q_form_get(ctx,rf,rf->cur)->width)rf->pos=0;
    q_get_edit_cursor(ip,q_form_get(ctx,rf,rf->cur),(unsigned)rf->pos);
    q_defer=(uint8_t)(rf->defer!=0);
    {
        int rc=q_read_loop(ip,rf,1,ec);
        q_defer=0;
        return rc;
    }
}
/* Release the GETs from n on and keep the first n pending (BROWSE paints
 * the other records' cells through GETs of their own). */
void ibase_gets_trim(xb_interp *ip,uint32_t n)
{
    xb_ctx *ctx=xb_interp_ctx(ip);ibase_pal_t *pal=xb_interp_pal(ip);
    if(!n) { ibase_gets_clear(ip);return; }
    while(ctx->ngets>n) {
        xb_get *g=&ctx->gets[--ctx->ngets];
        if(g->buf) { pal->release(pal,g->buf);g->buf=(char *)0; }
    }
}
int ibase_gets_write(xb_interp *ip,int *ec)
{
    xb_ctx *ctx=xb_interp_ctx(ip);uint32_t i;
    for(i=0;i<ctx->ngets;i++) {
        /* An unparseable field keeps its stored value, as READ's save exit
         * does (the loop refuses to leave on one, forms-f08). */
        if(q_get_write(ip,&ctx->gets[i],ec)==-2)return -INTERP_ERR_EVAL;
    }
    if(ec)*ec=0;
    return INTERP_OK;
}
void ibase_get_empty(xb_interp *ip,xb_get *g)
{
    uint32_t i;
    /* Empty cells: APPEND shows "     .  " for an N(8,2) (real III+
     * forms-append-a d1), as EDIT does for a field APPEND BLANK left blank
     * (forms-append-b p3), and "  /  /  " for a date (forms-edit-types f1);
     * digits and signs go, the point and the date separators stay. */
    for(i=0;i<g->buflen;i++) {
        char c=g->buf[i];
        if(g->type==XB_C||g->type==XB_L||(c>='0'&&c<='9')||(g->type==XB_N&&c=='-'))g->buf[i]=' ';
    }
    q_get_paint(ip,g);
}
int ibase_get_blank(xb_interp *ip,int row,int col,const char *name,int *ec)
{
    xb_ctx *ctx=xb_interp_ctx(ip);
    int rc=q_get_declare(ip,row,col,name,ec);
    if(rc)return rc;
    ctx->gets[ctx->ngets-1u].kind=5;
    ibase_get_empty(ip,&ctx->gets[ctx->ngets-1u]);
    return INTERP_OK;
}
int ibase_get_memo(xb_interp *ip,int row,int col,int field,int *ec)
{
    xb_get g;int rc=ibase_get_init(ip,&g,row,col,XB_C,4,0,"memo");
    if(rc) { if(ec)*ec=0;return rc; }
    g.kind=4;g.field=(int16_t)field;g.area=(int16_t)wa_selected(xb_interp_env(ip));
    return q_get_commit(ip,&g,ec);
}
/* READ with a format open (forms-r02, r12, r13): the pending GETs go, the
 * format's pages are read one after the other, and what was typed on all of
 * them is stored at the end unless Esc ends it. The bar reads READ. The
 * cursor stays on the page: a program's next line goes under it (r06). */
static int q_read_format(xb_interp *ip,ibase_format *f,int *ec)
{
    xb_ctx *ctx=xb_interp_ctx(ip);ibase_pal_t *pal=xb_interp_pal(ip);wa_env *env=xb_interp_env(ip);
    int area=wa_selected(env),page=0,rc;ibase_read_form rf;
    dbf_table *t=wa_table(env,area);
    ibase_gets_clear(ip);
    rt_memset(&rf,0,sizeof rf);rf.page=1;
    if(ctx->set_status&&pal->status)
        pal->status(pal,IBASE_STATUS_READ|IBASE_STATUS_REPAINT,t?dbf_name(t):"",
                    t&&wa_eof(env,area)?wa_nrec(env,area)+1u:wa_recno(env,area),wa_nrec(env,area));
    for(;;) {
        rc=ibase_format_page(ip,f,page,0,ctx->set_status,ec);
        if(rc)return rc;
        rf.lo=rf.cur=f->get[page];rf.hi=f->get[page+1];rf.pos=0;
        for(;;) {
            if(rf.lo<rf.hi)q_get_edit_cursor(ip,&ctx->gets[rf.cur],(unsigned)rf.pos);
            q_defer=1;rc=q_read_loop(ip,&rf,0,ec);q_defer=0;
            if(rc)return rc;
            if(rf.code||!rf.key)break;
            {
                xb_get *g=&ctx->gets[rf.cur];char *text;uint32_t len;xb_val v;
                if(!wa_is_open(env,g->area))continue;
                rc=ibase_memo_text(ip,g->area,g->field,0,&text,&len,ec);
                if(rc==INTERP_OK&&text) {
                    v=xb_c(text,(uint16_t)len);
                    if(!wa_eof(env,g->area))
                        rc=ibase_write_field(ip,g->area,wa_recno(env,g->area),g->field,&v,ec);
                    pal->release(pal,text);
                }
                if(rc==INTERP_OK)rc=ibase_format_page(ip,f,page,0,ctx->set_status,ec);
                if(rc)return rc;
            }
        }
        if((rf.code==7||rf.code==5||rf.code==15||rf.code==3||rf.code==1)&&page+1<f->pages)page++;
        else if((rf.code==6||rf.code==4||rf.code==2||rf.code==0)&&page>0)page--;
        else break;
    }
    if(rf.saved&&!(t&&wa_eof(env,area))) {
        rc=ibase_gets_write(ip,ec);
        if(rc)return rc;
    }
    ctx->readkey=rf.code+((rf.saved&&rf.any_change)?256:0);
    ibase_gets_clear(ip);
    ibase_status_refresh(ip);
    if(ec)*ec=0;
    return INTERP_OK;
}
static int q_read_run(xb_interp *ip,const char *args,int *ec)
{
    xb_ctx *ctx=xb_interp_ctx(ip);
    int any_change=0,code=15,save_cur=1;
    const char *t=q_skip_ws(args);
    if(*t) { if(ec)*ec=36;return -INTERP_ERR_SYNTAX; } /* READ SAVE: frozen omission */
    {
        ibase_format f;int rc=ibase_format_begin(ip,&f,ec);
        if(rc<0)return rc;
        if(rc) { rc=q_read_format(ip,&f,ec);ibase_format_end(ip,&f);return rc; }
    }
    /* A field GET whose work area is at end of file stops READ before any
     * key: real III+ forms-f20c (GET FC after GO BOTTOM, SKIP) and forms-f20g
     * (the same field as the second GET) report #4 "End of file
     * encountered." at READ entry and leave FORM.DBF untouched. */
    {
        uint32_t i;wa_env *env=xb_interp_env(ip);
        for(i=0;i<ctx->ngets;i++) {
            const xb_get *g=&ctx->gets[i];
            if(g->kind==1&&wa_is_open(env,g->area)&&wa_eof(env,g->area)) {
                ibase_gets_clear(ip);
                if(ec)*ec=4;
                return -INTERP_ERR_EVAL;
            }
        }
    }
    {
        uint32_t i;
        for(i=0;i<ctx->ngets;i++) {
            int rb=q_get_rebind(ip,&ctx->gets[i],ec);
            if(rb<0) { ibase_gets_clear(ip);return rb; }
            if(rb==1) { /* forms-f20j: no key is read, nothing is written */
                ctx->readkey=1;ibase_gets_clear(ip);q_get_cursor(ip,23,0);
                if(ec)*ec=0;
                return INTERP_OK;
            }
        }
    }
    { uint32_t i;for(i=0;i<ctx->ngets;i++)ctx->gets[i].started=0; }
    if(ctx->ngets) { xb_get *g0=&ctx->gets[0];q_get_cursor(ip,g0->row,g0->col); }
    {
        ibase_read_form rf;int rc;
        rt_memset(&rf,0,sizeof rf);
        rc=q_read_loop(ip,&rf,0,ec);
        if(rc)return rc;
        code=rf.code;save_cur=rf.saved;any_change=rf.any_change;
    }
    if(code>=0)ctx->readkey=code+((save_cur&&any_change)?256:0);
    ibase_gets_clear(ip);
    /* READ leaves the cursor at row 23, column 0: forms-f02 `exited` (a
     * barrier dump after READ) has CURSOR 23 00, and the next `?` line lands
     * on row 24 without scrolling (forms-f02b, f07, f09, f10). Captured with
     * STATUS OFF only. */
    q_get_cursor(ip,23,0);
    if(ec)*ec=0;
    return INTERP_OK;
}
/* Real III+ (forms-f24-saycoords, at-large LA/LB/LC): truncate to a
 * signed long, then interpret its low word as signed. A value outside
 * the long range behaves like coordinate zero. Check before casting. */
static int q_coordinate(double value)
{
    if (!(value > -2147483648.0 && value < 2147483648.0)) return 0;
    int low = (uint16_t)(int32_t)value;
    return low >= 32768 ? low - 65536 : low;
}

/* A READ that fails, for whatever reason, leaves no pending GET: a kept,
 * changed GET would be rebound to the record current at the next READ and
 * written there untouched (initech-xvko6: a 2002 date became 1902). */
static int q_read(xb_interp *ip,const char *args,int *ec)
{
    int rc=q_read_run(ip,args,ec);
    if(rc!=INTERP_OK)ibase_gets_clear(ip);
    return rc;
}
/* Ref: say-get-read.md sections 1-2; programming-and-io.md error 30.
 * Deliberately reject out-of-slice clauses before evaluating or painting. */
int ibase_at_command(xb_interp *ip,const char *args,int *ec)
{
    const char *p=args,*comma=0,*say=0,*get=0,*bound;
    char quote=0,prev=' ',expr[Q_MAX_EXPR+1],line[Q_LINEBUF];
    int depth=0,rc,j;uint32_t n=0;xb_val v;int coordinate[2];
    xb_get pending;int have_pending=0;
    xb_ctx *ctx=xb_interp_ctx(ip);ibase_pal_t *pal=xb_interp_pal(ip);
    for(;*p;p++) {
        char c=*p;
        if(rt_literal_byte(c,&quote)) { prev=c;continue; }
        if(c=='(') depth++;
        else if(c==')' && depth) depth--;
        if(!depth) {
            if(c==',' && !comma) comma=p;
            if(q_isspace(prev) && !say && q_match_kw(p,"SAY")) say=p;
            if(q_isspace(prev) && !get && q_match_kw(p,"GET")) get=p;
        }
        prev=c;
    }
    /* W3: @ forms with neither SAY nor GET are the FORMS overlay. */
    if(!say&&!get) return IBASE_OVL_CALL(IBASE_OVL_FORMS,forms_ovl_entry,0,ip,args,ec);
    bound=say?say:get;
    if(get&&say&&get<say) { if(ec)*ec=36;return -INTERP_ERR_SYNTAX; }
    if(!comma || comma>bound) { if(ec)*ec=10;return -INTERP_ERR_SYNTAX; }
    for(j=0;j<2;j++) {
        const char *start=j?comma+1:args,*end=j?bound:comma;
        n=(uint32_t)(end-start);
        if(n>Q_MAX_EXPR) { if(ec)*ec=18;return -INTERP_ERR_SYNTAX; }
        while(n && q_isspace(start[n-1]))n--;
        ctx->error_tail=(uint16_t)rt_strlen(start+n);
        rt_memcpy(expr,start,n);expr[n]=0;
        rc=xb_interp_eval(ip,expr,&v,ec);if(rc)return rc;
        if(v.t!=XB_N) { if(ec)*ec=27;return -INTERP_ERR_EVAL; }
        coordinate[j]=q_coordinate(v.u.n);
        /* No printed-page limits are established by the local spec. Fail
         * loud outside the specified grid rather than invent page geometry. */
        if(coordinate[j]<0 || coordinate[j]>=(j?80:25)) { ctx->error_tail=0;if(ec)*ec=30;return -INTERP_ERR_EVAL; }
    }
    ctx->error_tail=0;
    if(!say) /* bare @ r,c GET */
        return q_get_declare(ip,coordinate[0],coordinate[1],get+3,ec);
    p=q_skip_ws(say+3);
    {
        /* SAY operand ends at its PICTURE/FUNCTION clause or at GET. */
        const char *span_end=get?get:p+rt_strlen(p);
        const char *cl=q_clause_at(p);
        char picbuf[80];
        if(cl&&span_end&&cl>span_end)cl=(const char *)0;
        if(cl) {
            char clauses[Q_MAX_EXPR+1];uint32_t cn=(uint32_t)(span_end-cl);
            n=(uint32_t)(cl-p);
            if(n>Q_MAX_EXPR||cn>Q_MAX_EXPR) { if(ec)*ec=18;return -INTERP_ERR_SYNTAX; }
            rt_memcpy(expr,p,n);expr[n]=0;
            rt_memcpy(clauses,cl,cn);clauses[cn]=0;
            rc=q_pic_compose(ip,clauses,picbuf,ec);if(rc)return rc;
            rc=xb_interp_eval(ip,expr,&v,ec);if(rc)return rc;
            rc=q_pic_validate(v.t==XB_M?XB_C:(int)v.t,picbuf,0,ec);if(rc)return rc;
            if(v.t==XB_D) { /* date SAY picture formats the DTOC text (F18b) */
                char dt[16];uint32_t dn=0;
                q_render_val(dt,&dn,sizeof dt,&v,ctx,0);dt[dn]=0;
                rt_memcpy(line,dt,dn+1u);v=xb_c(line,(uint16_t)dn);
            }
            if(picbuf[0]) {
                xb_val fv;int fec=0;
                rc=xb_picture_format(ctx,&v,picbuf,(uint16_t)rt_strlen(picbuf),&fv,&fec);
                if(rc) { if(ec)*ec=fec;return rc; }
                n=fv.u.c.len<sizeof line?fv.u.c.len:(uint32_t)sizeof line-1;
                rt_memcpy(line,fv.u.c.p,n);line[n]=0;
                goto say_paint;
            }
            p=expr;
        } else if(get) {
            n=(uint32_t)(get-p);
            if(n>Q_MAX_EXPR) { if(ec)*ec=18;return -INTERP_ERR_SYNTAX; }
            rt_memcpy(expr,p,n);expr[n]=0;p=expr;
        }
    }
    rc=xb_interp_eval(ip,p,&v,ec);if(rc)return rc;
    if(v.t==XB_N) {
        const dbf_field_t *f=q_field_descriptor(ip,p);
        if(f) { v.num_width=f->field_len;v.num_dec=f->dec_count;xb_fixed_picture(ctx,&v); }
    }
    n=0;q_render_val(line,&n,sizeof line,&v,ctx,1);
say_paint:
    {
        /* Resolve a combined GET before painting anything: with an
         * invalid GET clause real III+ paints neither SAY nor field
         * (forms-f19 badcombo). */
        if(get&&ctx->device_print) { if(ec)*ec=36;return -INTERP_ERR_SYNTAX; }
        if(get) {
            uint16_t pr=(uint16_t)coordinate[0],pc=(uint16_t)coordinate[1];
            int gr,gc;
            rt_cursor_advance(&pr,&pc,line,n,2);
            gr=pr;gc=pc+1;
            if(gc>79){gr++;gc=0;}
            if(gr>24) { if(ec)*ec=30;return -INTERP_ERR_EVAL; }
            rc=q_get_resolve(ip,gr,gc,get+3,&pending,ec);
            if(rc)return rc;
            have_pending=1;
        }
        if(ctx->device_print) {
            int count=(int)n;
            if(IBASE_OVL_CALL(IBASE_OVL_FORMS,forms_ovl_entry,2|(coordinate[0]<<8)|(coordinate[1]<<16),ip,line,&count))goto io_error;
        } else {
            if(!pal->say_screen || pal->say_screen(pal,(uint8_t)coordinate[0],(uint8_t)coordinate[1],line,n))goto io_error;
            ctx->screen_row=(uint16_t)coordinate[0];ctx->screen_col=(uint16_t)coordinate[1];
            rt_cursor_advance(&ctx->screen_row,&ctx->screen_col,line,n,2);
        }
        if(have_pending)return q_get_commit(ip,&pending,ec);
        if(ec)*ec=0;
        return INTERP_OK;
    }
io_error:
    if(have_pending&&pending.buf)pal->release(pal,pending.buf);
    if(ec)*ec=29;
    return -INTERP_ERR_EVAL;
}
/* ===================================================================== */
/* LOCATE / CONTINUE                                                      */
/* ===================================================================== */

/*
 * q_locate_scan: scan forward from the area's CURRENT record applying the FOR
 * predicate (and, if `apply_while`, the WHILE bound). Stops at the first FOR
 * match (sets *matched=1, leaves the pointer there) or at EOF / WHILE-false
 * (*matched=0, pointer at EOF or the stopping record). `start_here` = 1 tests the
 * current record first; 0 skips one before testing (for CONTINUE).
 *
 * `max_visits` bounds the number of records TESTED (not matched) -- 0 means
 * unbounded. This is LOCATE NEXT n's scope: "NEXT <n> -- <n> records starting
 * at the CURRENT record" (navigation-query-display.md L.81), mirroring q_walk's
 * `visited >= limit` bound for LIST/DISPLAY NEXT n (initech-qw4e). CONTINUE
 * passes max_visits=0 -- per the same spec (CONTINUE section) it re-applies
 * ONLY the stored FOR, never the original LOCATE's scope/WHILE.
 */
static int q_locate_scan(xb_interp *ip, int area, const char *forcond, int has_for,
                         const char *whilecond, int apply_while,
                         int start_here, uint32_t max_visits, uint32_t *seen, int *matched, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    uint32_t visited = 0u;
    int rc;

    *matched = 0;

    if (!start_here) {
        rc=wa_nav_skip(env, area, 1);
            if(rc) { if(ec) *ec=wa_view_error(env); return -INTERP_ERR_EVAL; }
    }

    while (!wa_eof(env, area)) {
        rc=wa_visible(env,area);
        if(rc<0) { if(ec) *ec=wa_view_error(env); return -INTERP_ERR_EVAL; }
        if(!rc) {
            rc=wa_nav_skip(env,area,1);
            if(rc) { if(ec) *ec=wa_view_error(env); return -INTERP_ERR_EVAL; }
            continue;
        }
        visited++;
        if (seen) *seen = visited;

        if (apply_while && whilecond) {
            int t = 0;
            rc = xb_interp_cond(ip, whilecond, &t, ec);
            if (rc != INTERP_OK) return rc;
            if (!t) break;                     /* WHILE false: stop (no match) */
        }
        if (has_for) {
            int t = 0;
            rc = xb_interp_cond(ip, forcond, &t, ec);
            if (rc != INTERP_OK) return rc;
            if (t) { *matched = 1; if (ec) *ec = 0; return INTERP_OK; }
        } else {
            /* LOCATE with no FOR: positions on the first record of the scope. */
            *matched = 1; if (ec) *ec = 0; return INTERP_OK;
        }
        /* NEXT n stops on its nth record (genuine initech-5z6cd B1). */
        if (max_visits != 0u && visited >= max_visits) break;
        rc=wa_nav_skip(env, area, 1);
            if(rc) { if(ec) *ec=wa_view_error(env); return -INTERP_ERR_EVAL; }
    }

    if (ec) *ec = 0;
    return INTERP_OK;                          /* exhausted: no match, at EOF */
}

/* SET TALK after LOCATE and CONTINUE: genuine III+ 1.1 gives the record found
 * or the end of the scope (audit-captures/initech-5z6cd). */
static void q_locate_talk(xb_interp *ip, int matched)
{
    char buf[24];
    uint32_t n = 0;
    if (!set_get_talk(ip)) return;
    if (!matched) { xb_interp_output(ip, "\r\nEnd of LOCATE scope", 21); return; }
    q_append_cstr(buf, &n, sizeof buf, "\r\nRecord = ");
    q_append_uint_rj(buf, &n, sizeof buf, wa_recno(xb_interp_env(ip), wa_selected(xb_interp_env(ip))), 7);
    xb_interp_output(ip, buf, n);
}

static int q_locate_impl(xb_interp *ip, query_state *qs, const query_clauses *qc, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    int area = wa_selected(env);
    int matched = 0, rc, kind;
    int record_scope = 0;   /* RECORD n: single-record scope (cursor stays at n) */
    uint32_t seen = 0u;


    /* LOCATE default scope = ALL: implicit GO TOP unless a scope restricts it.
     * A WHILE without a scope is REST (genuine initech-5z6cd B4). */
    kind = qc->scope_kind;
    if (kind == QS_DEFAULT && qc->has_while) kind = QS_REST;
    if (kind == QS_DEFAULT || kind == QS_ALL) {
        rc = wa_nav_go_top(env, area);
        if (rc != NAV_OK) { if (ec) *ec = wa_view_error(env); return -INTERP_ERR_EVAL; }
    } else if (kind == QS_RECORD) {
        rc = wa_nav_goto(env, area, qc->scope_n);
        if (rc != NAV_OK) { if (ec) *ec = wa_view_error(env); return -INTERP_ERR_EVAL; }
        record_scope = 1;
    }
    /* QS_REST / QS_NEXT scan from the current record. */

    if (record_scope) {
        /* RECORD n is a SINGLE-record scope: test ONLY record n. FOR/WHILE false
         * -> no match, FOUND() .F., and the cursor STAYS on n (a bounded scope
         * that never ran off the end is NOT at EOF). Mirrors q_walk's
         * single-record handling. The prior code fell into q_locate_scan with
         * start_here=1 and scanned n..EOF (initech-wcb7).
         * Ref (CLAUDE.md, The constitution): ../dbase3-decomp/specs/commands/navigation-query-display.md
         *   L.80 "RECORD <n>  A single record" + L.124 evaluation order (with an
         *   explicit RECORD n, the start record IS that record). */
        matched = 1;
        if (qc->has_while) {
            int t = 0;
            rc = xb_interp_cond(ip, qc->whilecond, &t, ec);
            if (rc != INTERP_OK) return rc;
            if (!t) matched = 0;
        }
        if (matched && qc->has_for) {
            int t = 0;
            rc = xb_interp_cond(ip, qc->forcond, &t, ec);
            if (rc != INTERP_OK) return rc;
            if (!t) matched = 0;
        }
    } else {
        /* QS_NEXT bounds the scan to AT MOST scope_n records visited (initech-qw4e);
         * QS_DEFAULT/QS_ALL/QS_REST are unbounded (0) -- they run to true EOF. The
         * prior code passed no limit here at all, so LOCATE NEXT n scanned to EOF
         * regardless of n. */
        uint32_t next_limit = (kind == QS_NEXT) ? qc->scope_n : 0u;
        rc = q_locate_scan(ip, area, qc->forcond, qc->has_for,
                           qc->whilecond, qc->has_while, /*start_here=*/1,
                           next_limit, &seen, &matched, ec);
        if (rc != INTERP_OK)
            return rc;
    }

    /* Remember the FOR for CONTINUE (FOR-only -- NOT the WHILE or scope). */
    qs->have_locate = 1;
    qs->locate_area = area;
    qs->has_for     = qc->has_for;
    qs->bounded     = kind == QS_NEXT || record_scope;
    qs->left        = kind == QS_NEXT && seen < qc->scope_n ? qc->scope_n - seen : 0u;
    {
        int i;
        for (i = 0; i < Q_MAX_FORLEN && qc->forcond[i] != '\0'; i++)
            qs->for_text[i] = qc->forcond[i];
        qs->for_text[(i < Q_MAX_FORLEN) ? i : Q_MAX_FORLEN] = '\0';
    }

    /* FOUND() per the match. The pointer stays where the scan stopped: on the
     * last record of the scope, on the record whose WHILE failed, or at EOF
     * when the scan ran off the table (genuine initech-5z6cd). */
    wa_set_found(env, area, matched);
    q_locate_talk(ip, matched);

    if (ec) *ec = 0;
    return INTERP_OK;
}

static int q_continue(xb_interp *ip, query_state *qs, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    int area = wa_selected(env);
    int matched = 0, rc;
    uint32_t seen = 0u;

    /* A LOCATE without FOR leaves nothing to continue (initech-5z6cd B9). */
    if (!qs->have_locate || qs->locate_area != area || !qs->has_for) {
        /* CONTINUE with no prior LOCATE in this area: fail loud #42. */
        if (ec) *ec = Q_MSG_NO_LOCATE;
        return -INTERP_ERR_SYNTAX;
    }

    /* CONTINUE re-applies the stored FOR (not the WHILE) from the record after
     * the current one, inside what is left of a NEXT n (genuine initech-5z6cd
     * B2: LOCATE NEXT 3 found the third record; CONTINUE stays on it). */
    if (!qs->bounded || qs->left) {
        rc = q_locate_scan(ip, area, qs->for_text, qs->has_for,
                           (const char *)0, /*apply_while=*/0, /*start_here=*/0,
                           qs->bounded ? qs->left : 0u, &seen, &matched, ec);
        if (rc != INTERP_OK)
            return rc;
        if (qs->bounded) qs->left -= seen < qs->left ? seen : qs->left;
    }

    wa_set_found(env, area, matched);
    q_locate_talk(ip, matched);

    if (ec) *ec = 0;
    return INTERP_OK;
}

/* ===================================================================== */
/* SEEK / FIND                                                            */
/* ===================================================================== */

/*
 * q_seek_key: SEEK/FIND on the master index. `key` is the search value (XB_C for
 * char/FIND, XB_N/XB_D for numeric/date). Resolves the recno via ndx_seek on the
 * master index, positions the area, sets FOUND/EOF. No master index -> #26.
 */

/* Ref: Using III+ U2-35 (FILTER limits FIND/SEEK), U5-215.
 * Search the matching key range for its first visible record, including
 * duplicate keys. Compare raw keys with the existing NDX collation; prefix
 * matching is the corpus mint-results-002 directional SET EXACT OFF rule.
 */
typedef struct {
    wa_env *env;
    ndx_index *ix;
    int area, exact, error;
    uint32_t recno, sig;
    uint8_t key[256];
} q_visible_seek;
static int q_seek_visible_visit(void *user,const uint8_t *key,uint32_t recno)
{
    q_visible_seek *v=(q_visible_seek *)user;
    int match,rc;
    if(ndx_key_type(v->ix)==0 && !v->exact) {
        uint32_t i;
        match=1;
        for(i=0;i<v->sig;i++) if(key[i]!=v->key[i]) { match=0; break; }
    } else match=ndx_key_cmp(v->ix,key,v->key)==0;
    if(!match) return 0;
    rc=wa_goto(v->env,v->area,recno);
    if(rc) { v->error=29; return 1; }
    rc=wa_visible(v->env,v->area);
    if(rc<0) { v->error=wa_view_error(v->env); return 1; }
    if(rc) { v->recno=recno; return 1; }
    return 0;
}
static int q_seek_key(xb_interp *ip, const xb_val *key, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    int area = wa_selected(env);
    int master = wa_master_order(env, area);
    ndx_index *ix;
    xb_ctx *ctx = xb_interp_ctx(ip);
    uint32_t recno = 0u;
    int found = 0, rc;

    if (!wa_is_open(env, area) || master <= 0) {
        if (ec) *ec = Q_MSG_NOT_INDEXED;       /* #26 Database is not indexed. */
        return -INTERP_ERR_SYNTAX;
    }
    ix = wa_index(env, area, master - 1);
    if (!ix) {
        if (ec) *ec = Q_MSG_NOT_INDEXED;
        return -INTERP_ERR_SYNTAX;
    }

    rc = ndx_seek(ix, key, ctx ? ctx->set_exact : 0, &recno, &found);
    if (rc != NDX_OK) {
        /* A key of another type is #9 (genuine initech-5z6cd C6). */
        if (ec) *ec = rc == -NDX_ERR_BAD_KEYTYPE ? XBEE_MISMATCH : 0;
        return -INTERP_ERR_EVAL;               /* structural index fault */
    }

    if(found) {
        q_visible_seek v;
        uint32_t len=ndx_key_length(ix),i;
        rt_memset(&v,0,sizeof(v));
        v.env=env;v.ix=ix;v.area=area;v.exact=ctx ? ctx->set_exact : 0;
        if(len>sizeof(v.key)) { if(ec) *ec=10; return -INTERP_ERR_EVAL; }
        if(ndx_key_type(ix)==0) {
            v.sig=key->u.c.len<len ? key->u.c.len : len;
            for(i=0;i<len;i++) v.key[i]=i<v.sig ? (uint8_t)key->u.c.p[i] : ' ';
            while(v.sig && v.key[v.sig-1]==' ') v.sig--;
        } else {
            double num=key->t==XB_D ? xb_date_key(key->u.d) : key->u.n; /* blank -> 1E+100 */
            rt_memcpy(v.key,&num,8u);
        }
        rc=ndx_inorder(ix,q_seek_visible_visit,&v);
        if(rc<0 || v.error) { if(ec) *ec=v.error ? v.error : 29; return -INTERP_ERR_EVAL; }
        recno=v.recno;
        found=recno!=0;
    }
    if (found && recno >= 1u) {
        rc = wa_nav_goto(env, area, recno);    /* position; clears EOF/BOF */
        if (rc != NAV_OK) {
            wa_set_found(env, area, 0);
            wa_nav_set_eof(env, area, 1);
            if (ec) *ec = 0;
            return INTERP_OK;
        }
        wa_set_found(env, area, 1);
    } else {
        /* no match: pointer at EOF, FOUND .F. (III+ has no SOFTSEEK). */
        wa_set_found(env, area, 0);
        wa_nav_set_eof(env, area, 1);
        /* Genuine III+ 1.1 under SET TALK ON (initech-5z6cd). */
        if (set_get_talk(ip)) xb_interp_output(ip, "\r\nNo find.", 10);
    }

    if (ec) *ec = 0;
    return INTERP_OK;
}

static inline __attribute__((always_inline)) int q_seek(xb_interp *ip, const char *args, int *ec)
{
    xb_val key;
    char expr[Q_MAX_EXPR + 1];
    const char *s = q_skip_ws(args);
    uint32_t n = 0;
    int rc;

    while (s[n] != '\0' && n < Q_MAX_EXPR) { expr[n] = s[n]; n++; }
    expr[n] = '\0';
    while (n > 0u && q_isspace(expr[n - 1])) { n--; expr[n] = '\0'; }
    if (n == 0u) {
        if (ec) *ec = wa_master_order(xb_interp_env(ip), wa_selected(xb_interp_env(ip))) ? 10 : 26;
        return -INTERP_ERR_SYNTAX;
    }

    rc = xb_interp_eval(ip, expr, &key, ec);           /* SEEK takes an EXPRESSION */
    if (rc != INTERP_OK)
        return rc;
    return q_seek_key(ip, &key, ec);
}

static int q_find(xb_interp *ip, const char *args, int *ec)
{
    /* FIND takes a bare, UNQUOTED literal character string (no quotes). Leading
     * blanks already trimmed by the verb splitter; trailing blanks are trimmed.
     * navigation-query-display.md FIND: "does not have to be in quotes." */
    const char *s = args;
    uint32_t len = (uint32_t)q_strlen(s);
    xb_val key;
    while (len > 0u && q_isspace(s[len - 1])) len--;
    if (len == 0u) {            /* cmd-p03-index; without an index #26 (cmd-p11-nooperand) */
        if (ec) *ec = wa_master_order(xb_interp_env(ip), wa_selected(xb_interp_env(ip))) ? 36 : 26;
        return -INTERP_ERR_EVAL;
    }
    /* Quotes round the literal are taken off (genuine initech-5z6cd D1). */
    if (len > 1u && (*s == '"' || *s == '\'') && s[len - 1] == *s) { s++; len -= 2u; }
    /* The literal points into the caller's args buffer (valid for the call). */
    key = xb_c(s, (uint16_t)len);
    {   /* On a numeric key the literal is read as VAL() reads it: FIND 100
         * finds 100 and FIND ABC looks for 0 (genuine initech-5z6cd). */
        wa_env *env = xb_interp_env(ip);
        int area = wa_selected(env), master = wa_master_order(env, area);
        ndx_index *ix = master > 0 ? wa_index(env, area, master - 1) : (ndx_index *)0;
        if (ix && ndx_key_type(ix)) key = xb_n(dec_parse(s, (int)len));
    }
    return q_seek_key(ip, &key, ec);
}

/* ===================================================================== */
/* GO / GOTO / SKIP command verbs                                         */
/*                                                                        */
/* The S5.2 nav primitives (nav.c wa_nav_go_top/goto/skip) had no command  */
/* wiring; LIST/LOCATE need GO TOP internally and the idioms use GO/SKIP    */
/* directly, so the query/navigation module owns these verbs too           */
/* (navigation-query-display.md groups GO/GOTO/SKIP with the query set).    */
/* ===================================================================== */

/*
 * q_go: GO/GOTO TOP | BOTTOM | [RECORD] <expN>. `args` is the operand text.
 * GO does NOT touch FOUND() (navigation-query-display.md GO row).
 */
static int q_go(xb_interp *ip, const char *args, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    int area = wa_selected(env);
    const char *s = q_skip_ws(args);
    int rc;

    if (q_match_kw(s, "TOP") > 0) {
        rc = wa_nav_go_top(env, area);
    } else if (q_match_kw(s, "BOTTOM") > 0) {
        rc = wa_nav_go_bottom(env, area);
    } else {
        uint32_t n;
        int k = q_match_kw(s, "RECORD");
        if (k > 0) s = q_skip_ws(s + k);   /* optional noise keyword */
        const char *number = s;
        n = *s >= '0' && *s <= '9' ? q_parse_uint(&number) : 0u;
        if (number == s || *q_skip_ws(number)) {
            /* GO <expN>: real III+ GO RECCOUNT() and GO N (data-d07). */
            xb_val v;
            if (!*s) { if (ec) *ec = 0; return -INTERP_ERR_SYNTAX; }
            rc = xb_interp_eval(ip, s, &v, ec);
            /* 2 XYZ is marked at XYZ (cmd-o15-askname). */
            if (rc != INTERP_OK && number != s && ec && *ec == 36)
                xb_interp_ctx(ip)->error_tail = (uint16_t)rt_strlen(q_skip_ws(number));
            if (rc != INTERP_OK) return rc;
            if (v.t != XB_N) { if (ec) *ec = 27; return -INTERP_ERR_EVAL; }
            n = v.u.n < 0 ? 0u : (uint32_t)v.u.n;
        }
        rc = wa_nav_goto(env, area, n);
        /* Past the last record real III+ reports #5 and leaves the pointer
         * at end of file, RECNO() RECCOUNT()+1 (data-d07 GO3). */
        if (rc != NAV_OK && !wa_view_error(env) && wa_is_open(env, area) &&
            n > wa_nrec(env, area) && wa_nrec(env, area)) {
            (void)wa_nav_goto(env, area, wa_nrec(env, area));
            wa_nav_set_eof(env, area, 1);
        }
    }
    if (rc != NAV_OK) {
        if (ec) *ec = wa_view_error(env) ? wa_view_error(env) : rc==-NAV_ERR_EOF ? 4 : 5;
        return -INTERP_ERR_SYNTAX;
    }
    if (ec) *ec = 0;
    return INTERP_OK;
}

/*
 * q_skip: SKIP [<expN>] (default +1). Negative retreats. SKIP does NOT touch
 * FOUND() (navigation-query-display.md SKIP row).
 */
static int q_skip(xb_interp *ip, const char *args, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    int area = wa_selected(env);
    const char *s = q_skip_ws(args);
    int32_t n = 1;                         /* default forward one record */
    int neg = 0;

    if (*s == '-') { neg = 1; s++; }
    else if (*s == '+') { s++; }
    if (*s >= '0' && *s <= '9') {
        uint32_t v = q_parse_uint(&s);
        n = (int32_t)v;
        if (neg) n = -n;
    }
    /* Real III+ (screen-mint data-d07-skipends, data-d05-emptybof): SKIP
     * forward while EOF() is #4 and SKIP back while BOF() is #38, in
     * physical and index order; the position does not change. */
    if (wa_is_open(env, area)) {
        if (n > 0 && wa_eof(env, area)) { if (ec) *ec = 4; return -INTERP_ERR_EVAL; }
        if (n < 0 && wa_bof(env, area)) { if (ec) *ec = 38; return -INTERP_ERR_EVAL; }
    }
    {
        int rc=wa_nav_skip(env, area, n);
        if(rc) { if(ec) *ec=wa_view_error(env); return -INTERP_ERR_EVAL; }
    }
    /* Real III+ base-caps/initech-uu853: with TALK ON every SKIP, SKIP 0
     * and a SKIP onto EOF or BOF included, prints the new record number on
     * its own line, seven columns wide. */
    if (set_get_talk(ip) && wa_is_open(env, area)) {
        char number[12];
        uint32_t r = wa_recno(env, area);
        if (wa_eof(env, area)) {           /* as RECNO(): EOF is past the end */
            r = wa_missing_recno(env, area);
            if (!r) r = wa_nrec(env, area) + 1u;
        }
        dec_format((double)r, 7, 0, number);
        xb_interp_output(ip, "\r\nRecord No.", 12);
        xb_interp_output(ip, number, 7);
    }
    if (ec) *ec = 0;
    return INTERP_OK;
}

/* ===================================================================== */
/* The command hook (the S5.4 module entry point)                         */
/* ===================================================================== */

/*
 * query_cmd_hook: an xb_cmd_hook (interp.h). Dispatches the QUERY/DISPLAY verbs;
 * returns CMD_UNKNOWN for anything else so the chain can try the next module.
 *
 *   user : unused (the query state is keyed off `ip` in the static registry).
 *   ip   : the interpreter.
 *   verb : upper-cased leading keyword ("LIST", "DISPLAY", "?", "??", "LOCATE",
 *          "CONTINUE", "SEEK", "FIND").
 *   args : the remainder of the line (operands), NUL-terminated.
 */

/* Ref: Using III+ U5-215: explicit RECORD/NEXT includes marked records. */
static int q_walk(xb_interp *ip, int area, const query_clauses *qc, int display, int *ec)
{
    wa_env *env=xb_interp_env(ip);
    int old=wa_include_deleted(env,qc->scope_kind==QS_RECORD || qc->scope_kind==QS_NEXT || (display && qc->scope_kind==QS_DEFAULT));
    int rc=q_walk_impl(ip,area,qc,display,ec);
    wa_include_deleted(env,old);
    return rc;
}
static inline __attribute__((always_inline)) int q_locate(xb_interp *ip, query_state *qs, const char *args, int *ec)
{
    query_clauses qc;
    wa_env *env=xb_interp_env(ip);
    int old,rc;
    if((rc=q_split_clauses(ip,args,&qc))!=0) { if(ec) *ec=rc; return -INTERP_ERR_EVAL; }
    old=wa_include_deleted(env,qc.scope_kind==QS_RECORD || qc.scope_kind==QS_NEXT);
    rc=q_locate_impl(ip,qs,&qc,ec);
    wa_include_deleted(env,old);
    return rc;
}

/* Inspection layout comes from the real III+ 1.1 dml/status and dml/memory
 * captures, not from the record-expression renderer. Using U5-108/109/146/147.
 * Every accessor below is read-only: no SELECT, evaluation, or navigation. */
typedef struct {
    xb_interp *ip;
    char line[Q_LINEBUF];
    uint32_t n;
    unsigned rows;
    int display, stopped;
} q_inspection;

static IBASE_OVL_TEXT(status) void qi_text(q_inspection *q, const char *s)
{ q_append_cstr(q->line,&q->n,sizeof q->line,s); }
static IBASE_OVL_TEXT(status) void qi_pad(q_inspection *q, unsigned width)
{ while(q->n<width) qi_text(q," "); }
static IBASE_OVL_TEXT(status) void qi_uint(q_inspection *q, unsigned n, int width)
{ q_append_uint_rj(q->line,&q->n,sizeof q->line,n,width); }
/* q_inspection.stopped: 1 = no keyboard, QI_ESCAPED = Esc at the pause. */
#define QI_ESCAPED 2
static IBASE_OVL_TEXT(status) void qi_pause(q_inspection *q, int blank)
{
    ibase_pal_t *pal=xb_interp_pal(q->ip);
    int key;
    if(!q->display || q->stopped)return;
    /* Real III+ includes this prompt in ALTERNATE. MEMORY pages every 17
     * variables; STATUS pauses after two areas and before its SET grid. */
    q_putn(q->ip,"\r\nPress any key to continue...",30);
    key=pal->conin_char?pal->conin_char(pal):-1;
    q->stopped=key==27?QI_ESCAPED:key<0;
    if(blank)q_putn(q->ip,"\r\n",2);
    q->rows=0;
}
static IBASE_OVL_TEXT(status) void qi_line(q_inspection *q)
{
    if(!q->stopped) {
        if(q->display==2 && q->rows==17)qi_pause(q,0);
        if(!q->stopped) { q_putn(q->ip,"\r\n",2);q_putn(q->ip,q->line,q->n);q->rows++; }
    }
    q->n=0;
}
static IBASE_OVL_TEXT(status) void qi_file(q_inspection *q, const char *name, const char *extension, int preserve)
{
    ibase_pal_t *pal=xb_interp_pal(q->ip);
    unsigned n=0,end=0;
    int drive=pal->curdrive?pal->curdrive(pal):-1;
    if(name[0] && name[1]!=':' && drive>='A' && drive<='Z') {
        char d[3]={(char)drive,':',0}; qi_text(q,d);
    }
    while(name[n]) { if(name[n]=='.')end=n;n++; }
    if(!extension || !end)end=n;
    for(n=0;n<end;n++) {
        char c=preserve?name[n]:q_up1(name[n]);if(c=='/')c='\\';
        q_append(q->line,&q->n,sizeof q->line,&c,1);
    }
    if(extension)qi_text(q,extension);
}
/* The creating program, ending at column 75. A name too long for what is left
 * of the line folds in the same columns; a full line has none at all
 * (audit-captures/initech-awop5, initech-nfxpx). */
static IBASE_OVL_TEXT(status) void qi_program(q_inspection *q, const char *program)
{
    unsigned at=q->n,room=at<75u?75u-at:0u,n,i;
    char name[24];
    qi_file(q,program,".prg",0);
    n=q->n-at;
    if(n>sizeof name)n=sizeof name;
    rt_memcpy(name,q->line+at,n);
    q->n=at;
    if(!room)return;
    for(i=0;n-i>room;i+=room) {
        qi_pad(q,at);
        q_append(q->line,&q->n,sizeof q->line,name+i,room);
        qi_line(q);if(q->stopped)return;
    }
    qi_pad(q,75u-(n-i));
    q_append(q->line,&q->n,sizeof q->line,name+i,n-i);
}
static IBASE_OVL_TEXT(status) void qi_memory(q_inspection *q)
{
    xb_memvar_info mv;
    unsigned cursor=0,count=0,bytes=0,cap=xb_interp_memvar_capacity();
    while(xb_interp_memvar_next(q->ip,&cursor,&mv)) {
        xb_val *v=&mv.value;
        int text=v->t==XB_C||v->t==XB_M;
        char type=mv.alias?'@':xb_type_char(v->t);
        count++;
        if(!mv.alias)bytes+=text?v->u.c.len+2u:v->t==XB_L?2u:9u;
        qi_text(q,mv.name);qi_pad(q,12);
        qi_text(q,mv.is_public?"pub   ":"priv  ");
        if(mv.hidden)qi_text(q,"(hidden)  ");
        q_append(q->line,&q->n,sizeof q->line,&type,1);qi_text(q,"  ");
        if(mv.alias)qi_text(q,mv.alias);
        else if(text) {
            /* The quoted text folds at column 60, under its opening quote. */
            unsigned left=q->n,at=0,end=v->u.c.len+2u;
            for(;at<end;at++) {
                char c=at==0||at==end-1u?'"':v->u.c.p[at-1u];
                if(q->n==60u) { qi_line(q);if(q->stopped)return;qi_pad(q,left); }
                q_append(q->line,&q->n,sizeof q->line,&c,1);
            }
        } else q_render_val(q->line,&q->n,sizeof q->line,v,xb_interp_ctx(q->ip),1);
        if(!mv.alias && v->t==XB_N) {
            /* The value again in 19 columns, with up to 8 decimals. */
            char raw[19];xb_val wide=*v;int dec=8;
            while(dec_format(v->u.n,19,dec,raw),raw[0]=='*' && dec)dec--;
            wide.num_width=19;wide.num_dec=(uint16_t)dec;
            qi_text(q,"  (");q_render_val(q->line,&q->n,sizeof q->line,&wide,xb_interp_ctx(q->ip),1);qi_text(q,")");
        }
        if(!mv.alias && !mv.is_public && mv.program[0])qi_program(q,mv.program);
        qi_line(q);
        if(q->stopped)return;
    }
    qi_uint(q,count,5);qi_text(q," variables defined, ");qi_uint(q,bytes,8);qi_text(q," bytes used");qi_line(q);
    qi_uint(q,256-count,5);qi_text(q," variables available, ");qi_uint(q,bytes>cap?0:cap-bytes,6);qi_text(q," bytes available");qi_line(q);
}
static IBASE_OVL_TEXT(status) void qi_status(q_inspection *q)
{
    xb_interp *ip=q->ip;
    wa_env *env=xb_interp_env(ip);
    xb_ctx *ctx=xb_interp_ctx(ip);
    const set_state *ss=set_get_state(ip);
    /* The options as they are set; CATALOG, STEP, ECHO, TITLE,
     * DEBUG and FIELDS cannot be changed here and show genuine III+'s
     * defaults (audit-captures/initech-k7ar5). */
    static const char names[]="ALTERNATE\0DELETED\0FIXED\0SAFETY\0"
        "BELL\0DELIMITERS\0HEADING\0SCOREBOARD\0CARRY\0DEVICE\0HELP\0STATUS\0"
        "CATALOG\0DOHISTORY\0HISTORY\0STEP\0CENTURY\0ECHO\0INTENSITY\0TALK\0"
        "CONFIRM\0ESCAPE\0MENU\0TITLE\0CONSOLE\0EXACT\0PRINT\0UNIQUE\0DEBUG\0FIELDS\0";
    const char *name=names;
    unsigned areas=0;
    int last_area=WA_NAREAS;
    int values[30]={ss?ss->alternate_on:0,wa_get_deleted(env),ctx->set_fixed,set_get_safety(ip),
        ss?ss->bell:1,ss?ss->delimiters:0,ctx->set_heading,!ctx->scoreboard_off,ctx->carry,0,!ctx->help_off,ctx->set_status,
        0,ss?ss->dohistory:0,ss?ss->history_on:1,0,ctx->set_century,0,ss?ss->intensity:1,set_get_talk(ip),
        ss?ss->confirm:0,set_get_escape(ip),!ctx->menu_off,1,ctx->set_console,ctx->set_exact,ctx->set_print,ss?ss->unique:0,0,0};
    qi_line(q);
    while(last_area>0 && !wa_is_open(env,last_area)) last_area--;
    for(int a=1;a<=WA_NAREAS;a++)if(wa_is_open(env,a)) {
        const char *filter=wa_filter_text(env,a),*rel=wa_relation_text(env,a);
        if(a==wa_selected(env)) { qi_text(q,"Currently Selected Database: ");qi_line(q); }
        qi_text(q,"Select area: ");qi_uint(q,(unsigned)a,2);qi_text(q,", Database in Use: ");
        /* .dbf when USE supplied it, as given otherwise (forms-vd09). */
        qi_file(q,dbf_name(wa_table(env,a)),wa_default_ext(env,a)?".dbf":(const char *)0,0);qi_text(q,"   Alias: ");qi_text(q,wa_alias(env,a));qi_line(q);
        for(int i=0;i<wa_index_count(env,a);i++) {
            ndx_index *ix=wa_index(env,a,i);
            qi_text(q,i+1==wa_master_order(env,a)?"    Master index file:  ":"           Index file:  ");
            /* Real ndxdisplay/GOLD.OUT pins supplied case after creation,
             * REINDEX and SET INDEX; only the default extension is replaced. */
            qi_file(q,ndx_display_name(ix),ndx_name_defaulted(ix)?".ndx":(const char *)0,1);qi_text(q,"  Key: ");qi_text(q,ndx_key_expr(ix));qi_line(q);
        }
        if(wa_memo(env,a)) {
            qi_text(q,"           Memo file:   ");qi_file(q,dbf_name(wa_table(env,a)),".dbt",0);qi_line(q);
        }
        {
            int own;const char *format=wa_format(env,a,&own);
            if(*format) { qi_text(q,"           Format file: ");qi_file(q,format,own?".fmt":(const char *)0,1);qi_line(q); }
        }
        if(*filter) { qi_text(q,"Filter: ");qi_text(q,filter);qi_line(q); }
        if(*rel) {
            const char *into=rel;
            char quote=0;
            /* Real III+ statusinto mint: PAINTO and quoted INTO stay in the
             * relation expression; only a whole clause keyword splits it. */
            for(;*into;into++) {
                if(rt_literal_byte(*into,&quote))continue;
                if(
                   (into==rel || q_isspace(into[-1])) &&
                   rt_kw_word(into,"INTO\0",(int *)0)==0)break;
            }
            if(*into) {
                qi_text(q,"    Related into: ");qi_text(q,q_skip_ws(into+4));qi_line(q);
                qi_text(q,"    Relation: ");
                q_append(q->line,&q->n,sizeof q->line,rel,(uint32_t)(into-rel));qi_line(q);
            }
        }
        if(++areas%2==0 && a<last_area)qi_pause(q,1);
        qi_line(q);
    }
    if(ss && ss->alternate>=0) { qi_text(q,"Alternate file: ");qi_file(q,ss->alternate_name,(const char *)0,1);qi_line(q); }
    qi_text(q,"File search path:   ");qi_line(q);
    qi_text(q,"Default disk drive: ");
    { ibase_pal_t *pal=xb_interp_pal(ip);int d=pal->curdrive?pal->curdrive(pal):-1;
      if(d>='A'&&d<='Z'){char drive[3]={(char)d,':',0};qi_text(q,drive);} }
    qi_line(q);
    /* Real III+ with a printer names PRN: until SET PRINT is first ON,
     * then LPT1: for good, also after PRINT OFF, EJECT or a toggle with
     * nothing printed (audit-captures/initech-hc3ox, initech-avnfn-a/b). */
    qi_text(q,ctx->set_print||ctx->printer_used?
              "Print destination:  LPT1:":"Print destination:  PRN:");qi_line(q);
    qi_text(q,"Margin = ");qi_uint(q,ctx->set_margin,5);qi_line(q);
    qi_text(q,"Current work area = ");qi_uint(q,(unsigned)wa_selected(env),4);
    if(ss && ss->delimiters) {
        qi_text(q,"   Delimiters are '");q_append(q->line,&q->n,sizeof q->line,&ss->delim_l,1);
        qi_text(q,"' and '");q_append(q->line,&q->n,sizeof q->line,&ss->delim_r,1);qi_text(q,"'");
    }
    qi_line(q);
    qi_line(q);
    if(ctx->on_key_text && *ctx->on_key_text) { qi_text(q,"On Keystroke:  ");qi_text(q,ctx->on_key_text);qi_line(q); }
    if(ctx->on_escape_text && *ctx->on_escape_text) { qi_text(q,"On Escape:     ");qi_text(q,ctx->on_escape_text);qi_line(q); }
    if(ctx->on_error_text && *ctx->on_error_text) { qi_text(q,"On Error:      ");qi_text(q,ctx->on_error_text);qi_line(q); }
    qi_pause(q,1);
    for(unsigned i=0;i<30;i++) {
        unsigned col=q->n;
        qi_text(q,name);qi_pad(q,col+11);qi_text(q,"- ");
        qi_text(q,i==9?ctx->device_print?"PRINT":"SCRN":values[i]?"ON":"OFF");qi_pad(q,col+19);
        name+=rt_strlen(name)+1;
        if(i%4==3 || i==29)qi_line(q);
    }
    qi_line(q);qi_text(q,"Programmable function keys:");qi_line(q);
    { const char *s=ibase_function_keys;
      for(unsigned i=2;i<=10;i++){qi_text(q,"F");qi_uint(q,i,0);qi_pad(q,4);qi_text(q,"- ");qi_text(q,s);qi_line(q);s+=rt_strlen(s)+1;}}
}

/* LIST|DISPLAY STRUCTURE, genuine dBASE III PLUS 1.1 (audit-captures/
 * initech-s3-structure): the table name as STATUS shows it, the record count,
 * the header's last-update date in the SET DATE and CENTURY form, one line
 * per field (decimals only when non-zero) and the record width including the
 * deletion flag. DISPLAY pauses before every seventeenth field line. Words
 * after STRUCTURE are ignored. */
static IBASE_OVL_TEXT(status) void qi_structure(q_inspection *q)
{
    static const char types[]="CCharacter\0NNumeric\0DDate\0LLogical\0MMemo\0";
    xb_interp *ip=q->ip;
    wa_env *env=xb_interp_env(ip);
    xb_ctx *ctx=xb_interp_ctx(ip);
    int area=wa_selected(env);
    dbf_table *t=wa_table(env,area);
    unsigned total=1,nf=t?(unsigned)dbf_nfields(t):0u;
    char date[12];
    uint32_t k;
    if(!t)return;
    qi_text(q,"Structure for database: ");qi_file(q,dbf_name(t),".dbf",0);qi_line(q);
    qi_text(q,"Number of data records:");qi_uint(q,wa_nrec(env,area),8);qi_line(q);
    k=rt_date_format((double)jdn_from_ymd(1900+dbf_year(t),dbf_month(t),dbf_day(t)),
                     ctx->set_date_fmt,ctx->set_century!=0,date,1);
    qi_text(q,"Date of last update   : ");q_append(q->line,&q->n,sizeof q->line,date,k);qi_line(q);
    qi_text(q,"Field  Field Name  Type       Width    Dec");qi_line(q);
    for(unsigned i=0;i<nf && !q->stopped;i++) {
        const dbf_field_t *f=dbf_field(t,(int)i);
        const char *type=types;
        while(*type && *type!=f->type)type+=rt_strlen(type)+1;
        if(i && i%16u==0u && q->display)qi_pause(q,0);
        if(q->stopped)break;
        qi_uint(q,i+1u,5);
        qi_text(q,wa_fields_enabled(env) && wa_field_in_list(env,area,(int)i) ? " >" : "  ");
        qi_text(q,f->name);qi_pad(q,19);
        qi_text(q,*type?type+1:"");qi_uint(q,f->field_len,(int)(35u-q->n));
        if(f->type=='N' && f->dec_count)qi_uint(q,f->dec_count,7);
        qi_line(q);total+=f->field_len;
    }
    qi_text(q,"** Total **");qi_uint(q,total,24);qi_line(q);
}

/* LIST|DISPLAY HISTORY [LAST <n>]: the SET HISTORY ring oldest first, one
 * statement per line (real III+ set-mint/history, probe hx1: LAST n keeps the
 * newest n). The listing starts at the next-write slot. DISPLAY pauses before
 * every sixteenth ring slot, counting empty slots too; with LAST only the
 * listed statements count (audit-captures/initech-tvhoh*). */
static IBASE_OVL_TEXT(status) int q_history(xb_interp *ip, const char *tail, int display, int *ec)
{
    const set_state *ss=set_get_state(ip);
    q_inspection q;
    uint32_t i,total=0,skip=0;
    tail=q_skip_ws(tail);
    if(*tail) {
        xb_val v;int rc;
        if(rt_kw_word(tail,"LAST\0",(int *)0)!=0) { if(ec)*ec=36;return -INTERP_ERR_SYNTAX; }
        rc=xb_interp_eval(ip,q_skip_ws(tail+4),&v,ec);if(rc!=INTERP_OK)return rc;
        if(v.t!=XB_N) { if(ec)*ec=27;return -INTERP_ERR_EVAL; }
        q.n=v.u.n<0.0?0u:(uint32_t)v.u.n;
        if(ss&&ss->hist)for(i=0;i<ss->hist_cap;i++)if(ss->hist[i])total++;
        skip=total>q.n?total-q.n:0u;
    }
    int last=*tail!=0;
    unsigned slots=0;
    q.ip=ip;q.n=0;q.rows=0;q.display=display;q.stopped=0;
    if(ss&&ss->hist)for(i=0;i<ss->hist_cap && !q.stopped;i++) {
        const char *e=ss->hist[(ss->hist_next+i)%ss->hist_cap];
        if(!e && last)continue;
        if(e && skip){skip--;continue;}
        if(slots==16u) { qi_pause(&q,0);slots=0; }
        if(e){qi_text(&q,e);qi_line(&q);}
        slots++;
    }
    if(q.stopped==QI_ESCAPED)return QI_ESCAPED;
    q_putn(ip,"\r\n",2);
    return INTERP_OK;
}
/* DIR [<skeleton>] and LIST|DISPLAY FILES [LIKE <skeleton>] [ON <drive>],
 * genuine dBASE III PLUS 1.1 (audit-captures/initech-s3-dir; the column
 * overflow of an 8-digit record count or byte total and the unpadded free
 * count were captured on a nearly full disk, reports phase5/s3-bdir-caps).
 * With no skeleton, a skeleton ending in a drive or
 * directory, or a skeleton without a dot (".DBF" is added), the files are
 * tables: one line each with the record count and last update from the
 * header ("not readable" or "dBASE 2.4 database" when it is not a III+
 * table) and the size. Any other skeleton lists the names four to a line.
 * Then the byte and file totals (or "None") and the free bytes on the
 * drive; a drive or directory that does not exist gives "None" alone. DIR
 * and DISPLAY FILES pause after 22 lines of files and then after every 23
 * (19 and 20 with STATUS ON): a table's line pauses once it is out, a line
 * of names when the next is due (xbase_prog_diff/screen-mint/forms-dir-page).
 * Both take LIKE and ON in either order, a stray first word as the skeleton,
 * and ignore the rest (initech-7drnp-dir). */
static IBASE_OVL_TEXT(status) const char *qd_word(const char *s, char *out, unsigned cap)
{
    unsigned n=0;
    s=q_skip_ws(s);
    while(*s && !q_isspace(*s)) { if(n+1<cap)out[n++]=*s; s++; }
    out[n]=0;
    return s;
}
static IBASE_OVL_TEXT(status) int q_files(xb_interp *ip, int display, const char *tail, int *ec)
{
    ibase_pal_t *pal=xb_interp_pal(ip);
    xb_ctx *ctx=xb_interp_ctx(ip);
    q_inspection q;
    char skel[80]="",drive[3]="",word[80],path[168];
    unsigned n=0,leaf=0,count=0,i;
    uint32_t total=0,free_bytes;
    int db=0,rc,dot=0,bare=0,page=ctx->set_status?20:23,left=page-1;
    pal_find f;
    for(;;) {
        int kw;
        tail=qd_word(tail,word,sizeof word);
        if(!word[0])break;
        kw=rt_kw_word(word,"LIKE\0ON\0",(int *)0);
        if(kw==1) {
            /* One letter, the colon optional; what follows is the next word. */
            tail=q_skip_ws(tail);
            if(q_up1(*tail)<'A' || q_up1(*tail)>'Z') { if(ec)*ec=10;return -INTERP_ERR_SYNTAX; }
            drive[0]=*tail++;drive[1]=':';drive[2]=0;
            bare=*tail!=':';
            if(!bare)tail++;
        } else if(kw==0) {
            tail=qd_word(tail,word,sizeof word);
            if(word[0] && !skel[0])rt_memcpy(skel,word,rt_strlen(word)+1);
        } else if(!skel[0])rt_memcpy(skel,word,rt_strlen(word)+1);
    }
    if(bare && !skel[0]) { skel[0]=drive[0];skel[1]=0; }
    for(i=0;drive[i] && n<80u;i++)path[n++]=drive[i];
    for(i=0;skel[i] && n<160u;i++)path[n++]=skel[i];
    for(i=0;i<n;i++) {
        if(path[i]=='\\' || path[i]==':' || path[i]=='/') { leaf=i+1;dot=0; }
        else if(path[i]=='.')dot=1;
    }
    if(leaf==n) { rt_memcpy(path+n,"*.DBF",5);n+=5;db=1; }
    else if(!dot) { rt_memcpy(path+n,".DBF",4);n+=4;db=1; }
    path[n]=0;
    q.ip=ip;q.n=0;q.rows=0;q.display=display;q.stopped=0;
    if(db) { qi_text(&q,"Database Files    # Records    Last Update     Size");qi_line(&q); }
    rc=pal->find?pal->find(pal,path,&f):-PAL_ENOPATH;
    while(rc==PAL_OK) {
        if(db) {
            uint8_t h[8];
            int32_t got=0;
            pal_fd fd;
            rt_memcpy(path+leaf,f.name,rt_strlen(f.name)+1);
            fd=pal->open(pal,path,PAL_RD);
            if(fd>=0) { got=pal->read(pal,fd,h,sizeof h);pal->close(pal,fd); }
            qi_text(&q,f.name);qi_pad(&q,19);
            if(got==(int32_t)sizeof h && (h[0]==3 || h[0]==0x83)) {
                char date[12];
                uint32_t k=rt_date_format((double)jdn_from_ymd(1900+h[1],h[2],h[3]),
                                          ctx->set_date_fmt,ctx->set_century!=0,date,1);
                qi_uint(&q,(unsigned)(h[4]|h[5]<<8|(uint32_t)h[6]<<16|(uint32_t)h[7]<<24),7);
                qi_text(&q,"     ");q_append(q.line,&q.n,sizeof q.line,date,k);
            } else qi_text(&q,got>0 && h[0]==2?"dBASE 2.4 database  ":"not readable        ");
            qi_uint(&q,f.size,12);qi_line(&q);
            if(--left==0) { qi_pause(&q,0);left=page; }
        } else {
            if(count%4u==0u) {
                if(left--==0) { qi_pause(&q,0);left=page-1; }
                if(!q.stopped)q_putn(ip,"\r\n",2);
            }
            if(q.stopped)break;
            qi_text(&q,f.name);qi_pad(&q,19);q_putn(ip,q.line,q.n);q.n=0;
        }
        if(q.stopped)break;
        count++;total+=f.size;
        rc=pal->find(pal,0,&f);
    }
    if(q.stopped)return q.stopped==QI_ESCAPED?QI_ESCAPED:INTERP_OK;
    q_putn(ip,"\r\n",2);
    if(rc!=-PAL_ENOENT) { q_putn(ip,"\r\n\r\nNone\r\n",10);return INTERP_OK; }
    if(count) {
        qi_uint(&q,total,7);qi_text(&q," bytes in ");qi_uint(&q,count,5);qi_text(&q," files.");
        qi_line(&q);q_putn(ip,"\r\n",2);
    } else q_putn(ip,"\r\nNone\r\n\r\n",10);
    path[leaf]=0;
    if(pal->drivespace && pal->drivespace(pal,leaf>1 && path[1]==':'?q_up1(path[0]):0,&free_bytes)==PAL_OK) {
        qi_uint(&q,free_bytes,0);qi_text(&q," bytes remaining on drive.");
        q_putn(ip,q.line,q.n);q_putn(ip,"\r\n",2);
    }
    return INTERP_OK;
}
static IBASE_OVL_TEXT(status) int q_inspect(xb_interp *ip, int what, int display, const char *tail, int *ec)
{
    q_inspection q;
    if(what>=4)return q_files(ip,display,tail,ec);
    if(what==2)return q_history(ip,tail,display,ec);
    if(what!=3 && *q_skip_ws(tail)) { if(ec)*ec=36;return -INTERP_ERR_SYNTAX; }
    q.ip=ip;q.n=0;q.rows=0;q.display=display?(what==1?2:1):0;q.stopped=0;
    if(what==3)qi_structure(&q);else if(what==0)qi_status(&q);else qi_memory(&q);
    if(q.stopped==QI_ESCAPED)return QI_ESCAPED;
    q_putn(ip,"\r\n",2);
    return INTERP_OK;
}
/* Overlay STATUS (initech-5etom.1; docs/design/ibase-overlays.md Sec 3):
 * LIST/DISPLAY STATUS|MEMORY. k = what * 2 + display (what: 0 STATUS,
 * 1 MEMORY, 2 HISTORY, 3 STRUCTURE, 4 FILES, 5 DIR); returns q_inspect's result, which query_cmd_hook wraps as before. */
static IBASE_OVL_TEXT(status) int query_ovl_entry(int k, xb_interp *ip, const char *args, int *ec)
{
    return q_inspect(ip, k >> 1, k & 1, args, ec);
}
IBASE_OVL_HEADER(status, IBASE_OVL_STATUS, query_ovl_entry);

/* ===================================================================== */
/* Overlay FORMS (initech-p3nn0 W3 slice 1): @...TO, @...CLEAR, bare @, CLEAR */
/* ===================================================================== */
/* Rules below are from real dBASE III PLUS 1.1 screens,
 * harness/diff/dbf_diff/xbase_prog_diff/screen-mint/at-to-{a,b,c},
 * at-clear-{a,b,c}; catalogue codes from TG, TH and CH of those cases.
 * The say-get-read.md sec 9-10 [oracle-resolves] items are settled there:
 * CLEAR TO exists, single/double glyphs, degenerate lines without caps. */
static IBASE_OVL_TEXT(forms) int qf_fail(int *ec,int code)
{ if(ec)*ec=code;return code==10||code==36?-INTERP_ERR_SYNTAX:-INTERP_ERR_EVAL; }
/* First depth-0 comma / blank-prefixed keyword outside literals. */
static IBASE_OVL_TEXT(forms) const char *qf_scan(const char *p,const char *kw2,int *kind)
{
    char quote=0,prev=' ';int depth=0;
    for(;*p;p++) {
        char c=*p;
        if(rt_literal_byte(c,&quote)) { prev=c;continue; }
        if(c=='(')depth++;
        else if(c==')' && depth)depth--;
        if(!depth) {
            if(c==',' && !kw2) { *kind=0;return p; }
            if(kw2 && q_isspace(prev)) {
                if(rt_kw_match(p,"TO")) { *kind=1;return p; }
                if(rt_kw_match(p,"CLEAR")) { *kind=2;return p; }
            }
        }
        prev=c;
    }
    return 0;
}
/* Evaluate [s,e) as one numeric coordinate; junk in it is 36 (TG 12,13,15,16). */
static IBASE_OVL_TEXT(forms) int qf_num(xb_interp *ip,const char *s,const char *e,int *out,int *raw_ok,int limit,int *ec)
{
    char expr[Q_MAX_EXPR+1];xb_val v;int rc;uint32_t n;
    while(s<e && q_isspace(*s))s++;
    n=(uint32_t)(e-s);
    if(n>Q_MAX_EXPR)return qf_fail(ec,18);
    rt_memcpy(expr,s,n);expr[n]=0;
    rc=xb_interp_eval(ip,expr,&v,ec);
    if(rc) {
        if(rc==-INTERP_ERR_SYNTAX || (ec && *ec==10))return qf_fail(ec,36);
        return rc;
    }
    if(v.t!=XB_N)return qf_fail(ec,27);
    *out=q_coordinate(v.u.n);
    if(*out<0||*out>=limit)*raw_ok=0;
    return INTERP_OK;
}
/* "<row>,<col>[ DOUBLE]" after TO. */
static IBASE_OVL_TEXT(forms) int qf_corner(xb_interp *ip,const char *p,int *r,int *c,int *ok,int *dbl,int *ec)
{
    const char *comma,*e;int kind,rc;
    p=q_skip_ws(p);
    comma=qf_scan(p,0,&kind);
    if(!comma||comma==p)return qf_fail(ec,10);
    if(!*q_skip_ws(comma+1))return qf_fail(ec,10);
    e=comma+rt_strlen(comma);
    if(dbl) {
        const char *t=e;
        while(t>comma && q_isspace(t[-1]))t--;
        e=t;
        while(t>comma && !q_isspace(t[-1]))t--;
        if(t>comma+1 && rt_kw_match(t,"DOUBLE")) { *dbl=1;e=t; }
    }
    rc=qf_num(ip,p,comma,r,ok,25,ec);if(rc)return rc;
    return qf_num(ip,comma+1,e,c,ok,80,ec);
}
static IBASE_OVL_TEXT(forms) int qf_fill(ibase_pal_t *pal,int r,int c,char ch,int n)
{
    char row[80];rt_memset(row,ch,(uint32_t)n);
    return pal->paint(pal,(uint8_t)r,(uint8_t)c,row,(uint32_t)n);
}
static IBASE_OVL_TEXT(forms) int qf_cursor(xb_interp *ip)
{
    xb_ctx *x=xb_interp_ctx(ip);
    /* Real III+ at-to-b/TE, captured before any subsequent SAY: BIOS row 25. */
    return xb_interp_pal(ip)->paint(xb_interp_pal(ip),(uint8_t)x->screen_row,
                                    (uint8_t)(x->screen_col<79?x->screen_col:79),"",0);
}
/* Ref: at-to-a TA/TB/TD, at-to-b TE/TF, at-to-c TI. Edges overwrite cells, the
 * interior is kept; a one-row span is all horizontal (a point too), a one-column
 * span all vertical. Cursor: last row, last column + 1, wrapping to the next
 * row (ROW() 25 after 24,79). @...TO always goes to the screen (at-clear-c DB). */
static IBASE_OVL_TEXT(forms) int qf_box(xb_interp *ip,int r1,int c1,int r2,int c2,int dbl)
{
    ibase_pal_t *pal=xb_interp_pal(ip);xb_ctx *x=xb_interp_ctx(ip);
    char h=dbl?(char)0xCD:(char)0xC4,v=dbl?(char)0xBA:(char)0xB3;
    char row[80];int w=c2-c1+1,r;
    char tl=dbl?(char)0xC9:(char)0xDA,tr=dbl?(char)0xBB:(char)0xBF;
    char bl=dbl?(char)0xC8:(char)0xC0,br=dbl?(char)0xBC:(char)0xD9;
    if(r1==r2) { if(qf_fill(pal,r1,c1,h,w))return -1; }
    else if(c1==c2) {
        for(r=r1;r<=r2;r++) if(pal->paint(pal,(uint8_t)r,(uint8_t)c1,&v,1))return -1;
    } else {
        rt_memset(row,h,(uint32_t)w);
        row[0]=tl;row[w-1]=tr;
        if(pal->paint(pal,(uint8_t)r1,(uint8_t)c1,row,(uint32_t)w))return -1;
        for(r=r1+1;r<r2;r++) {
            if(pal->paint(pal,(uint8_t)r,(uint8_t)c1,&v,1))return -1;
            if(pal->paint(pal,(uint8_t)r,(uint8_t)c2,&v,1))return -1;
        }
        row[0]=bl;row[w-1]=br;
        if(pal->paint(pal,(uint8_t)r2,(uint8_t)c1,row,(uint32_t)w))return -1;
    }
    x->screen_row=(uint16_t)r2;x->screen_col=(uint16_t)(c2+1);
    if(x->screen_col>=80) { x->screen_col=0;x->screen_row++; }
    return qf_cursor(ip);
}
/* Ref: at-clear-a CA/CB/CC/CD, at-clear-b CE/CF/CH, at-to-c TJ. */
static IBASE_OVL_TEXT(forms) int qf_at(xb_interp *ip,const char *args,int *ec)
{
    const char *p=q_skip_ws(args),*comma,*kw,*tail;int kind=0,rc,r=0,c=0,r2=0,c2=0,ok=1,ok2=1,dbl=0;
    xb_ctx *x=xb_interp_ctx(ip);ibase_pal_t *pal=xb_interp_pal(ip);
    comma=qf_scan(p,0,&kind);
    kw=qf_scan(p,"",&kind);
    if(!comma||comma==p||(kw && comma>kw))return qf_fail(ec,10);   /* TG 14,21; CH 13-15 */
    if(!kw)kind=0;
    if(kw && !*q_skip_ws(comma+1))return qf_fail(ec,12);
    if(kw && q_skip_ws(comma+1)==kw)return qf_fail(ec,12);          /* TG 22: "TO" is the expression */
    rc=qf_num(ip,p,comma,&r,&ok,25,ec);if(rc)return rc;
    rc=qf_num(ip,comma+1,kw?kw:comma+rt_strlen(comma),&c,&ok,80,ec);if(rc)return rc;
    if(!pal->paint) return qf_fail(ec,29);
    if(kind==1) {
        rc=qf_corner(ip,kw+rt_kw_match(kw,"TO"),&r2,&c2,&ok2,&dbl,ec);if(rc)return rc;
        /* First corner off screen 30 (at-large LA 3), then inverted 46 (TH 7),
         * then second corner off screen 30 (TG 3). */
        if(!ok)return qf_fail(ec,30);
        if(r2<r||c2<c)return qf_fail(ec,46);
        if(!ok2)return qf_fail(ec,30);
        if(qf_box(ip,r,c,r2,c2,dbl))return qf_fail(ec,29);
    } else if(kind==2) {
        tail=q_skip_ws(kw+rt_kw_match(kw,"CLEAR"));
        if(*tail) {
            int n=rt_kw_match(tail,"TO");
            if(!n)return qf_fail(ec,36);                            /* CH 6 */
            rc=qf_corner(ip,tail+n,&r2,&c2,&ok2,0,ec);if(rc)return rc;
            if(!ok)return qf_fail(ec,30);
            if(r2<r||c2<c)return qf_fail(ec,46);                    /* CH 9 */
            if(!ok2)return qf_fail(ec,30);
            for(;r<=r2;r++) if(qf_fill(pal,r,c,' ',c2-c+1))return qf_fail(ec,29);
            /* CC: the cursor and ROW()/COL() do not move. */
            if(qf_cursor(ip))return qf_fail(ec,29);
        } else {
            int row=r;
            if(!ok)return qf_fail(ec,30);
            for(;row<25;row++) if(qf_fill(pal,row,c,' ',80-c))return qf_fail(ec,29);
            x->screen_row=(uint16_t)r;x->screen_col=(uint16_t)c;
            if(qf_cursor(ip))return qf_fail(ec,29);
        }
    } else {
        if(!ok)return qf_fail(ec,30);
        if(x->device_print) {                                       /* TJ */
            if(q_printer_at(ip,(uint16_t)r,(uint16_t)c,"",0))return qf_fail(ec,29);
        } else {
            if(qf_fill(pal,r,c,' ',80-c))return qf_fail(ec,29);     /* CB, CF */
            x->screen_row=(uint16_t)r;x->screen_col=(uint16_t)c;
            if(qf_cursor(ip))return qf_fail(ec,29);
        }
    }
    if(ec)*ec=0;
    return INTERP_OK;
}
/* CLEAR: CD/CG; other operands 36 (CH 10, at-clear-d DA 10). CLEAR MEMORY is flow.c.
 * Recognised words ignore what follows them (at-clear-d DA 7-9, DC). ALL closes
 * the databases and releases memvars, leaving screen and cursor (DC, DD). FIELDS
 * clears the field list and switches SET FIELDS off (Using III+ U5-49). TYPEAHEAD
 * discards waiting keys. A status bar stays on top; real repaint is at-status. */
static IBASE_OVL_TEXT(forms) int qf_clear(xb_interp *ip,const char *args,int *ec)
{
    ibase_pal_t *pal=xb_interp_pal(ip);xb_ctx *x=xb_interp_ctx(ip);int r;
    if(*q_skip_ws(args)) {
        r=rt_kw_word(q_skip_ws(args),"ALL\0FIELDS\0GETS\0TYPEAHEAD\0",(int *)0);
        if(r==0) { wa_close_all(xb_interp_env(ip));xb_interp_release_all(ip); }
        if(r==0 || r==1) wa_clear_fields(xb_interp_env(ip));
        if(r==3 && pal->conin_poll) while(pal->conin_poll(pal)>0) { }
        if(r>=0) { if(ec)*ec=0;return INTERP_OK; }
        return qf_fail(ec,36);
    }
    if(!pal->paint)return qf_fail(ec,29);
    for(r=0;r<25;r++) if(qf_fill(pal,r,0,' ',80))return qf_fail(ec,29);
    x->screen_row=0;x->screen_col=0;
    x->screen_cleared=1;
    if(qf_cursor(ip))return qf_fail(ec,29);
    ibase_status_repaint(ip);
    if(ec)*ec=0;
    return INTERP_OK;
}
static IBASE_OVL_TEXT(forms) int forms_ovl_entry(int k, xb_interp *ip, const char *args, int *ec)
{
    if(k&2)return q_printer_at(ip,(uint16_t)((k>>8)&255),(uint16_t)((k>>16)&255),args,(uint32_t)*ec);
    return k?qf_clear(ip,args,ec):qf_at(ip,args,ec);
}
IBASE_OVL_HEADER(forms, IBASE_OVL_FORMS, forms_ovl_entry);

/* Verb handlers, one per row of query_verbs.def (initech-1x6x2.4); a handler is called as
 * fn(ip, [state,] [verb,] args, err_code) from the row-driven switch in the hook. Each returns
 * the hook's final code (CMD_OK == INTERP_OK == 0, so no mapping is needed). */
/* Run an inspection in its overlay. Esc at one of its pauses interrupts even
 * with SET ESCAPE OFF: a program asks as it does between two statements, the
 * dot prompt only says so (genuine III+ 1.1, screen-mint/forms-dir-esc). */
static __attribute__((noinline)) int q_inspect_call(xb_interp *ip, int k, const char *tail, int *ec)
{
    xb_ctx *ctx=xb_interp_ctx(ip);
    int rc=IBASE_OVL_CALL(IBASE_OVL_STATUS,query_ovl_entry,k,ip,tail,ec);
    if(rc!=QI_ESCAPED)return rc;
    q_putn(ip,"\r\n",2);
    if(!ctx->dot_command && ctx->on_escape)return ctx->on_escape(ip);
    q_putn(ip,"*** INTERRUPTED ***",19);
    return INTERP_OK;
}
static __attribute__((noinline)) int q_listing(xb_interp *ip, const char *args, int is_display, int *err_code)
{
    query_clauses qc;
    wa_env *env = xb_interp_env(ip);
    int area = wa_selected(env);
    const char *tail=q_skip_ws(args);
    int inspection=rt_kw_word(tail,"STATUS\0MEMORY\0HISTORY\0",(int *)0);
    if(inspection>=0) {
        while(*tail && !q_isspace(*tail))tail++;
        return q_inspect_call(ip,inspection*2+is_display,tail,err_code);
    }
    if(rt_kw_word(tail,"STRUCTURE\0",(int *)0)==0) {
        int rc=xb_interp_ensure_table(ip,err_code);
        if(rc<=0)return rc;
        while(*tail && !q_isspace(*tail))tail++;
        return q_inspect_call(ip,3*2+is_display,tail,err_code);
    }
    /* Genuine III+ without a network answers LIST USERS with nothing. */
    if(rt_kw_word(tail,"USERS\0",(int *)0)==0)return INTERP_OK;
    if(rt_kw_word(tail,"FILES\0",(int *)0)>=0) {
        while(*tail && !q_isspace(*tail))tail++;
        return q_inspect_call(ip,4*2+is_display,tail,err_code);
    }
    {
        int rc = xb_interp_ensure_table(ip, err_code);
        /* A listing's first line end comes even when the prompt is cancelled
         * or its USE fails (cmd-o12-nodb, cmd-o02-prompts). */
        if (rc <= 0) { q_putn(ip, "\r\n", 2u); return rc; }
        rc = q_split_clauses(ip, args, &qc);
        /* Genuine LIST starts the listing's blank line first. */
        if (rc != 0) { q_putn(ip, "\r\n", 2u); if (err_code) *err_code = rc; return -INTERP_ERR_EVAL; }
    }
    return q_walk(ip, area, &qc, /*is_display_default=*/is_display, err_code);
}

/* HELP.DBS LIST/DISPLAY and the real phase 4 parallel-port capture:
 * TO PRINT echoes this listing while leaving later output routing alone. */
static int qv_listing(xb_interp *ip, const char *args, int is_display, int *ec)
{
    const char *p;
    char quote = 0;
    unsigned depth = 0;

    for (p = args; *p; p++) {
        if (rt_literal_byte(*p, &quote)) continue;
        if (*p == '(') depth++;
        if (*p == ')' && depth) depth--;
        if (!depth && (p == args || q_isspace(p[-1])) &&
            q_match_kw(p, "TO")) {
            const char *print = q_skip_ws(p + 2);
            int len = q_match_kw(print, "PRINT");
            if (len && !*q_skip_ws(print + len)) break;
        }
    }
    if (*p) {
        char listing[Q_MAX_EXPR + 1];
        xb_ctx *ctx = xb_interp_ctx(ip);
        ibase_pal_t *pal = xb_interp_pal(ip);
        int saved = ctx->set_print, rc;
        if (rt_copy_span(listing, Q_MAX_EXPR, args, p) < 0) {
            if (ec) *ec = 18;
            return -INTERP_ERR_SYNTAX;
        }
        if (!pal->printout || pal->printout(pal, "", 0)) {
            if (ec) *ec = 126;
            return -INTERP_ERR_EVAL;
        }
        ctx->set_print = 1;
        rc = q_listing(ip, listing, is_display, ec);
        if (ctx->set_print) ctx->set_print = (uint8_t)saved;
        return rc;
    }
    return q_listing(ip, args, is_display, ec);
}
static inline __attribute__((always_inline)) int qv_list(xb_interp *ip, query_state *qs, const char *verb, const char *args, int *ec)
{ (void)qs; (void)verb; return qv_listing(ip, args, 0, ec); }
static inline __attribute__((always_inline)) int qv_display(xb_interp *ip, query_state *qs, const char *verb, const char *args, int *ec)
{
    (void)qs;
    (void)verb;
    return qv_listing(ip, args, 1, ec);
}
static inline __attribute__((always_inline)) int qv_question(xb_interp *ip, query_state *qs, const char *verb, const char *args, int *ec)
{ (void)qs; (void)verb; return q_question(ip, args, /*leading_nl=*/1, ec); }
static inline __attribute__((always_inline)) int qv_question2(xb_interp *ip, query_state *qs, const char *verb, const char *args, int *ec)
{ (void)qs; (void)verb; return q_question(ip, args, /*leading_nl=*/0, ec); }
static inline __attribute__((always_inline)) int qv_locate(xb_interp *ip, query_state *qs, const char *verb, const char *args, int *ec)
{
    wa_env *env=xb_interp_env(ip);int old=wa_bypass_fields(env,1);
    (void)verb;int rc=q_locate(ip,qs,args,ec);wa_bypass_fields(env,old);return rc;
}
static inline __attribute__((always_inline)) int qv_continue(xb_interp *ip, query_state *qs, const char *verb, const char *args, int *ec)
{
    wa_env *env=xb_interp_env(ip);int old=wa_bypass_fields(env,1);
    (void)verb;(void)args;int rc=q_continue(ip,qs,ec);wa_bypass_fields(env,old);return rc;
}
static inline __attribute__((always_inline)) int qv_seek(xb_interp *ip, query_state *qs, const char *verb, const char *args, int *ec)
{ (void)qs; (void)verb; return q_seek(ip, args, ec); }
static inline __attribute__((always_inline)) int qv_find(xb_interp *ip, query_state *qs, const char *verb, const char *args, int *ec)
{ (void)qs; (void)verb; return q_find(ip, args, ec); }
static inline __attribute__((always_inline)) int qv_go(xb_interp *ip, query_state *qs, const char *verb, const char *args, int *ec)
{ (void)qs; (void)verb; return q_go(ip, args, ec); }
static inline __attribute__((always_inline)) int qv_skip(xb_interp *ip, query_state *qs, const char *verb, const char *args, int *ec)
{ (void)qs; (void)verb; return q_skip(ip, args, ec); }
static inline __attribute__((always_inline)) int qv_eject(xb_interp *ip, query_state *qs, const char *verb, const char *args, int *ec)
{
    /* EJECT: CR FF; evidence is ONE margin-probe capture (PRINT OFF, margin 3,
     * after a printed line); verb-mint/eject PENDING */
    ibase_pal_t *pal = xb_interp_pal(ip);
    xb_ctx *ctx = xb_interp_ctx(ip);
    (void)qs; (void)verb; (void)args; (void)ec;
    if (pal->printout) pal->printout(pal, "\r\f", 2u);
    ctx->printer_row = ctx->printer_col = 0;
    return CMD_OK;
}
static inline __attribute__((always_inline)) int qv_say(xb_interp *ip, query_state *qs, const char *verb, const char *args, int *ec)
{ (void)qs; (void)verb; return ibase_at_command(ip, args, ec); }
static inline __attribute__((always_inline)) int qv_clear(xb_interp *ip, query_state *qs, const char *verb, const char *args, int *ec)
{
    int rc;
    (void)qs; (void)verb;
    rc = IBASE_OVL_CALL(IBASE_OVL_FORMS,forms_ovl_entry,1,ip,args,ec);
    if (rc == INTERP_OK) {
        /* Pending-GET lifetime is resident (xb_ctx), so the list drop for
         * plain CLEAR (forms-f12), CLEAR GETS and CLEAR ALL happens here,
         * around the overlay's screen work. The overlay does not repaint
         * the fields on CLEAR GETS (forms-f12 cleared page). */
        const char *t = q_skip_ws(args);
        if (!*t || rt_kw_word(t, "ALL\0GETS\0", (int *)0) >= 0)
            ibase_gets_clear(ip);
    }
    return rc;
}
static inline __attribute__((always_inline)) int qv_dir(xb_interp *ip, query_state *qs, const char *verb, const char *args, int *ec)
{ (void)qs; (void)verb; return q_inspect_call(ip,5*2+1,args,ec); }
static inline __attribute__((always_inline)) int qv_read(xb_interp *ip, query_state *qs, const char *verb, const char *args, int *ec)
{ (void)qs; (void)verb; return q_read(ip, args, ec); }

/* Rows come from query_verbs.def: QUERY_VERB(KEYWORD, handler). Row order is the
 * 4-letter-abbreviation tie-break (earlier row wins, as rt_kw_index). */
#define QUERY_VERB(kw, fn) kw "\0"
static const char __attribute__((aligned(1))) query_verb_kw[] =
#include "query_verbs.def"
    ;
#undef QUERY_VERB

static int query_cmd_hook(void *user, xb_interp *ip,
                          const char *verb, const char *args, int *err_code)
{
    query_state *qs;
    int k;
    (void)user;
    if (err_code) *err_code = 0;
    if (!ip || !verb)
        return CMD_UNKNOWN;

    /* This hook is first in the chain (ibase_main.c registers query
     * before set), so it sees the command after any SET PRINT ON and
     * latches the destination before PRINT can go OFF again. */
    if (xb_interp_ctx(ip)->set_print) xb_interp_ctx(ip)->printer_used = 1;
    qs = query_state_for(ip);
    if (!qs) { if (err_code) *err_code = 0; return -INTERP_ERR_NOMEM; }

    k = rt_kw_index(verb, query_verb_kw);
    /* Rows of query_verbs.def become the cases of this switch (row index == rt_kw_index result). */
    {
        enum { QV_BASE = __COUNTER__ + 1 };
#define QUERY_VERB(kw, fn) case __COUNTER__ - QV_BASE: return fn(ip, qs, verb, args, err_code);
        switch (k) {
#include "query_verbs.def"
        default: break;
        }
#undef QUERY_VERB
    }
    return CMD_UNKNOWN;
}

/* ===================================================================== */
/* Public registration                                                    */
/* ===================================================================== */

/*
 * query_register: install the query/display module into ip's command-hook chain.
 * The interpreter / REPL calls this once after xb_interp_make. Returns INTERP_OK
 * or a negative interp_err (chain full).
 *
 * Declared in interp.h-adjacent fashion? No -- it is declared here as the module
 * entry. The REPL (S5.8) and the oracle call query_register(ip). To keep the
 * symbol visible to callers without widening interp.h this step, it is exported
 * with external linkage and declared by the caller via the prototype below.
 */
int query_register(xb_interp *ip);

int query_register(xb_interp *ip)
{
    xb_interp_ctx(ip)->render_val = q_render_val;
    return xb_interp_add_cmd_hook(ip, query_cmd_hook, (void *)0);
}
