/* test_redir_parse.c -- host unit oracle for cmd_redir_parse, the PURE COMMAND.COM
 * OUTPUT-redirection parser (beads initech-hsct). Factory test: libc OK, reuses
 * seed/test_assert.h.
 *
 * Ref: PRD Sec 6.1 (COMMAND.COM personality); MS-DOS 3.3 Tech Ref Ch.6 (the shell
 *      strips `> file` / `>> file` and DUP2's the file onto handle 1). CLAUDE.md
 *      the repository contract (oracle is truth), the repository contract (RED->GREEN), the repository contract (mutation-prove),
 *      the repository contract (ASCII).
 *
 * Compiles HOSTED against the REAL artifact command.c WITHOUT defining
 * COMMAND_KERNEL_REPL, so only the pure logic (incl. cmd_redir_parse) is linked
 * -- the inline-asm REPL + redirect driver are compiled out (the repository contract seam).
 *
 * MUTATION (the repository contract), driven by make:
 *   -DCMD_MUTATE_REDIR_NO_APPEND   : `>>` is treated as a single `>` (truncate),
 *                                    so the append flag never sets -> the
 *                                    `>>`-append assertions go RED.
 *   -DCMD_MUTATE_REDIR_KEEP_TARGET : the target token is left IN clean_out, so
 *                                    the cleaned-command assertions go RED.
 *   -DCMD_MUTATE_REDIR_NO_LT       : the `<` INPUT scan is dropped (in_target
 *                                    never set, CMD_REDIR_IN never returned), so
 *                                    the `<` input-redirect assertions go RED
 *                                    (beads initech-bsy.7).
 *   -DCMD_MUTATE_PIPE_NO_SPLIT     : cmd_pipe_split collapses the whole line into
 *                                    ONE stage (the `|` scan is skipped), so the
 *                                    multi-stage pipe assertions go RED
 *                                    (beads initech-bsy.8).
 */

#include <stdint.h>
#include <string.h>

#include "command.h"
#include "test_assert.h"

TEST_HARNESS();

/* Convenience wrapper: run the parser with generous buffers and surface the
 * OUTPUT outputs.  The `<` input target is captured into a throwaway buffer the
 * OUTPUT-focused tests ignore.  Returns the redirect bitmask (CMD_REDIR_OUT |
 * CMD_REDIR_IN). */
static int run_redir(const char *line, char *clean, char *target, int *append)
{
    static char in_throwaway[128];
    return cmd_redir_parse(line, clean, 128u, target, 128u, append,
                           in_throwaway, 128u);
}

/* Full wrapper surfacing BOTH the output and the input targets (beads
 * initech-bsy.7 `<` INPUT redirection).  Returns the redirect bitmask. */
static int run_redir2(const char *line, char *clean, char *target, int *append,
                      char *in_target)
{
    return cmd_redir_parse(line, clean, 128u, target, 128u, append,
                           in_target, 128u);
}

/* Genuine DOS 3.30 (tests/dos33/reference/redirect-spaces): the line its ECHO
 * was given, as the file shows it, with "echo" and one blank before it. */
static void test_captured_spaces(void)
{
    static const struct { const char *line, *clean; } captured[] = {
        { "echo sp > sp.txt", "echo sp " },                  /* SP.TXT  */
        { "echo two  >sp2.txt", "echo two  " },              /* SP2.TXT */
        { "echo.>sp3.txt", "echo." },                        /* SP3.TXT */
        { "echo > sp6.txt mid dle", "echo  mid dle" },       /* SP6.TXT */
        { "echo a > p4.txt b", "echo a  b" },                /* P4.TXT  */
        { "echo a>p5.txt b", "echo a b" },                   /* P5.TXT  */
        { "> p3.txt echo lead", "echo lead" },               /* P3.TXT  */
        { "echo a < x.txt b > pa.txt", "echo a  b " },       /* PA.TXT  */
        /* tests/dos33/reference/dot-redirect: OPENQ.OUT and TWOQ.OUT. */
        { "echo say \"hi > openq.out", "echo say \"hi " },
        { "echo a \"b > c\" d \"e > twoq.out", "echo a \"b > c\" d \"e " },
    };
    char clean[128], target[128];
    int append;
    for (unsigned i = 0; i < sizeof captured / sizeof *captured; i++) {
        run_redir(captured[i].line, clean, target, &append);
        CHECK_STR_EQ(clean, captured[i].clean, captured[i].line);
    }
}

