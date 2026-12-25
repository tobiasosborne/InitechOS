/*
 * os/ibase/cmd/set.c -- IBASE (InitechBase) SET command module.
 *                        Step S5.6 (Phase 5 interpreter).
 *
 * THE ARTIFACT (CLAUDE.md CLAUDE.md, The constitution): freestanding (-ffreestanding -nostdlib). Uses
 * ONLY <stdint.h> and the ibase/ engine headers. No libc, no int 0x21 -- every
 * byte of OS contact goes through the PAL. Memory is fixed/static (no malloc).
 * ASCII-clean (CLAUDE.md, The constitution). Fail loud (CLAUDE.md, The constitution). Reproducible (CLAUDE.md, The constitution).
 *
 * dBASE III PLUS 1.1 ONLY (plan Sec 2.C).
 *
 * WHAT THIS IS (the S5.6 contract): a single xb_cmd_hook registered into the
 * executor's command-hook CHAIN (interp.h xb_interp_add_cmd_hook). It adds the
 * SET command without editing flow.c. Per the parallel-lane collision-avoidance
 * brief it does NOT edit eval.h, workarea.c, or any other parallel-lane file.
 *
 * Options handled:
 *   EXACT     toggle -- writes ctx->set_exact immediately; controls C= begins-with
 *   DECIMALS  TO n   -- stored in set_state; formatter-honoring DEFERRED
 *   DATE     [TO] kw -- stored in set_state; formatter-honoring DEFERRED
 *   CENTURY   toggle -- stored in set_state; formatter-honoring DEFERRED
 *   ORDER    TO n    -- calls wa_set_order on the selected area (read-only caller;
 *                       no workarea.c edits)
 *   INDEX    TO ...  -- parse + store GATED text; runtime effect DEFERRED
 *   FILTER   TO ...  -- parse + store GATED text; runtime effect DEFERRED
 *   RELATION TO ...  -- follow a related work area's record pointer
 *   TALK      toggle -- stored in set_state
 *   SAFETY    toggle -- stored in set_state
 *
 *   SET NEAR: NOT a III+ option (Clipper/dBASE IV). Parser fails loud
 *   (INTERP_ERR_SYNTAX) on "SET NEAR ON|OFF".
 *   [Ref: set-commands.md Sec 5 completeness oracle: NEAR absent from HELP_topics]
 *
 * Defaults (minted ground truth):
 *   EXACT=OFF  [verified: mint-results-002.md]
 *   DECIMALS=2 [verified: mint-results-002.md]
 *   DATE=AMERICAN [verified: mint-results-003.md]
 *   CENTURY=OFF   [verified: mint-results-003.md]
 *   TALK=ON    [verified: set-commands.md Sec 2 table]
 *   SAFETY=ON  [verified: set-commands.md Sec 2 table]
 *
 * MUTATION PROOF (CLAUDE.md, The constitution):
 *   mutants/set-mutate-exact-default.patch: initialise set_exact to 1 (ON) instead of 0
 *   (OFF). The EXACT-default assertion (set_get_exact==0) and the C= begins-with
 *   test ("ABC" = "AB" -> .T. under OFF) both go RED, proving the oracle bites.
 *
 * Ref (CLAUDE.md, The constitution):
 *   - docs/plans/IBASE-implementation-plan.md S5.6 (SET state; contract + oracle).
 *   - ../dbase3-decomp/specs/commands/set-commands.md (full SET grammar; defaults;
 *     III+ vs IV flags; SET NEAR absent; SET DATE keyword list).
 *   - ../dbase3-decomp/re/mint-results-002.md (EXACT=OFF; DECIMALS=2 [verified]).
 *   - ../dbase3-decomp/re/mint-results-003.md (DATE=AMERICAN; CENTURY=OFF [verified]).
 *   - os/ibase/include/ibase/interp.h (xb_cmd_hook + chain API).
 *   - os/ibase/include/ibase/eval.h   (xb_ctx.set_exact).
 *   - os/ibase/include/ibase/workarea.h (wa_set_order / wa_selected).
 *   - os/ibase/include/ibase/set.h    (set_state + public getters).
 */

#include "ibase/lifetime.h"
#include <stdint.h>

#include "ibase/interp.h"
#include "ibase/workarea.h"
#include "ibase/eval.h"
#include "ibase/value.h"
#include "ibase/rt.h"
#include "ibase/pal.h"
#include "ibase/set.h"
#include "ibase/ndx.h"
#include "ibase/nav.h"
#include "ibase/ovl.h"
#include "ibase/query_file.h"

/* ===================================================================== */
/* Tunables                                                               */
/* ===================================================================== */

/* Maximum concurrent live interpreter handles with registered SET state. */
#define SET_REGISTRY  16
#define SET_NEEDS_TABLE 2  /* internal overlay reply, handled by set_cmd_hook */

/* ===================================================================== */
/* Per-interpreter SET state registry (static; no malloc).               */
/* ===================================================================== */

static xb_interp *g_key[SET_REGISTRY];
static set_state  g_val[SET_REGISTRY];
static int        g_n;

/* Using III+ U5-193: close owns the handle and appends the DOS EOF byte.
 * Replacing a log closes its predecessor; ON/OFF only pauses capture. */
int set_close_alternate(xb_interp *ip)
{
    int i;ibase_pal_t *pal=xb_interp_pal(ip);
    for(i=0;i<g_n;i++)if(g_key[i]==ip && g_val[i].alternate>=0) {
        char eof=26;
        int rc=0;
        if(pal->write(pal,g_val[i].alternate,&eof,1)!=1){ibase_file_abort(&g_val[i].alternate_write);rc=8;}
        else if(ibase_file_commit(&g_val[i].alternate_write,0))rc=8;
        g_val[i].alternate=-1;g_val[i].alternate_on=0;
        if(rc)xb_interp_ctx(ip)->error_number=rc;
        return rc;
    }
    return 0;
}
static void alternate_output(
void *user,const char *s,uint32_t n)
{
    xb_interp *ip=user;ibase_pal_t *pal=xb_interp_pal(ip);int i;
    for(i=0;i<g_n;i++)if(g_key[i]==ip && g_val[i].alternate_on && g_val[i].alternate>=0) {
        if(pal->write(pal,g_val[i].alternate,s,n)!=(int32_t)n) {
            g_val[i].alternate_on=0;
            ibase_file_abort(&g_val[i].alternate_write);g_val[i].alternate=-1;
            /* Preserve a failed log rather than continuing silent partial I/O. */
            xb_interp_ctx(ip)->error_number=8;
            xb_interp_ctx(ip)->deferred_error=8;
        }
        return;
    }
}

void set_alternate_put(xb_interp *ip,const char *s)
{
    alternate_output(ip,s,rt_strlen(s));
}

/*
 * set_state_for: look up (or create) the set_state for `ip`. Returns a pointer
 * to the entry on success, NULL if the registry is full. The caller is
 * responsible for initialising the entry on first creation (is_new output).
 */
static set_state *set_state_for(xb_interp *ip, int *is_new)
{
    IBASE_RETAIN(ip);
    int i;
    if (!ip)
        return (set_state *)0;
    for (i = 0; i < g_n; i++) {
        if (g_key[i] == ip) {
            if (is_new) *is_new = 0;
            return &g_val[i];
        }
    }
    if (g_n >= SET_REGISTRY)
        return (set_state *)0;          /* registry full: fail loud at caller */
    IBASE_RETAIN(ip);
    g_key[g_n] = ip;
    if (is_new) *is_new = 1;
    return &g_val[g_n++];
}

/* SET HISTORY / SET DOHISTORY recorder (resident, hot path; flow.c calls it
 * for each executed program statement before macro expansion).
 * Real III+ 1.1 (set-mint/history, set-mint/dohistory): the line is stored
 * before it executes, so the SET DOHISTORY OFF that ends a run is recorded
 * but the SET DOHISTORY ON that began it is not; a zero capacity records
 * nothing. The ring overwrites physical slots in order. The slot table and
 * the line copies are PAL-heap blocks, outside the resident image. */
static int history_store(xb_interp *ip, const char *line, uint32_t len, int *ec, int typed)
{
    set_state *ss = set_state_for(ip, (int *)0);
    ibase_pal_t *pal;
    uint32_t i;
    char *copy;
    if (!ss || !(typed || ss->dohistory) || !ss->history_on || !ss->hist_cap) return INTERP_OK;
    pal = xb_interp_pal(ip);
    if (!ss->hist) {
        ss->hist = (char **)pal->acquire(pal, ss->hist_cap * (uint32_t)sizeof(char *));
        if (!ss->hist) { if (ec) *ec = 43; return -INTERP_ERR_NOMEM; }
        for (i = 0; i < ss->hist_cap; i++) ss->hist[i] = (char *)0;
    }
    copy = (char *)pal->acquire(pal, len + 1u);
    if (!copy) { if (ec) *ec = 43; return -INTERP_ERR_NOMEM; }   /* fail loud: Insufficient memory */
    rt_memcpy(copy, line, len);
    copy[len] = '\0';
    if (ss->hist[ss->hist_next]) pal->release(pal, ss->hist[ss->hist_next]);
    ss->hist[ss->hist_next] = copy;
    ss->hist_next = (ss->hist_next + 1u) % ss->hist_cap;
    if (ss->hist_count < ss->hist_cap) ss->hist_count++;
    return INTERP_OK;
}
int set_history_record(xb_interp *ip, const char *line, uint32_t len, int *ec)
{ return history_store(ip, line, len, ec, 0); }
/* Real III+ base-caps/initech-tvhoh-dot and forms-f32-dot-history: a line
 * typed at the dot prompt is recorded whatever SET DOHISTORY says, before it
 * runs, leading blanks kept; with DOHISTORY ON it is still recorded once. */
