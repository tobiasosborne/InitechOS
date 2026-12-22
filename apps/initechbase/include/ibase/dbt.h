/*
 * os/ibase/include/ibase/dbt.h -- IBASE (InitechBase) .dbt memo file contract.
 *                                   Steps S2.1 (READ) + S2.2 (WRITE/APPEND).
 *
 * THE ARTIFACT (CLAUDE.md CLAUDE.md, The constitution): compiled freestanding (-ffreestanding
 * -nostdlib). Includes ONLY <stdint.h> plus the engine headers. No libc, no
 * int 0x21 -- all OS contact is through the PAL vtable.
 *
 * dBASE III PLUS 1.1 ONLY (docs/plans/IBASE-implementation-plan.md Sec 2.C):
 * The .dbt memo file for a .dbf with version byte 0x83. The dBASE IV .dbt
 * (version 0x8B with FF FF 08 00 per-block header) is OUT OF SCOPE for M6;
 * dbt_open rejects the 0x8B dialect with DBT_ERR_BAD_VERSION (fail loud,
 * CLAUDE.md, The constitution). The FoxPro .fpt format is out of scope entirely.
 *
 * S2.1 scope (READ only; write is S2.2):
 *   - dbt_open  : open a .dbt via the PAL; read and validate the block-0
 *                 header; return an opaque handle.
 *   - dbt_close : release arena memory and the PAL handle.
 *   - dbt_read  : read one memo by block number; decode the terminator;
 *                 return a pointer to the text bytes and the length.
 *
 * S2.1 / S2.2 boundary:
 *   S2.2 adds dbt_create, dbt_append, and dbt_flush (write/append path).
 *   All S2.1 read primitives (dbt_open, dbt_close, dbt_next_free, dbt_read)
 *   are behavior-identical; no S2.1 API changes, only additions.
 *
 * File geometry (dbt.md sec 2, verified against TOURS/TRAVEL/UNIVERS.DBT):
 *   - Fixed 512-byte blocks, numbered from 0.  Block n is at file offset n*512.
 *   - Block 0 is the header: 4-byte LE uint32 next-free-block at offset 0;
 *     remaining 508 bytes are unstructured / leftover garbage in III+ 1.1.
 *   - Memo blocks (1+) carry raw text starting at byte 0 of the block.
 *     No per-block header exists in III+ (that is a dBASE IV addition).
 *   - A memo ends at the FIRST occurrence of 0x1A 0x1A (two consecutive
 *     SUB / Ctrl-Z bytes). Everything after the terminator in the block is
 *     unused garbage.
 *   - Tolerance (S2.1 contract): a lone trailing 0x1A at the very end of the
 *     file (as found in TOURS.DBT and UNIVERS.DBT, both 513 bytes = 1 full
 *     block + one stray byte) is NOT treated as a memo block; it is ignored.
 *   - The M-field pointer (10-byte right-justified ASCII decimal in the .dbf
 *     record) is decoded by the caller (dec_parse from rt.h) before calling
 *     dbt_read; this codec accepts the block number directly.
 *
 * Endianness (dbt.md sec 3, RESOLVED against byte dump):
 *   The block-0 next-free pointer is LITTLE-ENDIAN in III+ 1.1.
 *   [verified: TOURS (01 00 00 00 -> 1), TRAVEL (03 00 00 00 -> 3),
 *    UNIVERS (01 00 00 00 -> 1); big-endian readings are absurd for file sizes]
 *
 * Fail loud (CLAUDE.md CLAUDE.md, The constitution): every structural violation (file too short,
 * bad version dialect, I/O error) is returned as a distinct dbt_err code.
 * A silently-wrong memo would corrupt every memo-field display built on top.
 *
 * ASCII-clean (CLAUDE.md, The constitution). No timestamps / host paths / nondeterminism (CLAUDE.md, The constitution).
 * Freestanding-legal (CLAUDE.md, The constitution): only <stdint.h> and ibase/ headers.
 *
 * Ref (CLAUDE.md, The constitution):
 *   - ../dbase3-decomp/specs/file-formats/dbt.md:
 *     sec 2   (block model: 512-byte blocks, block n at n*512)
 *     sec 2.1 (block 0: uint32 LE next-free @0x00; remaining 508 = garbage)
 *     sec 2.2 (memo blocks: raw text, no III+ per-block header)
 *     sec 3   (endianness RESOLVED: little-endian for III+)
 *     sec 4   (M-field: 10-byte right-justified ASCII decimal; 0 = no memo)
 *     sec 4.1 (TRAVEL rec1 -> block 1 -> offset 0x200; worked example)
 *     sec 5   (0x1A 0x1A terminator; position table for TRAVEL/TOURS goldens)
 *     sec 6   (append-only: block-0 tail + final-block tail = garbage)
 *     sec 8   (reader/writer recipe: confirm 0x83; trim+atoi M-field; seek n*512;
 *              read until 0x1A 0x1A)
 *   - Verification section of dbt.md (byte-level re-derivation 2026-06-16):
 *     TRAVEL.DBT: block-1 terminator @file-offset 0x27F (block-rel 127);
 *                 block-2 terminator @file-offset 0x455 (block-rel 85);
 *                 block-2 soft-break (0x8D 0x0A) at block-rel 57.
 *     TOURS.DBT:  next-free=1; no live memo blocks; stray 0x1A at byte[512].
 *   - docs/plans/IBASE-implementation-plan.md S2.1 contract + Phase 2 header.
 *   - os/ibase/include/ibase/pal.h  (open/read/seek/close vtable).
 *   - os/ibase/include/ibase/rt.h   (dec_parse: M-field block-number decoder).
 */

