/*
 * apps/initech123/core/i123.h -- Initech 123 core: the worksheet model, the .WK1
 * codec and the cell display rules (THE ARTIFACT; ADR-0002 C).
 *
 * bead: initech-9u8w (I123 P1 -- grid, labels, numbers, .WK1 round-trip).
 * Plan: docs/plans/INITECH-123-plan.md Sec 3.3 (one core, no OS calls in
 *       core/fs), Sec 4 (feature inventory), Sec 8 (sparse store: populated
 *       cells only, never a dense 256 x 8192 array).
 * Ref:  spec/i123/wk1_format.h (the locked record set, re-derived from the
 *       real 1-2-3 R2.2 goldens in ../lotus123-decomp);
 *       ../lotus123-decomp/specs/file-formats/wk1-format.md;
 *       ../lotus123-decomp/specs/functions/function-value-table.md Sec 3
 *       (the General-format display facts graded by test-i123-wk1-roundtrip).
 *
 * WHAT THE CORE IS (and is not). The core is a pure library over memory the
 * CALLER supplies -- no allocator, no file system, no Toolbox, no libc. The
 * .WK1 codec reads from and writes to a byte buffer; whoever owns the disk
 * (the host oracle, the tenant's future /File verbs) moves the bytes. That is
 * why P1 needs no PAL vtable (plan Sec 3.3 names one for the OS seams; P1 has
 * none: the clock and file I/O arrive with /File in P3).
 *
 * THE STORE. Populated cells only, kept in one array sorted ROW-MAJOR by
 * (row, col) -- the order 123.EXE writes them (wk1-format.md Sec 1.1, 44/44)
 * -- found by binary search. Variable bytes (label text, formula RPN, a
 * string formula's result) live in a byte pool, compacted when it fills.
 *
 * FORMULAS ARE CARRIED, NOT EVALUATED (P2 owns evaluation, bead
 * initech-94ah): a FORMULA record's format byte, 8 raw cache bytes, RPN code
 * and its following STRING record are kept verbatim and written back byte-
 * exact. The cache is kept as RAW BYTES, never as a double, because 123.EXE
 * caches a string formula's value as a SIGNALLING NaN (MINT01 @0x613
 * `fd 9f 0a 00 00 00 f0 7f`, mantissa bit 51 clear) and an x87 FLD/FSTP
 * pair would quiet it -- one changed byte in every string formula on save.
 *
 * Freestanding: <stdint.h> only; dual-compiled (host oracle, tenant).
 * ASCII-clean (CLAUDE.md, The constitution). Deterministic (CLAUDE.md, The constitution).
 */
#ifndef INITECH_I123_H
#define INITECH_I123_H

#include <stdint.h>

/* ---- results (CLAUDE.md, The constitution: a malformed file is refused, never half-loaded) ---- */
#define I123_OK          0
#define I123_E_ARG     (-1)   /* a bad argument (address off-sheet, width 0 ...) */
#define I123_E_FULL    (-2)   /* the cell array or the pool is full             */
#define I123_E_FORMAT  (-3)   /* the file is not a well-formed R2.2 .WK1         */
#define I123_E_DUP     (-4)   /* a model-owned record or a cell occurs twice    */
#define I123_E_SPACE   (-5)   /* the output buffer is too small                 */
#define I123_E_VALUE   (-6)   /* typed text is not a value the parser accepts   */
#define I123_E_SYNTAX  (-7)   /* typed text is not a formula 1-2-3 accepts       */
#define I123_E_PROTECTED (-8) /* a write refused by worksheet protection       */
#define I123_E_MISSING (-9)   /* truncated record or missing worksheet EOF     */
#define I123_E_FORMULA_LONG (-10) /* retrieved expression exceeds R2.2 limit  */

/* ---- the formula token table as stored (formula.c i123_tokens) ----------
 * The rows of spec/i123/wk1_formula.h Sec 4, field for field wkf_token_t
 * (name, cls, arity, prec, rmask, ev), with the name held inline: no pointer
 * per row, so no relocation site per row in the tenant image. */
#define I123_TOKEN_NAME 13u   /* "@CELLPOINTER" + NUL, the longest name */
typedef struct i123_token {
    char    name[I123_TOKEN_NAME];   /* the typed text; "" for an unassigned row */
    uint8_t cls, arity, prec, rmask, ev;
} i123_token_t;

