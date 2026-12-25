/*
 * os/ibase/cmd/flow.c -- IBASE (InitechBase) statement executor + control flow.
 *                        Step S5.3 (Phase 5 interpreter SPINE).
 *
 * THE ARTIFACT (CLAUDE.md CLAUDE.md, The constitution): freestanding (-ffreestanding -nostdlib). Uses
 * ONLY <stdint.h> and the ibase/ engine headers. No libc, no int 0x21 -- all OS
 * contact is through the PAL carried by the interpreter. Memory is bump-allocated
 * from the PAL arena (no malloc). ASCII-clean (CLAUDE.md, The constitution). Fail loud (CLAUDE.md, The constitution).
 * Reproducible (CLAUDE.md, The constitution): pure function of (program text, interp state).
 *
 * dBASE III PLUS 1.1 ONLY (plan Sec 2.C).
 *
 * WHAT THIS IS (the S5.3 contract; see interp.h for the full doc):
 *   ibase_do(ip, prg) is the dot-prompt interpreter's STATEMENT layer. It splits
 *   the program text into logical lines, dispatches each command line on its
 *   leading verb, and runs the structured control-flow constructs:
 *       DO WHILE <logical> ... [LOOP] [EXIT] ... ENDDO
 *       IF <logical> ... [ELSE ...] ENDIF
 *       DO CASE  CASE <logical> ... [CASE ...] [OTHERWISE ...] ENDCASE
 *   plus the memvar verbs STORE <expr> TO <name> and "<name> = <expr>".
 *   Other verbs go to a registered command HOOK (S5.4..S5.7 extension point).
 *
 * GUARD-MUST-BE-LOGICAL: the condition of IF / DO WHILE / each DO CASE CASE is
 *   evaluated and MUST be Logical (XB_L). A non-Logical guard is fail-loud error
 *   #37 "Not a Logical expression." (XBEE_NOT_LOGICAL). NO truthiness.
 *
 * MEMVARS off workarea.c: at ibase_do entry we save the ctx's work-area
 *   resolve/user and install a COMPOSED resolver (memvars first, else delegate);
 *   restored on return. Every other ctx field is left untouched.
 *
 * Ref (CLAUDE.md, The constitution):
 *   - docs/plans/IBASE-implementation-plan.md S5.3 contract + Phase 5 header.
 *   - os/ibase/include/ibase/interp.h  (the S5.3 API this file implements).
 *   - os/ibase/include/ibase/eval.h    (xb_lex/xb_parse/xb_eval; xb_ctx.resolve;
 *                                       XBEE_NOT_LOGICAL = #37).
 *   - os/ibase/include/ibase/workarea.h(wa_resolve -- the delegate).
 *   - spec/ibase/dbase_msg_codes.tsv   (#16 unrecognized verb, #37 not logical).
 */

#include "ibase/lifetime.h"
#include <stdint.h>

#include "ibase/interp.h"
#include "ibase/workarea.h"
#include "ibase/eval.h"
#include "ibase/value.h"
#include "ibase/rt.h"
#include "ibase/pal.h"
#include "ibase/file_write.h"
#include "ibase/set.h"
#include "ibase/ovl.h"

/* ===================================================================== */
/* Tunables (bounded -- CLAUDE.md, The constitution fail-loud on overflow, never UB)           */
/* ===================================================================== */

#define FLOW_MAX_MEMVARS   256   /* live memory variables */
#ifndef FLOW_MEMVAR_ARENA
#define FLOW_MEMVAR_ARENA  6000u   /* III+ MVARSIZ default */
#endif
#define FLOW_MAX_NAME      11    /* dBASE memvar name: 10 chars + NUL */
#define FLOW_MAX_TOKS      128   /* per-expression token pool */
#define FLOW_MAX_NODES     128   /* per-expression node pool */
#define FLOW_MAX_LINELEN   255   /* genuine III+ C31 accepts 255 source bytes */
#ifndef FLOW_MAX_REGISTRY
# define FLOW_MAX_REGISTRY 16    /* host-test default; InitechDOS .COM build passes -DFLOW_MAX_REGISTRY=1 (ADR-0009 DEC-03) */
#endif
/* FLOW_MAX_REGISTRY: concurrent interpreters with flow state. Pure dimensioning
 * knob -- no target-only behavioral code paths (CLAUDE.md CLAUDE.md, The constitution). */
#define FLOW_MAX_SCOPE     64    /* max DO-call scope depth (CLAUDE.md, The constitution fail-loud cap;
                                  * the DO owner in proc.c enforces III+'s 20
                                  * total levels -- error 103; do-file-mint/depth) */

/* dBASE catalog ordinal used by the spine (not in eval.h). */
#define FLOW_MSG_UNRECOGNIZED 16  /* "Unrecognized command verb." */

/* ===================================================================== */
/* Flow state -- per interpreter, kept OUT of the opaque xb_interp struct  */
/* (workarea.c owns that file). A small static registry maps an xb_interp* */
/* to its flow_state, allocated lazily from the interp's PAL arena. The    */
/* engine is single-threaded cooperative; the registry is bounded + static.*/
/* ===================================================================== */

/* Memvar scope (S5.7).
 *   level     : the DO-call depth that created it; 0 is the dot prompt, whose
 *               variables are PUBLIC. A routine's own go when it returns.
 *   is_public : 1 = PUBLIC, never released by a RETURN.
 *   hid_by    : the level whose PRIVATE (or PARAMETERS by name) hides it, 0 =
 *               visible. PRIVATE creates nothing: a later assignment does, at
 *               the level that makes it, and the return uncovers what is hidden.
 *   alias     : a parameter passed by name IS the caller's variable: the slot
 *               it stands for, or -1.
 * All from genuine III+ 1.1 (audit-captures/initech-awop5).
 */
typedef struct {
    char     name[FLOW_MAX_NAME];  /* upper-cased, NUL-terminated */
    char     program[16];          /* creating .PRG, memory mint's last column */
    xb_val   val;                  /* C/M bytes live in the memvar arena */
    int      live;                 /* 0 = released slot */
    int      level;                /* DO-call depth at creation (0 = top) */
    int      is_public;            /* 1 = PUBLIC global (survives RETURN) */
    int      hid_by;               /* level that hides it; 0 = visible */
    int      alias;                /* slot a by-name parameter stands for */
} memvar;

typedef struct {
    /* memvar table */
    memvar    vars[FLOW_MAX_MEMVARS];
    int       nvars;               /* high-water count (slots may be !live) */
    char     *arena;               /* memvar byte arena (names copies + C/M) */
    uint32_t  arena_cap;
    uint32_t  arena_used;
    const char *program;

    /* scope (S5.7): the current DO-call nesting depth. A new memvar created by
     * STORE/= takes this level UNLESS the name is already visible (then the
     * visible one is modified -- memory-variables.md sec 3.1). PARAMETERS /
     * PRIVATE create vars AT this level. xb_interp_scope_leave drops every
     * level-> var and restores any it shadowed. (S5.7 scope model.) */
    int       cur_level;

    /* the registered command-hook CHAIN (S5.4..S5.7 extension point). Each
     * module appends one hook via xb_interp_add_cmd_hook; exec_command tries
     * them in order, each returning CMD_UNKNOWN to pass to the next. */
    xb_cmd_hook hooks[INTERP_MAX_CMD_HOOKS];
    void       *hook_users[INTERP_MAX_CMD_HOOKS];
    int         nhooks;
    int       (*key_handler)(xb_interp *, int *);
    int       (*program_error)(xb_interp *, int, const char *);
    int       (*line_escape)(xb_interp *);

    /* composed resolver bookkeeping: the saved work-area resolver */
    int  (*saved_resolve)(void *user, const char *name, uint16_t len, xb_val *out);
    void  *saved_user;

    int       last_error;          /* dBASE ordinal / interp_err of last run */
    const char *refused_verb;       /* resident name for DBASE.MSG #83 */
    int       str_range_reported;  /* preceding statement raised STR range */
} flow_state;

/* The registry. */
static xb_interp  *g_reg_key[FLOW_MAX_REGISTRY];
static flow_state *g_reg_val[FLOW_MAX_REGISTRY];
static int         g_reg_n;

/* flow_lookup: find the flow_state for `ip`, or NULL. */
static flow_state *flow_lookup(xb_interp *ip)
{
    int i;
    for (i = 0; i < g_reg_n; i++) {
        if (g_reg_key[i] == ip)
            return g_reg_val[i];
    }
    return (flow_state *)0;
}

/* flow_reset: clear a flow_state's memvar table + hook to the fresh-interp state. */
static void flow_reset(flow_state *fs)
{
    int i;
    fs->nvars        = 0;
    fs->arena_cap    = FLOW_MEMVAR_ARENA;
    fs->arena_used   = 0u;
    fs->nhooks       = 0;
    fs->key_handler  = 0;
    fs->program_error = 0;
    fs->line_escape  = 0;
    for (i = 0; i < INTERP_MAX_CMD_HOOKS; i++) {
        fs->hooks[i]      = (xb_cmd_hook)0;
        fs->hook_users[i] = (void *)0;
    }
    fs->saved_resolve = (int (*)(void *, const char *, uint16_t, xb_val *))0;
    fs->saved_user   = (void *)0;
    fs->last_error   = 0;
    fs->str_range_reported = 0;
    fs->cur_level    = 0;
    fs->program      = (const char *)0;
    for (i = 0; i < FLOW_MAX_MEMVARS; i++) {
        fs->vars[i].live      = 0;
        fs->vars[i].level     = 0;
        fs->vars[i].is_public = 0;
        fs->vars[i].hid_by    = 0;
        fs->vars[i].alias     = -1;
    }
}

/*
 * flow_state_for: get-or-create the flow_state for `ip`.
 *
 * The flow_state + memvar arena live in a STATIC pool (not the interp's PAL
 * arena) so they are never clobbered by an arena reset on xb_interp_free, and so
 * pointer-reuse (a remade interp at the same address) is handled deterministically
 * below. Static BSS is freestanding-legal (no malloc); the pool is bounded.
 *
 * Pointer-reuse / fresh-interp detection (the load-bearing correctness point):
 *   A freshly xb_interp_make'd interp has ctx->resolve == wa_resolve (set by
 *   wa_bind_ctx). Once this file drives it (ibase_do / a memvar store), we install
 *   flow_resolve and LEAVE it installed -- it delegates to the saved wa_resolve
 *   for fields, so field resolution is unchanged, and memvars persist across
 *   multiple ibase_do calls on the SAME interp. Therefore:
 *     - ctx->resolve == wa_resolve  -> this is a pristine interp (first use) OR a
 *       reused address for a NEW interp -> RESET the flow_state (drop stale memvars).
 *     - ctx->resolve == flow_resolve -> mid-lifetime continuation -> KEEP it.
 *   This distinguishes "second ibase_do on the same interp" (keep) from "a remade
 *   interp at the same pointer" (reset) without touching the opaque xb_interp.
 *
 * Returns NULL on registry overflow (fail loud at the call site).
 */
static int flow_resolve(void *user, const char *name, uint16_t len, xb_val *out);

static flow_state *flow_state_for(xb_interp *ip)
{
    IBASE_RETAIN(ip);
    static flow_state s_pool[FLOW_MAX_REGISTRY];
    static char       s_arena[FLOW_MAX_REGISTRY][FLOW_MEMVAR_ARENA];
    flow_state *fs;
    xb_ctx *ctx;
    int slot;

    if (!ip)
        return (flow_state *)0;

    ctx = xb_interp_ctx(ip);

    fs = flow_lookup(ip);
    if (fs) {
        /* a HIT: reset iff the interp looks pristine/remade (resolve restored to
         * the work-area resolver), else keep it (memvars persist within a life). */
        if (ctx && ctx->resolve != flow_resolve) {
            char *keep_arena = fs->arena;
            flow_reset(fs);
            fs->arena = keep_arena;
        }
        return fs;
    }

    if (g_reg_n >= FLOW_MAX_REGISTRY)
        return (flow_state *)0;     /* too many live interpreters: fail loud */

    slot = g_reg_n;
    fs = &s_pool[slot];
    fs->arena = s_arena[slot];
    flow_reset(fs);

    IBASE_RETAIN(ip);
    g_reg_key[g_reg_n] = ip;
    g_reg_val[g_reg_n] = fs;
    g_reg_n++;
    return fs;
}

/* ===================================================================== */
/* Small ASCII helpers (freestanding; no libc)                            */
/* ===================================================================== */

static char fl_up1(char c)
{
    if (c >= 'a' && c <= 'z')
        return (char)(c - 'a' + 'A');
    return c;
}

static int fl_isspace(char c)
{
    return c == ' ' || c == '\t';
}

/* case-insensitive equality of two NUL-terminated strings. */
static int fl_ci_eq(const char *a, const char *b)
{
    uint32_t i = 0;
    for (;;) {
        char ca = fl_up1(a[i]);
        char cb = fl_up1(b[i]);
        if (ca != cb)
            return 0;
        if (ca == '\0')
            return 1;
        i++;
    }
}

/* case-insensitive equality of NUL-terminated `a` vs byte-slice (b,blen). */
static int fl_ci_eq_n(const char *a, const char *b, uint32_t blen)
{
    uint32_t i;
    for (i = 0; i < blen; i++) {
        if (a[i] == '\0')
            return 0;
        if (fl_up1(a[i]) != fl_up1(b[i]))
            return 0;
    }
    return a[i] == '\0';
}

/* ===================================================================== */
/* Memvar table                                                           */
/* ===================================================================== */

/* memvar_find_n: the variable the visible name (name,len) stands for, or -1;
 * memvar_record: the record itself, which may be a parameter's alias. */
static int memvar_record(flow_state *fs, const char *name, uint32_t len)
{
    int i;
    for (i = 0; i < fs->nvars; i++) {
        if (fs->vars[i].live && !fs->vars[i].hid_by && fl_ci_eq_n(fs->vars[i].name, name, len))
            return i;
    }
    return -1;
}
static int memvar_find_n(flow_state *fs, const char *name, uint32_t len)
{
    int slot = memvar_record(fs, name, len);
    return slot >= 0 && fs->vars[slot].alias >= 0 ? fs->vars[slot].alias : slot;
}
static int memvar_find(flow_state *fs, const char *name)
{
    return memvar_find_n(fs, name, rt_strlen(name));
}

