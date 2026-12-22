/*
 * os/ibase/fs/dbf.c -- IBASE (InitechBase) .dbf codec: header (S1.1),
 *                      field-descriptor array (S1.2), record read (S1.3),
 *                      deterministic write + round-trip (S1.4).
 *
 * THE ARTIFACT (CLAUDE.md CLAUDE.md, The constitution): compiled freestanding (-ffreestanding
 * -nostdlib). Includes ONLY <stdint.h> plus the engine headers (ibase/pal.h,
 * ibase/rt.h, ibase/value.h, ibase/dbf.h) and the LOCKED spec/ibase/dbf_format.h.
 * No libc, no int 0x21 -- all OS contact is through the PAL vtable (plan Sec
 * 2.B/2.D).
 *
 * S1.1 scope: parse + validate the 32-byte header, locate the 0x0D
 * field-descriptor terminator (deriving nfields and the +1/+2 form), assert the
 * three structural invariants from dbf.md sec 8. The field-length byte of each
 * descriptor (offset 0x10) is read during the scan loop for invariant-1b sum.
 *
 * S1.2 scope (docs/plans/IBASE-implementation-plan.md S1.2): after S1.1's scan
 * completes, re-read each descriptor in a second pass to decode the full
 * name/type/length/dec metadata into an arena-allocated dbf_field_t array.
 * S1.1 invariants are preserved; the field-count comes from S1.1's scan-to-0x0D
 * (NOT re-derived independently). The mutation hook (mutants/dbf-mutate-stride.patch) perturbs
 * the descriptor stride to the dBASE-7 48-byte value, shifting every field after
 * the first so decoded names/types/lengths mismatch the golden -> tests go RED.
 *
 * S1.3 scope (docs/plans/IBASE-implementation-plan.md S1.3): dbf_read_rec reads
 * a single record by 1-based record number and decodes each field into an xb_val:
 *   C -> xb_c (raw bytes in arena record buffer; trimming is evaluator's job)
 *   N -> xb_n(dec_parse(raw, len)) (all-spaces -> 0.0)
 *   D -> xb_d(jdn_from_ymd(y,m,d)) for valid date; xb_u() for blank/00000000
 *   L -> xb_l(1/0) for T/Y/F/N and 0 for space; xb_u() for '?'; fail loud otherwise
 *   M -> xb_m(raw10, 10) for block>0; xb_u() for block 0 / blanks
 * Delete flag: 0x20 -> *deleted=0, 0x2A -> *deleted=1; other bytes -> fail loud.
 * The mutation hook (mutants/dbf-mutate-recoff.patch) shifts the record offset by +1 (skips
 * the delete-flag byte) so every decoded field value is wrong -> tests go RED.
 * Ref: dbf.md sec 6 (record layout) and sec 5 (field type encodings).
 *
 * S1.4 scope (docs/plans/IBASE-implementation-plan.md S1.4): deterministic
 * write + round-trip. dbf_create builds the header + descriptors + opens the
 * file; dbf_append_rec formats typed values into an in-arena record region;
 * dbf_flush serializes the whole image (version 0x03/0x83, injected last-update
 * date, +1 terminator, records, trailing 0x1A) in one deterministic byte stream
 * (CLAUDE.md, The constitution). Every NORMALIZE byte (spec/ibase/dbf_normalization.json) is written
 * 0x00 (esp. the field RAM address 0x0C, work-area 0x14, LDID 0x1D). The mutation
 * hook (mutants/dbf-mutate-version.patch) drops the 0x80 memo bit so a memo schema round-trips
 * with has_memo=false -> RED. Ref: dbf.md sec 2/3/4/5/6/8.
 *
 * Fail loud (CLAUDE.md, The constitution): every malformed-input / violated-invariant path returns a
 * negated dbf_err and leaves no half-open handle. A silently-wrong table would
 * corrupt everything built on top of it (Tool of last resort).
 *
 * III+ 1.1 ONLY (plan Sec 2.C): dBASE IV version bytes (0x04/0x8B and anything
 * not 0x03/0x83) are rejected with DBF_ERR_BAD_VERSION, not half-supported.
 * Unknown field type bytes (not C/N/D/L/M) fail loud with DBF_ERR_BAD_TYPE.
 *
 * ASCII-clean (CLAUDE.md, The constitution). No timestamps / host paths / nondeterminism (CLAUDE.md, The constitution).
 *
 * Ref (CLAUDE.md, The constitution):
 *   - ../dbase3-decomp/specs/file-formats/dbf.md sec 2,3,4,5,6,8,9.
 *     sec 4 worked example: CLIENTS FIRSTNAME at offset 0x20
 *       46 49 52 53 54 4E 41 4D 45 00 00 / 43 / 23 00 2C 40 / 14 / 00 / ...
 *       name="FIRSTNAME", type='C', len=20, dec=0.
 *     sec 5: field type on-disk encodings (C space-padded; N right-just; D YYYYMMDD;
 *       L T/F/Y/N/?; M 10-byte ASCII block#).
 *     sec 6: record layout (1 delete-flag byte + packed field bytes, no separator).
 *     sec 9: "name = bytes to first NUL; trailing bytes may be garbage."
 *   - spec/ibase/dbf_format.h (every offset/size constant; no hardcoded offsets):
 *     DBF_DESC_NAME_OFF, DBF_DESC_TYPE_OFF, DBF_DESC_FIELD_LEN_OFF,
 *     DBF_DESC_DEC_COUNT_OFF, DBF_DESC_STRIDE=32, DBF_DESC_NAME_SIZE=11,
 *     DBF_REC_DELETE_LIVE=0x20, DBF_REC_DELETE_DELETED=0x2A, DBF_REC_FLAG_SIZE=1.
 *   - docs/plans/IBASE-implementation-plan.md S1.1+S1.2+S1.3 contract.
 *   - os/ibase/include/ibase/pal.h (open/read/seek/close + seek=filesize idiom).
 *   - os/ibase/include/ibase/value.h (xb_val, xb_c/xb_n/xb_d/xb_l/xb_m/xb_u).
 *   - os/ibase/include/ibase/rt.h (dec_parse, jdn_from_ymd).
 *   - harness/diff/dbf_diff/dbf_ref.py decode_field() (independent reference;
 *     our typed values agree with it field-by-field).
 */

#include "ibase/lifetime.h"
#include "ibase/file_write.h"
#include <stdint.h>

#include "ibase/pal.h"
#include "ibase/rt.h"
#include "ibase/value.h"   /* xb_val, xb_c/xb_n/xb_d/xb_l/xb_m/xb_u */
#include "ibase/dbf.h"
#include "ibase/dbt.h"
#include "ibase/ovl.h"

#include "ibase/dbf_format.h"   /* LOCKED spec-data, on -Ispec/ibase or -Ispec */

/*
 * S1.2 MUTATION HOOK (CLAUDE.md, The constitution): when mutants/dbf-mutate-stride.patch is defined, the
 * descriptor decode pass uses a 48-byte stride (the dBASE-7 descriptor size)
 * instead of the correct 32-byte III+ stride. This shifts the decode offset of
 * every descriptor after the first, so names/types/lengths read from wrong bytes
 * and diverge from the golden -> the test goes RED. The S1.1 scan-to-0x0D still
 * uses the correct DBF_DESC_STRIDE (it runs before this constant is used), so the
 * table still opens and nfields is still correct; only the S1.2 field-decode pass
 * is perturbed. Exactly one constant is changed.
 * Ref: docs/plans/IBASE-implementation-plan.md S1.2 mutant (dBASE-7 stride -> RED).
 */
#  define DECODE_STRIDE  ((uint32_t)DBF_DESC_STRIDE)   /* correct: 32 bytes (dbf.md sec 4) */

/*
 * S1.3 MUTATION HOOK (CLAUDE.md, The constitution): when mutants/dbf-mutate-recoff.patch is defined,
 * dbf_read_rec reads the record starting one byte PAST the correct offset.
 * This effectively skips the delete-flag byte and reads field data shifted by
 * one, so decoded field values mismatch the golden -> Tier-0 checks go RED.
 * The perturbation is a single additive offset; exactly one constant changes.
 * The mutant still reads record_length bytes (not record_length-1), so the
 * data it decodes comes from the next byte onward -- every field is shifted.
 * Ref: docs/plans/IBASE-implementation-plan.md S1.3 mutant (recoff -> RED).
 */
#  define REC_OFFSET_EXTRA  0u   /* correct: no extra offset */

/*
 * S1.4 MUTATION HOOK (CLAUDE.md, The constitution): when mutants/dbf-mutate-version.patch is defined, dbf_flush
 * writes 0x03 in the version byte EVEN WHEN a memo (M) field is present (it
 * drops the 0x80 memo bit). A round-trip of a memo-bearing schema then reads
 * back has_memo=false (and version 0x03), so the round-trip oracle goes RED.
 * Exactly one decision is perturbed: the has-memo -> memo-bit mapping. The
 * no-memo case (0x03) is unaffected, so a no-memo round-trip still passes --
 * only the memo schema bites, which is the point. Ref: plan S1.4 mutant
 * ("emit 0x03 where 0x83 required -> RED").
 */
#  define DBF_MEMO_VERSION_BIT  0x80u   /* correct: dbf.md sec 3 bit 7 = has memo */

/*
 * 7az.16 MUTATION HOOK (CLAUDE.md, The constitution): when mutants/dbf-mutate-openrw-ro.patch is defined,
 * dbf_open_rw opens the file PAL_RDWR + loads the record region (as normal) but
 * leaves tbl->writable = 0 (the read-only state dbf_open produces). Every S1.5
 * mutation verb (dbf_replace/dbf_append_blank/dbf_delete/...) and dbf_flush then
 * reject the table with -DBF_ERR_IO, so a plain-USE-then-REPLACE persists NOTHING
 * -> the RW-USE oracle goes RED. Exactly one decision (the writable flag) is
 * perturbed; the read path (dbf_read_rec) still works, so a read-only assertion
 * would still pass -- the mutant bites precisely the write capability 7az.16 adds.
 * Ref: dbf.h dbf_open_rw; dbf.c dbf_replace/dbf_flush writable guards.
 */

/*
 * Upper bound on appended records for an in-arena built table (S1.4). Keeps the
 * record region from being asked to grow without bound; well above any S1.4
 * round-trip fixture. A genuine III+ table allows up to ~1e9 records, but the
 * S1.4 build-in-arena writer is for creating small test/seed tables, not bulk
 * loads. Ref: plan S1.4 ("minimal ... to put records before flush").
 */
#define DBF_MAX_RECS  65535u

/* ---- Opaque table layout (S1.1 fields + S1.2 field array + S1.3 record buf) ---- */
struct dbf_table {
    ibase_pal_t  *pal;        /* the PAL this table was opened through */
    char          name[260]; /* opened path, for period file diagnostics */
    uint8_t       write_failed; /* failed rollback: refuse further writes */
    pal_fd        fd;         /* OPEN handle; S1.3 reads the record area */
    void         *owned;      /* buffers owned by this table only */

    dbf_field_t  *fields;     /* S1.2: arena-allocated array of nfields decoded
                               * field descriptors; NULL until S1.2 decode pass runs.
                               * dbf_field(tbl,i) reads from this array (0-based).
                               * Ref: dbf.md sec 4 + spec/ibase/dbf_format.h. */

    uint8_t      *rec_buf;    /* S1.3: arena-allocated record buffer, record_length
                               * bytes. Allocated at open time; reused by every
                               * dbf_read_rec call. xb_c/xb_m pointers in the
                               * decoded xb_val array point into this buffer.
                               * LIFETIME: valid until the next dbf_read_rec call
                               * on the same table. NULL until dbf_open allocates it.
                               * Ref: dbf.h S1.3 "Record buffer lifetime" note. */

    uint8_t      *rec_region; /* S1.4: arena-allocated contiguous record region for
                               * a dbf_create()'d table; record_length * cap bytes.
                               * Each dbf_append_rec formats one record here. NULL
                               * for a dbf_open()'d (read-only) table. */
    uint32_t      rec_cap;    /* S1.4: capacity of rec_region in records. */
    uint32_t      raw_recno;  /* record currently in rec_buf */
    uint16_t      raw_length; /* physical bytes available in that record */
    uint8_t       writable;   /* S1.4: 1 if created by dbf_create (flushable),
                               * 0 if opened read-only by dbf_open. */

    uint16_t      header_length;   /* offset 0x08, u16 LE */
    uint16_t      record_length;   /* offset 0x0A, u16 LE */
    uint32_t      nrec;            /* offset 0x04, u32 LE */
    uint32_t      disk_nrec;       /* records in the file; the rest are in rec_region */
    uint16_t      nfields;         /* derived: scan-to-0x0D / DBF_DESC_STRIDE */
    uint8_t       version;         /* offset 0x00 */
    uint8_t       year;            /* offset 0x01 (year - 1900) */
    uint8_t       month;           /* offset 0x02 */
    uint8_t       day;             /* offset 0x03 */
    uint8_t       term_extra;      /* 1 (+1 form) or 2 (+2 form) */
};

