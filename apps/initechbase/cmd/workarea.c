/*
 * os/ibase/cmd/workarea.c -- IBASE (InitechBase) work-area model + interpreter
 *                            foundation. Step S5.1 (Phase 5 convergence point).
 *
 * THE ARTIFACT (CLAUDE.md CLAUDE.md, The constitution): freestanding (-ffreestanding -nostdlib). Uses
 * ONLY <stdint.h> and the ibase/ engine headers. No libc, no int 0x21 -- every
 * byte of OS contact goes through the PAL vtable carried by the env. Memory is
 * bump-allocated from the PAL arena (no malloc).
 *
 * This single translation unit implements BOTH:
 *   - os/ibase/include/ibase/workarea.h  (the 10-area model + USE/CLOSE/SELECT +
 *     the wa_resolve glue), and
 *   - os/ibase/include/ibase/interp.h    (the xb_interp handle + xb_interp_eval_str).
 * They are co-located because the interpreter handle simply wraps the wa_env +
 * the eval ctx; keeping them in one unit avoids exporting the internal layouts.
 * ibase_do (S5.3) and ibase_repl (S5.8) are DECLARED in interp.h but NOT defined
 * here (deferred; the S5.1 oracle does not reference them).
 *
 * dBASE III PLUS 1.1 ONLY (plan Sec 2.C).
 *
 * Ref (CLAUDE.md, The constitution):
 *   - docs/plans/IBASE-implementation-plan.md S5.1 contract + Sec 8.2.
 *   - os/ibase/include/ibase/{workarea.h,interp.h,dbf.h,dbt.h,ndx.h,eval.h,
 *     value.h,rt.h,pal.h} (every consumed contract).
 *   - HELP.DBS @SELECT (10 areas, A..J), @USE (ALIAS / INDEX list, first index
 *     = master).
 *
 * ASCII-clean (CLAUDE.md, The constitution). Reproducible (CLAUDE.md, The constitution). Fail loud (CLAUDE.md, The constitution).
 */

#include "ibase/lifetime.h"
#include <stdint.h>

#include "ibase/workarea.h"
#include "ibase/query_file.h"
#include "ibase/interp.h"
#include "ibase/forms.h"
#include "ibase/dbf.h"
#include "ibase/dbf_format.h"
#include "ibase/dbt.h"
#include "ibase/ndx.h"
#include "ibase/nav.h"
#include "ibase/eval.h"
#include "ibase/value.h"
#include "ibase/rt.h"
#include "ibase/pal.h"
#include "ibase/screen.h"
#include "ibase/ovl.h"

/* ===================================================================== */
/* Internal layouts                                                       */
/* ===================================================================== */

/*
 * One work area: an open .dbf + its optional .dbt + up to NDX_PER_AREA .ndx +
 * the RECNO cursor + a stable decoded-record cache.
 *
 * rec_cache / rec_bytes are the lifetime fix described in workarea.h: the dbf
 * record buffer is overwritten per dbf_read_rec, so we copy the raw C/M bytes
 * into rec_bytes (a private record_length buffer) and re-point the cached C/M
 * xb_vals into it. cache_recno tracks which record is currently cached (0 =
 * none). memo_buf is per-resolve scratch for a memo field's text.
 */
typedef struct { uint32_t block; const char *p; uint16_t len; } wa_memo_text;

struct work_area {
    ibase_pal_t *owner_pal;
    void *owned;
    char         filter[257];          /* Using III+ U5-229: per-area condition */
    char        *filter_spill;         /* longer conditions from a .QRY */
    void        *filter_owned;
    uint32_t     filter_capacity;
    char         relation[255];        /* expression and INTO clause for DISPLAY STATUS */
    uint32_t     relation_expr_len;
    int          relation_child;       /* zero or the linked open work area */
    char         format[WA_FORMAT_CAP]; /* SET FORMAT TO's file, or "" */
    int          format_ext;           /* .FMT was supplied for it */
    int          open;                 /* 1 if a table is open here */
    dbf_table   *tbl;                  /* the .dbf codec handle */
    dbt_file    *memo;                 /* the .dbt handle, or NULL (no memo) */
    ndx_index   *idx[NDX_PER_AREA];    /* attached indexes */
    int          nidx;                 /* number of attached indexes */
    int          master;               /* master order: 0 = natural, 1..nidx */

    uint32_t     recno;                /* 1-based current record (0 if closed) */
    uint32_t     nrec;                 /* cached dbf_nrec */
    int          eof;                  /* end-of-file flag */
    int          bof;                  /* begin-of-file flag */
    int          found;                /* FOUND() flag: result of the last SEEK/
                                        * LOCATE in this area. S5.1 inits it 0
                                        * (fresh USE => FOUND .F., per the
                                        * pointer/flag matrix); S4.3 SEEK / S5.4
                                        * LOCATE set it. GATED until then -- the
                                        * S3.6b FOUND() reads it via the vtable. */

    int          nfields;              /* cached dbf_nfields */
    uint8_t      fields[DBF_MAX_FIELDS / 8];
    char         alias[WA_ALIAS_CAP];  /* NUL-terminated alias */
    int          ext_default;          /* USE appended .DBF itself (DBF() shows .dbf) */

    /* stable decoded-record cache (see lifetime note above) */
    xb_val      *rec_cache;            /* [nfields] decoded values */
    char        *rec_bytes;            /* [record_length] private raw copy */
    uint32_t     rec_bytes_len;        /* record_length */
    uint32_t     cache_recno;          /* recno currently in the cache, 0 = none */
    uint32_t     format_source;       /* carried values during format painting */
    int          cache_deleted;        /* delete flag of the cached record */
    uint32_t     eof_recno;            /* C04: missing physical row inside nrec */
    int          physical_empty;       /* C06 GO BOTTOM exposes existing row 1 */

    char        *memo_buf;             /* per-area memo text scratch */
    uint32_t     memo_buf_cap;         /* capacity of memo_buf */
    /* Memo text of the cached record, owned by memo_owned and released when
     * the record cache reloads, as rec_bytes is overwritten then
     * (initech-3r928). memo_text[fi] holds field fi's text once read. */
    void        *memo_owned;
    wa_memo_text *memo_text;           /* [nfields] */
};

/* The whole interpreter environment: 10 areas + the selected area. */
struct wa_env {
    ibase_pal_t *pal;
    work_area    area[WA_NAREAS];
    xb_interp   *interp;
    int          deleted_on;          /* Programming III+ P10-18: global */
    int          view_error;
    int          include_deleted;     /* Using III+ U5-215: RECORD/NEXT */
    uint8_t      fields_on, fields_bypass;
    int          cur;                  /* 0-based index of the selected area */
};

/* The interpreter handle wraps the env + the eval ctx + the scratch arena. */
struct xb_interp {
    ibase_pal_t *pal;
    void        *mark;                 /* arena mark taken at make (for free) */
    wa_env      *env;
    xb_ctx       ctx;
    char        *scratch;              /* eval scratch arena */
    void       (*teardown)(xb_interp *);
};

/* Sizes for the resolve memo scratch + the per-table caches. */
#define WA_MEMO_BUF_CAP   2048u   /* empty-value scratch; DBT owns full memo text */

/* ===================================================================== */
/* Small helpers (freestanding; no libc)                                  */
/* ===================================================================== */

/* ASCII upper-case of one byte. */
static char up1(char c)
{
    if (c >= 'a' && c <= 'z')
        return (char)(c - 'a' + 'A');
    return c;
}

/*
 * ci_eq_n: case-insensitive equality of `a` (NUL-terminated) against the byte
 * slice (b, blen). Both folded to upper-case. True iff same length and bytes.
 */
static int ci_eq_n(const char *a, const char *b, uint16_t blen)
{
    uint16_t i;
    for (i = 0; i < blen; i++) {
        if (a[i] == '\0')
            return 0;                 /* a shorter than the slice */
        if (up1(a[i]) != up1(b[i]))
            return 0;
    }
    return a[blen] == '\0';            /* a must end exactly at blen */
}

/* ci_eq: case-insensitive equality of two NUL-terminated strings. */
static int ci_eq(const char *a, const char *b)
{
    uint32_t i = 0;
    for (;;) {
        char ca = up1(a[i]);
        char cb = up1(b[i]);
        if (ca != cb)
            return 0;
        if (ca == '\0')
            return 1;
        i++;
    }
}

/*
 * derive_alias: fill `dst` (cap bytes, NUL-terminated) with the upper-cased base
 * name of a path: the substring after the last '/' or '\\', before the last '.'.
 * E.g. "/x/TRAVEL.DBF" -> "TRAVEL". Truncates to cap-1.
 */
static void derive_alias(char *dst, uint32_t cap, const char *path)
{
    uint32_t start = 0, end, i, n;
    /* find start = byte after last separator */
    for (i = 0; path[i] != '\0'; i++) {
        if (path[i] == '/' || path[i] == '\\' || path[i] == ':')
            start = i + 1;
    }
    end = i;                            /* i == length */
    /* find end = last '.' at or after start */
    for (n = start; path[n] != '\0'; n++) {
        if (path[n] == '.')
            end = n;
    }
    n = end - start;
    if (n > cap - 1)
        n = cap - 1;
    for (i = 0; i < n; i++)
        dst[i] = up1(path[start + i]);
    dst[n] = '\0';
}

/*
 * derive_dbt_path: build the sibling .dbt path from a .dbf path into `dst`
 * (cap bytes). The .dbf and .dbt share a base name and differ only in the final
 * extension byte ('F' -> 'T'), so we copy the whole path verbatim and flip only
 * that last extension character, PRESERVING ITS CASE: "TRAVEL.DBF" -> "TRAVEL.DBT"
 * and "travel.dbf" -> "travel.dbt". This matters on a case-sensitive host PAL
 * (Linux): a hard-coded lowercase ".dbt" would miss an uppercase ".DBT" golden.
 * If the path has no extension matching .db[fF], appends ".dbt".
 * Returns 0 on success, -1 if it would overflow `dst`.
 */
static int derive_dbt_path(char *dst, uint32_t cap, const char *dbf)
{
    uint32_t len = rt_strlen(dbf);
    uint32_t dot = len;               /* index of last '.', or len if none */
    uint32_t i;
    char last;

    for (i = 0; i < len; i++) {
        if (dbf[i] == '.')
            dot = i;
    }

    /* If the path ends in ".db[fF]" (a 4-char extension), flip 'F'/'f' -> 'T'/'t'
     * keeping the rest verbatim (preserves directory + base-name + ext case). */
    if (dot < len && (len - dot) == 4u &&
        (dbf[dot + 1] == 'd' || dbf[dot + 1] == 'D') &&
        (dbf[dot + 2] == 'b' || dbf[dot + 2] == 'B') &&
        (dbf[dot + 3] == 'f' || dbf[dot + 3] == 'F')) {
        if (len + 1u > cap)
            return -1;
        rt_memcpy(dst, dbf, len);
        last = dbf[len - 1];
        dst[len - 1] = (last == 'F') ? 'T' : 't';   /* preserve case */
        dst[len] = '\0';
        return 0;
    }

    /* Fallback: replace any trailing extension (or append) with ".dbt". */
    if (dot + 4u + 1u > cap)
        return -1;
    rt_memcpy(dst, dbf, dot);
    dst[dot + 0] = '.';
    dst[dot + 1] = 'd';
    dst[dot + 2] = 'b';
    dst[dot + 3] = 't';
    dst[dot + 4] = '\0';
    return 0;
}

