/* cmd/struct.c -- CREATE <file> and MODIFY STRUCTURE (GOLDEN-MASTER item 5):
 * the full-screen structure editor of dBASE III PLUS 1.1.
 *
 * Every screen, key and message here is pinned by a capture of genuine III+
 * 1.1 on DOS 3.30, minted twice with `make mint-forms`:
 * tests/xbase_prog_diff/screen-mint/struct-s01..s53, replayed whole by
 * test_ibase_forms_replay. The cells that take typing (field name, width,
 * decimals) are GETs edited by the shared GET engine (ibase/forms.h); this
 * file owns only the form around them: layout, the type cell, moving between
 * cells and rows, the messages, and writing the table.
 *
 * The hook claims CREATE [<file>] and MODIFY STRUCTURE only. CREATE or
 * MODIFY followed by REPORT, LABEL, COMMAND, FILE, QUERY, VIEW or SCREEN,
 * and CREATE <file> FROM ..., return CMD_UNKNOWN so another module may
 * claim them; unclaimed they stay #16 (README omission list).
 */
#include <stdint.h>
#include "ibase/interp.h"
#include "ibase/eval.h"
#include "ibase/value.h"
#include "ibase/rt.h"
#include "ibase/pal.h"
#include "ibase/dbf.h"
#include "ibase/dbt.h"
#include "ibase/workarea.h"
#include "ibase/set.h"
#include "ibase/forms.h"
#include "ibase/edit.h"
#include "ibase/screen.h"
#include "ibase/screens.h"
#include "ibase/file_write.h"

#define SX_MAX   128      /* III+ fields per table */
#define SX_BYTES 4000     /* struct-s01: Bytes remaining starts at 4000 */
#define SX_PATH  80

typedef struct {
    char    name[11];     /* uppercase, NUL-terminated, "" = blank row */
    char    type;         /* C N D L M */
    uint8_t width, dec;
    uint8_t has_dec;      /* the decimals cell shows a value (struct-s01) */
    uint8_t zero_width;   /* a cleared width has been submitted (struct-s57) */
    int16_t from;         /* MODIFY: source field, -1 for an inserted row */
} sx_field;

typedef struct {
    xb_interp *ip; ibase_pal_t *pal;
    sx_field f[SX_MAX + 1];
    char orig[SX_MAX][11];   /* MODIFY: the source names */
    int norig;
    int n, cur, cell, top, menu, modify;
    char base[24];           /* the status bar's file name */
    xb_get g; ibase_get_edit st; int live;
    const char *typed;       /* what a function key has still to type */
} sx_state;

static sx_state S;

enum { SX_NAME, SX_TYPE, SX_WIDTH, SX_DEC };
enum { SX_GO, SX_ABANDON, SX_SAVE, SX_EOF };

/* ---- painting ---------------------------------------------------------- */
static void sx_put(sx_state *s, int r, int c, uint8_t attr, const char *t, int n)
{
    if (n <= 0 || r < 0 || r > 24 || c < 0 || c + n > 80) return;
    if (s->pal->set_attr) s->pal->set_attr(s->pal, attr);
    (void)s->pal->paint(s->pal, (uint8_t)r, (uint8_t)c, t, (uint32_t)n);
    if (s->pal->set_attr) s->pal->set_attr(s->pal, 0x07);
}
static void sx_cursor(sx_state *s, int r, int c)
{
    xb_ctx *ctx = xb_interp_ctx(s->ip);
    ctx->screen_row = (uint16_t)r; ctx->screen_col = (uint16_t)c;
    (void)s->pal->paint(s->pal, (uint8_t)r, (uint8_t)c, "", 0);
}
static void sx_blank(sx_state *s, int r)
{
    char row[80];
    rt_memset(row, ' ', 80);
    sx_put(s, r, 0, 0x07, row, 80);
}
static int sx_len(const char *t) { return (int)rt_strlen(t); }
/* A message line: the row blanked, the text centred (struct-s01..s13:
 * every captured column is (80 - length) / 2). */
static int sx_centre(sx_state *s, int r, uint8_t attr, const char *t)
{
    int n = sx_len(t), c = (80 - n) / 2;
    sx_blank(s, r);
    sx_put(s, r, c, attr, t, n);
    return c + n;
}
static void sx_num(char *at, int width, unsigned v)
{
    int i = width - 1;
    do { at[i--] = (char)('0' + v % 10u); v /= 10u; } while (v && i >= 0);
}

static int sx_rpc(const sx_state *s) { return s->menu ? 8 : 15; }        /* struct-s12 */
static int sx_first(const sx_state *s) { return s->menu ? 12 : 6; }
static int sx_shown(const sx_state *s, int i) { return i >= s->top && i < s->top + 2 * sx_rpc(s); }
static int sx_row_of(const sx_state *s, int i) { return sx_first(s) + (i - s->top) % sx_rpc(s); }
static int sx_col_of(const sx_state *s, int i) { return (i - s->top) / sx_rpc(s) ? 44 : 0; }
static const int sx_cell_col[4] = { 5, 17, 28, 33 };
static const int sx_cell_len[4] = { 10, 9, 3, 3 };

static const char *sx_type_word(char t)
{
    switch (t) {
    case 'N': return "Numeric";
    case 'D': return "Date";
    case 'L': return "Logical";
    case 'M': return "Memo";
    default:  return "Character";
    }
}
/* One field row: number, name, type, width, decimals. The current row's four
 * cells are reverse video, every other cell normal (struct-s01 attributes). */
static void sx_row(sx_state *s, int i)
{
    char line[36];
    int r, b;
    if (!sx_shown(s, i)) return;
    r = sx_row_of(s, i); b = sx_col_of(s, i);
    rt_memset(line, ' ', sizeof line);
    if (i < s->n) {
        const sx_field *f = &s->f[i];
        const char *w = sx_type_word(f->type);
        sx_num(line, 3, (unsigned)(i + 1));
        rt_memcpy(line + 5, f->name, rt_strlen(f->name));
        rt_memcpy(line + 17, w, rt_strlen(w));
        if (f->width || f->zero_width) sx_num(line + 28, 3, f->width);
        if (f->has_dec) sx_num(line + 33, 3, f->dec);
    }
    if (i < s->n && i == s->cur) {
        int c, at = 0;
        for (c = 0; c < 4; c++) {
            sx_put(s, r, b + at, 0x07, line + at, sx_cell_col[c] - at);
            sx_put(s, r, b + sx_cell_col[c], 0x70, line + sx_cell_col[c], sx_cell_len[c]);
            at = sx_cell_col[c] + sx_cell_len[c];
        }
    } else sx_put(s, r, b, 0x07, line, 36);
}
static void sx_bytes(sx_state *s)
{
    char line[23];
    int i, used = 0;
    for (i = 0; i < s->n; i++) used += s->f[i].width;
    rt_memset(line, ' ', sizeof line);
    rt_memcpy(line, "Bytes remaining:", 16);
    if (SX_BYTES - used >= 0) sx_num(line + 16, 7, (unsigned)(SX_BYTES - used));
    sx_put(s, 2, 55, 0x07, line, 23);
}
/* The status bar is always shown here, STATUS ON or OFF (struct-s01 with
 * SET STATUS OFF): mode, drive, file, Field: n/m; separators as the dot
 * prompt's bar (Fig 5-17). */
