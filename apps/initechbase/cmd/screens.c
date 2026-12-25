/* cmd/screens.c -- CREATE SCREEN and MODIFY SCREEN (GOLDEN-MASTER item 5):
 * the screen builder of dBASE III PLUS 1.1, the .SCR file it keeps and the
 * .FMT and .TXT files it writes.
 *
 * Every page, key and file here is from genuine III+ 1.1 on DOS 3.30:
 * tests/xbase_prog_diff/screen-mint/forms-s01 to s29, replayed whole by
 * test_ibase_forms_replay; "s09" below is the case of that number. What no
 * capture settles is marked [inferred].
 *
 * The blackboard is one image of 80 columns, 25 rows to a page. A field
 * occupies the bytes 04 05 05 ... in it, as in the .SCR file; boxes lie over
 * the image and do not move with it.
 */
#include <stdint.h>
#include "ibase/interp.h"
#include "ibase/eval.h"
#include "ibase/value.h"
#include "ibase/rt.h"
#include "ibase/pal.h"
#include "ibase/dbf.h"
#include "ibase/workarea.h"
#include "ibase/forms.h"
#include "ibase/edit.h"
#include "ibase/set.h"
#include "ibase/file_write.h"
#include "ibase/ovl.h"
#include "ibase/screens.h"

#define SC_ROWS  500            /* twenty pages */
#define SC_PAGE  25
#define SC_VIEW  21             /* rows of the blackboard on the screen */
#define SC_FLDS  128
#define SC_BOXES 64
#define SC_TPL   50
#define SC_FUN   20
#define SC_LIM   10
#define SC_PATH  80

typedef struct {
    char    name[11], alias[11];
    char    type;
    uint8_t width, dec, get, cells;
    int16_t row, col;
    char    tpl[SC_TPL + 1], fun[SC_FUN + 1], lim[2][SC_LIM + 1];
} sc_fld;
typedef struct { int16_t dbl, r1, c1, r2, c2; } sc_box;
typedef struct {
    xb_interp *ip; ibase_pal_t *pal;
    char path[SC_PATH], name[24];
    char newdb[SC_PATH];                    /* the database made here, until it has a field */
    ibase_field_def db[SC_FLDS]; int ndb, dbopen, dbnew, dbchanged;
    sc_fld f[SC_FLDS]; int nf;
    sc_box b[SC_BOXES]; int nb;
    int row, col, top, shown;               /* the blackboard's cursor and its first row in view */
    int menu, sel, modify, loaded;
    int seen;                               /* the blackboard has been shown */
    int quiet;                              /* Modify again from the blackboard: no Opt */
    int cur;                                /* Modify's field, or -1: a new one */
    char newtype; uint8_t newget, newwidth, newdec;
    int fault;                              /* the error a change to the database met */
    int txt;                                /* a text file was asked for: written on leaving (s14) */
    int popup;                              /* a box is open over Modify */
    uint8_t buf[1024]; int nbuf, rd, err; pal_fd fd;
    char img[SC_ROWS][80];
} sc_state;
static sc_state *sc_p;                      /* acquired for one command */
#define Z (*sc_p)

enum { M_SET, M_MOD, M_OPT, M_EXIT };
enum { K_UP = 0x148, K_DOWN = 0x150, K_LEFT = 0x14B, K_RIGHT = 0x14D, K_HOME = 0x147, K_END = 0x14F,
       K_PGUP = 0x149, K_PGDN = 0x151, K_INS = 0x152, K_DEL = 0x153, K_F10 = 0x144,
       K_CLEFT = 0x173, K_CRIGHT = 0x174, K_FULL = 0x200 };
#define T IBASE_OVL_TEXT(screens)
#define D IBASE_OVL_DATA(screens)

static D const char sc_text[][82] = {
    "Position selection bar - \x18\x19. Select - \x11\xC4\xD9. Leave menu - \x1B\x1A. Blackboard - F10.",
    "Position selection bar - \x18\x19. Change - \x11\xC4\xD9. Leave menu - \x1B\x1A. Blackboard - F10.",
    "Position selection bar - \x18\x19.  Select - \x11\xC4\xD9.  Leave menu - \x1B\x1A.",
    "Enter text.  Drag field or box under cursor with \x11\xC4\xD9.  F10 for menu.",
    "Enter an integer.  \x18\x19 to increase or decrease current value.  Finish with \x11\xC4\xD9.",
    "Enter new value.  Finish with \x11\xC4\xD9.",
    "Enter one or more function symbols without using quotes. Finish with \x11\xC4\xD9.",
    "Enter a picture template without using quotes. Finish with \x11\xC4\xD9.",
    "Enter range value.  Complete with \x11\xC4\xD9.  Exit with Esc.",
    "Position cursor to box corner with \x18\x19\x1B\x1A. Complete with \x11\xC4\xD9. Exit with Esc.",
    "Position cursor to other corner with \x18\x19\x1B\x1A. Complete with \x11\xC4\xD9. Exit with Esc.",
    "Move field with \x18\x19\x1B\x1A. Complete with \x11\xC4\xD9. Exit drag with Esc.",
    "Enter 'Y' or 'N'.",
    "Screen field definition blackboard" };
enum { X_SEL, X_CHANGE, X_NODB, X_BOARD, X_INT, X_NEW, X_FUN, X_TPL, X_RANGE, X_CORNER, X_OTHER, X_DRAG, X_YN, X_DEF };
static D const char sc_help[][66] = {
    "Select a database file to use in defining screen format.",
    "Create a new database file while defining screen format.",
    "Select fields to load onto the blackboard.",
    "Toggle between Edit/GET and Display/SAY.",
    "Enter a field to place on the screen.",
    "Choose a data type for this field.",
    "Enter the width for this field.",
    "Enter the number of decimal places for this field.",
    "Enter a picture function for editing or displaying this field.",
    "Enter a picture template for editing or displaying this field.",
    "Enter the maximum and minimum values allowed for this field.",
    "Generate a text file image of the blackboard.",
    "Draw a single line window or line on the blackboard",
    "Draw a double line window or line on the blackboard",
    "Exit and save changes.",
    "Exit and do not save changes." };
static D const char sc_title[4][10] = { " Set Up ", " Modify ", " Options ", " Exit " };
static D const uint8_t sc_at[4] = { 0, 20, 40, 61 };
static D const char sc_item[][28] = {
    "  Select Database File", "  Create New Database File", "  Load Fields",
    " Generate text file image", " Draw a window or line", "  Single bar", "  Double bar",
    "  Save", "  Abandon" };
static D const char sc_type[5][10] = { "Character", "Numeric", "Logical", "Date", "Memo" };
static D const char sc_letter[6] = "CNLDM";
static D const char sc_def[][28] = {
    " Screen Field Definition", "  Action:  Display/SAY", "  Action : Display/SAY", "  Action : Edit/GET",
    "  Source:  ", "  Content: ", "  Type:", "  Type   : ", "  Width:", "  Decimal:",
    " Picture Function:", " Picture Template:", " Range:" };
enum { F_TITLE, F_ACT0, F_SAY, F_GET, F_SOURCE, F_CONTENT, F_TYPE0, F_TYPE, F_WIDTH, F_DEC, F_FUN, F_TPL, F_RANGE };
/* Modify's items, their rows and which types have them. */
enum { I_ACT, I_CONT, I_TYPE, I_WIDTH, I_DEC, I_FUN, I_TPL, I_RANGE };
static D const uint8_t sc_irow[8] = { 3, 5, 6, 7, 8, 10, 11, 12 };
static D const uint8_t sc_mask[5] = { 0x6F, 0xFF, 0x47, 0xA7, 0x06 };     /* C N L D M */
/* The symbols a function or a template may have: a title, then its lines. */
static D const char sc_sym[] =
    "Character Display Symbols\0" " A    Any character\0" " L    Any character\0" " N    Any character\0"
    " X    Any character\0" " Y    Any character\0" " #    Any character\0" " 9    Any character\0"
    " !    Convert to uppercase\0" "other Overwrite data unless\0" "      @R function is used\0[\0"
    "Character Input Symbols\0" " A    Any alpha character\0" " L    Allow T, F, Y, or N\0"
    " N    Alpha and digits\0" " X    Any character\0" " Y    Allow Y, or N\0" " #    Allow digits, spaces,\0"
    "      signs, and periods\0" " 9    Allow digits and signs\0" " !    Convert to uppercase\0"
    "other Overwrite data unless\0" "      @R function is used\0[\0"
    "Number Display Symbols\0" " 9    Any digits and signs\0" " #    Any digits, spaces,\0" "      and signs\0"
    " $    Display instead of\0" "      leading zero\0" " *    Display instead of\0" "      leading zero\0"
    " .    Specify decimal point\0" "      location\0" " ,    Display if number is\0" "      large enough\0"
    "other Inserted into display\0[\0"
    "Number Input Symbols\0" " 9    Any digits and signs\0" " #    Any digits, spaces and\0" "      signs\0"
    " .    Specify decimal point\0" "      location\0" " ,    Display if number is\0" "      large enough\0"
    "other Inserted into display\0[\0"
    "Logical Display Symbols\0" " L    Allow T, F, Y, or N\0" " Y    Allow Y, or N\0[\0"
    "Logical Input Symbols\0" " L    Allow T, F, Y, or N\0" " Y    Allow Y, or N\0"
    "other Inserted into display\0[\0"
    "Character Display Functions\0" "!   convert to uppercase\0" "A   display only alpha chars\0"
    "D   American mm/dd/yy date\0" "E   European dd/mm/yy date\0" "R   insert <other> char\0"
    "    don't overwrite it\0[\0"
    "Character Input Functions\0" "!   convert to uppercase\0" "A   display only alpha chars\0"
    "D   American mm/dd/yy date\0" "E   European dd/mm/yy date\0" "S   horizontal scrolling\0"
    "R   insert <other> char\0" "    don't overwrite it\0[\0"
    "Number Display Functions\0" "(   enclose negative value\0" "    in parentheses\0" "B   left justify value\0"
    "C   display after positive\0" "    numbers a CR\0" "D   American mm/dd/yy date\0"
    "E   European dd/mm/yy date\0" "X   display after negative\0" "    numbers a DB\0"
    "Z   display no value for\0" "    a zero value\0[\0"
    "Number Input Functions\0" "B   left justify value\0" "D   American mm/dd/yy date\0"
    "E   European dd/mm/yy date\0" "Z   display no value for\0" "    a zero value\0[\0"
    "Date Functions\0" "D   American mm/dd/yy date\0" "E   European dd/mm/yy date\0[";
/* The words of the .FMT and .TXT files and of the small boxes. */
static D const char sc_word[] =
    "  SAY \"\0" "  SAY  \0" "  GET  \0" "  FUNCTION \"\0" "  PICTURE \"\0" "  RANGE \0" "CTOD('\0"
    "  TO \0" "    DOUBLE\0" "READ\r\n\0"
    "Field definitions for Screen : \0"
    ".scr\r\n\r\nPage  Row  Col  Data Base    Field \t     Type\t  Width  Dec\r\n\0"
    "\r\n\r\nContent of page : \0"
    "  FUNCTION \0" "  PICTURE \0"
    "Field: \0" "<NewField>\0" "    Type: \0" "  Width: \0" "   Decimal: \0" "  Picture\0"
    " Enter name for new Database file:\0" " Enter name for new Database field:\0"
    "  Function value:\0" "  Picture value:\0" " Input Range\0" "  Lower Limit:\0" "  Upper Limit:\0"
    "RANGE is \0" " to \0" " (press SPACE) \0"
    " Are you sure you want to abandon operation? [Y/N] \0"
    " Do you wish to also delete field from database? [Y/N] \0"
    "*.DBF\0" "MEMO\0" "CREATE SCREEN\0" "MODIFY SCREEN\0" ".DBF\0" ".FMT\0" ".TXT\0" ".SCR\0" "GET\0";