/* Letter A..J -> 1..10, else 0 (not an area letter). Single-char only. */
static int alias_letter_area(const char *s)
{
    char c;
    if (s[0] == '\0' || s[1] != '\0')
        return 0;
    c = up1(s[0]);
    if (c >= 'A' && c <= 'J')
        return (c - 'A') + 1;
    return 0;
}

static int wa_relation_follow(wa_env *env, int parent, int *ec);

/* ===================================================================== */
/* Record cache                                                           */
/* ===================================================================== */

/*
 * wa_touch_record: ensure area `wa`'s decoded record for its current RECNO is in
 * rec_cache, with C/M byte slices re-pointed into the stable rec_bytes copy.
 *
 * On an EMPTY table (nrec==0 / eof) leaves cache_recno=0; the resolver yields
 * blank values in that case (handled in wa_resolve). Returns WA_OK or a negative
 * codec/wa error.
 */
static void wa_memo_release(work_area *wa)
{
    int fi;
    if (wa->owner_pal && wa->memo_owned)
        pal_owned_free(wa->owner_pal, &wa->memo_owned);
    wa->memo_owned = (void *)0;
    if (wa->memo_text)
        for (fi = 0; fi < wa->nfields; fi++) wa->memo_text[fi].block = 0u;
}

static int wa_touch_record(work_area *wa)
{
    int rc, fi;
    int deleted = 0;
    uint32_t recno = wa->format_source ? wa->format_source : wa->recno;

    if (!wa->open)
        return -WA_ERR_EMPTY;
    if (!wa->format_source && (wa->nrec == 0u || wa->eof) && !wa->physical_empty)
        return WA_OK;                  /* nothing to cache; blank-at-EOF */
    if (wa->cache_recno == recno)
        return WA_OK;                  /* already cached */
    wa_memo_release(wa);               /* the old record's memo text goes */

    rc = wa->physical_empty?dbf_read_first_physical(wa->tbl,wa->rec_cache,&deleted):
        dbf_read_rec(wa->tbl, recno, wa->rec_cache, &deleted);
    if (rc != DBF_OK)
        return rc;                     /* propagate the negative codec error */
    wa->cache_deleted = deleted;

    /*
     * Copy raw C/M bytes into the stable buffer and re-point the cached vals.
     * The dbf record buffer is overwritten on the next read; rec_bytes is ours.
     * We pack the C/M byte runs contiguously into rec_bytes in field order.
     */
    {
        uint32_t off = 0;
        for (fi = 0; fi < wa->nfields; fi++) {
            xb_val *v = &wa->rec_cache[fi];
            if (v->t == XB_C || v->t == XB_M) {
                uint16_t l = v->u.c.len;
                if (off + l > wa->rec_bytes_len)
                    return -WA_ERR_NOMEM;   /* should not happen: bytes sized to reclen */
                if (l > 0 && v->u.c.p != (char *)0)
                    rt_memcpy(wa->rec_bytes + off, v->u.c.p, l);
                v->u.c.p = wa->rec_bytes + off;
                off += l;
            }
        }
    }
    wa->cache_recno = recno;
    return WA_OK;
}

/* ===================================================================== */
/* Environment lifecycle                                                  */
/* ===================================================================== */

wa_env *wa_env_make(ibase_pal_t *pal)
{
    ibase_ovl_validate_pal(pal);
    wa_env *env;
    int a;

    if (pal == (ibase_pal_t *)0)
        return (wa_env *)0;

    env = (wa_env *)pal->alloc(pal, (uint32_t)sizeof(*env));
    if (env == (wa_env *)0)
        return (wa_env *)0;

    /* Newly added view state must default OFF even on a reused PAL arena. */
    rt_memset(env,0,(uint32_t)sizeof(*env));
    env->pal = pal;
    env->cur = 0;                      /* default selected area = 1 (0-based 0) */
    for (a = 0; a < WA_NAREAS; a++) {
        work_area *wa = &env->area[a];
        int k;
        wa->open = 0;
        wa->tbl = (dbf_table *)0;
        wa->memo = (dbt_file *)0;
        for (k = 0; k < NDX_PER_AREA; k++)
            wa->idx[k] = (ndx_index *)0;
        wa->nidx = 0;
        wa->master = 0;
        wa->recno = 0u;
        wa->nrec = 0u;
        wa->eof = 0;
        wa->bof = 0;
        wa->found = 0;
        wa->nfields = 0;
        wa->alias[0] = '\0';
        wa->filter[0] = '\0';
        wa->relation[0] = '\0';
        wa->rec_cache = (xb_val *)0;
        wa->rec_bytes = (char *)0;
        wa->rec_bytes_len = 0u;
        wa->cache_recno = 0u;
        wa->cache_deleted = 0;
        wa->memo_buf = (char *)0;
        wa->memo_buf_cap = 0u;
    }
    return env;
}

ibase_pal_t *wa_env_pal(const wa_env *env)
{
    return env ? env->pal : (ibase_pal_t *)0;
}

/* ===================================================================== */
/* USE / CLOSE / SELECT                                                   */
/* ===================================================================== */

/* Forward decl: shared cache allocator (defined below; used by wa_set_open). */
static int wa_alloc_caches(wa_env *env, work_area *wa, uint16_t reclen);

/* close_handles: close the codec handles of an open area, in reverse order. */
/* Ref: Using dBase III Plus.pdf U7-7: opening an already open file is #3.
 * DOS spelling folds case/separators and dot components. Lexical matching is
 * authored, no local reference for host symlinks (not a DOS filename feature). */
static void name_key(const wa_env *env,const char *s,char *key)
{
    uint32_t len=0u;
    /* The same name on another drive is another file (initech-zzobo). */
    if(s[0] && s[1]==':'){key[len++]=up1(s[0]);s+=2;}
    else key[len++]=env->pal->curdrive?(char)env->pal->curdrive(env->pal):'?';
    key[len++]=':';
    while(*s){
        const char *start;uint32_t n,i;
        while(*s=='/' || *s=='\\')s++;
        start=s;while(*s && *s!='/' && *s!='\\')s++;
        n=(uint32_t)(s-start);
        if(!n || (n==1u && start[0]=='.'))continue;
        if(n==2u && start[0]=='.' && start[1]=='.'){
            while(len && key[len-1]!='/')len--;
            if(len)len--;
            continue;
        }
        if(len && len<259u)key[len++]='/';
        for(i=0;i<n && len<259u;i++)key[len++]=up1(start[i]);
    }
    key[len]='\0';
}
void wa_name_drive(wa_env *env,int drive)
{
    for(int a=0;a<WA_NAREAS;a++)if(env->area[a].open){
        dbf_name_drive(env->area[a].tbl,drive);
        if(env->area[a].memo)dbt_name_drive(env->area[a].memo,drive);
        for(int i=0;i<env->area[a].nidx;i++)
            if(env->area[a].idx[i])ndx_name_drive(env->area[a].idx[i],drive);
    }
}
int wa_name_is_open(const wa_env *env,const char *name,int except_area)
{
    char key[260],other[260];int a;
    if(!env || !name)return 0;
    name_key(env,name,key);
    for(a=1;a<=WA_NAREAS;a++)if(a!=except_area && env->area[a-1].open){
        name_key(env,dbf_name(env->area[a-1].tbl),other);
        if(rt_strncmp(key,other,260u)==0)return 1;
    }
    return 0;
}

int wa_output_is_open(const wa_env *env,const char *name)
{
    char key[260],other[260],memo[260];int a,i;
    if(!env || !name)return 0;
    if(wa_name_is_open(env,name,0))return 1;
    name_key(env,name,key);
    for(a=0;a<WA_NAREAS;a++)if(env->area[a].open){
        const work_area *wa=&env->area[a];
        if(wa->memo && !derive_dbt_path(memo,sizeof memo,dbf_name(wa->tbl))){
            name_key(env,memo,other);if(!rt_strncmp(key,other,260))return 1;
        }
        for(i=0;i<wa->nidx;i++)if(wa->idx[i]){
            name_key(env,ndx_name(wa->idx[i]),other);
            if(!rt_strncmp(key,other,260))return 1;
        }
    }
    return 0;
}

static void close_handles(work_area *wa)
{
    wa_memo_release(wa);
    wa->memo_text = (wa_memo_text *)0;
    if(wa->owner_pal) pal_owned_free(wa->owner_pal,&wa->owned);
    int k;
    for (k = wa->nidx - 1; k >= 0; k--) {
        if (wa->idx[k]) {
            (void)ndx_close(wa->idx[k]);
            wa->idx[k] = (ndx_index *)0;
        }
    }
    wa->nidx = 0;
    if (wa->memo) {
        (void)dbt_close(wa->memo);
        wa->memo = (dbt_file *)0;
    }
    if (wa->tbl) {
        (void)dbf_close(wa->tbl);
        wa->tbl = (dbf_table *)0;
    }
}

/*
 * wa_open_impl: the shared body behind wa_set_open (read-only USE) and
 * wa_set_open_rw (read-write USE, 7az.16). `rw` selects the open mode:
 *   rw == 0 : the .dbf via dbf_open (PAL_RD, writable=0) and indexes via
 *             ndx_open (read-only) -- the historical read-only USE.
 *   rw != 0 : the .dbf via dbf_open_rw (PAL_RDWR, writable=1 + record region
 *             loaded) and indexes via ndx_open_rw (writable) so REPLACE/APPEND/
 *             DELETE can mutate the table AND re-file the open indexes after a
 *             plain `USE <file>`. The sibling .dbt is opened read (dbt_open) in
 *             both modes -- memo TEXT writes are a separate concern (dbt_append
 *             on a dbt_create handle); 7az.16 needs the memo only for READ.
 *
 * Everything else (cache alloc, alias, cursor init, fail-loud teardown) is
 * IDENTICAL for both modes, so there is one code path -- no read/write drift.
 *
 * Ref: dbf.h dbf_open / dbf_open_rw; ndx.h ndx_open / ndx_open_rw; dbt.h
 *      dbt_open; workarea.h wa_set_open / wa_set_open_rw; plan 7az.16.
 */