/*
 * memvar_set: create-or-update memvar `name` with value `v`. C/M bytes are copied
 * into the memvar arena (so the memvar outlives the eval scratch). Returns
 * INTERP_OK or a negative interp_err.
 */
static void memvar_program(memvar *v, const char *s)
{
    unsigned n = 0;
    if (s) while (s[n] && n < sizeof(v->program)-1) {
        v->program[n] = s[n]; n++;
    }
    v->program[n] = 0;
}

static int memvar_reclaim(flow_state *fs, int slot, xb_val *value)
{
    int i;
    uint32_t used = 0u;
    /* Bounded scratch on the 64 KiB program stack (memory_map.h); no second
     * resident arena in the .COM's 64 KiB BSS reserve (ibase.ld). */
    char compact[FLOW_MEMVAR_ARENA];
    /* Preflight before moving anything: exhaustion leaves every value intact. */
    for (i = 0; i < fs->nvars; i++) {
        const xb_val *v = &fs->vars[i].val;
        if (i != slot && fs->vars[i].live && (v->t == XB_C || v->t == XB_M))
            used += v->u.c.len;
    }
    if (value->t == XB_C || value->t == XB_M) used += value->u.c.len;
    if (used > fs->arena_cap) return -INTERP_ERR_NOMEM;
    used = 0u;
    for (i = 0; i < fs->nvars; i++) {
        xb_val *v = &fs->vars[i].val;
        if (i != slot && fs->vars[i].live && (v->t == XB_C || v->t == XB_M)) {
            if (v->u.c.len) rt_memcpy(compact + used, v->u.c.p, v->u.c.len);
            v->u.c.p = fs->arena + used;
            used += v->u.c.len;
        }
    }
    /* value may alias ANY old variable, including the replaced one. The
     * old arena stays untouched until all copies, including this one, finish. */
    if (value->t == XB_C || value->t == XB_M) {
        if (value->u.c.len) rt_memcpy(compact + used, value->u.c.p, value->u.c.len);
        value->u.c.p = fs->arena + used;
        used += value->u.c.len;
    }
    rt_memcpy(fs->arena, compact, used);
    fs->arena_used = used;
    return INTERP_OK;
}

/* A free slot for a new variable, or -1: a released one if any. */
static int memvar_slot(flow_state *fs)
{
    int i;
    for (i = 0; i < fs->nvars; i++)
        if (!fs->vars[i].live) return i;
    return fs->nvars < FLOW_MAX_MEMVARS ? fs->nvars++ : -1;
}
/* Make `slot` the current level's variable `name`. */
static void memvar_create(flow_state *fs, int slot, const char *name)
{
    memvar *m = &fs->vars[slot];
    uint32_t i;
    for (i = 0; name[i]; i++) m->name[i] = fl_up1(name[i]);
    m->name[i]   = '\0';
    m->live      = 1;
    m->level     = fs->cur_level;
    m->is_public = !fs->cur_level;
    m->hid_by    = 0;
    m->alias     = -1;
    memvar_program(m, m->is_public ? (const char *)0 : fs->program);
}
static int memvar_name_ok(const char *name)
{
    /* Using III+ U1-2: a name begins with a letter (STORE 1 TO 5 is #10,
     * real III+ 1.1 SF-errors) and has at most 10 characters. */
    return (unsigned)((name[0] | 32) - 'a') <= 25u && rt_strlen(name) < FLOW_MAX_NAME;
}

static int memvar_set(flow_state *fs, const char *name, const xb_val *v)
{
    int slot;
    xb_val value = *v;

    if (!memvar_name_ok(name)) return -INTERP_ERR_SYNTAX;

    slot = memvar_find(fs, name);
    if (slot < 0) {
        /* A name not visible is created private to the current level; a visible
         * one is changed where it is (memory-variables.md sec 3.1). */
        slot = memvar_slot(fs);
        if (slot < 0) return -INTERP_ERR_DEPTH;
        fs->vars[slot].val = xb_u();
        if (memvar_reclaim(fs, slot, &value) != INTERP_OK)
            return -INTERP_ERR_NOMEM;
        memvar_create(fs, slot, name);
    } else if (memvar_reclaim(fs, slot, &value) != INTERP_OK) {
        return -INTERP_ERR_NOMEM;
    }

    /* copy the value; for C/M, copy the bytes into the memvar arena. */
    fs->vars[slot].val = value;
    /* A stored number has ten integer columns whatever the literal (real III+
     * DML-02/03, PROG-04/05). One of 1E10 or more keeps its own width there,
     * and so do infinity and NaN (argpicture/GOLD.OUT: LOG(-100) 7 -> 10);
     * the decimals are added again (audit-captures/initech-nfxpx). */
    if (fs->vars[slot].val.t == XB_N) {
        xb_val *stored = &fs->vars[slot].val;
        unsigned dec = stored->num_dec, columns = 10;
        if (!(stored->u.n < 1e10 && stored->u.n > -1e10))
            columns = stored->num_width;
        columns += dec ? dec + 1 : 0;
        stored->num_width = (uint16_t)(columns > 255 ? 255 : columns);
    }
    return INTERP_OK;
}

/* Using III+ U7 [22] Out of memory variable slots / [21] Out of memory
 * variable memory; a bad name is a syntax error [10]. */
static int fl_memvar_fail(int rc, int *ec)
{
    if (ec) *ec = rc == -INTERP_ERR_DEPTH ? 22 : rc == -INTERP_ERR_NOMEM ? 21 : 10;
    return rc;
}

/* ===================================================================== */
/* The COMPOSED resolver: memvars first, else the saved work-area resolver */
/* ===================================================================== */

/*
 * flow_resolve: the xb_ctx.resolve hook installed for the duration of ibase_do.
 * `user` is the flow_state*. Checks the memvar table first (memvars shadow
 * fields by dBASE precedence in a program context? -- dBASE actually resolves
 * FIELDS before memvars when a table is open; but a name that is a memvar and NOT
 * a field must still resolve. We check the field delegate FIRST so that an open
 * table's field wins on a name collision, matching dBASE's field-precedence, then
 * fall back to memvars). If the delegate binds the name, use it; else look up the
 * memvar table; else unbound.
 */
static int flow_resolve(void *user, const char *name, uint16_t len, xb_val *out)
{
    flow_state *fs = (flow_state *)user;
    int slot;

    if (!fs || !out)
        return 1;

    /* M->name always names the memory variable, even when the selected table
     * has a field of that name (real III+ screen-mint forms-f13b: with FORM
     * open, `GET M->FC` edits the variable FC and FORM.DBF is unchanged). */
    {
        uint16_t i = 0;
        if (len > 3 && (name[0] == 'M' || name[0] == 'm')) {
            i = 1;
            while (i < len && name[i] == ' ') i++;
            if (i + 1 < len && name[i] == '-' && name[i+1] == '>') {
                i += 2;
                while (i < len && name[i] == ' ') i++;
                if (i < len) {
                    slot = memvar_find_n(fs, name + i, (uint32_t)(len - i));
                    if (slot >= 0) { *out = fs->vars[slot].val; return 0; }
                    return 1;
                }
            }
        }
    }

    /* 1) fields of the selected open table win (dBASE field precedence). */
    if (fs->saved_resolve) {
        if (fs->saved_resolve(fs->saved_user, name, len, out) == 0)
            return 0;
    }

    /* 2) otherwise, a memory variable. */
    slot = memvar_find_n(fs, name, (uint32_t)len);
    if (slot >= 0) {
        *out = fs->vars[slot].val;
        return 0;
    }

    return 1;  /* unbound */
}

/* ===================================================================== */
/* Expression evaluation through the (already installed) ctx              */
/* ===================================================================== */

/*
 * eval_guard: evaluate `expr` and REQUIRE a Logical result. *truth gets 0/1.
 * A non-Logical result is fail-loud error #37 (XBEE_NOT_LOGICAL): returns
 * -INTERP_ERR_EVAL with *ec = XBEE_NOT_LOGICAL. THE headline S5.3 rule -- no
 * truthiness. (plan S5.3; dbase_msg_codes.tsv #37.)
 */
static int eval_guard(xb_interp *ip, const char *expr, int *truth, int *ec)
{
    return xb_interp_cond(ip, expr, truth, ec);   /* #37 when not Logical */
}

/* ===================================================================== */
/* Line model: split the program into trimmed logical lines               */
/* ===================================================================== */

typedef struct {
    const char *p;     /* start of the trimmed line content (into source) */
    uint32_t    len;   /* trimmed byte length (no leading/trailing blanks) */
    const char *source;
    uint32_t    source_len; /* original spelling for LIST HISTORY */
} flow_line;

/*
 * is_comment_line: a dBASE comment line begins with '*' (after leading blanks) or
 * with the "NOTE" keyword. A "&&" inline comment is stripped by trim_line.
 */
static int is_comment_line(const char *p, uint32_t len)
{
    if (len == 0u)
        return 1;                       /* blank line: skip */
    if (p[0] == '*')
        return 1;
    if (len >= 4u && fl_up1(p[0]) == 'N' && fl_up1(p[1]) == 'O' &&
        fl_up1(p[2]) == 'T' && fl_up1(p[3]) == 'E' &&
        (len == 4u || fl_isspace(p[4])))
        return 1;
    return 0;
}

/*
 * split_lines: keep the source span for history and the trimmed command for
 * execution. III+ F29 retains NOTE and && statements and omits * and blank
 * lines. Inline && comments outside literals are dropped for execution.
 * Returns the line count, or -1 if the supplied count bound is exceeded.
 */
static int split_lines(const char *prg, uint32_t plen, flow_line *lines, int cap)
{
    int n = 0;
    uint32_t i = 0;

    while (i < plen && prg[i] != '\0') {
        uint32_t start = i, end;
        char quote = 0;
        uint32_t content_end = 0;  /* end before any '&&' inline comment */
        int saw_comment = 0;
        uint32_t j;

        /* find the end of this physical line (LF) tracking string state. */
        while (i < plen && prg[i] != '\0' && prg[i] != '\n') {
            char c = prg[i];
            if (!saw_comment) {
                if (!rt_literal_byte(c, &quote) &&
                    c == '&' && i + 1u < plen && prg[i + 1] == '&') {
                    saw_comment = 1;
                    content_end = i;    /* comment starts here */
                }
            }
            i++;
        }
        uint32_t source_end = i;
        while(source_end>start && (prg[source_end-1]=='\r' || fl_isspace(prg[source_end-1])))source_end--;
        end = saw_comment ? content_end : i;
        if (i < plen && prg[i] == '\n')
            i++;                        /* consume the LF */

        /* trim trailing CR + blanks. */
        while (end > start &&
               (prg[end - 1] == '\r' || fl_isspace(prg[end - 1])))
            end--;
        /* trim leading blanks. */
        j = start;
        while (j < end && fl_isspace(prg[j]))
            j++;

        if((j==end && !saw_comment) || (j<end && prg[j]=='*'))continue;

        if (n >= cap)
            return -1;                  /* program too large: fail loud */
        if (lines) {                    /* NULL lines = count-only pass */
            lines[n].p   = prg + j;
            lines[n].len = is_comment_line(prg+j,end-j)?0:end-j;
            lines[n].source = prg + start;
            lines[n].source_len = source_end - start;
        }
        n++;
    }
    return n;
}

/*
 * copy_line: copy line `ln` into `buf` (cap bytes) as a NUL-terminated working
 * string. Returns 0, or -1 if it would overflow (fail loud).
 */
static int copy_line(const flow_line *ln, char *buf, uint32_t cap)
{
    if (ln->len + 1u > cap)
        return -1;
    rt_memcpy(buf, ln->p, ln->len);
    buf[ln->len] = '\0';
    return 0;
}

/* ===================================================================== */
/* Verb extraction                                                        */
/* ===================================================================== */

/*
 * split_verb: from a NUL-terminated trimmed line, copy the leading word
 * (upper-cased) into `verb` (vcap bytes) and set *args to the remainder (the
 * pointer past the verb and the following blanks). Verb chars are letters; a
 * '?'/'??' verb is taken whole. Returns the verb length.
 */
static uint32_t split_verb(const char *line, char *verb, uint32_t vcap,
                           const char **args)
{
    uint32_t i = 0, v = 0;

    /* skip leading blanks (caller trimmed, but be safe). */
    while (line[i] != '\0' && fl_isspace(line[i]))
        i++;

    /* '!' is RUN's punctuation synonym (HELP.DBS _RUN/!; initech-n8q8). */
    if (line[i] == '!' || line[i] == '@') {
        /* say-get-read.md: @ is a punctuation command, including @2,3. */
        if (v < vcap - 1) verb[v++] = line[i];
        i++;
    } else
    /* the '?' / '??' display verbs are punctuation, not letters. */
    if (line[i] == '?') {
        if (v < vcap - 1) verb[v++] = '?';
        i++;
        if (line[i] == '?') {
            if (v < vcap - 1) verb[v++] = '?';
            i++;
        }
    } else {
        while (line[i] != '\0' && !fl_isspace(line[i]) &&
               line[i] != '=' ) {
            /* '=' terminates the verb so "X=1" splits as verb "X" -- but an
             * assignment is detected before this is called; here a verb is an
             * alpha run. Stop at the first non-alnum/underscore too. */
            char c = line[i];
            int wordch = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                         (c >= '0' && c <= '9') || c == '_';
            if (!wordch)
                break;
            if (v < vcap - 1)
                verb[v++] = fl_up1(c);
            i++;
        }
    }
    verb[v] = '\0';

    while (line[i] != '\0' && fl_isspace(line[i]))
        i++;
    *args = line + i;
    return v;
}

