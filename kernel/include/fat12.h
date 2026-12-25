/*
 * os/initechdos/fat12.h -- FAT12 volume mount + read interface (INITECHDOS).
 *
 * THE ARTIFACT (CLAUDE.md, The constitution): shipped InitechDOS kernel code. Freestanding
 * C -- only <stdint.h> / <stddef.h>, NO libc, NO malloc. Every buffer is
 * caller-provided. Compiles both freestanding (target) and hosted (so the
 * factory oracle can exercise it on the host).
 *
 * Ref (The constitution): PRD Sec 6.1; ADR-0003 DEC-07 (Sec 5.7, on-volume layout);
 *   docs/research/fat12-ground-truth.md (Sec 1 BPB, Sec 2 geometry,
 *   Sec 3 FAT12 decode); spec/dos_structs.h (locked bpb_t / dir_entry_t).
 *
 * This first slice (beads initech-adf) implements ONLY mount + BPB parse +
 * derived-geometry computation + FAT12/16 classification. FAT-entry decode,
 * directory enumeration, and cluster-chain file read are the NEXT tasks; they
 * are declared here as TODO stubs (not implemented) so the surface is visible.
 */
#ifndef INITECH_INITECHDOS_FAT12_H
#define INITECH_INITECHDOS_FAT12_H

#include <stdint.h>
#include <stddef.h>

#include "blockdev.h"
#include "dos_structs.h"   /* bpb_t (spec/, on -Ispec) */

/* Fail-loud error codes (CLAUDE.md, The constitution). All negative; 0 == success. */
enum {
	FAT12_OK              =  0,
	FAT12_ERR_READ        = -1, /* underlying blockdev read failed            */
	FAT12_ERR_SIGNATURE   = -2, /* boot sector 0x1FE..0x1FF != 0xAA55         */
	FAT12_ERR_SECTOR_SIZE = -3, /* bytes_per_sector != 512                    */
	FAT12_ERR_GEOMETRY    = -4, /* nonsense BPB geometry (zero/overflow)      */
	FAT12_ERR_NULL        = -5, /* NULL argument                              */
	FAT12_ERR_BUFFER      = -6, /* caller buffer too small for the whole FAT  */
	FAT12_ERR_CLUSTER     = -7, /* cluster index < 2 (reserved) or out of FAT */
	FAT12_ERR_CHAIN       = -8, /* corrupt/cyclic chain or out-of-room walk   */
	FAT12_ERR_NOT_FOUND   = -9, /* fat12_find: no dir entry matches the name  */
	FAT12_ERR_WRITE       = -10,/* underlying blockdev write failed / NULL    */
	FAT12_ERR_NO_SPACE    = -11,/* no free cluster (full volume)              */
	FAT12_ERR_DIR_FULL    = -12,/* no free root-directory slot                */
	FAT12_ERR_EXISTS      = -13,/* (reserved) name already present            */
	FAT12_ERR_UNSUPPORTED = -14,/* valid but unsupported FS (e.g. FAT16); the  */
	                            /* 12-bit decode/encode is FAT12-only (bcg.4)  */
	FAT12_ERR_ACCESS      = -15 /* CHMOD target is a dir/vol-label, or the new  */
	                            /* attr re-types it (initech-b53d): access denied */
};

/* ---- ERROR-NUMBER LEDGER (keep this in sync -- The constitution) ----
 * Codes -16 and below are #defined in their own feature sections further down
 * (they arrived with those features), so this ledger is the ONE place that shows
 * the whole numbering at a glance:
 *   -16  FAT12_ERR_NOT_EMPTY  (RMDIR of a non-empty directory; subdir section)
 *   -17  FAT12_ERR_SAME_DIR   (MOVE whose src dir == dst dir; move section)
 *   -18  FAT12_ERR_CYCLE      (MOVE of a directory into its own subtree)
 *   -19  FAT12_ERR_STALE_DIR  (a directory cluster that is no longer the live
 *                              directory the caller named; lifetime section)
 *   -20  FAT12_ERR_PARTITION (invalid MBR / hidden-sectors conflict; DEC-07a)
 *   -21  FAT12_ERR_CLUSTER_SIZE (non-power-of-two or >64 sectors)
 * WHY the ledger exists: FAT12_ERR_NOT_EMPTY originally ALIASED
 * FAT12_ERR_ACCESS at -15, so a caller switching on the code could not tell
 * "CHMOD access denied" from "RMDIR non-empty" (found by the R3 Finder design
 * audit, docs/design/GUI-remediation-R3-finder-design.md Sec 0.3; renumbered to
 * -16 in beads initech-tdnl.8). Never reuse a number; add here first. */

/* Deterministic dir-entry timestamp (CLAUDE.md, The constitution): the artifact has NO
 * clock and reproducible builds forbid a host timestamp. The FAT date/time
 * fields are implementation-specific on write (docs/research/fat12-ground-truth.md
 * Sec 4: "normalize to zero before diffing"), so the WRITE path stamps a FIXED
 * constant -- zero -- which is also the normalization target. The round-trip
 * oracle normalizes mtime/mdate/serial away before diffing (they are NOT
 * meaningful bytes; the meaningful bytes are name/attr/size/start_cluster +
 * content). */
#define FAT12_FIXED_MTIME 0x0000u
#define FAT12_FIXED_MDATE 0x0000u

/* Canonical FAT12 end-of-chain value mformat writes (brief Sec 3): we emit the
 * same so a written chain is byte-identical to mtools' for the EOC link. */
#define FAT12_EOC_VALUE   0x0FFFu

/* FAT type classification by cluster count (Microsoft FAT spec; brief Sec 2).
 * < 4085 => FAT12; 4085..65524 => FAT16. FAT32 is out of scope here. */
typedef enum {
	FAT_TYPE_UNKNOWN = 0,
	FAT_TYPE_FAT12   = 12,
	FAT_TYPE_FAT16   = 16
} fat_type_t;

/* DEC-07a proposed -16 before -16..-19 were allocated. Keep codes unique. */
#define FAT12_ERR_PARTITION (-20)

/* Largest whole FAT the resident caches and rollback snapshots hold: stage2
 * boots a FAT12 volume with up to 16 sectors per FAT (boot/stage2.asm), and
 * mtools can pad a FAT12 FAT past the 12 sectors its entries need. */
#define FAT12_WHOLE_FAT_MAX (16u * 512u)
#define FAT12_ERR_CLUSTER_SIZE (-21) /* invalid/unsupported BPB allocation unit */

/* The FAT12/16 cluster-count threshold (Microsoft FAT spec). */
#define FAT12_MAX_SPC 64u       /* streamed clusters: at most 32 KiB */
#define FAT12_MAX_CLUSTERS 4085u   /* total_clusters < 4085 => FAT12 */
#define FAT16_MAX_CLUSTERS 65525u  /* total_clusters < 65525 => FAT16 */

/* Offsets of the 0xAA55 boot signature within the boot sector. */
#define FAT12_BOOTSIG_OFFSET 510u
#define FAT12_BOOTSIG_VALUE  0xAA55u

/* fat12_fat_window_t: a WINDOWED FAT-sector cache (beads initech-d27i). The
 * whole-FAT buffer (fat12_read_fat) is fine for a 1.44 MB FAT12 floppy (9
 * sectors, ~4.6 KB) but a FAT16 FAT can be ~32 KB+ (8 MB volume => 64
 * sectors/FAT) -- far too large for the kernel's BSS, so a FAT16 volume cannot
 * MOUNT in-kernel with the whole-FAT load (it fails loud at fat12_read_fat).
 * A window holds only the FAT SECTOR(S) covering the CURRENT cluster's entry,
 * fetched on demand (mirroring the streaming data-region walk, beads
 * initech-dao). The buffer MUST be >= 2 sectors so a straddling FAT12 12-bit
 * entry (byte offset k*512+511, spanning sectors k and k+1) fits in one windowed
 * read; a single-sector window would mis-decode the high nibble
 * (docs/research/fat12-ground-truth.md RISK-1). `cached_first_sector` /
 * `cached_count` form a tiny 1-2-sector cache so a sequential chain walk does
 * NOT re-read the same FAT sector for every cluster (the recommended cache).
 * `valid` is 0 until the first fill. When a volume's `fat_window` is set, the
 * decode primitives (fat12_next_cluster / fat16_next_cluster) route through this
 * window instead of a caller-supplied whole-FAT buffer -- transparently to every
 * higher-level chain walker. A NULL fat_window == the historical whole-FAT path,
 * byte-identical. READ-only: no FAT16 write/allocate path (deferred 509.11). Ref
 * (The constitution): docs/research/fat16-ground-truth.md Sec 2/3;
 * docs/research/fat12-ground-truth.md RISK-1. */
typedef struct fat12_fat_window {
	uint8_t  *buf;                /* caller-owned window buffer (>= 2 sectors)   */
	uint32_t  buf_len;            /* its size in bytes (>= 2*512)                */
	uint32_t  cached_first_sector;/* FAT-relative sector index of buf[0]         */
	uint32_t  cached_count;       /* number of FAT sectors currently in buf      */
	int       valid;             /* 0 until the first successful fill            */
} fat12_fat_window_t;

/* A mounted volume: a parsed BPB plus precomputed derived geometry. No heap;
 * the caller embeds/owns this. All sector counts are in the volume's sectors
 * (bytes_per_sector each). */
/* A directory entry that an undo could not put back yet. */
typedef struct {
	uint16_t parent;        /* first cluster of its directory; 0 = root */
	uint32_t slot;
	dir_entry_t entry;
} fat12_undo_entry_t;

typedef struct fat12_volume {
	const blockdev_t *dev;        /* backing block device (caller-owned)        */
	/* DEC-07a: device origin; all geometry below remains VOLUME-relative.
	 * IBM DOS 3.30 TR pp9-3,9-7..9; hidden/start mismatch fails loud. */
	uint32_t    base_lba;
	uint32_t    total_sectors;    /* validated BPB length, bounded by partition */
	uint32_t    extent_sectors;   /* containing partition, or BPB for superfloppy */
	bpb_t       bpb;              /* parsed copy of the on-disk BPB             */

	/* Derived geometry (brief Sec 2). */
	uint32_t    first_fat_sector; /* LBA of FAT #1 (= reserved_sectors)         */
	uint32_t    root_dir_sector;  /* LBA of the fixed root directory            */
	uint32_t    root_dir_sectors; /* sectors spanned by the root directory      */
	uint32_t    first_data_sector;/* LBA of cluster 2 (start of the data area)  */
	uint32_t    total_clusters;   /* data-area cluster count (drives fat_type)  */
	fat_type_t  fat_type;         /* FAT12 / FAT16 classification               */

	/* WINDOWED FAT-sector reader (beads initech-d27i). NULL => the decode
	 * primitives read from the caller's whole-FAT buffer (historical path,
	 * byte-identical). Non-NULL => they stream the FAT sector(s) for the current
	 * cluster's entry through this window, so a FAT16 volume (whose whole FAT is
	 * far too large for kernel BSS) mounts + reads READ-ONLY. Mutated in place by
	 * the decode (the cache update); the volume's other fields are not modified,
	 * so a `const fat12_volume_t *` caller stays valid. */
	fat12_fat_window_t *fat_window;
	/* Mounted file service owns this latch. An unrecoverable metadata undo
	 * leaves the raw disk available for repair and closes the file view. */
	uint8_t *metadata_uncertain;
	fat12_undo_entry_t *undo_entry;    /* set and cleared with the latch */
} fat12_volume_t;

