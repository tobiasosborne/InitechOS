/*
 * os/ibase/cmd/proc.c -- IBASE (InitechBase) procedures + scope + keyboard-I/O
 *                         command module. Step S5.7 (Phase 5 interpreter).
 *
 * THE ARTIFACT (CLAUDE.md CLAUDE.md, The constitution): freestanding (-ffreestanding -nostdlib). Uses
 * ONLY <stdint.h> and the ibase/ engine headers. No libc, no int 0x21 -- every
 * byte of OS contact goes through the PAL carried by the interpreter (cooked
 * line input via pal->conin_line, single key via pal->conin_char, prompts via
 * pal->conout). Memory is fixed/static (no malloc). ASCII-clean (CLAUDE.md, The constitution).
 * Fail loud (CLAUDE.md, The constitution). Reproducible (CLAUDE.md, The constitution): pure function of (program text,
 * interp state, the PAL's scripted/injected console).
 *
 * dBASE III PLUS 1.1 ONLY (plan Sec 2.C).
 *
 * WHAT THIS IS (the S5.7 contract): a single xb_cmd_hook registered into the
 * executor's command-hook CHAIN (interp.h xb_interp_add_cmd_hook), the same shape
 * query.c (S5.4) / mutate.c (S5.5) / set.c (S5.6) use. It adds the procedure,
 * scope, and keyboard-I/O verbs WITHOUT editing flow.c:
 *
 *   DO <name> [WITH <arg list>]   call a PROCEDURE (or main program) by name
 *   PROCEDURE <name>              start a named routine (skipped at top level)
 *   PARAMETERS <name list>        bind the WITH args BY POSITION (PRIVATE)
 *   RETURN                        leave the current routine (clean early exit)
 *   PUBLIC  <name list>           declare level-0 globals (survive RETURN)
 *   PRIVATE <name list>           shadow caller/PUBLIC vars; restored on RETURN
 *   ACCEPT  [<prompt>] TO <m>     read a line -> always Character
 *   INPUT   [<prompt>] TO <m>     read a line -> EVALUATED, typed by the input
 *   WAIT    [<prompt>] [TO <m>]   read ONE key -> 1-char Character (or "")
 *   ON ERROR <command>            install a runtime-error trap; ON ERROR clears it
 *
 * THE SCOPE MODEL lives in flow.c (the memvar-table owner). This module DRIVES it:
 *   DO <name> -> xb_interp_scope_enter -> run the procedure body via ibase_do ->
 *   xb_interp_scope_leave. PARAMETERS -> xb_interp_store_param (by position).
 *   PUBLIC/PRIVATE -> xb_interp_declare_public / _private. The auto-private rule
 *   (a STORE/= to an unseen name creates it at the current level) is in
 *   xb_interp_store. (memory-variables.md sec 3; the flow.c scope header.)
 *
 * PROGRAM / PROCEDURE SOURCE. dBASE runs a .prg top to bottom UNTIL the first
 * PROCEDURE / RETURN / EOF; the PROCEDURE blocks below are callable by DO. This
 * module is given the WHOLE source via proc_run(ip, prg): it registers the source
 * (so DO can scan it for PROCEDURE blocks) and runs the MAIN body (the slice
 * before the first top-level PROCEDURE) through ibase_do. ibase_do is RE-ENTRANT
 * (flow.c keeps line pools on the stack), so DO recurses: a PROCEDURE body that
 * itself DOes another PROCEDURE works to FLOW_MAX_SCOPE depth (CLAUDE.md, The constitution fail-loud
 * cap past that).
 *
 * RETURN. A RETURN inside a procedure body (possibly nested in an IF/DO WHILE)
 * must leave the routine immediately. The RETURN hook returns the special
 * negative sentinel PROC_RC_RETURN; the flow executor bubbles it up out of any
 * enclosing IF/DO WHILE/DO CASE (run_block returns on rc != INTERP_OK), so the
 * ibase_do running the body stops at RETURN; proc_call catches PROC_RC_RETURN and
 * treats it as a CLEAN return. A RETURN at the MAIN level is likewise clean.
 *
 * GATED (loud-skip in the oracle; plan Sec 7 / corpus Open-questions):
 *   - PARAMETERS by-REFERENCE write-back exactness (a bare WITH name aliasing the
 *     caller's var) -- we pass BY VALUE only (control-flow-and-procedures.md
 *     Open-q 6/7 + memory-variables.md Open-q 5).
 *   - An unassigned PRIVATE declaration has no value; it hides the outer
 *     definition until assigned. PUBLIC starts .F. (real dml/memory mint).
 * Disk DO / SET PROCEDURE: real III+ do-file-mint/{basic,precedence,depth,
 * handler,parameters,master,missing}/GOLD.OUT (initech-104j3). All DO calls
 * share the loader, scope, transfer and error paths below.
 *
 * Ref (CLAUDE.md, The constitution):
 *   - ../dbase3-decomp/specs/commands/control-flow-and-procedures.md sec 7-8
 *     (DO/PROCEDURE/PARAMETERS/RETURN/DO WITH; by-ref/by-value; search order).
 *   - ../dbase3-decomp/specs/commands/programming-and-io.md sec 8-10,14
 *     (ACCEPT/INPUT/WAIT; ON ERROR trap install/clear + ERROR()).
 *   - ../dbase3-decomp/specs/language/memory-variables.md sec 2.1, sec 3
 *     (ACCEPT=C / INPUT=typed / WAIT=1-char; PUBLIC/PRIVATE/PARAMETERS scope).
 *   - spec/ibase/dbase_msg_codes.tsv (#9 mismatch, #16 unrecognized, #37 not
 *     logical, #93 No PARAMETER statement found., #94 Wrong number of parameters.).
 *   - os/ibase/include/ibase/interp.h (the xb_cmd_hook chain + the S5.7 scope API).
 *   - os/ibase/include/ibase/eval.h (xb_lex/xb_parse/xb_eval -- INPUT evaluation).
 *   - os/ibase/include/ibase/pal.h (conin_line / conin_char / conout -- the only
 *     OS surface here).
 */

#include "ibase/lifetime.h"
#include <stdint.h>

#include "ibase/interp.h"
#include "ibase/eval.h"
#include "ibase/value.h"
#include "ibase/rt.h"
#include "ibase/pal.h"
#include "ibase/set.h"

/* ===================================================================== */
/* Tunables (bounded -- CLAUDE.md, The constitution fail-loud on overflow, never UB)            */
/* ===================================================================== */

#define P_MAX_TOKS     128   /* per-expression token pool (INPUT eval) */
#define P_MAX_NODES    128   /* per-expression node pool */
#define P_MAX_EXPR     254   /* one expression / prompt working copy */
#define P_MAX_NAME     11    /* dBASE memvar/procedure name: 10 + NUL */
#define P_MAX_ARGS     16    /* DO ... WITH arg list / PARAMETERS list cap */
#define P_REF_NAME     12    /* a memory variable name (10) and its NUL */

/* DO ... WITH by reference (real III+ base-caps/initech-8pyyp): a memory
 * variable named alone is the caller's variable, a parenthesised name or any
 * other expression a copy. The PARAMETERS name bound to each position is
 * written back to the caller's variable when the routine returns normally.
 * A heap block taken only by a call that passes one (the 20-level DO WITH
 * capture depth-with passes expressions and must keep its memory). */
typedef struct {
    char   ref[P_MAX_ARGS][P_REF_NAME];    /* caller's name, "" = by value */
    char   param[P_MAX_ARGS][P_REF_NAME];  /* PARAMETERS name, "" = unbound */
    char  *blk[P_MAX_ARGS];
} p_byref;
#define P_MAX_LINEIN   256   /* one cooked input line (ACCEPT/INPUT) */
#define P_MAX_ONERR    254   /* the installed ON ERROR command text */
/* Concurrent interpreters with proc state. Pure dimensioning knob, tied to the
 * flow registry it mirrors: the InitechDOS .COM build passes -DFLOW_MAX_REGISTRY=1
 * (ADR-0009 DEC-03) -- one interpreter -- and the 16-entry host default would
 * spend ~4 KiB of the full IBASE.COM BSS reserve (ibase.ld ASSERT) on slots
 * that can never be used (initech-39e5 added the ON ESCAPE trap text). */
#ifdef FLOW_MAX_REGISTRY
# define P_REGISTRY    FLOW_MAX_REGISTRY
#else
# define P_REGISTRY    16
#endif

/* dBASE catalog ordinals (spec/ibase/dbase_msg_codes.tsv -- the ENGINE table). */
#define P_MSG_NO_PARAM      93  /* "No PARAMETER statement found." */
#define P_MSG_WRONG_PARAM   94  /* "Wrong number of parameters." */
#define P_MSG_NOT_FOUND      1  /* "File does not exist." */
#define P_MAX_FILE         128

/* RETURN sentinel: a negative rc the flow executor bubbles up out of nested
 * control flow; proc_call maps it to a clean return. Chosen WELL outside the
 * interp_err range (1..8) and the 1..151 dBASE catalog so it can never be
 * mistaken for a real error code recorded by ibase_last_error. */
#define PROC_RC_RETURN  (-20000)
/* RETURN TO MASTER (Using III+ U5-183): unwinds DO frames until the frame
 * called FROM the highest-level program, which resumes after its DO. */
#define PROC_RC_RETURN_MASTER (-20001)
/* RETRY raised in a routine body (Using III+ U5-182). p_call turns it into
 * INTERP_RC_RETRY (re-run the caller's DO) or, for the routine an ON ERROR
 * trap called, PROC_RC_RETRY_TRAP (re-run the failed statement). */
#define PROC_RC_RETRY         (-20002)
#define PROC_RC_RETRY_TRAP    (-20004)

/* DO nesting cap. Using III+ U7-4: "DOs nested too deep. [103] You can only
 * have a maximum of 20 nested DO commands." Real III+ 1.1 (mint ibasectl
 * NEST.TXT, dosbox-x): the top-level program counts as level 1 and the DO
 * that would open level 21 fails with ERROR()=103, MESSAGE()="DOs nested too
 * deep." (TRAP 19 103). The cap must also FIT: every level now costs ~2 KiB of
 * the 64 KiB IBASE.COM stack (initech-39e5, audit L003). */