/* ---- cell kinds ---------------------------------------------------------- */
#define I123_K_BLANK     1u   /* formatted, no content (WK1 BLANK)              */
#define I123_K_INTEGER   2u   /* WK1 INTEGER: i16 in v[0..1]                    */
#define I123_K_NUMBER    3u   /* WK1 NUMBER: f64 LE in v[0..7]                  */
#define I123_K_LABEL     4u   /* WK1 LABEL: pool = prefix + text (no NUL)       */
#define I123_K_FORMULA   5u   /* WK1 FORMULA: v = cache bytes, pool = RPN code
                               * [+ the STRING result text when has_str]        */

typedef struct i123_cell {
    uint16_t col, row;
    uint8_t  kind;
    uint8_t  fmt;             /* the record's format byte, verbatim             */
    uint8_t  has_str;         /* FORMULA followed by a STRING record            */
    uint8_t  str_fmt;         /* that STRING record's own format byte           */
    uint16_t len;             /* pool bytes: label prefix+text / RPN code       */
    uint16_t slen;            /* STRING result text bytes (has_str)             */
    uint32_t off;             /* pool offset of the blob (len + slen bytes)     */
    uint8_t  v[8];            /* INTEGER / NUMBER / FORMULA-cache raw bytes     */
} i123_cell_t;

#define I123_CARRY_CAP   4096u   /* the largest non-cell record set over the 44
                                  * goldens is 2726 B (QSTARGET), plus the
                                  * placeholders                                */

typedef struct i123_sheet {
    i123_cell_t *cells;
    uint32_t     ncells, cap;
    uint8_t     *pool;
    uint32_t     pool_used, pool_cap, pool_live;
    uint8_t     *carry;          /* non-cell records in file order (see wk1.c) */
    uint32_t     carry_len, carry_cellpos;
    /* model-owned header state (spec/i123/wk1_format.h Sec 2) */
    uint16_t     bof_version;
    uint8_t      calcmode, calcorder, calccount, split, sync, protec;
    uint8_t      labelfmt, unformatted;
    uint8_t      win1[32];       /* WINDOW1 body; ncols is re-derived on write */
    uint8_t      colw[256];      /* per-column width, 0 = no COLW1 record      */
    int16_t      range[4];       /* RANGE c0,r0,c1,r1                          */
    uint8_t      range_set;
    uint8_t      hid_set[256];   /* HIDVEC1: column has a span                 */
    uint16_t     hid_first[256], hid_last[256];
    uint32_t     err_off;        /* file offset of the record a read refused   */
    /* recalc indicators (bead initech-94ah; manual p. 12-32, PDF 276):
     * circ  -- the last recalculation met a circular reference (the CIRC
     *          indicator); circ_col/circ_row name one cell of the cycle;
     * calc  -- MANUAL mode and an entry changed since the last recalc
     *          (the CALC indicator). Neither is file state. */
    uint8_t      circ, calc;
    uint16_t     circ_col, circ_row;
} i123_sheet_t;

/* P3 range operations. Source and destination banks must be disjoint.
 * Source remains intact. Copy/Value/Trans protection refusal leaves the
 * permitted prefix in destination; Move refuses before preparing a candidate.
 * Capacity/argument failures leave destination as scratch. */
typedef struct { uint16_t c0, r0, c1, r1; } i123_rect_t;
#define I123_TRANSFER_COPY 0
#define I123_TRANSFER_MOVE 1
#define I123_TRANSFER_VALUE 2
#define I123_TRANSFER_TRANS 3
int i123_sheet_clone(const i123_sheet_t *src, i123_sheet_t *dst);
int i123_transfer(const i123_sheet_t *src, i123_sheet_t *dst, i123_rect_t rg,
                  uint16_t col, uint16_t row, int mode);
int i123_transfer_rect(const i123_sheet_t *src, i123_sheet_t *dst, i123_rect_t rg,
                       i123_rect_t to, int mode);
/* Optional count of permitted destination cells, for publishing a prefix
 * on I123_E_PROTECTED. Move reports zero on protection refusal. */
int i123_transfer_rect_progress(const i123_sheet_t *src, i123_sheet_t *dst,
                       i123_rect_t rg, i123_rect_t to, int mode, uint32_t *written);
