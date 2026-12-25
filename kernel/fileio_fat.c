/* fileio_fat.c -- FAT12-backed INT 21h file backend (beads initech-0qh; epic
 * initech-6qy -- multi-tenant positioned file I/O).
 *
 * THE ARTIFACT (the repository contract): shipped InitechDOS kernel code, freestanding
 * (only <stdint.h>). This is the concrete int21_file_backend_t the kernel binds
 * after a successful FAT12 mount: it bridges the host-testable INT 21h dispatch
 * logic (os/initechdos/int21.c) to the mounted volume (os/initechdos/fat12.c over
 * os/initechdos/ata.c). int21.c owns the SFT/JFT slots, the PER-HANDLE file offset,
 * and the DTA find-data write; THIS file owns the volume, the POSITIONED
 * cluster-chain read/write, and root-directory enumeration. It is NOT
 * host-testable (it would pull fat12.c + the volume into the unit oracle); the
 * host oracle (test_fileio.c) binds an in-memory MOCK backend instead. The
 * end-to-end FAT path is validated on the emulator (test-type / test-dir /
 * test-fatwrite / test-multiopen).
 *
 * Ref (the repository contract): docs/research/fs-mount-sft-ground-truth.md Sec 4.1 (OPEN =
 *   locate), Sec 4.2 (positioned READ), Sec 4.5 (FINDFIRST/NEXT dir
 *   enumeration); os/initechdos/fat12.h (fat12_find / fat12_read_partial /
 *   fat12_write_partial / fat12_create / fat12_unlink / fat12_read_root_dir /
 *   fat12_read_fat); kernel/include/dos_structs.h (dir_entry_t). the repository contract (oracle),
 *   the repository contract (artifact = C), the repository contract (fail loud), the repository contract (deterministic), the repository contract
 *   (ASCII).
 *
 * MULTI-TENANT, POSITIONED, STATELESS (beads initech-0qh): the single whole-file
 * buffer is GONE. open() merely LOCATES a file (fat12_find) and returns its dir
 * entry + root-dir slot; the SFT slot in int21.c carries the position and the
 * dir_entry copy, so any number of files may be open at once -- each its own SFT
 * slot -- and a >64 KiB file is served slice-by-slice with NO whole-file buffer.
 * read_at()/write_at() are positioned over the cluster chain via
 * fat12_read_partial / fat12_write_partial (both differential-proven vs mtools +
 * a python reference, test-fat-partial / test-fat-write-partial).
 *
 * SHARED SCRATCH (cooperative, single-threaded): the dispatcher runs sequential
 * INT 21h calls (no preemption -- PRD non-goal), so ONE shared cluster/sector
 * scratch (g_sector/g_cluster) is safe BETWEEN calls. Per-call reentrancy
 * hardening (an IRQ-issued INT 21h landing mid-call) is beads initech-xk2 -- out
 * of scope here, and the IRQ handlers touch no dispatcher state today.
 *
 * SAME-FILE COHERENCE CAVEAT (documented): each handle holds its OWN copy of the
 * dir_entry (size/start_cluster). Two handles open on the SAME file do not see
 * each other's writes until re-opened; concurrent write-sharing of one file is
 * not a goal (real DOS shares the SFT entry per path -- a future bead). Distinct
 * files are fully independent, which is what InitechBase (.dbf + .mdx) needs.
 */

#include "fileio_fat.h"
#include "fat_path.h"
#include "fat12.h"
#include "int21.h"
#include "dos_structs.h"  /* dir_entry_t */

/* Standalone read-only FAT consumers bind only the original file callbacks.
 * The resident dispatcher supplies this optional extension; without it there
 * is no replace entry to call, rather than a stub claiming success. */
extern void int21_set_file_replace_backend(uint16_t (*replace)(const char *,
                        const char *, uint16_t, uint16_t *)) __attribute__((weak));
extern void int21_set_verify_sink(void (*sink)(int on)) __attribute__((weak));
/* Without the dispatcher there is no program to end either. */
extern void int21_abort_hold(void) __attribute__((weak));
extern void int21_abort_release(void) __attribute__((weak));
extern int int21_restoring_drive(void) __attribute__((weak));

/* DOS error codes returned to int21.c (the same set int21.h uses). */
#define FILEIO_ERR_FILE_NOT_FOUND  0x0002u
#define FILEIO_ERR_PATH_NOT_FOUND  0x0003u
#define FILEIO_ERR_TOO_MANY_OPEN   0x0004u
#define FILEIO_ERR_ACCESS_DENIED   0x0005u
#define FILEIO_ERR_GENERAL_FAILURE 0x001Fu /* IBM DOS 3.30 TR p.6-42 */

/* The maximum path the resolve seam copies into a stack buffer (beads
 * initech-mzxa). The int21.c side already bounds the ASCIIZ path to
 * INT21_PATH_SCAN_MAX (128) before calling resolve, so a small margin over that
 * is enough; an overlength path never reaches here. */
#define FILEIO_PATH_MAX  130u

/* DEC-18 / initech-slvd: independent mounted-volume caches. Cooperative
 * calls share sector scratch only; FAT contents and windows belong to a volume.
 * Ref: ADR-0003 DEC-07a/18; IBM DOS 3.30 TR pp5-4..11. */
typedef struct {
    fat12_volume_t *vol;
    uint8_t fat[FAT12_WHOLE_FAT_MAX]; /* initech-e1gio: stage2's 16-sector limit */
    uint32_t fat_len;
    const blockdev_t *fat_reload;
    fat12_fat_window_t window;
    uint8_t metadata_uncertain;
    fat12_undo_entry_t undo_entry;
    uint8_t window_buf[2u * BLOCKDEV_SECTOR_SIZE];
} fileio_mount_t;
static fileio_mount_t g_mounts[3]; /* A, C, D; B is unassigned. */
static fileio_mount_t *g_mount = &g_mounts[0];
static int g_system_drive = -1;
#define g_vol (g_mount->vol)
#define g_fat (g_mount->fat)
#define g_fat_len (g_mount->fat_len)

static int mount_ready(fileio_mount_t *m)
{
    if (!m->vol || (m->metadata_uncertain & FAT12_UNDO_BLOCKED)) return 0;
    if (m->metadata_uncertain &&
        fat12_finish_undo(m->vol, m->fat, m->fat_len)) return 0;
    if (m->fat_reload) {
        fat12_volume_t raw = *m->vol;
        raw.dev = m->fat_reload;
        if (fat12_read_fat(&raw, m->fat, m->fat_len)) return 0;
        m->fat_reload = 0;
    }
    return 1;
}

static int fat_select_drive(unsigned letter)
{
    if (letter == 1u || letter > 3u) return 0;
    unsigned slot = letter ? letter - 1u : 0u;
    /* The default drive put back before a call: that call may use no file,
     * so it does not wait for a drive with an undo left to finish. */
    if (int21_restoring_drive && int21_restoring_drive()) {
        if (!g_mounts[slot].vol) return 0;
    } else if (!mount_ready(&g_mounts[slot])) return 0;
    g_mount = &g_mounts[slot];
    return 1;
}

/* Shared scratch (cooperative, single-threaded -- safe between sequential INT
 * 21h calls; see file header). `g_sector` (>=512) is the fat12_find /
 * root-dir-enumeration / dir-entry-RMW scratch; `g_cluster`
 * (512 bytes; streamed sectors per IBM DOS 3.30 TR p5-8) is the read/write
 * cluster scratch. Neither buffers a whole file. */
static uint8_t  g_sector[BLOCKDEV_SECTOR_SIZE];
static uint8_t  g_cluster[BLOCKDEV_SECTOR_SIZE];

/* DOS path parsing precedes the strict FAT field encoder. Genuine raw
 * AH=3Ch/3Dh records in tests/fixtures/raw-name33 prove 8/3 truncation,
 * spaces ending a field, and ignored wildcard characters beyond its width.
 * Punctuation and a second dot still refuse even beyond that width. */
