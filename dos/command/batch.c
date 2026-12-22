/* batch.c -- InitechDOS COMMAND.COM .BAT interpreter: pure batch-language
 *            parser and parameter/variable expander.
 *
 * beads: initech-xw1 (batch interpreter -- LOGIC half; REPL/AUTOEXEC
 *        integration into command.c is a separate later bead).
 * Ref:   DOS 3.3 COMMAND.COM batch-file processing (Ralf Brown's Interrupt
 *        List; Peter Norton "DOS Programmer's Reference" 3rd ed.; Microsoft
 *        MS-DOS 3.3 Technical Reference, Chapter 3 "Batch Files"):
 *          - Parameter/variable expansion rules: %0..%9, %VAR%, %%.
 *          - Directive set: REM, ECHO, @, GOTO, :label, IF, FOR, SHIFT,
 *            CALL, PAUSE.
 *          - Case-insensitive directive recognition.
 *          - Label matching: GOTO is case-insensitive; only first 8 chars
 *            of a label name are significant in real DOS 3.3, but we match
 *            on the full name (BATCH_LABEL_MAX cap) for clarity.
 *        the repository contract (cite source), the repository contract (oracle is truth), the repository contract
 *        (artifact = C), the repository contract (fail loud), the repository contract (deterministic),
 *        the repository contract (ASCII).
 *
 * ARTIFACT code: freestanding (-ffreestanding -nostdlib), <stdint.h> only.
 * No libc: every string helper is hand-rolled (same discipline as env.c and
 * command.c).
 *
 * MUTATION hooks (the repository contract):
 *   BATCH_MUTATE_NO_PCT_PCT    -- %% does NOT collapse to '%'; the %% test
 *                                 goes RED.  NEVER in a real build.
 *   BATCH_MUTATE_ECHO_OFF_MISS -- ECHO OFF classification is skipped so the
 *                                 ECHO OFF case falls through to BL_ECHO_TEXT;
 *                                 the ECHO OFF test goes RED.  NEVER in a
 *                                 real build.
 *   BATCH_MUTATE_GOTO_NOLABEL  -- batch_goto_target always copies 0 chars
 *                                 into the output (the GOTO target test goes
 *                                 RED).  NEVER in a real build.
 *   BATCH_MUTATE_IF_IGNORE_NOT -- batch_eval_if ignores the "NOT" prefix so a
 *                                 NOT'd condition returns the un-negated truth;
 *                                 the IF-NOT test goes RED.  NEVER in a real
 *                                 build.
 *   BATCH_MUTATE_FOR_NO_TOKENS -- batch_for_next_token always reports "no more
 *                                 tokens" so a FOR set yields zero iterations;
 *                                 the FOR-tokenize test goes RED.  NEVER in a
 *                                 real build.
 */

#include "batch.h"

/* ---- freestanding helpers (no libc) ------------------------------------- */

