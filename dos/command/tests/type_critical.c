/* initech-6qwaz / initech-30fcy: TYPE of a file whose first data sector
 * fails every read, through the real command.c TYPE, INT 21h and FAT
 * path. Genuine DOS 3.30 asks Abort, Retry, Ignore, Fail? once for the
 * TYPE (kernel/tests/fixtures/critical33/ignore.txt). Nothing keeps the
 * ignored sector after the TYPE, so a later TYPE reads it and asks again.
 * The dead device raises the production INT 24h path, as the kernel's
 * critical-error wrapper does for a failed data-area read. After F, DOS
 * 3.30 reads again and asks again (initech-ty4pp). COPY of the same file
 * asks once too (initech-of76s). The same sector also fails every write:
 * COPY over AUDIT.TXT answered F deletes it (initech-lzism), answered I
 * asks once and copies (initech-2eyfj), and
 * F on AUDIT.TXT in GOOD.TXT+AUDIT.TXT keeps the joined file
 * (initech-ww602). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "blockdev_file.h"
#include "devices.h"
#include "psp.h"
#include "sft.h"
#define COMMAND_FILE_HOST
#include "command.c"
#include "batch.c"

static char screen[16384];
static unsigned used;
static void sink(char c) { if (used + 1 < sizeof screen) screen[used++] = c; screen[used] = 0; }
static const char *keys;
static int key(void) { return *keys ? *keys++ : 'a'; }   /* unanswered: A ends TYPE */
static int any_drive(unsigned d) { (void)d; return 1; }
static blockdev_file_t bf;
static uint32_t dead = 0xffffffffu;      /* set once AUDIT.TXT is found */
static unsigned dead_reads;
static int dead_read(void *ctx, uint32_t lba, uint32_t n, void *buf)
{
    if (lba <= dead && dead < lba + n) {
        dead_reads++;
        return int21_run_critical_error(0, -1, 1) == INT21_CRIT_IGNORE ? 0 : -1;
    }
    return bf.dev.read_sectors(ctx, lba, n, buf);
}

static unsigned dead_writes;
static int dead_write(void *ctx, uint32_t lba, uint32_t n, const void *buf)
{
    if (lba <= dead && dead < lba + n) {
        dead_writes++;
        return int21_run_critical_error(1, -1, 1) == INT21_CRIT_IGNORE ? 0 : -1;
    }
    return bf.dev.write_sectors(ctx, lba, n, buf);
}

static unsigned prompts(void)
{
    unsigned n = 0;
    for (const char *p = screen; (p = strstr(p, "Abort, Retry, Ignore, Fail?")); p++) n++;
    return n;
}

static int type_once(const char *k)
{
    used = 0; screen[0] = 0; dead_reads = 0; keys = k;
    g_shell_break.interrupted = 0;
    builtin_type("AUDIT.TXT");
    return 0;
}

/* The question lines of a screen, in order: the cause and the A/R/I/F
 * line with its echoed answer. DOS 3.30's stale-buffer bytes and the
 * command lines around them are not compared. */
static void questions(const char *text, char *out, size_t cap)
{
    out[0] = 0;
    for (const char *p = text; *p; ) {
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p + 1) : strlen(p);
        if ((!strncmp(p, "General Failure", 15) || !strncmp(p, "Abort, Retry", 12)) &&
            strlen(out) + n < cap)
            strncat(out, p, n);
        p += n;
    }
}

/* COPY's own output goes to the process stdout in this build. */
static char copied[512];
static void copy_args(const char *k, const char *args)
{
    char line[64];
    strcpy(line, args);
    used = 0; screen[0] = 0; dead_reads = 0; dead_writes = 0; keys = k;
    g_shell_break.interrupted = 0;
    fflush(stdout);
    int saved = dup(1);
    FILE *t = tmpfile();
    if (saved < 0 || !t || dup2(fileno(t), 1) < 0) exit(2);
    builtin_copy(line);
    fflush(stdout);
    dup2(saved, 1); close(saved);
    rewind(t);
    size_t n = fread(copied, 1, sizeof copied - 1, t);
    copied[n] = 0;
    fclose(t);
}

static void copy_once(const char *k) { copy_args(k, "AUDIT.TXT OUT.TXT"); }

/* A file's size and last byte through INT 21h; -1 when it cannot be opened. */
static int last_byte;
static long file_size(const char *name)
{
    int h = call_host(0x3d00, 0, 0, (uintptr_t)name, 0);
    if (h < 0) return -1;
    long total = 0;
    last_byte = -1;
    for (int r; (r = call_host(0x3f00, (unsigned)h, 512, (uintptr_t)bounce, 0)) > 0; ) {
        total += r;
        last_byte = ((unsigned char *)bounce)[r - 1];
    }
    (void)call_host(0x3e00, (unsigned)h, 0, 0, 0);
    return total;
}
static long out_size(void) { return file_size("OUT.TXT"); }

/* The size DIR gives `name` (8-character name, then the extension) in a
 * capture; -1 when the listing has no such line. */
static long dir_size(const char *text, const char *name)
{
    const char *p = strstr(text, name);
    return p ? strtol(p + strlen(name), NULL, 10) : -1;
}

