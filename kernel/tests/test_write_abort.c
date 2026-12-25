/* Every writing INT 21h call with a sector write refused, answered Abort or
 * Fail, for each write the call makes. The disk is a copy in memory of one
 * that mtools made. A refused write is refused once, or that sector for as
 * long as the program runs. A second program then writes a file through the
 * same resident FAT, because a FAT changed in memory only does its damage
 * there. Each resulting disk goes to a file for write_abort_check.py, which
 * shares no code with the kernel. */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ata.h"
#include "fat12.h"
#include "fileio_fat.h"
#include "int21.h"
#include "psp.h"
#include "sft.h"
#include "test_assert.h"
TEST_HARNESS();

#define SECTORS 400u
#define BAD 0xffffffffu
static uint8_t disk[SECTORS * 512u], base[SECTORS * 512u];
static unsigned writes, refuse_at, refusals, questions, exits;
static uint32_t bad_lba;
static uint32_t undo_bad_lba = BAD;
static unsigned undo_refusals;
static int landed_error, undo_once;
static int stuck, armed;
/* From the refused write on, the drive answers nothing, as with BSY stuck
 * (ata.c then waits 31 seconds for each transfer). */
static int dies, dead;
static unsigned unanswered;
static uint8_t exit_code;
static jmp_buf parent;
static char answer;
static psp_t program;

static int disk_read(void *ctx, uint32_t lba, uint32_t n, void *buf)
{
    (void)ctx;
    if (lba + n > SECTORS) return -1;
    if (dead) { unanswered++; return -3; }
    memcpy(buf, disk + lba * 512u, n * 512u);
    return 0;
}
/* Sector by sector, as the drive does it: those before the bad one land. */
static int disk_write(void *ctx, uint32_t lba, uint32_t n, const void *buf)
{
    (void)ctx;
    if (lba + n > SECTORS) return -1;
    if (dead) { unanswered++; return -3; }
    for (uint32_t i = 0; i < n; i++) {
        if (armed) {
            if (++writes == refuse_at) {
                dead = dies;
                bad_lba = lba + i;
                refusals++;
                if (landed_error)
                    memcpy(disk + bad_lba * 512u, (const uint8_t *)buf + i * 512u, 512u);
                return -4;
            }
            if (stuck && bad_lba == lba + i) { refusals++; return -4; }
            if (refusals && undo_bad_lba == lba + i && (!undo_once || !undo_refusals)) {
                undo_refusals++;
                return -4;
            }
        }
        memcpy(disk + (lba + i) * 512u, (const uint8_t *)buf + i * 512u, 512u);
    }
    return 0;
}
static void ignore_text(char c) { (void)c; }
static int key(void) { questions++; return answer; }
/* As in the kernel, the exit hook goes to the parent and does not return. */
static void leave(uint8_t code) { exits++; exit_code = code; longjmp(parent, 1); }
/* As the kernel's hook (startup_disks.c). */
static int critical(int writing, int error, int ignore)
{ return fat12_undoing() ? CRIT_BLOCKDEV_FAIL : int21_run_critical_error(writing, error, ignore); }

static uint8_t data[4000];
static int_frame_t f;
static int dos(uint32_t ax, uint32_t bx, uint32_t cx, const void *dx)
{
    memset(&f, 0, sizeof f);
    f.eax = ax; f.ebx = bx; f.ecx = cx; f.edx = (uint32_t)(uintptr_t)dx;
    int21_dispatch(&f);
    return f.eflags & 1u ? -1 : (int)(f.eax & 0xffffu);
}
static int opened(const char *name)
{
    int h = dos(0x3d02, 0, 0, name);
    if (h < 0) { fprintf(stderr, "cannot open %s\n", name); exit(2); }
    return h;
}
static void seek(int h, uint32_t at)
{
    memset(&f, 0, sizeof f);
    f.eax = 0x4200; f.ebx = (uint32_t)h; f.ecx = at >> 16; f.edx = at & 0xffffu;
    int21_dispatch(&f);
}
static uint8_t fcb[64];
static void name_fcb(const char *one, const char *two)
{
    memset(fcb, 0, sizeof fcb);
    memcpy(fcb + 1, one, 11);
    if (two) memcpy(fcb + 0x11, two, 11);
}
#define GO armed = 1