static void sx_status(sx_state *s)
{
    char row[80], *p;
    const char *mode = s->modify ? "MODIFY STRUCTURE" : "CREATE";
    int drive = s->pal->curdrive ? s->pal->curdrive(s->pal) : 'C';
    rt_memset(row, ' ', 80);
    rt_memcpy(row, mode, rt_strlen(mode));
    row[16] = row[21] = row[45] = row[65] = row[72] = (char)0xBA;
    row[17] = '<'; row[18] = (char)drive; row[19] = ':'; row[20] = '>';
    rt_memcpy(row + 22, s->base, rt_strlen(s->base));
    rt_memcpy(row + 46, "Field: ", 7);
    p = row + 53;
    {
        char n1[4], n2[4]; int a = 0, b = 0, k;
        unsigned v = (unsigned)(s->cur + 1), w = (unsigned)s->n;
        do { n1[a++] = (char)('0' + v % 10u); v /= 10u; } while (v);
        do { n2[b++] = (char)('0' + w % 10u); w /= 10u; } while (w);
        for (k = a - 1; k >= 0; k--) *p++ = n1[k];
        *p++ = '/';
        for (k = b - 1; k >= 0; k--) *p++ = n2[k];
    }
    if (pal_insert(s->pal, -1)) rt_memcpy(row + 66, "Ins", 3);      /* struct-s20, s21 */
    sx_put(s, 22, 0, 0x70, row, 80);
}
static const char sx_help_name[] = "Field names begin with a letter and may contain letters, digits and underscores";
static const char *sx_type_help(char t)
{
    switch (t) {
    case 'N': return "Numeric fields contain signed numbers that may be either integer or decimal.";
    case 'D': return "Date fields have the form mm/dd/yy unless otherwise specified.";
    case 'L': return "Logical fields have a value of either T or F.";
    case 'M': return "Memo fields contain character information of varying lengths.";
    default:  return "Character fields contain character information of a specified length.";
    }
}
/* Rows 23 and 24 for the current cell (struct-s01, s06, s13). */
static void sx_guide(sx_state *s)
{
    const sx_field *f = &s->f[s->cur];
    switch (s->cell) {
    case SX_NAME:
        sx_centre(s, 23, 0x0F, "Enter the field name.");
        sx_centre(s, 24, 0x07, sx_help_name);
        break;
    case SX_TYPE:
        sx_centre(s, 23, 0x0F, "Press SPACE to change the field type.");
        sx_centre(s, 24, 0x07, sx_type_help(f->type));
        break;
    case SX_WIDTH:
        sx_centre(s, 23, 0x0F, "Enter the field width.");
        sx_centre(s, 24, 0x07, f->type == 'N'
            ? "Numeric fields are 1 to 19 digits wide, including the decimal point and sign."
            : "Character fields are 1 to 254 positions wide.");
        break;
    default:
        sx_centre(s, 23, 0x0F, "Enter the number of decimal places.");
        sx_centre(s, 24, 0x07, "Decimal widths are 0 to 15 and must be at least 2 less than the field width.");
        break;
    }
}
static void sx_box(sx_state *s)
{
    static const char *const mid[4] = {
        "\xBA CURSOR  <-- --> \xBA    INSERT   \xBA     DELETE   \xBA  Up a field:    \x18    \xBA",
        "\xBA  Char:    \x1B \x1A   \xBA  Char:  Ins \xBA  Char:   Del \xBA  Down a field:  \x19    \xBA",
        "\xBA  Word: Home End \xBA  Field: ^N  \xBA  Word:  ^Y   \xBA  Exit/Save:    ^End  \xBA",
        "\xBA  Pan:    ^\x1B ^\x1A  \xBA  Help:  F1  \xBA  Field: ^U   \xBA  Abort:         Esc  \xBA"
    };
    char top[71], bot[71];
    int i;
    rt_memset(top, (char)0xCD, 71); rt_memset(bot, (char)0xCD, 71);
    top[0] = (char)0xC9; top[70] = (char)0xBB; bot[0] = (char)0xC8; bot[70] = (char)0xBC;
    top[18] = top[32] = top[47] = (char)0xCB; bot[18] = bot[32] = bot[47] = (char)0xCA;
    sx_put(s, 4, 0, 0x07, top, 71);
    for (i = 0; i < 4; i++) sx_put(s, 5 + i, 0, 0x07, mid[i], 71);
    sx_put(s, 9, 0, 0x07, bot, 71);
}
static void sx_headings(sx_state *s)
{
    char rule[80];
    int r = s->menu ? 10 : 4;
    rt_memset(rule, ' ', 80);
    rt_memset(rule + 5, (char)0xCD, 31); rt_memset(rule + 49, (char)0xCD, 31);
    sx_put(s, r, 0, 0x07, "     Field Name  Type     Width  Dec             Field Name  Type     Width  Dec", 80);
    sx_put(s, r + 1, 0, 0x07, rule, 80);
}
static void sx_rows(sx_state *s)
{
    int i, r;
    for (r = sx_first(s); r <= 21; r++) sx_blank(s, r);
    for (i = s->top; i < s->n && sx_shown(s, i); i++) sx_row(s, i);
}
static void sx_paint(sx_state *s)
{
    int r;
    for (r = 0; r < 25; r++) sx_blank(s, r);
    sx_bytes(s);
    if (s->menu) sx_box(s);
    sx_headings(s);
    sx_rows(s);
    sx_status(s);
}

/* ---- the cell being edited --------------------------------------------- */
static void sx_drop(sx_state *s)
{
    if (s->live) ibase_get_free(s->ip, &s->g);
    s->live = 0;
}
/* Put the cursor in a cell. Name, width and decimals are GETs started from
 * what the row shows; the type cell takes keys itself (struct-s04 Space). */
static int sx_enter(sx_state *s, int cell)
{
    sx_field *f = &s->f[s->cur];
    int r = sx_row_of(s, s->cur), b = sx_col_of(s, s->cur);
    char text[10];
    sx_drop(s);
    s->cell = cell; s->st.pos = 0; s->st.insert = 0;
    rt_memset(text, ' ', sizeof text);
    if (cell == SX_NAME) {
        rt_memcpy(text, f->name, rt_strlen(f->name));
        if (ibase_get_init(s->ip, &s->g, r, b + 5, XB_C, 10, 0, text)) return -1;
        s->live = 1;
    } else if (cell == SX_WIDTH || cell == SX_DEC) {
        unsigned v = cell == SX_WIDTH ? f->width : f->dec;
        if (cell == SX_WIDTH ? f->width || f->zero_width : f->has_dec) sx_num(text, 3, v);
        if (ibase_get_init(s->ip, &s->g, r, b + (cell == SX_WIDTH ? 28 : 33), XB_N, 3, 0, text)) return -1;
        s->live = 1;
    }
    sx_guide(s);
    sx_cursor(s, r, b + sx_cell_col[cell]);
    return 0;
}
static void sx_recursor(sx_state *s)
{
    sx_cursor(s, sx_row_of(s, s->cur), sx_col_of(s, s->cur) + sx_cell_col[s->cell] + (s->live ? s->st.pos : 0));
}
/* The text of the cell's GET, trimmed. */
static int sx_cell_text(sx_state *s, char *out, int cap)
{
    int n = (int)s->g.width, a = 0, i;
    while (n > 0 && s->g.buf[n - 1] == ' ') n--;
    while (a < n && s->g.buf[a] == ' ') a++;
    for (i = 0; a < n && i < cap - 1; a++) out[i++] = s->g.buf[a];
    out[i] = 0;
    return i;
}
static int sx_cell_number(sx_state *s, unsigned *out)
{
    char t[8]; int i, n = sx_cell_text(s, t, sizeof t);
    unsigned v = 0;
    for (i = 0; i < n; i++) { if (t[i] < '0' || t[i] > '9') return -1; v = v * 10u + (unsigned)(t[i] - '0'); }
    *out = v;
    return n;
}

/* ---- prompts -------------------------------------------------------------- */
static int sx_key(sx_state *s) { return ibase_get_read_key(s->pal); }
/* "Press any key to continue..." under an error message (struct-s03,
 * s06, s08, s13): the key is consumed; the cell's guidance returns and the
 * cursor goes to the cell's first position. */
static int sx_error(sx_state *s, const char *msg)
{
    int k;
    sx_centre(s, 23, 0x0F, msg);
    sx_centre(s, 24, 0x07, "Press any key to continue...");
    sx_cursor(s, 24, 54);
    k = sx_key(s);
    if (k < 0) return -1;
    s->st.pos = 0;
    sx_guide(s);
    sx_recursor(s);
    return 0;
}
static int sx_yes(int k) { return k == 'Y' || k == 'y'; }

/* ---- rows ---------------------------------------------------------------- */
static void sx_blank_field(sx_field *f)
{
    rt_memset(f, 0, sizeof *f);
    f->type = 'C'; f->from = -1;
}
/* Scroll by whole columns so the current row shows (struct-s12 f21: the
 * 17th field moves the window on by one column). */
static int sx_scroll(sx_state *s)
{
    int rpc = sx_rpc(s), moved = 0;
    while (s->cur < s->top) { s->top -= rpc; moved = 1; }
    while (s->cur >= s->top + 2 * rpc) { s->top += rpc; moved = 1; }
    if (s->top < 0) s->top = 0;
    return moved;
}
/* Take row `at` out; the last one left goes blank instead. */
static void sx_delete_row(sx_state *s, int at)
{
    int i;
    sx_drop(s);
    for (i = at; i < s->n - 1; i++) s->f[i] = s->f[i + 1];
    if (--s->n == 0) { sx_blank_field(&s->f[0]); s->n = 1; }
    if (s->cur >= s->n) s->cur = s->n - 1;
    sx_scroll(s);
    sx_rows(s); sx_bytes(s); sx_status(s);
}
/* Move to row `to` with the window at column `top`; a row past the last is
 * a new one. The cursor starts at its name. */
