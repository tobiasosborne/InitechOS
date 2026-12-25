/*
 * os/ibase/include/ibase/interp.h -- IBASE (InitechBase) interpreter handle.
 *                                     Step S5.1 (Phase 5 interpreter foundation).
 *
 * THE ARTIFACT (CLAUDE.md CLAUDE.md, The constitution): compiled freestanding (-ffreestanding
 * -nostdlib). Includes ONLY <stdint.h> plus the engine headers. No libc, no
 * int 0x21 -- all OS contact is through the PAL vtable carried by the env.
 *
 * dBASE III PLUS 1.1 ONLY (docs/plans/IBASE-implementation-plan.md Sec 2.C).
 *
 * WHAT THIS IS:
 *   xb_interp is the resident interpreter's whole runtime state: the work-area
 *   environment (workarea.h: 10 areas + the selected one + the RECNO cursors +
 *   the resolve glue), the global SET state, the scratch arena the evaluator
 *   uses for synthesized C results, and the injected today() date for DATE().
 *   It is the single object threaded through the Phase-5 surface
 *   (ibase_repl / ibase_do) per plan Sec 8.2.
 *
 * S5.1 SCOPE (this step IMPLEMENTS):
 *   - xb_interp_make / xb_interp_free : construct/teardown the interpreter over
 *     a PAL (builds the wa_env, the scratch arena, the eval ctx with the resolve
 *     hook bound).
 *   - xb_interp_env  : the work-area environment (USE/CLOSE/SELECT live there).
 *   - xb_interp_ctx  : the evaluation context, with ctx->resolve already bound to
 *     the work-area resolve hook (wa_bind_ctx). The executor (S5.3) and query
 *     (S5.4) reuse this ctx to evaluate FOR/WHILE/index-key expressions against
 *     the selected area's current record.
 *   - xb_interp_eval_str : convenience -- lex+parse+eval one expression string
 *     against the current area's current record, using this interp's ctx. This
 *     is the smallest end-to-end exercise of the convergence (codec + eval +
 *     resolve) and is what the S5.1 oracle drives. The fuller statement executor
 *     (command dispatch, DO WHILE/IF, LIST/REPLACE) is S5.3..S5.5; they build on
 *     this same lex/parse/eval-through-ctx path.
 *
 * S5.1 -> S5.2..S5.8 BOUNDARY (DEFERRED -- declared here, NOT implemented in S5.1):
 *   - ibase_do  (run a .prg) : the statement executor + control flow are S5.3.
 *   - ibase_repl(the dot prompt loop) : S5.8 (ibase_main.c).
 *   These two are the plan Sec 8.2 top-level surface. S5.1 DECLARES them so the
 *   handle/contract is fixed for the later steps but does NOT define them; the
 *   S5.1 translation unit provides everything above the dashed line and leaves
 *   ibase_do/ibase_repl to S5.3/S5.8. (A test linking only the S5.1 object will
 *   not reference ibase_do/ibase_repl, so no undefined-symbol arises.)
 *
 * ASCII-clean (CLAUDE.md, The constitution). No timestamps / host paths / nondeterminism (CLAUDE.md, The constitution).
 * Freestanding-legal (CLAUDE.md, The constitution): only <stdint.h> and ibase/ headers.
 *
 * Ref (CLAUDE.md, The constitution):
 *   - docs/plans/IBASE-implementation-plan.md Sec 8.2 (interp.h surface:
 *     ibase_repl / ibase_do); S5.1 contract; Phase 5 header; S5.8 (REPL).
 *   - os/ibase/include/ibase/workarea.h (wa_env + the resolve glue).
 *   - os/ibase/include/ibase/eval.h (xb_ctx + xb_lex/xb_parse/xb_eval).
 *   - os/ibase/include/ibase/pal.h (the ONLY OS surface; arena + today()).
 */

#ifndef INITECH_IBASE_INTERP_H
#define INITECH_IBASE_INTERP_H

#include <stdint.h>

#include "ibase/pal.h"
#include "ibase/value.h"
#include "ibase/eval.h"
#include "ibase/workarea.h"

/* -----------------------------------------------------------------------
 * Error codes (fail loud; CLAUDE.md, The constitution)
 * Negated on return (return -INTERP_ERR_NOMEM, etc.). INTERP_OK == 0.
 * ----------------------------------------------------------------------- */