/* ===================================================================== */
/* Assignment detection: "<name> = <expr>"                                */
/* ===================================================================== */

/*
 * detect_assign: if `line` is a memvar assignment "<name> = <expr>", write the
 * name (upper-cased, NUL-terminated) into `name` (ncap) and set *rhs to the
 * expression (past '='). Returns 1 if it is an assignment, 0 otherwise.
 *
 * A bare identifier followed by a single '=' (not "==", and not a relational at
 * top level) is an assignment. We require: an identifier (letter/underscore start)
 * then blanks then exactly one '=' that is NOT followed by '=' (== is a lex error
 * anyway) and not preceded by < > (handled because we stop at '=').
 */
static int detect_assign(const char *line, char *name, uint32_t ncap,
                         const char **rhs)
{
    uint32_t i = 0, n = 0;
    char c0;

    while (line[i] != '\0' && fl_isspace(line[i]))
        i++;

    c0 = line[i];
    if (!((c0 >= 'A' && c0 <= 'Z') || (c0 >= 'a' && c0 <= 'z') || c0 == '_'))
        return 0;                       /* not an identifier start */

    while (line[i] != '\0') {
        char c = line[i];
        int wordch = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                     (c >= '0' && c <= '9') || c == '_';
        if (!wordch)
            break;
        if (n < ncap - 1)
            name[n++] = fl_up1(c);
        i++;
    }
    name[n] = '\0';

    while (line[i] != '\0' && fl_isspace(line[i]))
        i++;

    if (line[i] != '=')
        return 0;                       /* no '=' after the name */
    if (line[i + 1] == '=')
        return 0;                       /* "==" is not III+ (lex error elsewhere) */
    i++;                                /* consume '=' */
    while (line[i] != '\0' && fl_isspace(line[i]))
        i++;
    *rhs = line + i;
    return 1;
}

/* ===================================================================== */
/* STORE <expr> TO <name>[, <name>...]                                    */
/* ===================================================================== */

/*
 * exec_store: handle STORE <expr> TO <name>. `args` is everything after STORE.
 * Returns INTERP_OK or a negative error (with *ec the detail).
 *
 * Grammar: STORE <expr> TO <namelist>. We scan for the " TO " keyword at the top
 * level (outside string literals), split, evaluate the expression, and store to
 * each comma-separated name.
 */
static int find_to_kw(const char *s, uint32_t *to_at)
{
    char quote = 0;
    uint32_t i = 0;
    char prev = ' ';
    for (i = 0; s[i] != '\0'; i++) {
        char c = s[i];
        if (rt_literal_byte(c, &quote)) { prev = c; continue; }
        /* match a whole-word " TO " (blank-delimited). */
        if ((fl_isspace(prev)) &&
            (fl_up1(c) == 'T') && (fl_up1(s[i + 1]) == 'O') &&
            (!s[i + 2] || fl_isspace(s[i + 2]))) {
            *to_at = i;
            return 1;
        }
        prev = c;
    }
    return 0;
}

/* The variable name at *p: a letter, then up to 10 letters, digits and
 * underscores in all. *p moves past it and the blanks after; 0 if none. */
uint32_t ibase_take_name(const char **p, char *nm)
{
    const char *q = *p;
    uint32_t n = 0;
    if ((unsigned)((*q | 32) - 'a') <= 25u)
        while (n < FLOW_MAX_NAME - 1 &&
               ((unsigned)((*q | 32) - 'a') <= 25u || (*q >= '0' && *q <= '9') || *q == '_'))
            nm[n++] = fl_up1(*q++);
    nm[n] = '\0';
    while (fl_isspace(*q)) q++;
    *p = q;
    return n;
}
/* RELEASE, PUBLIC and PRIVATE take names parted by a comma or a blank, act on
 * each as it is read and stop with #10 at anything else
 * (audit-captures/initech-jyobe). No name at all is no error. */
int ibase_name_list(xb_interp *ip, const char *p,
                    int (*each)(xb_interp *, const char *, int *), int *ec)
{
    char nm[FLOW_MAX_NAME];
    while (fl_isspace(*p)) p++;
    while (*p) {
        int rc;
        if (!ibase_take_name(&p, nm)) { if (ec) *ec = 10; return -INTERP_ERR_SYNTAX; }
        rc = each(ip, nm, ec);
        if (rc != INTERP_OK) return rc;
        if (*p == ',') { p++; while (fl_isspace(*p)) p++; }
    }
    return INTERP_OK;
}

/* Genuine III+ 1.1 (tests/audit-captures/initech-qdkwh): with TALK ON an
 * assignment or STORE prints the stored value on its own line, rendered as ?
 * renders it; STORE to several names prints it once. */
static void fl_talk_value(xb_interp *ip, const xb_val *v)
{
    char line[FLOW_MAX_LINELEN + 8];
    uint32_t pos = 2u;
    xb_ctx *ctx = xb_interp_ctx(ip);
    if (!ctx->render_val || !set_get_talk(ip)) return;
    line[0] = '\r'; line[1] = '\n';
    ctx->render_val(line, &pos, sizeof line, v, ctx, 1);
    xb_interp_output(ip, line, pos);
}

/* STORE and = refuse a memo field and leave the variable as it was
 * (genuine III+ 1.1, audit-captures/initech-iisps). */
static int fl_assign(flow_state *fs, const char *name, const xb_val *v, int *ec)
{
    int rc;
    if (v->t == XB_M) { if (ec) *ec = XBEE_MEMO_EXPR; return -INTERP_ERR_EVAL; }
    rc = memvar_set(fs, name, v);
    return rc == INTERP_OK ? rc : fl_memvar_fail(rc, ec);
}

/* Evaluate the first complete expression of `s`: 1 when more follows it. */
static int fl_eval_first(xb_interp *ip, const char *s, xb_val *v, int *ec)
{
    char part[FLOW_MAX_LINELEN + 1];
    const char *end = s + rt_strlen(s), *stop = xb_expr_end(s, end);
    int rc;
    rt_memcpy(part, s, (uint32_t)(stop - s));
    part[stop - s] = '\0';
    rc = xb_interp_eval(ip, part, v, ec);
    if (rc != INTERP_OK) return rc;
    while (stop < end && fl_isspace(*stop)) stop++;
    return stop < end;
}

static int exec_store(xb_interp *ip, flow_state *fs, const char *args, int *ec)
{
    char exprbuf[FLOW_MAX_LINELEN + 1];
    const char *namelist;
    uint32_t to_at, elen;
    xb_val v;
    int rc;

    if (!find_to_kw(args, &to_at)) {
        /* The value comes first, then the missing TO (#36). */
        rc = fl_eval_first(ip, args, &v, ec);
        if (rc < 0) return rc;
        if (ec) *ec = 36;
        return -INTERP_ERR_SYNTAX;
    }

    /* expression = args[0 .. to_at), trimmed. */
    elen = to_at;
    while (elen > 0u && fl_isspace(args[elen - 1]))
        elen--;
    if (elen == 0u) { if (ec) *ec = 12; return -INTERP_ERR_EVAL; }  /* TO is taken for a variable */
    if (elen > FLOW_MAX_LINELEN)
        return -INTERP_ERR_SYNTAX;
    rt_memcpy(exprbuf, args, elen);
    exprbuf[elen] = '\0';

    rc = xb_interp_eval(ip, exprbuf, &v, ec);
    if (rc != INTERP_OK)
        return rc;

    /* namelist = past " TO " . */
    namelist = args + to_at + 2;        /* skip TO */
    while (*namelist != '\0' && fl_isspace(*namelist))
        namelist++;

    /* Each name is stored as it is read (audit-captures/initech-jyobe). */
    for (;;) {
        char nm[FLOW_MAX_NAME];
        if (!ibase_take_name(&namelist, nm)) { if (ec) *ec = 10; return -INTERP_ERR_SYNTAX; }
        rc = fl_assign(fs, nm, &v, ec);
        if (rc != INTERP_OK) return rc;
        if (*namelist != ',') break;
        namelist++;
        while (fl_isspace(*namelist)) namelist++;
    }
    if (*namelist) { if (ec) *ec = 10; return -INTERP_ERR_SYNTAX; }
    fl_talk_value(ip, &v);
    if (ec) *ec = 0;
    return INTERP_OK;
}

/* ===================================================================== */
/* Block matching: find the structural partner of an opener               */
/* ===================================================================== */

/* Line-keyword classification (the leading verb of a trimmed line). */
typedef enum {
    LK_OTHER = 0,
    LK_COMMENT,
    LK_IF, LK_ELSE, LK_ENDIF,
    LK_DOWHILE, LK_ENDDO,
    LK_DOCASE, LK_CASE, LK_OTHERWISE, LK_ENDCASE,
    LK_LOOP, LK_EXIT
} line_kind;

/*
 * line_classify: identify a control-flow keyword at the start of `line`
 * (NUL-terminated, trimmed). Returns LK_OTHER for a plain command line.
 * Sets *rest to the bytes after the keyword (the guard expression for
 * IF/DO WHILE/CASE), trimmed of leading blanks.
 */
static line_kind line_classify(const char *line, const char **rest)
{
    char verb[16];
    const char *args;
    (void)split_verb(line, verb, sizeof(verb), &args);
    *rest = args;

    /* keyword -> kind, one table walk (kinds in table order; DO last). */
    static const uint8_t kinds[] = {
        LK_IF, LK_ELSE, LK_ENDIF, LK_ENDDO, LK_CASE, LK_OTHERWISE,
        LK_ENDCASE, LK_LOOP, LK_EXIT
    };
    int k = rt_kw_index(verb, "IF\0ELSE\0ENDIF\0ENDDO\0CASE\0OTHERWISE\0"
                              "ENDCASE\0LOOP\0EXIT\0DO\0");
    if (k < 0) return LK_OTHER;
    if (k < (int)sizeof(kinds)) return (line_kind)kinds[k];
    {
        /* DO WHILE / DO CASE vs DO <proc> (a hook verb). */
        char w2[16];
        const char *a2;
        (void)split_verb(args, w2, sizeof(w2), &a2);
        k = rt_kw_index(w2, "WHILE\0CASE\0");
        if (k < 0) return LK_OTHER;  /* DO <proc> -> S5.7 hook */
        *rest = a2;
        return k == 0 ? LK_DOWHILE : LK_DOCASE;
    }
}

/*
 * The executor walks the line array recursively. A block runs from a start index
 * to (but not including) a terminator. We pre-resolve nesting by scanning.
 */

/* Control-signal returned up the recursion to implement LOOP / EXIT. */
typedef enum {
    SIG_NONE = 0,   /* normal completion of the statement list */
    SIG_LOOP,       /* a LOOP fired: restart the innermost DO WHILE */
    SIG_EXIT        /* an EXIT fired: break the innermost DO WHILE */
} flow_signal;

/* Forward decl: classified line array shared by the executor. Guard/operand text
 * is re-derived per use from the line (line_classify), so it is not cached here. */
typedef struct {
    xb_interp  *ip;
    flow_state *fs;
    flow_line  *lines;
    line_kind  *kind;          /* per-line classification */
    int         nlines;
    int         recovered;     /* the last error was answered at recovery */
} flow_prog;

/* Forward decl of the recursive runner. */
static int run_block(flow_prog *fp, int from, int to, flow_signal *sig, int *ec);
static int fl_escape(flow_prog *fp, int *ec);
static int fl_trap(xb_interp *ip, int rc, int *ec);
static int fl_catalog(xb_interp *ip, int rc, int ec);

static int fl_history(flow_prog *fp,int line,int *ec)
{
    const flow_line *source=&fp->lines[line];
    /* The dot prompt recorded its own line (ibase_main.c repl_loop). */
    if(xb_interp_ctx(fp->ip)->dot_command)return INTERP_OK;
    return set_history_record(fp->ip,source->source,source->source_len,ec);
}

/*
 * match_block_end: given an opener at index `start`, return the index of its
 * matching terminator (ENDIF for IF, ENDDO for DO WHILE, ENDCASE for DO CASE),
 * accounting for nesting. Returns -1 (unmatched) -> fail loud structure error.
 */
static int match_block_end(flow_prog *fp, int start)
{
    line_kind open = fp->kind[start];
    int depth = 0, i;
    line_kind want_end;
    if (open == LK_IF)        want_end = LK_ENDIF;
    else if (open == LK_DOWHILE) want_end = LK_ENDDO;
    else if (open == LK_DOCASE)  want_end = LK_ENDCASE;
    else return -1;

    for (i = start; i < fp->nlines; i++) {
        line_kind k = fp->kind[i];
        if (k == LK_IF || k == LK_DOWHILE || k == LK_DOCASE) {
            if (i != start) depth++;
        } else if (k == LK_ENDIF || k == LK_ENDDO || k == LK_ENDCASE) {
            if (depth == 0) {
                return (k == want_end) ? i : -1;  /* mismatched terminator */
            }
            depth--;
        }
    }
    return -1;
}

/*
 * find_top_level: within [from,to), find the first line whose kind is one of
 * `a`/`b`/`c` at the SAME nesting depth as `from` (depth 0 relative to from).
 * Used to find ELSE (within an IF body) and CASE/OTHERWISE (within DO CASE).
 * Returns the index, or -1 if none at top level. Pass LK_OTHER for an unused
 * slot -- LK_OTHER is NEVER matched (it is the "plain command line" kind, which
 * must not be a search target, or every body line would falsely match).
 */
static int find_top_level(flow_prog *fp, int from, int to,
                          line_kind a, line_kind b, line_kind c)
{
    int depth = 0, i;
    for (i = from; i < to; i++) {
        line_kind k = fp->kind[i];
        if (k == LK_IF || k == LK_DOWHILE || k == LK_DOCASE) {
            depth++;
        } else if (k == LK_ENDIF || k == LK_ENDDO || k == LK_ENDCASE) {
            depth--;
        } else if (depth == 0 && k != LK_OTHER &&
                   (k == a || k == b || k == c)) {
            return i;
        }
    }
    return -1;
}

/* ===================================================================== */
/* Command dispatch for a single (non-control-flow) statement             */
/* ===================================================================== */