static int sx_show(sx_state *s, int to, int top)
{
    sx_drop(s);
    if (to >= s->n) {
        if (s->n >= SX_MAX) to = s->n - 1;
        else { sx_blank_field(&s->f[s->n]); to = s->n++; }
    }
    s->cur = to; s->top = top;
    sx_scroll(s);
    sx_rows(s); sx_bytes(s); sx_status(s);
    return sx_enter(s, SX_NAME);
}
/* Move to row `to`; the row left and the row reached repaint. A blank last
 * row is dropped when the cursor leaves it upward (struct-s04 up2). */
static int sx_goto_row(sx_state *s, int to, int cell)
{
    int from = s->cur;
    sx_drop(s);
    if (to < from && from == s->n - 1 && !s->f[from].name[0] && s->n > 1) {
        s->n--;
        sx_row(s, from);
    }
    if (to >= s->n) {
        if (s->n >= SX_MAX) to = s->n - 1;
        else { sx_blank_field(&s->f[s->n]); to = s->n++; }
    }
    if (to < 0) to = 0;
    s->cur = to;
    if (sx_scroll(s)) sx_rows(s);
    else { sx_row(s, from); sx_row(s, to); }
    sx_bytes(s);
    sx_status(s);
    return sx_enter(s, cell);
}

static const char *sx_bad_width(const sx_field *f)
{
    if (f->type != 'N' && f->type != 'C') return 0;
    if (f->width >= 1 && f->width <= (f->type == 'N' ? 19 : 254)) return 0;
    return f->type == 'N' ? "Illegal Numeric data length" : "Illegal data length";
}
/* struct-s06 dec7: at most 15, and at least 2 less than the width. */
static const char *sx_bad_dec(const sx_field *f)
{
    return f->type == 'N' && (f->dec > 15 || (f->dec && f->dec > f->width - 2)) ? "Illegal Decimal length" : 0;
}
/* Store what the cell holds; the message when it is not acceptable. */
static const char *sx_store(sx_state *s)
{
    sx_field *f = &s->f[s->cur];
    unsigned v = 0;
    int i, n;
    if (s->cell == SX_NAME) {
        char t[11];
        sx_cell_text(s, t, sizeof t);
        if (!t[0]) return "Illegal field name";                     /* struct-s13 entermid */
        for (i = 0; i < s->n; i++)
            if (i != s->cur && !rt_strncmp(s->f[i].name, t, 11)) return "Field name is already in use.";   /* struct-s06 */
        rt_memset(f->name, 0, sizeof f->name);
        rt_memcpy(f->name, t, rt_strlen(t));
        sx_row(s, s->cur);
        return 0;
    }
    if (s->cell == SX_TYPE) return 0;
    n = sx_cell_number(s, &v);
    if (s->cell == SX_WIDTH) {
        f->width = (uint8_t)(n < 0 ? 0 : v > 255 ? 255 : v);
        f->zero_width = !f->width && s->g.started;
    }
    else { f->dec = (uint8_t)(n < 0 || v > 99 ? 99 : v); f->has_dec = 1; }
    sx_drop(s);
    sx_row(s, s->cur);
    /* "Bytes remaining" is recounted only when the cursor changes row
     * (struct-s06 dec7: 3995 with the new row's 8 accepted). */
    return s->cell == SX_WIDTH ? sx_bad_width(f) : sx_bad_dec(f);
}
/* Complain about the cell the cursor is in or goes to. */
static int sx_refuse(sx_state *s, int cell, const char *msg)
{
    if ((cell != s->cell || !s->live) && sx_enter(s, cell)) return -1;
    return sx_error(s, msg) ? -1 : 1;
}
/* A row is left only when all of it is right (struct-s38, s42): name, width
 * and decimals in turn. 1 when it was not, with the message shown. */
static int sx_check(sx_state *s)
{
    const sx_field *f = &s->f[s->cur];
    const char *m = sx_store(s);
    if (m) return sx_refuse(s, s->cell, m);
    if (!f->name[0]) return sx_refuse(s, SX_NAME, "Illegal field name");
    if ((m = sx_bad_width(f)) != 0) return sx_refuse(s, SX_WIDTH, m);
    if ((m = sx_bad_dec(f)) != 0) return sx_refuse(s, SX_DEC, m);
    return 0;
}
/* Ctrl-T takes the word at the cursor, or the blanks before the next one
 * (struct-s34 ctrlt, s52 c: "  5" becomes "5"). */
static void sx_delete_word(sx_state *s)
{
    char *b = s->g.buf;
    int w = (int)s->g.width, to = s->st.pos, from = to;
    while (from < w && b[from] != ' ') from++;
    while (from < w && b[from] == ' ') from++;
    while (to < w) b[to++] = from < w ? b[from++] : ' ';
    s->g.started = 1;
    ibase_get_paint(s->ip, &s->g);
    sx_recursor(s);
}
/* In the name of the last row, and nothing there. */
static int sx_blank_last(sx_state *s)
{
    char t[11];
    if (s->cell != SX_NAME || s->cur != s->n - 1 || s->f[s->cur].name[0]) return 0;
    sx_cell_text(s, t, sizeof t);
    return !t[0];
}
/* Leaving a cell forward (Enter, Right past its end, a full GET): store and
 * check the value, then go on. Returns SX_GO, or SX_SAVE for a blank name on
 * the blank last row (struct-s03 width0, s11 blankend) with the cursor at its
 * start, or -1. */
static int sx_next(sx_state *s)
{
    sx_field *f = &s->f[s->cur];
    const char *m;
    if (sx_blank_last(s) && !s->st.pos) return SX_SAVE;             /* struct-s51 */
    if ((m = sx_store(s)) != 0) return sx_refuse(s, s->cell, m) < 0 ? -1 : SX_GO;
    if (s->cell == SX_NAME) return sx_enter(s, SX_TYPE) ? -1 : SX_GO;
    if (s->cell == SX_TYPE) {
        /* Date, logical and memo widths are fixed (struct-s01, s10). */
        /* A type committed as C drops the decimals (struct-s16-convert
         * retyped; while Space cycles they stay on screen, s10 balchar). */
        if (f->type == 'C') { f->dec = 0; f->has_dec = 0; }
        if (f->type == 'C' || f->type == 'N') return sx_enter(s, SX_WIDTH) ? -1 : SX_GO;
        f->width = f->type == 'D' ? 8 : f->type == 'L' ? 1 : 10;
        f->dec = 0; f->has_dec = 0;
    } else if (s->cell == SX_WIDTH && f->type == 'N') return sx_enter(s, SX_DEC) ? -1 : SX_GO;
    return sx_goto_row(s, s->cur + 1, SX_NAME) ? -1 : SX_GO;
}
/* Left and Home keep what a cell holds when it is valid. */
static void sx_commit_quiet(sx_state *s)
{
    sx_field *f = &s->f[s->cur];
    if (!s->live) return;
    if (s->cell == SX_NAME) {
        char t[11]; int i;
        sx_cell_text(s, t, sizeof t);
        if (!t[0]) return;
        for (i = 0; i < s->n; i++) if (i != s->cur && !rt_strncmp(s->f[i].name, t, 11)) return;
        rt_memset(f->name, 0, sizeof f->name);
        rt_memcpy(f->name, t, rt_strlen(t));
    } else {
        unsigned v = 0;
        int n = sx_cell_number(s, &v);
        if (n <= 0) return;
        if (s->cell == SX_WIDTH) { if (v >= 1 && v <= (f->type == 'N' ? 19u : 254u)) f->width = (uint8_t)v; }
        else if (v <= 15 && (!v || (int)v <= (int)f->width - 2)) { f->dec = (uint8_t)v; f->has_dec = 1; }
    }
}
/* Left from a cell's first position: the cell before it, or the last cell of
 * the row above (struct-s08 left: width to type). */
static int sx_prev(sx_state *s)
{
    if (s->cell > SX_NAME) {
        if (s->cell != SX_TYPE) sx_commit_quiet(s);
        return sx_enter(s, s->cell - 1);
    }
    if (s->cur == 0) return 0;
    {
        const sx_field *p = &s->f[s->cur - 1];
        return sx_goto_row(s, s->cur - 1, p->type == 'N' ? SX_DEC : p->type == 'C' ? SX_WIDTH : SX_TYPE);
    }
}

/* A blank row goes when the cursor leaves it upward, and the cursor stays
 * where it was (struct-s43 up, s45 pgup). 1 when that was all. */
static int sx_leave_blank(sx_state *s)
{
    if (s->f[s->cur].name[0] || s->n < 2) return 0;
    sx_delete_row(s, s->cur);
    return sx_enter(s, SX_NAME) ? -1 : 1;
}
/* Home, and Backspace at a cell's first position: the cell before, or from
 * a name the name above (struct-s33, s34, s37). */