typedef enum {
    INTERP_OK         = 0,  /* success */
    INTERP_ERR_NOMEM  = 1,  /* PAL arena exhausted building the interpreter */
    INTERP_ERR_LEX    = 2,  /* xb_interp_eval_str: lex error (see *err_code) */
    INTERP_ERR_PARSE  = 3,  /* xb_interp_eval_str: parse error (see *err_code) */
    INTERP_ERR_EVAL   = 4   /* xb_interp_eval_str: eval error (see *err_code) */
} interp_err;

/*
 * Tunables for the interpreter's internal arenas. Chosen generously for the
 * host oracle; the artifact PAL sizes its single arena to cover them. These are
 * the bytes set aside for the evaluator's synthesized-C scratch (concat / fn
 * results). The work-area record caches allocate from the env's PAL arena
 * directly, not from here.
 */
#define INTERP_SCRATCH_CAP  4096u  /* eval ctx scratch arena (C+C / fn results) */

/* -----------------------------------------------------------------------
 * Opaque interpreter handle. Layout lives in os/ibase/cmd/workarea.c
 * (the S5.1 translation unit). Reach state through the accessors below.
 * ----------------------------------------------------------------------- */
typedef struct xb_interp xb_interp;

/* -----------------------------------------------------------------------
 * Lifecycle
 * ----------------------------------------------------------------------- */

/*
 * xb_interp_make: construct the interpreter over a PAL.
 *
 * Allocates (from the PAL arena): the xb_interp, the wa_env (10 work areas), and
 * the eval scratch arena (INTERP_SCRATCH_CAP bytes). Initialises the eval ctx:
 *   - set_exact = 0 (III+ default OFF; SET EXACT is S5.6),
 *   - scratch / scratch_cap pointed at the scratch arena,
 *   - ctx_today = the env PAL's injected today() converted to a JDN double
 *     (reproducible; DATE() reads it -- S3.5),
 *   - resolve / user bound to the work-area resolve hook (wa_bind_ctx).
 *
 * Returns a non-NULL xb_interp* on success, NULL on arena exhaustion. The PAL is
 * retained for the interpreter's lifetime.
 *
 * Ref: plan S5.1; eval.h xb_ctx; workarea.h wa_env_make + wa_bind_ctx; pal.h today().
 */
xb_interp *xb_interp_make(ibase_pal_t *pal);

/*
 * xb_interp_free: close all work areas, run the optional module teardown,
 * then reset the PAL arena to the make-time mark. NULL is a no-op.
 */
void xb_interp_free(xb_interp *ip);
/* The procedure owner releases persistent storage before scratch is reset.
 * Optional so work-area-only interpreters need not link the proc module.
 * The callback must remain resident for the interpreter's lifetime. */
void xb_interp_set_teardown(xb_interp *ip, void (*fn)(xb_interp *));

/* -----------------------------------------------------------------------
 * Accessors
 * ----------------------------------------------------------------------- */

/* xb_interp_env: the work-area environment (USE/CLOSE/SELECT/wa_resolve). */
wa_env *xb_interp_env(xb_interp *ip);

/* xb_interp_ctx: the evaluation context (resolve hook already bound). The
 * executor (S5.3+) reuses this to evaluate expressions against the current
 * area's current record. scratch_used is reset by xb_eval per call. */
xb_ctx *xb_interp_ctx(xb_interp *ip);

/* xb_interp_pal: the PAL the interpreter was made over. */
ibase_pal_t *xb_interp_pal(xb_interp *ip);
void ibase_status_refresh(xb_interp *ip);
void ibase_status_repaint(xb_interp *ip);
int32_t xb_interp_read_line(xb_interp *ip,char *buf,uint32_t cap);
int ibase_use_args(xb_interp *, const char *args, int *ec);
int xb_interp_console_visible(xb_interp *ip);
void xb_interp_output(xb_interp *ip,const char *s,uint32_t n);

/* -----------------------------------------------------------------------
 * Expression evaluation (the S5.1 end-to-end convergence path)
 * ----------------------------------------------------------------------- */