static int dos_name83(const char *input, char output[13])
{
    unsigned used=0, count=0, extension=0, ended=0, base=0;
    for (unsigned i=0; i<128u; i++) {
        unsigned char c=(unsigned char)input[i];
        if (!c) {
            output[used]='\0';
            return base!=0;
        }
        if (c<32u || c=='"' || c=='+' || c==',' || c=='/' || c==';' ||
            c=='<' || c=='=' || c=='>' || c=='[' || c==']' || c=='|' ||
            c=='\\' || c==':') return 0;
        if (c=='.') {
            if (extension || !base) return 0;
            extension=1; count=0; ended=0; output[used++]='.';
        } else if (c==' ') {
            ended=1;
        } else if (!ended && count<(extension ? 3u : 8u)) {
            if (c=='*' || c=='?') return 0;
            output[used++]=(char)c;
            count++;
            if (!extension) base++;
        }
    }
    return 0; /* unterminated input never reaches the disk */
}

/* Normalize each directory component independently, retaining separators and
 * the structural dot components consumed by fat12_resolve_path_from. */
static int dos_directory_path(const char *input, char output[FILEIO_PATH_MAX])
{
    unsigned length=0, used=0, start=0;
    while (length<128u && input[length]) length++;
    if (length==128u) return 0;
    if (length>=2u && input[1]==':') {
        output[used++]=input[0]; output[used++]=':'; start=2;
    }
    while (start<length) {
        if (input[start]=='\\') { output[used++]='\\'; start++; continue; }
        unsigned end=start;
        while (end<length && input[end]!='\\') end++;
        unsigned size=end-start;
        char component[FILEIO_PATH_MAX], name[13];
        for (unsigned i=0;i<size;i++) component[i]=input[start+i];
        component[size]='\0';
        if ((size==1u && component[0]=='.') ||
            (size==2u && component[0]=='.' && component[1]=='.')) {
            for (unsigned i=0;i<size;i++) output[used++]=component[i];
        } else {
            if (!dos_name83(component,name)) return 0;
            for (unsigned i=0;name[i];i++) output[used++]=name[i];
        }
        start=end;
    }
    output[used]='\0';
    return 1;
}

/* ------------------------------------------------------------------------ *
 * Directory leaf lookup (beads initech-mzxa READ side; initech-zs24 WRITE side).
 * fat12_find_slot_in locates the bare 8.3 `name83` in the directory whose first
 * data cluster is `dir_start` (0 == the fixed root) and returns BOTH the matched
 * entry AND its dir-entry slot WITHIN that directory -- the root-dir-region index
 * for the root, the linear cluster-chain index for a subdir. The slot is what a
 * later positioned write_at() / refresh uses to write-back the entry in place, so
 * a subdir file is now fully WRITE-addressable (initech-zs24 lifted the READ-only
 * out_slot==0 restriction). dir_start==0 keeps the root path byte-identical.
 * ------------------------------------------------------------------------ */

/* Locate the bare 8.3 `name83` inside the directory whose first data cluster is
 * `dir_start` (0 == the fixed root) and return its entry + its slot WITHIN that
 * directory. Returns 0 on success (out_entry/out_slot set), or
 * FILEIO_ERR_FILE_NOT_FOUND. */
static uint16_t locate_in_dir(const char *name83, uint16_t dir_start,
                              dir_entry_t *out_entry, uint32_t *out_slot)
{
    char name[13];
    if (!dos_name83(name83,name)) return FILEIO_ERR_FILE_NOT_FOUND;
    dir_entry_t de;
    uint32_t    slot = 0;
    int rc = fat12_find_slot_in(g_vol, g_fat, g_fat_len, dir_start, g_sector,
                                name, &de, &slot);
    if (rc != FAT12_OK)
        return rc == FAT12_ERR_NOT_FOUND ? FILEIO_ERR_FILE_NOT_FOUND
                                        : FILEIO_ERR_GENERAL_FAILURE;
    *out_entry = de;
    *out_slot  = slot;
    return 0u;
}

/* ------------------------------------------------------------------------ *
 * Backend vtable implementations (positioned, stateless).
 * ------------------------------------------------------------------------ */

/* OPEN: LOCATE the named file in the directory `dir_start_cluster` (0 == root;
 * beads initech-mzxa) -- NO whole-file read. Return its dir entry + (root) slot;
 * the SFT slot (int21.c) carries the position. Any number of files may be open
 * at once (each its own SFT slot). */
static uint16_t fat_open(const char *name83, uint16_t dir_start_cluster,
                         dir_entry_t *out_entry, uint32_t *out_slot)
{
    if (g_vol == 0) {
        return FILEIO_ERR_FILE_NOT_FOUND;   /* no volume -> as if absent */
    }
    return locate_in_dir(name83, dir_start_cluster, out_entry, out_slot);
}

/* READ_AT: positioned read over the cluster chain (fat12_read_partial). No
 * whole-file buffer; `e` is the per-handle dir entry copy, `offset` the
 * per-handle position. A read at/after EOF returns 0 bytes cleanly. */
static uint16_t fat_read_at(const dir_entry_t *e, uint32_t offset,
                            uint8_t *buf, uint32_t len, uint32_t *out_read)
{
    if (g_vol == 0) {
        *out_read = 0u;
        return FILEIO_ERR_FILE_NOT_FOUND;
    }
    uint32_t got = 0u;
    int rc = fat12_read_partial(g_vol, g_fat, g_fat_len, e, offset, len,
                                buf, g_cluster, &got);
    if (rc != FAT12_OK) {
        *out_read = 0u;
        /* The handle already names a file. I/O/chain failure is not absence.
         * General failure is a deliberate primary-code policy. An INT 24h
         * Fail becomes AX=5 and AH=59h 53h at the INT 21h dispatch
         * (kernel/tests/fixtures/critical33/probe.txt). */
        return FILEIO_ERR_GENERAL_FAILURE;
    }
    *out_read = got;
    return 0u;
}

/* Cookie for the indexed dir-entry visitor: find the `target`-th surviving
 * entry and copy it out. fat12_read_root_dir invokes the callback for each
 * surviving (non-free, non-deleted, non-LFN) entry in order; we count to
 * `target` and stop. */
typedef struct {
    uint32_t    target;   /* the 0-based index we want                  */
    uint32_t    seen;     /* surviving entries seen so far              */
    dir_entry_t out;      /* the matched entry (valid when found==1)    */
    int         found;    /* 1 once the target index is matched         */
} dir_index_cookie_t;

static int dir_index_cb(const dir_entry_t *e, void *user)
{
    dir_index_cookie_t *c = (dir_index_cookie_t *)user;
    if (c->seen == c->target) {
        c->out   = *e;       /* struct copy (the entry lives in g_sector) */
        c->found = 1;
        return 1;            /* stop enumeration early */
    }
    c->seen++;
    return 0;                /* continue */
}

static uint16_t fat_dir_entry(uint32_t index, uint16_t dir_start_cluster,
                              dir_entry_t *out_entry, int *out_found)
{
    *out_found = 0;
    if (g_vol == 0) {
        return 0u;           /* no volume -> empty directory (not an error) */
    }

    dir_index_cookie_t c;
    c.target = index;
    c.seen   = 0;
    c.found  = 0;

    /* Enumerate the requested directory: the fixed root (dir_start==0) verbatim
     * via fat12_read_root_dir (byte-identical to the prior behavior), or a
     * SUBDIRECTORY cluster chain (dir_start!=0) via fat12_read_dir (Layer 1,
     * beads initech-mzxa). fat12_read_dir delegates the root case to
     * fat12_read_root_dir, so a single fat12_read_dir(dir) call would also work,
     * but keeping the explicit root path makes the root==0 contract obvious. */
    int rc;
    if (dir_start_cluster == 0u) {
        rc = fat12_read_root_dir(g_vol, g_sector, dir_index_cb, &c);
    } else {
        fat12_dir_t dir;
        dir.is_root       = 0;
        dir.start_cluster = dir_start_cluster;
        rc = fat12_read_dir(g_vol, &dir, g_sector, g_fat, g_fat_len,
                            dir_index_cb, &c);
    }
    /* fat12_read_root_dir / fat12_read_dir return FAT12_OK after a full scan, or
     * the callback's non-zero early-stop value (our cb returns 1 on a hit). A
     * negative rc is a real backend read error. */
    if (rc < 0) {
        return FILEIO_ERR_GENERAL_FAILURE;
    }
    if (c.found) {
        *out_entry = c.out;
        *out_found = 1;
    }
    return 0u;
}

/* ---- WRITE backend (beads initech-0qh, positioned) ------------------------ *
 * CREATE: create/truncate the file on disk (size 0), return its dir entry +
 * root-dir slot. WRITE_AT: positioned write over the chain (fat12_write_partial)
 * -- overwrite/extend/zero-fill-hole, both-FAT sync, allocate-then-commit
 * disk-full rollback; commits to disk per call (no deferred flush) and returns
 * the UPDATED dir entry so the caller refreshes its SFT copy. UNLINK: delete the
 * file + free its chain. All go through the oracle-green fat12.c write
 * functions over the mounted volume. */