/* A directory cursor (beads initech-ti8): the FIXED root directory OR a
 * subdirectory rooted at a starting data cluster. The root directory is a
 * fixed region (NOT a cluster chain) so it carries no cluster; a subdirectory
 * is a cluster chain like a regular file, ending at the 0x00 sentinel or EOC
 * (NOT bounded by root_entry_count). start_cluster==0 ALWAYS means "the root"
 * (a subdir whose ".." points at the root stores start_cluster 0), so
 * fat12_resolve_path normalizes start_cluster==0 => is_root=1 BEFORE any
 * cluster-LBA math (BPB_CLUSTER_LBA underflows on cluster 0).
 * Ref (The constitution): docs/research/fat12-ground-truth.md Sec 4 (root dir region) +
 *   Sec 3 (chain); spec/dos_structs.h (dir_entry_t.start_cluster). */
typedef struct fat12_dir {
	int      is_root;        /* 1 => the fixed root directory; 0 => a subdir */
	uint16_t start_cluster;  /* subdir's first data cluster (unused if root) */
} fat12_dir_t;

/*
 * fat12_mount: discover an MBR primary FAT partition or raw BPB at LBA 0,
 * validate its VBR, compute volume-relative geometry, classify FAT12/FAT16.
 *
 * Validation (fail loud, CLAUDE.md, The constitution):
 *   - boot-sector signature must be 0xAA55           -> FAT12_ERR_SIGNATURE
 *   - bytes_per_sector must equal 512                -> FAT12_ERR_SECTOR_SIZE
 *   - geometry must be sane (nonzero divisors etc.)  -> FAT12_ERR_GEOMETRY
 *   - non-power-of-two spc or spc > 64                -> FAT12_ERR_CLUSTER_SIZE
 *   - any NULL argument                              -> FAT12_ERR_NULL
 *   - a failing device read                          -> FAT12_ERR_READ
 *   - invalid partition / hidden-sector mismatch     -> FAT12_ERR_PARTITION
 *
 * `sector_buf` is a caller-provided scratch buffer of at least 512 bytes used
 * to read sector 0 (no malloc in the artifact). Returns FAT12_OK on success.
 */
int fat12_mount(fat12_volume_t *vol, const blockdev_t *dev, void *sector_buf);
/* DEC-18: mount a specified primary entry; active flags never reorder letters. */
int fat12_mount_primary(fat12_volume_t *vol, const blockdev_t *dev,
                        void *sector_buf, unsigned primary);

/* Volume-relative sector I/O, shared by FAT and DEC-15 absolute disk calls.
 * IBM DOS 3.30 TR p9-3: utilities must not access other partitions. */
int fat12_read_sectors(const fat12_volume_t *vol, uint32_t sector,
                      uint32_t count, void *buf);
int fat12_write_sectors(const fat12_volume_t *vol, uint32_t sector,
                       uint32_t count, const void *buf);
/* With VERIFY on, fat12_write_sectors reads each sector back and fails
 * with FAT12_ERR_WRITE when it differs (MS-DOS 3.3 User's Reference, VERIFY). */
void fat12_set_verify(int on);
/* Nonzero while fat12 reads a subdirectory's own sectors (initech-mek8c). */
int fat12_directory_read(void);
/* Nonzero while MKDIR takes back a refused creation: ask no question. */
int fat12_undoing(void);

/* ---- FAT12 entry decode + cluster-chain walk (beads initech-adf) ---- */

/* FAT12 special-value thresholds (brief Sec 3 / docs/research table).
 *
 *   0x000          free
 *   0x001          reserved
 *   0x002..0xFEF   next cluster in chain
 *   0xFF0..0xFF6   reserved
 *   0xFF7          bad cluster
 *   0xFF8..0xFFF   end of chain (EOC); mformat writes 0xFFF
 *
 * NOTE: these thresholds are FAT12-specific. FAT16 uses 0xFFF8 (EOC) /
 * 0xFFF7 (bad) over a 16-bit entry; FAT16 decode/classification is OUT OF
 * SCOPE for this slice and would need its own predicates. */
#define FAT12_FREE      0x000u
#define FAT12_BAD       0xFF7u
#define FAT12_EOC_MIN   0xFF8u   /* >= this is end-of-chain                  */
#define FAT12_ENTRY_MASK 0x0FFFu /* a FAT12 entry is 12 bits                 */

/* The lowest valid data cluster. Clusters 0 and 1 are reserved (FAT[0] holds
 * the media descriptor, FAT[1] is an EOC marker); the data area starts at
 * cluster 2 (brief Sec 2/3). */
#define FAT12_FIRST_DATA_CLUSTER 2u

/* Classification predicates on a raw 12-bit FAT12 entry value (brief Sec 3).
 * Static inlines: zero cost, no extra TU, usable freestanding. */
static inline int fat12_is_free(uint16_t v) { return v == FAT12_FREE; }
static inline int fat12_is_bad(uint16_t v)  { return v == FAT12_BAD; }
static inline int fat12_is_eoc(uint16_t v)  { return v >= FAT12_EOC_MIN; }

/* ---- FAT16 entry decode + special values (beads initech-z01, READ-ONLY) ---- *
 *
 * FAT16 is a flat array of little-endian uint16_t (NO 12-bit nibble packing):
 *   entry[N] = read_le16(fat + N*2).
 * The special-value thresholds are the FAT12 values WIDENED to 16 bits.
 * Ref (The constitution): Microsoft FAT spec Sec 3.2; docs/research/fat16-ground-truth.md
 *   Sec 0/3 (the only differences from FAT12 are the decode + these thresholds;
 *   the BPB, geometry, dir entry, and root region are identical). The FAT16
 *   special values verified against a real `mkfs.fat -F 16` image this session
 *   (FAT[0]=0xFFF8, FAT[1]=0xFFFF, EOC link 0xFFFF -- brief Sec 1/3). */
#define FAT16_FREE      0x0000u
#define FAT16_BAD       0xFFF7u
#define FAT16_EOC_MIN   0xFFF8u   /* >= this is end-of-chain (NOT 0xFF8!)      */
#define FAT16_EOC_VALUE 0xFFFFu   /* canonical EOC value mkfs.fat writes        */

/* Classification predicates on a raw 16-bit FAT16 entry value (brief Sec 3).
 * These are FAT16-SPECIFIC: a 16-bit cluster pointer like 0x1388 (5000) is a
 * NORMAL chain link, not EOC -- the FAT12 0xFF8 threshold would wrongly flag it
 * (the M3 mutation). Used by fat16_next_cluster + the vol-aware chain helpers in
 * fat12.c that dispatch on vol->fat_type so the FAT12 path stays byte-identical. */
static inline int fat16_is_free(uint16_t v) { return v == FAT16_FREE; }
static inline int fat16_is_bad(uint16_t v)  { return v == FAT16_BAD; }
static inline int fat16_is_eoc(uint16_t v)  { return v >= FAT16_EOC_MIN; }

/*
 * fat16_next_cluster: decode the 16-bit FAT16 entry for `cluster` from the flat
 * whole-FAT buffer `fat` (fat_len bytes) and write the RAW 16-bit value to
 * *out_next. This is the SEPARATE FAT16 decoder (NOT the 12-bit fat12_next_cluster
 * funneled through a mask): byte_offset = cluster*2; v = le16(fat+off). The
 * caller classifies the result via fat16_is_eoc / fat16_is_bad / fat16_is_free.
 *
 * fat12_next_cluster dispatches HERE when vol->fat_type == FAT_TYPE_FAT16, so
 * every higher-level chain walker (read_file / read_partial / read_dir /
 * resolve_path / the dir scans) decodes FAT16 links correctly with no duplicated
 * walk logic; for FAT12 the 12-bit branch runs unchanged (byte-identical).
 *
 * Fail loud (The constitution):
 *   - any NULL argument                          -> FAT12_ERR_NULL
 *   - cluster < 2 (reserved 0/1)                 -> FAT12_ERR_CLUSTER
 *   - byte_offset+1 out of range vs fat_len      -> FAT12_ERR_CLUSTER
 * Returns FAT12_OK on success. Ref: docs/research/fat16-ground-truth.md Sec 3. */
int fat16_next_cluster(const fat12_volume_t *vol, const void *fat,
                       uint32_t fat_len, uint16_t cluster, uint16_t *out_next);

/*
 * fat12_read_fat: read the ENTIRE first FAT (sectors_per_fat sectors, =
 * sectors_per_fat * bytes_per_sector bytes) into the caller-provided flat
 * buffer `fat_buf`. Reading the whole FAT contiguously is mandatory: it
 * eliminates the odd-cluster-straddles-a-sector-boundary case (brief RISK-1,
 * clusters 341/682/...). Decode (fat12_next_cluster) reads from this buffer.
 *
 * Fail loud (The constitution):
 *   - any NULL argument / NULL read fn                 -> FAT12_ERR_NULL
 *   - fat_buf_len < sectors_per_fat * bytes_per_sector -> FAT12_ERR_BUFFER
 *   - a failing device read                            -> FAT12_ERR_READ
 * Returns FAT12_OK on success.
 */
int fat12_read_fat(const fat12_volume_t *vol, void *fat_buf,
                   uint32_t fat_buf_len);

/* ---- Windowed/streaming FAT-sector read (beads initech-d27i) ---- */

/*
 * fat12_fat_window_init: bind a caller-owned buffer to a window descriptor and
 * mark it empty. `buf` (>= 2 * BLOCKDEV_SECTOR_SIZE) holds the FAT sector(s) for
 * the current cluster's entry; a 2-sector minimum is mandatory so a straddling
 * FAT12 entry fits (docs/research/fat12-ground-truth.md RISK-1). After init, set
 * vol->fat_window = the descriptor; the decode primitives then stream the FAT
 * instead of needing a whole-FAT buffer. No I/O here (a NULL/short buffer is
 * caught at the first fat12_read_fat_sector, fail loud The constitution).
 */
void fat12_fat_window_init(fat12_fat_window_t *win, void *buf, uint32_t buf_len);