/*
 * exec_command: dispatch one plain command line (already known to be LK_OTHER).
 *   1. assignment "<name> = <expr>"     -> memvar store
 *   2. STORE <expr> TO <namelist>       -> memvar store
 *   3. SELECT n / SELECT <alias>        -> work-area select (spine has the engine)
 *   4. RELEASE ALL                      -> drop memvars
 *   5. otherwise -> the registered command hook (S5.4..S5.7); CMD_UNKNOWN ->
 *      fail loud #16.
 */
/* SAVE/RESTORE scalar records. Using III+ U5-180/181/187; DML-09/10
 * and mint-001 .MEM bytes. 0x12 is the real DO level (DML-09 = 2),
 * not an invented reserved zero. Transient pool pointers are never written. */
/* The skeleton of ALL LIKE/EXCEPT in RELEASE, SAVE and PRIVATE: ? any one character, * any rest
 * (Using III+ U5-195). The name is upper case; the skeleton is folded. */
static int fl_skel_match(const char *k, const char *name)
{
    for (; *k && !fl_isspace(*k); k++, name++) {
        if (*k == '*') return 1;
        if (!*name) return 0;
        if (*k != '?' && fl_up1(*k) != *name) return 0;
    }
    return *name == 0;
}
static IBASE_OVL_TEXT(memfile) int fl_memfail(int *ec,int code) {if(ec)*ec=code;return -INTERP_ERR_EVAL;}
/* SAVE takes TO <file> and ALL LIKE|EXCEPT <skeleton>, RESTORE takes FROM <file>
 * and ADDITIVE, in any order; anything else is #36 (audit-captures/initech-cu7ix).
 * Returns the error number, 0 for none. */
static IBASE_OVL_TEXT(memfile) int fl_memclauses(const char *s,int restore,char *name,int *dot,
                                                 const char **skel,int *flag)
{
    unsigned n=0;
    int k;
    *dot=0;*skel=0;*flag=0;name[0]=0;
    while(fl_isspace(*s))s++;
    while(*s) {
        if(!n && rt_kw_word(s,restore?"FROM\0":"TO\0",(int *)0)==0) {
            while(*s && !fl_isspace(*s))s++;
            while(fl_isspace(*s))s++;
            while(*s && !fl_isspace(*s)) {
                if(n+5>=128)return 18;
                if(*s=='.')*dot=1;
                name[n++]=fl_up1(*s++);
            }
            name[n]=0;
            if(!n)return 10;
        } else if(restore && !*flag && rt_kw_word(s,"ADDITIVE\0",(int *)0)==0) {
            *flag=1;
            while(*s && !fl_isspace(*s))s++;
        } else if(!restore && !*skel && rt_kw_word(s,"ALL\0",(int *)0)==0) {
            s+=3;while(fl_isspace(*s))s++;
            k=rt_kw_word(s,"LIKE\0EXCEPT\0",(int *)0);
            if(k<0)return 36;
            *flag=k;
            while(*s && !fl_isspace(*s))s++;
            while(fl_isspace(*s))s++;
            *skel=s;
            while(*s && !fl_isspace(*s))s++;
        } else return 36;
        while(fl_isspace(*s))s++;
    }
    return n?0:10;
}
static IBASE_OVL_TEXT(memfile) int fl_memfile(xb_interp *ip,flow_state *fs,const char *args,int restore,int *ec)
{
    ibase_pal_t *p=xb_interp_pal(ip);char name[128];
    const char *skel;int dot,flag,add,rc,asked=0;pal_fd fd;
    rc=fl_memclauses(args,restore,name,&dot,&skel,&flag);
    add=flag;
    if(restore && rc==10) {                                  /* cmd-p05-more */
        char typed[128]="FROM ";
        if(xb_interp_ask(ip,"Enter file name to restore from: ",typed+5,sizeof typed-5)<=0)return INTERP_OK;
        rc=fl_memclauses(typed,1,name,&dot,&skel,&flag);
        add|=flag;
        asked=1;
    }
    if(rc)return fl_memfail(ec,rc);
    if(!dot)rt_memcpy(name+rt_strlen(name),".MEM",5);
    if(restore) {
        unsigned char *b;int32_t size;unsigned at=0;
        fd=p->open(p,name,PAL_RD);
        if(fd==-PAL_ENOENT && asked)return xb_interp_say(ip,1);
        if(fd<0)return fl_memfail(ec,fd==-PAL_ENOENT?1:29);
        size=p->seek(p,fd,0,PAL_SEEK_END);
        if(size<1 || size>32768) {p->close(p,fd);return fl_memfail(ec,55);}
        b=p->acquire(p,(unsigned)size);if(!b){p->close(p,fd);return fl_memfail(ec,43);}
        p->seek(p,fd,0,PAL_SEEK_SET);
        if(p->read(p,fd,b,(unsigned)size)!=size)rc=29;
        p->close(p,fd);
        /* Validate the entire record framing before changing live variables. */
        while(!rc && at<(unsigned)size && b[at]!=26) {
            unsigned len,type;
            if(at+32>(unsigned)size){rc=55;break;}
            type=b[at+11]&127;
            len=type=='C'?b[at+16]+256u*b[at+17]:type=='L'?1:8;
            if((type!='C'&&type!='N'&&type!='D'&&type!='L') || !b[at] || b[at+10] ||
               at+32+len>=(unsigned)size || (type=='C' && (!len || b[at+31+len]))) {rc=55;break;}
            at+=32+len;
        }
        if(!rc && (at+1!=(unsigned)size || b[at]!=26))rc=55;
        /* A file with no variable in it releases none (initech-cu7ix). */
        if(!rc && !add && b[0]!=26)xb_interp_release_all(ip);
        at=0;
        while(!rc && b[at]!=26) {
            xb_val v;char variable[11];unsigned type=b[at+11]&127;
            unsigned len=type=='C'?b[at+16]+256u*b[at+17]:type=='L'?1:8;
            rt_memcpy(variable,b+at,10);variable[10]=0;
            if(type=='C')v=xb_c((char *)b+at+32,(uint16_t)(len-1));
            else if(type=='L')v=xb_l(b[at+32]);
            else { double d;
                /* the 8 little-endian payload bytes ARE the double (i386 and
                 * the x86 host are LE; the save path below writes x.b) */
                rt_memcpy(&d,b+at+32,8u);
                v=type=='D'?xb_d(d):xb_n(d);
                if(type=='N'){v.num_width=b[at+16];v.num_dec=b[at+17];}
            }
            if(memvar_set(fs,variable,&v))rc=21;
            at+=32+len;
        }
        p->release(p,b);
    } else {
        unsigned char h[32],eof=26;
        ibase_file_write tx;
        if(wa_output_is_open(xb_interp_env(ip),name))return fl_memfail(ec,3);
        fd=p->open(p,name,PAL_RD);
        if(fd>=0) {if(p->close(p,fd))return fl_memfail(ec,29);if(set_get_safety(ip))return fl_memfail(ec,7);}
        else if(fd!=-PAL_ENOENT)return fl_memfail(ec,29);
        if(ibase_file_begin(&tx,p,name))return fl_memfail(ec,29);
        fd=tx.fd;
        for(int i=0;!rc && i<fs->nvars;i++)if(fs->vars[i].live && !fs->vars[i].hid_by && fs->vars[i].alias<0) {
            xb_val *v=&fs->vars[i].val;unsigned type=(unsigned char)xb_type_char(v->t),len;
            union {double d;unsigned char b[8];} x;unsigned char text[255];const void *payload;
            if(skel && fl_skel_match(skel,fs->vars[i].name)==flag)continue;
            rt_memset(h,0,sizeof h);rt_memcpy(h,fs->vars[i].name,rt_strlen(fs->vars[i].name));
            h[11]=(unsigned char)(type|128);
            /* EXTRA-12/13: PUBLIC is zero, private variables retain their
             * declaring level (including outer variables saved by a callee).
             * The real mint's main routine is level 2 (DML-09). */
            h[18]=fs->vars[i].is_public?0:(unsigned char)(fs->vars[i].level+1);
            if(type=='C') {
                len=v->u.c.len+1;if(len>sizeof text){rc=21;break;}
                rt_memcpy(text,v->u.c.p,len-1);text[len-1]=0;payload=text;
                h[16]=(unsigned char)len;h[17]=(unsigned char)(len>>8);
            } else if(type=='L') {len=1;text[0]=v->u.l;payload=text;h[16]=1;}
            else {len=8;x.d=type=='D'?v->u.d:v->u.n;payload=x.b;
                if(type=='N'){h[16]=(unsigned char)v->num_width;h[17]=(unsigned char)v->num_dec;}
            }
            if(p->write(p,fd,h,32)!=32 || p->write(p,fd,payload,len)!=(int32_t)len)rc=56;
        }
        if(!rc && p->write(p,fd,&eof,1)!=1)rc=56;
        if(rc)ibase_file_abort(&tx);
        else if(ibase_file_commit(&tx,0))rc=29;
    }
    return rc?fl_memfail(ec,rc):INTERP_OK;
}

/* Overlay MEMFILE (initech-5etom.1; docs/design/ibase-overlays.md Sec 3):
 * SAVE TO / RESTORE FROM (k = 0 SAVE, 1 RESTORE). The flow state is the one
 * exec_command holds (fp->fs == flow_lookup(ip): ibase_do registered it). */
static IBASE_OVL_TEXT(memfile) int flow_ovl_entry(int k, xb_interp *ip, const char *args, int *ec)
{
    return fl_memfile(ip, flow_lookup(ip), args, k == 1, ec);
}
IBASE_OVL_HEADER(memfile, IBASE_OVL_MEMFILE, flow_ovl_entry);

/* Verb handlers, one per row of flow_verbs.def (initech-1x6x2.4); a handler is called as
 * fn(ip, [state,] [verb,] args, err_code) from the row-driven switch in the hook. Each returns
 * the statement's final code; the unrecognised-verb path (k < 0) falls through
 * to the command-hook chain. */
/* SAVE TO / RESTORE FROM: overlay operation 0 / 1 (flow_ovl_entry). */
static inline __attribute__((always_inline)) int fv_save(xb_interp *ip, flow_state *fs, const char *args, int *ec)
{ (void)fs; return IBASE_OVL_CALL(IBASE_OVL_MEMFILE, flow_ovl_entry, 0, ip, args, ec); }
static inline __attribute__((always_inline)) int fv_restore(xb_interp *ip, flow_state *fs, const char *args, int *ec)
{ (void)fs; return IBASE_OVL_CALL(IBASE_OVL_MEMFILE, flow_ovl_entry, 1, ip, args, ec); }

static inline __attribute__((always_inline)) int fv_store(xb_interp *ip, flow_state *fs, const char *args, int *ec)
{
    return exec_store(ip, fs, args, ec);
}

static inline __attribute__((always_inline)) int fv_select(xb_interp *ip, flow_state *fs, const char *args, int *ec)
{
    int rc;
    (void)fs;
    wa_env *env = xb_interp_env(ip);
    /* numeric area? */
    if (args[0] >= '0' && args[0] <= '9') {
        int areanum = 0;
        uint32_t i = 0;
        while (args[i] >= '0' && args[i] <= '9') {
            areanum = areanum * 10 + (args[i] - '0');
            i++;
        }
        rc = wa_select(env, areanum);
    } else {
        char al[16];
        const char *a2;
        (void)split_verb(args, al, sizeof(al), &a2);
        rc = wa_select_alias(env, al);
    }
    /* Real III+ 1.1 (SF-errors): SELECT 11 is #17, an unknown alias #13. */
    if (rc != WA_OK) { if (ec) *ec = args[0] >= '0' && args[0] <= '9' ? 17 : 13; return -INTERP_ERR_SYNTAX; }
    return INTERP_OK;
}

/* After RELEASE or PRIVATE, `ALL [LIKE | EXCEPT <skeleton>]`: 1 with the
 * skeleton (null for a bare ALL) and the EXCEPT flag; 0 for a list of names;
 * -1 for ALL and anything else, which is #10. */
static int fl_all_clause(const char *s, const char **skel, int *except)
{
    int k;
    *skel = 0; *except = 0;
    while (fl_isspace(*s)) s++;
    if (rt_kw_word(s, "ALL\0", (int *)0) != 0) return 0;
    s += 3;
    while (fl_isspace(*s)) s++;
    if (!*s) return 1;
    k = rt_kw_word(s, "LIKE\0EXCEPT\0", (int *)0);
    if (k < 0) return -1;
    *except = k;
    while (*s && !fl_isspace(*s)) s++;
    while (fl_isspace(*s)) s++;
    *skel = s;
    return 1;
}
static int fl_release_name(xb_interp *ip, const char *name, int *ec)
{
    flow_state *fs = flow_lookup(ip);
    int slot = memvar_record(fs, name, rt_strlen(name));
    (void)ec;
    if (slot >= 0) fs->vars[slot].live = 0;     /* what it hid stays hidden */
    return INTERP_OK;
}
static inline __attribute__((always_inline)) int fv_release(xb_interp *ip, flow_state *fs, const char *args, int *ec)
{
    const char *skel;
    int i, except, all = fl_all_clause(args, &skel, &except);
    if (all < 0) { if (ec) *ec = 10; return -INTERP_ERR_SYNTAX; }
    if (!all) {
        i = rt_kw_word(args, "MODULE\0", (int *)0) == 0 ? 6 : 0;
        while (i && fl_isspace(args[i])) i++;
        /* Nothing is ever LOADed, so any module named is #91. */
        if (i && args[i] && args[i] != ',') { if (ec) *ec = 91; return -INTERP_ERR_EVAL; }
        return ibase_name_list(ip, args, fl_release_name, ec);
    }
    /* Real III+ base-caps/initech-qar80: in a program RELEASE ALL [LIKE |
     * EXCEPT] drops only the routine's own private variables: PUBLICs and a
     * caller's privates survive. Typed at the dot prompt it drops every
     * variable (Using III+ U5-195). */
    if (!skel && xb_interp_ctx(ip)->dot_command) {
        xb_interp_release_all(ip);
        return INTERP_OK;
    }
    for (i = 0; i < fs->nvars; i++) {
        memvar *m = &fs->vars[i];
        if (!m->live) continue;
        if (!xb_interp_ctx(ip)->dot_command &&
            (m->is_public || m->level != fs->cur_level)) continue;
        if (skel && fl_skel_match(skel, m->name) == except) continue;
        m->live = 0;
    }
    return INTERP_OK;
}