#ifndef P_MAX_DO_NEST
#define P_MAX_DO_NEST       20
#endif
#define P_MSG_DO_DEEP       103 /* "DOs nested too deep." */
#define P_MAX_PRGNAME       16
/* A DO level's program as typed, path included: a DOS 3.30 path is at most
 * 64 characters after its drive (real III+ base-caps/initech-benum prints
 * C:\SAMPLES\Y2KACCT whole). */
#define P_MAX_FRAMENAME     68

/* ===================================================================== */
/* Per-interpreter proc state (registered source + ON ERROR trap).         */
/* Bounded static registry, the same idiom as flow.c / query.c -- the       */
/* engine is single-threaded cooperative; no malloc.                        */
/* ===================================================================== */

typedef struct {
    char *text;
    unsigned refs;              /* installed library + active calls */
    char name[P_MAX_FRAMENAME]; /* as typed after SET PROCEDURE TO */
} proc_library;

typedef struct {
    const char *source;          /* the registered program source (proc_run) */
    proc_library *library;       /* SET PROCEDURE source, separate from caller */
    char        onerr[P_MAX_ONERR + 1]; /* installed ON ERROR command, "" = none */
    int         has_onerr;       /* 1 = an ON ERROR trap is installed */
    int         in_handler;      /* active handler; no re-entry */

    /* the pending DO ... WITH arg vector for the routine CURRENTLY being entered.
     * A PARAMETERS line in that routine's body binds these positionally. The
     * vector lives in the calling p_do frame (alive for the whole call); only
     * the pointer/count are saved/restored around a nested p_call. */
    xb_val     *pending_args;
    int         pending_nargs;
    int         params_seen;     /* 1 once a PARAMETERS line ran for this call */
    p_byref    *pending_byref;   /* the next p_call's by-reference names */
    p_byref    *binding;         /* the call PARAMETERS is binding for */

    /* initech-39e5 program control. */
    char        onesc[P_MAX_ONERR + 1]; /* installed ON ESCAPE command */
    int         has_onesc;
    int         in_esc;          /* running the ON ESCAPE trap (no re-entry) */
    char        onkey[P_MAX_ONERR + 1];
    int         in_key;
    int         do_depth;        /* active DO levels (top program = 1) */
    int         master_depth;    /* do_depth of the highest-level program */
    int         handler_depth;   /* do_depth when the ON ERROR trap fired */
    int         run_depth;       /* nested proc_run calls (1 = outermost) */
    char        prgname[P_MAX_PRGNAME]; /* running program, "" = dot prompt */
    /* The program file of each DO level, as typed: frame[0] is the top. */
    char        frame[P_MAX_DO_NEST + 1][P_MAX_FRAMENAME];
    int       (*suspend)(xb_interp *); /* nested dot prompt for "S" */
} proc_state;

static xb_interp  *g_key[P_REGISTRY];
static proc_state  g_val[P_REGISTRY];
static int         g_n;

static proc_state *proc_state_for(xb_interp *ip)
{
    IBASE_RETAIN(ip);
    int i;
    if (!ip)
        return (proc_state *)0;
    for (i = 0; i < g_n; i++) {
        if (g_key[i] == ip)
            return &g_val[i];
    }
    if (g_n >= P_REGISTRY)
        return (proc_state *)0;          /* too many live interpreters: fail loud */
    IBASE_RETAIN(ip);
    g_key[g_n] = ip;
    /* every field starts empty/zero: no source, no ON ERROR / ON ESCAPE
     * trap, no pending WITH args, depth 0, dot prompt (prgname ""), no
     * suspend hook -- one fill instead of a store per field. */
    rt_memset(&g_val[g_n], 0, (uint32_t)sizeof(g_val[0]));
    return &g_val[g_n++];
}

/* ===================================================================== */
/* Small ASCII helpers (freestanding; no libc)                            */
/* ===================================================================== */

static char p_up1(char c)
{
    if (c >= 'a' && c <= 'z')
        return (char)(c - 'a' + 'A');
    return c;
}

static int p_isspace(char c) { return c == ' ' || c == '\t'; }

/* (case-insensitive keyword equality is rt_kw_index -- ibase/rt.h) */

/* skip leading blanks; return pointer past them. */
static const char *p_skip_ws(const char *s)
{
    while (*s != '\0' && p_isspace(*s)) s++;
    return s;
}

/*
 * p_ci_eq_prefix: does the text at `s` (bounded above by `le`) begin with the
 * keyword `kw` as a WHOLE WORD (kw matched case-insensitively, then end-of-line
 * or a blank)? Used to spot a "PROCEDURE <name>" line. Returns typed length/0.
 */
static int p_ci_eq_prefix(const char *s, const char *kw, const char *le)
{
    int n = rt_kw_match(s, kw);
    return s + n <= le ? n : 0;
}

/* ===================================================================== */
/* Expression evaluation through the interp ctx (INPUT + a prompt expC)    */
/* ===================================================================== */

/* ===================================================================== */
/* The " TO " keyword splitter (ACCEPT/INPUT/WAIT prompt-vs-target)        */
/* ===================================================================== */

/*
 * p_find_to: locate a whole-word " TO " at the TOP level (outside string
 * literals) in `s`. On a hit, *to_at = the offset of the 'T'. Returns 1/0.
 */
static int p_find_to(const char *s, uint32_t *to_at)
{
    char quote = 0;
    uint32_t i;
    char prev = ' ';
    for (i = 0; s[i] != '\0'; i++) {
        char c = s[i];
        if (rt_literal_byte(c, &quote)) { prev = c; continue; }
        if (p_isspace(prev) && p_up1(c) == 'T' && p_up1(s[i + 1]) == 'O' &&
            (s[i + 2] == '\0' || p_isspace(s[i + 2]))) {
            *to_at = i;
            return 1;
        }
        prev = c;
    }
    return 0;
}

/* copy the first blank-delimited name (upper-cased) from `s` into nm[P_MAX_NAME].
 * returns the name length, or 0 if none. */
static uint32_t p_take_name(const char *s, char *nm)
{
    uint32_t n = 0;
    s = p_skip_ws(s);
    while (*s != '\0' && !p_isspace(*s) && *s != ',') {
        char c = *s;
        int wordch = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                     (c >= '0' && c <= '9') || c == '_';
        if (!wordch) break;
        if (n < (uint32_t)(P_MAX_NAME - 1)) nm[n++] = p_up1(c);
        s++;
    }
    nm[n] = '\0';
    return n;
}

/* ===================================================================== */
/* ACCEPT / INPUT / WAIT                                                   */
/* ===================================================================== */

/*
 * p_emit_prompt: evaluate the prompt expression `pexpr` (an expC, may be empty)
 * and conout it (no trailing newline). An empty prompt emits nothing. A non-C
 * prompt is fail-loud (#9) -- the prompt MUST be a character expression
 * (programming-and-io.md ACCEPT/INPUT/WAIT). `lead`, when given, is written
 * first, prompt or not, once the prompt has evaluated. Returns 0 or negative.
 */
static int p_emit_prompt(xb_interp *ip, const char *pexpr, const char *lead, int *ec)
{
    xb_val v;
    int rc;
    const char *p = p_skip_ws(pexpr);
    if (*p == '\0') {                       /* no prompt */
        if (lead) xb_interp_output(ip, lead, rt_strlen(lead));
        if (ec) *ec = 0;
        return INTERP_OK;
    }
    rc = xb_interp_eval(ip, p, &v, ec);
    if (rc != INTERP_OK)
        return rc;
    if (v.t != XB_C && v.t != XB_M) {
        if (ec) *ec = XBEE_MISMATCH;        /* prompt must be Character (#9) */
        return -INTERP_ERR_EVAL;
    }
    if (lead) xb_interp_output(ip, lead, rt_strlen(lead));
    if(v.u.c.p) xb_interp_output(ip,v.u.c.p,(uint32_t)v.u.c.len);
    if (ec) *ec = 0;
    return INTERP_OK;
}

/*
 * p_split_prompt_to: parse "[<prompt>] TO <m>" -- the ACCEPT/INPUT grammar. On a
 * found " TO ", copy the prompt slice (trimmed) into pbuf and the target name
 * into nm, return 1. If there is no " TO ", return 0 (the caller fails loud).
 */
static int p_split_prompt_to(const char *args, char *pbuf, uint32_t pcap,
                             char *nm)
{
    uint32_t to_at, plen, i;
    const char *tgt;
    if (!p_find_to(args, &to_at))
        return 0;
    plen = to_at;
    while (plen > 0u && p_isspace(args[plen - 1])) plen--;
    if (plen >= pcap) plen = pcap - 1u;
    for (i = 0; i < plen; i++) pbuf[i] = args[i];
    pbuf[plen] = '\0';
    tgt = args + to_at + 2;                 /* past "TO" */
    if (p_take_name(tgt, nm) == 0u)
        return 0;
    return 1;
}

/* ACCEPT and INPUT start on a new line, with or without a prompt and even
 * at column 0, and the ALTERNATE transcript records the typed answer and
 * the Enter's CR (review 7 probe p5; genuine ~/w/base-caps/fdphv-accept:
 * "\r\nX? xyz\r\r\nY? q\r"). The console has already echoed the answer. */
static void p_record_answer(xb_interp *ip, const char *line, int32_t len)
{
    xb_ctx *ctx = xb_interp_ctx(ip);
    if (len < 0) return;                     /* EOF: nothing was typed */
    if (len > 0 && ctx->mirror_output)
        ctx->mirror_output(ctx->mirror_user, line, (uint32_t)len);
    xb_interp_output(ip, "\r", 1u);
}

static void p_out(xb_interp *ip, const char *s);

/* read one cooked line into buf (cap), stripping a trailing newline. Returns the
 * length (>=0), -PAL_EESC with the text in buf when Esc left it, or -1 on EOF. */
