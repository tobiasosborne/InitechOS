/* A program's MKDIR with one FAT write refused, answered Abort or Fail
 * (initech-q5vli). The answer Abort ends the program with the code DOS gives
 * a critical error, but only after MKDIR has taken back what it wrote.
 * mtools made the disk; its bytes before the call are the expectation. The
 * gate compares the whole image and runs fsck.fat on it. */
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include "ata.h"
#include "blockdev_file.h"
#include "fat12.h"
#include "fileio_fat.h"
#include "int21.h"
#include "psp.h"
#include "sft.h"
#include "test_assert.h"
TEST_HARNESS();

static blockdev_file_t disk;
static uint32_t refused;
static unsigned refusals, questions, exits;
static uint8_t exit_code;
static jmp_buf parent;
static char answer;

static int disk_read(void *ctx, uint32_t lba, uint32_t n, void *buf)
{ (void)ctx; return disk.dev.read_sectors(disk.dev.ctx, lba, n, buf); }
static int disk_write(void *ctx, uint32_t lba, uint32_t n, const void *buf)
{
    (void)ctx;
    if (refused >= lba && refused < lba + n) { refusals++; return -4; }
    return disk.dev.write_sectors(disk.dev.ctx, lba, n, buf);
}
static void ignore_text(char c) { (void)c; }
static int key(void) { questions++; return answer; }
/* As in the kernel, the exit hook goes to the parent and does not return. */
static void leave(uint8_t code) { exits++; exit_code = code; longjmp(parent, 1); }
/* As the kernel's hook (startup_disks.c): the undo's writes ask nothing. */
static int critical(int writing, int error, int ignore)
{ return fat12_undoing() ? CRIT_BLOCKDEV_FAIL : int21_run_critical_error(writing, error, ignore); }

int main(int argc, char **argv)
{
    static uint8_t sector[512];
    static fat12_volume_t vol;
    static psp_t program;
    blockdev_t inner = { .read_sectors = disk_read, .write_sectors = disk_write };
    crit_blockdev_t wrapped;
    psp_params_t params = {0};
    int_frame_t f = {0};
    volatile int returned = 0;

    if (argc != 3 || blockdev_file_open_rw(&disk, argv[1])) return 2;
    answer = argv[2][0];
    crit_blockdev_init(&wrapped, &inner);
    if (fat12_mount(&vol, &wrapped.dev, sector) || fileio_fat_bind(&vol)) return 2;
    params.alloc_end_linear = 0x70000u;
    if (psp_build(&program, &params)) return 2;
    sft_init();
    int21_set_psp(&program);
    int21_set_sink(ignore_text);
    int21_set_conin(key, NULL);
    int21_set_exit(leave);
    crit_blockdev_set_hook(critical);
    /* The first sector of FAT 2: FAT 1 has been written by then. */
    refused = vol.bpb.reserved_sectors + vol.bpb.sectors_per_fat;
    f.eax = 0x3900u;
    f.edx = (uint32_t)(uintptr_t)"NEWDIR";
    if (!setjmp(parent)) { int21_dispatch(&f); returned = 1; }
    CHECK(refusals > 0 && questions == 1, "the refused FAT write asks once");
    if (answer == 'a') {
        CHECK(!returned && exits == 1 && exit_code == 0x23,
              "Abort ends the program with the critical-error code");
    } else {
        CHECK(returned && !exits && (f.eflags & 1u) && (f.eax & 0xFFFFu) == 5,
              "Fail returns access denied to the program");
    }
    blockdev_file_close(&disk);
    return TEST_SUMMARY("mkdir-abort");
}