/* --- no-redirect passthrough -------------------------------------------- */
static void test_no_redirect(void)
{
    char clean[128];
    char target[128];
    int  append = 9;   /* poisoned; must be reset to 0 */

    int has = run_redir("echo hello", clean, target, &append);
    CHECK(has == 0, "no '>' -> has_redirect == 0");
    CHECK_STR_EQ(clean, "echo hello", "no redirect: clean == line verbatim");
    CHECK_STR_EQ(target, "", "no redirect: target empty");
    CHECK(append == 0, "no redirect: append cleared to 0");

    /* A line that is just a plain command with args, no '>'. */
    has = run_redir("dir /w a:\\sub", clean, target, &append);
    CHECK(has == 0, "no redirect (dir /w): has_redirect == 0");
    CHECK_STR_EQ(clean, "dir /w a:\\sub", "no redirect: clean preserves args");

    /* Empty line. */
    has = run_redir("", clean, target, &append);
    CHECK(has == 0, "empty line: has_redirect == 0");
    CHECK_STR_EQ(clean, "", "empty line: clean empty");
}

/* --- create/truncate `>` ------------------------------------------------- */
static void test_truncate(void)
{
    char clean[128];
    char target[128];
    int  append = 9;

    /* Spaced form: "echo HELLO > OUT.TXT" (the canonical case). */
    int has = run_redir("echo HELLO > OUT.TXT", clean, target, &append);
    CHECK(has == 1, "'>' (spaced): has_redirect == 1");
    CHECK(append == 0, "'>' (spaced): append == 0 (truncate)");
    CHECK_STR_EQ(target, "OUT.TXT", "'>' (spaced): target == OUT.TXT");
    CHECK_STR_EQ(clean, "echo HELLO ", "'>' (spaced): clean == 'echo HELLO'");

    /* No-space form: "echo HELLO>OUT.TXT". */
    has = run_redir("echo HELLO>OUT.TXT", clean, target, &append);
    CHECK(has == 1, "'>' (no-space): has_redirect == 1");
    CHECK(append == 0, "'>' (no-space): append == 0");
    CHECK_STR_EQ(target, "OUT.TXT", "'>' (no-space): target == OUT.TXT");
    CHECK_STR_EQ(clean, "echo HELLO", "'>' (no-space): clean == 'echo HELLO'");

    /* Operator hugging the command but spaced target: "echo HELLO> OUT.TXT". */
    has = run_redir("echo HELLO> OUT.TXT", clean, target, &append);
    CHECK(has == 1, "'>' (cmd-hug): has_redirect == 1");
    CHECK_STR_EQ(target, "OUT.TXT", "'>' (cmd-hug): target == OUT.TXT");
    CHECK_STR_EQ(clean, "echo HELLO", "'>' (cmd-hug): clean == 'echo HELLO'");

    /* Just a bare command + redirect: "dir > log". */
    has = run_redir("dir > log", clean, target, &append);
    CHECK(has == 1, "'>' (dir): has_redirect == 1");
    CHECK_STR_EQ(target, "log", "'>' (dir): target == log");
    CHECK_STR_EQ(clean, "dir ", "'>' (dir): clean == 'dir'");
}

/* --- append `>>` --------------------------------------------------------- */
static void test_append(void)
{
    char clean[128];
    char target[128];
    int  append = 0;

    /* Spaced form: "dir >> log". */
    int has = run_redir("dir >> log", clean, target, &append);
    CHECK(has == 1, "'>>' (spaced): has_redirect == 1");
    CHECK(append == 1, "'>>' (spaced): append == 1 (THE append assertion)");
    CHECK_STR_EQ(target, "log", "'>>' (spaced): target == log");
    CHECK_STR_EQ(clean, "dir ", "'>>' (spaced): clean == 'dir'");

    /* No-space form: "echo HI>>log.txt". */
    has = run_redir("echo HI>>log.txt", clean, target, &append);
    CHECK(has == 1, "'>>' (no-space): has_redirect == 1");
    CHECK(append == 1, "'>>' (no-space): append == 1");
    CHECK_STR_EQ(target, "log.txt", "'>>' (no-space): target == log.txt");
    CHECK_STR_EQ(clean, "echo HI", "'>>' (no-space): clean == 'echo HI'");

    /* Mixed spacing: "type a.txt >>b.log". */
    has = run_redir("type a.txt >>b.log", clean, target, &append);
    CHECK(has == 1, "'>>' (mixed): has_redirect == 1");
    CHECK(append == 1, "'>>' (mixed): append == 1");
    CHECK_STR_EQ(target, "b.log", "'>>' (mixed): target == b.log");
    CHECK_STR_EQ(clean, "type a.txt ", "'>>' (mixed): clean preserves the arg");
}