#ifndef INITECH_IBASE_DBT_H
#define INITECH_IBASE_DBT_H

#include <stdint.h>

#include "ibase/pal.h"

/* -----------------------------------------------------------------------
 * Constants (dbt.md sec 2, verified)
 * ----------------------------------------------------------------------- */

/*
 * DBT_BLOCK_SIZE: the fixed 512-byte block size for III+ .dbt files.
 * NOT stored in the file; hard-coded because the .dbf version byte is 0x83.
 * Ref: dbt.md sec 2 "hard-coded 512 in III+"; cl-db3 db3.lisp:368-369.
 * [verified: TRAVEL.DBT block boundaries at 0x000/0x200/0x400]
 */
#define DBT_BLOCK_SIZE   512u

/*
 * DBT_TERM1 / DBT_TERM2: the two-byte terminator that ends every III+ memo.
 * A memo ends at the FIRST occurrence of {0x1A, 0x1A} from its starting block.
 * Ref: dbt.md sec 5 "III+ memo ends at first 0x1A 0x1A"; cl-db3 db3.lisp:396-400.
 * [verified: TRAVEL.DBT block-1 @0x27F, block-2 @0x455]
 */
#define DBT_TERM1        ((uint8_t)0x1Au)
#define DBT_TERM2        ((uint8_t)0x1Au)

/*
 * DBT_HDR_NEXT_OFF: byte offset of the next-free-block uint32 LE in block 0.
 * Ref: dbt.md sec 2.1 "off 0..3 = next-available block (uint32 LE)".
 * [verified: TOURS @0x00 = 01 00 00 00 -> 1; TRAVEL @0x00 = 03 00 00 00 -> 3]
 */
#define DBT_HDR_NEXT_OFF 0u

/* -----------------------------------------------------------------------
 * Error codes (fail loud; CLAUDE.md, The constitution)
 * dbt_open / dbt_read return DBT_OK (0) on success or a NEGATED dbt_err
 * on failure (return -DBT_ERR_IO, etc.).  Callers compare symbolically.
 * ----------------------------------------------------------------------- */
typedef enum {
    DBT_OK              = 0,   /* success */
    DBT_ERR_IO          = 1,   /* PAL open/read/seek failure */
    DBT_ERR_NOMEM       = 2,   /* PAL arena exhausted (alloc returned NULL) */
    DBT_ERR_SHORT       = 3,   /* file shorter than one 512-byte block */
    DBT_ERR_BAD_VERSION = 4,   /* called with a 0x8B (IV) .dbt; III+ only */
    DBT_ERR_BAD_BLOCK   = 5,   /* blockno == 0 (the header; not a memo block),
                                 * or blockno >= next_free (out of range) */
    DBT_ERR_NO_TERM     = 6,   /* 0x1A 0x1A terminator not found within the
                                 * file (malformed / truncated file) */
    DBT_ERR_RDONLY      = 7    /* dbt_append called on a read-only handle
                                 * (opened with dbt_open, not dbt_create);
                                 * S2.2 fail-loud guard (CLAUDE.md, The constitution). */
} dbt_err;

/* -----------------------------------------------------------------------
 * Opaque memo-file handle
 * The full layout lives in os/ibase/fs/dbt.c.  Callers reach parsed values
 * only through the accessors below.
 * ----------------------------------------------------------------------- */
typedef struct dbt_file dbt_file;