enum { W_TEXT, W_SAY, W_GET, W_FUN, W_PIC, W_RANGE, W_CTOD, W_TO, W_DBL, W_READ, W_T1, W_T2, W_T3, W_TFUN, W_TPIC,
       W_FIELD, W_NEWF, W_TYPE, W_WID, W_DEC, W_PICT, W_ASKDB, W_ASKF, W_ASKFUN, W_ASKTPL, W_INRANGE, W_LO, W_HI,
       W_R1, W_R2, W_R3, W_ABANDON, W_DELETE, W_ALLDBF, W_MEMO, W_CREATE, W_MODIFY, W_DBF, W_FMT, W_TXT, W_SCR };

/* ---- the page ------------------------------------------------------------- */
static T int sc_len(const char *s) { int n = 0; while (s[n]) n++; return n; }
static T const char *sc_w(int i)
{
    const char *s = sc_word;
    while (i--) { while (*s) s++; s++; }
    return s;
}
static T char *sc_cat(char *d, const char *s) { while (*s) *d++ = *s++; *d = 0; return d; }
static T char *sc_num(char *d, int v, int w)
{
    int i;
    for (i = w - 1; i >= 0; i--) { d[i] = i == w - 1 || v ? (char)('0' + v % 10) : ' '; v /= 10; }
    d[w] = 0;
    return d + w;
}
static T char *sc_dec(char *d, int v) { return sc_num(d, v, v > 99 ? 3 : v > 9 ? 2 : 1); }
static T int sc_upper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
static T int sc_same(const char *a, const char *b)
{
    while (*a && *a == *b) a++, b++;
    return *a == *b;
}
static T void sc_put(int r, int c, int a, const char *s, int n)
{
    if (n <= 0) return;
    Z.pal->set_attr(Z.pal, (uint8_t)a);
    Z.pal->paint(Z.pal, (uint8_t)r, (uint8_t)c, s, (uint32_t)n);
}
static T void sc_fill(int r, int c, int a, int ch, int n)
{
    char b[80];
    rt_memset(b, ch, (uint32_t)n);
    sc_put(r, c, a, b, n);
}
static T void sc_cursor(int r, int c) { Z.pal->paint(Z.pal, (uint8_t)r, (uint8_t)c, "", 0); }
static T void sc_center(int r, int a, const char *s)
{
    int n = sc_len(s);
    sc_fill(r, 0, 7, ' ', 80);
    sc_put(r, (80 - n) / 2, a, s, n);
}
/* A box of double or single lines, blank inside. */
static T void sc_frame(int r0, int c0, int r1, int c1, int dbl)
{
    static D const char m[2][7] = { "\xDA\xC4\xBF\xB3\xC0\xD9", "\xC9\xCD\xBB\xBA\xC8\xBC" };
    char b[80];
    int w = c1 - c0 + 1, r;
    for (r = r0; r <= r1; r++) {
        int e = r == r0 || r == r1;
        rt_memset(b, e ? m[dbl][1] : ' ', (uint32_t)w);
        b[0] = m[dbl][r == r0 ? 0 : r == r1 ? 4 : 3];
        b[w - 1] = m[dbl][r == r0 ? 2 : r == r1 ? 5 : 3];
        sc_put(r, c0, 7, b, w);
    }
}
static T void sc_clear(int r0, int r1) { for (; r0 <= r1; r0++) sc_fill(r0, 0, 7, ' ', 80); }
static T void sc_bar(void)
{
    char t[12];
    uint8_t h = 0, m = 0, s = 0;
    uint32_t now;
    int i;
    sc_fill(0, 0, 0x0F, ' ', 68);
    for (i = 0; i < 4; i++) sc_put(0, sc_at[i], i == Z.menu ? 0x70 : 0x0F, sc_title[i], sc_len(sc_title[i]));
    if (Z.pal->time) Z.pal->time(Z.pal, &h, &m, &s);
    now = (uint32_t)(0x1000000 | h << 16 | m << 8 | s);     /* as the report designer's (cmd/report.c lg_bar) */
    if (xb_interp_ctx(Z.ip)->gen_clock == now) return;
    xb_interp_ctx(Z.ip)->gen_clock = now;
    i = h % 12 ? h % 12 : 12;
    t[0] = (char)('0' + i / 10); t[1] = (char)('0' + i % 10); t[2] = ':';
    t[3] = (char)('0' + m / 10); t[4] = (char)('0' + m % 10); t[5] = ':';
    t[6] = (char)('0' + s / 10); t[7] = (char)('0' + s % 10); t[8] = ' ';
    t[9] = h < 12 ? 'a' : 'p'; t[10] = 'm';
    sc_put(0, 68, 0x70, t, 11);
}
static T void sc_toggle(void)               /* Ins: on this page's bar, not the scoreboard's row */
{
    (void)pal_insert(Z.pal, !pal_insert(Z.pal, -1));
    sc_bar();
}
/* The bar on row 22: "Opt: k/n", "Opt: None" when n is 0, or with k < 0 the
 * blackboard's page, row and column. */
static T void sc_status(int k, int n)
{
    static D const char none[5] = "None", pos[21] = "Pg 00 Row 00 Col 00";
    char b[81];
    if (Z.quiet && Z.menu == M_MOD && k >= 0) return;       /* s05, s25: the bar keeps the blackboard's */
    rt_memset(b, ' ', 80);
    rt_memcpy(b, sc_w(Z.modify ? W_MODIFY : W_CREATE), 13);
    b[16] = (char)0xBA; b[17] = '<'; b[18] = (char)Z.pal->curdrive(Z.pal); b[19] = ':'; b[20] = '>'; b[21] = (char)0xBA;
    rt_memcpy(b + 22, Z.name, (uint32_t)sc_len(Z.name));
    b[45] = b[65] = b[72] = (char)0xBA;
    if (k < 0) {
        int p = Z.row / SC_PAGE + 1, r = Z.row % SC_PAGE;
        rt_memcpy(b + 46, pos, 19);
        b[49] = (char)('0' + p / 10); b[50] = (char)('0' + p % 10);
        b[56] = (char)('0' + r / 10); b[57] = (char)('0' + r % 10);
        b[63] = (char)('0' + Z.col / 10); b[64] = (char)('0' + Z.col % 10);
    } else {
        b[46] = 'O'; b[47] = 'p'; b[48] = 't'; b[49] = ':';
        if (!n) rt_memcpy(b + 51, none, 4);
        else {
            char *e = sc_dec(b + 51, k);
            *e = '/'; e = sc_dec(e + 1, n); *e = ' ';
        }
    }
    if (pal_insert(Z.pal, -1)) { b[66] = 'I'; b[67] = 'n'; b[68] = 's'; }
    sc_put(22, 0, 0x70, b, 80);
}
static T int sc_key(void)
{
    int32_t c = Z.pal->conin_char(Z.pal);
    if (!c) { c = Z.pal->conin_char(Z.pal); return c < 0 ? -1 : 0x100 | (int)c; }
    switch (c) {                                            /* the control keys III+ takes for the cursor pad's */
    case 1: return K_HOME;   case 3: return K_PGDN;  case 4: return K_RIGHT; case 5: return K_UP;
    case 6: return K_END;    case 7: return K_DEL;   case 18: return K_PGUP; case 19: return K_LEFT;
    case 22: return K_INS;   case 24: return K_DOWN;
    default: return (int)c;
    }
}
/* A question in a double box; only Y is yes, but
 * Esc abandons too (s11, s21, s17). */
static T int sc_ask(int r, int w)
{
    const char *s = sc_w(w);
    int k;
    sc_frame(r, 9, r + 2, w == W_ABANDON ? 65 : 69, 1);
    sc_put(r + 1, 10, 7, s, sc_len(s));
    sc_fill(r + 1, 10 + sc_len(s), 0x70, ' ', 3);
    sc_center(23, 0x0F, sc_text[X_YN]);
    sc_cursor(r + 1, 10 + sc_len(s));
    k = sc_key();
    return k < 0 || (k == 27 && w == W_ABANDON) || k == 'Y' || k == 'y';
}

/* ---- fields and cells ----------------------------------------------------- */
static T int sc_kind(int t) { int i; for (i = 0; i < 4 && sc_letter[i] != t; i++) ; return i; }
static T int sc_cells(const sc_fld *f)
{
    int n = sc_len(f->tpl);
    if (n) return n;
    n = f->type == 'D' ? 8 : f->type == 'L' ? 1 : f->type == 'M' ? 4 : f->width;
    return n > 79 ? 79 : n ? n : 1;
}
/* What a field shows on the blackboard: its template, or its type's. */
static T void sc_show(const sc_fld *f, char *b)
{
    static D const char date[9] = "99/99/99";
    int n = f->cells;
    if (f->tpl[0] && f->type != 'L') rt_memcpy(b, f->tpl, (uint32_t)n);     /* a logical stays L */
    else if (f->type == 'D') rt_memcpy(b, date, 8);
    else if (f->type == 'M') rt_memcpy(b, sc_w(W_MEMO), 4);
    else {
        rt_memset(b, f->type == 'N' ? '9' : f->type == 'L' ? 'L' : 'X', (uint32_t)n);
        if (f->type == 'N' && f->dec && f->dec < n) b[n - 1 - f->dec] = '.';
    }
}
/* The field over (r,c), or -1; the 05 bytes a shorter template leaves behind
 * belong to none. */
static T int sc_under(int r, int c)
{
    int i;
    for (i = 0; i < Z.nf; i++)
        if (Z.f[i].row == r && c >= Z.f[i].col && c < Z.f[i].col + Z.f[i].cells) return i;
    return -1;
}
static T int sc_blank(int r, int c) { return (Z.img[r][c] == ' ' || Z.img[r][c] == 5) && sc_under(r, c) < 0; }
static T int sc_end(int r)                  /* one past the row's last cell in use */
{
    int c = 80;
    while (c && sc_blank(r, c - 1)) c--;
    return c;
}
static T void sc_mark(const sc_fld *f, int on)
{
    int i;
    for (i = 0; i < f->cells; i++) Z.img[f->row][f->col + i] = on ? i ? 5 : 4 : ' ';
}
static T void sc_moved(int r, int c, int by)
{
    int i;
    for (i = 0; i < Z.nf; i++) if (Z.f[i].row == r && Z.f[i].col >= c) Z.f[i].col = (int16_t)(Z.f[i].col + by);
}
/* Open a blank cell at (r,c), or close the cell there. A row whose last
 * column is in use does not open [inferred]. */
static T int sc_open(int r, int c)
{
    int i;
    if (sc_end(r) == 80) return 0;
    for (i = 79; i > c; i--) Z.img[r][i] = Z.img[r][i - 1];
    Z.img[r][c] = ' ';
    sc_moved(r, c, 1);
    return 1;
}
static T void sc_close(int r, int c)
{
    int i;
    for (i = c; i < 79; i++) Z.img[r][i] = Z.img[r][i + 1];
    Z.img[r][79] = ' ';
    sc_moved(r, c + 1, -1);
}
static T void sc_drop(int i)                /* take field i off the screen */
{
    sc_mark(&Z.f[i], 0);
    for (Z.nf--; i < Z.nf; i++) Z.f[i] = Z.f[i + 1];
}
/* Give field i the cells its width or template now needs; text in the way is
 * lost (s22), a field in the way moves on [inferred]. */
