/*
 * os/ibase/ibase_main.c -- IBASE (InitechBase) dot-prompt REPL.
 *                          Step S5.8 (Phase 5 convergence finale; initech-7az.9).
 *
 * THE ARTIFACT (CLAUDE.md CLAUDE.md, The constitution): freestanding (-ffreestanding -nostdlib). Uses
 * ONLY <stdint.h> and the ibase/ engine headers. No libc, no int 0x21 -- every
 * byte of I/O is through the PAL vtable carried by the interpreter. Memory comes
 * from the PAL arena (no malloc). ASCII-clean (CLAUDE.md, The constitution). Fail loud (CLAUDE.md, The constitution).
 * Reproducible (CLAUDE.md, The constitution): pure function of (typed lines, interp state, the
 * injected clock).
 *
 * dBASE III PLUS 1.1 ONLY (docs/plans/IBASE-implementation-plan.md Sec 2.C).
 *
 * WHAT THIS IS (the S5.8 contract; plan Sec 8.2 -- ibase_repl is THE dot prompt):
 *   ibase_repl(pal, ip) is the resident interpreter's read/eval/print loop. It
 *   registers the four S5.4..S5.7 command modules (query / mutate / set / proc)
 *   into the interp's command-hook chain, then loops:
 *       1. emit the dot prompt ("." then a space, dBASE-style);
 *       2. read one cooked line via pal->conin_line (EOF -> stop cleanly);
 *       3. trim it; an empty line just re-prompts;
 *       4. QUIT / EXIT typed at the dot prompt -> stop cleanly;
 *       5. USE / CLOSE -- handled HERE (no command module owns the work-area
 *          open/close verbs; the spine owns SELECT, so SELECT falls through);
 *       6. anything else -> ibase_do(ip, line) (the S5.3 spine + the hook chain);
 *       7. on a run-time error, render the dBASE catalog message for
 *          ibase_last_error(ip) as "<code>  <message>" and CONTINUE the loop --
 *          a bad line never aborts the session (real dot-prompt behavior).
 *   On exit (EOF / QUIT / EXIT) it closes every open work area and returns
 *   INTERP_OK.
 *
 * WHY USE/CLOSE ARE HANDLED HERE (not in a command module):
 *   The four registered modules (query/mutate/set/proc) do NOT own a USE or CLOSE
 *   verb, and the spine (flow.c) owns SELECT but not USE. A real dot prompt must
 *   open tables, so the REPL parses "USE <file> [ALIAS a] [INDEX i1,i2,...]" and
 *   "CLOSE [DATABASES|ALL]" itself and drives the work-area env (workarea.h
 *   wa_set_open_rw / wa_select / wa_close / wa_close_all). USE opens read-WRITE
 *   (wa_set_open_rw, 7az.16 / 7az.19) so the S5.5 mutation verbs (REPLACE /
 *   APPEND / DELETE / PACK / ZAP) and dbf_flush work on the table directly after
 *   a plain `USE <file>` -- this is the dBASE default (a plain USE opens for
 *   editing). The old wa_adopt_table seam for writable tables is no longer needed
 *   at the dot prompt; it remains available for tests/tooling that need to inject
 *   an already-created table. Ref: workarea.h wa_set_open_rw (7az.16 / 7az.19).
 *
 * ERROR RENDERING (the 151-code catalog):
 *   The catalog lives as spec/ibase/dbase_msg_codes.tsv -- a factory artifact the
 *   freestanding engine cannot read at runtime. So the 1..151 messages are
 *   TRANSCRIBED here as a static ASCII table (provenance + the empty-slot notes
 *   are in the table comment). repl_render_error(pal, code) emits
 *   "<code>  <message>\n". Codes outside 1..151 (the engine's negative interp_err
 *   ordinals, surfaced positive by ibase_last_error as small magnitudes that do
 *   NOT collide with the catalog) render a generic "<code>  Internal error."
 *
 * STANDALONE main():
 *   A main() exists ONLY behind #ifdef IBASE_MAIN_STANDALONE so the engine stays
 *   freestanding-linkable and the oracle can drive ibase_repl directly. The
 *   standalone main() is a thin host/artifact entry point (it needs a concrete
 *   PAL, supplied by whoever links it -- pal_host on the factory, pal_dos on
 *   InitechDOS at S8.2); it is NOT compiled into the oracle or the freestanding check.
 *
 * Fault patches (CLAUDE.md, The constitution):
 *   mutants/repl-mutate-no-mutate-module.patch : skip registering the mutate module, so a
 *       REPLACE typed in the session fails (#16 unrecognized) -> the oracle's
 *       "REPLACE changed the field" assertions go RED (both the convergence
 *       session and the plain-USE-REPLACE-persists leg, initech-7az.19).
 *   mutants/repl-mutate-err-render.patch : render code+1 instead of code, so the catalog
 *       message text for a forced error no longer matches -> the oracle's
 *       error-text assertion goes RED.
 *
 * Ref (CLAUDE.md, The constitution):
 *   - docs/plans/IBASE-implementation-plan.md S5.8 ("read line via PAL, parse,
 *     execute, render via the 151-code error catalog") + Sec 8.2 (ibase_repl).
 *   - os/ibase/include/ibase/interp.h (ibase_repl decl; ibase_do; the hook chain;
 *     ibase_last_error).
 *   - os/ibase/include/ibase/pal.h (conin_line / conout; the ONLY OS surface).
 *   - os/ibase/include/ibase/workarea.h (wa_set_open / wa_select / wa_close /
 *     wa_close_all -- the USE/CLOSE engine).
 *   - spec/ibase/dbase_msg_codes.tsv (the 151-code catalog transcribed below).
 */

#include <stdint.h>

