/* The Finder filesystem binding on two mounted volumes (C activation plan
 * step 10). tests/finder-fs-volumes.sh mints an installed-geometry C: and a
 * DATA A: with mtools; both have \SUB at the same physical cluster and
 * disjoint payloads. Every operation is called with A: identities while the
 * system binding names C:; the script then checks each image with mtools.
 * A binding that ignores the identity's volume enumerates or alters C:.
 * Ref: MTE Finder Interface (a specification names its volume and its
 * parent directory); kernel/include/fileio_fat.h fileio_fat_drive_volume. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define main windows_suite_main
#include "test_finder_windows.c"
#undef main
#include "finder_actions.h"
#include "fileio_fat.h"
#include "finder_ops.h"
#include "finder_ops_private.h"
#include "volume_db.h"
#include "desktop_db.h"
extern const finder_fs_t g_finder_fs_binding;
const fat12_volume_t *g_finder_vol;
void *g_finder_fat,*g_finder_secbuf;
uint32_t g_finder_fat_len;
unsigned g_finder_drive=2;
uint8_t g_finder_dirbuf[FINDER_FS_MAX_SPC*512];
uint8_t g_finder_clusbuf[FINDER_FS_MAX_SPC*512];
void serial_puts(const char *s){(void)s;}
void serial_puti(int32_t n){(void)n;}
void serial_putc(char c){(void)c;}
typedef struct disk { uint8_t *bytes; size_t len; unsigned writes; int fail_reads;
                      unsigned late_write, late_reads; } disk_t;
static disk_t disks[2]; /* 0 = A, 1 = C */
static fat12_volume_t vols[2];
static uint8_t fats[2][16384],sector[512];
static int rd(void *ctx,uint32_t lba,uint32_t n,void *out)
{
    disk_t *d=ctx;
    if(d->fail_reads){ if(d->fail_reads>0) d->fail_reads--; return -1; }
    if((uint64_t)(lba+n)*512>d->len) return -1;
    memcpy(out,d->bytes+(size_t)lba*512,(size_t)n*512); return 0;
}
static int wr(void *ctx,uint32_t lba,uint32_t n,const void *in)
{
    disk_t *d=ctx; d->writes++;
    if((uint64_t)(lba+n)*512>d->len) return -1;
    memcpy(d->bytes+(size_t)lba*512,in,(size_t)n*512);
    if(d->late_write && d->writes==d->late_write){
        /* The sector reached the medium but the drive reports an error and
         * then stops answering reads (late_reads of them, or every one until
         * the test clears fail_reads): the move cannot be confirmed. */
        d->late_write=0; d->fail_reads=d->late_reads?(int)d->late_reads:-1;
        return -1;
    }
    return 0;
}
static blockdev_t devs[2]={{&disks[0],rd,wr},{&disks[1],rd,wr}};
static uint32_t fat_bytes(int i){return (uint32_t)vols[i].bpb.sectors_per_fat*512u;}
const fat12_volume_t *fileio_fat_drive_volume(unsigned drive,void **fat,uint32_t *len)
{
    int i=drive==0?0:drive==2?1:-1;
    if(fat)*fat=NULL;
    if(len)*len=0;
    if(i<0) return NULL;
    if(fat)*fat=fats[i];
    if(len)*len=fat_bytes(i);
    return &vols[i];
}
static void load(int i,const char *path)
{
    FILE *fp=fopen(path,"rb");
    if(!fp) exit(2);
    fseek(fp,0,SEEK_END); disks[i].len=(size_t)ftell(fp); rewind(fp);
    disks[i].bytes=malloc(disks[i].len);
    if(!disks[i].bytes || fread(disks[i].bytes,1,disks[i].len,fp)!=disks[i].len) exit(2);
    fclose(fp);
    CHECK(fat12_mount(&vols[i],&devs[i],sector)==FAT12_OK,"mtools image mounts");
    CHECK(fat12_read_fat(&vols[i],fats[i],sizeof fats[i])==FAT12_OK,"its FAT loads");
}
static void store(int i,const char *path)
{
    FILE *fp=fopen(path,"wb");
    if(!fp || fwrite(disks[i].bytes,1,disks[i].len,fp)!=disks[i].len) exit(2);
    fclose(fp);
}
typedef struct seen { int n; char names[16][13]; finder_dir_id_t ids[16]; } seen_t;
static int collect(const finder_dirent_t *e,void *user)
{
    seen_t *s=user;
    if(s->n<16){snprintf(s->names[s->n],13,"%s",e->name83);s->ids[s->n]=e->start_cluster;s->n++;}
    return 0;
}
static int has(const seen_t *s,const char *name,finder_dir_id_t *id)
{
    for(int i=0;i<s->n;i++) if(!strcmp(s->names[i],name)){if(id)*id=s->ids[i];return 1;}
    return 0;
}
static int named_item(const finder_window_t *w, const char *name, uint32_t size)
{
    for (int i = 0; i < w->view.n; i++)
        if (!strcmp(w->view.icons[i].name, name) && w->meta[i].size == size)
            return i;
    return -1;
}