static uint16_t fat_create_attr(const char *name83, uint16_t dir_start_cluster,
                                uint8_t attr, dir_entry_t *out_entry, uint32_t *out_slot)
{
    char name[13];
    if (!dos_name83(name83,name)) return FILEIO_ERR_FILE_NOT_FOUND;
    name83=name;
    if (g_vol == 0 || g_vol->fat_type != FAT_TYPE_FAT12 || g_vol->dev == 0 || g_vol->dev->write_sectors == 0) {
        return FILEIO_ERR_ACCESS_DENIED;   /* read-only / no volume */
    }
    /* CREATE inside a SUBDIRECTORY (dir_start_cluster != 0) is now supported
     * (beads initech-zs24): fat12_create scans + write-backs down the parent's
     * cluster chain, growing the subdir by a cluster if it is full. dir_start==0
     * keeps the root path byte-identical. The g_cluster scratch doubles as the
     * directory-grow zero-fill buffer (only touched on a subdir-full grow, never
     * on a root create or a non-full subdir). */
    uint16_t parent = dir_start_cluster;

    dir_entry_t de;
    uint32_t    slot = 0;
    /* Genuine DOS 3.30 (tests/fixtures/create-attrs33): CREATE over a hidden
     * or system file is refused unless CX carries the same bits. Refuse
     * before the truncating create touches the entry or its chain. */
    int found = fat12_find_slot_in(g_vol, g_fat, g_fat_len, parent, g_sector,
                                   name83, &de, &slot);
    if (found == FAT12_OK &&
        (de.attribute & (DIR_ATTR_HIDDEN | DIR_ATTR_SYSTEM) & (uint8_t)~attr) != 0u)
        return FILEIO_ERR_ACCESS_DENIED;
    if (found != FAT12_OK && found != FAT12_ERR_NOT_FOUND)
        return FILEIO_ERR_ACCESS_DENIED;
    uint16_t mtime = FAT12_FIXED_MTIME, mdate = FAT12_FIXED_MDATE;
    (void)int21_file_stamp(&mtime, &mdate);
    /* A second timestamp write after successful truncation could fail after
     * the original allocation was freed. Stamp in the rollback boundary.
     * Ref: IBM DOS 3.30 TR pp.5-12/13; initech-rg6d5. */
    int rc = fat12_create_timed(g_vol, g_fat, g_fat_len, name83, attr,
                                parent, g_sector, g_cluster, &de, &slot, mtime, mdate);
    if (rc == FAT12_ERR_DIR_FULL) {
        return FILEIO_ERR_ACCESS_DENIED;   /* genuine DOS33 rootfull capture */
    }
    if (rc != FAT12_OK) {
        return FILEIO_ERR_ACCESS_DENIED;   /* bad name / write error */
    }

    *out_entry = de;
    *out_slot  = slot;
    return 0u;
}

static uint16_t fat_create(const char *name83, uint16_t dir_start_cluster,
                           dir_entry_t *out_entry, uint32_t *out_slot)
{
    return fat_create_attr(name83, dir_start_cluster, DIR_ATTR_ARCHIVE, out_entry, out_slot);
}

static uint16_t write_handle(int creator, uint16_t dir_start, uint32_t slot, uint32_t offset,
                             const uint8_t *data, uint32_t len,
                             uint32_t *out_written, dir_entry_t *out_entry)
{
    if (g_vol == 0 || g_vol->fat_type != FAT_TYPE_FAT12 || g_vol->dev == 0 || g_vol->dev->write_sectors == 0) {
        *out_written = 0u;
        return FILEIO_ERR_ACCESS_DENIED;
    }

    uint32_t wrote = 0u;
    /* dwbl: each call commits its runtime last-write stamp; explicit AH=57h
     * stays authoritative until the next write. The stamp rides in the
     * call's own directory write (initech-loy1q). Ref: IBM DOS 3.30 Tech
     * Ref pp.5-12/13,6-136/139; ADR-0003 Appendix A/B.1. */
    uint16_t time, date;
    int rc = int21_file_stamp(&time, &date)
        ? fat12_write_stamped(g_vol, g_fat, g_fat_len, dir_start, slot, offset,
                              data, len, g_sector, g_cluster, &wrote, creator,
                              time, date)
        : (creator ? fat12_write_partial_owner : fat12_write_partial)(
              g_vol, g_fat, g_fat_len, dir_start, slot, offset, data, len,
              g_sector, g_cluster, &wrote);
    if (rc != FAT12_OK) {
        *out_written = 0u;
        /* IBM DOS 3.30 Technical Reference pp. 6-139/6-140, AH=40h:
         * no space returns CF clear with fewer bytes written. FAT has rolled
         * back allocation, so this refusal transferred zero bytes. */
        if (rc == FAT12_ERR_NO_SPACE) return 0u;
        if (rc == FAT12_ERR_WRITE || rc == FAT12_ERR_READ) return 0x001Du;
        return FILEIO_ERR_ACCESS_DENIED;
    }
    *out_written = wrote;

    /* Re-read the (now-patched) dir entry at the same slot OF THE SAME DIRECTORY
     * so the caller refreshes the SFT copy's size + start_cluster
     * (fat12_write_partial patched them on disk). For a subdir the slot is
     * cluster-chain-addressed (dir_start != 0); dir_start==0 is the root path. */
    {
        dir_entry_t de;
        int rc2 = fat12_read_dir_entry_in(g_vol, g_fat, g_fat_len, dir_start,
                                          g_sector, slot, &de);
        if (rc2 == FAT12_OK) {
            *out_entry = de;
        } else {
            /* Do not acknowledge bytes while leaving the same handle with
             * stale size/start metadata (initech-knlbk, TR pp.6-137..140). */
            *out_written = 0u;
            return FILEIO_ERR_GENERAL_FAILURE;
        }
    }
    return 0u;
}

static uint16_t fat_write_at(uint16_t dir_start, uint32_t slot, uint32_t offset,
                             const uint8_t *data, uint32_t len,
                             uint32_t *out_written, dir_entry_t *out_entry)
{
    return write_handle(0, dir_start, slot, offset, data, len, out_written, out_entry);
}

static uint16_t fat_write_created(uint16_t dir_start, uint32_t slot, uint32_t offset,
                                  const uint8_t *data, uint32_t len,
                                  uint32_t *out_written, dir_entry_t *out_entry)
{
    return write_handle(1, dir_start, slot, offset, data, len, out_written, out_entry);
}

/* CLOSE: no-op with per-call flushing (write_at commits immediately). The hook
 * is kept for symmetry / a future deferred-buffering write model. */
static void fat_close(uint32_t slot)
{
    (void)slot;
}

/* SET_TIME (beads initech-qekc; AH=57h AL=01h SET FILE DATE/TIME): patch the
 * packed mtime/mdate of the dir entry at slot `slot` of the directory at
 * `dir_start` (0 == root) and FLUSH IMMEDIATELY (parity with the per-call
 * write_at commit). Delegates to the single fat12 primitive, which re-reads the
 * entry, overwrites ONLY the two packed words, and writes it back. A read-only
 * volume (no write_sectors) -> access denied. */
static uint16_t fat_set_time(uint16_t dir_start, uint32_t slot,
                             uint16_t mtime, uint16_t mdate)
{
    if (g_vol == 0 || g_vol->fat_type != FAT_TYPE_FAT12 || g_vol->dev == 0 || g_vol->dev->write_sectors == 0) {
        return FILEIO_ERR_ACCESS_DENIED;
    }
    int rc = fat12_set_dirent_time(g_vol, g_fat, g_fat_len, dir_start, slot,
                                   mtime, mdate, g_sector);
    if (rc != FAT12_OK) {
        return FILEIO_ERR_ACCESS_DENIED;   /* read/chain/write error */
    }
    return 0u;
}