/* Return the byte-length of an ASCIIZ string (NUL not counted). */
static int bat_strlen(const char *s)
{
    int n = 0;
    if (s == 0) {
        return 0;
    }
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

/* Upper-case one ASCII byte (a-z -> A-Z); other bytes pass through.
 * DOS is case-insensitive for commands and directive keywords. */
static char bat_upcase(char c)
{
    if (c >= 'a' && c <= 'z') {
        return (char)(c - 'a' + 'A');
    }
    return c;
}

/* Return 1 if c is an ASCII space or horizontal tab, 0 otherwise. */
static int bat_isspace(char c)
{
    return (c == ' ' || c == '\t');
}

/* Case-insensitive comparison of two ASCIIZ strings.
 * Returns 0 if equal, non-zero if different. */
static int bat_stricmp(const char *a, const char *b)
{
    if (a == 0 || b == 0) {
        return (a != b);
    }
    while (*a != '\0' && *b != '\0') {
        if (bat_upcase(*a) != bat_upcase(*b)) {
            return 1;
        }
        a++;
        b++;
    }
    return (*a != *b);    /* both NUL -> 0 (equal); one still non-NUL -> 1 */
}

/* Copy at most `n`-1 characters from `src` into `dst` and NUL-terminate.
 * Returns the number of characters written (not counting NUL).
 * n must be >= 1.  Safe even when src is NULL (copies 0 chars). */
static int bat_strlcpy(char *dst, const char *src, int n)
{
    int i = 0;
    if (n <= 0) {
        return 0;
    }
    if (src == 0) {
        dst[0] = '\0';
        return 0;
    }
    while (i < n - 1 && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
    return i;
}

/* Append one character to `out` at position `*pos`, ensuring the total
 * stays below `cap` (including a final NUL).  Returns 1 on success, 0 if
 * there is no room (the character is dropped and overflow is signalled via
 * the return value -- callers check and propagate). */
static int bat_emit(char *out, int *pos, int cap, char c)
{
    if (*pos >= cap - 1) {
        return 0;   /* no room (the repository contract: never overflow) */
    }
    out[(*pos)++] = c;
    return 1;
}

/* Emit a NUL-terminated string `s` into `out` starting at `*pos`.
 * Returns the number of characters emitted on success.  If `s` does not
 * fit, emits the prefix that fits (genuine DOS 3.30 truncates an
 * overexpanded command at its buffer limit, mid-parameter: compat33
 * PARAMS) and returns -1 with `*pos` at the truncation point. */
static int bat_emit_str(char *out, int *pos, int cap, const char *s)
{
    int slen = bat_strlen(s);
    int room = cap - 1 - *pos;   /* keep the final NUL slot */
    int n = slen < room ? slen : room;
    if (n < 0) {
        n = 0;
    }
    for (int i = 0; i < n; i++) {
        out[(*pos)++] = s[i];
    }
    return n == slen ? slen : -1;
}

/* Return 1 if c is a valid DOS environment variable name character:
 * alphanumeric, underscore, or any non-NUL non-'%' non-space byte.
 * Real DOS is liberal about what can appear in %NAME%; we allow anything
 * except NUL, '%', and ASCII control chars (< 0x20) to match DOS 3.3. */
static int bat_is_varname_char(char c)
{
    if (c == '\0' || c == '%') {
        return 0;
    }
    if ((unsigned char)c < 0x20) {
        return 0;
    }
    return 1;
}

/* ---- batch_expand -------------------------------------------------------- */

int batch_expand(const char *line,
                 const char *const argv[], int argc,
                 batch_env_lookup_fn env, void *envctx,
                 char *out, int cap)
{
    int pos = 0;    /* write cursor into `out` */
    int i   = 0;    /* read cursor into `line` */

    if (out == 0 || cap <= 0) {
        return -1;
    }
    if (line == 0) {
        out[0] = '\0';
        return 0;
    }

    while (line[i] != '\0') {
        if (line[i] != '%') {
            /* Ordinary character -- emit verbatim. */
            if (!bat_emit(out, &pos, cap, line[i])) {
                out[pos] = '\0';
                return -1;  /* overflow: truncated prefix retained */
            }
            i++;
            continue;
        }

        /* line[i] == '%': look ahead. */
        i++;    /* skip the first '%' */

        if (line[i] == '\0') {
            /* Lone '%' at end of line: an unmatched introducer, dropped.
             * Genuine DOS 3.30 compat33 BATCH: [trailing%] -> [trailing]. */
            break;
        }

        if (line[i] == '%') {
            /* "%%" -> literal '%' (DOS escape for percent sign).
             * MUTANT BATCH_MUTATE_NO_PCT_PCT: skip collapsing; emit '%'
             * twice so the test that checks for a single '%' goes RED. */
            if (!bat_emit(out, &pos, cap, '%')) {
                out[pos] = '\0';
                return -1;  /* overflow: truncated prefix retained */
            }
            i++;    /* skip the second '%' */
            continue;
        }

        if (line[i] >= '0' && line[i] <= '9') {
            /* %0..%9 -- positional parameter substitution. */
            int idx = line[i] - '0';
            i++;    /* skip the digit */

            const char *param = 0;
            if (argv != 0 && idx < argc) {
                param = argv[idx];
            }
            /* Out-of-range or NULL argv entry -> empty string (DOS 3.3). */
            if (param == 0) {
                continue;   /* emit nothing */
            }
            if (bat_emit_str(out, &pos, cap, param) < 0) {
                out[pos] = '\0';
                return -1;  /* overflow: truncated prefix retained */
            }
            continue;
        }

        /* Might be %VARNAME% -- scan forward for a closing '%'. */
        if (bat_is_varname_char(line[i])) {
            /* Collect the variable name into a local scratch buffer. */
            char vname[BATCH_LINE_MAX];
            int  vlen = 0;
            int  j    = i;

            while (line[j] != '\0' && line[j] != '%' &&
                   bat_is_varname_char(line[j]) &&
                   vlen < (int)(sizeof(vname) - 1)) {
                vname[vlen++] = line[j++];
            }
            vname[vlen] = '\0';

            if (line[j] == '%' && vlen > 0) {
                /* Closed %VARNAME% -- look up. */
                i = j + 1;     /* advance past the closing '%' */
                const char *val = 0;
                if (env != 0) {
                    val = env(vname, envctx);
                }
                if (val != 0) {
                    /* Defined: emit the value. */
                    if (bat_emit_str(out, &pos, cap, val) < 0) {
                        out[pos] = '\0';
                        return -1;  /* overflow: truncated prefix retained */
                    }
                }
                /* Genuine DOS 3.30 compat33/expected/BATCH/files/TRACE.TXT:
                 * MISSING=[]; a closed unset variable contributes no bytes. */
                continue;
            }
            /* Unclosed '%NAME' (no closing '%') -- fall through: the
             * unmatched introducer contributes no bytes (compat33 BATCH:
             * [trailing%] -> [trailing]); restart the scan from `i` so the
             * name characters are copied literally. */
        }

        /* Unmatched '%' sequence: drop the '%' itself; the scan restarts
         * at `i` (the character after it) as ordinary input. */
    }

    out[pos] = '\0';
    return pos;
}

/* ---- Internal helpers for batch_classify -------------------------------- */

/* Skip leading spaces and tabs in `s`, return a pointer to the first
 * non-whitespace character (or the NUL terminator). */
static const char *bat_skip_ws(const char *s)
{
    while (bat_isspace(*s)) {
        s++;
    }
    return s;
}

/* Copy at most BATCH_LABEL_MAX-1 characters of a label name from `src` into
 * `dst` (ASCIIZ).  A label name is terminated by whitespace, NUL, or ':'.
 * Returns the number of characters copied. */
static int bat_copy_label(char *dst, const char *src)
{
    int n = 0;
    while (*src != '\0' && !bat_isspace(*src) && *src != ':' &&
           n < BATCH_LABEL_MAX - 1) {
        dst[n++] = *src++;
    }
    dst[n] = '\0';
    return n;
}

/* Extract the GOTO target label from the argument portion of a GOTO line
 * (i.e. the text after "GOTO" and its trailing whitespace).  The leading ':'
 * is optional in real DOS 3.3 ("GOTO FOO" and "GOTO :FOO" both work); we
 * strip a leading ':' if present.
 *
 * Writes the label name (without ':') into `dst` (BATCH_LABEL_MAX).
 * Returns the number of characters written.
 *
 * MUTANT BATCH_MUTATE_GOTO_NOLABEL: always writes 0 characters so the
 * oracle that checks the extracted target goes RED.  NEVER in a real build. */
static int bat_goto_target(char *dst, const char *arg)
{
    const char *p = bat_skip_ws(arg);
    if (*p == ':') {
        p++;    /* strip the optional leading ':' */
    }
    return bat_copy_label(dst, p);
}

/* Match a directive keyword at the start of `s` (after '@' + whitespace
 * have been stripped) against `kw` (upper-case), case-insensitively.
 * The keyword must be followed by whitespace, NUL, or (for ECHO) a special
 * secondary check.  Returns 1 on match, 0 otherwise.
 *
 * `rest` is set to a pointer to the first character after the keyword
 * (and its trailing whitespace) on a match; undefined on no-match. */
static int bat_match_kw(const char *s, const char *kw, const char **rest)
{
    int klen = bat_strlen(kw);
    int i;
    for (i = 0; i < klen; i++) {
        if (bat_upcase(s[i]) != kw[i]) {
            return 0;
        }
    }
    /* The keyword must be followed by a word boundary (space/tab/NUL). */
    if (s[klen] != '\0' && !bat_isspace(s[klen])) {
        return 0;
    }
    *rest = bat_skip_ws(s + klen);
    return 1;
}

/* The character after ECHO, as DOS 3.30 reads it (tests/dos33/reference/
 * dot-redirect): . : / + [ ] \ and " begin text whatever it says, and , ; =
 * stand for a blank. Returns BL_ECHO_LITERAL, BL_ECHO_TEXT, or BL_COMMAND
 * when the word is not ECHO. */
static batch_line_kind_t bat_match_echo(const char *s, const char **rest)
{
    const char *kw = "ECHO", *literal = ".:/+[]\\\"";
    while (*kw) if (bat_upcase(*s++) != *kw++) return BL_COMMAND;
    for (; *literal; literal++) if (*s == *literal) return BL_ECHO_LITERAL;
    if (*s == ',' || *s == ';' || *s == '=') s++;
    else if (*s != '\0' && !bat_isspace(*s)) return BL_COMMAND;
    *rest = bat_skip_ws(s);
    return BL_ECHO_TEXT;
}

/* `echo off > F` reaches here as "off ": blanks may follow the word. */
static int bat_is_word(const char *s, const char *word)
{
    while (*word) if (bat_upcase(*s++) != *word++) return 0;
    return *bat_skip_ws(s) == '\0';
}

/* ---- batch_classify ------------------------------------------------------ */

batch_line_kind_t batch_classify(const char *line, batch_parsed_t *out)
{
    /* Zero-initialise all output fields. */
    out->kind          = BL_BLANK;
    out->at_suppressed = 0;
    out->label_name[0] = '\0';
    out->echo_text[0]  = '\0';
    out->goto_target[0] = '\0';

    if (line == 0) {
        return BL_BLANK;
    }

    /* Skip leading whitespace. */
    const char *p = bat_skip_ws(line);

    /* Check for '@' prefix (suppress echo of this line). */
    if (*p == '@') {
        out->at_suppressed = 1;
        p++;
        p = bat_skip_ws(p);
    }

    /* Blank line (or all whitespace / just '@'). */
    if (*p == '\0') {
        out->kind = BL_BLANK;
        return BL_BLANK;
    }

    /* Label definition: starts with ':'. */
    if (*p == ':') {
        p++;    /* skip ':' */
        bat_copy_label(out->label_name, p);
        out->kind = BL_LABEL;
        return BL_LABEL;
    }

    /* Match directive keywords (case-insensitive). */
    const char *rest = 0;

    /* REM is echoed with the other batch lines when ECHO is ON. */
    if (bat_match_kw(p, "REM", &rest)) {
        out->kind = BL_REM;
        return BL_REM;
    }

    /* ECHO -- three sub-kinds: ECHO ON, ECHO OFF, ECHO <text> (or bare ECHO).
     *
     * Ref: MS-DOS 3.3 Technical Reference Chapter 3: "ECHO ON" and "ECHO OFF"
     * are matched case-insensitively; any other argument (including empty) is
     * BL_ECHO_TEXT (bare ECHO prints the current state -- the REPL handles
     * that; we just classify it as ECHO_TEXT with empty echo_text).
     *
     * MUTANT BATCH_MUTATE_ECHO_OFF_MISS: skip the OFF check so "ECHO OFF"
     * falls into BL_ECHO_TEXT; the ECHO OFF classify test goes RED. */
    batch_line_kind_t echo = bat_match_echo(p, &rest);
    if (echo == BL_ECHO_LITERAL) {
        out->kind = BL_ECHO_LITERAL;
        return BL_ECHO_LITERAL;
    }
    if (echo == BL_ECHO_TEXT) {
        if (bat_is_word(rest, "OFF")) {
            out->kind = BL_ECHO_OFF;
            return BL_ECHO_OFF;
        }
        if (bat_is_word(rest, "ON")) {
            out->kind = BL_ECHO_ON;
            return BL_ECHO_ON;
        }
        /* ECHO <text> (including bare ECHO with empty rest). */
        bat_strlcpy(out->echo_text, rest, BATCH_LINE_MAX);
        out->kind = BL_ECHO_TEXT;
        return BL_ECHO_TEXT;
    }

    /* GOTO -- extract the target label. */
    if (bat_match_kw(p, "GOTO", &rest)) {
        bat_goto_target(out->goto_target, rest);
        out->kind = BL_GOTO;
        return BL_GOTO;
    }

    /* IF -- conditional (REPL evaluates; we just classify). */
    if (bat_match_kw(p, "IF", &rest)) {
        out->kind = BL_IF;
        return BL_IF;
    }

    /* FOR -- loop (REPL expands set and iterates; we just classify). */
    if (bat_match_kw(p, "FOR", &rest)) {
        out->kind = BL_FOR;
        return BL_FOR;
    }

    /* SHIFT -- shift positional parameters left by one. */
    if (bat_match_kw(p, "SHIFT", &rest)) {
        out->kind = BL_SHIFT;
        return BL_SHIFT;
    }

    /* CALL -- invoke a nested batch file. */
    if (bat_match_kw(p, "CALL", &rest)) {
        out->kind = BL_CALL;
        return BL_CALL;
    }

    /* PAUSE -- display "Strike a key..." and wait for a keystroke. */
    if (bat_match_kw(p, "PAUSE", &rest)) {
        out->kind = BL_PAUSE;
        return BL_PAUSE;
    }

    /* Anything else: an external or internal DOS command to be executed. */
    out->kind = BL_COMMAND;
    return BL_COMMAND;
}

/* ---- batch_label_matches ------------------------------------------------ */

int batch_label_matches(const char *line, const char *target)
{
    if (line == 0 || target == 0) {
        return 0;
    }

    /* Skip leading whitespace. */
    const char *p = bat_skip_ws(line);

    /* Must start with ':'. */
    if (*p != ':') {
        return 0;
    }
    p++;    /* skip ':' */

    /* Extract the label name from the line into a local buffer. */
    char lname[BATCH_LABEL_MAX];
    bat_copy_label(lname, p);

    /* Compare case-insensitively (DOS 3.3 GOTO is case-insensitive). */
    return (bat_stricmp(lname, target) == 0) ? 1 : 0;
}

/* ---- batch_eval_if ------------------------------------------------------- */

/* Copy a single whitespace-delimited token from `src` into `dst` (capacity
 * `cap`), returning a pointer to the first char AFTER the token (the next
 * unconsumed char, NOT yet ws-skipped).  Leading whitespace in `src` is skipped
 * first.  `dst` is always NUL-terminated.  A NULL/empty `src` yields an empty
 * token and returns `src`. */
static const char *bat_take_token(const char *src, char *dst, int cap)
{
    int n = 0;
    if (src == 0) {
        if (cap > 0) {
            dst[0] = '\0';
        }
        return src;
    }
    src = bat_skip_ws(src);
    while (*src != '\0' && !bat_isspace(*src) && n < cap - 1) {
        dst[n++] = *src++;
    }
    if (cap > 0) {
        dst[n] = '\0';
    }
    /* If the token overran `cap`, swallow the rest so the caller's cursor lands
     * past the whole token (the repository contract: never bleed a half-token into the tail). */
    while (*src != '\0' && !bat_isspace(*src)) {
        src++;
    }
    return src;
}

/* Parse a non-negative decimal integer at the start of `s` (after ws-skip).
 * Stores the value in `*val` and returns 1 if at least one digit was present,
 * else returns 0 (and `*val` is 0).  Clamps to 255 (the ERRORLEVEL range is a
 * byte; DOS ERRORLEVEL is 0..255). */
static int bat_parse_uint(const char *s, unsigned *val)
{
    unsigned v = 0;
    int digits = 0;
    s = bat_skip_ws(s);
    while (*s >= '0' && *s <= '9') {
        v = v * 10u + (unsigned)(*s - '0');
        if (v > 255u) {
            v = 255u;   /* clamp to the ERRORLEVEL byte range */
        }
        s++;
        digits++;
    }
    *val = v;
    return digits > 0 ? 1 : 0;
}

/* Byte-exact (CASE-SENSITIVE) compare of two NUL-terminated strings.  DOS string
 * IF ("str1"=="str2") is case-sensitive.  Returns 1 if equal, 0 otherwise. */
static int bat_streq_exact(const char *a, const char *b)
{
    int i = 0;
    if (a == 0 || b == 0) {
        return (a == b) ? 1 : 0;
    }
    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i]) {
            return 0;
        }
        i++;
    }
    return (a[i] == b[i]) ? 1 : 0;
}