/* Rows come from flow_verbs.def: FLOW_VERB(KEYWORD, handler). Row order is the
 * 4-letter-abbreviation tie-break (earlier row wins, as rt_kw_index). */
#define FLOW_VERB(kw, fn) kw "\0"
static const char __attribute__((aligned(1))) flow_verb_kw[] =
#include "flow_verbs.def"
    ;
#undef FLOW_VERB

const char *ibase_refused_verb(xb_interp *ip)
{
    flow_state *fs = flow_lookup(ip);
    return fs ? fs->refused_verb : 0;
}

/* Commands that ask for a database when none is in use, before they look at
 * their operands (cmd-o12-nodb, cmd-o13-nodb2, cmd-o16-bareverbs); only ZAP
 * refuses an operand first. The rest ask for themselves. 1 goes on, 0 is a
 * cancelled prompt, below 0 the USE's own failure. */
static int flow_ask_table(xb_interp *ip, const char *verb, const char *args, int *ec)
{
    int k = rt_kw_index(verb, "ZAP\0CONTINUE\0SKIP\0APPEND\0LOCATE\0GO\0GOTO\0"
                        "INDEX\0SORT\0SEEK\0FIND\0TOTAL\0REPORT\0LABEL\0");
    while (fl_isspace(*args)) args++;
    if (k == 0 && *args) {
        xb_interp_ctx(ip)->error_tail = (uint16_t)rt_strlen(args);
        return 1;
    }
    return k < 0 ? 1 : xb_interp_ensure_table(ip, ec);
}

static int exec_command(flow_prog *fp, const char *line, int *ec)
{
    static const char *const omitted_verbs[] = {"CALL", "LOAD", "IMPORT", "EXPORT"};
    xb_interp  *ip = fp->ip;
    flow_state *fs = fp->fs;
    char verb[16];
    char name[FLOW_MAX_NAME];
    const char *args, *rhs;
    int rc, k;

    if (ec) *ec = 0;

    /* Ref: Using III+ U5-51; mint ibasedml/clear. Unlike RELEASE,
     * CLEAR MEMORY also drops hidden callers and PUBLIC variables. */
    int clear_len = rt_kw_match(line, "CLEAR");
    const char *clear_args = line + clear_len;
    while (fl_isspace(*clear_args)) clear_args++;
    if (clear_len && rt_kw_index(clear_args, "MEMORY\0") == 0) {
        xb_interp_release_all(ip);
        return INTERP_OK;
    }

    /* (1) assignment? */
    if (detect_assign(line, name, sizeof(name), &rhs)) {
        xb_val v;
        int more = 0;
        rc = xb_interp_eval(ip, rhs, &v, ec);
        if (rc != INTERP_OK && ec && (*ec == 36 || *ec == 35)) {
            /* X = 5 6 stores the 5, then is #10 (initech-jyobe). */
            rc = fl_eval_first(ip, rhs, &v, ec);
            more = rc > 0;
            if (more) rc = INTERP_OK;
        }
        if (rc != INTERP_OK)
            return rc;
        rc = fl_assign(fs, name, &v, ec);
        if (rc != INTERP_OK) return rc;
        if (more) { if (ec) *ec = 10; return -INTERP_ERR_SYNTAX; }
        fl_talk_value(ip, &v);
        return INTERP_OK;
    }

    (void)split_verb(line, verb, sizeof(verb), &args);
    /* A number, or an expression that begins with one, is GO (cmd-o14-recnumber). */
    if (line[0] >= '0' && line[0] <= '9') {
        rt_memcpy(verb, "GO", 3u);
        args = line;
    }
    k = rt_kw_index(verb, flow_verb_kw);
    if (k >= 0) {
        enum { FV_BASE = __COUNTER__ + 1 };
#define FLOW_VERB(kw, fn) case __COUNTER__ - FV_BASE: return fn(ip, fs, args, ec);
        switch (k) {
#include "flow_verbs.def"
        default: break;
        }
#undef FLOW_VERB
    }

    rc = flow_ask_table(ip, verb, args, ec);
    if (rc < 0 && args == line) xb_interp_ctx(ip)->error_tail = (uint16_t)rt_strlen(line);
    if (rc <= 0) return rc;

    /* (5) the registered command-hook CHAIN (S5.4..S5.7), tried in order. */
    {
        int h;
        for (h = 0; h < fs->nhooks; h++) {
            int hrc;
            if (!fs->hooks[h])
                continue;
            hrc = fs->hooks[h](fs->hook_users[h], ip, verb, args, ec);
            if (hrc == CMD_OK)
                return INTERP_OK;
            if (hrc < 0)
                return hrc;         /* a real run-time error from the hook */
            /* hrc == CMD_UNKNOWN -> try the next hook in the chain. */
        }
    }

    /* Shipping omissions use the named-command suffix from real III+ #83.
     * Real III+ recognizes these verbs (for example, CALL FOO reports #91).
     * Keep assignments and registered verbs ahead of the subset refusal. */
    for (unsigned i = 0; i < sizeof omitted_verbs / sizeof omitted_verbs[0]; i++) {
        if (rt_kw_match(verb, omitted_verbs[i])) {
            fs->refused_verb = omitted_verbs[i];
            if (ec) *ec = IBASE_MSG_REFUSED_VERB;
            return -INTERP_ERR_UNKNOWN_CMD;
        }
    }

    /* unrecognised verb: fail loud (#16). */
    if (ec) *ec = FLOW_MSG_UNRECOGNIZED;
    return -INTERP_ERR_UNKNOWN_CMD;
}

/* Ref: Using III+ U6-7/8; real mint ibasedml/macro. Expansion occurs
 * when a statement executes, so loop assignments can change the macro.
 * Bounded to the documented 254-character command line (U7, error #18). */
int ibase_expand_macros(xb_interp *ip, char *line, int *ec)
{
    char next[FLOW_MAX_LINELEN+1];
    unsigned pass;
    for(pass=0;pass<16;pass++) {
        uint32_t i=0,n=0;int changed=0;
        while(line[i]) {
            if(line[i]=='&') {
                char name[FLOW_MAX_NAME];uint32_t k=0;xb_val v;
                i++;
                while((line[i]>='A'&&line[i]<='Z') ||
                      (line[i]>='a'&&line[i]<='z') ||
                      (line[i]>='0'&&line[i]<='9') || line[i]=='_') {
                    if(k+1>=sizeof name) { *ec=10;return -INTERP_ERR_SYNTAX; }
                    name[k++]=line[i++];
                }
                name[k]=0;
                if(!k) { *ec=10;return -INTERP_ERR_SYNTAX; }
                if(xb_interp_get_memvar(ip,name,&v)) { *ec=12;return -INTERP_ERR_EVAL; }
                if(v.t!=XB_C) { *ec=9;return -INTERP_ERR_EVAL; }
                if(n+v.u.c.len>FLOW_MAX_LINELEN) { *ec=18;return -INTERP_ERR_DEPTH; }
                rt_memcpy(next+n,v.u.c.p,v.u.c.len);n+=v.u.c.len;
                if(line[i]=='.')i++;
                changed=1;
            } else {
                if(n>=FLOW_MAX_LINELEN) { *ec=18;return -INTERP_ERR_DEPTH; }
                next[n++]=line[i++];
            }
        }
        next[n]=0;rt_memcpy(line,next,n+1);
        if(!changed)return INTERP_OK;
    }
    *ec=18;return -INTERP_ERR_DEPTH;
}

/* ===================================================================== */
/* The structured executor                                                */
/* ===================================================================== */

/* Ref: fns-mint/ndx/GOLD.OUT lines 4-5 and 7-8: a complete output
 * statement precedes NDX's error 87. Convert the pending code to the SAME
 * status/ordinal pair as an immediate evaluation error, after side effects.
 * Always consume it before ON ERROR can execute another statement. */
static int fl_finish_statement(xb_interp *ip, int rc, int *ec)
{
    xb_ctx *ctx = xb_interp_ctx(ip);
    flow_state *fs = flow_lookup(ip);
    int pending = ctx->deferred_error;
    ctx->deferred_error = 0;
    /* Genuine numfmt and the phase 4 STR probe report #63 once across
     * consecutive invalid statements, even when the arguments change. */
    if (fs) {
        int repeats = pending == XBEE_STR_RANGE && fs->str_range_reported;
        fs->str_range_reported = pending == XBEE_STR_RANGE && rc == INTERP_OK;
        if (repeats) pending = 0;
    }
    if (rc == INTERP_OK && pending) {
        if (ec) *ec = pending;
        return -INTERP_ERR_EVAL;
    }
    return rc;                         /* an immediate error wins */
}

/* Real III+ fns-mint/{logdoarg,sqrtdoarg,ndxdoarg,sqrtpass}/GOLD.OUT:
 * report a WITH expression's deferred error before entering the routine.
 * Normal handler completion resumes the call; inline RETURN skips it.
 * Use the ordinary error completion/trap path for
 * every pending code, consuming it before the handler can run statements. */
int ibase_finish_transfer(xb_interp *ip, int *ec)
{
    int rc = fl_finish_statement(ip, INTERP_OK, ec);
    int t;
    if (rc == INTERP_OK) return rc;
    t = fl_trap(ip, rc, ec);
    while (t == 2) {
        /* Real retryconfirm/GOLD.OUT: this unfinished argument phase has no
         * completed command to restart. RETRY reports the ordinary unknown
         * command error, then resumes with the original argument vector. */
        rc = -INTERP_ERR_UNKNOWN_CMD;
        if (ec) *ec = 0;
        t = fl_trap(ip, rc, ec);
    }
    if (t < 0 || t == INTERP_TRAP_RETURN) return t;
    return t ? INTERP_OK : rc;
}

/* One completion path for ordinary statements and structured guards.
 * Ref: real III+ ndx/GOLD.OUT IF-BODY/IF-AFTER, CASE-BODY/CASE-AFTER,
 * WHILE-BODY and the *-RETRY-* captures. Never re-raise a handled code. */
static int fl_handle_statement(flow_prog *fp, int rc, int *ec, int *retry,
                               const char *line)
{
    int t;
    *retry = 0;
    rc = fl_finish_statement(fp->ip, rc, ec);
    if (rc == INTERP_RC_RETRY) {
        if (ec) *ec = 0;
        *retry = 1;
        return INTERP_OK;
    }
    if (rc == INTERP_OK) return rc;
    t = fl_trap(fp->ip, rc, ec);
    if (!t) {
        if (rc < 0 && rc >= -INTERP_ERR_DEPTH && fp->fs->program_error &&
            !xb_interp_ctx(fp->ip)->dot_command) {
            int handled = fp->fs->program_error(fp->ip,
                                                fl_catalog(fp->ip, rc, ec ? *ec : 0),
                                                line);
            if (handled != CMD_UNKNOWN) {
                if (ec) *ec = 0;
                fp->recovered = handled == INTERP_OK;
                return handled;
            }
        }
        return rc;
    }
    if (t < 0) return t;
    if (t == 2) *retry = 1;
    return INTERP_OK;
}

/* Real ndx/GOLD.OUT R4-GUARD-MIN / R4-CASE-PROC-BODY: a false
 * deferred guard with a procedure handler enters its body, without invoking
 * that handler, and clears ERROR(). Immediate errors still use the trap.
 * This applies to any deferred code, independently of the function. */
static void fl_guard_value(xb_interp *ip, int rc, int *truth)
{
    xb_ctx *c = xb_interp_ctx(ip);
    if (rc == INTERP_OK && c->deferred_error) {
        c->error_number = c->deferred_error; /* visible to the next CASE */
        if (!*truth && c->on_error_procedure) {
            c->deferred_error = c->error_number = 0;
            *truth = 1;
        }
    }
}

/* IF/WHILE RETRY re-evaluates the guard. A normally handled deferred error
 * keeps the already evaluated condition even if the handler changes inputs.
 * The real IMMEDIATE-*-BODY probes also pin a handled immediate guard error
 * as entering its body; seed truth to true when no evaluated value exists.
 * Review capture guard-ignore: without a handler, the recovery dialog shows
 * the IF line. Answered there (fp->recovered), the guard keeps its seed:
 * the caller decides (real III+ base-caps/initech-fj0fi: Ignore skips the
 * whole IF, ELSE included, and enters a DO WHILE body once). */
/* A guard's & macros are expanded when `expand` is set (real III+ audit
 * s28 P28.TXT and base-caps/initech-hz20e: IF &C1, IF &C3, CASE &C3 and
 * DO WHILE &C3 with C3 = "N > 2" run, and the loop ends once its body sets
 * N = 0). DO WHILE expands its guard once, on entry, and passes 0. */
static int fl_has_macro(const char *s)
{
    while (*s && *s != '&') s++;
    return *s == '&';
}
/* Expand and evaluate one guard. Its line buffer lives only in this frame,
 * never in the IF/DO WHILE/DO CASE frames a recursive DO runs beneath (the
 * native 20-level DO WITH capture depth-with fills the program stack). */
static __attribute__((noinline)) int fl_guard_eval(xb_interp *ip, const char *expr,
                                                   int *truth, int *ec, int expand)
{
    char text[FLOW_MAX_LINELEN + 1];
    uint32_t n = 0;
    int rc;
    int ignored = 0;
    if (!expand || !fl_has_macro(expr)) return eval_guard(ip, expr, truth, ec);
    while (expr[n] && n < FLOW_MAX_LINELEN) { text[n] = expr[n]; n++; }
    text[n] = 0;
    /* An & is expanded inside a quoted literal too ("R&D" reads "RZZ" when
     * D is "ZZ"; capture initech-lnjlg). A guard whose & names no character
     * variable is evaluated as written. */
    rc = ibase_expand_macros(ip, text, &ignored);
    return eval_guard(ip, rc == INTERP_OK ? text : expr, truth, ec);
}

