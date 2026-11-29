/* initech-9vq4r: a metadata write may reach the disk and still report an
 * error. Move NAME from the root into TARGET once with write K of the move
 * failed, either before it reaches the disk (early), after it is persisted
 * (late), or after it is persisted with every later read failing (blind).
 * Prints the move status; the gate reads the outcome back with mtools. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fat12.h"
#include "blockdev_file.h"

static blockdev_file_t disk;
static unsigned writes, fail_at, persist, blind, faulted;

static int write_fault(void *ctx, uint32_t lba, uint32_t n, const void *p)
{
    if (++writes == fail_at) {
        faulted = 1;
        if (persist && disk.dev.write_sectors(ctx, lba, n, p)) return -1;
        return -1;
    }
    return disk.dev.write_sectors(ctx, lba, n, p);
}

static int read_fault(void *ctx, uint32_t lba, uint32_t n, void *p)
{
    if (blind && faulted) return -1;
    return disk.dev.read_sectors(ctx, lba, n, p);
}

int main(int argc, char **argv)
{
    static uint8_t fat[9 * 512], sector[512], cluster[512];
    if (argc != 5 || blockdev_file_open_rw(&disk, argv[1])) return 2;
    persist = strcmp(argv[3], "early") != 0;
    blind = !strcmp(argv[3], "blind");
    fail_at = (unsigned)atoi(argv[4]);
    blockdev_t dev = { &disk, read_fault, write_fault };
    fat12_volume_t vol;
    dir_entry_t target;
    if (fat12_mount(&vol, &dev, sector) ||
        fat12_read_fat(&vol, fat, sizeof fat) ||
        fat12_find(&vol, sector, "TARGET", &target)) return 2;
    int rc = fat12_move_dirent(&vol, fat, sizeof fat, argv[2], 0, NULL,
                               target.start_cluster, sector, cluster);
    printf("move=%d faulted=%u\n", rc, faulted);
    blockdev_file_close(&disk);
    return 0;
}