static void trash_scene(scene_t *s, const finder_fs_t *fs)
{
    scene_init(s, MOCK_DIRS, 2);
    finder_shell_bind_fs(&s->sh, fs);
    s->sh.volume_drive = 2;
    int idx = finder_desk_add(&s->sh.desk, FINDER_ICON_VOLUME, "DATA", 584, 92, 1);
    finder_desk_set_cluster(&s->sh.desk, idx, finder_dir_make(0, 0));
}

static void check_trash(const finder_fs_t *fs, finder_dir_id_t csub,
                        finder_dir_id_t asub)
{
    static scene_t s, reboot;
    finder_tgt_t trash = { .kind = FINDER_TGT_TRASH, .slot = -1, .idx = -1 };
    finder_move_result_t move;
    uint8_t db[2][DESKTOP_DB_MAX_BYTES];
    uint32_t len[2] = {0, 0};
    int slot = -1;
    const unsigned drives[] = {2, 0};
    const finder_dir_id_t dirs[] = {csub, asub};
    const uint32_t sizes[] = {9, 17};

    trash_scene(&s, fs);
    for (int i = 0; i < 2; i++) {
        CHECK(fs->read_partial(NULL, "DESKTOP.DB", finder_dir_make(drives[i], 0),
                               0, sizeof db[i], db[i], &len[i]) == FINDER_WIN_OK &&
              finder_volume_db_load(&s.sh, drives[i], db[i], len[i]) == 15,
              "load 15 independently authored Trash origins per volume");
    }
    for (int i = 0; i < 2; i++) {
        CHECK(finder_win_open(&s.sh, finder_dir_make(drives[i], 0), dirs[i],
                              i == 0 ? "SUB" : "DATAIN", 0, &slot, NULL) == FINDER_WIN_OK,
              "open the source folder on its own volume");
        int idx = named_item(&s.sh.windows[slot], "SAME.TXT", sizes[i]);
        CHECK(idx >= 0 &&
              finder_ops_drop(&s.sh, slot, idx, &trash, 0, 0, &move) == FINDER_WIN_OK &&
              !move.renamed && !move.origin_lost,
              "Trash stages SAME.TXT on its own volume and remembers a 16th origin");
    }
    CHECK(s.sh.n_origins == 32, "each volume keeps sixteen origins");
    trash_scene(&reboot, fs);
    for (int i = 0; i < 2; i++) {
        len[i] = finder_volume_db_encode(&s.sh, drives[i], db[i], sizeof db[i]);
        CHECK(len[i] && finder_volume_db_load(&reboot.sh, drives[i], db[i], len[i]) == 16,
              "each Desktop DB survives reload with its own sixteen origins");
    }
    slot = -1;
    CHECK(finder_win_open_trash(&reboot.sh, &slot, NULL) == FINDER_WIN_OK &&
          reboot.sh.windows[slot].view.n == 32,
          "Trash lists items from both volumes");
    if (slot < 0) return;
    for (int i = 1; i >= 0; i--) {
        int idx = named_item(&reboot.sh.windows[slot], "SAME.TXT", sizes[i]);
        CHECK(idx >= 0 && finder_ops_put_away(&reboot.sh, slot, idx) == FINDER_WIN_OK,
              "same-name Put Away restores the selected volume and origin");
    }
    uint16_t purged = 0, refused = 0;
    uint8_t dirty = 0;
    CHECK(finder_shell_empty_trash(&reboot.sh, &purged, &refused, &dirty) ==
          FINDER_WIN_ERR_LOCKED && purged == 29 && refused == 1,
          "Empty Trash purges each writable item and keeps the locked A: item");
    CHECK(dirty && reboot.sh.n_origins == 1 &&
          finder_dir_drive(reboot.sh.origins[0].dir_start, 2) == 0,
          "only the locked A: origin survives even though C: held the same name");
}