static int fl_guard(flow_prog *fp, const char *expr, const char *line,
                    int *truth, int *ec, int expand)
{
    int rc, retry = 0;
    do {
        if (retry) {
            rc = fl_escape(fp, ec);
            if (rc != INTERP_OK) return rc;
        }
        xb_interp_ctx(fp->ip)->deferred_error = 0;
        *truth = 1;
        rc = fl_guard_eval(fp->ip, expr, truth, ec, expand);
        fl_guard_value(fp->ip, rc, truth);
        fp->recovered = 0;
        rc = fl_handle_statement(fp, rc, ec, &retry, line);
        if (rc != INTERP_OK) return rc;
    } while (retry);
    return INTERP_OK;
}

/*
 * run_if: execute IF <guard> ... [ELSE ...] ENDIF starting at fp->lines[start]
 * (which is LK_IF). `endif` is the index of the matching ENDIF. *next is set to
 * the line after ENDIF. Propagates LOOP/EXIT signals via *sig.
 */
static int run_if(flow_prog *fp, int start, int endif, int *next,
                  flow_signal *sig, int *ec)
{
    int truth = 0, rc, else_at;
    char buf[FLOW_MAX_LINELEN + 1];

    if (copy_line(&fp->lines[start], buf, sizeof(buf)) != 0)
        return -INTERP_ERR_DEPTH;
    {
        const char *rest;
        (void)line_classify(buf, &rest);     /* re-derive the guard text */
        rc = fl_guard(fp, rest, buf, &truth, ec, 1);
        if (rc != INTERP_OK)
            return rc;
        if (fp->recovered) { *next = endif + 1; return INTERP_OK; }
    }


    else_at = find_top_level(fp, start + 1, endif, LK_ELSE, LK_OTHER, LK_OTHER);

    if (truth) {
        int body_to = (else_at >= 0) ? else_at : endif;
        rc = run_block(fp, start + 1, body_to, sig, ec);
        if(rc==INTERP_OK && *sig==SIG_NONE)rc=fl_history(fp,body_to,ec);
    } else if (else_at >= 0) {
        rc = run_block(fp, else_at + 1, endif, sig, ec);
        if(rc==INTERP_OK && *sig==SIG_NONE)rc=fl_history(fp,endif,ec);
    } else {
        rc = INTERP_OK;            /* false, no ELSE: do nothing */
    }
    *next = endif + 1;
    return rc;
}

/*
 * run_docase: execute DO CASE / CASE / OTHERWISE / ENDCASE. The FIRST CASE whose
 * guard is .T. runs; if none, OTHERWISE runs (if present). dBASE evaluates CASE
 * guards top-to-bottom and stops at the first true one. Each CASE guard must be
 * Logical (#37). `endcase` is the matching ENDCASE; *next = endcase+1.
 */
static int run_docase(flow_prog *fp, int start, int endcase, int *next,
                      flow_signal *sig, int *ec)
{
    int i, rc;
    int otherwise_at = -1;
    int chosen = -1;       /* index of the chosen CASE/OTHERWISE line */

    /* Walk top-level CASE / OTHERWISE lines in order. */
    for (i = start + 1; i < endcase; ) {
        line_kind k = fp->kind[i];
        if (k == LK_IF || k == LK_DOWHILE || k == LK_DOCASE) {
            int e2 = match_block_end(fp, i);
            if (e2 < 0) return -INTERP_ERR_STRUCT;
            i = e2 + 1;
            continue;
        }
        if (k == LK_OTHERWISE) {
            otherwise_at = i;
            i++;
            continue;
        }
        if (k == LK_CASE) {
            char buf[FLOW_MAX_LINELEN + 1];
            const char *rest;
            int truth = 1, retry;
            rc=fl_history(fp,i,ec);
            if(rc!=INTERP_OK)return rc;
            if (copy_line(&fp->lines[i], buf, sizeof(buf)) != 0)
                return -INTERP_ERR_DEPTH;
            (void)line_classify(buf, &rest);
            /* CASE &macro, as IF and DO WHILE (Using III+ U6-7). */
            rc = fl_guard_eval(fp->ip, rest, &truth, ec, 1);
            fl_guard_value(fp->ip, rc, &truth);
            /* False CASE guards form one selection: coalesce deferred codes
             * until a branch is selected (or OTHERWISE/ENDCASE is reached).
             * The real CASE-RETRY-AFTER probe pins RETRY as leaving this
             * selection without executing any CASE/OTHERWISE body. */
            if (rc != INTERP_OK || truth) {
                /* Real III+ base-caps/initech-fj0fi: the dialog shows the
                 * CASE line, and Ignore runs neither the CASE body nor
                 * OTHERWISE. */
                fp->recovered = 0;
                rc = fl_handle_statement(fp, rc, ec, &retry, buf);
                if (rc != INTERP_OK) return rc;
                if (retry || fp->recovered) { *next = endcase + 1; return INTERP_OK; }
            }
            if (truth) { chosen = i; break; }   /* first true CASE wins */
            i++;
            continue;
        }
        /* a plain line between DO CASE and the first CASE is ignored by dBASE. */
        i++;
    }

    if (xb_interp_ctx(fp->ip)->deferred_error) {
        int retry;
        rc = fl_handle_statement(fp, INTERP_OK, ec, &retry, 0);
        if (rc != INTERP_OK) return rc;
        if (retry) { *next = endcase + 1; return INTERP_OK; }
    }

    if (chosen < 0)
        chosen = otherwise_at;     /* no true CASE: fall to OTHERWISE if present */

    if (chosen >= 0) {
        /* body runs from chosen+1 to the next top-level CASE/OTHERWISE or ENDCASE. */
        int body_end = find_top_level(fp, chosen + 1, endcase,
                                      LK_CASE, LK_OTHERWISE, LK_OTHER);
        if (body_end < 0)
            body_end = endcase;
        rc = run_block(fp, chosen + 1, body_end, sig, ec);
        if (rc != INTERP_OK)
            return rc;
        if(*sig==SIG_NONE) {
            rc=fl_history(fp,body_end,ec);
            if(rc!=INTERP_OK)return rc;
        }
    }
    *next = endcase + 1;
    return INTERP_OK;
}

/* The DO WHILE guard expanded once, in an owned heap block (NULL when it
 * cannot be expanded or no block is free: each pass then expands and reports
 * it). Real III+ base-caps/initech-hz20e. */
static __attribute__((noinline)) char *fl_expand_once(xb_interp *ip, const char *rest)
{
    char text[FLOW_MAX_LINELEN + 1], *out;
    ibase_pal_t *pal = xb_interp_pal(ip);
    uint32_t n = 0;
    int ignored = 0;
    while (rest[n] && n < FLOW_MAX_LINELEN) { text[n] = rest[n]; n++; }
    text[n] = 0;
    if (ibase_expand_macros(ip, text, &ignored) != INTERP_OK || !pal || !pal->acquire) return (char *)0;
    n = rt_strlen(text);
    out = (char *)pal->acquire(pal, n + 1u);
    if (out) rt_memcpy(out, text, n + 1u);
    return out;
}

/*
 * run_dowhile: execute DO WHILE <guard> ... ENDDO. Re-evaluates the guard each
 * iteration (must be Logical, #37). LOOP restarts; EXIT breaks. `enddo` is the
 * matching ENDDO; *next = enddo+1.
 */
static int run_dowhile(flow_prog *fp, int start, int enddo, int *next, int *ec)
{
    char buf[FLOW_MAX_LINELEN + 1];
    const char *rest;
    int rc;

    char *guard = (char *)0;
    int expand = 0;

    if (copy_line(&fp->lines[start], buf, sizeof(buf)) != 0)
        return -INTERP_ERR_DEPTH;
    (void)line_classify(buf, &rest);
    /* Real III+ base-caps/initech-hz20e: DO WHILE &CW expands CW once, on
     * entry; changing CW in the body does not change the guard, while the
     * expanded text is evaluated on every pass. A macro that cannot be
     * expanded is left to each pass, which reports it. */
    if (fl_has_macro(rest)) {
        guard = fl_expand_once(fp->ip, rest);
        if (guard) rest = guard; else expand = 1;
    }

    for (;;) {
        int truth = 0;
        flow_signal sig = SIG_NONE;
        rc = fl_escape(fp, ec);         /* U5-220: an empty loop is stoppable */
        if (rc != INTERP_OK)
            break;
        rc = fl_guard(fp, rest, buf, &truth, ec, expand);
        if (rc != INTERP_OK || !truth)
            break;
        rc = run_block(fp, start + 1, enddo, &sig, ec);
        if (rc != INTERP_OK)
            break;
        if (sig == SIG_EXIT)
            break;
        if(sig==SIG_NONE) {
            rc=fl_history(fp,enddo,ec);
            if(rc!=INTERP_OK)break;
        }
        /* SIG_LOOP or SIG_NONE: re-test the guard and continue. */
    }
    if (guard) xb_interp_pal(fp->ip)->release(xb_interp_pal(fp->ip), guard);
    if (rc != INTERP_OK) return rc;
    *next = enddo + 1;
    return INTERP_OK;
}

/*
 * fl_catalog: the catalogue ordinal a failed statement reports (ERROR(), the
 * dot prompt). A hook's own ordinal wins; otherwise the engine status maps to
 * the message real dBASE III PLUS 1.1 gives that class of failure, never to
 * the bare status number (which collided with catalogue ordinals 1..8:
 * WL-0133 Friction 1). Real ON ERROR captures (SF-errors): a malformed SET,
 * STORE or SELECT clause is #10; Using III+ U7-14 [95]: IF/ELSE/ENDDO/LOOP
 * typed at the dot prompt; U7-12 [96]: a stray terminator in a program
 * (real III+ 1.1 SF-struct: a lone ENDDO is #96);
 * U7-4 [103]: DO nesting; U7 [43] memory; [16] unknown verb.
 */
static int fl_catalog(xb_interp *ip, int rc, int ec)
{
    static const uint8_t m[9] = {0, 43, 10, 10, 10, 96, 16, 10, 103};
    if (ec != 0) return ec;
    if (rc == -INTERP_ERR_STRUCT && xb_interp_ctx(ip)->dot_command) return 95;
    if (rc < 0 && rc >= -INTERP_ERR_DEPTH) return m[-rc];
    return -rc;
}

/*
 * fl_trap (Using III+ U5-160): offer a failed statement (engine status rc,
 * hook ordinal *ec) to
 * the installed ON ERROR trap. 1 = handled (*ec cleared; the caller resumes
 * at the next line), 0 = untrapped (the caller fails loud). A RETURN
 * sentinel (positive rc) is never an error.
 */
static int fl_trap(xb_interp *ip, int rc, int *ec)
{
    xb_ctx *c = xb_interp_ctx(ip);
    flow_state *fs = flow_lookup(ip);
    int t;
    if (rc < 0 && rc >= -INTERP_ERR_DEPTH && c->on_error) {
        int reported = fs ? fs->str_range_reported : 0;
        t = c->on_error(ip, fl_catalog(ip, rc, ec ? *ec : 0));
        if (fs) fs->str_range_reported = reported;
        if (t) {
            c->fault_line[0] = 0;
            if (ec) *ec = 0;
            return t;
        }
    }
    return 0;
}

/*
 * fl_escape (Using III+ U5-220 SET ESCAPE, U5-160 ON ESCAPE): between two
 * PROGRAM statements, ask the PAL (non-blocking) whether Esc was pressed. If
 * so the proc layer's on_escape runs the ON ESCAPE trap or the
 * "*** INTERRUPTED ***" / Cancel-Ignore-Suspend prompt (mint ibasectl
 * ESC.TXT) and returns INTERP_OK (resume) or a sentinel that unwinds. Never
 * polled for a command typed at the dot prompt (dot_command), with SET ESCAPE
 * OFF, or on a PAL with no keyboard. Before initech-39e5 nothing polled, so a
 * DO WHILE .T. could not be stopped (audit 2026-10-23-ibase L002).
 */
static int fl_escape(flow_prog *fp, int *ec)
{
    xb_ctx *c = xb_interp_ctx(fp->ip);
    ibase_pal_t *pal;
    if (!c->on_escape || c->dot_command)
        return INTERP_OK;
    if (fp->fs->key_handler) {
        int rc = fp->fs->key_handler(fp->ip, ec);
        if (rc != CMD_UNKNOWN) return rc;
    }
    pal = xb_interp_pal(fp->ip);
    if (!pal || !pal->conin_escape || !set_get_escape(fp->ip))
        return INTERP_OK;
    if (!pal->conin_escape(pal))
        return INTERP_OK;
    if (ec) *ec = 0;
    return c->on_escape(fp->ip);
}

/*
 * run_block: execute the statement list lines[from..to). On a LOOP/EXIT it sets
 * *sig and returns immediately (the enclosing DO WHILE handles the signal). A
 * structural error or run-time error returns negative.
 */