int batch_eval_if_checked(const char *if_args, uint8_t errorlevel,
                  batch_exist_fn exist_fn, void *ctx,
                  const char **out_cmd, batch_if_diagnostic_t *diagnostic)
{
    int negate = 0;
    int result = 0;
    int exist_test = 0;
    const char *rest = 0;
    const char *p;

    if (diagnostic) *diagnostic=BATCH_IF_SYNTAX;

    if (out_cmd != 0) {
        *out_cmd = 0;
    }
    if (if_args == 0) {
        return 0;
    }

    p = bat_skip_ws(if_args);

    /* Optional leading "NOT" (case-insensitive, word-bounded). */
    if (bat_match_kw(p, "NOT", &rest)) {
        negate = 1;
        p = rest;   /* bat_match_kw already ws-skipped past "NOT" */
    }

    /* ---- IF ERRORLEVEL n -------------------------------------------------- */
    if (bat_match_kw(p, "ERRORLEVEL", &rest)) {
        unsigned n = 0;
        if (!bat_parse_uint(rest, &n)) {
            /* Genuine capture C2: nonnumeric ERRORLEVEL silently skips. */
            if (diagnostic) *diagnostic=BATCH_IF_NONE;
            return 0;
        }
        /* DOS semantics: ERRORLEVEL n is TRUE iff errorlevel >= n. */
        result = ((unsigned)errorlevel >= n) ? 1 : 0;

        /* The command tail begins after the number; re-walk the digits. */
        {
            const char *q = bat_skip_ws(rest);
            while (*q >= '0' && *q <= '9') {
                q++;
            }
            rest = bat_skip_ws(q);
        }
    }
    /* ---- IF EXIST filespec ------------------------------------------------ */
    else if (bat_match_kw(p, "EXIST", &rest)) {
        exist_test = 1;
        char spec[BATCH_LINE_MAX];
        rest = bat_take_token(rest, spec, BATCH_LINE_MAX);
        if (spec[0] == '\0') {
            return 0;   /* malformed: no filespec -> skip */
        }
        result = (exist_fn != 0 && exist_fn(spec, ctx) != 0) ? 1 : 0;
        rest = bat_skip_ws(rest);
    }
    /* ---- IF str1==str2 ---------------------------------------------------- */
    else {
        /* Find the "==" delimiter.  The left operand is everything from `p` up
         * to (but not including) the first "==" with surrounding whitespace
         * stripped; the right operand is the first ws-delimited token after it. */
        const char *eq = p;
        while (*eq != '\0' && !(eq[0] == '=' && eq[1] == '=')) {
            eq++;
        }
        if (*eq == '\0') {
            return 0;   /* no "==" and not ERRORLEVEL/EXIST -> malformed, skip */
        }
        {
            char lhs[BATCH_LINE_MAX];
            char rhs[BATCH_LINE_MAX];
            int  li = 0;
            const char *lp = p;
            const char *rp;

            /* Left operand: copy up to `eq`, then trim trailing whitespace. */
            while (lp < eq && li < BATCH_LINE_MAX - 1) {
                lhs[li++] = *lp++;
            }
            while (li > 0 && bat_isspace(lhs[li - 1])) {
                li--;
            }
            lhs[li] = '\0';

            /* Right operand: the first ws-delimited token after "==". */
            rp = eq + 2;                 /* skip "==" */
            rp = bat_take_token(rp, rhs, BATCH_LINE_MAX);

            result = bat_streq_exact(lhs, rhs);
            rest = bat_skip_ws(rp);
        }
    }

    /* Apply NOT.
     * MUTANT BATCH_MUTATE_IF_IGNORE_NOT: drop the negation so a NOT'd condition
     * returns the un-negated truth -> the IF-NOT oracle goes RED (the repository contract). */
    if (negate) {
        result = result ? 0 : 1;
    }

    if (!rest || !*rest) {
        /* Genuine C4/C9/C12/C13 require a body even for false string or
         * numeric conditions. EXIST instead skips a missing file (C10),
         * or dispatches a missing command for an existing file (C11). */
        if (exist_test && diagnostic)
            *diagnostic=result ? BATCH_IF_BAD_COMMAND : BATCH_IF_NONE;
        return 0;
    }
    if (diagnostic) *diagnostic=BATCH_IF_NONE;

    if (result) {
        if (out_cmd != 0) {
            *out_cmd = (rest != 0) ? rest : "";
        }
        return 1;
    }
    return 0;
}