int set_history_typed(xb_interp *ip, const char *line, uint32_t len, int *ec)
{ return history_store(ip, line, len, ec, 1); }

/* ===================================================================== */
/* Small ASCII helpers (freestanding; no libc)                           */
/* ===================================================================== */

/* SET's cold token helpers stay with its parser (initech-0spyf/fzsvo).
 * The resident hook uses the shared keyword matcher below. */
static IBASE_OVL_TEXT(set) char s_up1(char c)
{
    if (c >= 'a' && c <= 'z')
        return (char)(c - 'a' + 'A');
    return c;
}

static IBASE_OVL_TEXT(set) int s_isspace(char c)
{
    return c == ' ' || c == '\t';
}

/* skip leading blanks; return pointer past them. */
static IBASE_OVL_TEXT(set) const char *s_skip_ws(const char *s)
{
    while (*s != '\0' && s_isspace(*s)) s++;
    return s;
}

/* skip an optional whole-word "TO" (any case) and the blanks after it. */
static IBASE_OVL_TEXT(set) const char *s_skip_to(const char *s)
{
    if (rt_kw_word(s, "TO\0", (int *)0) == 0)
        s = s_skip_ws(s + 2);
    return s;
}

/* parse an unsigned integer at *s; advance *s past it. */
static IBASE_OVL_TEXT(set) uint32_t s_parse_uint(const char **s)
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

/* copy up to cap-1 bytes of `src` into `dst`, NUL-terminate, trim trailing WS. */
static IBASE_OVL_TEXT(set) void s_copy_trim(char *dst, uint32_t cap, const char *src)
{
    uint32_t i = 0, last_nonws = 0;
    while (src[i] != '\0' && i < cap - 1u) {
        dst[i] = src[i];
        if (!s_isspace(src[i])) last_nonws = i + 1u;
        i++;
    }
    dst[last_nonws] = '\0';
}

/* ===================================================================== */
/* parse_on_off: parse "ON" or "OFF" from `args`. Sets *val (1/0).       */
/* Returns 0 on success, -1 on parse error.                              */
/* ===================================================================== */

static IBASE_OVL_TEXT(set) int parse_on_off(const char *args, int *val)
{
    /* "OFF" is entry 0 and "ON" entry 1: the index is the value. */
    int k = rt_kw_index(s_skip_ws(args), "OFF\0ON\0");
    if (k < 0) return -1;
    *val = k;
    return 0;
}

/* ===================================================================== */
/* Individual SET option handlers                                         */
/* ===================================================================== */

/*
 * do_set_exact: SET EXACT ON|OFF.
 * Writes ctx->set_exact immediately (no copy in set_state -- the ctx IS the
 * runtime field the evaluator reads). Returns INTERP_OK or -INTERP_ERR_SYNTAX.
 *
 * Ref: eval.h xb_ctx.set_exact; plan S5.6 "write xb_interp_ctx(ip)->set_exact".
 *
 * MUTATION PROOF: mutants/set-mutate-exact-default.patch inverts the DEFAULT initialisation,
 * not the SET command itself. This function is correct; the mutant fires in
 * set_init_defaults where the initial set_exact is set.
 */
static IBASE_OVL_TEXT(set) int do_set_exact(xb_interp *ip, const char *args, int *err_code)
{
    int val;
    if (parse_on_off(args, &val) != 0) {
        if (err_code) *err_code = 0;
        return -INTERP_ERR_SYNTAX;
    }
    xb_interp_ctx(ip)->set_exact = val;
    if (err_code) *err_code = 0;
    return INTERP_OK;
}

/*
 * do_set_decimals: SET DECIMALS TO [<n>].
 * Stores the value in set_state AND writes ctx->set_decimals so fn_builtins.c
 * STR() 1-arg picks up the new setting immediately.
 * Ref: set-commands.md Sec 3.1 (default 2; "SET DECIMALS TO" with no value
 * resets to 2). [verified: mint-results-002.md DECIMALS=2 default]
 */
static IBASE_OVL_TEXT(set) int do_set_decimals(xb_interp *ip, set_state *ss,
                           const char *args, int *err_code)
{
    const char *s = s_skip_ws(args);
    uint8_t v;

    /* consume optional "TO" keyword */
    s = s_skip_to(s);
    if (*s == '\0') {
        /* SET DECIMALS TO (no value) -> reset to default 2 */
        v = 2;
    } else {
        uint32_t raw = s_parse_uint(&s);
        v = (uint8_t)(raw > 15 ? 15 : raw);  /* cap to valid dec range */
    }
    ss->decimals = (int)v;
    /* Wire into ctx so fn_builtins.c STR() reads the updated value.
     * Ref: eval.h xb_ctx.set_decimals; fn_builtins.c fn_str 1-arg path. */
    xb_interp_ctx(ip)->set_decimals = v;
    if (err_code) *err_code = 0;
    return INTERP_OK;
}

/*
 * do_set_date: SET DATE [TO] <keyword>.
 * Stores the set_date_fmt in set_state AND writes ctx->set_date_fmt so
 * fn_builtins.c DTOC()/CTOD() reads the updated format immediately.
 * Ref: set-commands.md Sec 3.2 (AMERICAN/ANSI/BRITISH/ITALIAN/FRENCH/GERMAN/
 * JAPAN/USA; default AMERICAN) [verified: harbour set.txt:130-140;
 * mint-results-003.md DATE=AMERICAN].
 */
static IBASE_OVL_TEXT(set) int do_set_date(xb_interp *ip, set_state *ss,
                       const char *args, int *err_code)
{
    set_date_fmt fmt;
    int k;
    const char *s = s_skip_ws(args);

    /* consume optional "TO" keyword */
    s = s_skip_to(s);
    /* The keyword's table position IS its set_date_fmt (set.h: AMERICAN=0
     * .. USA=7, in this order). */
    k = rt_kw_index(s, "AMERICAN\0ANSI\0BRITISH\0ITALIAN\0FRENCH\0GERMAN\0"
                       "JAPAN\0USA\0");
    if (k < 0) {
        if (err_code) *err_code = 0;
        return -INTERP_ERR_SYNTAX;
    }
    fmt = (set_date_fmt)k;
    ss->date_fmt = fmt;
    /* Wire into ctx so fn_builtins.c DTOC/CTOD reads the updated format.
     * Ref: eval.h xb_ctx.set_date_fmt; fn_builtins.c fn_dtoc_impl/fn_ctod_impl. */
    xb_interp_ctx(ip)->set_date_fmt = (uint8_t)fmt;
    if (err_code) *err_code = 0;
    return INTERP_OK;
}

/*
 * do_set_century: SET CENTURY ON|OFF.
 * Stores in set_state AND writes ctx->set_century so fn_builtins.c DTOC()
 * emits 4-digit years when ON.
 * Ref: set-commands.md Sec 2 (default OFF) [verified: mint-results-003.md;
 * dates-and-century.md: CENTURY OFF = 2-digit year; ON = 4-digit year].
 */
static IBASE_OVL_TEXT(set) int do_set_century(xb_interp *ip, set_state *ss,
                          const char *args, int *err_code)
{
    int val;
    if (parse_on_off(args, &val) != 0) {
        if (err_code) *err_code = 0;
        return -INTERP_ERR_SYNTAX;
    }
    ss->century = val;
    /* Wire into ctx so fn_builtins.c DTOC reads the updated century flag.
     * Ref: eval.h xb_ctx.set_century; fn_builtins.c fn_dtoc_impl. */
    xb_interp_ctx(ip)->set_century = (uint8_t)(val ? 1 : 0);
    if (err_code) *err_code = 0;
    return INTERP_OK;
}

/*
 * do_set_order: SET ORDER TO [<n>].
 * Calls wa_set_order on the selected work area (read-only use of the existing
 * function; workarea.c is not edited). Ref: set-commands.md Sec 3.5; plan S5.6
 * "call the existing wa_set_order (read/call only, no workarea.c edit)".
 * "SET ORDER TO 0" or bare "SET ORDER TO" -> natural order (0).
 */
