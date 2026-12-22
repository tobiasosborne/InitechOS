/* ibase_replay -- replay a dot-prompt session of the InitechBase books
 * through the shipped dot-prompt loop (apps/initechbase/ibase_main.c,
 * ibase_repl, every module registered as INITBASE.EXE registers them) over
 * the host PAL, and print the screen the session leaves.
 *
 * Usage: ibase_replay [-k] <dir> <file.dot>
 * With -k the tool prints, instead of the transcript, the numbers of the
 * lines of <file.dot> that the session read as single keys, one per line.
 *
 * The lines of <file.dot> are the typed lines, read after chdir(<dir>), a
 * fresh copy of the Sample Programs and Utilities diskette
 * (tools/ibase_sample_disk.c), the working disk in drive A. A line read by
 * ACCEPT or INPUT is the next line of the file. A key read on its own (WAIT,
 * the help and Cancel, Ignore, or Suspend questions after an error) is the
 * next line of the file, which holds that one character, or nothing for
 * Enter; ibase-replay.sh types such a line without Enter (-k names them). The console is
 * attached, as at the InitechDOS prompt, so an error is shown as
 * INITBASE.EXE shows it; COMSPEC is C:\COMMAND.COM, as on the installed
 * system. The date is 03/01/92, the edition date. DIR and DISPLAY FILES see
 * <dir> as the diskette ibase-replay.sh makes of it: the files in the order of
 * their names on a 1.44 MB volume.
 *
 * The host PAL writes a byte stream; the shipped console of INITBASE.EXE
 * (apps/initechbase/pal/pal_dos.c over core/screen.c) lays it out on an
 * 80-column screen, and this tool does the same on a screen with no top:
 *   - a typed line is echoed as typed; Enter at the dot prompt and after an
 *     ACCEPT, INPUT or file-name answer returns the cursor to column 0 only
 *     (ibase_main.c repl_command_line, cmd/workarea.c wa_key_line);
 *   - every dot prompt after the first starts a new line
 *     (ibase_screen_prompt, "only this prompt scrolls");
 *   - CR returns to column 0, LF starts a new line, BS moves back, and
 *     column 80 wraps (ibase_screen_write).
 * A line the console wrapped at column 80 is printed whole, as it was
 * written. The transcript runs from the first dot prompt to the line of the last
 * prompt, which is not printed; trailing blanks and trailing blank lines are
 * left out, as on the screen. A session that ends with QUIT is kept whole.
 * Any other control byte cannot be printed in a transcript and is an error.
 *
 * manuals/tests/ibase-screens.sh checks each transcript against the screen
 * INITBASE.EXE leaves on the shipped image (manuals/screens/ibase-replay.sh). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include "ibase/interp.h"
#include "ibase/pal.h"
struct pal_host_cfg { uint8_t yy, mm, dd; uint32_t heap_size; };
ibase_pal_t *pal_host_make(struct pal_host_cfg);
void pal_host_free(ibase_pal_t *);
int ibase_repl(ibase_pal_t *, xb_interp *);

enum { COLS = 80 };
static char (*g_rows)[COLS];
static char *g_wrapped;             /* the row ran past column 80 into the next */
static size_t g_nrows, g_cap, g_row, g_col;
static size_t g_start, g_last;      /* first prompt's row; last prompt's row before it scrolled */
static int g_prompts, g_bad;
static FILE *g_in;
static int g_eof;
static const char *g_file;
static unsigned g_lineno, g_keys[256], g_nkeys;

static void ensure(size_t row)
{
    while (row >= g_cap) {
        g_cap = g_cap ? g_cap * 2 : 256;
        g_rows = realloc(g_rows, g_cap * COLS);
        g_wrapped = realloc(g_wrapped, g_cap);
        if (!g_rows || !g_wrapped) _Exit(2);
    }
    while (g_nrows <= row) { g_wrapped[g_nrows] = 0; memset(g_rows[g_nrows++], ' ', COLS); }
}
static void next_row(void) { g_col = 0; ensure(++g_row); }