int batch_eval_if(const char *if_args, uint8_t errorlevel,
                  batch_exist_fn exist_fn, void *ctx, const char **out_cmd)
{
    return batch_eval_if_checked(if_args,errorlevel,exist_fn,ctx,out_cmd,0);
}

/* ---- batch_for_parse ----------------------------------------------------- */

int batch_for_parse(const char *for_args,
                    char *var_out, char *set_out, char *cmd_out)
{
    const char *p;
    const char *rest = 0;
    const char *lp;     /* '(' position */
    const char *rp;     /* ')' position */

    /* Defensive init (the repository contract). */
    var_out[0] = '\0';
    set_out[0] = '\0';
    cmd_out[0] = '\0';

    if (for_args == 0) {
        return 0;
    }

    /* Loop variable token (e.g. "%%F"), verbatim including the "%%". */
    p = bat_take_token(for_args, var_out, BATCH_LABEL_MAX);
    if (var_out[0] == '\0') {
        return 0;
    }

    /* The "IN" keyword. */
    p = bat_skip_ws(p);
    if (!bat_match_kw(p, "IN", &rest)) {
        var_out[0] = '\0';
        return 0;
    }
    p = bat_skip_ws(rest);

    /* The "(set)" -- everything between the first '(' and the next ')'. */
    if (*p != '(') {
        var_out[0] = '\0';
        return 0;
    }
    lp = p + 1;
    rp = lp;
    while (*rp != '\0' && *rp != ')') {
        rp++;
    }
    if (*rp != ')') {
        var_out[0] = '\0';
        return 0;   /* unterminated set */
    }
    {
        int n = 0;
        const char *q = lp;
        while (q < rp && n < BATCH_LINE_MAX - 1) {
            set_out[n++] = *q++;
        }
        set_out[n] = '\0';
    }

    /* The "DO" keyword, then the command template (verbatim, ws-skipped). */
    p = bat_skip_ws(rp + 1);    /* skip ')' */
    if (!bat_match_kw(p, "DO", &rest)) {
        var_out[0] = '\0';
        set_out[0] = '\0';
        return 0;
    }
    bat_strlcpy(cmd_out, bat_skip_ws(rest), BATCH_LINE_MAX);
    return 1;
}