/* The line of a capture that starts with `lead` after blanks, CRLF kept. */
static void capture_line(const char *text, const char *lead, char *out, size_t cap)
{
    out[0] = 0;
    for (const char *p = text; *p; ) {
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p + 1) : strlen(p);
        const char *q = p;
        while (*q == ' ') q++;
        if (!strncmp(q, lead, strlen(lead)) && n < cap) { memcpy(out, p, n); out[n] = 0; return; }
        p += n;
    }
}

static void slurp(const char *path, char *out, size_t cap)
{
    char line[128];
    FILE *f = fopen(path, "rb");
    if (!f) exit(2);
    out[0] = 0;
    while (fgets(line, sizeof line, f) && strlen(out) + strlen(line) < cap) strcat(out, line);
    fclose(f);
}

int main(int argc, char **argv)
{
    if (argc != 9) return 2;
    char want[256] = "", line[128], fff[1024] = "", asked[1024], wanted[1024];
    FILE *cap = fopen(argv[2], "rb");
    if (!cap) return 2;
    for (int n = 1; n <= 2 && fgets(line, sizeof line, cap); n++) strcat(want, line);
    fclose(cap);
    if (!(cap = fopen(argv[3], "rb"))) return 2;
    while (fgets(line, sizeof line, cap) && strlen(fff) + strlen(line) < sizeof fff) strcat(fff, line);
    fclose(cap);
    questions(fff, wanted, sizeof wanted);
    static fat12_volume_t vol;
    static unsigned char sector[512];
    if (blockdev_file_open_rw(&bf, argv[1])) return 2;
    blockdev_t dev = { bf.dev.ctx, dead_read, dead_write };
    if (fat12_mount(&vol, &dev, sector) || fileio_fat_bind(&vol)) return 2;
    dir_entry_t e;
    if (fat12_find(&vol, sector, "AUDIT.TXT", &e) || e.file_size != 1235u) return 2;
    dead = vol.base_lba + vol.first_data_sector +
           (uint32_t)(e.start_cluster - 2u) * vol.bpb.sectors_per_cluster;
    static psp_t psp;
    psp_params_t params = {0};
    params.alloc_end_linear = 0x80000;
    psp_build(&psp, &params); sft_init(); int21_set_psp(&psp); int21_set_sink(sink);
    int21_set_conin(key, NULL);
    devices_init(); int21_set_devices(devices_head(), NULL);
    int21_set_drive_selector(any_drive);
    g_shell_break.owner = (struct psp *)&psp;    /* A unwinds TYPE, as in the shell */
    int21_set_break_recovery(&g_shell_break);
    (void)call_host(0x0e00, 0, 0, 2, 0);     /* the capture's drive is C: */
    (void)g_out; (void)g_shell_dta;
    int fails = 0;
    type_once("i");
    if (strncmp(screen, want, strlen(want)) || prompts() != 1 || dead_reads != 1) {
        printf("FAIL type-critical: one TYPE asked %u times over %u reads of the ignored sector, against the capture's one\n",
               prompts(), dead_reads);
        fails++;
    }
    type_once("i");
    if (strncmp(screen, want, strlen(want)) || prompts() != 1) {
        printf("FAIL type-critical: a later TYPE did not read the failing sector and ask again (%u prompts)\n", prompts());
        fails++;
    }
    /* initech-ty4pp: F reads again and asks again; A ends the TYPE
     * (critical33/fail-fail-abort.txt). */
    type_once("ffa");
    questions(screen, asked, sizeof asked);
    if (strcmp(asked, wanted) || strstr(screen, "Bad command")) {
        printf("FAIL type-critical: F, F, A gave\n%s\nwhere DOS 3.30 asks\n%s\n", screen, wanted);
        fails++;
    }
    /* The read answered F fails with AX=5, and AH=59h names Fail on
     * INT 24h: 53h, class 0Dh, action 04h, locus 01h (critical33/probe.txt). */
    int h = call_host(0x3d00, 0, 0, (uintptr_t)"AUDIT.TXT", 0);
    keys = "f";
    int r = call_host(0x3f00, (unsigned)h, 512, (uintptr_t)bounce, 0);
    int_frame_t x = {0};
    x.eax = 0x5900; x.eflags = 0x202;
    int21_dispatch(&x);
    (void)call_host(0x3e00, (unsigned)h, 0, 0, 0);
    if (h < 0 || r != -5 || (x.eax & 0xffff) != 0x53 || (x.ebx & 0xffff) != 0x0d04 ||
        (x.ecx & 0xffff) != 0x0100) {
        printf("FAIL type-critical: a read answered F returned %d, AH=59h AX=%04X BX=%04X CX=%04X;"
               " DOS 3.30 returns -5 and 0053 0D04 0100\n", r, (unsigned)(x.eax & 0xffff),
               (unsigned)(x.ebx & 0xffff), (unsigned)(x.ecx & 0xffff));
        fails++;
    }
    /* initech-of76s: COPY asks once for the failing sector; I copies the
     * file, F copies nothing and leaves no target (critical33/copy-*.txt). */
    char text[1024], line1[128], wantq[1024];
    slurp(argv[4], text, sizeof text);
    questions(text, wantq, sizeof wantq);
    capture_line(text, "1 File(s) copied", line1, sizeof line1);
    copy_once("i");
    questions(screen, asked, sizeof asked);
    long size = out_size();
    if (strcmp(asked, wantq) || dead_reads != 1 || !line1[0] || !strstr(copied, line1) || size != 1235) {
        printf("FAIL copy-critical: I gave %u reads of the failing sector and\n%s%sOUT.TXT %ld bytes;"
               " DOS 3.30 asks\n%s%s1235 bytes\n", dead_reads, screen, copied, size, wantq, line1);
        fails++;
    }
    (void)call_host(0x4100, 0, 0, (uintptr_t)"OUT.TXT", 0);
    slurp(argv[5], text, sizeof text);
    questions(text, wantq, sizeof wantq);
    capture_line(text, "0 File(s) copied", line1, sizeof line1);
    copy_once("f");
    questions(screen, asked, sizeof asked);
    size = out_size();
    if (strcmp(asked, wantq) || !line1[0] || strcmp(copied, line1) || size != -1) {
        printf("FAIL copy-critical: F gave\n%s%sOUT.TXT %ld bytes; DOS 3.30 asks\n%s%sand leaves no OUT.TXT\n",
               screen, copied, size, wantq, line1);
        fails++;
    }
    (void)call_host(0x4100, 0, 0, (uintptr_t)"OUT.TXT", 0);
    /* initech-ww602: F on the second source of a + concatenation keeps the
     * joined file: GOOD.TXT and a Ctrl-Z, counted (concat-fail.txt). */
    slurp(argv[7], text, sizeof text);
    questions(text, wantq, sizeof wantq);
    capture_line(text, "1 File(s) copied", line1, sizeof line1);
    long want_size = dir_size(text, "OUT      TXT");
    copy_args("f", "GOOD.TXT+AUDIT.TXT OUT.TXT");
    questions(screen, asked, sizeof asked);
    size = out_size();
    if (strcmp(asked, wantq) || !line1[0] || !strstr(copied, line1) || want_size != 601 ||
        size != want_size || last_byte != 26) {
        printf("FAIL concat-critical: F on the second source gave\n%s%sOUT.TXT %ld bytes, last %d;"
               " DOS 3.30 asks\n%s%s%ld bytes ending in Ctrl-Z\n", screen, copied, size,
               last_byte, wantq, line1, want_size);
        fails++;
    }
    (void)call_host(0x4100, 0, 0, (uintptr_t)"OUT.TXT", 0);
    /* initech-2eyfj: the same destination write answered I. DOS 3.30 asks
     * once, counts 1 and keeps the 600-byte AUDIT.TXT (write-ignore.txt);
     * a fresh cluster's sector is written once, not cleared and then
     * written again. */
    slurp(argv[8], text, sizeof text);
    questions(text, wantq, sizeof wantq);
    capture_line(text, "1 File(s) copied", line1, sizeof line1);
    copy_args("i", "GOOD.TXT AUDIT.TXT");
    questions(screen, asked, sizeof asked);
    /* The ignored sector still fails reads: take the size DIR would show. */
    size = fat12_find(&vol, sector, "AUDIT.TXT", &e) ? -1 : (long)e.file_size;
    if (strcmp(asked, wantq) || !line1[0] || strcmp(copied, line1) || dead_writes != 1 ||
        dir_size(text, "AUDIT    TXT") != 600 || size != 600) {
        printf("FAIL write-ignore: I on the destination write gave %u writes of the failing sector and\n%s%sAUDIT.TXT %ld bytes;"
               " DOS 3.30 asks\n%s%sand keeps 600 bytes\n", dead_writes, screen, copied, size, wantq, line1);
        fails++;
    }
    /* initech-lzism: a destination write answered F; DOS 3.30 asks with
     * the writing cause, counts 0 and deletes the destination (write-fail.txt). */
    slurp(argv[6], text, sizeof text);
    questions(text, wantq, sizeof wantq);
    capture_line(text, "0 File(s) copied", line1, sizeof line1);
    copy_args("f", "GOOD.TXT AUDIT.TXT");
    questions(screen, asked, sizeof asked);
    size = file_size("AUDIT.TXT");
    if (strcmp(asked, wantq) || !line1[0] || strcmp(copied, line1) || dead_writes != 1 ||
        dir_size(text, "AUDIT    TXT") != -1 || size != -1) {
        printf("FAIL write-critical: F on the destination write gave\n%s%sAUDIT.TXT %ld bytes;"
               " DOS 3.30 asks\n%s%sand deletes AUDIT.TXT\n", screen, copied, size, wantq, line1);
        fails++;
    }
    blockdev_file_close(&bf);
    if (!fails) puts("GREEN type-critical: one prompt per TYPE and per COPY, as DOS 3.30; a later TYPE asks again; F asks again in TYPE and ends COPY; failed writes and concatenations as DOS 3.30");
    printf("INITECH_CHECKS 9 failures=%d\n", fails);
    return fails ? 1 : 0;
}