static void check_cold_replace(const finder_fs_t *fs)
{
    static scene_t scene;
    finder_shell_t *sh = &scene.sh;
    finder_dir_id_t root = finder_dir_make(0, 0), source = 0, destination = 0;
    seen_t entries = {0};
    finder_move_result_t move;
    int slot = -1;

    trash_scene(&scene, fs);
    CHECK(fs->trash_dir(NULL, 0) < 0, "fresh DATA has no Trash");
    CHECK(fs->enumerate(NULL, root, collect, &entries) == 0 &&
          has(&entries, "DATAIN", &source) && has(&entries, "SUB", &destination),
          "find both DATA folders");
    CHECK(finder_win_open(sh, root, source, "DATAIN", 0, &slot, NULL) ==
          FINDER_WIN_OK, "open the incoming file's folder");
    if (slot < 0) return;
    int idx = named_item(&sh->windows[slot], "SAME.TXT", 17);
    finder_tgt_t target = {.kind = FINDER_TGT_FOLDER, .slot = -1, .dir = destination};
    unsigned writes = disks[0].writes + disks[1].writes;
    CHECK(idx >= 0 && finder_ops_drop(sh, slot, idx, &target, 0, 0, &move) ==
          FINDER_WIN_ERR_EXISTS && writes == disks[0].writes + disks[1].writes,
          "unconfirmed Replace leaves both volumes untouched");
    CHECK(idx >= 0 && finder_ops_replace(sh, slot, idx, &target, 0, 0, &move) ==
          FINDER_WIN_OK && move.db_dirty && sh->n_origins == 1 &&
          sh->origins[0].dir_start == destination, "first Replace saves the predecessor's origin");
}

/* initech-9vq4r: drop A:\DATAIN\SAME.TXT on A:\SUB. The source deletion
 * (the move's second write) lands but reports an error, and the readback
 * fails. The kernel cannot prove either outcome; the Finder must say so
 * rather than report an ordinary refusal over a file that has moved. */