/*
 * fat12_read_fat_sector: ensure the volume's FAT window holds the FAT sector(s)
 * covering the FAT entry for `cluster`, fetching only what is needed (1 sector,
 * or 2 when a FAT12 12-bit entry STRADDLES a sector boundary), and write the
 * in-WINDOW byte offset of that entry to *out_off. A tiny last-sectors cache
 * (win->cached_*) skips a redundant device read when the needed sector(s) are
 * already resident (the common case during a sequential chain walk). The window
 * thereby exposes the same two bytes the whole-FAT buffer would hold at the
 * absolute offset, so the decode in fat12_next_cluster / fat16_next_cluster is
 * byte-identical. vol->fat_window MUST be non-NULL.
 *
 * Fail loud (The constitution):
 *   - any NULL argument / NULL window / NULL read fn -> FAT12_ERR_NULL
 *   - cluster < 2 (reserved 0/1)                     -> FAT12_ERR_CLUSTER
 *   - the entry's absolute byte offset is past the FAT (off+1 >= FAT bytes)
 *                                                    -> FAT12_ERR_CLUSTER
 *   - the window buffer is too small to hold the (possibly straddling) entry's
 *     sector(s)                                      -> FAT12_ERR_BUFFER
 *   - a failing device read                          -> FAT12_ERR_READ
 * Returns FAT12_OK with *out_off set on success. READ-only (no FAT16 write).
 */
int fat12_read_fat_sector(const fat12_volume_t *vol, uint16_t cluster,
                          uint32_t *out_off);

/*
 * fat12_next_cluster: decode the 12-bit FAT12 entry for `cluster` from the
 * flat whole-FAT buffer `fat` (fat_len bytes, as filled by fat12_read_fat)
 * and write the RAW 12-bit value to *out_next. The caller interprets the
 * result via fat12_is_eoc / fat12_is_bad / fat12_is_free.
 *
 * Decode rule (brief Sec 3): byte_offset = (cluster*3)/2;
 *   v = b[off] | (b[off+1] << 8);
 *   entry = (cluster even) ? (v & 0x0FFF) : (v >> 4).
 *
 * Fail loud (The constitution):
 *   - any NULL argument                          -> FAT12_ERR_NULL
 *   - cluster < 2 (reserved 0/1)                 -> FAT12_ERR_CLUSTER
 *   - byte_offset+1 out of range vs fat_len      -> FAT12_ERR_CLUSTER
 * Returns FAT12_OK on success.
 */
int fat12_next_cluster(const fat12_volume_t *vol, const void *fat,
                       uint32_t fat_len, uint16_t cluster, uint16_t *out_next);

/*
 * fat12_walk_chain: follow the cluster chain from `start_cluster`, appending
 * each visited cluster to `out_clusters` (caller-provided, capacity
 * max_clusters) and stopping at EOC. Sets *out_count to the number visited.
 *
 * This is the load-bearing ANTI-HANG guard (The constitution): a cyclic or overlong
 * chain MUST terminate with an error, never loop forever. The max_clusters
 * cap doubles as the loop bound -- a chain longer than the caller's array
 * (which is sized to the volume's cluster count) is by definition corrupt.
 *
 * Fail loud (The constitution):
 *   - any NULL arg / start_cluster < 2           -> FAT12_ERR_NULL / _CLUSTER
 *   - a free cluster mid-chain (corruption)      -> FAT12_ERR_CHAIN
 *   - a bad (0xFF7) cluster mid-chain            -> FAT12_ERR_CHAIN
 *   - more than max_clusters steps (loop/overflow guard) -> FAT12_ERR_CHAIN
 *   - a decode error from fat12_next_cluster     -> propagated
 * Returns FAT12_OK with *out_count set on success.
 */
int fat12_walk_chain(const fat12_volume_t *vol, const void *fat,
                     uint32_t fat_len, uint16_t start_cluster,
                     uint16_t *out_clusters, uint32_t max_clusters,
                     uint32_t *out_count);

/* Validate a file's complete chain through EOC with O(1) space and no data
 * sector reads. It must cover file_size; free/bad/out-of-range links and
 * cycles are refused. A volume with no FAT window performs no device I/O.
 * Ref: PRD 6.1; DEC-19, PM streamed-overlay ruling (initech-f9t). An empty
 * file needs no chain. The FAT/entry stay stable through the later read. */
int fat12_validate_file_chain(const fat12_volume_t *vol, const void *fat,
                              uint32_t fat_len, const dir_entry_t *entry);

/* ---- Root-directory enumeration + file read (beads initech-adf) ---- */

/* Length of a NUL-terminated formatted 8.3 name: 8 + '.' + 3 + NUL = 13. */
#define FAT12_NAME83_MAX 13u

/* The VFAT Long-File-Name attribute: RO|Hidden|System|VolLabel = 0x0F. An
 * entry whose WHOLE attribute byte equals this is an LFN slot (not a real
 * file); it MUST be skipped (brief Sec 4 / RISK-2). Distinct from a plain
 * volume-label entry (DIR_ATTR_VOLLABEL alone). */
#define FAT12_ATTR_LFN \
	(DIR_ATTR_READONLY | DIR_ATTR_HIDDEN | DIR_ATTR_SYSTEM | DIR_ATTR_VOLLABEL)

/* The 0x05 first-byte special case: the real first character is 0xE5
 * (Japanese DOS / Kanji lead byte), NOT a deleted-entry sentinel
 * (brief Sec 4 / RISK-3). */
#define FAT12_NAME_E5_ALIAS 0x05u

/*
 * fat12_format_83: render dir entry `e`'s 8.3 name as a NUL-terminated
 * "NAME.EXT" (or "NAME" when the extension is all spaces) into `out`, trimming
 * the space (0x20) padding. Applies the 0x05 -> 0xE5 first-byte fix
 * (brief Sec 4 / RISK-3). Pure: no I/O, no globals.
 *
 * `out` must hold at least FAT12_NAME83_MAX (13) bytes.
 *
 * Fail loud (The constitution): NULL arg -> FAT12_ERR_NULL. Returns FAT12_OK on success.
 */
int fat12_format_83(const dir_entry_t *e, char *out);

/*
 * Directory-entry visitor callback for fat12_read_root_dir. `e` points at one
 * surviving (non-free, non-deleted, non-LFN) directory entry; `user` is the
 * caller's opaque cookie. Return 0 to continue enumeration, non-zero to stop
 * early (the non-zero value is propagated as fat12_read_root_dir's return).
 * The pointed-at entry is valid only for the duration of the call (it lives in
 * the caller's sector_buf, which the next sector read overwrites).
 */
typedef int (*fat12_dirent_cb)(const dir_entry_t *e, void *user);

/*
 * fat12_read_root_dir: enumerate the FIXED root directory (brief Sec 4). The
 * root directory is NOT a cluster chain: it is root_dir_sectors sectors
 * starting at root_dir_sector, holding root_entry_count 32-byte entries. We
 * read it sector-by-sector into the caller's `sector_buf` (>= 512 bytes, no
 * malloc) and invoke `cb` for each surviving entry.
 *
 * Sentinels / filtering (brief Sec 4):
 *   - filename[0] == 0x00 (DIR_NAME_FREE)    -> end of directory: STOP.
 *   - filename[0] == 0xE5 (DIR_NAME_DELETED) -> deleted: SKIP, continue.
 *   - attribute   == 0x0F (FAT12_ATTR_LFN)   -> VFAT long-name slot: SKIP.
 * Volume-label and directory entries are NOT filtered here (the callback may
 * inspect e->attribute and decide); only the structural skips above are
 * applied so the callback sees every real 8.3 entry.
 *
 * Fail loud (The constitution):
 *   - any NULL arg / NULL read fn  -> FAT12_ERR_NULL
 *   - a failing device read        -> FAT12_ERR_READ
 * Returns FAT12_OK after the full scan, or the callback's non-zero value if it
 * requested an early stop.
 */
int fat12_read_root_dir(const fat12_volume_t *vol, void *sector_buf,
                        fat12_dirent_cb cb, void *user);

/*
 * fat12_find: locate a regular file/directory in the root directory by its
 * formatted 8.3 name and copy its dir_entry_t to *out_entry. `name83` is
 * compared case-insensitively against fat12_format_83 of each entry (so the
 * caller may pass "hello.txt" or "HELLO.TXT"). LFN/deleted entries are skipped
 * by fat12_read_root_dir; the 0x00 sentinel stops the scan.
 *
 * `sector_buf` is a caller scratch buffer of >= 512 bytes.
 *
 * Fail loud (The constitution):
 *   - any NULL arg          -> FAT12_ERR_NULL
 *   - a failing device read -> FAT12_ERR_READ (propagated)
 *   - no matching entry     -> FAT12_ERR_NOT_FOUND
 * Returns FAT12_OK with *out_entry filled on a match.
 */
int fat12_find(const fat12_volume_t *vol, void *sector_buf,
               const char *name83, dir_entry_t *out_entry);

/*
 * fat12_find_slot: like fat12_find, but ALSO returns the matching entry's
 * 0-based root-directory SLOT index in *out_slot (beads initech-0qh; epic
 * initech-6qy). The multi-tenant positioned file backend (fileio_fat.c) needs
 * the slot so a later fat12_write_partial / fat12_read_dir_entry can patch or
 * refresh the entry in place. Slot semantics match fat12_create's *out_slot.
 * Returns FAT12_OK with *out_entry + *out_slot set; FAT12_ERR_NOT_FOUND if no
 * match; FAT12_ERR_NULL / a parse or read error otherwise.
 */
int fat12_find_slot(const fat12_volume_t *vol, void *sector_buf,
                    const char *name83, dir_entry_t *out_entry,
                    uint32_t *out_slot);

/*
 * fat12_find_slot_in: like fat12_find_slot, but locate `name83` in the directory
 * whose first data cluster is `parent_dir_start` (0 == the fixed root, byte-
 * identical to fat12_find_slot) and return the entry's slot WITHIN that directory
 * (beads initech-zs24) -- the root-dir-region index for the root, the linear
 * cluster-chain index for a subdir (so a later positioned write_at /
 * fat12_read_dir_entry_in patches the entry in the right place). `fat`/`fat_len`
 * decode the subdir links. Returns FAT12_OK with *out_entry + *out_slot set;
 * FAT12_ERR_NOT_FOUND if no match; a parse / read / chain error propagated.
 */
int fat12_find_slot_in(const fat12_volume_t *vol, const void *fat,
                       uint32_t fat_len, uint16_t parent_dir_start,
                       void *sector_buf, const char *name83,
                       dir_entry_t *out_entry, uint32_t *out_slot);