#include "ibase/interp.h"
#include "ibase/view_file.h"
#include "ibase/workarea.h"
#include "ibase/nav.h"
#include "ibase/value.h"
#include "ibase/eval.h"
#include "ibase/rt.h"
#include "ibase/pal.h"
#include "ibase/set.h"
#include "ibase/help.h"
#include "ibase/forms.h"

/* ---------------------------------------------------------------------------
 * The four S5.4..S5.7 command modules. Their register functions are defined in
 * their own translation units (cmd/query.c, cmd/mutate.c, cmd/set.c, cmd/proc.c)
 * but there is no shared commands.h yet, so they are extern-declared here with
 * matching signatures. FOLLOW-UP (below): consolidate into ibase/commands.h.
 * ------------------------------------------------------------------------- */
extern int query_register(xb_interp *ip);
extern int mutate_register(xb_interp *ip);
extern int set_register(xb_interp *ip);
extern int set_close_alternate(xb_interp *ip);
extern void set_alternate_put(xb_interp *ip, const char *s);
extern int proc_register(xb_interp *ip);
extern int report_register(xb_interp *ip);   /* cmd/report.c (initech-airx) */
extern int query_builder_register(xb_interp *ip);
extern int screens_register(xb_interp *ip);
extern int editor_register(xb_interp *ip);   /* cmd/editor.c: MODIFY COMMAND/FILE */
extern int assist_register(xb_interp *ip);   /* cmd/assist.c: ASSIST */
extern int struct_register(xb_interp *ip);   /* cmd/struct.c: CREATE, MODIFY STRUCTURE */
extern int edit_register(xb_interp *ip);     /* cmd/edit.c: EDIT, CHANGE */

/*
 * proc_run(ip, line) is the proc module's program driver: it registers `line`
 * as the source (so a DO <name> in the same line finds a PROCEDURE defined in
 * it), runs the main body via ibase_do, maps a top-level RETURN to a clean exit,
 * and FIRES an installed ON ERROR trap once on a runtime error. The REPL uses it
 * as the per-line executor (instead of bare ibase_do) so DO/PROCEDURE and
 * ON ERROR work at the dot prompt; for a plain single-statement line it is
 * exactly ibase_do of that line. Defined in cmd/proc.c (extern-declared here for
 * the same reason as the register fns -- no shared commands.h yet).
 */
extern int proc_run(xb_interp *ip, const char *prg);
/* cmd/proc.c (initech-39e5): a disk program run as DO level 1 (named, for the
 * Esc trace), and the nested dot prompt behind the Esc prompt's "Suspend". */
extern int proc_run_program(xb_interp *ip, const char *prg, const char *name);
extern void proc_set_suspend(xb_interp *ip, int (*fn)(xb_interp *));

/* Packed storage only; every decoded ordinal is independently compared with
 * spec/ibase/dbase_msg_codes.tsv by test-ibase-messages (PRD 6.6). */
#include "ibase/messages.h"

/* ===================================================================== */
/* Small freestanding helpers (no libc).                                   */
/* ===================================================================== */