/* ---- batch_for_next_token ------------------------------------------------ */

/* OEM DOS 3.30 compat33/BATCH: (one,two;three=four) has four members. */
static int bat_is_for_sep(char c)
{
    return (c == ' ' || c == '\t' || c == ',' || c == ';' || c == '=');
}

int batch_for_next_token(const char *set, int *cursor, char *tok_out, int cap)
{
    int i;
    int n = 0;

    if (cap > 0) {
        tok_out[0] = '\0';
    }
    if (set == 0 || cursor == 0 || cap <= 0) {
        return 0;
    }
    i = *cursor;

    /* Skip leading separators. */
    while (set[i] != '\0' && bat_is_for_sep(set[i])) {
        i++;
    }
    if (set[i] == '\0') {
        *cursor = i;
        return 0;   /* no more tokens */
    }

    /* Copy the token up to the next separator. */
    while (set[i] != '\0' && !bat_is_for_sep(set[i]) && n < cap - 1) {
        tok_out[n++] = set[i++];
    }
    tok_out[n] = '\0';
    /* Swallow any overrun of a too-long token so the cursor lands past it. */
    while (set[i] != '\0' && !bat_is_for_sep(set[i])) {
        i++;
    }
    *cursor = i;
    return 1;
}

/* ---- batch_for_subst ----------------------------------------------------- */