static void op_creat(void) { GO; dos(0x3c00, 0, 0, "NEW.TXT"); }
static void op_creatnew(void) { GO; dos(0x5b00, 0, 0, "NEW.TXT"); }
static void op_creat_grow(void) { GO; dos(0x3c00, 0, 0, "FULL\\NEW.TXT"); }
static void op_truncate(void) { GO; dos(0x3c00, 0, 0, "VICTIM.TXT"); }
static void op_append(void)
{ int h = opened("VICTIM.TXT"); seek(h, 1235); GO; dos(0x4000, (uint32_t)h, 2000, data); }
static void op_first(void)
{ int h = opened("EMPTY.TXT"); GO; dos(0x4000, (uint32_t)h, 1500, data); }
static void op_hole(void)
{ int h = opened("VICTIM.TXT"); seek(h, 2600); GO; dos(0x4000, (uint32_t)h, 600, data); }
static void op_shrink(void)
{ int h = opened("VICTIM.TXT"); seek(h, 100); GO; dos(0x4000, (uint32_t)h, 0, data); }
static void op_lengthen(void)
{ int h = opened("VICTIM.TXT"); seek(h, 3000); GO; dos(0x4000, (uint32_t)h, 0, data); }
static void op_unlink(void) { GO; dos(0x4100, 0, 0, "VICTIM.TXT"); }
static void op_rename(void)
{
    memset(&f, 0, sizeof f);
    f.eax = 0x5600; f.edx = (uint32_t)(uintptr_t)"VICTIM.TXT";
    f.edi = (uint32_t)(uintptr_t)"RENAMED.TXT";
    GO; int21_dispatch(&f);
}
static void op_mkdir(void) { GO; dos(0x3900, 0, 0, "NEWDIR"); }
static void op_mkdir_grow(void) { GO; dos(0x3900, 0, 0, "FULL\\NEWDIR"); }
static void op_rmdir(void) { GO; dos(0x3a00, 0, 0, "BARE"); }
static void op_chmod(void) { GO; dos(0x4301, 0, 2, "VICTIM.TXT"); }
static void op_date(void)
{ int h = opened("VICTIM.TXT"); GO; dos(0x5701, (uint32_t)h, 0x6000, (void *)0x1862); }
static void op_close(void)
{
    int h = opened("VICTIM.TXT"); seek(h, 1235);
    dos(0x4000, (uint32_t)h, 300, data); GO; dos(0x3e00, (uint32_t)h, 0, 0);
}
/* Output redirected to a file: AH=09h with handle 1 on it. */
static void op_redirected(void)
{
    static char text[] = "red$";
    int h = opened("EMPTY.TXT");
    dos(0x4600, (uint32_t)h, 1, 0); GO; dos(0x0900, 0, 0, text);
}
static void op_fcb_create(void) { name_fcb("NEW     TXT", 0); GO; dos(0x1600, 0, 0, fcb); }
static void op_fcb_over(void) { name_fcb("VICTIM  TXT", 0); GO; dos(0x1600, 0, 0, fcb); }
static void op_fcb_write(void)
{
    name_fcb("EMPTY   TXT", 0); dos(0x0f00, 0, 0, fcb); dos(0x1a00, 0, 0, data);
    fcb[0x0e] = 700 & 255; fcb[0x0f] = 700 >> 8;
    GO; for (int i = 0; i < 3; i++) dos(0x1500, 0, 0, fcb);
}
static void op_fcb_delete(void) { name_fcb("PAIR?   TXT", 0); GO; dos(0x1300, 0, 0, fcb); }
static void op_fcb_rename(void)
{ name_fcb("PAIR?   TXT", "TWIN?   TXT"); GO; dos(0x1700, 0, 0, fcb); }

static const struct { const char *name; void (*run)(void); } ops[] = {
    {"creat", op_creat}, {"creatnew", op_creatnew}, {"creat-grow", op_creat_grow},
    {"truncate", op_truncate}, {"append", op_append}, {"first", op_first},
    {"hole", op_hole}, {"shrink", op_shrink}, {"lengthen", op_lengthen},
    {"unlink", op_unlink}, {"rename", op_rename}, {"mkdir", op_mkdir},
    {"mkdir-grow", op_mkdir_grow}, {"rmdir", op_rmdir}, {"chmod", op_chmod},
    {"date", op_date}, {"close", op_close}, {"redirected", op_redirected},
    {"fcb-create", op_fcb_create}, {"fcb-over", op_fcb_over},
    {"fcb-write", op_fcb_write}, {"fcb-delete", op_fcb_delete},
    {"fcb-rename", op_fcb_rename},
};

static void start_program(void)
{
    psp_params_t params = {0};
    params.alloc_end_linear = 0x70000u;
    if (psp_build(&program, &params)) exit(2);
    int21_set_psp(&program);
}