/*
 * xb_interp_eval_str: lex + parse + evaluate one expression string against the
 * SELECTED work area's CURRENT record.
 *
 *   ip       : the interpreter.
 *   expr     : the expression source bytes (need not be NUL-terminated).
 *   len      : byte length of `expr`.
 *   out      : receives the result xb_val on success.
 *   err_code : output detail. On INTERP_ERR_LEX it is an xb_lex_err; on
 *              INTERP_ERR_PARSE an xb_parse_err; on INTERP_ERR_EVAL an
 *              xb_eval_err (the dBASE catalog ordinal, e.g. 9 mismatch, or the
 *              XBEE_VAR_NOT_FOUND (#12) if a field/memvar name is absent;
 *              Using III+ U7-21, PDF 509).
 *              Set to 0 on success.
 *
 * The expression's field-name identifiers resolve through the bound work-area
 * hook (workarea.h wa_resolve): they bind to the selected area's current record.
 * Thus "LASTNAME + ' ' + FIRSTNAME" over a USEd table yields the concatenation,
 * and a bare "DEPARTURE" yields the date value of the current record.
 *
 * Returns INTERP_OK (0) with *out set, or -(interp_err) with *err_code naming
 * the stage-specific reason. Uses bounded internal token / node pools sized for
 * the expressions S5.1..S5.8 produce (see the implementation).
 *
 * Ref: eval.h xb_lex/xb_parse/xb_eval + xb_ctx.resolve; workarea.h wa_resolve;
 *      plan S5.1 (resolve glue) / Sec 8.2 (this is the seed of ibase_do's
 *      per-statement expression evaluation).
 */
int xb_interp_eval_str(xb_interp *ip, const char *expr, uint32_t len,
                       xb_val *out, int *err_code);

/* xb_interp_eval: xb_interp_eval_str of a NUL-terminated expression with a
 * lex/parse failure reported as the real III+ catalogue ordinal (#8, #10,
 * #35, #36, #67) instead of the stage code. xb_interp_cond additionally
 * requires a Logical result (#37). Both return INTERP_OK or -(interp_err). */
int xb_interp_eval(xb_interp *ip, const char *expr, xb_val *out, int *ec);
int xb_interp_cond(xb_interp *ip, const char *expr, int *truth, int *ec);

/* -----------------------------------------------------------------------
 * Plan Sec 8.2 top-level surface -- DECLARED in S5.1, DEFINED in later steps.
 * (S5.1 does NOT implement these; the executor is S5.3, the REPL is S5.8.)
 * ----------------------------------------------------------------------- */

/*
 * ibase_repl: the dot-prompt read/eval/print loop. Reads a line via the PAL,
 * parses + executes it, renders results / the 151-code error catalog, until EOF
 * or QUIT. Returns INTERP_OK on a clean exit. IMPLEMENTED IN S5.8 (ibase_main.c).
 * Ref: plan Sec 8.2; S5.8.
 */
int ibase_repl(ibase_pal_t *pal, xb_interp *ip);

/*
 * ibase_do: run a .prg program (a sequence of statements with control flow).
 * `prg` is the program source (NUL-terminated). Returns INTERP_OK on completion.
 * IMPLEMENTED IN S5.3 (the statement executor + control flow). DECLARED here so
 * the handle/contract is stable for the swarm. Ref: plan Sec 8.2; S5.3.
 *
 * On a run-time error (a guard that is not Logical, a bad expression, a verb the
 * dispatch chain does not recognise, or malformed control-flow structure) the
 * executor STOPS and returns a negative interp_err; the dBASE catalog ordinal /
 * detail is available through ibase_last_error(ip). Fail loud (CLAUDE.md, The constitution): no
 * silent skip of a broken statement.
 */
int ibase_do(xb_interp *ip, const char *prg);
/* Shared disk-program loader (dot prompt, nested DO and batch startup).
 * Caller owns the returned PAL acquire block and must release it. Errors
 * are existing catalogue ordinals; NULL never means a partial program. */
char *proc_load_program(xb_interp *ip, const char *name, uint32_t *len, int *ec);
/* CLOSE PROCEDURE / CLOSE ALL: an active library remains selected (real
 * III+ do-file-mint/close); otherwise remove its installed ownership. */
void proc_close_library(xb_interp *ip);