static int wa_open_impl(wa_env *env, int area, const char *name,
                        const char *alias, const wa_index_list *idx, int rw)
{
    work_area *wa;
    ibase_pal_t *pal;
    int rc, i;
    char dbtpath[256];
    uint16_t reclen;

    if (!env || area < 1 || area > WA_NAREAS)
        return -WA_ERR_BAD_AREA;
    if (idx && idx->count > NDX_PER_AREA)
        return -WA_ERR_TOO_MANY;
    if (idx && idx->count < 0)
        return -WA_ERR_TOO_MANY;

    wa = &env->area[area - 1];
    if (wa->open)
        return -WA_ERR_OCCUPIED;       /* caller must CLOSE first (fail loud) */

    if(wa_name_is_open(env,name,area)) return -WA_ERR_ALREADY_OPEN;
    pal = env->pal;

    /* --- open the .dbf (read-only or read-write per `rw`) --- */
    if (rw)
        rc = dbf_open_rw(pal, name, &wa->tbl);
    else
        rc = dbf_open(pal, name, &wa->tbl);
    if (rc != DBF_OK) {
        wa->tbl = (dbf_table *)0;
        return rc;                     /* propagate the codec error (negative) */
    }
    wa->nrec    = dbf_nrec(wa->tbl);
    wa->nfields = (int)dbf_nfields(wa->tbl);
    reclen      = dbf_record_length(wa->tbl);

    /* --- allocate the stable record cache from the arena --- */
    if (wa_alloc_caches(env, wa, reclen) != WA_OK) {
        close_handles(wa);
        wa->tbl = (dbf_table *)0;
        return -WA_ERR_NOMEM;
    }

    /* --- open the sibling .dbt iff the table has a memo (read; both modes) --- */
    if (dbf_has_memo(wa->tbl)) {
        if (derive_dbt_path(dbtpath, sizeof(dbtpath), name) != 0) {
            close_handles(wa);
            return -WA_ERR_IO;
        }
        rc = dbt_open(pal, dbtpath, /*is_iv_dialect=*/0, &wa->memo);
        if (rc != DBT_OK) {
            /* A memo .dbf with a missing/unreadable .dbt: fail loud (CLAUDE.md, The constitution). */
            wa->memo = (dbt_file *)0;
            close_handles(wa);
            return rc==-DBT_ERR_IO?-WA_ERR_MEMO_OPEN:rc;
        }
    }

    /* --- open each named index (the first becomes master order 1) ---
     * Read-write USE opens indexes ndx_open_rw so S5.5 REPLACE/APPEND can
     * ndx_update/ndx_insert them; read-only USE opens them ndx_open. */
    wa->nidx = 0;
    if (idx && idx->count > 0) {
        for (i = 0; i < idx->count; i++) {
            ndx_index *ix = (ndx_index *)0;
            if (rw)
                rc = ndx_open_rw(pal, idx->names[i], &ix);
            else
                rc = ndx_open(pal, idx->names[i], &ix);
            if (rc != NDX_OK) {
                close_handles(wa);
                /* A missing index is the same "File does not exist." (#1) as a
                 * missing table: real III+ USE TRAVEL INDEX NOSUCH (mint 005
                 * M005U, after [U6]). The ndx and dbf enums overlap, so
                 * translate to the area-level missing-file code here. */
                if (rc == -NDX_ERR_NOENT) return -DBF_ERR_NOENT;
                return rc;             /* propagate the ndx error */
            }
            wa->idx[i] = ix;
            wa->nidx = i + 1;
        }
        wa->master = 1;                /* first index in the USE list = master */
    } else {
        wa->master = 0;                /* natural order */
    }

    /* --- alias --- */
    if (alias && alias[0] != '\0') {
        uint32_t k = 0;
        while (alias[k] != '\0' && k < (uint32_t)(WA_ALIAS_CAP - 1)) {
            wa->alias[k] = up1(alias[k]);
            k++;
        }
        wa->alias[k] = '\0';
    } else {
        derive_alias(wa->alias, WA_ALIAS_CAP, name);
    }

    /* --- cursor: RECNO=1 (the S5.1 headline contract) --- */
    wa->recno = 1u;                    /* dBASE positions at record 1 on USE */
    wa->bof   = 0;
    wa->eof   = (wa->nrec == 0u) ? 1 : 0;  /* empty table => EOF */
    wa->eof_recno=0;wa->physical_empty=0;
    wa->found = 0;                     /* fresh USE => FOUND() .F. (no search) */
    wa->open  = 1;

    return WA_OK;
}

/*
 * wa_set_open: read-only USE (unchanged default; opens dbf_open + ndx_open).
 * Existing callers/tests that rely on a read-only USE are untouched -- this is a
 * thin wrapper over the shared wa_open_impl with rw=0.
 */
int wa_set_open(wa_env *env, int area, const char *name,
                const char *alias, const wa_index_list *idx)
{
    return wa_open_impl(env, area, name, alias, idx, /*rw=*/0);
}

/*
 * wa_set_open_rw: read-WRITE USE (7az.16). Opens the .dbf via dbf_open_rw
 * (PAL_RDWR + record region loaded + writable=1) and any indexes via
 * ndx_open_rw, so REPLACE/APPEND/DELETE + dbf_flush + ndx_update work after a
 * plain `USE <file>` -- no dbf_create / wa_adopt_table seam needed. Identical
 * behaviour to wa_set_open otherwise (alias, RECNO=1, fail-loud teardown).
 */
int wa_set_open_rw(wa_env *env, int area, const char *name,
                   const char *alias, const wa_index_list *idx)
{
    return wa_open_impl(env, area, name, alias, idx, /*rw=*/1);
}

/*
 * wa_alloc_caches: allocate the per-area stable record cache + memo scratch from
 * the PAL arena, sizing the rec_bytes buffer to `reclen`. Shared by wa_set_open
 * and wa_adopt_table. Returns WA_OK or -WA_ERR_NOMEM (the caller closes handles).
 */
static int wa_alloc_caches(wa_env *env, work_area *wa, uint16_t reclen)
{
    ibase_pal_t *pal = env->pal;
    wa->owner_pal=pal;
    wa->rec_cache = (xb_val *)pal_owned_alloc(pal,&wa->owned,
        (uint32_t)sizeof(xb_val) * (uint32_t)(wa->nfields > 0 ? wa->nfields : 1));
    wa->rec_bytes = (char *)pal_owned_alloc(pal,&wa->owned, reclen > 0 ? (uint32_t)reclen : 1u);
    wa->memo_buf  = (char *)pal_owned_alloc(pal,&wa->owned, WA_MEMO_BUF_CAP);
    wa->memo_text = (wa_memo_text *)pal_owned_alloc(pal,&wa->owned,
        (uint32_t)sizeof(wa_memo_text) * (uint32_t)(wa->nfields > 0 ? wa->nfields : 1));
    if (!wa->rec_cache || !wa->rec_bytes || !wa->memo_buf || !wa->memo_text)
        return -WA_ERR_NOMEM;
    wa->memo_owned = (void *)0;
    rt_memset(wa->memo_text, 0, (uint32_t)sizeof(wa_memo_text) * (uint32_t)(wa->nfields > 0 ? wa->nfields : 1));
    wa->rec_bytes_len = (uint32_t)reclen;
    wa->memo_buf_cap  = WA_MEMO_BUF_CAP;
    wa->cache_recno   = 0u;
    return WA_OK;
}

int wa_adopt_table(wa_env *env, int area, dbf_table *tbl, dbt_file *memo,
                   const char *alias, const char *name,
                   ndx_index *const *idx, int nidx)
{
    work_area *wa;
    int i, rc;

    if (!env || area < 1 || area > WA_NAREAS)
        return -WA_ERR_BAD_AREA;
    if (!tbl)
        return -WA_ERR_IO;
    if (nidx < 0 || nidx > NDX_PER_AREA)
        return -WA_ERR_TOO_MANY;

    wa = &env->area[area - 1];
    if (wa->open)
        return -WA_ERR_OCCUPIED;       /* caller must CLOSE first (fail loud) */

    /* Adopt the codec handles directly (the area takes ownership). */
    IBASE_RETAIN(tbl); IBASE_RETAIN(memo);
    wa->tbl     = tbl;
    wa->memo    = memo;
    wa->nrec    = dbf_nrec(tbl);
    wa->nfields = (int)dbf_nfields(tbl);

    rc = wa_alloc_caches(env, wa, dbf_record_length(tbl));
    if (rc != WA_OK) {
        /* On failure the caller still owns the handles -- detach + fail loud. */
        pal_owned_free(env->pal,&wa->owned);
        wa->memo_text = (wa_memo_text *)0;
        wa->tbl  = (dbf_table *)0;
        wa->memo = (dbt_file *)0;
        wa->nrec = 0u;
        wa->nfields = 0;
        return rc;
    }

    /* Attach the indexes (the first becomes master order 1, the dBASE rule). */
    wa->nidx = 0;
    if (idx && nidx > 0) {
        for (i = 0; i < nidx; i++) {
            IBASE_RETAIN(idx[i]);
            wa->idx[i] = idx[i];
            wa->nidx = i + 1;
        }
        wa->master = 1;
    } else {
        wa->master = 0;
    }

    /* Alias: explicit, else derived from the file name (or empty). */
    if (alias && alias[0] != '\0') {
        uint32_t k = 0;
        while (alias[k] != '\0' && k < (uint32_t)(WA_ALIAS_CAP - 1)) {
            wa->alias[k] = up1(alias[k]);
            k++;
        }
        wa->alias[k] = '\0';
    } else if (name && name[0] != '\0') {
        derive_alias(wa->alias, WA_ALIAS_CAP, name);
    } else {
        wa->alias[0] = '\0';
    }

    /* Cursor: RECNO=1 (the S5.1 contract); empty table => EOF. */
    wa->recno = 1u;
    wa->bof   = 0;
    wa->eof   = (wa->nrec == 0u) ? 1 : 0;
    wa->eof_recno=0;wa->physical_empty=0;
    wa->found = 0;
    wa->open  = 1;

    return WA_OK;
}

int wa_refresh(wa_env *env, int area, uint32_t keep_recno)
{
    work_area *wa;

    if (!env || area < 1 || area > WA_NAREAS)
        return WA_OK;                  /* silently ignore: closed/out-of-range */
    wa = &env->area[area - 1];
    if (!wa->open)
        return WA_OK;

    /* Re-read the (possibly changed) record count from the table. */
    wa->nrec = dbf_nrec(wa->tbl);

    /* Drop the decoded-record cache so the next resolve re-reads new bytes. */
    wa->cache_recno = 0u;

    if (wa->nrec == 0u) {
        wa->eof_recno=0;wa->physical_empty=0;
        wa->recno = 1u;
        wa->eof   = 1;
        wa->bof   = 0;
        return WA_OK;
    }

    /* Clamp the cursor: keep_recno (or the current recno when 0) into [1,nrec]. */
    {
        uint32_t target = (keep_recno != 0u) ? keep_recno : wa->recno;
        if (target < 1u)      target = 1u;
        if (target > wa->nrec) target = wa->nrec;
        wa->recno = target;
        wa->eof   = 0;
        wa->eof_recno=0;wa->physical_empty=0;
        wa->bof   = 0;
    }
    return WA_OK;
}

int wa_close(wa_env *env, int area)
{
    work_area *wa;
    int i;
    if (!env || area < 1 || area > WA_NAREAS)
        return -WA_ERR_BAD_AREA;
    wa = &env->area[area - 1];
    wa->format[0] = '\0';
    if (!wa->open)
        return WA_OK;                  /* CLOSE on a closed area is harmless */

    close_handles(wa);
    wa->open = 0;
    wa->ext_default = 0;
    wa->nidx = 0;
    wa->master = 0;
    wa->recno = 0u;
    wa->nrec = 0u;
    wa->eof = 0;
    wa->eof_recno=0;wa->physical_empty=0;
    wa->bof = 0;
    wa->found = 0;
    wa->nfields = 0;
    rt_memset(wa->fields, 0, sizeof wa->fields);
    wa->alias[0] = '\0';
    wa->filter[0] = '\0';
    pal_owned_free(env->pal, &wa->filter_owned);
    wa->filter_spill = 0;
    wa->filter_capacity = 0;
    wa->relation[0] = '\0';
    wa->relation_child = 0;
    for (i = 0; i < WA_NAREAS; i++)
        if (env->area[i].relation_child == area) {
            env->area[i].relation_child = 0;
            env->area[i].relation[0] = '\0';
        }
    wa->cache_recno = 0u;
    wa->rec_cache = (xb_val *)0;
    wa->rec_bytes = (char *)0;
    wa->rec_bytes_len = 0u;
    wa->memo_buf = (char *)0;
    wa->memo_buf_cap = 0u;
    return WA_OK;
}