int i123_range_parse(const i123_sheet_t *sh, const char *text, i123_rect_t *rg);
int i123_name_find(const i123_sheet_t *sh, const char *name, uint32_t len, i123_rect_t *rg);
int i123_name_set(i123_sheet_t *sh, const char *name, i123_rect_t rg);
int i123_name_delete(i123_sheet_t *sh, const char *name); /* NULL: reset all */
int i123_name_labels(i123_sheet_t *sh, i123_rect_t rg, int dc, int dr);
int i123_name_table(i123_sheet_t *sh, uint16_t col, uint16_t row);
/* Name Table keeps permitted prefix writes on protection refusal and on an
 * I123_E_ARG from advancing beyond the last row. The face publishes that
 * prefix and marks it unsaved. written may be NULL. */
int i123_name_table_progress(i123_sheet_t *sh, uint16_t col, uint16_t row,
                             uint32_t *written);
int i123_formula_compile_named(const i123_sheet_t *sh, const char *text, uint32_t len,
                               uint16_t col, uint16_t row, uint8_t *code,
                               uint32_t cap, uint32_t *code_len);
/* Data Fill's two-pass erase/fill. Candidate retains the allowed prefix on
 * protection/full errors, matching real R2.2; written counts erase/write
 * steps (a cell may count twice). */
int i123_fill_progress(i123_sheet_t *sh,i123_rect_t range,double start,double step,double stop,uint32_t *written);

/* ---- the model ----------------------------------------------------------- */

/* Carve `mem` (len bytes) into `cell_cap` cells, the carry area and the pool,
 * and make a FRESH sheet: the MINT01 record template and defaults
 * (spec/i123/wk1_format.h Sec 4, Sec 9), cursor A1, no cells. */
int  i123_sheet_init(i123_sheet_t *sh, void *mem, uint32_t len, uint32_t cell_cap);
void i123_sheet_clear(i123_sheet_t *sh);           /* back to a fresh sheet */

const i123_cell_t *i123_find(const i123_sheet_t *sh, uint16_t col, uint16_t row);
const uint8_t     *i123_cell_bytes(const i123_sheet_t *sh, const i123_cell_t *c);

/* Entry verbs: what typing into a cell does. Each grows the RANGE / HIDVEC1
 * extents the way the minted fresh sheets show (wk1.c "EXTENTS"). */
int  i123_set_label(i123_sheet_t *sh, uint16_t col, uint16_t row,
                    uint8_t prefix, const char *text, uint32_t len);
int  i123_set_number(i123_sheet_t *sh, uint16_t col, uint16_t row, double x);
int  i123_set_formula_raw(i123_sheet_t *sh, uint16_t col, uint16_t row,
                          uint8_t fmt, const uint8_t cache[8],
                          const uint8_t *code, uint32_t code_len,
                          const char *str, uint32_t str_len);
int  i123_erase(i123_sheet_t *sh, uint16_t col, uint16_t row);
int  i123_set_cell_format(i123_sheet_t *sh, uint16_t col, uint16_t row, uint8_t fmt);

int      i123_set_colwidth(i123_sheet_t *sh, uint16_t col, uint8_t width); /* 0 = reset */
uint32_t i123_colwidth(const i123_sheet_t *sh, uint16_t col);
void     i123_set_cursor(i123_sheet_t *sh, uint16_t col, uint16_t row);
uint16_t i123_cursor_col(const i123_sheet_t *sh);
uint16_t i123_cursor_row(const i123_sheet_t *sh);
void     i123_set_view(i123_sheet_t *sh, uint16_t left, uint16_t top);
uint16_t i123_view_left(const i123_sheet_t *sh);
uint16_t i123_view_top(const i123_sheet_t *sh);
/* Whole columns, from `left`, that fit in `chars` characters. */
uint32_t i123_cols_fitting(const i123_sheet_t *sh, uint16_t left, uint32_t chars);

/* ---- the .WK1 codec (apps/initech123/fs/wk1.c) ------------------------------------ */

/* Replace the sheet's contents with the file in buf[0..len). On error the
 * sheet is left FRESH (never half-loaded) and sh->err_off names the record. */
int  i123_wk1_read(i123_sheet_t *sh, const uint8_t *buf, uint32_t len);
/* Write the sheet; *out_len receives the byte count. */
int  i123_wk1_write(const i123_sheet_t *sh, uint8_t *out, uint32_t cap,
                    uint32_t *out_len);