static IBASE_OVL_TEXT(set) int do_set_order(xb_interp *ip, const char *args, int *err_code)
{
    wa_env *env = xb_interp_env(ip);
    int area;
    uint32_t n = 0u;
    int rc;
    const char *s = s_skip_ws(args);

    /* consume "TO" keyword if present */
    s = s_skip_to(s);

    if (*s != '\0') {
        n = s_parse_uint(&s);
    }
    /* 0 = natural record order while keeping indexes open [set-commands.md 3.5] */

    area = wa_selected(env);
    if (area < 1) {
        /* no open work area: fail loud */
        if (err_code) *err_code = 0;
        return -INTERP_ERR_SYNTAX;
    }

    rc = wa_set_order(env, area, (int)n);
    if (rc != WA_OK) {
        /* SET ORDER TO 9 with no ninth index: #106, real III+ SF-errors. */
        if (err_code) *err_code = 106;
        return -INTERP_ERR_SYNTAX;
    }

    if (err_code) *err_code = 0;
    return INTERP_OK;
}

/*
 * do_set_index: SET INDEX TO [<file list>].
 * Replace the selected area's open indexes; retain text for old accessors.
 * Ref: Using III+ U5-239 and real SF-index transcript.
 */
static IBASE_OVL_TEXT(set) int do_set_index(xb_interp *ip, set_state *ss, const char *args, int *err_code)
{
    const char *s = s_skip_ws(args);
    /* consume "TO" keyword if present */
    s = s_skip_to(s);
    s_copy_trim(ss->index_text, (uint32_t)SET_GATED_TEXT_CAP, s);
    ss->have_index = 1;
    /* Using III+ U5-239; SF-index: replace this area's list, first is master,
     * omitted extensions are NDX, and position at the master beginning. */
    {
        wa_env *env=xb_interp_env(ip);
        int area=wa_selected(env),count=0;
        extern void wa_close_indexes(wa_env *,int);
        if(!wa_table(env,area)) return SET_NEEDS_TABLE;
        wa_close_indexes(env,area);wa_nav_reset(area);
        while(*s) {
            char name[128],display[128];uint32_t n=0;int dot=0,rc;ndx_index *ix;
            s=s_skip_ws(s);
            while(*s && *s!=',' && !s_isspace(*s)) {
                if(n>=sizeof name-5){if(err_code)*err_code=10;return -INTERP_ERR_SYNTAX;}
                if(*s=='/' || *s=='\\' || *s==':')dot=0;
                else if(*s=='.')dot=1;
                name[n++]=*s++;
            }
            name[n]=0;
            if(!n || count>=NDX_PER_AREA) {if(err_code)*err_code=count>=NDX_PER_AREA?28:10;return -INTERP_ERR_SYNTAX;}
            if(!dot)rt_memcpy(name+n,".NDX",5);
            rt_memcpy(display,name,rt_strlen(name)+1u);
            ndx_io_name(name);
            rc = ndx_open_rw(xb_interp_pal(ip),name,&ix);
            if(rc != NDX_OK) {
                /* Phase 4 genuine III+: bad or truncated index is #19,
                 * whereas a missing file is #1. Review captures
                 * partial-index and while-display: the failure leaves
                 * no index open, even one already named in the list, and
                 * the record pointer stays where it was. */
                wa_close_indexes(env,area);
                if(err_code)
                    *err_code = rc == -NDX_ERR_NOENT ? 1 :
                                rc == -NDX_ERR_OOM ? 43 :
                                rc == -NDX_ERR_IO ? 29 : 19;
                return -INTERP_ERR_EVAL;
            }
            /* III+ ndx/GOLD.OUT: SET INDEX displays the new operand's case. */
            ndx_set_name_defaulted(ix,!dot);
            if(ndx_set_display_name(ix,display)!=NDX_OK) {ndx_close(ix);if(err_code)*err_code=114;return -INTERP_ERR_EVAL;}
            if(wa_attach_index(env,area,ix)!=WA_OK) {ndx_close(ix);if(err_code)*err_code=28;return -INTERP_ERR_EVAL;}
            count++;
            s=s_skip_ws(s);if(*s==',')s=s_skip_ws(s+1);
        }
        if(count) {
            wa_set_order(env,area,1);
            if(wa_nav_go_top(env,area)!=NAV_OK) {
                if(err_code) *err_code=wa_view_error(env) ? wa_view_error(env) : 114;
                return -INTERP_ERR_EVAL;
            }
        }
    }
    if (err_code) *err_code = 0;
    return INTERP_OK;
}

/*
 * do_set_filter: SET FILTER TO [<condition> | FILE <query>].
 * Installs the selected area condition; see Using III+ U5-229.
 * Ref: set-commands.md Sec 3.5 (SET FILTER TO <condition>).
 */
static IBASE_OVL_TEXT(set) int do_set_filter(xb_interp *ip, set_state *ss, const char *args, int *err_code)
{
    char expression[IBASE_QUERY_FILTER];
    const char *s = s_skip_ws(args);
    int from_file;
    /* consume "TO" keyword if present */
    s = s_skip_to(s);
    if (!wa_is_open(xb_interp_env(ip), wa_selected(xb_interp_env(ip)))) return SET_NEEDS_TABLE;
    from_file = rt_kw_word(s, "FILE\0", 0) == 0;
    if (from_file) {
        char name[IBASE_QUERY_NAME];
        ibase_query_file query;
        int rc = ibase_query_name(s_skip_ws(s + 4), name);
        if (!rc) rc = ibase_query_read(xb_interp_pal(ip), name, &query);
        if (!rc) rc = ibase_query_filter(ip, &query, expression);
        if (rc) {
            if (err_code) *err_code = rc;
            return -INTERP_ERR_EVAL;
        }
        s = expression;
    }
    /* Ref: Using dBase III Plus.pdf U5-229: selected work area, lazy movement. */
    {
        int rc=wa_set_filter(ip, wa_selected(xb_interp_env(ip)), s, err_code);
        if (rc) {
            if (from_file && err_code && rc != -INTERP_ERR_NOMEM) *err_code = 143;
            return rc;
        }
    }
    s_copy_trim(ss->filter_text, (uint32_t)SET_GATED_TEXT_CAP, s);
    ss->have_filter = (s[0] != '\0');
    /* Text accessor retained for existing callers; runtime lives on the area. */
    if (err_code) *err_code = 0;
    return INTERP_OK;
}

/* HELP.DBS SET RELATION: a single expression and target alias, or clear. */
static IBASE_OVL_TEXT(set) int do_set_relation(xb_interp *ip, set_state *ss, const char *args, int *err_code)
{
    wa_env *env = xb_interp_env(ip);
    int area = wa_selected(env), depth = 0, kw_len, rc;
    const char *s = s_skip_to(s_skip_ws(args)), *p, *alias;
    char quote = 0;
    char text[255];
    int ec = 0;

    if (rt_strlen(s) >= sizeof(text)) {
        if (err_code) *err_code = 18;
        return -INTERP_ERR_SYNTAX;
    }
    s_copy_trim(text, sizeof(text), s);
    p = text;
    alias = 0;
    while (*p) {
        if (quote) {
            if (*p == quote) quote = 0;
        } else if (*p == '\'' || *p == '"' || *p == '[') {
            quote = *p == '[' ? ']' : *p;
        } else if (*p == '(') {
            depth++;
        } else if (*p == ')') {
            depth--;
        } else if (!depth && p > text && s_isspace(p[-1]) &&
                   rt_kw_word(p, "INTO\0", &kw_len) == 0) {
            alias = s_skip_ws(p + kw_len);
            break;
        }
        p++;
    }
    if (*text && (!alias || !*alias)) {
        if (err_code) *err_code = 10;
        return -INTERP_ERR_SYNTAX;
    }
    if (wa_is_open(env, area)) {
        rc = wa_set_relation(env, area, text, (uint32_t)(p - text), alias, &ec);
        if (rc) {
            if (err_code) *err_code = ec;
            return rc;
        }
    }
    s_copy_trim(ss->relation_text, sizeof(ss->relation_text), text);
    ss->have_relation = 1;
    if (err_code) *err_code = 0;
    return !wa_is_open(env, area) ? SET_NEEDS_TABLE : INTERP_OK;
}

/*
 * do_set_talk: SET TALK ON|OFF.
 * The mutation commands consult this setting before reporting their counts.
 * Ref: set-commands.md Sec 2 (default ON) [verified: sample programs idiom].
 */
static IBASE_OVL_TEXT(set) int do_set_talk(set_state *ss, const char *args, int *err_code)
{
    int val;
    if (parse_on_off(args, &val) != 0) {
        if (err_code) *err_code = 0;
        return -INTERP_ERR_SYNTAX;
    }
    ss->talk = val;
    if (err_code) *err_code = 0;
    return INTERP_OK;
}

/*
 * do_set_safety: SET SAFETY ON|OFF.
 * Stores in set_state; ZAP consumes it. Other file-overwrite guards deferred.
 * Ref: set-commands.md Sec 2 (default ON) [verified: sample programs idiom].
 */
