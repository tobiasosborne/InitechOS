/* Factory oracle bridge: SAME shipped C, REAL INT21/FAT backend. The
 * independent reference is mtools on the identical seed (xcopy_tree.sh).
 * TREE expected text comes ONLY from mdir -/ -b and the IBM printed D-6
 * sample, never from the artifact renderer. ADR-0003 Appendix A. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "xcopy_tree.h"
#include "int21.h"
#include "fileio_fat.h"
#include "blockdev_file.h"
#include "sft.h"
#include "psp.h"

static unsigned char second_path[128];
static unsigned char bounce[8192]; /* -no-pie: within the INT21 flat aperture */
static psp_t psp;
static const char *keys;
static int corrupt_verify, verify_reads;
static unsigned char dest_handle[256];
static void sink(char c) { putchar(c); }
static int copy_clock(uint16_t *y, uint8_t *mo, uint8_t *d, uint8_t *h,
                      uint8_t *mi, uint8_t *s, uint8_t *dow)
{
    *y=1988; *mo=2; *d=29; *h=23; *mi=59; *s=58; *dow=1;
    return 1;
}

int du_call(du_regs *r)
{
    int_frame_t f = {0};
    unsigned ah = (r->a >> 8) & 255, al = r->a & 255;
    uintptr_t original = r->d;
    int to = ah == 0x39 || ah == 0x3b || ah == 0x3c || ah == 0x3d ||
             ah == 0x41 || ah == 0x43 || ah == 0x4e || ah == 0x56 || ah == 0x5b;
    /* Adapter fault injection after CREATE, outside the shipped product. */
    if (ah == 0x3f && getenv("XCOPY_FAIL_READ")) { r->a=5; return 1; }
    /* XCOPY_FAIL_READ_AT=k fails the k-th and later reads, so a failure
     * part-way through a multi-chunk source is reproducible (q2w4b). */
    if (ah == 0x3f) {
        static unsigned reads;
        const char *at = getenv("XCOPY_FAIL_READ_AT");
        if (at && ++reads >= (unsigned)atoi(at)) { r->a=5; return 1; }
    }
    if (ah == 0x56) {
        static unsigned renames;
        const char *at=getenv("XCOPY_FAIL_RENAME_AT"), *from=getenv("XCOPY_FAIL_RENAME_FROM");
        ++renames;
        if ((at && renames == (unsigned)atoi(at)) ||
            (from && renames >= (unsigned)atoi(from))) { r->a=5; return 1; }
        if (strlen((char *)r->s) >= sizeof(second_path)) exit(91);
        strcpy((char *)second_path,(char *)r->s);
        f.edi=(uint32_t)(uintptr_t)second_path;
    }
    if (ah == 7 || ah == 8) {
        if (!*keys) { fputs("ORACLE RED: unexpected keyboard wait\n", stderr); exit(90); }
        r->a = (unsigned char)*keys++;
        /* Reproduce the kernel's default ^C action on AH=08h. AH=07h must
         * reach the program, which owns XCOPY's documented return code 2. */
        if (ah == 8 && r->a == 3) exit(0);
        return 0;
    }
    f.eax = r->a; f.ebx = r->b; f.ecx = r->c;
    f.edx = (uint32_t)r->d; f.esi = (uint32_t)r->s; f.eflags = 0x202;
    if (to) {
        if (strlen((char *)original) >= sizeof(bounce)) exit(91);
        strcpy((char *)bounce, (char *)original);
        f.edx = (uint32_t)(uintptr_t)bounce;
    } else if (ah == 0x3f || ah == 0x40) {
        if (r->c > sizeof(bounce)) exit(92);
        if (ah == 0x40) memcpy(bounce, (void *)original, r->c);
        f.edx = (uint32_t)(uintptr_t)bounce;
    } else if (ah == 0x47) {
        f.esi = (uint32_t)(uintptr_t)bounce;
    }
    int21_dispatch(&f);
    if (!(f.eflags & 1)) {
        if (ah == 0x3f) {
            if (dest_handle[r->b & 255]) {
                verify_reads++;
                if (corrupt_verify && f.eax) bounce[0] ^= 1;
            }
            memcpy((void *)original, bounce, f.eax);
        }
        if (ah == 0x47) strcpy((char *)r->s, (char *)bounce);
        if (ah == 0x3d || ah == 0x3c)
            dest_handle[f.eax & 255] = (unsigned char)(ah == 0x3d && al == 0 &&
                strncmp((char *)original + (((char *)original)[1] == ':' ? 2 : 0), "\\DST", 4) == 0);
        if (ah == 0x3e) dest_handle[r->b & 255] = 0;
    }
    r->a = f.eax; r->b = f.ebx; r->c = f.ecx; r->d = f.edx;
    return (int)(f.eflags & 1);
}

/* mdir emits ::/SRC/CHILD/ and ::/SRC/FILE.EXT, in directory order.
 * Keep that independent inventory; render its immediate children at each
 * path, then visit the subdirectories. No FAT or artifact helpers here.
 * The layout is genuine DOS 3.30 TREE.COM (compat33-tree/README.md); the
 * TREE gate first checks this renderer against those captures. */