int wa_close_all(wa_env *env)
{
    int a;
    if (!env)
        return -WA_ERR_BAD_AREA;
    for (a = 1; a <= WA_NAREAS; a++)
        (void)wa_close(env, a);
    return WA_OK;
}

int wa_select(wa_env *env, int area)
{
    if (!env || area < 1 || area > WA_NAREAS)
        return -WA_ERR_BAD_AREA;
    env->cur = area - 1;
    return WA_OK;
}

int wa_alias_taken(const wa_env *env, int area, const char *alias)
{
    for (int a = 1; a <= WA_NAREAS; a++)
        if (a != area && env->area[a - 1].open && ci_eq(env->area[a - 1].alias, alias))
            return 1;
    return alias_letter_area(alias) >= 1;
}

int wa_select_alias(wa_env *env, const char *alias)
{
    int a, letter;
    if (!env || !alias)
        return -WA_ERR_BAD_AREA;

    /* 1) match an explicit alias on an open area. */
    for (a = 0; a < WA_NAREAS; a++) {
        if (env->area[a].open && ci_eq(env->area[a].alias, alias)) {
            env->cur = a;
            return WA_OK;
        }
    }
    /* III+ SELECT accepts A..J as area numbers even before USE. */
    letter = alias_letter_area(alias);
    if (letter >= 1 && letter <= WA_NAREAS) return wa_select(env, letter);
    return -WA_ERR_NO_ALIAS;
}

int wa_set_order(wa_env *env, int area, int order)
{
    work_area *wa;
    if (!env || area < 1 || area > WA_NAREAS)
        return -WA_ERR_BAD_AREA;
    wa = &env->area[area - 1];
    if (!wa->open)
        return -WA_ERR_EMPTY;
    if (order < 0 || order > wa->nidx)
        return -WA_ERR_BAD_ORDER;
    wa->master = order;
    return WA_OK;
}

int wa_goto(wa_env *env, int area, uint32_t recno)
{
    work_area *wa;
    int rc;
    if (!env || area < 1 || area > WA_NAREAS)
        return -WA_ERR_BAD_AREA;
    wa = &env->area[area - 1];
    if (!wa->open)
        return -WA_ERR_EMPTY;
    if (recno < 1u || recno > wa->nrec)
        return -DBF_ERR_BAD_RECNO;     /* fail loud; cursor unchanged */
    wa->recno = recno;
    wa->eof = 0;
    wa->eof_recno=0;wa->physical_empty=0;
    wa->bof = 0;
    wa->cache_recno = 0u;              /* invalidate cache; next resolve re-reads */
    rc = wa_touch_record(wa);
    if(rc==-DBF_ERR_BAD_RECNO){wa->eof=1;wa->eof_recno=recno;}
    if (!rc && wa->relation_child)
        rc = wa_relation_follow(env, area, &env->view_error);
    return rc;
}

/* ===================================================================== */
/* The RESOLVE GLUE                                                        */
/* ===================================================================== */

int wa_find_field(const wa_env *env, const char *name, uint16_t len, int *area, int *field)
{
    int a = env->cur;

    /* A qualified field can be resolved without selecting its work area. */
    for (uint16_t j = 0; j + 1 < len; ++j) {
        if (name[j] != '-' || name[j + 1] != '>') continue;
        char alias[WA_ALIAS_CAP];
        uint16_t n = j;
        while (n && (name[n - 1] == ' ' || name[n - 1] == '\t')) --n;
        if (!n || n >= sizeof alias) return 1;
        for (uint16_t k = 0; k < n; ++k) alias[k] = up1(name[k]);
        alias[n] = 0;
        for (a = 0; a < WA_NAREAS; ++a)
            if (env->area[a].open && ci_eq(env->area[a].alias, alias)) break;
        if (a == WA_NAREAS) {
            a = alias_letter_area(alias) - 1;
            if (a < 0 || a >= WA_NAREAS) return 1;
        }
        j += 2;
        while (j < len && (name[j] == ' ' || name[j] == '\t')) ++j;
        name += j;
        len = (uint16_t)(len - j);
        break;
    }
    const work_area *wa = &env->area[a];
    if (!wa->open) return 1;
    for (int i = 0; i < wa->nfields; ++i) {
        if (ci_eq_n(dbf_field(wa->tbl, i)->name, name, len)) {
            *field = i;
            *area = a + 1;
            return 0;
        }
    }
    return 1;
}

int wa_field_in_list(const wa_env *env, int area, int field)
{
    return wa_is_open(env, area) && field >= 0 && field < env->area[area - 1].nfields &&
           (env->area[area - 1].fields[field / 8] & (1u << (field % 8)));
}

int wa_fields_enabled(const wa_env *env)
{
    return env->fields_on && !env->fields_bypass;
}

int wa_field_visible(const wa_env *env, int area, int field)
{
    return !wa_fields_enabled(env) || wa_field_in_list(env, area, field);
}

int wa_bypass_fields(wa_env *env, int bypass)
{
    int old = env->fields_bypass;
    env->fields_bypass = (uint8_t)bypass;
    return old;
}

void wa_fields_on(wa_env *env, int on)
{
    env->fields_on = (uint8_t)on;
}

void wa_clear_fields(wa_env *env)
{
    for (int a = 0; a < WA_NAREAS; ++a)
        rt_memset(env->area[a].fields, 0, sizeof env->area[a].fields);
    wa_fields_on(env, 0);
}

int wa_set_fields(wa_env *env, const char *list)
{
    uint8_t fields[WA_NAREAS][DBF_MAX_FIELDS / 8] = {{0}};
    int a = env->cur;
    if (!env->area[a].open) return 17;
    if (!*list || rt_kw_word(list, "ALL\0", 0) == 0) {
        if (*list && rt_kw_index(list, "ALL\0") != 0) return 10;
        rt_memset(env->area[a].fields, *list ? 255 : 0, sizeof env->area[a].fields);
    } else {
        do {
            char name[WA_ALIAS_CAP + 16];
            int area, field;
            while (*list == ' ' || *list == '\t') ++list;
            int n = rt_copy_expr(&list, name, sizeof name - 1);
            if (n <= 0) return 10;
            if (wa_find_field(env, name, (uint16_t)n, &area, &field)) return 12;
            fields[area - 1][field / 8] |= (uint8_t)(1u << (field % 8));
            if (!*list) break;
            ++list;
        } while (1);
        for (int i = 0; i < WA_NAREAS; ++i)
            for (unsigned j = 0; j < sizeof fields[i]; ++j)
                env->area[i].fields[j] |= fields[i][j];
    }
    wa_fields_on(env, 1);
    return 0;
}

int wa_next_field(const wa_env *env, int *area, int *field)
{
    while (wa_is_open(env, *area)) {
        const work_area *wa = &env->area[*area - 1];
        while (++*field < wa->nfields) {
            if (wa_field_visible(env, *area, *field)) return 1;
        }
        if (!wa_fields_enabled(env)) break;
        *area = wa->relation_child;
        *field = -1;
    }
    return 0;
}

int wa_resolve(void *user, const char *name, uint16_t len, xb_val *out)
{
    wa_env *env = (wa_env *)user;
    int area, found, rc;
    work_area *wa;

    if (!env || !out || wa_find_field(env, name, len, &area, &found) ||
        !wa_field_visible(env, area, found)) return 1;
    wa = &env->area[area - 1];

    /* blank-at-EOF: an empty table (or EOF) yields the field's blank value. */
    if (!wa->format_source && (wa->nrec == 0u || wa->eof) && !wa->physical_empty) {
        const dbf_field_t *f = dbf_field(wa->tbl, found);
        char t = f ? f->type : 'C';
        switch (t) {
        case 'N': *out = xb_n(0.0);                break;
        case 'L': *out = xb_l(0);                  break;
        case 'D': *out = xb_d(0.0);                break;  /* blank date (value.h xb_date_blank) */
        case 'M': *out = xb_m(wa->memo_buf, 0u);   break;  /* empty memo */
        case 'C':
        default:
            /* The phantom record is blank: a character field keeps its
             * declared width in spaces at EOF (real III+ base-caps/
             * initech-ikb7j, r5-probes/wide 'WREL BBB     ') and where an
             * old index points at a removed physical record (C21). */
            if(f && wa->rec_bytes && f->field_len<=wa->rec_bytes_len){
                rt_memset(wa->rec_bytes,' ',f->field_len);wa->cache_recno=0;
                *out=xb_c(wa->rec_bytes,f->field_len);
            }else *out = xb_c(wa->rec_bytes, 0u);
            break;
        }
        return 0;
    }

    /* ensure the current record is in the stable cache. */
    rc = wa_touch_record(wa);
    if (rc != WA_OK)
        return 1;                      /* I/O / decode failure -> unbound */

    /* a memo field resolves THROUGH the .dbt. */
    {
        const dbf_field_t *f = dbf_field(wa->tbl, found);
        if (f && f->type == 'M') {
            xb_val *raw = &wa->rec_cache[found];   /* XB_M raw 10-byte ptr, or XB_U */
            uint32_t block;
            uint8_t *mbuf = (uint8_t *)0;
            uint32_t mlen = 0u;

            if (raw->t != XB_M || raw->u.c.len == 0u || !wa->memo) {
                *out = xb_m(wa->memo_buf, 0u);     /* no memo for this record */
                return 0;
            }
            block = (uint32_t)dec_parse(raw->u.c.p, (int)raw->u.c.len);
            if (block == 0u) {
                *out = xb_m(wa->memo_buf, 0u);     /* block 0 = no memo */
                return 0;
            }
            /* Read each memo once per record; the text lives, like the
             * record's C bytes, until the record cache reloads. */
            if (wa->memo_text && wa->memo_text[found].block == block) {
                *out = xb_m(wa->memo_text[found].p, wa->memo_text[found].len);
                return 0;
            }
            rc = dbt_read_into(wa->memo, block, &wa->memo_owned, &mbuf, &mlen);
            if (rc != DBT_OK) {
                *out = xb_m(wa->memo_buf, 0u);     /* unreadable memo -> empty */
                return 0;
            }
            /* C17: the text is whole on the record's owner chain.
             * Copying through a 2048-byte area buffer silently lost text. */
            if(mlen>UINT16_MAX)return 1; /* cannot represent this value */
            if (wa->memo_text) {
                wa->memo_text[found].block = block;
                wa->memo_text[found].p = (const char *)mbuf;
                wa->memo_text[found].len = (uint16_t)mlen;
            }
            *out = xb_m((const char *)mbuf, (uint16_t)mlen);
            return 0;
        }
    }

    /* plain field: return the cached xb_val (C/N/D/L). */
    *out = wa->rec_cache[found];
    /* SF-alias: expression output retains the numeric field descriptor's
     * width/places, just as LIST does (Using III+ U5-15/U5-144). */
    if(out->t==XB_N) {
        const dbf_field_t *f=dbf_field(wa->tbl,found);
        out->num_width=f->field_len;out->num_dec=f->dec_count;
    }
    return 0;
}