/* Console whitespace. */
static int repl_isspace(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

/* write a NUL-terminated C string to the console. */
static void repl_puts(ibase_pal_t *pal, const char *s)
{
    pal->conout(pal, s, rt_strlen(s));
}

/* Shown and, with SET ALTERNATE ON, recorded (screen-mint/forms-alt-on). */
static void repl_show(ibase_pal_t *pal, xb_interp *ip, const char *s)
{
    repl_puts(pal, s);
    set_alternate_put(ip, s);
}

/*
 * repl_uitoa: format a non-negative integer into `buf` (NUL-terminated),
 * returning the byte length. Freestanding (no libc snprintf).
 */
static uint32_t repl_uitoa(uint32_t v, char *buf)
{
    char tmp[12];
    uint32_t n = 0, i;
    if (v == 0u) { buf[0] = '0'; buf[1] = '\0'; return 1u; }
    while (v > 0u) { tmp[n++] = (char)('0' + (v % 10u)); v /= 10u; }
    for (i = 0; i < n; i++) buf[i] = tmp[n - 1u - i];
    buf[n] = '\0';
    return n;
}

/*
 * repl_render_error: emit "<code>  <message>" + newline for a dBASE catalog
 * ordinal (1..151). An out-of-range code (the engine's small interp_err
 * ordinals, or 0) renders a generic line so the loop never silently swallows a
 * failure (CLAUDE.md, The constitution). The mutants/repl-mutate-err-render.patch mutant perturbs the looked-up
 * code by +1 so the message text no longer matches (the oracle bites).
 */
static void repl_render_error(ibase_pal_t *pal, int code)
{
    char num[12];
    int lookup = code;


    repl_uitoa((uint32_t)(code < 0 ? -code : code), num);
    repl_puts(pal, num);
    repl_puts(pal, "  ");
    {
        char m[128];
        unsigned n = ibase_message((unsigned)lookup, m, sizeof m);
        repl_puts(pal, n ? m : "Internal error.");
    }
    repl_puts(pal, "\n");
}

/* ===================================================================== */
/* Line trimming + verb splitting.                                         */
/* ===================================================================== */

/*
 * repl_trim: in place, strip leading + trailing whitespace from a NUL-terminated
 * line; returns a pointer to the first non-blank byte (still inside `line`).
 */
static char *repl_trim(char *line)
{
    char *s = line;
    uint32_t n;
    while (*s != '\0' && repl_isspace(*s)) s++;
    n = rt_strlen(s);
    while (n > 0u && repl_isspace(s[n - 1u])) { s[n - 1u] = '\0'; n--; }
    return s;
}

/*
 * repl_verb_eq: recognize the leading word using the shared III+ policy.
 * The word ends at the first whitespace or NUL. `*rest`
 * (may be NULL) receives the trimmed remainder after the word.
 */
static int repl_verb_eq(const char *line, const char *kw, const char **rest)
{
    uint32_t i = (uint32_t)rt_kw_match(line, kw);
    if (!i) return 0;
    if (rest) {
        while (line[i] != '\0' && repl_isspace(line[i])) i++;
        *rest = line + i;
    }
    return 1;
}

/* ===================================================================== */
/* USE / CLOSE -- the REPL-owned work-area verbs.                          */
/* ===================================================================== */

#define REPL_TOK_CAP   128   /* one parsed file/alias token */

/*
 * Copy the next blank/comma-delimited word from `*p` into `tok` (NUL-terminated,
 * capped). Advances `*p` past the word + any trailing separators. Returns the
 * word length (0 = nothing left).
 */
static uint32_t repl_word(const char **p, char *tok, uint32_t cap)
{
    const char *q = *p;
    uint32_t n = 0;
    while (*q != '\0' && (repl_isspace(*q) || *q == ',')) q++;
    while (*q != '\0' && !repl_isspace(*q) && *q != ',') {
        if (n < cap - 1u) tok[n++] = *q;
        q++;
    }
    tok[n] = '\0';
    *p = q;
    return n;
}

/*
 * ibase_use_args: parse + execute "USE <file> [ALIAS <a>] [INDEX <i1>,<i2>,...]"
 * into the SELECTED work area. Returns INTERP_OK, or a negative interp_err with
 * *ec set to the dBASE catalog ordinal to render.
 *
 * Bare "USE" (no file) closes the selected area (dBASE: USE with no operand
 * closes the current database). USE re-uses the SELECTED area; the area is
 * closed first (dBASE USE replaces the open table in the current area).
 */
/* File suffixes from real DBASE.MSG #56. Device-failure diagnostic is
 * authored, no local reference. Never label a device fault read-only. */
static void repl_mutation_error(ibase_pal_t *pal, xb_interp *ip, int code)
{
    if (code == 1001) pal->conout(pal,"Database write failed: ",23u);
    else if (code == 56) repl_puts(pal,"56  Disk full when writing file: ");
    else repl_render_error(pal,code);
    if (code == 56 || code == 1001) {
        const char *name=dbf_name(wa_table(xb_interp_env(ip),wa_selected(xb_interp_env(ip))));
        pal->conout(pal,name,rt_strlen(name)); pal->conout(pal,"\n",1u);
    }
}

/* Append `ext` (".DBF" / ".NDX") when the FINAL path component of `name` has
 * no extension; a dot in a directory name does not count. Returns 0, or -1 if
 * the result would not fit in `cap`. */
static int repl_default_ext(char *name, uint32_t cap, const char *ext)
{
    uint32_t i, len = rt_strlen(name);
    int dot = 0;
    for (i = 0; i < len; i++) {
        if (name[i] == '/' || name[i] == '\\' || name[i] == ':') dot = 0;
        else if (name[i] == '.') dot = 1;
    }
    if (dot) return 0;
    if (len + 5u > cap) return -1;
    rt_memcpy(name + len, ext, 5u);
    return 0;
}

int ibase_use_args(xb_interp *ip, const char *args, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    char file[REPL_TOK_CAP];
    char alias[REPL_TOK_CAP];
    static char idxbuf[NDX_PER_AREA][REPL_TOK_CAP];
    int idx_defaulted[NDX_PER_AREA] = {0};
    int file_defaulted = 0;
    int late = 0;   /* genuine III+ opens the table, then refuses the clause */
    const char *idx_source[NDX_PER_AREA];
    wa_index_list il;
    const char *have_alias = (const char *)0;
    int area;
    int rc;
    const char *p = args;

    if (ec) *ec = 0;
    area = wa_selected(env);
    if (area < 1) { if (ec) *ec = 17; return -INTERP_ERR_SYNTAX; }

    /* bare USE -> close the current area. */
    if (repl_word(&p, file, sizeof file) == 0u) {
        wa_nav_reset(area);
        wa_close(env, area);
        return INTERP_OK;
    }

    il.count = 0;
    for (;;) {
        char kw[REPL_TOK_CAP];
        if (repl_word(&p, kw, sizeof kw) == 0u) break;
        if (repl_verb_eq(kw, "ALIAS", (const char **)0)) {
            if (repl_word(&p, alias, sizeof alias) == 0u) { late = 10; break; }
            if (wa_alias_taken(env, area, alias)) { late = 24; break; }
            have_alias = alias;
        } else if (repl_verb_eq(kw, "INDEX", (const char **)0)) {
            char one[REPL_TOK_CAP];
            for (;;) {
                const char *supplied = p;
                if (repl_word(&p, one, sizeof one) == 0u) break;
                if (il.count >= NDX_PER_AREA) {
                    if (ec) *ec = 28;        /* Too many indices */
                    return -INTERP_ERR_SYNTAX;
                }
                rt_memcpy(idxbuf[il.count], one, rt_strlen(one) + 1u);
                idx_source[il.count] = supplied;
                il.names[il.count] = idxbuf[il.count];
                il.count++;
            }
            if (il.count == 0) { late = 10; break; }
        } else {
            late = 36;                       /* Unrecognized phrase/keyword */
            break;
        }
    }

    /* Ref: Using dBase III Plus.pdf U1-4: omitted extension defaults to .DBF. */
    { uint32_t before = rt_strlen(file);
      if (repl_default_ext(file, sizeof file, ".DBF") != 0) { if(ec) *ec=10; return -INTERP_ERR_SYNTAX; }
      file_defaulted = rt_strlen(file) != before; }
    /* An index named without an extension is <name>.NDX: real dBASE III PLUS
     * 1.1 opens TRIPS.NDX for USE TRAVEL INDEX TRIPS (mint 005 M005U [U1],
     * dbase3-decomp/re/mint-results-005.md; initech-vfys). */
    {
        int k;
        for (k = 0; k < il.count; k++) {
            uint32_t before = rt_strlen(idxbuf[k]);
            if (repl_default_ext(idxbuf[k], REPL_TOK_CAP, ".NDX") != 0) { if(ec) *ec=10; return -INTERP_ERR_SYNTAX; }
            idx_defaulted[k] = rt_strlen(idxbuf[k]) != before;
            ndx_io_name(idxbuf[k]);
        }
    }

    /* dBASE USE replaces the table in the current area: close it first. A
     * file already open elsewhere (#3) or missing (#1) leaves the area empty
     * too (genuine III+ 1.1, audit-captures/initech-zzobo-use). */
    wa_nav_reset(area);
    wa_close(env, area);
    if (wa_name_is_open(env,file,area)) { if(ec)*ec=3;return -INTERP_ERR_EVAL; }
    /* Ref: PRD S5.8; workarea.h wa_set_open_rw (7az.16 / 7az.19).
     * Open read-WRITE: dBASE USE opens the table for editing by default, so
     * REPLACE/APPEND/DELETE persist without the dbf_create + wa_adopt_table seam.
     * wa_set_open (read-only) is kept for tests/tooling that must NOT write to a
     * corpus golden; the dot prompt always opens rw. */
    if (late) il.count = 0;
    rc = wa_set_open_rw(env, area, file, have_alias,
                        il.count > 0 ? &il : (const wa_index_list *)0);
    /* An index that will not open leaves the table in use without one. */
    if (rc != WA_OK && il.count > 0 &&
        wa_set_open_rw(env, area, file, have_alias, (const wa_index_list *)0) == WA_OK)
        wa_note_default_ext(env, area, file_defaulted);
    if (rc != WA_OK) {
        /* File open / codec faults: missing #1, inaccessible #29, malformed #15.
         * The engine returns negated wa/codec codes;
         * we map to the user-facing catalog ordinal. */
        if (ec) {
            *ec = rc == -WA_ERR_MEMO_OPEN ? 41 : rc == -WA_ERR_ALREADY_OPEN ? 3 : rc == -DBF_ERR_NOENT ? 1 :
                  (rc == -DBF_ERR_ACCESS || rc == -DBF_ERR_IO) ? 29 : 15;
        }
        return -INTERP_ERR_EVAL;
    }
    wa_select(env, area);                     /* USE selects the area it opens */
    wa_note_default_ext(env, area, file_defaulted);
    if (late) { if (ec) *ec = late; return -INTERP_ERR_SYNTAX; }
    /* III+ ndx/GOLD.OUT: USE INDEX displays the operand's supplied spelling. */
    for (int k = 0; k < il.count; k++) {
        char display[REPL_TOK_CAP];
        const char *supplied = idx_source[k];
        repl_word(&supplied,display,sizeof display);
        if (idx_defaulted[k]) repl_default_ext(display,sizeof display,".NDX");
        ndx_set_name_defaulted(wa_index(env, area, k), idx_defaulted[k]);
        if (ndx_set_display_name(wa_index(env,area,k),display)!=NDX_OK) {
            if (ec) *ec=114;
            return -INTERP_ERR_EVAL;
        }
    }
    /* USE with indexes leaves the FIRST record in master-index order current,
     * not physical record 1: real dBASE III PLUS 1.1 shows RECNO() 23 after
     * USE TRAVEL INDEX TRIPS, 2 after USE AVAL_FLT INDEX AVAL_FLT, FLT_NO and 6
     * after INDEX FLT_NO, AVAL_FLT (mint 005 M005U [U1]/[U4]/[U5],
     * mint-results-005.md; initech-k7lc). Natural-order USE stays on record 1. */
    if (wa_index_count(env, area) > 0 && wa_nav_go_top(env, area) != NAV_OK) {
        if (ec) *ec = 114;                    /* Index damaged */
        return -INTERP_ERR_EVAL;
    }
    return INTERP_OK;
}

/* Ref: Using III+ U5-53; real mint ibasedml/close and do-file-mint/close.
 * The proc module owns the selected library and its active references. */
extern void wa_close_indexes(wa_env *, int);
static int repl_do_close(xb_interp *ip, const char *args, int *ec)
{
    char type[REPL_TOK_CAP],extra[REPL_TOK_CAP];const char *p=args;int area,k;
    if (!repl_word(&p,type,sizeof type) || repl_word(&p,extra,sizeof extra)) {
        *ec=10;return -INTERP_ERR_SYNTAX;
    }
    /* `type` is one repl_word token (no blank inside), so the leading-word
     * match repl_verb_eq made is the whole-token match of rt_kw_index. */
    k=rt_kw_index(type,"ALL\0DATABASES\0INDEX\0FORMAT\0PROCEDURE\0ALTERNATE\0");
    if (k == 0 || k == 4) proc_close_library(ip);
    if (k == 0 || k == 1) {                     /* ALL DATABASES */
        for(area=1;area<=WA_NAREAS;area++)wa_nav_reset(area);
        wa_close_all(xb_interp_env(ip));
    } else if (k == 2) {                        /* INDEX */
        for(area=1;area<=WA_NAREAS;area++) { wa_close_indexes(xb_interp_env(ip),area);wa_nav_reset(area); }
    } else if (k == 5) {
        /* CLOSE ALTERNATE as SET ALTERNATE TO (screen-mint/forms-alt-on). */
        int rc=set_close_alternate(ip);
        if (rc) { if (ec) *ec = rc; return -INTERP_ERR_EVAL; }
    } else if (k == 3) {                        /* FORMAT */
        wa_set_format(xb_interp_env(ip), wa_selected(xb_interp_env(ip)), "", 0);
    } else if (k < 0) {                         /* not PROCEDURE */
        *ec=10;return -INTERP_ERR_SYNTAX;
    }
    return INTERP_OK;
}

/* USE/CLOSE share one route for dot commands and whole disk programs;
 * Using III+ U5-53/281, bead u78k. */
static int repl_area_hook(void *user,xb_interp *ip,const char *verb,
                          const char *args,int *ec)
{
    int rc;(void)user;
    if (repl_verb_eq(verb,"USE",(const char **)0)) rc=ibase_use_args(ip,args,ec);
    else if(repl_verb_eq(verb,"CLOSE",(const char **)0)) rc=repl_do_close(ip,args,ec);
    else return ibase_view_cmd(ip, verb, args, ec);
    return rc==INTERP_OK ? CMD_OK : rc;
}

/* ===================================================================== */
/* Module registration.                                                    */
/* ===================================================================== */

/*
 * repl_register_modules: install the four S5.4..S5.7 command modules into the
 * interp's hook chain, in dispatch order query -> mutate -> set -> proc. Returns
 * INTERP_OK if all registered, or the first negative interp_err.
 *
 * The mutants/repl-mutate-no-mutate-module.patch mutant SKIPS the mutate module, so a typed
 * REPLACE is then unrecognized (#16) -> the oracle bites.
 */
static int repl_register_modules(xb_interp *ip)
{
    int rc;

    rc = xb_interp_add_cmd_hook(ip, repl_area_hook, (void *)0);
    if (rc != INTERP_OK) return rc;

    rc = query_register(ip);
    if (rc != INTERP_OK) return rc;

    /* The record editors (GOLDEN-MASTER item 5), ahead of mutate. */
    rc = edit_register(ip);
    if (rc != INTERP_OK) return rc;

    rc = mutate_register(ip);
    if (rc != INTERP_OK) return rc;

    rc = set_register(ip);
    if (rc != INTERP_OK) return rc;

    rc = proc_register(ip);
    if (rc != INTERP_OK) return rc;

    /* REPORT FORM (Using III+ U5-177): before this the verb fell to #16. */
    rc = report_register(ip);
    if (rc != INTERP_OK) return rc;

    rc = editor_register(ip);
    if (rc != INTERP_OK) return rc;

    rc = query_builder_register(ip);
    if (rc != INTERP_OK) return rc;

    rc = screens_register(ip);
    if (rc != INTERP_OK) return rc;

    rc = struct_register(ip);
    if (rc != INTERP_OK) return rc;

    rc = help_register(ip);
    if (rc != INTERP_OK) return rc;

    rc = assist_register(ip);
    if (rc != INTERP_OK) return rc;

    return INTERP_OK;
}

/* ===================================================================== */
/* The REPL loop.                                                          */
/* ===================================================================== */

#define REPL_LINE_CAP 256   /* dBASE line cap is 254; +slack for NUL */

/* F27: the ordinary dot-prompt help offer; Y shows the screen of the
 * command's verb, or that there is no HELP text (cmd/help.c). */
static void repl_error_help(ibase_pal_t *pal, xb_interp *ip, const char *line)
{
    xb_ctx *ctx=xb_interp_ctx(ip);
    static const char ask[]="Do you want some help? (Y/N) ";
    int32_t key;
    /* STATUS ON puts the offer on the message row: column 25 in attribute
     * 0F, the cursor at (23,56) (real III+ forms-append-b p6, edit-wide w5),
     * as the program error question does (cmd/proc.c p_recover). */
    int row23=ctx->set_status && pal->message && pal_console_attached(pal);
    if(row23) pal->message(pal,25,0x0F,ask,(uint32_t)sizeof ask-1u,56);
    else { repl_show(pal,ip,"\r\n");repl_show(pal,ip,ask); }
    key=pal->conin_char(pal);
    if(key==0) (void)pal->conin_char(pal);
    if(row23) pal->message(pal,0,0,"",0u,0);
    if(key<0)return;
    /* Any other key answers No (forms-phrase-b, cmd-q06-help-answer). */
    if(key!='Y' && key!='y') { if(!row23) repl_show(pal,ip,"No");return; }
    repl_puts(pal,"Yes");
    ibase_help_command(ip,line);
}

/* F15/F19/F27: display the catalogue text on its own row, point into the
 * input, and repeat the command before the next prompt. */
static void repl_command_error(ibase_pal_t *pal, xb_interp *ip, const char *line, int code)
{
    xb_ctx *ctx=xb_interp_ctx(ip);
    char message[128], marker[REPL_LINE_CAP+5];
    const char *fault = ibase_report_fault(ctx->report_fault);
    char format_line[256];
    ctx->report_fault = 0;
    if (ctx->fault_line[0]) {                /* forms-r04 */
        rt_memcpy(format_line, ctx->fault_line, sizeof format_line);
        ctx->fault_line[0] = 0;
        line = format_line;
    }
    if (fault) {
        repl_show(pal,ip,"\r\n"); repl_show(pal,ip,fault);
        return;
    }
    if (code == IBASE_MSG_REFUSED_VERB) {
        const char *verb = ibase_refused_verb(ip);
        if (verb) {
            ibase_message((unsigned)code, message, sizeof message);
            repl_puts(pal, pal_console_attached(pal) ? "\r\n" : "83  ");
            repl_puts(pal, verb);
            repl_puts(pal, " ");
            repl_puts(pal, message);
            repl_puts(pal, "\r\n");
            return;
        }
    }
    if(!pal_console_attached(pal) || !pal->paint ||
       code==56 || !ibase_message((unsigned)code,message,sizeof message)) {
        repl_mutation_error(pal,ip,code);
        return;
    }
    if(code==50 || code==54) {               /* no mark, no command, no help (q40) */
        repl_show(pal,ip,"\r\n");
        repl_show(pal,ip,message);
        return;
    }
    if(code==127 && *line!='S' && *line!='s') { /* MODIFY VIEW: help, but no mark (vd38) */
        repl_show(pal,ip,"\r\n");
        repl_show(pal,ip,message);
        repl_show(pal,ip,"\r\n");
        if(!ctx->help_off && pal->conin_char)repl_error_help(pal,ip,line);
        return;
    }
    uint32_t len=rt_strlen(line);
    uint32_t col=1u+len-(ctx->error_tail<=len?ctx->error_tail:0u);
    if(code==16) {
        const char *next=line;
        while(repl_isspace(*next))next++;
        while(*next && !repl_isspace(*next))next++;
        while(repl_isspace(*next))next++;
        /* F31 marks the first operand, or the column after a bare verb. */
        col=2u+(uint32_t)(next-line);
        if(*line=='(')col=1u;               /* cmd-o15-askname (1) */
    }
    rt_memset(marker,' ',col);
    marker[col++]='?';
    marker[col++]='\r';
    marker[col++]='\n';
    marker[col]=0;
    repl_show(pal,ip,"\r\n");
    repl_show(pal,ip,message);
    repl_show(pal,ip,"\r\n");
    repl_show(pal,ip,marker);
    if(code==122 && ctx->error_tail>1u) {    /* FORM ?: genuine III+ cuts its line there (q60) */
        for(len=0;line[len] && line[len]!='?';len++) marker[len]=line[len];
        marker[len]=0;
        repl_show(pal,ip,marker);
    } else repl_show(pal,ip,line);
    if(!ctx->help_off && pal->conin_char)repl_error_help(pal,ip,line);
}

/*
 * ibase_repl: the dot-prompt read/eval/print loop. See the file header for the
 * full contract. Returns INTERP_OK on a clean exit (EOF / QUIT / EXIT), or a
 * negative interp_err if module registration failed before the loop began.
 */
/* The dot prompt's command line at a keyboard (genuine III+ 1.1,
 * screen-mint/cmd-n01-recall to cmd-n10-wrap): a character field of 254 cells
 * seen through columns 2 to 78, which slide to keep the cursor in view. Its
 * keys are READ's, plus Ctrl-T; Up and Down bring back the lines of HISTORY,
 * newest first. A key that leaves a field in READ (Home at the start, End at
 * the far end, PgUp, PgDn) comes back to its first cell and keeps the text;
 * Esc returns to the text last kept. Enter shows the whole line. F2 to F10
 * type the commands DISPLAY STATUS lists, over what stands at the cursor
 * (cmd-n12-fkeys). */
#define CL_WIDTH 254
#define CL_VIEW  77
typedef struct {
    ibase_pal_t *pal;
    char text[CL_WIDTH], kept[CL_WIDTH], shown[CL_VIEW];
    int pos, left;
    uint8_t row;
} command_line;

static void cl_show(command_line *c)
{
    int a = 0, b = CL_VIEW;
    const char *view;
    if (c->pos < c->left) c->left = c->pos;
    if (c->pos >= c->left + CL_VIEW) c->left = c->pos - CL_VIEW + 1;
    view = c->text + c->left;
    while (a < b && view[a] == c->shown[a]) a++;
    while (b > a && view[b - 1] == c->shown[b - 1]) b--;
    if (a < b) {
        rt_memcpy(c->shown + a, view + a, (uint32_t)(b - a));
        c->pal->paint(c->pal, c->row, (uint8_t)(2 + a), view + a, (uint32_t)(b - a));
    }
    c->pal->paint(c->pal, c->row, (uint8_t)(2 + c->pos - c->left), "", 0);
}
static int cl_length(const command_line *c)
{
    int n = CL_WIDTH;
    while (n && c->text[n - 1] == ' ') n--;
    return n;
}
/* The start of the next word, or CL_WIDTH when there is none. */
static int cl_next_word(const command_line *c, int p)
{
    while (p < CL_WIDTH && c->text[p] != ' ') p++;
    while (p < CL_WIDTH && c->text[p] == ' ') p++;
    return p;
}
static void cl_delete(command_line *c, int at, int n)
{
    int i;
    for (i = at; i < CL_WIDTH; i++) c->text[i] = i + n < CL_WIDTH ? c->text[i + n] : ' ';
}
static void cl_keep(command_line *c)
{
    rt_memcpy(c->kept, c->text, CL_WIDTH);
    c->pos = 0;
}
/* The history line `back` places from the newest (1), or NULL. */
static const char *cl_history(xb_interp *ip, uint32_t back)
{
    const set_state *ss = set_get_state(ip);
    if (!ss || !ss->hist || !back || back > ss->hist_cap) return (const char *)0;
    return ss->hist[(ss->hist_next + ss->hist_cap - back) % ss->hist_cap];
}
static int32_t repl_command_line(ibase_pal_t *pal, xb_interp *ip, char *line)
{
    command_line c;
    const char *typed = "";     /* what a function key has still to type */
    uint32_t back = 0;
    int n;
    c.pal = pal;
    c.pos = c.left = 0;
    c.row = xb_interp_ctx(ip)->set_status ? 21 : 24;
    rt_memset(c.text, ' ', CL_WIDTH);
    rt_memset(c.kept, ' ', CL_WIDTH);
    rt_memset(c.shown, ' ', CL_VIEW);
    for (;;) {
        const char *old;
        int i, k;
        if (*typed) k = *typed == ';' ? IBASE_KEY_ENTER : *typed, typed++;
        else k = ibase_get_read_key(pal);
        if (k < 0) return -1;
        if (k >= IBASE_KEY_F2 && k <= IBASE_KEY_F10) {
            typed = ibase_function_keys;
            for (i = IBASE_KEY_F2; i < k; i++) typed += rt_strlen(typed) + 1;
            continue;
        }
        /* F1 is HELP, whatever stands on the line (forms-h10-program). */
        if (k == IBASE_KEY_F1) { rt_memcpy(line, "HELP", 5); return 4; }
        if (k == IBASE_KEY_ENTER || k == IBASE_KEY_CTRLEND || k == 23) break;
        switch (k) {
        case IBASE_KEY_UP: case 5: case IBASE_KEY_DOWN: case 24:
            if (k == IBASE_KEY_UP || k == 5) {
                if (cl_history(ip, back + 1)) back++;
            } else if (back) back--;
            old = cl_history(ip, back);
            rt_memset(c.text, ' ', CL_WIDTH);
            for (i = 0; old && old[i] && i < CL_WIDTH; i++) c.text[i] = old[i];
            cl_keep(&c);
            break;
        case IBASE_KEY_LEFT: case 19: if (c.pos) c.pos--; break;
        case IBASE_KEY_RIGHT: case 4: if (c.pos < CL_WIDTH - 1) c.pos++; break;
        case IBASE_KEY_HOME: case 1:
            if (!c.pos) { cl_keep(&c); break; }
            i = c.pos - 1;
            while (i && c.text[i] == ' ') i--;
            while (i && c.text[i - 1] != ' ') i--;
            c.pos = i;
            break;
        case IBASE_KEY_END: case 6:
            /* The next word, the end of the text, the last cell, the start. */
            i = cl_next_word(&c, c.pos);
            n = cl_length(&c);
            if (i < CL_WIDTH) c.pos = i;
            else if (c.pos < n && n < CL_WIDTH) c.pos = n;
            else if (c.pos < CL_WIDTH - 1) c.pos = CL_WIDTH - 1;
            else cl_keep(&c);
            break;
        case IBASE_KEY_PGUP: case 18: case IBASE_KEY_PGDN: case 3: case IBASE_KEY_CTRLHOME:
            cl_keep(&c);
            break;
        case IBASE_KEY_ESC: case 17:
            rt_memcpy(c.text, c.kept, CL_WIDTH);
            c.pos = 0;
            break;
        case IBASE_KEY_INS: case 22: (void)pal_insert(pal, !pal_insert(pal, -1)); break;
        case IBASE_KEY_DEL: case 7: cl_delete(&c, c.pos, 1); break;
        case IBASE_KEY_BS: if (c.pos) cl_delete(&c, --c.pos, 1); break;
        case 20: cl_delete(&c, c.pos, cl_next_word(&c, c.pos) - c.pos); break;
        case 25: rt_memset(c.text + c.pos, ' ', (uint32_t)(CL_WIDTH - c.pos)); break;
        default:
            if (k < 32 || k > 126) continue;
            if (pal_insert(pal, -1))
                for (i = CL_WIDTH - 1; i > c.pos; i--) c.text[i] = c.text[i - 1];
            c.text[c.pos] = (char)k;
            if (c.pos < CL_WIDTH - 1) c.pos++;
        }
        cl_show(&c);
    }
    n = cl_length(&c);
    rt_memcpy(line, c.text, (uint32_t)n);
    line[n] = 0;
    if (n > CL_VIEW) {      /* the whole line, on as many rows as it needs */
        pal->paint(pal, c.row, 2, "", 0);
        repl_puts(pal, line);
    } else if (c.left) {
        c.pos = 0;
        cl_show(&c);
    }
    pal->conout(pal, "\r", 1);
    return n;
}

/*
 * repl_loop: the dot-prompt loop body shared by the session prompt and the
 * nested prompt of a SUSPENDed program (Using III+ U5-273 SUSPEND/RESUME; the
 * Esc prompt's "S", mint ibasectl ESCS.TXT: "Suspend" / "Do suspended" / a
 * dot prompt / RESUME continues the loop). Returns:
 *   top level : INTERP_OK at EOF / QUIT / EXIT, or after a program QUIT.
 *   nested    : INTERP_OK on RESUME; INTERP_RC_QUIT on QUIT / EOF;
 *               INTERP_RC_CANCEL when a typed CANCEL unwinds the program.
 */
static int repl_loop(ibase_pal_t *pal, xb_interp *ip, int nested)
{
    char line[REPL_LINE_CAP];
    int rc;

    for (;;) {
        char *s;
        int32_t n;

        xb_interp_ctx(ip)->dot_command=1;
        ibase_status_refresh(ip);
        if(pal->prompt) pal->prompt(pal,!xb_interp_ctx(ip)->scoreboard_off,
                                    xb_interp_ctx(ip)->screen_cleared);
        xb_interp_ctx(ip)->screen_cleared=0;
        repl_puts(pal, ". ");                 /* the dBASE dot prompt */

        n = pal->conin_command ? pal->conin_command(pal,line,(uint32_t)REPL_LINE_CAP) :
                                pal->conin_line(pal,line,(uint32_t)REPL_LINE_CAP);
        if (n == -PAL_EKEYS) {
            n = repl_command_line(pal, ip, line);
            /* Enter ends the typed line: ? COL(),ROW() in cmd-p10-typetabs. */
            rt_cursor_advance(&xb_interp_ctx(ip)->screen_row,
                              &xb_interp_ctx(ip)->screen_col, "\r\n", 2, 1);
        }
        if (n == -PAL_ELONG || n > REPL_LINE_CAP - 2) {
            repl_render_error(pal, 18);
            continue;
        }
        if (n < 0)                            /* EOF / keyboard error -> stop */
            return nested ? INTERP_RC_QUIT : INTERP_OK;
        line[(uint32_t)n < (uint32_t)REPL_LINE_CAP ? (uint32_t)n : REPL_LINE_CAP - 1u] = '\0';
        /* The dot prompt's line editor is itself a field edit left with
         * Enter: after a command line typed there READKEY() is 271, Enter
         * plus a changed buffer (real III+ forms-f01 RK1/K2, forms-f02c/
         * f02d/f03a-g `RK=271` read by a later DO typed at the prompt). A
         * program started as `DBASE MINT` reads 0 (fns-mint/readkey), and a
         * line from plain conin_line was not typed into that editor. An
         * empty line is uncaptured. */
        if (n > 0 && pal->conin_command) xb_interp_ctx(ip)->readkey = 271;

        s = repl_trim(line);
        if (pal->conin_command && pal_console_attached(pal)) {
            set_alternate_put(ip, "\r\n. ");
            set_alternate_put(ip, line);
        }
        if (s[0] == '\0') continue;           /* blank line -> re-prompt */
        { int hec = 0;
          if (set_history_typed(ip, line, (uint32_t)(s - line) + (uint32_t)rt_strlen(s), &hec)) {
              repl_command_error(pal, ip, line, hec);
              continue;
          } }

        /* (1) REPL-terminating verbs. */
        if (repl_verb_eq(s, "QUIT", (const char **)0) ||
            repl_verb_eq(s, "EXIT", (const char **)0))
            return nested ? INTERP_RC_QUIT : INTERP_OK;

        /* (2) RESUME continues a suspended program; with none suspended it
         * is #101 "Not suspended." (Using III+ U5-273; DBASE.MSG). */
        xb_interp_ctx(ip)->error_tail=0;
        if (repl_verb_eq(s, "RESUME", (const char **)0)) {
            if (nested) return INTERP_OK;
            repl_command_error(pal,ip,line,101);
            continue;
        }

        /* (3) every command, including disk DO, -> the proc module's program driver, which wraps
         * ibase_do (the S5.3 spine + the registered hook chain) so DO/PROCEDURE
         * and ON ERROR work at the dot prompt. proc_run sets ibase_last_error and
         * fires an installed ON ERROR trap once on a runtime error. */
        rc = proc_run(ip, s);
        if (rc == INTERP_RC_QUIT)
            return nested ? INTERP_RC_QUIT : INTERP_OK;
        if (rc == INTERP_RC_CANCEL) {
            if (nested) return INTERP_RC_CANCEL;
            continue;
        }
        if (rc != INTERP_OK) {
            int code = ibase_last_error(ip);
            repl_command_error(pal,ip,line,code != 0 ? code : 16);
            /* continue the loop -- a bad line never aborts the session. */
        }
    }
}

/* The Esc prompt's "Suspend" (proc.c proc_escape): a nested dot prompt with
 * the program state intact; the program resumes as a program afterwards. */
static int repl_suspend(xb_interp *ip)
{
    int rc;
    xb_interp_ctx(ip)->suspended++;
    rc = repl_loop(xb_interp_pal(ip), ip, 1);
    xb_interp_ctx(ip)->suspended--;
    xb_interp_ctx(ip)->dot_command = 0;
    /* Real III+ forms-susp: after RESUME the bar reads Command again. */
    ibase_status_refresh(ip);
    return rc;
}

/* Leaving InitechBase on the console (QUIT, also from a program, or EXIT)
 * clears the page and leaves the cursor at the start of row 2, where DOS
 * goes on writing: real III+ forms-f33-zap-ask quit.vga and base-caps
 * initech-174dl/initech-51yc. Real III+ prints its END RUN banner on row 1;
 * that line is deferred to Release 2 (initech-eaav), so the row stays
 * blank. Without this the DOS prompt was written over the QUIT command
 * line (initech-174dl). */
static void repl_leave_page(ibase_pal_t *pal, xb_interp *ip)
{
    xb_ctx *ctx=xb_interp_ctx(ip);
    char blank[80];
    if(!pal_console_attached(pal) || !pal->paint) return;
    rt_memset(blank,' ',sizeof blank);
    for(uint8_t row=0;row<25;row++) (void)pal->paint(pal,row,0,blank,sizeof blank);
    (void)pal->paint(pal,2,0,"",0);
    ctx->screen_row=2;ctx->screen_col=0;
    ctx->screen_cleared=1;
}

int ibase_repl(ibase_pal_t *pal, xb_interp *ip)
{
    int rc;

    if (!pal || !ip)
        return -INTERP_ERR_NOMEM;

    rc = repl_register_modules(ip);
    if (rc != INTERP_OK)
        return rc;
    xb_interp_ctx(ip)->message = ibase_message;   /* MESSAGE(), U6-54 */
    proc_set_suspend(ip, repl_suspend);

    (void)repl_loop(pal, ip, 0);

    xb_interp_ctx(ip)->set_status=0;
    rc=set_close_alternate(ip);
    if(rc)repl_render_error(pal,rc);
    ibase_status_refresh(ip);
    if(!rc)repl_leave_page(pal,ip);
    wa_close_all(xb_interp_env(ip));
    if(pal->setdrive)pal->setdrive(pal,0);
    return rc ? -INTERP_ERR_EVAL : INTERP_OK;
}

/* ===================================================================== */
/* Standalone entry point (GUARDED -- engine stays freestanding-linkable). */
/* ===================================================================== */

#ifdef IBASE_MAIN_STANDALONE
/*
 * A thin entry point for a linked IBASE binary. It needs a concrete PAL, which
 * the linker supplies: pal_host on the factory, pal_dos on InitechDOS (S8.2). To
 * keep this file free of any one PAL dependency, the integrator provides
 * ibase_main_make_pal()/_free() at link time. The freestanding engine + the
 * oracle do NOT compile this block.
 */
extern ibase_pal_t *ibase_main_make_pal(void);
extern void         ibase_main_free_pal(ibase_pal_t *pal);

int main(void)
{
    ibase_pal_t *pal = ibase_main_make_pal();
    xb_interp *ip;
    int rc;

    if (!pal) return 2;
    ip = xb_interp_make(pal);
    if (!ip) { ibase_main_free_pal(pal); return 3; }

    rc = ibase_repl(pal, ip);

    xb_interp_free(ip);
    ibase_main_free_pal(pal);
    return rc == INTERP_OK ? 0 : 1;
}
#endif /* IBASE_MAIN_STANDALONE */