static IBASE_OVL_TEXT(set) int do_set_safety(set_state *ss, const char *args, int *err_code)
{
    int val;
    if (parse_on_off(args, &val) != 0) {
        if (err_code) *err_code = 0;
        return -INTERP_ERR_SYNTAX;
    }
    ss->safety = val;
    if (err_code) *err_code = 0;
    return INTERP_OK;
}

/* ===================================================================== */
/* Initialise the set_state to III+ 1.1 defaults.                        */
/* Called by set_register. The MUTATION PROOF fires here.                */
/* ===================================================================== */

/* Construction is cold too; its callers enter through SET's overlay entry.
 * Ref: mint-results-002/003 defaults; initech-0spyf/fzsvo size guard. */
static IBASE_OVL_TEXT(set) void set_init_defaults(xb_interp *ip, set_state *ss)
{
    int i;
    ss->alternate=-1;ss->alternate_on=0;
    ss->alternate_name[0]=0;
    ibase_bind_output(xb_interp_ctx(ip),alternate_output,ip);

    /*
     * SET EXACT default = OFF [verified: mint-results-002.md].
     * Write into the evaluator's ctx directly (the field the engine reads).
     * MUTATION PROOF: mutants/set-mutate-exact-default.patch: initialise to 1 (ON) instead
     * of 0 (OFF). The default-is-OFF assertion and the C= begins-with test go RED.
     */
    xb_interp_ctx(ip)->set_exact = 0;    /* correct: EXACT OFF */

    /* SET DECIMALS default = 2 [verified: mint-results-002.md].
     * Written into ss->decimals (stored state) AND ctx->set_decimals (the live field
     * fn_builtins.c reads for STR() 1-arg default decimals). */
    ss->decimals = 2;
    xb_interp_ctx(ip)->set_decimals = 2;
    xb_interp_ctx(ip)->set_fixed = 0;

    /* SET DATE default = AMERICAN [verified: mint-results-003.md]. */
    ss->date_fmt = SET_DATE_AMERICAN;
    xb_interp_ctx(ip)->set_date_fmt = (uint8_t)SET_DATE_AMERICAN;

    /* SET CENTURY default = OFF [verified: mint-results-003.md]. */
    ss->century = 0;
    xb_interp_ctx(ip)->set_century = 0;

    /* SET TALK default = ON [verified: set-commands.md Sec 2]. */
    ss->talk = 1;
    xb_interp_ctx(ip)->set_heading=1;
    xb_interp_ctx(ip)->set_console=1;
    xb_interp_ctx(ip)->set_status=0;
    xb_interp_ctx(ip)->help_off=0;

    /* SET SAFETY default = ON [verified: set-commands.md Sec 2]. */
    ss->safety = 1;
    ss->unique = 0;     /* SET UNIQUE default OFF (set-mint/unique) */
    /* III+ HELP.DBS SET COLOR: white/black, black/white, black border. */
    ss->color_standard=0x07;ss->color_enhanced=0x70;
    ss->color_border=ss->color_background=0;
    /* SET ESCAPE default = ON (Using III+ U5-220 "normally ON"). */
    ss->escape = 1;
    /* Forms controls (initech-p3nn0): HELP_topics defaults in
     * set-commands.md section 2; delimiter pair is ':' with display OFF. */
    ss->confirm = 0; ss->bell = 1; ss->intensity = 1; ss->delimiters = 0;
    ss->delim_l = ss->delim_r = ':';
    /* SET HISTORY ON, size 20; SET DOHISTORY OFF (real III+ history capture).
     * A reused set_state address must not inherit another session's ring. */
    ss->history_on = 1; ss->dohistory = 0;
    ss->hist_cap = 20u; ss->hist_next = 0u; ss->hist = (char **)0;
    ss->hist_saved = 20u; ss->hist_count = 0u; ss->hist_zero = 0;

    /* GATED options: cleared. */
    for (i = 0; i < SET_GATED_TEXT_CAP; i++) {
        ss->index_text[i]    = '\0';
        ss->filter_text[i]   = '\0';
        ss->relation_text[i] = '\0';
    }
    ss->have_index    = 0;
    ss->have_filter   = 0;
    ss->have_relation = 0;
}

/* ===================================================================== */
/* The SET command hook (main dispatch)                                   */
/* ===================================================================== */

/* Ref: ../dbase3-decomp/specs/commands/set-commands.md SET COLOR,
 * HELP.DBS lines 1390-1398; CGA attribute layout in os/dos/console.c.
 * U/I/X are monochrome underline/inverse/blank attributes. RG and GR
 * denote the same red+green mixture; RB denotes red+blue. */
static IBASE_OVL_TEXT(set) int color_name(const char **text)
{
    const char *s=*text;
    int a=s_up1(*s), value;
    if(!a)return -1;
    s++;
    if(a=='N'||a=='X') value=0;
    else if(a=='B') { value=1;if(s_up1(*s)=='G'){value=3;s++;} }
    else if(a=='G') { value=2;if(s_up1(*s)=='R'){value=6;s++;} }
    else if(a=='R') {
        value=4;
        if(s_up1(*s)=='B'){value=5;s++;}
        else if(s_up1(*s)=='G'){value=6;s++;}
    }
    else if(a=='W')value=7;
    else if(a=='U')value=1;
    else if(a=='I')value=0x70;
    else return -1;
    *text=s;
    return value;
}

static IBASE_OVL_TEXT(set) int color_modifiers(const char **text,int *bits)
{
    while(**text=='+'||**text=='*') {
        int bit=**text=='+'?8:128;
        if(*bits&bit)return -1;
        *bits|=bit;
        (*text)++;
    }
    return 0;
}

static IBASE_OVL_TEXT(set) int color_attribute(const char **text,uint8_t *attr)
{
    const char *s=s_skip_ws(*text);
    int mono=s_up1(*s)=='U'||s_up1(*s)=='I'||s_up1(*s)=='X';
    int fg=color_name(&s), bg=0, bits=0;
    if(fg<0||color_modifiers(&s,&bits))return -1;
    s=s_skip_ws(s);
    if(*s=='/') {
        s=s_skip_ws(s+1);bg=color_name(&s);
        if(bg<0||bg>7||color_modifiers(&s,&bits))return -1;
        s=s_skip_ws(s);
    } else if(!mono)return -1;
    if(*s && *s!=',')return -1;
    *attr=(uint8_t)(fg|(bg<<4)|bits);
    *text=s;
    return 0;
}

static IBASE_OVL_TEXT(set) void set_status_palette(xb_interp *ip,const set_state *ss)
{
    ibase_pal_t *pal=xb_interp_pal(ip);
    uint8_t standard=(uint8_t)ss->color_standard;
    uint8_t status=ss->intensity?(uint8_t)ss->color_enhanced:standard;
    if(pal->status_palette)pal->status_palette(pal,standard,status);
}
static IBASE_OVL_TEXT(set) int do_set_color(xb_interp *ip,set_state *ss,const char *s,int *err)
{
    uint8_t attrs[4];unsigned field=0;
    ibase_pal_t *pal=xb_interp_pal(ip);
    /* The TO grammar is literal attributes, not an expression or DOS SET.
     * Malformed literals -> #10 Syntax error (catalogue, spec Sec 1.4).
     * Parse into locals first: even a bad fourth field changes nothing. */
    if(rt_kw_word(s,"TO\0",(int *)0)!=0)goto invalid;
    s=s_skip_ws(s+2);
    attrs[0]=ss->color_standard;attrs[1]=ss->color_enhanced;
    attrs[2]=ss->color_border;attrs[3]=ss->color_background;
    if(!*s) {
        attrs[0]=0x07;attrs[1]=0x70;attrs[2]=attrs[3]=0;
    } else for(;;) {
        s=s_skip_ws(s);
        if(*s && *s!=',' && color_attribute(&s,&attrs[field]))goto invalid;
        if(!*s)break;
        if(*s!=','||++field==4)goto invalid;
        s++;
    }
    if(!pal->set_attr)goto invalid;
    ss->color_standard=attrs[0];ss->color_enhanced=attrs[1];
    ss->color_border=attrs[2];ss->color_background=attrs[3];
    pal->set_attr(pal,attrs[0]);
    set_status_palette(ip,ss);
    return CMD_OK;
invalid:
    if(err)*err=10;
    return -INTERP_ERR_SYNTAX;
}

/* ===================================================================== */
/* SET option table (F4, initech-0wox2)                                   */
/* ===================================================================== */
/*
 * One handler per SET option, one row per option in set_options.def (an
 * X-macro list; .gitattributes marks it merge=union, so two lanes adding
 * rows avoid positional conflicts; test-ibase-registries validates the merge).
 * A handler is
 *     int fn(xb_interp *ip, set_state *ss, const char *s, int *err_code)
 * with `s` the text after the option keyword, and returns exactly what
 * set_cmd_hook returns (CMD_OK or a negative error).  The keyword is matched
 * by rt_kw_index (whole token, III+ four-letter abbreviation); where two
 * keywords share an abbreviation the EARLIER row wins, so rows are only ever
 * ordered for that tie-break -- never numbered.
 */
