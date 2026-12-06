/*
 * os/initechdos/ata.h -- minimal ATA PIO LBA28 sector read backend (INITECHDOS).
 *
 * THE ARTIFACT (CLAUDE.md, The constitution): shipped InitechDOS kernel code, freestanding
 * (only <stdint.h>). This is the REAL-HARDWARE sector backend that satisfies
 * the blockdev_t read contract (os/initechdos/blockdev.h) on the primary ATA
 * channel. test-ata scripts the I/O ports through a factory-only seam;
 * test-fs/test-block-device-emu exercise the real instructions under QEMU.
 *
 * Ref (The constitution): ATA/ATAPI-6 spec, READ SECTORS (0x20) PIO protocol; standard
 *   primary-channel port map 0x1F0..0x1F7 + control 0x3F6; the drive/head
 *   register bit 4 (master/slave) and bit 6 (LBA). PRD Sec 6.1;
 *   docs/research/fs-mount-sft-ground-truth.md Sec 1.3, Sec 2.
 *
 * ASCII-clean (The constitution). No timestamps / host paths (The constitution).
 */
#ifndef INITECH_INITECHDOS_ATA_H
#define INITECH_INITECHDOS_ATA_H

#include <stdint.h>

#include "blockdev.h"

/* Standard ATA channel I/O port bases (ATA/ATAPI-6 Table 8). */
#define ATA_IO_BASE_PRIMARY   0x1F0u /* primary channel command-block base   */
#define ATA_IO_BASE_SECONDARY 0x170u /* secondary channel command-block base */

/* Device-control / alternate-status register, one per channel. The 400 ns
 * settle delay reads altstatus here (reading it has no side effects, unlike
 * reading the primary status register which clears a pending IRQ). */
#define ATA_CTRL_PRIMARY      0x3F6u
#define ATA_CTRL_SECONDARY    0x376u

/* Drive/head register selection bytes: bit 6 = LBA, bit 5 = always 1,
 * bit 4 = drive (0 = master, 1 = slave); low nibble carries LBA bits 24..27
 * at command time. (ATA/ATAPI-6; brief Sec 1.3.) */
#define ATA_DRIVE_MASTER_LBA  0xE0u  /* LBA, master (bit 4 = 0) */
#define ATA_DRIVE_SLAVE_LBA   0xF0u  /* LBA, slave  (bit 4 = 1) */

/* Fail-loud error codes (CLAUDE.md, The constitution). All negative; 0 == success. These
 * are returned by ata_read_sectors so a caller (fat12_mount) surfaces the
 * exact failure rather than spinning forever (brief Sec 2.3). */
enum {
	ATA_ERR_ARG       = -1, /* NULL buffer / zero or oversized count / bad lba */
	ATA_ERR_NO_DRIVE  = -2, /* STATUS == 0xFF: floating bus, no device present */
	ATA_ERR_TIMEOUT   = -3, /* BSY never cleared / DRQ never set within bound  */
	ATA_ERR_DEVICE    = -4  /* STATUS reported ERR/DF after the command        */
};

/*
 * Per-device ATA context (brief Sec 1.3). The blockdev_t.ctx points at one of
 * these so ata_read_sectors knows which channel + drive to address. Kernel
 * owns the storage (no heap in the artifact).
 */
typedef struct ata_ctx {
	uint16_t io_base;       /* command-block base: 0x1F0 primary / 0x170 sec.  */
	uint16_t ctrl_base;     /* device-control/altstatus: 0x3F6 / 0x376         */
	uint8_t  drive_select;  /* ATA_DRIVE_MASTER_LBA or ATA_DRIVE_SLAVE_LBA     */
} ata_ctx_t;

/* Read `count` sectors at `lba` (LBA28) into `buf` (>= count*512 bytes) via
 * PIO. `ctx` MUST point at a valid ata_ctx_t (channel + drive). Returns 0 on
 * success, a negative ATA_ERR_* on error (fail loud, never an infinite spin).
 * Signature matches blockdev_t::read_sectors. */