static void check_late_write(const finder_fs_t *fs)
{
    static scene_t scene;
    finder_shell_t *sh = &scene.sh;
    finder_dir_id_t root = finder_dir_make(0, 0), source = 0, sub = 0;
    seen_t entries = {0};
    finder_move_result_t move;
    int slot = -1;

    trash_scene(&scene, fs);
    CHECK(fs->enumerate(NULL, root, collect, &entries) == 0 &&
          has(&entries, "DATAIN", &source) && has(&entries, "SUB", &sub),
          "find both DATA folders");
    CHECK(finder_win_open(sh, root, source, "DATAIN", 0, &slot, NULL) ==
          FINDER_WIN_OK, "open the source folder");
    if (slot < 0) return;
    int idx = named_item(&sh->windows[slot], "SAME.TXT", 17);
    finder_tgt_t target = {.kind = FINDER_TGT_FOLDER, .slot = -1, .dir = sub};
    disks[0].late_write = disks[0].writes + 2;
    finder_win_status_t st = idx < 0 ? FINDER_WIN_ERR_MOVE :
        finder_ops_drop(sh, slot, idx, &target, 0, 0, &move);
    disks[0].fail_reads = 0;
    CHECK(st == FINDER_WIN_ERR_MOVE_UNCERTAIN &&
          !strcmp(finder_ops_reason(st), "uncertain"),
          "an unconfirmed source deletion reaches the Finder as uncertain");
    char lines[FINDER_ALERT_LINES][FINDER_ALERT_LINE_MAX];
    int n = finder_error_alert_text(st, "SAME.TXT", lines);
    int warned = 0;
    for (int i = 0; i < n; i++)
        if (strstr(lines[i], "may have been moved")) warned = 1;
    CHECK(warned, "the alert says the item may have been moved");
}

/* initech-0oohc: Put Away A:\TRASH\OLD02.TXT. The move's source deletion
 * lands but reports an error, and the kernel's three readbacks fail; then the
 * drive answers again. The Finder must reread the Trash and the origin from
 * the volume: the file has left the Trash, so its Trash icon, its origin
 * record and its share of the Trash count go, and the origin window shows it. */
static void check_late_put_away(const finder_fs_t *fs)
{
    static scene_t scene;
    finder_shell_t *sh = &scene.sh;
    finder_dir_id_t root = finder_dir_make(0, 0);
    uint8_t db[DESKTOP_DB_MAX_BYTES];
    uint32_t len = 0;
    int trash = -1, home = -1;

    trash_scene(&scene, fs);
    CHECK(fs->read_partial(NULL, "DESKTOP.DB", root, 0, sizeof db, db, &len) ==
          FINDER_WIN_OK && finder_volume_db_load(sh, 0, db, len) == 15,
          "load the 15 independently authored A: Trash origins");
    CHECK(finder_win_open(sh, 0, root, "DATA", 1, &home, NULL) == FINDER_WIN_OK &&
          finder_win_open_trash(sh, &trash, NULL) == FINDER_WIN_OK,
          "open the A: root and the Trash");
    if (home < 0 || trash < 0) return;
    (void)finder_shell_recount_trash(sh);
    uint16_t before = sh->trash_items;
    int idx = named_item(&sh->windows[trash], "OLD02.TXT", 17);
    CHECK(idx >= 0 && named_item(&sh->windows[home], "OLD02.TXT", 17) < 0,
          "OLD02.TXT is in the Trash, not in the A: root");
    if (idx < 0) return;
    finder_dir_id_t src = finder_win_item_dir(&sh->windows[trash], idx);
    disks[0].late_write = disks[0].writes + 2;
    disks[0].late_reads = 3;
    finder_win_status_t st = finder_ops_put_away(sh, trash, idx);
    disks[0].late_reads = 0;
    disks[0].fail_reads = 0;
    CHECK(st == FINDER_WIN_ERR_MOVE_UNCERTAIN,
          "an unconfirmed Put Away reaches the Finder as uncertain");
    CHECK(named_item(&sh->windows[trash], "OLD02.TXT", 17) < 0,
          "the Trash window is reread: OLD02.TXT has left it");
    CHECK(named_item(&sh->windows[home], "OLD02.TXT", 17) >= 0,
          "the origin window is reread: OLD02.TXT is back in the A: root");
    CHECK(sh->trash_items + 1 == before, "the Trash count is reread");
    CHECK(finder_shell_trash_origin(sh, src, "OLD02.TXT") < 0 && sh->n_origins == 14,
          "the origin record of the item that left is dropped");
}