static T void sc_resize(int i)
{
    sc_fld *f = &Z.f[i];
    int want = sc_cells(f), e;
    if (want > 80 - f->col) want = 80 - f->col;
    while (f->cells < want) {
        e = f->col + f->cells;
        if (sc_under(f->row, e) >= 0 && !sc_open(f->row, e)) break;
        Z.img[f->row][e] = ' ';
        f->cells++;
    }
    if (f->tpl[0]) f->cells = (uint8_t)want;
    else while (f->cells > want) { Z.img[f->row][f->col + f->cells - 1] = ' '; f->cells--; }
    if (f->tpl[0]) f->tpl[f->cells] = 0;
    sc_mark(f, 1);
}
/* May field i stand at (r,c): no other field is there and it fits. */
static T int sc_free(int i, int r, int c, int n)
{
    int j;
    if (c + n > 80) return 0;
    for (j = 0; j < Z.nf; j++)
        if (j != i && Z.f[j].row == r && c < Z.f[j].col + Z.f[j].cells && Z.f[j].col < c + n) return 0;
    return 1;
}
static T int sc_dbfield(const char *name)
{
    int i;
    for (i = 0; i < Z.ndb && !sc_same(Z.db[i].name, name); i++) ;
    return i < Z.ndb ? i : -1;
}
static T const char *sc_alias(void)
{
    wa_env *env = xb_interp_env(Z.ip);
    static D const char none[1] = "";
    char *b;
    int n, i;
    if (!Z.dbopen) return none;
    if (!Z.dbnew) return wa_alias(env, wa_selected(env));
    /* The new database's name, for its alias. */
    b = (char *)Z.buf;
    for (n = i = 0; Z.newdb[i] && Z.newdb[i] != '.'; i++) {
        if (Z.newdb[i] == ':' || Z.newdb[i] == '\\') { n = 0; continue; }
        if (n < 8) b[n++] = (char)sc_upper(Z.newdb[i]);
    }
    b[n] = 0;
    return b;
}
static T int sc_add(const ibase_field_def *d, int r, int c, int get)
{
    sc_fld *f = &Z.f[Z.nf];
    int n;
    if (Z.nf == SC_FLDS) return -1;
    rt_memset(f, 0, sizeof *f);
    rt_memcpy(f->name, d->name, 11);
    sc_cat(f->alias, sc_alias());
    f->type = d->type; f->width = d->width; f->dec = d->dec; f->get = (uint8_t)get;
    n = sc_cells(f);
    if (c + n > 80) c = 80 - n;
    if (!sc_free(-1, r, c, n)) return -1;
    f->row = (int16_t)r; f->col = (int16_t)c; f->cells = (uint8_t)n;
    sc_mark(f, 1);
    return Z.nf++;
}

/* The database takes a new field at once, with every change before it, and
 * the rest when the screen is saved: the .BAK can be a step of the way (s05),
 * and Abandon keeps a new field (s26) but no other change (s16). A
 * database made here is written with its first field. */
static T int sc_commitdb(void)
{
    int ec = 0;
    if (!Z.dbchanged || !Z.ndb) return 0;
    Z.dbchanged = 0;
    if (ibase_struct_rewrite(Z.ip, Z.db, Z.ndb, Z.dbnew ? Z.newdb : 0, 1, &ec)) Z.fault = ec;
    Z.dbnew = 0;
    return Z.fault;
}

/* ---- the blackboard ------------------------------------------------------- */
static T void sc_rows(void)
{
    static D const char line[2][7] = { "\xDA\xC4\xBF\xB3\xC0\xD9", "\xC9\xCD\xBB\xBA\xC8\xBC" };
    char b[80], q[80];
    int i, j, r, c;
    for (i = 0; i < SC_VIEW; i++) {
        r = Z.top + i;
        if (r >= SC_ROWS) { sc_fill(i + 1, 0, 7, ' ', 80); continue; }
        for (c = 0; c < 80; c++) b[c] = Z.img[r][c] == 4 || Z.img[r][c] == 5 ? ' ' : Z.img[r][c];
        for (j = 0; j < Z.nb; j++) {
            const sc_box *x = &Z.b[j];
            const char *m = line[x->dbl ? 1 : 0];
            if (r < x->r1 || r > x->r2) continue;
            if (x->r1 == x->r2) for (c = x->c1; c <= x->c2; c++) b[c] = m[1];
            else if (x->c1 == x->c2) b[x->c1] = m[3];
            else if (r == x->r1 || r == x->r2) {
                for (c = x->c1; c <= x->c2; c++) b[c] = m[1];
                b[x->c1] = m[r == x->r1 ? 0 : 4]; b[x->c2] = m[r == x->r1 ? 2 : 5];
            } else b[x->c1] = b[x->c2] = m[3];
        }
        sc_put(i + 1, 0, 7, b, 80);
        for (j = 0; j < Z.nf; j++) if (Z.f[j].row == r) {
            sc_show(&Z.f[j], q);
            sc_put(i + 1, Z.f[j].col, Z.f[j].get ? 0x70 : 7, q, Z.f[j].cells);      /* s25 */
        }
    }
}
/* Row 24 for a field, or for the database's d when f is 0. */
static T void sc_fieldline(const sc_fld *f, const ibase_field_def *d)
{
    char b[120], *p = b;
    int t = f ? f->type : d ? d->type : 'C';
    p = sc_cat(p, sc_w(W_FIELD));
    p = sc_cat(p, f ? f->alias : sc_alias()); *p++ = '-'; *p++ = '>';
    p = sc_cat(p, f ? f->name : d ? d->name : sc_w(W_NEWF));
    p = sc_cat(p, sc_w(W_TYPE)); p = sc_cat(p, sc_type[sc_kind(t)]);
    p = sc_cat(p, sc_w(W_WID)); p = sc_num(p, f ? f->width : d ? d->width : 1, 3);
    if (t == 'N') { p = sc_cat(p, sc_w(W_DEC)); p = sc_num(p, f ? f->dec : d->dec, 2); }
    if (f && f->tpl[0]) p = sc_cat(p, sc_w(W_PICT));
    *p++ = ' '; *p = 0;
    b[80] = 0;
    sc_center(24, 7, b);
}
static T void sc_where(void)                /* the bar, row 24 and the cursor */
{
    int i = sc_under(Z.row, Z.col);
    sc_status(-1, 0);
    if (i >= 0) sc_fieldline(&Z.f[i], 0); else sc_center(24, 7, sc_text[X_DEF]);
    sc_cursor(Z.row - Z.top + 1, Z.col);
}
static T int sc_scroll(void)                /* keep the cursor's row in view; 1 when the view moved */
{
    int was = Z.shown;
    if (Z.row < Z.top) Z.top = Z.row;
    if (Z.row > Z.top + SC_VIEW - 1) Z.top = Z.row - SC_VIEW + 1;
    Z.shown = Z.top;
    return was != Z.top;
}
static T int sc_solid(int r, int c) { return !sc_blank(r, c); }
/* The keys that only move. 0: not one of them. */
static T int sc_move(int k)
{
    int i, c;
    switch (k) {
    case K_UP: if (Z.row) Z.row--; break;
    case K_DOWN: if (Z.row < SC_ROWS - 1) Z.row++; break;
    case K_LEFT: case 8:
        if (Z.col) {
            Z.col--;
            if ((i = sc_under(Z.row, Z.col)) >= 0) Z.col = Z.f[i].col;
        } else if (Z.row) { Z.row--; Z.col = 79; }
        break;
    case K_RIGHT:
        if ((i = sc_under(Z.row, Z.col)) >= 0) Z.col = Z.f[i].col + Z.f[i].cells;
        else Z.col++;
        if (Z.col > 79) { if (Z.row < SC_ROWS - 1) { Z.row++; Z.col = 0; } else Z.col = 79; }
        break;
    case K_CLEFT: Z.col = 0; break;
    case K_CRIGHT: Z.col = 79; break;
    case K_PGUP: case K_PGDN:               /* 21 rows, the cursor staying where it is on the screen (s09) */
        i = Z.row - Z.top;
        if (k == K_PGDN && Z.row + SC_VIEW < SC_ROWS) Z.top += SC_VIEW;
        if (k == K_PGUP) Z.top = Z.top > SC_VIEW ? Z.top - SC_VIEW : 0;
        Z.row = Z.top + i;
        break;
    case K_HOME:
        for (c = Z.col; c && !sc_solid(Z.row, c - 1); c--) ;
        if (!c) {                           /* the end of the row above (s15) */
            Z.col = 0;
            if (Z.row) { Z.row--; c = sc_end(Z.row); Z.col = c > 79 ? 79 : c; }
            break;
        }
        while (c && sc_solid(Z.row, c - 1)) c--;
        Z.col = c;
        break;
    case K_END:
        i = sc_end(Z.row);
        if (Z.col >= i) { if (Z.row < SC_ROWS - 1) { Z.row++; Z.col = 0; } break; }
        for (c = Z.col; c < i && sc_solid(Z.row, c); c++) ;
        while (c < i && !sc_solid(Z.row, c)) c++;
        Z.col = c > 79 ? 79 : c;
        break;
    default: return 0;
    }
    return 1;
}
static T void sc_insrow(int r)
{
    int i;
    for (i = SC_ROWS - 1; i > r; i--) rt_memcpy(Z.img[i], Z.img[i - 1], 80);
    rt_memset(Z.img[r], ' ', 80);
    for (i = 0; i < Z.nf; i++) if (Z.f[i].row >= r) Z.f[i].row++;
}
static T int sc_lastrow(void)               /* rows in use */
{
    int r = SC_ROWS;
    while (r && !sc_end(r - 1)) r--;
    return r;
}
static T int sc_border(void)                /* the box whose edge is under the cursor, or -1 */
{
    int i;
    for (i = Z.nb - 1; i >= 0; i--) {
        const sc_box *b = &Z.b[i];
        if (Z.row < b->r1 || Z.row > b->r2 || Z.col < b->c1 || Z.col > b->c2) continue;
        if (Z.row == b->r1 || Z.row == b->r2 || Z.col == b->c1 || Z.col == b->c2) return i;
    }
    return -1;
}
static T void sc_span(sc_box *b, int r, int c)
{
    b->r1 = (int16_t)(r < Z.row ? r : Z.row); b->r2 = (int16_t)(r < Z.row ? Z.row : r);
    b->c1 = (int16_t)(c < Z.col ? c : Z.col); b->c2 = (int16_t)(c < Z.col ? Z.col : c);
}
/* A box's corner stays on the page it was begun on (s10). */
static T void sc_corner(int k, int page)
{
    int last = (page + 1) * SC_PAGE - 1;
    if (!sc_move(k)) return;
    if (Z.row > Z.top + SC_VIEW - 1) Z.top = Z.row - SC_VIEW + 1;       /* the view goes on by the line refused */
    if (Z.row < page * SC_PAGE) Z.row = page * SC_PAGE;
    if (Z.row <= last) return;
    Z.row = last;
    if (Z.top > last) Z.top = last;
}
/* A new box (which < 0) from a first corner to the other, or box `which`
 * from the corner opposite the edge under the cursor (s24, s23). */