static int sx_back(sx_state *s)
{
    int rc;
    if (s->cell > SX_NAME) {
        sx_commit_quiet(s);
        return sx_enter(s, s->cell - 1) ? -1 : SX_GO;
    }
    if ((rc = sx_leave_blank(s)) != 0 || (rc = sx_check(s)) != 0) return rc < 0 ? -1 : SX_GO;
    return sx_goto_row(s, s->cur ? s->cur - 1 : 0, SX_NAME) ? -1 : SX_GO;
}
/* The window moves by one column of fields and the cursor goes to the column
 * that comes into its place; at the last column the cursor moves instead,
 * past the last field to a new one (struct-s36, s44, s46). */
static int sx_step(sx_state *s, int right)
{
    int rpc = sx_rpc(s), second = s->cur >= s->top + rpc, to = s->cur, top = s->top;
    if (right) {
        if (top + 2 * rpc <= s->n) { top += rpc; if (!second) to += rpc; }
        else to += rpc;
        if (to >= s->n) to = s->n;
    } else {
        if (top) top -= rpc;
        else if (!second) return 0;
        if (second) to -= rpc;
    }
    return sx_show(s, to, top);
}
/* Ctrl-Right and Ctrl-Left. */
static int sx_pan(sx_state *s, int right)
{
    int rc = sx_check(s);
    if (!rc) rc = sx_step(s, right);
    if (!rc) rc = sx_enter(s, SX_NAME);
    return rc < 0 ? -1 : SX_GO;
}

/* ---- the Ctrl-Home menu (struct-s18 ... s32, s39, s40) -------------------- */
static void sx_clock(sx_state *s)
{
    /* The clock is painted when the time has changed, as in the designers
     * (cmd/report.c lg_bar, forms-l08): the mint's DOS clock stands still. */
    xb_ctx *ctx = xb_interp_ctx(s->ip);
    uint8_t v[3] = { 0, 0, 0 };
    uint32_t stamp;
    char t[] = "00:00:00 am";
    int i;
    if (s->pal->time) s->pal->time(s->pal, &v[0], &v[1], &v[2]);
    stamp = 0x1000000u | (uint32_t)v[0] << 16 | (uint32_t)v[1] << 8 | v[2];
    if (ctx->gen_clock == stamp) return;
    ctx->gen_clock = stamp;
    if (v[0] >= 12) t[9] = 'p';
    v[0] = (uint8_t)(v[0] % 12 ? v[0] % 12 : 12);
    for (i = 0; i < 3; i++) { t[3 * i] = (char)('0' + v[i] / 10); t[3 * i + 1] = (char)('0' + v[i] % 10); }
    sx_put(s, 0, 68, 0x70, t, 11);
}
/* The number box under Field #. The digits are written over the 1 shown and
 * only they count; every way out but Esc takes the number (struct-s24, s39,
 * s40). The field, or 0 for Esc. */
static int sx_ask_number(sx_state *s)
{
    char row[28], cell[3] = { ' ', ' ', '1' };
    int pos = 0, typed = 0, k;
    rt_memset(row, (char)0xCD, 28);
    row[0] = (char)0xC9; row[27] = (char)0xBB; sx_put(s, 1, 29, 0x07, row, 28);
    row[0] = (char)0xC8; row[27] = (char)0xBC; sx_put(s, 3, 29, 0x07, row, 28);
    sx_put(s, 2, 29, 0x07, "\xBA" "Enter field number:       \xBA", 28);
    sx_blank(s, 24);
    for (;;) {
        int v, out = 0;
        sx_put(s, 2, 51, 0x70, cell, 3);
        sx_cursor(s, 2, 51 + pos);
        k = sx_key(s);
        if (k < 0) return -1;
        if (k == IBASE_KEY_ESC) return 0;
        if (k >= '0' && k <= '9') { cell[pos++] = (char)k; typed = 1; }
        else if (k == IBASE_KEY_RIGHT || k == 4) pos++;
        else if ((k == IBASE_KEY_LEFT || k == 19) && pos) { pos--; continue; }
        else if (k == IBASE_KEY_BS && pos) {
            for (pos--, k = pos; k < 2; k++) cell[k] = cell[k + 1];
            cell[2] = ' ';
            continue;
        } else if (k < 32 || k >= 127) out = 1;
        if (!out && pos < 3) continue;
        for (v = k = 0; k < (typed && pos ? pos : 3) && (cell[k] != ' ' || !v); k++) if (cell[k] != ' ') v = v * 10 + cell[k] - '0';
        if (v >= 1 && v <= s->n) return v;
        {
            /* The designers' message; III+ then waits for SPACE. */
            char m[40] = " RANGE is 1 to ";
            int n = 15;
            if (s->n >= 100) m[n++] = (char)('0' + s->n / 100);
            if (s->n >= 10) m[n++] = (char)('0' + s->n / 10 % 10);
            m[n++] = (char)('0' + s->n % 10);
            rt_memcpy(m + n, " (press SPACE)", 15);
            sx_centre(s, 24, 0x07, m);
        }
        while ((k = sx_key(s)) >= 0 && k != ' ') ;
        if (k < 0) return -1;
        sx_blank(s, 24);
        pos = typed = 0;
    }
}
/* Bottom, Top, Field #, Save and Abandon on row 0. */
static int sx_menu(sx_state *s)
{
    static const struct { uint8_t at, len; const char *name, *help; } item[5] = {
        { 0, 8, " Bottom ", "Go to the last field in the file structure." },
        { 16, 5, " Top ", "Go to the first field in the file structure." },
        { 29, 9, " Field # ", "Go to a specific field name in the file structure." },
        { 45, 6, " Save ", "Toggle cursor menu." },              /* III+'s own help (s18, s23) */
        { 58, 9, " Abandon ", "Toggle cursor menu." }
    };
    int at = 0, i, k, to = -1, rpc = sx_rpc(s), pick = 0, rc = sx_check(s);
    if (rc) return rc < 0 ? -1 : SX_GO;
    sx_drop(s);
    sx_clock(s);
    sx_centre(s, 23, 0x0F, "Position selection bar with \x1B\x1A.  Select with \x11\xC4\xD9.");
    while (!pick) {
        char bar[68];
        rt_memset(bar, ' ', sizeof bar);
        for (i = 0; i < 5; i++) rt_memcpy(bar + item[i].at, item[i].name, item[i].len);
        sx_put(s, 0, 0, 0x0F, bar, 68);
        sx_put(s, 0, item[at].at, 0x70, item[at].name, item[at].len);
        sx_centre(s, 24, 0x07, item[at].help);
        sx_cursor(s, 0, item[at].at + 1);
        k = sx_key(s);
        if (k < 0) return -1;
        if (k == IBASE_KEY_ESC || k == IBASE_KEY_CTRLHOME) break;      /* struct-s53 */
        if (k == IBASE_KEY_ENTER) pick = 1;
        else if (k == IBASE_KEY_RIGHT || k == IBASE_KEY_DOWN || k == IBASE_KEY_END || k == IBASE_KEY_PGDN) at = (at + 1) % 5;
        else if (k == IBASE_KEY_LEFT || k == IBASE_KEY_UP || k == IBASE_KEY_HOME || k == IBASE_KEY_PGUP) at = (at + 4) % 5;
        else for (i = 0; i < 5; i++) if ((k & ~32) == item[i].name[1]) { at = i; pick = 1; }
        if (pick && at == 2) {
            sx_put(s, 0, 0, 0x0F, bar, 68);
            sx_put(s, 0, 29, 0x70, item[2].name, 9);
            if ((to = sx_ask_number(s)) < 0) return -1;
        }
    }
    for (i = 0; i < 4; i++) sx_blank(s, i);
    sx_bytes(s);
    if (pick && at == 4) return SX_ABANDON;
    if (pick && at == 3) return SX_SAVE;
    /* Bottom shows the last column of fields first, Field # the field in
     * the second column when it has one before it (struct-s27, s31). */
    if (pick && at == 0) return sx_show(s, s->n - 1, (s->n - 1) / rpc * rpc) ? -1 : SX_GO;
    if (pick && at == 1) return sx_show(s, 0, 0) ? -1 : SX_GO;
    if (pick && to > 0) return sx_show(s, to - 1, to > rpc ? ((to - 1) / rpc - 1) * rpc : 0) ? -1 : SX_GO;
    return sx_enter(s, SX_NAME) ? -1 : SX_GO;
}

/* ---- Ctrl-End, Esc and the editing loop ----------------------------------- */
static int sx_fields(const sx_state *s)
{
    int i, k = 0;
    for (i = 0; i < s->n; i++) if (s->f[i].name[0]) k++;
    return k;
}
static int sx_renamed(const sx_state *s)
{
    int i;
    for (i = 0; i < s->n; i++)
        if (s->f[i].from >= 0 && rt_strncmp(s->f[i].name, s->orig[s->f[i].from], 11)) return 1;
    return 0;
}
/* Back to the form after "Any other key": the blank last row is dropped and
 * the cursor returns to a name cell (struct-s07 renamed/saved, s11 resumed). */