static char entries[256][260];
static int nentries;
static FILE *gold;
static void leaf83(const char *leaf, size_t len)
{
    const char *dot = memchr(leaf, '.', len);
    size_t base = dot ? (size_t)(dot-leaf) : len;
    fprintf(gold, "%-8.*s%c%-3.*s", (int)base, leaf, dot ? '.' : ' ',
            dot ? (int)(len-base-1) : 0, dot ? dot+1 : "");
}
/* List the immediate children of PATH: directories when DIRS, else files. */
static int children(const char *path, int dirs, int print)
{
    size_t n = strlen(path); int count = 0;
    for (int i = 0; i < nentries; i++) {
        char *e = entries[i]; size_t len = strlen(e);
        if (strncmp(e, path, n) || e[n] != '/' || len <= n+1) continue;
        char *leaf = e+n+1, *slash = strchr(leaf, '/');
        if (dirs ? (!slash || slash[1]) : slash != NULL) continue;
        if (print) {
            fputs(count ? "\r\n                  " : "", gold);
            leaf83(leaf, slash ? (size_t)(slash-leaf) : strlen(leaf));
        }
        count++;
    }
    return count;
}
static void render(const char *path, int files)
{
    size_t n = strlen(path);
    if (n) {
        fputs("Path: ", gold);
        for (const char *p = path; *p; p++) fputc(*p == '/' ? '\\' : *p, gold);
        fputs("\r\n\nSub-directories:  ", gold);
        if (!children(path, 1, 1)) fputs("None", gold);
        fputs("\r\n", gold);
        if (files) {
            fputs("\r\nFiles:            ", gold);
            if (!children(path, 0, 1)) fputs("None", gold);
            fputs("\r\n", gold);
        }
        fputs("\r\n\n\n", gold);
    }
    for (int i = 0; i < nentries; i++) {
        char child[260], *e = entries[i]; size_t len = strlen(e);
        if (strncmp(e, path, n) || e[n] != '/' || len <= n+1) continue;
        char *slash = strchr(e+n+1, '/');
        if (!slash || slash[1]) continue;
        memcpy(child, e, len-1); child[len-1] = 0;
        render(child, files);
    }
}
static void render_root(int files, const char *label)
{
    fprintf(gold, "\r\nDIRECTORY PATH LISTING FOR VOLUME %-11s", label);
    if (files && children("", 0, 0)) {
        fputs("\r\n\nFiles:            ", gold);
        children("", 0, 1);
        fputs("\r\n", gold);
    }
    /* "No sub-directories exist" goes to the console, not this stream. */
    if (!children("", 1, 0)) return;
    fputs("\r\n\n", gold);
    render("", files);
}

int main(int argc, char **argv)
{
    /* --tree-golden MDIR PATH FILES OUT [LABEL]: LABEL is the volume the
     * independent mtools image carries (default TESTVOL, the zuvo seed). */
    if ((argc == 6 || argc == 7) && !strcmp(argv[1], "--tree-golden")) {
        FILE *in = fopen(argv[2], "r");
        gold = fopen(argv[5], "wb");
        if (!in || !gold) return 91;
        char line[270];
        while (fgets(line, sizeof(line), in)) {
            line[strcspn(line, "\r\n")] = 0;
            if (strncmp(line, "::/", 3)) return 92;
            if (nentries == 256) return 93;
            strcpy(entries[nentries++], line+2);
        }
        fclose(in);
        if (*argv[3]) return 92;   /* TREE takes a drive, never a path */
        render_root(atoi(argv[4]), argc == 7 ? argv[6] : "TESTVOL");
        fclose(gold);
        return 0;
    }
    if (argc < 5 || strcmp(argv[1], "--run")) return 94;
    keys = argc > 5 ? argv[5] : "";
    corrupt_verify = argc > 6;
    blockdev_file_t bf;
    fat12_volume_t vol;
    unsigned char sector[512];
    if (blockdev_file_open_rw(&bf, argv[2]) || fat12_mount(&vol, &bf.dev, sector) ||
        fileio_fat_bind(&vol)) return 95;
    blockdev_file_t other; fat12_volume_t other_vol; unsigned char other_sector[512];
    const char *other_path=getenv("XCOPY_DRIVE_C");
    if(other_path && (blockdev_file_open_rw(&other,other_path) ||
       fat12_mount(&other_vol,&other.dev,other_sector) ||
       fileio_fat_add_drive(2,&other_vol)))return 98;
    psp_params_t params = {0};
    params.alloc_end_linear = 0x80000;
    psp_build(&psp, &params); sft_init(); int21_set_psp(&psp); int21_set_sink(sink);
    if (getenv("DOS_COPY_CLOCK")) int21_set_clock(copy_clock, NULL);
    const char *working = getenv("ZUVO_CWD");
    if (working) {
        du_regs cd={0x3b00,0,0,(uintptr_t)working,0};
        if (du_call(&cd)) return 97;
    }
    char tail[128];
    if (strlen(argv[4]) >= sizeof(tail)) return 96;
    strcpy(tail, argv[4]);
    int rc = du_main(!strcmp(argv[3], "TREE"), tail);
    blockdev_file_close(&bf);
    if(other_path)blockdev_file_close(&other);
    fprintf(stderr, "ORACLE RUN: exit=%d verify_reads=%d\n", rc, verify_reads);
    return rc;
}