static int run_block(flow_prog *fp, int from, int to, flow_signal *sig, int *ec)
{
    int i = from, rc, retry;
    char buf[FLOW_MAX_LINELEN + 1];

    while (i < to) {
        line_kind k = fp->kind[i];

        /* Using III+ U5-220: Esc interrupts a program between commands. */
        rc = fl_escape(fp, ec);
        if (rc != INTERP_OK) return rc;
        xb_interp_ctx(fp->ip)->deferred_error = 0;
        rc=fl_history(fp,i,ec);
        if(rc!=INTERP_OK) {
            (void)copy_line(&fp->lines[i],buf,sizeof buf);
            rc=fl_handle_statement(fp,rc,ec,&retry,buf);
            if(rc!=INTERP_OK)return rc;
            if(!retry)i++;
            continue;
        }

        switch (k) {
        case LK_COMMENT:
            i++;
            break;
        case LK_IF: {
            int endif = match_block_end(fp, i);
            int next = i + 1;
            if (endif < 0 || endif >= to) return -INTERP_ERR_STRUCT;
            rc = run_if(fp, i, endif, &next, sig, ec);
            if (rc != INTERP_OK) return rc;
            if (*sig != SIG_NONE) return INTERP_OK;   /* LOOP/EXIT bubbling up */
            i = next;
            break;
        }
        case LK_DOWHILE: {
            int enddo = match_block_end(fp, i);
            int next = i + 1;
            if (enddo < 0 || enddo >= to) return -INTERP_ERR_STRUCT;
            rc = run_dowhile(fp, i, enddo, &next, ec);   /* swallows LOOP/EXIT */
            if (rc != INTERP_OK) return rc;
            i = next;
            break;
        }
        case LK_DOCASE: {
            int endcase = match_block_end(fp, i);
            int next = i + 1;
            if (endcase < 0 || endcase >= to) return -INTERP_ERR_STRUCT;
            rc = run_docase(fp, i, endcase, &next, sig, ec);
            if (rc != INTERP_OK) return rc;
            if (*sig != SIG_NONE) return INTERP_OK;
            i = next;
            break;
        }
        case LK_LOOP:
            *sig = SIG_LOOP;
            return INTERP_OK;
        case LK_EXIT:
            *sig = SIG_EXIT;
            return INTERP_OK;

        /* terminators / mid-block keywords that appear here are unmatched. */
        case LK_ENDDO:
            /* Real III+ 1.1 SF-struct: a lone ENDDO raises #96 and an ON
             * ERROR trap resumes the program at the next line. */
            { int t = fl_trap(fp->ip, -INTERP_ERR_STRUCT, ec);
              if (t < 0) return t;
              if (t) { i++; break; } }
            if (ec) *ec = 0;
            return -INTERP_ERR_STRUCT;
        case LK_ELSE:
        case LK_ENDIF:
        case LK_CASE:
        case LK_OTHERWISE:
        case LK_ENDCASE:
            if (ec) *ec = 0;
            return -INTERP_ERR_STRUCT;   /* fail loud: structure error */

        case LK_OTHER:
        default:
            if (copy_line(&fp->lines[i], buf, sizeof(buf)) != 0)
                return -INTERP_ERR_DEPTH;
            rc = ibase_expand_macros(fp->ip, buf, ec);
            if (rc == INTERP_OK)
                rc = exec_command(fp, buf, ec);
            rc = fl_handle_statement(fp, rc, ec, &retry, buf);
            if (rc != INTERP_OK) return rc;
            /* Real III+ forms-stat/program.screen: a program's USE and GO
             * show on the status bar while the program still runs. The
             * refresh redraws only the cells that changed. A command from
             * ASSIST leaves the bar for the menus to bring up to date
             * (forms-a02-open). */
            if (!xb_interp_ctx(fp->ip)->assist) ibase_status_refresh(fp->ip);
            if (retry) break;
            i++;
            break;
        }
    }
    return INTERP_OK;
}

/* ===================================================================== */
/* Public API                                                             */
/* ===================================================================== */

/*
 * flow_mark_inuse: install the composed resolver onto ip's ctx if it is not
 * already there, capturing the work-area delegate. This marks the flow_state as
 * "in use" (ctx->resolve == flow_resolve) so a subsequent flow_state_for /
 * ibase_do does NOT mistake a registered-but-not-yet-run interp for a remade one
 * and RESET it (which would wipe the just-registered command hooks). It is the
 * same install xb_interp_store performs; field resolution is unchanged because
 * flow_resolve delegates to the saved work-area resolver.
 */
static void flow_mark_inuse(xb_interp *ip, flow_state *fs)
{
    xb_ctx *ctx = xb_interp_ctx(ip);
    if (ctx && ctx->resolve != flow_resolve) {
        ibase_ovl_validate_ctx(ctx);
        fs->saved_resolve = ctx->resolve;
        fs->saved_user    = ctx->user;
        ibase_bind_resolver(ctx,flow_resolve,fs);
    }
}

void xb_interp_set_cmd_hook(xb_interp *ip, xb_cmd_hook hook, void *user)
{
    IBASE_RETAIN(hook); IBASE_RETAIN(user);
    flow_state *fs = flow_state_for(ip);
    int i;
    if (!fs)
        return;
    flow_mark_inuse(ip, fs);
    /* Clear the chain, then register `hook` as its sole entry (S5.3 compat). */
    for (i = 0; i < INTERP_MAX_CMD_HOOKS; i++) {
        fs->hooks[i]      = (xb_cmd_hook)0;
        fs->hook_users[i] = (void *)0;
    }
    fs->nhooks = 0;
    if (hook) {
        fs->hooks[0]      = hook;
        fs->hook_users[0] = user;
        fs->nhooks        = 1;
    }
}

int xb_interp_add_cmd_hook(xb_interp *ip, xb_cmd_hook hook, void *user)
{
    IBASE_RETAIN(hook); IBASE_RETAIN(user);
    flow_state *fs = flow_state_for(ip);
    if (!fs)
        return -INTERP_ERR_NOMEM;
    if (!hook)
        return INTERP_OK;                  /* NULL append is a no-op */
    flow_mark_inuse(ip, fs);               /* keep the chain across the first ibase_do */
    if (fs->nhooks >= INTERP_MAX_CMD_HOOKS)
        return -INTERP_ERR_DEPTH;          /* chain full: fail loud (CLAUDE.md, The constitution) */
    fs->hooks[fs->nhooks]      = hook;
    fs->hook_users[fs->nhooks] = user;
    fs->nhooks++;
    return INTERP_OK;
}

void xb_interp_key_handler(xb_interp *ip, int (*handler)(xb_interp *, int *))
{
    flow_state *fs = flow_lookup(ip);
    IBASE_RETAIN(handler);
    if (fs) fs->key_handler = handler;
}

void xb_interp_program_error(xb_interp *ip, int (*handler)(xb_interp *, int, const char *))
{
    flow_state *fs = flow_lookup(ip);
    IBASE_RETAIN(handler);
    if (fs) fs->program_error = handler;
}

/* The program layer answers Esc on an input line (cmd/proc.c). */
void xb_interp_line_escape_handler(xb_interp *ip, int (*handler)(xb_interp *))
{
    flow_state *fs = flow_lookup(ip);
    IBASE_RETAIN(handler);
    if (fs) fs->line_escape = handler;
}
int xb_interp_line_escape(xb_interp *ip)
{
    flow_state *fs = flow_state_for(ip);
    return fs && fs->line_escape ? fs->line_escape(ip) : INTERP_OK;
}

int xb_interp_store(xb_interp *ip, const char *name, const xb_val *v)
{
    flow_state *fs = flow_state_for(ip);
    xb_ctx *ctx;
    if (!fs || !name || !v)
        return -INTERP_ERR_NOMEM;
    /* ensure the composed resolver is installed so the stored memvar is visible
     * to subsequent xb_interp_eval_str / ibase_do (delegates to fields). */
    ctx = xb_interp_ctx(ip);
    if (ctx && ctx->resolve != flow_resolve) {
        ibase_ovl_validate_ctx(ctx);
        fs->saved_resolve = ctx->resolve;
        fs->saved_user    = ctx->user;
        ibase_bind_resolver(ctx,flow_resolve,fs);
    }
    ibase_ovl_validate_ctx(xb_interp_ctx(ip));
    fs->program = ctx ? ctx->program_name : (const char *)0;
    return memvar_set(fs, name, v);
}

/* A pictured numeric GET stores its value at the picture's width, not the
 * ten integer columns of STORE (real III+ screen-mint forms-f10 M4 and
 * forms-f18b G2/G3 print "123.40" and "1234.56"). */
int xb_interp_store_width(xb_interp *ip, const char *name, const xb_val *v)
{
    int rc = xb_interp_store(ip, name, v), slot;
    flow_state *fs = flow_state_for(ip);
    if (rc != INTERP_OK || !fs || v->t != XB_N || !v->num_width) return rc;
    slot = memvar_find(fs, name);
    if (slot >= 0 && fs->vars[slot].val.t == XB_N)
        fs->vars[slot].val.num_width = v->num_width;
    return rc;
}

int xb_interp_get_memvar(xb_interp *ip, const char *name, xb_val *out)
{
    flow_state *fs = flow_lookup(ip);
    int slot;
    if (!fs || !name || !out)
        return 1;
    slot = memvar_find(fs, name);
    if (slot < 0)
        return 1;
    *out = fs->vars[slot].val;
    return 0;
}

int xb_interp_memvar_next(xb_interp *ip, unsigned *cursor, xb_memvar_info *out)
{
    flow_state *fs = flow_lookup(ip);
    if (!fs || !cursor || !out) return 0;
    while (*cursor < (unsigned)fs->nvars) {
        unsigned slot = (*cursor)++;
        memvar *v = &fs->vars[slot];
        if (!v->live) continue;
        out->name = v->name;
        out->program = v->program;
        out->value = v->val;
        out->is_public = v->is_public;
        out->hidden = v->hid_by != 0;
        out->alias = v->alias >= 0 ? fs->vars[v->alias].name : (const char *)0;
        out->level = v->level;
        return 1;
    }
    return 0;
}

unsigned xb_interp_memvar_capacity(void) { return FLOW_MEMVAR_ARENA; }

/* ===================================================================== */
/* S5.7 scope model -- the DO-call level stack over the memvar table       */
/* ===================================================================== */

int xb_interp_scope_enter(xb_interp *ip)
{
    flow_state *fs = flow_state_for(ip);
    if (!fs)
        return -INTERP_ERR_NOMEM;
    flow_mark_inuse(ip, fs);
    if (fs->cur_level >= FLOW_MAX_SCOPE)
        return -INTERP_ERR_DEPTH;          /* DO nested too deep: fail loud */
    fs->cur_level++;
    return fs->cur_level;
}

void xb_interp_scope_leave(xb_interp *ip)
{
    flow_state *fs = flow_lookup(ip);
    int lvl, i;
    if (!fs || fs->cur_level <= 0)
        return;
    lvl = fs->cur_level;

    for (i = 0; i < fs->nvars; i++) {
        memvar *m = &fs->vars[i];
        if (!m->is_public && m->level == lvl) m->live = 0;
        if (m->hid_by == lvl) m->hid_by = 0;
    }
    fs->cur_level--;
}

int xb_interp_declare_public(xb_interp *ip, const char *name)
{
    flow_state *fs = flow_state_for(ip);
    int slot, i;
    if (!fs || !name)
        return -INTERP_ERR_NOMEM;
    flow_mark_inuse(ip, fs);
    if (!memvar_name_ok(name)) return -INTERP_ERR_SYNTAX;
    /* A PUBLIC again keeps its value. A private of that name is #10, a hidden
     * one too (audit-captures/initech-awop5). */
    for (i = 0; i < fs->nvars; i++)
        if (fs->vars[i].live && fl_ci_eq(fs->vars[i].name, name))
            return fs->vars[i].is_public ? INTERP_OK : -INTERP_ERR_SYNTAX;
    slot = memvar_slot(fs);
    if (slot < 0) return -INTERP_ERR_DEPTH;
    memvar_create(fs, slot, name);
    fs->vars[slot].level     = 0;
    fs->vars[slot].is_public = 1;
    fs->vars[slot].program[0] = 0;
    /* Real III+ memory mint, MEMORY-DECLARED (Using U5-108): PUBLIC starts
     * Logical false. */
    fs->vars[slot].val       = xb_l(0);
    return INTERP_OK;
}

/* Hide a variable of an outer level until this one returns. The routine's own
 * are left alone, and typed at the dot prompt PRIVATE does nothing. */
static void memvar_hide(flow_state *fs, memvar *m)
{
    if (m->live && !m->hid_by && fs->cur_level && (m->is_public || m->level < fs->cur_level))
        m->hid_by = fs->cur_level;
}
static int fl_private_name(xb_interp *ip, const char *name, int *ec)
{
    flow_state *fs = flow_state_for(ip);
    int slot = fs ? memvar_record(fs, name, rt_strlen(name)) : -1;
    (void)ec;
    if (slot >= 0) memvar_hide(fs, &fs->vars[slot]);
    return INTERP_OK;
}
int xb_interp_private(xb_interp *ip, const char *args, int *ec)
{
    flow_state *fs = flow_state_for(ip);
    const char *skel;
    int i, except, all = fl_all_clause(args, &skel, &except);
    if (!fs) return -INTERP_ERR_NOMEM;
    if (all < 0) { if (ec) *ec = 10; return -INTERP_ERR_SYNTAX; }
    if (!all) return ibase_name_list(ip, args, fl_private_name, ec);
    for (i = 0; i < fs->nvars; i++)
        if (!skel || fl_skel_match(skel, fs->vars[i].name) != except)
            memvar_hide(fs, &fs->vars[i]);
    return INTERP_OK;
}

int xb_interp_memvar_ref(xb_interp *ip, const char *name, uint32_t len)
{
    flow_state *fs = flow_lookup(ip);
    return fs ? memvar_record(fs, name, len) : -1;
}

int xb_interp_store_param(xb_interp *ip, const char *name, const xb_val *v, int ref)
{
    flow_state *fs = flow_state_for(ip);
    int slot;
    if (!fs || !name || !v)
        return -INTERP_ERR_NOMEM;
    flow_mark_inuse(ip, fs);
    if (!memvar_name_ok(name)) return -INTERP_ERR_SYNTAX;
    (void)fl_private_name(ip, name, (int *)0);
    if (ref < 0) return memvar_set(fs, name, v);
    slot = memvar_slot(fs);
    if (slot < 0) return -INTERP_ERR_DEPTH;
    memvar_create(fs, slot, name);
    fs->vars[slot].val   = xb_u();
    fs->vars[slot].alias = fs->vars[ref].alias >= 0 ? fs->vars[ref].alias : ref;
    memvar_hide(fs, &fs->vars[ref]);
    return INTERP_OK;
}