/*
 * fat12_read_dir_entry: re-read the 32-byte directory entry at root-dir slot
 * `slot` into *out_entry (beads initech-0qh). Used after a positioned write to
 * refresh the cached dir entry (size + start_cluster). `sector_buf` (>=512) is
 * scratch. Returns FAT12_OK, or a read error / FAT12_ERR_DIR_FULL (slot out of
 * range) / FAT12_ERR_NULL.
 */
int fat12_read_dir_entry(const fat12_volume_t *vol, void *sector_buf,
                         uint32_t slot, dir_entry_t *out_entry);

/*
 * fat12_read_dir_entry_in: re-read the 32-byte directory entry at slot `slot` of
 * the directory whose first data cluster is `parent_dir_start` (0 == the fixed
 * root) into *out_entry (beads initech-zs24). The subdir-aware counterpart of
 * fat12_read_dir_entry, used by the file backend's positioned write_at() to
 * refresh a SUBDIR file's cached dir entry from the right slot. `fat`/`fat_len`
 * decode the subdir cluster chain (unused for the root). `sector_buf` (>=512) is
 * scratch. Returns FAT12_OK, or a read/chain error / FAT12_ERR_DIR_FULL (slot
 * out of range) / FAT12_ERR_NULL.
 */
int fat12_read_dir_entry_in(const fat12_volume_t *vol, const void *fat,
                            uint32_t fat_len, uint16_t parent_dir_start,
                            void *sector_buf, uint32_t slot,
                            dir_entry_t *out_entry);

/*
 * fat12_set_dirent_time: patch ONLY the packed modification time/date of the
 * directory entry at slot `slot` of the directory whose first data cluster is
 * `parent_dir_start` (0 == the fixed root) to `mtime`/`mdate`, then write the
 * entry back to disk (beads initech-qekc; AH=57h AL=01h SET FILE DATE/TIME). A
 * read-modify-write of the SINGLE 32-byte entry: re-read it (subdir-aware, via
 * fat12_read_dir_entry_in), overwrite the two 16-bit packed fields VERBATIM
 * (mtime 0x16 / mdate 0x18; no encode/decode -- the caller hands the on-disk
 * packed words), and flush via the same write-back primitive WRITE uses
 * (fat12_write_dirent_in_dir). All other fields (name/attr/start_cluster/size)
 * are preserved. This is the INVERSE of the FAT12_FIXED_MTIME stamping every
 * CREATE/MKDIR does: it writes a CALLER-supplied stamp, so the on-disk packed
 * fields become non-zero and observable. `fat`/`fat_len` decode the subdir
 * chain (unused for the root). `sector_buf` (>=512) is scratch. Returns FAT12_OK,
 * or a read/chain/write error / FAT12_ERR_NULL (NULL vol/sector_buf). The volume
 * MUST be writable (vol->dev->write_sectors != NULL). Ref: DOS 3.3 PRM AH=57h;
 * spec/dos_structs.h dir_entry_t.
 */
int fat12_set_dirent_time(const fat12_volume_t *vol, const void *fat,
                          uint32_t fat_len, uint16_t parent_dir_start,
                          uint32_t slot, uint16_t mtime, uint16_t mdate,
                          void *sector_buf);

/*
 * fat12_get_attr / fat12_set_attr: read and write the ATTRIBUTE byte (offset
 * 0x0B) of the regular 8.3 file `name83` in the directory whose first data
 * cluster is `parent_dir_start` (0 == the fixed root; a non-root value scans
 * the parent's CLUSTER CHAIN, exactly as fat12_unlink). The two thin primitives
 * behind INT 21h AH=43h CHMOD (beads initech-b53d).
 *
 * fat12_get_attr (AL=00 GET): scan the directory for `name83`; on a match set
 *   *out_attr = the on-disk attribute byte (offset 0x0B) and return FAT12_OK. A
 *   matched entry that is itself a DIRECTORY or a VOLUME-LABEL is REJECTED with
 *   FAT12_ERR_ACCESS (DOS-faithful: CHMOD targets regular files, never a dir or
 *   volume label -- The constitution fail loud, never report a type-bit-laden attr as a
 *   plain file attr). No write (read-only path); the volume need not be writable.
 *
 * fat12_set_attr (AL=01 SET): scan the directory for `name83`; on a match patch
 *   ONLY the attribute byte (offset 0x0B) to `attr` and write the entry back via
 *   the SAME primitive WRITE uses (fat12_write_dirent_in_dir) -- a read-modify-
 *   write that PRESERVES name/start_cluster/size AND mtime(0x16)/mdate(0x18)
 *   VERBATIM (The constitution: the timestamp bytes are never touched, so a CHMOD leaves
 *   the on-disk date/time deterministic). REJECTS with FAT12_ERR_ACCESS, before
 *   any write, when (a) the matched entry is a DIRECTORY or VOLUME-LABEL, OR
 *   (b) `attr` itself sets the Directory(0x10) or VolLabel(0x08) bit (DOS forbids
 *   re-typing a dirent's class via CHMOD -- never silently corrupt the type bits,
 *   The constitution). The volume MUST be writable (vol->dev->write_sectors != NULL) else
 *   FAT12_ERR_WRITE.
 *
 * Both: a non-existent name -> FAT12_ERR_NOT_FOUND. `fat`/`fat_len` decode the
 * subdir chain (NULL/0 valid for the root). `sector_buf` (>=512) is scratch.
 * Ref: DOS 3.3 Programmer's Reference Manual INT 21h Function 43h (Get/Set File
 * Attributes); spec/dos_structs.h dir_entry_t (attribute 0x0B; DIR_ATTR_*).
 */
int fat12_get_attr(const fat12_volume_t *vol, const void *fat, uint32_t fat_len,
                   const char *name83, uint16_t parent_dir_start,
                   void *sector_buf, uint8_t *out_attr);
int fat12_set_attr(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                   const char *name83, uint16_t parent_dir_start,
                   uint8_t attr, void *sector_buf);

/*
 * fat12_read_file: read the file described by dir entry `e` into `out_buf`,
 * exposing EXACTLY e->file_size bytes (brief Sec 4 / RISK-5: the last cluster
 * is partially filled; file_size is authoritative -- no trailing padding).
 *
 * `fat` / `fat_len` is the whole-FAT buffer from fat12_read_fat. The
 * e->start_cluster chain is walked INCREMENTALLY -- one fat12_next_cluster step
 * at a time, like fat12_read_partial -- and each cluster's data is copied,
 * sector-by-sector, via `cluster_buf` (a caller scratch buffer of at least
 * 512 bytes). There is NO on-stack whole-chain array, so
 * an arbitrarily large file (FAT16 HDD geometry included) is served from that
 * single-sector scratch without a kernel-stack hazard (beads initech-dao).
 * *out_bytes is set to e->file_size.
 *
 * A zero-length file (file_size == 0; start_cluster may legitimately be 0) is
 * handled WITHOUT a chain walk: *out_bytes = 0, nothing copied.
 *
 * Fail loud (The constitution):
 *   - any NULL arg                      -> FAT12_ERR_NULL
 *   - out_buf_len < e->file_size        -> FAT12_ERR_BUFFER (never overflow)
 *   - a failing device read             -> FAT12_ERR_READ
 *   - a corrupt/over-short chain        -> FAT12_ERR_CHAIN
 *     (chain shorter than file_size needs, EOC/free/bad/out-of-range link hit
 *      before file_size satisfied, or walk errors propagated)
 * Anti-hang (The constitution): the incremental walk is bounded by the volume's cluster
 * count (vol->total_clusters + 2); a cyclic/corrupt chain errors rather than
 * looping forever or over-reading.
 * Returns FAT12_OK with *out_bytes == e->file_size on success.
 */
int fat12_read_file(const fat12_volume_t *vol, const void *fat, uint32_t fat_len,
                    const dir_entry_t *e, void *out_buf, uint32_t out_buf_len,
                    void *cluster_buf, uint32_t *out_bytes);

/*
 * fat12_read_partial: POSITIONED read of up to `len` bytes starting at byte
 * `offset` within the file described by dir entry `e`, walking ONLY the cluster
 * chain it needs -- never loading the whole file (beads initech-lq2). This is
 * the foundational random-access primitive for the per-handle positioned
 * cluster-chain I/O epic (beads initech-6qy): >64 KiB files, simultaneous open
 * handles, and seek all rest on reading a slice without materializing the rest.
 *
 * Semantics:
 *   - Copies min(len, e->file_size - offset) bytes from byte position `offset`
 *     into `out_buf` and sets *out_read to that count.
 *   - offset >= file_size  -> *out_read = 0, return FAT12_OK (clean EOF, NOT an
 *     error: a positioned read at/after end-of-file yields zero bytes).
 *   - len == 0             -> *out_read = 0, return FAT12_OK.
 *   - Otherwise: skip (offset / bytes_per_cluster) clusters down the chain,
 *     then copy from the byte offset WITHIN the first needed cluster, spanning
 *     as many further clusters as `len` requires. file_size is authoritative:
 *     the partial last cluster never contributes padding (RISK-5).
 *
 * Unlike fat12_read_file, the chain is walked INCREMENTALLY (one
 * fat12_next_cluster step at a time) -- no on-stack chain[] array -- so an
 * arbitrarily large file is served from the caller's single-sector `cluster_buf`
 * (>=512) without a whole-file or whole-chain buffer.
 *
 * `out_buf` must hold at least the bytes actually returned (<= len); the caller
 * sizes it to `len`. `fat` / `fat_len` is the whole-FAT buffer from
 * fat12_read_fat.
 *
 * Fail loud (The constitution):
 *   - any required NULL arg                          -> FAT12_ERR_NULL
 *     (out_buf/cluster_buf/fat are required only when bytes are actually read;
 *      a clean-EOF or zero-len call needs only vol/e/out_read.)
 *   - a free/bad cluster, or the chain ending BEFORE the requested range is
 *     covered, is corruption                         -> FAT12_ERR_CHAIN
 *   - a failing device read                          -> FAT12_ERR_READ
 *   - an out-of-range cluster decode (propagated)    -> FAT12_ERR_CLUSTER
 * Anti-hang (The constitution): the incremental walk is bounded by the volume's cluster
 * count; a cyclic/corrupt chain errors rather than looping forever.
 * Returns FAT12_OK with *out_read set on success.
 */
int fat12_read_partial(const fat12_volume_t *vol, const void *fat,
                       uint32_t fat_len, const dir_entry_t *e,
                       uint32_t offset, uint32_t len, void *out_buf,
                       void *cluster_buf, uint32_t *out_read);