/* -----------------------------------------------------------------------
 * dbt_open: open the .dbt named `name` through `pal`.
 *
 * Reads and validates block 0:
 *   - File must be at least DBT_BLOCK_SIZE bytes (else DBT_ERR_SHORT).
 *   - The next-free-block pointer (uint32 LE @block-0 offset 0) is decoded
 *     and stored.  A value of 0 is pathological (block 0 is always the
 *     header); the function does not reject it explicitly -- a subsequent
 *     dbt_read with blockno >= next_free will fail loud (DBT_ERR_BAD_BLOCK).
 *   - The PAL handle stays OPEN for later dbt_read calls.
 *
 * The caller is responsible for confirming that the companion .dbf has
 * version byte 0x83 (has_memo set) before calling dbt_open.  dbt_open does
 * not read the .dbf; it trusts the caller.  Pass `is_iv_dialect=1` to have
 * dbt_open return DBT_ERR_BAD_VERSION immediately (reject IV 0x8B callers;
 * the flag lets the caller enforce the III+ constraint without dbt.c needing
 * to read the .dbf).
 *
 * On success returns DBT_OK and *out is a non-NULL handle.
 * On any failure returns -(dbt_err) and *out is NULL; the PAL handle is closed.
 *
 * Ref: dbt.md sec 2.1, sec 3, sec 8 (reader recipe step 1).
 * ----------------------------------------------------------------------- */
int dbt_open(ibase_pal_t *pal, const char *name, int is_iv_dialect,
             dbt_file **out);

/* -----------------------------------------------------------------------
 * dbt_close: close the PAL handle held by `f` and free arena memory.
 *
 * NULL is a no-op.  Returns DBT_OK or -(dbt_err) if the PAL close reported
 * a failure; the handle is freed either way.
 * ----------------------------------------------------------------------- */
int dbt_close(dbt_file *f);

/* -----------------------------------------------------------------------
 * dbt_next_free: return the next-free-block number from block-0.
 *
 * This equals the logical 512-byte block count of the file (the index of
 * the first block past live data).  Ref: dbt.md sec 2.1, sec 3.
 * ----------------------------------------------------------------------- */
uint32_t dbt_next_free(const dbt_file *f);

/* -----------------------------------------------------------------------
 * S2.2 WRITE / APPEND CONTRACT
 *
 * dbt_create: create a new, empty .dbt at `name` via `pal`.
 *
 * Writes a 512-byte block 0 with:
 *   - next-free = 1 (LE uint32 at offset 0): the first memo will start at
 *     block 1.  Ref: dbt.md sec 2.1 / sec 8 "Append a memo" step 1.
 *   - Bytes 4..511: written as 0x00 (deterministic / reproducible; CLAUDE.md, The constitution).
 *     The goldens contain leftover bytes here (dbt.md sec 6), but a freshly
 *     created file has no leftover text.  The round-trip oracle normalizes
 *     block-0 bytes 4..511 away (dbt.md sec 6 "NORMALIZE"), so 0x00 is the
 *     canonical choice (deterministic, boring, correct).
 *   - File is opened PAL_CREATE|PAL_RDWR so subsequent dbt_append calls can
 *     both seek and write.
 *
 * On success returns DBT_OK and *out is a valid handle (next_free==1, fd open).
 * On failure returns -(dbt_err) and *out is NULL; the partial file (if any) is
 * closed (but NOT removed -- the caller owns temp-file cleanup).
 *
 * Ref: dbt.md sec 2.1 (block-0 layout), sec 3 (LE endian), sec 8 (writer
 *      recipe step 1), sec 6 (block-0 tail is don't-care / NORMALIZE).
 * ----------------------------------------------------------------------- */
int dbt_create(ibase_pal_t *pal, const char *name, dbt_file **out);
/* Open an existing III+ companion for append, without truncating its memos.
 * Ref: dbt.md ss8 writer recipe; used by dbf_replace (initech-1pd7). */
int dbt_open_rw(ibase_pal_t *pal, const char *name, dbt_file **out);