static T void sc_draw(int which, int dbl)
{
    int r, c, k, fresh = which < 0, page = Z.row / SC_PAGE;
    sc_box was;
    if (fresh) {
        if (Z.nb == SC_BOXES) return;
        sc_center(23, 0x0F, sc_text[X_CORNER]);
        for (;;) {
            if (sc_scroll()) sc_rows();
            sc_where();
            k = sc_key();
            if (k < 0 || k == 27) return;
            if (k == 13) break;
            sc_corner(k, page);
        }
        r = Z.row; c = Z.col;
        which = Z.nb;
        Z.b[which].dbl = (int16_t)dbl;
    } else {
        was = Z.b[which];
        r = Z.row == was.r1 ? was.r2 : was.r1;
        c = Z.col == was.c1 ? was.c2 : was.c1;
    }
    sc_center(23, 0x0F, sc_text[X_OTHER]);
    for (;;) {
        if (sc_scroll()) sc_rows();
        sc_where();
        k = sc_key();
        if (k < 0 || k == 27) {
            if (!fresh) { Z.b[which] = was; sc_rows(); }
            return;
        }
        if (k == 13) break;
        sc_corner(k, page);
        if (fresh) continue;
        sc_span(&Z.b[which], r, c);         /* s24: an old box follows the cursor */
        (void)sc_scroll();
        sc_rows();
    }
    sc_span(&Z.b[which], r, c);
    if (fresh) {
        if (r == Z.row && c == Z.col) return;
        Z.nb++;
    }
}
static T void sc_drag(int i)
{
    int k, r, c, n = Z.f[i].cells;
    sc_center(23, 0x0F, sc_text[X_DRAG]);
    sc_cursor(23, 70);                      /* s03: until a key moves it */
    while ((k = sc_key()) != 13) {
        if (k < 0 || k == 27) return;
        if (!sc_move(k)) continue;
        if (sc_scroll()) sc_rows();
        sc_where();
    }
    r = Z.row; c = Z.col;
    if (c + n > 80) c = 80 - n;
    if (!sc_free(i, r, c, n)) {             /* dropped on another field, it is gone */
        sc_drop(i);
        return;
    }
    sc_mark(&Z.f[i], 0);
    Z.f[i].row = (int16_t)r; Z.f[i].col = (int16_t)c;
    sc_mark(&Z.f[i], 1);
    Z.col = c;
}
static T void sc_type_in(int k)
{
    int i = sc_under(Z.row, Z.col), ins = pal_insert(Z.pal, -1);
    if (i >= 0 && !(ins && Z.f[i].col == Z.col)) Z.col = Z.f[i].col + Z.f[i].cells;     /* s27 */
    if (Z.col > 79) { if (Z.row == SC_ROWS - 1) { Z.col = 79; return; } Z.row++; Z.col = 0; }
    if (ins && !sc_open(Z.row, Z.col)) return;
    if (sc_under(Z.row, Z.col) >= 0) return;
    Z.img[Z.row][Z.col++] = (char)k;
    if (Z.col > 79) { if (Z.row < SC_ROWS - 1) { Z.row++; Z.col = 0; } else Z.col = 79; }   /* s09 */
}
/* Ins and Del at a field's first cell: one cell wider or narrower, which
 * gives it a template (s03). */
static T void sc_stretch(int i, int by)
{
    sc_fld *f = &Z.f[i];
    char b[80];
    int n = f->cells, j;
    if (n + by < 1 || n + by > SC_TPL) return;
    if (by > 0 && f->col + n > 79) return;
    sc_show(f, b);
    if (f->type == 'N') {
        if (by > 0) { for (j = n; j; j--) b[j] = b[j - 1]; b[0] = '9'; }
        else for (j = 0; j < n - 1; j++) b[j] = b[j + 1];
    } else if (by > 0) b[n] = 'X';
    b[n + by] = 0;
    sc_cat(f->tpl, b);
    if (by < 0) {
        Z.img[f->row][f->col + n - 1] = ' ';
        f->cells--;
        sc_close(f->row, f->col + n - 1);
    } else sc_resize(i);
}
/* The blackboard until F10 (0) or Esc (1). */
static T int sc_board(void)
{
    int k, i, j, r;
    if (!Z.seen)                            /* a loaded field keeps its template's cells only (s18); s11 never came here */
        for (i = 0; i < Z.nf; i++)
            for (j = Z.f[i].col + Z.f[i].cells; j < 80 && Z.img[Z.f[i].row][j] == 5; j++) Z.img[Z.f[i].row][j] = ' ';
    Z.seen = 1;
    (void)sc_scroll();
    for (;;) {
        sc_rows();
        sc_center(23, 0x0F, sc_text[X_BOARD]);
        for (;;) {
            if (sc_scroll()) sc_rows();
            sc_where();
            k = sc_key();
            if (k == 8 || !sc_move(k)) break;
        }
        i = sc_under(Z.row, Z.col);
        if (k < 0 || k == 27) return 1;
        if (k == K_F10) return 0;
        if (k == 8) {
            j = Z.col;
            (void)sc_move(k);
            if (j && sc_under(Z.row, Z.col) < 0) sc_close(Z.row, Z.col);
        } else if (k == K_DEL) {
            if (i < 0) sc_close(Z.row, Z.col);
            else if (Z.f[i].col == Z.col && (Z.f[i].type == 'C' || Z.f[i].type == 'N')) sc_stretch(i, -1);
        } else if (k == K_INS) {
            if (i >= 0 && Z.f[i].col == Z.col && (Z.f[i].type == 'C' || Z.f[i].type == 'N')) sc_stretch(i, 1);
            else sc_toggle();
        } else if (k == 13) {
            if (i >= 0) sc_drag(i);
            else if ((j = sc_border()) >= 0) sc_draw(j, 0);
            else {
                if (Z.row == SC_ROWS - 1) continue;
                if (pal_insert(Z.pal, -1)) {            /* the rest of the line goes down */
                    sc_insrow(Z.row + 1);
                    for (j = Z.col; j < 80; j++) { Z.img[Z.row + 1][j - Z.col] = Z.img[Z.row][j]; Z.img[Z.row][j] = ' '; }
                    for (j = 0; j < Z.nf; j++) if (Z.f[j].row == Z.row && Z.f[j].col >= Z.col) {
                        Z.f[j].row++; Z.f[j].col = (int16_t)(Z.f[j].col - Z.col);
                    }
                }
                Z.row++; Z.col = 0;
            }
        } else if (k == 14) { sc_insrow(Z.row); Z.col = 0; }
        else if (k == 25) {
            for (j = Z.nf - 1; j >= 0; j--) if (Z.f[j].row == Z.row) sc_drop(j);
            for (r = Z.row; r < SC_ROWS - 1; r++) rt_memcpy(Z.img[r], Z.img[r + 1], 80);
            rt_memset(Z.img[r], ' ', 80);
            for (j = 0; j < Z.nf; j++) if (Z.f[j].row > Z.row) Z.f[j].row--;
            Z.col = 0;
        } else if (k == 20) {
            if (i >= 0) continue;
            for (j = 0; j < 80 && sc_solid(Z.row, Z.col) && sc_under(Z.row, Z.col) < 0; j++) sc_close(Z.row, Z.col);
            for (; j < 80 && sc_blank(Z.row, Z.col) && sc_end(Z.row) > Z.col; j++) sc_close(Z.row, Z.col);
        } else if (k == 21) {
            if (i >= 0) {
                if (sc_dbfield(Z.f[i].name) >= 0 && sc_ask(7, W_DELETE)) {
                    j = sc_dbfield(Z.f[i].name);
                    for (Z.ndb--; j < Z.ndb; j++) Z.db[j] = Z.db[j + 1];
                    Z.dbchanged = 1;
                }
                sc_drop(i);                 /* off the screen either way */
            } else if ((j = sc_border()) >= 0) for (Z.nb--; j < Z.nb; j++) Z.b[j] = Z.b[j + 1];
        } else if (k >= 32 && k < 127) sc_type_in(k);
    }
}

/* ---- the menus ------------------------------------------------------------ */
static T int sc_mtype(void) { return Z.cur >= 0 ? Z.f[Z.cur].type : Z.newtype; }
static T int sc_items(uint8_t *it)          /* Modify's items; the count */
{
    int m = Z.cur >= 0 ? sc_mask[sc_kind(sc_mtype())] : 3, i, n = 0;
    if (!Z.seen || !Z.dbopen) return 0;      /* III+ Options can draw without making fields available */
    for (i = 0; i < 8; i++) if (m >> i & 1) it[n++] = (uint8_t)i;
    return n;
}
static T int sc_count(void)
{
    uint8_t it[8];
    return Z.menu == M_SET ? Z.dbopen && Z.ndb ? 3 : 2 : Z.menu == M_MOD ? sc_items(it) : Z.menu == M_OPT ? 3 : 2;
}
static T void sc_item_row(int r, int c, int w, int a, const char *s)
{
    char b[80];
    rt_memset(b, ' ', 80);
    rt_memcpy(b, s, (uint32_t)sc_len(s));
    sc_put(r, c, a, b, w);
}
static T void sc_modrow(int r, const char *s, int item, const uint8_t *it, int n)
{
    int i, a = 7;
    for (i = 0; i < n; i++) if (it[i] == item) a = i == Z.sel ? 0x78 : 0x0F;
    sc_item_row(r, 20, 27, a, s);
    if (a == 7) sc_put(r, 20, 0x0F, " ", 1);
    if (a == 0x78 && Z.popup) sc_put(r, 46, 0x70, " ", 1);
}
static T void sc_modbox(void)
{
    const sc_fld *f = Z.cur >= 0 ? &Z.f[Z.cur] : 0;
    uint8_t it[8];
    char b[40];
    int n = sc_items(it), t = sc_kind(sc_mtype());
    sc_frame(1, 19, 13, 47, 1);
    sc_fill(9, 20, 7, 0xC4, 27);
    sc_modrow(2, sc_def[F_TITLE], -1, it, 0);
    sc_modrow(3, sc_def[!Z.seen ? F_ACT0 : (f ? f->get : Z.newget) ? F_GET : F_SAY], I_ACT, it, n);
    sc_cat(sc_cat(b, sc_def[F_SOURCE]), f ? f->alias : sc_alias());
    sc_modrow(4, b, -1, it, 0);
    *sc_cat(b, sc_def[F_CONTENT]) = 0;
    if (f) sc_cat(b + sc_len(b), f->name);
    sc_modrow(5, b, I_CONT, it, n);
    if (Z.seen) sc_cat(sc_cat(b, sc_def[F_TYPE]), sc_type[t]); else sc_cat(b, sc_def[F_TYPE0]);
    sc_modrow(6, b, I_TYPE, it, n);
    sc_cat(b, sc_def[F_WIDTH]);
    if (Z.seen) { rt_memset(b + 8, ' ', 3); sc_num(b + 11, f ? f->width : Z.newwidth, 3); }
    sc_modrow(7, b, I_WIDTH, it, n);
    sc_cat(b, sc_def[F_DEC]);
    if (Z.seen && t == 1) { b[10] = ' '; sc_num(b + 11, f ? f->dec : Z.newdec, 3); }
    sc_modrow(8, b, I_DEC, it, n);
    sc_modrow(10, sc_def[F_FUN], I_FUN, it, n);
    sc_modrow(11, sc_def[F_TPL], I_TPL, it, n);
    sc_modrow(12, sc_def[F_RANGE], I_RANGE, it, n);
    sc_cursor(n ? sc_irow[it[Z.sel]] : 2, 20);
}
static T void sc_menu(void)
{
    uint8_t it[8];
    int i, n = sc_count(), nav = Z.dbopen ? X_SEL : X_NODB, h, r = 0;
    sc_clear(1, 21);
    sc_bar();
    sc_status(Z.sel + 1, n);
    if (Z.menu == M_MOD) {
        (void)sc_items(it);
        h = n ? 3 + it[Z.sel] : -1;
        if (n && (it[Z.sel] == I_ACT || it[Z.sel] == I_TYPE)) nav = X_CHANGE;
        sc_modbox();
    } else if (Z.menu == M_SET) {
        sc_frame(1, 0, 6, 28, 1);
        sc_fill(4, 1, 7, 0xC4, 27);
        for (i = 0; i < 3; i++) {
            int y = i == 2 ? 5 : i + 2;
            sc_item_row(y, 1, 27, i == Z.sel ? 0x78 : i < n ? 0x0F : 7, sc_item[i]);
            if (i >= n) sc_put(y, 1, 0x0F, " ", 1);
            if (i == Z.sel) r = y;
        }
        h = Z.sel;
    } else if (Z.menu == M_OPT) {
        sc_frame(1, 39, 7, 67, 1);
        sc_fill(3, 40, 7, 0xC4, 27);
        for (i = 0; i < 3; i++) {
            int y = i ? i + 4 : 2;
            sc_item_row(y, 40, 27, i == Z.sel ? 0x78 : 0x0F, sc_item[i ? i + 4 : 3]);
            if (i == Z.sel) r = y;
        }
        sc_item_row(4, 40, 27, 7, sc_item[4]);
        sc_put(4, 40, 0x0F, " ", 1);
        h = 11 + Z.sel;
    } else {
        sc_frame(1, 60, 4, 71, 1);
        for (i = 0; i < 2; i++) sc_item_row(2 + i, 61, 10, i == Z.sel ? 0x78 : 0x0F, sc_item[7 + i]);
        r = Z.sel + 2;
        h = 14 + Z.sel;
    }
    sc_center(23, 0x0F, sc_text[nav]);
    if (h < 0) sc_fill(24, 0, 7, ' ', 80); else sc_center(24, 7, sc_help[h]);
    if (Z.menu == M_MOD) sc_cursor(n ? sc_irow[it[Z.sel]] : 2, 20);
    else sc_cursor(r, sc_at[Z.menu] + (Z.menu == M_SET));
}
/* A line typed in the 70 cells at (row,col), the marker before it. `name`:
 * only what a name may hold, in capitals (s26). The last cell ends it, as
 * CONFIRM OFF does (s07). mark 2 starts at the end of what is there (s28).
 * 1 when taken, 0 on Esc. */