int ata_read_sectors(void *ctx, uint32_t lba, uint32_t count, void *buf);
/* Nonzero while ata_read_sectors / ata_write_sectors is moving data on the
 * channel (ADR-0014 DEC-14-6.4: the overlay manager's CONTEXT guard). */
extern volatile uint8_t g_ata_busy;

/* Write `count` sectors at `lba` (LBA28) from `buf` (>= count*512 bytes) via PIO
 * (WRITE SECTORS 0x30 + CACHE FLUSH 0xE7). `ctx` MUST point at a valid ata_ctx_t.
 * Returns 0 on success, a negative ATA_ERR_* on error (fail loud, never an
 * infinite spin). Signature matches blockdev_t::write_sectors (beads
 * initech-509.11). Ref: ATA/ATAPI-6 WRITE SECTORS + FLUSH CACHE. */
int ata_write_sectors(void *ctx, uint32_t lba, uint32_t count, const void *buf);

/* DEC-17. ATA/ATAPI-6 IDENTIFY DEVICE words60..61 and control-register SRST. */
int ata_identify(ata_ctx_t *ctx, uint32_t *sectors);
int ata_reset(void *ctx);

/*
 * Initialise `dev` as a blockdev_t wrapping the ATA PIO read on the channel +
 * drive described by `ctx`. Both `dev` and `ctx` are caller-owned (kernel BSS);
 * `ctx` must outlive `dev`. The caller fills `ctx` via ata_ctx_init (below) or
 * by hand. Both read_sectors and write_sectors are installed.
 */
void ata_blockdev_init(blockdev_t *dev, ata_ctx_t *ctx);

/* Fill `ctx` for the primary master (the boot disk, drive-select 0xE0). */
void ata_ctx_init_primary_master(ata_ctx_t *ctx);

/* Fill `ctx` for the primary slave (the FAT12 data disk, drive-select 0xF0). */
void ata_ctx_init_primary_slave(ata_ctx_t *ctx);

/* ===========================================================================
 * CRITICAL-ERROR WRAPPER BLOCKDEV (beads initech-mvg, ADR-0003 DEC-10)
 * ===========================================================================
 * A blockdev_t that WRAPS an inner backend (ata.c on hardware; the host file-
 * backed backend in the oracle) and, on a HARD sector-I/O failure, RAISES the
 * DOS INT 24h critical-error handler and HONORS the operator's Abort/Retry/Fail
 * decision. This is the period-authentic DOS model: INT 24h is raised by the
 * DISK DRIVER LAYER when a sector op fails, NOT by the FAT logic above it -- so
 * fat12.c (which calls through this wrapper) needs ZERO knowledge of INT 24h,
 * and EVERY ata.c failure source (floating-bus ATA_ERR_NO_DRIVE, BSY/DRQ
 * ATA_ERR_TIMEOUT, status ATA_ERR_DEVICE, and a NULL write_sectors / write-
 * protect) is covered uniformly because they all surface as a negative return.
 *
 * The wrapper reaches INT 24h ONLY through a bound HOOK (a function pointer the
 * kernel sets to int21_run_critical_error, int21.h) -- so ata.c does NOT link
 * int21.c and compiles freestanding standalone (The constitution), and the host oracle
 * binds its own stub responder. With NO hook bound (the default) the wrapper is
 * TRANSPARENT: it returns the inner error verbatim (== the historical "Fail"
 * behavior), so nothing changes until the kernel wires the hook.
 *
 * The hook returns the disk-layer decision:
 *   CRIT_BLOCKDEV_RETRY -> RE-ISSUE the inner op (bounded by CRIT_BLOCKDEV_MAX_
 *                          RETRIES so a permanently-dead drive cannot spin
 *                          forever -- The constitution);
 *   CRIT_BLOCKDEV_FAIL  -> return the inner error (Abort is handled inside the
 *                          hook via do_terminate, which normally does not
 *                          return; a returning Abort degrades to Fail).
 * These two values MUST equal int21.h's INT21_CRIT_FAIL / INT21_CRIT_RETRY (the
 * hook is int21_run_critical_error); they are re-stated here so ata.c does not
 * include int21.h (keeping the disk layer's INT 24h knowledge to one function
 * pointer). op_is_write: 0 = a read failed, 1 = a write failed;
 * device_error preserves the backend's exact ATA_ERR_* for diagnostics. */