/* ===================================================================== */
/* The DB-CURSOR vtable (eval.h xb_dbcursor) -- S3.6b decoupling           */
/*                                                                         */
/* These functions answer the database built-ins (RECNO/RECCOUNT/EOF/BOF/  */
/* FOUND/DELETED/FIELD/DBF/FILE) about the SELECTED area, reading wa state  */
/* directly here in workarea.c. fn_builtins.c calls them ONLY through the   */
/* ctx->dbcur vtable pointer, so it never references a wa_* symbol -- the   */
/* decoupling the S3.6b design requires. `u` is the wa_env*.               */
/*                                                                         */
/* SELECTED-AREA semantics: every slot operates on env->cur (the active    */
/* area), matching system-and-database-functions.md sec 1 ("All ... operate */
/* on the currently SELECTed (active) work area"). A closed selected area   */
/* yields the empty/zero values (RECNO/RECCOUNT 0, flags .F., names "").    */
/* The "no work area at all" case is fail-loud in fn_builtins.c via the     */
/* NULL ctx->dbcur check (XBEE_NO_DATABASE); here a closed-but-selected     */
/* area returns the empty values, also per the spec.                       */
/* ===================================================================== */

/* The currently selected area of env, or NULL if env is NULL / out of range. */
static work_area *wa_cur_area(wa_env *env)
{
    if (!env)
        return (work_area *)0;
    if (env->cur < 0 || env->cur >= WA_NAREAS)
        return (work_area *)0;
    return &env->area[env->cur];
}

static uint32_t wac_recno(void *u)
{
    work_area *wa = wa_cur_area((wa_env *)u);
    if (!wa || !wa->open)
        return 0u;                     /* no DBF open -> 0 (RECNO() empty value) */
    /* At EOF the cursor (wa->recno) is held at RECCOUNT()+1 by nav (S5.2); on a
     * fresh non-empty USE it is 1; on an empty file RECNO()==1 (eof set, recno=1).
     * We return the cursor verbatim -- nav owns the RECCOUNT+1-at-EOF invariant.
     * Defensive: if eof and the cursor was not advanced past the end, normalize
     * to RECCOUNT()+1 so RECNO() honors the documented EOF rule regardless of how
     * the area reached EOF (system-and-database-functions.md RECNO()). */
    if (wa->eof)
        return wa->eof_recno?wa->eof_recno:wa->nrec + 1u;
    return wa->recno;
}

static uint32_t wac_reccount(void *u)
{
    work_area *wa = wa_cur_area((wa_env *)u);
    if (!wa || !wa->open)
        return 0u;                     /* empty/none -> 0 (RECCOUNT()) */
    return wa->nrec;                   /* physical count; ignores FILTER/DELETED */
}

/* initech-gmt0: a physically empty table is at both ends at once. Real III+
 * (screen-mint data-d05-emptybof) shows BOF() and EOF() .T. with RECNO() 1
 * after ZAP, USE, GO TOP/BOTTOM, SKIP, PACK to nothing and INDEX; a table
 * whose records are only hidden by SET DELETED or a filter is not empty
 * (.F. .T.). */
static int wac_eof(void *u)
{
    work_area *wa = wa_cur_area((wa_env *)u);
    if (!wa || !wa->open)
        return 0;
    return (wa->eof || !wa->nrec) ? 1 : 0;
}

static int wac_bof(void *u)
{
    work_area *wa = wa_cur_area((wa_env *)u);
    if (!wa || !wa->open)
        return 0;
    return (wa->bof || !wa->nrec) ? 1 : 0;
}

static int wac_found(void *u)
{
    work_area *wa = wa_cur_area((wa_env *)u);
    if (!wa || !wa->open)
        return 0;
    return wa->found ? 1 : 0;          /* GATED: SEEK/LOCATE set this (S4.3/S5.4) */
}

static int wac_deleted(void *u)
{
    work_area *wa = wa_cur_area((wa_env *)u);
    if (!wa || !wa->open)
        return 0;
    /* On EOF / empty there is no current record -> .F. (DELETED() at EOF). */
    if (wa->nrec == 0u || wa->eof)
        return 0;
    /* Ensure the current record is cached so cache_deleted is fresh. */
    if (wa_touch_record(wa) != WA_OK)
        return 0;                      /* read failure -> .F. (no record) */
    return wa->cache_deleted ? 1 : 0;
}

static int wac_field_name(void *u, uint32_t i, char *buf, uint32_t cap)
{
    work_area *wa = wa_cur_area((wa_env *)u);
    const dbf_field_t *f;
    uint32_t n;
    if (!wa || !wa->open || cap == 0u)
        return -1;
    /* 1-based ordinal; valid 1..nfields (III+ caps at 128). Out of range -> -1
     * (FIELD() maps that to the null string). */
    if (i < 1u || i > (uint32_t)wa->nfields)
        return -1;
    f = dbf_field(wa->tbl, (int)(i - 1u));
    if (!f)
        return -1;
    /* The descriptor name is already UPPERCASE on disk (dBASE stores field names
     * upper-cased; FIELD() returns uppercase). Copy to first NUL, bounded by cap. */
    n = 0u;
    while (f->name[n] != '\0' && n < cap - 1u) {
        buf[n] = f->name[n];
        n++;
    }
    buf[n] = '\0';
    return (int)n;
}

static int wac_dbf_name(void *u, char *buf, uint32_t cap)
{
    wa_env *env = (wa_env *)u;
    work_area *wa = wa_cur_area(env);
    const char *name;
    uint32_t n = 0u, len, i;
    int drive;
    if (!wa || !wa->open || !wa->tbl || cap < 8u)
        return -1;                     /* no table open -> "" (DBF()) */
    /* Real III+ forms-f22h (see fn_dbf): drive unless typed, the name as
     * typed, ".dbf" when USE supplied the extension itself. */
    name = dbf_name(wa->tbl);
    len = rt_strlen(name);
    if (wa->ext_default && len >= 4u) len -= 4u;
    drive = (env->pal && env->pal->curdrive) ? env->pal->curdrive(env->pal) : -1;
    if (!(len >= 2u && name[1] == ':') && drive >= 'A' && drive <= 'Z') {
        buf[n++] = (char)drive; buf[n++] = ':';
    }
    for (i = 0u; i < len && n < cap - 5u; i++) buf[n++] = name[i];
    if (wa->ext_default) { rt_memcpy(buf + n, ".dbf", 4u); n += 4u; }
    buf[n] = '\0';
    return (int)n;
}

/* wa_note_default_ext: USE named the table without an extension and
 * appended ".DBF" itself; DBF() then shows ".dbf" (forms-f22h). */
void wa_note_default_ext(wa_env *env, int area, int defaulted)
{
    if (!env || area < 1 || area > WA_NAREAS || !env->area[area - 1].open)
        return;
    env->area[area - 1].ext_default = defaulted ? 1 : 0;
}

int wa_default_ext(const wa_env *env, int area)
{
    return wa_is_open(env, area) && env->area[area - 1].ext_default;
}

static int wac_file_exists(void *u, const char *name)
{
    wa_env *env = (wa_env *)u;
    ibase_pal_t *pal;
    pal_fd fd;
    if (!env || !name)
        return 0;
    pal = env->pal;
    if (!pal)
        return 0;
    /* FILE() tests existence via the PAL only (CLAUDE.md, The constitution: no direct OS access).
     * Open read-only; success => exists; close immediately. The engine never
     * issues int 0x21 -- pal_dos.c maps this to INT 21h AH=3Dh on the
     * artifact, pal_host.c to fopen on the host. */
    fd = pal->open(pal, name, PAL_RD);
    if (fd < 0)
        return 0;
    (void)pal->close(pal, fd);
    return 1;
}

/* LUPDATE() reads the DBF header's last-update date; a closed area is blank.
 * Ref: HELP.DBS @DATA FUNC 2 line 1233 and dbf.h header date accessors. */
static double wac_last_update(void *u)
{
    wa_env *env = (wa_env *)u;
    dbf_table *tbl = env ? wa_table(env, wa_selected(env)) : 0;
    uint8_t y, m, d;
    if (!tbl) return 0.0;
    y = dbf_year(tbl);
    m = dbf_month(tbl);
    d = dbf_day(tbl);
    if (m < 1u || m > 12u || d < 1u || d > 31u) return 0.0;
    return (double)jdn_from_ymd(1900 + (int)y, (int)m, (int)d);
}

/* Ref: HELP.DBS 1234-1236: name in the selected area's ordered index list.
 * GOLD.OUT pins the default extension .ndx after INDEX ON ... TO T1.
 * Preserve supplied extension spelling; the parser records defaulting, so
 * display never guesses provenance from the letters in a filename. */
static int wac_index_name(void *u, int slot, char *buf, uint32_t cap)
{
    work_area *wa = wa_cur_area((wa_env *)u);
    ndx_index *idx;
    const char *name;
    uint32_t n;
    if (!wa || !wa->open || slot < 1 || slot > wa->nidx || !buf || !cap)
        return -1;
    idx = wa->idx[slot - 1];
    name = ndx_display_name(idx);
    n = rt_strlen(name);
    if (n >= cap) return -1;
    rt_memcpy(buf, name, n + 1u);
    if (ndx_name_defaulted(idx) && n >= 4u)
        rt_memcpy(buf + n - 4u, ".ndx", 4u);
    return (int)n;
}

/* The single shared vtable instance (const; one per process). wa_bind_ctx points
 * ctx->dbcur at this and ctx->dbcur_user at the env. */
static const xb_dbcursor wa_dbcursor_vtable = {
    wac_recno,
    wac_reccount,
    wac_eof,
    wac_bof,
    wac_found,
    wac_deleted,
    wac_field_name,
    wac_dbf_name,
    wac_file_exists,
    wac_last_update,
    wac_index_name
};

static uint32_t wac_record_size(void *user)
{
    wa_env *env=user;
    dbf_table *tbl=wa_table(env,wa_selected(env));
    return tbl?dbf_record_length(tbl):0;
}

void wa_bind_ctx(wa_env *env, xb_ctx *ctx)
{
    if (!ctx)
        return;
    ibase_bind_resolver(ctx,wa_resolve,env);
    /* Wire the DB-cursor hook so RECNO/EOF/FIELD/DBF/... resolve against the
     * selected area (S3.6b). fn_builtins.c reaches these ONLY through the vtable;
     * NULL dbcur (a pure-expression ctx with no env) makes them fail loud. */
    ibase_bind_cursor(ctx,&wa_dbcursor_vtable,env);
    ctx->record_size = wac_record_size;
}

/* ===================================================================== */
/* Accessors                                                              */
/* ===================================================================== */

int wa_selected(const wa_env *env)
{
    if (!env)
        return 0;
    return env->cur + 1;               /* 0-based -> 1-based */
}