static T int sc_line(char *b, int max, int row, int col, int mark, int name)
{
    int pos = 0, k, j;
    char w[SC_TPL + 1];
    for (j = 0; b[j]; j++) w[j] = b[j];
    if (mark == 2) pos = j < max ? j : max - 1;
    for (; j < max; j++) w[j] = ' ';
    for (;;) {
        if (mark) sc_put(row, col - 1, 0x70, "\x10", 1);
        sc_put(row, col, 0x70, w, max);
        sc_cursor(row, col + pos);
        k = sc_key();
        if (k < 0 || k == 27) return 0;
        if (k >= 32 && k < 127) {
            if (name) {
                k = sc_upper(k);
                if (!((k >= 'A' && k <= 'Z') || (pos && name == 1 && k >= '0' && k <= '9') || (pos && k == '_') ||
                      (name == 2 && k > 32))) continue;
            }
            if (pal_insert(Z.pal, -1)) for (j = max - 1; j > pos; j--) w[j] = w[j - 1];
            w[pos++] = (char)k;
            if (pos == max) break;
        } else if (k == K_LEFT) { if (pos) pos--; }
        else if (k == K_RIGHT) { if (pos < max - 1) pos++; }
        else if (k == K_HOME) pos = 0;
        else if (k == K_END) { for (pos = max; pos && w[pos - 1] == ' '; pos--) ; if (pos == max) pos--; }
        else if (k == K_INS) {
            sc_toggle();
            sc_put(22, 66, 0x70, pal_insert(Z.pal, -1) ? "Ins" : "   ", 3);
        } else if (k == K_DEL || (k == 8 && pos)) {
            if (k == 8) pos--;
            for (j = pos; j < max - 1; j++) w[j] = w[j + 1];
            w[max - 1] = ' ';
        } else if (k == 25) for (j = pos; j < max; j++) w[j] = ' ';
        else if (k == 13 || k > 0xFF) break;                /* s02: a key that leaves the line ends it */
    }
    for (j = max; j && w[j - 1] == ' '; j--) ;
    rt_memcpy(b, w, (uint32_t)j);
    b[j] = 0;
    return 1;
}
/* An integer after the marker at (row,30); -1 on Esc (s06, s25). */
static T int sc_int(int row, int v, int lo, int hi)
{
    char b[4], m[60];
    int typed = 0, pos = 0, k, t = 0, h = sc_irow[I_WIDTH] == row ? 6 : 7;
    sc_center(23, 0x0F, sc_text[X_INT]);
    sc_num(b, v, 3);
    for (;;) {
        sc_put(row, 30, 0x70, "\x10", 1);
        sc_put(row, 31, 0x70, b, 3);
        sc_cursor(row, 31 + pos);
        k = sc_key();
        if (k < 0 || k == 27) return -1;
        if (k >= '0' && k <= '9' && pos < 3) {
            if (!typed) { typed = 1; t = 0; }
            b[pos++] = (char)k; t = t * 10 + k - '0';
        } else if ((k == K_UP || k == K_DOWN) && !typed) {
            v += k == K_UP ? 1 : -1;                            /* it stops at either end */
            if (v < lo) v = lo;
            if (v > hi) v = hi;
            sc_num(b, v, 3);
        } else if (k == 13) {
            if (typed) v = t;
            if (v >= lo && v <= hi) return v;
            sc_cat(sc_dec(sc_cat(sc_dec(sc_cat(m, sc_w(W_R1)), lo), sc_w(W_R2)), hi), sc_w(W_R3));
            sc_center(24, 7, m);
            sc_num(b, v, 3);
            sc_put(row, 31, 0x70, b, 3);
            sc_cursor(row, 34);
            while ((k = sc_key()) >= 0 && k != ' ') ;
            sc_center(24, 7, sc_help[h]);
            typed = 0; pos = 0;
        }
    }
}
/* A list in a double box at row r, column c, its bar w cells. The choice, or
 * -1 when it was left. marks: Enter toggles a mark and leaving loads them. */
static T int sc_list(int kind, int n, char (*file)[13], uint8_t *marks)
{
    int r = kind == 0 ? 2 : kind == 1 ? 4 : 2, c = kind == 1 ? 49 : 30, w = kind ? 15 : 13;
    int sel = 0, top = 0, i, k, m = n < 14 ? n : 14;
    char b[20];
    sc_frame(r, c, r + m + 1, c + w + 1, 1);
    if (kind != 2) sc_center(23, 0x0F, sc_text[X_SEL]);
    for (;;) {
        if (sel < top) top = sel;
        if (sel >= top + m) top = sel - m + 1;
        for (i = 0; i < m; i++) {
            const char *s = kind == 0 ? file[top + i] : kind == 2 ? Z.db[top + i].name
                          : top + i ? Z.db[top + i - 1].name : sc_w(W_NEWF);
            rt_memset(b, ' ', sizeof b);
            rt_memcpy(b + (kind ? 2 : 1), s, (uint32_t)sc_len(s));
            if (marks && marks[top + i]) b[1] = 0x10;
            sc_put(r + 1 + i, c + 1, top + i == sel ? 0x78 : 0x0F, b, w);
        }
        sc_status(sel + 1, n);
        if (kind) sc_fieldline(0, kind == 2 ? &Z.db[sel] : sel ? &Z.db[sel - 1] : 0);
        sc_cursor(r + 1 + sel - top, c + 1);
        k = sc_key();
        if (k == K_UP) sel = (sel + n - 1) % n;
        else if (k == K_DOWN) sel = (sel + 1) % n;
        else if (k == K_PGUP) sel = 0;
        else if (k == K_PGDN) sel = n - 1;
        else if (k == 13 && marks) marks[sel] ^= 1;
        else if (k == 13) return sel;
        else if (k < 0 || k == 27) return -2;
        else if (k == K_LEFT || k == K_RIGHT || (kind && (k == K_F10 || k == ' '))) return -1;
    }
}

/* ---- Set Up --------------------------------------------------------------- */
static T void sc_fromdb(void)               /* the open table's fields */
{
    wa_env *env = xb_interp_env(Z.ip);
    dbf_table *t = wa_table(env, wa_selected(env));
    int i;
    Z.ndb = 0; Z.dbopen = t != 0; Z.dbnew = Z.dbchanged = 0;
    for (i = 0; t && i < (int)dbf_nfields(t) && i < SC_FLDS; i++) {
        const dbf_field_t *f = dbf_field(t, i);
        rt_memset(&Z.db[i], 0, sizeof Z.db[i]);
        sc_cat(Z.db[i].name, f->name);
        Z.db[i].type = f->type; Z.db[i].width = (uint8_t)f->field_len; Z.db[i].dec = f->dec_count;
        Z.ndb++;
    }
}
static T int sc_use(const char *path, int *ec)
{
    wa_env *env = xb_interp_env(Z.ip);
    int area = wa_selected(env);
    if (wa_name_is_open(env, path, area)) { *ec = 3; return -1; }
    wa_close(env, area);
    if (wa_set_open_rw(env, area, path, 0, 0)) { *ec = 29; Z.dbopen = Z.ndb = 0; return -1; }
    wa_note_default_ext(env, area, 1);
    sc_fromdb();
    return 0;
}
static T int sc_select(int *ec)
{
    char (*file)[13] = (char (*)[13])Z.buf;
    int n = 0, cap = (int)(sizeof Z.buf / 13), i, made = -1;
    pal_find f;
    char path[16];
    if (Z.pal->find) {
        int rc = Z.pal->find(Z.pal, sc_w(W_ALLDBF), &f);
        for (; !rc && n < cap; rc = Z.pal->find(Z.pal, (const char *)0, &f)) sc_cat(file[n++], f.name);
    }
    if (Z.newdb[0] && n < cap) {                            /* s12: the one made here is listed too */
        for (i = 0; Z.newdb[i]; i++) file[n][i] = (char)sc_upper(Z.newdb[i]);
        file[n][i] = 0;
        for (i = 0; i < n && !sc_same(file[i], file[n]); i++) ;
        if (i == n) made = n++;
    }
    if (!n) return 0;
    i = sc_list(0, n, file, 0);
    if (i < 0) return 0;
    if (i == made) { Z.ndb = 0; Z.dbopen = Z.dbnew = 1; Z.dbchanged = 0; return 0; }
    sc_cat(path, file[i]);
    return sc_use(path, ec);
}
static T int sc_newdb(int *ec)
{
    char b[9];
    const char *s = sc_w(W_ASKDB);
    pal_fd fd;
    b[0] = 0;
    sc_frame(2, 30, 4, 74, 0);
    sc_put(3, 31, 7, s, sc_len(s));
    sc_center(23, 0x0F, sc_text[X_NEW]);
    Z.sel = 0;
    if (!sc_line(b, 8, 3, 65, 0, 0) || !b[0]) return 0;
    sc_cat(sc_cat(Z.newdb, b), sc_w(W_DBF));
    fd = Z.pal->open(Z.pal, Z.newdb, PAL_RD);
    if (fd >= 0) { (void)Z.pal->close(Z.pal, fd); return sc_use(Z.newdb, ec); }     /* never over a file [inferred] */
    Z.ndb = 0; Z.dbopen = Z.dbnew = 1; Z.dbchanged = 0;
    return 0;
}
/* Load Fields: each marked field on a line of its own from the cursor's row,
 * its name at the cursor's column and its cells twelve on. */