/* ---- little-endian readers (header binary is LE; dbf.md sec 1/2) ---- */
static uint16_t rd_u16le(const uint8_t *b)
{
    return (uint16_t)((uint16_t)b[0] | ((uint16_t)b[1] << 8));
}

static uint32_t rd_u32le(const uint8_t *b)
{
    return (uint32_t)b[0]
         | ((uint32_t)b[1] << 8)
         | ((uint32_t)b[2] << 16)
         | ((uint32_t)b[3] << 24);
}

/* ---- little-endian writers (S1.4; mirror the readers above) ---- */
static void wr_u16le(uint8_t *b, uint16_t v)
{
    b[0] = (uint8_t)(v & 0xFFu);
    b[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void wr_u32le(uint8_t *b, uint32_t v)
{
    b[0] = (uint8_t)(v & 0xFFu);
    b[1] = (uint8_t)((v >> 8) & 0xFFu);
    b[2] = (uint8_t)((v >> 16) & 0xFFu);
    b[3] = (uint8_t)((v >> 24) & 0xFFu);
}

/*
 * read_exact: read exactly `n` bytes into `buf` at absolute offset `off`.
 * Returns DBF_OK or a negated dbf_err. A short read is an I/O error here (the
 * header / descriptors are fixed-size regions that MUST be fully present).
 * Ref: pal.h read contract (a short read returns the real count, never a full).
 */
static int read_exact(ibase_pal_t *pal, pal_fd fd, int32_t off,
                      void *buf, uint32_t n)
{
    ibase_ovl_validate_pal(pal);
    int32_t pos;
    int32_t got;

    pos = pal->seek(pal, fd, off, PAL_SEEK_SET);
    if (pos < 0 || pos != off)
        return -DBF_ERR_IO;

    got = pal->read(pal, fd, buf, n);
    if (got < 0)
        return -DBF_ERR_IO;
    if ((uint32_t)got != n)
        return -DBF_ERR_SHORT;   /* fail loud: region not fully present */
    return DBF_OK;
}

/* Close fd and release only this table and its owned buffers. */
static int teardown(dbf_table *tbl, int rc)
{
    ibase_pal_t *pal = tbl->pal;
    void *table_memory = tbl;
    int close_rc = 0;

    if (tbl->fd >= 0)
        close_rc = pal->close(pal, tbl->fd);
    if (tbl->rec_region)
        pal->release(pal, tbl->rec_region);
    pal_owned_free(pal,&tbl->owned);
    pal->release(pal, table_memory);

    if (rc != DBF_OK)
        return rc;            /* preserve the original error */
    return (close_rc < 0) ? -DBF_ERR_IO : DBF_OK;
}

/* initech-2cebk: the records of an open table live in one block of the
 * owned heap. Growing it acquires the larger block before releasing the old
 * one, so a refusal leaves the table exactly as it was. Appends double the
 * capacity and fall back to one more record when doubling does not fit;
 * the old 20 KiB heap and the regions it never released refused APPEND
 * BLANK on the 49-record TRAVEL sample (audit-s2-base). */
static int dbf_region_reserve(dbf_table *tbl, uint32_t want, uint32_t at_least)
{
    uint32_t rlen = (uint32_t)tbl->record_length;
    uint8_t *nr = (uint8_t *)0;
    if (at_least <= tbl->rec_cap)
        return DBF_OK;
    if (want < at_least)
        want = at_least;
    if (rlen && want <= 0xFFFFFFFFu / rlen)
        nr = (uint8_t *)tbl->pal->acquire(tbl->pal, want * rlen);
    if (!nr && want != at_least && at_least <= 0xFFFFFFFFu / rlen)
        nr = (uint8_t *)tbl->pal->acquire(tbl->pal, (want = at_least) * rlen);
    if (!nr)
        return -DBF_ERR_NOMEM;
    if (tbl->rec_region && tbl->nrec > 0u)
        rt_memcpy(nr, tbl->rec_region, tbl->nrec * rlen);
    if (tbl->rec_region)
        tbl->pal->release(tbl->pal, tbl->rec_region);
    tbl->rec_region = nr;
    tbl->rec_cap = want;
    return DBF_OK;
}
static int dbf_region_grow(dbf_table *tbl)
{
    return dbf_region_reserve(tbl, tbl->rec_cap ? tbl->rec_cap * 2u : 16u,
                              tbl->nrec + 1u);
}

/*
 * dbf_open_common: the shared open+parse path behind both dbf_open (read-only)
 * and dbf_open_rw (read-write; 7az.16). It opens `name` with `open_mode`, parses
 * + validates the header/descriptors/record-area exactly the same way for both
 * callers (one parse path, no duplicate-and-drift), allocates the field array +
 * the record-read buffer, and -- when `want_writable` -- loads every on-disk
 * record into the in-arena rec_region and sets the writable flag so the S1.5
 * mutation verbs (dbf_replace/dbf_append_blank/dbf_delete/recall/pack/zap) and
 * dbf_flush operate on the opened table, NOT only on a dbf_create()'d one.
 *
 * Why the record region is loaded for the RW path (CLAUDE.md, The constitution / dbf.c S1.5 model):
 * the mutation verbs all patch tbl->rec_region in-arena and dbf_flush rewrites
 * the WHOLE file from that region (build-in-arena/flush-to-disk). A table opened
 * RW with an empty rec_region would flush an empty file. So dbf_open_rw must
 * prime rec_region from the existing records before any verb runs. We read the
 * record bytes directly through read_exact (the same primitive dbf_read_rec uses)
 * so no record is decoded/re-encoded -- the bytes round-trip verbatim.
 *
 * `open_mode`     : PAL_RD (read-only) or PAL_RDWR (read-write).
 * `want_writable` : 0 -> read-only table (dbf_open); 1 -> load rec_region +
 *                   set writable=1 (dbf_open_rw). When 1, open_mode MUST be
 *                   PAL_RDWR so dbf_flush's write path has a writable fd.
 *
 * Ref: dbf.md sec 2/3/4/5/6/8; dbf.h S1.1-S1.5; spec/ibase/dbf_format.h.
 */
static int dbf_open_common(ibase_pal_t *pal, const char *name, dbf_table **out,
                           int open_mode, int want_writable)
{
    ibase_ovl_validate_pal(pal);
    uint8_t hdr[DBF_HDR_SIZE];
    uint8_t desc[DBF_DESC_STRIDE];
    dbf_table *tbl;
    pal_fd fd;
    int rc;
    uint8_t ver;
    uint16_t header_length, record_length;
    uint32_t nrec;
    uint16_t nfields;
    uint32_t sum_lens;     /* 1 + sum(field lengths) accumulator (invariant 1b) */
    int32_t  filesz;
    int32_t  off;
    uint32_t descbytes;    /* DBF_DESC_STRIDE * nfields */
    int32_t  term_off;     /* offset of the 0x0D terminator */
    uint32_t hdr_extra;    /* header_length - (DBF_HDR_SIZE + descbytes) */

    if (out)
        *out = (dbf_table *)0;
    if (!pal || !name || !out)
        return -DBF_ERR_IO;

    /* Independently owned table; closing it never rewinds scratch memory. */
    tbl = (dbf_table *)pal->acquire(pal, (uint32_t)sizeof(*tbl));
    if (!tbl)
        return -DBF_ERR_NOMEM;
    rt_memset(tbl, 0, (uint32_t)sizeof(*tbl));
    tbl->pal  = pal;
    if (rt_strlen(name) >= sizeof(tbl->name)) { pal->release(pal, tbl); return -DBF_ERR_IO; }
    rt_memcpy(tbl->name, name, rt_strlen(name) + 1u);
    tbl->fd   = -1;

    /* Open per the caller's mode; the handle stays open for the record area
     * (S1.2/S1.3) and, for the RW path, for dbf_flush's write-back. */
    fd = pal->open(pal, name, open_mode);
    if (fd < 0) {
        /* Ref: PAL error contract; DBASE.MSG #1 missing / #29 inaccessible.
         * Preserve open failure identity across the codec/work-area boundary. */
        int err = fd == -PAL_ENOENT ? DBF_ERR_NOENT : DBF_ERR_ACCESS;
        return teardown(tbl, -err);
    }
    tbl->fd = fd;

    /* --- 32-byte header (dbf.md sec 2). --- */
    rc = read_exact(pal, fd, 0, hdr, DBF_HDR_SIZE);
    if (rc != DBF_OK)
        return teardown(tbl, rc);

    /* Version (dbf.md sec 3). III+ 1.1 ONLY: only 0x03/0x83 are valid; IV bytes
     * (0x04/0x8B) and anything else fail loud (plan Sec 2.C). */
    ver = hdr[DBF_HDR_VERSION_OFF];
    if (ver != DBF_VERSION_NO_MEMO && ver != DBF_VERSION_WITH_MEMO)
        return teardown(tbl, -DBF_ERR_BAD_VERSION);

    header_length = rd_u16le(hdr + DBF_HDR_HEADER_LEN_OFF);
    record_length = rd_u16le(hdr + DBF_HDR_RECORD_LEN_OFF);
    nrec          = rd_u32le(hdr + DBF_HDR_NREC_OFF);

    /* header_length must at least cover the 32-byte header + one descriptor +
     * the lone terminator. Fail loud otherwise (a structurally impossible file). */
    if (header_length < (uint16_t)(DBF_HDR_SIZE + DBF_DESC_STRIDE + 1))
        return teardown(tbl, -DBF_ERR_BAD_HDRLEN);

    /*
     * --- Field count + terminator form (dbf.md sec 4/8). ---
     * Scan 32-byte descriptors from offset DBF_HDR_SIZE, accumulating the
     * field-length byte (descriptor offset 0x10) for invariant 1b, until the
     * NEXT descriptor slot's first byte is the 0x0D terminator. dbf.md sec 8/9:
     * the descriptor scan -- NOT arithmetic on header_length -- is authoritative,
     * because both +1 and +2 terminator conventions exist.
     */
    sum_lens = (uint32_t)DBF_REC_FLAG_SIZE;   /* the delete-flag byte (dbf.md sec 6) */
    nfields  = 0;
    off      = (int32_t)DBF_HDR_SIZE;
    term_off = -1;

    for (;;) {
        uint8_t lead;

        /* Read one byte at `off`: either a descriptor's name[0] or the 0x0D term. */
        rc = read_exact(pal, fd, off, &lead, 1);
        if (rc != DBF_OK)
            return teardown(tbl, (rc == -DBF_ERR_SHORT) ? -DBF_ERR_NO_TERM : rc);

        if (lead == DBF_DESC_TERMINATOR) {
            term_off = off;
            break;
        }

        if (nfields >= DBF_MAX_FIELDS)
            return teardown(tbl, -DBF_ERR_TOO_MANY);

        /* A full 32-byte descriptor must be present (fail loud on truncation). */
        rc = read_exact(pal, fd, off, desc, DBF_DESC_STRIDE);
        if (rc != DBF_OK)
            return teardown(tbl, (rc == -DBF_ERR_SHORT) ? -DBF_ERR_NO_TERM : rc);

        /* Invariant 1b sum: read ONLY the field-length byte (offset 0x10).
         * S1.2 decodes name/type/dec; S1.1 needs just the length. */
        sum_lens += (uint32_t)desc[DBF_DESC_FIELD_LEN_OFF];

        nfields++;
        off += (int32_t)DBF_DESC_STRIDE;
    }

    if (nfields == 0)
        return teardown(tbl, -DBF_ERR_NO_TERM);   /* a table needs >= 1 field */

    /*
     * --- Invariant 1 (dbf.md sec 8): the gap between header_length and the end
     * of the descriptor array (32 + 32*nfields) is the terminator region, and
     * must be exactly 1 (lone 0x0D, "+1") or 2 (0x0D 0x00, "+2").
     * Cross-check: the terminator we located sits at header_length - extra.
     */
    descbytes = (uint32_t)DBF_DESC_STRIDE * (uint32_t)nfields;
    if ((uint32_t)header_length < (uint32_t)DBF_HDR_SIZE + descbytes)
        return teardown(tbl, -DBF_ERR_BAD_HDRLEN);
    hdr_extra = (uint32_t)header_length - ((uint32_t)DBF_HDR_SIZE + descbytes);
    if (hdr_extra != 1u && hdr_extra != 2u)
        return teardown(tbl, -DBF_ERR_BAD_HDRLEN);

    /* The 0x0D we scanned to must be the FIRST byte of the terminator region,
     * i.e. at offset (DBF_HDR_SIZE + descbytes) == header_length - hdr_extra. */
    if ((uint32_t)term_off != (uint32_t)DBF_HDR_SIZE + descbytes)
        return teardown(tbl, -DBF_ERR_NO_TERM);

    /*
     * --- Invariant 1b (dbf.md sec 8): record_length == 1 + sum(field lengths).
     * `sum_lens` already includes the +1 delete-flag byte. This is also how the
     * absence of a III+ NULL bitmap is confirmed (dbf.md sec 5).
     */
    if ((uint32_t)record_length != sum_lens)
        return teardown(tbl, -DBF_ERR_BAD_RECLEN);

    /*
     * The complete header and representable record extent are structural
     * requirements. Genuine III+ C03/C04 supersede the earlier inference that
     * every declared row must be physically complete before USE. Partial and
     * missing rows are distinguished during reads/navigation. Extra physical
     * rows remain outside the declared count (C06/C07).
     */
    filesz = pal->seek(pal, fd, 0, PAL_SEEK_END);
    if (filesz < 0)
        return teardown(tbl, -DBF_ERR_IO);
    /* Ref: dbf.md ss8 invariant 2; CLAUDE.md, The constitution: validate before multiplying,
     * including the RW record allocation below (initech-ptqc). */
    if (nrec > (UINT32_MAX - (uint32_t)header_length) / record_length)
        return teardown(tbl, -DBF_ERR_BAD_FILESZ);
    /* Genuine III+ C03/C04: a complete header may describe a partial or
     * missing final row. Distinguish those while reading, not during USE. */
    if ((uint32_t)filesz < header_length)
        return teardown(tbl, -DBF_ERR_BAD_FILESZ);

    /* All S1.1 invariants hold: capture the parsed values. */
    tbl->version       = ver;
    tbl->year          = hdr[DBF_HDR_YEAR_OFF];
    tbl->month         = hdr[DBF_HDR_MONTH_OFF];
    tbl->day           = hdr[DBF_HDR_DAY_OFF];
    tbl->nrec          = nrec;
    tbl->disk_nrec     = nrec;
    tbl->header_length = header_length;
    tbl->record_length = record_length;
    tbl->nfields       = nfields;
    tbl->term_extra    = (uint8_t)hdr_extra;

    /*
     * --- S1.3: allocate the reusable record buffer ---
     * Allocate record_length bytes from the PAL arena at open time.  Every call
     * to dbf_read_rec reuses this buffer (overwriting it), so xb_c/xb_m
     * pointers that reference it are invalidated by the next dbf_read_rec call.
     * Ref: dbf.h S1.3 "Record buffer lifetime" + dbf.md sec 6 (record_length).
     */
    {
        uint8_t *rb = (uint8_t *)pal_owned_alloc(pal, &tbl->owned, (uint32_t)record_length);
        if (!rb)
            return teardown(tbl, -DBF_ERR_NOMEM);
        tbl->rec_buf = rb;
    }

    /*
     * --- S1.2: field-descriptor array decode ---
     *
     * Now that nfields is known (from S1.1's scan-to-0x0D), allocate and fill
     * a dbf_field_t array. We re-read each descriptor from the PAL (the fd is
     * still open at an arbitrary position after the invariant checks). This is a
     * second pass over the same bytes; the S1.1 scan-loop results (nfields, the
     * record-length sum) are authoritative and are NOT re-derived here.
     *
     * For each descriptor at (DBF_HDR_SIZE + i * DECODE_STRIDE):
     *   - name   : 11 bytes (DBF_DESC_NAME_OFF) -> decode to first 0x00, store
     *              NUL-terminated in dbf_field_t.name (dbf.md sec 4 / sec 9).
     *   - type   : 1 byte  (DBF_DESC_TYPE_OFF)  -> ASCII char 'C'/'N'/'D'/'L'/'M';
     *              fail loud (DBF_ERR_BAD_TYPE) on any other value (dbf.md sec 5).
     *   - len    : 1 byte  (DBF_DESC_FIELD_LEN_OFF).
     *   - dec    : 1 byte  (DBF_DESC_DEC_COUNT_OFF).
     *
     * The DECODE_STRIDE constant is 32 normally; when built with
     * mutants/dbf-mutate-stride.patch it is 48 (the dBASE-7 stride) so every field after
     * the first is decoded from shifted bytes -> mismatch with the golden -> RED
     * (mutation hook, CLAUDE.md, The constitution).
     *
     * Ref: dbf.md sec 4/5/9; spec/ibase/dbf_format.h (all offset constants);
     *      plan S1.2 contract.
     */
    if (nfields > 0) {
        uint32_t n       = (uint32_t)nfields;
        uint32_t fsize   = n * (uint32_t)sizeof(dbf_field_t);
        dbf_field_t *fa  = (dbf_field_t *)pal_owned_alloc(tbl->pal, &tbl->owned, fsize);
        uint32_t fi;

        if (!fa)
            return teardown(tbl, -DBF_ERR_NOMEM);

        rt_memset(fa, 0, fsize);
        tbl->fields = fa;

        for (fi = 0u; fi < n; fi++) {
            int32_t doff = (int32_t)((uint32_t)DBF_HDR_SIZE + fi * DECODE_STRIDE);
            uint8_t dbuf[DBF_DESC_STRIDE];   /* always read 32 bytes (the real stride) */
            uint8_t ttype;
            uint32_t k;
            int nul_found;

            rc = read_exact(pal, fd, doff, dbuf, (uint32_t)DBF_DESC_STRIDE);
            if (rc != DBF_OK)
                return teardown(tbl, (rc == -DBF_ERR_SHORT) ? -DBF_ERR_SHORT : rc);

            /* Name: decode to first 0x00 in the 11-byte slot; ignore trailing
             * bytes (dbf.md sec 4 "Field name: read to first NUL; ignore
             * trailing garbage", sec 9). Store NUL-terminated in .name[]. */
            nul_found = 0;
            for (k = 0u; k < (uint32_t)DBF_DESC_NAME_SIZE; k++) {
                if (dbuf[DBF_DESC_NAME_OFF + k] == 0x00u) {
                    nul_found = 1;
                    break;
                }
                fa[fi].name[k] = (char)dbuf[DBF_DESC_NAME_OFF + k];
            }
            fa[fi].name[nul_found ? k : (uint32_t)DBF_DESC_NAME_SIZE] = '\0';

            /* Type: must be one of C/N/D/L/M (III+ only; dbf.md sec 5).
             * Any other byte fails loud (plan Sec 2.C; CLAUDE.md, The constitution). */
            ttype = dbuf[DBF_DESC_TYPE_OFF];
            if (ttype != (uint8_t)'C' && ttype != (uint8_t)'N' &&
                ttype != (uint8_t)'D' && ttype != (uint8_t)'L' &&
                ttype != (uint8_t)'M')
                return teardown(tbl, -DBF_ERR_BAD_TYPE);
            fa[fi].type = (char)ttype;

            /* Length and decimal count (dbf.md sec 4, offsets 0x10/0x11). */
            fa[fi].field_len  = dbuf[DBF_DESC_FIELD_LEN_OFF];
            fa[fi].dec_count  = dbuf[DBF_DESC_DEC_COUNT_OFF];
        }
    }

    /*
     * --- 7az.16: writable (read-write) USE path ---
     * For a read-write open (dbf_open_rw, want_writable=1) load every existing
     * record into the in-arena rec_region so the S1.5 mutation verbs + dbf_flush
     * (which operate on rec_region, not on disk-in-place) can run after a plain
     * USE. The bytes are copied verbatim from disk via read_exact (the same
     * primitive dbf_read_rec uses) -- no decode/re-encode round-trip, so the
     * records flush back byte-for-byte unless a verb changed them.
     * The mutants/dbf-mutate-openrw-ro.patch mutation hook drops the writable flag so the verbs
     * reject the table -> the RW-USE oracle goes RED (CLAUDE.md, The constitution; see hook below).
     */
    if (want_writable) {
        tbl->writable = 1u;
        /* Load the existing records from the ORIGINAL header_length offset (the
         * value parsed from disk; the records start there regardless of the
         * +1/+2 terminator form). Read BEFORE the header_length normalization
         * below so the offset is the on-disk one. */
        if (nrec > 0u) {
            uint32_t rlen   = (uint32_t)record_length;
            uint32_t total  = nrec * rlen;
            uint8_t *region;
            if (dbf_region_reserve(tbl, nrec, nrec) != DBF_OK)
                return teardown(tbl, -DBF_ERR_NOMEM);
            region = tbl->rec_region;
            uint32_t present=(uint32_t)filesz-header_length;
            if(present>total)present=total;
            rt_memset(region,' ',total);
            rc=present?read_exact(pal,fd,(int32_t)header_length,region,present):DBF_OK;
            if (rc != DBF_OK)
                return teardown(tbl, rc);
        } else {
            tbl->rec_region = (uint8_t *)0;
            tbl->rec_cap    = 0u;
        }

        /*
         * initech-jf8p (P1 fix): do NOT normalize tbl->header_length/term_extra
         * to the +1 form HERE. tbl->header_length/term_extra were already set
         * above (from the on-disk `header_length`/`hdr_extra` parsed at the top
         * of this function) to the TRUE on-disk geometry -- +1 or +2, whichever
         * this file genuinely uses (dbf.md sec 4; BANK/TAX are +2-form). That is
         * exactly what dbf_read_rec needs: it ALWAYS reads a record straight
         * from disk (read_exact on tbl->fd), never from rec_region, so its
         * rec_off computation must match the bytes ON DISK RIGHT NOW.
         *
         * The bug (pre-fix): this block used to overwrite tbl->header_length to
         * the FUTURE +1-form value (DBF_HDR_SIZE + descbytes + 1) immediately at
         * open time, before any dbf_flush had actually rewritten the file. For a
         * +2-form file (BANK.DBF, TAX.DBF) that made tbl->header_length ONE BYTE
         * SHORT of the true record offset. dbf_read_rec then landed on the +2
         * terminator's extra 0x00 padding byte, read it as the delete flag (not
         * 0x20/0x2A), and failed loud with -DBF_ERR_BAD_REC for EVERY record --
         * even though the records were captured correctly into rec_region just
         * above (read from the correct, un-normalized `header_length` local).
         * dbf_open (read-only) never runs this branch at all, which is why only
         * the RW-USE path (7az.16) was broken -- proof the write-path
         * normalization, not the record-decode logic, was the culprit.
         *
         * The line's LEGITIMATE purpose -- keeping the table self-consistent
         * with what dbf_flush is about to write, since dbf_flush ALWAYS emits
         * exactly one 0x0D terminator (the +1 form; dbf.md sec 4) regardless of
         * the file's original convention -- still needs to happen, just not yet:
         * dbf_flush itself now computes the +1-form header_length from
         * tbl->nfields (not from tbl->header_length) and updates
         * tbl->header_length/term_extra AFTER a successful write (see dbf_flush
         * below). That keeps a same-handle dbf_read_rec correct both BEFORE and
         * AFTER a flush, matching the already-locked contract in dbf.h
         * dbf_open_rw: "normalized to the +1 ... form ON FLUSH; the records
         * loaded here come from the original (possibly +2-form) header_length
         * offset, so the normalization is loss-free."
         * Ref: dbf.md sec 4 (+1/+2 forms); dbf.h dbf_open_rw contract;
         *      dbf_flush (the +1 emitter, below); bead initech-jf8p.
         */
    }

    *out = tbl;
    return DBF_OK;
}

/*
 * dbf_open: open an existing .dbf read-only. Thin wrapper over dbf_open_common
 * (PAL_RD, want_writable=0). The shared parse path keeps dbf_open and dbf_open_rw
 * from drifting (CLAUDE.md, The constitution / 7az.16 contract).
 */
int dbf_open(ibase_pal_t *pal, const char *name, dbf_table **out)
{
    ibase_ovl_validate_pal(pal);
    return dbf_open_common(pal, name, out, PAL_RD, /*want_writable=*/0);
}

/*
 * dbf_open_rw: open an existing .dbf read-write (7az.16). Same parse + validation
 * as dbf_open, but opens PAL_RDWR, loads the on-disk records into rec_region, and
 * sets the writable flag so REPLACE/APPEND/DELETE/RECALL/PACK/ZAP + dbf_flush work
 * after a plain USE -- no dbf_create / wa_adopt_table seam required.
 * Fails loud (CLAUDE.md, The constitution) on a missing/unopenable file (teardown -> -DBF_ERR_IO) or a
 * malformed header, identically to dbf_open.
 */
int dbf_open_rw(ibase_pal_t *pal, const char *name, dbf_table **out)
{
    ibase_ovl_validate_pal(pal);
    return dbf_open_common(pal, name, out, PAL_RDWR, /*want_writable=*/1);
}

int dbf_close(dbf_table *tbl)
{
    if (!tbl)
        return DBF_OK;
    return teardown(tbl, DBF_OK);
}

/* ---- accessors (pure reads of values captured at open) ---- */

uint8_t  dbf_version(const dbf_table *t)       { return t->version; }
uint8_t  dbf_year(const dbf_table *t)          { return t->year; }
uint8_t  dbf_month(const dbf_table *t)         { return t->month; }
uint8_t  dbf_day(const dbf_table *t)           { return t->day; }
uint32_t dbf_nrec(const dbf_table *t)          { return t->nrec; }
uint16_t dbf_header_length(const dbf_table *t) { return t->header_length; }
uint16_t dbf_record_length(const dbf_table *t) { return t->record_length; }
uint16_t dbf_nfields(const dbf_table *t)       { return t->nfields; }
uint8_t  dbf_term_extra(const dbf_table *t)    { return t->term_extra; }
int      dbf_has_memo(const dbf_table *t)
{
    return (t->version & 0x80u) ? 1 : 0;   /* dbf.md sec 3: bit 7 = has memo */
}

/*
 * dbf_field: return a pointer to the i-th decoded field descriptor (S1.2).
 *
 * Returns NULL for out-of-range i (i < 0 or i >= nfields). This signals a
 * programming error (fail loud at the call site: callers must not pass a NULL
 * return as a valid descriptor, CLAUDE.md, The constitution).
 *
 * The returned pointer is owned by the table and is valid until dbf_close.
 * The fields array is populated during dbf_open (S1.2 decode pass); if a table
 * has zero fields (theoretically impossible after the nfields==0 invariant in
 * S1.1, but defensively handled) tbl->fields is NULL and this returns NULL.
 *
 * Ref: dbf.h dbf_field_t; dbf.md sec 4/9; plan S1.2 contract.
 */
const dbf_field_t *dbf_field(const dbf_table *t, int i)
{
    if (!t || !t->fields)
        return (const dbf_field_t *)0;
    if (i < 0 || (uint32_t)i >= (uint32_t)t->nfields)
        return (const dbf_field_t *)0;
    return &t->fields[i];
}

/*
 * dbf_read_rec: read and decode one record by 1-based record number (S1.3).
 *
 * 1-based convention: recno 1 is the first data record, stored at byte offset
 * header_length + 0*record_length (i.e. the 0-based index is recno-1).
 * Confirmed by dbf_ref.py iter_records (yields i=0 for the first record).
 *
 * Record layout (dbf.md sec 6):
 *   byte 0            : delete flag (0x20 live, 0x2A deleted)
 *   bytes 1..reclen-1 : field data packed in descriptor order, no separators
 *
 * Field decode (dbf.md sec 5; dbf_ref.py decode_field() for each type):
 *   C  -> xb_c(ptr, field_len) -- raw bytes in rec_buf including trailing spaces.
 *   N  -> xb_n(dec_parse(raw, field_len)) -- dec_parse handles spaces -> 0.0.
 *   D  -> xb_d(jdn_from_ymd) for valid date; xb_u() for blank(8 spaces)/"00000000".
 *   L  -> xb_l(1) T/t/Y/y; xb_l(0) F/f/N/n; xb_u() '?'/space; else BAD_REC.
 *   M  -> xb_m(ptr, 10) block>0; xb_u() block==0 / blanks. S2.1 reads .dbt.
 *
 * Mutation hook (mutants/dbf-mutate-recoff.patch): adds REC_OFFSET_EXTRA (=1 when mutant) to
 * the file seek offset, so field data is read from byte 1 of the record onward
 * (the delete-flag byte is consumed into field 0 rather than the flag slot, and
 * every subsequent field byte is shifted). All decoded values diverge -> RED.
 * The mutant build still opens correctly (dbf_open is unchanged); only
 * dbf_read_rec is perturbed. The extra offset is applied to the byte address
 * passed to read_exact, not to the record-length count.
 *
 * Ref (CLAUDE.md, The constitution):
 *   - dbf.md sec 5 (C/N/D/L/M on-disk encodings; blank date; L uninitialised).
 *   - dbf.md sec 6 (record layout; delete flag 0x20/0x2A).
 *   - spec/ibase/dbf_format.h (DBF_REC_DELETE_LIVE, DBF_REC_DELETE_DELETED,
 *     DBF_REC_FLAG_SIZE=1).
 *   - rt.h dec_parse (all-spaces -> 0.0), jdn_from_ymd (Y,M,D -> JDN).
 *   - value.h xb_c/xb_n/xb_d/xb_l/xb_m/xb_u.
 *   - dbf_ref.py decode_field() for C/N/D/L/M field-by-field agreement.
 */
static int dbf_read_rec_impl(dbf_table *tbl, uint32_t recno,
                 xb_val *out, int *deleted,int physical)
{
    int32_t     rec_off;     /* byte offset of this record's first byte (delete flag) */
    int32_t     field_off;   /* running offset into rec_buf for each field */
    uint8_t     del_flag;
    uint32_t    fi;
    int         rc;

    if (!tbl || !out)
        return -DBF_ERR_IO;

    /* Validate 1-based recno: must be in [1, nrec]. dbf.h S1.3 contract.
     * Ref: dbf.md sec 9 "header nrec is authoritative for reading". */
    if (recno < 1u || (!physical && recno > tbl->nrec))
        return -DBF_ERR_BAD_RECNO;

    /* Compute the byte offset of this record's first byte (the delete flag).
     * recno 1 -> header_length + 0*record_length; recno k -> + (k-1)*record_length.
     * Ref: dbf.md sec 6 "Record k begins at header_length + k*record_length" (0-based k).
     * The REC_OFFSET_EXTRA mutation shifts this by +1 byte (mutants/dbf-mutate-recoff.patch). */
    rec_off = (int32_t)((uint32_t)tbl->header_length
                        + (recno - 1u) * (uint32_t)tbl->record_length
                        + REC_OFFSET_EXTRA);

    /* Read the entire record into the reusable rec_buf.
     * read_exact seeks to rec_off and reads record_length bytes. */
    tbl->raw_recno=0;
    if(tbl->writable && tbl->rec_region && !physical && recno>tbl->disk_nrec) {
        /* Appended and not flushed yet: the arena is the only copy. */
        rt_memcpy(tbl->rec_buf,tbl->rec_region+(recno-1u)*(uint32_t)tbl->record_length,tbl->record_length);
        rc=tbl->record_length;
    } else {
        if(tbl->pal->seek(tbl->pal,tbl->fd,rec_off,PAL_SEEK_SET)!=rec_off)return -DBF_ERR_IO;
        rc=tbl->pal->read(tbl->pal,tbl->fd,tbl->rec_buf,tbl->record_length);
    }
    if(rc<0)return -DBF_ERR_IO;
    if(rc==0 || (rc==1 && tbl->rec_buf[0]==0x1a))return -DBF_ERR_BAD_RECNO;
    if(rc<tbl->record_length){
        int32_t end=tbl->pal->seek(tbl->pal,tbl->fd,0,PAL_SEEK_END);
        if(end<0 || end!=rec_off+rc)return -DBF_ERR_IO;
        rt_memset(tbl->rec_buf+rc,' ',tbl->record_length-(uint32_t)rc);
    }
    tbl->raw_recno=recno;tbl->raw_length=(uint16_t)rc;

    /* Delete flag is the first byte of the record (rec_buf[0]).
     * 0x20 = live, 0x2A = deleted; any other byte is corrupt data -> fail loud.
     * Ref: dbf.md sec 6; spec/ibase/dbf_format.h DBF_REC_DELETE_LIVE/_DELETED. */
    del_flag = tbl->rec_buf[0];
    if (del_flag == (uint8_t)DBF_REC_DELETE_LIVE) {
        if (deleted) *deleted = 0;
    } else if (del_flag == (uint8_t)DBF_REC_DELETE_DELETED) {
        if (deleted) *deleted = 1;
    } else {
        /* Corrupt record: delete flag is neither 0x20 nor 0x2A. Fail loud
         * (CLAUDE.md, The constitution). A silently-wrong delete-flag interpretation corrupts pack/zap. */
        return -DBF_ERR_BAD_REC;
    }

    /* Decode each field in descriptor order.
     * Field data starts at rec_buf[DBF_REC_FLAG_SIZE] (= rec_buf[1]).
     * Each field occupies exactly field_len bytes, packed with no separator.
     * Ref: dbf.md sec 6. */
    field_off = (int32_t)DBF_REC_FLAG_SIZE;

    for (fi = 0u; fi < (uint32_t)tbl->nfields; fi++) {
        const dbf_field_t *fd = &tbl->fields[fi];
        uint8_t *raw = tbl->rec_buf + (uint32_t)field_off;
        uint8_t  flen = fd->field_len;
        char     ftype = fd->type;

        switch ((unsigned char)ftype) {

        case (unsigned char)'C':
            /*
             * Character: raw bytes in rec_buf, left-justified, space-padded.
             * We expose the FULL field_len bytes (including trailing spaces)
             * as xb_c so that the round-trip (S1.4) is lossless. Trimming is
             * the evaluator's job (S3.3). Pointer into rec_buf; valid until
             * the next dbf_read_rec call. Ref: dbf.md sec 5 C; dbf_ref.py
             * decode_field('C') -> rstrip but that is display-only.
             */
            out[fi] = xb_c((const char *)raw, (uint16_t)flen);
            break;

        case (unsigned char)'N':
            /*
             * Numeric: right-justified ASCII decimal. dec_parse skips leading/
             * trailing spaces and returns 0.0 for all-spaces (blank N field).
             * All-asterisk overflow fields: non-digit char -> dec_parse returns
             * 0.0 (rt.h: "malformed input -> some double"). This matches the
             * blank/overflow fallback of dbf_ref.py decode_field('N') -> None.
             * Ref: dbf.md sec 5 N; rt.h dec_parse; dbf_ref.py.
             */
            {
                uint32_t k = 0u;
                while (k < (uint32_t)flen && raw[k] == (uint8_t)' ') k++;
                /* An overflowed field ("****", the stars_fill of
                 * xbase_coercion.json) reads back in real III+ as the
                 * largest double, 1.7976931348623157E308: ? SMALL prints
                 * "****", SMALL = 0 is .F., SMALL/10^300 = 179769313.49, and
                 * VAL("****") is the same value (datatype-mint DT1 B4-B6,
                 * DT2 F2, DT5 I1/I2/I7). Decoding it as 0.0 presented an
                 * overflow as an ordinary zero (audit 2026-10-23-ibase L006;
                 * initech-ylqs). dec_format star-fills it at any width. */
                if (k < (uint32_t)flen && raw[k] == (uint8_t)'*') {
                    out[fi] = xb_n(1.7976931348623157e308);
                    break;
                }
                out[fi] = xb_n(dec_parse((const char *)raw, (int)flen));
            }
            break;

        case (unsigned char)'D':
            /*
             * Date: 8 ASCII chars YYYYMMDD. Blank (8 spaces) or "00000000" ->
             * xb_u(). Valid non-blank date -> xb_d(jdn_from_ymd(y,m,d)).
             * Ref: dbf.md sec 5 D "8 spaces = blank/empty; 00000000 not valid".
             * dbf_ref.py decode_field('D') returns "" for blank; xb_u() is the
             * typed-model equivalent (no blank-date sentinel in xb_type).
             *
             * Blank detection: if raw[0] is a space (0x20) we treat the whole
             * field as blank (all 8 spaces; a partial-blank date is malformed
             * but we treat it as blank rather than failing to avoid unnecessary
             * halt on uncommon edge cases). "00000000" check: if all 8 chars
             * are '0', also treat as xb_u() (dbf.md sec 5 D explicit rule).
             */
            {
                int32_t y, m, d;
                int is_blank, is_zero;
                int32_t jdn;

                /* Blank check: first byte is a space. */
                is_blank = (raw[0] == (uint8_t)' ');
                /* Zero-date check: "00000000" -- all ASCII zeros. */
                is_zero = (raw[0] == (uint8_t)'0' &&
                           raw[1] == (uint8_t)'0' &&
                           raw[2] == (uint8_t)'0' &&
                           raw[3] == (uint8_t)'0' &&
                           raw[4] == (uint8_t)'0' &&
                           raw[5] == (uint8_t)'0' &&
                           raw[6] == (uint8_t)'0' &&
                           raw[7] == (uint8_t)'0');

                if (is_blank || is_zero) {
                    /* A blank D field is still a Date in real III+:
                     * TYPE("WHEN") = "D", DTOC() and date arithmetic work,
                     * and INDEX ON WHEN keys it (datatype-mint DT3 G8-G10,
                     * BLANKDAT.NDX). It is the interpreter's one blank date,
                     * xb_d(0.0) (value.h xb_date_blank). XB_U here made
                     * INDEX ON <date> fail with #9 (audit 2026-10-23-ibase
                     * L016; initech-ylqs). */
                    out[fi] = xb_d(0.0);
                } else {
                    /* Parse YYYYMMDD from ASCII digits. dec_parse on 4-char
                     * slice gives the integer year; same for month and day. */
                    y = (int32_t)dec_parse((const char *)raw,     4);
                    m = (int32_t)dec_parse((const char *)raw + 4, 2);
                    d = (int32_t)dec_parse((const char *)raw + 6, 2);
                    jdn = jdn_from_ymd(y, m, d);
                    out[fi] = xb_d((double)jdn);
                }
            }
            break;

        case (unsigned char)'L':
            /*
             * Logical: 1 byte. T/t/Y/y -> xb_l(1); F/f/N/n -> xb_l(0);
             * space (0x20) -> xb_l(0); '?' (0x3F) -> xb_u() (uninitialised).
             * Any other byte reads .F., as genuine III+ lists the '.' that
             * APPEND FROM ... DELIMITED stores for ".T."
             * (audit-captures/initech-204m7-text).
             * Ref: dbf.md sec 5 L; dbf_ref.py decode_field('L').
             * Note: corpus fixtures only exhibit T and F (no '?' seen in
             * TRAVEL.DBF PAID column), but we handle all defined values.
             */
            {
                uint8_t lb = raw[0];
                if (lb == (uint8_t)'T' || lb == (uint8_t)'t' ||
                    lb == (uint8_t)'Y' || lb == (uint8_t)'y') {
                    out[fi] = xb_l(1);
                } else if (lb == (uint8_t)'?') {
                    out[fi] = xb_u();   /* uninitialised L field */
                } else {
                    /* Blank, as APPEND BLANK writes it: genuine III+ lists
                     * and displays it as .F., TYPE() is "L" and .NOT. of it
                     * is .T. (audit-captures/initech-zifav). */
                    out[fi] = xb_l(0);
                }
            }
            break;

        case (unsigned char)'M':
            /*
             * Memo pointer: 10-byte right-justified ASCII decimal block number.
             * S1.3->S2.1 boundary: the .dbt is NOT read here.
             * Block 0 or all-blank field -> xb_u() (no memo for this record).
             * Block > 0 -> xb_m(raw, 10): pointer into rec_buf; S2.1 uses
             *   dec_parse(ptr, 10) to recover the block number and open .dbt.
             * Ref: dbf.md sec 5 M "block 0 or blanks = no memo";
             *      dbf_ref.py decode_field('M') -> 0 for blank/zero.
             *
             * GATED: "10 blanks" vs right-justified "0" both mean no-memo;
             * both are treated as xb_u() here. [dbf.md sec 5 M note]
             */
            {
                double block_num = dec_parse((const char *)raw, 10);
                if (block_num <= 0.5) {   /* block 0 or blank (dec_parse -> 0.0) */
                    out[fi] = xb_u();
                } else {
                    out[fi] = xb_m((const char *)raw, 10u);
                }
            }
            break;

        default:
            /* Should never reach here: dbf_open rejects non-C/N/D/L/M types
             * with DBF_ERR_BAD_TYPE. If somehow reached, fail loud (CLAUDE.md, The constitution). */
            return -DBF_ERR_BAD_REC;
        }

        field_off += (int32_t)flen;
    }

    return DBF_OK;
}

int dbf_read_rec(dbf_table *tbl,uint32_t recno,xb_val *out,int *deleted)
{
    return dbf_read_rec_impl(tbl,recno,out,deleted,0);
}
int dbf_read_first_physical(dbf_table *tbl,xb_val *out,int *deleted)
{
    return dbf_read_rec_impl(tbl,1,out,deleted,1);
}
/* Physical field bytes from the last decoded row. LIST must not fabricate
 * missing digits or padding in the partial-row C03 capture. */
int dbf_field_bytes(const dbf_table *tbl,uint32_t recno,const dbf_field_t *field,
                    const uint8_t **bytes,uint16_t *length)
{
    uint32_t off=1;unsigned i;
    if(tbl->raw_recno!=recno)return -DBF_ERR_BAD_RECNO;
    for(i=0;i<tbl->nfields;i++){
        if(field==&tbl->fields[i]){
            uint32_t n=tbl->raw_length>off?tbl->raw_length-off:0;
            if(n>field->field_len)n=field->field_len;
            *bytes=tbl->rec_buf+off;*length=(uint16_t)n;return DBF_OK;
        }
        off+=tbl->fields[i].field_len;
    }
    return -DBF_ERR_BAD_TYPE;
}

/* ======================================================================== */
/* S1.4: deterministic write + round-trip                                   */
/*                                                                          */
/* Write model: build-in-arena, flush-to-disk (dbf.h S1.4 note). dbf_create  */
/* lays out the header + descriptor metadata + opens the file; records are    */
/* formatted into an arena record region by dbf_append_rec; dbf_flush         */
/* serializes the whole image in one deterministic byte stream (CLAUDE.md, The constitution).     */
/*                                                                          */
/* Determinism (CLAUDE.md, The constitution): no malloc-address or wall-clock leakage. The only   */
/* date is pal->today() (INJECTABLE). Every NORMALIZE byte                    */
/* (spec/ibase/dbf_normalization.json) is written 0x00. Same inputs + same    */
/* injected date => byte-identical file every run.                            */
/* ======================================================================== */

/*
 * fmt_field: format one xb_val `v` into `dst[0..flen-1]` per the field type
 * `ftype`/`dec` (dbf.md sec 5 on-disk encodings). `dst` is exactly flen bytes.
 *
 *   C : raw bytes of an xb_c/xb_m payload, left-justified, space-padded to flen
 *       (truncated if longer). xb_u / wrong type -> all spaces.
 *   N : right-justified ASCII via dec_format_fit(value, flen, dec); sacrifice
 *       decimals before '*'-fill (real III+ DT2 F12/F13). Wrong type -> blanks.
 *   D : 8-char YYYYMMDD from the JDN in an xb_d. xb_u / wrong type -> 8 spaces
 *       (blank date). (flen is always 8 for D, asserted at create.)
 *   L : 'T' for a true xb_l, 'F' for false. xb_u -> '?'. (flen is always 1.)
 *   M : 10-byte right-justified ASCII block number. xb_m payload carries the
 *       raw 10-byte pointer (copied verbatim); xb_n carries a numeric block
 *       number (formatted right-justified, 0-padded? no -- space-padded per
 *       dbf.md sec 5 M "right-justified, space-padded"). xb_u / 0 -> 10 spaces
 *       (no memo). (flen is always 10 for M.)
 *
 * Ref: dbf.md sec 5 (C/N/D/L/M encodings); rt.h dec_format; value.h xb_val.
 */
static void fmt_field(uint8_t *dst, uint8_t flen, char ftype, uint8_t dec,
                      const xb_val *v)
{
    uint32_t i;

    switch ((unsigned char)ftype) {

    case (unsigned char)'C': {
        /* Left-justified, space-padded (dbf.md sec 5 C). */
        rt_memset(dst, ' ', (uint32_t)flen);
        if (v && (v->t == XB_C || v->t == XB_M) && v->u.c.p) {
            uint32_t n = (uint32_t)v->u.c.len;
            if (n > (uint32_t)flen)
                n = (uint32_t)flen;   /* truncate to field width */
            rt_memcpy(dst, v->u.c.p, n);
        }
        break;
    }

    case (unsigned char)'N': {
        /* Shared APPEND/REPLACE precision-reducing codec (DT2 F12/F13).
         * Blank/wrong -> spaces. */
        if (v && v->t == XB_N) {
            (void)dec_format_fit(v->u.n, (int)flen, (int)dec, (char *)dst, 2);
        } else {
            rt_memset(dst, ' ', (uint32_t)flen);   /* blank numeric */
        }
        break;
    }

    case (unsigned char)'D': {
        /* 8-char YYYYMMDD from the JDN; blank (8 spaces) for the blank date
         * (xb_d(0.0), value.h xb_date_blank -- what a blank D field now reads
         * as, so SORT/TOTAL/COPY rows carry it here), xb_u or a wrong type.
         * dbf.md sec 5 D; xbase_coercion.json D "blank":"8 spaces".
         * flen is 8 (create-asserted). initech-ylqs. */
        if (v && v->t == XB_D && !xb_date_blank(v->u.d)) {
            int32_t y, m, d;
            char    buf[8];
            ymd_from_jdn((int32_t)v->u.d, &y, &m, &d);
            /* YYYY MM DD as zero-padded ASCII (no separators). dec_format would
             * right-justify with spaces; dates need leading zeros, so emit
             * digits directly. */
            buf[0] = (char)('0' + (int)((y / 1000) % 10));
            buf[1] = (char)('0' + (int)((y / 100) % 10));
            buf[2] = (char)('0' + (int)((y / 10) % 10));
            buf[3] = (char)('0' + (int)(y % 10));
            buf[4] = (char)('0' + (int)((m / 10) % 10));
            buf[5] = (char)('0' + (int)(m % 10));
            buf[6] = (char)('0' + (int)((d / 10) % 10));
            buf[7] = (char)('0' + (int)(d % 10));
            for (i = 0; i < 8u && i < (uint32_t)flen; i++)
                dst[i] = (uint8_t)buf[i];
            for (; i < (uint32_t)flen; i++)
                dst[i] = (uint8_t)' ';
        } else {
            rt_memset(dst, ' ', (uint32_t)flen);   /* blank date */
        }
        break;
    }

    case (unsigned char)'L': {
        /* One byte: 'T'/'F'; xb_u -> '?'. dbf.md sec 5 L. flen is 1. */
        uint8_t b;
        if (v && v->t == XB_L)
            b = v->u.l ? (uint8_t)'T' : (uint8_t)'F';
        else
            b = (uint8_t)'?';   /* uninitialised */
        rt_memset(dst, ' ', (uint32_t)flen);
        if (flen >= 1u)
            dst[0] = b;
        break;
    }

    case (unsigned char)'M': {
        /* 10-byte right-justified ASCII block number; blank (10 spaces) for
         * xb_u / no memo. dbf.md sec 5 M. flen is 10 (create-asserted).
         *   xb_m: copy the raw 10-byte pointer verbatim (round-trips the
         *         on-disk pointer the reader handed back).
         *   xb_n: format the numeric block number right-justified.
         *   xb_u/other: 10 spaces (no memo). */
        rt_memset(dst, ' ', (uint32_t)flen);
        if (v && v->t == XB_M && v->u.c.p) {
            uint32_t n = (uint32_t)v->u.c.len;
            if (n > (uint32_t)flen)
                n = (uint32_t)flen;
            /* right-justify the raw pointer bytes (already right-justified on
             * disk, but copy into the low `n` bytes to be safe). */
            rt_memcpy(dst + ((uint32_t)flen - n), v->u.c.p, n);
        } else if (v && v->t == XB_N && v->u.n >= 0.5) {
            (void)dec_format(v->u.n, (int)flen, 0, (char *)dst);
        }
        /* else: 10 spaces -> no memo */
        break;
    }

    default:
        /* dbf_create rejects non-C/N/D/L/M types; fail safe with spaces. */
        rt_memset(dst, ' ', (uint32_t)flen);
        break;
    }
}

/* Resident, with dbf_new_slot and dbf_append_rec: the structure editor
 * (cmd/struct.c, resident) creates and fills tables itself; COPY, SORT and
 * TOTAL call them from the file overlay. */
int dbf_create(ibase_pal_t *pal, const char *name,
               const dbf_field_spec *fields, int nfields, dbf_table **out)
{
    ibase_ovl_validate_pal(pal);
    dbf_table  *tbl;
    pal_fd      fd;
    uint32_t    sum_lens;     /* 1 + sum(field lengths) */
    uint32_t    hdr_len;      /* DBF_HDR_SIZE + 32*nfields + 1 (the +1 form) */
    int         has_memo;
    int         fi;

    if (out)
        *out = (dbf_table *)0;
    if (!pal || !name || !fields || !out)
        return -DBF_ERR_IO;
    if (nfields < 1 || nfields > DBF_MAX_FIELDS)
        return -DBF_ERR_TOO_MANY;

    /* Validate the schema BEFORE touching the arena/file (fail loud, CLAUDE.md, The constitution). */
    sum_lens = (uint32_t)DBF_REC_FLAG_SIZE;
    has_memo = 0;
    for (fi = 0; fi < nfields; fi++) {
        char    t   = fields[fi].type;
        uint8_t len = fields[fi].field_len;
        uint8_t dec = fields[fi].dec;

        switch ((unsigned char)t) {
        case (unsigned char)'C':
            if (len < 1u || dec != 0u) return -DBF_ERR_BAD_TYPE;
            break;
        case (unsigned char)'N':
            if (len < 1u) return -DBF_ERR_BAD_RECLEN;
            /* dec must leave room for at least one integer digit + '.' when >0;
             * dbf.md sec 5 N: width includes sign + '.'. Be permissive on the
             * exact split (dec_format '*'-fills overflow), require dec < len. */
            if (dec != 0u && (uint32_t)dec + 1u >= (uint32_t)len)
                return -DBF_ERR_BAD_RECLEN;
            break;
        case (unsigned char)'D':
            if (len != 8u || dec != 0u) return -DBF_ERR_BAD_TYPE;
            break;
        case (unsigned char)'L':
            if (len != 1u || dec != 0u) return -DBF_ERR_BAD_TYPE;
            break;
        case (unsigned char)'M':
            if (len != 10u || dec != 0u) return -DBF_ERR_BAD_TYPE;
            has_memo = 1;
            break;
        default:
            return -DBF_ERR_BAD_TYPE;   /* III+ only (plan Sec 2.C) */
        }
        sum_lens += (uint32_t)len;
    }

    /* record_length and header_length must fit in u16 (the header stores them
     * as u16 LE; dbf.md sec 2). */
    if (sum_lens > 0xFFFFu)
        return -DBF_ERR_BAD_RECLEN;
    hdr_len = (uint32_t)DBF_HDR_SIZE + (uint32_t)DBF_DESC_STRIDE * (uint32_t)nfields + 1u;
    if (hdr_len > 0xFFFFu)
        return -DBF_ERR_BAD_HDRLEN;

    /* Independently owned table; teardown releases this owner only. */
    tbl  = (dbf_table *)pal->acquire(pal, (uint32_t)sizeof(*tbl));
    if (!tbl)
        return -DBF_ERR_NOMEM;
    rt_memset(tbl, 0, (uint32_t)sizeof(*tbl));
    tbl->pal  = pal;
    if (rt_strlen(name) >= sizeof(tbl->name)) { pal->release(pal, tbl); return -DBF_ERR_IO; }
    rt_memcpy(tbl->name, name, rt_strlen(name) + 1u);
    tbl->fd   = -1;

    /* Capture header values. Version 0x83 iff any memo field, else 0x03
     * (dbf.md sec 3). NORMALIZE bytes are emitted at flush time as 0x00. */
    tbl->version       = has_memo ? (uint8_t)DBF_VERSION_WITH_MEMO
                                  : (uint8_t)DBF_VERSION_NO_MEMO;
    tbl->nrec          = 0u;
    tbl->disk_nrec     = 0u;
    tbl->record_length = (uint16_t)sum_lens;
    tbl->header_length = (uint16_t)hdr_len;
    tbl->nfields       = (uint16_t)nfields;
    tbl->term_extra    = 1u;   /* S1.4 always emits the +1 (lone 0x0D) form */
    tbl->writable      = 1u;

    /* Injected last-update date (INJECTABLE clock; CLAUDE.md, The constitution). */
    pal->today(pal, &tbl->year, &tbl->month, &tbl->day);

    /* Decode the schema into the dbf_field_t array (same shape S1.2 builds). */
    {
        uint32_t fsize  = (uint32_t)nfields * (uint32_t)sizeof(dbf_field_t);
        dbf_field_t *fa = (dbf_field_t *)pal_owned_alloc(pal, &tbl->owned, fsize);
        if (!fa)
            return teardown(tbl, -DBF_ERR_NOMEM);
        rt_memset(fa, 0, fsize);
        tbl->fields = fa;

        for (fi = 0; fi < nfields; fi++) {
            const char *nm = fields[fi].name;
            uint32_t k;
            /* Copy name to first NUL, max DBF_DESC_NAME_SIZE-1 usable bytes, then
             * NUL-terminate. dbf.md sec 4 (up to 10 usable + NUL). */
            for (k = 0u; nm && nm[k] != '\0' &&
                         k < (uint32_t)(DBF_DESC_NAME_SIZE - 1); k++)
                fa[fi].name[k] = nm[k];
            fa[fi].name[k] = '\0';
            fa[fi].type      = fields[fi].type;
            fa[fi].field_len = fields[fi].field_len;
            fa[fi].dec_count = fields[fi].dec;
        }
    }

    /* Allocate the reusable record-read buffer (record_length bytes) so the
     * table can be read back (dbf_read_rec) after flush without re-open. */
    {
        uint8_t *rb = (uint8_t *)pal_owned_alloc(pal, &tbl->owned, (uint32_t)tbl->record_length);
        if (!rb)
            return teardown(tbl, -DBF_ERR_NOMEM);
        tbl->rec_buf = rb;
    }

    /* Retain an existing readable file until flush publishes a full stage. */
    fd = pal->open(pal, name, PAL_RDWR);
    if (fd < 0 && fd != -PAL_ENOENT)
        return teardown(tbl, -DBF_ERR_IO);
    tbl->fd = fd < 0 ? -1 : fd;

    /* The record region is allocated lazily on the first append (we do not know
     * the record count at create time). rec_region stays NULL until then. */
    tbl->rec_region = (uint8_t *)0;
    tbl->rec_cap    = 0u;

    *out = tbl;
    return DBF_OK;
}

/* The next record slot of a table built by dbf_create, or 0 with *rc set. */
static uint8_t *dbf_new_slot(dbf_table *tbl, int *rc)
{
    if (!tbl->writable) {
        *rc = -DBF_ERR_IO;    /* read-only (dbf_open) table */
        return (uint8_t *)0;
    }
    if (tbl->nrec >= DBF_MAX_RECS) {
        *rc = -DBF_ERR_TOO_MANY;
        return (uint8_t *)0;
    }

    /* Grow the record region if needed (dbf_region_reserve). */
    *rc = dbf_region_grow(tbl);
    if (*rc != DBF_OK)
        return (uint8_t *)0;
    return tbl->rec_region + tbl->nrec * (uint32_t)tbl->record_length;
}

int dbf_append_rec(dbf_table *tbl, const xb_val *in, int deleted)
{
    uint8_t  *rec;
    uint32_t  field_off;
    uint32_t  fi;
    int       rc = DBF_OK;

    if (!tbl || !in)
        return -DBF_ERR_IO;
    rec = dbf_new_slot(tbl, &rc);
    if (!rec)
        return rc;

    /* Delete flag (dbf.md sec 6). */
    rec[0] = deleted ? (uint8_t)DBF_REC_DELETE_DELETED
                     : (uint8_t)DBF_REC_DELETE_LIVE;

    /* Format each field in descriptor order, packed with no separators. */
    field_off = (uint32_t)DBF_REC_FLAG_SIZE;
    for (fi = 0u; fi < (uint32_t)tbl->nfields; fi++) {
        const dbf_field_t *f = &tbl->fields[fi];
        fmt_field(rec + field_off, f->field_len, f->type, f->dec_count, &in[fi]);
        field_off += (uint32_t)f->field_len;
    }

    tbl->nrec++;
    return DBF_OK;
}

/* Review capture relation-sort: SORT keeps a row's deletion mark and the
 * blanks of an empty numeric or logical field, so the row is copied as it
 * was read (a short physical row was already padded with blanks). */
IBASE_OVL_TEXT(file) int dbf_append_copy(dbf_table *tbl, const dbf_table *src, uint32_t recno)
{
    uint8_t *rec;
    int      rc = DBF_OK;

    if (!tbl || !src || src->raw_recno != recno ||
        tbl->record_length != src->record_length)
        return -DBF_ERR_IO;
    rec = dbf_new_slot(tbl, &rc);
    if (!rec)
        return rc;
    rt_memcpy(rec, src->rec_buf, (uint32_t)tbl->record_length);
    tbl->nrec++;
    return DBF_OK;
}

/* Ref: PAL write contract: shorts mean device full. DBASE.MSG #56.
 * Device fault wording is authored, no local reference. */
static int write_result(int32_t wr, uint32_t n)
{
    if (wr == (int32_t)n) return DBF_OK;
    if (wr == -PAL_ENOSPC || wr >= 0) return -DBF_ERR_NOSPC;
    if (wr == -PAL_EACCES) return -DBF_ERR_ACCESS;
    return -DBF_ERR_WRITE;
}

const char *dbf_name(const dbf_table *tbl) { return tbl ? tbl->name : ""; }
void dbf_name_drive(dbf_table *tbl, int drive)
{ if (rt_strlen(tbl->name) + 3u <= sizeof tbl->name) ibase_name_drive(tbl->name, drive); }

static int dbf_serialize(dbf_table *tbl, pal_fd fd)
{
    uint8_t   hdr[DBF_HDR_SIZE];
    uint8_t   desc[DBF_DESC_STRIDE];
    uint8_t   term;
    uint8_t   eof;
    int32_t   pos;
    int32_t   wr;
    uint32_t  fi;
    uint8_t   memo_bit;
    uint32_t  flush_hdrlen;   /* the +1-form header_length THIS flush writes */

    if (!tbl)
        return -DBF_ERR_IO;
    if (tbl->write_failed) return -DBF_ERR_WRITE;
    if (!tbl->writable)
        return -DBF_ERR_IO;   /* read-only (dbf_open) table is not flushable */

    /*
     * initech-jf8p (P1 fix): dbf_flush ALWAYS lays out exactly ONE 0x0D
     * terminator followed immediately by the record area (the "+1 form";
     * dbf.md sec 4) -- see the terminator write below, one byte, always.
     * That means the header_length THIS flush is about to write is a pure
     * function of tbl->nfields, computed HERE, NOT trusted from whatever
     * tbl->header_length currently holds. For a dbf_create()'d table the two
     * already agree (dbf_create sets header_length with this same formula), so
     * this is a no-op there. For a dbf_open_rw()'d table whose ORIGINAL on-disk
     * file was +2-form (BANK.DBF, TAX.DBF), tbl->header_length still holds that
     * true on-disk +2 value at this point (dbf_open_common no longer normalizes
     * it early -- see the "7az.16: writable (read-write) USE path" comment
     * above) -- so it would be WRONG to write verbatim: the file we are about
     * to produce only has ONE terminator byte, not two.
     * Ref: dbf.md sec 4 (+1/+2 forms); dbf.h dbf_open_rw ("normalized to the +1
     *      ... form ON FLUSH"); dbf_create (the same formula, S1.4).
     */
    flush_hdrlen = (uint32_t)DBF_HDR_SIZE
                 + (uint32_t)DBF_DESC_STRIDE * (uint32_t)tbl->nfields + 1u;

    /* This handle belongs to a fresh stage, never the preceding table. */
    pos = tbl->pal->seek(tbl->pal, fd, 0, PAL_SEEK_SET);
    if (pos != 0)
        return -DBF_ERR_WRITE;

    /* --- 32-byte header (dbf.md sec 2). EVERY non-MEANINGFUL byte is 0x00
     * (spec/ibase/dbf_normalization.json): 0x0C..0x1F all stay zero from the
     * rt_memset; we only set the MEANINGFUL fields. --- */
    rt_memset(hdr, 0, DBF_HDR_SIZE);

    /* Version: 0x03 or 0x83. The memo bit comes from DBF_MEMO_VERSION_BIT so the
     * mutants/dbf-mutate-version.patch mutant drops it (CLAUDE.md, The constitution). tbl->version already encodes
     * has_memo, but we recompute the bit so the mutant perturbation is local. */
    memo_bit = (tbl->version & 0x80u) ? DBF_MEMO_VERSION_BIT : 0x00u;
    hdr[DBF_HDR_VERSION_OFF] = (uint8_t)(DBF_VERSION_NO_MEMO | memo_bit);

    hdr[DBF_HDR_YEAR_OFF]  = tbl->year;   /* from pal->today() (CLAUDE.md, The constitution) */
    hdr[DBF_HDR_MONTH_OFF] = tbl->month;
    hdr[DBF_HDR_DAY_OFF]   = tbl->day;
    wr_u32le(hdr + DBF_HDR_NREC_OFF,       tbl->nrec);
    wr_u16le(hdr + DBF_HDR_HEADER_LEN_OFF, (uint16_t)flush_hdrlen);
    wr_u16le(hdr + DBF_HDR_RECORD_LEN_OFF, tbl->record_length);
    /* hdr[0x0C..0x1F] remain 0x00 (NORMALIZE: reserved/MDX/LDID/multiuser). */

    wr = tbl->pal->write(tbl->pal, fd, hdr, DBF_HDR_SIZE);
    if (wr != (int32_t)DBF_HDR_SIZE)
            return write_result(wr, DBF_HDR_SIZE);

    /* --- field descriptors (dbf.md sec 4). NORMALIZE bytes (RAM addr 0x0C,
     * work-area 0x14, all reserved) stay 0x00 from the rt_memset. --- */
    for (fi = 0u; fi < (uint32_t)tbl->nfields; fi++) {
        const dbf_field_t *f = &tbl->fields[fi];
        uint32_t k;

        rt_memset(desc, 0, DBF_DESC_STRIDE);

        /* Name: bytes up to first NUL, NUL-padded (rt_memset already zeroed). */
        for (k = 0u; f->name[k] != '\0' &&
                     k < (uint32_t)DBF_DESC_NAME_SIZE; k++)
            desc[DBF_DESC_NAME_OFF + k] = (uint8_t)f->name[k];

        desc[DBF_DESC_TYPE_OFF]      = (uint8_t)f->type;
        /* desc 0x0C..0x0F (field RAM address): 0x00000000 (NORMALIZE). */
        desc[DBF_DESC_FIELD_LEN_OFF] = f->field_len;
        desc[DBF_DESC_DEC_COUNT_OFF] = f->dec_count;
        /* desc 0x14 work-area id, 0x12/0x15/0x17/0x18/0x1F: 0x00 (NORMALIZE). */

        wr = tbl->pal->write(tbl->pal, fd, desc, DBF_DESC_STRIDE);
        if (wr != (int32_t)DBF_DESC_STRIDE)
            return write_result(wr, DBF_DESC_STRIDE);
    }

    /* --- the lone 0x0D terminator (the +1 form; dbf.md sec 4). --- */
    term = (uint8_t)DBF_DESC_TERMINATOR;
    wr = tbl->pal->write(tbl->pal, fd, &term, 1u);
    if (wr != 1)
            return write_result(wr, 1u);

    /* --- the record region: nrec records, record_length bytes each. --- */
    if (tbl->nrec > 0u) {
        uint32_t total = tbl->nrec * (uint32_t)tbl->record_length;
        wr = tbl->pal->write(tbl->pal, fd, tbl->rec_region, total);
        if (wr != (int32_t)total)
            return write_result(wr, total);
    }

    /* --- trailing 0x1A EOF byte (S1.4 decision: emit it; dbf.md sec 8 optional;
     * NOT counted in header_length/record_length; a reader must not require it). */
    eof = (uint8_t)DBF_EOF_MARKER;
    wr = tbl->pal->write(tbl->pal, fd, &eof, 1u);
    if (wr != 1)
            return write_result(wr, 1u);

    /* Reposition to the file start so the table can be read back without
     * re-open (the open handle is RDWR). */
    pos = tbl->pal->seek(tbl->pal, fd, 0, PAL_SEEK_SET);
    if (pos != 0)
        return -DBF_ERR_WRITE;

    /*
     * initech-jf8p (P1 fix): NOW -- after the whole-file rewrite above fully
     * succeeded -- update the table's bookkeeping to match what is ACTUALLY on
     * disk: the +1 form, always (this is line 602's original job, moved to the
     * point where it becomes true rather than applied pre-emptively at open).
     * A subsequent dbf_read_rec on this SAME handle (mutate.c's contract:
     * "dbf_flush()es ... so dbf_read_rec sees the new bytes") reads straight
     * from disk using tbl->header_length, so it must track the file we just
     * wrote, not the file's original (possibly +2-form) layout.
     * Ref: dbf.h dbf_open_rw "normalized to the +1 ... form ON FLUSH ...
     *      loss-free"; dbf.c mutate.c-facing contract note above.
     */
    tbl->header_length = (uint16_t)flush_hdrlen;
    tbl->term_extra    = 1u;

    return DBF_OK;
}


int dbf_flush_begin(dbf_table *tbl,dbf_flush_tx *tx)
{
    int rc;
    if(!tbl || !tbl->writable)return -DBF_ERR_IO;
    tx->header_length=tbl->header_length;tx->term_extra=tbl->term_extra;
    tbl->raw_recno=0;
    rc=ibase_file_begin(&tx->file,tbl->pal,tbl->name);
    if(rc)return write_result(rc,1);
    rc=dbf_serialize(tbl,tx->file.fd);
    if(rc)ibase_file_abort(&tx->file);
    else rc=write_result(ibase_file_install(&tx->file,&tbl->fd),0);
    if(rc){
        tbl->header_length=tx->header_length;tbl->term_extra=tx->term_extra;
        if(tbl->fd<0)tbl->fd=tbl->pal->open(tbl->pal,tbl->name,PAL_RDWR);
    } else tbl->disk_nrec=tbl->nrec;
    return rc;
}
int dbf_flush(dbf_table *tbl)
{
    dbf_flush_tx tx;int rc=dbf_flush_begin(tbl,&tx);
    if(!rc)ibase_file_accept(&tx.file);
    return rc;
}
/* Discard rejected in-memory record edits. If the device cannot be read yet,
 * refuse later flushes rather than publish stale cache contents. */
int dbf_reload_records(dbf_table *tbl)
{
    uint8_t hdr[DBF_HDR_SIZE],*region;uint32_t count;uint16_t offset;int rc;
    if(!tbl || !tbl->writable)return -DBF_ERR_IO;
    tbl->write_failed=1;
    tbl->raw_recno=0;
    if(tbl->fd<0)tbl->fd=tbl->pal->open(tbl->pal,tbl->name,PAL_RDWR);
    if(tbl->fd<0)return -DBF_ERR_IO;
    rc=read_exact(tbl->pal,tbl->fd,0,hdr,sizeof hdr);
    if(rc)return rc;
    count=rd_u32le(hdr+4);offset=rd_u16le(hdr+8);
    if(rd_u16le(hdr+10)!=tbl->record_length ||
       count>0x7fffffffu/tbl->record_length)return -DBF_ERR_BAD_RECLEN;
    /* Recovery must hold the predecessor, including its deleted records;
     * PACK keeps its capacity, so only a rejected append can need more. */
    if(dbf_region_reserve(tbl,count,count)!=DBF_OK)return -DBF_ERR_NOMEM;
    tbl->disk_nrec=count;
    region=tbl->rec_region;
    if(count){
        rc=read_exact(tbl->pal,tbl->fd,offset,region,count*tbl->record_length);
        if(rc)return rc;
    }
    tbl->rec_region=region;
    if(count>tbl->rec_cap)tbl->rec_cap=count;
    tbl->nrec=count;tbl->header_length=offset;
    tbl->term_extra=(uint8_t)(offset-DBF_HDR_SIZE-DBF_DESC_STRIDE*tbl->nfields);
    tbl->write_failed=0;
    return DBF_OK;
}
int dbf_flush_restore(dbf_table *tbl,dbf_flush_tx *tx)
{
    if(tbl->fd>=0)tbl->pal->close(tbl->pal,tbl->fd);
    tbl->fd=-1;tbl->header_length=tx->header_length;tbl->term_extra=tx->term_extra;
    if(ibase_file_restore(&tx->file)){tbl->write_failed=1;return -DBF_ERR_WRITE;}
    return dbf_reload_records(tbl);
}

/* S1.5: record mutation verbs                                               */
/*                                                                          */
/* Record-cursor model: EXPLICIT recno arguments (1-based, matching         */
/* dbf_read_rec). Cleaner for testing; S5.1 adds a work-area current-recno. */
/*                                                                          */
/* Write model: for dbf_create()'d (writable) tables all verbs patch the    */
/* in-arena rec_region directly; the caller calls dbf_flush() afterwards to */
/* persist the changes. This is consistent with S1.4's build-in-arena/flush */
/* model and keeps a single code path for the deterministic write.          */
/*                                                                          */
/* Blank-field fill (dbf.md sec 5 + plan S1.5):                            */
/*   C/M -> spaces; N -> spaces; D -> spaces; L -> '?' (uninitialised).    */
/*                                                                          */
/* Assignment coercion (xbase_coercion.json assignment_coercion, self-      */
/* contained; no eval.c dependency per plan S1.5):                          */
/*   C<-C ok (truncate/pad); N<-N ok (dec_format, stars on overflow);       */
/*   D<-D ok; L<-L ok; cross-type -> -DBF_ERR_MISMATCH (fail loud).        */
/* ======================================================================== */

/*
 * S1.5 MUTATION HOOK (CLAUDE.md, The constitution): when mutants/dbf-mutate-delflag.patch is defined,
 * dbf_delete writes 0x20 (live) instead of 0x2A (deleted). The mutation
 * perturbs a single constant: the byte written to the delete-flag slot.
 * The test asserts that after dbf_delete the flag byte reads back as 0x2A;
 * with the mutant it reads 0x20, so every test that checks the deleted state
 * goes RED. Exactly one constant is changed; dbf_recall is unaffected.
 *
 * Why this bites hardest: the delete flag is the gate for dbf_pack. If
 * dbf_delete silently writes 0x20, pack cannot identify deleted records and
 * the nrec check, survivor-count check, and content checks all fail.
 * Ref: plan S1.5 mutant spec "dbf_delete writes 0x20 instead of 0x2A";
 *      dbf.md sec 6; spec/ibase/dbf_format.h DBF_REC_DELETE_DELETED=0x2A.
 */
#  define DELETE_FLAG_BYTE  ((uint8_t)DBF_REC_DELETE_DELETED) /* correct: 0x2A */

/*
 * rec_ptr: return a pointer to the start of the record at 1-based recno in
 * the writable rec_region (recno 1 -> rec_region[0]).
 * NO range-checking here; callers validate recno before calling.
 */
static uint8_t *rec_ptr(dbf_table *tbl, uint32_t recno)
{
    return tbl->rec_region + (recno - 1u) * (uint32_t)tbl->record_length;
}

/*
 * field_offset_in_rec: return the byte offset of field `fi` (0-based) within
 * a record buffer (i.e. from the record's first byte = the delete flag). This
 * is DBF_REC_FLAG_SIZE + sum(field_len[0..fi-1]).
 */
static uint32_t field_offset_in_rec(const dbf_table *tbl, int fi)
{
    uint32_t off = (uint32_t)DBF_REC_FLAG_SIZE;
    int k;
    for (k = 0; k < fi; k++)
        off += (uint32_t)tbl->fields[k].field_len;
    return off;
}

/*
 * fmt_blank_field: fill `dst[0..flen-1]` with the blank value for `ftype`.
 *   C/M/N/D -> spaces (0x20).
 *   L       -> space as well. dbf.md sec 5 calls an uninitialised logical
 *              '?', but real III+ APPEND BLANK writes 0x20 (screen-mint
 *              data-d01-unique U.DBF and V.DBF); the capture wins.
 */
static void fmt_blank_field(uint8_t *dst, uint8_t flen, char ftype)
{
    (void)ftype;
    rt_memset(dst, ' ', (uint32_t)flen);
}

int dbf_append_blank(dbf_table *tbl)
{
    uint8_t  *rec;
    uint32_t  fi;
    uint32_t  field_off;

    if (!tbl)
        return -DBF_ERR_IO;
    if (!tbl->writable)
        return -DBF_ERR_IO;   /* opened read-only; S5.1 handles RDWR open */
    if (tbl->nrec >= DBF_MAX_RECS)
        return -DBF_ERR_TOO_MANY;

    /* Grow the record region if needed (mirrors dbf_append_rec logic). */
    if (dbf_region_grow(tbl) != DBF_OK)
        return -DBF_ERR_NOMEM;

    rec = rec_ptr(tbl, tbl->nrec + 1u);   /* zero-based: nrec is count BEFORE bump */

    /* Delete flag: 0x20 (live). Ref: dbf.md sec 6. */
    rec[0] = (uint8_t)DBF_REC_DELETE_LIVE;

    /* Blank-fill each field in descriptor order. */
    field_off = (uint32_t)DBF_REC_FLAG_SIZE;
    for (fi = 0u; fi < (uint32_t)tbl->nfields; fi++) {
        const dbf_field_t *f = &tbl->fields[fi];
        fmt_blank_field(rec + field_off, f->field_len, f->type);
        field_off += (uint32_t)f->field_len;
    }

    tbl->nrec++;
    return DBF_OK;
}

/* Take back the record dbf_append_blank just made, before any flush. */
void dbf_drop_last(dbf_table *tbl)
{
    if (tbl && tbl->nrec) { tbl->nrec--; tbl->raw_recno = 0; }
}

/* INSERT's record move (owner B; real III+ forms-insert-b): records recno..
 * nrec move down one place byte for byte, delete mark and memo pointers
 * with them, and record recno becomes a blank live record as
 * dbf_append_blank makes one. nrec grows by one; the caller flushes. */
int dbf_insert_blank(dbf_table *tbl, uint32_t recno)
{
    uint32_t n, len, fi, off;
    uint8_t *from, *to, *rec;
    int rc;
    if (!tbl)
        return -DBF_ERR_IO;
    n = tbl->nrec;
    if (recno < 1u || recno > n)
        return -DBF_ERR_BAD_RECNO;
    rc = dbf_append_blank(tbl);       /* grows the region, nrec = n + 1 */
    if (rc != DBF_OK)
        return rc;
    len = (n - recno + 1u) * (uint32_t)tbl->record_length;
    from = rec_ptr(tbl, recno) + len;
    to = from + tbl->record_length;
    while (len--) *--to = *--from;    /* overlapping, so from the end */
    rec = rec_ptr(tbl, recno);
    rec[0] = (uint8_t)DBF_REC_DELETE_LIVE;
    off = (uint32_t)DBF_REC_FLAG_SIZE;
    for (fi = 0u; fi < (uint32_t)tbl->nfields; fi++) {
        fmt_blank_field(rec + off, tbl->fields[fi].field_len, tbl->fields[fi].type);
        off += (uint32_t)tbl->fields[fi].field_len;
    }
    tbl->raw_recno = 0;
    return DBF_OK;
}

/* Append uses the same staged serializer as REPLACE. A short count write
 * followed by a persistent media error cannot be repaired in place.
 * Preservation contract: tests/write-safety/README.md. */
int dbf_append_blank_commit(dbf_table *tbl)
{
    uint32_t old;int rc;
    if(!tbl || tbl->write_failed)return -DBF_ERR_WRITE;
    old=tbl->nrec;rc=dbf_append_blank(tbl);
    if(rc)return rc;
    rc=dbf_flush(tbl);
    if(rc)tbl->nrec=old;
    return rc;
}

/*
 * coerce_and_write_field: apply assignment coercion and write the formatted
 * bytes into `dst[0..flen-1]` for the given field type/dec. Returns DBF_OK
 * on success or -DBF_ERR_MISMATCH on a cross-type incompatibility.
 *
 * Assignment coercion contract (xbase_coercion.json assignment_coercion; self-
 * contained per plan S1.5 -- no eval.c):
 *   C <- C : truncate to flen if too long; space-pad if too short.
 *   N <- N : dec_format_fit(v->u.n, flen, dec, dst); DBF_OK even on '*'-fill.
 *   D <- D : write YYYYMMDD; xb_u -> blank (8 spaces).
 *   L <- L : 'T' for 1, 'F' for 0; xb_u -> '?'.
 *   M <- C : dbf_replace appends text to the companion before publishing
 *            its decimal pointer; this field-only helper rejects that path.
 *   cross-type (C<-N, N<-C, N<-D, D<-C, L<-N, etc.) -> -DBF_ERR_MISMATCH.
 *
 * Ref: xbase_coercion.json assignment_coercion; dbf.md sec 5; rt.h dec_format,
 *      ymd_from_jdn; plan S1.5.
 */
static int coerce_and_write_field(uint8_t *dst, uint8_t flen, char ftype,
                                  uint8_t dec, const xb_val *v)
{
    uint32_t i;

    switch ((unsigned char)ftype) {

    case (unsigned char)'C': {
        /* C <- C: ok. Truncate/pad. Ref: xbase_coercion.json target:C, expr:C. */
        if (!v || v->t != XB_C)
            return -DBF_ERR_MISMATCH;
        rt_memset(dst, ' ', (uint32_t)flen);
        if (v->u.c.p) {
            uint32_t n = (uint32_t)v->u.c.len;
            if (n > (uint32_t)flen) n = (uint32_t)flen;  /* truncate */
            rt_memcpy(dst, v->u.c.p, n);
        }
        return DBF_OK;
    }

    case (unsigned char)'N': {
        /* N <- N: reduce decimals before '*'-fill (real III+ DT2 F12/F13).
         * Ref: xbase_coercion.json target:N, expr:N, on_overflow:stars_fill. */
        if (!v || v->t != XB_N)
            return -DBF_ERR_MISMATCH;
        (void)dec_format_fit(v->u.n, (int)flen, (int)dec, (char *)dst, 2);
        return DBF_OK;
    }

    case (unsigned char)'D': {
        /* D <- D: ok. The blank date (xb_d(0.0), see xb_date_blank) and xb_u
         * -> 8 spaces. Ref: xbase_coercion.json target:D, expr:D,
         * "blank":"8 spaces"; dbf.md sec 5 D. Real III+ REPLACE WHEN WITH
         * CTOD("  /  /  ") / CTOD("") stores 8 spaces (datatype-mint E4.DBF
         * rec 1-2). Formatting JDN 0 as a date wrote ",)/-1124" (audit
         * 2026-10-23-ibase L001; initech-ylqs). */
        if (!v || (v->t != XB_D && v->t != XB_U))
            return -DBF_ERR_MISMATCH;
        if (v->t == XB_D && !xb_date_blank(v->u.d)) {
            int32_t y, m, d;
            uint8_t digits[8];
            ymd_from_jdn((int32_t)v->u.d, &y, &m, &d);
            i = 0u;
            digits[i++] = (uint8_t)('0' + (int)((y / 1000) % 10));
            digits[i++] = (uint8_t)('0' + (int)((y / 100) % 10));
            digits[i++] = (uint8_t)('0' + (int)((y / 10) % 10));
            digits[i++] = (uint8_t)('0' + (int)(y % 10));
            digits[i++] = (uint8_t)('0' + (int)((m / 10) % 10));
            digits[i++] = (uint8_t)('0' + (int)(m % 10));
            digits[i++] = (uint8_t)('0' + (int)((d / 10) % 10));
            digits[i]   = (uint8_t)('0' + (int)(d % 10));
            /* Using III+ U1-1; malformed descriptors still cannot write
             * outside their slot. Same bound as fmt_field (initech-ifpd). */
            /* Genuine III+ C28 writes its eight date bytes without clearing
             * an oversized D slot's remaining bytes. Short slots stay bounded. */
            rt_memcpy(dst, digits, flen < 8u ? flen : 8u);
        } else {
            /* blank date / xb_u -> 8 spaces. flen is 8 (asserted at create). */
            rt_memset(dst, ' ', flen < 8u ? flen : 8u);
        }
        return DBF_OK;
    }

    case (unsigned char)'L': {
        /* L <- L: ok. 'T'/'F'. xb_u -> '?'.
         * Ref: xbase_coercion.json target:L, expr:L. dbf.md sec 5 L. */
        if (!v || (v->t != XB_L && v->t != XB_U))
            return -DBF_ERR_MISMATCH;
        rt_memset(dst, ' ', (uint32_t)flen);
        if (flen >= 1u) {
            if (v->t == XB_L)
                dst[0] = v->u.l ? (uint8_t)'T' : (uint8_t)'F';
            else
                dst[0] = (uint8_t)'?';
        }
        return DBF_OK;
    }

    case (unsigned char)'M': {
        /* dbf_replace appends through the companion before publishing a
         * decimal pointer (dbt.md ss4/8). A raw text slot is the named mutant. */
        if (!v || v->t != XB_C)
            return -DBF_ERR_MISMATCH;
        return -DBF_ERR_IO;
    }

    default:
        return -DBF_ERR_MISMATCH;
    }
}

int dbf_replace_bytes(dbf_table *tbl, uint32_t recno, int field, const xb_val *v)
{
    const dbf_field_t *f;
    uint8_t *dst;
    uint32_t i;
    if (!tbl || !v || v->t != XB_C) return -DBF_ERR_IO;
    if (!tbl->writable) return -DBF_ERR_IO;
    if (recno < 1u || recno > tbl->nrec) return -DBF_ERR_BAD_RECNO;
    if (field < 0 || (uint32_t)field >= (uint32_t)tbl->nfields) return -DBF_ERR_BAD_RECNO;
    f = &tbl->fields[field];
    if (f->type == 'M') return -DBF_ERR_MISMATCH;
    dst = rec_ptr(tbl, recno) + field_offset_in_rec(tbl, field);
    for (i = 0; i < f->field_len; i++)
        dst[i] = i < v->u.c.len ? (uint8_t)v->u.c.p[i] : (uint8_t)' ';
    return DBF_OK;
}

static int memo_append(dbf_table *tbl, const uint8_t *text, uint32_t len, uint32_t *block, int whole)
{
    char path[sizeof(tbl->name)];
    uint32_t n, base, dot;
    dbt_file *memo = (dbt_file *)0;
    int rc, close_rc;

    if (!tbl || !block || (!text && len))
        return -DBF_ERR_IO;
    if (!tbl->writable)
        return -DBF_ERR_IO;
    n = rt_strlen(tbl->name); base = n; dot = n;
    while (base > 0u && tbl->name[base-1u] != '/' &&
           tbl->name[base-1u] != '\\' && tbl->name[base-1u] != ':') base--;
    for (n = base; tbl->name[n]; n++) if (tbl->name[n] == '.') dot = n;
    if (dot + 5u > sizeof(path)) return -DBF_ERR_IO;
    rt_memcpy(path, tbl->name, dot);
    /* Use the table extension's case for case-sensitive host PALs. */
    rt_memcpy(path + dot, dot < n && tbl->name[dot+1u] == 'D' ? ".DBT" : ".dbt", 5u);
    rc = dbt_open_rw(tbl->pal, path, &memo);
    if (rc != DBT_OK) return -DBF_ERR_IO;
    rc = whole ? dbt_append(memo, text, len, block) : dbt_append_short(memo, text, len, block);
    close_rc = dbt_close(memo);
    if (rc != DBT_OK || close_rc != DBT_OK) return -DBF_ERR_IO;
    return DBF_OK;
}

int dbf_memo_append(dbf_table *tbl, const uint8_t *text, uint32_t len, uint32_t *block)
{ return memo_append(tbl, text, len, block, 0); }
int dbf_memo_copy(dbf_table *tbl, const uint8_t *text, uint32_t len, uint32_t *block)
{ return memo_append(tbl, text, len, block, 1); }

int dbf_memo_point(dbf_table *tbl, uint32_t recno, int field, uint32_t block)
{
    const dbf_field_t *f;
    uint8_t pointer[10];

    if (!tbl)
        return -DBF_ERR_IO;
    if (!tbl->writable)
        return -DBF_ERR_IO;
    if (recno < 1u || recno > tbl->nrec)
        return -DBF_ERR_BAD_RECNO;
    if (field < 0 || (uint32_t)field >= (uint32_t)tbl->nfields)
        return -DBF_ERR_BAD_RECNO;
    f = &tbl->fields[field];
    if (f->type != 'M')
        return -DBF_ERR_MISMATCH;
    /* III+ M slots are ten ASCII decimal bytes (dbt.md ss4, TRAVEL
     * record 1: "         1"). Never overwrite malformed short slots. */
    if (f->field_len != 10u)
        return -DBF_ERR_BAD_RECLEN;
    (void)dec_format((double)block, 10, 0, (char *)pointer);
    rt_memcpy(rec_ptr(tbl, recno) + field_offset_in_rec(tbl, field), pointer, 10u);
    return DBF_OK;
}

int dbf_replace(dbf_table *tbl, uint32_t recno, int field, const xb_val *v)
{
    uint8_t  *rec;
    uint8_t  *dst;
    uint32_t  foff;
    const dbf_field_t *f;

    if (!tbl || !v)
        return -DBF_ERR_IO;
    if (!tbl->writable)
        return -DBF_ERR_IO;

    /* Validate recno (1-based, [1..nrec]). Fail loud. */
    if (recno < 1u || recno > tbl->nrec)
        return -DBF_ERR_BAD_RECNO;

    /* Validate field index (0-based, [0..nfields-1]). Fail loud. */
    if (field < 0 || (uint32_t)field >= (uint32_t)tbl->nfields)
        return -DBF_ERR_BAD_RECNO;   /* reuse BAD_RECNO for out-of-range field */

    f    = &tbl->fields[field];
    foff = field_offset_in_rec(tbl, field);
    rec  = rec_ptr(tbl, recno);
    dst  = rec + foff;

    if (f->type == 'M') {
        uint32_t block;
        int rc;
        if (v->t != XB_C) return -DBF_ERR_MISMATCH;
        if (f->field_len != 10u) return -DBF_ERR_BAD_RECLEN;
        rc = dbf_memo_append(tbl, (const uint8_t *)v->u.c.p, v->u.c.len, &block);
        if (rc != DBF_OK) return rc; /* pointer untouched */
        /* Publish only after the append and companion close succeeded. */
        return dbf_memo_point(tbl, recno, field, block);
    }

    /* Apply assignment coercion and write the formatted bytes.
     * Returns DBF_OK or -DBF_ERR_MISMATCH for cross-type. */
    return coerce_and_write_field(dst, f->field_len, f->type, f->dec_count, v);
}

int dbf_delete(dbf_table *tbl, uint32_t recno)
{
    uint8_t *rec;

    if (!tbl)
        return -DBF_ERR_IO;
    if (!tbl->writable)
        return -DBF_ERR_IO;
    if (recno < 1u || recno > tbl->nrec)
        return -DBF_ERR_BAD_RECNO;

    rec = rec_ptr(tbl, recno);
    /* Write the delete flag. DELETE_FLAG_BYTE is 0x2A normally; 0x20 with
     * mutants/dbf-mutate-delflag.patch (the mutation hook; CLAUDE.md, The constitution). */
    rec[0] = DELETE_FLAG_BYTE;
    return DBF_OK;
}

int dbf_recall(dbf_table *tbl, uint32_t recno)
{
    uint8_t *rec;

    if (!tbl)
        return -DBF_ERR_IO;
    if (!tbl->writable)
        return -DBF_ERR_IO;
    if (recno < 1u || recno > tbl->nrec)
        return -DBF_ERR_BAD_RECNO;

    rec = rec_ptr(tbl, recno);
    rec[0] = (uint8_t)DBF_REC_DELETE_LIVE;   /* clear the delete flag */
    return DBF_OK;
}

int dbf_pack(dbf_table *tbl)
{
    uint32_t  new_nrec;
    uint32_t  r;
    uint32_t  rlen;

    if (!tbl)
        return -DBF_ERR_IO;
    if (!tbl->writable)
        return -DBF_ERR_IO;

    rlen    = (uint32_t)tbl->record_length;
    new_nrec = 0u;

    /* Count survivors first so we can allocate the exact size. */
    for (r = 0u; r < tbl->nrec; r++) {
        uint8_t *rec = tbl->rec_region + r * rlen;
        if (rec[0] == (uint8_t)DBF_REC_DELETE_LIVE)
            new_nrec++;
    }

    if (new_nrec == 0u) {
        /* All records deleted (or table was already empty). Just zap. */
        tbl->nrec = 0u;
        return DBF_OK;
    }

    /* Move survivors down in original record order (deterministic; CLAUDE.md,
     * The constitution). A deleted record (flag == 0x2A) is skipped. In place,
     * so PACK needs no memory and keeps the capacity a rejected PACK's
     * reload needs (initech-2cebk: "Insufficient memory." on 100 records). */
    {
        uint32_t dst_idx = 0u;
        for (r = 0u; r < tbl->nrec; r++) {
            uint8_t *rec = tbl->rec_region + r * rlen;
            if (rec[0] == (uint8_t)DBF_REC_DELETE_LIVE) {
                if (dst_idx != r)
                    rt_memcpy(tbl->rec_region + dst_idx * rlen, rec, rlen);
                dst_idx++;
            }
        }
    }

    tbl->nrec       = new_nrec;
    return DBF_OK;
}

int dbf_zap(dbf_table *tbl)
{
    if (!tbl)
        return -DBF_ERR_IO;
    if (!tbl->writable)
        return -DBF_ERR_IO;

    /* Reset the record count to 0. The rec_region is left as-is in the arena
     * (bump allocator; no free needed). dbf_flush will write 0 records. */
    tbl->nrec = 0u;
    return DBF_OK;
}
