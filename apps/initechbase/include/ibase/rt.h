/*
 * os/ibase/include/ibase/rt.h -- IBASE freestanding runtime declarations.
 *
 * THE ARTIFACT (CLAUDE.md CLAUDE.md, The constitution): this header is compiled freestanding
 * (-ffreestanding -nostdlib) alongside the shipped IBASE engine. It MUST NOT
 * include any libc header other than <stdint.h> (the same convention as pal.h,
 * os/dos/blockdev.h, etc.).
 *
 * Sections:
 *   1. Memory / string utilities (rt_memcpy, rt_memset, rt_memcmp,
 *                                  rt_strlen, rt_strncmp)
 *   2. Julian Day Number <-> Gregorian calendar (valid range 1900-2155).
 *      Date keys in .ndx files are stored as JDN-as-double (corpus ndx.md
 *      sec 4.2; minted TOURDATE.NDX: JDN(1985-08-05)=2446283 [verified]).
 *   3. Decimal formatter / parser for N-field I/O.
 *      dec_format: produces right-justified ASCII text of `width` chars;
 *        rounding rule = ties toward +infinity (add 0.5 * 10^-dec, then
 *        truncate toward zero). Source: re/mint-results-001.md sec
 *        "Numeric rounding tie-break" -- STR(2.5,2,0)="3",
 *        STR(-2.5,2,0)="-2", STR(0.5,1,0)="1", STR(1.5,2,0)="2",
 *        STR(0.125,4,2)="0.13". [verified: minted BATLOG]
 *        Width overflow: fills the output with '*' per dBASE behavior
 *        (re/mint-results-001.md sec "Numeric overflow" -- OTEST.DBF). [verified]
 *      dec_parse: convert an ASCII N-field back to double; leading/trailing
 *        spaces are ignored, empty/all-spaces -> 0.0.
 *
 * Ref (CLAUDE.md, The constitution):
 *   - docs/plans/IBASE-implementation-plan.md S0.3 contract.
 *   - ../dbase3-decomp/re/mint-results-001.md (rounding + overflow evidence).
 *   - ../dbase3-decomp/specs/file-formats/ndx.md sec 4.2 (JDN).
 *   - os/ibase/include/ibase/pal.h (int-type convention: <stdint.h>).
 *
 * ASCII-clean (CLAUDE.md, The constitution). No timestamps / host paths (CLAUDE.md, The constitution).
 * Freestanding-legal (CLAUDE.md, The constitution): only <stdint.h>.
 */
#ifndef INITECH_IBASE_RT_H
#define INITECH_IBASE_RT_H

#include <stdint.h>

/* ---- 1. Memory / string utilities ---- */

/*
 * rt_memcpy: copy `n` bytes from `src` to `dst` (regions must not overlap).
 * Returns `dst`. Freestanding replacement for memcpy.
 */
void *rt_memcpy(void *dst, const void *src, uint32_t n);

/*
 * rt_memset: fill `n` bytes at `dst` with byte value `c`.
 * Returns `dst`. Freestanding replacement for memset.
 */
void *rt_memset(void *dst, int c, uint32_t n);

/*
 * rt_memcmp: compare `n` bytes. Returns 0 if equal, <0 or >0 otherwise.
 * Freestanding replacement for memcmp.
 */
int rt_memcmp(const void *a, const void *b, uint32_t n);

/*
 * rt_strlen: return the number of bytes before the first NUL in `s`.
 * Freestanding replacement for strlen.
 */
uint32_t rt_strlen(const char *s);

/*
 * rt_strncmp: compare up to `n` bytes of `a` and `b`. Returns 0 if equal,
 * <0 or >0 otherwise. Freestanding replacement for strncmp.
 */
int rt_strncmp(const char *a, const char *b, uint32_t n);

/*
 * rt_kw_index: the 0-based position of `s` (NUL-terminated, ASCII a-z folded
 * to upper case) in `list`, a run of NUL-terminated UPPER-CASE keywords ended
 * by an empty entry ("ON\0OFF\0"), or -1. Recognition uses rt_kw_match;
 * s must contain exactly one token, without trailing whitespace.
 */
int rt_kw_index(const char *s, const char *list);

/* III+ command/clause recognition only: a case-insensitive prefix of UPPER-CASE kw
 * of at least four letters, or the full keyword if shorter. Invalid suffixes
 * fail. Return the TYPED word length (NUL/whitespace delimited), or 0.
 * Never apply to identifiers, filenames, expressions, or string contents. */
int rt_kw_match(const char *s, const char *kw);

/*
 * rt_kw_word: like rt_kw_index, but the keyword need only begin `s` as a
 * word (followed by NUL or whitespace). Returns the entry's index and stores
 * the typed word's length in
 * *len (when len is non-NULL), or -1.
 */
int rt_kw_word(const char *s, const char *list, int *len);

/*
 * rt_copy_span: copy the bytes of [from, to) -- stopping early at a NUL --
 * into dst, drop trailing blanks (' ', '\t') and NUL-terminate; dst holds
 * cap + 1 bytes. Returns the kept length, or -1 (dst unterminated) when more
 * than cap bytes would be copied: the clause splitters' FOR / WHILE / head
 * copy, one routine (IBASE size round 3, initech-vn4i).
 */
int rt_copy_span(char *dst, uint32_t cap, const char *from, const char *to);

/* III+ literal delimiters: single/double quotes or [..]. Start with *quote=0.
 * Consume one byte; return 1 for literal content AND its opening/closing byte.
 * The command scanners retain their own whitespace/parenthesis rules. */
int rt_literal_byte(char c, char *quote);

/* Copy through the next comma outside literals/parentheses, trimming trailing
 * spaces/tabs. cap excludes the terminating NUL. On success advance *src to
 * that comma (or NUL) and return length; on overflow return -1. */