/* CHMOD (beads initech-b53d; AH=43h GET/SET FILE ATTRIBUTES): GET (set==0) reads
 * the attribute byte of `name83` in directory `dir_start_cluster` (0 == root)
 * into *io_attr; SET (set==1) writes *io_attr as the new attribute byte. Both
 * delegate to the fat12 primitives, which scan the directory (subdir-aware) and,
 * for SET, write back ONLY the attribute byte (mtime/mdate preserved -- the repository contract).
 * GET works on a read-only volume and reports a directory/volume-label entry's
 * real attribute byte (CX=0x10 for a subdir) -- it does NOT reject (RBIL AX=4300h
 * has no directory exclusion; the reject is SET-only). A SET requires a writable
 * volume else access-denied. The fat12 access-denied (a SET dir/vol-label target,
 * or a SET attr that re-types the entry) maps to 0x0005; not-found maps to
 * 0x0002. */
static uint16_t fat_chmod(const char *name83, uint16_t dir_start_cluster,
                          int set, uint8_t *io_attr)
{
	char name[13];
	if (!dos_name83(name83,name)) return FILEIO_ERR_FILE_NOT_FOUND;
	name83=name;
	int rc;

	if (io_attr == 0) {
		return FILEIO_ERR_ACCESS_DENIED;
	}
	if (set == 0) {
		/* GET: read-only -- only needs the volume mounted + readable. */
		if (g_vol == 0) {
			return FILEIO_ERR_FILE_NOT_FOUND;   /* no volume -> as if absent */
		}
		rc = fat12_get_attr(g_vol, g_fat, g_fat_len, name83, dir_start_cluster,
		                    g_sector, io_attr);
	} else {
		/* SET: requires a writable backend (the repository contract: never a silent no-op). */
		if (g_vol == 0 || g_vol->fat_type != FAT_TYPE_FAT12 || g_vol->dev == 0 || g_vol->dev->write_sectors == 0) {
			return FILEIO_ERR_ACCESS_DENIED;
		}
		rc = fat12_set_attr(g_vol, g_fat, g_fat_len, name83, dir_start_cluster,
		                    *io_attr, g_sector);
	}
	if (rc == FAT12_ERR_NOT_FOUND) {
		return FILEIO_ERR_FILE_NOT_FOUND;       /* 0x0002 */
	}
	if (rc != FAT12_OK) {
		return FILEIO_ERR_ACCESS_DENIED;        /* 0x0005 (dir/vol-label / write) */
	}
	return 0u;
}

static uint16_t fat_unlink(const char *name83, uint16_t dir_start_cluster)
{
    char name[13];
    if (!dos_name83(name83,name)) return FILEIO_ERR_FILE_NOT_FOUND;
    name83=name;
    if (g_vol == 0 || g_vol->fat_type != FAT_TYPE_FAT12 || g_vol->dev == 0 || g_vol->dev->write_sectors == 0) {
        return FILEIO_ERR_ACCESS_DENIED;
    }
    /* UNLINK inside a SUBDIRECTORY (dir_start_cluster != 0) is now supported
     * (beads initech-zs24): fat12_unlink scans + marks the entry deleted down the
     * parent's cluster chain. dir_start==0 keeps the root path byte-identical. */
    {
        int rc = fat12_unlink(g_vol, g_fat, g_fat_len, name83,
                              dir_start_cluster, g_sector);
        if (rc == FAT12_ERR_NOT_FOUND) {
            return FILEIO_ERR_FILE_NOT_FOUND;
        }
        if (rc != FAT12_OK) {
            return FILEIO_ERR_ACCESS_DENIED;
        }
    }
    return 0u;
}

/* RENAME (AH=56h, SAME-directory dir-entry rename; beads initech-gnrc): rename
 * the 8.3 file `old83` to `new83` within the directory `old_dir` (0 == root). The
 * dispatcher already rejected the cross-directory case (old_dir != new_dir ->
 * 0x0011 NOT_SAME_DEVICE) BEFORE this seam, so old_dir == new_dir holds; both are
 * passed for symmetry (and a future cross-dir MOVE, beads initech-ycb3). The
 * backend forwards old_dir to fat12_rename, which scans + name-field-rewrites down
 * the parent's cluster chain (dir_start==0 keeps the root path byte-identical).
 * fat12_rename maps:
 *   FAT12_ERR_NOT_FOUND -> 0x0002 (source missing -- DOS RENAME not-found);
 *   FAT12_ERR_EXISTS    -> 0x0005 (dest name already present -- access denied);
 *   FAT12_ERR_ACCESS    -> 0x0005 (a directory/volume-label source);
 *   FAT12_OK            -> 0;
 *   any other error     -> 0x0005 (write error). */
static uint16_t fat_rename(const char *old83, uint16_t old_dir,
                           const char *new83, uint16_t new_dir)
{
    char old_name[13], new_name[13];
    if (!dos_name83(old83,old_name) || !dos_name83(new83,new_name))
        return FILEIO_ERR_FILE_NOT_FOUND;
    old83=old_name; new83=new_name;
    if (g_vol == 0 || g_vol->fat_type != FAT_TYPE_FAT12 || g_vol->dev == 0 || g_vol->dev->write_sectors == 0) {
        return FILEIO_ERR_ACCESS_DENIED;   /* read-only / no volume */
    }
    /* old_dir == new_dir is guaranteed by the dispatcher (cross-dir -> 0x0011);
     * the cross-dir MOVE that would use new_dir is deferred (beads initech-ycb3). */
    (void)new_dir;
    int rc = fat12_rename(g_vol, g_fat, g_fat_len, old83, new83, old_dir,
                          g_sector);
    if (rc == FAT12_OK) {
        return 0u;
    }
    if (rc == FAT12_ERR_NOT_FOUND) {
        return FILEIO_ERR_FILE_NOT_FOUND;   /* 0x0002 source missing */
    }
    /* EXISTS (dest present), ACCESS (dir/vol-label source), or a write error all
     * map to DOS access-denied for RENAME (0x0005). */
    return FILEIO_ERR_ACCESS_DENIED;
}

/* MKDIR (AH=39h CREATE DIRECTORY): create the new subdirectory `name83` in the
 * directory `dir_start_cluster` (0 == root). A NON-ROOT parent is now supported
 * (beads initech-m0bp): fat12_mkdir scans + write-backs down the parent's
 * cluster chain, GROWING the parent subdir by a cluster if it is full. The INT21
 * dispatch already resolved the parent path to dir_start_cluster, so the backend
 * just forwards it. The g_cluster scratch is the parent-grow zero-fill buffer
 * (DISTINCT from the g_sector scratch fat12_mkdir uses to zero-fill the NEW
 * dir's cluster + RMW the parent entry -- they MUST be different live buffers).
 * fat12_mkdir maps:
 *   FAT12_ERR_EXISTS    -> 0x0005 (DOS MKDIR-exists);
 *   FAT12_ERR_DIR_FULL  -> 0x0005 (parent dir full -- access denied for MKDIR);
 *   FAT12_OK            -> 0;
 *   any other error     -> 0x0005 (bad name / no space / write error). */
static uint16_t fat_mkdir(const char *name83, uint16_t dir_start_cluster)
{
    char name[13];
    if (!dos_name83(name83,name)) return FILEIO_ERR_ACCESS_DENIED;
    name83=name;
    if (g_vol == 0 || g_vol->fat_type != FAT_TYPE_FAT12 || g_vol->dev == 0 || g_vol->dev->write_sectors == 0) {
        return FILEIO_ERR_ACCESS_DENIED;   /* read-only / no volume */
    }
    uint16_t mtime=FAT12_FIXED_MTIME, mdate=FAT12_FIXED_MDATE;
    (void)int21_file_stamp(&mtime,&mdate);
    /* No fallible timestamp writes may follow a committed allocation. */
    int rc = fat12_mkdir_timed(g_vol, g_fat, g_fat_len, name83, dir_start_cluster,
                               g_sector, g_cluster, mtime, mdate);
    if (rc == FAT12_OK) return 0u;
    /* Every failure mode maps to ACCESS_DENIED for DOS MKDIR (name exists, dir
     * full, full volume, bad name, write error). */
    return FILEIO_ERR_ACCESS_DENIED;
}

/* RMDIR (AH=3Ah REMOVE DIRECTORY): remove the EMPTY subdirectory `name83` from
 * the directory `dir_start_cluster` (0 == root). A NON-ROOT parent is now
 * supported (beads initech-m0bp): fat12_rmdir scans + marks the entry deleted
 * down the parent's cluster chain (the empty-check already enumerates the
 * TARGET's chain). The INT21 dispatch resolved the parent to dir_start_cluster;
 * the backend forwards it. RMDIR never grows the parent, so no cluster_buf is
 * needed. fat12_rmdir maps:
 *   FAT12_ERR_NOT_FOUND -> 0x0003 (missing dir / not a directory -- DOS RMDIR
 *                          path-not-found);
 *   FAT12_ERR_NOT_EMPTY -> 0x0005 (DOS RMDIR of a non-empty directory);
 *   FAT12_OK            -> 0;
 *   any other error     -> 0x0005 (write error). */