void xb_interp_release_all(xb_interp *ip)
{
    flow_state *fs = flow_lookup(ip);
    int i;
    if (!fs)
        return;
    for (i = 0; i < fs->nvars; i++)
        fs->vars[i].live = 0;
    fs->nvars = 0;
    fs->arena_used = 0u;
}

int ibase_last_error(xb_interp *ip)
{
    flow_state *fs = flow_lookup(ip);
    return fs ? fs->last_error : 0;
}

/*
 * ibase_do: the S5.3 entry point. Splits `prg` into lines, classifies each,
 * installs the composed (memvar-aware) resolver onto the interp ctx, runs the
 * statement list, then restores the original resolver. Records the last error.
 */
/*
 * Line storage. ibase_do used to keep a FLOW_MAX_LINES (512) line + kind pool
 * on EACH call's stack (~6 KiB); with DO <proc>'s 8 KiB body copy a recursive
 * DO consumed ~20 KiB of the 64 KiB IBASE.COM stack per level and overran it
 * after a few levels (audit 2026-10-23-ibase L003: EIP/ESP garbage, session
 * lost). A count-only split_lines pass sizes the tables to the lines actually
 * present. Up to FLOW_STACK_LINES lines live in a fixed array on this call's
 * stack (12 bytes per level); a larger body takes its
 * tables from the PAL owned heap (acquire), released on every return, so a
 * long recursive procedure cannot run the stack into the program image --
 * when the heap is exhausted the DO fails with #43 "Insufficient memory." and
 * the session survives (initech-39e5 review). A static pool would not fit:
 * the IBASE.COM BSS reserve is full (ibase.ld owned-heap tail ASSERT). One
 * program storage is bounded by available owned memory (genuine III+ C34).
 */
#ifndef FLOW_STACK_LINES
/* DEC-03a.5, initech-jarzu: the checked 64 KiB high stack exposed the
 * 20-level DO fixture using 71696 bytes with 32 local line-table entries.
 * Keep only a one-line table on stack; multi-line bodies use the existing
 * exact-size owned-heap path and release it on every return. Same III+ depth,
 * limits, PAL heap and MEMVAR pool; no stack/window/cap enlargement. */
#define FLOW_STACK_LINES 1
#endif
static int flow_exec_lines(xb_interp *ip, flow_state *fs, const char *prg,
                           uint32_t plen, int n, flow_line *s_lines,
                           line_kind *s_kind);
static int flow_run_lines(xb_interp *ip, flow_state *fs, const char *prg,
                          uint32_t plen, int n);

/* Genuine III+ C36: a trailing semicolon continues the logical statement.
 * Keep the original source for procedure ownership; allocate a joined copy
 * only when a continuation actually occurs. Quoted/comment semicolons retain
 * their existing literal/comment meaning. */
static int flow_join_lines(ibase_pal_t *pal,const char *prg,uint32_t plen,
                            char **joined,uint32_t *length)
{
    uint32_t start=0,used=0;int continuing=0;
    *joined=0;*length=plen;
    while(start<plen && prg[start]){
        uint32_t end=start,next,content,j,k,copy_start;char quote=0;int join;
        while(end<plen && prg[end] && prg[end]!='\n')end++;
        next=end+(end<plen && prg[end]=='\n');content=end;
        j=start;while(j<end && fl_isspace(prg[j]))j++;
        for(k=j;k<end;k++){
            if(!rt_literal_byte(prg[k],&quote) && prg[k]=='&' && k+1u<end && prg[k+1u]=='&'){
                content=k;break;
            }
        }
        while(content>j && (prg[content-1u]=='\r' || fl_isspace(prg[content-1u])))content--;
        join=next>end && !quote && content>j && prg[content-1u]==';' && !is_comment_line(prg+j,content-j);
        if(join && !*joined){
            if(plen==UINT32_MAX || !pal || !pal->acquire)return -INTERP_ERR_NOMEM;
            *joined=pal->acquire(pal,plen+1u);
            if(!*joined)return -INTERP_ERR_NOMEM;
            rt_memcpy(*joined,prg,start);used=start;
        }
        copy_start=continuing?j:start;
        if(join){
            content--;
            while(content>copy_start && fl_isspace(prg[content-1u]))content--;
            rt_memcpy(*joined+used,prg+copy_start,content-copy_start);used+=content-copy_start;
            (*joined)[used++]=' ';
        }else if(*joined){
            rt_memcpy(*joined+used,prg+copy_start,next-copy_start);used+=next-copy_start;
        }
        continuing=join;start=next;
    }
    if(*joined){(*joined)[used]=0;*length=used;}
    return INTERP_OK;
}

int ibase_do(xb_interp *ip, const char *prg)
{
    if (!prg)
        return -INTERP_ERR_EVAL;
    return ibase_do_n(ip, prg, rt_strlen(prg));
}

/* Ask on a new line for an operand the command left out. The length typed,
 * 0 for Enter alone or the end of the input, or -PAL_EESC: the last two
 * cancel the command. */
int32_t xb_interp_ask(xb_interp *ip, const char *prompt, char *buf, uint32_t cap)
{
    int32_t len;
    xb_interp_output(ip, "\r\n", 2u);
    xb_interp_output(ip, prompt, rt_strlen(prompt));
    len = xb_interp_read_line(ip, buf, cap);
    if (len > (int32_t)(cap - 1u)) len = (int32_t)(cap - 1u);
    /* Review capture database-prompt: the ALTERNATE transcript records the
     * typed name. The console already echoed it, so only the mirror gets it.
     * ACCEPT and INPUT share the reader and are not covered by a capture. */
    if (len > 0 && xb_interp_ctx(ip)->mirror_output)
        xb_interp_ctx(ip)->mirror_output(xb_interp_ctx(ip)->mirror_user, buf, (uint32_t)len);
    xb_interp_output(ip, "\r", 1u);
    return len > 0 || len == -PAL_EESC ? len : 0;
}

/* The message of an answer that fails, alone on its line: the command ends
 * without an error of its own (cmd-p02-answers, cmd-p03-index). */
int xb_interp_say(xb_interp *ip, int code)
{
    char text[128];
    xb_ctx *ctx = xb_interp_ctx(ip);
    if (!ctx->message || !ctx->message((unsigned)code, text, sizeof text)) return -INTERP_ERR_EVAL;
    xb_interp_output(ip, "\r\n", 2u);
    xb_interp_output(ip, text, rt_strlen(text));
    return INTERP_OK;
}

/* Genuine III+ prompts for a database at these command boundaries. A bare
 * Enter cancels the command. USE must run outside any overlay. Review
 * capture prompt-cancel: a USE that fails is the error of the command that
 * prompted (DELETE is the line shown), so Cancel ends the calling program
 * instead of only that command. The nested USE has no recovery dialog. */
int xb_interp_ensure_table(xb_interp *ip, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    flow_state *fs = flow_state_for(ip);
    int (*handler)(xb_interp *, int, const char *);
    char cmd[FLOW_MAX_LINELEN + 1u] = "USE ";
    int32_t len;
    int rc;

    if (wa_is_open(env, wa_selected(env))) return 1;
    len = xb_interp_ask(ip, "No database is in USE. Enter file name: ", cmd + 4, sizeof(cmd) - 4u);
    if (len <= 0) return 0;
    /* The name is the first word; III+ ignores the rest (cmd-o15-askname). */
    for (rc = 4; cmd[rc] == ' '; rc++) ;
    while (cmd[rc] && cmd[rc] != ' ') rc++;
    cmd[rc] = '\0';
    if (!fs) { if (ec) *ec = 43; return -INTERP_ERR_NOMEM; }
    handler = fs->program_error;
    fs->program_error = 0;
    rc = ibase_do(ip, cmd);
    fs->program_error = handler;
    if (rc == INTERP_OK) return wa_is_open(env, wa_selected(env)) ? 1 : 0;
    if (rc == INTERP_RC_CANCEL || rc == INTERP_RC_QUIT) return rc;
    if (ec) *ec = ibase_last_error(ip);
    return rc < 0 ? rc : -INTERP_ERR_EVAL;
}

int ibase_do_n(xb_interp *ip, const char *prg, uint32_t plen)
{
    flow_state *fs;
    int n, rc, saved_deferred;
    char *joined;ibase_pal_t *pal;

    if (!ip || !prg)
        return -INTERP_ERR_EVAL;

    fs = flow_state_for(ip);
    if (!fs)
        return -INTERP_ERR_NOMEM;
    fs->last_error = 0;

    ibase_ovl_validate_ctx(xb_interp_ctx(ip));
    fs->program = xb_interp_ctx(ip)->program_name;

    pal=xb_interp_pal(ip);
    rc=flow_join_lines(pal,prg,plen,&joined,&plen);
    if(rc){fs->last_error=43;return rc;}
    if(joined)prg=joined;

    /* C34: statement storage is sized by the count pass, not a 512-line cap. */
    n = split_lines(prg, plen, (flow_line *)0, INT32_MAX);
    if (n < 0) {
        if(joined)pal->release(pal,joined);
        fs->last_error = 43;                /* Insufficient memory. */
        return -INTERP_ERR_DEPTH;
    }
    /* A nested program owns its statements' slot. Preserve a deferred error
     * already scheduled while evaluating its caller's command arguments. */
    saved_deferred = xb_interp_ctx(ip)->deferred_error;
    xb_interp_ctx(ip)->deferred_error = 0;
    rc = flow_run_lines(ip, fs, prg, plen, n);
    xb_interp_ctx(ip)->deferred_error = saved_deferred;
    if(joined)pal->release(pal,joined);
    return rc;
}

/* The second half of ibase_do_n: the line arrays sized by the count pass. */
static int flow_run_lines(xb_interp *ip, flow_state *fs, const char *prg,
                          uint32_t plen, int n)
{
    flow_line  small_lines[FLOW_STACK_LINES];
    line_kind  small_kind[FLOW_STACK_LINES];
    ibase_pal_t *pal;
    void *blk;
    int rc;
    if (n <= FLOW_STACK_LINES)
        return flow_exec_lines(ip, fs, prg, plen, n, small_lines, small_kind);
    pal = xb_interp_pal(ip);
    if((uint32_t)n>UINT32_MAX/(uint32_t)(sizeof(flow_line)+sizeof(line_kind))){
        fs->last_error=43;return -INTERP_ERR_NOMEM;
    }
    blk = (pal && pal->acquire)
        ? pal->acquire(pal, (uint32_t)n * (uint32_t)(sizeof(flow_line) + sizeof(line_kind)))
        : (void *)0;
    if (!blk) {
        fs->last_error = 43;                /* Insufficient memory. */
        return -INTERP_ERR_NOMEM;
    }
    rc = flow_exec_lines(ip, fs, prg, plen, n, (flow_line *)blk,
                         (line_kind *)((flow_line *)blk + n));
    pal->release(pal, blk);
    return rc;
}

static int flow_exec_lines(xb_interp *ip, flow_state *fs, const char *prg,
                           uint32_t plen, int n, flow_line *s_lines,
                           line_kind *s_kind)
{
    xb_ctx *ctx;
    flow_prog fp;
    flow_signal sig = SIG_NONE;
    int i, rc, ec = 0;

    if (split_lines(prg, plen, s_lines, n) != n)
        return -INTERP_ERR_DEPTH;           /* cannot happen: same text */

    /* classify each line (needs a NUL-terminated working copy). */
    for (i = 0; i < n; i++) {
        char buf[FLOW_MAX_LINELEN + 1];
        const char *rest;
        if(!s_lines[i].len) { s_kind[i]=LK_COMMENT;continue; }
        if (copy_line(&s_lines[i], buf, sizeof(buf)) != 0) {
            fs->last_error = 18;            /* Line exceeds maximum of 254 */
            return -INTERP_ERR_DEPTH;
        }
        s_kind[i] = line_classify(buf, &rest);
        (void)rest;                    /* guard text is re-derived per use */
    }

    /* Install the COMPOSED resolver: save the work-area resolver, then point the
     * ctx at flow_resolve. PRESERVE every other ctx field (set_exact, scratch,
     * ctx_today, and any cursor hook a parallel lane adds) -- ONLY resolve/user
     * change. We deliberately DO NOT restore on return: flow_resolve delegates to
     * the saved work-area resolver for fields, so field resolution is unchanged,
     * and leaving it installed lets memvars persist across ibase_do calls on the
     * same interp AND is the fresh-interp detector used by flow_state_for. We only
     * (re)capture the delegate when it is NOT already flow_resolve, so a second
     * ibase_do does not capture flow_resolve as its own delegate (infinite loop). */
    ctx = xb_interp_ctx(ip);
    if (ctx->resolve != flow_resolve) {
        ibase_ovl_validate_ctx(ctx);
        fs->saved_resolve = ctx->resolve;
        fs->saved_user    = ctx->user;
    }
    ibase_bind_resolver(ctx,flow_resolve,fs);

    fp.ip     = ip;
    fp.fs     = fs;
    fp.lines  = s_lines;
    fp.kind   = s_kind;
    fp.nlines = n;
    fp.recovered = 0;

    rc = run_block(&fp, 0, n, &sig, &ec);

    /* A LOOP/EXIT that bubbled to the top level (outside any DO WHILE) is a
     * structure error. */
    if (rc == INTERP_OK && sig != SIG_NONE) {
        rc = -INTERP_ERR_STRUCT;
        ec = 0;
    }

    /* NOTE: we leave ctx->resolve == flow_resolve (it delegates to the saved
     * work-area resolver). See the install comment + flow_state_for. All other
     * ctx fields are untouched. */

    if (rc != INTERP_OK) {
        /* record the dBASE catalog ordinal where the eval produced one,
         * else the structural/interp code. */
        fs->last_error = fl_catalog(ip, rc, ec);
        return rc;
    }
    /* Programming III+ N5-30: successful handler statements must preserve
     * the trapped error instead of replacing the original #12 with zero. */
    fs->last_error = ctx->error_number;
    return INTERP_OK;
}