int rt_copy_expr(const char **src, char *dst, uint32_t cap);

/* ---- 2. Julian Day Number (Gregorian calendar, 1900-2155) ---- */

/*
 * jdn_from_ymd: compute the Julian Day Number for a Gregorian calendar date.
 *
 * y = full year (e.g. 1985, 2000), m = 1-based month (1-12),
 * d = 1-based day (1-31).
 *
 * Valid range: 1900-01-01 .. 2155-12-31 (the dBASE III+ date range).
 * Behavior outside this range is undefined.
 *
 * Ref: standard astronomical Gregorian-to-JDN formula (Meeus Ch.7).
 * Verified against minted TOURDATE.NDX: JDN(1985-08-05)=2446283 [verified],
 * JDN(1985-09-07)=2446316 [verified], JDN(1985-09-23)=2446332 [verified],
 * and against the .mem minted value JDN(1999-12-31)=2451544 [verified].
 */
int32_t jdn_from_ymd(int32_t y, int32_t m, int32_t d);

/*
 * ymd_from_jdn: recover the Gregorian date from a Julian Day Number.
 *
 * Writes the full year to *y, 1-based month to *m, 1-based day to *d.
 * Valid range: JDN values for 1900-01-01 .. 2155-12-31.
 *
 * Ref: inverse of the Meeus Gregorian JDN formula.
 */
void ymd_from_jdn(int32_t jdn, int32_t *y, int32_t *m, int32_t *d);

/* Render a date in the XB_DATE_* picture, returning 8 or 10 bytes (no NUL).
 * Blank dates retain separators. query selects the query printer's existing
 * digit/fallback rules; zero preserves DTOC's rules outside normal pictures. */
uint32_t rt_date_format(double jdn, unsigned fmt, int century, char *out, int query);

/* ---- 3. Decimal formatter / parser ---- */

/*
 * rt_floor64: floor(x) as int64_t, without <math.h>.
 *
 * C casts double->int64_t TRUNCATE TOWARD ZERO, which is floor only for
 * x >= 0; for x < 0 the naive cast is ceiling, off by one whenever x is
 * not already an integer (e.g. (int64_t)(-2.2) == -2, but floor(-2.2) ==
 * -3). Any caller building a "scale, add 0.5, floor" round-half-up (see
 * dec_format below) MUST use this, not a bare (int64_t) cast, or negative
 * inputs round toward zero instead of down (initech-eyig: this was fn_round's
 * bug in fn_builtins.c -- it re-derived the (int64_t) idiom instead of
 * sharing this primitive).
 *
 * Ref: standard floor-via-truncation identity; used internally by
 * dec_format's "ties toward +infinity" rounding rule below.
 */
int64_t rt_floor64(double x);

/*
 * dec_format: format a double `v` as a right-justified decimal ASCII string
 * of exactly `width` characters into `out` (NOT NUL-terminated).
 *
 * `dec` = number of digits after the decimal point (0 = integer, >= 0).
 * `width` = total field width including sign, digits, and decimal point.
 *
 * Rounding rule: ties toward +infinity. Implementation: compute
 *   rounded = (int64_t)(v * 10^dec + 0.5) / 10^dec
 * (C truncation-toward-zero on the cast produces the correct tie direction:
 * +2.5 -> +3.0, -2.5 -> -2.0). Source: re/mint-results-001.md. [verified]
 *
 * Output format:
 *   - If dec == 0: no decimal point.
 *   - If dec > 0: decimal point with exactly `dec` fractional digits.
 *   - Right-justified; left-padded with spaces.
 *   - Negative numbers: leading '-' counted in `width`.
 *   - Width overflow (formatted value does not fit in `width` columns):
 *     fill `out` with '*' (per dBASE OTEST.DBF minted evidence). [verified]
 *
 * Returns the number of bytes written (always `width`).
 * `out` must have room for at least `width` bytes.
 */
int dec_format(double v, int width, int dec, char *out);

/* Real III+ datatype-mint DT6: DBF and TRANSFORM conversion round ties to
 * even; STR retains dec_format's ties-to-+infinity contract. */
int dec_format_even(double v, int width, int dec, char *out);
/* Reduce decimals until the number fits, then star-fill (DT2 F12/F13).
 * ties_even selects DBF storage rounding (1) or the legacy STR rule (0).
 * General expression display uses dec_format_display below. */
int dec_format_fit(double v, int width, int dec, char *out, int ties_even);

/* III+ general display: exact nearest-even scaling, at most 19
 * active columns, scientific fallback for finite magnitudes that do not fit.
 * Independent from STR and DBF storage; see fns-mint/matrixb and numfmt. */
int dec_format_display(double v, int width, int dec, char *out);
/* STR's 1..19 columns and 0..15 decimals, after argument validation. */
void dec_format_str(double v, int width, int dec, char *out);

/*
 * dec_parse: parse an ASCII decimal string `s` of `len` bytes into a double.
 *
 * Leading and trailing ASCII spaces (0x20) are skipped. An empty or
 * all-spaces field yields 0.0. A leading '-' or '+' is recognized.
 * No exponent notation is handled (dBASE N fields are fixed-format decimal).
 *
 * Returns the parsed value. On malformed input (non-digit, non-space,
 * non-sign, non-decimal-point character) the behaviour is unspecified
 * beyond returning some double -- callers that need strict validation
 * should sanitize first.
 */
double dec_parse(const char *s, int len);

/* Last argument: 0 printer, 1 scrolling screen, 2 positioned literal cells.
 * Ref: real III+ at-say-edge/position and at-say-edge-controls/controls. */
void rt_cursor_advance(uint16_t *,uint16_t *,const char *,uint32_t,int);

#endif /* INITECH_IBASE_RT_H */