/* ======================================================================== *
 * FAT12 WRITE path (beads initech-509.11)
 *
 * The WRITE half: create/truncate a root-directory 8.3 entry, allocate a
 * cluster chain from the FAT free list, write the data clusters, and keep BOTH
 * FAT copies in sync. Proven by the differential round-trip oracle against
 * mtools (the gold reference) + an independent python3 reader (test-fat-write)
 * and the in-emulator round-trip (test-fatwrite).
 *
 * Ref (The constitution): Microsoft FAT spec (12-bit packed entries, free=0x000,
 *   EOC 0xFF8..0xFFF, allocate the lowest free cluster); docs/research/
 *   fat12-ground-truth.md Sec 3 (FAT encode -- the EXACT inverse of the read
 *   decode) + Sec 4 (dir entry) + Sec 4 normalization note (date/time stamped
 *   to a fixed constant, The constitution); ADR-0003 DEC-07 (both FATs kept in sync).
 *
 * All buffers caller-provided (no malloc). Every write goes through
 * vol->dev->write_sectors, which MUST be non-NULL for these to succeed (a
 * read-only device fails loud with FAT12_ERR_WRITE). The whole-FAT buffer
 * `fat`/`fat_len` is the SAME buffer fat12_read_fat fills; the write functions
 * MUTATE it in place and flush BOTH on-disk FAT copies from it.
 * ======================================================================== */

/*
 * fat12_set_entry: write the 12-bit FAT12 entry for `cluster` into the flat
 * whole-FAT buffer `fat` (the EXACT inverse of fat12_next_cluster's decode,
 * brief Sec 3). Only the 12 bits for this cluster are modified; the straddled
 * neighbour nibble is preserved (read-modify-write of the two bytes).
 *
 *   byte_offset = (cluster*3)/2;
 *   even cluster: b[off] = value low 8 bits;
 *                 b[off+1] = (b[off+1] & 0xF0) | (value>>8 & 0x0F);
 *   odd cluster:  b[off] = (b[off] & 0x0F) | ((value<<4) & 0xF0);
 *                 b[off+1] = (value>>4) & 0xFF;
 *
 * Fail loud (The constitution): NULL/cluster<2/out-of-range -> FAT12_ERR_NULL/_CLUSTER.
 * `value` is masked to 12 bits. Returns FAT12_OK on success. This mutates the
 * in-memory FAT only; fat12_flush_fats commits it to disk. */
int fat12_set_entry(void *fat, uint32_t fat_len, uint16_t cluster,
                    uint16_t value);

/*
 * fat12_flush_fats: write the whole in-memory FAT buffer `fat` (fat_len bytes,
 * = sectors_per_fat*bytes_per_sector) to ALL on-disk FAT copies (num_fats of
 * them, ADR-0003 DEC-07 "second (redundant) FAT"). Keeping the copies in sync
 * is mandatory: a real DOS / chkdsk reads either copy. Fail loud (The constitution):
 * NULL/short buffer/no write_sectors -> error; a failing write -> FAT12_ERR_WRITE.
 */
int fat12_flush_fats(const fat12_volume_t *vol, const void *fat,
                     uint32_t fat_len);
/* What an undo still has to put back. Both are tried again before the next
 * file access, so a drive that answers again is usable again. BLOCKED: a raw
 * write came in between and the preimages no longer apply. */
#define FAT12_UNDO_FAT 1u
#define FAT12_UNDO_BLOCKED 2u
#define FAT12_UNDO_ENTRY 4u
int fat12_finish_undo(const fat12_volume_t *vol, const void *fat, uint32_t fat_len);
int fat12_restore_fats(const fat12_volume_t *vol, const void *fat, uint32_t fat_len);

/*
 * fat12_create: create (or TRUNCATE an existing) regular 8.3 file in the root
 * directory and copy its (zeroed-size, zero-start-cluster) directory entry to
 * *out_entry, along with the root-dir SLOT INDEX (0-based 32-byte entry index)
 * to *out_slot so a later fat12_write_file can patch size/start_cluster in place.
 *
 *   - `name83` is "NAME.EXT" / "NAME" (case-insensitive; upper-cased + space-
 *     padded into the 11-byte 8.3 fields). Names with '\\' or ':' are rejected.
 *   - If a regular file of that name already exists, it is TRUNCATED: its old
 *     cluster chain is freed (FAT updated, both copies flushed) and the entry
 *     reset to size 0 / start_cluster 0 (DOS CREAT semantics).
 *   - Otherwise the lowest free / deleted root slot is claimed; if the root dir
 *     is full -> FAT12_ERR_DIR_FULL (fail loud, The constitution).
 *   - attr is stored (caller passes DIR_ATTR_ARCHIVE for a normal file).
 *   - mtime/mdate stamped to the fixed deterministic constant (The constitution).
 *
 * SUBDIRECTORY PARENT (beads initech-zs24): `parent_dir_start` is the first data
 * cluster of the directory the file is created in (0 == the fixed root, byte-
 * identical to the historical root-only behavior). For a subdir the scan / slot
 * placement / dir-entry write-back walk the parent's CLUSTER CHAIN; when the
 * subdir is FULL it is GROWN by one cluster (fat12_grow_dir) so the new entry
 * lands in the fresh cluster -- exactly as real FAT12 / mtools grow a directory
 * (the fixed root cannot grow -> FAT12_ERR_DIR_FULL). `cluster_buf`
 * (>=512) is the directory-grow zero-fill scratch (it is
 * used ONLY on a subdir-full grow; a root create / a non-full subdir never
 * touches it, so it may be the same scratch the caller passes write_at).
 *
 * `fat`/`fat_len` is the whole-FAT buffer (mutated when truncating frees a chain
 * or a subdir grows). `sector_buf` (>=512) is scratch. Returns FAT12_OK; the dir
 * entry is already written to disk (size 0). */
/* Directory service attribute API: add HIDDEN only, preserving every other
 * bit/byte. Files/labels are rejected; AH=43h remains file-only. tdnl.30. */
int fat12_hide_dir(const fat12_volume_t *vol, const void *fat, uint32_t fat_len,
                   const char *name83, uint16_t parent, void *sector_buf);

int fat12_create(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                 const char *name83, uint8_t attr, uint16_t parent_dir_start,
                 void *sector_buf, void *cluster_buf, dir_entry_t *out_entry,
                 uint32_t *out_slot);
/* Runtime stamp participates in the same checked directory commit. The
 * ordinary entry point retains its deterministic default timestamp. */
int fat12_create_timed(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                       const char *name83, uint8_t attr, uint16_t parent,
                       void *sector_buf, void *cluster_buf,
                       dir_entry_t *out_entry, uint32_t *out_slot,
                       uint16_t mtime, uint16_t mdate);

/*
 * fat12_write_file: write `len` bytes of `data` as the contents of the file at
 * root-dir slot `slot` (as returned by fat12_create). Allocates a fresh cluster
 * chain from the FAT free list (lowest-free-first), writes the data clusters
 * (the last cluster zero-padded to a full cluster on disk; file_size is
 * authoritative on read), links the FAT entries (EOC on the last), flushes BOTH
 * FAT copies, and patches the dir entry's size + start_cluster on disk.
 *
 * A zero-length write leaves start_cluster 0 (no chain) and size 0.
 * If the file already had a chain (re-write without truncate), the caller must
 * have truncated first (fat12_create truncates); this function assumes the slot
 * currently has start_cluster 0 / size 0.
 *
 * Fail loud (The constitution): no free cluster -> FAT12_ERR_NO_SPACE (and the partial
 * allocation is rolled back so the volume is not corrupted); write error ->
 * FAT12_ERR_WRITE. `cluster_buf` (>=512) is scratch.
 * Returns FAT12_OK on success. */
int fat12_write_file(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                     uint32_t slot, const void *data, uint32_t len,
                     void *sector_buf, void *cluster_buf);

/*
 * fat12_write_partial: POSITIONED write of `len` bytes of `data` starting at
 * byte `offset` within the file at root-dir slot `slot` -- the symmetric
 * counterpart of fat12_read_partial for the per-handle file-I/O epic (beads
 * initech-snk; epic initech-6qy). OVERWRITES bytes in place where the file
 * already extends, EXTENDS the file (allocating + chaining new clusters from the
 * free list, growing the dir-entry size) where offset+len runs past the current
 * size, and ZERO-FILLS the gap when offset > current_size (the hole
 * current_size..offset reads back as zeroes).
 *
 * Semantics:
 *   - len == 0 -> SETFILE-size at offset (IBM DOS 3.30 TR p.6-140,
 *     AH=40h CX=0). *out_written = 0. Shrink releases the tail, keeps EOC,
 *     and commits the size/start; metadata I/O faults restore the preimage.
 *   - Otherwise writes EXACTLY len bytes; the file's size becomes
 *     max(old_size, offset+len). *out_written is the bytes committed (== len on
 *     success; 0 on a disk-full rollback).
 *   - Partial-cluster writes are read-modify-write at cluster granularity, so a
 *     shared cluster's neighbouring bytes are preserved. Newly allocated
 *     clusters (hole + extend) are zero-filled on disk.
 *
 * Allocate-then-commit (The constitution): a disk-full extend frees every cluster THIS
 * call claimed and re-terminates the original chain (no half-corrupt chain that
 * diffs wrong) -> FAT12_ERR_NO_SPACE, *out_written 0.
 *
 * `fat`/`fat_len` is the whole-FAT buffer (mutated; both on-disk copies flushed).
 * `sector_buf` (>=512) is scratch for the dir-entry RMW; `cluster_buf`
 * (>=512) is scratch for the cluster RMW + zero-fill.
 *
 * SUBDIRECTORY PARENT (beads initech-zs24): `parent_dir_start` is the first data
 * cluster of the directory that CONTAINS the file (0 == the fixed root, byte-
 * identical to the historical root-only behavior). `slot` is the file's dir-
 * entry index WITHIN that directory -- for the root the root-dir-region slot, for
 * a subdir the linear index down the parent's cluster chain. Only WHERE the dir
 * entry's size/start_cluster are read+written changes; the file's OWN cluster
 * chain (the data) is independent of the parent directory.
 *
 * Fail loud (The constitution): required NULL -> FAT12_ERR_NULL; no write backend ->
 * FAT12_ERR_WRITE; offset+len overflow -> FAT12_ERR_BUFFER; full volume ->
 * FAT12_ERR_NO_SPACE (rolled back); corrupt/cyclic chain -> FAT12_ERR_CHAIN; a
 * device error -> FAT12_ERR_READ/_WRITE. Returns FAT12_OK on success. */
int fat12_write_partial(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                        uint16_t parent_dir_start, uint32_t slot,
                        uint32_t offset, const uint8_t *data,
                        uint32_t len, void *sector_buf, void *cluster_buf,
                        uint32_t *out_written);

/* As fat12_write_partial for the handle that created the file: a read-only
 * attribute set by that CREATE does not refuse its writes. Genuine MS-DOS
 * 3.30, tests/fixtures/create-attrs33 (initech-eico5). */