static int32_t p_readline(xb_interp *ip, char *buf, uint32_t cap)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    int32_t n;
    if (!pal || !pal->conin_line) { buf[0] = '\0'; return -1; }
    n = xb_interp_read_line(ip,buf,cap);
    if (n == -PAL_EESC) return n;
    if (n < 0) { buf[0] = '\0'; return -1; }
    if ((uint32_t)n >= cap) n = (int32_t)(cap - 1u);
    buf[n] = '\0';
    return n;
}

/* ACCEPT [<prompt>] TO <memvarC>: store the raw line as Character. */
static int p_accept(xb_interp *ip, const char *args, int *ec)
{
    char pbuf[P_MAX_EXPR + 1];
    char nm[P_MAX_NAME];
    char line[P_MAX_LINEIN];
    int32_t len;
    xb_val v;
    int rc;

    int esc = 0;

    if (!p_split_prompt_to(args, pbuf, sizeof(pbuf), nm)) {
        if (ec) *ec = 0;                     /* ACCEPT without TO <m> */
        return -INTERP_ERR_SYNTAX;
    }
    rc = p_emit_prompt(ip, pbuf, "\r\n", ec);
    if (rc != INTERP_OK) return rc;

    len = p_readline(ip, line, sizeof(line));
    p_record_answer(ip, line, len);
    /* Esc leaves the first letter in the variable (cmd-o05-escline). */
    if (len == -PAL_EESC) { esc = 1; len = line[0] ? 1 : 0; }
    if (len < 0) len = 0;                    /* EOF -> "" (null string) */
    /* ACCEPT is ALWAYS Character (programming-and-io.md sec 8). xb_interp_store
     * copies the C bytes into the memvar arena, so `line` may be on the stack. */
    v = xb_c(line, (uint16_t)len);
    rc = xb_interp_store(ip, nm, &v);
    if (rc != INTERP_OK) { if (ec) *ec = 0; return rc; }
    if (ec) *ec = 0;
    return esc ? xb_interp_line_escape(ip) : INTERP_OK;
}

/* The expression `line` begins with: genuine III+ takes 12DIR as 12. What
 * follows a complete expression is #36 to the evaluator, so it is cut off
 * from the end until the rest stands alone. */
static int p_eval_first(xb_interp *ip, char *line, xb_val *v, int *ec)
{
    uint32_t n = rt_strlen(line);
    int rc = xb_interp_eval(ip, line, v, ec);
    while (rc == -INTERP_ERR_PARSE && ec && *ec == 36 && n > 1u) {
        line[--n] = '\0';
        rc = xb_interp_eval(ip, line, v, ec);
    }
    return rc;
}

/* INPUT [<prompt>] TO <memvar>: EVALUATE the line; the var takes its type. */
static int p_input(xb_interp *ip, const char *args, int *ec)
{
    char pbuf[P_MAX_EXPR + 1];
    char nm[P_MAX_NAME];
    char line[P_MAX_LINEIN];
    int32_t len;
    xb_val v;
    int rc;

    if (!p_split_prompt_to(args, pbuf, sizeof(pbuf), nm)) {
        if (ec) *ec = 0;
        return -INTERP_ERR_SYNTAX;
    }
    /* An empty line asks again, and so does an expression that fails, after
     * its message alone: ON ERROR does not see it (cmd-o07-input,
     * cmd-o09-inputerr). */
    for (;;) {
        char message[128];
        rc = p_emit_prompt(ip, pbuf, "\r\n", ec);
        if (rc != INTERP_OK) return rc;
        len = p_readline(ip, line, sizeof(line));
        p_record_answer(ip, line, len);
        if (len < 0) break;
        if (!*p_skip_ws(line)) continue;
        /* The typed text is an expression: "12.5"->N, .T.->L, 'abc'->C. */
        rc = p_eval_first(ip, line, &v, ec);
        if (rc == INTERP_OK) {
            rc = xb_interp_store(ip, nm, &v);
            if (ec) *ec = 0;
            return rc;
        }
        if (!xb_interp_ctx(ip)->message ||
            !xb_interp_ctx(ip)->message((unsigned)(ec ? *ec : 0), message, sizeof message)) return rc;
        p_out(ip, "\r\n");
        p_out(ip, message);
    }
    if (len == -PAL_EESC) {                  /* the variable stays as it was */
        if (ec) *ec = 0;
        return xb_interp_line_escape(ip);
    }
    /* End of a redirected input: a null Character string, so that the
     * memvar exists (AUTHORED). */
    v = xb_c(line, 0);
    rc = xb_interp_store(ip, nm, &v);
    if (ec) *ec = 0;
    return rc;
}

/* WAIT [<prompt>] [TO <memvarC>]: read ONE key -> 1-char Character (or ""). */
static int p_wait(xb_interp *ip, const char *args, int *ec)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    char pbuf[P_MAX_EXPR + 1];
    char nm[P_MAX_NAME];
    int has_to;
    int32_t key;
    char ch[1];
    xb_val v;
    int rc;

    has_to = p_split_prompt_to(args, pbuf, sizeof(pbuf), nm);
    if (!has_to) {
        /* No " TO ": the entire argument is the (optional) prompt expression. */
        const char *p = p_skip_ws(args);
        uint32_t i = 0;
        while (*p != '\0' && i < (uint32_t)P_MAX_EXPR) pbuf[i++] = *p++;
        pbuf[i] = '\0';
        nm[0] = '\0';
    }
    /* Real III+ forms-f34-wait: WAIT starts its own line, says "Press any
     * key to continue..." when it has no prompt, and echoes a printable key
     * after the prompt; the next output starts the next line. */
    if (*p_skip_ws(pbuf) == '\0') {
        static const char dflt[] = "\r\nPress any key to continue...";
        xb_interp_output(ip, dflt, (uint32_t)(sizeof dflt - 1u));
    } else {
        rc = p_emit_prompt(ip, pbuf, "\r\n", ec);
        if (rc != INTERP_OK) return rc;
    }

    key = (pal && pal->conin_char) ? pal->conin_char(pal) : -1;
    if (key >= 0x20 && key <= 0x7E) { ch[0] = (char)key; xb_interp_output(ip, ch, 1u); }

    if (has_to) {
        /* store the key: a printable key -> 1-char C; a non-printing key / EOF
         * -> null string "" (programming-and-io.md sec 10; memory-variables.md
         * sec 2.1). */
        if (key >= 0x20 && key <= 0x7E) {
            ch[0] = (char)key;
            v = xb_c(ch, 1);
        } else {
            v = xb_c(ch, 0);                /* "" for control / EOF keys */
        }
        rc = xb_interp_store(ip, nm, &v);
        if (rc != INTERP_OK) { if (ec) *ec = 0; return rc; }
    }
    if (ec) *ec = 0;
    return INTERP_OK;
}

/* ===================================================================== */
/* PUBLIC / PRIVATE / PARAMETERS  (name-list parsing)                     */
/* ===================================================================== */

/*
 * p_for_each_name: call `each(ip, name, ud)` for every comma-separated name in
 * `args`. Returns INTERP_OK, or the first negative rc `each` produced. A name
 * list with zero names is a syntax error.
 */
static int p_for_each_name(xb_interp *ip, const char *args,
                           int (*each)(xb_interp *, const char *, void *),
                           void *ud, int *ec)
{
    const char *q = args;
    int any = 0, rc;
    for (;;) {
        char nm[P_MAX_NAME];
        uint32_t n;
        q = p_skip_ws(q);
        n = p_take_name(q, nm);
        if (n > 0u) {
            any = 1;
            rc = each(ip, nm, ud);
            if (rc != INTERP_OK) { if (ec) *ec = 0; return rc; }
        }
        /* advance to the next comma. */
        while (*q != '\0' && *q != ',') q++;
        if (*q == ',') { q++; continue; }
        break;
    }
    if (!any) { if (ec) *ec = 0; return -INTERP_ERR_SYNTAX; }
    if (ec) *ec = 0;
    return INTERP_OK;
}

static int p_each_public(xb_interp *ip, const char *nm, void *ud)
{
    (void)ud;
    return xb_interp_declare_public(ip, nm);
}

static int p_each_private(xb_interp *ip, const char *nm, void *ud)
{
    (void)ud;
    return xb_interp_declare_private(ip, nm);
}

/* PARAMETERS state threaded through p_for_each_name: the WITH-arg vector. */
typedef struct {
    xb_val *args;
    int     nargs;
    int     idx;       /* next positional arg to bind */
    p_byref *byref;    /* records each bound name, or NULL */
} param_bind;

static int p_each_param(xb_interp *ip, const char *nm, void *ud)
{
    param_bind *pb = (param_bind *)ud;
    if (pb->idx < pb->nargs) {
        xb_val v = pb->args[pb->idx];
        if (pb->byref && pb->idx < P_MAX_ARGS) {
            unsigned k;
            for (k = 0; nm[k] && k + 1 < P_REF_NAME; k++) pb->byref->param[pb->idx][k] = nm[k];
            pb->byref->param[pb->idx][k] = 0;
        }
        pb->idx++;
        return xb_interp_store_param(ip, nm, &v);
    }
    /* FEWER WITH args than PARAMETERS names: the trailing names are declared
     * (uninitialized). The exact III+ 1.1 init value is GATED (XB_U here). */
    pb->idx++;
    return xb_interp_declare_private(ip, nm);
}

/* ===================================================================== */
/* DO <name> [WITH <arg list>]  + PROCEDURE-block lookup in the source     */
/* ===================================================================== */

/* Moved from ibase_main.c's dot-only loader. Every disk DO uses this path;
 * acquire/release bounds storage by the active DO stack, not session length.
 * Ref: do-file-mint/basic and missing; previous 8192-byte bound retained. */