static void test_repeated_output(void)
{
    char clean[128];
    char target[128];
    int  append = 0;

    /* Genuine DOS 3.30 COMMAND audit X1. */
    int has = run_redir("ECHO REPLACED >MISS>TOUT", clean, target, &append);
    CHECK(has == CMD_REDIR_INVALID_OUT, "two stdout targets are refused");

    has = run_redir("dir > a >> b", clean, target, &append);
    CHECK(has == CMD_REDIR_INVALID_OUT, "append is also an output target");

    /* Interior args of the command are preserved on the clean side. */
    has = run_redir("type a.txt b.txt > out", clean, target, &append);
    CHECK(has == 1, "multi-arg cmd: has_redirect == 1");
    CHECK_STR_EQ(target, "out", "multi-arg cmd: target == out");
    CHECK_STR_EQ(clean, "type a.txt b.txt ",
                 "multi-arg cmd: clean keeps BOTH args");
}

/* --- syntax / edge cases ------------------------------------------------- */
static void test_edges(void)
{
    char clean[128];
    char target[128];
    int  append = 0;

    /* Redirect with NO target: "echo hi >".  has_redirect==1 but target empty
     * (the driver treats this as a DOS "Required parameter missing"). */
    int has = run_redir("echo hi >", clean, target, &append);
    CHECK(has == 1, "no target: has_redirect == 1 (operator present)");
    CHECK_STR_EQ(target, "", "no target: target empty (driver aborts the line)");
    CHECK_STR_EQ(clean, "echo hi ", "no target: clean keeps the command");

    /* Trailing whitespace after the operator only: "dir >   ". */
    has = run_redir("dir >   ", clean, target, &append);
    CHECK(has == 1, "ws-only target: has_redirect == 1");
    CHECK_STR_EQ(target, "", "ws-only target: target empty");
    CHECK_STR_EQ(clean, "dir ", "ws-only target: clean == 'dir'");

    /* Leading operator (no command): "> file" -- degenerate but must not crash;
     * clean becomes empty, target captured. */
    has = run_redir("> file", clean, target, &append);
    CHECK(has == 1, "leading '>': has_redirect == 1");
    CHECK_STR_EQ(target, "file", "leading '>': target == file");
    CHECK_STR_EQ(clean, "", "leading '>': clean empty");

    /* NULL line must not crash and reports no redirect. */
    char in_tgt_e[128];
    has = cmd_redir_parse(0, clean, 128u, target, 128u, &append, in_tgt_e, 128u);
    CHECK(has == 0, "NULL line: has_redirect == 0");
    CHECK_STR_EQ(clean, "", "NULL line: clean empty");
}