static uint16_t fat_rmdir(const char *name83, uint16_t dir_start_cluster)
{
    char name[13];
    if (!dos_name83(name83,name)) return FILEIO_ERR_PATH_NOT_FOUND;
    name83=name;
    if (g_vol == 0 || g_vol->fat_type != FAT_TYPE_FAT12 || g_vol->dev == 0 || g_vol->dev->write_sectors == 0) {
        return FILEIO_ERR_ACCESS_DENIED;
    }
    int rc = fat12_rmdir(g_vol, g_fat, g_fat_len, name83, dir_start_cluster,
                         g_sector);
    if (rc == FAT12_OK) {
        return 0u;
    }
    if (rc == FAT12_ERR_NOT_FOUND) {
        return FILEIO_ERR_PATH_NOT_FOUND;  /* missing dir / not a directory */
    }
    if (rc == FAT12_ERR_NOT_EMPTY) {
        return FILEIO_ERR_ACCESS_DENIED;   /* non-empty -- DOS RMDIR-non-empty */
    }
    return FILEIO_ERR_ACCESS_DENIED;       /* write error */
}

/* FREESPACE (AH=36h GET DISK FREE SPACE): report the volume geometry + free
 * clusters. Walk the cached whole-FAT (g_fat) once, decoding each data cluster's
 * 12-bit entry and counting the free (0x000) ones. The geometry comes from the
 * mounted BPB / derived volume fields. All four out-values are clamped to 16 bits
 * (the AH=36h registers are 16-bit); a 1.44 MB FAT12 has 2847 data clusters and
 * 512-byte sectors so nothing overflows. Returns 0 on success, non-zero with no
 * volume mounted. Ref (the repository contract): Microsoft FAT spec (free=0x000); DOS 3.3 PRM
 * AH=36h; os/initechdos/fat12.h (fat12_next_cluster / fat12_is_free). */
static uint16_t fat_freespace(uint16_t *out_spc, uint16_t *out_bps,
                              uint16_t *out_total_clus, uint16_t *out_free_clus)
{
    /* A mount is valid with EITHER a whole-FAT buffer (FAT12, g_fat_len > 0) OR a
     * windowed FAT reader (FAT16, g_vol->fat_window != 0; beads initech-d27i).
     * The decode below routes through whichever is installed (fat12_next_cluster
     * ignores g_fat/g_fat_len when a window is set). */
    if (g_vol == 0 || (g_fat_len == 0u && g_vol->fat_window == 0)) {
        return 1u;   /* no volume mounted -> invalid drive (AX=0xFFFF) */
    }

    uint32_t total = g_vol->total_clusters;
    uint32_t freec = 0u;

    /* Data clusters are numbered 2 .. (total_clusters + 1). Decode each FAT
     * entry; count the free ones. fat12_next_cluster returns the raw 12-bit
     * value; fat12_is_free tests == 0x000. */
    for (uint32_t c = FAT12_FIRST_DATA_CLUSTER;
         c < FAT12_FIRST_DATA_CLUSTER + total; c++) {
        uint16_t v = 0u;
        int rc = fat12_next_cluster(g_vol, g_fat, g_fat_len, (uint16_t)c, &v);
        if (rc != FAT12_OK) {
            return 1u;   /* a decode error -> fail loud (the repository contract) */
        }
        if (fat12_is_free(v)) {
            freec++;
        }
    }

    *out_spc        = (uint16_t)g_vol->bpb.sectors_per_cluster;
    *out_bps        = (uint16_t)g_vol->bpb.bytes_per_sector;
    *out_total_clus = (uint16_t)(total & 0xFFFFu);
    *out_free_clus  = (uint16_t)(freec & 0xFFFFu);
    return 0u;
}

/* initech-vjtp / M017. Technical Reference p.5-11 / PDF 118: the
 * root volume-label entry contains one 11-byte label, not NAME.EXT. */
static int dir_label_visit(const dir_entry_t *e, void *ctx)
{
    if (e->attribute & DIR_ATTR_VOLLABEL) {
        char *out = (char *)ctx;
        const uint8_t *raw = (const uint8_t *)e;
        for (int i=0; i<11; i++) out[i]=(char)raw[i];
        out[11]=0;
        return 1;
    }
    return 0;
}

int fileio_fat_volume_label(char out[12])
{
    if (!out || !g_vol) return FAT12_ERR_NULL;
    out[0]=0;
    int rc = fat12_read_root_dir(g_vol,g_sector,dir_label_visit,out);
    if (rc < 0) return rc;
    /* LABEL is an external absolute-sector writer (DEC-15). The mounted BPB
     * snapshot predates its writes; read the current disk before falling back.
     * Root entry remains authoritative, exactly as DIR already required. */
    if (!rc) {
        if (fat12_read_sectors(g_vol,0u,1u,g_sector)<0)
            return FAT12_ERR_READ;
    }
    if (!rc && g_sector[38] == 0x29u) {
        for (int i=0; i<11; i++) out[i]=(char)g_sector[43+i];
        out[11]=0;
        /* mformat's unlabelled extended BPB sentinel is not a volume name. */
        const char *none = "NO NAME    ";
        int same = 1;
        for (int i=0; i<11; i++) if (out[i]!=none[i]) same=0;
        if (same) out[0]=0;
    }
    int n=0;
    while (out[n] && n<11) n++;
    while (n && out[n-1]==' ') n--;
    out[n]=0;
    return 0;
}

/* RESOLVE (beads initech-mzxa; ti8 Layer 2 -- the path->containing-directory
 * seam int21.c calls so it never includes fat12.h). Split off the bare final 8.3
 * leaf (*out_leaf, a pointer INTO `path`) and resolve the PARENT directory chain
 * to its first data cluster (*out_dir_start, 0 == root) via fat12_resolve_path
 * (Layer 1). `cwd_start` is the start cluster a RELATIVE path resolves from; this
 * milestone the CWD is always the root (no CHDIR writer yet) so cwd_start is 0
 * and a relative path resolves from the root exactly like an absolute one --
 * fat12_resolve_path always starts at the root (initech-u6wa adds a non-root CWD
 * base). int21.c already stripped a leading 'X:' drive; we re-skip defensively.
 * Returns 0 with *out_leaf + *out_dir_start set, or FILEIO_ERR_PATH_NOT_FOUND
 * (0x0003) for a missing / non-directory parent component (int21.c maps any
 * non-zero return to AX=0x0003). */
/* ------------------------------------------------------------------------ *
 * ONE base-seeding rule, shared by resolve() and resolve_dir() (beads
 * initech-u6wa). DOS resolves a RELATIVE path (no leading '\', no 'X:' drive
 * prefix) from the CURRENT directory; an ABSOLUTE or drive-prefixed path always
 * from the root. `path` is the original ASCIIZ (drive prefix still present);
 * returns the cluster fat12_resolve_path_from should descend from: cwd_start for
 * a relative path, 0 (root) for absolute/drive-prefixed. (The drive letter is
 * ignored for the descent -- one volume this milestone -- but its PRESENCE makes
 * the path absolute.) This is the single seam mutant m5 reverts to always-root
 * to prove the relative-CWD oracle bites (the repository contract). Ref: PRD Sec 6.5; DOS 3.3
 * CHDIR/OPEN path resolution. */
static uint16_t fat_descend_seed(const char *path, uint16_t cwd_start)
{
    int had_drive = (path[0] != '\0' && path[1] == ':');
    const char *after_drive = had_drive ? path + 2 : path;
    int absolute = (after_drive[0] == '\\');
    if (absolute) {
        return 0u;                 /* root: absolute or drive-prefixed */
    }
    return cwd_start;              /* relative: descend from the CWD */
}