static void check_copy_drop(const finder_fs_t *fs, finder_dir_id_t csub,
                            finder_dir_id_t asub)
{
    static scene_t scene;
    int a = -1, c = -1;
    finder_move_result_t move;
    trash_scene(&scene, fs);
    finder_shell_t *sh = &scene.sh;
    finder_dir_id_t aroot = finder_dir_make(0, 0);
    CHECK(finder_win_open(sh, aroot, asub, "SUB", 0, &a, NULL) == FINDER_WIN_OK &&
          finder_win_open(sh, 0, csub, "SUB", 0, &c, NULL) == FINDER_WIN_OK,
          "open equal physical directories on different disks");
    if (a < 0 || c < 0) return;
    int from = named_item(&sh->windows[c], "FILE.TXT", 11);
    finder_tgt_t disk = finder_ops_resolve(sh, c, from, 600, 108);
    CHECK(disk.kind == FINDER_TGT_VOLUME && disk.dir == aroot,
          "the A: disk icon names A: as its drop destination");
    finder_tgt_t to = { .kind = FINDER_TGT_WINDOW, .slot = a, .dir = asub };
    CHECK(from >= 0 && finder_ops_drop(sh, c, from, &to, 0, 0, &move) == FINDER_WIN_COPY_READY &&
          move.from_dir == csub && move.to_dir == asub,
          "cross-volume drop prepares a copy from C: SUB to A: SUB");
    from = named_item(&sh->windows[a], "FILE.TXT", 11);
    to.slot = c; to.dir = csub;
    CHECK(from >= 0 && finder_ops_drop(sh, a, from, &to, 0, 0, &move) == FINDER_WIN_COPY_READY &&
          move.from_dir == asub && move.to_dir == csub,
          "the reverse drop prepares a copy from A: SUB to C: SUB");
    /* A folder dropped on the other disk copies with its contents
     * (initech-gxrz9), it is not refused as a failed move. */
    int croot = -1;
    CHECK(finder_win_open(sh, 0, 0, "INITECH", 0, &croot, NULL) == FINDER_WIN_OK,
          "open the C: root");
    if (croot < 0) return;
    from = named_item(&sh->windows[croot], "SUB", 0);
    to.slot = a; to.dir = asub;
    CHECK(from >= 0 && finder_ops_drop(sh, croot, from, &to, 0, 0, &move) == FINDER_WIN_COPY_READY &&
          move.op == FINDER_OP_COPY && move.is_dir == 1u && move.to_dir == asub,
          "a folder dropped on the other disk prepares a folder copy");
    /* So does a folder in a dragged group (initech-fwbru): Apple Macintosh
     * System Software User's Guide V6.0 pp. 59, 85, a selected group
     * moves or copies as the single icon would. */
    finder_win_meta_t meta;
    CHECK(from >= 0 && finder_ops_prepare_drop(sh, croot, from, &to, 2u, &meta, &move) ==
              FINDER_WIN_COPY_READY &&
          move.op == FINDER_OP_COPY && move.is_dir == 1u && move.to_dir == asub,
          "a folder in a group dropped on the other disk prepares a folder copy");
}

static int has_payload(const finder_fs_t *fs, finder_dir_id_t dir,
                        const char *name, const char *expected)
{
    uint8_t data[20];
    uint32_t size;
    return fs->read_partial(NULL, name, dir, 0, sizeof data, data, &size) == 0 &&
           size == strlen(expected) && memcmp(data, expected, size) == 0;
}