/*
 * ibase_do_n: ibase_do over the first `len` bytes of `prg` (the slice need not
 * be NUL-terminated at `len`). DO <procedure> runs the body IN PLACE inside the
 * registered program source with it, instead of copying the body onto the
 * stack: the old 8 KiB per-call copy (+ a 6 KiB line pool per ibase_do) overran
 * the 64 KiB IBASE.COM stack (spec/memory_map.h PROGRAM_STACK_BOT..TOP) after a
 * handful of recursive DOs -- audit 2026-10-23-ibase L003, initech-39e5.
 */
int ibase_do_n(xb_interp *ip, const char *prg, uint32_t len);

/* ON ERROR's inline RETURN skips the pending transfer. A handler procedure's
 * ordinary RETURN has already become normal completion. Real returnarg. */
#define INTERP_TRAP_RETURN 3

/* Finish deferred argument errors before transferring control to a routine.
 * Normal completion resumes; inline RETURN skips; argument-phase RETRY reports
 * an unrecognized command then resumes the saved call (real retryconfirm).
 * Negative control outcomes unwind. Immediate errors stay with the executor. */
int ibase_finish_transfer(xb_interp *ip, int *err_code);
/* Expand the & macros of one command line in place (FLOW_MAX_LINELEN + 1 bytes). */
int ibase_expand_macros(xb_interp *ip, char *line, int *ec);

/*
 * Program-control return codes (initech-39e5). Negative, far outside the
 * interp_err range (1..8) and the 1..151 dBASE catalogue, so they bubble out
 * of nested IF / DO WHILE / DO CASE blocks and DO frames like the RETURN
 * sentinel and are never mistaken for an error ordinal (fl_trap ignores them).
 *   INTERP_RC_QUIT   -- QUIT executed inside a program: unwind every frame;
 *                       the dot prompt closes all files and leaves IBASE
 *                       (Using III+ U5-168; mint ibasectl QUITP.TXT).
 *   INTERP_RC_CANCEL -- "Cancel" answered at the Esc interrupt prompt: unwind
 *                       every frame back to the dot prompt ("Do cancelled",
 *                       Using III+ U5-220; mint ibasectl ESC.TXT).
 */
/*   INTERP_RC_RETRY  -- returned by a DO statement whose callee executed
 *                       RETRY: the executor runs THAT statement again (Using
 *                       III+ U5-182). For a callee entered via ON ERROR the
 *                       trap (xb_ctx.on_error returning 2) re-runs the failed
 *                       statement instead (mint ibasectl RETRYM.TXT).
 */
#define INTERP_RC_RETRY   (-20003)
#define INTERP_RC_QUIT    (-20005)
#define INTERP_RC_CANCEL  (-20006)