static T void sc_loadfields(void)
{
    uint8_t marks[SC_FLDS];
    int i, r = Z.row, n, c;
    rt_memset(marks, 0, sizeof marks);
    if (sc_list(2, Z.ndb, 0, marks) == -2) return;
    for (i = 0; i < Z.ndb && r < SC_ROWS; i++) {
        if (!marks[i]) continue;
        for (n = 0; n < Z.nf && Z.f[n].row != r; n++) ;
        if (n < Z.nf) { r++; i--; continue; }           /* past a line with fields [inferred] */
        c = Z.col > 48 ? 48 : Z.col;
        if ((n = sc_add(&Z.db[i], r, c + 12, 1)) >= 0) {
            c = Z.f[n].col - 12 < 0 ? 0 : Z.f[n].col - 12;
            rt_memcpy(&Z.img[r][c], Z.db[i].name, (uint32_t)sc_len(Z.db[i].name));
        }
        r++;
    }
}

/* ---- Modify --------------------------------------------------------------- */
/* The database's field and every use of it on the screen take a new type,
 * width or decimals. */
static T void sc_retype(int type, int width, int dec)
{
    sc_fld *f = &Z.f[Z.cur];
    int i, was = f->type;
    for (i = 0; i < Z.nf; i++) {
        sc_fld *g = &Z.f[i];
        if (!sc_same(g->name, f->name)) continue;
        if (type != was) { g->tpl[0] = g->fun[0] = g->lim[0][0] = g->lim[1][0] = 0; }
        g->type = (char)type; g->width = (uint8_t)width; g->dec = (uint8_t)dec;
        sc_resize(i);
    }
    if ((i = sc_dbfield(f->name)) >= 0) {
        Z.db[i].type = (char)type; Z.db[i].width = (uint8_t)width; Z.db[i].dec = (uint8_t)dec;
        Z.dbchanged = 1;
    }
}
static T void sc_content(void)
{
    ibase_field_def d;
    char b[11];
    const char *s = sc_w(W_ASKF);
    int i = sc_list(1, Z.ndb + 1, 0, 0), get;
    if (i < 0) return;
    if (!i) {
        sc_frame(19, 0, 21, 48, 0);
        sc_put(20, 1, 7, s, sc_len(s));
        sc_center(23, 0x0F, sc_text[X_NEW]);
        b[0] = 0;
        if (!sc_line(b, 10, 20, 36, 1, 1) || !b[0]) return;
        if (sc_dbfield(b) >= 0 || Z.ndb == SC_FLDS) return;         /* s26: refused without a word */
        rt_memset(&d, 0, sizeof d);
        sc_cat(d.name, b);
        d.type = 'C'; d.width = 1;
        for (i = Z.ndb++; i; i--) Z.db[i] = Z.db[i - 1];            /* new fields come first */
        Z.db[0] = d;
        Z.dbchanged = 1;
        if (sc_commitdb()) return;
    } else d = Z.db[i - 1];
    get = Z.cur >= 0 ? Z.f[Z.cur].get : Z.newget;
    if (Z.cur >= 0) { Z.col = Z.f[Z.cur].col; sc_drop(Z.cur); }
    Z.cur = sc_add(&d, Z.row, Z.col, get);
    Z.sel = d.type == 'M' ? 0 : 1;
}
/* The symbols' help: a single box from the row above Modify's bar, higher
 * when it would pass row 18. */
static T void sc_symbols(int which, int fun)
{
    const char *s = sc_sym, *p;
    int n = 0, w = 0, r, i;
    while (which--) { while (*s != '[') s++; s += 2; }
    for (p = s; *p != '['; p += i + 1) { i = sc_len(p); if (i > w) w = i; n++; }
    r = fun ? 9 : 10;
    if (r > 16 - n) r = 16 - n;
    sc_frame(r, 49, r + n + 2, 51 + w, 0);
    for (i = 0, p = s; *p != '['; p += sc_len(p) + 1, i++) sc_put(r + 1 + i + (i > 0), 51, 7, p, sc_len(p));
}
static T void sc_picture(int fun)
{
    sc_fld *f = &Z.f[Z.cur];
    int t = sc_kind(f->type), g = f->get;
    const char *s = sc_w(fun ? W_ASKFUN : W_ASKTPL);
    char b[SC_TPL + 1];
    sc_symbols(fun ? t == 0 ? 6 + g : t == 1 ? 8 + g : 10 : t * 2 + g, fun);
    sc_frame(19, 0, 21, fun ? 42 : 70, 0);
    sc_put(20, 1, 7, s, sc_len(s));
    sc_center(23, 0x0F, sc_text[fun ? X_FUN : X_TPL]);
    sc_cat(b, fun ? f->fun : f->tpl);
    if (!sc_line(b, fun ? SC_FUN : SC_TPL, 20, fun ? 18 : 17, 2, 0)) return;
    if (fun) sc_cat(f->fun, b);
    else {                                  /* s18: the field keeps its cells; it shows what they hold */
        int n, i;
        sc_cat(f->tpl, b);
        n = sc_cells(f);
        for (i = 0; i < n && f->col + i < 80 && Z.img[f->row][f->col + i] == (i ? 5 : 4); i++) ;
        f->cells = (uint8_t)(i ? i : 1);
    }
}
static T void sc_limrow(int i, int sel)
{
    char b[24];
    rt_memset(b, ' ', 24);
    rt_memcpy(b, sc_w(W_LO + i), 14);
    rt_memcpy(b + 14, Z.f[Z.cur].lim[i], (uint32_t)sc_len(Z.f[Z.cur].lim[i]));
    sc_put(13 + i, 50, sel ? 0x78 : 0x0F, b, 24);
}
/* A date limit: eight cells typed over the slashes. 1 when taken. */
static T int sc_date(char *d, int row)
{
    static D const char empty[9] = "  /  /  ";
    char b[9];
    int pos = 0, k;
    sc_cat(b, d[0] ? d : empty);
    for (;;) {
        sc_put(row, 63, 0x70, "\x10", 1);
        sc_put(row, 64, 0x70, b, 8);
        sc_cursor(row, 64 + pos);
        k = sc_key();
        if (k < 0 || k == 27) return 0;
        if (k == 13 || (k > 0xFF && k != K_LEFT && k != K_RIGHT)) break;
        if (k == K_LEFT || k == 8) { if (pos) pos -= pos == 3 || pos == 6 ? 2 : 1; }
        else if (k == K_RIGHT) { if (pos < 7) pos += pos == 1 || pos == 4 ? 2 : 1; }
        else if (k >= '0' && k <= '9') {
            b[pos] = (char)k;
            pos += pos == 1 || pos == 4 ? 2 : 1;
            if (pos == 8) break;
        }
    }
    sc_cat(d, sc_same(b, empty) ? b + 8 : b);
    return 1;
}
static T void sc_range(void)
{
    sc_fld *f = &Z.f[Z.cur];
    const char *s = sc_w(W_INRANGE);
    char b[SC_LIM + 1];
    int sel = 0, k;
    sc_frame(11, 49, 15, 74, 1);
    sc_put(12, 50, 7, s, sc_len(s));
    sc_put(12, 50, 0x0F, " ", 1);
    sc_center(23, 0x0F, sc_text[X_RANGE]);
    for (;;) {
        sc_limrow(0, !sel); sc_limrow(1, sel);
        sc_status(sel + 1, 2);
        sc_cursor(13 + sel, 50);
        k = sc_key();
        if (k == K_UP || k == K_DOWN) sel = !sel;
        else if (k == 13) {
            sc_center(23, 0x0F, sc_text[X_NEW]);        /* s04: and it stays */
            if (f->type == 'D') (void)sc_date(f->lim[sel], 13 + sel);
            else {
                sc_cat(b, f->lim[sel]);
                if (sc_line(b, SC_LIM, 13 + sel, 64, 1, 0)) sc_cat(f->lim[sel], b);
            }
        } else if (k < 0 || k == 27 || k == K_LEFT || k == K_RIGHT || k == K_F10) return;
    }
}
static T void sc_modify(void)               /* Enter on Modify's bar */
{
    uint8_t it[8];
    int n = sc_items(it), i, t, w;
    sc_fld *f = Z.cur >= 0 ? &Z.f[Z.cur] : 0;
    if (!n) return;
    i = it[Z.sel];
    if (i == I_ACT) { if (f) f->get = !f->get; else Z.newget = !Z.newget; return; }
    if (i == I_TYPE) {
        static D const uint8_t width[5] = { 1, 10, 1, 8, 10 };
        t = (sc_kind(f->type) + 1) % 5;
        sc_retype(sc_letter[t], width[t], 0);
        for (n = sc_items(it), Z.sel = 0; Z.sel < n && it[Z.sel] != I_TYPE; Z.sel++) ;
        return;
    }
    if (i == I_WIDTH || i == I_DEC) {
        w = f->width;
        sc_put(sc_irow[i], 46, 0x70, " ", 1);
        if (i == I_WIDTH) w = f->type == 'N' ? sc_int(7, w, 0, 19) : sc_int(7, w, 1, 254);
        else {                          /* s25: the entry starts from 0 */
            t = w > 2 ? w - 2 : 0; w = sc_int(8, 0, 0, t > 15 ? 15 : t);
        }
        if (w < 0) return;
        if (i == I_DEC) sc_retype(f->type, f->width, w);
        else {
            if (f->type == 'N' && f->dec && w < f->dec + 2) w = f->dec + 2;     /* s06 */
            sc_retype(f->type, w ? w : 1, f->dec);
        }
        return;
    }
    Z.popup = 1;
    sc_modbox();
    if (i == I_CONT) sc_content();
    else if (i == I_RANGE) sc_range();
    else sc_picture(i == I_FUN);
    Z.popup = 0;
}

/* ---- the files ------------------------------------------------------------ */
static T void sc_flush(void)
{
    if (!Z.err && Z.nbuf && Z.pal->write(Z.pal, Z.fd, Z.buf, (uint32_t)Z.nbuf) != Z.nbuf) Z.err = 1;
    Z.nbuf = 0;
}
static T void sc_byte(int c)
{
    if (Z.nbuf == (int)sizeof Z.buf) sc_flush();
    Z.buf[Z.nbuf++] = (uint8_t)c;
}
static T void sc_str(const char *s) { while (*s) sc_byte(*s++); }
static T void sc_16(int v) { sc_byte(v & 255); sc_byte(v >> 8 & 255); }
static T void sc_bytes(const char *s, int n) { while (n-- > 0) sc_byte(*s++); }
static T void sc_nl(void) { sc_byte(13); sc_byte(10); }
static T void sc_int2(int v, int w) { char b[12]; sc_num(b, v, w); sc_str(b); }
static T void sc_output_path(char *p, int ext)
{
    int n = sc_len(Z.path), i, dot = n;
    for (i = 0; i < n; i++) {
        if (Z.path[i] == '.') dot = i;
        else if (Z.path[i] == '\\' || Z.path[i] == '/' || Z.path[i] == ':') dot = n;
    }
    if (ext == W_SCR) sc_cat(p, Z.path);
    else { rt_memcpy(p, Z.path, (uint32_t)dot); sc_cat(p + dot, sc_w(ext)); }
}
/* An existing design was explicitly opened for editing. Other output
 * predecessors need the SAFETY question. It is our own safeguard: genuine
 * III+ replaces them without asking, also under SAFETY ON. */