typedef int (*set_opt_fn)(xb_interp *ip, set_state *ss, const char *s, int *err_code);
typedef struct { const char *name; set_opt_fn fn; } set_opt_row;

static IBASE_OVL_TEXT(set) int set_opt_alternate(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    int on;
    if(!parse_on_off(s,&on)) { ss->alternate_on=on;return CMD_OK; }
    if(rt_kw_word(s,"TO\0",(int *)0)==0) {
        char name[128];uint32_t n;int defaulted=0;ibase_pal_t *pal=xb_interp_pal(ip);
        s=s_skip_ws(s+2);
        if(set_close_alternate(ip)){if(err_code)*err_code=8;return -INTERP_ERR_EVAL;}
        if(!*s)return CMD_OK;
        s_copy_trim(name,sizeof name,s);n=rt_strlen(name);
        if(n>1 && ((name[0]=='"' && name[n-1]=='"')||(name[0]=='\'' && name[n-1]=='\''))) {
            uint32_t j;for(j=0;j<n-2;j++)name[j]=name[j+1];name[n-2]=0;
        }
        {uint32_t j;int dot=0;for(j=0;name[j];j++)if(name[j]=='.')dot=1;
         if(!dot && j+4<sizeof name) {rt_memcpy(name+j,".TXT",5);defaulted=1;}}
        if(wa_output_is_open(xb_interp_env(ip),name)){if(err_code)*err_code=3;return -INTERP_ERR_EVAL;}
        if(ibase_file_begin(&ss->alternate_write,pal,name)){if(err_code)*err_code=8;return -INTERP_ERR_EVAL;}
        ss->alternate=ss->alternate_write.fd;
        /* STATUS shows a supplied extension in capitals, the default one not
         * (genuine III+ 1.1: C:TRACE.TXT, C:LOG.txt). */
        for(n=0;(ss->alternate_name[n]=s_up1(name[n]))!=0;n++) {}
        if(defaulted)rt_memcpy(ss->alternate_name+n-4,".txt",4);
        return CMD_OK;
    }
    if(err_code)*err_code=10;
    return -INTERP_ERR_SYNTAX;
}

/* SET FORMAT TO [<file> | ?]: the .FMT that READ and the record editors show
 * for the selected work area, closed by a bare TO (forms-r01).
 * Words after the name are passed over, and so is an area without a table.
 * A ? asks for the catalog, which there is not. It closes the format, as a
 * name without a file does (forms-r05, forms-r16). */
static IBASE_OVL_TEXT(set) int set_opt_format(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    ibase_pal_t *pal=xb_interp_pal(ip);wa_env *env=xb_interp_env(ip);
    char name[WA_FORMAT_CAP];uint32_t n=0,j;int defaulted=1;pal_fd fd;
    (void)ss;
    if(rt_kw_word(s,"TO\0",(int *)0)!=0) {
        xb_interp_ctx(ip)->error_tail=(uint16_t)rt_strlen(s);
        if(err_code)*err_code=10;
        return -INTERP_ERR_SYNTAX;
    }
    s=s_skip_ws(s+2);
    if(*s=='?') { wa_set_format(env,wa_selected(env),"",0);xb_interp_ctx(ip)->error_tail=1;if(err_code)*err_code=122;return -INTERP_ERR_EVAL; }
    while(s[n] && !s_isspace(s[n])) {
        if(n+5u>=sizeof name) { if(err_code)*err_code=10;return -INTERP_ERR_SYNTAX; }
        name[n]=s[n];n++;
    }
    name[n]=0;
    if(!n) { wa_set_format(env,wa_selected(env),"",0);return CMD_OK; }
    for(j=n;j>0 && name[j-1]!='\\' && name[j-1]!='/' && name[j-1]!=':';j--)if(name[j-1]=='.')defaulted=0;
    if(defaulted)rt_memcpy(name+n,".FMT",5);
    fd=pal->open(pal,name,PAL_RD);
    if(fd<0) {
        wa_set_format(env,wa_selected(env),"",0);
        xb_interp_ctx(ip)->error_tail=(uint16_t)rt_strlen(s+n);
        if(err_code)*err_code=1;
        return -INTERP_ERR_EVAL;
    }
    (void)pal->close(pal,fd);
    wa_set_format(env,wa_selected(env),name,defaulted);
    return CMD_OK;
}

/* SET DEFAULT TO [<drive>]: the first letter counts and no operand is an
 * error; anything that is not a drive is the drive the session started on
 * (genuine III+ 1.1, audit-captures/initech-zzobo). */
static IBASE_OVL_TEXT(set) int set_opt_default(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    ibase_pal_t *pal=xb_interp_pal(ip);
    int letter,old;
    if(rt_kw_word(s,"TO\0",(int *)0)!=0) { if(err_code)*err_code=10;return -INTERP_ERR_SYNTAX; }
    letter=s_up1(*s_skip_ws(s+2));
    if(!pal->setdrive || !pal->curdrive)return CMD_OK;
    old=pal->curdrive(pal);
    pal->setdrive(pal,letter>='A' && letter<='Z'?letter:0);
    if(pal->curdrive(pal)!=old) {
        wa_name_drive(xb_interp_env(ip),old);
        if(ss->alternate>=0) {
            ibase_name_drive(ss->alternate_name,old);
            ibase_name_drive(ss->alternate_write.name,old);
            ibase_name_drive(ss->alternate_write.stage,old);
            ibase_name_drive(ss->alternate_write.backup,old);
        }
    }
    return CMD_OK;
}

static IBASE_OVL_TEXT(set) int set_opt_exact(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    int rc = do_set_exact(ip, s, err_code);
    (void)ss;
    return (rc == INTERP_OK) ? CMD_OK : rc;
}

/* SET FIXED ON|OFF (default OFF). The effect is applied by xb_eval to each
 * top-level numeric result.  Real III+ 1.1 w2 set-mint/fixed: "SET FIXED TO ON",
 * bare "SET FIXED", "SET FIXED OF" and "SET FIXED MAYBE" are all #10; trailing
 * text after ON/OFF is ignored. */
static IBASE_OVL_TEXT(set) int set_opt_fixed(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    int on;
    (void)ss;
    on=rt_kw_word(s_skip_ws(s),"OFF\0ON\0",(int *)0); /* first word only */
    if(on<0) { if(err_code) *err_code=10; return -INTERP_ERR_SYNTAX; }
    xb_interp_ctx(ip)->set_fixed=(uint8_t)on;
    return CMD_OK;
}

static IBASE_OVL_TEXT(set) int set_opt_decimals(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    int rc = do_set_decimals(ip, ss, s, err_code);
    return (rc == INTERP_OK) ? CMD_OK : rc;
}

static IBASE_OVL_TEXT(set) int set_opt_date(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    int rc = do_set_date(ip, ss, s, err_code);
    return (rc == INTERP_OK) ? CMD_OK : rc;
}

static IBASE_OVL_TEXT(set) int set_opt_century(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    int rc = do_set_century(ip, ss, s, err_code);
    return (rc == INTERP_OK) ? CMD_OK : rc;
}

static IBASE_OVL_TEXT(set) int set_opt_order(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    int rc = do_set_order(ip, s, err_code);
    (void)ss;
    return (rc == INTERP_OK) ? CMD_OK : rc;
}

static IBASE_OVL_TEXT(set) int set_opt_index(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    int rc = do_set_index(ip, ss, s, err_code);
    return (rc == INTERP_OK) ? CMD_OK : rc;
}

static IBASE_OVL_TEXT(set) int set_opt_deleted(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    int on;
    (void)ss;
    if (parse_on_off(s, &on)) { if(err_code) *err_code=10; return -INTERP_ERR_SYNTAX; }
    wa_set_deleted(xb_interp_env(ip),on);
    if(err_code) *err_code=0;
    return CMD_OK;
}

/* SET DOHISTORY ON|OFF: program statements are recorded only when ON
 * (real III+ set-mint/dohistory: default OFF; bad toggle is #10). */
static IBASE_OVL_TEXT(set) int set_opt_dohistory(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    int on;
    (void)ip;
    if (parse_on_off(s, &on)) { if (err_code) *err_code = 10; return -INTERP_ERR_SYNTAX; }
    ss->dohistory = on;
    return CMD_OK;
}

static IBASE_OVL_TEXT(set) int set_opt_filter(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    int rc = do_set_filter(ip, ss, s, err_code);
    return (rc == INTERP_OK) ? CMD_OK : rc;
}

static IBASE_OVL_TEXT(set) int set_opt_fields(xb_interp *ip, set_state *ss, const char *s, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    int on, rc;
    (void)ss;
    if (rt_kw_word(s, "TO\0", 0) == 0) {
        if (!wa_is_open(env, wa_selected(env))) return SET_NEEDS_TABLE;
        rc = wa_set_fields(env, s_skip_to(s));
        if (!rc) return CMD_OK;
    } else {
        if (!parse_on_off(s, &on)) {
            wa_fields_on(env, on);
            return CMD_OK;
        }
        rc = 10;
    }
    if (ec) *ec = rc;
    return -INTERP_ERR_EVAL;
}