/* =======================================================================
 * S5.3 -- statement executor + control-flow SPINE (initech-7az.4)
 *
 * This is the dot-prompt interpreter's STATEMENT layer: it tokenises a program
 * into lines, dispatches each command line on its leading verb, and runs the
 * structured control-flow constructs (DO WHILE/ENDDO, IF/ELSE/ENDIF,
 * DO CASE/CASE/OTHERWISE/ENDCASE, LOOP, EXIT). It owns the memory-variable
 * (memvar) table and the STORE / "<name> = <expr>" verbs.
 *
 * DESIGN FOR EXTENSION (S5.4 query, S5.5 mutation, S5.6 SET, S5.7 procedures):
 *   The executor dispatches a command in two stages:
 *     1. BUILT-IN spine verbs handled directly here: the control-flow keywords,
 *        STORE, "<name> = <expr>" memvar assignment, and the structural verbs
 *        that already have an engine (SELECT n / SELECT <alias>). RELEASE is
 *        handled for the memvar table this step owns.
 *     2. Anything else is handed to a registered COMMAND HOOK
 *        (xb_interp_set_cmd_hook). A later step registers ONE hook that adds its
 *        verbs (LIST/DISPLAY/?, REPLACE/APPEND, SET ..., DO/PROCEDURE) without
 *        editing flow.c. The hook returns CMD_OK (handled), CMD_UNKNOWN (not my
 *        verb -- the executor then fails loud #16), or a negative error.
 *   This keeps S5.3 the stable SPINE: new verbs are additive registrations, the
 *   control-flow engine never changes.
 *
 * MEMVARS (kept OFF workarea.c -- a parallel lane owns that file):
 *   At ibase_do entry the executor SAVES the interp ctx's existing resolve/user
 *   (the work-area field resolver bound by xb_interp_make) and installs a COMPOSED
 *   resolver that checks the memvar table first, then delegates to the saved
 *   work-area resolver. STORE/= create or update memvars; field references in the
 *   SAME expression still resolve through the delegate. ALL OTHER ctx fields
 *   (set_exact, scratch, ctx_today, and any cursor hook a parallel lane adds) are
 *   left untouched -- only resolve/user are swapped, and they are restored on
 *   return. Memvar storage (names + C bytes) lives in the PAL arena.
 *
 * GUARD-MUST-BE-LOGICAL (the headline S5.3 rule; plan S5.3 + dBASE semantics):
 *   The condition of IF, DO WHILE and each DO CASE CASE is evaluated through the
 *   evaluator and MUST be Logical (XB_L). A non-Logical guard is a FAIL-LOUD
 *   error #37 "Not a Logical expression." (dbase_msg_codes.tsv line 45,
 *   XBEE_NOT_LOGICAL) -- there is NO C/Clojure-style truthiness (0/""/blank are
 *   NOT "false"). This is enforced, not optional.
 *
 * Ref (CLAUDE.md, The constitution):
 *   - docs/plans/IBASE-implementation-plan.md S5.3 ("command dispatch; DO WHILE/
 *     ENDDO, IF/ELSE/ENDIF, DO CASE, LOOP/EXIT; guard-must-be-Logical").
 *   - os/ibase/include/ibase/eval.h (xb_ctx + xb_lex/xb_parse/xb_eval;
 *     XBEE_NOT_LOGICAL = #37).
 *   - spec/ibase/dbase_msg_codes.tsv (#37 "Not a Logical expression.").
 *   - os/ibase/include/ibase/workarea.h (wa_resolve; the delegate).
 * ======================================================================= */

/*
 * Command-hook return convention. A registered command hook returns:
 *   CMD_OK      ( 0): the hook recognised + executed the verb.
 *   CMD_UNKNOWN ( 1): not a verb this hook handles; the executor fails loud.
 *   < 0          : a run-time error (negative); the executor stops and surfaces
 *                  it through ibase_last_error. The hook sets *err_code to the
 *                  dBASE catalog ordinal where one applies.
 */
typedef enum {
    CMD_OK      = 0,
    CMD_UNKNOWN = 1
} cmd_status;

/*
 * xb_cmd_hook: a registered command-line handler (S5.4..S5.7 each supply one).
 *
 *   user : the hook's own state (xb_interp_set_cmd_hook stores it).
 *   ip   : the interpreter (the hook reaches the env / ctx / memvars through it).
 *   verb : the upper-cased leading keyword of the line (NUL-terminated).
 *   args : the remainder of the line after the verb (the operands), trimmed of
 *          leading blanks; NUL-terminated; may be empty. NOT a copy you own --
 *          valid only for the duration of the call.
 *   err_code : set to the dBASE catalog ordinal on a negative return.
 *
 * Returns a cmd_status (>=0) or a negative interp/eval error.
 */
typedef int (*xb_cmd_hook)(void *user, xb_interp *ip,
                           const char *verb, const char *args, int *err_code);

/*
 * COMMAND-HOOK CHAIN (S5.4 extension; was a single hook in S5.3).
 *
 * The executor (flow.c exec_command) now tries a CHAIN of registered command
 * hooks in registration order. Each is offered the verb; it returns CMD_OK
 * (handled -> stop), CMD_UNKNOWN (not my verb -> try the next hook), or a
 * negative error (a real run-time error -> stop + surface it). If every hook
 * returns CMD_UNKNOWN the executor fails loud #16 (Unrecognized command verb).
 *
 * This lets S5.4 (query), S5.5 (mutation), S5.6 (SET) and S5.7 (procedures)
 * each register their OWN module via xb_interp_add_cmd_hook WITHOUT editing
 * flow.c or each other -- the spine stays the stable S5.3 control-flow engine
 * and new verbs are additive registrations. The chain is bounded
 * (INTERP_MAX_CMD_HOOKS); overflow is a no-op (fail-loud is the caller's, since
 * a verb then simply goes unrecognized -- never silently mis-dispatched).
 *
 * Ref: plan S5.4..S5.7 (each adds a module); CLAUDE.md CLAUDE.md, The constitution (fail loud).
 */
