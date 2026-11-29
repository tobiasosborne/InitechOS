/* initech-loy1q: AH=40h with the clock bound. The last write of the call
 * fails once (before it reaches the disk). A reported failure must leave
 * the old named bytes; a reported success must carry the new bytes and the
 * clock's stamp. The gate reads the outcome back with mtools. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "int21.h"
#include "fileio_fat.h"
#include "blockdev_file.h"
#include "psp.h"
#include "sft.h"

static blockdev_file_t disk;
static unsigned writes, fail_at;
static int write_fault(void *ctx, uint32_t l, uint32_t n, const void *p)
{
    if (++writes == fail_at) return -1;
    return disk.dev.write_sectors(ctx, l, n, p);
}
static int clock_get(uint16_t *y, uint8_t *mo, uint8_t *d, uint8_t *h,
                     uint8_t *mi, uint8_t *s, uint8_t *dow)
{
    *y = 1992; *mo = 3; *d = 2; *h = 9; *mi = 30; *s = 0; *dow = 1;
    return 1;
}
static int_frame_t dos(unsigned ax, unsigned bx, unsigned cx, const void *p)
{
    int_frame_t f = {0};
    f.eax = ax; f.ebx = bx; f.ecx = cx; f.edx = (uint32_t)(uintptr_t)p;
    int21_dispatch(&f);
    return f;
}
static unsigned count_writes(const char *path)
{
    static const char more[] = "appended bytes\r\n";
    int_frame_t f = dos(0x3d02, 0, 0, path);
    unsigned h = f.eax & 0xffff;
    (void)dos(0x4202, h, 0, 0);
    unsigned before = writes;
    f = dos(0x4000, h, sizeof more - 1, more);
    unsigned used = writes - before;
    (void)dos(0x3e00, h, 0, 0);
    printf("write=%s\n", (f.eflags & 1) ? "error" : "ok");
    return used;
}
int main(int argc, char **argv)
{
    static char path[] = "KEEP.TXT";
    static uint8_t sector[512];
    if (argc != 3 || blockdev_file_open_rw(&disk, argv[1])) return 2;
    blockdev_t dev = disk.dev;
    dev.write_sectors = write_fault;
    fat12_volume_t vol;
    if (fat12_mount(&vol, &dev, sector) || fileio_fat_bind(&vol)) return 2;
    psp_t p; psp_params_t params = {0}; params.alloc_end_linear = 0x80000;
    if (psp_build(&p, &params)) return 2;
    sft_init(); int21_set_psp(&p);
    int21_set_clock(clock_get, 0);
    if (!strcmp(argv[2], "count")) {
        printf("writes=%u\n", count_writes(path));
    } else {
        fail_at = (unsigned)atoi(argv[2]);
        writes = 0;
        (void)count_writes(path);
    }
    blockdev_file_close(&disk);
    return 0;
}