static uint16_t fat_resolve(const char *path, uint16_t cwd_start,
                            const char **out_leaf, uint16_t *out_dir_start)
{
    if (g_vol == 0) {
        return FILEIO_ERR_PATH_NOT_FOUND;   /* no volume -> nothing resolves */
    }

    /* Seed the parent descent from the CWD for a relative path, the root for an
     * absolute/drive-prefixed one -- BEFORE the drive strip, so the prefix is
     * still visible to fat_descend_seed (beads initech-u6wa; this REPLACES the
     * old '(void)cwd_start' that always resolved from the root). */
    uint16_t seed = fat_descend_seed(path, cwd_start);

    /* Skip a leading drive prefix defensively (int21.c already did). */
    const char *p = path;
    if (p[0] != '\0' && p[1] == ':') {
        p += 2;
    }

    /* Find the last backslash: the leaf is everything after it; the parent path
     * is everything up to and INCLUDING it (a trailing '\' makes
     * fat12_resolve_path return the directory itself per Layer 1). */
    const char *last_sep = 0;
    uint32_t    plen     = 0u;
    for (const char *q = p; *q; q++) {
        if (*q == '\\') {
            last_sep = q;
        }
        plen++;
    }

    if (last_sep == 0) {
        /* A bare 8.3 name -> it lives directly in the current directory (the
         * CWD seed; 0 == root). The leaf is the whole (drive-stripped) name. */
        *out_leaf      = p;
        *out_dir_start = seed;
        return 0u;
    }

    *out_leaf = last_sep + 1;

    /* Copy the parent path [p .. last_sep] INCLUSIVE (keep the trailing '\') into
     * a bounded stack buffer and resolve it to the containing directory. The
     * int21.c side bounds the ASCIIZ path to INT21_PATH_SCAN_MAX (128) before
     * calling, so it fits FILEIO_PATH_MAX; guard anyway (the repository contract). */
    uint32_t parent_len = (uint32_t)((last_sep - p) + 1);   /* include the '\' */
    if (parent_len >= FILEIO_PATH_MAX) {
        return FILEIO_ERR_PATH_NOT_FOUND;       /* overlength -> fail loud */
    }
    char parent[FILEIO_PATH_MAX];
    for (uint32_t i = 0u; i < parent_len; i++) {
        parent[i] = p[i];
    }
    parent[parent_len] = '\0';

    char normalized_parent[FILEIO_PATH_MAX];
    if (!dos_directory_path(parent,normalized_parent)) return FILEIO_ERR_PATH_NOT_FOUND;

    fat12_dir_t dir;
    dir_entry_t e;
    int rc = fat12_resolve_path_from(g_vol, g_sector, g_fat, g_fat_len, normalized_parent,
                                     seed, &dir, &e);
    if (rc != FAT12_OK) {
        return FILEIO_ERR_PATH_NOT_FOUND;       /* missing/non-dir component */
    }
    /* fat12_resolve_path with a trailing '\' after a FILE component (e.g.
     * "\SUB\NESTED.TXT\") resolves to the FILE itself (attr 0x20), NOT a
     * directory -- so a path like '\SUB\NESTED.TXT\X' must be rejected here: the
     * parent of leaf X is a file, not a traversable directory (the non-dir
     * mid-path case). A real directory parent carries DIR_ATTR_DIRECTORY (the
     * root marker too); accept only those. */
    if ((e.attribute & DIR_ATTR_DIRECTORY) == 0u) {
        return FILEIO_ERR_PATH_NOT_FOUND;       /* a file is not traversable */
    }
    /* The directory parent: *out_entry's start_cluster is that directory's first
     * data cluster (0 normalizes to the root). */
    *out_dir_start = e.start_cluster;
    return 0u;
}

/* ------------------------------------------------------------------------ *
 * RESOLVE_DIR (beads initech-u6wa; AH=3Bh CHDIR -- a FULL path -> a DIRECTORY).
 *
 * Unlike resolve() (which splits a file leaf off the PARENT), this resolves the
 * WHOLE path to a directory and validates it IS one. The canonical text is then
 * derived from the FILESYSTEM STRUCTURE -- a reverse '..' walk from the resolved
 * cluster up to the root -- NOT from the input text. That makes a RELATIVE, a
 * '.', or a '..' path canonicalize identically to the equivalent absolute path
 * (the deep, root-cause solution; the repository contract), and it is the only way to build the
 * absolute canon from cwd_start alone (the vtable signature carries no cwd text).
 * ------------------------------------------------------------------------ */

/* Reverse-walk cookie: find the directory entry whose start_cluster matches
 * `want_cluster` and is a real subdir (DIR_ATTR_DIRECTORY, name not '.'/'..').
 * Captures that child's 8.3 name so the parent level of the canon is named. */
typedef struct {
    uint16_t want_cluster;          /* the child's first data cluster        */
    char     name[FAT12_NAME83_MAX];/* the matched child's 8.3 name          */
    int      found;                 /* 1 once the name is captured           */
} child_name_cookie_t;

/* A '.'/'..' dot-entry has filename[0]=='.', so skip those by name. */
static int child_name_cb(const dir_entry_t *e, void *user)
{
    child_name_cookie_t *c = (child_name_cookie_t *)user;
    if ((e->attribute & DIR_ATTR_DIRECTORY) == 0u) {
        return 0;                   /* not a directory */
    }
    if (e->filename[0] == (uint8_t)'.') {
        return 0;                   /* the '.' / '..' dot-entries */
    }
    if (e->start_cluster != c->want_cluster) {
        return 0;
    }
    fat12_format_83(e, c->name);
    c->found = 1;
    return 1;                       /* stop enumeration */
}

/* Reverse-walk cookie: read a subdir's own '..' entry to learn its parent's
 * start_cluster (0 == root after the start_cluster==0 => root normalize). */
typedef struct {
    uint16_t parent_cluster;        /* the '..' entry's start_cluster        */
    int      found;
} dotdot_cookie_t;

static int dotdot_cb(const dir_entry_t *e, void *user)
{
    dotdot_cookie_t *c = (dotdot_cookie_t *)user;
    if (e->filename[0] == (uint8_t)'.' && e->filename[1] == (uint8_t)'.' &&
        e->filename[2] == (uint8_t)' ') {
        c->parent_cluster = e->start_cluster;   /* 0 => root */
        c->found = 1;
        return 1;
    }
    return 0;
}

/* Build the canonical ROOT-RELATIVE text of the directory at `dir_cluster`
 * (0 == root) into `canon` (bounded by `canon_max`, NUL-terminated). Root => the
 * empty string. Walks UP via each level's '..' entry, naming each level by
 * matching its start_cluster in its parent, then JOINS the names top-down with
 * single '\' separators. Returns 0 on success, or 0x0003 on a malformed chain /
 * an overlength canon (fail loud -- NEVER a truncated path; the repository contract). */
uint16_t fat_directory_path(const fat12_volume_t *vol, void *sector,
                            const void *fat, uint32_t fat_len,
                            uint16_t dir_cluster, char *canon, uint32_t canon_max)
{
    uint16_t cur   = dir_cluster;

    if (canon == 0 || canon_max == 0u) {
        return FILEIO_ERR_PATH_NOT_FOUND;
    }
    canon[0] = '\0';
    if (cur == 0u) {
        return 0u;                  /* the root: the empty string */
    }

    /* Build backwards into the caller's buffer. Each parent consumes space,
     * so the same capacity bound stops loops in a damaged '..' chain. */
    uint32_t pos = canon_max - 1u;
    canon[pos] = '\0';
    while (cur != 0u) {
        fat12_dir_t cdir;
        dotdot_cookie_t dd;
        child_name_cookie_t cn;
        int rc;

        /* Parent cluster = cur's own '..' entry. */
        cdir.is_root       = 0;
        cdir.start_cluster = cur;
        dd.parent_cluster  = 0u;
        dd.found           = 0;
        rc = fat12_read_dir(vol, &cdir, sector, fat, fat_len, dotdot_cb, &dd);
        if (rc < 0 || !dd.found) {
            return FILEIO_ERR_PATH_NOT_FOUND;   /* no '..' -> corrupt subdir */
        }

        /* cur's NAME = the entry in the parent whose start_cluster == cur. */
        {
            fat12_dir_t pdir;
            pdir.is_root       = (dd.parent_cluster == 0u) ? 1 : 0;
            pdir.start_cluster = dd.parent_cluster;
            cn.want_cluster    = cur;
            cn.found           = 0;
            rc = fat12_read_dir(vol, &pdir, sector, fat, fat_len, child_name_cb, &cn);
            if (rc < 0 || !cn.found) {
                return FILEIO_ERR_PATH_NOT_FOUND;   /* unreachable from parent */
            }
        }

        uint32_t len = 0u;
        while (cn.name[len]) len++;
        if (!len || len > pos) return FILEIO_ERR_PATH_NOT_FOUND;
        pos -= len;
        for (uint32_t i = 0u; i < len; i++) canon[pos + i] = cn.name[i];
        cur = dd.parent_cluster;
        if (cur != 0u) {
            if (!pos) return FILEIO_ERR_PATH_NOT_FOUND;
            canon[--pos] = '\\';
        }
    }
    for (uint32_t i = 0u; i < canon_max - pos; i++) canon[i] = canon[pos + i];
    return 0u;
}