/* ---- display (apps/initech123/core/fmt.c) ----------------------------------------- */

/* The cell's own text in a column `width` characters wide: exactly `width`
 * characters + NUL in out[]. *spill receives the length of a label's text
 * when it is LEFT-drawn and longer than the column (the caller lets it run
 * into empty cells to the right), else 0. */
void i123_cell_text(const i123_sheet_t *sh, const i123_cell_t *c,
                    uint32_t width, char *out, uint32_t *spill);
/* One worksheet row as the screen shows it: `nchars` characters from column
 * `left` (whole columns only, except that a first column wider than
 * `nchars` shows clipped to it -- B06; a left label spills into empty neighbours),
 * + NUL in line[]. */
void i123_render_row(const i123_sheet_t *sh, uint16_t row, uint16_t left,
                     uint32_t nchars, char *line);
/* Session-only Global Zero: optional encoded label, clipped to each column.
 * This view option is never a worksheet record; zero_len == 0 displays zeros. */
void i123_render_row_zero(const i123_sheet_t *sh, uint16_t row, uint16_t left,
                         uint32_t nchars, char *line,
                         const char *zero, uint32_t zero_len);
/* The control-panel content of a cell as line 1 shows it after "A1: ":
 * a label with its prefix, a number in up to 15 significant digits. */
void i123_cell_content(const i123_sheet_t *sh, const i123_cell_t *c,
                       char *out, uint32_t cap);
/* A cell address as text ("A1", "IV8192"); returns the length. */
uint32_t i123_addr_text(uint16_t col, uint16_t row, char *out);
/* The column letters ("A".."IV"); returns the length. */
uint32_t i123_col_name(uint16_t col, char *out);

/* Typed-value parser (a numeric literal: sign, digits, point, exponent).
 * Anything else is I123_E_VALUE (the caller then tries a formula). */
int  i123_parse_value(const char *s, uint32_t len, double *out);

/* Exact width-format of a number for format byte `fmt` (already resolved
 * against the global default), exactly `width` chars + NUL. */
void i123_format_number(double x, uint8_t fmt, uint32_t width, char *out);

/* p significant digits of x >= 0 (finite) as text i123_parse_value reads
 * back: "d[.ddd][E[+-]x]"; returns the length (0 on failure). */
uint32_t i123_sig_text(double x, uint32_t p, char *out, uint32_t cap);
/* x rounded to `decs` (0..15) decimals, plain digits with a leading '-'
 * when negative (the @STRING form, manual p. 13-56); 0 when too large. */
uint32_t i123_fixed_text(double x, uint32_t decs, char *out, uint32_t cap);

/* ---- formulas (apps/initech123/core/formula.c; bead initech-94ah) ----------------
 * The RPN bytecode of a FORMULA record (spec/i123/wk1_formula.h). Code is
 * position-dependent: relative references are offsets from (col,row). */
#define I123_CODE_MAX   1024u   /* compiled code ceiling (corpus max 129)  */
#define I123_FTEXT_MAX  512u    /* decompiled text ceiling                 */

/* Compile typed text (no leading-'+' requirement here: the caller decided
 * it is a value entry) into code[]; I123_E_SYNTAX when 1-2-3 would beep. */
int i123_formula_compile(const char *text, uint32_t len, uint16_t col, uint16_t row,
                         uint8_t *code, uint32_t cap, uint32_t *code_len);
/* The control-panel text of a formula ("+B1*2", "@SUM(B1..D1)"). */
int i123_formula_text(const uint8_t *code, uint32_t len, uint16_t col, uint16_t row,
                      char *out, uint32_t cap);
/* Structural check: known tokens, exact widths, arity, one value, RETURN
 * last. I123_OK or I123_E_FORMAT. */
int i123_formula_check(const uint8_t *code, uint32_t len);
uint32_t i123_token_size(const uint8_t *code, uint32_t len, uint32_t i);
int32_t  i123_ref_resolve(uint16_t word, uint16_t home, int is_col);
/* Shortest decimal text of x >= 0 that reads back exactly. */
void i123_number_text(double x, char *out, uint32_t cap);