/* -----------------------------------------------------------------------
 * dbt_append: append a new memo to an open, writable .dbt.
 *
 * Parameters:
 *   f       : a handle returned by dbt_create (must be writable; dbt_open
 *             opens read-only and MUST NOT be passed here -- fail loud).
 *   text    : the raw CP437 memo bytes (NOT including the 0x1A 0x1A
 *             terminator; may contain 0x0D 0x0A or 0x8D 0x0A line breaks).
 *             May be NULL when len==0 (append an empty memo).
 *   len     : number of bytes in `text`.
 *
 * Algorithm (dbt.md sec 8 "Append a memo"):
 *   1. start = f->next_free  (the block at which this memo begins).
 *   2. Seek to start * DBT_BLOCK_SIZE.
 *   3. Write `len` bytes of `text` followed by two 0x1A bytes (the
 *      terminator).  Ref: dbt.md sec 5 "III+ memo ends at first 0x1A 0x1A".
 *   4. Pad the remainder of the last 512-byte block with 0x00 bytes so the
 *      file ends on a block boundary (deterministic tail; CLAUDE.md, The constitution).
 *      Ref: dbt.md sec 2 "the remainder ... is unused garbage";
 *           sec 8 step 2 "padding the final block's tail ... is don't-care."
 *      We emit 0x00 for reproducibility (the oracle normalizes the tail per
 *      dbt.md sec 6, so the exact pad value does not affect grading).
 *   5. blocks_used = ceil((len + 2) / DBT_BLOCK_SIZE)
 *      [i.e. (len + 2 + 511) / 512 using integer division]
 *      Ref: dbt.md sec 8 step 3; plan S2.2 contract "ceil((len+2)/512)".
 *      Special case: len==0 -> text is 0 bytes, terminator is 2 bytes ->
 *      ceil(2/512) = 1 block.
 *   6. f->next_free += blocks_used.
 *   7. Seek back to file offset 0 and write f->next_free as a LE uint32.
 *      Ref: dbt.md sec 2.1 (ptr @0x00 LE); sec 3 (endian RESOLVED).
 *   8. Return `start` in *blockno_out (the M-field value to store in the
 *      .dbf record; dbt.md sec 8 step 4).
 *
 * Block-sizing boundary test: for a memo > 510 bytes (i.e. text that spans
 * more than one 512-byte block when the 2-byte terminator is added), this
 * function must correctly advance next_free by >= 2.  The oracle exercises
 * this via a 511-byte text payload (ceil((511+2)/512) = ceil(513/512) = 2).
 *
 * Return value:
 *   DBT_OK (0) on success; *blockno_out is set to the starting block number.
 *   -(dbt_err) on failure:
 *     -DBT_ERR_IO    : seek or write failure (short write = ENOSPC = IO here)
 *
 * Mutation hook (CLAUDE.md, The constitution -- mutants/dbt-mutate-write-ptr-endian.patch):
 *   Writes the block-0 next-free pointer in BIG-ENDIAN instead of LE.
 *   A subsequent dbt_open (which reads it LE) will decode a wrong value ->
 *   the round-trip check goes RED (next_free mismatch + dbt_read returns
 *   -DBT_ERR_BAD_BLOCK because blockno >= the wrong next_free).
 *   This is the canonical write-path mutant for S2.2 (plan ARB rider (a)).
 *
 * Ref: dbt.md sec 2.1 (ptr@0x00 LE), sec 3 (endian RESOLVED), sec 5
 *      (0x1A 0x1A terminator), sec 6 (tail = don't-care / 0x00 for
 *      reproducibility), sec 8 (writer recipe steps 1-4).
 * ----------------------------------------------------------------------- */
int dbt_append(dbt_file *f, const uint8_t *text, uint32_t len,
               uint32_t *blockno_out);
/* The same with the file left ending at the memo's 0x1A 0x1A, as genuine
 * III+'s memo editor leaves it (screen-mint/forms-edit-memo, 1551 bytes);
 * its COPY TO and APPEND FROM write whole blocks (audit-captures/
 * initech-zzobo, Y.DBT). The next append fills the gap. */
int dbt_append_short(dbt_file *f, const uint8_t *text, uint32_t len,
                     uint32_t *blockno_out);

/* -----------------------------------------------------------------------
 * dbt_flush: write back the block-0 next-free pointer and sync.
 *
 * dbt_append already writes the pointer back after every append; dbt_flush
 * is an explicit fence for callers that want to ensure the file is
 * consistent before closing (e.g. after a sequence of appends).  In the
 * host PAL this is a seek+write of the 4-byte LE next_free; on InitechDOS the
 * PAL's write is synchronous and there is no cache to flush, so this is a
 * no-op on the artifact.
 *
 * Safe to call on a read-only handle (dbt_open) -- it is a no-op in that
 * case (the writable flag is tracked internally; no fail-loud for this).
 *
 * Return value: DBT_OK or -(DBT_ERR_IO) on write failure.
 * ----------------------------------------------------------------------- */