char *proc_load_program(xb_interp *ip, const char *name, uint32_t *len, int *ec)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    char fn[P_MAX_FILE + 4];
    char *buf;
    pal_fd fd = -1;
    int32_t total;
    uint32_t used = 0, n = rt_strlen(name);
    int attempt;
    if (len) *len = 0;
    if (ec) *ec = P_MSG_NOT_FOUND;
    if (!pal || !pal->open || !pal->read || !pal->seek || !pal->close)
        return (char *)0;
    if (n >= P_MAX_FILE) { if (ec) *ec = 10; return (char *)0; }
    rt_memcpy(fn, name, n + 1);
    for (attempt = 0; attempt < 2 && fd < 0; attempt++) {
        if (attempt) rt_memcpy(fn + n, ".PRG", 5);
        fd = pal->open(pal, fn, PAL_RD);
    }
    if (fd < 0) return (char *)0;
    total = pal->seek(pal, fd, 0, PAL_SEEK_END);
    /* C35: an 8192-byte source is valid. The exact-size owned allocation
     * below limits storage by available memory, not an unrelated byte cap. */
    if (total < 0) {
        if (ec) *ec = 18;
        pal->close(pal, fd);
        return (char *)0;
    }
    if (pal->seek(pal, fd, 0, PAL_SEEK_SET) < 0) {
        pal->close(pal, fd);
        return (char *)0;
    }
    buf = pal->acquire && pal->release
        ? (char *)pal->acquire(pal, (uint32_t)total + 1) : (char *)0;
    if (!buf) {
        if (ec) *ec = 43;
        pal->close(pal, fd);
        return (char *)0;
    }
    while (used < (uint32_t)total) {
        int32_t got = pal->read(pal, fd, buf + used, (uint32_t)total - used);
        if (got <= 0) {
            pal->close(pal, fd);
            pal->release(pal, buf);
            return (char *)0;   /* fail loud on premature EOF as well as I/O */
        }
        used += (uint32_t)got;
    }
    pal->close(pal, fd);
    /* 1Ah ends the program wherever it stands, in a line or a string too
     * (genuine III+ 1.1, screen-mint/cmd-m26-eofmark). */
    for (total = 0; (uint32_t)total < used && buf[total] != 0x1A; total++) { }
    used = (uint32_t)total;
    buf[used] = 0;
    if (len) *len = used;
    if (ec) *ec = 0;
    return buf;
}

/* Copy the DO/SET PROCEDURE target word AS TYPED. Procedure lookup is
 * case-insensitive (p_find_procedure), and the disk loader must see the
 * original case: the host PAL is case-sensitive, so upper-casing broke
 * `DO /tmp/.../GREET` at the dot prompt (test-ibase-repl dofile session,
 * initech-9a0f contract kept by initech-104j3). The FAT PAL folds case. */
static int p_file_word(const char **s, char *name, int *ec)
{
    const char *p = p_skip_ws(*s);
    unsigned n = 0;
    while (*p && !p_isspace(*p)) {
        if (n + 1 >= P_MAX_FILE) { if (ec) *ec = 10; return -INTERP_ERR_SYNTAX; }
        name[n++] = *p++;
    }
    name[n] = 0;
    *s = p_skip_ws(p);
    if (!n) { if (ec) *ec = 10; return -INTERP_ERR_SYNTAX; }
    return INTERP_OK;
}

static void p_library_release(xb_interp *ip, proc_library *library)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    if (library && --library->refs == 0) {
        pal->release(pal, library->text);
        pal->release(pal, library);
    }
}

/* Drop only the installed reference; active calls retain their own. */
static void p_clear_library(xb_interp *ip, proc_state *ps)
{
    p_library_release(ip, ps->library);
    ps->library = (proc_library *)0;
}

/* HELP.DBS _CLOSE / _SET PROCEDURE, and real III+ 1.1 do-file-mint/close:
 * outside the library, CLOSE PROCEDURE / ALL restores disk lookup; inside
 * an active library routine both leave the library selected, even after
 * RETURN. This is not a deferred close. SET PROCEDURE retains its existing
 * replacement semantics, with active references keeping the old text alive. */
void proc_close_library(xb_interp *ip)
{
    proc_state *ps = proc_state_for(ip);
    if (ps && ps->library
        && ps->library->refs == 1
        ) p_clear_library(ip, ps);
}

static void proc_teardown(xb_interp *ip)
{
    proc_state *ps = proc_state_for(ip);
    if (ps) p_clear_library(ip, ps);
}

static void p_copy_name(char *out, const char *name)
{
    unsigned i;
    for (i = 0; name[i] && i + 1 < P_MAX_FRAMENAME; i++) out[i] = name[i];
    out[i] = 0;
}

/* A running library routine retains its source across SET PROCEDURE changes.
 * The installed library and caller source must never alias freed storage. */
static int p_set_procedure(xb_interp *ip, proc_state *ps, const char *args, int *ec)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    proc_library *library = (proc_library *)0;
    char name[P_MAX_FILE], *source;
    const char *p = p_skip_ws(args);
    int rc;
    if (rt_kw_word(p, "TO\0", (int *)0) != 0) {
        if (ec) *ec = 10;
        return -INTERP_ERR_SYNTAX;
    }
    p = p_skip_ws(p + 2);
    if (*p) {
        rc = p_file_word(&p, name, ec);
        if (rc != INTERP_OK) return rc;
        if (*p) { if (ec) *ec = 10; return -INTERP_ERR_SYNTAX; }
        source = proc_load_program(ip, name, (uint32_t *)0, ec);
        if (!source) return -INTERP_ERR_EVAL;
        library = (proc_library *)pal->acquire(pal, sizeof(*library));
        if (!library) {
            pal->release(pal, source);
            if (ec) *ec = 43;
            return -INTERP_ERR_NOMEM;
        }
        library->text = source;
        library->refs = 1;
        p_copy_name(library->name, name);
    }
    p_clear_library(ip, ps);
    ps->library = library;
    return INTERP_OK;
}

/*
 * p_find_procedure: scan the registered source for a line "PROCEDURE <name>"
 * (case-insensitive, whole-word) and return a pointer to the FIRST byte AFTER
 * that line (the start of the procedure body), or NULL if not found.
 */
static const char *p_find_procedure(const char *src, const char *name)
{
    const char *p = src;
    if (!src)
        return (const char *)0;
    while (*p != '\0') {
        const char *ls = p;                 /* line start */
        const char *le;                     /* line end (the LF or NUL) */
        const char *t;
        /* find this physical line's end. */
        le = ls;
        while (*le != '\0' && *le != '\n') le++;
        /* does the trimmed line start with "PROCEDURE <name>"? */
        t = p_skip_ws(ls);
        if (le > t && (p_up1(t[0]) == 'P') &&
            p_ci_eq_prefix(t, "PROCEDURE", le)) {
            const char *nm = p_skip_ws(t + rt_kw_match(t, "PROCEDURE"));
            /* compare the name token (whole word) against `name`. */
            int i = 0;
            while (nm + i < le && name[i] != '\0' &&
                   p_up1(nm[i]) == p_up1(name[i]))
                i++;
            if (name[i] == '\0') {
                const char *after = nm + i;
                /* Real DOS .PRG files use CR LF (mint ibasedml/clear).
                 * CR terminates the procedure name just as LF does. */
                if (after >= le || *after == '\r' || p_isspace(*after)) {
                    /* match: body starts on the NEXT physical line. */
                    return (*le == '\n') ? le + 1 : le;
                }
            }
        }
        p = (*le == '\n') ? le + 1 : le;
    }
    return (const char *)0;
}

/*
 * p_body_len: the length of the routine body starting at `body`: up to (not
 * including) the next top-level PROCEDURE line, or the end of the source.
 * RETURN lines are LEFT IN (the RETURN hook stops the body cleanly). The body
 * is then run IN PLACE (ibase_do_n) -- it used to be copied into an 8 KiB
 * stack buffer per DO level, which overran the 64 KiB IBASE.COM stack under
 * recursion (audit 2026-10-23-ibase L003, initech-39e5).
 */
static uint32_t p_body_len(const char *body)
{
    const char *p = body;
    while (*p != '\0') {
        const char *le = p;
        const char *t;
        while (*le != '\0' && *le != '\n') le++;
        t = p_skip_ws(p);
        if (le > t && p_up1(t[0]) == 'P' &&
            p_ci_eq_prefix(t, "PROCEDURE", le))
            break;                          /* next PROCEDURE: body ends here */
        p = (*le == '\n') ? le + 1 : le;
    }
    return (uint32_t)(p - body);
}

/* Outside p_call's frame: the 20-level DO WITH capture depth-with needs
 * every byte of its stack (initech-8pyyp). */
static __attribute__((noinline)) void p_byref_collect(xb_interp *ip, p_byref *byref,
                                                     xb_val *args, int nargs, int rc)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    int i;
    /* Collect the by-reference parameters' final values before their scope
     * goes, keeping character bytes in owned blocks. */
    for (i = 0; i < nargs && i < P_MAX_ARGS; i++) {
        byref->blk[i] = (char *)0;
        if (rc != INTERP_OK || !byref->ref[i][0] || !byref->param[i][0] ||
            xb_interp_get_memvar(ip, byref->param[i], &args[i])) {
            byref->ref[i][0] = 0;
            continue;
        }
        if (args[i].t == XB_C || args[i].t == XB_M) {
            uint32_t n = args[i].u.c.len;
            byref->blk[i] = (char *)pal->acquire(pal, n + 1u);
            if (!byref->blk[i]) { byref->ref[i][0] = 0; continue; }
            rt_memcpy(byref->blk[i], args[i].u.c.p, n);
            args[i].u.c.p = byref->blk[i];
        }
    }
}
static __attribute__((noinline)) void p_byref_store(xb_interp *ip, p_byref *byref,
                                                   xb_val *args, int nargs, int rc)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    int i;
    for (i = 0; i < nargs && i < P_MAX_ARGS; i++) {
        if (byref->ref[i][0] && rc == INTERP_OK)
            (void)xb_interp_store(ip, byref->ref[i], &args[i]);
        if (byref->blk[i]) { pal->release(pal, byref->blk[i]); byref->blk[i] = (char *)0; }
    }
}

/*
 * p_call: run the procedure `name` with the (already evaluated) WITH args.
 * Enters a scope, runs the body via ibase_do, leaves the scope. Maps the RETURN
 * sentinel to a clean return. Returns INTERP_OK or a negative rc (with *ec set).
 */
