/* initech-apit0 / initech-obuvu: a failed data read under the resident
 * shell, against genuine DOS 3.30 (tests/fixtures/critical33). The screen
 * names the cause and drive and offers Ignore; I reports the read done; A
 * returns to the permanent shell instead of terminating it. A failed data
 * write names its cause and offers Ignore too (initech-q61nl, initech-y70np).
 * The expected text is read from the capture files, not from the catalogue. */
#include <stdio.h>
#include <string.h>
#include "ata.h"
#include "int21.h"
#include "psp.h"
#include "sft.h"
#include "test_assert.h"
TEST_HARNESS();

static char screen[512], want[512];
static unsigned used, exits;
static const char *keys;
static void capture(char c) { if (used + 1 < sizeof screen) screen[used++] = c; screen[used] = 0; }
static int next_key(void) { return *keys ? *keys++ : 'f'; }
static void on_exit_hook(uint8_t code) { (void)code; exits++; }
static int any_drive(unsigned d) { (void)d; return 1; }
static int dead_read(void *ctx, uint32_t lba, uint32_t n, void *buf)
{ (void)ctx; (void)lba; (void)n; (void)buf; return ATA_ERR_DEVICE; }
static int dead_write(void *ctx, uint32_t lba, uint32_t n, const void *buf)
{ (void)ctx; (void)lba; (void)n; (void)buf; return ATA_ERR_DEVICE; }
static int data_area(const blockdev_t *dev, uint32_t lba, uint32_t n)
{ (void)dev; return lba >= 100u && n; }

/* Lines [first, last] of a capture, CRLF kept. */
static void lines(const char *dir, const char *file, int first, int last)
{
    char path[256], line[256];
    snprintf(path, sizeof path, "%s/%s", dir, file);
    FILE *f = fopen(path, "rb");
    want[0] = 0;
    for (int n = 1; f && fgets(line, sizeof line, f); n++)
        if (n >= first && n <= last) strcat(want, line);
    if (f) fclose(f);
}

static int read_once(crit_blockdev_t *cb, uint32_t lba, const char *k)
{
    uint8_t buf[512];
    used = 0; screen[0] = 0; keys = k;
    return cb->dev.read_sectors(cb->dev.ctx, lba, 1, buf);
}

static int write_once(crit_blockdev_t *cb, uint32_t lba, const char *k)
{
    static const uint8_t buf[512];
    used = 0; screen[0] = 0; keys = k;
    return cb->dev.write_sectors(cb->dev.ctx, lba, 1, buf);
}

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    static psp_t shell;
    psp_params_t params = {0};
    params.alloc_end_linear = 0x70000u;
    if (psp_build(&shell, &params)) return 2;
    sft_init();
    int21_set_psp(&shell);
    int21_set_sink(capture);
    int21_set_conin(next_key, NULL);
    int21_set_exit(on_exit_hook);
    int21_set_drive_selector(any_drive);
    int_frame_t f = {0};
    f.eax = 0x0e00; f.edx = 2;               /* the failing I/O drive is C: */
    int21_dispatch(&f);
    blockdev_t inner = { .read_sectors = dead_read, .write_sectors = dead_write };
    crit_blockdev_t cb;
    crit_blockdev_init(&cb, &inner);
    crit_blockdev_set_hook(int21_run_critical_error);
    crit_blockdev_set_data_area(data_area);
    int21_break_recovery_t scope = { (struct psp *)&shell, 0 };
    int21_set_break_recovery(&scope);

    int rc = read_once(&cb, 200, "i");
    lines(argv[1], "ignore.txt", 1, 2);
    CHECK(!strcmp(screen, want), "a data read names the cause and drive and offers Ignore");
    CHECK(rc == 0, "I reports the failed data read as done");

    /* Nothing keeps the ignored sector: a later operation reads it again and
     * asks again (initech-30fcy; TYPE's one prompt comes from its whole-
     * sector reads, dos test-type-critical). Unanswered keys are F. */
    rc = read_once(&cb, 200, "");
    lines(argv[1], "fail.txt", 1, 2);
    CHECK(!strcmp(screen, want) && rc != 0,
          "a later read of an ignored sector asks again");

    rc = read_once(&cb, 200, "a");
    lines(argv[1], "abort.txt", 2, 3);
    CHECK(!strcmp(screen, want), "A is echoed and ends the line as DOS 3.30 does");
    CHECK(rc != 0 && !exits, "A under the resident shell does not terminate its PSP");
    CHECK(scope.interrupted, "A unwinds the resident command like ^C");
    scope.interrupted = 0;

    rc = read_once(&cb, 5, "i");
    CHECK(rc != 0 && !strstr(screen, "Ignore"),
          "outside the data area Ignore is neither offered nor accepted");

    /* Writes: COPY to a destination whose first sector fails every write
     * (critical33/write-fail.txt, write-ignore.txt, lines 2-3). */
    rc = write_once(&cb, 200, "f");
    lines(argv[1], "write-fail.txt", 2, 3);
    CHECK(!strcmp(screen, want) && rc != 0,
          "a data write names the cause and drive, offers Ignore, and F fails it");
    rc = write_once(&cb, 200, "i");
    lines(argv[1], "write-ignore.txt", 2, 3);
    CHECK(!strcmp(screen, want) && rc == 0, "I reports the failed data write as done");
    rc = write_once(&cb, 5, "i");
    CHECK(rc != 0 && !strstr(screen, "Ignore"),
          "outside the data area a write offers no Ignore either");
    return TEST_SUMMARY("critical33");
}