#define INTERP_MAX_CMD_HOOKS 16

/*
 * xb_interp_add_cmd_hook: APPEND (hook,user) to the command-hook chain. The
 * hook is tried after all earlier-registered hooks. Returns INTERP_OK, or
 * -INTERP_ERR_DEPTH if the chain is full (fail loud; CLAUDE.md, The constitution). A NULL hook is a
 * no-op returning INTERP_OK. The S5.4..S5.7 modules each call this once before
 * ibase_do.
 */
int xb_interp_add_cmd_hook(xb_interp *ip, xb_cmd_hook hook, void *user);

/* Optional ON KEY polling before the ordinary ESCAPE-only check. A handler
 * can return CMD_UNKNOWN to let the ESCAPE check proceed. */
void xb_interp_key_handler(xb_interp *, int (*handler)(xb_interp *, int *));
/* Report an unhandled error before unwinding its program. */
void xb_interp_program_error(xb_interp *, int (*handler)(xb_interp *, int, const char *));
void xb_interp_show_command(xb_interp *, const char *, uint32_t prompt_width);
/* 1: a table is open; 0: the command is cancelled; <0: its error, with the
 * catalogue number in *ec, or the unwind code of a cancelled program. */
int xb_interp_ensure_table(xb_interp *, int *ec);
int32_t xb_interp_ask(xb_interp *ip, const char *prompt, char *buf, uint32_t cap);
/* Esc on an input line interrupts the program or the command. */
void xb_interp_line_escape_handler(xb_interp *, int (*handler)(xb_interp *));
int xb_interp_line_escape(xb_interp *ip);
int xb_interp_say(xb_interp *ip, int code);

/*
 * xb_interp_set_cmd_hook: CLEAR the chain, then register (hook,user) as its sole
 * entry. Passing NULL just clears the chain (the spine-only set remains).
 *
 * Retained for the S5.3 single-hook callers and tests. New modules (S5.4..S5.7)
 * compose via xb_interp_add_cmd_hook instead, so they do not clobber each other.
 */
void xb_interp_set_cmd_hook(xb_interp *ip, xb_cmd_hook hook, void *user);

/*
 * xb_interp_store: create-or-update a memvar `name` (NUL-terminated, case-
 * insensitive, folded to upper-case) with value `v`. This is the engine behind
 * STORE <expr> TO <name> and "<name> = <expr>". A Character/Memo value's bytes
 * are COPIED into the memvar arena so the memvar outlives the eval scratch.
 *
 * Returns INTERP_OK or a negative interp_err (arena exhaustion / table full).
 * Available to S5.5 (REPLACE assignment also stores) and S5.7 (PARAMETERS /
 * PRIVATE seed the table).
 */
int xb_interp_store(xb_interp *ip, const char *name, const xb_val *v);
/* xb_interp_store keeping a numeric value's own width (pictured GET). */
int xb_interp_store_width(xb_interp *ip, const char *name, const xb_val *v);

/*
 * xb_interp_get_memvar: look up memvar `name` (NUL-terminated, case-insensitive).
 * On success returns 0 and fills *out with the stored value (C/M bytes point into
 * the memvar arena, stable until the memvar is overwritten/released). Returns
 * non-zero if no such memvar exists. Used by the oracle and by S5.7 scope checks.
 */
int xb_interp_get_memvar(xb_interp *ip, const char *name, xb_val *out);

/* Using III+ U5-108/146; real dml/memory mint: include retained hidden values,
 * a PRIVATE declaration alone is no variable. Cursor is a slot index, initially 0;
 * returns 1 per entry, 0 at end. Borrowed strings/values; no state mutation. */
typedef struct {
    const char *name, *program;
    xb_val value;
    int is_public, hidden, level;
    const char *alias;          /* the variable a by-name parameter stands for */
} xb_memvar_info;
int xb_interp_memvar_next(xb_interp *, unsigned *cursor, xb_memvar_info *);
unsigned xb_interp_memvar_capacity(void);