int dbt_flush(dbt_file *f);
/* As dbf_name_drive (dbf.h): an append reopens the file by name. */
void dbt_name_drive(dbt_file *f, int drive);

/* -----------------------------------------------------------------------
 * dbt_read: read the memo that starts at `blockno`.
 *
 * Seeks to blockno * DBT_BLOCK_SIZE in the .dbt and reads forward across
 * consecutive 512-byte blocks until 0x1A 0x1A is found.  The bytes BEFORE
 * the terminator are the memo text (CP437; 0x0D 0x0A = hard break,
 * 0x8D 0x0A = soft word-wrap break).
 *
 * Parameters:
 *   f       : open handle from dbt_open.
 *   blockno : starting block number (the decimal value from the .dbf M field).
 *             Must be > 0 (block 0 is the header) and < dbt_next_free(f).
 *             A block number of 0 or all-blank means "no memo" -- the CALLER
 *             must test for this before calling dbt_read (dbt_read returns
 *             -DBT_ERR_BAD_BLOCK for blockno == 0).
 *   buf_out : set to a PAL-arena-allocated buffer containing the raw memo
 *             bytes (NOT NUL-terminated; may contain 0x00 bytes in principle,
 *             though III+ memos are CP437 text).  The buffer is allocated
 *             owned by this memo file; valid until dbt_close(f). Scratch
 *             reset and closing other memos do not reclaim these buffers.
 *   len_out : set to the number of bytes in *buf_out (text before the
 *             0x1A 0x1A terminator; does NOT include the terminator bytes).
 *
 * Return value: DBT_OK (0) on success, or a NEGATED dbt_err code:
 *   -DBT_ERR_BAD_BLOCK : blockno == 0 or blockno >= next_free.
 *   -DBT_ERR_IO        : PAL seek or read failure.
 *   -DBT_ERR_NOMEM     : arena exhausted allocating the output buffer.
 *   -DBT_ERR_NO_TERM   : 0x1A 0x1A not found before end of file (malformed).
 *
 * Single-trailing-0x1A tolerance (dbt.md sec 6, S2.1 contract):
 *   TOURS.DBT and UNIVERS.DBT are 513 bytes (one block + one stray 0x1A at
 *   offset 512).  When reading hits EOF after a lone 0x1A without a second
 *   0x1A immediately following, the implementation accepts it as a complete
 *   terminator (the second byte is implicit / stray).  This prevents a
 *   spurious DBT_ERR_NO_TERM on these goldens.
 *   Ref: dbt.md sec 6 "TOURS.DBT ... single stray 0x1A at offset 0x200";
 *   dbt.md sec 5 "TOURS block-0 leftover terminator @0x67 (block-rel 103)".
 *   Note: the stray 0x1A is in block 0 (the header), so it is never seen by
 *   dbt_read in TOURS.DBT's case (TOURS has no live memo blocks, blockno>0
 *   never reached).  The tolerance is kept for robustness against any file
 *   where a memo block exactly ends with a lone 0x1A at file-end.
 *
 * Mutation hook (CLAUDE.md, The constitution):
 *   mutants/dbt-mutate-blocksize.patch: uses 511 instead of 512 for all block boundary
 *   arithmetic (seeks and block-read strides). With this mutant, the seek to
 *   block 1 lands at offset 511 instead of 512; the read pulls bytes that are
 *   shifted by one position relative to the actual memo content. The decoded
 *   text diverges from the golden at every byte checked -> Tier-0 content
 *   checks go RED (length mismatch and text prefix mismatch). This genuinely
 *   bites the READ path because both seek and multi-block stride are affected.
 *
 * Ref: dbt.md sec 2 (block geometry), sec 4 (M-field pointer), sec 4.1
 *      (TRAVEL rec1 worked example), sec 5 (0x1A 0x1A terminator),
 *      sec 8 (reader recipe steps 2-4).
 * ----------------------------------------------------------------------- */
int dbt_read(dbt_file *f, uint32_t blockno,
             uint8_t **buf_out, uint32_t *len_out);

/* dbt_read_into: dbt_read with the text allocated on the caller's owner
 * chain (pal_owned_alloc), valid until the caller's pal_owned_free(owner).
 * A reader that frees per record keeps memo memory bounded (initech-3r928);
 * dbt_read's buffers live until dbt_close. */
int dbt_read_into(dbt_file *f, uint32_t blockno, void **owner,
                  uint8_t **buf_out, uint32_t *len_out);

#endif /* INITECH_IBASE_DBT_H */