static int p_call(xb_interp *ip, proc_state *ps, const char *name,
                  xb_val *args, int nargs, int *ec)
{
    const char *body, *saved_source = ps->source;
    ibase_pal_t *pal = xb_interp_pal(ip);
    proc_library *library = ps->library;
    char *disk = (char *)0;
    char saved_name[P_MAX_PRGNAME];
    int rc, scoped, depth_before = ps->do_depth, saved_master = ps->master_depth;
    p_byref *byref = ps->pending_byref;
    ps->pending_byref = (p_byref *)0;
    /* Using III+ U7-4 [103] + mint ibasectl NEST.TXT: at most 20 DO levels. */
    if (ps->do_depth >= P_MAX_DO_NEST
        ) {
        if (ec) *ec = P_MSG_DO_DEEP;
        return -INTERP_ERR_DEPTH;
    }

    /* Selected procedure file wins over a same-named disk .PRG (real
     * precedence/GOLD.OUT). Keep proc_run's in-memory source API for callers
     * that supply PROCEDURE blocks directly, as the existing proc oracle does. */
    body = p_find_procedure(library ? library->text : (const char *)0, name);
    if (body) library->refs++;
    else {
        library = (proc_library *)0;
        body = p_find_procedure(ps->source, name);
    }
    if (!body) {
        disk = proc_load_program(ip, name, (uint32_t *)0, ec);
        if (!disk) {
            /* In a running program a missing DO file is error 1 (real III+
             * do-file-mint/missing GOLD.OUT). At the dot prompt main's
             * committed contract renders 16 (test-ibase-repl dofile,
             * initech-9a0f); no real dot-prompt capture exists yet (the
             * dosbox-x stdin probe hangs -- III+ reads the BIOS keyboard),
             * so keep 16 only for a directly typed DO. initech-104j3. */
            if (ec && *ec == P_MSG_NOT_FOUND &&
                xb_interp_ctx(ip)->dot_command)
                *ec = 16;       /* "Unrecognized command verb." */
            return -INTERP_ERR_EVAL;
        }
        body = disk;
        ps->source = disk;
        rt_memcpy(saved_name, ps->prgname, sizeof(saved_name));
        unsigned i;
        for (i = 0; name[i] && i + 1 < sizeof(ps->prgname); i++)
            ps->prgname[i] = p_up1(name[i]);
        ps->prgname[i] = 0;
    }
    if (!depth_before && disk) ps->master_depth = 1;

    /* push a DO-call scope; bind PARAMETERS happens inside the body via the
     * PARAMETERS verb, which reads the pending arg vector below. */
    scoped = depth_before || !disk;
    rc = scoped ? xb_interp_scope_enter(ip) : INTERP_OK;
    if (rc < 0) { if (ec) *ec = 43; goto done; }

    /* stash the pending WITH args so a PARAMETERS line in the body can bind them
     * positionally (proc_state-level, since the body runs via a fresh ibase_do). */
    {
        int saved_n = ps->pending_nargs;
        xb_val *saved_args = ps->pending_args;
        int saved_seen = ps->params_seen;
        p_byref *saved_binding = ps->binding;
        int body_ec = 0;

        ps->binding = byref;
        ps->pending_args  = args;
        ps->pending_nargs = nargs;
        ps->params_seen   = 0;

        depth_before = ps->do_depth;
        /* Review capture call-trace and mint ibasectl RAW.TXT: a level
         * names its disk program, or the procedure file its routine came
         * from; a routine of the running program keeps that program. */
        p_copy_name(ps->frame[depth_before], disk ? name : library ? library->name :
                    depth_before ? ps->frame[depth_before - 1] : ps->prgname);
        ps->do_depth++;
        { uint8_t dot=xb_interp_ctx(ip)->dot_command;
          xb_interp_ctx(ip)->dot_command=0;
          if(dot)ibase_status_refresh(ip);
          rc = ibase_do_n(ip, body, p_body_len(body));
          xb_interp_ctx(ip)->dot_command=dot; }
        ps->do_depth = depth_before;
        /* The nested ibase_do recorded the failing statement's catalogue
         * ordinal in ibase_last_error; capture it before any outer layer
         * re-derives one from the bare rc class (fl_catalog maps an eval
         * failure to 10, losing e.g. 9 -- test-ibase-console-emu, caught
         * by test-merge-ibase; initech-104j3). */
        body_ec = ibase_last_error(ip);
        if (rc == PROC_RC_RETURN)
            rc = INTERP_OK;                 /* a clean RETURN out of the body */
        /* RETURN TO MASTER: only the frame called FROM the highest-level
         * program resumes; deeper frames keep unwinding (U5-183; mint
         * ibasectl MASTER.TXT: MASTER FIRST SECOND MASTER RESUMED). */
        if (rc == PROC_RC_RETURN_MASTER && depth_before <= ps->master_depth)
            rc = INTERP_OK;
        /* RETRY (U5-182): back to the caller, re-running the calling DO; for
         * the routine an ON ERROR trap called, re-run the failed command. */
        if (rc == PROC_RC_RETRY)
            rc = (ps->in_handler && depth_before == ps->handler_depth)
                 ? PROC_RC_RETRY_TRAP : INTERP_RC_RETRY;

        /* DO ... WITH to a routine with NO PARAMETERS line is error #93. */
        if (rc == INTERP_OK && nargs > 0 && !ps->params_seen) {
            rc  = -INTERP_ERR_SYNTAX;
            if (ec) *ec = P_MSG_NO_PARAM;
        }

        /* Propagate the callee's catalogue ordinal to the DO statement
         * (engine-error range only; sentinels/QUIT/CANCEL carry none). */
        if (rc < 0 && rc >= -INTERP_ERR_DEPTH && ec && *ec == 0 && body_ec)
            *ec = body_ec;

        /* restore the caller's pending-arg context. */
        ps->pending_args  = saved_args;
        ps->pending_nargs = saved_n;
        ps->params_seen   = saved_seen;
        ps->binding       = saved_binding;
    }

    if (byref) p_byref_collect(ip, byref, args, nargs, rc);

    /* leave the scope: release this routine's PRIVATE/PARAMETERS vars, restore
     * anything they shadowed. (Done even on an error -- the RETURN sentinel was
     * already mapped to INTERP_OK above.) */
    if (scoped) xb_interp_scope_leave(ip);
    if (byref) p_byref_store(ip, byref, args, nargs, rc);

    /* Real ndx/GOLD.OUT NORMAL-AFTER / HNEST-NORMAL-RETURN: every
     * successful routine return clears ERROR(), including nested helpers. */
    if (rc == INTERP_OK) xb_interp_ctx(ip)->error_number = 0;
done:
    ps->master_depth = saved_master;
    if (disk) {
        ps->source = saved_source;
        rt_memcpy(ps->prgname, saved_name, sizeof(saved_name));
        pal->release(pal, disk);
    }
    p_library_release(ip, library);
    return rc;                              /* INTERP_OK or a real error */
}

static void p_release_args(ibase_pal_t *pal, char **blk, int n)
{
    while (n > 0) pal->release(pal, blk[--n]);
}

/*
 * p_do: handle DO <name> [WITH <arg expr list>]. Evaluates the WITH args (by
 * value -- by-ref is GATED), then calls the named procedure.
 */
static int p_do_transfer(xb_interp *ip, proc_state *ps, const char *name,
                         xb_val *argv, int nargs, p_byref *byref, int *ec)
{
    /* Argument blocks are owned before ON ERROR can reset expression scratch.
     * Complete the caller's evaluation before any callee statement can run. */
    int crc = ibase_finish_transfer(ip, ec);
    if (crc != INTERP_OK) {
        if (crc == INTERP_TRAP_RETURN) crc = INTERP_OK;
        return crc;
    }

    ps->pending_byref = byref;
    return p_call(ip, ps, name, argv, nargs, ec);
}

/* A WITH argument that is a memory variable's name alone goes by reference
 * (initech-8pyyp): copy the name to out, else leave out "". */
static __attribute__((noinline)) void p_byref_name(xb_interp *ip, const char *e, char *out)
{
    uint32_t a = 0, b, k;
    xb_val v;
    out[0] = 0;
    while (e[a] == ' ' || e[a] == '\t') a++;
    b = a;
    while ((e[b] >= 'A' && e[b] <= 'Z') || (e[b] >= 'a' && e[b] <= 'z') ||
           (e[b] >= '0' && e[b] <= '9') || e[b] == '_') b++;
    k = b;
    while (e[k] == ' ' || e[k] == '\t') k++;
    if (b == a || e[k] || b - a >= P_REF_NAME || (e[a] >= '0' && e[a] <= '9')) return;
    for (k = 0; k < b - a; k++) out[k] = e[a + k];
    out[k] = 0;
    if (xb_interp_get_memvar(ip, out, &v)) out[0] = 0;
}

/* Note argument `at`'s by-reference name, taking the block on first use.
 * Nonzero when the block cannot be had (#43). */
static __attribute__((noinline)) int p_byref_note(xb_interp *ip, p_byref **byref, int at, const char *e)
{
    char ref[P_REF_NAME];
    ibase_pal_t *pal = xb_interp_pal(ip);
    p_byref_name(ip, e, ref);
    if (ref[0] && !*byref) {
        *byref = (p_byref *)pal->acquire(pal, (uint32_t)sizeof **byref);
        if (!*byref) return 1;
        rt_memset(*byref, 0, (uint32_t)sizeof **byref);
    }
    if (*byref) rt_memcpy((*byref)->ref[at], ref, P_REF_NAME);
    return 0;
}

/* DEC-03a.5, initech-jarzu: the 20-level oracle exhausted the checked
 * 64 KiB stack. WITH-only expression/value arrays must not stay on every
 * no-argument recursive DO frame. Keep their existing owned-heap semantics;
 * separate this frame from the common no-argument transfer below. */
