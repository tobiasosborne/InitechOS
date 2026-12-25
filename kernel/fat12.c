/*
 * os/initechdos/fat12.c -- FAT12 volume mount + BPB parse (INITECHDOS).
 *
 * THE ARTIFACT (the repository contract): shipped InitechDOS kernel code. Freestanding
 * C -- only <stdint.h> / <stddef.h>, NO libc, NO malloc. Buffers are caller-
 * provided. Builds freestanding (target) and hosted (factory oracle).
 *
 * Ref (the repository contract):
 *   - PRD Sec 6.1 (InitechDOS FAT/disk path).
 *   - ADR-0003 DEC-07 (Sec 5.7): "boot sector; first FAT; second (redundant)
 *     FAT; fixed-size root directory; data area."
 *   - docs/research/fat12-ground-truth.md:
 *       Sec 1 (BPB layout), Sec 2 (derived geometry + FAT type rule).
 *   - kernel/include/dos_structs.h (locked bpb_t, BPB_* geometry macros).
 *
 * This slice implements mount/parse/classify (prior step) plus FAT12 12-bit
 * entry decode + cluster-chain walk (this step). Dir enumerate and file read
 * are the next tasks (declared TODO in fat12.h).
 *
 * ASCII-clean (the repository contract). Reproducible: no timestamps / host paths (the repository contract).
 */

#include "fat12.h"

/* IBM DOS 3.30 TR pp2-31,4-17,5-8..9; kernel/include/dos_structs.h:
 * clusters are allocation units, not scratch-buffer units. Stream their
 * sectors through the kernel's fixed 512-byte buffer (PRD Sec 6.1). */
static uint32_t cluster_lba(const fat12_volume_t *v, uint16_t cluster)
{
	return BPB_CLUSTER_LBA(&v->bpb, cluster);
}

static int cluster_read(const fat12_volume_t *v, uint32_t lba, uint32_t off,
                        uint8_t *out, uint32_t len, void *scratch)
{
	uint8_t *buf = (uint8_t *)scratch;
	while (len) {
		uint32_t pos = off % BLOCKDEV_SECTOR_SIZE;
		uint32_t n = BLOCKDEV_SECTOR_SIZE - pos;
		if (n > len) n = len;
		if (fat12_read_sectors(v, lba + off / BLOCKDEV_SECTOR_SIZE, 1u, buf))
			return FAT12_ERR_READ;
		for (uint32_t i = 0u; i < n; i++) out[i] = buf[pos + i];
		out += n; off += n; len -= n;
	}
	return FAT12_OK;
}

/* Range RMW, including zero-filled holes (src == NULL). Unaffected sectors
 * stay on disk; only a partly covered sector needs to be read first. In a
 * cluster this write has just claimed (fresh) nothing on disk is the file's
 * yet: a partly covered sector starts as zeros, so each of its sectors is
 * written once, as DOS 3.30 asks once (critical33/write-ignore.txt). */
static int cluster_splice(const fat12_volume_t *v, uint32_t lba, uint32_t off,
                          const uint8_t *src, uint32_t len, int fresh,
                          void *scratch)
{
	uint8_t *buf = (uint8_t *)scratch;
	while (len) {
		uint32_t pos = off % BLOCKDEV_SECTOR_SIZE;
		uint32_t n = BLOCKDEV_SECTOR_SIZE - pos;
		uint32_t sector = lba + off / BLOCKDEV_SECTOR_SIZE;
		if (n > len) n = len;
		if (fresh) {
			for (uint32_t i = 0u; i < BLOCKDEV_SECTOR_SIZE; i++) buf[i] = 0u;
		} else if ((pos || n != BLOCKDEV_SECTOR_SIZE) &&
		           fat12_read_sectors(v, sector, 1u, buf)) {
			return FAT12_ERR_READ;
		}
		for (uint32_t i = 0u; i < n; i++) buf[pos + i] = src ? src[i] : 0u;
		if (fat12_write_sectors(v, sector, 1u, buf)) return FAT12_ERR_WRITE;
		if (src) src += n;
		off += n; len -= n;
	}
	return FAT12_OK;
}

/* Clear the sectors of a fresh cluster that the file bytes [lo, hi) do not
 * touch; base is the cluster's first file byte. The data splice writes the
 * touched sectors itself, once (initech-2eyfj). */
static int cluster_clear_outside(const fat12_volume_t *v, uint32_t lba,
                                 uint32_t base, uint32_t lo, uint32_t hi,
                                 void *scratch)
{
	uint8_t *buf = (uint8_t *)scratch;
	for (uint32_t i = 0u; i < BLOCKDEV_SECTOR_SIZE; i++) buf[i] = 0u;
	for (uint32_t s = 0u; s < v->bpb.sectors_per_cluster; s++) {
		uint32_t a = base + s * BLOCKDEV_SECTOR_SIZE;
		if (a < hi && a + BLOCKDEV_SECTOR_SIZE > lo) continue;
		if (fat12_write_sectors(v, lba + s, 1u, buf)) return FAT12_ERR_WRITE;
	}
	return FAT12_OK;
}

/* Write every sector of a new cluster, zero-padding after len source bytes.
 * NULL source clears the cluster. No cluster-sized static or stack buffer. */
static int cluster_fill(const fat12_volume_t *v, uint32_t lba,
                        const uint8_t *src, uint32_t len, void *scratch)
{
	uint8_t *buf = (uint8_t *)scratch;
	for (uint32_t s = 0u; s < v->bpb.sectors_per_cluster; s++) {
		uint32_t n = len < BLOCKDEV_SECTOR_SIZE ? len : BLOCKDEV_SECTOR_SIZE;
		for (uint32_t i = 0u; i < BLOCKDEV_SECTOR_SIZE; i++)
			buf[i] = src && i < n ? src[i] : 0u;
		if (fat12_write_sectors(v, lba + s, 1u, buf)) return FAT12_ERR_WRITE;
		if (src) src += n;
		len -= n;
	}
	return FAT12_OK;
}

/* Read a little-endian uint16 from an unaligned byte pointer. The on-disk BPB
 * is little-endian (brief Sec 1 / RISK-4); reading the boot signature this way
 * avoids any host-endianness assumption (the repository contract reproducibility). */