/*
 * xb_interp_release_all: drop every memvar (RELEASE ALL). The arena bytes are not
 * individually reclaimed (bump arena), but the names become invisible to resolve
 * and to xb_interp_get_memvar. S5.7 narrows this to PRIVATE/PUBLIC scopes.
 */
void xb_interp_release_all(xb_interp *ip);

/*
 * ibase_last_error: the dBASE catalog ordinal (or engine code) of the last
 * run-time error raised by ibase_do, or 0 if the last run completed cleanly.
 * E.g. after "IF 1" it is 37 (XBEE_NOT_LOGICAL); after an unmatched ENDIF it is
 * INTERP_ERR_STRUCT. Lets a caller / oracle assert the precise failure (CLAUDE.md, The constitution).
 */
int ibase_last_error(xb_interp *ip);

/* DBASE.MSG's named command suffix and its prefix for an omitted verb. */
enum { IBASE_MSG_REFUSED_VERB = 83 };
/* REPORT FORM's messages that have no number (xb_ctx.report_fault). They
 * print alone, without the ? mark and the command, and ON ERROR does not
 * see them (genuine III+, screen-mint/forms-q45-print-errors). */
const char *ibase_report_fault(int n);
/* The code for a write that moved `got` bytes instead of all: 56 on a full
 * disk, with the file named for the message, else 29 (forms-view-full,
 * forms-query-full). */
int ibase_write_fault(xb_interp *ip, const char *path, int32_t got);
const char *ibase_refused_verb(xb_interp *ip);

/* =======================================================================
 * S5.7 -- procedure / memvar SCOPE model (initech-7az.8)
 *
 * The memvar table (owned by flow.c, S5.3) grows a DOWNWARD-stacking scope:
 * each DO-call (cmd/proc.c) brackets the called routine's body between a
 * xb_interp_scope_enter() / xb_interp_scope_leave() pair. A memvar carries the
 * DO-call LEVEL at which it was created; on scope_leave every var at the leaving
 * level is released and any caller/PUBLIC var it shadowed is restored. This is
 * the III+ dynamic, stack-based scoping model (memory-variables.md sec 3):
 *
 *   - dot-prompt / main level = level 0.
 *   - PUBLIC <list>  : declares level-0 GLOBALS that survive RETURN
 *     (xb_interp_declare_public), initially Logical .F. (real III+ 1.1
 *     dml/memory mint, MEMORY-DECLARED; Using U5-108).
 *   - PRIVATE <list> | ALL [LIKE|EXCEPT <skeleton>] : HIDES the outer levels'
 *     and PUBLIC variables of those names until scope_leave. It creates none
 *     (xb_interp_private).
 *   - PARAMETERS <list> + DO ... WITH : binds the arguments BY POSITION; one
 *     that is a variable's name alone becomes an alias of that variable
 *     (xb_interp_store_param). The dot prompt's own variables are PUBLIC.
 *   - auto-private: a STORE/= to a name NOT currently visible creates it at the
 *     current level (handled inside xb_interp_store; sec 3.1 rule 2). A STORE/=
 *     to a VISIBLE name modifies that var (rule 1) -- this is how a callee writes
 *     a caller's still-visible var.
 *
 * These are the additive hooks cmd/proc.c uses; the executor + every S5.1..S5.6
 * behavior is unchanged (a program that never DO-calls runs entirely at level 0).
 *
 * Ref (CLAUDE.md, The constitution):
 *   - ../dbase3-decomp/specs/language/memory-variables.md sec 3 (PUBLIC/PRIVATE/
 *     PARAMETERS scope, the auto-private rule, hiding+restore on RETURN).
 *   - ../dbase3-decomp/specs/commands/control-flow-and-procedures.md sec 7-8
 *     (DO/PROCEDURE/PARAMETERS/RETURN/DO WITH; by-ref/by-value).
 * ======================================================================= */

/*
 * xb_interp_scope_enter: push one DO-call level (cmd/proc.c calls this before
 * running a procedure body). Subsequent PRIVATE / PARAMETERS / auto-private
 * memvars are created AT this new level. Returns the new level (>=1), or a
 * negative interp_err on depth overflow (fail loud; CLAUDE.md, The constitution).
 */