static uint16_t fat_resolve_dir(const char *path, uint16_t cwd_start,
                                uint16_t *out_dir_start, char *out_canon,
                                uint32_t canon_max)
{
    if (g_vol == 0) {
        return FILEIO_ERR_PATH_NOT_FOUND;   /* no volume -> nothing resolves */
    }

    /* Same base-seeding rule resolve() uses: a relative path descends from the
     * CWD, an absolute / drive-prefixed one from the root (beads initech-u6wa). */
    uint16_t seed = fat_descend_seed(path, cwd_start);

    char normalized_path[FILEIO_PATH_MAX];
    if (!dos_directory_path(path,normalized_path)) return FILEIO_ERR_PATH_NOT_FOUND;

    fat12_dir_t dir;
    dir_entry_t e;
    int rc = fat12_resolve_path_from(g_vol, g_sector, g_fat, g_fat_len, normalized_path,
                                     seed, &dir, &e);
    if (rc != FAT12_OK) {
        return FILEIO_ERR_PATH_NOT_FOUND;   /* missing component (0x0003) */
    }

    /* The FINAL component MUST be a directory: CHDIR into a file is path-not-
     * found (the DOS contract). fat12_resolve_path synthesizes a directory
     * marker for the dir-itself / trailing-'\' case, so a real dir carries
     * DIR_ATTR_DIRECTORY. (The reverse-'..'-walk canonicalizer below is a second
     * structural guard -- a file cluster has no '..' entry -- but the attr gate
     * is the authoritative, cheap rejection; the m1 mutant proof lives in the
     * MOCK oracle test_fileio.c where the file-rejection has no such redundancy.) */
    if ((e.attribute & DIR_ATTR_DIRECTORY) == 0u) {
        return FILEIO_ERR_PATH_NOT_FOUND;   /* a file is not a directory */
    }

    uint16_t target = e.start_cluster;      /* 0 normalizes to the root */
    if (out_canon != 0 && canon_max > 0u) {
        /* A path that ends in a real name is canonical as its parent's path
         * and the name the parent's entry gives, so the target's own
         * cluster is not read. Genuine DOS 3.30 prints DIR's header before
         * it reads a directory whose sector is bad (initech-mek8c, reports
         * phase5/s3-frame-mek8c/genuine-a.txt); '.', '..' and a trailing
         * '\' still walk up from the target. */
        uint16_t cerr;
        if (target != 0u && e.filename[0] != 0u && e.filename[0] != (uint8_t)'.') {
            char name[13];
            uint32_t len = 0u, n = 0u;
            cerr = fat_directory_path(g_vol, g_sector, g_fat, g_fat_len,
                                      dir.is_root ? 0u : dir.start_cluster,
                                      out_canon, canon_max);
            if (cerr == 0u) {
                fat12_format_83(&e, name);
                while (out_canon[len]) len++;
                while (name[n]) n++;
                if (len + (len ? 1u : 0u) + n >= canon_max) {
                    cerr = FILEIO_ERR_PATH_NOT_FOUND;   /* overlength */
                } else {
                    if (len) out_canon[len++] = '\\';
                    for (uint32_t i = 0u; i <= n; i++) out_canon[len + i] = name[i];
                }
            }
        } else {
            cerr = fat_directory_path(g_vol, g_sector, g_fat, g_fat_len,
                                      target, out_canon, canon_max);
        }
        if (cerr != 0u) {
            return cerr;                    /* malformed chain / overlength */
        }
    }
    *out_dir_start = target;
    return 0u;
}

/* AH=1Fh/32h DPB source (WL-0167): the selected volume's mounted geometry,
 * exactly the derived fields every FAT walk above uses (no re-derivation).
 * Volume-relative sectors, as a DOS DPB (driver adds hidden sectors).
 * Ref: docs/research/dpb-ground-truth.md Sec 3/4; ADR-0003 Appendix B.4. */
static int fat_dpb_geometry(int21_dpb_geometry_t *out)
{
    if (g_vol == 0 || (g_fat_len == 0u && g_vol->fat_window == 0)) return 1;
    out->bytes_per_sector = g_vol->bpb.bytes_per_sector;
    out->sectors_per_cluster = g_vol->bpb.sectors_per_cluster;
    out->reserved_sectors = (uint16_t)g_vol->first_fat_sector;
    out->fat_count = g_vol->bpb.num_fats;
    out->root_entries = g_vol->bpb.root_entry_count;
    out->sectors_per_fat = g_vol->bpb.sectors_per_fat;
    out->root_dir_sector = g_vol->root_dir_sector;
    out->first_data_sector = g_vol->first_data_sector;
    out->total_clusters = g_vol->total_clusters;
    out->media = g_vol->bpb.media_descriptor;
    return 0;
}

static uint16_t fat_replace(const char *staged, const char *dest,
                             uint16_t parent, uint16_t *cleanup_error)
{
    char stage83[13], dest83[13];
    int cleanup = 0, rc;
    if (!g_vol || !g_vol->dev->write_sectors) return FILEIO_ERR_ACCESS_DENIED;
    if (!dos_name83(staged,stage83) || !dos_name83(dest,dest83))
        return FILEIO_ERR_FILE_NOT_FOUND;
    rc = fat12_replace(g_vol,g_fat,g_fat_len,stage83,dest83,parent,g_sector,&cleanup);
    if (cleanup_error) *cleanup_error = cleanup ? FILEIO_ERR_GENERAL_FAILURE : 0;
    if (!rc) return 0;
    if (rc == FAT12_ERR_NOT_FOUND) return FILEIO_ERR_FILE_NOT_FOUND;
    if (rc == FAT12_ERR_ACCESS || rc == FAT12_ERR_UNSUPPORTED)
        return FILEIO_ERR_ACCESS_DENIED;
    return FILEIO_ERR_GENERAL_FAILURE;
}

/* The writers as int21 calls them: an Abort takes effect when the writer is
 * through, never inside it (int21_abort_hold). */
#define HELD(name, parameters, arguments) \
    static uint16_t held_##name parameters \
    { \
        if (int21_abort_hold) int21_abort_hold(); \
        uint16_t err = fat_##name arguments; \
        if (int21_abort_release) int21_abort_release(); \
        return err; \
    }
HELD(create, (const char *name, uint16_t dir, dir_entry_t *e, uint32_t *slot),
     (name, dir, e, slot))
HELD(create_attr, (const char *name, uint16_t dir, uint8_t attr, dir_entry_t *e, uint32_t *slot),
     (name, dir, attr, e, slot))
HELD(write_at, (uint16_t dir, uint32_t slot, uint32_t offset, const uint8_t *data,
                uint32_t len, uint32_t *written, dir_entry_t *e),
     (dir, slot, offset, data, len, written, e))
HELD(write_created, (uint16_t dir, uint32_t slot, uint32_t offset, const uint8_t *data,
                     uint32_t len, uint32_t *written, dir_entry_t *e),
     (dir, slot, offset, data, len, written, e))
HELD(unlink, (const char *name, uint16_t dir), (name, dir))
HELD(mkdir, (const char *name, uint16_t dir), (name, dir))
HELD(rmdir, (const char *name, uint16_t dir), (name, dir))
HELD(set_time, (uint16_t dir, uint32_t slot, uint16_t mtime, uint16_t mdate),
     (dir, slot, mtime, mdate))
HELD(chmod, (const char *name, uint16_t dir, int set, uint8_t *attr), (name, dir, set, attr))
HELD(rename, (const char *from, uint16_t from_dir, const char *to, uint16_t to_dir),
     (from, from_dir, to, to_dir))
HELD(replace, (const char *staged, const char *dest, uint16_t dir, uint16_t *cleanup),
     (staged, dest, dir, cleanup))
#undef HELD