static uint16_t rd_le16(const uint8_t *p)
{
	return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

/* Ref: IBM DOS 3.30 Technical Reference pp9-7..9 (relative-sector dword,
 * little endian); p2-31 (jump/media BPB); ADR-0003 DEC-07a Sec9 explicitly
 * permits discovery in fat12_mount. Raw blockdev remains device-relative.
 * The lane contract admits type 06 as well (mtools mpartition type policy);
 * IBM 3.30 p9-8 itself documents only 01,04,05. No extended-chain walk. */
static uint32_t rd_le32(const uint8_t *p)
{
	return rd_le16(p) | ((uint32_t)rd_le16(p + 2) << 16);
}

static int boot_bpb(const uint8_t *p)
{
	return (p[0] == 0xe9u || (p[0] == 0xebu && p[2] == 0x90u)) &&
	       (p[21] == 0xf0u || p[21] >= 0xf8u);
}

/* The single offset seam. DOS logical sector 0 is the VBR, never the MBR.
 * Bounds use subtraction before addition (the repository contract, including 32-bit wrap).
 * Ref: IBM TR pp9-3,6-24..25; ADR-0003 DEC-07a Sec5.3 / DEC-15. */
/* Set only inside fat12_write_partial_owner: genuine MS-DOS 3.30 lets the
 * handle that created a read-only file write it (tests/fixtures/create-attrs33). */
static int g_creator_write;
/* initech-loy1q: the AH=40h last-write stamp, applied in the call's own
 * directory publication rather than by a second fallible write. */
static const uint16_t *g_write_stamp;
static void apply_write_stamp(dir_entry_t *de)
{
	if (g_write_stamp) {
		de->mtime = g_write_stamp[0];
		de->mdate = g_write_stamp[1];
	}
}

static int sector_range(const fat12_volume_t *v, uint32_t s, uint32_t n)
{
	return s < v->total_sectors && n <= v->total_sectors - s &&
	       v->base_lba <= UINT32_MAX - s &&
	       n <= UINT32_MAX - (v->base_lba + s);
}

int fat12_read_sectors(const fat12_volume_t *v, uint32_t s, uint32_t n, void *p)
{
	if (!v || !v->dev || !v->dev->read_sectors || !p)
		return FAT12_ERR_NULL;
	if (!sector_range(v, s, n)) return FAT12_ERR_PARTITION;
	return v->dev->read_sectors(v->dev->ctx, v->base_lba + s, n, p);
}

/* Nonzero while a subdirectory's own sectors are read. DOS 3.30 offers no
 * Ignore for a failed directory read, though a subdirectory lives in the
 * data area (initech-mek8c: genuine DOS 3.30 with a bad sector in
 * C:\SAMPLES's cluster asks "Abort, Retry, Fail?"; reports phase5/
 * s3-frame-mek8c/genuine-a.txt). The kernel's critical-error area test
 * reads it. */
static uint8_t g_directory_read;
int fat12_directory_read(void) { return g_directory_read != 0u; }
static int directory_read_sectors(const fat12_volume_t *v, uint32_t s,
                                  uint32_t n, void *p)
{
	g_directory_read++;
	int rc = fat12_read_sectors(v, s, n, p);
	g_directory_read--;
	return rc;
}

/* Nonzero while metadata is restored after a refused write. The user
 * has answered for that write, so the undo asks nothing more: genuine
 * DOS 3.30 asks once (initech-8h8py; dos/command/tests/dos33/reference/
 * md-write-refused). The kernel's critical-error hook reads it. No question
 * means no Abort, so the count is always taken back. */
static uint8_t g_undo;
int fat12_undoing(void) { return g_undo != 0u; }

static uint8_t g_verify_writes;
void fat12_set_verify(int on) { g_verify_writes = on != 0; }

int fat12_write_sectors(const fat12_volume_t *v, uint32_t s, uint32_t n,
                        const void *p)
{
	if (!v || v->fat_type != FAT_TYPE_FAT12 || !v->dev || !v->dev->write_sectors || !p)
		return FAT12_ERR_WRITE;
	if (v->metadata_uncertain && *v->metadata_uncertain && !g_undo)
		return FAT12_ERR_WRITE;
	if (!sector_range(v, s, n)) return FAT12_ERR_PARTITION;
	int rc = v->dev->write_sectors(v->dev->ctx, v->base_lba + s, n, p);
	if (rc || !g_verify_writes) return rc;
	/* VERIFY ON: read every written sector back before reporting success. */
	static uint8_t check[512];
	const uint8_t *src = (const uint8_t *)p;
	for (uint32_t i = 0; i < n; i++, src += sizeof check) {
		if (v->dev->read_sectors(v->dev->ctx, v->base_lba + s + i, 1u, check))
			return FAT12_ERR_WRITE;
		for (uint32_t k = 0; k < sizeof check; k++)
			if (check[k] != src[k]) return FAT12_ERR_WRITE;
	}
	return 0;
}

static int mount_primary(fat12_volume_t *vol, const blockdev_t *dev, void *sector_buf, unsigned primary)
{
	const uint8_t *sec;
	uint16_t sig;
	uint32_t total_sectors;
	uint32_t data_sectors;
	uint32_t root_dir_sectors;
	uint32_t partition_sectors = 0u;

	/* Fail loud on NULLs (the repository contract): a missing dev or buffer is a programming
	 * error, not something to paper over. */
	if (vol == NULL || dev == NULL || sector_buf == NULL ||
	    dev->read_sectors == NULL) {
		return FAT12_ERR_NULL;
	}

	/* No windowed FAT reader by default (beads initech-d27i): the historical
	 * whole-FAT path stays byte-identical for every caller that does not opt in.
	 * Set BEFORE any further early return so a partially-validated vol never
	 * carries a garbage fat_window pointer (the repository contract -- an uninitialized pointer
	 * would route the decode through junk and crash). fileio_fat_bind installs a
	 * window for a FAT16 volume; a unit caller that walks via a whole-FAT buffer
	 * leaves this NULL. */
	vol->fat_window = 0;
	vol->metadata_uncertain = 0;
	vol->undo_entry = 0;
	vol->dev = dev;
	vol->base_lba = 0u;
	vol->total_sectors = 0u;
	vol->bpb.hidden_sectors = 0u; /* diagnostic context even on early errors */

	/* Read the boot sector (LBA 0, one sector) into the caller's scratch. */
	if (dev->read_sectors(dev->ctx, 0u, 1u, sector_buf) != 0) {
		return FAT12_ERR_READ;
	}
	sec = (const uint8_t *)sector_buf;

	/* Validate the 0xAA55 boot signature at offset 510 (brief Sec 1). */
	sig = rd_le16(sec + FAT12_BOOTSIG_OFFSET);
	if (sig != FAT12_BOOTSIG_VALUE) {
		return FAT12_ERR_SIGNATURE;
	}

	if (primary || !boot_bpb(sec)) {
		uint32_t chosen = 0u;
		unsigned active = 0u;
		for (unsigned i = 0u; i < 4u; i++) {
			const uint8_t *e = sec + 446u + i * 16u;
			uint8_t type = e[4];
			/* IBM TR pp9-5,9-8: only 00/80, only one active. */
			if (e[0] != 0u && e[0] != 0x80u) return FAT12_ERR_PARTITION;
			if (e[0] == 0x80u && ++active > 1u) return FAT12_ERR_PARTITION;
			if (type == 1u || type == 4u || type == 6u
			   ) {
				if (primary ? i+1u == primary : (!chosen || e[0] == 0x80u))
                    chosen = 446u + i * 16u;
			}
		}
		if (!chosen) return FAT12_ERR_PARTITION;
		vol->base_lba = rd_le32(sec + chosen + 8u);
		partition_sectors = rd_le32(sec + chosen + 12u);
		if (!vol->base_lba || !partition_sectors ||
		    partition_sectors > UINT32_MAX - vol->base_lba)
			return FAT12_ERR_PARTITION;
		if (dev->read_sectors(dev->ctx, vol->base_lba, 1u, sector_buf))
			return FAT12_ERR_READ;
		if (rd_le16(sec + FAT12_BOOTSIG_OFFSET) != FAT12_BOOTSIG_VALUE)
			return FAT12_ERR_SIGNATURE;
		if (!boot_bpb(sec)) return FAT12_ERR_PARTITION;
	}

	/* Copy the BPB (offsets 0x00..0x3D, the first 62 bytes; brief Sec 6 /
	 * kernel/include/dos_structs.h). bpb_t is packed, so a byte-wise copy from the
	 * boot sector reproduces the on-disk little-endian layout exactly. */
	{
		uint8_t *dst = (uint8_t *)&vol->bpb;
		size_t i;
		for (i = 0; i < sizeof(vol->bpb); i++) {
			dst[i] = sec[i];
		}
	}
	/* ADR-0003 DEC-07a: require equality, not two additive offsets. The
	 * shipped ATA superfloppy remains valid (explicit lane ruling over the
	 * old BIOS-first heuristic). IBM TR p2-31 names the hidden-sector field;
	 * pp9-7..9 define the partition's preceding-sector count. */
	if (vol->bpb.hidden_sectors != vol->base_lba)
		return FAT12_ERR_PARTITION;

	/* Sector size must be 512 (brief Sec 1; BLOCKDEV_SECTOR_SIZE). Anything
	 * else means a non-floppy or corrupt BPB -- fail loud (the repository contract). */
	if (vol->bpb.bytes_per_sector != BLOCKDEV_SECTOR_SIZE) {
		return FAT12_ERR_SECTOR_SIZE;
	}

	/* Geometry sanity: divisors must be nonzero before we use them. A zero
	 * sectors_per_cluster / num_fats / sectors_per_fat / total sectors is
	 * nonsense geometry, not a usable volume (the repository contract -- panic-grade). */
	if (vol->bpb.sectors_per_cluster == 0u ||
	    vol->bpb.num_fats == 0u ||
	    vol->bpb.sectors_per_fat == 0u ||
	    vol->bpb.root_entry_count == 0u) {
		return FAT12_ERR_GEOMETRY;
	}

	/* total_sectors: 16-bit field, or the 32-bit field when it is zero
	 * (brief Sec 1 note on total_sectors_32). */
	total_sectors = vol->bpb.total_sectors_16 != 0u
	                  ? (uint32_t)vol->bpb.total_sectors_16
	                  : vol->bpb.total_sectors_32;
	if (total_sectors == 0u) {
		return FAT12_ERR_GEOMETRY;
	}
	if (partition_sectors && total_sectors > partition_sectors)
		return FAT12_ERR_PARTITION;
	vol->total_sectors = total_sectors;
	vol->extent_sectors = partition_sectors ? partition_sectors : total_sectors;

	/* Derived geometry (brief Sec 2; macros in kernel/include/dos_structs.h). */
	vol->dev              = dev;
	vol->first_fat_sector = BPB_FAT1_SECTOR(&vol->bpb);
	vol->root_dir_sector  = BPB_ROOT_DIR_SECTOR(&vol->bpb);
	root_dir_sectors      = BPB_ROOT_DIR_SECTORS(&vol->bpb);
	vol->root_dir_sectors = root_dir_sectors;
	vol->first_data_sector= BPB_FIRST_DATA_SECTOR(&vol->bpb);

	/* The data area must lie within the volume and not before the root dir. */
	if (vol->first_data_sector >= total_sectors ||
	    vol->first_data_sector <= vol->root_dir_sector) {
		return FAT12_ERR_GEOMETRY;
	}

	/* IBM DOS 3.30 TR p2-31: allocation units must be powers of two.
	 * Lane contract caps them at 64 sectors (32 KiB). Scratch stays one
	 * sector: all cluster data I/O below is streamed, never buffered whole. */
	if (vol->bpb.sectors_per_cluster == 0u ||
	    vol->bpb.sectors_per_cluster > FAT12_MAX_SPC ||
	    (vol->bpb.sectors_per_cluster & (vol->bpb.sectors_per_cluster - 1u)))
		return FAT12_ERR_CLUSTER_SIZE;

	/* total_clusters = data_sectors / sectors_per_cluster (brief Sec 2). */
	data_sectors        = total_sectors - vol->first_data_sector;
	vol->total_clusters = data_sectors / vol->bpb.sectors_per_cluster;

	/* Classify FAT12 vs FAT16 SOLELY by cluster count (brief Sec 2 / RISK-8;
	 * the fs_type string is informational and unreliable). */
	if (vol->total_clusters < FAT12_MAX_CLUSTERS) {
		vol->fat_type = FAT_TYPE_FAT12;
	} else if (vol->total_clusters < FAT16_MAX_CLUSTERS) {
		/* A real FAT16 volume (beads initech-z01, READ-ONLY, non-partitioned).
		 * FAT16 is ACCEPTED now: the link decode + EOC/bad thresholds differ for
		 * a 16-bit FAT, but the chain WALKERS are parameterized by the decode
		 * primitive (fat12_next_cluster dispatches to fat16_next_cluster on
		 * fat_type) + vol-aware classify helpers (chain_is_eoc/_free/_bad), so a
		 * FAT16 volume reads correctly with no 12-bit mis-decode (the bcg.4
		 * concern that previously forced a reject) and the FAT12 path stays
		 * byte-identical. Ref (the repository contract): docs/research/fat16-ground-truth.md
		 * Sec 0/2/3; Microsoft FAT spec Sec 3.2. WRITE is deferred (509.11);
		 * the FAT12 WRITE primitives are never invoked on a FAT16 volume. */
		vol->fat_type = FAT_TYPE_FAT16;
	} else {
		/* FAT32 is out of scope for this slice; do not silently mis-handle. */
		return FAT12_ERR_GEOMETRY;
	}

	/* Microsoft FAT specification v1.03 pp. 15-16: each table holds
	 * CountofClusters + 2 entries, including the two reserved entries. */
	uint32_t fat_size = (uint32_t)vol->bpb.sectors_per_fat * vol->bpb.bytes_per_sector;
	uint32_t fat_entries = vol->fat_type == FAT_TYPE_FAT12 ? fat_size * 2u / 3u
	                                                       : fat_size / 2u;
	if (fat_entries < vol->total_clusters + 2u)
		return FAT12_ERR_GEOMETRY;

	return FAT12_OK;
}

/*
 * fat12_read_fat -- read the entire first FAT contiguously (brief RISK-1).
 *
 * Ref (the repository contract): docs/research/fat12-ground-truth.md RISK-1 -- "read the entire
 *   FAT into memory ... eliminates the boundary case entirely." The first FAT
 *   begins at vol->first_fat_sector (= reserved_sectors) and spans
 *   sectors_per_fat sectors (brief Sec 2).
 */
/* DEC-18: explicit primary positions never follow the active partition. */
int fat12_mount_primary(fat12_volume_t *vol, const blockdev_t *dev,
                        void *sector_buf, unsigned primary)
{
    if (!primary || primary > 4u) return FAT12_ERR_PARTITION;
    return mount_primary(vol, dev, sector_buf, primary);
}
int fat12_mount(fat12_volume_t *vol, const blockdev_t *dev, void *sector_buf)
{ return mount_primary(vol, dev, sector_buf, 0u); }

int fat12_read_fat(const fat12_volume_t *vol, void *fat_buf, uint32_t fat_buf_len)
{
	uint32_t fat_bytes;

	if (vol == NULL || fat_buf == NULL || vol->dev == NULL ||
	    vol->dev->read_sectors == NULL) {
		return FAT12_ERR_NULL;
	}

	/* Whole-FAT size in bytes (brief RISK-1: 9 * 512 = 4608 for 1.44 MB).
	 * bytes_per_sector and sectors_per_fat were range-checked at mount. */
	fat_bytes = (uint32_t)vol->bpb.sectors_per_fat *
	            (uint32_t)vol->bpb.bytes_per_sector;

	/* Fail loud if the caller's buffer cannot hold the whole FAT (the repository contract):
	 * a partial FAT would silently misdecode straddling entries. */
	if (fat_buf_len < fat_bytes) {
		return FAT12_ERR_BUFFER;
	}

	/* One contiguous read of all sectors_per_fat sectors of FAT #1. */
	if (fat12_read_sectors(vol, vol->first_fat_sector,
	                           vol->bpb.sectors_per_fat, fat_buf) != 0) {
		return FAT12_ERR_READ;
	}

	return FAT12_OK;
}

/* ------------------------------------------------------------------------ *
 * Windowed/streaming FAT-sector read (beads initech-d27i).
 *
 * The whole-FAT load (fat12_read_fat) cannot serve a FAT16 volume in-kernel:
 * the FAT can be ~32 KB+ (8 MB volume => 64 sectors), far larger than the
 * kernel's shrunk g_fat. fat12_read_fat_sector fetches ONLY the FAT sector(s)
 * holding the current cluster's entry into a small (>= 2 sector) window, with a
 * tiny cache so a sequential chain walk does not re-read the same sector. The
 * load-bearing hazard: a FAT12 12-bit entry can STRADDLE a sector boundary
 * (off (c*3)/2 == k*512+511), so the fetch MUST pull BOTH sectors. FAT16 entries
 * (off c*2, always even) never straddle (an even offset's high byte is at most
 * 510 within a sector). Ref (the repository contract): docs/research/fat12-ground-truth.md RISK-1
 * (straddle), Sec 3 (decode); docs/research/fat16-ground-truth.md Sec 2/3.
 * ------------------------------------------------------------------------ */

void fat12_fat_window_init(fat12_fat_window_t *win, void *buf, uint32_t buf_len)
{
	if (win == NULL) {
		return;
	}
	win->buf                 = (uint8_t *)buf;
	win->buf_len             = buf_len;
	win->cached_first_sector = 0u;
	win->cached_count        = 0u;
	win->valid               = 0;
}

int fat12_read_fat_sector(const fat12_volume_t *vol, uint16_t cluster,
                          uint32_t *out_off)
{
	fat12_fat_window_t *win;
	uint32_t abs_off;     /* FAT-relative byte offset of the entry (off, off+1)  */
	uint32_t fat_bytes;   /* total bytes in one FAT (range bound)                */
	uint32_t first_sec;   /* FAT-relative sector index holding byte abs_off      */
	uint32_t need_count;  /* FAT sectors to fetch (2 iff the entry straddles)    */
	uint32_t sec_bytes;
	int      straddle;

	if (vol == NULL || out_off == NULL || vol->fat_window == NULL ||
	    vol->dev == NULL || vol->dev->read_sectors == NULL) {
		return FAT12_ERR_NULL;
	}
	win = vol->fat_window;
	if (win->buf == NULL) {
		return FAT12_ERR_NULL;
	}

	/* Clusters 0 and 1 are reserved, not data clusters (brief Sec 3). */
	if (cluster < FAT12_FIRST_DATA_CLUSTER) {
		return FAT12_ERR_CLUSTER;
	}

	sec_bytes = (uint32_t)vol->bpb.bytes_per_sector;   /* validated == 512 at mount */

	/* The FAT entry's byte offset within the FAT. FAT16: cluster*2 (a clean
	 * little-endian uint16, ALWAYS even, so it never straddles -- an even offset's
	 * high byte sits at most at sector byte 510). FAT12: (cluster*3)/2, a 12-bit
	 * packed entry that STRADDLES a sector boundary when off % 512 == 511
	 * (docs/research/fat12-ground-truth.md RISK-1). */
	if (vol->fat_type == FAT_TYPE_FAT16) {
		abs_off = (uint32_t)cluster * 2u;
	} else {
		abs_off = ((uint32_t)cluster * 3u) / 2u;
	}

	/* The entry spans bytes abs_off..abs_off+1; both must lie inside the FAT
	 * (the repository contract -- never read past the FAT / off an out-of-volume cluster). */
	fat_bytes = (uint32_t)vol->bpb.sectors_per_fat * sec_bytes;
	if (abs_off + 1u >= fat_bytes) {
		return FAT12_ERR_CLUSTER;
	}

	first_sec = abs_off / sec_bytes;
	/* The entry straddles iff its high byte (abs_off+1) lands in the NEXT sector,
	 * i.e. abs_off is the last byte of its sector. Only FAT12 can hit this. */
	straddle  = ((abs_off % sec_bytes) == (sec_bytes - 1u));
	need_count = straddle ? 2u : 1u;

	/* The window must be able to hold need_count sectors (>= 2 for a straddle). */
	if (win->buf_len < need_count * sec_bytes) {
		return FAT12_ERR_BUFFER;
	}

	/* read_first_sec is the sector the LBA read pulls; it equals first_sec in a
	 * real build. The off-by-one mutant perturbs ONLY the read LBA (not the
	 * bookkeeping first_sec used for the in-window offset below), so the window
	 * holds the WRONG sector's bytes while *out_off stays in-bounds -- a clean
	 * garbage-data RED, not an out-of-bounds crash. */
	uint32_t read_first_sec = first_sec;

	/* Tiny cache: if the needed sector(s) are already resident, skip the device
	 * read (the common case in a sequential chain walk -- consecutive clusters
	 * share a FAT sector). A cache hit requires the window to cover BOTH
	 * first_sec and first_sec+need_count-1. The cache keys on the BOOKKEEPING
	 * first_sec (so *out_off and the hit test agree). */
	if (!(win->valid &&
	      first_sec >= win->cached_first_sector &&
	      first_sec + need_count <= win->cached_first_sector + win->cached_count)) {
		/* Miss: read need_count sector(s) into the window. */
		uint32_t lba = vol->first_fat_sector + read_first_sec;
		if (fat12_read_sectors(vol, lba, need_count,
		                           win->buf) != 0) {
			win->valid = 0;
			return FAT12_ERR_READ;
		}
		win->cached_first_sector = first_sec;
		win->cached_count        = need_count;
		win->valid               = 1;
	}

	/* In-window byte offset of the entry: absolute offset minus the byte offset
	 * of the window's first cached sector. */
	*out_off = abs_off - win->cached_first_sector * sec_bytes;
	return FAT12_OK;
}

/* fat12_last_cluster (defined below) -- forward decl so the in-range predicate
 * can be used by the chain walkers above its definition. */
static uint16_t fat12_last_cluster(const fat12_volume_t *vol);

/* fat12_cluster_in_range -- true iff `c` is a valid DATA cluster, i.e. in
 * [FAT12_FIRST_DATA_CLUSTER, last_data_cluster]. A link value above the last
 * data cluster but below the bad/EOC range (0xFF7) decodes as a normal pointer
 * and, on the 1.44 MB geometry, its FAT byte offset still sits inside the
 * whole-FAT buffer -- so the buffer-bounds check in fat12_next_cluster does NOT
 * catch it. Used as an LBA it would silently map to a wrong (or out-of-volume)
 * sector. This explicit upper bound is the only thing that catches it (bcg.3).
 * Ref: docs/research/fat12-ground-truth.md Sec 2-3; the repository contract. */
static int fat12_cluster_in_range(const fat12_volume_t *vol, uint16_t c)
{
	return c >= FAT12_FIRST_DATA_CLUSTER && c <= fat12_last_cluster(vol);
}

/*
 * fat16_next_cluster -- decode the 16-bit FAT16 entry for `cluster` (beads
 * initech-z01, READ-ONLY). A SEPARATE decoder, NOT the 12-bit fat12 decode with
 * a mask: FAT16 is a flat little-endian uint16_t array, byte_offset = cluster*2,
 * no nibble packing, no even/odd case.
 *
 * Ref (the repository contract): docs/research/fat16-ground-truth.md Sec 3 --
 *   byte_offset = N*2;  entry = fat[off] | (fat[off+1]<<8).
 * Worked examples (CHAIN16.TXT 3->4->5->6->EOC; cluster 7 entry 0x0008)
 * verified there against a real mkfs.fat -F 16 image.
 */
int fat16_next_cluster(const fat12_volume_t *vol, const void *fat,
                       uint32_t fat_len, uint16_t cluster, uint16_t *out_next)
{
	const uint8_t *b;
	uint32_t       off;

	if (out_next == NULL) {
		return FAT12_ERR_NULL;
	}

	/* WINDOWED dispatch (beads initech-d27i): when the volume carries a FAT
	 * window, stream the FAT sector holding this cluster's entry instead of
	 * needing a whole-FAT buffer (a FAT16 FAT is far too large for kernel BSS).
	 * fat12_read_fat_sector validates cluster>=2 + range, fills the window, and
	 * returns the in-window offset; the decode below is byte-identical, just over
	 * the window buffer rather than the caller's `fat`. FAT16 entries (cluster*2)
	 * never straddle, so a 1-sector fetch always suffices. */
	if (vol != NULL && vol->fat_window != NULL) {
		uint32_t win_off;
		int      rc = fat12_read_fat_sector(vol, cluster, &win_off);
		if (rc != FAT12_OK) {
			return rc;
		}
		b   = vol->fat_window->buf;
		off = win_off;
		*out_next = (uint16_t)((uint16_t)b[off] | ((uint16_t)b[off + 1u] << 8));
		return FAT12_OK;
	}

	(void)vol; /* whole-FAT path: decode is a pure function of the flat buffer */

	if (fat == NULL) {
		return FAT12_ERR_NULL;
	}

	/* Clusters 0 and 1 are reserved, not data clusters (brief Sec 3). */
	if (cluster < FAT12_FIRST_DATA_CLUSTER) {
		return FAT12_ERR_CLUSTER;
	}

	/* byte_offset = cluster*2 (FAT16 entry stride; brief Sec 3). */
	off = (uint32_t)cluster * 2u;
	/* Both b[off] and b[off+1] must be in range -- bounds-check before reading
	 * (the repository contract). Catches an out-of-volume cluster index. */
	if (off + 1u >= fat_len) {
		return FAT12_ERR_CLUSTER;
	}

	b = (const uint8_t *)fat;
	/* Little-endian 16-bit entry, used VERBATIM (no mask): a valid FAT16 cluster
	 * pointer can exceed 0x0FFF, and the EOC value 0xFFFF must survive intact for
	 * the >= 0xFFF8 classification (brief Sec 3). */
	*out_next = (uint16_t)((uint16_t)b[off] | ((uint16_t)b[off + 1u] << 8));

	return FAT12_OK;
}

/*
 * fat12_next_cluster -- decode the next-cluster link for `cluster`. DISPATCHES
 * on vol->fat_type (beads initech-z01): a FAT16 volume decodes via the separate
 * 16-bit fat16_next_cluster; a FAT12 volume runs the 12-bit decode below,
 * BYTE-IDENTICAL to its historical behavior (the FAT12 path is unchanged). Every
 * higher-level chain walker funnels through here, so this single dispatch makes
 * read_file / read_partial / read_dir / resolve_path / the dir scans correct for
 * both FAT types with no duplicated walk logic.
 *
 * Ref (the repository contract): docs/research/fat12-ground-truth.md Sec 3 (12-bit decode) +
 *   fat16-ground-truth.md Sec 0/3 (the decode is the only per-type difference).
 *   FAT12: byte_offset = (N*3)/2; v = b[off]|(b[off+1]<<8);
 *          entry = (N even) ? (v & 0x0FFF) : (v >> 4).
 */
int fat12_next_cluster(const fat12_volume_t *vol, const void *fat,
                       uint32_t fat_len, uint16_t cluster, uint16_t *out_next)
{
	const uint8_t *b;
	uint32_t       off;
	uint16_t       v;

	if (out_next == NULL) {
		return FAT12_ERR_NULL;
	}

	/* FAT16 dispatch (beads initech-z01): a FAT16 volume must NOT be decoded by
	 * the 12-bit path (the M5 mutation -- garbage chains). vol may be NULL for a
	 * few decode-only unit callers; treat a NULL vol as FAT12 (the historical
	 * decode-is-a-pure-function-of-the-buffer contract, brief Sec 3).
	 * fat16_next_cluster itself handles the windowed dispatch (beads d27i). */
	if (vol != NULL && vol->fat_type == FAT_TYPE_FAT16) {
		return fat16_next_cluster(vol, fat, fat_len, cluster, out_next);
	}

	/* WINDOWED dispatch (beads initech-d27i): a FAT12 volume with a FAT window
	 * streams the FAT sector(s) holding this cluster's 12-bit entry -- fetching
	 * BOTH sectors when the entry STRADDLES a boundary -- so the decode below is
	 * byte-identical to the whole-FAT path over a tiny window. fat12_read_fat_
	 * sector returns the in-window offset; b/off then point into the window. */
	if (vol != NULL && vol->fat_window != NULL) {
		uint32_t win_off;
		int      rc = fat12_read_fat_sector(vol, cluster, &win_off);
		if (rc != FAT12_OK) {
			return rc;
		}
		b = vol->fat_window->buf;
		v = (uint16_t)((uint16_t)b[win_off] | ((uint16_t)b[win_off + 1u] << 8));
		if ((cluster & 1u) == 0u) {
			*out_next = (uint16_t)(v & FAT12_ENTRY_MASK);
		} else {
			*out_next = (uint16_t)((v >> 4) & FAT12_ENTRY_MASK);
		}
		return FAT12_OK;
	}

	if (fat == NULL) {
		return FAT12_ERR_NULL;
	}

	/* Clusters 0 and 1 are reserved, not data clusters (brief Sec 3). */
	if (cluster < FAT12_FIRST_DATA_CLUSTER) {
		return FAT12_ERR_CLUSTER;
	}

	/* byte_offset = (cluster*3)/2 (integer div). Both b[off] and b[off+1]
	 * must be in range -- bounds-check before reading (the repository contract). The whole-FAT
	 * buffer made boundary straddles harmless; this catches an out-of-volume
	 * cluster index. */
	off = ((uint32_t)cluster * 3u) / 2u;
	if (off + 1u >= fat_len) {
		return FAT12_ERR_CLUSTER;
	}

	b = (const uint8_t *)fat;
	v = (uint16_t)((uint16_t)b[off] | ((uint16_t)b[off + 1u] << 8));

	/* Even cluster -> low 12 bits; odd cluster -> high 12 bits (brief Sec 3). */
	if ((cluster & 1u) == 0u) {
		*out_next = (uint16_t)(v & FAT12_ENTRY_MASK);
	} else {
		*out_next = (uint16_t)((v >> 4) & FAT12_ENTRY_MASK);
	}

	return FAT12_OK;
}

/* ------------------------------------------------------------------------ *
 * Vol-aware chain CLASSIFICATION (beads initech-z01).
 *
 * The raw value fat12_next_cluster returns is a 12-bit value on a FAT12 volume
 * and a 16-bit value on a FAT16 volume; the EOC/bad/free thresholds differ
 * (FAT12 0xFF8/0xFF7; FAT16 0xFFF8/0xFFF7). A bare fat12_is_eoc(v) would wrongly
 * flag a valid FAT16 cluster pointer >= 0xFF8 as EOC (the M3 failure). These
 * helpers dispatch on vol->fat_type so the chain walkers classify correctly for
 * both types; for a FAT12 volume they reduce EXACTLY to the FAT12 predicates, so
 * the FAT12 path stays byte-identical. Ref: docs/research/fat16-ground-truth.md
 * Sec 3 (special values per type); Microsoft FAT spec Sec 3.2.
 * ------------------------------------------------------------------------ */
static int chain_is_eoc(const fat12_volume_t *vol, uint16_t v)
{
	if (vol != NULL && vol->fat_type == FAT_TYPE_FAT16) {
		return fat16_is_eoc(v);   /* >= 0xFFF8 */
	}
	return fat12_is_eoc(v);       /* >= 0xFF8 (FAT12) */
}
static int chain_is_free(const fat12_volume_t *vol, uint16_t v)
{
	if (vol != NULL && vol->fat_type == FAT_TYPE_FAT16) {
		return fat16_is_free(v);  /* == 0x0000 (same numeric as FAT12 0x000) */
	}
	return fat12_is_free(v);
}
static int chain_is_bad(const fat12_volume_t *vol, uint16_t v)
{
	if (vol != NULL && vol->fat_type == FAT_TYPE_FAT16) {
		return fat16_is_bad(v);   /* == 0xFFF7 */
	}
	return fat12_is_bad(v);
}
/* Size round 7 (initech-5qsm): the walkers' common guard -- `cur` is not a
 * usable chain member (outside the data range, free, or bad) -- as one body
 * instead of twelve open-coded copies. Same three pure predicates, same
 * short-circuit order. */
static __attribute__((noinline)) int chain_link_unusable(const fat12_volume_t *vol,
                                                         uint16_t cur)
{
	return !fat12_cluster_in_range(vol, cur) || chain_is_free(vol, cur) ||
	       chain_is_bad(vol, cur);
}

/*
 * File preflight, PM ruling initech-f9t: validate through EOC, without a
 * cluster-sized or chain-sized buffer, before overlay destination writes.
 * Ref: fat12-ground-truth.md Sec 3; the repository contract (bound cyclic walks).
 */
int fat12_validate_file_chain(const fat12_volume_t *vol, const void *fat,
                              uint32_t fat_len, const dir_entry_t *entry)
{
    if (vol == NULL || entry == NULL) return FAT12_ERR_NULL;
    if (entry->file_size == 0u) return FAT12_OK;
    uint32_t bytes = (uint32_t)vol->bpb.bytes_per_sector * vol->bpb.sectors_per_cluster;
    if (bytes == 0u) return FAT12_ERR_GEOMETRY;
    uint32_t need = entry->file_size / bytes + (entry->file_size % bytes != 0u);
    if (need > vol->total_clusters) return FAT12_ERR_CHAIN;
    uint16_t cur = entry->start_cluster;
    /* The reserved 0xFF0..0xFF6 / 0xFFF0..0xFFF6 markers are not data
     * clusters even on a geometry whose numerical range includes them.
     * Ref: fat12-ground-truth.md Sec 3; fat16-ground-truth.md Sec 3. */
    uint16_t reserved = vol->fat_type == FAT_TYPE_FAT16 ? 0xFFF0u : 0x0FF0u;
    /* Walking through EOC also rejects cycles beyond the declared extent.
     * The total-cluster bound terminates a cycle without a chain-sized array. */
    for (uint32_t n = 0u; n < vol->total_clusters; n++) {
        uint16_t next;
        if (cur >= reserved || chain_link_unusable(vol, cur)) return FAT12_ERR_CHAIN;
        int rc = fat12_next_cluster(vol, fat, fat_len, cur, &next);
        if (rc != FAT12_OK) return rc;
        if (chain_is_eoc(vol, next))
            return n + 1u >= need ? FAT12_OK : FAT12_ERR_CHAIN;
        cur = next;
    }
    return FAT12_ERR_CHAIN;
}

/* Follow start_cluster..EOC into the caller's bounded array. Ref: brief Sec 3;
 * max_clusters is both its capacity and the anti-hang bound (the repository contract). */
int fat12_walk_chain(const fat12_volume_t *vol, const void *fat,
                     uint32_t fat_len, uint16_t start_cluster,
                     uint16_t *out_clusters, uint32_t max_clusters,
                     uint32_t *out_count)
{
	uint16_t cur;
	uint32_t n;

	if (fat == NULL || out_clusters == NULL || out_count == NULL) {
		return FAT12_ERR_NULL;
	}
	if (start_cluster < FAT12_FIRST_DATA_CLUSTER) {
		return FAT12_ERR_CLUSTER;
	}

	cur = start_cluster;
	n   = 0u;

	for (;;) {
		uint16_t next;
		int      rc;

		/* A free or bad cluster appearing IN a chain is corruption, not a
		 * normal terminator -- fail loud (the repository contract). Checked before storing so
		 * a corrupt start_cluster is also rejected. */
		if (chain_is_free(vol, cur)) {
			return FAT12_ERR_CHAIN;
		}
		if (chain_is_bad(vol, cur)) {
			return FAT12_ERR_CHAIN;
		}
		/* An in-chain link above the last valid data cluster is corruption that
		 * the buffer-bounds check cannot catch; reject it before it is stored or
		 * mapped to an LBA (bcg.3). */
		if (!fat12_cluster_in_range(vol, cur)) {
			return FAT12_ERR_CLUSTER;
		}

		/* Anti-hang / overflow guard (the repository contract): never write past the caller's
		 * array, and never visit more clusters than it can hold. A cyclic
		 * chain hits this bound and errors instead of looping forever. */
		if (n >= max_clusters) {
			return FAT12_ERR_CHAIN;
		}
		out_clusters[n] = cur;
		n++;

		/* Decode the next link from the flat FAT buffer. */
		rc = fat12_next_cluster(vol, fat, fat_len, cur, &next);
		if (rc != FAT12_OK) {
			return rc;
		}

		/* EOC terminates the chain normally (brief Sec 3). */
		if (chain_is_eoc(vol, next)) {
			break;
		}

		cur = next;
	}

	*out_count = n;
	return FAT12_OK;
}

/* Number of 32-byte directory entries that fit in one 512-byte sector. */
#define FAT12_DIRENTS_PER_SECTOR (BLOCKDEV_SECTOR_SIZE / 32u)

/* ASCII lower->upper for the case-insensitive 8.3 compare. Freestanding: no
 * <ctype.h>; ASCII-only (the repository contract). Non-letters pass through unchanged. */
static char up_ascii(char c)
{
	if (c >= 'a' && c <= 'z') {
		return (char)(c - ('a' - 'A'));
	}
	return c;
}

/*
 * fat12_format_83 -- render the locked 8.3 name (brief Sec 4).
 *
 * Ref (the repository contract): docs/research/fat12-ground-truth.md Sec 4 -- "Stored as 11
 *   bytes (8+3), NOT separated by a dot. Space-padded (0x20) ... 0x05 first
 *   byte means the real first char is 0xE5" (RISK-3). filename[8] then
 *   extension[3] in kernel/include/dos_structs.h dir_entry_t.
 */
int fat12_format_83(const dir_entry_t *e, char *out)
{
	uint32_t i;
	uint32_t o;

	if (e == NULL || out == NULL) {
		return FAT12_ERR_NULL;
	}

	o = 0u;

	/* Name part: copy up to 8 chars, dropping trailing space padding. The
	 * 0x05 -> 0xE5 fix applies ONLY to the first byte (brief Sec 4 / RISK-3);
	 * 0xE5 is never a real padding/sentinel value once we are past byte 0. */
	for (i = 0u; i < 8u; i++) {
		uint8_t ch = e->filename[i];
		if (ch == 0x20u) {
			break; /* space padding -- name ends here (no embedded spaces) */
		}
		if (i == 0u && ch == FAT12_NAME_E5_ALIAS) {
			ch = DIR_NAME_DELETED; /* 0x05 -> 0xE5 real first character */
		}
		out[o++] = (char)ch;
	}

	/* Extension part: only if at least one non-space char. Prefix with '.'. */
	{
		uint32_t ext_len = 0u;
		for (i = 0u; i < 3u; i++) {
			if (e->extension[i] != 0x20u) {
				ext_len = i + 1u; /* last non-space index + 1 */
			}
		}
		if (ext_len > 0u) {
			out[o++] = '.';
			for (i = 0u; i < ext_len; i++) {
				out[o++] = (char)e->extension[i];
			}
		}
	}

	out[o] = '\0';
	return FAT12_OK;
}

/*
 * fat12_read_root_dir -- enumerate the fixed root directory (brief Sec 4).
 *
 * Ref (the repository contract): docs/research/fat12-ground-truth.md Sec 4 -- root dir is a
 *   FIXED region (root_dir_sector .. + root_dir_sectors), root_entry_count
 *   entries of 32 bytes; 0x00 => end (STOP), 0xE5 => deleted (SKIP),
 *   attr==0x0F => LFN (SKIP). NOT a cluster chain.
 */
int fat12_read_root_dir(const fat12_volume_t *vol, void *sector_buf,
                        fat12_dirent_cb cb, void *user)
{
	uint32_t entries_seen;
	uint32_t s;

	if (vol == NULL || sector_buf == NULL || cb == NULL ||
	    vol->dev == NULL || vol->dev->read_sectors == NULL) {
		return FAT12_ERR_NULL;
	}

	entries_seen = 0u;

	/* Read the root directory one sector at a time into the caller's scratch.
	 * Bounded by root_dir_sectors AND root_entry_count (brief Sec 4): we never
	 * read past the fixed region, and we never inspect more than the declared
	 * entry count even if the last sector is not fully populated. */
	for (s = 0u; s < vol->root_dir_sectors; s++) {
		const uint8_t *sec;
		uint32_t       i;

		if (fat12_read_sectors(vol,
		                           vol->root_dir_sector + s, 1u,
		                           sector_buf) != 0) {
			return FAT12_ERR_READ;
		}
		sec = (const uint8_t *)sector_buf;

		for (i = 0u; i < FAT12_DIRENTS_PER_SECTOR; i++) {
			const dir_entry_t *e;
			uint8_t            first;

			if (entries_seen >= vol->bpb.root_entry_count) {
				return FAT12_OK; /* consumed the whole declared root dir */
			}
			entries_seen++;

			e     = (const dir_entry_t *)(sec + i * 32u);
			first = e->filename[0];

			/* 0x00 => end of directory: no valid entries follow (brief Sec 4). */
			if (first == DIR_NAME_FREE) {
				return FAT12_OK;
			}
			/* 0xE5 => deleted: skip and continue. */
			if (first == DIR_NAME_DELETED) {
				continue;
			}
			/* attr == 0x0F => VFAT LFN slot: skip entirely (brief RISK-2). */
			if (e->attribute == FAT12_ATTR_LFN) {
				continue;
			}

			/* Surviving entry -> visit. Non-zero from cb stops early and is
			 * propagated verbatim (e.g. fat12_find's found-sentinel). */
			{
				int rc = cb(e, user);
				if (rc != 0) {
					return rc;
				}
			}
		}
	}

	return FAT12_OK;
}

/* fat12_find context: the target name (case-insensitive) and the slot the
 * matching entry is copied into. `found` flips to 1 on the first match so the
 * enumeration stops early. */
typedef struct fat12_find_ctx {
	const char  *want;       /* caller's target 8.3 name */
	dir_entry_t *out_entry;  /* destination for the match */
	int          found;      /* 0 until a match copied   */
} fat12_find_ctx_t;

/* Case-insensitive ASCII compare of two NUL-terminated 8.3 names. */
static int name83_ieq(const char *a, const char *b)
{
	uint32_t i = 0u;
	for (;;) {
		char ca = up_ascii(a[i]);
		char cb = up_ascii(b[i]);
		if (ca != cb) {
			return 0;
		}
		if (ca == '\0') {
			return 1; /* both terminated at the same point */
		}
		i++;
	}
}

/* fat12_read_root_dir visitor: format each entry's 8.3 name and, on a
 * case-insensitive match, copy the entry out and request an early stop. */
static int fat12_find_cb(const dir_entry_t *e, void *user)
{
	fat12_find_ctx_t *ctx = (fat12_find_ctx_t *)user;
	char              name[FAT12_NAME83_MAX];

	if (fat12_format_83(e, name) != FAT12_OK) {
		return 0; /* unreadable name -- treat as non-match, keep scanning */
	}
	if (name83_ieq(name, ctx->want)) {
		uint32_t       k;
		const uint8_t *src = (const uint8_t *)e;
		uint8_t       *dst = (uint8_t *)ctx->out_entry;
		for (k = 0u; k < sizeof(dir_entry_t); k++) {
			dst[k] = src[k];
		}
		ctx->found = 1;
		return 1; /* stop enumeration */
	}
	return 0;
}

/*
 * fat12_find -- locate an entry by formatted 8.3 name (brief Sec 4).
 */
int fat12_find(const fat12_volume_t *vol, void *sector_buf,
               const char *name83, dir_entry_t *out_entry)
{
	fat12_find_ctx_t ctx;
	int              rc;

	if (vol == NULL || sector_buf == NULL || name83 == NULL ||
	    out_entry == NULL) {
		return FAT12_ERR_NULL;
	}

	ctx.want      = name83;
	ctx.out_entry = out_entry;
	ctx.found     = 0;

	/* The callback returns 1 on a match (early stop). A genuine read error
	 * from fat12_read_root_dir is negative and must be propagated; the
	 * early-stop 1 is not an error -- distinguish on ctx.found. */
	rc = fat12_read_root_dir(vol, sector_buf, fat12_find_cb, &ctx);
	if (rc < 0) {
		return rc; /* propagate FAT12_ERR_READ / _NULL */
	}
	if (!ctx.found) {
		return FAT12_ERR_NOT_FOUND;
	}
	return FAT12_OK;
}

/*
 * fat12_read_file -- read exactly file_size bytes via the cluster chain,
 * walked INCREMENTALLY so a large file never materializes a whole-chain
 * buffer on the kernel stack (beads initech-dao). The historical version held
 * a uint16_t chain[2880] (~5.6 KB) on the stack, sized to the 1.44 MB floppy
 * cluster count -- a kernel-stack hazard that the FAT16 HDD geometry (far more
 * clusters, beads initech-z01) would overflow. The streaming walk below serves
 * an arbitrarily large file from the caller's single-sector `cluster_buf`,
 * stepping one fat12_next_cluster link at a time -- the SAME proven pattern as
 * fat12_read_partial (this file).
 *
 * Ref (the repository contract): docs/research/fat12-ground-truth.md Sec 3 (chain link decode:
 *   next = fat12_next_cluster; EOC >= 0xFF8; cyclic detection) + Sec 4 / RISK-5
 *   ("file_size is authoritative for the last cluster ... do not return padding
 *   zeros"). The cluster->LBA mapping is BPB_CLUSTER_LBA (kernel/include/dos_structs.h);
 *   the anti-hang guard mirrors fat12_walk_chain / fat12_read_partial (the repository contract):
 *   never step more than the volume's cluster count, so a cyclic/corrupt chain
 *   errors (FAT12_ERR_CHAIN) rather than looping forever or over-reading.
 *   Microsoft FAT spec: file_size is the authoritative byte count.
 */
int fat12_read_file(const fat12_volume_t *vol, const void *fat, uint32_t fat_len,
                    const dir_entry_t *e, void *out_buf, uint32_t out_buf_len,
                    void *cluster_buf, uint32_t *out_bytes)
{
	uint32_t  file_size;
	uint32_t  bytes_per_cluster;
	uint32_t  copied;
	uint16_t  cur;
	uint32_t  steps;
	uint32_t  max_steps;
	uint8_t  *out;
	int       rc;

	if (vol == NULL || e == NULL || out_buf == NULL || out_bytes == NULL) {
		return FAT12_ERR_NULL;
	}

	file_size = e->file_size;

	/* Never overflow the caller's buffer (the repository contract): refuse before copying. */
	if (out_buf_len < file_size) {
		return FAT12_ERR_BUFFER;
	}

	/* Zero-length file: no chain walk (start_cluster may legitimately be 0).
	 * Done before touching fat/cluster_buf so a 0-byte read needs neither. */
	if (file_size == 0u) {
		*out_bytes = 0u;
		return FAT12_OK;
	}

	/* Non-empty file from here on: a FAT source + cluster_buf are required. The
	 * FAT source is EITHER the caller's whole-FAT buffer (`fat`) OR the volume's
	 * windowed reader (vol->fat_window; beads initech-d27i) -- a windowed read
	 * legitimately passes fat==NULL, so accept it when a window is installed. */
	if ((fat == NULL && (vol == NULL || vol->fat_window == NULL)) ||
	    cluster_buf == NULL) {
		return FAT12_ERR_NULL;
	}

	bytes_per_cluster = (uint32_t)vol->bpb.sectors_per_cluster *
	                    (uint32_t)vol->bpb.bytes_per_sector;

	out    = (uint8_t *)out_buf;
	copied = 0u;
	cur    = e->start_cluster;
	steps  = 0u;
	/* Anti-hang bound (the repository contract): a valid chain visits at most total_clusters
	 * distinct data clusters; +2 covers the reserved 0/1 slack. We step at
	 * most this many times; a cyclic/corrupt chain trips it and errors instead
	 * of spinning forever -- the SAME bound fat12_read_partial uses. */
	max_steps = vol->total_clusters + 2u;

	/* Copy cluster-by-cluster, stepping the chain incrementally. The LAST
	 * cluster is truncated to whatever remains of file_size (RISK-5: no
	 * trailing padding). The chain MUST cover file_size; an EOC or a
	 * free/bad/out-of-range link before file_size is satisfied is corruption
	 * (fail loud, the repository contract). */
	while (copied < file_size) {
		uint32_t       lba;
		uint32_t       remaining;
		uint32_t       take;
		uint32_t       copy_n;

		/* An in-chain link below cluster 2, above the last data cluster, or a
		 * free/bad cluster is corruption -- never map it to an LBA (bcg.3). */
		if (chain_link_unusable(vol, cur)) {
			return FAT12_ERR_CHAIN;
		}

		remaining = file_size - copied;
		take      = remaining < bytes_per_cluster
		              ? remaining : bytes_per_cluster;
		/* RISK-5: copy only `take` bytes -- the partial last cluster never
		 * contributes its padding to out_buf. */
		copy_n = take;

		/* Stream the cluster through one sector of scratch. */
		lba = cluster_lba(vol, cur);
		rc = cluster_read(vol, lba, 0u, out + copied, copy_n, cluster_buf);
		if (rc != FAT12_OK) return rc;
		copied += copy_n;

		/* Advance to the next link only if more bytes are still wanted. */
		if (copied < file_size) {
			uint16_t next;

			rc = fat12_next_cluster(vol, fat, fat_len, cur, &next);
			if (rc != FAT12_OK) {
				return rc;
			}
			if (chain_is_eoc(vol, next)) {
				/* Chain ended before file_size bytes were satisfied -- the
				 * declared size demands more clusters than the chain has, which
				 * is corruption (fail loud, the repository contract). */
				return FAT12_ERR_CHAIN;
			}
			cur = next;
			if (++steps > max_steps) {
				return FAT12_ERR_CHAIN; /* cyclic / corrupt */
			}
		}
	}

	/* All file_size bytes are copied; `cur` is the LAST data cluster. The
	 * historical read_file (which materialized the whole chain via
	 * fat12_walk_chain) validated that the chain TERMINATES at EOC -- so a
	 * cyclic chain whose declared file_size happens to fit in its first cluster
	 * was still rejected (the corruption fuzzer's loop-chain leg asserts exactly
	 * this: read_file on a cyclic chain MUST return FAT12_ERR_CHAIN even when
	 * file_size claims one cluster). The streaming refactor preserves that
	 * contract WITHOUT an on-stack chain array: keep stepping from `cur` until
	 * EOC, bounded by the SAME anti-hang step counter, so a cycle/corruption
	 * past the last data cluster is caught (the repository contract; beads initech-dao).
	 * Ref (the repository contract): docs/research/fat12-ground-truth.md Sec 3 (chain EOC +
	 *   cyclic detection). */
	for (;;) {
		uint16_t next;

		if (chain_link_unusable(vol, cur)) {
			return FAT12_ERR_CHAIN;
		}
		rc = fat12_next_cluster(vol, fat, fat_len, cur, &next);
		if (rc != FAT12_OK) {
			return rc;
		}
		if (chain_is_eoc(vol, next)) {
			break; /* chain terminates cleanly -- the file is intact */
		}
		cur = next;
		if (++steps > max_steps) {
			return FAT12_ERR_CHAIN; /* cyclic / corrupt past the data */
		}
	}

	*out_bytes = file_size;
	return FAT12_OK;
}

/*
 * fat12_read_partial -- POSITIONED read of [offset, offset+len) via the cluster
 * chain, walked INCREMENTALLY so a large file never needs a whole-file or
 * whole-chain buffer (beads initech-lq2; foundation of the per-handle I/O epic
 * initech-6qy).
 *
 * Ref (the repository contract): docs/research/fat12-ground-truth.md Sec 3 (chain link decode:
 *   next = fat12_next_cluster; EOC >= 0xFF8) + Sec 4 / RISK-5 (file_size is
 *   authoritative; no trailing padding). The offset->cluster math mirrors the
 *   cluster sizing in fat12_read_file (this file): bytes_per_cluster =
 *   sectors_per_cluster * bytes_per_sector; the first needed cluster is
 *   offset / bytes_per_cluster steps down the chain, the byte position inside
 *   it is offset % bytes_per_cluster. The cluster->LBA map is BPB_CLUSTER_LBA
 *   (kernel/include/dos_structs.h). The anti-hang guard mirrors fat12_walk_chain (the repository contract):
 *   never step more than the volume's cluster count.
 */
int fat12_read_partial(const fat12_volume_t *vol, const void *fat,
                       uint32_t fat_len, const dir_entry_t *e,
                       uint32_t offset, uint32_t len, void *out_buf,
                       void *cluster_buf, uint32_t *out_read)
{
	uint32_t  file_size;
	uint32_t  bytes_per_cluster;
	uint32_t  avail;
	uint32_t  to_read;
	uint32_t  skip;
	uint32_t  cluster_pos;   /* byte offset within the first needed cluster   */
	uint16_t  cur;
	uint32_t  steps;
	uint32_t  max_steps;
	uint32_t  copied;
	uint8_t  *out;
	int       rc;

	/* vol/e/out_read are always required (even for clean-EOF / zero-len). */
	if (vol == NULL || e == NULL || out_read == NULL) {
		return FAT12_ERR_NULL;
	}

	file_size = e->file_size;

	/* Clean EOF: a positioned read at or past end-of-file returns zero bytes
	 * and is NOT an error (this is how a seek-then-read past the end behaves).
	 * Also covers a zero-length file (offset 0 >= size 0). Done before touching
	 * fat / out_buf / cluster_buf so the clean-EOF case needs none of them. */
	if (offset >= file_size) {
		*out_read = 0u;
		return FAT12_OK;
	}

	/* Clamp the request to what actually remains from `offset` (RISK-5: never
	 * read past file_size, no padding). */
	avail   = file_size - offset;
	to_read = (len < avail) ? len : avail;

	/* A zero-length request (caller asked for 0 bytes, or none remain after the
	 * clamp -- the latter cannot happen here since avail > 0) copies nothing. */
	if (to_read == 0u) {
		*out_read = 0u;
		return FAT12_OK;
	}

	/* Real bytes to move from here on: a FAT source + out_buf + cluster_buf are
	 * required. The FAT source is the caller's whole-FAT buffer (`fat`) OR the
	 * volume's windowed reader (vol->fat_window; beads initech-d27i) -- a windowed
	 * read passes fat==NULL, accepted when a window is installed. */
	if ((fat == NULL && (vol == NULL || vol->fat_window == NULL)) ||
	    out_buf == NULL || cluster_buf == NULL) {
		return FAT12_ERR_NULL;
	}

	bytes_per_cluster = (uint32_t)vol->bpb.sectors_per_cluster *
	                    (uint32_t)vol->bpb.bytes_per_sector;

	/* offset > 0 with a non-empty read implies a real chain. start_cluster must
	 * be a data cluster (>= 2); a free/short start is corruption (the repository contract). The
	 * incremental walk below also rejects free/bad clusters it lands on. */
	skip        = offset / bytes_per_cluster; /* whole clusters to skip past   */
	cluster_pos = offset % bytes_per_cluster; /* byte offset in first cluster  */

	cur       = e->start_cluster;
	steps     = 0u;
	/* Anti-hang bound (the repository contract): a valid chain visits at most total_clusters
	 * distinct data clusters; +2 covers the reserved 0/1 slack. We step at most
	 * this many times (skip + span); a cyclic/corrupt chain trips it and errors
	 * instead of looping forever. */
	max_steps = vol->total_clusters + 2u;

	/* Walk down to the first NEEDED cluster, rejecting an early end-of-chain or
	 * a free/bad link (the chain is too short for `offset` => corruption). */
	{
		uint32_t k;
		for (k = 0u; k < skip; k++) {
			uint16_t next;

			if (chain_link_unusable(vol, cur)) {
				return FAT12_ERR_CHAIN;
			}
			rc = fat12_next_cluster(vol, fat, fat_len, cur, &next);
			if (rc != FAT12_OK) {
				return rc;
			}
			/* Hitting EOC while still skipping means the chain is shorter than
			 * `offset` demands -- the requested range is past the real data. */
			if (chain_is_eoc(vol, next)) {
				return FAT12_ERR_CHAIN;
			}
			cur = next;
			if (++steps > max_steps) {
				return FAT12_ERR_CHAIN; /* cyclic / corrupt */
			}
		}
	}

	out    = (uint8_t *)out_buf;
	copied = 0u;

	/* Copy `to_read` bytes, cluster by cluster. The FIRST cluster starts at
	 * cluster_pos (the within-cluster byte offset); every later cluster starts
	 * at byte 0. The last cluster contributes only the remaining tail. */
	while (copied < to_read) {
		uint32_t       lba;
		uint32_t       in_off;
		uint32_t       remaining;
		uint32_t       take;

		if (chain_link_unusable(vol, cur)) {
			return FAT12_ERR_CHAIN; /* chain ended/corrupt before the range */
		}

		/* Within-cluster start: cluster_pos on the first cluster, else 0. */
		in_off    = (copied == 0u) ? cluster_pos : 0u;
		remaining = to_read - copied;
		take      = bytes_per_cluster - in_off;     /* room left in this cluster */
		if (take > remaining) {
			take = remaining;
		}

		/* Stream just the requested cluster slice through sector scratch. */
		lba = cluster_lba(vol, cur);
		rc = cluster_read(vol, lba, in_off, out + copied, take, cluster_buf);
		if (rc != FAT12_OK) return rc;
		copied += take;

		/* Advance to the next cluster only if more bytes are still wanted. */
		if (copied < to_read) {
			uint16_t next;
			rc = fat12_next_cluster(vol, fat, fat_len, cur, &next);
			if (rc != FAT12_OK) {
				return rc;
			}
			if (chain_is_eoc(vol, next)) {
				/* Chain ended before `to_read` bytes were satisfied -- and the
				 * clamp guarantees to_read <= file_size-offset, so a chain that
				 * cannot cover it is corruption (fail loud, the repository contract). */
				return FAT12_ERR_CHAIN;
			}
			cur = next;
			if (++steps > max_steps) {
				return FAT12_ERR_CHAIN; /* cyclic / corrupt */
			}
		}
	}

	*out_read = copied;
	return FAT12_OK;
}

/* ======================================================================== *
 * FAT12 WRITE path (beads initech-509.11)
 *
 * Ref (the repository contract): Microsoft FAT spec (12-bit packed entry encode = inverse of the
 *   read decode); docs/research/fat12-ground-truth.md Sec 3 (encode) + Sec 4
 *   (dir entry, normalization note); ADR-0003 DEC-07 (both FATs in sync).
 * ======================================================================== */

/*
 * fat12_set_entry -- the EXACT inverse of fat12_next_cluster's decode (brief
 * Sec 3). Read-modify-write the two straddled bytes so the neighbour's 12-bit
 * entry (which shares one byte) is preserved.
 */
int fat12_set_entry(void *fat, uint32_t fat_len, uint16_t cluster,
                    uint16_t value)
{
	uint8_t *b;
	uint32_t off;
	uint16_t v;

	if (fat == NULL) {
		return FAT12_ERR_NULL;
	}
	if (cluster < FAT12_FIRST_DATA_CLUSTER) {
		return FAT12_ERR_CLUSTER;
	}
	off = ((uint32_t)cluster * 3u) / 2u;
	if (off + 1u >= fat_len) {
		return FAT12_ERR_CLUSTER;
	}

	v = (uint16_t)(value & FAT12_ENTRY_MASK);
	b = (uint8_t *)fat;

	if ((cluster & 1u) == 0u) {
		/* even: low 8 bits in b[off]; high nibble in low nibble of b[off+1]. */
		b[off]      = (uint8_t)(v & 0xFFu);
		b[off + 1u] = (uint8_t)((b[off + 1u] & 0xF0u) | ((v >> 8) & 0x0Fu));
	} else {
		/* odd: low nibble in high nibble of b[off]; high 8 bits in b[off+1]. */
		b[off]      = (uint8_t)((b[off] & 0x0Fu) | ((v << 4) & 0xF0u));
		b[off + 1u] = (uint8_t)((v >> 4) & 0xFFu);
	}
	return FAT12_OK;
}

/* A rejected multi-sector write may have written a prefix. During undo,
 * try each sector of a rejected copy and continue to the remaining copies.
 * The disk's original bytes are the oracle (test_write_abort.c). */
static int fat12_silent(const fat12_volume_t *vol)
{
	/* A drive that does not even read its boot sector is not answering.
	 * Each further transfer may wait 31 seconds (ata.c): leave the rest of
	 * the undo to fat12_finish_undo. */
	uint8_t boot[BLOCKDEV_SECTOR_SIZE];
	return fat12_read_sectors(vol, 0u, 1u, boot) != 0;
}

static int fat12_write_fats(const fat12_volume_t *vol, const void *fat,
                            uint32_t fat_len, int restoring)
{
	uint32_t fat_bytes;
	int rc = FAT12_OK;

	if (vol == NULL || fat == NULL || vol->dev == NULL ||
	    vol->dev->write_sectors == NULL) {
		return FAT12_ERR_WRITE;   /* no write backend -> fail loud (the repository contract) */
	}

	fat_bytes = (uint32_t)vol->bpb.sectors_per_fat *
	            (uint32_t)vol->bpb.bytes_per_sector;
	if (fat_len < fat_bytes) {
		return FAT12_ERR_BUFFER;
	}

	/* Write the SAME bytes to each on-disk FAT copy (ADR-0003 DEC-07). The
	 * copies are contiguous: FAT #k starts at first_fat_sector + k*spf. */
	for (uint8_t i = 0u; i < vol->bpb.num_fats; i++) {
		uint32_t lba = vol->first_fat_sector +
		               (uint32_t)i * (uint32_t)vol->bpb.sectors_per_fat;
		if (!fat12_write_sectors(vol, lba, vol->bpb.sectors_per_fat, fat))
			continue;
		if (!restoring || fat12_silent(vol)) return FAT12_ERR_WRITE;
		for (uint32_t j = 0; j < vol->bpb.sectors_per_fat; j++) {
			uint8_t actual[BLOCKDEV_SECTOR_SIZE];
			const uint8_t *want = (const uint8_t *)fat + j * sizeof actual;
			if (!fat12_write_sectors(vol, lba + j, 1u, want)) continue;
			if (fat12_read_sectors(vol, lba + j, 1u, actual)) {
				rc = FAT12_ERR_WRITE;
				continue;
			}
			for (uint32_t k = 0; k < sizeof actual; k++) {
				if (actual[k] != want[k]) {
					rc = FAT12_ERR_WRITE;
					break;
				}
			}
		}
	}
	return rc;
}

int fat12_flush_fats(const fat12_volume_t *vol, const void *fat, uint32_t fat_len)
{
	return fat12_write_fats(vol, fat, fat_len, 0);
}

int fat12_restore_fats(const fat12_volume_t *vol, const void *fat, uint32_t fat_len)
{
	g_undo++;
	int rc = fat12_write_fats(vol, fat, fat_len, 1);
	g_undo--;
	return rc;
}

static int fat12_undo_result(const fat12_volume_t *vol, int rc,
                             int restore_fat, int restore_dir)
{
	/* A surviving directory entry may still own clusters the preimage
	 * marks free. Do not let another writer take them (test_write_abort.c). */
	if (vol->metadata_uncertain) {
		*vol->metadata_uncertain &= (uint8_t)~FAT12_UNDO_FAT;
		if (restore_fat != FAT12_OK) *vol->metadata_uncertain |= FAT12_UNDO_FAT;
		if (restore_dir != FAT12_OK) *vol->metadata_uncertain |= FAT12_UNDO_ENTRY;
	}
	return restore_fat != FAT12_OK || restore_dir != FAT12_OK ? FAT12_ERR_WRITE : rc;
}

/* Parse "NAME.EXT" / "NAME" into the 11-byte space-padded upper-case 8.3 fields
 * (filename[8] + extension[3]). Rejects '\\' / ':' (no subdir/drive). Returns
 * FAT12_OK on success, FAT12_ERR_NOT_FOUND on a malformed name (treated as "no
 * such file" by callers). Mirrors the read-side format_83 inverse. */
static int parse_name83(const char *name83, uint8_t out11[11])
{
	uint32_t i;
	uint32_t pos;
	const char *p;
	int field;

	for (i = 0u; i < 11u; i++) {
		out11[i] = 0x20u;   /* space pad */
	}

	p     = name83;
	field = 0;              /* 0 = name (0..7), 1 = ext (8..10) */
	pos   = 0u;

	for (; *p; p++) {
		char c = *p;
		/* Created names are not search masks. Guide p.17 (PDF30),
		 * Reference pp.9-10; INT21 FINDFIRST has its own pattern parser.
		 * Reject before slot allocation, so invalid requests change no disk. */
		if ((uint8_t)c < 0x21u || c == '"' || c == '*' || c == '+' ||
		    c == ',' || c == '/' || c == ';' || c == '<' || c == '=' ||
		    c == '>' || c == '?' || c == '[' || c == ']' || c == '|') {
			return FAT12_ERR_NOT_FOUND;
		}
		if (c == '\\' || c == ':') {
			return FAT12_ERR_NOT_FOUND;   /* subdir / drive: unsupported */
		}
		if (c == '.') {
			if (field == 1) {
				return FAT12_ERR_NOT_FOUND;   /* a second dot is malformed */
			}
			field = 1;
			pos   = 0u;
			continue;
		}
		{
			uint32_t base = (field == 0) ? 0u : 8u;
			uint32_t cap  = (field == 0) ? 8u : 3u;
			if (pos >= cap) {
				return FAT12_ERR_NOT_FOUND;   /* field overflow */
			}
			if (c >= 'a' && c <= 'z') {
				c = (char)(c - ('a' - 'A'));  /* upper-case ASCII */
			}
			out11[base + pos] = (uint8_t)c;
			pos++;
		}
	}
	if (out11[0] == 0x20u) {
		return FAT12_ERR_NOT_FOUND;   /* empty name */
	}
	return FAT12_OK;
}

/* The highest valid data cluster index (clusters 2..last inclusive). */
static uint16_t fat12_last_cluster(const fat12_volume_t *vol)
{
	return (uint16_t)(FAT12_FIRST_DATA_CLUSTER + vol->total_clusters - 1u);
}

/* Find the lowest FREE data cluster (entry == 0x000) at or after `from`, in
 * [2..last]. Returns 0 if none free (the volume is full). */
static uint16_t fat12_find_free(const fat12_volume_t *vol, const void *fat,
                                uint32_t fat_len, uint16_t from)
{
	uint16_t c;
	uint16_t last = fat12_last_cluster(vol);

	if (from < FAT12_FIRST_DATA_CLUSTER) {
		from = FAT12_FIRST_DATA_CLUSTER;
	}
	for (c = from; c <= last; c++) {
		uint16_t v;
		if (fat12_next_cluster(vol, fat, fat_len, c, &v) != FAT12_OK) {
			return 0u;   /* out of range -> treat as no space (fail loud upstream) */
		}
		if (fat12_is_free(v)) {
			return c;
		}
	}
	return 0u;   /* no free cluster */
}

/* Free a whole cluster chain in the in-memory FAT (set each entry to 0x000).
 * Bounded by the cluster count (anti-hang). Does NOT flush (caller flushes). */
static int fat12_free_chain(const fat12_volume_t *vol, void *fat,
                            uint32_t fat_len, uint16_t start)
{
	uint16_t cur = start;
	uint32_t steps = 0u;
	uint32_t max   = vol->total_clusters + 2u;

	if (start < FAT12_FIRST_DATA_CLUSTER) {
		return FAT12_OK;   /* nothing to free (size-0 / no chain) */
	}
	for (;;) {
		uint16_t next;
		int rc = fat12_next_cluster(vol, fat, fat_len, cur, &next);
		if (rc != FAT12_OK) {
			return rc;
		}
		rc = fat12_set_entry(fat, fat_len, cur, FAT12_FREE);
		if (rc != FAT12_OK) {
			return rc;
		}
		if (chain_is_eoc(vol, next) || chain_is_free(vol, next) || chain_is_bad(vol, next)) {
			break;
		}
		cur = next;
		if (++steps > max) {
			return FAT12_ERR_CHAIN;   /* cyclic/corrupt: do not loop forever */
		}
	}
	return FAT12_OK;
}

/* Grow a SUBDIRECTORY by ONE cluster (beads initech-zs24; subdir WRITE side).
 * Walk start_cluster's chain to its EOC tail, claim a free cluster, zero-fill
 * its data sectors on disk (so the freshly exposed dir slots read as 0x00 =
 * end-of-directory, exactly as mtools/DOS leaves a grown directory), link the
 * old tail -> new cluster, mark the new cluster EOC, and flush BOTH FAT copies.
 * This is the same allocate-then-commit discipline the file-extend path uses
 * (the repository contract): the new cluster is reserved EOC, zero-filled BEFORE the link is
 * committed, and on a zero-fill write failure the allocation is rolled back so
 * no orphan cluster is left. `cluster_buf` (>=512) is the
 * zero-fill scratch. The new tail cluster is returned in *out_new_cluster (so
 * the caller knows where the new slots live). Anti-hang bounded (the repository contract).
 * Ref (the repository contract): Microsoft FAT spec (a directory is a cluster chain that grows
 *   like a file; a new dir cluster is zero-filled so the 0x00 sentinel still
 *   terminates it); DOS 3.3 directory-full behavior. */
static int fat12_grow_dir(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                          uint16_t start_cluster, void *cluster_buf,
                          uint16_t *out_new_cluster)
{
	uint16_t cur   = start_cluster;
	uint32_t steps = 0u;
	uint32_t max   = vol->total_clusters + 2u;
	uint16_t newc, next;
	uint32_t lba;
	int      rc;

	if (fat == NULL || cluster_buf == NULL || out_new_cluster == NULL) {
		return FAT12_ERR_NULL;
	}
	if (vol->dev->write_sectors == NULL) {
		return FAT12_ERR_WRITE;
	}


	/* Walk to the EOC tail of the existing chain. */
	for (;;) {
		if (chain_link_unusable(vol, cur)) {
			return FAT12_ERR_CHAIN;
		}
		rc = fat12_next_cluster(vol, fat, fat_len, cur, &next);
		if (rc != FAT12_OK) {
			return rc;
		}
		if (chain_is_eoc(vol, next)) {
			break;
		}
		cur = next;
		if (++steps > max) {
			return FAT12_ERR_CHAIN;
		}
	}

	/* Claim + reserve a free cluster (mark EOC immediately so find_free skips). */
	newc = fat12_find_free(vol, fat, fat_len, (uint16_t)(cur + 1u));
	/* ADR-0003 DEC-07; mtools on the identical fragmented image (fov8).
	 * Locality is a hint, not a space bound: free clusters can precede cur. */
	if (newc == 0u) {
		newc = fat12_find_free(vol, fat, fat_len, FAT12_FIRST_DATA_CLUSTER);
	}
	if (newc == 0u) {
		return FAT12_ERR_NO_SPACE;
	}
	rc = fat12_set_entry(fat, fat_len, newc, FAT12_EOC_VALUE);
	if (rc != FAT12_OK) {
		return rc;
	}

	/* Zero-fill the new cluster on disk BEFORE committing the link (so the new
	 * slots read as 0x00 end-of-directory; a failure rolls back the alloc). */
	lba = cluster_lba(vol, newc);
	if (cluster_fill(vol, lba, NULL, 0u, cluster_buf) != FAT12_OK) {
		(void)fat12_set_entry(fat, fat_len, newc, FAT12_FREE);
		return FAT12_ERR_WRITE;
	}

	/* Link the old tail -> new cluster, flush both FAT copies. */
	rc = fat12_set_entry(fat, fat_len, cur, newc);
	if (rc != FAT12_OK) {
		(void)fat12_set_entry(fat, fat_len, newc, FAT12_FREE);
		return rc;
	}
	rc = fat12_flush_fats(vol, fat, fat_len);
	if (rc != FAT12_OK) {
		(void)fat12_set_entry(fat, fat_len, cur, next);
		(void)fat12_set_entry(fat, fat_len, newc, FAT12_FREE);
		return fat12_undo_result(vol, rc, fat12_restore_fats(vol, fat, fat_len), FAT12_OK);
	}
	*out_new_cluster = newc;
	return FAT12_OK;
}

/* fat12_shrink_dir_tail -- the EXACT inverse of a single fat12_grow_dir step:
 * detach `appended` (the last cluster fat12_grow_dir linked onto the chain at
 * `start_cluster`) by walking to the cluster that points at it, restoring THAT
 * cluster to EOC, freeing `appended`, and flushing both FAT copies. Used as the
 * rollback for a MKDIR whose own-entry write into the just-grown parent slot
 * fails AFTER the parent grew (beads initech-m0bp): without this the freshly-
 * appended parent cluster would leak (the repository contract/the repository contract -- the grow path must roll
 * back on a later write failure, exactly the discipline fat12_write_file uses
 * for its partial-allocation rollback). Best-effort: a chain-decode error
 * during rollback is swallowed (we are already on a failure path); the caller's
 * original error is the one returned. */
static void fat12_shrink_dir_tail(const fat12_volume_t *vol, void *fat,
                                  uint32_t fat_len, uint16_t start_cluster,
                                  uint16_t appended)
{
	uint16_t cur   = start_cluster;
	uint32_t steps = 0u;
	uint32_t max   = vol->total_clusters + 2u;

	if (fat == NULL || appended == 0u) {
		return;
	}
	/* Walk to the cluster whose link is `appended`; restore it to EOC. */
	for (;;) {
		uint16_t next;
		if (chain_link_unusable(vol, cur)) {
			return;   /* corrupt chain -- give up the rollback (best-effort) */
		}
		if (fat12_next_cluster(vol, fat, fat_len, cur, &next) != FAT12_OK) {
			return;
		}
		if (next == appended) {
			(void)fat12_set_entry(fat, fat_len, cur, FAT12_EOC_VALUE);
			break;
		}
		if (chain_is_eoc(vol, next)) {
			return;   /* appended not found in the chain -- nothing to undo */
		}
		cur = next;
		if (++steps > max) {
			return;
		}
	}
	(void)fat12_set_entry(fat, fat_len, appended, FAT12_FREE);
	(void)fat12_undo_result(vol, FAT12_OK, fat12_restore_fats(vol, fat, fat_len), FAT12_OK);
}

/* ------------------------------------------------------------------------ *
 * Subdir-aware dir-slot addressing (beads initech-zs24; subdir WRITE side).
 *
 * A directory SLOT is a 0-based 32-byte-entry index WITHIN a directory. For the
 * fixed ROOT directory it is the linear index into the root-dir region (slot
 * i lives at root_dir_sector + i/per_sector, byte (i%per_sector)*32) -- exactly
 * the historical root-slot semantics, so the root path stays byte-identical.
 * For a SUBDIRECTORY (is_root==0, start_cluster != 0) it is the linear index
 * down the subdir's CLUSTER CHAIN: slot i lives in the (i / ents_per_cluster)-th
 * cluster of the chain at byte (i % ents_per_cluster)*32. The cluster walk
 * mirrors fat12_read_dir's incremental fat12_next_cluster step with the same
 * anti-hang guards (the repository contract). The DATA SECTOR holding the slot is read-modified-
 * written back in place (the root path read-modify-writes a root-dir sector).
 * ------------------------------------------------------------------------ */

/* Resolve a SUBDIR slot index to the data-sector LBA that holds it + the byte
 * offset of the 32-byte entry within that sector. Walks `start_cluster`'s chain
 * (slot / ents_per_cluster) clusters down, then within that cluster picks the
 * sector + in-sector offset. Anti-hang bounded by total_clusters+2 (the repository contract). On
 * a chain too short for the slot, returns FAT12_ERR_DIR_FULL (the slot is past
 * the allocated directory -- the caller grows the chain). `fat`/`fat_len` decode
 * the links. Returns FAT12_OK with *out_lba + *out_in_sec set. */
static int fat12_subdir_slot_lba(const fat12_volume_t *vol, const void *fat,
                                  uint32_t fat_len, uint16_t start_cluster,
                                  uint32_t slot, uint32_t *out_lba,
                                  uint32_t *out_in_sec)
{
	uint32_t per_sector = BLOCKDEV_SECTOR_SIZE / 32u;
	uint32_t ents_per_cluster = per_sector * (uint32_t)vol->bpb.sectors_per_cluster;
	uint32_t want_cluster = slot / ents_per_cluster;
	uint32_t in_cluster   = slot % ents_per_cluster;
	uint32_t sec_in_clus  = in_cluster / per_sector;
	uint16_t cur          = start_cluster;
	uint32_t steps        = 0u;
	uint32_t max_steps    = vol->total_clusters + 2u;
	uint32_t k;

	for (k = 0u; k < want_cluster; k++) {
		uint16_t next;
		int      rc;
		if (chain_link_unusable(vol, cur)) {
			return FAT12_ERR_CHAIN;
		}
		rc = fat12_next_cluster(vol, fat, fat_len, cur, &next);
		if (rc != FAT12_OK) {
			return rc;
		}
		if (chain_is_eoc(vol, next)) {
			return FAT12_ERR_DIR_FULL;   /* slot past the allocated chain */
		}
		cur = next;
		if (++steps > max_steps) {
			return FAT12_ERR_CHAIN;      /* cyclic / corrupt */
		}
	}
	if (!fat12_cluster_in_range(vol, cur)) {
		return FAT12_ERR_CHAIN;
	}
	*out_lba    = cluster_lba(vol, cur) + sec_in_clus;
	*out_in_sec = (in_cluster % per_sector) * 32u;
	return FAT12_OK;
}

/* Read a single dir entry (32 bytes) at slot `slot` of the directory
 * (is_root / start_cluster) into *e. Root: the root-dir region; subdir: the
 * cluster chain (beads initech-zs24). The root path is byte-identical to the
 * historical fat12_read_dirent_local. */
static int fat12_read_dirent_in_dir(const fat12_volume_t *vol, const void *fat,
                                    uint32_t fat_len, int is_root,
                                    uint16_t start_cluster, uint32_t slot,
                                    dir_entry_t *e, void *sector_buf)
{
	uint32_t per_sector = BLOCKDEV_SECTOR_SIZE / 32u;
	uint32_t lba;
	uint32_t in_sec;
	const uint8_t *sb = (const uint8_t *)sector_buf;
	uint8_t *dst      = (uint8_t *)e;
	uint32_t k;

	if (is_root) {
		uint32_t sec_index = slot / per_sector;
		if (sec_index >= vol->root_dir_sectors) {
			return FAT12_ERR_DIR_FULL;
		}
		lba    = vol->root_dir_sector + sec_index;
		in_sec = (slot % per_sector) * 32u;
	} else {
		int rc = fat12_subdir_slot_lba(vol, fat, fat_len, start_cluster, slot,
		                               &lba, &in_sec);
		if (rc != FAT12_OK) {
			return rc;
		}
	}
	if (directory_read_sectors(vol, lba, 1u, sector_buf) != 0) {
		return FAT12_ERR_READ;
	}
	for (k = 0u; k < 32u; k++) {
		dst[k] = sb[in_sec + k];
	}
	return FAT12_OK;
}

/* Read a single dir entry (32 bytes) from its root-dir slot into *e (the root-
 * only thin wrapper; byte-identical historical behavior). */
static int fat12_read_dirent_local(const fat12_volume_t *vol, uint32_t slot,
                                   dir_entry_t *e, void *sector_buf)
{
	return fat12_read_dirent_in_dir(vol, NULL, 0u, 1, 0u, slot, e, sector_buf);
}

/* Write a single dir entry (32 bytes) to slot `slot` of the directory
 * (is_root / start_cluster) on disk: read the containing data sector, overwrite
 * the 32-byte entry in place, write the sector back (beads initech-zs24). Root:
 * the root-dir region (byte-identical to the historical fat12_write_dirent);
 * subdir: the cluster chain via fat12_subdir_slot_lba. `fat`/`fat_len` decode
 * the subdir links (unused for the root). */
static int fat12_write_dirent_in_dir(const fat12_volume_t *vol, const void *fat,
                                     uint32_t fat_len, int is_root,
                                     uint16_t start_cluster, uint32_t slot,
                                     const dir_entry_t *e, void *sector_buf)
{
	uint32_t per_sector = BLOCKDEV_SECTOR_SIZE / 32u;
	uint32_t lba;
	uint32_t in_sec;
	uint8_t *sb        = (uint8_t *)sector_buf;
	const uint8_t *src = (const uint8_t *)e;
	uint32_t k;

	if (vol->dev->write_sectors == NULL) {
		return FAT12_ERR_WRITE;
	}
	if (is_root) {
		uint32_t sec_index = slot / per_sector;
		if (sec_index >= vol->root_dir_sectors) {
			return FAT12_ERR_DIR_FULL;
		}
		lba    = vol->root_dir_sector + sec_index;
		in_sec = (slot % per_sector) * 32u;
	} else {
		int rc = fat12_subdir_slot_lba(vol, fat, fat_len, start_cluster, slot,
		                               &lba, &in_sec);
		if (rc != FAT12_OK) {
			return rc;
		}
	}
	if (directory_read_sectors(vol, lba, 1u, sb) != 0) {
		return FAT12_ERR_READ;
	}
	for (k = 0u; k < 32u; k++) {
		sb[in_sec + k] = src[k];
	}
	if (fat12_write_sectors(vol, lba, 1u, sb) != 0) {
		return FAT12_ERR_WRITE;
	}
	return FAT12_OK;
}

/* Publication is monotonic (GM3/safe-save ruling, initech-8qgdz/i7zfp).
 * An I/O error is not proof that the sector stayed unchanged. Read the actual
 * entry before reporting a precommit failure; never restore over an adopted
 * entry. Transient read errors get two retries. As with other metadata paths,
 * persistent unreadable media is outside the recoverable-error guarantee. */
static int fat12_publish_dirent(const fat12_volume_t *vol, const void *fat,
                                uint32_t fat_len, int is_root,
                                uint16_t start_cluster, uint32_t slot,
                                const dir_entry_t *e, void *sector_buf,
                                int *warning)
{
    int rc=fat12_write_dirent_in_dir(vol,fat,fat_len,is_root,start_cluster,
                                    slot,e,sector_buf);
    if(!rc)return FAT12_OK;
    for(unsigned attempt=0;attempt<3;attempt++) {
        dir_entry_t observed;
        if(fat12_read_dirent_in_dir(vol,fat,fat_len,is_root,start_cluster,
                                    slot,&observed,sector_buf))continue;
        const uint8_t *a=(const uint8_t *)&observed,*b=(const uint8_t *)e;
        unsigned k=0;
        while(k<sizeof observed && a[k]==b[k])k++;
        if(k==sizeof observed) {
            if(warning)*warning=rc;
            return FAT12_OK;
        }
        return rc;
    }
    return rc;
}

static int fat12_restore_dirent(const fat12_volume_t *vol, const void *fat,
                                uint32_t fat_len, uint16_t parent, uint32_t slot,
                                const dir_entry_t *old, void *sector_buf)
{
	g_undo++;
	int silent = fat12_silent(vol);
	int rc = silent ? FAT12_ERR_WRITE :
	         fat12_publish_dirent(vol, fat, fat_len, parent == 0u,
	                              parent, slot, old, sector_buf, 0);
	if (rc != FAT12_OK && !silent)
		rc = fat12_publish_dirent(vol, fat, fat_len, parent == 0u,
		                          parent, slot, old, sector_buf, 0);
	g_undo--;
	if (rc != FAT12_OK && vol->undo_entry) {
		vol->undo_entry->parent = parent;
		vol->undo_entry->slot = slot;
		vol->undo_entry->entry = *old;
	}
	return rc;
}

int fat12_finish_undo(const fat12_volume_t *vol, const void *fat, uint32_t fat_len)
{
	static uint8_t sector[BLOCKDEV_SECTOR_SIZE];
	if (fat12_restore_fats(vol, fat, fat_len) != FAT12_OK) return FAT12_ERR_WRITE;
	if (*vol->metadata_uncertain & FAT12_UNDO_ENTRY) {
		const fat12_undo_entry_t e = *vol->undo_entry;
		if (fat12_restore_dirent(vol, fat, fat_len, e.parent, e.slot,
		                         &e.entry, sector) != FAT12_OK)
			return FAT12_ERR_WRITE;
	}
	*vol->metadata_uncertain = 0;
	return FAT12_OK;
}

/* Write a single dir entry (32 bytes) to its root-dir slot on disk (the root-
 * only thin wrapper; byte-identical historical behavior). */
static int fat12_write_dirent(const fat12_volume_t *vol, uint32_t slot,
                              const dir_entry_t *e, void *sector_buf)
{
	return fat12_write_dirent_in_dir(vol, NULL, 0u, 1, 0u, slot, e, sector_buf);
}

/* Scan ONE 512-byte directory sector already in `sb` (its first slot index is
 * `base_slot`): on an exact 11-byte 8.3 match set match_slot/match/found and
 * return 1 (matched -- stop); on the 0x00 end-of-directory sentinel record the
 * first free slot (if none seen) and return 2 (end -- stop); record the first
 * deleted (reusable) slot otherwise. Returns 0 to continue to the next sector.
 * Shared by the root + subdir scan so the per-entry logic is identical. */
static int fat12_scan_sector(const uint8_t *sb, uint32_t base_slot,
                             const uint8_t want11[11], uint32_t *free_slot,
                             int *have_free, uint32_t *match_slot,
                             dir_entry_t *match, int *found)
{
	uint32_t per_sector = BLOCKDEV_SECTOR_SIZE / 32u;
	uint32_t i;
	uint32_t slot = base_slot;

	for (i = 0u; i < per_sector; i++, slot++) {
		const uint8_t *e = sb + i * 32u;
		uint8_t first = e[0];

		if (first == DIR_NAME_FREE) {
			/* End-of-directory: this slot (and all after) are free. The first
			 * free slot for placement is here if none seen earlier. */
			if (!*have_free) {
				*free_slot = slot;
				*have_free = 1;
			}
			return 2;   /* no match exists beyond the sentinel */
		}
		if (first == DIR_NAME_DELETED) {
			if (!*have_free) {
				*free_slot = slot;
				*have_free = 1;
			}
			continue;
		}
		/* LFN slots are not a name match; skip for matching, never reuse. */
		if (e[11] == FAT12_ATTR_LFN) {
			continue;
		}
		/* Compare the 11 raw 8.3 bytes for an exact match. */
		{
			int eq = 1;
			uint32_t k;
			for (k = 0u; k < 11u; k++) {
				if (e[k] != want11[k]) {
					eq = 0;
					break;
				}
			}
			if (eq) {
				uint32_t m;
				uint8_t *dst = (uint8_t *)match;
				for (m = 0u; m < 32u; m++) {
					dst[m] = e[m];
				}
				*match_slot = slot;
				*found      = 1;
				return 1;
			}
		}
	}
	return 0;   /* continue to the next sector */
}

/* Scan the directory (is_root / start_cluster) for an 8.3 entry (beads
 * initech-zs24, generalizing fat12_scan_root). If a non-deleted entry's 8.3
 * fields == want11, set *match_slot and copy it to *match (found=1); else record
 * the FIRST reusable slot (deleted 0xE5 or free 0x00) in free_slot/have_free.
 *
 * ROOT (is_root): the fixed root region -- byte-identical to the historical
 * fat12_scan_root (the per-entry logic is fat12_scan_sector, shared).
 * SUBDIR: walk start_cluster's CLUSTER CHAIN (mirroring fat12_read_dir's
 * incremental fat12_next_cluster step + anti-hang guards), tracking the LINEAR
 * 32-byte slot index across clusters. If the chain ends at EOC with NO 0x00
 * sentinel and NO reusable slot recorded, the directory is FULL: *have_free
 * stays 0 and *free_slot is the slot index JUST PAST the last cluster (so the
 * caller can grow the chain by one cluster to place the new entry there).
 * Returns FAT12_OK (found flagged via *found) or a read/chain error. */
static int fat12_scan_dir(const fat12_volume_t *vol, const void *fat,
                          uint32_t fat_len, int is_root, uint16_t start_cluster,
                          void *sector_buf, const uint8_t want11[11],
                          uint32_t *free_slot, int *have_free,
                          uint32_t *match_slot, dir_entry_t *match, int *found)
{
	uint32_t per_sector = BLOCKDEV_SECTOR_SIZE / 32u;

	*have_free = 0;
	*found     = 0;

	if (is_root) {
		uint32_t slot = 0u;
		uint32_t s;
		for (s = 0u; s < vol->root_dir_sectors; s++) {
			const uint8_t *sb;
			int r;
			if (fat12_read_sectors(vol, vol->root_dir_sector + s,
			                           1u, sector_buf) != 0) {
				return FAT12_ERR_READ;
			}
			sb = (const uint8_t *)sector_buf;
			r = fat12_scan_sector(sb, slot, want11, free_slot, have_free,
			                      match_slot, match, found);
			if (r != 0) {
				return FAT12_OK;   /* matched or hit the 0x00 sentinel */
			}
			slot += per_sector;
		}
		/* Scanned the whole fixed root dir with no 0x00 sentinel and no match:
		 * the directory is full unless a deleted slot was recorded. */
		return FAT12_OK;
	}

	/* ---- Subdirectory: walk the cluster chain. ---- */
	{
		uint16_t cur          = start_cluster;
		uint32_t slot         = 0u;
		uint32_t steps        = 0u;
		uint32_t max_steps    = vol->total_clusters + 2u;
		uint32_t spc          = (uint32_t)vol->bpb.sectors_per_cluster;

		if (fat == NULL) {
			return FAT12_ERR_NULL;
		}
		for (;;) {
			uint32_t lba;
			uint32_t s;
			uint16_t next;
			int      rc;

			if (chain_link_unusable(vol, cur)) {
				return FAT12_ERR_CHAIN;
			}
			lba = cluster_lba(vol, cur);
			for (s = 0u; s < spc; s++) {
				const uint8_t *sb;
				int r;
				if (directory_read_sectors(vol, lba + s, 1u,
				                           sector_buf) != 0) {
					return FAT12_ERR_READ;
				}
				sb = (const uint8_t *)sector_buf;
				r = fat12_scan_sector(sb, slot, want11, free_slot, have_free,
				                      match_slot, match, found);
				if (r != 0) {
					return FAT12_OK;   /* matched or hit the 0x00 sentinel */
				}
				slot += per_sector;
			}
			rc = fat12_next_cluster(vol, fat, fat_len, cur, &next);
			if (rc != FAT12_OK) {
				return rc;
			}
			if (chain_is_eoc(vol, next)) {
				/* Chain ended with no 0x00 sentinel and (if no deleted slot was
				 * found) no free slot: the directory is full at exactly `slot`,
				 * the index just past the last cluster. Leaving *have_free 0
				 * signals the caller to grow the chain to place a new entry. */
				if (!*have_free) {
					*free_slot = slot;
				}
				return FAT12_OK;
			}
			cur = next;
			if (++steps > max_steps) {
				return FAT12_ERR_CHAIN;   /* cyclic / corrupt */
			}
		}
	}
}

/* fat12_scan_root -- the root-only thin wrapper (byte-identical historical
 * behavior; routes through fat12_scan_dir with is_root=1). */
static int fat12_scan_root(const fat12_volume_t *vol, void *sector_buf,
                           const uint8_t want11[11], uint32_t *free_slot,
                           int *have_free, uint32_t *match_slot,
                           dir_entry_t *match, int *found)
{
	return fat12_scan_dir(vol, NULL, 0u, 1, 0u, sector_buf, want11,
	                      free_slot, have_free, match_slot, match, found);
}

/*
 * fat12_find_slot -- locate an entry by 8.3 name AND return its root-dir SLOT
 * index (beads initech-0qh; epic initech-6qy). fat12_find returns only the dir
 * entry; the multi-tenant file backend (os/initechdos/fileio_fat.c) needs the slot
 * too so a later positioned write_at() / fat12_read_dir_entry can patch/refresh
 * the entry in place. Implemented over fat12_scan_root (the same exact-11-byte
 * matcher fat12_create uses), so the slot semantics match fat12_create's
 * *out_slot.
 *
 * Returns FAT12_OK with *out_entry + *out_slot set on a match; FAT12_ERR_NOT_FOUND
 * if no entry matches; a parse error (bad name) or read error propagated. Note:
 * fat12_scan_root stops at the 0x00 end-of-directory sentinel, so a name only
 * matches if its entry precedes the sentinel (the normal case).
 */
int fat12_find_slot(const fat12_volume_t *vol, void *sector_buf,
                    const char *name83, dir_entry_t *out_entry,
                    uint32_t *out_slot)
{
	uint8_t     want11[11];
	uint32_t    free_slot = 0u;
	int         have_free = 0;
	uint32_t    match_slot = 0u;
	dir_entry_t match;
	int         found = 0;
	int         rc;

	if (vol == NULL || sector_buf == NULL || name83 == NULL ||
	    out_entry == NULL || out_slot == NULL) {
		return FAT12_ERR_NULL;
	}

	rc = parse_name83(name83, want11);
	if (rc != FAT12_OK) {
		return rc;
	}
	rc = fat12_scan_root(vol, sector_buf, want11, &free_slot, &have_free,
	                     &match_slot, &match, &found);
	if (rc != FAT12_OK) {
		return rc;
	}
	if (!found) {
		return FAT12_ERR_NOT_FOUND;
	}
	*out_entry = match;
	*out_slot  = match_slot;
	return FAT12_OK;
}

/*
 * fat12_find_slot_in -- like fat12_find_slot, but locate the 8.3 `name83` in the
 * directory whose first data cluster is `parent_dir_start` (0 == the fixed root,
 * byte-identical to fat12_find_slot) and return the entry's slot WITHIN that
 * directory (beads initech-zs24). For a subdir the slot is the linear cluster-
 * chain index a later fat12_write_partial / fat12_read_dir_entry_in uses to
 * write-back the entry. `fat`/`fat_len` decode the subdir links. Returns
 * FAT12_OK with *out_entry + *out_slot set; FAT12_ERR_NOT_FOUND if no match; a
 * parse / read / chain error propagated.
 */
int fat12_find_slot_in(const fat12_volume_t *vol, const void *fat,
                       uint32_t fat_len, uint16_t parent_dir_start,
                       void *sector_buf, const char *name83,
                       dir_entry_t *out_entry, uint32_t *out_slot)
{
	uint8_t     want11[11];
	uint32_t    free_slot = 0u;
	int         have_free = 0;
	uint32_t    match_slot = 0u;
	dir_entry_t match;
	int         found = 0;
	int         rc;

	if (vol == NULL || sector_buf == NULL || name83 == NULL ||
	    out_entry == NULL || out_slot == NULL) {
		return FAT12_ERR_NULL;
	}

	rc = parse_name83(name83, want11);
	if (rc != FAT12_OK) {
		return rc;
	}
	rc = fat12_scan_dir(vol, fat, fat_len, parent_dir_start == 0u,
	                    parent_dir_start, sector_buf, want11, &free_slot,
	                    &have_free, &match_slot, &match, &found);
	if (rc != FAT12_OK) {
		return rc;
	}
	if (!found) {
		return FAT12_ERR_NOT_FOUND;
	}
	*out_entry = match;
	*out_slot  = match_slot;
	return FAT12_OK;
}

/* ======================================================================== *
 * DIRECTORY LIFETIME at the MUTATION BOUNDARY (bead initech-uios, audit L002)
 *
 * A caller-supplied NON-ZERO directory cluster is only a NUMBER. A Finder
 * window kept one across Empty Trash, the cluster was freed, and New Folder
 * then wrote a dirent into the freed cluster AND claimed that same cluster for
 * the new folder: one allocated-but-unreachable cluster (fsck.fat) and bogus
 * entries (REPORT.md L002). fat12_scan_dir never proves the start cluster is
 * still a directory -- its chain_is_free / chain_is_bad guard is applied to the
 * cluster NUMBER, not to its FAT entry, so a freed directory scans as its stale
 * bytes.
 *
 * Ref (the repository contract): docs/research/fat12-ground-truth.md Sec 3 (FAT entry 0x000 ==
 *   free cluster; 0xFF7 bad) + Sec 4 (0x10 = subdirectory, start_cluster points
 *   to its chain); the EMPIRICAL mtools '.'/'..' layout above fat12_make_dotdir
 *   ('.' start = OWN cluster, '..' start = PARENT, root encoded 0). A cluster
 *   is reused after free (fat12_find_free hands out the lowest free one), so an
 *   allocation bit alone cannot identify a directory; fat12_dir_identity adds
 *   the PARENT ENTRY.
 *
 * fat12_dir_live: `dir` (>= 2) is a LIVE directory head iff it is a data
 * cluster in range, its FAT entry is neither free, reserved (0x001) nor bad,
 * and its first two slots are '.' -> dir and '..' (DIR attribute both). On
 * success *out_dotdot (may be NULL) receives the '..' start cluster. Anything
 * else is FAT12_ERR_STALE_DIR (or the read error). `sector_buf` is scratch.
 * ======================================================================== */
static int fat12_dir_live(const fat12_volume_t *vol, const void *fat,
                          uint32_t fat_len, uint16_t dir, void *sector_buf,
                          uint16_t *out_dotdot)
{
	const dir_entry_t *de = (const dir_entry_t *)sector_buf;
	uint16_t v = 0u;
	int rc;

	if (!fat12_cluster_in_range(vol, dir)) {
		return FAT12_ERR_STALE_DIR;
	}
	rc = fat12_next_cluster(vol, fat, fat_len, dir, &v);
	if (rc != FAT12_OK) {
		return rc;
	}
	if (chain_is_free(vol, v) || chain_is_bad(vol, v) || v == 1u) {
		return FAT12_ERR_STALE_DIR;   /* freed (or never a chain head) */
	}
	if (directory_read_sectors(vol, cluster_lba(vol, dir),
	                           1u, sector_buf) != 0) {
		return FAT12_ERR_READ;
	}
	if (de[0].filename[0] != 0x2Eu || de[0].filename[1] != 0x20u ||
	    de[0].start_cluster != dir ||
	    (de[0].attribute & DIR_ATTR_DIRECTORY) == 0u ||
	    de[1].filename[0] != 0x2Eu || de[1].filename[1] != 0x2Eu ||
	    de[1].filename[2] != 0x20u ||
	    (de[1].attribute & DIR_ATTR_DIRECTORY) == 0u) {
		return FAT12_ERR_STALE_DIR;   /* reused by a file, or by another dir */
	}
	if (out_dotdot != NULL) {
		*out_dotdot = de[1].start_cluster;
	}
	return FAT12_OK;
}

/* The mutators' guard: the root (0) is fixed and always live. */
static int fat12_dir_guard(const fat12_volume_t *vol, const void *fat,
                           uint32_t fat_len, uint16_t dir, void *sector_buf)
{
	return (dir == 0u) ? FAT12_OK
	                   : fat12_dir_live(vol, fat, fat_len, dir, sector_buf,
	                                    NULL);
}

int fat12_dir_identity(const fat12_volume_t *vol, const void *fat,
                       uint32_t fat_len, uint16_t dir, uint16_t parent,
                       const char *name83, void *sector_buf)
{
	dir_entry_t e;
	uint32_t    slot = 0u;
	uint16_t    dd = 0u;
	int         rc;

	if (vol == NULL || name83 == NULL || sector_buf == NULL) {
		return FAT12_ERR_NULL;
	}
	if (dir == 0u) {
		return FAT12_OK;                 /* the fixed root never dies */
	}
	rc = fat12_dir_live(vol, fat, fat_len, dir, sector_buf, &dd);
	if (rc != FAT12_OK) {
		return rc;
	}
	if (dd != parent) {
		return FAT12_ERR_STALE_DIR;      /* a directory, but not under parent */
	}
	rc = fat12_dir_guard(vol, fat, fat_len, parent, sector_buf);
	if (rc != FAT12_OK) {
		return rc;
	}
	rc = fat12_find_slot_in(vol, fat, fat_len, parent, sector_buf, name83,
	                        &e, &slot);
	if (rc == FAT12_ERR_NOT_FOUND) {
		return FAT12_ERR_STALE_DIR;      /* the parent entry is gone */
	}
	if (rc != FAT12_OK) {
		return rc;
	}
	if ((e.attribute & DIR_ATTR_DIRECTORY) == 0u || e.start_cluster != dir) {
		return FAT12_ERR_STALE_DIR;      /* that name now names another object */
	}
	return FAT12_OK;
}

/*
 * fat12_read_dir_entry -- re-read the 32-byte directory entry at root-dir slot
 * `slot` into *out_entry (beads initech-0qh). Public wrapper over the internal
 * single-slot read; the file backend uses it after a positioned write_at() to
 * refresh the SFT's dir_entry copy (size + start_cluster patched on disk by
 * fat12_write_partial). `sector_buf` (>=512) is scratch. Returns FAT12_OK, or a
 * read error / FAT12_ERR_DIR_FULL if the slot is out of range / FAT12_ERR_NULL.
 */
int fat12_read_dir_entry(const fat12_volume_t *vol, void *sector_buf,
                         uint32_t slot, dir_entry_t *out_entry)
{
	if (vol == NULL || sector_buf == NULL || out_entry == NULL) {
		return FAT12_ERR_NULL;
	}
	return fat12_read_dirent_local(vol, slot, out_entry, sector_buf);
}

/*
 * fat12_read_dir_entry_in -- re-read the 32-byte directory entry at slot `slot`
 * of the directory whose first data cluster is `parent_dir_start` (0 == the
 * fixed root) into *out_entry (beads initech-zs24). The subdir-aware counterpart
 * of fat12_read_dir_entry: the file backend's positioned write_at() refresh uses
 * it so a subdir file's SFT copy is refreshed from the SUBDIR slot, not a root
 * slot. `fat`/`fat_len` decode the subdir links (unused for the root, which is
 * byte-identical to fat12_read_dir_entry). Returns FAT12_OK, or a read/chain
 * error / FAT12_ERR_DIR_FULL (slot out of range) / FAT12_ERR_NULL.
 */
int fat12_read_dir_entry_in(const fat12_volume_t *vol, const void *fat,
                            uint32_t fat_len, uint16_t parent_dir_start,
                            void *sector_buf, uint32_t slot,
                            dir_entry_t *out_entry)
{
	if (vol == NULL || sector_buf == NULL || out_entry == NULL) {
		return FAT12_ERR_NULL;
	}
	return fat12_read_dirent_in_dir(vol, fat, fat_len, parent_dir_start == 0u,
	                                parent_dir_start, slot, out_entry,
	                                sector_buf);
}

/*
 * fat12_set_dirent_time -- patch ONLY mtime/mdate of the dir entry at `slot` of
 * the directory at `parent_dir_start` (0 == root) and flush it back. The thin
 * single-primitive behind AH=57h AL=01h SET (beads initech-qekc). Read-modify-
 * write of the one 32-byte entry: re-read it, overwrite the two packed words
 * VERBATIM (no encode/decode -- the caller hands on-disk packed CX/DX), write it
 * back via the SAME primitive WRITE uses (fat12_write_dirent_in_dir). All other
 * fields are preserved -- the INVERSE of the FAT12_FIXED_MTIME stamping CREATE
 * does. Ref: DOS 3.3 PRM AH=57h; kernel/include/dos_structs.h dir_entry_t (0x16/0x18).
 */
int fat12_set_dirent_time(const fat12_volume_t *vol, const void *fat,
                          uint32_t fat_len, uint16_t parent_dir_start,
                          uint32_t slot, uint16_t mtime, uint16_t mdate,
                          void *sector_buf)
{
	int         is_root = (parent_dir_start == 0u);
	dir_entry_t de;
	int         rc;

	if (vol == NULL || sector_buf == NULL) {
		return FAT12_ERR_NULL;
	}
	if (vol->dev == NULL || vol->dev->write_sectors == NULL ||
	    vol->dev->read_sectors == NULL) {
		return FAT12_ERR_WRITE;
	}

	/* Re-read the live on-disk entry (subdir-aware: dir_start != 0 walks the
	 * parent's cluster chain). */
	rc = fat12_read_dirent_in_dir(vol, fat, fat_len, is_root, parent_dir_start,
	                              slot, &de, sector_buf);
	if (rc != FAT12_OK) {
		return rc;
	}

	/* Overwrite ONLY the two packed timestamp words, VERBATIM. Everything else
	 * (name / attr / start_cluster / size) is preserved. */
	de.mtime = mtime;
	de.mdate = mdate;

	return fat12_write_dirent_in_dir(vol, fat, fat_len, is_root, parent_dir_start,
	                                 slot, &de, sector_buf);
}

/*
 * fat12_get_attr -- the AL=00 GET leg of INT 21h AH=43h CHMOD (beads
 * initech-b53d). Scan the directory for `name83` (subdir-aware via
 * fat12_scan_dir, exactly as fat12_unlink); on a match, copy the matched
 * entry's attribute byte (offset 0x0B) into *out_attr -- INCLUDING a directory
 * (0x10) or volume-label (0x08) entry. GET is a pure READ: reporting the real
 * attribute byte of a directory (CX=0x10) IS the faithful DOS behaviour and the
 * canonical "does this directory exist / stat a path" idiom (ATTRIB, dir-exists
 * probes all use AH=4300h on a directory and expect CF=0/CX=0x10). RBIL/PRM
 * AH=4300h: "CF clear if successful / CX = file attributes" with NO directory
 * exclusion -- the dir/vol-label reject is SET-only (fat12_set_attr), NOT GET.
 * A missing name -> FAT12_ERR_NOT_FOUND. Read-only: the volume need not be
 * writable. Ref: RBIL INT 21h/AX=4300h; DOS 3.3 PRM AH=43h AL=00;
 * kernel/include/dos_structs.h (attribute 0x0B). */
int fat12_get_attr(const fat12_volume_t *vol, const void *fat, uint32_t fat_len,
                   const char *name83, uint16_t parent_dir_start,
                   void *sector_buf, uint8_t *out_attr)
{
	uint8_t     want11[11];
	uint32_t    free_slot = 0u;
	int         have_free = 0;
	uint32_t    match_slot = 0u;
	dir_entry_t match;
	int         found = 0;
	int         rc;
	int         is_root = (parent_dir_start == 0u);

	if (vol == NULL || name83 == NULL || sector_buf == NULL || out_attr == NULL) {
		return FAT12_ERR_NULL;
	}
	if (vol->dev == NULL || vol->dev->read_sectors == NULL) {
		return FAT12_ERR_READ;
	}

	rc = parse_name83(name83, want11);
	if (rc != FAT12_OK) {
		return FAT12_ERR_NOT_FOUND;
	}
	rc = fat12_scan_dir(vol, fat, fat_len, is_root, parent_dir_start, sector_buf,
	                    want11, &free_slot, &have_free, &match_slot, &match,
	                    &found);
	if (rc != FAT12_OK) {
		return rc;
	}
	if (!found) {
		return FAT12_ERR_NOT_FOUND;
	}
	/* A directory (0x10) or volume-label (0x08) entry is reported VERBATIM: GET
	 * is a pure read and CX=0x10 is the faithful DOS answer (RBIL AX=4300h has no
	 * directory exclusion -- the reject is SET-only, fat12_set_attr). */
	*out_attr = match.attribute;
	return FAT12_OK;
}

/*
 * fat12_set_attr -- the AL=01 SET leg of INT 21h AH=43h CHMOD (beads
 * initech-b53d). Scan the directory for `name83` (subdir-aware), REJECT a
 * directory / volume-label TARGET and REJECT a new `attr` that itself sets the
 * Directory(0x10) or VolLabel(0x08) bit (DOS forbids re-typing a dirent via
 * CHMOD), both with FAT12_ERR_ACCESS BEFORE any write -- the repository contract: never silently
 * corrupt a dirent's type bits. Then read-modify-write ONLY the attribute byte
 * (offset 0x0B) and flush via the SAME primitive WRITE uses
 * (fat12_write_dirent_in_dir). Name / start_cluster / size AND mtime(0x16) /
 * mdate(0x18) are PRESERVED VERBATIM (the repository contract: the timestamp bytes are never
 * touched, so a CHMOD stays deterministic). A missing name -> FAT12_ERR_NOT_FOUND;
 * a read-only volume -> FAT12_ERR_WRITE. Ref: DOS 3.3 PRM AH=43h AL=01. */
int fat12_set_attr(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                   const char *name83, uint16_t parent_dir_start,
                   uint8_t attr, void *sector_buf)
{
	uint8_t     want11[11];
	uint32_t    free_slot = 0u;
	int         have_free = 0;
	uint32_t    match_slot = 0u;
	dir_entry_t match;
	int         found = 0;
	int         rc;
	int         is_root = (parent_dir_start == 0u);

	if (vol == NULL || name83 == NULL || sector_buf == NULL) {
		return FAT12_ERR_NULL;
	}
	if (vol->dev == NULL || vol->dev->write_sectors == NULL ||
	    vol->dev->read_sectors == NULL) {
		return FAT12_ERR_WRITE;
	}

	/* A new attribute that re-types the entry (sets Directory or VolLabel) is
	 * forbidden -- reject BEFORE the scan touches disk (the repository contract). */
	if ((attr & (DIR_ATTR_DIRECTORY | DIR_ATTR_VOLLABEL)) != 0u) {
		return FAT12_ERR_ACCESS;
	}

	rc = parse_name83(name83, want11);
	if (rc != FAT12_OK) {
		return FAT12_ERR_NOT_FOUND;
	}
	rc = fat12_scan_dir(vol, fat, fat_len, is_root, parent_dir_start, sector_buf,
	                    want11, &free_slot, &have_free, &match_slot, &match,
	                    &found);
	if (rc != FAT12_OK) {
		return rc;
	}
	if (!found) {
		return FAT12_ERR_NOT_FOUND;
	}
	/* The TARGET must be a regular file -- never CHMOD a directory or the
	 * volume-label entry (the repository contract). */
	if ((match.attribute & (DIR_ATTR_DIRECTORY | DIR_ATTR_VOLLABEL)) != 0u) {
		return FAT12_ERR_ACCESS;
	}

	/* Patch ONLY the attribute byte; name / cluster / size / mtime / mdate are
	 * left exactly as scanned (the repository contract: the timestamp bytes stay deterministic). */
	match.attribute = attr;
	return fat12_write_dirent_in_dir(vol, fat, fat_len, is_root, parent_dir_start,
	                                 match_slot, &match, sector_buf);
}

/* Service-directory attribute seam (tdnl.30). CHMOD's directory rejection
 * above remains intact. This operation can ONLY add HIDDEN to a directory;
 * it cannot retype an entry or alter its chain. Ref: ADR-0003 B.1 attribute
 * byte; IBM DOS 3.30 TR p. 6-145/5-10; mmd + mattrib +h differential. */
int fat12_hide_dir(const fat12_volume_t *vol, const void *fat, uint32_t fat_len,
                   const char *name83, uint16_t parent, void *sector_buf)
{
    dir_entry_t de;
    uint32_t slot;
    if (!vol || !fat || !name83 || !sector_buf) return FAT12_ERR_NULL;
    if (!vol->dev || !vol->dev->write_sectors) return FAT12_ERR_WRITE;
    int rc = fat12_dir_guard(vol, fat, fat_len, parent, sector_buf);
    if (rc != FAT12_OK) return rc;
    rc = fat12_find_slot_in(vol, fat, fat_len, parent, sector_buf, name83,
                            &de, &slot);
    if (rc != FAT12_OK) return rc;
    if (!(de.attribute & DIR_ATTR_DIRECTORY) ||
        (de.attribute & DIR_ATTR_VOLLABEL)) return FAT12_ERR_ACCESS;
    if (de.attribute & DIR_ATTR_HIDDEN) return FAT12_OK;
    de.attribute |= DIR_ATTR_HIDDEN;
    return fat12_write_dirent_in_dir(vol, fat, fat_len, parent == 0, parent,
                                     slot, &de, sector_buf);
}

/* A postcommit maintenance failure may leave two same-parent file entries
 * naming the adopted chain. Neither entry then owns that allocation alone.
 * Refuse mutations before the first write, not after entering rollback.
 * Source: the operator's monotonic replacement/allocation rule, initech-oaouv.
 * A move must also refuse: moving an alias away would evade this parent scan.
 * This guards the staged-replacement state, not arbitrary FAT cross-link repair.
 */
static int fat12_exclusive_allocation(const fat12_volume_t *vol, const void *fat,
                                      uint32_t fat_len, uint16_t parent,
                                      uint32_t self, const dir_entry_t *entry,
                                      void *sector_buf)
{
	if (entry->start_cluster < 2u ||
	    (entry->attribute & (DIR_ATTR_DIRECTORY | DIR_ATTR_VOLLABEL))) return FAT12_OK;
	uint32_t limit = parent == 0u ? vol->bpb.root_entry_count :
	    vol->total_clusters * vol->bpb.sectors_per_cluster *
	    (vol->bpb.bytes_per_sector / (uint32_t)sizeof(dir_entry_t));
	for (uint32_t slot=0;slot<limit;slot++) {
		dir_entry_t other;
		int rc=fat12_read_dirent_in_dir(vol,fat,fat_len,parent==0u,parent,
		                                 slot,&other,sector_buf);
		if (rc==FAT12_ERR_DIR_FULL) break;
		if (rc) return rc;
		if (!other.filename[0]) break;
		if (slot!=self && other.filename[0]!=DIR_NAME_DELETED &&
		    !(other.attribute & (DIR_ATTR_DIRECTORY|DIR_ATTR_VOLLABEL)) &&
		    other.start_cluster==entry->start_cluster) return FAT12_ERR_ACCESS;
	}
	return FAT12_OK;
}

/* CREAT replacement / UNLINK share one destructive metadata transaction.
 * Source: FAT allocation ownership invariant (CLAUDE.md, The constitution),
 * initech-rg6d5. On a reported recoverable I/O error the original name, bytes
 * and allocation survive. This is error rollback, not crash atomicity. Keep
 * the complete FAT preimage: a device may write a prefix of either FAT copy
 * before reporting failure. Static scratch follows the cooperative writer's
 * existing set_size convention. No data sector is overwritten here. */
static int fat12_remove_allocation(const fat12_volume_t *vol, void *fat,
                                    uint32_t fat_len, uint16_t parent,
                                    uint32_t slot, const dir_entry_t *old,
                                    const dir_entry_t *replacement,
                                    void *sector_buf)
{
	static uint8_t before[FAT12_WHOLE_FAT_MAX];
	uint32_t bytes = (uint32_t)vol->bpb.sectors_per_fat * vol->bpb.bytes_per_sector;
	uint32_t i, count, bpc;
	uint16_t cur;
	int rc, restore_fat = FAT12_OK, restore_dir;
	int have_chain = old->start_cluster != 0u;
	if (vol->fat_type != FAT_TYPE_FAT12) return FAT12_ERR_UNSUPPORTED;
	if (have_chain) {
		if (fat == NULL) return FAT12_ERR_NULL;
		if (bytes > sizeof before || fat_len < bytes) return FAT12_ERR_BUFFER;
		rc = fat12_exclusive_allocation(vol,fat,fat_len,parent,slot,old,sector_buf);
		if (rc != FAT12_OK) return rc;
		/* Validate the entire chain before changing the live allocation map.
		 * A corrupt tail must not leave a partly freed prefix in memory. */
		bpc = (uint32_t)vol->bpb.sectors_per_cluster * vol->bpb.bytes_per_sector;
		int directory = (old->attribute & DIR_ATTR_DIRECTORY) != 0u;
		count = directory ? vol->total_clusters
		                  : old->file_size / bpc + (old->file_size % bpc != 0u);
		if (count == 0u || count > vol->total_clusters) return FAT12_ERR_CHAIN;
		cur = old->start_cluster;
		for (i = 0u; i < count; i++) {
			uint16_t next;
			if (!fat12_cluster_in_range(vol, cur)) return FAT12_ERR_CHAIN;
			rc = fat12_next_cluster(vol, fat, fat_len, cur, &next);
			if (rc != FAT12_OK) return rc;
			if (directory && chain_is_eoc(vol, next)) break;
			if (i + 1u == count) {
				if (!chain_is_eoc(vol, next)) return FAT12_ERR_CHAIN;
			} else if (!fat12_cluster_in_range(vol, next) || chain_is_eoc(vol, next)) {
				return FAT12_ERR_CHAIN;
			}
			cur = next;
		}
		for (i = 0u; i < bytes; i++) before[i] = ((uint8_t *)fat)[i];
		rc = fat12_free_chain(vol, fat, fat_len, old->start_cluster);
		if (rc != FAT12_OK) {
			for (i = 0u; i < bytes; i++) ((uint8_t *)fat)[i] = before[i];
			return rc;
		}
		rc = fat12_flush_fats(vol, fat, fat_len);
	} else {
		if (old->file_size != 0u) return FAT12_ERR_CHAIN;
		rc = FAT12_OK;
	}
	if (rc == FAT12_OK)
		rc = fat12_write_dirent_in_dir(vol, fat, fat_len, parent == 0u,
		                                 parent, slot, replacement, sector_buf);
	if (rc == FAT12_OK) return FAT12_OK;

	if (have_chain) {
		for (i = 0u; i < bytes; i++) ((uint8_t *)fat)[i] = before[i];
		restore_fat = fat12_restore_fats(vol, fat, fat_len);
	}
	/* Also restore after an error that reached the medium. A negative write
	 * result does not promise that the directory sector was untouched. */
	restore_dir = fat12_restore_dirent(vol, fat, fat_len, parent, slot, old, sector_buf);
	return fat12_undo_result(vol, rc, restore_fat, restore_dir);
}

int fat12_create_timed(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                 const char *name83, uint8_t attr, uint16_t parent_dir_start,
                 void *sector_buf, void *cluster_buf, dir_entry_t *out_entry,
                 uint32_t *out_slot, uint16_t mtime, uint16_t mdate)
{
	uint8_t     want11[11];
	uint32_t    free_slot = 0u;
	int         have_free = 0;
	uint32_t    match_slot = 0u;
	dir_entry_t match;
	int         found = 0;
	int         rc;
	uint32_t    slot;
	uint16_t    newc = 0u;
	dir_entry_t de;
	uint32_t    k;
	int         is_root = (parent_dir_start == 0u);

	if (vol == NULL || name83 == NULL || sector_buf == NULL ||
	    out_entry == NULL || out_slot == NULL) {
		return FAT12_ERR_NULL;
	}
	if (vol->dev == NULL || vol->dev->write_sectors == NULL ||
	    vol->dev->read_sectors == NULL) {
		return FAT12_ERR_WRITE;
	}
	/* L002 (bead initech-uios): a stale / recycled directory cluster never
	 * authorises a write (fat12_dir_live). */
	rc = fat12_dir_guard(vol, fat, fat_len, parent_dir_start, sector_buf);
	if (rc != FAT12_OK) {
		return rc;
	}

	rc = parse_name83(name83, want11);
	if (rc != FAT12_OK) {
		return rc;
	}

	rc = fat12_scan_dir(vol, fat, fat_len, is_root, parent_dir_start, sector_buf,
	                    want11, &free_slot, &have_free, &match_slot, &match,
	                    &found);
	if (rc != FAT12_OK) {
		return rc;
	}

	if (found) {
		/* Ref: MS-DOS_3.3_Users_Guide_198707.pdf, Reference p. 33:
		 * read-only prevents deletion or modification (L005 / initech-1vcl).
		 * Refuse before freeing the chain or changing ANY dirent byte. */
		if ((match.attribute & DIR_ATTR_READONLY) != 0u)
			return FAT12_ERR_ACCESS;
		/* Never retype a directory or volume label through file CREAT.
		 * Ref: MS-DOS 3.3 User's Reference p. 12 (directory/file namespace);
		 * IBM DOS 3.30 Technical Reference pp. 6-122/6-123 (file CREAT).
		 * Audit K02 / initech-wdzq: reject BEFORE freeing/flushing the chain. */
		if ((match.attribute & (DIR_ATTR_DIRECTORY | DIR_ATTR_VOLLABEL)) != 0u)
			return FAT12_ERR_ACCESS;
		/* TRUNCATE: free the existing chain and reset the entry to size 0. */
		slot = match_slot;
		de = match;          /* keep the existing name bytes verbatim */
	} else {
		/* CREATE: claim the first reusable slot. */
		if (!have_free) {
			/* The directory is FULL at *free_slot. The fixed ROOT cannot grow ->
			 * dir-full. A SUBDIR grows by one cluster so the free_slot index (the
			 * first slot of the new cluster) becomes valid (beads initech-zs24). */
			if (is_root) {
				return FAT12_ERR_DIR_FULL;
			}
			{
				if (cluster_buf == NULL || fat == NULL) {
					return FAT12_ERR_NULL;
				}
				rc = fat12_grow_dir(vol, fat, fat_len, parent_dir_start,
				                    cluster_buf, &newc);
				if (rc != FAT12_OK) {
					return rc;   /* NO_SPACE / write error -- already rolled back */
				}
			}
		}
		slot = free_slot;
		for (k = 0u; k < sizeof(de); k++) {
			((uint8_t *)&de)[k] = 0u;
		}
		for (k = 0u; k < 8u; k++) {
			de.filename[k] = want11[k];
		}
		for (k = 0u; k < 3u; k++) {
			de.extension[k] = want11[8u + k];
		}
	}

	de.attribute     = attr;
	de.mtime         = mtime;
	de.mdate         = mdate;
	de.start_cluster = 0u;
	de.file_size     = 0u;

	if (found)
		rc = fat12_remove_allocation(vol, fat, fat_len, parent_dir_start, slot,
		                              &match, &de, sector_buf);
	else
		rc = fat12_write_dirent_in_dir(vol, fat, fat_len, is_root, parent_dir_start,
		                               slot, &de, sector_buf);
	if (rc != FAT12_OK) {
		if (newc)
			fat12_shrink_dir_tail(vol, fat, fat_len, parent_dir_start, newc);
		return rc;
	}

	*out_entry = de;
	*out_slot  = slot;
	return FAT12_OK;
}

int fat12_create(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                 const char *name83, uint8_t attr, uint16_t parent,
                 void *sector_buf, void *cluster_buf, dir_entry_t *out_entry,
                 uint32_t *out_slot)
{
	return fat12_create_timed(vol, fat, fat_len, name83, attr, parent,
	                          sector_buf, cluster_buf, out_entry, out_slot,
	                          FAT12_FIXED_MTIME, FAT12_FIXED_MDATE);
}

int fat12_write_file(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                     uint32_t slot, const void *data, uint32_t len,
                     void *sector_buf, void *cluster_buf)
{
	uint32_t bytes_per_cluster;
	uint32_t need_clusters;
	uint16_t first_cluster = 0u;
	uint16_t prev = 0u;
	uint32_t written = 0u;
	uint32_t ci;
	dir_entry_t de;
	const uint8_t *src = (const uint8_t *)data;
	int rc;

	if (vol == NULL || sector_buf == NULL) {
		return FAT12_ERR_NULL;
	}
	if (vol->dev == NULL || vol->dev->write_sectors == NULL ||
	    vol->dev->read_sectors == NULL) {
		return FAT12_ERR_WRITE;
	}
	/* Same protection boundary as CREAT, including a zero-length truncate.
	 * Ref: MS-DOS_3.3_Users_Guide_198707.pdf, Reference p. 33 (L005). */
	rc = fat12_read_dirent_local(vol, slot, &de, sector_buf);
	if (rc != FAT12_OK) return rc;
	if ((de.attribute & DIR_ATTR_READONLY) != 0u) return FAT12_ERR_ACCESS;
	rc = fat12_exclusive_allocation(vol,fat,fat_len,0u,slot,&de,sector_buf);
	if (rc != FAT12_OK) return rc;

	bytes_per_cluster = (uint32_t)vol->bpb.sectors_per_cluster *
	                    (uint32_t)vol->bpb.bytes_per_sector;

	/* Zero-length: no chain; just patch the dir entry to size 0 / cluster 0. */
	if (len == 0u) {
		rc = fat12_read_dirent_local(vol, slot, &de, sector_buf);
		if (rc != FAT12_OK) {
			return rc;
		}
		de.start_cluster = 0u;
		de.file_size     = 0u;
		return fat12_write_dirent(vol, slot, &de, sector_buf);
	}

	if (fat == NULL || cluster_buf == NULL) {
		return FAT12_ERR_NULL;
	}

	need_clusters = (len + bytes_per_cluster - 1u) / bytes_per_cluster;

	/* Allocate + write each cluster. Allocate lazily (lowest-free-first) so the
	 * chain links as we go; on a no-space failure mid-way, roll back every
	 * cluster claimed so far (the repository contract: a partial write must not corrupt the FAT). */
	for (ci = 0u; ci < need_clusters; ci++) {
		uint16_t cl = fat12_find_free(vol, fat, fat_len,
		                              (uint16_t)(prev ? (prev + 1u)
		                                              : FAT12_FIRST_DATA_CLUSTER));
		uint32_t lba;
		uint32_t take;
		uint32_t off;

		if (cl == 0u) {
			/* Full volume: roll back the partial allocation and fail loud. */
			if (first_cluster != 0u) {
				(void)fat12_free_chain(vol, fat, fat_len, first_cluster);
				(void)fat12_flush_fats(vol, fat, fat_len);
			}
			return FAT12_ERR_NO_SPACE;
		}

		/* Reserve this cluster IN the FAT immediately (mark EOC) so the next
		 * fat12_find_free does not hand back the same cluster. */
		rc = fat12_set_entry(fat, fat_len, cl, FAT12_EOC_VALUE);
		if (rc != FAT12_OK) {
			return rc;
		}
		if (prev != 0u) {
			rc = fat12_set_entry(fat, fat_len, prev, cl);  /* link prev -> cl */
			if (rc != FAT12_OK) {
				return rc;
			}
		} else {
			first_cluster = cl;
		}

		off  = ci * bytes_per_cluster;
		take = (len - off < bytes_per_cluster) ? (len - off) : bytes_per_cluster;
		lba = cluster_lba(vol, cl);
		if (cluster_fill(vol, lba, src + off, take, cluster_buf) != FAT12_OK) {
			if (first_cluster != 0u) {
				(void)fat12_free_chain(vol, fat, fat_len, first_cluster);
				(void)fat12_flush_fats(vol, fat, fat_len);
			}
			return FAT12_ERR_WRITE;
		}

		written += take;
		prev = cl;
	}

	/* Commit the FAT (both copies) now that the whole chain is laid down. */
	rc = fat12_flush_fats(vol, fat, fat_len);
	if (rc != FAT12_OK) {
		return rc;
	}

	/* Patch the dir entry: start_cluster + size. */
	rc = fat12_read_dirent_local(vol, slot, &de, sector_buf);
	if (rc != FAT12_OK) {
		return rc;
	}
	de.start_cluster = first_cluster;
	de.file_size     = written;   /* == len */
	return fat12_write_dirent(vol, slot, &de, sector_buf);
}

/*
 * fat12_write_partial -- POSITIONED write of `len` bytes of `data` starting at
 * byte `offset` within the file at root-dir slot `slot`: OVERWRITE bytes in
 * place where the file already extends, EXTEND (allocate + chain new clusters)
 * where offset+len runs past the current size, and ZERO-FILL the gap when
 * offset > current_size (standard positioned-write semantics: the hole
 * current_size..offset reads back as zeroes). The symmetric counterpart of
 * fat12_read_partial (this file) for the per-handle file-I/O epic (beads
 * initech-snk; epic initech-6qy).
 *
 * Ref (the repository contract): Microsoft FAT spec (12-bit packed entries, free=0x000, EOC
 *   0xFF8..0xFFF, allocate the lowest free cluster) -- the SAME write/allocation
 *   source fat12_write_file cites; docs/research/fat12-ground-truth.md Sec 3
 *   (FAT encode = inverse of the read decode) + Sec 4 (dir entry); ADR-0003
 *   DEC-07 (both FATs in sync). The cluster sizing + offset->cluster math mirror
 *   fat12_read_partial: bytes_per_cluster = sectors_per_cluster*bytes_per_sector;
 *   the first touched cluster is offset/bpc steps down the chain, the byte inside
 *   it is offset%bpc. The cluster->LBA map is BPB_CLUSTER_LBA (kernel/include/dos_structs.h).
 *
 * Strategy (the repository contract fail-loud, allocate-then-commit so a disk-full extend never
 * leaves a half-corrupt chain that diffs wrong):
 *   1. Determine the chain length the file needs to cover new_size =
 *      max(old_size, offset+len): need = ceil(new_size / bpc) clusters.
 *   2. EXTEND the in-memory chain to `need` clusters: walk to the tail, then
 *      allocate/link new clusters (lowest-free-first), marking the last EOC; if
 *      the file was empty (start_cluster 0) the first allocated cluster becomes
 *      start_cluster. Every NEWLY allocated cluster is zero-filled on disk
 *      immediately (so the hole + the last cluster's slack read back as zeroes),
 *      except the sectors step 4 writes, which start from zeroes there and are
 *      written once (a failing one asks once, initech-2eyfj). On a
 *      no-free-cluster failure mid-extend, roll back EVERY cluster claimed by
 *      THIS call (free + flush) and return FAT12_ERR_NO_SPACE -- *out_written 0.
 *   3. Flush BOTH FAT copies (the chain is fully laid down).
 *   4. Read-modify-write the `data` bytes over [offset, offset+len): for each
 *      cluster, stream the affected sectors. Read a partly covered sector
 *      before splicing; neighbouring bytes and untouched sectors are preserved.
 *   5. Patch the dir entry: start_cluster (if it changed) + file_size = new_size.
 *
 * *out_written is the bytes actually committed (== len on success; 0 on a
 * disk-full rollback). All buffers caller-provided (no malloc): `sector_buf`
 * (>=512) for the dir-entry RMW, `cluster_buf` (>=512) for
 * the cluster RMW. `fat`/`fat_len` is the whole-FAT buffer (mutated in place).
 *
 * Fail loud (the repository contract): any required NULL -> FAT12_ERR_NULL; no write backend ->
 * FAT12_ERR_WRITE; full volume mid-extend -> FAT12_ERR_NO_SPACE (rolled back);
 * a corrupt/cyclic existing chain -> FAT12_ERR_CHAIN; a device error ->
 * FAT12_ERR_READ/_WRITE. Anti-hang (the repository contract): the chain walk is bounded by the
 * volume's cluster count.
 */
/* SETFILE-size: IBM DOS 3.30 Technical Reference p.6-140 (AH=40h CX=0),
 * ADR-0003 Appendix A/B.1 and DEC-07. FAT12 writes use a whole FAT; FAT16
 * remains read-only. Cooperative, non-reentrant scratch, as in fileio_fat.c.
 * Keep a complete allocation-map preimage so a fault in EITHER FAT copy or
 * the directory commit can restore the old chain, including fragmented links.
 * No data sectors are changed by a shrink. This is I/O-error rollback, not
 * power-failure journaling. A failed rollback itself is reported as WRITE. */
int fat12_set_size(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                   uint16_t parent, uint32_t slot, uint32_t size,
                   void *sector_buf, void *cluster_buf)
{
	static uint8_t before[FAT12_WHOLE_FAT_MAX]; /* the whole supported FAT */
	dir_entry_t old, de;
	uint32_t bpc, count, keep, bytes, i;
	uint16_t cur;
	int rc;
	if (!vol || !fat || !sector_buf || !cluster_buf) return FAT12_ERR_NULL;
	if (!vol->dev || !vol->dev->read_sectors || !vol->dev->write_sectors)
		return FAT12_ERR_WRITE;
	if (vol->fat_type != FAT_TYPE_FAT12) return FAT12_ERR_UNSUPPORTED;
	bytes = (uint32_t)vol->bpb.sectors_per_fat * vol->bpb.bytes_per_sector;
	if (bytes > sizeof before || fat_len < bytes) return FAT12_ERR_BUFFER;
	rc = fat12_dir_guard(vol, fat, fat_len, parent, sector_buf);
	if (rc != FAT12_OK) return rc;
	rc = fat12_read_dirent_in_dir(vol, fat, fat_len, parent == 0u, parent,
	                              slot, &old, sector_buf);
	if (rc != FAT12_OK) return rc;
	if (old.filename[0] == 0u || old.filename[0] == 0xe5u ||
	    (old.attribute & (DIR_ATTR_READONLY | DIR_ATTR_DIRECTORY | DIR_ATTR_VOLLABEL)))
		return FAT12_ERR_ACCESS;
	rc = fat12_exclusive_allocation(vol,fat,fat_len,parent,slot,&old,sector_buf);
	if (rc != FAT12_OK) return rc;
	bpc = (uint32_t)vol->bpb.sectors_per_cluster * vol->bpb.bytes_per_sector;
	count = old.file_size / bpc + (old.file_size % bpc != 0u);
	keep = size / bpc + (size % bpc != 0u);
	if (count > vol->total_clusters || (count == 0u && old.start_cluster != 0u))
		return FAT12_ERR_CHAIN;
	/* Exact size/chain agreement, bounded even for a cycle. No mutation until
	 * every link (including the final EOC) is known to be consistent. */
	cur = old.start_cluster;
	for (i = 0u; i < count; i++) {
		uint16_t next;
		if (!fat12_cluster_in_range(vol, cur)) return FAT12_ERR_CHAIN;
		rc = fat12_next_cluster(vol, fat, fat_len, cur, &next);
		if (rc != FAT12_OK) return rc;
		if (i + 1u == count) {
			if (!chain_is_eoc(vol, next)) return FAT12_ERR_CHAIN;
		} else if (!fat12_cluster_in_range(vol, next) || chain_is_eoc(vol, next)) {
			return FAT12_ERR_CHAIN;
		}
		cur = next;
	}
	if (size > old.file_size) {
		uint8_t zero = 0u;
		uint32_t wrote;
		return fat12_write_partial(vol, fat, fat_len, parent, slot, size - 1u,
		                            &zero, 1u, sector_buf, cluster_buf, &wrote);
	}
	if (size == old.file_size) {
		/* Nothing but the stamp changes: that write is the whole commit. */
		if (!g_write_stamp) return FAT12_OK;
		de = old;
		apply_write_stamp(&de);
		return fat12_write_dirent_in_dir(vol, fat, fat_len, parent == 0u,
		                                 parent, slot, &de, sector_buf);
	}
	for (i = 0u; i < bytes; i++) before[i] = ((uint8_t *)fat)[i];
	cur = old.start_cluster;
	for (i = 0u; i < count; i++) {
		uint16_t next;
		(void)fat12_next_cluster(vol, before, bytes, cur, &next);
		if (i >= keep) {
			(void)fat12_set_entry(fat, fat_len, cur, FAT12_FREE);
		} else if (i + 1u == keep) {
			(void)fat12_set_entry(fat, fat_len, cur, FAT12_EOC_VALUE);
		}
		cur = next;
	}
	de = old;
	de.file_size = size;
	if (keep == 0u) de.start_cluster = 0u;
	apply_write_stamp(&de);
	rc = fat12_flush_fats(vol, fat, fat_len);
	if (rc == FAT12_OK)
		rc = fat12_write_dirent_in_dir(vol, fat, fat_len, parent == 0u, parent,
		                                 slot, &de, sector_buf);
	if (rc != FAT12_OK) {
		int restore_fat, restore_dir;
		for (i = 0u; i < bytes; i++) ((uint8_t *)fat)[i] = before[i];
		restore_fat = fat12_restore_fats(vol, fat, fat_len);
		restore_dir = fat12_restore_dirent(vol, fat, fat_len, parent, slot, &old, sector_buf);
		return fat12_undo_result(vol, rc, restore_fat, restore_dir);
	}
	return rc;
}

static int fat12_write_partial_inner(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                        uint16_t parent_dir_start, uint32_t slot,
                        uint32_t offset, const uint8_t *data,
                        uint32_t len, void *sector_buf, void *cluster_buf,
                        uint32_t *out_written)
{
	int         is_root = (parent_dir_start == 0u);
	uint32_t    bytes_per_cluster;
	uint32_t    old_size;
	uint32_t    new_size;
	uint32_t    have_clusters;   /* clusters the existing chain covers     */
	uint32_t    need_clusters;   /* clusters new_size needs                */
	uint16_t    orig_start;      /* start_cluster before any extend        */
	uint16_t    new_start;       /* start_cluster after extend (may differ)*/
	uint16_t    tail;            /* current last cluster of the chain      */
	uint16_t    ext_first;       /* first cluster THIS call allocated (0=none) */
	uint16_t    end_cluster;     /* first touched cluster index (offset/bpc)*/
	uint32_t    end;             /* offset + len (exclusive)               */
	uint32_t    steps;
	uint32_t    max_steps;
	uint16_t    cur;
	dir_entry_t de;
	int         rc;

	if (out_written != NULL) {
		*out_written = 0u;
	}
	if (vol == NULL || sector_buf == NULL || out_written == NULL) {
		return FAT12_ERR_NULL;
	}
	if (vol->dev == NULL || vol->dev->write_sectors == NULL ||
	    vol->dev->read_sectors == NULL) {
		return FAT12_ERR_WRITE;
	}

	/* DOS SETFILE-size, not an empty data transfer: IBM TR p.6-140. */
	if (len == 0u) {
		return fat12_set_size(vol, fat, fat_len, parent_dir_start, slot,
		                       offset, sector_buf, cluster_buf);
	}

	/* Real bytes to move from here on: fat + data + cluster_buf required. */
	if (fat == NULL || data == NULL || cluster_buf == NULL) {
		return FAT12_ERR_NULL;
	}

	/* Guard against offset+len overflowing uint32 (the repository contract: a wrapped end would
	 * compute a bogus, too-small size). */
	end = offset + len;
	if (end < offset) {
		return FAT12_ERR_BUFFER;
	}

	bytes_per_cluster = (uint32_t)vol->bpb.sectors_per_cluster *
	                    (uint32_t)vol->bpb.bytes_per_sector;

	rc = fat12_read_dirent_in_dir(vol, fat, fat_len, is_root, parent_dir_start,
	                              slot, &de, sector_buf);
	if (rc != FAT12_OK) {
		return rc;
	}
	old_size   = de.file_size;
	/* Re-read the disk attribute: an already-open handle must not bypass a
	 * later lock. Ref: MS-DOS_3.3_Users_Guide_198707.pdf, Reference p. 33.
	 * The handle that created the file is the exception (g_creator_write). */
	if ((de.attribute & DIR_ATTR_READONLY) != 0u && !g_creator_write) return FAT12_ERR_ACCESS;
	orig_start = de.start_cluster;
	new_start  = orig_start;
	new_size   = (end > old_size) ? end : old_size;

	have_clusters = (old_size + bytes_per_cluster - 1u) / bytes_per_cluster;
	need_clusters = (new_size + bytes_per_cluster - 1u) / bytes_per_cluster;

	max_steps = vol->total_clusters + 2u;
	ext_first = 0u;

	/* ---- Walk to the current tail of the existing chain (if any). ----
	 * have_clusters counts the clusters the OLD size occupies; walk that many
	 * minus one to land on the last existing cluster. A chain shorter than
	 * old_size demands is corruption (fail loud). */
	tail = 0u;
	if (orig_start >= FAT12_FIRST_DATA_CLUSTER && have_clusters > 0u) {
		uint32_t k;
		cur   = orig_start;
		steps = 0u;
		for (k = 1u; k < have_clusters; k++) {
			uint16_t next;
			if (chain_link_unusable(vol, cur)) {
				return FAT12_ERR_CHAIN;
			}
			rc = fat12_next_cluster(vol, fat, fat_len, cur, &next);
			if (rc != FAT12_OK) {
				return rc;
			}
			if (chain_is_eoc(vol, next)) {
				return FAT12_ERR_CHAIN;   /* chain shorter than old_size */
			}
			cur = next;
			if (++steps > max_steps) {
				return FAT12_ERR_CHAIN;
			}
		}
		tail = cur;
	}

	/* ---- EXTEND: allocate (need_clusters - have_clusters) new clusters,
	 * chain them onto `tail` (or set start_cluster if the file was empty), mark
	 * the new tail EOC, and ZERO-FILL each freshly allocated cluster on disk.
	 * Allocate-then-commit: on disk-full, roll back THIS call's clusters. */
	if (need_clusters > have_clusters) {
		uint32_t to_add = need_clusters - have_clusters;
		uint32_t i;
		uint16_t prev = tail;
		/* The Packard Bell DOS 3.30 fragmented-append capture takes
		 * the lowest free cluster even when the next cluster is free. */
		uint16_t search_from = FAT12_FIRST_DATA_CLUSTER;

		for (i = 0u; i < to_add; i++) {
			uint16_t cl;
			uint32_t lba;
			cl = fat12_find_free(vol, fat, fat_len, search_from);
			if (cl == 0u) {
				/* Full volume: roll back ONLY the clusters THIS call claimed
				 * (free + flush) so the prior chain is untouched. */
				if (ext_first != 0u) {
					(void)fat12_free_chain(vol, fat, fat_len, ext_first);
				}
				/* Re-terminate the original tail as EOC (free_chain set it free
				 * only if it was part of ext_first; the original tail never was,
				 * but its link still points at the now-freed extension -- restore
				 * its EOC marker so the original chain is valid). */
				if (tail != 0u) {
					(void)fat12_set_entry(fat, fat_len, tail, FAT12_EOC_VALUE);
				}
				(void)fat12_flush_fats(vol, fat, fat_len);
				return FAT12_ERR_NO_SPACE;
			}

			/* Reserve immediately (mark EOC) so the next find_free skips it. */
			rc = fat12_set_entry(fat, fat_len, cl, FAT12_EOC_VALUE);
			if (rc != FAT12_OK) {
				return rc;
			}
			if (prev != 0u) {
				rc = fat12_set_entry(fat, fat_len, prev, cl);  /* link prev->cl */
				if (rc != FAT12_OK) {
					return rc;
				}
			} else {
				new_start = cl;   /* file was empty: this is start_cluster */
			}
			if (ext_first == 0u) {
				ext_first = cl;   /* first cluster THIS call allocated */
			}

			/* Zero-fill the fresh cluster on disk (hole + slack read as zero),
			 * except the sectors the data splice below writes. */
			lba = cluster_lba(vol, cl);
			if (cluster_clear_outside(vol, lba, (have_clusters + i) * bytes_per_cluster,
			                          offset, end, cluster_buf) != FAT12_OK) {
				if (ext_first != 0u) {
					(void)fat12_free_chain(vol, fat, fat_len, ext_first);
				}
				if (tail != 0u) {
					(void)fat12_set_entry(fat, fat_len, tail, FAT12_EOC_VALUE);
				}
				(void)fat12_flush_fats(vol, fat, fat_len);
				return FAT12_ERR_WRITE;
			}
			prev = cl;
			search_from = (uint16_t)(cl + 1u);
		}

		/* Commit the FAT (both copies) now the whole extension is laid down. */
		rc = fat12_flush_fats(vol, fat, fat_len);
		if (rc != FAT12_OK) {
			return rc;
		}
	}

	/* A shrink (IBM DOS 3.30 TR p.6-140) retains the last partial cluster.
	 * Extending past EOF must zero its newly exposed gap too, not only the
	 * fresh clusters above. Ref: fat12.h positioned-write zero-fill contract;
	 * differential seed 7 and truncate GAPIN/GAPOUT vs mcopy replacements. */
	if (offset > old_size && old_size % bytes_per_cluster != 0u) {
		uint32_t first = old_size % bytes_per_cluster;
		uint32_t count = bytes_per_cluster - first;
		uint32_t lba = cluster_lba(vol, tail);
		if (count > offset - old_size) count = offset - old_size;
		rc = cluster_splice(vol, lba, first, NULL, count, 0, cluster_buf);
		if (rc != FAT12_OK) return rc;
	}

	/* ---- Splice `data` into [offset, offset+len) via read-modify-write. ----
	 * Walk to the first touched cluster (offset/bpc steps down the chain), then
	 * for each cluster overwrite [in_off, in_off+take) sector by sector, with
	 * read-modify-write for partly covered sectors to preserve their neighbours.
	 * The chain is long enough (we extended to cover new_size >= offset+len). */
	end_cluster = (uint16_t)(offset / bytes_per_cluster);  /* clusters to skip */
	cur         = new_start;
	steps       = 0u;
	{
		uint16_t k;
		for (k = 0u; k < end_cluster; k++) {
			uint16_t next;
			if (chain_link_unusable(vol, cur)) {
				return FAT12_ERR_CHAIN;
			}
			rc = fat12_next_cluster(vol, fat, fat_len, cur, &next);
			if (rc != FAT12_OK) {
				return rc;
			}
			if (chain_is_eoc(vol, next)) {
				return FAT12_ERR_CHAIN;   /* extend should have prevented this */
			}
			cur = next;
			if (++steps > max_steps) {
				return FAT12_ERR_CHAIN;
			}
		}
	}

	{
		uint32_t  written = 0u;
		uint32_t  index = end_cluster;   /* file cluster index of cur */

		while (written < len) {
			uint32_t in_off;
			uint32_t remaining;
			uint32_t take;
			uint32_t lba;

			if (chain_link_unusable(vol, cur)) {
				return FAT12_ERR_CHAIN;
			}

			in_off    = (written == 0u) ? (offset % bytes_per_cluster) : 0u;
			remaining = len - written;
			take      = bytes_per_cluster - in_off;
			if (take > remaining) {
				take = remaining;
			}

			lba = cluster_lba(vol, cur);

			rc = cluster_splice(vol, lba, in_off, data + written, take,
			                    index >= have_clusters, cluster_buf);
			if (rc != FAT12_OK) return rc;
			written += take;

			/* Advance only if more bytes remain. */
			if (written < len) {
				uint16_t next;
				rc = fat12_next_cluster(vol, fat, fat_len, cur, &next);
				if (rc != FAT12_OK) {
					return rc;
				}
				if (chain_is_eoc(vol, next)) {
					return FAT12_ERR_CHAIN;   /* extend should have prevented */
				}
				cur = next;
				index++;
				if (++steps > max_steps) {
					return FAT12_ERR_CHAIN;
				}
			}
		}

		*out_written = written;
	}

	/* ---- Patch the dir entry: start_cluster (if changed) + size. ---- */
	rc = fat12_read_dirent_in_dir(vol, fat, fat_len, is_root, parent_dir_start,
	                              slot, &de, sector_buf);
	if (rc != FAT12_OK) {
		return rc;
	}
	de.start_cluster = new_start;
	de.file_size     = new_size;
	apply_write_stamp(&de);
	return fat12_write_dirent_in_dir(vol, fat, fat_len, is_root, parent_dir_start,
	                                 slot, &de, sector_buf);
}

/* initech-lelwp: every failure after extending must undo the reservation,
 * including errors in FAT copy 2, payload writes and directory publication.
 * The original directory entry and full FAT are independent preimages.
 * This conserves allocation; ordinary in-place payload overwrites are not a
 * transactional file save (IBM DOS 3.30 TR pp.6-139/140). */
int fat12_write_stamped(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                        uint16_t parent, uint32_t slot, uint32_t offset,
                        const uint8_t *data, uint32_t len, void *sector_buf,
                        void *cluster_buf, uint32_t *out_written, int creator,
                        uint16_t mtime, uint16_t mdate)
{
	const uint16_t stamp[2] = { mtime, mdate };
	g_write_stamp = stamp;
	int rc = (creator ? fat12_write_partial_owner : fat12_write_partial)(
	    vol, fat, fat_len, parent, slot, offset, data, len, sector_buf,
	    cluster_buf, out_written);
	g_write_stamp = 0;
	return rc;
}

int fat12_write_partial_owner(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                              uint16_t parent, uint32_t slot, uint32_t offset,
                              const uint8_t *data, uint32_t len, void *sector_buf,
                              void *cluster_buf, uint32_t *out_written)
{
	g_creator_write = 1;
	int rc = fat12_write_partial(vol, fat, fat_len, parent, slot, offset, data, len,
	                             sector_buf, cluster_buf, out_written);
	g_creator_write = 0;
	return rc;
}

int fat12_write_partial(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                        uint16_t parent, uint32_t slot, uint32_t offset,
                        const uint8_t *data, uint32_t len, void *sector_buf,
                        void *cluster_buf, uint32_t *out_written)
{
	static uint8_t before[FAT12_WHOLE_FAT_MAX];
	dir_entry_t old;
	uint32_t bytes, i;
	int rc, restore_fat, restore_dir;
	if (out_written) *out_written = 0u;
	if (!vol || !fat || !sector_buf || !cluster_buf || !out_written || len == 0u)
		return fat12_write_partial_inner(vol, fat, fat_len, parent, slot, offset,
		                                 data, len, sector_buf, cluster_buf, out_written);
	if (!vol->dev || !vol->dev->read_sectors || !vol->dev->write_sectors)
		return FAT12_ERR_WRITE;
	if (vol->fat_type != FAT_TYPE_FAT12) return FAT12_ERR_UNSUPPORTED;
	bytes = (uint32_t)vol->bpb.sectors_per_fat * vol->bpb.bytes_per_sector;
	if (bytes > sizeof before || fat_len < bytes) return FAT12_ERR_BUFFER;
	rc = fat12_read_dirent_in_dir(vol, fat, fat_len, parent == 0u, parent,
	                              slot, &old, sector_buf);
	if (rc != FAT12_OK) return rc;
	/* A refusal is not a transaction: do not write a rollback to a protected
	 * file. This precedes both the inner writer and its recovery boundary. */
	if ((old.attribute & DIR_ATTR_READONLY) && !g_creator_write) return FAT12_ERR_ACCESS;
	rc = fat12_exclusive_allocation(vol,fat,fat_len,parent,slot,&old,sector_buf);
	if (rc != FAT12_OK) return rc;
	for (i = 0u; i < bytes; i++) before[i] = ((uint8_t *)fat)[i];
	rc = fat12_write_partial_inner(vol, fat, fat_len, parent, slot, offset,
	                                data, len, sector_buf, cluster_buf, out_written);
	if (rc == FAT12_OK) return rc;
	*out_written = 0u;
	for (i = 0u; i < bytes; i++) ((uint8_t *)fat)[i] = before[i];
	restore_fat = fat12_restore_fats(vol, fat, fat_len);
	restore_dir = fat12_restore_dirent(vol, fat, fat_len, parent, slot, &old, sector_buf);
	return fat12_undo_result(vol, rc, restore_fat, restore_dir);
}

int fat12_unlink(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                 const char *name83, uint16_t parent_dir_start, void *sector_buf)
{
	uint8_t     want11[11];
	uint32_t    free_slot = 0u;
	int         have_free = 0;
	uint32_t    match_slot = 0u;
	dir_entry_t match;
	int         found = 0;
	int         rc;
	int         is_root = (parent_dir_start == 0u);

	if (vol == NULL || name83 == NULL || sector_buf == NULL) {
		return FAT12_ERR_NULL;
	}
	if (vol->dev == NULL || vol->dev->write_sectors == NULL ||
	    vol->dev->read_sectors == NULL) {
		return FAT12_ERR_WRITE;
	}
	/* L002 (bead initech-uios): a stale / recycled directory cluster never
	 * authorises a write (fat12_dir_live). */
	rc = fat12_dir_guard(vol, fat, fat_len, parent_dir_start, sector_buf);
	if (rc != FAT12_OK) {
		return rc;
	}

	rc = parse_name83(name83, want11);
	if (rc != FAT12_OK) {
		return FAT12_ERR_NOT_FOUND;
	}
	rc = fat12_scan_dir(vol, fat, fat_len, is_root, parent_dir_start, sector_buf,
	                    want11, &free_slot, &have_free, &match_slot, &match,
	                    &found);
	if (rc != FAT12_OK) {
		return rc;
	}
	if (!found) {
		return FAT12_ERR_NOT_FOUND;
	}
	/* IBM 80X0945_DOS_3.30_Technical_Reference_Apr87.pdf p. 6-141:
	 * AH=41h cannot delete read-only files. Directories use RMDIR; a volume
	 * label is not a file (pp. 5-10/5-11). L006 / initech-1nsj. */
	if ((match.attribute & DIR_ATTR_READONLY) != 0u) return FAT12_ERR_ACCESS;
	if ((match.attribute & (DIR_ATTR_DIRECTORY | DIR_ATTR_VOLLABEL)) != 0u)
		return FAT12_ERR_ACCESS;

	/* Mark the dir entry deleted (filename[0] = 0xE5). */
	{
		dir_entry_t deleted = match;
		deleted.filename[0] = DIR_NAME_DELETED;
		return fat12_remove_allocation(vol, fat, fat_len, parent_dir_start,
		                                match_slot, &match, &deleted, sector_buf);
	}
}

/*
 * fat12_rename -- SAME-directory dir-entry rename (beads initech-gnrc; the WRITE
 * side of INT 21h AH=56h). Scan the directory for OLD (subdir-aware via
 * fat12_scan_dir, exactly as fat12_unlink/fat12_set_attr); REJECT a directory /
 * volume-label source (FAT12_ERR_ACCESS -- no '..' fixup path yet, the repository contract);
 * REJECT a NEW name that already exists in the directory (FAT12_ERR_EXISTS -- the
 * load-bearing dest-exists reject; a rename never clobbers an entry). Then
 * read-modify-write ONLY the matched entry's 11-byte name field (filename[0..7] +
 * extension[0..2]) from the parsed NEW name and flush via the SAME primitive
 * WRITE uses (fat12_write_dirent_in_dir). start_cluster / file_size / attribute /
 * mtime / mdate AND the FAT are PRESERVED VERBATIM (the repository contract: rename allocates /
 * frees nothing, so the chain + size + timestamp bytes stay deterministic). A
 * missing name (or a malformed old/new parse) -> FAT12_ERR_NOT_FOUND; a read-only
 * volume -> FAT12_ERR_WRITE. Ref (the repository contract): DOS 3.3 PRM AH=56h; kernel/include/dos_structs.h
 * (filename 0x00 / extension 0x08); the EMPIRICAL mtools name-field layout. */
/* The safe-save ruling (initech-7mb66), not a historical DOS service.
 * Microsoft FAT directory layout: only the destination's 32-byte entry is
 * repointed in the one-sector commit. No allocator change precedes it. */
int fat12_replace(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                  const char *staged, const char *dest, uint16_t parent,
                  void *sector_buf, int *cleanup_error)
{
    dir_entry_t source, old, replacement, removed;
    uint32_t source_slot, dest_slot, bytes, bpc;
    uint8_t owned[512] = {0};
    int rc;
    if (cleanup_error) *cleanup_error = FAT12_OK;
    if (!vol || !fat || !sector_buf) return FAT12_ERR_NULL;
    if (!vol->dev->write_sectors) return FAT12_ERR_WRITE;
    if (vol->fat_type != FAT_TYPE_FAT12) return FAT12_ERR_UNSUPPORTED;
    bytes = (uint32_t)vol->bpb.sectors_per_fat * vol->bpb.bytes_per_sector;
    if (fat_len < bytes) return FAT12_ERR_BUFFER;
    rc = fat12_find_slot_in(vol, fat, fat_len, parent, sector_buf, staged,
                            &source, &source_slot);
    if (rc) return rc;
    rc = fat12_find_slot_in(vol, fat, fat_len, parent, sector_buf, dest,
                            &old, &dest_slot);
    if (rc) return rc;
    if (source_slot == dest_slot ||
        ((source.attribute | old.attribute) &
         (DIR_ATTR_READONLY | DIR_ATTR_DIRECTORY | DIR_ATTR_VOLLABEL)))
        return FAT12_ERR_ACCESS;
    /* Validate both complete chains and their disjointness before publication.
     * A corrupt shared tail must never free the replacement's own clusters. */
    bpc = (uint32_t)vol->bpb.sectors_per_cluster * vol->bpb.bytes_per_sector;
    for (unsigned which=0; which<2; which++) {
        const dir_entry_t *e = which ? &old : &source;
        uint32_t count = e->file_size/bpc + (e->file_size%bpc != 0);
        uint16_t cur = e->start_cluster;
        if (count > vol->total_clusters || (!count && cur)) return FAT12_ERR_CHAIN;
        for (uint32_t i=0; i<count; i++) {
            uint16_t next;
            if (!fat12_cluster_in_range(vol,cur) || cur>=4096u ||
                (owned[cur/8] & (1u<<(cur%8)))) return FAT12_ERR_CHAIN;
            owned[cur/8] |= (uint8_t)(1u<<(cur%8));
            rc = fat12_next_cluster(vol,fat,fat_len,cur,&next);
            if (rc) return rc;
            if (i+1==count) {
                if (!chain_is_eoc(vol,next)) return FAT12_ERR_CHAIN;
            } else if (chain_is_eoc(vol,next)) return FAT12_ERR_CHAIN;
            cur = next;
        }
    }
    rc = fat12_exclusive_allocation(vol,fat,fat_len,parent,source_slot,&source,sector_buf);
    if (rc) return rc;
    rc = fat12_exclusive_allocation(vol,fat,fat_len,parent,dest_slot,&old,sector_buf);
    if (rc) return rc;
    replacement = old;
    replacement.start_cluster = source.start_cluster;
    replacement.file_size = source.file_size;
    replacement.mtime = source.mtime;
    replacement.mdate = source.mdate;
    rc = fat12_publish_dirent(vol,fat,fat_len,parent==0,parent,dest_slot,
                              &replacement,sector_buf,cleanup_error);
    if (rc) return rc;
    /* COMMITTED. Nothing below may report a failed replacement. Remove the
     * staging alias before reclaiming the old chain. Retry once for transient
     * I/O; persistent trouble leaves repairable aliases/allocation for CHKDSK,
     * never a dangling reference to freed replacement data. */
    removed = source; removed.filename[0] = 0xe5;
    rc = fat12_write_dirent_in_dir(vol,fat,fat_len,parent==0,parent,source_slot,
                                   &removed,sector_buf);
    if (rc) {
        if (cleanup_error) *cleanup_error = rc;
        rc = fat12_write_dirent_in_dir(vol,fat,fat_len,parent==0,parent,source_slot,
                                       &removed,sector_buf);
    }
    if (rc) return FAT12_OK;
    if (old.start_cluster) {
        rc = fat12_free_chain(vol,fat,fat_len,old.start_cluster);
        if (!rc) rc = fat12_flush_fats(vol,fat,fat_len);
        if (rc) {
            if (cleanup_error) *cleanup_error = rc;
            (void)fat12_flush_fats(vol,fat,fat_len);
        }
    }
    return FAT12_OK;
}

int fat12_rename(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                 const char *old83, const char *new83, uint16_t dir_start,
                 void *sector_buf)
{
	uint8_t     old11[11];
	uint8_t     new11[11];
	uint32_t    free_slot  = 0u;
	int         have_free  = 0;
	uint32_t    match_slot = 0u;
	dir_entry_t match;
	int         found      = 0;
	int         rc;
	int         is_root = (dir_start == 0u);
	uint32_t    k;

	if (vol == NULL || old83 == NULL || new83 == NULL || sector_buf == NULL) {
		return FAT12_ERR_NULL;
	}
	if (vol->dev == NULL || vol->dev->write_sectors == NULL ||
	    vol->dev->read_sectors == NULL) {
		return FAT12_ERR_WRITE;
	}


	/* Parse BOTH names up front (rename allocates nothing -- a malformed name on
	 * either side is the source-not-found contract). */
	rc = parse_name83(old83, old11);
	if (rc != FAT12_OK) {
		return FAT12_ERR_NOT_FOUND;
	}
	rc = parse_name83(new83, new11);
	if (rc != FAT12_OK) {
		return FAT12_ERR_NOT_FOUND;
	}

	/* Locate the SOURCE in the directory. */
	rc = fat12_scan_dir(vol, fat, fat_len, is_root, dir_start, sector_buf,
	                    old11, &free_slot, &have_free, &match_slot, &match,
	                    &found);
	if (rc != FAT12_OK) {
		return rc;
	}
	if (!found) {
		return FAT12_ERR_NOT_FOUND;
	}
	/* Same parent means '..' remains correct, including for a directory.
	 * Ref: ADR-0003 Appendix A 56h; IBM DOS 3.30 TR p. 6-206; mren diff. */
	if ((match.attribute & DIR_ATTR_VOLLABEL) != 0u) {
		return FAT12_ERR_ACCESS;
	}

	/* The DEST name must be ABSENT in the directory -- a rename never clobbers an
	 * existing entry (the load-bearing dest-exists reject). */
	{
		uint32_t    dfree_slot  = 0u;
		int         dhave_free  = 0;
		uint32_t    dmatch_slot = 0u;
		dir_entry_t dmatch;
		int         dfound      = 0;
		rc = fat12_scan_dir(vol, fat, fat_len, is_root, dir_start, sector_buf,
		                    new11, &dfree_slot, &dhave_free, &dmatch_slot,
		                    &dmatch, &dfound);
		if (rc != FAT12_OK) {
			return rc;
		}
		if (dfound) {
			return FAT12_ERR_EXISTS;   /* dest name already present */
		}
	}

	/* Rewrite ONLY the 11-byte name field; everything else (start_cluster /
	 * file_size / attribute / mtime / mdate) is preserved VERBATIM in `match` and
	 * the FAT is never touched (the repository contract: rename allocates/frees nothing). */
	for (k = 0u; k < 8u; k++) {
		match.filename[k] = new11[k];
	}
	for (k = 0u; k < 3u; k++) {
		match.extension[k] = new11[8u + k];
	}
	return fat12_publish_dirent(vol, fat, fat_len, is_root, dir_start,
	                            match_slot, &match, sector_buf, NULL);
}

/* ======================================================================== *
 * FAT12 same-volume CROSS-DIRECTORY MOVE -- the dir-entry transplant
 * (beads initech-tdnl.26)
 *
 * Ref (the repository contract): docs/design/GUI-remediation-R3-finder-design.md F3.1 (the move
 *   primitive's design) + F1.4 (Trash staging + the collision suffix); the
 *   constraints are carried VERBATIM from fat12_rename (dest-exists never
 *   clobbers; start_cluster/size/attr/timestamps preserved bit-for-bit; the FAT
 *   is not touched); the dest-grow + rollback discipline is fat12_mkdir's, reused
 *   through fat12_grow_dir / fat12_shrink_dir_tail. See fat12.h for the full
 *   contract + the INT-21h fence (cross-dir AH=56h stays rejected 0x0011;
 *   beads initech-ycb3).
 * ======================================================================== */

/* Render a parsed 11-byte 8.3 field as a NUL-terminated "NAME.EXT" string, by
 * routing through the SAME formatter the read side uses (fat12_format_83), so a
 * name this module produces reads back identically. `out` >= FAT12_NAME83_MAX. */
static int fat12_name11_to_str(const uint8_t n11[11], char *out)
{
	dir_entry_t tmp;
	uint32_t    k;

	for (k = 0u; k < sizeof(tmp); k++) {
		((uint8_t *)&tmp)[k] = 0u;
	}
	for (k = 0u; k < 8u; k++) {
		tmp.filename[k] = n11[k];
	}
	for (k = 0u; k < 3u; k++) {
		tmp.extension[k] = n11[8u + k];
	}
	return fat12_format_83(&tmp, out);
}

/* Non-zero iff `e`'s 8.3 name is a DOT entry ('.' or '..'). Those two are the
 * directory's own structural entries: they are never transplanted (a move that
 * relocated '..' would detach a subtree; the repository contract fail loud).
 *
 * HONESTY NOTE (the repository contract): this guard is the SECOND line of defense and is not
 * reachable through the public API today -- parse_name83 already refuses "." and
 * ".." (a lone '.' leaves the name field empty; a second '.' is malformed), so a
 * caller asking to move a dot entry gets FAT12_ERR_NOT_FOUND before the scan even
 * runs (the oracle asserts exactly that). The guard stays because the scan
 * matches RAW 11-byte fields: if parse_name83 ever gains a way to spell a dot
 * name, this is what stops it reaching the transplant. */
static int fat12_is_dot_entry(const dir_entry_t *e)
{
	if (e->filename[0] != 0x2Eu) {
		return 0;
	}
	if (e->filename[1] == 0x20u) {
		return 1;                                   /* '.'  */
	}
	return (e->filename[1] == 0x2Eu && e->filename[2] == 0x20u) ? 1 : 0;
}

/* A move's metadata write (initech-9vq4r). An I/O error is not proof that
 * the sector stayed unchanged: read the slot back. FAT12_OK when the entry
 * is on disk, the write's error when the old entry provably remains, and
 * FAT12_ERR_MOVE_UNCERTAIN when the slot cannot be read. */
static int fat12_move_write(const fat12_volume_t *vol, const void *fat,
                            uint32_t fat_len, int is_root,
                            uint16_t start_cluster, uint32_t slot,
                            const dir_entry_t *e, void *sector_buf)
{
	int rc = fat12_write_dirent_in_dir(vol, fat, fat_len, is_root,
	                                   start_cluster, slot, e, sector_buf);
	if (rc == FAT12_OK) {
		return FAT12_OK;
	}
	for (unsigned attempt = 0u; attempt < 3u; attempt++) {
		dir_entry_t observed;
		if (fat12_read_dirent_in_dir(vol, fat, fat_len, is_root,
		                             start_cluster, slot, &observed,
		                             sector_buf) != FAT12_OK) {
			continue;
		}
		const uint8_t *a = (const uint8_t *)&observed;
		const uint8_t *b = (const uint8_t *)e;
		uint32_t k = 0u;
		while (k < sizeof observed && a[k] == b[k]) k++;
		return k == sizeof observed ? FAT12_OK : rc;
	}
	return FAT12_ERR_MOVE_UNCERTAIN;
}

/* Read the '..' entry of the directory whose first data cluster is `dir_cluster`
 * (slot 1 of its first cluster -- the canonical layout fat12_mkdir writes) into
 * *out. Fails FAT12_ERR_CHAIN if the slot does not actually hold '..' (a
 * corrupt/foreign directory: never patch bytes we cannot identify, the repository contract). */
static int fat12_read_dotdot(const fat12_volume_t *vol, const void *fat,
                             uint32_t fat_len, uint16_t dir_cluster,
                             dir_entry_t *out, void *sector_buf)
{
	int rc;

	if (dir_cluster < FAT12_FIRST_DATA_CLUSTER) {
		return FAT12_ERR_CLUSTER;
	}
	rc = fat12_read_dirent_in_dir(vol, fat, fat_len, 0, dir_cluster, 1u, out,
	                              sector_buf);
	if (rc != FAT12_OK) {
		return rc;
	}
	if (out->filename[0] != 0x2Eu || out->filename[1] != 0x2Eu ||
	    out->filename[2] != 0x20u) {
		return FAT12_ERR_CHAIN;   /* slot 1 is not '..' -- corrupt directory */
	}
	return FAT12_OK;
}

/* Patch ONLY the start_cluster (0x1A) of `dir_cluster`'s '..' entry to
 * `new_parent` and write the 32-byte slot back through the same primitive WRITE
 * uses. Everything else in the entry (name/attr/size/mtime/mdate) is preserved
 * verbatim -- the fat12_set_dirent_time read-modify-write idiom. */
static int fat12_set_dotdot(const fat12_volume_t *vol, const void *fat,
                            uint32_t fat_len, uint16_t dir_cluster,
                            uint16_t new_parent, void *sector_buf)
{
	dir_entry_t dd;
	int         rc = fat12_read_dotdot(vol, fat, fat_len, dir_cluster, &dd,
	                                   sector_buf);
	if (rc != FAT12_OK) {
		return rc;
	}
	dd.start_cluster = new_parent;
	return fat12_move_write(vol, fat, fat_len, 0, dir_cluster, 1u, &dd,
	                        sector_buf);
}

/* Undo the committed steps of a failed move in reverse (initech-9vq4r).
 * `dest` and `dotdot` are set when that write landed or may have landed. The
 * destination is only ever re-marked deleted, never unlinked: it shares the
 * source's chain. Returns FAT12_OK when the volume is back to its old state,
 * FAT12_ERR_MOVE_UNCERTAIN when that cannot be confirmed. */
static int fat12_move_undo(const fat12_volume_t *vol, void *fat,
                           uint32_t fat_len, int dest, int dst_is_root,
                           uint16_t dst_dir_start, uint32_t free_slot,
                           const dir_entry_t *moved, int dotdot,
                           uint16_t moved_start, uint16_t src_dir_start,
                           int dst_grew, uint16_t dst_newc, void *sector_buf)
{
	if (dest) {
		dir_entry_t undo = *moved;
		undo.filename[0] = DIR_NAME_DELETED;
		if (fat12_move_write(vol, fat, fat_len, dst_is_root, dst_dir_start,
		                     free_slot, &undo, sector_buf) != FAT12_OK) {
			return FAT12_ERR_MOVE_UNCERTAIN;
		}
	}
	if (dotdot && fat12_set_dotdot(vol, fat, fat_len, moved_start,
	                               src_dir_start, sector_buf) != FAT12_OK) {
		return FAT12_ERR_MOVE_UNCERTAIN;
	}
	if (dst_grew) {
		fat12_shrink_dir_tail(vol, fat, fat_len, dst_dir_start, dst_newc);
	}
	return FAT12_OK;
}

/* The refusal a failed move reports once its undo is confirmed. */
static int fat12_move_refusal(int rc, int undo)
{
	if (undo != FAT12_OK) return FAT12_ERR_MOVE_UNCERTAIN;
	return rc == FAT12_ERR_MOVE_UNCERTAIN ? FAT12_ERR_WRITE : rc;
}

/* CYCLE GUARD: would moving the directory at `moved_cluster` into the directory
 * at `dst_dir_start` place it inside its own subtree? Walk the DESTINATION's
 * ancestor chain upward via each level's '..' entry until the root (start
 * cluster 0); a level equal to `moved_cluster` -- the destination itself
 * included -- means the move would orphan the whole subtree from the root.
 * COST: one 512-byte dirent read per ancestor level (directory depth), which is
 * the cheapest correct answer: FAT stores no parent pointer anywhere else. The
 * walk is anti-hang bounded by the volume's cluster count (the repository contract), so a
 * corrupt '..' ring errors instead of looping. Returns FAT12_OK when the move is
 * safe, FAT12_ERR_CYCLE when it is not, or a read/chain error. */
static int fat12_move_cycle_check(const fat12_volume_t *vol, const void *fat,
                                  uint32_t fat_len, uint16_t moved_cluster,
                                  uint16_t dst_dir_start, void *sector_buf)
{
	uint16_t cur   = dst_dir_start;
	uint32_t steps = 0u;
	uint32_t max   = vol->total_clusters + 2u;

	while (cur != 0u) {                     /* 0 == the fixed root: done */
		dir_entry_t dd;
		int         rc;

		if (cur == moved_cluster) {
			return FAT12_ERR_CYCLE;
		}
		rc = fat12_read_dotdot(vol, fat, fat_len, cur, &dd, sector_buf);
		if (rc != FAT12_OK) {
			return rc;
		}
		cur = dd.start_cluster;
		if (++steps > max) {
			return FAT12_ERR_CHAIN;   /* cyclic '..' ring -- corrupt */
		}
	}
	return FAT12_OK;
}

int fat12_move_dirent(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                      const char *src_name83, uint16_t src_dir_start,
                      const char *dst_name83, uint16_t dst_dir_start,
                      void *sector_buf, void *cluster_buf)
{
	uint8_t     src11[11];
	uint8_t     dst11[11];
	uint32_t    free_slot   = 0u;
	int         have_free   = 0;
	uint32_t    match_slot  = 0u;
	dir_entry_t match;
	dir_entry_t moved;
	int         found       = 0;
	int         rc;
	uint32_t    k;
	int         src_is_root = (src_dir_start == 0u);
	int         dst_is_root = (dst_dir_start == 0u);
	int         is_dir      = 0;
	int         dotdot_set  = 0;
	int         dst_grew    = 0;
	uint16_t    dst_newc    = 0u;
	uint16_t    moved_start = 0u;

	if (vol == NULL || src_name83 == NULL || sector_buf == NULL) {
		return FAT12_ERR_NULL;
	}
	if (vol->dev == NULL || vol->dev->write_sectors == NULL ||
	    vol->dev->read_sectors == NULL) {
		return FAT12_ERR_WRITE;
	}
	/* L002 (bead initech-uios): both ends must be LIVE directories. */
	rc = fat12_dir_guard(vol, fat, fat_len, src_dir_start, sector_buf);
	if (rc == FAT12_OK) {
		rc = fat12_dir_guard(vol, fat, fat_len, dst_dir_start, sector_buf);
	}
	if (rc != FAT12_OK) {
		return rc;
	}

	/* Parse the source name; the destination name defaults to the source's (a
	 * plain move keeps the name -- F3.1's "transplant"; a non-empty dst_name83
	 * composes the rename into the SAME operation). A malformed name on either
	 * side is the source-not-found contract fat12_rename established. */
	rc = parse_name83(src_name83, src11);
	if (rc != FAT12_OK) {
		return FAT12_ERR_NOT_FOUND;
	}
	if (dst_name83 != NULL && dst_name83[0] != '\0') {
		rc = parse_name83(dst_name83, dst11);
		if (rc != FAT12_OK) {
			return FAT12_ERR_NOT_FOUND;
		}
	} else {
		for (k = 0u; k < 11u; k++) {
			dst11[k] = src11[k];
		}
	}

	/* ---- 1. a same-directory "move" is a RENAME's job ----------------- *
	 * Reject rather than delegate, and reject FIRST: a caller that computed the
	 * wrong destination hears about THAT, not about a name that happens not to
	 * exist there (the repository contract -- the loud answer is the useful one). */
	if (src_dir_start == dst_dir_start) {
		return FAT12_ERR_SAME_DIR;
	}

	/* ---- 2. locate the SOURCE entry ---------------------------------- */
	rc = fat12_scan_dir(vol, fat, fat_len, src_is_root, src_dir_start,
	                    sector_buf, src11, &free_slot, &have_free, &match_slot,
	                    &match, &found);
	if (rc != FAT12_OK) {
		return rc;
	}
	if (!found) {
		return FAT12_ERR_NOT_FOUND;
	}
	/* The volume label is not a file and the dot entries are the directory's own
	 * structure: neither is ever transplanted (the repository contract fail loud). Directories
	 * ARE movable -- their '..' is fixed up in step 5. */
	if ((match.attribute & DIR_ATTR_VOLLABEL) != 0u ||
	    fat12_is_dot_entry(&match)) {
		return FAT12_ERR_ACCESS;
	}
	is_dir      = ((match.attribute & DIR_ATTR_DIRECTORY) != 0u);
	moved_start = match.start_cluster;
	rc = fat12_exclusive_allocation(vol,fat,fat_len,src_dir_start,match_slot,&match,sector_buf);
	if (rc != FAT12_OK) return rc;

	/* ---- 3. a directory may not move into its own subtree ------------- */
	if (is_dir) {
		if (moved_start < FAT12_FIRST_DATA_CLUSTER) {
			return FAT12_ERR_CHAIN;   /* a directory always owns a cluster */
		}
		rc = fat12_move_cycle_check(vol, fat, fat_len, moved_start,
		                            dst_dir_start, sector_buf);
		if (rc != FAT12_OK) {
			return rc;
		}
	}

	/* ---- 4. the DESTINATION name must be absent; find/claim its slot -- */
	{
		uint32_t    dmatch_slot = 0u;
		dir_entry_t dmatch;
		int         dfound      = 0;

		free_slot = 0u;
		have_free = 0;
		rc = fat12_scan_dir(vol, fat, fat_len, dst_is_root, dst_dir_start,
		                    sector_buf, dst11, &free_slot, &have_free,
		                    &dmatch_slot, &dmatch, &dfound);
		if (rc != FAT12_OK) {
			return rc;
		}
		if (dfound) {
			return FAT12_ERR_EXISTS;   /* a move never clobbers (fat12_rename) */
		}
	}
	if (!have_free) {
		/* The destination is FULL at *free_slot. The fixed ROOT cannot grow; a
		 * SUBDIR destination grows by one cluster so free_slot (the index just
		 * past the last cluster, set by fat12_scan_dir) becomes valid. REUSE
		 * free_slot verbatim -- do NOT recompute it (fat12_mkdir's rule). */
		if (dst_is_root) {
			return FAT12_ERR_DIR_FULL;
		}
		if (cluster_buf == NULL || fat == NULL) {
			return FAT12_ERR_NULL;
		}
		rc = fat12_grow_dir(vol, fat, fat_len, dst_dir_start, cluster_buf,
		                    &dst_newc);
		if (rc != FAT12_OK) {
			return rc;   /* NO_SPACE / write error -- grow already rolled back */
		}
		dst_grew = 1;
	}

	/* ---- 5. a moved DIRECTORY's '..' must name its NEW parent --------- *
	 * '..' stores the PARENT's first data cluster (the fixed root encoded as 0 --
	 * the EMPIRICAL mtools rule fat12_mkdir writes). Moving D from A to B changes
	 * D's parent, so D's own '..' MUST be repointed at B or every '..' walk out
	 * of D (DOS CHDIR, fat12_resolve_path's '..' pop, mtools) leaves the tree at
	 * the wrong place. One 32-byte read-modify-write of slot 1 of D's first
	 * cluster; the old parent is remembered so a later failure restores it. */
	if (is_dir) {
		rc = fat12_set_dotdot(vol, fat, fat_len, moved_start, dst_dir_start,
		                      sector_buf);
		if (rc != FAT12_OK) {
			return fat12_move_refusal(rc, fat12_move_undo(vol, fat, fat_len,
			    0, dst_is_root, dst_dir_start, free_slot, &match,
			    rc == FAT12_ERR_MOVE_UNCERTAIN, moved_start, src_dir_start,
			    dst_grew, dst_newc, sector_buf));
		}
		dotdot_set = 1;
	}

	/* ---- 6. write the transplanted entry into the destination slot ---- *
	 * The 32-byte entry is copied VERBATIM and only the 11-byte name field is
	 * (optionally) rewritten: start_cluster / file_size / attribute / mtime /
	 * mdate carry over bit-for-bit and NO FAT entry and NO data cluster is
	 * touched (the repository contract -- a move is metadata-only). */
	moved = match;
	for (k = 0u; k < 8u; k++) {
		moved.filename[k] = dst11[k];
	}
	for (k = 0u; k < 3u; k++) {
		moved.extension[k] = dst11[8u + k];
	}
	rc = fat12_move_write(vol, fat, fat_len, dst_is_root, dst_dir_start,
	                      free_slot, &moved, sector_buf);
	if (rc != FAT12_OK) {
		/* The entry is not on disk, or may be: the source is untouched. */
		return fat12_move_refusal(rc, fat12_move_undo(vol, fat, fat_len,
		    rc == FAT12_ERR_MOVE_UNCERTAIN, dst_is_root, dst_dir_start,
		    free_slot, &moved, dotdot_set, moved_start, src_dir_start,
		    dst_grew, dst_newc, sector_buf));
	}

	/* ---- 7. mark the SOURCE slot deleted -- the LAST failable step ---- */
	match.filename[0] = DIR_NAME_DELETED;
	rc = fat12_move_write(vol, fat, fat_len, src_is_root, src_dir_start,
	                      match_slot, &match, sector_buf);
	if (rc == FAT12_ERR_MOVE_UNCERTAIN) {
		/* The source may already be gone: removing the destination could
		 * lose the file. Keep it and let the caller rescan both. */
		return rc;
	}
	if (rc != FAT12_OK) {
		/* The source provably remains, so the destination is a duplicate on
		 * the same chain: re-mark it deleted and restore '..' and the grow. */
		return fat12_move_refusal(rc, fat12_move_undo(vol, fat, fat_len, 1,
		    dst_is_root, dst_dir_start, free_slot, &moved, dotdot_set,
		    moved_start, src_dir_start, dst_grew, dst_newc, sector_buf));
	}
	return FAT12_OK;
}

int fat12_trash_suffix_name(const fat12_volume_t *vol, const void *fat,
                            uint32_t fat_len, uint16_t dir_start,
                            void *sector_buf, const char *name83,
                            char *out_name83)
{
	uint8_t     base11[11];
	uint8_t     try11[11];
	char        cand[FAT12_NAME83_MAX];
	dir_entry_t probe;
	uint32_t    probe_slot = 0u;
	uint32_t    base_len   = 0u;
	uint32_t    n;
	uint32_t    k;
	int         rc;

	if (vol == NULL || sector_buf == NULL || name83 == NULL ||
	    out_name83 == NULL) {
		return FAT12_ERR_NULL;
	}
	rc = parse_name83(name83, base11);
	if (rc != FAT12_OK) {
		return FAT12_ERR_NOT_FOUND;
	}

	/* The canonical rendering of the requested name (upper-cased, padding
	 * trimmed) -- what the entry would read as on disk. */
	rc = fat12_name11_to_str(base11, cand);
	if (rc != FAT12_OK) {
		return rc;
	}

	rc = fat12_find_slot_in(vol, fat, fat_len, dir_start, sector_buf, cand,
	                        &probe, &probe_slot);
	if (rc == FAT12_ERR_NOT_FOUND) {
		for (k = 0u; k < FAT12_NAME83_MAX; k++) {
			out_name83[k] = cand[k];
			if (cand[k] == '\0') {
				break;
			}
		}
		return FAT12_OK;   /* the name is free: use it verbatim */
	}
	if (rc != FAT12_OK) {
		return rc;
	}

	/* Colliding: keep the extension, rebuild the base as trunc5(base) || %03u,
	 * lowest FREE counter first. (F1.4 states this RULE; its "REPORT.DBF ->
	 * REP001.DBF" illustration is trunc3 and contradicts the rule -- see the
	 * fat12.h note. The rule wins: it is 8.3-legal and keeps 5 characters.) */
	for (base_len = 0u; base_len < 8u; base_len++) {
		if (base11[base_len] == 0x20u) {
			break;
		}
	}
	if (base_len > 5u) {
		base_len = 5u;
	}

	for (n = 1u; n <= FAT12_SUFFIX_MAX; n++) {
		for (k = 0u; k < 11u; k++) {
			try11[k] = 0x20u;
		}
		for (k = 0u; k < base_len; k++) {
			try11[k] = base11[k];
		}
		try11[base_len + 0u] = (uint8_t)('0' + (n / 100u) % 10u);
		try11[base_len + 1u] = (uint8_t)('0' + (n / 10u) % 10u);
		try11[base_len + 2u] = (uint8_t)('0' + n % 10u);
		for (k = 0u; k < 3u; k++) {
			try11[8u + k] = base11[8u + k];
		}
		rc = fat12_name11_to_str(try11, cand);
		if (rc != FAT12_OK) {
			return rc;
		}
		rc = fat12_find_slot_in(vol, fat, fat_len, dir_start, sector_buf, cand,
		                        &probe, &probe_slot);
		if (rc == FAT12_ERR_NOT_FOUND) {
			for (k = 0u; k < FAT12_NAME83_MAX; k++) {
				out_name83[k] = cand[k];
				if (cand[k] == '\0') {
					break;
				}
			}
			return FAT12_OK;
		}
		if (rc != FAT12_OK) {
			return rc;
		}
	}
	return FAT12_ERR_EXISTS;   /* all 999 counters taken in this directory */
}

/* ======================================================================== *
 * FAT12 subdirectory CREATE / REMOVE -- WRITE side (beads initech-u6wa)
 *
 * Ref (the repository contract): the EMPIRICAL mtools 4.0.43 '.'/'..' layout (mmd-minted, triple-
 *   confirmed in the differential oracle kernel/tests/test_fat12_mkdir.c
 *   -- NOT inferred): '.' name {0x2E,0x20*10} attr 0x10 start=OWN cluster size 0;
 *   '..' name {0x2E,0x2E,0x20*9} attr 0x10 start=PARENT (ROOT encoded as 0, NOT
 *   self, NOT 1) size 0; slot[2]=0x00 end-of-dir; the new dir's FAT entry = 0xFFF
 *   (EOC). This matches the reader's start_cluster==0 => root normalization
 *   (fat12_resolve_path / fat12_dir), so reader + writer are consistent.
 *   docs/research/fat12-ground-truth.md Sec 4 (dir entry / '.'/'..'); ADR-0003
 *   DEC-07; kernel/include/dos_structs.h (DIR_ATTR_DIRECTORY); DOS 3.3 PRM AH=39h/3Ah.
 * ======================================================================== */

/* Build one of the canonical dotdir entries in `de`: `dots` == 1 for '.' (one
 * leading 0x2E) or 2 for '..' (two leading 0x2E); the remainder of the 11-byte
 * 8.3 field is space-padded; attr DIR; start_cluster = `start`; size 0; the
 * date/time fields are the FIXED deterministic constant (the repository contract). */
static void fat12_make_dotdir(dir_entry_t *de, int dots, uint16_t start)
{
	uint32_t k;
	for (k = 0u; k < sizeof(*de); k++) {
		((uint8_t *)de)[k] = 0u;
	}
	de->filename[0] = 0x2Eu;                 /* '.' */
	if (dots == 2) {
		de->filename[1] = 0x2Eu;         /* '..' second dot */
	}
	for (k = (dots == 2) ? 2u : 1u; k < 8u; k++) {
		de->filename[k] = 0x20u;         /* space-pad the name field */
	}
	for (k = 0u; k < 3u; k++) {
		de->extension[k] = 0x20u;        /* space-pad the extension field */
	}
	de->attribute     = DIR_ATTR_DIRECTORY;
	de->mtime         = FAT12_FIXED_MTIME;   /* deterministic (the repository contract) */
	de->mdate         = FAT12_FIXED_MDATE;
	de->start_cluster = start;
	de->file_size     = 0u;
}

static int fat12_mkdir_inner(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                const char *name83, uint16_t parent_dir_start, void *sector_buf,
                void *cluster_buf, uint16_t mtime, uint16_t mdate)
{
	uint8_t     want11[11];
	uint32_t    free_slot = 0u;
	int         have_free = 0;
	uint32_t    match_slot = 0u;
	dir_entry_t match;
	int         found = 0;
	int         rc;
	uint16_t    newc;
	uint32_t    lba;
	uint8_t    *cb;
	uint32_t    k;
	dir_entry_t de;
	int         is_root          = (parent_dir_start == 0u);
	int         parent_grew      = 0;
	uint16_t    parent_newc      = 0u;

	if (vol == NULL || name83 == NULL || sector_buf == NULL) {
		return FAT12_ERR_NULL;
	}
	if (vol->dev == NULL || vol->dev->write_sectors == NULL ||
	    vol->dev->read_sectors == NULL) {
		return FAT12_ERR_WRITE;
	}
	/* L002 (bead initech-uios): a stale / recycled directory cluster never
	 * authorises a write (fat12_dir_live). */
	rc = fat12_dir_guard(vol, fat, fat_len, parent_dir_start, sector_buf);
	if (rc != FAT12_OK) {
		return rc;
	}
	/* Parent may be the fixed root (parent_dir_start == 0) OR a subdirectory
	 * cluster (a non-zero first data cluster), beads initech-m0bp -- the nested
	 * MD '\SUB\NEWDIR' path. The parent-aware Layer-1 infra (fat12_scan_dir /
	 * fat12_write_dirent_in_dir / fat12_grow_dir, landed in initech-zs24) lets
	 * the duplicate-name scan, the own-entry write-back, and the parent-full
	 * GROW all walk the parent's cluster chain instead of the fixed root region;
	 * the root path (is_root) stays byte-identical. */

	rc = parse_name83(name83, want11);
	if (rc != FAT12_OK) {
		return rc;
	}

	/* Reject a duplicate name in the parent. DOS MKDIR of an existing name is an
	 * error (the backend maps FAT12_ERR_EXISTS to 0x0005). For a SUBDIR parent
	 * fat12_scan_dir walks the parent's cluster chain; for the root it is the
	 * fixed-region scan (byte-identical to the historical fat12_scan_root). */
	{
		int scan_is_root = is_root;
		rc = fat12_scan_dir(vol, fat, fat_len, scan_is_root, parent_dir_start,
		                    sector_buf, want11, &free_slot, &have_free,
		                    &match_slot, &match, &found);
	}
	if (rc != FAT12_OK) {
		return rc;
	}
	if (found) {
		return FAT12_ERR_EXISTS;
	}
	if (!have_free) {
		/* The parent is FULL at *free_slot. The fixed ROOT cannot grow ->
		 * dir-full. A SUBDIR parent GROWS by one cluster so the free_slot index
		 * (the first slot of the appended cluster, set by fat12_scan_dir as the
		 * index just past the last cluster) becomes valid (beads initech-m0bp,
		 * mirroring fat12_create's full-subdir path). REUSE free_slot verbatim --
		 * do NOT recompute it (a classic off-by-one). */
		if (is_root) {
			return FAT12_ERR_DIR_FULL;   /* root dir full */
		}
		if (cluster_buf == NULL || fat == NULL) {
			return FAT12_ERR_NULL;
		}
		rc = fat12_grow_dir(vol, fat, fat_len, parent_dir_start,
		                    cluster_buf, &parent_newc);
		if (rc != FAT12_OK) {
			return rc;   /* NO_SPACE / write error -- grow already rolled back */
		}
		parent_grew = 1;
	}

	/* Claim a free data cluster for the new directory and mark it EOC. If the
	 * parent GREW above (parent_grew) and we now fail to claim/commit the new
	 * dir's own cluster, the freshly-appended parent cluster must be rolled back
	 * -- otherwise it orphans, zero-filled and unreclaimable (this FS only
	 * shrinks a dir via fat12_shrink_dir_tail), while MKDIR reports failure: a
	 * broken write atomicity (the repository contract/the repository contract; beads initech-m0bp rollback fix,
	 * adversarial finding). The discipline mirrors fat12_create's no-space
	 * rollback: a claimed-but-unused cluster goes back to FREE (+ flush), and a
	 * grow is undone with its exact inverse fat12_shrink_dir_tail. */
	newc = fat12_find_free(vol, fat, fat_len, FAT12_FIRST_DATA_CLUSTER);
	if (newc == 0u) {
		/* No free cluster for the new dir's OWN cluster. newc==0 means NOTHING
		 * was claimed for it, so roll back ONLY the parent grow (the one
		 * cluster the grow consumed -- here, the volume's last free cluster). */
		if (parent_grew) {
			fat12_shrink_dir_tail(vol, fat, fat_len, parent_dir_start,
			                      parent_newc);
		}
		return FAT12_ERR_NO_SPACE;   /* full volume */
	}
	rc = fat12_set_entry(fat, fat_len, newc, FAT12_EOC_VALUE);
	if (rc != FAT12_OK) {
		/* newc WAS claimed (in-memory only) -- return it to FREE, then undo the
		 * parent grow, mirroring fat12_create's claimed-but-unused free. (Not
		 * reachable without a write-fail seam; tracked by beads initech-lpf3.) */
		(void)fat12_set_entry(fat, fat_len, newc, FAT12_FREE);
		if (parent_grew) {
			fat12_shrink_dir_tail(vol, fat, fat_len, parent_dir_start,
			                      parent_newc);
		}
		return rc;
	}
	rc = fat12_flush_fats(vol, fat, fat_len);
	if (rc != FAT12_OK) {
		/* The FAT commit failed with newc marked EOC in memory (the parent-grow
		 * link was already flushed inside fat12_grow_dir). Mirror fat12_create's
		 * flush-fail discipline -- but here the parent grow is committed on disk,
		 * so we additionally roll it back: return newc to FREE in memory and run
		 * fat12_shrink_dir_tail, which restores the parent tail to EOC, frees the
		 * appended cluster, and re-flushes both FAT copies (best-effort: if the
		 * device write is hard-down the rollback flush also fails, but the
		 * in-memory FAT is left consistent and no cluster is leaked logically).
		 * Reached + pinned by the fault-injection oracle scenario [C], beads
		 * initech-lpf3 (arm the post-grow EOC flush to fault). */
		(void)fat12_set_entry(fat, fat_len, newc, FAT12_FREE);
		g_undo++;
		if (parent_grew) {
			fat12_shrink_dir_tail(vol, fat, fat_len, parent_dir_start,
			                      parent_newc);
		}
		g_undo--;
		return rc;
	}

	/* Zero-fill the new cluster's data sectors, then lay '.' at offset 0 and
	 * '..' at offset 32 (slot[2] stays 0x00 = end-of-directory). The '..' start
	 * cluster is the PARENT verbatim: the fixed root is encoded as 0 (the
	 * EMPIRICAL mtools rule; matches the reader's 0 => root normalization), and a
	 * SUBDIR parent is its real non-zero first data cluster (beads initech-m0bp;
	 * fat12_make_dotdir writes parent_dir_start unchanged either way). */
	cb = (uint8_t *)sector_buf;
	for (k = 0u; k < BLOCKDEV_SECTOR_SIZE; k++) cb[k] = 0u;
	fat12_make_dotdir(&de, 1, newc);             /* '.'  -> own cluster */
	de.mtime = mtime; de.mdate = mdate;
	for (k = 0u; k < 32u; k++) {
		cb[k] = ((const uint8_t *)&de)[k];
	}
	fat12_make_dotdir(&de, 2, parent_dir_start); /* '..' -> parent (root=0) */
	de.mtime = mtime; de.mdate = mdate;
	for (k = 0u; k < 32u; k++) {
		cb[32u + k] = ((const uint8_t *)&de)[k];
	}

	lba = cluster_lba(vol, newc);
	/* Write the dot sector first, then clear all remaining sectors. */
	rc = fat12_write_sectors(vol, lba, 1u, cb) ? FAT12_ERR_WRITE : FAT12_OK;
	for (k = 0u; k < BLOCKDEV_SECTOR_SIZE; k++) cb[k] = 0u;
	for (k = 1u; rc == FAT12_OK && k < vol->bpb.sectors_per_cluster; k++)
		if (fat12_write_sectors(vol, lba + k, 1u, cb)) rc = FAT12_ERR_WRITE;
	if (rc != FAT12_OK) {
		/* Roll back the allocation so a write failure leaves no orphan cluster
		 * (the repository contract). If the parent GREW for this MKDIR, also detach + free the
		 * freshly-appended parent cluster so it does not leak (the repository contract). */
		(void)fat12_set_entry(fat, fat_len, newc, FAT12_FREE);
		g_undo++;
		(void)fat12_flush_fats(vol, fat, fat_len);
		if (parent_grew) {
			fat12_shrink_dir_tail(vol, fat, fat_len, parent_dir_start,
			                      parent_newc);
		}
		g_undo--;
		return FAT12_ERR_WRITE;
	}

	/* Write the new directory's own entry into the PARENT free slot. For a
	 * SUBDIR parent the slot is cluster-chain-addressed down parent_dir_start
	 * (fat12_write_dirent_in_dir); for the root it is the fixed-region slot
	 * (is_root, byte-identical to the historical fat12_write_dirent). */
	for (k = 0u; k < sizeof(de); k++) {
		((uint8_t *)&de)[k] = 0u;
	}
	for (k = 0u; k < 8u; k++) {
		de.filename[k] = want11[k];
	}
	for (k = 0u; k < 3u; k++) {
		de.extension[k] = want11[8u + k];
	}
	de.attribute     = DIR_ATTR_DIRECTORY;
	de.mtime         = mtime;
	de.mdate         = mdate;
	de.start_cluster = newc;
	de.file_size     = 0u;

	rc = fat12_write_dirent_in_dir(vol, fat, fat_len, is_root, parent_dir_start,
	                               free_slot, &de, sector_buf);
	if (rc != FAT12_OK) {
		/* The parent entry failed to land (the LAST failable step). Roll back
		 * the new dir's data cluster AND, if the parent grew for this MKDIR, the
		 * freshly-appended parent cluster -- otherwise both leak (the repository contract/the repository contract;
		 * matches fat12_write_file's partial-allocation rollback discipline). */
		(void)fat12_set_entry(fat, fat_len, newc, FAT12_FREE);
		g_undo++;
		(void)fat12_flush_fats(vol, fat, fat_len);
		if (parent_grew) {
			fat12_shrink_dir_tail(vol, fat, fat_len, parent_dir_start,
			                      parent_newc);
		}
		g_undo--;
		return rc;
	}
	return FAT12_OK;
}

/* initech-rxh8o: restore both FAT copies even when the parent did not grow.
 * Snapshot before any parent growth, and preserve the reusable slot too:
 * a failed final write may already have published the child directory. */
int fat12_mkdir_timed(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                const char *name83, uint16_t parent, void *sector_buf,
                void *cluster_buf, uint16_t mtime, uint16_t mdate)
{
	static uint8_t before[FAT12_WHOLE_FAT_MAX];
	uint8_t want11[11];
	uint32_t bytes, i, free_slot = 0u, match_slot = 0u;
	int have_free = 0, found = 0, rc, restore_fat, restore_dir = FAT12_OK;
	dir_entry_t match, old;
	if (!vol || !fat || !name83 || !sector_buf) return FAT12_ERR_NULL;
	if (!vol->dev || !vol->dev->read_sectors || !vol->dev->write_sectors)
		return FAT12_ERR_WRITE;
	if (vol->fat_type != FAT_TYPE_FAT12) return FAT12_ERR_UNSUPPORTED;
	bytes = (uint32_t)vol->bpb.sectors_per_fat * vol->bpb.bytes_per_sector;
	if (bytes > sizeof before || fat_len < bytes) return FAT12_ERR_BUFFER;
	rc = fat12_dir_guard(vol, fat, fat_len, parent, sector_buf);
	if (rc != FAT12_OK) return rc;
	rc = parse_name83(name83, want11);
	if (rc != FAT12_OK) return rc;
	rc = fat12_scan_dir(vol, fat, fat_len, parent == 0u, parent, sector_buf,
	                    want11, &free_slot, &have_free, &match_slot, &match, &found);
	if (rc != FAT12_OK) return rc;
	if (found || (!have_free && parent == 0u))
		return fat12_mkdir_inner(vol, fat, fat_len, name83, parent, sector_buf, cluster_buf, mtime, mdate);
	if (have_free) {
		rc = fat12_read_dirent_in_dir(vol, fat, fat_len, parent == 0u, parent,
		                              free_slot, &old, sector_buf);
		if (rc != FAT12_OK) return rc;
	}
	for (i = 0u; i < bytes; i++) before[i] = ((uint8_t *)fat)[i];
	rc = fat12_mkdir_inner(vol, fat, fat_len, name83, parent, sector_buf, cluster_buf, mtime, mdate);
	if (rc == FAT12_OK) return rc;
	for (i = 0u; i < bytes; i++) ((uint8_t *)fat)[i] = before[i];
	restore_fat = fat12_restore_fats(vol, fat, fat_len);
	if (have_free)
		restore_dir = fat12_restore_dirent(vol, fat, fat_len, parent, free_slot, &old, sector_buf);
	return fat12_undo_result(vol, rc, restore_fat, restore_dir);
}

int fat12_mkdir(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                const char *name83, uint16_t parent, void *sector_buf,
                void *cluster_buf)
{
	return fat12_mkdir_timed(vol, fat, fat_len, name83, parent, sector_buf,
	                         cluster_buf, FAT12_FIXED_MTIME, FAT12_FIXED_MDATE);
}

/* Empty-check callback: count any surviving entry that is NOT '.' or '..'. A
 * non-zero return stops the enumeration early (the dir is provably non-empty).
 * fat12_read_dir already skips free/deleted/LFN slots, so every entry handed
 * here is a real 8.3 name. (Compiled out under the m4 mutant, which omits the
 * empty-check entirely -- so the callback would be unused; the repository contract.) */
static int fat12_rmdir_empty_cb(const dir_entry_t *e, void *user)
{
	int *nonempty = (int *)user;
	if (e->filename[0] == 0x2Eu &&
	    (e->filename[1] == 0x20u ||
	     (e->filename[1] == 0x2Eu && e->filename[2] == 0x20u))) {
		return 0;   /* '.' or '..' -- expected; keep scanning */
	}
	*nonempty = 1;
	return 1;           /* a real child entry -- stop, the dir is non-empty */
}

int fat12_rmdir(const fat12_volume_t *vol, void *fat, uint32_t fat_len,
                const char *name83, uint16_t parent_dir_start, void *sector_buf)
{
	uint8_t     want11[11];
	uint32_t    free_slot = 0u;
	int         have_free = 0;
	uint32_t    match_slot = 0u;
	dir_entry_t match;
	int         found = 0;
	int         rc;
	int         nonempty = 0;
	fat12_dir_t target;
	int         is_root  = (parent_dir_start == 0u);

	if (vol == NULL || name83 == NULL || sector_buf == NULL) {
		return FAT12_ERR_NULL;
	}
	if (vol->dev == NULL || vol->dev->write_sectors == NULL ||
	    vol->dev->read_sectors == NULL) {
		return FAT12_ERR_WRITE;
	}
	/* L002 (bead initech-uios): a stale / recycled directory cluster never
	 * authorises a write (fat12_dir_live). */
	rc = fat12_dir_guard(vol, fat, fat_len, parent_dir_start, sector_buf);
	if (rc != FAT12_OK) {
		return rc;
	}
	/* Parent may be the fixed root (parent_dir_start == 0) OR a subdirectory
	 * cluster (beads initech-m0bp -- nested RD '\SUB\NEWDIR'). The parent scan +
	 * the deleted-mark write-back walk the parent's cluster chain via the
	 * parent-aware Layer-1 infra (fat12_scan_dir / fat12_write_dirent_in_dir);
	 * the empty-check below already enumerates the TARGET's chain (subdir-
	 * capable). No GROW here -- removing an entry never extends the parent (keep
	 * mkdir/rmdir asymmetric). */

	rc = parse_name83(name83, want11);
	if (rc != FAT12_OK) {
		return FAT12_ERR_NOT_FOUND;
	}
	rc = fat12_scan_dir(vol, fat, fat_len, is_root, parent_dir_start, sector_buf,
	                    want11, &free_slot, &have_free, &match_slot, &match,
	                    &found);
	if (rc != FAT12_OK) {
		return rc;
	}
	if (!found) {
		return FAT12_ERR_NOT_FOUND;
	}
	/* RMDIR of a non-directory is path-not-found (DOS contract). */
	if ((match.attribute & DIR_ATTR_DIRECTORY) == 0u) {
		return FAT12_ERR_NOT_FOUND;
	}

	/* VERIFY-EMPTY: enumerate the target's own cluster; only '.'/'..' may
	 * survive. Any other entry -> non-empty (the backend maps to 0x0005). */
	target.is_root = 0;
	target.start_cluster = match.start_cluster;
	rc = fat12_read_dir(vol, &target, sector_buf, fat, fat_len,
	                    fat12_rmdir_empty_cb, &nonempty);
	if (rc != FAT12_OK && rc != 1) {
		/* fat12_read_dir returns the callback's non-zero (1) on an early stop;
		 * any other non-OK is a real read/chain error (fail loud). */
		return rc;
	}
	if (nonempty) {
		return FAT12_ERR_NOT_EMPTY;
	}

	/* Mark the parent's dir entry deleted (filename[0] = 0xE5). For a SUBDIR
	 * parent the slot is cluster-chain-addressed down parent_dir_start
	 * (fat12_write_dirent_in_dir); for the root it is the fixed-region slot
	 * (is_root, byte-identical to the historical fat12_write_dirent). */
	{
		dir_entry_t deleted = match;
		deleted.filename[0] = DIR_NAME_DELETED;
		return fat12_remove_allocation(vol, fat, fat_len, parent_dir_start,
		                                match_slot, &match, &deleted, sector_buf);
	}
}

/* ======================================================================== *
 * FAT12 subdirectory / path traversal -- READ side (beads initech-ti8)
 *
 * Ref (the repository contract): docs/research/fat12-ground-truth.md Sec 3 (cluster chain decode,
 *   EOC >= 0xFF8) + Sec 4 (dir entry / sentinels: 0x00 STOP, 0xE5 SKIP, attr
 *   0x0F LFN SKIP); ADR-0003 DEC-07 (root dir is a FIXED region, subdirs are
 *   cluster chains). The subdir walk MIRRORS fat12_read_partial's incremental
 *   chain step (one fat12_next_cluster at a time, gated through
 *   fat12_cluster_in_range, anti-hang bounded by total_clusters+2). A subdir is
 *   NOT bounded by root_entry_count -- it ends only at the 0x00 sentinel or EOC.
 * ======================================================================== */

int fat12_read_dir(const fat12_volume_t *vol, const fat12_dir_t *dir,
                   void *sector_buf, const void *fat, uint32_t fat_len,
                   fat12_dirent_cb cb, void *user)
{
	uint16_t cur;
	uint32_t steps;
	uint32_t max_steps;

	if (vol == NULL || dir == NULL || sector_buf == NULL || cb == NULL ||
	    vol->dev == NULL || vol->dev->read_sectors == NULL) {
		return FAT12_ERR_NULL;
	}

	/* The fixed root directory: delegate VERBATIM so the root path stays
	 * byte-identical to the existing reader (callers/oracles stay green). */
	if (dir->is_root) {
		return fat12_read_root_dir(vol, sector_buf, cb, user);
	}

	/* A subdirectory: the cluster-chain walk needs the FAT buffer to decode
	 * links (fail loud, the repository contract). */
	if (fat == NULL) {
		return FAT12_ERR_NULL;
	}

	cur       = dir->start_cluster;
	steps     = 0u;
	/* Anti-hang bound (the repository contract): a valid chain visits at most total_clusters
	 * distinct data clusters; +2 covers the reserved 0/1 slack. A cyclic/corrupt
	 * chain trips this and errors instead of looping forever. */
	max_steps = vol->total_clusters + 2u;

	for (;;) {
		uint32_t       lba;
		uint32_t       s;
		const uint8_t *secbase;
		uint16_t       next;
		int            rc;

		/* Gate EVERY cluster through the range check BEFORE the LBA math: a
		 * free/bad/out-of-range link is corruption (the repository contract / bcg.3). This also
		 * guards BPB_CLUSTER_LBA against an underflowing cluster < 2. */
		if (chain_link_unusable(vol, cur)) {
			return FAT12_ERR_CHAIN;
		}

		/* IBM DOS 3.30 TR p5-8: read every sector in this cluster, reusing
		 * the caller's single-sector scratch buffer. */
		lba = cluster_lba(vol, cur);
		for (s = 0u; s < vol->bpb.sectors_per_cluster; s++) {
			uint32_t i;

			if (directory_read_sectors(vol, lba + s, 1u,
			                           sector_buf) != 0) {
				return FAT12_ERR_READ;
			}
			secbase = (const uint8_t *)sector_buf;

			/* Same per-32-byte-entry inner loop + sentinels as the root reader:
			 * 0x00 => STOP (end of directory), 0xE5 => skip (deleted), attr 0x0F
			 * => skip (LFN); else visit. A non-zero cb return stops early and is
			 * propagated verbatim. A subdir is NOT bounded by root_entry_count. */
			for (i = 0u; i < FAT12_DIRENTS_PER_SECTOR; i++) {
				const dir_entry_t *e = (const dir_entry_t *)(secbase + i * 32u);
				uint8_t            first = e->filename[0];

				if (first == DIR_NAME_FREE) {
					return FAT12_OK; /* end of directory: no entries follow */
				}
				if (first == DIR_NAME_DELETED) {
					continue;
				}
				if (e->attribute == FAT12_ATTR_LFN) {
					continue;
				}
				{
					int r = cb(e, user);
					if (r != 0) {
						return r;
					}
				}
			}
		}

		/* Advance one step down the chain. */
		rc = fat12_next_cluster(vol, fat, fat_len, cur, &next);
		if (rc != FAT12_OK) {
			return rc;
		}
		if (chain_is_eoc(vol, next)) {
			return FAT12_OK; /* chain ended at EOC with no 0x00 sentinel */
		}
		cur = next;
		if (++steps > max_steps) {
			return FAT12_ERR_CHAIN; /* cyclic / corrupt */
		}
	}
}

/* Exact 11-byte 8.3 compare of a dir entry against a parsed want11 (the same
 * raw-byte match scan_root uses -- byte-exact with the stored on-disk name). */
static int dirent_name_eq(const dir_entry_t *e, const uint8_t want11[11])
{
	const uint8_t *raw = (const uint8_t *)e;
	uint32_t       k;
	for (k = 0u; k < 11u; k++) {
		if (raw[k] != want11[k]) {
			return 0;
		}
	}
	return 1;
}

/* fat12_resolve_path component-finder context: the parsed 11-byte target name,
 * the slot the match is copied into, and a found flag. */
typedef struct fat12_comp_ctx {
	const uint8_t *want11;     /* parsed 8.3 name to match (raw 11 bytes) */
	dir_entry_t   *out_entry;  /* destination for the matched entry       */
	int            found;      /* 0 until a match is copied               */
} fat12_comp_ctx_t;

/* fat12_read_dir visitor: on an exact 11-byte 8.3 match, copy the entry and
 * request an early stop (return 1). */
static int fat12_comp_cb(const dir_entry_t *e, void *user)
{
	fat12_comp_ctx_t *ctx = (fat12_comp_ctx_t *)user;
	if (dirent_name_eq(e, ctx->want11)) {
		uint32_t       k;
		const uint8_t *src = (const uint8_t *)e;
		uint8_t       *dst = (uint8_t *)ctx->out_entry;
		for (k = 0u; k < sizeof(dir_entry_t); k++) {
			dst[k] = src[k];
		}
		ctx->found = 1;
		return 1; /* stop enumeration */
	}
	return 0;
}

/* Find a single component (parsed want11) in directory `dir`; copy the matched
 * entry to *out_entry. Returns FAT12_OK on a match, FAT12_ERR_NOT_FOUND if no
 * entry matches, or a read/chain error propagated. */
static int fat12_find_in_dir(const fat12_volume_t *vol, const fat12_dir_t *dir,
                             void *sector_buf, const void *fat, uint32_t fat_len,
                             const uint8_t want11[11], dir_entry_t *out_entry)
{
	fat12_comp_ctx_t ctx;
	int              rc;

	ctx.want11    = want11;
	ctx.out_entry = out_entry;
	ctx.found     = 0;

	rc = fat12_read_dir(vol, dir, sector_buf, fat, fat_len, fat12_comp_cb, &ctx);
	if (rc < 0) {
		return rc; /* propagate FAT12_ERR_READ / _CHAIN / _NULL */
	}
	if (!ctx.found) {
		return FAT12_ERR_NOT_FOUND;
	}
	return FAT12_OK;
}

/* Copy one '\\'-delimited component starting at *p into `comp` (NUL-terminated,
 * capacity cap). Advances *p past the component and any single trailing '\\'.
 * Returns the component length (0 for an empty component, e.g. a leading or
 * doubled backslash). */
static uint32_t path_next_component(const char **p, char *comp, uint32_t cap)
{
	const char *s = *p;
	uint32_t    n = 0u;

	while (*s != '\0' && *s != '\\') {
		if (n + 1u < cap) {
			comp[n] = *s;
		}
		n++;
		s++;
	}
	if (*s == '\\') {
		s++; /* consume the separator */
	}
	*p = s;
	comp[(n < cap) ? n : (cap - 1u)] = '\0';
	return n;
}

/* Synthesize a directory marker dir_entry_t for a directory cursor: used when a
 * path resolves to a directory itself (empty path / trailing '\\'). Carries the
 * DIR_ATTR_DIRECTORY attribute + the cursor's start_cluster (0 for the root). */
static void synth_dir_entry(const fat12_dir_t *dir, dir_entry_t *out)
{
	uint32_t k;
	uint8_t *raw = (uint8_t *)out;
	for (k = 0u; k < sizeof(dir_entry_t); k++) {
		raw[k] = 0u;
	}
	out->attribute     = DIR_ATTR_DIRECTORY;
	out->start_cluster = dir->is_root ? 0u : dir->start_cluster;
}

int fat12_resolve_path(const fat12_volume_t *vol, void *sector_buf,
                       const void *fat, uint32_t fat_len, const char *path,
                       fat12_dir_t *out_dir, dir_entry_t *out_entry)
{
	/* The thin start_dir_cluster==0 wrapper: descent from the root, byte-
	 * identical to the historical behavior (beads initech-u6wa). */
	return fat12_resolve_path_from(vol, sector_buf, fat, fat_len, path, 0u,
	                               out_dir, out_entry);
}

int fat12_resolve_path_from(const fat12_volume_t *vol, void *sector_buf,
                            const void *fat, uint32_t fat_len, const char *path,
                            uint16_t start_dir_cluster,
                            fat12_dir_t *out_dir, dir_entry_t *out_entry)
{
	fat12_dir_t cur;
	const char *p;
	char        comp[64];
	uint32_t    comp_len;

	if (vol == NULL || sector_buf == NULL || path == NULL ||
	    out_dir == NULL || out_entry == NULL) {
		return FAT12_ERR_NULL;
	}

	p = path;

	/* Strip a leading drive prefix: any single letter followed by ':'. */
	if (p[0] != '\0' && p[1] == ':' &&
	    ((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z'))) {
		p += 2;
	}

	/* Seed the cursor from `start_dir_cluster`. start_cluster==0 means "the
	 * root" everywhere, normalized BEFORE any cluster-LBA math so cluster 0
	 * never reaches BPB_CLUSTER_LBA (the repository contract). For start_dir_cluster==0 this is
	 * exactly the old root seed (the wrapper's invariant -- root behavior is
	 * byte-identical). */
	cur.is_root       = (start_dir_cluster == 0u) ? 1 : 0;
	cur.start_cluster = start_dir_cluster;

	/* Walk components. The cursor `cur` is the directory we are currently IN;
	 * the LAST non-empty component resolves into *out_entry with *out_dir = the
	 * directory that contains it. */
	for (;;) {
		dir_entry_t ent;
		int         rc;
		uint8_t     want11[11];
		const char *probe;

		comp_len = path_next_component(&p, comp, (uint32_t)sizeof(comp));

		/* An empty component (leading/doubled/trailing '\\', or end-of-path):
		 * if nothing remains, the path resolved to the directory `cur` itself
		 * (empty path or trailing '\\'); otherwise skip the empty component. */
		if (comp_len == 0u) {
			if (*p == '\0') {
				/* Resolve to the directory itself: synthesize a dir marker. */
				*out_dir = cur;
				synth_dir_entry(&cur, out_entry);
				return FAT12_OK;
			}
			continue; /* doubled backslash -- skip the empty component */
		}

		/* '.' is a no-op (stay in `cur`); '..' pops to the parent. We cannot
		 * read a true parent pointer without descending into `cur`, so resolve
		 * '..' by reading the '..' entry of `cur` (which stores the parent's
		 * start_cluster; 0 => the root). The root's '..' stays the root. */
		if (comp[0] == '.' && comp[1] == '\0') {
			/* identity: leave `cur` unchanged */
		} else if (comp[0] == '.' && comp[1] == '.' && comp[2] == '\0') {
			if (cur.is_root) {
				/* '..' from the root is the root (DOS clamps at the root). */
			} else {
				static const uint8_t dotdot11[11] =
					{ '.', '.', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ' };
				rc = fat12_find_in_dir(vol, &cur, sector_buf, fat, fat_len,
				                       dotdot11, &ent);
				if (rc != FAT12_OK) {
					return rc;
				}
				cur.start_cluster = ent.start_cluster;
				/* NORMALIZE start_cluster==0 => the root BEFORE any cluster
				 * math (BPB_CLUSTER_LBA underflows on cluster 0). */
				cur.is_root = (ent.start_cluster == 0u) ? 1 : 0;
			}
		} else {
			/* A real component. Parse + match it (raw 11-byte compare). */
			rc = parse_name83(comp, want11);
			if (rc != FAT12_OK) {
				return FAT12_ERR_NOT_FOUND; /* malformed (embedded ':' etc.) */
			}
			rc = fat12_find_in_dir(vol, &cur, sector_buf, fat, fat_len,
			                       want11, &ent);
			if (rc != FAT12_OK) {
				return rc;
			}

			/* Is this the FINAL component? Peek: if nothing meaningful remains,
			 * this is the final one and resolves into *out_entry. */
			probe = p;
			while (*probe == '\\') {
				probe++; /* tolerate a trailing '\\' after the final component */
			}
			if (*probe == '\0') {
				*out_dir   = cur; /* the directory that CONTAINS the entry */
				*out_entry = ent;
				return FAT12_OK;
			}

			/* NON-final: it MUST be a directory to descend into it. */
			if ((ent.attribute & DIR_ATTR_DIRECTORY) == 0) {
				return FAT12_ERR_NOT_FOUND;
			}
			cur.start_cluster = ent.start_cluster;
			/* NORMALIZE start_cluster==0 => the root BEFORE any cluster math. */
			cur.is_root = (ent.start_cluster == 0u) ? 1 : 0;
		}

		/* If the path ends here (only trailing '\\' or nothing left), the cursor
		 * IS the resolved directory. */
		{
			const char *probe2 = p;
			while (*probe2 == '\\') {
				probe2++;
			}
			if (*probe2 == '\0') {
				*out_dir = cur;
				synth_dir_entry(&cur, out_entry);
				return FAT12_OK;
			}
		}
	}
}