static int sx_resume(sx_state *s)
{
    if (s->cur == s->n - 1 && !s->f[s->cur].name[0] && s->n > 1)
        return sx_goto_row(s, s->cur - 1, SX_NAME);
    sx_status(s);
    return sx_enter(s, SX_NAME);
}
/* Ctrl-End (or Enter on the blank last name). Returns 1 to write the
 * table (*copied for MODIFY's "COPIED" answer), 0 when editing resumes,
 * -1 when input ends. */
static int sx_confirm(sx_state *s, int *copied)
{
    int k, end;
    *copied = 0;
    sx_drop(s);
    if (s->modify && sx_renamed(s)) {
        /* struct-s07 asked, s09: a field was renamed. */
        end = sx_centre(s, 23, 0x0F, "Should data be COPIED from backup for all fields? (Y/N) ");
        sx_blank(s, 24);
        sx_cursor(s, 23, end + 1);
        if ((k = sx_key(s)) < 0) return -1;
        *copied = sx_yes(k);
    }
    end = sx_centre(s, 23, 0x0F, "Press ENTER to confirm.  Any other key to resume.");
    if (!s->modify) sx_blank(s, 24);
    else sx_centre(s, 24, 0x07, *copied ? "Database records will be COPIED from backup for all fields."
                                        : "Database records will be APPENDED from backup fields of the same name only!!");
    sx_cursor(s, 23, end + 2);
    if ((k = sx_key(s)) < 0) return -1;
    if (k != IBASE_KEY_ENTER) return sx_resume(s) ? -1 : 0;
    if (!sx_fields(s)) {
        /* struct-s02 endempty2 */
        sx_centre(s, 23, 0x0F, "Empty structure will not be saved.");
        sx_centre(s, 24, 0x07, "Press any key to continue...");
        sx_cursor(s, 24, 54);
        if (sx_key(s) < 0) return -1;
        return sx_resume(s) ? -1 : 0;
    }
    return 1;
}
static int sx_toggle_menu(sx_state *s)
{
    char text[10]; int pos = s->st.pos, cell = s->cell, live = s->live;
    if (live) rt_memcpy(text, s->g.buf, s->g.width);
    sx_drop(s);
    s->menu = !s->menu;
    xb_interp_ctx(s->ip)->menu_off = !s->menu;
    /* The window is laid out afresh, in pages of two columns (struct-s11,
     * s12 nomenu, s49, s50). */
    s->top = s->cur / (2 * sx_rpc(s)) * (2 * sx_rpc(s));
    sx_paint(s);
    if (sx_enter(s, cell)) return -1;
    if (live) {
        rt_memcpy(s->g.buf, text, s->g.width);
        ibase_get_paint(s->ip, &s->g);
        s->st.pos = pos;
        sx_recursor(s);
    }
    return 0;
}
/* The cell to land in on another row: the same one where that row has it. */
static int sx_cell_on(const sx_state *s, int row, int cell)
{
    char t = row < s->n ? s->f[row].type : 'C';
    if (cell == SX_DEC && t != 'N') cell = SX_WIDTH;
    if (cell == SX_WIDTH && t != 'C' && t != 'N') cell = SX_TYPE;
    return cell;
}
static int sx_name_key(int k, int pos)
{
    if (k >= 'a' && k <= 'z') k -= 32;
    if (k >= 'A' && k <= 'Z') return k;
    if (pos > 0 && ((k >= '0' && k <= '9') || k == '_')) return k;
    return 0;   /* struct-s03 digit, chars: refused, nothing moves */
}
/* A key for a cell: F2 to F10 type their text, Enter for its semicolon
 * (struct-s56, s57); messages and the menu take the key itself. */
static int sx_typed(sx_state *s)
{
    int k;
    while (!s->typed || !*s->typed) {
        k = sx_key(s);
        if (k < IBASE_KEY_F2 || k > IBASE_KEY_F10) return k;
        for (s->typed = ibase_function_keys; k > IBASE_KEY_F2; k--) s->typed += rt_strlen(s->typed) + 1;
    }
    k = *s->typed++;
    return k == ';' ? IBASE_KEY_ENTER : k;
}
static int sx_edit(sx_state *s)
{
    for (;;) {
        int k = sx_typed(s), rc = SX_GO;
        sx_field *f = &s->f[s->cur];
        if (k < 0) return SX_EOF;
        if (k == 0 || k >= IBASE_KEY_F2) continue;
        if (k == IBASE_KEY_F1) { if (sx_toggle_menu(s)) return SX_EOF; continue; }
        if (k == IBASE_KEY_ESC) {
            /* struct-s02 escempty, escask: row 24 keeps its guidance. */
            int end = sx_centre(s, 23, 0x0F, "Are you sure you want to abandon operation? [Y/N]");
            sx_cursor(s, 23, end + 2);
            if ((k = sx_key(s)) < 0) return SX_EOF;
            if (sx_yes(k)) return SX_ABANDON;
            sx_guide(s);
            sx_recursor(s);
            continue;
        }
        if (k == IBASE_KEY_CTRLEND || k == 23) {
            /* A last row still blank does not count (struct-s43 cend, s48). */
            if (!sx_blank_last(s) && (rc = sx_check(s)) != 0) { if (rc < 0) return SX_EOF; continue; }
            return SX_SAVE;
        }
        if (k == IBASE_KEY_INS || k == 22) {
            (void)pal_insert(s->pal, !pal_insert(s->pal, -1));
            sx_blank(s, 0);                 /* no scoreboard on this page (s54) */
            sx_status(s);
            sx_recursor(s);
            continue;
        }
        if (k == IBASE_KEY_CTRLHOME) {
            if ((rc = sx_menu(s)) < 0) return SX_EOF;
            if (rc != SX_GO) return rc;
            continue;
        }
        if (k == IBASE_KEY_CTRLRIGHT || k == IBASE_KEY_CTRLLEFT) {
            if (sx_pan(s, k == IBASE_KEY_CTRLRIGHT) < 0) return SX_EOF;
            continue;
        }
        if (k == 14) {   /* Ctrl-N: a blank row before this one (struct-s04 inserted) */
            int i;
            if (s->n >= SX_MAX) continue;
            if ((rc = sx_check(s)) != 0) { if (rc < 0) return SX_EOF; continue; }   /* struct-s42 */
            sx_drop(s);
            for (i = s->n; i > s->cur; i--) s->f[i] = s->f[i - 1];
            sx_blank_field(&s->f[s->cur]);
            s->n++;
            sx_rows(s); sx_bytes(s); sx_status(s);
            if (sx_enter(s, SX_NAME)) return SX_EOF;
            continue;
        }
        if (k == 21) {   /* Ctrl-U: this row goes (struct-s04 deleted, s10) */
            sx_delete_row(s, s->cur);
            if (sx_enter(s, SX_NAME)) return SX_EOF;
            continue;
        }
        if (k == IBASE_KEY_UP || k == 5 || k == IBASE_KEY_DOWN || k == 24) {
            int up = k == IBASE_KEY_UP || k == 5, to = s->cur + (up ? -1 : 1);
            if ((up && (rc = sx_leave_blank(s)) != 0) || (rc = sx_check(s)) != 0) { if (rc < 0) return SX_EOF; continue; }
            if (to < 0) to = 0;
            if (sx_goto_row(s, to, sx_cell_on(s, to, s->cell))) return SX_EOF;
            continue;
        }
        if (k == IBASE_KEY_PGUP || k == IBASE_KEY_PGDN) {
            int step = 2, up = k == IBASE_KEY_PGUP;
            if ((up && (rc = sx_leave_blank(s)) != 0) || (rc = sx_check(s)) != 0) { if (rc < 0) return SX_EOF; continue; }
            /* Two columns of fields: what two pans do (struct-s46). */
            for (rc = 0; !rc && step && s->f[s->cur].name[0]; step--) rc = sx_step(s, !up);
            if (rc < 0) return SX_EOF;
            continue;
        }
        if (s->cell == SX_TYPE) {
            char u = (char)(k >= 'a' && k <= 'z' ? k - 32 : k);
            if (k == ' ') {
                /* struct-s04 space1, space3, s10: C N D L M in turn. */
                static const char cycle[] = "CNDLMC";
                int i = 0;
                while (cycle[i] && cycle[i] != f->type) i++;
                f->type = cycle[i + 1] ? cycle[i + 1] : 'C';
                sx_row(s, s->cur);
                sx_centre(s, 24, 0x07, sx_type_help(f->type));
                sx_recursor(s);
                continue;
            }
            if (u == 'C' || u == 'N' || u == 'D' || u == 'L' || u == 'M') {
                f->type = u;
                sx_row(s, s->cur);
                rc = sx_next(s);
            } else if (k == IBASE_KEY_ENTER || k == IBASE_KEY_RIGHT || k == 4) rc = sx_next(s);
            else if (k == IBASE_KEY_LEFT || k == 19) rc = sx_prev(s);
            else if (k == IBASE_KEY_END || k == 6) rc = sx_next(s);
            else if (k == IBASE_KEY_HOME || k == 1) rc = sx_back(s);
            else if (k >= 32 && k < 127) rc = sx_error(s, "Field type must be C, N, D, L or M.");   /* struct-s08 typed9 */
            else continue;
        } else if (k == IBASE_KEY_ENTER) rc = sx_next(s);
        else if (k == IBASE_KEY_END || k == 6) {
            /* A cell on; the blank last name is refused, not saved (s45). */
            if ((rc = sx_next(s)) == SX_SAVE) rc = sx_refuse(s, SX_NAME, "Illegal field name") < 0 ? -1 : SX_GO;
        } else if (k == IBASE_KEY_HOME || k == 1 || (k == IBASE_KEY_BS && s->st.pos == 0)) rc = sx_back(s);
        else if ((k == IBASE_KEY_RIGHT || k == 4) && s->st.pos >= (int)s->g.width - 1) rc = sx_next(s);
        else if ((k == IBASE_KEY_LEFT || k == 19) && s->st.pos == 0) rc = sx_prev(s);
        else {
            if (k == 20) { sx_delete_word(s); continue; }
            if (k == 25 && s->cell == SX_WIDTH) s->g.started = 1;
            if (s->cell == SX_NAME && k >= 32 && k < 127 && !(k = sx_name_key(k, s->st.pos))) continue;
            rc = ibase_get_key(s->ip, &s->g, &s->st, k);
            if (rc < 0) return SX_EOF;
            if (rc == IBASE_GET_FULL) rc = sx_next(s);
            else rc = SX_GO;
        }
        if (rc < 0) return SX_EOF;
        if (rc == SX_SAVE) return SX_SAVE;
    }
}