/* --- buffer-bound guards (the repository contract: never overflow) ------------------------ */
static void test_bounds(void)
{
    /* A long line + tiny output buffers: the parser must NUL-terminate within
     * the caps and never write past the end.  We pad the buffers with a sentinel
     * and assert the byte just past the cap is untouched. */
    char clean[8];
    char target[8];
    int  append = 0;

    /* 16-char-ish command + 16-char target into 8-byte buffers. */
    const char *line = "command_word > target_filename.txt";

    /* Surround buffers with sentinels by over-allocating and checking the cap-1
     * boundary. We pass cap=8 explicitly. */
    char clean_guard[16];
    char target_guard[16];
    char in_guard[16];
    memset(clean_guard, 0x7E, sizeof(clean_guard));
    memset(target_guard, 0x7E, sizeof(target_guard));
    memset(in_guard, 0x7E, sizeof(in_guard));

    int has = cmd_redir_parse(line, clean_guard, 8u, target_guard, 8u, &append,
                              in_guard, 8u);
    CHECK(has == 1, "bounds: has_redirect == 1");
    /* clean_guard[0..7] must be a valid ASCIIZ string (NUL within [0,8)). */
    CHECK(memchr(clean_guard, '\0', 8) != 0, "bounds: clean NUL within cap");
    CHECK(memchr(target_guard, '\0', 8) != 0, "bounds: target NUL within cap");
    /* The sentinel past the cap must be intact (no overflow). */
    CHECK((unsigned char)clean_guard[8] == 0x7E,
          "bounds: no write past clean_out cap");
    CHECK((unsigned char)target_guard[8] == 0x7E,
          "bounds: no write past target_out cap");

    /* Same for the no-redirect passthrough clamp. */
    memset(clean_guard, 0x7E, sizeof(clean_guard));
    has = cmd_redir_parse("a_very_long_command_with_no_redirect_at_all",
                          clean_guard, 8u, target, 8u, &append, in_guard, 8u);
    CHECK(has == 0, "bounds: no-redirect long line -> has_redirect == 0");
    CHECK(memchr(clean_guard, '\0', 8) != 0,
          "bounds: no-redirect clean NUL within cap");
    CHECK((unsigned char)clean_guard[8] == 0x7E,
          "bounds: no-redirect no write past clean cap");

    /* Tiny target buffer truncation: target longer than cap. */
    char tgt2[4];
    memset(tgt2, 0x7E, sizeof(tgt2));
    has = cmd_redir_parse("x > abcdefgh", clean, 128u, tgt2, 4u, &append,
                          in_guard, 8u);
    CHECK(has == 1, "bounds: tiny target buf -> has_redirect == 1");
    CHECK(strncmp(tgt2, "abc", 3) == 0, "bounds: target truncated to 'abc'");
    CHECK(tgt2[3] == '\0', "bounds: truncated target NUL at cap-1");

    /* Tiny INPUT-target buffer truncation + no overflow past its cap. */
    char in2[4];
    memset(in2, 0x7E, sizeof(in2));
    char in2_guard[8];
    memset(in2_guard, 0x7E, sizeof(in2_guard));
    memcpy(in2_guard, in2, 4);
    has = cmd_redir_parse("x < abcdefgh", clean, 128u, target, 128u, &append,
                          in2_guard, 4u);
    CHECK((has & CMD_REDIR_IN) != 0, "bounds: tiny in-target buf -> CMD_REDIR_IN set");
    CHECK(strncmp(in2_guard, "abc", 3) == 0, "bounds: in_target truncated to 'abc'");
    CHECK(in2_guard[3] == '\0', "bounds: truncated in_target NUL at cap-1");
    CHECK((unsigned char)in2_guard[4] == 0x7E,
          "bounds: no write past in_target_out cap");

    (void)clean;
}