#define CRIT_BLOCKDEV_FAIL        0   /* propagate the inner error (Fail/Abort) */
#define CRIT_BLOCKDEV_RETRY       1   /* re-issue the failed inner op (Retry)   */
#define CRIT_BLOCKDEV_MAX_RETRIES 5u  /* bound the Retry loop (a dead drive must
                                       * not spin forever -- The constitution). DOS itself
                                       * re-prompts indefinitely, but each Retry
                                       * here is one operator decision; this caps
                                       * the AUTOMATIC re-issues per decision. */

#define CRIT_BLOCKDEV_IGNORE      2   /* report the read as done (Ignore)     */

/* ignore_allowed: the failed transfer is a read wholly inside a volume's
 * data area, where DOS 3.30 offers Ignore (crit_blockdev_set_data_area). */
typedef int (*crit_blockdev_hook_t)(int op_is_write, int device_error,
                                    int ignore_allowed);

/* The wrapper's backing state (caller-owned, kernel BSS / host stack). `inner`
 * points at the real backend (an ata blockdev or the host file backend); `dev`
 * is the wrapped blockdev_t the caller hands to fat12_mount in place of the
 * inner one. */
typedef struct crit_blockdev {
	const blockdev_t *inner;   /* the real backend being wrapped               */
	blockdev_t        dev;     /* the wrapped device handed to fat12_mount     */
} crit_blockdev_t;

/* Initialise `cb` to wrap `inner` and fill `cb->dev` with the wrapping
 * blockdev_t (cb->dev.ctx = cb). After this, hand `&cb->dev` to fat12_mount.
 * `cb->dev.write_sectors` is NULL iff inner->write_sectors is NULL (a read-only
 * inner device stays read-only through the wrapper). Both `cb` and `inner` are
 * caller-owned; `inner` must outlive `cb`. */
void crit_blockdev_init(crit_blockdev_t *cb, const blockdev_t *inner);

/* Bind the critical-error hook the wrapper raises on a hard I/O failure (NULL
 * clears it -> the wrapper is transparent, returning the inner error). The
 * kernel binds int21_run_critical_error at boot; the host oracle binds a stub.
 * One process-wide hook (the single-tenant DOS model). */
void crit_blockdev_set_hook(crit_blockdev_hook_t hook);

/* Bind a clock counting `hz` ticks a second. A drive that stays busy past
 * the poll budget is then given up to 31 s of that clock (initech-rn1zs). */
void ata_set_clock(uint32_t (*ticks)(void), uint32_t hz);

/* Bind the classifier that says whether sectors [lba, lba+count) of `dev`
 * (the wrapped device) lie in a mounted volume's data area. NULL: never. */
typedef int (*crit_blockdev_area_t)(const blockdev_t *dev, uint32_t lba,
                                    uint32_t count);
void crit_blockdev_set_data_area(crit_blockdev_area_t area);

/* Bind the map that names the drive (0 = A:) holding sectors [lba, lba+count)
 * of `dev`, or -1. While the hook runs, crit_blockdev_failing_drive() reports
 * it, so the prompt names the failing drive as DOS 3.30's INT 24h AL does,
 * whichever drive the caller last selected (initech-ypgcj). */
typedef int (*crit_blockdev_drive_t)(const blockdev_t *dev, uint32_t lba,
                                     uint32_t count);
void crit_blockdev_set_drive_map(crit_blockdev_drive_t map);
int crit_blockdev_failing_drive(void);

#endif /* INITECH_INITECHDOS_ATA_H */