int wa_is_open(const wa_env *env, int area)
{
    if (!env || area < 1 || area > WA_NAREAS)
        return 0;
    return env->area[area - 1].open;
}

uint32_t wa_recno(const wa_env *env, int area)
{
    if (!env || area < 1 || area > WA_NAREAS || !env->area[area - 1].open)
        return 0u;
    return env->area[area - 1].recno;
}

uint32_t wa_nrec(const wa_env *env, int area)
{
    if (!env || area < 1 || area > WA_NAREAS || !env->area[area - 1].open)
        return 0u;
    return env->area[area - 1].nrec;
}

int wa_eof(const wa_env *env, int area)
{
    if (!env || area < 1 || area > WA_NAREAS || !env->area[area - 1].open)
        return 0;
    return env->area[area - 1].eof || !env->area[area - 1].nrec;
}

int wa_bof(const wa_env *env, int area)
{
    if (!env || area < 1 || area > WA_NAREAS || !env->area[area - 1].open)
        return 0;
    return env->area[area - 1].bof || !env->area[area - 1].nrec;
}

void wa_nav_set_eof(wa_env *env, int area, int val)
{
    if (!env || area < 1 || area > WA_NAREAS || !env->area[area - 1].open)
        return;
    env->area[area - 1].eof = val ? 1 : 0;
    env->area[area - 1].eof_recno=0;
    if (val && env->area[area - 1].relation_child)
        (void)wa_relation_follow(env, area, &env->view_error);
}

void wa_nav_missing(wa_env *env,int area,uint32_t recno)
{
    work_area *wa;
    if(!env || area<1 || area>WA_NAREAS)return;
    wa=&env->area[area-1];
    if(!wa->open || !recno)return;
    wa->recno=recno;wa->eof=1;wa->bof=0;wa->cache_recno=0;
    wa->eof_recno=recno;
    if (wa->relation_child)
        (void)wa_relation_follow(env, area, &env->view_error);
}
uint32_t wa_missing_recno(const wa_env *env,int area)
{
    return wa_is_open(env,area)?env->area[area-1].eof_recno:0;
}
int wa_peek_empty(wa_env *env,int area)
{
    work_area *wa;
    if(!wa_is_open(env,area))return -WA_ERR_EMPTY;
    wa=&env->area[area-1];
    if(wa->nrec)return WA_OK;
    wa->physical_empty=1;wa->cache_recno=0;
    if(wa_touch_record(wa)){wa->physical_empty=0;wa->cache_recno=0;}
    return WA_OK;
}

int wa_found(const wa_env *env, int area)
{
    if (!env || area < 1 || area > WA_NAREAS || !env->area[area - 1].open)
        return 0;
    return env->area[area - 1].found;
}

void wa_set_found(wa_env *env, int area, int val)
{
    if (!env || area < 1 || area > WA_NAREAS || !env->area[area - 1].open)
        return;
    env->area[area - 1].found = val ? 1 : 0;
}

void wa_nav_set_bof(wa_env *env, int area, int val)
{
    if (!env || area < 1 || area > WA_NAREAS || !env->area[area - 1].open)
        return;
    env->area[area - 1].bof = val ? 1 : 0;
}

const char *wa_alias(const wa_env *env, int area)
{
    if (!env || area < 1 || area > WA_NAREAS || !env->area[area - 1].open)
        return "";
    return env->area[area - 1].alias;
}

int wa_master_order(const wa_env *env, int area)
{
    if (!env || area < 1 || area > WA_NAREAS || !env->area[area - 1].open)
        return 0;
    return env->area[area - 1].master;
}

int wa_index_count(const wa_env *env, int area)
{
    if (!env || area < 1 || area > WA_NAREAS || !env->area[area - 1].open)
        return 0;
    return env->area[area - 1].nidx;
}

dbf_table *wa_table(const wa_env *env, int area)
{
    if (!env || area < 1 || area > WA_NAREAS || !env->area[area - 1].open)
        return (dbf_table *)0;
    return env->area[area - 1].tbl;
}

dbt_file *wa_memo(const wa_env *env, int area)
{
    if (!env || area < 1 || area > WA_NAREAS || !env->area[area - 1].open)
        return (dbt_file *)0;
    return env->area[area - 1].memo;
}

ndx_index *wa_index(const wa_env *env, int area, int i)
{
    const work_area *wa;
    if (!env || area < 1 || area > WA_NAREAS || !env->area[area - 1].open)
        return (ndx_index *)0;
    wa = &env->area[area - 1];
    if (i < 0 || i >= wa->nidx)
        return (ndx_index *)0;
    return wa->idx[i];
}

/* Ref: Using III+ U5-53 (CLOSE INDEX). Keep the DBF handle and cursor
 * when releasing index ownership; the caller resets navigation caches. */
void wa_close_indexes(wa_env *env, int area)
{
    work_area *wa;
    int k;
    if (!env || area < 1 || area > WA_NAREAS) return;
    wa = &env->area[area-1];
    for (k=wa->nidx-1;k>=0;k--) {
        if (wa->idx[k]) (void)ndx_close(wa->idx[k]);
        wa->idx[k]=(ndx_index *)0;
    }
    wa->nidx=0;wa->master=0;
}

/* INDEX ON opens its result for navigation (Using III+ U5-131/132).
 * Ownership transfers only on success; caches follow the new master. */
int wa_attach_index(wa_env *env,int area,ndx_index *ix)
{
    work_area *wa;
    if(!env || area<1 || area>WA_NAREAS || !ix) return -WA_ERR_BAD_ORDER;
    wa=&env->area[area-1];
    if(wa->nidx>=NDX_PER_AREA) return -WA_ERR_BAD_ORDER;
    IBASE_RETAIN(ix);
    wa->idx[wa->nidx++]=ix;wa->master=wa->nidx;
    return WA_OK;
}

/* Genuine III+ forms-fix-index-match: an open file is refused before its
 * key is checked. An incompatible expression or malformed NDX is #19. */
int wa_open_index(xb_interp *ip, const char *name, const char *display, int defaulted)
{
    wa_env *env = xb_interp_env(ip);
    int area = wa_selected(env), ec = 0, rc, bypass;
    work_area *wa = &env->area[area - 1];
    uint32_t recno = wa->recno;
    int eof = wa->eof;
    ndx_index *ix;
    xb_val key;
    if (wa_output_is_open(env, name)) return 3;
    rc = ndx_open_rw(xb_interp_pal(ip), name, &ix);
    if (rc != NDX_OK)
        return rc == -NDX_ERR_NOENT ? 1 : rc == -NDX_ERR_OOM ? 43 : rc == -NDX_ERR_IO ? 29 : 19;

    /* III+ checks the key against a physical record even when SET INDEX
     * starts at EOF (forms-fix-index-expr-eof). Keep the original cursor
     * until the whole file list has been opened. */
    if (eof && wa->nrec) {
        wa->eof = 0;
        if (recno > wa->nrec) wa->recno = 1u;
    }
    bypass = wa_bypass_fields(env, 1);
    rc = xb_interp_eval(ip, ndx_key_expr(ix), &key, 0);
    wa_bypass_fields(env, bypass);
    wa->recno = recno;
    wa->eof = eof;
    if (rc || (ndx_key_type(ix) == 0 ? key.t != XB_C : key.t != XB_N && key.t != XB_D)) ec = 19;
    else {
        ndx_set_name_defaulted(ix, defaulted);
        if (ndx_set_display_name(ix, display) != NDX_OK) ec = 114;
        else if (wa_attach_index(env, area, ix) != WA_OK) ec = 28;
    }
    if (ec) ndx_close(ix);
    return ec;
}

/* III+ forms-fix-index-replace: INDEX ON leaves only the new master.
 * Keep the old handles until the replacement has been read and positioned. */
int wa_replace_indexes(wa_env *env, int area, ndx_index *ix)
{
    ndx_index *previous[NDX_PER_AREA];
    if (!wa_is_open(env, area) || !ix) return -WA_ERR_BAD_ORDER;
    work_area *wa = &env->area[area - 1];
    int count = wa->nidx, master = wa->master, rc;

    rt_memcpy(previous, wa->idx, count * sizeof(*previous));
    wa->idx[0] = ix;
    wa->nidx = wa->master = 1;
    wa_nav_reset(area);
    rc = wa_nav_index_top(env, area);
    if (rc) {
        wa->idx[0] = 0;
        rt_memcpy(wa->idx, previous, count * sizeof(*previous));
        wa->nidx = count;
        wa->master = master;
        wa_nav_reset(area);
        return rc;
    }
    IBASE_RETAIN(ix);
    for (int i = count - 1; i >= 0; i--) {
        (void)ndx_close(previous[i]);
        if (i) wa->idx[i] = 0;
    }
    return WA_OK;
}

int wa_get_deleted(const wa_env *env) { return env?env->deleted_on:0; }

/* ===================================================================== */
/* Interpreter handle (interp.h)                                          */
/* ===================================================================== */

xb_interp *xb_interp_make(ibase_pal_t *pal)
{
    ibase_ovl_validate_pal(pal);
    xb_interp *ip;
    void *mark;
    uint8_t yy = 0, mm = 1, dd = 1;

    if (!pal)
        return (xb_interp *)0;

    /* Take an arena mark up front so xb_interp_free can unwind everything. */
    mark = pal->alloc(pal, 0u);        /* a zero-byte alloc returns the bump ptr */

    ip = (xb_interp *)pal->alloc(pal, (uint32_t)sizeof(*ip));
    if (!ip)
        return (xb_interp *)0;
    ip->pal  = pal;
    ip->mark = mark;
    ip->teardown = (void (*)(xb_interp *))0;

    ip->env = wa_env_make(pal);
    if (!ip->env)
        return (xb_interp *)0;

    ip->env->interp = ip;
    ip->scratch = (char *)pal->alloc(pal, INTERP_SCRATCH_CAP);
    if (!ip->scratch)
        return (xb_interp *)0;

    /* Initialise the eval ctx: SET EXACT OFF (III+ default), scratch, today. */
    /* Ref: Using dBase III Plus.pdf U5-213; corpus specs/commands/
     * set-commands.md: DECIMALS defaults to 2.
     * A reused arena cannot inherit uninitialized display state, nor an
     * uninitialized on_error/message hook (CLAUDE.md, The constitution: a garbage call target). */
    rt_memset(&ip->ctx, 0, sizeof(ip->ctx));
    ip->ctx.set_heading = 1;
    ip->ctx.set_console = 1;
    ip->ctx.set_status = 0;
    ip->ctx.dot_command = 0;
    ip->ctx.set_decimals = 2;
    ip->ctx.set_exact    = 0;
    ip->ctx.error_number = 0;          /* Programming III+ N5-30: no trapped error */
    ip->ctx.deferred_error = 0;        /* NDX GOLD.OUT: raise after the statement */
    ip->ctx.set_century  = 0;          /* III+ default OFF (mint-results-003) */
    ip->ctx.set_date_fmt = XB_DATE_AMERICAN;  /* III+ default (mint-results-003) */
    ip->ctx.scratch      = ip->scratch;
    ip->ctx.scratch_cap  = INTERP_SCRATCH_CAP;
    ip->ctx.scratch_used = 0u;
    ip->ctx.file_pal     = pal;

    pal->today(pal, &yy, &mm, &dd);
    /* yy is years since 1900 (pal.h). DATE() re-reads the clock on each
     * call; this is the value before the first one. */
    ip->ctx.ctx_today = (double)jdn_from_ymd(1900 + (int)yy, (int)mm, (int)dd);

    /* Bind the resolve glue: field names resolve against the selected area. */
    wa_bind_ctx(ip->env, &ip->ctx);

    return ip;
}