/* --- INPUT `<` redirection (beads initech-bsy.7) ------------------------- */
static void test_input(void)
{
    char clean[128];
    char target[128];    /* OUTPUT target (must stay empty for input-only) */
    char in_tgt[128];
    int  append = 9;

    /* Spaced form: "sort < in.txt" (the canonical case). */
    int has = run_redir2("sort < in.txt", clean, target, &append, in_tgt);
    CHECK((has & CMD_REDIR_IN) != 0, "'<' (spaced): CMD_REDIR_IN set");
    CHECK((has & CMD_REDIR_OUT) == 0, "'<' (spaced): CMD_REDIR_OUT clear (input only)");
    CHECK(has == CMD_REDIR_IN, "'<' (spaced): bitmask == CMD_REDIR_IN exactly");
    CHECK_STR_EQ(in_tgt, "in.txt", "'<' (spaced): in_target == in.txt");
    CHECK_STR_EQ(target, "", "'<' (spaced): OUTPUT target empty");
    CHECK_STR_EQ(clean, "sort ", "'<' (spaced): clean == 'sort'");
    CHECK(append == 0, "'<' (spaced): append cleared to 0");

    /* No-space form: "gobble<data.dat". */
    has = run_redir2("gobble<data.dat", clean, target, &append, in_tgt);
    CHECK((has & CMD_REDIR_IN) != 0, "'<' (no-space): CMD_REDIR_IN set");
    CHECK_STR_EQ(in_tgt, "data.dat", "'<' (no-space): in_target == data.dat");
    CHECK_STR_EQ(clean, "gobble", "'<' (no-space): clean == 'gobble'");

    /* Operator hugging the command, spaced target: "more< file". */
    has = run_redir2("more< file", clean, target, &append, in_tgt);
    CHECK((has & CMD_REDIR_IN) != 0, "'<' (cmd-hug): CMD_REDIR_IN set");
    CHECK_STR_EQ(in_tgt, "file", "'<' (cmd-hug): in_target == file");
    CHECK_STR_EQ(clean, "more", "'<' (cmd-hug): clean == 'more'");

    /* A command with args + input redirect: "find abc < in". */
    has = run_redir2("find abc < in", clean, target, &append, in_tgt);
    CHECK((has & CMD_REDIR_IN) != 0, "'<' (args): CMD_REDIR_IN set");
    CHECK_STR_EQ(in_tgt, "in", "'<' (args): in_target == in");
    CHECK_STR_EQ(clean, "find abc ", "'<' (args): clean keeps the arg");

    /* Last `<` wins (DOS: a later stdin redirect supersedes). */
    has = run_redir2("sort < a < b", clean, target, &append, in_tgt);
    CHECK((has & CMD_REDIR_IN) != 0, "two '<': CMD_REDIR_IN set");
    CHECK_STR_EQ(in_tgt, "b", "two '<': last in_target wins (b)");

    /* No target: "sort <".  CMD_REDIR_IN set but in_target empty (the driver
     * treats this as a DOS "Required parameter missing"). */
    has = run_redir2("sort <", clean, target, &append, in_tgt);
    CHECK((has & CMD_REDIR_IN) != 0, "no in-target: CMD_REDIR_IN set (operator present)");
    CHECK_STR_EQ(in_tgt, "", "no in-target: in_target empty (driver aborts the line)");
    CHECK_STR_EQ(clean, "sort ", "no in-target: clean keeps the command");

    /* A plain OUTPUT redirect must NOT set CMD_REDIR_IN (regression guard). */
    has = run_redir2("echo hi > out", clean, target, &append, in_tgt);
    CHECK((has & CMD_REDIR_IN) == 0, "'>' only: CMD_REDIR_IN clear");
    CHECK_STR_EQ(in_tgt, "", "'>' only: in_target empty");
    CHECK(has == CMD_REDIR_OUT, "'>' only: bitmask == CMD_REDIR_OUT (== 1, legacy contract)");
}

/* --- COMBINED `<` and `>` on one line (both orderings) ------------------- */
static void test_combined(void)
{
    char clean[128];
    char target[128];
    char in_tgt[128];
    int  append = 0;

    /* Input then output: "sort < in.txt > out.txt". */
    int has = run_redir2("sort < in.txt > out.txt", clean, target, &append, in_tgt);
    CHECK(has == (CMD_REDIR_IN | CMD_REDIR_OUT), "combined (< then >): both bits set");
    CHECK_STR_EQ(in_tgt, "in.txt", "combined (< then >): in_target == in.txt");
    CHECK_STR_EQ(target, "out.txt", "combined (< then >): out target == out.txt");
    CHECK(append == 0, "combined (< then >): append == 0 (truncate)");
    CHECK_STR_EQ(clean, "sort  ", "combined (< then >): clean == 'sort'");

    /* Output then input: "sort > out.txt < in.txt". */
    has = run_redir2("sort > out.txt < in.txt", clean, target, &append, in_tgt);
    CHECK(has == (CMD_REDIR_IN | CMD_REDIR_OUT), "combined (> then <): both bits set");
    CHECK_STR_EQ(in_tgt, "in.txt", "combined (> then <): in_target == in.txt");
    CHECK_STR_EQ(target, "out.txt", "combined (> then <): out target == out.txt");
    CHECK_STR_EQ(clean, "sort  ", "combined (> then <): clean == 'sort'");

    /* Append + input, no spaces: "find x<in>>log". */
    has = run_redir2("find x<in>>log", clean, target, &append, in_tgt);
    CHECK(has == (CMD_REDIR_IN | CMD_REDIR_OUT), "combined (<...>>): both bits set");
    CHECK_STR_EQ(in_tgt, "in", "combined (<...>>): in_target == in");
    CHECK_STR_EQ(target, "log", "combined (<...>>): out target == log");
    CHECK(append == 1, "combined (<...>>): append == 1 (>> is append)");
    CHECK_STR_EQ(clean, "find x", "combined (<...>>): clean == 'find x'");
}

