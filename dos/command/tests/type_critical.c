/* initech-6qwaz / initech-30fcy: TYPE of a file whose first data sector
 * fails every read, through the real command.c TYPE, INT 21h and FAT
 * path. Genuine DOS 3.30 asks Abort, Retry, Ignore, Fail? once for the
 * TYPE (kernel/tests/fixtures/critical33/ignore.txt). Nothing keeps the
 * ignored sector after the TYPE, so a later TYPE reads it and asks again.
 * The dead device raises the production INT 24h path, as the kernel's
 * critical-error wrapper does for a failed data-area read. After F, DOS
 * 3.30 reads again and asks again (initech-ty4pp). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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

int main(int argc, char **argv)
{
    if (argc != 4) return 2;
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
    blockdev_t dev = { bf.dev.ctx, dead_read, bf.dev.write_sectors };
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
    blockdev_file_close(&bf);
    if (!fails) puts("GREEN type-critical: one prompt per TYPE, as DOS 3.30; a later TYPE asks again; F asks again");
    printf("INITECH_CHECKS 4 failures=%d\n", fails);
    return fails ? 1 : 0;
}