static T int sc_confirm_output(int ext)
{
    char path[SC_PATH];
    pal_fd fd;
    int key;
    sc_output_path(path, ext);
    if (wa_output_is_open(xb_interp_env(Z.ip), path)) return -3;
    if (!set_get_safety(Z.ip) || (Z.loaded && ext != W_TXT)) return 1;
    fd = Z.pal->open(Z.pal, path, PAL_RD);
    if (fd == -PAL_ENOENT) return 1;
    if (fd < 0 || Z.pal->close(Z.pal, fd)) return -29;
    sc_center(22, 0x0F, path);
    sc_center(23, 0x0F, "File already exists, overwrite it? (Y/N)");
    key = sc_key();
    return key == 'Y' || key == 'y';
}
/* Write one of the three files to a stage. */
static T int sc_begin(int ext, ibase_file_write *out)
{
    char p[SC_PATH];
    sc_output_path(p, ext);
    Z.nbuf = Z.err = 0;
    if (ibase_file_begin(out, Z.pal, p)) return -1;
    Z.fd = out->fd;
    return 0;
}
static T int sc_end_file(ibase_file_write *out)
{
    sc_byte(0x1A);
    sc_flush();
    if (Z.err) { ibase_file_abort(out); return -1; }
    return 0;
}
static T void sc_part(const char *s)
{
    if (!*s) { sc_byte('.'); return; }
    sc_byte(','); sc_str(s); sc_byte(0);
}
/* The .SCR: a 74-byte record and four strings for each field, 19 bytes for
 * each box, then the image. The bytes III+ leaves from its memory (the ends
 * of the names, four addresses) are zero here. */
static T int sc_write_scr(ibase_file_write *out)
{
    int i, j, r, n;
    if (sc_begin(W_SCR, out)) return -1;
    for (i = 0; i < Z.nf; i++) {
        const sc_fld *f = &Z.f[i];
        sc_byte(',');
        sc_bytes(f->alias, 11); sc_bytes(f->name, 11);
        sc_byte(f->type);
        for (j = 0; j < 4; j++) sc_byte(0);
        sc_byte(f->width); sc_byte(f->type == 'N' ? f->dec : 0);
        sc_16(0); sc_byte(1);
        for (j = 0; j < 19; j++) sc_byte(0);
        sc_16(f->get); sc_16(f->row); sc_16(f->col);
        for (j = 0; j < 16; j++) sc_byte(0);
        sc_part(f->tpl); sc_part(f->fun); sc_part(f->lim[0]); sc_part(f->lim[1]);
    }
    sc_byte('.');
    for (i = 0; i < Z.nb; i++) {
        sc_byte(',');
        sc_16(Z.b[i].dbl); sc_16(Z.b[i].r1); sc_16(Z.b[i].c1); sc_16(Z.b[i].r2); sc_16(Z.b[i].c2);
        for (j = 0; j < 8; j++) sc_byte(0);
    }
    sc_byte('.');
    n = sc_lastrow();
    for (r = 0; r < (n ? n : 1); r++) {
        for (j = 80; j && Z.img[r][j - 1] == ' '; j--) ;
        sc_bytes(Z.img[r], j);
        sc_nl();
    }
    return sc_end_file(out);
}
/* "@ rr, cc" with the row on its own page. */
static T void sc_atpos(int r, int c)
{
    sc_byte('@'); sc_byte(' '); sc_int2(r, 2); sc_byte(','); sc_byte(' '); sc_int2(c, 2);
}
static T void sc_limit(const sc_fld *f, int i)
{
    if (f->type == 'D') sc_str(sc_w(W_CTOD));
    sc_str(f->lim[i]);
    if (f->type == 'D') { sc_byte('\''); sc_byte(')'); }
}
static T int sc_pages(int n)
{
    int i;
    for (i = 0; i < Z.nb; i++) if (Z.b[i].r1 + 1 > n) n = Z.b[i].r1 + 1;
    return n ? (n + SC_PAGE - 1) / SC_PAGE : 0;
}
/* Quoted blackboard text must still be a literal when EDIT runs the format.
 * The safe-format probe displays a double quote inside III+'s single quotes.
 * If neither delimiter spans the run, use consecutive positioned SAYs. */
static T void sc_text_says(int row, int first, int last)
{
    const char *text = Z.img[row];
    while (first <= last) {
        int i, has_double = 0, has_single = 0, has_bracket = 0;
        int open, close;
        for (i = first; i <= last; i++) {
            has_double |= text[i] == '"';
            has_single |= text[i] == '\'';
            has_bracket |= text[i] == ']';
        }
        if (!has_double) open = close = '"';
        else if (!has_single) open = close = '\'';
        else if (!has_bracket) { open = '['; close = ']'; }
        else open = close = text[first] == '"' ? '\'' : '"';
        sc_atpos(row % SC_PAGE, first);
        sc_bytes(sc_w(W_TEXT), sc_len(sc_w(W_TEXT)) - 1);
        sc_byte(open);
        do {
            sc_byte(text[first] == 5 ? ' ' : text[first]);
            first++;
        } while (first <= last && text[first] != close);
        sc_byte(close);
        sc_nl();
    }
}
/* The .FMT: each row's texts and fields from the left, the page's boxes
 * after them, READ between pages. */
static T int sc_write_fmt(ibase_file_write *out)
{
    int rows = sc_lastrow(), np = sc_pages(rows), p, r, c, i, a, e;
    if (sc_begin(W_FMT, out)) return -1;
    for (p = 0; p < np; p++) {
        if (p) sc_str(sc_w(W_READ));
        for (r = p * SC_PAGE; r < (p + 1) * SC_PAGE; r++) {
            for (c = 0; c < 80; ) {
                if ((i = sc_under(r, c)) >= 0) {
                    const sc_fld *f = &Z.f[i];
                    sc_atpos(r - p * SC_PAGE, c);
                    sc_str(sc_w(f->get ? W_GET : W_SAY));
                    sc_str(f->alias); sc_byte('-'); sc_byte('>'); sc_str(f->name);
                    if (f->fun[0]) { sc_str(sc_w(W_FUN)); sc_str(f->fun); sc_byte('"'); }
                    if (f->tpl[0]) { sc_str(sc_w(W_PIC)); sc_str(f->tpl); sc_byte('"'); }
                    if (f->get && f->lim[0][0] && f->lim[1][0]) {           /* both or none */
                        sc_str(sc_w(W_RANGE)); sc_limit(f, 0); sc_byte(','); sc_byte(' '); sc_limit(f, 1);
                    }
                    sc_nl();
                    c += f->cells;
                    continue;
                }
                if (sc_blank(r, c)) { c++; continue; }
                for (a = e = c; c < 80 && sc_under(r, c) < 0; c++) if (!sc_blank(r, c)) e = c;
                sc_text_says(r, a, e);
            }
        }
        for (i = 0; i < Z.nb; i++) {
            const sc_box *b = &Z.b[i];
            if (b->r1 / SC_PAGE != p) continue;
            sc_atpos(b->r1 - p * SC_PAGE, b->c1);
            sc_str(sc_w(W_TO));
            sc_int2(b->r2 - p * SC_PAGE, 2); sc_byte(','); sc_byte(' '); sc_int2(b->c2, 2);
            sc_byte(' '); sc_byte(' ');
            if (b->dbl) sc_str(sc_w(W_DBL) + 2);
            sc_nl();
        }
    }
    return sc_end_file(out);
}
static T void sc_left(const char *s, int w) { sc_str(s); for (w -= sc_len(s); w > 0; w--) sc_byte(' '); }
/* The .TXT: a table of the fields and a picture of each page (s14). */
static T int sc_write_txt(ibase_file_write *out)
{
    int rows = sc_lastrow(), np = sc_pages(rows), p, r, c, i, e;
    if (sc_begin(W_TXT, out)) return -1;
    if (Z.nf) sc_str(sc_w(W_T1));           /* no fields, no heading */
    for (i = 0; Z.nf && Z.name[i] && Z.name[i] != '.'; i++) sc_byte(Z.name[i]);
    if (Z.nf) sc_str(sc_w(W_T2));
    for (i = 0; i < Z.nf; i++) {
        const sc_fld *f = &Z.f[i];
        sc_int2(f->row / SC_PAGE + 1, 3); sc_int2(f->row % SC_PAGE, 5); sc_int2(f->col, 5);
        sc_left(sc_w(W_TYPE) + sc_len(sc_w(W_TYPE)), 4);
        sc_left(f->alias, 11); sc_left(f->name, 15); sc_left(sc_type[sc_kind(f->type)], 10);
        sc_int2(f->width, 10);
        if (f->type == 'N') sc_int2(f->dec, 7);
        sc_byte(' ');
        sc_nl();
        if (f->fun[0]) { sc_str(sc_w(W_TFUN)); sc_str(f->fun); sc_nl(); }
        if (f->tpl[0]) { sc_str(sc_w(W_TPIC)); sc_str(f->tpl); sc_nl(); }
    }
    for (p = 0; p < np; p++) {
        sc_str(sc_w(W_T3) + (p ? 4 : 0)); sc_int2(p + 1, 2); sc_byte(' '); sc_nl();
        for (r = p * SC_PAGE; r < (p + 1) * SC_PAGE && r < rows; r++) {
            e = sc_end(r);
            for (c = 0; c < e; c++) sc_byte(sc_under(r, c) >= 0 ? 'X' : Z.img[r][c] == 5 ? ' ' : Z.img[r][c]);
            sc_nl();
        }
    }
    return sc_end_file(out);
}
static T int sc_save(int design, int *ec)
{
    ibase_file_write out[3];
    int ext[3], n = 0, staged = 0, installed = 0, i, rc;
    /* A new screen with nothing on it writes neither file and leaves an
     * earlier .FMT as it was (forms-screen-untouched). */
    int blank = design && !Z.loaded && !Z.nf && !sc_pages(sc_lastrow());
    if (design && !blank) { ext[n++] = W_SCR; ext[n++] = W_FMT; }
    if (Z.txt) ext[n++] = W_TXT;
    for (i = 0; i < n; i++) {
        rc = sc_confirm_output(ext[i]);
        if (rc <= 0) { *ec = -rc; return 0; }
    }
    for (; staged < n; staged++) {
        ibase_file_write *file = &out[staged];
        rc = ext[staged] == W_SCR ? sc_write_scr(file) :
             ext[staged] == W_FMT ? sc_write_fmt(file) : sc_write_txt(file);
        if (rc) {
            while (staged) ibase_file_abort(&out[--staged]);
            *ec = 29;
            return 0;
        }
    }
    for (; installed < n; installed++) {
        if (ibase_file_install(&out[installed], 0)) {
            for (i = n - 1; i > installed; i--) ibase_file_abort(&out[i]);
            while (installed) (void)ibase_file_restore(&out[--installed]);
            *ec = 29;
            return 0;
        }
    }
    /* A rejected schema rewrite must also leave every design output alone. */
    if (design && sc_commitdb()) {
        while (installed) (void)ibase_file_restore(&out[--installed]);
        *ec = Z.fault;
        return 0;
    }
    for (i = 0; i < n; i++) ibase_file_accept(&out[i]);
    return design && !blank;
}
static T int sc_get(void)
{
    if (Z.rd == Z.nbuf) {
        Z.nbuf = Z.pal->read(Z.pal, Z.fd, Z.buf, sizeof Z.buf);
        Z.rd = 0;
        if (Z.nbuf <= 0) { Z.nbuf = 0; Z.err = 1; return -1; }
    }
    return Z.buf[Z.rd++];
}
static T int sc_get16(void) { int a = sc_get(), b = sc_get(); return a < 0 || b < 0 ? -1 : a | b << 8; }
static T int sc_getpart(char *d, int cap)
{
    int c = sc_get(), n = 0;
    d[0] = 0;
    if (c == '.') return 0;
    if (c != ',') return -1;
    while ((c = sc_get()) > 0) if (n < cap) d[n++] = (char)c;
    d[n] = 0;
    return c;
}
static T void sc_getname(char *d)
{
    int i;
    for (i = 0; i < 11; i++) d[i] = (char)sc_get();
    d[10] = 0;
}
/* Read the .SCR: 0, or -1 when it is not one. */
static T int sc_read(void)
{
    int c, i, j, r;
    while ((c = sc_get()) == ',') {
        sc_fld *f = &Z.f[Z.nf];
        if (Z.nf == SC_FLDS) return -1;
        rt_memset(f, 0, sizeof *f);
        sc_getname(f->alias); sc_getname(f->name);
        f->type = (char)sc_get();
        for (i = 0; i < 4; i++) (void)sc_get();
        f->width = (uint8_t)sc_get(); f->dec = (uint8_t)sc_get();
        for (i = 0; i < 22; i++) (void)sc_get();
        f->get = sc_get16() != 0;
        f->row = (int16_t)sc_get16(); f->col = (int16_t)sc_get16();
        for (i = 0; i < 16; i++) (void)sc_get();
        if (sc_getpart(f->tpl, SC_TPL) || sc_getpart(f->fun, SC_FUN) ||
            sc_getpart(f->lim[0], SC_LIM) || sc_getpart(f->lim[1], SC_LIM)) return -1;
        if (Z.err || sc_letter[sc_kind(f->type)] != f->type || f->row < 0 || f->row >= SC_ROWS) return -1;
        f->cells = (uint8_t)sc_cells(f);
        if (f->col < 0 || !sc_free(-1, f->row, f->col, f->cells)) return -1;
        if ((i = sc_dbfield(f->name)) >= 0 && !f->tpl[0] && Z.db[i].type == f->type) j = i; else j = -1;
        if (j >= 0) { f->width = Z.db[j].width; f->dec = Z.db[j].dec; }
        Z.nf++;
    }
    if (c != '.') return -1;
    while ((c = sc_get()) == ',') {
        sc_box *b = &Z.b[Z.nb];
        if (Z.nb == SC_BOXES) return -1;
        b->dbl = (int16_t)sc_get16();
        b->r1 = (int16_t)sc_get16(); b->c1 = (int16_t)sc_get16(); b->r2 = (int16_t)sc_get16(); b->c2 = (int16_t)sc_get16();
        for (i = 0; i < 8; i++) (void)sc_get();
        if (Z.err || b->r1 < 0 || b->c1 < 0 || b->r2 < b->r1 || b->c2 < b->c1 || b->r2 >= SC_ROWS || b->c2 > 79) return -1;
        Z.nb++;
    }
    if (c != '.') return -1;
    for (r = i = 0; (c = sc_get()) >= 0 && c != 0x1A; ) {
        if (c == 13) continue;
        if (c == 10) { r++; i = 0; continue; }
        if (r < SC_ROWS && i < 80) Z.img[r][i++] = c == 4 ? 5 : (char)c;
    }
    if (Z.err) return -1;
    for (i = 0; i < Z.nf; i++) sc_mark(&Z.f[i], 1);
    return 0;
}
static T int sc_load(void)
{
    int rc;
    Z.fd = Z.pal->open(Z.pal, Z.path, PAL_RD);
    if (Z.fd < 0) return Z.fd == -PAL_ENOENT ? 0 : 29;
    Z.nbuf = Z.rd = Z.err = 0;
    rc = sc_read();
    if (Z.pal->close(Z.pal, Z.fd) || rc) return 29;
    Z.loaded = 1;
    return 0;
}