/* --- PIPE splitting (beads initech-bsy.8) -------------------------------- */
static void test_pipe_split(void)
{
    cmd_pipeline_t pl;

    /* No pipe: one stage == the trimmed line. */
    int n = cmd_pipe_split("dir", &pl);
    CHECK(n == 1, "no-pipe: nstages == 1");
    CHECK(pl.nstages == 1, "no-pipe: struct nstages == 1");
    CHECK_STR_EQ(pl.stage[0], "dir", "no-pipe: stage[0] == 'dir'");

    /* Canonical spaced two-stage: "dir | sort". */
    n = cmd_pipe_split("dir | sort", &pl);
    CHECK(n == 2, "spaced: nstages == 2");
    CHECK_STR_EQ(pl.stage[0], "dir", "spaced: stage[0] == 'dir'");
    CHECK_STR_EQ(pl.stage[1], "sort", "spaced: stage[1] == 'sort'");

    /* No-space form: "dir|sort". */
    n = cmd_pipe_split("dir|sort", &pl);
    CHECK(n == 2, "no-space: nstages == 2");
    CHECK_STR_EQ(pl.stage[0], "dir", "no-space: stage[0] == 'dir'");
    CHECK_STR_EQ(pl.stage[1], "sort", "no-space: stage[1] == 'sort'");

    /* Left-hug: "dir| sort". */
    n = cmd_pipe_split("dir| sort", &pl);
    CHECK(n == 2, "left-hug: nstages == 2");
    CHECK_STR_EQ(pl.stage[0], "dir", "left-hug: stage[0] == 'dir'");
    CHECK_STR_EQ(pl.stage[1], "sort", "left-hug: stage[1] == 'sort'");

    /* Right-hug: "dir |sort". */
    n = cmd_pipe_split("dir |sort", &pl);
    CHECK(n == 2, "right-hug: nstages == 2");
    CHECK_STR_EQ(pl.stage[0], "dir", "right-hug: stage[0] == 'dir'");
    CHECK_STR_EQ(pl.stage[1], "sort", "right-hug: stage[1] == 'sort'");

    /* Three stages: "type x | find y | sort". */
    n = cmd_pipe_split("type x | find y | sort", &pl);
    CHECK(n == 3, "three: nstages == 3");
    CHECK_STR_EQ(pl.stage[0], "type x", "three: stage[0] == 'type x'");
    CHECK_STR_EQ(pl.stage[1], "find y", "three: stage[1] == 'find y'");
    CHECK_STR_EQ(pl.stage[2], "sort", "three: stage[2] == 'sort'");

    /* DOS 3.30 review: FIND receives the quoted operands as one command. */
    const char *quoted = "FIND \"x|echo y>KEEP.TXT \" DATA";
    n = cmd_pipe_split(quoted, &pl);
    CHECK(n == 1, "a pipe inside the FIND operand does not start a stage");
    CHECK_STR_EQ(pl.stage[0], quoted, "FIND retains the whole reviewed operand");
    char clean[128], target[128];
    int append = 0;
    CHECK(run_redir(pl.stage[0], clean, target, &append) == 0,
          "the quoted operator cannot redirect stdout to KEEP.TXT");
    CHECK_STR_EQ(clean, quoted, "the reviewed FIND command reaches dispatch intact");

    n = cmd_pipe_split("FIND \"x|y\" DATA | SORT", &pl);
    CHECK(n == 2, "a pipe after the closing quote starts the next stage");
    CHECK_STR_EQ(pl.stage[0], "FIND \"x|y\" DATA", "FIND keeps its quoted pipe");
    CHECK_STR_EQ(pl.stage[1], "SORT", "the real pipe still dispatches SORT");

    /* Leading/trailing whitespace trimmed on the outer line + per stage. */
    n = cmd_pipe_split("  dir  |  sort  ", &pl);
    CHECK(n == 2, "outer-ws: nstages == 2");
    CHECK_STR_EQ(pl.stage[0], "dir", "outer-ws: stage[0] trimmed to 'dir'");
    CHECK_STR_EQ(pl.stage[1], "sort", "outer-ws: stage[1] trimmed to 'sort'");

    /* Multi-arg command preserved inside a stage. */
    n = cmd_pipe_split("type a.txt b.txt | sort", &pl);
    CHECK(n == 2, "multi-arg: nstages == 2");
    CHECK_STR_EQ(pl.stage[0], "type a.txt b.txt",
                 "multi-arg: stage[0] keeps BOTH args");
    CHECK_STR_EQ(pl.stage[1], "sort", "multi-arg: stage[1] == 'sort'");

    /* The splitter leaves each stage's OWN redirects INTACT (cmd_redir_parse
     * peels them per stage later): "sort < in | more > out". */
    n = cmd_pipe_split("sort < in | more > out", &pl);
    CHECK(n == 2, "redir-in-stage: nstages == 2");
    CHECK_STR_EQ(pl.stage[0], "sort < in",
                 "redir-in-stage: stage[0] keeps its '< in'");
    CHECK_STR_EQ(pl.stage[1], "more > out",
                 "redir-in-stage: stage[1] keeps its '> out'");
}