/* ---- evaluation and recalculation (eval.c, recalc.c) ---------------------- */
#define I123_V_NUM    1u
#define I123_V_STR    2u
#define I123_V_ERR    3u
#define I123_V_NA     4u
#define I123_V_BLANK  5u   /* a reference to an empty cell: 0 or ERR by context */
#define I123_V_RANGE  6u

typedef struct i123_val {
    uint8_t        t;
    uint8_t        cell;   /* STR / BLANK came from a cell reference      */
    uint16_t       slen;
    uint16_t       c0, r0, c1, r1;   /* RANGE corners (normalised)        */
    double         n;
    const uint8_t *s;
} i123_val_t;

#define I123_EVAL_STACK  96u
#define I123_ARENA       4096u   /* per-formula string scratch            */
#define I123_STR_MAX     240u    /* manual p. 1-29: an entry is <= 240     */

typedef struct i123_frame {      /* one natural-order DFS frame           */
    uint32_t cell;               /* index into sh->cells                  */
    uint32_t ri;                 /* store index a RANGE scan continues at */
    uint16_t pc;                 /* code offset of the token being scanned */
    uint16_t inrange;            /* 1: scanning the RANGE token at pc     */
} i123_frame_t;

typedef struct i123_calc {
    i123_val_t    stk[I123_EVAL_STACK];
    uint8_t       arena[I123_ARENA];
    uint32_t      arena_used;
    uint8_t      *state;         /* per cell index (cap entries)          */
    i123_frame_t *frames;        /* cap entries                           */
    uint32_t      cap;
    uint32_t      rand_state;    /* @RAND (deterministic LCG)             */
    uint8_t       have_now;      /* @NOW / D2 / D5 need a clock           */
    double        now;           /* the clock's date+time serial          */
    uint16_t      home_col, home_row;   /* the formula being evaluated    */
    uint32_t      work;          /* natural-order work budget counter     */
    const char   *filename;     /* optional caller-owned DOS worksheet path */
    struct i123_calc *nested;    /* spare context for @D* criteria formulas
                                  * (NULL: such criteria evaluate to ERR)  */
} i123_calc_t;

/* Carve `mem` into the per-cell scratch for sheets of up to cell_cap cells. */
int i123_calc_init(i123_calc_t *cx, void *mem, uint32_t len, uint32_t cell_cap,
                   i123_calc_t *nested);
/* Supply one real Gregorian clock snapshot (1900..2099). A refused snapshot
 * clears have_now, so @NOW cannot reuse a stale successful read. */
int i123_calc_clock(i123_calc_t *cx, uint16_t year, uint8_t month, uint8_t day,
                    uint8_t hour, uint8_t minute, uint8_t second);
#define I123_CALC_BYTES(cap) ((uint32_t)(cap) * (1u + (uint32_t)sizeof(i123_frame_t)) + 16u)

/* Evaluate code as the formula of (col,row). The result never references
 * the arena after the next call: copy strings out before re-evaluating. */
int i123_eval(i123_calc_t *cx, const i123_sheet_t *sh, uint16_t col, uint16_t row,
              const uint8_t *code, uint32_t len, i123_val_t *out);
/* The value a cell reference yields (VAR semantics). */
void i123_cell_value(const i123_sheet_t *sh, uint16_t col, uint16_t row, i123_val_t *v);
/* Store v as the cached value of the FORMULA cell at index `idx`. */
int i123_store_result(i123_sheet_t *sh, uint32_t idx, const i123_val_t *v);

/* Recalculate the whole sheet by its CALCORDER (natural / columnwise /
 * rowwise) and CALCCOUNT; sets sh->circ and clears sh->calc. */
int i123_recalc(i123_calc_t *cx, i123_sheet_t *sh);
/* Recalculate one formula cell only (what entry does in MANUAL mode). */
int i123_recalc_cell(i123_calc_t *cx, i123_sheet_t *sh, uint16_t col, uint16_t row);
/* Typed entry of a formula: compile, store (keeping the cell's format),
 * then AUTOMATIC: recalc the sheet; MANUAL: evaluate the cell, set CALC. */
int i123_enter_formula(i123_calc_t *cx, i123_sheet_t *sh, uint16_t col, uint16_t row,
                       const char *text, uint32_t len);
/* After any other entry: AUTOMATIC recalcs, MANUAL sets CALC. */
int i123_after_entry(i123_calc_t *cx, i123_sheet_t *sh);

#endif /* INITECH_I123_H */