int fat12_write_partial_owner(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                              uint16_t parent_dir_start, uint32_t slot,
                              uint32_t offset, const uint8_t *data,
                              uint32_t len, void *sector_buf, void *cluster_buf,
                              uint32_t *out_written);

/* As fat12_write_partial (creator: _owner), with the AH=40h last-write
 * stamp written in the same directory publication that commits the call's
 * size and chain; an unchanged CX=0 size writes only the stamp
 * (initech-loy1q; IBM DOS 3.30 TR pp.5-12/13, 6-139/140). */
int fat12_write_stamped(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                        uint16_t parent, uint32_t slot, uint32_t offset,
                        const uint8_t *data, uint32_t len, void *sector_buf,
                        void *cluster_buf, uint32_t *out_written, int creator,
                        uint16_t mtime, uint16_t mdate);

/* DOS AH=40h CX=0 size primitive. Same buffers/parent/slot as write_partial.
 * FAT12 only (FAT16 writes remain unsupported); inconsistent chains fail loud
 * before mutation. Ref: IBM DOS 3.30 TR p.6-140; ADR-0003 Appendix A/B.1. */
int fat12_set_size(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                   uint16_t parent, uint32_t slot, uint32_t size,
                   void *sector_buf, void *cluster_buf);

/*
 * fat12_unlink: delete the regular 8.3 file `name83` from the directory whose
 * first data cluster is `parent_dir_start` (0 == the fixed root, byte-identical
 * to the historical root-only behavior; a non-root value scans + write-backs the
 * deleted entry down the parent's CLUSTER CHAIN -- beads initech-zs24): mark its
 * dir entry deleted (filename[0] = 0xE5, DIR_NAME_DELETED) and free its whole
 * cluster chain (set each FAT entry to 0x000, flush both copies). A non-existent
 * name -> FAT12_ERR_NOT_FOUND. `fat`/`fat_len` is the whole-FAT buffer (mutated);
 * `sector_buf` (>=512) is scratch. Returns FAT12_OK. */
int fat12_unlink(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                 const char *name83, uint16_t parent_dir_start,
                 void *sector_buf);

/*
 * fat12_rename: SAME-directory dir-entry rename (beads initech-gnrc; the WRITE
 * side of INT 21h AH=56h RENAME). Rename the regular 8.3 file `old83` to `new83`
 * WITHIN the directory whose first data cluster is `dir_start` (0 == the fixed
 * root; a non-root value scans + write-backs down the parent's CLUSTER CHAIN via
 * the parent-aware Layer-1 infra, exactly as fat12_unlink/fat12_set_attr). A
 * cross-directory MOVE is OUT OF SCOPE -- the dispatcher rejects old_dir !=
 * new_dir BEFORE the backend (0x0011 NOT_SAME_DEVICE; cross-dir MOVE deferred to
 * beads initech-ycb3), so this primitive takes a single `dir_start`. Steps:
 *   - parse_name83(old83) + parse_name83(new83); a malformed name ->
 *     FAT12_ERR_NOT_FOUND (the source-not-found contract; a bad new name there
 *     too, since rename allocates nothing);
 *   - fat12_scan_dir for OLD: no match -> FAT12_ERR_NOT_FOUND; a VOLUME-LABEL
 *     match -> FAT12_ERR_ACCESS. Same-parent DIRECTORY renames preserve '..'
 *     without fixups (IBM DOS 3.30 TR p. 6-206; mren differential, f0hh);
 *   - fat12_scan_dir for NEW: it MUST be ABSENT -> a present name is
 *     FAT12_ERR_EXISTS (the load-bearing dest-exists reject -- a rename never
 *     clobbers an existing entry);
 *   - rewrite ONLY the matched entry's 11-byte name field (filename[0..7] +
 *     extension[0..2]) from the new parse and write it back with the SAME
 *     primitive WRITE uses (fat12_write_dirent_in_dir). start_cluster(0x1A) /
 *     file_size(0x1C) / attribute(0x0B) / mtime(0x16) / mdate(0x18) are PRESERVED
 *     VERBATIM and the FAT is NEVER touched (rename allocates/frees nothing;
 *     The constitution -- the on-disk bytes outside the name field stay deterministic).
 *
 * `fat`/`fat_len` is the whole-FAT buffer (READ for the subdir cluster walk; NOT
 * mutated -- rename touches no FAT entry); `sector_buf` (>= sectors_per_cluster
 * *512) is scratch for both scans + the name-field RMW. Fail loud (The constitution): NULL
 * -> FAT12_ERR_NULL; no write backend -> FAT12_ERR_WRITE. Returns FAT12_OK on
 * success. Ref (The constitution): DOS 3.3 PRM AH=56h; spec/dos_structs.h (filename 0x00 /
 * extension 0x08); the EMPIRICAL mtools name-field layout (mren-minted golden). */
/* initech-7mb66 / safe-save ruling: single destination-sector commit. Errors
 * before commit preserve old bytes; postcommit cleanup is separate. See the
 * public resident binding int21_file_replace for caller ownership rules. */
int fat12_replace(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                  const char *staged, const char *dest, uint16_t parent,
                  void *sector_buf, int *cleanup_error);

int fat12_rename(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                 const char *old83, const char *new83, uint16_t dir_start,
                 void *sector_buf);

/* ======================================================================== *
 * FAT12 same-volume CROSS-DIRECTORY MOVE -- the dir-entry transplant
 * (beads initech-tdnl.26; the R3 Finder's load-bearing INITECHDOS dependency)
 *
 * A same-volume move is a DIRECTORY-ENTRY TRANSPLANT, not a copy: the 32-byte
 * dir_entry_t is copied from its slot in the source directory into a free slot
 * in the DESTINATION directory, the source slot is marked deleted
 * (filename[0] = 0xE5), and NO FAT entry and NO data cluster is touched (so a
 * both-FAT sync is unnecessary on the no-grow path -- the FAT is provably
 * byte-unchanged; the directory sectors write through the same dirent write-back
 * primitive WRITE uses, fat12_write_dirent_in_dir).
 *
 * Ref (The constitution): docs/design/GUI-remediation-R3-finder-design.md F3.1 ("The move
 *   primitive (design for the dependency bead)") + F1.4 (Trash staging is a
 *   cross-directory move; the start_cluster-preserved assertion is THE oracle) +
 *   Sec 0.4 (fat12_rename is same-dir only; this is the gap); the constraints are
 *   carried VERBATIM from fat12_rename's contract; docs/research/
 *   fat12-ground-truth.md Sec 4 (dir entry / '.'/'..'); spec/dos_structs.h.
 *
 * INT-21h FENCE (deliberate, stated so nobody wires it by accident): the DOS
 * dispatcher still REJECTS a cross-directory AH=56h RENAME with 0x0011
 * NOT_SAME_DEVICE BEFORE the backend (os/initechdos/fileio_fat.c :: do_rename; the
 * deferral bead is initech-ycb3). This slice does NOT change that -- the FLAIR
 * Finder consumes fat12_move_dirent DIRECTLY through the binding seam (beads
 * initech-tdnl.11). Relaxing the 0x0011 guard is ycb3's call, not this bead's.
 * ======================================================================== */

/* MOVE-specific failure codes (see the ERROR-NUMBER LEDGER at the top).
 *   FAT12_ERR_SAME_DIR -> src_dir_start == dst_dir_start. A same-directory
 *     "move" is a RENAME's job (fat12_rename): rejected here rather than
 *     silently delegated, so a caller that computed the wrong destination
 *     finds out (The constitution fail loud) instead of getting a plausible no-op.
 *   FAT12_ERR_CYCLE    -> moving a DIRECTORY into its own subtree (including
 *     into itself), which would orphan the whole subtree from the root. */
#define FAT12_ERR_SAME_DIR (-17)
#define FAT12_ERR_CYCLE    (-18)
/* fat12_move_dirent could not confirm either outcome after a write error:
 * the entry may be in both directories, never in neither (initech-9vq4r).
 * The caller warns and rescans both directories. */
#define FAT12_ERR_MOVE_UNCERTAIN (-22)

/*
 * fat12_move_dirent: transplant the 8.3 entry `src_name83` from the directory at
 * first data cluster `src_dir_start` into the directory at `dst_dir_start`
 * (0 == the fixed root on EITHER side), optionally RENAMING it to `dst_name83`
 * in the same operation (NULL or "" keeps the source name -- the drag-with-
 * inline-edit and Trash-collision-suffix cases compose transplant + name-field
 * rewrite in ONE call, per F3.1).
 *
 * Steps (the ordering is the atomicity discipline; The constitution/How the tree is organised):
 *   1. src_dir_start == dst_dir_start -> FAT12_ERR_SAME_DIR (checked FIRST, so a
 *      caller that computed the wrong destination hears about THAT rather than
 *      about a name that happens not to exist).
 *   2. parse both names; scan the SOURCE directory -- no match ->
 *      FAT12_ERR_NOT_FOUND; a VOLUME-LABEL or a '.'/'..' dot-entry match ->
 *      FAT12_ERR_ACCESS (never transplant the volume label or a dot entry).
 *   3. DIRECTORY source: walk the DESTINATION's parent chain upward (its '..'
 *      entries) to the root; if the moved directory's own cluster appears --
 *      or IS the destination -- the move would build a cycle ->
 *      FAT12_ERR_CYCLE. COST: one 512-byte dirent read per ancestor level
 *      (depth-bounded, anti-hang capped at the volume's cluster count).
 *   4. scan the DESTINATION for the (possibly renamed) name: present ->
 *      FAT12_ERR_EXISTS (carried verbatim from fat12_rename -- "a rename never
 *      clobbers"; the Finder maps it to the period "name already in use"
 *      alert). A FULL destination SUBDIR is GROWN by one cluster through the
 *      existing fat12_grow_dir machinery; the FIXED root cannot grow ->
 *      FAT12_ERR_DIR_FULL.
 *   5. DIRECTORY source: patch the moved directory's OWN '..' entry (slot 1 of
 *      its first cluster) so its start_cluster is the NEW parent
 *      (`dst_dir_start` VERBATIM -- the fixed root is encoded 0, the EMPIRICAL
 *      mtools rule fat12_mkdir writes). Without this the moved folder's ".."
 *      still points at the old parent and DOS/mtools walk out of the tree
 *      wrongly. The OLD value is remembered for rollback.
 *   6. write the (name-patched) 32-byte entry into the destination free slot;
 *   7. mark the SOURCE slot deleted (0xE5) -- the LAST failable step.
 * Rollback: a write error at 5/6/7 is not proof the sector is unchanged, so
 * each slot is read back first (initech-9vq4r). A write that landed counts as
 * done. A failure undoes every committed step in reverse -- the destination
 * slot is re-marked deleted, the '..' patch is restored to the old parent,
 * and a destination GROW is undone with its exact inverse
 * (fat12_shrink_dir_tail). An ordinary refusal therefore leaves the source
 * intact, the new name absent and the old parent restored. When neither
 * outcome can be confirmed the move returns FAT12_ERR_MOVE_UNCERTAIN; the
 * destination is never removed unless the source is known to be intact.
 *
 * PRESERVED BIT-FOR-BIT (the load-bearing contract, The constitution): start_cluster
 * (0x1A), file_size (0x1C), attribute (0x0B), mtime (0x16) and mdate (0x18)
 * are copied VERBATIM; only the 11-byte name field changes, and only when
 * `dst_name83` asks for it. On the no-grow path the FAT (both copies) is
 * byte-UNCHANGED and the file's data clusters are never read or written; on the
 * grow path the ONLY FAT mutation is the destination directory's own one-cluster
 * extension (the moved file's chain is still untouched). Bytes outside the two
 * touched dirent slots (plus a legitimate grow's zero-filled new cluster, plus a
 * moved directory's '..' slot) are not modified.
 *
 * `fat`/`fat_len` is the whole-FAT buffer (READ for the subdir chain walks; only
 * MUTATED when the destination grows). `sector_buf` (>=512)
 * is scratch for the scans + the dirent RMWs; `cluster_buf`
 * (>=512, DISTINCT from sector_buf) is the destination-grow zero-fill
 * scratch -- only touched when a FULL SUBDIR destination must grow (NULL is fine
 * for a root destination or a non-full subdir; a full subdir destination with a
 * NULL cluster_buf -> FAT12_ERR_NULL, the fat12_mkdir convention).
 *
 * Fail loud (The constitution): NULL vol/name/sector_buf -> FAT12_ERR_NULL; no write
 * backend -> FAT12_ERR_WRITE; a malformed 8.3 name -> FAT12_ERR_NOT_FOUND (the
 * source-not-found contract fat12_rename uses); a corrupt chain ->
 * FAT12_ERR_CHAIN. Returns FAT12_OK on success.
 */