/* ---- the builder ---------------------------------------------------------- */
static T int sc_setup(const char *s, int modify)
{
    int i, n, dot = 0;
    for (n = 0; s[n] && s[n] != ' '; n++) dot = s[n] == '.' ? 1 : s[n] == '\\' || s[n] == ':' ? 0 : dot;
    if (!n || n + 6 > SC_PATH) return 10;
    rt_memcpy(Z.path, s, (uint32_t)n);
    if (!dot) sc_cat(Z.path + n, sc_w(W_SCR));
    for (i = 0; Z.path[i] && i < 22; i++) Z.name[i] = (char)sc_upper(Z.path[i]);   /* s29: the drive too */
    Z.modify = modify;
    rt_memset(Z.img, ' ', sizeof Z.img);
    Z.cur = -1;
    sc_fromdb();
    return sc_load();
}
/* Bring up Modify for what is under the cursor (s05, s25): the first item. */
static T void sc_define(void)
{
    Z.cur = sc_under(Z.row, Z.col);
    Z.newget = 1; Z.newtype = 'C'; Z.newwidth = 1; Z.newdec = 0;
    Z.sel = 0;
}
/* 1 saved, 0 abandoned; *ec is an error met on the way. */
static T int sc_build(int *ec)
{
    int k, n, i, to;
    sc_clear(0, 24);
    for (;;) {
        sc_menu();
        k = sc_key();
        if (k < 0) return 0;
        n = sc_count();
        to = -1;
        if (k == K_UP) { if (n) Z.sel = (Z.sel + n - 1) % n; }
        else if (k == K_DOWN) { if (n) Z.sel = (Z.sel + 1) % n; }
        else if (k == K_PGUP) Z.sel = 0;
        else if (k == K_PGDN) { if (n) Z.sel = n - 1; }
        else if (k == K_LEFT) to = (Z.menu + 3) % 4;
        else if (k == K_RIGHT) to = (Z.menu + 1) % 4;
        else if (k == K_HOME) to = 0;
        else if (k == K_END) to = 3;
        else if (k == K_F10) {
            if (!Z.dbopen) { to = M_SET; }                      /* s11: no blackboard without a database */
            else if (sc_board()) to = M_EXIT;
            else { to = M_MOD; Z.quiet = Z.menu == M_MOD; }
            Z.menu = to;
            sc_define();
            if (Z.fault) { *ec = Z.fault; return 0; }
            continue;
        } else if (k == 27) { if (sc_ask(14, W_ABANDON)) return 0; }
        else if (k == 13) {
            if (Z.menu == M_SET) {
                if (Z.sel == 0) k = sc_select(ec);
                else if (Z.sel == 1) k = sc_newdb(ec);
                else {
                    sc_loadfields();
                    if (sc_board()) to = M_EXIT; else { to = M_MOD; Z.quiet = Z.menu == M_MOD; }
                    Z.menu = to; sc_define();
                    if (Z.fault) { *ec = Z.fault; return 0; }
                    continue;
                }
                if (*ec) return 0;
            } else if (Z.menu == M_MOD) sc_modify();
            else if (Z.menu == M_OPT) {
                if (!Z.sel) Z.txt = 1;
                else {
                    sc_rows();
                    sc_draw(-1, Z.sel == 2);
                    if (sc_board()) to = M_EXIT; else { to = M_MOD; Z.quiet = Z.menu == M_MOD; }
                    Z.menu = to; sc_define();
                    if (Z.fault) { *ec = Z.fault; return 0; }
                    continue;
                }
            } else if (Z.sel) { if (sc_ask(14, W_ABANDON)) return 0; }
            else return 1;
        } else for (i = 0; i < 4; i++) if (sc_title[i][1] == sc_upper(k)) to = i;
        if (Z.fault) { *ec = Z.fault; return 0; }
        if (to >= 0) { Z.menu = to; Z.quiet = 0; sc_define(); }
    }
}
/* Overlay SCREENS: k = 0 CREATE SCREEN, 1 MODIFY SCREEN, `args` the file.
 * *ec is set on an error; the result is 1 when the screen was saved. */
static T int screens_ovl_entry(int k, xb_interp *ip, const char *args, int *ec)
{
    (void)ip;
    if ((*ec = sc_setup(args, k)) != 0) return 0;
    k = sc_build(ec);
    return *ec ? 0 : sc_save(k, ec);
}
IBASE_OVL_HEADER(screens, IBASE_OVL_SCREENS, screens_ovl_entry);

/* ---- resident ------------------------------------------------------------- */
static int sc_word4(const char *s, const char *kw)
{
    int i;
    for (i = 0; s[i] && s[i] != ' ' && s[i] != '\t'; i++)
        if ((s[i] >= 'a' && s[i] <= 'z' ? s[i] - 32 : s[i]) != kw[i]) return 0;
    return i >= 4 ? i : 0;
}
static void sc_leave(xb_interp *ip)         /* the page the builder leaves: blank */
{
    ibase_pal_t *p = xb_interp_pal(ip);
    xb_ctx *x = xb_interp_ctx(ip);
    char b[80];
    int i;
    rt_memset(b, ' ', 80);
    p->set_attr(p, 7);
    for (i = 0; i < 25; i++) (void)p->paint(p, (uint8_t)i, 0, b, 80);
    (void)p->paint(p, 0, 0, "", 0);
    x->screen_row = 0; x->screen_col = 0; x->screen_cleared = 1;
    ibase_status_repaint(ip);
}
/* The.FMT just written becomes the work area's format. */
static void sc_format(xb_interp *ip)
{
    wa_env *env = xb_interp_env(ip);
    char name[SC_PATH];
    int n = (int)rt_strlen(Z.path), i, dot = n;
    if (n + 5 > WA_FORMAT_CAP) return;
    rt_memcpy(name, Z.path, (uint32_t)n + 1u);
    for (i = 0; i < n; i++) if (name[i] == '.') dot = i; else if (name[i] == '\\') dot = n;
    rt_memcpy(name + dot, ".FMT", 5);
    wa_set_format(env, wa_selected(env), name, 1);
}
static int sc_command(xb_interp *ip, int modify, const char *args, int *ec)
{
    static const char ask[] = "\r\nEnter screen file name:";
    ibase_pal_t *p = xb_interp_pal(ip);
    char name[SC_PATH - 6];
    int rc;
    if (*args == '?') { sc_leave(ip); xb_interp_ctx(ip)->error_tail = (uint16_t)rt_strlen(args); *ec = 122; return -INTERP_ERR_EVAL; }
    if (!p->paint || !p->set_attr || !p->conin_char) { *ec = 29; return -INTERP_ERR_EVAL; }
    if (!*args) {
        int32_t n;
        char *q = name;
        xb_interp_output(ip, ask, sizeof ask - 1u);
        n = xb_interp_read_line(ip, name, sizeof name - 1u);
        xb_interp_output(ip, "\r", 1u);
        if (n >= 0) name[n] = 0;
        while (n > 0 && *q == ' ') q++;
        if (n <= 0 || !*q) { sc_leave(ip); return CMD_OK; }
        args = q;
    }
    if (!(sc_p = (sc_state *)p->acquire(p, sizeof *sc_p))) { *ec = 43; return -INTERP_ERR_EVAL; }
    rt_memset(sc_p, 0, sizeof *sc_p);
    Z.ip = ip; Z.pal = p;
    rc = IBASE_OVL_CALL(IBASE_OVL_SCREENS, screens_ovl_entry, modify, ip, args, ec);
    sc_leave(ip);
    if (rc == 1 && !*ec) sc_format(ip);
    p->release(p, sc_p); sc_p = 0;
    return *ec ? -INTERP_ERR_EVAL : rc < 0 ? rc : CMD_OK;
}
static int screens_hook(void *user, xb_interp *ip, const char *verb, const char *args, int *ec)
{
    int modify = sc_word4(verb, "MODIFY") != 0, n;
    (void)user;
    while (*args == ' ' || *args == '\t') args++;
    if ((!modify && !sc_word4(verb, "CREATE")) || !(n = sc_word4(args, "SCREEN"))) return CMD_UNKNOWN;
    for (args += n; *args == ' ' || *args == '\t'; args++) ;
    *ec = 0;
    return sc_command(ip, modify, args, ec);
}
int screens_register(xb_interp *ip);
int screens_register(xb_interp *ip) { return xb_interp_add_cmd_hook(ip, screens_hook, (void *)0); }