static IBASE_OVL_TEXT(set) int set_opt_relation(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    int rc = do_set_relation(ip, ss, s, err_code);
    return (rc == INTERP_OK) ? CMD_OK : rc;
}

static IBASE_OVL_TEXT(set) int set_opt_talk(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    int rc = do_set_talk(ss, s, err_code);
    (void)ip;
    return (rc == INTERP_OK) ? CMD_OK : rc;
}

/* SET UNIQUE ON|OFF: INDEX ON builds omit duplicate keys (first record wins).
 * Ref: set-commands.md:165; real III+ captures set-mint/unique, uniqprobe. */
static IBASE_OVL_TEXT(set) int set_opt_unique(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    int on;
    (void)ip;
    if (parse_on_off(s, &on)) { if (err_code) *err_code = 10; return -INTERP_ERR_SYNTAX; }
    ss->unique = on;
    return CMD_OK;
}

static IBASE_OVL_TEXT(set) int set_opt_safety(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    int rc = do_set_safety(ss, s, err_code);
    (void)ip;
    return (rc == INTERP_OK) ? CMD_OK : rc;
}

/* SET CONFIRM ON|OFF: ON requires an explicit exit key to leave a GET
 * even when full; OFF (III+ default) auto-advances. Real III+ forms
 * captures forms-f05a (OFF) and forms-f05b (ON), initech-p3nn0. */
static IBASE_OVL_TEXT(set) int set_opt_confirm(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    int on;
    (void)ip;
    if (parse_on_off(s, &on)) { if (err_code) *err_code = 10; return -INTERP_ERR_SYNTAX; }
    ss->confirm = on;
    return CMD_OK;
}

/* SET BELL / SET INTENSITY ON|OFF: plain toggles read by READ's editor
 * and field painting (real III+ forms-f06b/f14 captures). */
static IBASE_OVL_TEXT(set) int set_opt_bell(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    int on;
    (void)ip;
    if (parse_on_off(s, &on)) { if (err_code) *err_code = 10; return -INTERP_ERR_SYNTAX; }
    ss->bell = on;
    return CMD_OK;
}
static IBASE_OVL_TEXT(set) int set_opt_intensity(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    int on;
    if (parse_on_off(s, &on)) { if (err_code) *err_code = 10; return -INTERP_ERR_SYNTAX; }
    ss->intensity = on;
    set_status_palette(ip,ss);
    return CMD_OK;
}
/* SET DELIMITERS ON|OFF and SET DELIMITERS TO <expC> | DEFAULT
 * (set-commands.md 3.3x): one character brackets both sides, two are
 * left/right; DEFAULT or "" restores ':' and TO with no operand is #10. Real
 * III+: forms-f06a, forms-f06c (TO "[]"), audit-captures/initech-k7ar5. */
static IBASE_OVL_TEXT(set) int set_opt_delimiters(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    int on;
    s = s_skip_ws(s);
    if (rt_kw_word(s, "TO\0", (int *)0) == 0) {
        xb_val v;
        int rc;
        s = s_skip_ws(s + 2);
        if (!*s) { if (err_code) *err_code = 10; return -INTERP_ERR_SYNTAX; }
        if (rt_kw_word(s, "DEFAULT\0", (int *)0) == 0) {
            ss->delim_l = ss->delim_r = ':';
            return CMD_OK;
        }
        rc = xb_interp_eval(ip, s, &v, err_code);
        if (rc != INTERP_OK) return rc;
        if (v.t != XB_C) { if (err_code) *err_code = 45; return -INTERP_ERR_EVAL; }
        if (v.u.c.len == 0) { ss->delim_l = ss->delim_r = ':'; return CMD_OK; }
        ss->delim_l = v.u.c.p[0];
        ss->delim_r = v.u.c.len > 1 ? v.u.c.p[1] : v.u.c.p[0];
        return CMD_OK;
    }
    if (parse_on_off(s, &on)) { if (err_code) *err_code = 10; return -INTERP_ERR_SYNTAX; }
    ss->delimiters = on;
    return CMD_OK;
}

/* SET ESCAPE ON|OFF (Using III+ U5-220): OFF disables the Esc program
 * interrupt and ON ESCAPE (U5-160). Before initech-39e5 it was #10. */
static IBASE_OVL_TEXT(set) int set_opt_escape(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    int on;
    (void)ip;
    if (parse_on_off(s, &on)) { if (err_code) *err_code = 10; return -INTERP_ERR_SYNTAX; }
    ss->escape = on;
    return CMD_OK;
}

/*
 * SET NEAR: NOT a III+ option. Fail loud as an unrecognised SET sub-option.
 * [Ref: set-commands.md Sec 5 completeness: NEAR absent from HELP_topics.txt
 *  III+ index; it is a Clipper/dBASE IV addition.]
 */
/* SET HISTORY ON|OFF|TO <expN> (real III+ 1.1 captures set-mint/history and
 * probes hx2-hx8, build only). Rules fitted to those captures:
 *   - TO n: n is an integer 0..16000 (fraction truncated); a character operand
 *     is #27, a negative or too large one #46, a bad toggle #10.
 *   - A shrink keeps physical slots 0..n-1, a grow keeps every slot; the same
 *     size changes nothing; n = 0 drops everything.
 *   - After TO, ON or OFF the write slot restarts at 0 when every slot was in
 *     use or it lies past the new end; otherwise it stays and the empty slots
 *     fill in order (base-caps/initech-tvhoh-resize, set-mint/historygrow,
 *     set-mint/historyresize).
 *   - TO 0 saves the size (initially 20) unless it is already 0. ON while ON
 *     swaps the size with the saved one. The slots stay where they are; a
 *     shrink is as for TO; a grow puts the write slot `count` slots after the
 *     oldest line, where `count` is the lines written since the write slot
 *     last restarted (at most the size). A swap to a saved 0 keeps the slots
 *     and goes on recording into them (audit-captures/initech-tvhoh-swap*).
 * Not modelled: the dot-prompt up-arrow recall. */
static IBASE_OVL_TEXT(set) int history_full(const set_state *ss)
{
    uint32_t i;
    if (!ss->hist || !ss->hist_cap) return 0;
    for (i = 0; i < ss->hist_cap; i++) if (!ss->hist[i]) return 0;
    return 1;
}
/* Resize the slot table to n, keeping physical slots 0..min-1. */
static IBASE_OVL_TEXT(set) int history_slots(ibase_pal_t *pal, set_state *ss, uint32_t n, int *err_code)
{
    uint32_t i;
    if (ss->hist) {
        char **fresh = (char **)0;
        if (n) {
            fresh = (char **)pal->acquire(pal, n * (uint32_t)sizeof(char *));
            if (!fresh) { if (err_code) *err_code = 43; return -INTERP_ERR_NOMEM; }
            for (i = 0; i < n; i++) fresh[i] = i < ss->hist_cap ? ss->hist[i] : (char *)0;
        }
        for (i = n; i < ss->hist_cap; i++) if (ss->hist[i]) pal->release(pal, ss->hist[i]);
        pal->release(pal, ss->hist);
        ss->hist = fresh;
    }
    ss->hist_cap = n;
    return CMD_OK;
}
/* The write-slot rule shared by TO, ON and OFF: restart at 0 when every slot
 * was in use or the slot lies past the end; the count restarts with it. */
static IBASE_OVL_TEXT(set) void history_restart(set_state *ss, int full)
{
    if (full || !ss->hist_cap || ss->hist_next >= ss->hist_cap) {
        ss->hist_next = 0u; ss->hist_count = 0u;
    } else if (ss->hist_count > ss->hist_cap) ss->hist_count = ss->hist_cap;
}
/* SET HISTORY ON while already ON. */
static IBASE_OVL_TEXT(set) int history_swap(ibase_pal_t *pal, set_state *ss, int *err_code)
{
    uint32_t n = ss->hist_saved, old = ss->hist_cap, head;
    int full = history_full(ss), rc;
    ss->hist_saved = ss->hist_zero ? 0u : old;
    if (n == 0u) {                       /* genuine h10: the slots are kept */
        ss->hist_zero = old != 0u;
        history_restart(ss, full);
        return CMD_OK;
    }
    ss->hist_zero = 0;
    if (n == old) return CMD_OK;
    if (n < old || !old) {
        rc = history_slots(pal, ss, n, err_code);
        if (rc != CMD_OK) return rc;
        history_restart(ss, full);
        return CMD_OK;
    }
    head = (ss->hist_next + old - ss->hist_count % old) % old;
    rc = history_slots(pal, ss, n, err_code);
    if (rc != CMD_OK) return rc;
    ss->hist_next = (head + ss->hist_count) % n;
    return CMD_OK;
}
static IBASE_OVL_TEXT(set) int set_opt_history(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    int on, full, rc;
    uint32_t n;
    if (rt_kw_word(s, "TO\0", (int *)0) == 0) {
        xb_val v;
        double d;
        rc = xb_interp_eval(ip, s_skip_ws(s + 2), &v, err_code);
        if (rc != INTERP_OK) return rc;
        if (v.t != XB_N) { if (err_code) *err_code = 27; return -INTERP_ERR_EVAL; }
        d = v.u.n;
        if (d < 0.0 || d >= 16001.0) { if (err_code) *err_code = 46; return -INTERP_ERR_EVAL; }
        n = (uint32_t)d;
        if (n == 0u && ss->hist_cap && !ss->hist_zero) ss->hist_saved = ss->hist_cap;
        ss->hist_zero = 0;
        if (n == ss->hist_cap) return CMD_OK;
        full = history_full(ss);
        rc = history_slots(pal, ss, n, err_code);
        if (rc != CMD_OK) return rc;
        history_restart(ss, full);
        return CMD_OK;
    }
    if (parse_on_off(s, &on)) { if (err_code) *err_code = 10; return -INTERP_ERR_SYNTAX; }
    if (on && ss->history_on) return history_swap(pal, ss, err_code);
    ss->history_on = on;
    if (history_full(ss)) history_restart(ss, 1);
    return CMD_OK;
}