int fat12_move_dirent(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                      const char *src_name83, uint16_t src_dir_start,
                      const char *dst_name83, uint16_t dst_dir_start,
                      void *sector_buf, void *cluster_buf);

/* The deterministic collision-suffix counter bound: 001..999 (a 3-digit field).
 * A base whose 999 suffixed forms are ALL taken -> FAT12_ERR_EXISTS. */
#define FAT12_SUFFIX_MAX 999u

/*
 * fat12_trash_suffix_name: the F1.4 deterministic collision helper. Given an 8.3
 * name and a destination directory, produce the name the entry should take THERE:
 *   - if `name83` is free in `dir_start`, return its canonical 8.3 form
 *     (upper-cased, space padding trimmed -- exactly what fat12_format_83 would
 *     render for the entry we are about to write, so the result is deterministic
 *     regardless of the caller's casing);
 *   - otherwise keep the EXTENSION and rebuild the base as
 *     trunc5(base) || "%03u", lowest FREE counter first (001, then 002, ...):
 *     REPORT.DBF taken -> REPOR001.DBF, that taken too -> REPOR002.DBF.
 *
 * THE RULE vs THE EXAMPLE (honesty note, The constitution): the design text states the rule
 * as "base truncated to 5 chars + %03u" and then illustrates it as
 * "REPORT.DBF taken -> REP001.DBF", which is trunc3, not trunc5 -- the two
 * disagree (docs/design/GUI-remediation-R3-finder-design.md F1.4). We implement
 * the RULE (trunc5 + %03u): it fills the 8-character base field exactly, is 8.3-
 * legal, and keeps five characters of the original name visible instead of three.
 * The prose example is inconsistent with its own stated scheme and is NOT the
 * contract. Lowest-free-first matches the allocator's deterministic philosophy
 * (the WRITE path allocates lowest-free-first).
 *
 * A base shorter than 5 characters is used whole (AB.TXT -> AB001.TXT). The
 * extension is copied verbatim from the parsed source name (absent extension
 * stays absent). PURE lookup + format: it reads directory sectors through
 * fat12_find_slot_in and writes NOTHING -- no allocation, no dirent write, no FAT
 * mutation; the caller feeds the result to fat12_move_dirent's `dst_name83`.
 *
 * COST: one directory scan per candidate, so a fully-colliding base costs up to
 * 999 scans. That is the price of "lowest free counter" determinism and is
 * bounded (never unbounded, never allocating); in practice the Trash collides
 * once or twice. A caller that stages thousands of same-named items will feel
 * it -- deliberately, rather than getting a nondeterministic name.
 *
 * `out_name83` must hold at least FAT12_NAME83_MAX (13) bytes. `fat`/`fat_len`
 * decode a subdir destination's chain (NULL/0 is fine for the fixed root);
 * `sector_buf` (>=512) is scratch. Fail loud (The constitution): NULL
 * -> FAT12_ERR_NULL; a malformed name -> FAT12_ERR_NOT_FOUND; all 999 counters
 * taken -> FAT12_ERR_EXISTS; read/chain errors propagated. Returns FAT12_OK with
 * *out_name83 NUL-terminated.
 */
int fat12_trash_suffix_name(const fat12_volume_t *vol, const void *fat,
                            uint32_t fat_len, uint16_t dir_start,
                            void *sector_buf, const char *name83,
                            char *out_name83);

/* ======================================================================== *
 * FAT12 subdirectory CREATE / REMOVE -- WRITE side (beads initech-u6wa,
 * extended to a NON-ROOT parent in initech-m0bp)
 *
 * AH=39h MKDIR / AH=3Ah RMDIR over ANY parent directory: the new (or removed)
 * directory's PARENT may be the fixed root (parent_dir_start == 0) OR a
 * subdirectory cluster (a non-zero first data cluster -- the nested MD/RD
 * '\\SUB\\NEWDIR' path, beads initech-m0bp). The parent-aware Layer-1 infra
 * (fat12_scan_dir / fat12_write_dirent_in_dir / fat12_grow_dir, landed in
 * initech-zs24) walks the parent's cluster chain for the duplicate-name scan,
 * the own-entry write-back, and -- for MKDIR only -- the parent-full GROW; the
 * root path (is_root) stays byte-identical. The directory ENTRY
 * model below is the EMPIRICAL mtools 4.0.43 layout (mmd-minted, triple-
 * confirmed -- NOT inferred), so the artifact's writer is byte-identical to
 * mtools' on the meaningful bytes (name/attr/start_cluster/size + the EOC FAT
 * link); the implementation-specific mtime/mdate are stamped FIXED (The constitution)
 * and normalized away before the differential diff.
 * Ref (The constitution): docs/research/fat12-ground-truth.md Sec 4 (dir entry / '.'/'..');
 *   ADR-0003 DEC-07 (root dir is a FIXED region, subdirs are cluster chains);
 *   spec/dos_structs.h (DIR_ATTR_DIRECTORY); DOS 3.3 PRM AH=39h/3Ah.
 * ======================================================================== */

/* Reserved signal returns (beyond the FAT12_ERR_* set above) the WRITE-side
 * mkdir/rmdir use so the backend can map them to the right DOS code:
 *   FAT12_ERR_EXISTS    (reused) -> MKDIR: a name of that 8.3 already exists in
 *                                  the parent (the backend maps it to 0x0005
 *                                  ACCESS_DENIED -- DOS MKDIR-exists).
 *   FAT12_ERR_NOT_EMPTY (new)    -> RMDIR: the target directory still holds an
 *                                  entry other than '.'/'..' (the backend maps
 *                                  it to 0x0005 ACCESS_DENIED -- DOS RMDIR of a
 *                                  non-empty directory). */
#define FAT12_ERR_NOT_EMPTY (-16)

/*
 * fat12_mkdir: create a new subdirectory `name83` whose PARENT is the directory
 * at first data cluster `parent_dir_start` (0 == the fixed root; a NON-ROOT
 * value is a real subdir cluster -- the nested MD path, beads initech-m0bp).
 * Steps:
 *   - reject a duplicate name in the parent (fat12_scan_dir match -- walks the
 *     parent's cluster chain for a subdir, the fixed region for the root) ->
 *     FAT12_ERR_EXISTS;
 *   - if the parent is FULL: the fixed ROOT -> FAT12_ERR_DIR_FULL; a SUBDIR
 *     parent GROWS by one cluster (fat12_grow_dir) so the just-past-end free
 *     slot fat12_scan_dir reported becomes valid (REUSED verbatim);
 *   - claim a free data cluster (find_free), set its FAT entry to EOC (0xFFF)
 *     and flush both FAT copies. If the parent GREW for this MKDIR and ANY of
 *     these post-grow steps fails -- no free cluster (NO_SPACE), the EOC
 *     set_entry, or the flush -- the freshly-appended parent cluster is rolled
 *     back (fat12_shrink_dir_tail) and a claimed-but-unused new cluster is freed,
 *     so MKDIR leaks NOTHING on failure (The constitution/How the tree is organised; beads initech-m0bp
 *     rollback fix);
 *   - ZERO-FILL the new cluster's data sectors, then write the two canonical
 *     directory entries at offsets 0 and 32:
 *       '.'  name {0x2E, 0x20*10}, attr 0x10, start_cluster = the new cluster,
 *            size 0;
 *       '..' name {0x2E,0x2E, 0x20*9}, attr 0x10, start_cluster = parent_dir_start
 *            VERBATIM (0 for the root -- the EMPIRICAL mtools rule: ROOT is
 *            encoded as 0, NOT self, NOT 1; a SUBDIR parent's real non-zero
 *            cluster otherwise), size 0;
 *     slot[2] stays 0x00 (end-of-directory); both '.'/'..' carry the FIXED
 *     mtime/mdate (The constitution);
 *   - write the new directory's own 8.3 entry (DIR_ATTR_DIRECTORY,
 *     start_cluster = the new cluster, size 0) into the PARENT free slot
 *     (fat12_write_dirent_in_dir -- the cluster-chain slot for a subdir, the
 *     fixed-region slot for the root). This is the LAST failable step: on a
 *     failure the new dir's data cluster AND (if the parent grew) the freshly-
 *     appended parent cluster are rolled back (The constitution/How the tree is organised). The earlier
 *     zero-fill write rolls back the same way.
 *
 * `fat`/`fat_len` is the whole-FAT buffer (mutated; both copies flushed);
 * `sector_buf` (>=512) is scratch for the new cluster's
 * zero-fill + the '.'/'..' write AND the parent dir-entry RMW; `cluster_buf`
 * (>=512, DISTINCT from sector_buf) is the parent-grow
 * zero-fill buffer -- only touched when a SUBDIR parent must grow (NULL is OK
 * for a root parent or a non-full subdir parent; a full subdir parent with a
 * NULL cluster_buf -> FAT12_ERR_NULL). Fail loud (The constitution): no free cluster ->
 * FAT12_ERR_NO_SPACE; root dir full -> FAT12_ERR_DIR_FULL; bad name ->
 * FAT12_ERR_NOT_FOUND; no write backend -> FAT12_ERR_WRITE. Returns FAT12_OK on
 * success. */
