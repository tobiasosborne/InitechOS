/* Numeric prompt defaults and address-like range names, replayed from the
 * real R2.2 key files in fixtures/prompt-defaults.
 *
 * WHERE THE EXPECTED VALUES COME FROM (CLAUDE.md, The constitution -- never
 * from face_a.c): the R2.2 frames named by each `shot` line, transcribed in
 * fixtures/prompt-defaults/README.md (prompt text, default and mode), and
 * the T1.WK1 that real R2.2 saved, which tests/run.sh compares with ours
 * through the independent oracles/worksheet_records.py --window reader.
 *
 * usage: test_i123_prompts <empty-scratch-dir> <T1 input.steps>
 */
#define main i123_quit_oracle_main
#include "test_i123_quit.c"
#undef main

static const char *m_steps;

/* The panel at each shot: line 2 holds the prompt and its default, line 1
 * the mode indicator. Shots without an entry are not graded here. */
static const struct { const char *shot, *prompt, *mode; } SHOTS[] = {
    { "t_wcs",  "Enter column width (1..240): 9",           "POINT" },
    { "t_wgc",  "Enter global column width (1..240): 9",    "POINT" },
    { "t_wgfc", "Enter number of decimal places (0..15): 2", "EDIT" },
    { "t_rff",  "Enter number of decimal places (0..15): 2", "EDIT" },
    { "t_iter", "Enter iteration count (1..50): 1",          "EDIT" },
    { "t_q1",   0,                                           "READY" },
};

static void shot(const char *name)
{
    for (unsigned i = 0; i < sizeof SHOTS / sizeof SHOTS[0]; i++) {
        if (strcmp(SHOTS[i].shot, name)) continue;
        if (SHOTS[i].prompt)
            CHECK(line_has(1, SHOTS[i].prompt), name, "prompt shows the R2.2 default");
        CHECK(line_has(0, SHOTS[i].mode), name, "mode indicator as in the R2.2 frame");
    }
}

/* Replay a captured steps file: type, Return, Escape and shot only. */
static void replay(void)
{
    FILE *f = fopen(m_steps, "r");
    char line[256];
    if (!f) { CHECK(0, "STEPS", "steps file opens"); return; }
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "type ", 5)) tks(line + 5);
        else if (!strcmp(line, "key Return")) tk('\r');
        else if (!strcmp(line, "key Escape")) tk(27);
        else if (!strncmp(line, "shot ", 5)) shot(line + 5);
        else if (strncmp(line, "sleep ", 6) && line[0]) {
            CHECK(0, "STEPS", "unknown step in the capture");
            break;
        }
    }
    fclose(f);
}

static void t1(void)
{
    replay();
    CHECK(m_exit_calls == 1 && m_alerts == 0, "T1", "/qy after the save ends at once");
}

int main(int argc, char **argv)
{
    if (argc != 3) return 2;
    m_dir = argv[1];
    g_ctr = mmap(0, 2 * sizeof(int), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (g_ctr == MAP_FAILED) return 2;
    g_ctr[0] = g_ctr[1] = 0;
    m_steps = argv[2]; launch("T1 prompt defaults and the name Q1", t1);
    printf("Initech 123 prompts: %d checks, %d failures\n", g_ctr[0], g_ctr[1]);
    return g_ctr[1] ? 1 : 0;
}