int xb_interp_scope_enter(xb_interp *ip);

/*
 * xb_interp_scope_leave: pop the current DO-call level (cmd/proc.c calls this on
 * RETURN / end-of-procedure). Releases EVERY level-current memvar and RESTORES
 * any caller/PUBLIC var a PRIVATE/PARAMETERS declaration shadowed at this level.
 * PUBLIC globals are untouched. NULL/at-level-0 is a no-op.
 */
void xb_interp_scope_leave(xb_interp *ip);

/*
 * xb_interp_declare_public: declare `name` (NUL-terminated, case-insensitive) a
 * PUBLIC global. If a same-named visible var already exists it is left as-is
 * (PUBLIC must precede the first assignment); otherwise a level-0 PUBLIC var is
 * created with an UNINITIALIZED value (XB_U). Returns INTERP_OK or a negative
 * interp_err. (memory-variables.md sec 3.2.)
 */
int xb_interp_declare_public(xb_interp *ip, const char *name);

/* PRIVATE's arguments, a list of names or ALL [LIKE|EXCEPT <skeleton>]. */
int xb_interp_private(xb_interp *ip, const char *args, int *ec);

/* The slot of the visible variable of that name, or -1: what a parameter
 * passed by name is bound to. Good until a variable is released. */
int xb_interp_memvar_ref(xb_interp *ip, const char *name, uint32_t len);

/* Bind one DO ... WITH argument to a PARAMETERS name at the current level: an
 * alias of the variable in slot `ref`, or with -1 a new variable holding *v. */
int xb_interp_store_param(xb_interp *ip, const char *name, const xb_val *v, int ref);

/* A variable name at *p (at most 10 characters) into nm[11], folded to upper
 * case; *p moves past it and the blanks after. Its length, 0 for none. */
uint32_t ibase_take_name(const char **p, char *nm);
/* Call `each` for every name of a list parted by commas or blanks; #10 at
 * anything that is not a name. */
int ibase_name_list(xb_interp *ip, const char *p,
                    int (*each)(xb_interp *, const char *, int *), int *ec);

/*
 * ibase_write_field: write one field of one record through the same
 * staged flush + open-index maintenance as REPLACE (cmd/mutate.c), for
 * @...GET write-back. Returns INTERP_OK or a negative interp_err (*ec
 * set); a failed write reloads the record arena and publishes nothing.
 */
int ibase_write_field(xb_interp *ip, int area, uint32_t recno,
                      int field_idx, const xb_val *v, int *ec);
/* The same, storing the bytes of an XB_C value as they are into a
 * non-memo field (a logical GET's typed letter, forms-f20m). */
int ibase_write_field_raw(xb_interp *ip, int area, uint32_t recno,
                          int field_idx, const xb_val *v, int *ec);
/* Save an APPEND or BROWSE form over a carried record, with its edited
 * fields and any new memo blocks. The DBF and indexes commit together. */
int ibase_append_carried(xb_interp *ip, uint32_t previous, const uint32_t *memo, int deleted, int *ec);
/* Fill an uncommitted INSERT slot with the carried form. Returns a catalog
 * error number, or zero. The editor owns the surrounding DBF write. */
int ibase_fill_carried(xb_interp *ip, uint32_t previous, uint32_t recno, const uint32_t *memo);

/* Additional interp_err ordinals introduced by S5.3 (additive; INTERP_OK==0 and
 * the S5.1 codes are unchanged). Returned negated from ibase_do, recorded by
 * ibase_last_error. */
enum {
    INTERP_ERR_STRUCT  = 5,  /* malformed control structure: unmatched ELSE/
                              * ENDIF/ENDDO/CASE/OTHERWISE/ENDCASE, EXIT/LOOP
                              * outside a loop, missing terminator (fail loud) */
    INTERP_ERR_UNKNOWN_CMD = 6,  /* a verb no spine rule and no hook handled
                                  * (dBASE #16 "Unrecognized command verb.") */
    INTERP_ERR_SYNTAX  = 7,  /* a statement's operands are syntactically wrong
                              * (e.g. STORE without TO, bad assignment target) */
    INTERP_ERR_DEPTH   = 8   /* control-flow / line-buffer capacity exceeded */
};

#endif /* INITECH_IBASE_INTERP_H */