void ibase_gets_clear(xb_interp *ip)
{
    xb_ctx *ctx;
    uint32_t i;
    if (!ip)
        return;
    ctx = &ip->ctx;
    for (i = 0; i < ctx->ngets; i++)
        if (ctx->gets[i].buf) ip->pal->release(ip->pal, ctx->gets[i].buf);
    if (ctx->gets) ip->pal->release(ip->pal, ctx->gets);
    ctx->gets = (xb_get *)0;
    ctx->ngets = 0;
    ctx->gets_cap = 0;
}

void xb_interp_free(xb_interp *ip)
{
    if (!ip)
        return;
    ibase_gets_clear(ip);
    (void)wa_close_all(ip->env);
    if (ip->teardown) ip->teardown(ip);
    /* unwind the arena to the mark taken at make (frees env + scratch + caches). */
    ip->pal->reset(ip->pal, ip->mark);
}

void xb_interp_set_teardown(xb_interp *ip, void (*fn)(xb_interp *))
{
    IBASE_RETAIN(fn);
    if (ip) ip->teardown = fn;
}

wa_env *xb_interp_env(xb_interp *ip)
{
    return ip ? ip->env : (wa_env *)0;
}

xb_ctx *xb_interp_ctx(xb_interp *ip)
{
    return ip ? &ip->ctx : (xb_ctx *)0;
}

ibase_pal_t *xb_interp_pal(xb_interp *ip)
{
    return ip ? ip->pal : (ibase_pal_t *)0;
}

/* Bounded pools for one expression (sized for S5.1..S5.8 expression shapes). */
#define INTERP_MAX_TOKS  128
#define INTERP_MAX_NODES 128

int xb_interp_eval_str(xb_interp *ip, const char *expr, uint32_t len,
                       xb_val *out, int *err_code)
{
    xb_token toks[INTERP_MAX_TOKS];
    xb_node  pool[INTERP_MAX_NODES];
    int ntok, root, rc, ec = 0;

    if (err_code)
        *err_code = 0;
    if (!ip || !expr || !out)
        return -INTERP_ERR_EVAL;

    ntok = xb_lex(expr, len, toks, (uint32_t)INTERP_MAX_TOKS, &ec);
    if (ntok < 0) {
        if (err_code) *err_code = ec;
        if (ec != XBLE_UNTERM_STR) return -INTERP_ERR_LEX;
        /* III+ meets the open quote only when it gets there: ? 5 "AB is #36
         * at the operand it does not expect (audit-captures/initech-nma0q). */
        for (ntok = 0; toks[ntok].type != XBT_ERROR; ntok++) { }
        (void)xb_parse(toks, (uint32_t)ntok + 1u, pool, (uint32_t)INTERP_MAX_NODES, &ec);
        if (ec != XBPE_TRAILING) return -INTERP_ERR_LEX;
        if (err_code) *err_code = ec;
        return -INTERP_ERR_PARSE;
    }

    root = xb_parse(toks, (uint32_t)ntok, pool, (uint32_t)INTERP_MAX_NODES, &ec);
    if (root < 0) {
        if (err_code) *err_code = ec;
        return -INTERP_ERR_PARSE;
    }

    rc = xb_eval(pool, root, &ip->ctx, out, &ec);
    if (rc != 0) {
        if (err_code) *err_code = ec;
        return -INTERP_ERR_EVAL;
    }
    return INTERP_OK;
}

/* The one command-level evaluator (query/mutate/flow/proc/report used five
 * private copies). An expression that does not lex or parse is reported with
 * the catalogue ordinal real dBASE III PLUS 1.1 raises for it, never with the
 * engine's stage code (which collided with catalogue ordinals 1..6: WL-0133
 * Friction 1). Real ON ERROR captures (SF-errors, real III+ 1.1):
 *   ? 1 ==  -> 10   ? 1 != 2 / ? 5 % 2 / ? 1 @ 2 -> 36   ? "abc -> 35
 *   ? (1    -> 8    ? 1 + / ? ) / ? () / X =      -> 10   ? 1 2   -> 36
 * Pool/buffer exhaustion is the evaluator's work area (#67). */
static const uint8_t g_lex_msg[7]   = {10, 10, 36, 36, 35, 36, 67};
static const uint8_t g_parse_msg[6] = {10, 10, 8, 67, 10, 36};
int xb_interp_eval(xb_interp *ip, const char *expr, xb_val *out, int *ec)
{
    int e = 0, rc = xb_interp_eval_str(ip, expr, rt_strlen(expr), out, &e);
    if (rc == -INTERP_ERR_LEX) e = g_lex_msg[(unsigned)e < 7u ? e : 0];
    else if (rc == -INTERP_ERR_PARSE) e = g_parse_msg[(unsigned)e < 6u ? e : 0];
    if (ec) *ec = e;
    return rc;
}

/* A FOR/WHILE/IF condition must be Logical: #37, never truthiness. */
int xb_interp_cond(xb_interp *ip, const char *expr, int *truth, int *ec)
{
    xb_val v;
    int rc = xb_interp_eval(ip, expr, &v, ec);
    if (rc != INTERP_OK) return rc;
    if (v.t != XB_L) { if (ec) *ec = XBEE_NOT_LOGICAL; return -INTERP_ERR_EVAL; }
    *truth = v.u.l ? 1 : 0;
    return INTERP_OK;
}

/* Shared visibility seam. Ref: Using dBase III Plus.pdf U5-229; U5-215.
 * Keep the expression text per area and parse in bounded interpreter stack pools
 * on each evaluation: no arena leak when a condition is changed repeatedly.
 * Predicate errors retain the real catalog ordinal, never become false.
 */
int wa_restore_filter(wa_env *env, int area, const char *text)
{
    work_area *wa = &env->area[area - 1];
    uint32_t size = rt_strlen(text) + 1;
    if (size <= sizeof wa->filter) {
        rt_memcpy(wa->filter, text, size);
        if (wa->filter_spill) wa->filter_spill[0] = 0;
        return 0;
    }
    if (size > wa->filter_capacity) {
        void *owned = 0;
        char *larger = pal_owned_alloc(env->pal, &owned, size);
        if (!larger) return -INTERP_ERR_NOMEM;
        pal_owned_free(env->pal, &wa->filter_owned);
        wa->filter_owned = owned;
        wa->filter_spill = larger;
        wa->filter_capacity = size;
    }
    rt_memcpy(wa->filter_spill, text, size);
    wa->filter[0] = 0;
    return 0;
}

int wa_set_filter(xb_interp *ip, int area, const char *text, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    xb_val v;
    uint32_t len = rt_strlen(text);
    int rc;
    if (!wa_is_open(env, area)) { if (ec) *ec=17; return -INTERP_ERR_EVAL; }
    if (len >= IBASE_QUERY_FILTER) { if (ec) *ec=10; return -INTERP_ERR_PARSE; }
    if (len) {
        int bypass = wa_bypass_fields(env, 1);
        rc = xb_interp_eval_str(ip, text, len, &v, ec);
        wa_bypass_fields(env, bypass);
        if (rc) return rc;
        if (v.t != XB_L) { if(ec) *ec=37; return -INTERP_ERR_EVAL; }
    }
    rc = wa_restore_filter(env, area, text);
    if (rc && ec) *ec = 43;
    return rc;
}
void wa_set_deleted(wa_env *env, int on) { env->deleted_on=on; }
int wa_include_deleted(wa_env *env, int on)
{
    int old=env->include_deleted;
    env->include_deleted=on;
    return old;
}
int wa_view_error(wa_env *env) { return env->view_error; }
void wa_clear_view_error(wa_env *env) { if(env) env->view_error=0; }
int wa_visible(wa_env *env, int area)
{
    work_area *wa=&env->area[area-1];
    xb_val v;
    int rc, ec=0, saved=env->cur;
    env->view_error=0;
    if (wa->eof || !wa->nrec) return 0;
    if (env->deleted_on && !env->include_deleted) {
        rc=wa_touch_record(wa);
        if(rc) { env->view_error=29; return rc; }
        if(wa->cache_deleted) return 0;
    }
    const char *filter = wa_filter_text(env, area);
    if (*filter) {
        int bypass = wa_bypass_fields(env, 1);
        env->cur=area-1;
        rc=xb_interp_eval_str(env->interp, filter, rt_strlen(filter), &v, &ec);
        env->cur=saved;
        wa_bypass_fields(env, bypass);
        if(rc || v.t!=XB_L) {
            env->view_error=ec ? ec : 37;
            return -INTERP_ERR_EVAL;
        }
        return v.u.l != 0;
    }
    return 1;
}
int wa_record_deleted(wa_env *env, int area)
{
    work_area *wa=&env->area[area-1];
    int rc=wa_touch_record(wa);
    return rc ? rc : wa->cache_deleted;
}

void wa_set_format_source(wa_env *env, int area, uint32_t recno)
{
    if(wa_is_open(env,area))env->area[area-1].format_source=recno;
}

uint32_t wa_format_source(const wa_env *env, int area)
{
    return wa_is_open(env,area)?env->area[area-1].format_source:0;
}

void wa_set_format(wa_env *env, int area, const char *name, int defaulted)
{
    work_area *wa=&env->area[area-1];
    uint32_t n=rt_strlen(name);
    if(n>=WA_FORMAT_CAP)n=WA_FORMAT_CAP-1u;
    rt_memcpy(wa->format,name,n);wa->format[n]=0;
    wa->format_ext=defaulted;
}
const char *wa_format(const wa_env *env, int area, int *defaulted)
{
    if(defaulted)*defaulted=env->area[area-1].format_ext;
    return env->area[area-1].format;
}

/* Ctrl-U followed by Esc in EDIT leaves the record buffer toggled until the
 * pointer moves (forms-edit-del u3). The table and its indexes stay intact. */
void wa_toggle_cached_delete(wa_env *env, int area)
{
    if(!wa_is_open(env,area))return;
    work_area *wa=&env->area[area-1];
    if(wa->nrec && !wa->eof && wa_touch_record(wa)==WA_OK)wa->cache_deleted=!wa->cache_deleted;
}

const char *wa_filter_text(const wa_env *env, int area)
{
    if (!wa_is_open(env, area)) return "";
    const work_area *wa = &env->area[area - 1];
    return wa->filter_spill && wa->filter_spill[0] ? wa->filter_spill : wa->filter;
}
const char *wa_relation_text(const wa_env *env, int area)
{
    return wa_is_open(env,area) ? env->area[area-1].relation : "";
}
int wa_relation_target(const wa_env *env, int area, unsigned *length)
{
    if (!wa_is_open(env, area)) return 0;
    const work_area *wa = &env->area[area - 1];
    *length = wa->relation_expr_len;
    return wa->relation_child;
}
/* HELP.DBS SET RELATION and the phase 4 III+ capture: seek the child
 * index on each move, or use a record number when it has no index. */