/* ---- writing the table ---------------------------------------------------- */
static void sx_clear(sx_state *s)
{
    int r;
    sx_drop(s);
    for (r = 0; r < 25; r++) sx_blank(s, r);
    /* struct-s01 done: the page is cleared and the prompt comes on row 24. */
    sx_cursor(s, 24, 0);
    ibase_status_repaint(s->ip);        /* under STATUS ON (struct-s55) */
}
/* path with its extension replaced by `ext` (".BAK", ".DBT", ".TBK"). */
static void sx_with_ext(char *out, const char *path, const char *ext)
{
    uint32_t n = rt_strlen(path), i, dot = n;
    for (i = 0; i < n; i++) {
        if (path[i] == '\\' || path[i] == '/' || path[i] == ':') dot = n;
        else if (path[i] == '.') dot = i;
    }
    if (dot > SX_PATH - 5) dot = SX_PATH - 5;
    rt_memcpy(out, path, dot);
    rt_memcpy(out + dot, ext, 5);
}
static void sx_base(char *out, const char *path)
{
    const char *b = path;
    int n = 0;
    for (const char *p = path; *p; p++) if (*p == ':' || *p == '\\' || *p == '/') b = p + 1;
    while (b[n] && b[n] != '.' && n < 23) { out[n] = (char)(b[n] >= 'a' && b[n] <= 'z' ? b[n] - 32 : b[n]); n++; }
    out[n] = 0;
}
static int sx_schema(const sx_state *s, dbf_field_spec *spec, int *src)
{
    int i, k = 0;
    for (i = 0; i < s->n; i++) {
        if (!s->f[i].name[0]) continue;
        spec[k].name = s->f[i].name; spec[k].type = s->f[i].type;
        /* A type cycled to D, L or M on the way out keeps its old width on
         * screen but is saved at its fixed width (struct-s04 space3, done). */
        spec[k].field_len = s->f[i].type == 'D' ? 8 : s->f[i].type == 'L' ? 1
                          : s->f[i].type == 'M' ? 10 : s->f[i].width;
        spec[k].dec = s->f[i].type == 'N' ? s->f[i].dec : 0;
        if (src) src[k] = s->f[i].from;
        k++;
    }
    return k;
}
static int sx_has_memo(const dbf_field_spec *spec, int n)
{
    int i;
    for (i = 0; i < n; i++) if (spec[i].type == 'M') return 1;
    return 0;
}
/* A memo file that received no memo ends with one 0x1A after its header
 * block, 513 bytes (struct-s01 NEWT.DBT, struct-s10 CLIENTS.DBT); the
 * first memo written later lands on top of it. */
static int sx_memo_eof(ibase_pal_t *pal, const char *memo)
{
    static const uint8_t eof = 0x1a;
    pal_fd fd = pal->open(pal, memo, PAL_RDWR);
    if (fd < 0) return -1;
    int32_t end = pal->seek(pal, fd, 0, PAL_SEEK_END);
    int bad = end < 0 || (end == 512 && pal->write(pal, fd, &eof, 1) != 1);
    return pal->close(pal, fd) || bad ? -1 : 0;
}
static dbf_field_spec sx_spec[SX_MAX];
static int sx_src[SX_MAX];
/* CREATE: write the empty table (and its memo file) and open it in the
 * current work area (struct-s13, s14 after: DBF() C:MISC.dbf, 0 records). */
static int sx_write_new(sx_state *s, const char *path, int defaulted, int *ec)
{
    ibase_pal_t *pal = s->pal;
    wa_env *env = xb_interp_env(s->ip);
    int area = wa_selected(env), nf = sx_schema(s, sx_spec, 0);
    int has_memo = sx_has_memo(sx_spec, nf), rc;
    ibase_file_write table = {0}, memos = {0};
    dbf_table *out = 0;
    char memo[SX_PATH];
    rc = ibase_file_stage_closed(&table, pal, path);
    if (!rc && has_memo) {
        sx_with_ext(memo, path, ".DBT");
        rc = (wa_output_is_open(env, memo) && !wa_name_is_open(env, path, 0)) ||
             ibase_file_stage_closed(&memos, pal, memo);
    }
    if (!rc) rc = dbf_create(pal, table.stage, sx_spec, nf, &out) || dbf_flush(out);
    if (out) dbf_close(out);
    if (!rc && has_memo) {
        dbt_file *m = 0;
        rc = dbt_create(pal, memos.stage, &m) || dbt_flush(m);
        if (m) dbt_close(m);
        if (!rc) rc = sx_memo_eof(pal, memos.stage);
    }
    if (!rc) {
        wa_close(env, area);
        if (ibase_file_install(&table, 0)) { table.pal = 0; rc = -1; }
        if (!rc && has_memo && ibase_file_install(&memos, 0)) { memos.pal = 0; rc = -1; }
        if (!rc) rc = wa_set_open_rw(env, area, path, 0, 0);
    }
    if (rc) {
        if (memos.pal) (void)ibase_file_restore(&memos);
        if (table.pal) (void)ibase_file_restore(&table);
        *ec = 29;
        return -1;
    }
    if (has_memo) ibase_file_accept(&memos);
    ibase_file_accept(&table);
    wa_note_default_ext(env, area, defaulted);
    return 0;
}
/* MODIFY STRUCTURE: the table becomes .BAK and its memo .TBK (struct-s05,
 * s15: both byte for byte the originals), the new table is written, and the
 * records are appended from the backup by field name, or by position when
 * the answer to "COPIED ... for all fields?" was Y (struct-s09). A field
 * whose type changed is converted (sx_convert). */
/* A value carried across a type change (struct-s16-convert, real III+):
 * C to N is VAL, C to D is CTOD (rolling over: 13/45/92 is 02/14/93), N to
 * C is STR at the old width and decimals (a blank number gives 0.00), D to
 * C is DTOC (a blank date keeps its slashes), L to C and C to L copy the
 * byte as it is (C "n" stays n, which reads as .F.). N to D and D to N are
 * left blank, and so is any change to or from a memo (struct-s10). */