static void check_copy_disk(const finder_fs_t *fs, finder_dir_id_t csub,
                            finder_dir_id_t asub)
{
    finder_copy_t copy = {0};
    const finder_dir_id_t src[] = {csub, asub}, dst[] = {asub, csub};
    const char *names[] = {"OUTC.TXT", "OUTA.TXT"};
    const char *source[] = {"C payload\r\n", "A payload\r\n"};
    const char *before[] = {"A payload\r\n", "C payload\r\n"};
    for (int i = 0; i < 2; i++) {
        finder_move_result_t move = {.from_dir = src[i], .to_dir = dst[i]};
        strcpy(move.name, names[i]);
        unsigned writes = disks[0].writes + disks[1].writes;
        finder_win_status_t status = finder_copy_open(&copy, &move, 0);
        char lines[FINDER_ALERT_LINES][FINDER_ALERT_LINE_MAX];
        char prompt[FINDER_ALERT_LINES * FINDER_ALERT_LINE_MAX] = "";
        char expected[160];
        int n = finder_error_alert_text(status, move.name, lines);
        for (int k = 0; k < n; k++) {
            if (k) strcat(prompt, " ");
            strcat(prompt, lines[k]);
        }
        snprintf(expected, sizeof expected,
                 "An item named %s already exists in this location. "
                 "Do you want to replace it with the one you're copying?", names[i]);
        CHECK(strcmp(prompt, expected) == 0,
              "cross-volume replacement asks about the item being copied");
        CHECK(disks[0].writes + disks[1].writes == writes,
              "unapproved replacement writes no sectors");
        CHECK(finder_copy_open(&copy, &move, 1) == 0 && finder_copy_step(&copy, 5) == 5,
              "approved copy writes a partial stage on the destination");
        CHECK(finder_copy_close(&copy) == 0 &&
              has_payload(fs, dst[i], move.name, before[i]) &&
              has_payload(fs, src[i], move.name, source[i]),
              "cancel keeps source and predecessor in each direction");
        CHECK(finder_copy_open(&copy, &move, 1) == 0 && finder_copy_step(&copy, 5) == 5,
              "retry starts a fresh stage");
        disks[1-i].fail_reads = 1;
        int rc = finder_copy_step(&copy, 11);
        disks[1-i].fail_reads = 0;
        CHECK(rc < 0 && finder_copy_close(&copy) == 0 &&
              has_payload(fs, dst[i], move.name, before[i]),
              "source cut off after a partial stage keeps the predecessor");
        CHECK(finder_copy_open(&copy, &move, 1) == 0 && finder_copy_step(&copy, 11) == 11 &&
              finder_copy_commit(&copy) == 11 && finder_copy_close(&copy) == 0,
              "completed copy verifies and publishes on the named volume");
    }
    finder_move_result_t big = {.from_dir = csub, .to_dir = asub, .name = "BIG.DAT"};
    CHECK(finder_copy_open(&copy, &big, 1) == 0 &&
          finder_copy_step(&copy, copy.source.file_size) == FINDER_WIN_ERR_DISKFULL &&
          finder_copy_close(&copy) == 0,
          "a source larger than the destination's whole disk fills it and discards its stage");
}

/* Sunday 1 March 1992, 9:00:00, packed as DOS 3.30 does (Tech Ref
 * pp.5-12/13): what DOS MD stamps on the same image. */