static void out(ibase_pal_t *p, const char *s, uint32_t n)
{
    (void)p;
    ensure(g_row);
    for (uint32_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '\n') next_row();
        else if (c == '\r') g_col = 0;
        else if (c == '\b') {
            if (g_col) g_col--;
            else if (g_row) { g_row--; g_col = COLS - 1; }
        } else {
            if (c < 32 || c > 126) {
                if (!g_bad) fprintf(stderr, "ibase_replay: %s: byte %u cannot be printed\n", g_file, c);
                g_bad = 1;
                continue;
            }
            g_rows[g_row][g_col++] = (char)c;
            if (g_col == COLS) { g_wrapped[g_row] = 1; next_row(); }
        }
    }
}

static void prompt(ibase_pal_t *p, int scoreboard, int cleared)
{
    (void)p; (void)scoreboard; (void)cleared;
    ensure(g_row);
    if (g_prompts++ == 0) { g_start = g_row; g_last = g_row; return; }
    g_last = g_row;
    next_row();
}

static int32_t read_line(ibase_pal_t *p, char *buf, uint32_t cap, const char *enter)
{
    if (cap == 0 || !fgets(buf, (int)cap, g_in)) { g_eof = 1; return -1; }
    g_lineno++;
    size_t n = strcspn(buf, "\n");
    if (buf[n] != '\n' && !feof(g_in)) {
        fprintf(stderr, "ibase_replay: typed line longer than %u bytes\n", cap - 1);
        _Exit(1);
    }
    buf[n] = 0;
    out(p, buf, (uint32_t)n);
    out(p, enter, 1);
    return (int32_t)n;
}
static int32_t command_in(ibase_pal_t *p, char *buf, uint32_t cap)
{
    return read_line(p, buf, cap > 255 ? 255 : cap, "\r");
}
static int32_t line_in(ibase_pal_t *p, char *buf, uint32_t cap)
{
    return read_line(p, buf, cap, "\r");
}
static int console_key(ibase_pal_t *p, int mode)
{
    (void)p;
    return mode == PAL_KEY_QUERY ? PAL_KEY_CONSOLE : PAL_KEY_NONE;
}
static int drive_a(ibase_pal_t *p) { (void)p; return 'A'; }
/* The environment of the installed system: COMMAND.COM on drive C. */
static int32_t env(ibase_pal_t *p, const char *name, char *buf, uint32_t cap)
{
    static const char comspec[] = "C:\\COMMAND.COM";
    (void)p;
    if (!name || !buf) return -(int32_t)PAL_EIO;
    if (strcmp(name, "COMSPEC")) return -(int32_t)PAL_ENOENT;
    if (sizeof comspec > cap) return -(int32_t)PAL_EIO;
    memcpy(buf, comspec, sizeof comspec);
    return (int32_t)(sizeof comspec - 1);
}
static int32_t key_in(ibase_pal_t *p)
{
    char line[256];
    /* A single key (WAIT) is the first byte of the next line. */
    (void)p;
    if (!fgets(line, sizeof line, g_in)) { g_eof = 1; return -1; }
    g_lineno++;
    if (g_nkeys < 256) g_keys[g_nkeys++] = g_lineno;
    line[strcspn(line, "\n")] = 0;
    if (strlen(line) > 1) {
        fprintf(stderr, "ibase_replay: %s: a key is read here, the line holds \"%s\"\n", g_file, line);
        _Exit(1);
    }
    return line[0] ? (unsigned char)line[0] : '\r';
}