/* --- PIPE edge cases ----------------------------------------------------- */
static void test_pipe_edges(void)
{
    cmd_pipeline_t pl;

    /* Empty line -> one empty stage (dispatch runs it as a no-op). */
    int n = cmd_pipe_split("", &pl);
    CHECK(n == 1, "empty: nstages == 1");
    CHECK_STR_EQ(pl.stage[0], "", "empty: stage[0] == ''");

    /* NULL line must not crash and yields one empty stage. */
    n = cmd_pipe_split(0, &pl);
    CHECK(n == 1, "NULL: nstages == 1");
    CHECK_STR_EQ(pl.stage[0], "", "NULL: stage[0] == ''");

    /* Trailing pipe: "dir |" -> stage[1] empty (degenerate consumer). */
    n = cmd_pipe_split("dir |", &pl);
    CHECK(n == 2, "trailing-pipe: nstages == 2");
    CHECK_STR_EQ(pl.stage[0], "dir", "trailing-pipe: stage[0] == 'dir'");
    CHECK_STR_EQ(pl.stage[1], "", "trailing-pipe: stage[1] == '' (empty)");

    /* Leading pipe: "| sort" -> stage[0] empty (degenerate producer). */
    n = cmd_pipe_split("| sort", &pl);
    CHECK(n == 2, "leading-pipe: nstages == 2");
    CHECK_STR_EQ(pl.stage[0], "", "leading-pipe: stage[0] == '' (empty)");
    CHECK_STR_EQ(pl.stage[1], "sort", "leading-pipe: stage[1] == 'sort'");

    /* Double pipe: "a || b" -> three stages with an empty middle. */
    n = cmd_pipe_split("a || b", &pl);
    CHECK(n == 3, "double-pipe: nstages == 3");
    CHECK_STR_EQ(pl.stage[0], "a", "double-pipe: stage[0] == 'a'");
    CHECK_STR_EQ(pl.stage[1], "", "double-pipe: stage[1] == '' (empty middle)");
    CHECK_STR_EQ(pl.stage[2], "b", "double-pipe: stage[2] == 'b'");
}

/* --- PIPE bounds (the repository contract: never overflow, always ASCIIZ) ----------------- */
static void test_pipe_bounds(void)
{
    cmd_pipeline_t pl;
    int i;

    /* A long, many-stage line: every produced stage must be NUL-terminated
     * within CMD_LINE_MAX and the count clamped to CMD_PIPE_MAX_STAGES. */
    const char *line =
        "aaaa | bbbb | cccc | dddd | eeee | ffff | gggg | hhhh | iiii | jjjj";
    int n = cmd_pipe_split(line, &pl);
    CHECK(n >= 1 && n <= CMD_PIPE_MAX_STAGES,
          "bounds: nstages within [1, CMD_PIPE_MAX_STAGES]");
    CHECK(n == CMD_PIPE_MAX_STAGES,
          "bounds: 10 pipes clamp to CMD_PIPE_MAX_STAGES stages");
    for (i = 0; i < n; i++) {
        CHECK(memchr(pl.stage[i], '\0', CMD_LINE_MAX) != 0,
              "bounds: each stage NUL-terminated within CMD_LINE_MAX");
    }
    /* The final stage folds the remainder verbatim (embedded '|' preserved),
     * so no byte is lost when the stage cap is exceeded. */
    CHECK(strchr(pl.stage[CMD_PIPE_MAX_STAGES - 1], '|') != 0,
          "bounds: overflow remainder (incl '|') folded into the last stage");
}

int main(void)
{
    test_captured_spaces();
    test_no_redirect();
    test_truncate();
    test_append();
    test_repeated_output();
    test_edges();
    test_bounds();
    test_input();
    test_combined();
    test_pipe_split();
    test_pipe_edges();
    test_pipe_bounds();
    return TEST_SUMMARY("test_redir_parse");
}