/* Using III+ U5-210/PDF 322, U5-235/PDF 347, U5-259/PDF 371. */
static IBASE_OVL_TEXT(set) int set_opt_onoff_ctx(xb_interp *ip, const char *s, int *err_code, int which)
{
    int on;
    xb_ctx *ctx=xb_interp_ctx(ip);
    if(parse_on_off(s,&on)) { if(err_code) *err_code=10; return -INTERP_ERR_SYNTAX; }
    if(which==0) ctx->set_heading=(uint8_t)on;
    else if(which==1) ctx->set_console=(uint8_t)on;
    else ctx->set_status=(uint8_t)on;
    return CMD_OK;
}
static IBASE_OVL_TEXT(set) int set_opt_heading(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{ (void)ss; return set_opt_onoff_ctx(ip,s,err_code,0); }
static IBASE_OVL_TEXT(set) int set_opt_console(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{ (void)ss; return set_opt_onoff_ctx(ip,s,err_code,1); }
static IBASE_OVL_TEXT(set) int set_opt_status(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    (void)ss;
    int rc=set_opt_onoff_ctx(ip,s,err_code,2);
    if(rc==CMD_OK)ibase_status_refresh(ip);
    return rc;
}
static IBASE_OVL_TEXT(set) int set_opt_help(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    int on;
    (void)ss;
    if(parse_on_off(s,&on)) { if(err_code) *err_code=10; return -INTERP_ERR_SYNTAX; }
    xb_interp_ctx(ip)->help_off=(uint8_t)!on;
    return CMD_OK;
}
/* SET MENU(S) and F1 share the editors' key-panel flag (forms-set-menu,
 * forms-set-menu2). The report designer uses F1 for the Report Format box. */
static IBASE_OVL_TEXT(set) int set_opt_menu(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    int on;
    (void)ss;
    if(parse_on_off(s,&on)) { if(err_code) *err_code=10; return -INTERP_ERR_SYNTAX; }
    xb_interp_ctx(ip)->menu_off=(uint8_t)!on;
    return CMD_OK;
}
static IBASE_OVL_TEXT(set) int set_opt_carry(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    int on;
    (void)ss;
    if(parse_on_off(s,&on)) { if(err_code) *err_code=10; return -INTERP_ERR_SYNTAX; }
    xb_interp_ctx(ip)->carry=(uint8_t)on;
    return CMD_OK;
}
static IBASE_OVL_TEXT(set) int set_opt_scoreboard(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    int on;
    ibase_pal_t *pal=xb_interp_pal(ip);
    xb_ctx *ctx=xb_interp_ctx(ip);
    (void)ss;
    if(parse_on_off(s,&on)) { if(err_code) *err_code=10; return -INTERP_ERR_SYNTAX; }
    ctx->scoreboard_off=(uint8_t)!on;
    if(pal->scoreboard && pal_console_attached(pal)) {
        pal->scoreboard(pal,on);
        ctx->screen_row=ctx->screen_col=0;
        ctx->screen_cleared=0;
    }
    return CMD_OK;
}

/* SET MEMOWIDTH TO <expN>. Ref: real III+ 1.1 captures set-mint/memowidth
 * (GOLD.OUT: errors 27/10/46) plus W2-mint probes: the operand is truncated
 * toward zero, < 8 (incl. 0, negatives, 7.9) is error 46, there is no upper
 * bound and the width kept is the low byte (256 -> 0, 300 -> 44, 1000 -> 232);
 * a missing TO is error 10, a non-numeric operand 27, and "SET MEMOWIDTH TO"
 * with no operand restores the default 50. */
static IBASE_OVL_TEXT(set) int set_opt_memowidth(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    xb_val v;
    int rc;
    double d;
    (void)ss;
    s = s_skip_ws(s);
    if(rt_kw_word(s,"TO\0",(int *)0)!=0) { if(err_code) *err_code=10; return -INTERP_ERR_SYNTAX; }
    s = s_skip_ws(s+2);
    if(*s=='\0') { xb_interp_ctx(ip)->memo_width1=0; xb_interp_ctx(ip)->memo_column=50u; return CMD_OK; }
    rc = xb_interp_eval(ip,s,&v,err_code);
    if(rc!=INTERP_OK) return rc;
    if(v.t!=XB_N) { if(err_code) *err_code=27; return -INTERP_ERR_EVAL; }
    d = v.u.n;
    if(d<8.0) { if(err_code) *err_code=46; return -INTERP_ERR_EVAL; }
    xb_interp_ctx(ip)->memo_width1 = (uint16_t)(((d>=4294967296.0 ? 0xFFFFFFFFu : (uint32_t)d) & 255u) + 1u);
    xb_interp_ctx(ip)->memo_column = d>=4294967296.0 ? 0xFFFFFFFFu : (uint32_t)d;
    return CMD_OK;
}

static IBASE_OVL_TEXT(set) int set_opt_color(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    return do_set_color(ip,ss,s,err_code);
}

/* SET DEVICE: set-commands.md section 3.4; only @SAY. Parsing is cold
 * (docs/design/ibase-overlays.md Sec 3); device/cursor state stays resident. */
static IBASE_OVL_TEXT(set) int set_opt_device(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    int device;
    (void)ss;
    if(rt_kw_word(s,"TO\0",(int *)0)!=0) {
        if(err_code) *err_code=10;
        return -INTERP_ERR_SYNTAX;
    }
    device=rt_kw_index(s_skip_ws(s+2),"SCREEN\0PRINT\0");
    if(device<0) { if(err_code) *err_code=10; return -INTERP_ERR_SYNTAX; }
    xb_interp_ctx(ip)->device_print=(uint8_t)device;
    if(device)xb_interp_ctx(ip)->printer_used=1;    /* STATUS names LPT1: from now on */
    return CMD_OK;
}

/* SET MARGIN TO <expN>: real III+ w2 set-mint/margin. Only the first
 * comma-separated expression is used; truncated toward zero; negative -> 0;
 * the value wraps as a signed 16-bit count (70000 -> 4464, 32768 -> 0).
 * Unverified: negatives below -1, values >= 2^32 (both read as 0). */
static IBASE_OVL_TEXT(set) int set_opt_margin(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    char expr[256];
    uint32_t n=0u,w;
    int depth=0,rc;
    char quote=0;
    xb_val v;
    double d;
    (void)ss;
    if(rt_kw_word(s,"TO\0",(int *)0)!=0) { if(err_code) *err_code=10; return -INTERP_ERR_SYNTAX; }
    s=s_skip_ws(s+2);
    for(;*s && n<sizeof expr-1u;s++) {
        if(quote) { if(*s==quote) quote=0; }
        else if(*s=='"' || *s=='\'') quote=*s;
        else if(*s=='(') depth++;
        else if(*s==')') depth--;
        else if(*s==',' && depth<=0) break;
        expr[n++]=*s;
    }
    while(n && s_isspace(expr[n-1])) n--;
    expr[n]=0;
    if(!n) { if(err_code) *err_code=10; return -INTERP_ERR_SYNTAX; }
    rc=xb_interp_eval(ip,expr,&v,err_code);
    if(rc!=INTERP_OK) return rc;
    if(v.t!=XB_N) { if(err_code) *err_code=27; return -INTERP_ERR_EVAL; }
    d=v.u.n;
    if(d<1.0 || d>=4294967296.0) d=0.0;
    w=(uint32_t)d&0xFFFFu;
    xb_interp_ctx(ip)->set_margin=(uint16_t)(w>=32768u?0u:w);
    return CMD_OK;
}
static IBASE_OVL_TEXT(set) int set_opt_print(xb_interp *ip, set_state *ss, const char *s, int *err_code)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    int on;
    (void)ss;
    if(parse_on_off(s,&on)) { if(err_code) *err_code=10; return -INTERP_ERR_SYNTAX; }
    if (on && (!pal->printout || pal->printout(pal, "", 0))) {
        if (err_code) *err_code = 126;
        return -INTERP_ERR_EVAL;
    }
    xb_interp_ctx(ip)->set_print=(uint8_t)on;
    return CMD_OK;
}

/* Procedure sources and active DO frames have one owner in proc.c. Pass the
 * registered SET PROCEDURE row along the command chain to that owner. */
static IBASE_OVL_TEXT(set) int set_opt_procedure(xb_interp *ip, set_state *ss, const char *s, int *ec)
{ (void)ip; (void)ss; (void)s; (void)ec; return CMD_UNKNOWN; }

/* View activation can open tables and call the resident USE implementation. */
static IBASE_OVL_TEXT(set) int set_opt_view(xb_interp *ip, set_state *ss, const char *s, int *ec)
{ (void)ip; (void)ss; (void)s; (void)ec; return CMD_UNKNOWN; }

/* Rows come from set_options.def: SET_OPT(KEYWORD, handler). */
#define SET_OPT(kw, fn) { kw, fn },
static const set_opt_row set_opts[] IBASE_OVL_DATA(set) = {
#include "set_options.def"
    { (const char *)0, (set_opt_fn)0 }
};
#undef SET_OPT
/* The keyword list in rt_kw_index form, in row order. */
#define SET_OPT(kw, fn) kw "\0"
static const char set_opt_kw[] =
#include "set_options.def"
    ;
#undef SET_OPT

/* The row index of `opt` (upper-cased), or -1: rt_kw_index over the rows. */
static IBASE_OVL_TEXT(set) int set_opt_lookup(const char *opt)
{
    return rt_kw_index(opt, set_opt_kw);
}

/*
 * set_cmd_hook: an xb_cmd_hook (interp.h). Dispatches the SET verb.
 * Returns CMD_OK (handled), CMD_UNKNOWN (not a SET verb), or a negative error.
 *
 * `verb` is always upper-cased by the executor's verb splitter. We only handle
 * verb == "SET"; everything else is CMD_UNKNOWN so the chain can continue.
 *
 * args: the remainder of the line after "SET", trimmed of leading blanks.
 * The first word of args is the sub-option (EXACT, DECIMALS, etc.).
 */
/* Overlay SET (initech-5etom.1; docs/design/ibase-overlays.md Sec 3): the
 * SET sub-option parser. set_cmd_hook (resident) claims the verb exactly as
 * before; everything after the claim runs here, unchanged. k is unused. */
/* Deliberate retained-pointer regressions for the runtime gates. */
static IBASE_OVL_TEXT(set) int set_ovl_entry(int k_unused, xb_interp *ip,
                                             const char *args, int *err_code)
{
    set_state  *ss;
    const char *s, *opt_start;
    char        opt[32];
    int         i, k, opt_len;

    if(k_unused==1) {
        ss=set_state_for(ip,(int *)0);
        if(!ss)return -INTERP_ERR_NOMEM;
        set_init_defaults(ip,ss);
        return INTERP_OK;
    }
    /* Find the set_state for this interpreter. */
    ss = set_state_for(ip, (int *)0);
    if (!ss) {
        if (err_code) *err_code = 0;
        return -INTERP_ERR_NOMEM;
    }

    /* Extract the sub-option name (first word of args, upper-cased). */
    s = s_skip_ws(args);
    opt_start = s;
    i = 0;
    while (*s != '\0' && !s_isspace(*s) && i < (int)(sizeof(opt) - 1)) {
        opt[i++] = s_up1(*s);
        s++;
    }
    opt[i] = '\0';
    opt_len = i;

    if (opt_len == 0) {
        /* bare "SET" with no sub-option: fail loud (INTERP_ERR_SYNTAX). */
        (void)opt_start;
        if (err_code) *err_code = 0;
        return -INTERP_ERR_SYNTAX;
    }

    /* Remainder after the sub-option keyword (leading blanks stripped). */
    s = s_skip_ws(s);

    /* ------------------------------------------------------------------ */
    /* Dispatch on the sub-option.                                         */
    /* ------------------------------------------------------------------ */

    k = set_opt_lookup(opt);
    if (k >= 0)
        return set_opts[k].fn(ip, ss, s, err_code);

    /* An unknown SET option (NEAR is dBASE IV / Clipper, not III+) is a
     * syntax error, #10: real III+ 1.1 SF-unknown and SF-errors. Real III+
     * forms-diag/badset.screen marks the operand after the option word. */
    xb_interp_ctx(ip)->error_tail = (uint16_t)rt_strlen(s);
    if (err_code) *err_code = 10;
    return -INTERP_ERR_SYNTAX;
}
IBASE_OVL_HEADER(set, IBASE_OVL_SET, set_ovl_entry);

static int set_cmd_hook(void *user, xb_interp *ip,
                        const char *verb, const char *args, int *err_code)
{
    int rc;
    (void)user;
    if (err_code) *err_code = 0;
    if (!ip || !verb) return CMD_UNKNOWN;

    /* Only handle the "SET" verb. */
    if (rt_kw_index(verb, "SET\0") != 0) return CMD_UNKNOWN;
    rc = IBASE_OVL_CALL(IBASE_OVL_SET, set_ovl_entry, 0, ip, args, err_code);
    /* USE can run the command chain. Return from the overlay before prompting. */
    if (rc == SET_NEEDS_TABLE) {
        int ready = xb_interp_ensure_table(ip, err_code);
        if (ready <= 0) return ready;
        rc = IBASE_OVL_CALL(IBASE_OVL_SET, set_ovl_entry, 0, ip, args, err_code);
    }
    return rc;
}

/* ===================================================================== */
/* Public API                                                             */
/* ===================================================================== */

/*
 * set_register: install the SET command hook into ip's command-hook chain and
 * initialise the set_state to the III+ 1.1 defaults.
 *
 * Returns INTERP_OK on success, -INTERP_ERR_NOMEM if the set-state registry is
 * full, -INTERP_ERR_DEPTH if the command-hook chain is full.
 */
int set_register(xb_interp *ip)
{
    set_state *ss;
    int is_new = 0;

    ss = set_state_for(ip, &is_new);
    if (!ss)
        return -INTERP_ERR_NOMEM;       /* registry full */

    /* set_register is the per-interpreter construction step, so it ALWAYS
     * applies the III+ defaults. The registry is keyed by address, and a new
     * interpreter made on a reused arena gets the SAME address as a freed one:
     * a hit is not "this interpreter's" state (initech-x5cc -- SET CENTURY ON
     * leaked from one host session into the next). */
    (void)is_new;
    {
        int ec=0;
        int rc=IBASE_OVL_CALL(IBASE_OVL_SET,set_ovl_entry,1,ip,"",&ec);
        if(rc)return rc;
    }

    return xb_interp_add_cmd_hook(ip, set_cmd_hook, (void *)0);
}

/* ===================================================================== */
/* Getters                                                                */
/* ===================================================================== */

int set_get_exact(xb_interp *ip)
{
    xb_ctx *ctx;
    if (!ip) return 0;
    ctx = xb_interp_ctx(ip);
    return ctx ? ctx->set_exact : 0;
}

int set_get_decimals(xb_interp *ip)
{
    set_state *ss;
    if (!ip) return 2;
    ss = set_state_for(ip, (int *)0);
    return ss ? ss->decimals : 2;
}

set_date_fmt set_get_date_fmt(xb_interp *ip)
{
    set_state *ss;
    if (!ip) return SET_DATE_AMERICAN;
    ss = set_state_for(ip, (int *)0);
    return ss ? ss->date_fmt : SET_DATE_AMERICAN;
}

int set_get_century(xb_interp *ip)
{
    set_state *ss;
    if (!ip) return 0;
    ss = set_state_for(ip, (int *)0);
    return ss ? ss->century : 0;
}

int set_get_talk(xb_interp *ip)
{
    set_state *ss;
    if (!ip) return 1;
    ss = set_state_for(ip, (int *)0);
    return ss ? ss->talk : 1;
}

int set_talk(xb_interp *ip, int on)
{
    set_state *ss = ip ? set_state_for(ip, (int *)0) : 0;
    int was = ss ? ss->talk : 1;
    if (ss) ss->talk = on;
    return was;
}

int set_get_safety(xb_interp *ip)
{
    set_state *ss;
    if (!ip) return 1;
    ss = set_state_for(ip, (int *)0);
    return ss ? ss->safety : 1;
}

int set_get_escape(xb_interp *ip)
{
    set_state *ss;
    if (!ip) return 1;
    ss = set_state_for(ip, (int *)0);
    return ss ? ss->escape : 1;
}

const set_state *set_get_state(xb_interp *ip)
{
    set_state *ss;
    if (!ip) return (const set_state *)0;
    ss = set_state_for(ip, (int *)0);
    return ss;
}