int batch_for_subst(const char *templ, const char *var, const char *token,
                    char *out, int cap)
{
    int pos = 0;
    int i = 0;
    int vlen;

    if (out == 0 || cap <= 0) {
        return -1;
    }
    if (templ == 0) {
        out[0] = '\0';
        return 0;
    }
    vlen = bat_strlen(var);

    while (templ[i] != '\0') {
        /* Match the variable token verbatim (it carries its own "%%" prefix). */
        if (vlen > 0) {
            int j = 0;
            while (j < vlen && templ[i + j] != '\0' &&
                   templ[i + j] == var[j]) {
                j++;
            }
            if (j == vlen) {
                /* Substitute the token. */
                if (bat_emit_str(out, &pos, cap, token) < 0) {
                    out[0] = '\0';
                    return -1;
                }
                i += vlen;
                continue;
            }
        }
        if (!bat_emit(out, &pos, cap, templ[i])) {
            out[0] = '\0';
            return -1;
        }
        i++;
    }

    out[pos] = '\0';
    return pos;
}

/* Extract the line that starts at byte offset `*pos` in `buf` (length `len`)
 * into `out` (capacity BATCH_LINE_MAX), advance `*pos` past the line and its
 * EOL sequence (CR, LF, or CRLF), and return 1. Return 0 at Ctrl-Z or end of buffer
 * (out[0] = '\0').  Real DOS 3.30 retains 127 characters and discards the remainder:
 * command/tests/dos33/reference/batch (124..132-byte physical lines). */
int batch_next_line(const char *buf, int len, int *pos, char *out)
{
    int i = *pos;
    int n = 0;

    out[0] = '\0';
    /* Only a physical line start in this buffer may become a command.
     * CRLF's LF is part of its preceding terminator, not another start. */
    if (i < 0 || i >= len || (i > 0 && buf[i-1]!='\r' && buf[i-1]!='\n') ||
        (i > 0 && buf[i-1]=='\r' && buf[i]=='\n')) {
        return 0;
    }
    /* DOS 3.30 audit: Ctrl-Z ends the batch, including after a partial line.
     * Stop GOTO's scan at the same boundary as sequential execution. */
    while (i < len && buf[i] != '\r' && buf[i] != '\n' && buf[i] != '\x1a') {
        if (n < BATCH_LINE_MAX - 1) out[n++] = buf[i];
        ++i;
    }
    out[n] = '\0';
    if (i < len && buf[i] == '\x1a') {
        *pos = len;
        return n != 0;
    }
    /* Consume the EOL sequence (CRLF, lone CR, or lone LF). */
    if (i < len && buf[i] == '\r') {
        i++;
    }
    if (i < len && buf[i] == '\n') {
        i++;
    }
    *pos = i;
    return 1;
}