int fat12_mkdir(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                const char *name83, uint16_t parent_dir_start, void *sector_buf,
                void *cluster_buf);
/* Runtime DOS timestamp for the parent entry and both dot entries. All three
 * participate in the same allocation/publication rollback boundary. */
int fat12_mkdir_timed(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                const char *name83, uint16_t parent_dir_start, void *sector_buf,
                void *cluster_buf, uint16_t mtime, uint16_t mdate);

/*
 * fat12_rmdir: remove the EMPTY subdirectory `name83` whose PARENT is the
 * directory at first data cluster `parent_dir_start` (0 == the fixed root; a
 * NON-ROOT value is a real subdir cluster -- the nested RD path, beads
 * initech-m0bp). Steps:
 *   - locate `name83` in the parent (fat12_scan_dir match -- walks the parent's
 *     cluster chain for a subdir, the fixed region for the root); a missing
 *     name OR a match that is NOT a directory -> FAT12_ERR_NOT_FOUND;
 *   - VERIFY-EMPTY by enumerating the target's own cluster (fat12_read_dir):
 *     only '.' and '..' may survive; any other entry -> FAT12_ERR_NOT_EMPTY;
 *   - free the target's cluster chain (free_chain) + flush both FAT copies;
 *   - mark the parent's dir slot deleted (filename[0] = 0xE5) via
 *     fat12_write_dirent_in_dir (the cluster-chain slot for a subdir, the
 *     fixed-region slot for the root). RMDIR never GROWS the parent (it only
 *     deletes an entry), so its signature is UNCHANGED (no cluster_buf) -- the
 *     mkdir/rmdir asymmetry is deliberate.
 *
 * `fat`/`fat_len` is the whole-FAT buffer (mutated; both copies flushed);
 * `sector_buf` (>=512) is scratch for the parent scan +
 * the empty-check enumeration + the deleted-mark RMW. Fail loud (The constitution): NULL
 * -> FAT12_ERR_NULL; no write backend -> FAT12_ERR_WRITE. Returns FAT12_OK on
 * success. */
int fat12_rmdir(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                const char *name83, uint16_t parent_dir_start, void *sector_buf);

/* ======================================================================== *
 * DIRECTORY LIFETIME (bead initech-uios, audit L002)
 *
 * A directory is named to the write side by its first data cluster, and a
 * cluster is REUSED after it is freed (fat12_find_free hands out the lowest
 * free one). So the mutators (fat12_mkdir, fat12_create, fat12_unlink,
 * fat12_rmdir and both ends of fat12_move_dirent) first prove that a NON-ZERO
 * directory cluster is still a LIVE directory head: in range, its FAT entry
 * not free / reserved / bad (fat12-ground-truth.md Sec 3), and its first two
 * slots '.' -> itself and '..' (the mtools layout fat12_mkdir writes). A
 * freed cluster, or one reused by a FILE, is FAT12_ERR_STALE_DIR and nothing
 * is written. That alone cannot tell a stale view from a NEW directory that
 * was allocated into the same cluster; fat12_dir_identity can.
 * ======================================================================== */
#define FAT12_ERR_STALE_DIR (-19)

/*
 * fat12_dir_identity: the PARENT-ENTRY identity of a directory. FAT12_OK iff
 * `dir` == 0 (the fixed root), or `dir` is a live directory head whose '..'
 * names `parent`, `parent` is itself live (or the root), and `parent` holds a
 * live DIRECTORY entry called `name83` whose start_cluster is `dir`. Otherwise
 * FAT12_ERR_STALE_DIR (a read/chain error is propagated). A caller that cached
 * (dir, parent, name83) when it opened a view calls this before every write
 * through that view: a purged directory, or a different directory recycled
 * into the same cluster, cannot authorise the write. `sector_buf` (>= one
 * sector) is scratch.
 */
int fat12_dir_identity(const fat12_volume_t *vol, const void *fat,
                       uint32_t fat_len, uint16_t dir, uint16_t parent,
                       const char *name83, void *sector_buf);

/* ======================================================================== *
 * FAT12 subdirectory / path traversal -- READ side (beads initech-ti8)
 *
 * Layer 1 of subdirectory support: enumerate ANY directory (root OR a subdir
 * cluster chain) and resolve a backslash-separated 8.3 path to its containing
 * directory + dir entry. The DOS-API (int21) wiring is the SEPARATE Layer 2
 * bead (initech-mzxa); this layer is additive at the fat12 layer only.
 *
 * Ref (The constitution): docs/research/fat12-ground-truth.md Sec 3 (cluster chain) +
 *   Sec 4 (dir entry / sentinels); ADR-0003 DEC-07 (root dir is a FIXED region,
 *   subdirs are cluster chains); spec/dos_structs.h (DIR_ATTR_DIRECTORY,
 *   BPB_CLUSTER_LBA). A subdirectory is NOT bounded by root_entry_count: it
 *   ends only at the 0x00 sentinel or EOC (reusing root_entry_count would
 *   silently truncate a large directory).
 * ======================================================================== */

/*
 * fat12_read_dir: enumerate a directory `dir` -- the fixed root OR a subdir
 * cluster chain -- invoking `cb` for each surviving (non-free, non-deleted,
 * non-LFN) 32-byte entry, with the SAME sentinels/filtering as
 * fat12_read_root_dir (0x00 STOP, 0xE5 SKIP, attr 0x0F LFN SKIP).
 *
 *   - dir->is_root: delegates to fat12_read_root_dir VERBATIM (the root path
 *     stays byte-identical so existing callers/oracles remain green).
 *   - else: walks dir->start_cluster's cluster chain. Each cluster is gated
 *     through fat12_cluster_in_range BEFORE the LBA math, its sectors are read
 *     at BPB_CLUSTER_LBA, the chain advances one fat12_next_cluster step at a
 *     time (mirroring fat12_read_partial's incremental walk), the step count is
 *     anti-hang bounded by vol->total_clusters+2 (The constitution), and the walk stops
 *     at EOC. Within each cluster the per-32-byte-entry inner loop applies the
 *     same sentinels as the root reader; a non-zero cb return is propagated
 *     verbatim (early stop). A subdir is NOT bounded by root_entry_count.
 *
 * `sector_buf` (>=512 for the subdir path; >=512 for root)
 * is caller scratch; `fat`/`fat_len` is the whole-FAT buffer (only the subdir
 * path needs it). Fail loud (The constitution): NULL arg -> FAT12_ERR_NULL; a read error
 * -> FAT12_ERR_READ; a corrupt/cyclic chain -> FAT12_ERR_CHAIN. Returns FAT12_OK
 * after the full scan, or the callback's non-zero value on an early stop.
 */
int fat12_read_dir(const fat12_volume_t *vol, const fat12_dir_t *dir,
                   void *sector_buf, const void *fat, uint32_t fat_len,
                   fat12_dirent_cb cb, void *user);

/*
 * fat12_resolve_path: resolve a backslash-separated 8.3 path (e.g.
 * "A:\\SUB\\DEEP\\DEEP.TXT") to its FINAL dir entry (*out_entry) and the
 * directory that contains it (*out_dir), starting from the root.
 *
 *   - A leading drive prefix (any letter + ':') is stripped.
 *   - The path is split on '\\'. Each NON-FINAL component is found in the
 *     current directory (fat12_read_dir + an exact 11-byte 8.3 compare) and
 *     MUST be a directory (DIR_ATTR_DIRECTORY) else FAT12_ERR_NOT_FOUND; the
 *     cursor descends into it. '.' is a no-op; '..' pops to the parent's
 *     start_cluster (start_cluster==0 normalizes to the root, is_root=1, BEFORE
 *     any cluster-LBA math so BPB_CLUSTER_LBA never underflows).
 *   - The FINAL component is resolved into *out_entry with *out_dir set to its
 *     containing directory. An empty path or a trailing '\\' resolves to the
 *     directory itself: *out_dir is that directory and *out_entry is a
 *     synthesized DIR_ATTR_DIRECTORY marker (start_cluster = the dir's).
 *
 * Component-internal '\\' / ':' stay rejected by parse_name83 (after the
 * top-level split). `sector_buf` (>=512) + `fat`/`fat_len`
 * (whole-FAT buffer) are scratch/decode inputs. Fail loud (The constitution): NULL ->
 * FAT12_ERR_NULL; a missing/typed-wrong component -> FAT12_ERR_NOT_FOUND; read
 * errors propagated. Returns FAT12_OK with *out_dir + *out_entry set.
 */
int fat12_resolve_path(const fat12_volume_t *vol, void *sector_buf,
                       const void *fat, uint32_t fat_len, const char *path,
                       fat12_dir_t *out_dir, dir_entry_t *out_entry);

/*
 * fat12_resolve_path_from: identical to fat12_resolve_path EXCEPT the descent
 * begins in the directory whose first data cluster is `start_dir_cluster`
 * (0 == the fixed root, normalized BEFORE any cluster math) instead of always
 * the root. This is the additive base-seeding primitive a non-root CWD needs
 * (beads initech-u6wa, AH=3Bh CHDIR): a RELATIVE path (no leading '\', no drive
 * prefix) descends from the caller's CWD cluster, while the CALLER passes 0 for
 * an ABSOLUTE or drive-prefixed path so it descends from the root regardless.
 * fat12_resolve_path is now the thin start_dir_cluster==0 wrapper, so root
 * behavior is byte-identical. Ref: PRD Sec 6.5 (DOS path resolution); the DOS
 * 3.3 CHDIR contract (a relative path is taken from the current directory).
 */
int fat12_resolve_path_from(const fat12_volume_t *vol, void *sector_buf,
                            const void *fat, uint32_t fat_len, const char *path,
                            uint16_t start_dir_cluster,
                            fat12_dir_t *out_dir, dir_entry_t *out_entry);

/* ---- NEXT tasks (beads initech-adf continuation); NOT implemented here ---- *
 *   With root-dir enumeration + find + file-read landed, the FAT12 READ path
 *   is essentially complete. Remaining, as SEPARATE issues:
 *     - the DOS-API (int21) wiring of subdir traversal -- beads initech-mzxa
 *       (Layer 2; consumes fat12_read_dir / fat12_resolve_path from Layer 1).
 *     - the FAT WRITE path (allocate clusters, update both FATs, write dir
 *       entries) -- beads initech-509.11; blockdev write_sectors is still NULL.
 *     - the differential-vs-mtools `test-fat` gate wiring (beads initech-5cu).
 */

#endif /* INITECH_INITECHDOS_FAT12_H */