/* The diskette: 2847 clusters of 512 bytes, files in name order. */
enum { CLUSTER = 512, CLUSTERS = 2847 };
static int by_name(const struct dirent **a, const struct dirent **b)
{
    return strcmp((*a)->d_name, (*b)->d_name);
}
/* A DOS wild-card pattern against an 8.3 name, part by part. */
static int part(const char *p, const char *pe, const char *n, const char *ne, int width)
{
    char c = 0;
    for (int i = 0; i < width; i++) {
        if (c != '*') c = p < pe ? *p++ : ' ';
        char k = n < ne ? *n++ : ' ';
        if (c != '*' && c != '?' && (c >= 'a' && c <= 'z' ? c - 32 : c) != k) return 0;
    }
    return 1;
}
static int matches(const char *p, const char *n)
{
    const char *pd = strchr(p, '.'), *nd = strchr(n, '.');
    const char *pe = p + strlen(p), *ne = n + strlen(n);
    return part(p, pd ? pd : pe, n, nd ? nd : ne, 8) &&
        part(pd ? pd + 1 : pe, pe, nd ? nd + 1 : ne, ne, 3);
}
static int find(ibase_pal_t *p, const char *pattern, pal_find *f)
{
    static char pat[64];
    static int at;
    struct dirent **e;
    int i, rc = -(int)PAL_ENOENT;
    (void)p;
    if (pattern) {
        if (pattern[0] && pattern[1] == ':') {
            if (pattern[0] != 'A' && pattern[0] != 'a') {
                fprintf(stderr, "ibase_replay: %s: a search of drive %c\n", g_file, pattern[0]);
                _Exit(1);
            }
            pattern += 2;
        }
        snprintf(pat, sizeof pat, "%s", pattern);
        at = 0;
    }
    int n = scandir(".", &e, NULL, by_name);
    if (n < 0) return -(int)PAL_ENOPATH;
    for (i = 0; i < n; i++) {
        struct stat st;
        if (rc && i >= at && e[i]->d_name[0] != '.' && strlen(e[i]->d_name) < sizeof f->name &&
            matches(pat, e[i]->d_name) && !stat(e[i]->d_name, &st)) {
            strcpy(f->name, e[i]->d_name);
            f->size = (uint32_t)st.st_size;
            at = i + 1;
            rc = PAL_OK;
        }
        free(e[i]);
    }
    free(e);
    return rc;
}
static int drivespace(ibase_pal_t *p, int drive, uint32_t *bytes)
{
    struct dirent **e;
    uint32_t used = 0;
    (void)p;
    if (drive && drive != 'A') return -(int)PAL_ENOPATH;
    int n = scandir(".", &e, NULL, by_name);
    if (n < 0) return -(int)PAL_EIO;
    for (int i = 0; i < n; i++) {
        struct stat st;
        if (e[i]->d_name[0] != '.' && !stat(e[i]->d_name, &st))
            used += ((uint32_t)st.st_size + CLUSTER - 1) / CLUSTER;
        free(e[i]);
    }
    free(e);
    *bytes = (CLUSTERS - used) * CLUSTER;
    return PAL_OK;
}

int main(int argc, char **argv)
{
    int keys = argc == 4 && !strcmp(argv[1], "-k");
    if (argc != 3 + keys) { fprintf(stderr, "usage: ibase_replay [-k] <dir> <file.dot>\n"); return 2; }
    g_file = argv[2 + keys];
    if (!(g_in = fopen(g_file, "rb")) || chdir(argv[1 + keys])) return 2;
    ibase_pal_t *p = pal_host_make((struct pal_host_cfg){92, 3, 1, 1048576});
    xb_interp *ip = p ? xb_interp_make(p) : NULL;
    if (!ip) return 2;
    p->conout = out;
    p->conin_line = line_in;
    p->conin_command = command_in;
    p->conin_char = key_in;
    p->prompt = prompt;
    p->program_key = console_key;
    p->curdrive = drive_a;
    p->getenv = env;
    p->find = find;
    p->drivespace = drivespace;
    int rc = ibase_repl(p, ip);
    xb_interp_free(ip);
    pal_host_free(p);
    fclose(g_in);
    if (rc) { fprintf(stderr, "ibase_replay: %s: the dot prompt returned %d\n", g_file, rc); return 1; }
    if (g_bad || !g_prompts) return 1;
    if (keys) {
        for (unsigned i = 0; i < g_nkeys; i++) printf("%u\n", g_keys[i]);
        return 0;
    }
    size_t end = g_eof ? g_last : g_row;
    ensure(end);
    while (end > g_start) {
        size_t k = COLS;
        while (k && g_rows[end][k - 1] == ' ') k--;
        if (k) break;
        end--;
    }
    /* A row the console wrapped is printed with the next as one line, as
     * it was written; the book breaks it at column 80 again. */
    for (size_t r = g_start; r <= end; r++) {
        size_t k = COLS;
        if (g_wrapped[r] && r < end) {
            if (fwrite(g_rows[r], 1, k, stdout) != k) return 2;
            continue;
        }
        while (k && g_rows[r][k - 1] == ' ') k--;
        if (fwrite(g_rows[r], 1, k, stdout) != k || putchar('\n') == EOF) return 2;
    }
    return 0;
}
