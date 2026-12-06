/* initech-qy1b2: Abort on a failed read inside a batch. Genuine DOS 3.30
 * runs T.BAT (TYPE C:\AUDIT.TXT, ECHO AFTER-TYPE) over a dead sector, is
 * answered A, asks no Terminate batch job question and runs the next line
 * (kernel/tests/fixtures/critical33/batch-abort.txt). Here the real batch
 * runner and the real INT 21h, FAT and INT 24h path run the same batch.
 * This build has no built-in commands, so the TYPE line makes the read that
 * TYPE makes, through INT 21h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "blockdev_file.h"
#include "devices.h"
#include "psp.h"
#include "sft.h"
#define COMMAND_BATCH_HOST
#define COMMAND_BATCH_FAT_HOST
#include "command.c"
#include "batch.c"
#include "env.c"

static char screen[16384];
static unsigned used;
static void sink(char c) { if (used + 1 < sizeof screen) screen[used++] = c; screen[used] = 0; }
static const char *keys = "a";
static int key(void) { return *keys ? *keys++ : 'a'; }
static int any_drive(unsigned d) { (void)d; return 1; }
static blockdev_file_t bf;
static uint32_t dead = 0xffffffffu;
static int dead_read(void *ctx, uint32_t lba, uint32_t n, void *buf)
{
    if (lba <= dead && dead < lba + n)
        return int21_run_critical_error(0, -1, 1) == INT21_CRIT_IGNORE ? 0 : -1;
    return bf.dev.read_sectors(ctx, lba, n, buf);
}

static int dispatch_line(const char *s)
{
    if (dispatch_control(s)) return 0;
    if (!strncmp(s, "TYPE ", 5)) {
        static uint8_t chunk[512];
        int h = call_host(0x3d00, 0, 0, (uintptr_t)(s + 5), 0);
        if (h < 0) return 0;
        while (call_host(0x3f00, (unsigned)h, sizeof chunk, (uintptr_t)chunk, 0) > 0 &&
               !g_shell_break.interrupted) { }
        (void)call_host(0x3e00, (unsigned)h, 0, 0, 0);
        return 0;
    }
    cmd_line_t c;
    cmd_parse(s, &c);
    if (c.kind != CMD_ECHO) { fprintf(stderr, "unsupported batch line: %s\n", s); exit(2); }
    dos_puts_raw(c.arg); dos_print("\r\n$");
    return 0;
}

/* The cause and A/R/I/F lines of a transcript, in order. */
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

/* The batch host stops on any console read. The only one this batch can
 * make after the A is the Terminate batch job question. */
static int finished;
static void asked_console(void)
{
    if (finished) return;
    printf("FAIL batch-critical: after A the batch read the console:\n%s\n"
           "DOS 3.30 asks no question and runs ECHO AFTER-TYPE\n", screen);
    puts("INITECH_CHECKS 1 failures=1");
    fflush(stdout);
    _exit(1);
}

int main(int argc, char **argv)
{
    (void)g_out;
    if (argc != 3) return 2;
    char text[2048] = "", line[160], after[160] = "", want[1024], got[1024];
    FILE *f = fopen(argv[2], "rb");
    if (!f) return 2;
    while (fgets(line, sizeof line, f)) {
        if (strlen(text) + strlen(line) < sizeof text) strcat(text, line);
        if (!strcmp(line, "AFTER-TYPE\r\n")) strcpy(after, line);
    }
    fclose(f);
    questions(text, want, sizeof want);
    if (!want[0] || !after[0] || strstr(text, "Terminate batch job")) return 2;
    static fat12_volume_t vol;
    static unsigned char sector[512];
    if (blockdev_file_open_rw(&bf, argv[1])) return 2;
    blockdev_t dev = { bf.dev.ctx, dead_read, bf.dev.write_sectors };
    if (fat12_mount(&vol, &dev, sector) || fileio_fat_bind(&vol)) return 2;
    dir_entry_t e;
    if (fat12_find(&vol, sector, "AUDIT.TXT", &e)) return 2;
    dead = vol.base_lba + vol.first_data_sector +
           (uint32_t)(e.start_cluster - 2u) * vol.bpb.sectors_per_cluster;
    static psp_t psp;
    psp_params_t params = {0};
    params.alloc_end_linear = 0x80000;
    psp_build(&psp, &params); sft_init(); int21_set_psp(&psp); int21_set_sink(sink);
    int21_set_conin(key, NULL);
    devices_init(); int21_set_devices(devices_head(), NULL);
    int21_set_drive_selector(any_drive);
    env_init(&g_master_env);
    g_shell_break.owner = (struct psp *)&psp;    /* the resident shell's scope */
    int21_set_break_recovery(&g_shell_break);
    (void)call_host(0x0e00, 0, 0, 2, 0);         /* the capture's drive is C: */
    atexit(asked_console);
    run_external("T.BAT", "");
    finished = 1;
    blockdev_file_close(&bf);
    questions(screen, got, sizeof got);
    int fails = 0;
    if (strcmp(got, want) || !strstr(screen, after) || g_shell_break.interrupted) {
        printf("FAIL batch-critical: A in T.BAT gave\n%s\nwhere DOS 3.30 asks\n%sand prints %s",
               screen, want, after);
        fails++;
    } else puts("GREEN batch-critical: A ends the TYPE and the batch runs its next line, as DOS 3.30");
    printf("INITECH_CHECKS 1 failures=%d\n", fails);
    return fails ? 1 : 0;
}