static __attribute__((noinline)) int p_do_with(xb_interp *ip, proc_state *ps,
                                              const char *name, const char *p, int *ec)
{
    /* DEC-03a.5: the WITH variant also overflowed the high stack at 20
     * levels. Live values AND expression storage use the existing owned PAL
     * heap. Reference: do-file-mint/depth-with (real III+ 1.1). */
    typedef struct {
        xb_val argv[P_MAX_ARGS];
        char *argblk[P_MAX_ARGS];
        char ebuf[P_MAX_EXPR + 1];
        p_byref *byref;
    } with_frame;
    /* WITH values outlive each argument's expression buffer and scratch
     * reset. Using III+ U5-111: arbitrary expressions, including literals.
     * Their bytes go to one PAL heap block per call (acquire/release), not a
     * 4 KiB stack array per DO level (initech-39e5 stack budget). */
    ibase_pal_t *pal = xb_interp_pal(ip);
    if (rt_kw_word(p,"WITH\0",(int *)0) != 0) {
        if (ec) *ec=10;
        return -INTERP_ERR_SYNTAX;
    }
    with_frame *frame=(pal && pal->acquire && pal->release)
        ? (with_frame *)pal->acquire(pal,(uint32_t)sizeof *frame) : (with_frame *)0;
    if (!frame) { if (ec) *ec=43; return -INTERP_ERR_NOMEM; }
    frame->byref = (p_byref *)0;
    int nblk = 0;
    int nargs = 0, crc, ecode;

    /* optional WITH <expr>[, <expr>...] */
    if (rt_kw_word(p, "WITH\0", (int *)0) == 0) {
        p = p_skip_ws(p + 4);
        /* split the comma list at the top level (outside string literals/parens)
         * and evaluate each argument expression by value. */
        while (*p != '\0') {
            char *ebuf=frame->ebuf;
            xb_val v;
            if (rt_copy_expr(&p, ebuf, P_MAX_EXPR) < 0) { ecode = 0; goto syntax; }
            if (nargs >= P_MAX_ARGS) { ecode = P_MSG_WRONG_PARAM; goto syntax; }
            if (p_byref_note(ip, &frame->byref, nargs, ebuf)) { ecode = 43; crc = -INTERP_ERR_NOMEM; goto fail; }
            {
                xb_ctx *ctx = xb_interp_ctx(ip);
                int pending = ctx->deferred_error;
                /* Real argorder/GOLD.OUT: the last failing argument wins;
                 * a later valid argument preserves it. Each expression still
                 * keeps its first deferred error within its own phase. */
                ctx->deferred_error = 0;
                crc = xb_interp_eval(ip, ebuf, &v, ec);
                if (!ctx->deferred_error) ctx->deferred_error = pending;
            }
            if (crc != INTERP_OK)
                goto out;
            if(v.t==XB_C || v.t==XB_M) {
                if(v.u.c.len>254){ecode=18;goto syntax;}
                frame->argblk[nblk]=(pal && pal->acquire)?(char *)pal->acquire(pal,(uint32_t)v.u.c.len+1u):(char *)0;
                if(!frame->argblk[nblk]){ecode=43;crc=-INTERP_ERR_NOMEM;goto fail;} /* #43 */
                rt_memcpy(frame->argblk[nblk],v.u.c.p,(uint32_t)v.u.c.len);
                v.u.c.p=frame->argblk[nblk];
                nblk++;
            }
            frame->argv[nargs++] = v;
            if (*p == ',') { p++; p = p_skip_ws(p); continue; }
            break;
        }
    }
    if (*p) { ecode = 10; goto syntax; }

    crc = p_do_transfer(ip,ps,name,frame->argv,nargs,frame->byref,ec);
out:
    p_release_args(pal, frame->argblk, nblk);  /* every exit frees the WITH blocks */
    if (frame->byref) pal->release(pal, frame->byref);
    pal->release(pal,frame);
    return crc;
syntax:
    crc = -INTERP_ERR_SYNTAX;
fail:
    if (ec) *ec = ecode;
    goto out;
}

static int p_do(xb_interp *ip, proc_state *ps, const char *args, int *ec)
{
    char name[P_MAX_FILE];
    const char *p=p_skip_ws(args);
    int rc=p_file_word(&p,name,ec);
    if(rc!=INTERP_OK) return rc;
    if(!*p) return p_do_transfer(ip,ps,name,(xb_val *)0,0,(p_byref *)0,ec);
    return p_do_with(ip,ps,name,p,ec);
}

/* ===================================================================== */
/* ON ERROR <command> | ON ERROR (clear)                                  */
/* ===================================================================== */

static int proc_program_key(xb_interp *ip, int *ec);

static int p_on(xb_interp *ip, proc_state *ps, const char *args, int *ec)
{
    const char *p = p_skip_ws(args);
    char w[16];
    uint32_t n = 0;
    int k;
    (void)ip;

    /* The ON option keyword: ERROR / ESCAPE / KEY. */
    while (p[n] != '\0' && !p_isspace(p[n]) && n < (uint32_t)(sizeof(w) - 1)) {
        w[n] = p_up1(p[n]); n++;
    }
    w[n] = '\0';
    p = p_skip_ws(p + n);

    k = rt_kw_index(w, "ERROR\0ESCAPE\0KEY\0");
    if (ec) *ec = 0;
    if (k < 0)
        return -INTERP_ERR_SYNTAX;          /* unknown ON option */
    if (k < 2) {
        /* ON ERROR <command> installs the error trap; ON ESCAPE <command>
         * (Using III+ U5-160) runs when Esc is pressed (SET ESCAPE ON) and
         * is fired by proc_escape (mint ibasectl ESCTRAP.TXT: the trap ends
         * a DO WHILE). The bare form clears either trap. */
        char *dst = k ? ps->onesc : ps->onerr;
        uint32_t i = 0;
        while (p[i] != '\0' && i < (uint32_t)P_MAX_ONERR) { dst[i] = p[i]; i++; }
        dst[i] = '\0';
        *(k ? &ps->has_onesc : &ps->has_onerr) = (*p != '\0');
        if (!k) xb_interp_ctx(ip)->on_error_procedure =
            rt_kw_word(p, "DO\0", (int *)0) == 0
            ;
    } else {
        rt_memcpy(ps->onkey, p, rt_strlen(p) + 1u);
        xb_interp_key_handler(ip, *p ? proc_program_key : 0);
    }
    return INTERP_OK;
}

/* ===================================================================== */
/* The command hook (the S5.7 module entry point)                         */
/* ===================================================================== */

/* Verb handlers, one per row of proc_verbs.def (initech-1x6x2.4); a handler is called as
 * fn(ip, [state,] [verb,] args, err_code) from the row-driven switch in the hook. Each returns
 * the hook's final code. */
static inline __attribute__((always_inline)) int pv_do(xb_interp *ip, proc_state *ps, const char *args, int *err_code)
{
    /* DO WHILE / DO CASE are the flow spine's (handled before the hook); only
     * DO <name> reaches here. */
    int rc = p_do(ip, ps, args, err_code);
    return (rc == INTERP_OK) ? CMD_OK : rc;
}
static inline __attribute__((always_inline)) int pv_procedure(xb_interp *ip, proc_state *ps, const char *args, int *err_code)
{
    /* A PROCEDURE line reached during execution (e.g. trailing the main body
     * if proc_run is bypassed) ENDS the current routine -- treat it as a
     * clean RETURN so we never fall into the next routine's body. */
    (void)ip; (void)ps; (void)args; (void)err_code;
    return PROC_RC_RETURN;
}
static inline __attribute__((always_inline)) int pv_parameters(xb_interp *ip, proc_state *ps, const char *args, int *err_code)
{
    param_bind pb;
    int rc;
    ps->params_seen = 1;
    pb.args  = ps->pending_args;
    pb.nargs = ps->pending_nargs;
    pb.idx   = 0;
    pb.byref = ps->binding;
    /* error #94 if MORE WITH args than PARAMETERS names: counted after the
     * bind by comparing idx (names consumed) against nargs. */
    rc = p_for_each_name(ip, args, p_each_param, &pb, err_code);
    if (rc != INTERP_OK) return rc;
    if (pb.idx < pb.nargs) {            /* names < WITH args -> too many */
        if (err_code) *err_code = P_MSG_WRONG_PARAM;
        return -INTERP_ERR_SYNTAX;
    }
    return CMD_OK;
}
static inline __attribute__((always_inline)) int pv_return(xb_interp *ip, proc_state *ps, const char *args, int *err_code)
{
    /* RETURN [TO MASTER] (Using III+ U5-183). TO MASTER unwinds to the
     * highest-level program (audit L041; mint ibasectl MASTER.TXT). */
    const char *a = p_skip_ws(args);
    (void)ip; (void)ps; (void)err_code;
    /* (a bare "RETURN TO" leaves "" -- not MASTER -- either way) */
    if (rt_kw_word(a, "TO\0", (int *)0) == 0 &&
        rt_kw_index(p_skip_ws(a + 2), "MASTER\0") == 0)
        return PROC_RC_RETURN_MASTER;
    return PROC_RC_RETURN;
}
static inline __attribute__((always_inline)) int pv_retry(xb_interp *ip, proc_state *ps, const char *args, int *err_code)
{
    /* Using III+ U5-182; audit L022; mint ibasectl RETRYM.TXT. RETRY
     * clears ERROR(). */
    (void)ps; (void)args; (void)err_code;
    xb_interp_ctx(ip)->error_number = 0;
    return PROC_RC_RETRY;
}
static inline __attribute__((always_inline)) int pv_cancel(xb_interp *ip, proc_state *ps, const char *args, int *err_code)
{
    /* Using III+ U5-43: CANCEL ends the program, back to the dot prompt
     * (a no-op typed at the session prompt; it ends a SUSPENDed one). */
    (void)ip; (void)ps; (void)args; (void)err_code;
    return INTERP_RC_CANCEL;
}
static inline __attribute__((always_inline)) int pv_quit(xb_interp *ip, proc_state *ps, const char *args, int *err_code)
{
    /* Using III+ U5-168: QUIT closes all files and leaves dBASE, also
     * from a program (audit L013; mint ibasectl QUITP.TXT: AFTER QUIT is
     * never printed). The dot prompt does the closing on this code. */
    (void)ip; (void)ps; (void)args; (void)err_code;
    return INTERP_RC_QUIT;
}
static inline __attribute__((always_inline)) int pv_public(xb_interp *ip, proc_state *ps, const char *args, int *err_code)
{
    int rc = p_for_each_name(ip, args, p_each_public, (void *)0, err_code);
    (void)ps;
    return (rc == INTERP_OK) ? CMD_OK : rc;
}
static inline __attribute__((always_inline)) int pv_private(xb_interp *ip, proc_state *ps, const char *args, int *err_code)
{
    int rc = p_for_each_name(ip, args, p_each_private, (void *)0, err_code);
    (void)ps;
    return (rc == INTERP_OK) ? CMD_OK : rc;
}
static inline __attribute__((always_inline)) int pv_accept(xb_interp *ip, proc_state *ps, const char *args, int *err_code)
{
    int rc = p_accept(ip, args, err_code);
    (void)ps;
    return (rc == INTERP_OK) ? CMD_OK : rc;
}
static inline __attribute__((always_inline)) int pv_input(xb_interp *ip, proc_state *ps, const char *args, int *err_code)
{
    int rc = p_input(ip, args, err_code);
    (void)ps;
    return (rc == INTERP_OK) ? CMD_OK : rc;
}
static inline __attribute__((always_inline)) int pv_wait(xb_interp *ip, proc_state *ps, const char *args, int *err_code)
{
    int rc = p_wait(ip, args, err_code);
    (void)ps;
    return (rc == INTERP_OK) ? CMD_OK : rc;
}
static inline __attribute__((always_inline)) int pv_on(xb_interp *ip, proc_state *ps, const char *args, int *err_code)
{
    int rc = p_on(ip, ps, args, err_code);
    return (rc == INTERP_OK) ? CMD_OK : rc;
}

