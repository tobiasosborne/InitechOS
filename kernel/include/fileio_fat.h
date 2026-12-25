/* fileio_fat.h -- FAT12-backed INT 21h file backend (beads initech-509.5).
 *
 * THE ARTIFACT (CLAUDE.md, The constitution): shipped InitechDOS kernel code. Binds the
 * concrete int21_file_backend_t (os/initechdos/int21.h) to a mounted FAT12 volume
 * (os/initechdos/fat12.h) so the file-handle INT 21h functions (3Dh OPEN / 3Fh
 * READ / 4Eh/4Fh FINDFIRST/NEXT) can reach real files. Kernel-only (it pulls
 * fat12.c + the volume); the host unit oracle binds a mock backend instead.
 *
 * Ref (The constitution): docs/research/fs-mount-sft-ground-truth.md Sec 4 / Sec 6 Step
 *   4/5; os/initechdos/int21.h (int21_file_backend_t). The constitution (ASCII), The constitution
 *   (deterministic).
 */
#ifndef INITECH_INITECHDOS_FILEIO_FAT_H
#define INITECH_INITECHDOS_FILEIO_FAT_H

#include "fat12.h"   /* fat12_volume_t */

/* Cache the volume's FAT, then bind the FAT12 file backend into int21 (so the
 * file-handle functions resolve through this volume). `vol` must be a mounted
 * volume that outlives the binding (kernel BSS). For a FAT12 volume whose whole
 * FAT fits the cache, the FAT is slurped once (the WRITE path mutates + flushes
 * it). For a FAT16 volume whose FAT is FAR too large for kernel BSS (beads
 * initech-d27i), the WINDOWED FAT-sector reader is installed on the volume
 * (vol->fat_window) -- READ-only, streaming the FAT sector(s) for the current
 * cluster's entry instead of slurping the whole FAT; `vol` is therefore taken
 * NON-const so the window can be attached. Returns 0 on success, negative (a
 * FAT12_ERR_* from fat12_read_fat) on failure -- fail loud (The constitution), the caller
 * does NOT bind a half-initialised backend. */
int fileio_fat_bind(fat12_volume_t *vol);
/* Startup may instead bind C (2) or D (3) as the initial backend volume.
 * Clears previous mounts/CWDs; startup then selects its DOS default drive
 * through AH=0Eh before starting programs. No A: volume is needed. Invalid
 * arguments are rejected before changing the binding. The entry above binds A.
 * Ref: accepted delivery design, GM8; DOS AH=0Eh default-drive selection. */
int fileio_fat_bind_drive(unsigned letter, fat12_volume_t *vol);
/* DEC-18: add A (0), C (2) or D (3) without rebinding or sharing FAT caches. */
int fileio_fat_add_drive(unsigned letter, fat12_volume_t *vol);
const fat12_volume_t *fileio_fat_current_volume(void);
/* Resident system/Finder identity: the successful initial binding's letter,
 * independent of subsequent DOS selections; -1 while that mount is absent. */
int fileio_fat_system_drive(void);

/* Resident startup/Finder binding: explicitly identify a mounted volume and
 * its matching live FAT cache, independently of the current DOS I/O volume.
 * Leaves default drive, I/O selection and every CWD unchanged. Returns NULL
 * for absent/invalid drives and clears optional outputs. A windowed FAT16
 * volume has no whole-FAT cache (NULL/0). Returned storage lives with the
 * mount and must not be retained across a remount. Not a disk-app service. */
const fat12_volume_t *fileio_fat_drive_volume(unsigned letter, void **fat,
                                             uint32_t *fat_len);

/* Return the backend's cached FAT buffer (+ its byte length via *out_len) so
 * SYSINIT can read CONFIG.SYS off the volume WITHOUT a second ~4.6 KiB FAT
 * buffer (beads initech-509.2 -- keeps the kernel .bss clear of PROGRAM_BASE).
 * Returns 0 / *out_len = 0 before a successful fileio_fat_bind. */
void *fileio_fat_fat_buffer(uint32_t *out_len);

/* INT 26h writes bypass handle I/O. After a SUCCESSFUL absolute write, mirror
 * any overlapping primary-FAT bytes into the handle backend cache and
 * invalidate its FAT16 window. Ref: ADR-0003 DEC-15 (CHKDSK raw repairs),
 * DEC-07 (one filesystem); CHKDSK's post-/F DIR/mdir differential. */
void fileio_fat_absdisk_written(uint32_t lba, uint32_t count, const void *buf);

/* The same mirror for a raw INT 13h write to fixed C (2) or D (3), e.g.
 * SYS allocating the system files' chains (L042, docs/audits/2026-10-23-dos).
 * A rewritten boot record is the caller's remount; drop_drive unbinds a
 * volume that no longer mounts. */
void fileio_fat_raw_written(unsigned letter, uint32_t lba, uint32_t count,
                            const void *buf);
/* Reconcile any primary FAT reached by a failed INT 26h on A, C or D.
 * The raw transport must outlive the mount so a later lookup can retry. */
void fileio_fat_raw_write_failed(unsigned letter, uint32_t lba, uint32_t count,
                                 const blockdev_t *raw);
void fileio_fat_drop_drive(unsigned letter);

/* DIR volume identity, root label preferred over the extended BPB fallback.
 * out holds 12 bytes, no dot separator (label is one 11-byte field).
 * Empty string means no label. Errors are negative FAT12_ERR_* values. */
int fileio_fat_volume_label(char out[12]);

#endif /* INITECH_INITECHDOS_FILEIO_FAT_H */