static int fixed_clock(uint16_t *mtime,uint16_t *mdate)
{
    *mtime=(uint16_t)(9u<<11);
    *mdate=(uint16_t)(((1992u-1980u)<<9)|(3u<<5)|1u);
    return 1;
}
int main(int argc,char **argv)
{
    const finder_fs_t *fs=&g_finder_fs_binding;
    finder_dir_id_t aroot=finder_dir_make(0,0),asub=0,csub=0;
    seen_t s;
    uint8_t buf[64]; uint32_t got=0,slot=0,put=0;
    char trash[13];
    if(argc!=3 && (argc!=4 || (strcmp(argv[3],"--cold-replace") &&
                               strcmp(argv[3],"--late-write") &&
                               strcmp(argv[3],"--late-put-away")))) return 2;
    load(1,argv[1]); load(0,argv[2]);
    g_finder_vol=&vols[1]; g_finder_fat=fats[1]; g_finder_fat_len=fat_bytes(1);
    g_finder_secbuf=sector;
    if(argc==4 && !strcmp(argv[3],"--late-put-away")) {
        check_late_put_away(fs);
        store(1,argv[1]); store(0,argv[2]);
        return TEST_SUMMARY("test-finder-fs-late-put-away");
    }
    if(argc==4 && !strcmp(argv[3],"--late-write")) {
        check_late_write(fs);
        store(1,argv[1]); store(0,argv[2]);
        return TEST_SUMMARY("test-finder-fs-late-write");
    }
    if(argc==4) {
        check_cold_replace(fs);
        store(1,argv[1]); store(0,argv[2]);
        return TEST_SUMMARY("test-finder-fs-cold-replace");
    }
    memset(&s,0,sizeof s);
    CHECK(fs->enumerate(NULL,0,collect,&s)>=0 && has(&s,"CONLY.TXT",NULL) &&
          has(&s,"SUB",&csub) && !has(&s,"AONLY.TXT",NULL),
          "an untagged root is the system C:");
    memset(&s,0,sizeof s);
    CHECK(fs->enumerate(NULL,aroot,collect,&s)>=0 && has(&s,"AONLY.TXT",NULL) &&
          !has(&s,"CONLY.TXT",NULL) && has(&s,"SUB",&asub),
          "the A: root enumerates A:");
    CHECK(finder_dir_cluster(asub)==finder_dir_cluster(csub) && asub!=csub &&
          finder_dir_drive(asub,2)==0,
          "A:\\SUB keeps its A: identity although C:\\SUB has the same cluster");
    memset(buf,0,sizeof buf);
    CHECK(fs->read_partial(NULL,"FILE.TXT",asub,0,sizeof buf-1,buf,&got)==0 &&
          !strncmp((char *)buf,"A payload",9),"A:\\SUB\\FILE.TXT reads A: bytes");
    CHECK(fs->dir_ident(NULL,asub,aroot,"SUB")==0,"A:\\SUB is identified on A:");
    CHECK(fs->dir_ident(NULL,asub,0,"SUB")!=0,"a parent on another volume is stale");
    desktop_db_set_clock(fixed_clock);   /* mtools reads the stamp back */
    CHECK(fs->mkdir(NULL,"NEWA",aroot)==0,"New Folder in the A: root");
    CHECK(fs->create(NULL,"NEW.TXT",asub,&slot)==0 &&
          fs->write_partial(NULL,asub,slot,0,(const uint8_t *)"written on A\r\n",14,&put)==0 &&
          put==14,"create and write A:\\SUB\\NEW.TXT");
    CHECK(fs->move(NULL,"AONLY.TXT",aroot,"AONLY.TXT",asub)==0,"move A:\\AONLY.TXT into A:\\SUB");
    CHECK(fs->unlink(NULL,"GONE.TXT",asub)==0,"delete A:\\SUB\\GONE.TXT");
    CHECK(fs->trash_name(NULL,"FILE.TXT",asub,trash)==0,"Trash name probe on A:");
    unsigned before=disks[1].writes+disks[0].writes;
    CHECK(fs->move(NULL,"CONLY.TXT",0,"CONLY.TXT",aroot)!=0 &&
          disks[1].writes+disks[0].writes==before,
          "a move between volumes is refused before any write");
    CHECK(fs->mkdir(NULL,"NEWC",0)==0,"New Folder in the system root still writes C:");
    memset(&s,0,sizeof s);
    finder_dir_id_t data_in = FINDER_DIR_INVALID;
    CHECK(fs->enumerate(NULL,aroot,collect,&s)>=0 && has(&s,"DATAIN",&data_in),
          "independent A: origin directory is present");
    check_trash(fs, finder_dir_make(2, finder_dir_cluster(csub)), data_in);
    check_copy_drop(fs, csub, asub);
    check_copy_disk(fs, csub, asub);
    store(1,argv[1]); store(0,argv[2]);
    return TEST_SUMMARY("test-finder-fs-volumes");
}