/* Rows come from proc_verbs.def: PROC_VERB(KEYWORD, handler). Row order is the
 * 4-letter-abbreviation tie-break (earlier row wins, as rt_kw_index). */
#define PROC_VERB(kw, fn) kw "\0"
static const char __attribute__((aligned(1))) proc_verb_kw[] =
#include "proc_verbs.def"
    ;
#undef PROC_VERB

static int proc_cmd_hook(void *user, xb_interp *ip,
                         const char *verb, const char *args, int *err_code)
{
    proc_state *ps;
    int k;
    (void)user;
    if (err_code) *err_code = 0;
    if (!ip || !verb)
        return CMD_UNKNOWN;

    ps = proc_state_for(ip);
    if (!ps) { if (err_code) *err_code = 0; return -INTERP_ERR_NOMEM; }

    /* SET owns its row; it delegates PROCEDURE to the source/DO owner. */
    if (rt_kw_index(verb, "SET\0") == 0) {
        int n = rt_kw_match(args, "PROCEDURE");
        if (n) return p_set_procedure(ip, ps, args + n, err_code);
    }

    k = rt_kw_index(verb, proc_verb_kw);
    {
        enum { PV_BASE = __COUNTER__ + 1 };
#define PROC_VERB(kw, fn) case __COUNTER__ - PV_BASE: return fn(ip, ps, args, err_code);
        switch (k) {
#include "proc_verbs.def"
        default: break;
        }
#undef PROC_VERB
    }
    return CMD_UNKNOWN;                      /* not a proc/IO verb */
}

/* ===================================================================== */
/* Public registration + the proc_run driver                              */
/* ===================================================================== */

int proc_register(xb_interp *ip);
int proc_run(xb_interp *ip, const char *prg);
int proc_run_program(xb_interp *ip, const char *prg, const char *name);
void proc_set_suspend(xb_interp *ip, int (*fn)(xb_interp *));
int proc_fire_onerror(xb_interp *ip, int err_code);

/* The xb_ctx.on_error trap: run the installed ON ERROR command for `code`
 * and report it handled, so the failing statement is skipped and the
 * program resumes (Using III+ U5-160; real III+ 1.1 SF-errors). A handler
 * that executed RETRY returns 2 (re-run the failed statement, U5-182); a
 * handler that cancelled / quit / RETURNed TO MASTER returns that negative
 * code so the executor unwinds. */
static int proc_trap(void *vip, int code)
{
    xb_interp *ip = (xb_interp *)vip;
    proc_state *ps = proc_state_for(ip);
    int rc;
    if (!ps || !ps->has_onerr || ps->in_handler || xb_interp_ctx(ip)->report_fault)
        return 0;
    rc = proc_fire_onerror(ip, code);
    if (rc == PROC_RC_RETRY_TRAP || rc == PROC_RC_RETRY)
        return 2;
    if (rc == PROC_RC_RETURN)
        return INTERP_TRAP_RETURN;
    if (rc == INTERP_RC_QUIT || rc == INTERP_RC_CANCEL ||
        rc == PROC_RC_RETURN_MASTER)
        return rc;
    return 1;
}

static void p_out(xb_interp *ip, const char *s)
{
    uint32_t n = 0;
    while (s[n] != '\0') n++;
    xb_interp_output(ip, s, n);
}

/* One line per active DO level, innermost first, each naming that level's
 * program as typed (review capture call-trace: INNER, CAP, then START).
 * `pending` leaves the last line's CR/LF to the next output, as real III+
 * does under the STATUS ON prompt (base-caps/kfe45-status-on). */
static void p_call_trace(xb_interp *ip, proc_state *ps, int pending)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    int lvl, first = 1;

    for (lvl = ps->do_depth; lvl > 0 && lvl <= P_MAX_DO_NEST + 1; lvl--) {
        const char *name = ps->frame[lvl - 1];
        char d[3];
        if (!name[0]) continue;
        int drv = (pal && pal->curdrive) ? pal->curdrive(pal) : -1;
        if (!first) p_out(ip, "\r\n");
        first = 0;
        p_out(ip, "Called from - ");
        /* The current drive only when the name has none (initech-benum). */
        if (drv >= 'A' && drv <= 'Z' && name[1] != ':') {
            d[0] = (char)drv; d[1] = ':'; d[2] = '\0';
            p_out(ip, d);
        }
        p_out(ip, name);
        p_out(ip, ".prg");
    }
    if (!first && !pending) p_out(ip, "\r\n");
}

/* Real III+ forms-susp and base-caps/kfe45-status-on: with STATUS ON a
 * program error asks on row 23 instead of in the viewport. */
static int p_row23(xb_interp *ip)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    return xb_interp_ctx(ip)->set_status && pal && pal->message &&
           pal_console_attached(pal);
}

/* `ignore` is the echo of I: mint ibasectl ESC.TXT ends the Escape dialog's
 * line there, while review capture guard-ignore continues a program error
 * with the next output's own line break. */
static int p_recover(xb_interp *ip, proc_state *ps, const char *ignore, int row23)
{
    static const char ask[] = "Cancel, Ignore, or Suspend? (C, I, or S) ";
    ibase_pal_t *pal = xb_interp_pal(ip);
    /* STATUS ON (forms-susp error, kfe45-status-on): row 23 from col 19 in
     * attribute 0F, cursor at col 62; after the key row 23 is blank and no
     * answer word is echoed. C then prints Do cancelled on its own line;
     * I and S print nothing. Enter is C too (cmd-o04-escprog,
     * cmd-o11-errenter). */
    if (row23) pal->message(pal, 19, 0x0F, ask, (uint32_t)sizeof ask - 1u, 62);
    else p_out(ip, ask);
    for (;;) {
        int32_t k = (pal && pal->conin_char) ? pal->conin_char(pal) : -1;
        char c = k == '\r' || k == '\n' ? 'C' : (char)p_up1((char)k);
        if (row23 && (k < 0 || c == 'C' || c == 'I' || c == 'S'))
            pal->message(pal, 0, 0, "", 0u, 0);
        if (k < 0 || c == 'C') {
            p_out(ip, row23 ? "\r\nDo cancelled" : "Cancel\r\nDo cancelled");
            return INTERP_RC_CANCEL;
        }
        if (c == 'I') {
            if (!row23) p_out(ip, ignore);
            return INTERP_OK;
        }
        if (c == 'S') {
            if (!row23) p_out(ip, "Suspend\r\nDo suspended");
            if (!ps->suspend)
                return INTERP_OK;
            return ps->suspend(ip);
        }
    }
}

/*
 * proc_escape: the xb_ctx.on_escape hook (Esc seen between two program
 * statements, SET ESCAPE ON). With an ON ESCAPE trap installed, run it and
 * resume at the next statement (Using III+ U5-160; mint ibasectl
 * ESCTRAP.TXT). Otherwise the real III+ 1.1 interrupt dialogue, byte for byte
 * from mint ibasectl ESC.TXT / ESCS.TXT (dosbox-x, SET ALTERNATE capture):
 *   *** INTERRUPTED ***
 *   Called from - C:ESC.prg              (one line per active DO level)
 *   Cancel, Ignore, or Suspend? (C, I, or S) Cancel|Ignore|Suspend
 *   Do cancelled | Do suspended
 * Cancel unwinds to the dot prompt, Ignore resumes, Suspend opens a nested
 * dot prompt until RESUME (CANCEL / QUIT there unwind instead). Other keys
 * are ignored (the prompt waits). Audit 2026-10-23-ibase L002.
 */
static int proc_escape(void *vip)
{
    xb_interp *ip = (xb_interp *)vip;
    proc_state *ps = proc_state_for(ip);
    int rc;
    if (!ps)
        return INTERP_OK;
    if (ps->has_onesc) {
        if (ps->in_esc)
            return INTERP_OK;
        ps->in_esc = 1;
        rc = ibase_do(ip, ps->onesc);
        ps->in_esc = 0;
        if (rc == INTERP_RC_QUIT || rc == INTERP_RC_CANCEL)
            return rc;
        return INTERP_OK;                   /* the trap ran; resume */
    }
    p_out(ip, "*** INTERRUPTED ***\r\n");
    {
        /* STATUS ON asks on row 23, as after an error (screen-mint/forms-dir-esc). */
        int row23 = p_row23(ip);
        p_call_trace(ip, ps, row23);
        return p_recover(ip, ps, "Ignore\r\n", row23);
    }
}