static int wa_relation_position(wa_env *env, int parent, int child,
                                const char *expr, uint32_t len, int *ec)
{
    xb_val key;
    uint32_t recno = 0;
    int found = 0, saved = env->cur, rc;
    int master = wa_master_order(env, child);
    ndx_index *ix = master ? wa_index(env, child, master - 1) : 0;

    env->cur = parent - 1;
    int bypass = wa_bypass_fields(env, 1);
    rc = xb_interp_eval_str(env->interp, expr, len, &key, ec);
    wa_bypass_fields(env, bypass);
    env->cur = saved;
    if (rc) return rc;
    if (!ix && key.t != XB_N) {
        *ec = 26;
        return -INTERP_ERR_EVAL;
    }
    if (!wa_eof(env, parent)) {
        if (ix) {
            if (ndx_seek(ix, &key, env->interp->ctx.set_exact, &recno, &found)) {
                *ec = 9;
                return -INTERP_ERR_EVAL;
            }
        } else if (key.u.n >= 1.0 && key.u.n <= wa_nrec(env, child)) {
            recno = (uint32_t)key.u.n;
            found = 1;
        }
    }
    wa_set_found(env, child, found);
    if (found) {
        rc = wa_nav_goto(env, child, recno);
        if (rc) {
            *ec = env->view_error ? env->view_error : 29;
            return rc;
        }
    } else {
        wa_nav_set_eof(env, child, 1);
    }
    return INTERP_OK;
}

static int wa_relation_follow(wa_env *env, int parent, int *ec)
{
    work_area *wa = &env->area[parent - 1];
    return wa_relation_position(env, parent, wa->relation_child,
                                wa->relation, wa->relation_expr_len, ec);
}

int wa_set_relation(wa_env *env, int area, const char *text, uint32_t expr_len,
                    const char *alias, int *ec)
{
    work_area *wa = &env->area[area - 1];
    int rc, child, next, saved = env->cur;
    uint32_t len = rt_strlen(text);

    if (!alias) {
        wa->relation_child = 0;
        wa->relation[0] = '\0';
        return INTERP_OK;
    }
    if (len >= sizeof(wa->relation)) {
        *ec = 18;
        return -INTERP_ERR_SYNTAX;
    }
    rc = wa_select_alias(env, alias);
    child = wa_selected(env);
    env->cur = saved;
    if (rc || !wa_is_open(env, child)) {
        *ec = 13;
        return -INTERP_ERR_EVAL;
    }
    for (next = child; next; next = env->area[next - 1].relation_child) {
        if (next == area) {
            *ec = 42;
            return -INTERP_ERR_EVAL;
        }
    }
    rc = wa_relation_position(env, area, child, text, expr_len, ec);
    if (rc) return rc;
    rt_memcpy(wa->relation, text, len + 1u);
    wa->relation_expr_len = expr_len;
    wa->relation_child = child;
    return INTERP_OK;
}

/* Using III+ U5-210/PDF 322: screen output off only in a program;
 * dot commands and error diagnostics remain visible. */
int xb_interp_console_visible(xb_interp *ip)
{
    return ip && (ip->ctx.dot_command || ip->ctx.set_console);
}
void xb_interp_output(xb_interp *ip,const char *s,uint32_t n)
{
    if(ip) ibase_ovl_validate_ctx(&ip->ctx);
    if(ip && ip->ctx.mirror_output && n)
        ip->ctx.mirror_output(ip->ctx.mirror_user,s,n);
    /* SET PRINT ON: console bytes also reach the raw LPT stream, even with
     * CONSOLE OFF. SET MARGIN: real III+ writes the margin spaces after every
     * LF (not CR, not FF, not at the start of a ?? line); PCOL excludes them
     * (set-mint/margin PRINTER.OUT). */
    if(ip && ip->ctx.set_print && n) {
        static const char sp[16]="                ";
        uint32_t i,from=0u,m;
        int failed = !ip->pal->printout;
        for(i=0u;i<n && !failed;i++) {
            if(s[i]!='\n') continue;
            failed = ip->pal->printout(ip->pal,s+from,i+1u-from);
            from=i+1u;
            for(m=ip->ctx.set_margin;m && !failed;) {
                uint32_t k=m>16u?16u:m;
                failed = ip->pal->printout(ip->pal,sp,k);
                m-=k;
            }
        }
        if(!failed && from<n) failed = ip->pal->printout(ip->pal,s+from,n-from);
        if (failed) {
            ip->ctx.set_print = 0;
            ip->ctx.deferred_error = 126;
        } else {
            rt_cursor_advance(&ip->ctx.printer_row,&ip->ctx.printer_col,s,n,0);
        }
    }
    if(!xb_interp_console_visible(ip)) return;
    /* system-and-database-functions.md ROW/COL: ? and ?? advance the screen.
     * Preserve buffered expression evaluation before moving the cursor. */
    if(ip) rt_cursor_advance(&ip->ctx.screen_row,&ip->ctx.screen_col,s,n,1);
    if(ip && ip->pal->conout && n) ip->pal->conout(ip->pal,s,n);
}


static void status_refresh(xb_interp *ip,int repaint)
{
    wa_env *env;dbf_table *tbl;int area;
    if(!ip || !ip->pal->status) return;
    env=ip->env;area=wa_selected(env);tbl=wa_table(env,area);
    /* Real III+ forms-susp suspended: the nested prompt reads Suspended. */
    int mode=!ip->ctx.dot_command?IBASE_STATUS_PROGRAM:
             ip->ctx.suspended?IBASE_STATUS_SUSPENDED:IBASE_STATUS_DOT;
    if(!ip->ctx.set_status)mode=IBASE_STATUS_OFF;
    else if(ip->ctx.assist)mode=IBASE_STATUS_ASSIST;
    /* At end of file the bar reads "Rec: EOF/n": a number past the count. */
    ip->pal->status(ip->pal,mode|repaint,tbl?dbf_name(tbl):"",
                    tbl&&wa_eof(env,area)?wa_nrec(env,area)+1u:wa_recno(env,area),
                    wa_nrec(env,area));
}
void ibase_status_refresh(xb_interp *ip)
{ status_refresh(ip,0); }
void ibase_status_repaint(xb_interp *ip)
{ status_refresh(ip,IBASE_STATUS_REPAINT); }

/* The phase 4 error captures place the question mark after the
 * offending command, and repeat the command on the following line. */
void xb_interp_show_command(xb_interp *ip, const char *line, uint32_t prompt_width)
{
    static const char spaces[] = "                ";
    uint32_t n = rt_strlen(line);
    uint32_t left = n + prompt_width;

    while (left) {
        uint32_t count = left > sizeof(spaces) - 1u ? sizeof(spaces) - 1u : left;
        xb_interp_output(ip, spaces, count);
        left -= count;
    }
    xb_interp_output(ip, "?\r\n", 3);
    xb_interp_output(ip, line, n);
    xb_interp_output(ip, "\r\n", 2);
}
const char ibase_function_keys[]="assist;\0list;\0dir;\0display structure;\0display status;\0display memory;\0display;\0append;\0edit;\0";
int ibase_get_read_key(ibase_pal_t *pal)
{
    int32_t c;
    if(!pal||!pal->conin_char)return -1;
    c=pal->conin_char(pal);
    if(c<0)return -1;
    if(c==0) { /* DOS extended key: scan code follows */
        int32_t s=pal->conin_char(pal);
        if(s<0)return -1;
        switch(s) {
        case 0x48:return IBASE_KEY_UP; case 0x50:return IBASE_KEY_DOWN;
        case 0x4B:return IBASE_KEY_LEFT; case 0x4D:return IBASE_KEY_RIGHT;
        case 0x47:return IBASE_KEY_HOME; case 0x4F:return IBASE_KEY_END;
        case 0x49:return IBASE_KEY_PGUP; case 0x51:return IBASE_KEY_PGDN;
        case 0x52:return IBASE_KEY_INS; case 0x53:return IBASE_KEY_DEL;
        case 0x75:return IBASE_KEY_CTRLEND; case 0x0F:return IBASE_KEY_SHTAB;
        case 0x3B:return IBASE_KEY_F1; case 0x77:return IBASE_KEY_CTRLHOME; case 0x76:return IBASE_KEY_CTRLPGDN;
        case 0x73:return IBASE_KEY_CTRLLEFT; case 0x74:return IBASE_KEY_CTRLRIGHT;
        default:return s>=0x3C&&s<=0x44?IBASE_KEY_F2+(int)s-0x3C:0;
        }
    }
    if(c==13)return IBASE_KEY_ENTER;
    if(c==27)return IBASE_KEY_ESC;
    if(c==8)return IBASE_KEY_BS;
    if(c==9)return IBASE_KEY_TAB;
    return (int)c; /* printable or Ctrl-letter byte (1..26) */
}
/* The input line of ACCEPT, INPUT and the file-name prompts at a keyboard
 * (genuine III+ 1.1, screen-mint/cmd-o01-accept to cmd-o07-input). It only
 * grows and shrinks at its end: Backspace, Left and ^S rub out a letter,
 * Down, ^X and ^U the line. F2 to F10 type their text as at the dot prompt,
 * F1 replaces the line by Help. The other editing keys do nothing. */
static int32_t wa_key_line(ibase_pal_t *p,char *buf,uint32_t cap)
{
    const char *typed="";
    uint32_t n=0,over=0,rub;
    int i,k;
    if(cap<2)return -1;
    for(;;) {
        if(*typed) { k=*typed==';'?IBASE_KEY_ENTER:*typed;typed++; }
        else k=ibase_get_read_key(p);
        if(k<0)return -1;
        if(k==IBASE_KEY_ENTER||k==10||k==IBASE_KEY_ESC)break;
        rub=k==IBASE_KEY_BS||k==IBASE_KEY_LEFT||k==19?1u:
            k==IBASE_KEY_DOWN||k==24||k==21||k==IBASE_KEY_F1?n+over:0u;
        for(;rub&&n+over;rub--) {
            if(over)over--; else { n--;p->conout(p,"\b \b",3u); }
        }
        if(k==IBASE_KEY_F1)typed="Help;";
        else if(k>=IBASE_KEY_F2&&k<=IBASE_KEY_F10) {
            typed=ibase_function_keys;
            for(i=IBASE_KEY_F2;i<k;i++)typed+=rt_strlen(typed)+1u;
        } else if(k>=32&&k<127) {
            if(n+1u<cap) { buf[n]=(char)k;p->conout(p,buf+n,1u);n++; }
            else if(over<UINT32_MAX)over++;
        }
    }
    buf[n]=0;
    p->conout(p,"\r",1u);
    if(k==IBASE_KEY_ESC)return -PAL_EESC;
    return over?-PAL_ELONG:(int32_t)n;
}
int32_t xb_interp_read_line(xb_interp *ip,char *buf,uint32_t cap)
{
    ibase_pal_t *p=xb_interp_pal(ip);
    int32_t n;
    if(!p) return -1;
    if(!xb_interp_console_visible(ip) && p->conin_line_noecho)
        return p->conin_line_noecho(p,buf,cap);
    n=p->conin_line ? p->conin_line(p,buf,cap) : -1;
    return n==-PAL_EKEYS ? wa_key_line(p,buf,cap) : n;
}