static int sx_convert(xb_interp *ip, dbf_table *src, uint32_t r, const dbf_field_t *of,
                      const xb_val *in, char to, xb_val *out, uint8_t *raw)
{
    xb_ctx *ctx = xb_interp_ctx(ip);
    xb_val a[3];
    int err = 0;
    const uint8_t *p;
    uint16_t n;
    *out = xb_u();
    *raw = 0;
    if (of->type == 'C' && to == 'N') return xb_call_builtin("VAL", 3, in, 1, ctx, out, &err) ? -1 : 0;
    if (of->type == 'C' && to == 'D') return xb_call_builtin("CTOD", 4, in, 1, ctx, out, &err) ? -1 : 0;
    if (of->type == 'D' && to == 'C') return xb_call_builtin("DTOC", 4, in, 1, ctx, out, &err) ? -1 : 0;
    if (of->type == 'N' && to == 'C') {
        a[0] = in->t == XB_N ? *in : xb_n(0.0);
        a[1] = xb_n((double)of->field_len);
        a[2] = xb_n((double)of->dec_count);
        return xb_call_builtin("STR", 3, a, 3, ctx, out, &err) ? -1 : 0;
    }
    if ((of->type == 'L' && to == 'C') || (of->type == 'C' && to == 'L')) {
        if (dbf_field_bytes(src, r, of, &p, &n) || !n) return 0;
        if (to == 'C') *out = xb_c((const char *)p, 1);
        else *raw = p[0];
    }
    return 0;
}
typedef struct {
    ibase_file_write data, backup;
} sx_rewrite_file;

/* Keep the original table under its period backup name without copying it.
 * The old contents of that backup stay in the transaction until reopen. */
static int sx_install_rewrite(sx_rewrite_file *file, int replacement)
{
    ibase_file_write *data = &file->data, *backup = &file->backup;
    ibase_pal_t *pal = data->pal;
    if (replacement) {
        if (ibase_file_install(data, 0)) { data->pal = 0; return -1; }
    } else {
        if (pal->rename(pal, data->name, data->backup)) return -1;
        data->old = 1;
    }
    if (!data->old) return 0;
    pal_fd fd = pal->open(pal, backup->name, PAL_RD);
    if (fd >= 0) {
        if (pal->close(pal, fd) || pal->rename(pal, backup->name, backup->backup)) return -1;
        backup->old = 1;
    } else if (fd != -PAL_ENOENT) return -1;
    if (pal->rename(pal, data->backup, backup->name)) return -1;
    backup->installed = 1;
    return 0;
}

static void sx_restore_rewrite(sx_rewrite_file *file)
{
    ibase_file_write *data = &file->data, *backup = &file->backup;
    if (backup->installed) {
        if (data->pal->rename(data->pal, backup->name, data->backup)) {
            /* The original is still at the permanent backup name. */
            if (backup->old) ibase_file_recovery(backup);
            backup->old = 0;
            ibase_file_recovery(backup);
            return;
        }
        backup->installed = 0;
    }
    if (backup->pal) (void)ibase_file_restore(backup);
    if (data->pal) (void)ibase_file_restore(data);
}

static void sx_accept_rewrite(sx_rewrite_file *file)
{
    /* A promoted predecessor has already left the temporary backup name. */
    if (!file->data.installed) ibase_file_abort(&file->data);
    file->data.old = 0;
    ibase_file_accept(&file->data);
    if (file->backup.pal) {
        ibase_file_accept(&file->backup);
        ibase_file_abort(&file->backup);
    }
}

static int sx_write_modified(sx_state *s, int copied, int *ec)
{
    ibase_pal_t *pal = s->pal;
    wa_env *env = xb_interp_env(s->ip);
    int area = wa_selected(env), nf = sx_schema(s, sx_spec, sx_src), i, j, rc = 0, del;
    dbf_table *src = wa_table(env, area), *out = 0;
    dbt_file *om = wa_memo(env, area), *nm = 0;
    sx_rewrite_file table = {0}, memos = {0};
    char path[SX_PATH], bak[SX_PATH], memo[SX_PATH], tbk[SX_PATH], alias[16];
    int had_memo = dbf_has_memo(src), has_memo = sx_has_memo(sx_spec, nf), defaulted, closed = 0;
    uint32_t n, r;
    static xb_val row[SX_MAX], put[SX_MAX];
    static uint8_t raw[SX_MAX];
    xb_ctx *ctx = xb_interp_ctx(s->ip);
    uint32_t mark = ctx->scratch_used;
    const char *a = wa_alias(env, area);
    uint32_t len = rt_strlen(dbf_name(src));
    if (len >= SX_PATH - 5) { *ec = 29; return -1; }
    rt_memcpy(path, dbf_name(src), len + 1);
    rt_memset(alias, 0, sizeof alias);
    for (i = 0; a && a[i] && i < 15; i++) alias[i] = a[i];
    defaulted = len >= 4 && !rt_strncmp(path + len - 4, ".DBF", 4);
    sx_with_ext(bak, path, ".BAK"); sx_with_ext(memo, path, ".DBT"); sx_with_ext(tbk, path, ".TBK");
    if (ibase_file_stage_closed(&table.data, pal, path) || ibase_file_stage_closed(&table.backup, pal, bak) ||
        ((had_memo || has_memo) && ibase_file_stage_closed(&memos.data, pal, memo)) ||
        ((had_memo || has_memo) && ibase_file_stage_closed(&memos.backup, pal, tbk))) rc = 29;
    if (!rc && ((had_memo && !om) || dbf_create(pal, table.data.stage, sx_spec, nf, &out))) rc = 29;
    if (!rc && has_memo && dbt_create(pal, memos.data.stage, &nm)) rc = 29;
    n = dbf_nrec(src);
    for (r = 1; !rc && r <= n; r++) {
        if (dbf_read_rec(src, r, row, &del)) { rc = 29; break; }
        for (j = 0; j < nf; j++) {
            int from = -1;
            const dbf_field_t *of;
            put[j] = xb_u();
            raw[j] = 0;
            if (copied) from = j < (int)dbf_nfields(src) ? j : -1;
            else for (i = 0; i < (int)dbf_nfields(src); i++)
                if (!rt_strncmp(dbf_field(src, i)->name, sx_spec[j].name, 11)) { from = i; break; }
            if (from < 0) continue;
            of = dbf_field(src, from);
            if (of->type != sx_spec[j].type) {
                if (sx_convert(s->ip, src, r, of, &row[from], sx_spec[j].type, &put[j], &raw[j])) { rc = 29; break; }
            } else put[j] = row[from];
            if (sx_spec[j].type == 'C' && put[j].t == XB_C && put[j].u.c.len > sx_spec[j].field_len)
                put[j].u.c.len = sx_spec[j].field_len;
            if (of->type == 'M') {
                uint8_t *text; uint32_t tl, nb;
                put[j] = xb_u();
                if (row[from].t == XB_M && nm && om) {
                    double b = dec_parse(row[from].u.c.p, row[from].u.c.len);
                    if (dbt_read(om, (uint32_t)b, &text, &tl) || dbt_append(nm, text, tl, &nb)) { rc = 29; break; }
                    put[j] = xb_n((double)nb);
                }
            }
        }
        if (rc) break;
        if (dbf_append_rec(out, put, del)) { rc = 29; break; }
        /* A logical with no value is a blank, as APPEND BLANK writes it
         * (data-d01), not the codec's '?'; one converted from C keeps its
         * byte (struct-s16-convert). */
        for (j = 0; j < nf; j++)
            if (sx_spec[j].type == 'L' && put[j].t != XB_L) {
                xb_val b = xb_c(raw[j] ? (const char *)&raw[j] : " ", 1);
                (void)dbf_replace_bytes(out, r, j, &b);
            }
        ctx->scratch_used = mark;
    }
    if (!rc && dbf_flush(out)) rc = 29;
    if (out) dbf_close(out);
    if (nm) {
        if (!rc && dbt_flush(nm)) rc = 29;
        dbt_close(nm);
        if (!rc && sx_memo_eof(pal, memos.data.stage)) rc = 29;
    }
    ctx->scratch_used = mark;
    if (!rc) {
        wa_close(env, area);
        closed = 1;
        if (sx_install_rewrite(&table, 1) ||
            (memos.data.pal && sx_install_rewrite(&memos, has_memo)) ||
            wa_set_open_rw(env, area, path, alias[0] ? alias : 0, 0)) rc = 29;
    }
    if (rc) {
        sx_restore_rewrite(&memos);
        sx_restore_rewrite(&table);
        if (closed && !wa_set_open_rw(env, area, path, alias[0] ? alias : 0, 0))
            wa_note_default_ext(env, area, defaulted);
        *ec = rc;
        return -1;
    }
    if (memos.data.pal) sx_accept_rewrite(&memos);
    sx_accept_rewrite(&table);
    wa_note_default_ext(env, area, defaulted);
    /* III+ reopens the table without its indexes, which stay on disk as they
     * were, on the last record it copied, wherever it stood before (s17). */
    if (n) (void)wa_goto(env, area, n);
    return 0;
}