/* Genuine III+'s report faults without a catalogue number (q44, q45). The dot
 * prompt and the program error prompt print them. */
const char *ibase_report_fault(int n)
{
    static const char *const t[7] = {
        "Improper data type in group expression.", "Improper data type in sub-group expression.",
        "Syntax error in group expression.", "Syntax error in sub-group expression.",
        "Syntax error in field expression.", "Label contents must be Character type.",
        "Syntax error in contents expression." };
    return n >= 1 && n <= 7 ? t[n - 1] : 0;
}

/* Esc on the input line of ACCEPT or INPUT interrupts whatever SET ESCAPE
 * says; at the dot prompt there is no program to ask about (cmd-o04-escprog,
 * cmd-o05-escline). */
static int p_line_escape(xb_interp *ip)
{
    proc_state *ps = proc_state_for(ip);
    int row23 = p_row23(ip);
    if (!ps || ps->has_onesc) return proc_escape(ip);
    p_out(ip, "\r\n*** INTERRUPTED ***");
    if (!ps->do_depth) return INTERP_OK;
    p_out(ip, "\r\n");
    p_call_trace(ip, ps, row23);
    return p_recover(ip, ps, "Ignore", row23);
}

/* Phase 4 III+ DO BAD capture. Pause while the command and its active
 * frame are still available, so Ignore can continue in that program. */
static int proc_program_error(xb_interp *ip, int code, const char *line)
{
    proc_state *ps = proc_state_for(ip);
    xb_ctx *ctx = xb_interp_ctx(ip);
    char message[128];

    if (!ps || !ps->do_depth || ps->in_handler || !pal_console_attached(xb_interp_pal(ip)) ||
        !ctx->message || !ctx->message((unsigned)code, message, sizeof(message)))
        return CMD_UNKNOWN;
    p_out(ip, "\r\n");
    const char *verb = code == IBASE_MSG_REFUSED_VERB ? ibase_refused_verb(ip) : 0;
    const char *fault = ibase_report_fault(ctx->report_fault);
    ctx->report_fault = 0;
    if (verb) {
        p_out(ip, verb);
        p_out(ip, " ");
    }
    p_out(ip, fault ? fault : message);
    p_out(ip, "\r\n");
    if (line && !fault) xb_interp_show_command(ip, line, 1u);
    {
        int row23 = p_row23(ip);
        p_call_trace(ip, ps, row23);
        return p_recover(ip, ps, "Ignore", row23);
    }
}

/* HELP.DBS ON KEY and the phase 4 capture: the trigger remains in the
 * FIFO, where the handler can consume it with INKEY(). */
static int proc_program_key(xb_interp *ip, int *ec)
{
    proc_state *ps = proc_state_for(ip);
    ibase_pal_t *pal = xb_interp_pal(ip);
    int event, rc;
    char command[P_MAX_ONERR + 1];

    if (!ps || ps->in_key || !pal->program_key) return CMD_UNKNOWN;
    event = pal->program_key(pal, set_get_escape(ip));
    if (event == PAL_KEY_ESCAPE) return proc_escape(ip);
    if (event != PAL_KEY_QUEUED) return INTERP_OK;

    rt_memcpy(command, ps->onkey, rt_strlen(ps->onkey) + 1u);
    ps->in_key = 1;
    rc = ibase_do(ip, command);
    ps->in_key = 0;
    if (rc && ec) *ec = ibase_last_error(ip);
    return rc;
}

void proc_set_suspend(xb_interp *ip, int (*fn)(xb_interp *))
{
    proc_state *ps = proc_state_for(ip);
    IBASE_RETAIN(fn);
    if (ps) ps->suspend = fn;
}

int proc_register(xb_interp *ip)
{
    proc_state *ps = proc_state_for(ip);
    int rc;
    /* Registration is per-interpreter construction: drop any state a freed
     * interpreter at the same (reused-arena) address left behind -- its ON
     * ERROR trap must not fire in the new one (initech-x5cc). */
    if (!ps)
        return -INTERP_ERR_NOMEM;
    rt_memset(ps, 0, (uint32_t)sizeof(*ps));   /* as proc_state_for's fresh slot */
    xb_interp_set_teardown(ip, proc_teardown);
    ibase_bind_errors(xb_interp_ctx(ip),proc_trap,proc_escape,ps->onerr,ps->onesc);
    xb_interp_ctx(ip)->on_error_procedure = 0;
    xb_interp_ctx(ip)->program_name = ps->prgname;

    rc = xb_interp_add_cmd_hook(ip, proc_cmd_hook, (void *)0);
    if (!rc) xb_interp_program_error(ip, proc_program_error);
    if (!rc) xb_interp_line_escape_handler(ip, p_line_escape);
    return rc;
}

/*
 * proc_run: run a whole program source. Registers `prg` so DO can find its
 * PROCEDURE blocks, then runs the MAIN body (the slice before the first top-level
 * PROCEDURE) through ibase_do. A RETURN in the main body stops it cleanly. If a
 * runtime error fires and an ON ERROR trap is installed, the trap command is run
 * once. Returns INTERP_OK or the (negative) error rc from ibase_do.
 */
int proc_run(xb_interp *ip, const char *prg)
{
    proc_state *ps = proc_state_for(ip);
    const char *saved_source;
    int rc;

    if (!ps || !prg)
        return -INTERP_ERR_NOMEM;
    /* The caller registers the hook ONCE (proc_register) after xb_interp_make;
     * proc_run only registers the SOURCE so DO can find PROCEDURE blocks. It does
     * NOT re-add the hook (that would fill the bounded chain across calls).
     * The previous source is restored on return: a command typed at a
     * SUSPENDed program's dot prompt must not orphan that program's
     * PROCEDURE blocks (initech-39e5). */
    saved_source = ps->source;
    IBASE_RETAIN(prg);
    ps->source = prg;
    ps->run_depth++;

    /* the main body is everything up to the first top-level PROCEDURE line,
     * run in place (no 8 KiB stack copy; initech-39e5). */
    rc = ibase_do_n(ip, prg, p_body_len(prg));
    if (rc == PROC_RC_RETURN || rc == PROC_RC_RETURN_MASTER ||
        rc == PROC_RC_RETRY || rc == INTERP_RC_RETRY)
        rc = INTERP_OK;                     /* a top-level RETURN is clean */
    if (rc == INTERP_RC_CANCEL && ps->run_depth == 1)
        rc = INTERP_OK;                     /* "Do cancelled": back at the dot */

    /* ON ERROR: on a runtime error, fire the installed handler once. */
    if (rc != INTERP_OK && rc != INTERP_RC_QUIT && rc != INTERP_RC_CANCEL &&
        ps->has_onerr && !ps->in_handler && !xb_interp_ctx(ip)->report_fault) {
        int herr = ibase_last_error(ip);
        (void)herr;
        proc_fire_onerror(ip, herr);
    }
    ps->run_depth--;
    if (ps->run_depth > 0)
        ps->source = saved_source;          /* back to the suspended program */
    return rc;
}

/*
 * proc_run_program: DO <name> of a disk program from the dot prompt. Same as
 * proc_run, but the program is a DO level of its own (the top level: real
 * III+ 1.1 counts it, mint ibasectl NEST.TXT) and its name feeds the Esc
 * trace "Called from - C:<NAME>.prg" (mint ibasectl ESC.TXT).
 */
int proc_run_program(xb_interp *ip, const char *prg, const char *name)
{
    proc_state *ps = proc_state_for(ip);
    char saved_name[P_MAX_PRGNAME];
    int saved_master, rc, i;
    if (!ps || !prg || !name)
        return -INTERP_ERR_NOMEM;
    if (ps->do_depth >= P_MAX_DO_NEST)
        return -INTERP_ERR_DEPTH;           /* a suspended stack is full */
    for (i = 0; i < P_MAX_PRGNAME; i++) saved_name[i] = ps->prgname[i];
    for (i = 0; name[i] != '\0' && i < P_MAX_PRGNAME - 1; i++)
        ps->prgname[i] = p_up1(name[i]);
    ps->prgname[i] = '\0';
    saved_master = ps->master_depth;
    p_copy_name(ps->frame[ps->do_depth], name);
    ps->do_depth++;
    ps->master_depth = ps->do_depth;
    rc = proc_run(ip, prg);
    if (rc == INTERP_OK) xb_interp_ctx(ip)->error_number = 0;
    ps->do_depth--;
    ps->master_depth = saved_master;
    for (i = 0; i < P_MAX_PRGNAME; i++) ps->prgname[i] = saved_name[i];
    return rc;
}

/*
 * proc_fire_onerror: run the installed ON ERROR command once (guarded against
 * re-entry). Used by proc_run and available to the REPL (S5.8). Returns the
 * handler's rc, or INTERP_OK if no trap is installed.
 */
int proc_fire_onerror(xb_interp *ip, int err_code)
{
    proc_state *ps = proc_state_for(ip);
    xb_ctx *ctx = xb_interp_ctx(ip);
    int rc;
    if (!ps || !ps->has_onerr || ps->in_handler)
        return INTERP_OK;
    ps->in_handler = 1;
    /* Programming III+ N5-30 (PDF 418): ERROR() sees the condition being
     * handled, even while the handler evaluates a new expression. */
    ctx->error_number = err_code;
    ps->handler_depth = ps->do_depth;
    rc = ibase_do(ip, ps->onerr);           /* almost always "DO <handler>" */
    /* A procedure handler's RETURN is consumed by p_call. Preserve an
     * inline RETURN for the caller's transfer boundary (real returnarg). */
    ps->in_handler = 0;
    /* Inline commands retain ERROR() (SF-errors). Routine completion in
     * p_call owns clearing, so a helper's return is visible inside a handler. */
    if (rc == PROC_RC_RETRY_TRAP || rc == PROC_RC_RETRY || rc == PROC_RC_RETURN)
        ctx->error_number = 0;
    return rc;
}