int main(int argc, char **argv)
{
    static uint8_t sector[512];
    static fat12_volume_t vol;
    static blockdev_t inner = { .read_sectors = disk_read, .write_sectors = disk_write };
    static crit_blockdev_t wrapped;
    if (argc != 3) return 2;
    FILE *in = fopen(argv[1], "rb"), *out = fopen(argv[2], "wb");
    if (!in || !out || fread(base, 1, sizeof base, in) != sizeof base) return 2;
    fclose(in);
    for (unsigned i = 0; i < sizeof data; i++) data[i] = (uint8_t)('a' + i % 26u);
    int21_set_sink(ignore_text);
    int21_set_conin(key, NULL);
    int21_set_exit(leave);
    for (volatile unsigned o = 0; o < sizeof ops / sizeof ops[0]; o++)
    for (volatile unsigned mode = 0; mode < 4; mode++) {
        volatile unsigned count = 0;
        /* Ordinal 0 refuses nothing: the state the call is meant to reach. */
        for (volatile unsigned k = 0; k <= count; k++) {
            memcpy(disk, base, sizeof disk);
            armed = 0; writes = 0; refuse_at = k; bad_lba = BAD;
            refusals = questions = exits = 0;
            stuck = mode & 1; answer = mode & 2 ? 'f' : 'a';
            crit_blockdev_set_hook(critical);
            crit_blockdev_init(&wrapped, &inner);
            if (fat12_mount(&vol, &wrapped.dev, sector) || fileio_fat_bind(&vol)) return 2;
            sft_init();
            start_program();
            if (!setjmp(parent)) ops[o].run();
            armed = 0;
            if (!k) count = writes;
            else {
                CHECK(refusals > 0, "the write was refused");
                if (answer == 'a')
                    CHECK(exits == 1 && exit_code == 0x23 && questions == 1,
                          "Abort is asked for once and ends the program with 23h");
                else
                    CHECK(!exits && questions > 0, "Fail comes back to the program");
            }
            /* The next program. */
            start_program();
            if (!setjmp(parent)) {
                int h = dos(0x3c00, 0, 0, "AFTER.TXT");
                CHECK(h >= 0 && dos(0x4000, (uint32_t)h, 3000, data) == 3000,
                      "the next program writes its file");
                dos(0x3e00, (uint32_t)h, 0, 0);
            }
            fprintf(out, "%s %u %s %s\n", ops[o].name, k,
                    stuck ? "stuck" : "once", answer == 'a' ? "Abort" : "Fail");
            fwrite(disk, 1, sizeof disk, out);
        }
    }
    /* DEL frees VICTIM's clusters in sector 1 of both FATs. Refuse its
     * directory write, then the unchanged sector 2 of FAT 1 during undo. */
    memcpy(disk, base, sizeof disk);
    armed = stuck = 0; writes = refusals = questions = exits = undo_refusals = 0;
    answer = 'a';
    if (fat12_mount(&vol, &wrapped.dev, sector) || fileio_fat_bind(&vol)) return 2;
    refuse_at = vol.bpb.num_fats * vol.bpb.sectors_per_fat + 1u;
    undo_bad_lba = vol.first_fat_sector + 1u;
    sft_init();
    start_program();
    if (!setjmp(parent)) op_unlink();
    armed = 0;
    CHECK(bad_lba == vol.root_dir_sector && undo_refusals &&
          exits == 1 && exit_code == 0x23 && questions == 1,
          "Abort reaches the second fault during undo without asking again");
    CHECK(!memcmp(disk, base, sizeof disk),
          "Abort restores FAT 2 even when an unchanged sector of FAT 1 refuses undo");

    /* A directory write can reach disk before the device reports an error.
     * The first attempt to restore the entry also gets a transient error. */
    memcpy(disk, base, sizeof disk);
    writes = refusals = questions = exits = undo_refusals = 0;
    if (fat12_mount(&vol, &wrapped.dev, sector) || fileio_fat_bind(&vol)) return 2;
    undo_bad_lba = vol.root_dir_sector;
    landed_error = undo_once = 1;
    start_program();
    if (!setjmp(parent)) op_unlink();
    armed = 0;
    CHECK(bad_lba == vol.root_dir_sector && undo_refusals == 1 &&
          exits == 1 && exit_code == 0x23 && questions == 1,
          "the reported DEL landed and the first directory undo was refused");
    CHECK(!memcmp(disk, base, sizeof disk),
          "Abort restores the original directory entry after a transient undo error");

    memcpy(disk, base, sizeof disk);
    writes = refusals = questions = exits = 0;
    if (fat12_mount(&vol, &wrapped.dev, sector) || fileio_fat_bind(&vol)) return 2;
    uint32_t fat_size = vol.bpb.sectors_per_fat * 512u * vol.bpb.num_fats;
    uint32_t fat_start = vol.first_fat_sector * 512u;
    refuse_at = vol.bpb.sectors_per_fat + 2u;  /* FAT 2, after clearing the new cluster */
    undo_bad_lba = BAD;
    landed_error = 0;
    start_program();
    if (!setjmp(parent)) op_creat_grow();
    armed = 0;
    CHECK(bad_lba == vol.first_fat_sector + vol.bpb.sectors_per_fat &&
          exits == 1 && exit_code == 0x23 && questions == 1,
          "create in a full directory was aborted on the second FAT copy");
    CHECK(!memcmp(disk + fat_start, base + fat_start, fat_size),
          "an aborted directory grow restores both FAT copies before the next write");

    /* COMMAND.COM's pipe checks for failure on the handle that it shares
     * with the producer. The producer's Abort must mark that handle first. */
    memcpy(disk, base, sizeof disk);
    writes = refusals = questions = exits = 0;
    if (fat12_mount(&vol, &wrapped.dev, sector) || fileio_fat_bind(&vol)) return 2;
    sft_init();
    start_program();
    int handle = opened("EMPTY.TXT");
    dos(0x4600, (uint32_t)handle, 1, 0);
    psp_t shell = program;
    sft_inherit(&program);
    static const char message[] = "redirected$";
    refuse_at = 1;
    if (!setjmp(parent)) {
        armed = 1;
        dos(0x0900, 0, 0, message);
    }
    armed = 0;
    int21_set_psp(&shell);
    CHECK(exits == 1 && exit_code == 0x23 && questions == 1 &&
          program.jft[1] == JFT_CLOSED && sft_from_handle(&shell, 1)->ref_count == 2,
          "the producer terminates and only its references to the pipe close");
    CHECK(int21_write_fault((uint16_t)handle),
          "COMMAND.COM sees that the child aborted its redirected write");

    /* If the directory sector accepts the new entry but will not accept
     * its preimage, a later writer must leave its clusters alone. */
    memcpy(disk, base, sizeof disk);
    writes = refusals = questions = exits = undo_refusals = 0;
    if (fat12_mount(&vol, &wrapped.dev, sector) || fileio_fat_bind(&vol)) return 2;
    refuse_at = vol.bpb.num_fats * vol.bpb.sectors_per_fat + 4u;
    undo_bad_lba = vol.root_dir_sector;
    landed_error = 1; undo_once = 0;
    sft_init();
    start_program();
    if (!setjmp(parent)) op_first();
    armed = 0;
    CHECK(bad_lba == vol.root_dir_sector && undo_refusals &&
          exits == 1 && exit_code == 0x23 && questions == 1,
          "Abort cannot restore the published directory entry on failed media");
    start_program();
    armed = 1;   /* the directory sector still refuses its preimage */
    int next_handle = dos(0x3c00, 0, 0, "AFTER.TXT");
    CHECK(next_handle < 0 || dos(0x4000, (uint32_t)next_handle, 3000, data) < 0,
          "the next writer cannot reuse allocation after an unconfirmed undo");
    armed = 0;
    /* FORMAT writes the whole disk anew through raw I/O, boot record too. */
    memcpy(disk, base, sizeof disk);
    fileio_fat_absdisk_written(vol.first_fat_sector, 1, base + vol.first_fat_sector * 512u);
    fileio_fat_absdisk_written(0, 1, base);
    start_program();
    CHECK(dos(0x3c00, 0, 0, "AFTER.TXT") >= 0, "a disk formatted since then is usable");

    /* The drive falls silent in a call and answers again later. */
    static void (*const silent[])(void) = {op_unlink, op_creat_grow, op_first, op_mkdir};
    landed_error = 0; undo_bad_lba = BAD;
    for (volatile unsigned o = 0; o < sizeof silent / sizeof silent[0]; o++)
    for (volatile unsigned k = 0; k < 9; k++) {
        memcpy(disk, base, sizeof disk);
        armed = dead = 0; dies = 1;
        writes = refusals = questions = exits = unanswered = 0;
        if (fat12_mount(&vol, &wrapped.dev, sector) || fileio_fat_bind(&vol)) return 2;
        refuse_at = k;
        sft_init();
        start_program();
        if (!setjmp(parent)) silent[o]();
        armed = 0;
        if (k && !dead) continue;   /* the call makes fewer writes */
        unsigned undo = unanswered;
        unanswered = 0;
        start_program();
        for (int i = 0; i < 10; i++) { dos(0x0200, 0, 0, "x"); dos(0x3000, 0, 0, 0); }
        printf("silent call %u write %u: undo waits %u, 20 other calls wait %u\n",
               o, k, undo, unanswered);
        CHECK(undo <= 4, "the undo does not wait again and again for a silent drive");
        CHECK(!unanswered, "calls that use no file do not wait for the silent drive");
        dead = dies = 0;
        if (!setjmp(parent)) {
            int h = dos(0x3c00, 0, 0, "AFTER.TXT");
            CHECK(h >= 0 && dos(0x4000, (uint32_t)h, 3000, data) == 3000,
                  "the drive can be written again once it answers");
            dos(0x3e00, (uint32_t)h, 0, 0);
        }
        fprintf(out, "silent%u %u once Abort\n", o, k);
        fwrite(disk, 1, sizeof disk, out);
    }
    if (fclose(out)) return 2;
    return TEST_SUMMARY("write-abort");
}