static const int21_file_backend_t g_fat_backend = {
    fat_open,
    fat_read_at,
    fat_dir_entry,
    held_create,
    held_write_at,
    fat_close,
    held_unlink,
    fat_freespace,
    fat_resolve,
    fat_resolve_dir,
    held_mkdir,          /* AH=39h MKDIR (beads initech-u6wa)  */
    held_rmdir,          /* AH=3Ah RMDIR (beads initech-u6wa)  */
    held_set_time,       /* AH=57h SET FILE DATE/TIME (beads initech-qekc) */
    held_chmod,          /* AH=43h CHMOD GET/SET ATTRIBUTES (beads initech-b53d) */
    held_rename,         /* AH=56h RENAME same-directory dir-entry (beads initech-gnrc) */
    held_create_attr,    /* AH=3Ch/5Bh CX attributes (initech-eico5) */
    held_write_created   /* AH=40h through the creating handle (initech-eico5) */
};

/* ------------------------------------------------------------------------ *
 * Bind: cache the FAT, then hand the backend vtable to int21.
 * ------------------------------------------------------------------------ */

int fileio_fat_add_drive(unsigned letter, fat12_volume_t *vol)
{
    if (!vol || letter == 1u || letter > 3u) return FAT12_ERR_NULL;
    fileio_mount_t *m = &g_mounts[letter ? letter - 1u : 0u];
    uint32_t bytes = (uint32_t)vol->bpb.sectors_per_fat * 512u;
    m->vol = 0;
    m->fat_reload = 0;
    /* A new boot record: the volume is read afresh, as after a restart. */
    m->metadata_uncertain = 0;
    if (vol->fat_type == FAT_TYPE_FAT12 && bytes <= sizeof m->fat) {
        int rc = fat12_read_fat(vol, m->fat, sizeof m->fat);
        if (rc) return rc;
        m->fat_len = bytes;
        vol->fat_window = 0;
    } else {
        fat12_fat_window_init(&m->window, m->window_buf, sizeof m->window_buf);
        vol->fat_window = &m->window;
        m->fat_len = 0;
    }
    vol->metadata_uncertain = &m->metadata_uncertain;
    vol->undo_entry = &m->undo_entry;
    m->vol = vol;
    return 0;
}

int fileio_fat_bind_drive(unsigned letter, fat12_volume_t *vol)
{
    if (!vol || letter == 1u || letter > 3u) return FAT12_ERR_NULL;
    g_system_drive = -1;
    for (unsigned i=0;i<3;i++) {
        g_mounts[i].vol = 0;
        g_mounts[i].metadata_uncertain = 0;
    }
    int rc = fileio_fat_add_drive(letter, vol);
    if (rc) return rc;
    g_mount = &g_mounts[letter ? letter - 1u : 0u];
    int21_set_file_backend(&g_fat_backend);
    if (int21_set_verify_sink) int21_set_verify_sink(fat12_set_verify);
    if (int21_set_file_replace_backend) int21_set_file_replace_backend(held_replace);
    int21_set_drive_selector(fat_select_drive);
    int21_set_media(vol->bpb.media_descriptor);
    int21_set_dpb_source(fat_dpb_geometry);
    g_system_drive = (int)letter;
    return 0;
}

int fileio_fat_bind(fat12_volume_t *vol)
{
    return fileio_fat_bind_drive(0u, vol);
}

const fat12_volume_t *fileio_fat_current_volume(void)
{
    return mount_ready(g_mount) ? g_vol : 0;
}
int fileio_fat_system_drive(void)
{
    return g_system_drive >= 0 && fileio_fat_drive_volume((unsigned)g_system_drive, 0, 0)
        ? g_system_drive : -1;
}

const fat12_volume_t *fileio_fat_drive_volume(unsigned letter, void **fat,
                                             uint32_t *fat_len)
{
    if (fat) *fat = 0;
    if (fat_len) *fat_len = 0;
    if (letter == 1u || letter > 3u) return 0;
    fileio_mount_t *m = &g_mounts[letter ? letter - 1u : 0u];
    if (!mount_ready(m)) return 0;
    if (m->fat_len) {
        if (fat) *fat = m->fat;
        if (fat_len) *fat_len = m->fat_len;
    }
    return m->vol;
}

/* Expose the backend's already-cached FAT so SYSINIT (CONFIG.SYS read) can walk
 * the cluster chain WITHOUT allocating a SECOND ~4.6 KiB FAT buffer -- the kernel
 * .bss was butting against PROGRAM_BASE (beads initech-509.2; _kernel_end margin).
 * Valid only after a successful fileio_fat_bind; returns 0 (and *out_len = 0) if
 * unbound. The buffer is the live backend cache; a caller that re-reads the same
 * on-disk FAT into it is idempotent in the single-threaded SYSINIT context. */
void *fileio_fat_fat_buffer(uint32_t *out_len)
{
    if (!mount_ready(g_mount) || g_fat_len == 0u) {
        if (out_len != 0) {
            *out_len = 0u;
        }
        return 0;
    }
    if (out_len != 0) {
        *out_len = g_fat_len;
    }
    return g_fat;
}

/* Mirror a raw write's primary-FAT bytes into one mount's cache. */
static void mount_raw_written(fileio_mount_t *m, uint32_t lba, uint32_t count,
                              const void *buf)
{
    const fat12_volume_t *vol = m->vol;
    if (!vol || !buf || !count) return;
    if (m->metadata_uncertain) {
        m->metadata_uncertain = lba ? FAT12_UNDO_BLOCKED : 0u;
        /* FORMAT A: writes the boot record; go by the disk from here on. */
        if (!lba && m->fat_len) m->fat_reload = vol->dev;
    }
    uint32_t first = vol->first_fat_sector;
    uint32_t end = first + vol->bpb.sectors_per_fat;
    uint32_t lo = lba > first ? lba : first;
    uint32_t hi = lba + count < end ? lba + count : end;
    if (lo >= hi) return;
    if (vol->fat_window) vol->fat_window->valid = 0;
    if (m->fat_len) {
        const uint8_t *src = (const uint8_t *)buf + (lo - lba) * 512u;
        uint8_t *dst = m->fat + (lo - first) * 512u;
        uint32_t n = (hi - lo) * 512u;
        while (n--) *dst++ = *src++;
    }
}

/* INT 26h on A (ADR-0003 DEC-15); C/D INT 26h repairs share the INT 13h
 * path below, one per-drive FAT refresh (DEC-15a, initech-q45q). */
void fileio_fat_absdisk_written(uint32_t lba, uint32_t count, const void *buf)
{
    mount_raw_written(&g_mounts[0], lba, count, buf);
}

/* L042: SYS/FORMAT INT 13h writes to fixed C (2) / D (3). */
void fileio_fat_raw_written(unsigned letter, uint32_t lba, uint32_t count,
                            const void *buf)
{
    if (letter == 2u || letter == 3u)
        mount_raw_written(&g_mounts[letter - 1u], lba, count, buf);
}

/* A failed ATA WRITE SECTORS may have committed a prefix (ata_pio_write).
 * INT 26h reports the error, and handle I/O follows the primary FAT on disk.
 * If rereading also fails, keep raw access for repair and retry the reload
 * before serving the mounted filesystem again (test_startup_disks.c). */
void fileio_fat_raw_write_failed(unsigned letter, uint32_t lba, uint32_t count,
                                 const blockdev_t *raw)
{
    if (letter == 1u || letter > 3u) return;
    fileio_mount_t *m = &g_mounts[letter ? letter - 1u : 0u];
    if (!m->vol) return;
    if (m->metadata_uncertain) {
        m->metadata_uncertain = FAT12_UNDO_BLOCKED;
        return;
    }
    uint32_t first = m->vol->first_fat_sector;
    if (lba >= first + m->vol->bpb.sectors_per_fat || lba + count <= first) return;
    if (m->vol->fat_window) m->vol->fat_window->valid = 0;
    if (m->fat_len) {
        m->fat_reload = raw;
        (void)mount_ready(m);
    }
}

/* the repository contract: a volume whose rewritten boot record no longer mounts is no
 * longer a drive; never keep serving its stale geometry and FAT. */
void fileio_fat_drop_drive(unsigned letter)
{
    if (letter != 2u && letter != 3u) return;
    fileio_mount_t *m = &g_mounts[letter - 1u];
    m->vol = 0;
    m->fat_len = 0;
    if (g_mount == m) g_mount = &g_mounts[0];
}