int ibase_struct_rewrite(xb_interp *ip, const ibase_field_def *f, int n,
                         const char *path, int defaulted, int *ec)
{
    sx_state *s = &S;
    int i;
    rt_memset(s, 0, sizeof *s);
    s->ip = ip; s->pal = xb_interp_pal(ip); s->modify = !path;
    for (i = 0; i < n && i < SX_MAX; i++) {
        rt_memcpy(s->f[i].name, f[i].name, 11);
        s->f[i].type = f[i].type; s->f[i].width = f[i].width; s->f[i].dec = f[i].dec;
    }
    s->n = i;
    return path ? sx_write_new(s, path, defaulted, ec) : sx_write_modified(s, 0, ec);
}

/* ---- the commands --------------------------------------------------------- */
static int sx_run(xb_interp *ip, int modify, const char *path, int defaulted, int *ec)
{
    sx_state *s = &S;
    int rc, copied = 0, k;
    rt_memset(s, 0, sizeof *s);
    s->ip = ip; s->pal = xb_interp_pal(ip); s->modify = modify;
    s->menu = !xb_interp_ctx(ip)->menu_off;
    if (modify) {
        wa_env *env = xb_interp_env(ip);
        dbf_table *t = wa_table(env, wa_selected(env));
        int i, nf = (int)dbf_nfields(t);
        sx_base(s->base, dbf_name(t));
        for (i = 0; i < nf && i < SX_MAX; i++) {
            const dbf_field_t *d = dbf_field(t, i);
            sx_field *f = &s->f[i];
            sx_blank_field(f);
            rt_memcpy(f->name, d->name, rt_strlen(d->name) < 10 ? rt_strlen(d->name) : 10);
            rt_memcpy(s->orig[i], f->name, 11);
            f->type = d->type; f->width = d->field_len; f->dec = d->dec_count;
            f->has_dec = d->type == 'N'; f->from = (int16_t)i;
        }
        s->n = s->norig = i;
    } else sx_base(s->base, path);
    if (!s->n) { sx_blank_field(&s->f[0]); s->n = 1; }
    sx_paint(s);
    if (sx_enter(s, SX_NAME)) { *ec = 43; return -INTERP_ERR_NOMEM; }
    for (;;) {
        rc = sx_edit(s);
        if (rc == SX_EOF || rc == SX_ABANDON) { sx_clear(s); return INTERP_OK; }
        rc = sx_confirm(s, &copied);
        if (rc < 0) { sx_clear(s); return INTERP_OK; }
        if (rc) break;
    }
    if (modify ? sx_write_modified(s, copied, ec) : sx_write_new(s, path, defaulted, ec)) {
        sx_clear(s);
        return -INTERP_ERR_EVAL;
    }
    if (!modify) {
        /* struct-s01 input, s14 append */
        int end = sx_centre(s, 23, 0x0F, "Input data records now? (Y/N) ");
        sx_blank(s, 24);
        sx_cursor(s, 23, end + 1);
        k = sx_key(s);
        sx_clear(s);
        /* struct-s14 append: the APPEND form, CREATE on its bar. */
        if (sx_yes(k)) return ibase_edit_append(ip, IBASE_STATUS_CREATE, ec);
        return INTERP_OK;
    }
    sx_clear(s);
    return INTERP_OK;
}

/* A word of at least four letters that begins `kw` (III+ abbreviations). */
static int sx_word(const char *s, int n, const char *kw)
{
    int i, kl = (int)rt_strlen(kw);
    if (n > kl || n < (kl < 4 ? kl : 4)) return 0;
    for (i = 0; i < n; i++) {
        char c = s[i] >= 'a' && s[i] <= 'z' ? (char)(s[i] - 32) : s[i];
        if (c != kw[i]) return 0;
    }
    return 1;
}
static int sx_token(const char **p, const char **at)
{
    const char *s = *p;
    int n = 0;
    while (*s == ' ' || *s == '\t') s++;
    *at = s;
    while (s[n] && s[n] != ' ' && s[n] != '\t') n++;
    *p = s + n;
    return n;
}
static int sx_other_form(const char *w, int n)
{
    static const char *const forms[] = { "REPORT", "LABEL", "COMMAND", "FILE", "QUERY", "VIEW", "SCREEN" };
    unsigned i;
    for (i = 0; i < sizeof forms / sizeof forms[0]; i++) if (sx_word(w, n, forms[i])) return 1;
    return 0;
}
/* The page is cleared before these messages (struct-s22, s28, s29), but for
 * the bar and the line below it under STATUS ON (s55). */
static int sx_fail(xb_interp *ip, int *ec, int code)
{
    int i;
    S.ip = ip; S.pal = xb_interp_pal(ip);
    if (S.pal->paint) {
        for (i = 0; i < (xb_interp_ctx(ip)->set_status ? 22 : 25); i++) sx_blank(&S, i);
        sx_cursor(&S, 0, 0);
    }
    *ec = code;
    return -INTERP_ERR_EVAL;
}
static int sx_create(xb_interp *ip, const char *args, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    ibase_pal_t *pal = xb_interp_pal(ip);
    char path[SX_PATH], typed[SX_PATH];
    const char *p = args, *w, *rest;
    int n = sx_token(&p, &w), defaulted = 0, dot = 0, i;
    if (n && sx_other_form(w, n)) return CMD_UNKNOWN;
    if ((i = sx_token(&p, &rest)) != 0) {
        if (sx_word(rest, i, "FROM")) return CMD_UNKNOWN;
        xb_interp_ctx(ip)->error_tail = rt_strlen(rest);
        return sx_fail(ip, ec, 10);
    }
    if (n == 1 && *w == '?') return sx_fail(ip, ec, 29);
    if (!n) {
        /* struct-s02 prompt */
        static const char ask[] = "\r\nEnter the name of the new file: ";
        int32_t len;
        xb_interp_output(ip, ask, sizeof ask - 1u);
        len = xb_interp_read_line(ip, typed, sizeof typed - 5u);
        xb_interp_output(ip, "\r", 1u);
        if (len <= 0) return CMD_OK;
        typed[len] = 0;
        p = typed; n = sx_token(&p, &w);
        if (!n) return CMD_OK;
    }
    if (n > SX_PATH - 5) { *ec = 10; return -INTERP_ERR_SYNTAX; }
    rt_memcpy(path, w, (uint32_t)n); path[n] = 0;
    for (i = 0; i < n; i++) {
        if (path[i] == '\\' || path[i] == '/' || path[i] == ':') dot = 0;
        else if (path[i] == '.') dot = 1;
    }
    if (!dot) { rt_memcpy(path + n, ".DBF", 5); defaulted = 1; }
    if (wa_name_is_open(env, path, wa_selected(env))) { *ec = 3; return -INTERP_ERR_EVAL; }
    if (set_get_safety(ip)) {
        pal_fd fd = pal->open(pal, path, PAL_RD);
        if (fd >= 0) {
            /* struct-s14 exists, declined: the name as typed, .dbf when CREATE
             * supplied it; N clears the page and creates nothing. */
            int k;
            (void)pal->close(pal, fd);
            xb_interp_output(ip, "\r\n", 2u);
            xb_interp_output(ip, path, (uint32_t)(defaulted ? n : (int)rt_strlen(path)));
            if (defaulted) xb_interp_output(ip, ".dbf", 4u);
            xb_interp_output(ip, " already exists, overwrite it? (Y/N) ", 37u);
            k = ibase_get_read_key(pal);
            if (!sx_yes(k)) {
                S.ip = ip; S.pal = pal;
                sx_clear(&S);
                return CMD_OK;
            }
        }
    }
    {
        int rc = sx_run(ip, 0, path, defaulted, ec);
        return rc == INTERP_OK ? CMD_OK : rc;
    }
}
static int sx_modify(xb_interp *ip, const char *args, int *ec)
{
    const char *p = args, *w;
    int n = sx_token(&p, &w), rc;
    if (!sx_word(w, n, "STRUCTURE")) return CMD_UNKNOWN;
    /* What follows is not looked at (struct-s29). struct-s05 nouse: "No database is in USE. Enter file name:" */
    rc = xb_interp_ensure_table(ip, ec);
    if (rc == -INTERP_ERR_EVAL) return sx_fail(ip, ec, *ec);
    if (rc <= 0) return rc;
    rc = sx_run(ip, 1, 0, 0, ec);
    return rc == INTERP_OK ? CMD_OK : rc;
}
static int struct_cmd_hook(void *user, xb_interp *ip, const char *verb, const char *args, int *ec)
{
    int n = (int)rt_strlen(verb);
    (void)user;
    if (ec) *ec = 0;
    if (sx_word(verb, n, "CREATE")) return sx_create(ip, args, ec);
    if (sx_word(verb, n, "MODIFY")) return sx_modify(ip, args, ec);
    return CMD_UNKNOWN;
}
int struct_register(xb_interp *ip);
int struct_register(xb_interp *ip)
{
    return xb_interp_add_cmd_hook(ip, struct_cmd_hook, (void *)0);
}
