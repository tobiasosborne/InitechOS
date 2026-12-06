/* MODIFY COMMAND and MODIFY FILE: dBASE III PLUS 1.1's full-screen program
 * editor (GOLDEN-MASTER item 5).
 *
 * Every screen, key and byte below is read off genuine DBASE.EXE 1.1 on
 * DOS 3.30, minted with tests/screen-mint (cases cmd-m01 .. cmd-m14 and cmd-m13b under
 * tests/xbase_prog_diff/screen-mint):
 *   screen  : row 0 "Edit: " and the name ("C:" before it once the file
 *             exists; MODIFY COMMAND adds ".prg" in lower case when no
 *             extension is given); rows 1-7 the key panel, rows 8-23 the
 *             text; F1 drops the panel and the text takes rows 1-23 with
 *             the cursor line on top (m01, m14). Row 24 stays blank. Each
 *             text row shows 79 characters; column 79 holds '<' after a
 *             hard return, '+' when the line is longer, nothing after a
 *             soft return or on the last line (m01, m03, m08). A TAB is
 *             shown as the byte itself. SCOREBOARD ON shows "Ins" at row 0
 *             column 40 in insert mode (m07).
 *   keys    : the editor starts in overtype; Ins and ^V toggle (m04, m07).
 *             Left/Right cross line ends; Home/End are word left/right and
 *             End at a line end goes to the next line (m14). Up/Down keep
 *             the column, cut to the line (m08). PgDn moves the text and
 *             the cursor line rows-5 lines, PgUp rows-4, keeping the
 *             cursor row and putting it in column 0 (m01, m14). Del,
 *             Backspace (also over a line start), ^T word, ^Y line, ^N
 *             split; Enter in overtype only moves to the next line,
 *             appending one at the end (m03, m04). Typing past column 79
 *             wraps the word with a soft return, 8Dh 0Ah (m08).
 *   exit    : ^W and ^End save; an unchanged text writes nothing. A save
 *             renames the old file to <name>.BAK and writes the lines with
 *             their returns and a final 1Ah (m03, m04, m07). Esc leaves an
 *             unchanged text at once, else asks "Abort editing? (Y/N)" on
 *             row 0 (m05). Either way the screen is cleared for the prompt.
 *   ^K      : ^KW writes the whole text to a file, ^KR reads one in at the
 *             cursor; both ask "Enter file name: " on row 0, and a missing
 *             file reports "File does not exist. (press SPACE)" (m12).
 *             ^KF asks "Find? " and puts the cursor on the first match from
 *             the cursor, ^KL on the next; a miss reports "** Not Found **
 *             (press SPACE)"; ^KB on lines ended by hard returns only moves
 *             to column 0 (m11).
 *   size    : 5000 bytes of text are held; more than 4980 opens with "File
 *             too large, some data may be lost." on row 0, which stays
 *             while editing, and a save keeps the first 5000 (m10, m13,
 *             m13b).
 */
#include <stdint.h>
#include "ibase/interp.h"
#include "ibase/eval.h"
#include "ibase/rt.h"
#include "ibase/pal.h"
#include "ibase/textedit.h"

#define ED_LIMIT 5000u        /* bytes of text held; cmd-m13b H7000 keeps 5000 */
#define ED_WARN  4980u        /* longer text warns; cmd-m13b G4981 and G4982 */
#define ED_NAME  80u

enum { K_UP = 0x148, K_DOWN = 0x150, K_LEFT = 0x14B, K_RIGHT = 0x14D,
       K_HOME = 0x147, K_END = 0x14F, K_PGUP = 0x149, K_PGDN = 0x151,
       K_INS = 0x152, K_DEL = 0x153, K_CEND = 0x175, K_F1 = 0x13B,
       K_CPGUP = 0x184, K_CLEFT = 0x173, K_CRIGHT = 0x174 };

typedef struct {
    xb_interp *ip;
    ibase_pal_t *pal;
    char *buf;              /* the file's bytes without its 1Ah */
    uint32_t len;
    uint32_t line, col;     /* cursor: line index and column */
    uint32_t top;           /* first line shown */
    int menu, insert, changed, exists;
    int memo, saved;        /* ibase_text_edit: no file; left by a save key */
    uint32_t cap;           /* the most text held */
    char path[ED_NAME];     /* name opened and saved */
    char shown[ED_NAME];    /* name on row 0 */
    char row0[81];          /* a message held on row 0, or empty */
    char find[ED_NAME];     /* the last ^KF string, for ^KL */
} ed_t;

/* ---- the text: lines end in CR LF (hard), 8Dh LF (soft) or LF ---- */

static uint32_t ed_lines(const ed_t *e)
{
    uint32_t n = 1, i;
    for (i = 0; i < e->len; i++) if (e->buf[i] == '\n') n++;
    return n;
}
/* Start of line n; *end is the end of its text, *term its terminator size,
 * *hard 1 for a hard return. */
static uint32_t ed_line(const ed_t *e, uint32_t n, uint32_t *end, uint32_t *term, int *hard)
{
    uint32_t s = 0, i;
    while (n && s < e->len) {
        for (i = s; i < e->len && e->buf[i] != '\n'; i++) {}
        s = i < e->len ? i + 1 : i;
        n--;
    }
    for (i = s; i < e->len && e->buf[i] != '\n'; i++) {}
    if (i < e->len) {
        *term = 1; *hard = 1;
        if (i > s && e->buf[i-1] == '\r') { i--; *term = 2; }
        else if (i > s && (uint8_t)e->buf[i-1] == 0x8D) { i--; *term = 2; *hard = 0; }
    } else { *term = 0; *hard = 0; }
    *end = i;
    return s;
}
/* Start of line n; *end is the end of its text. */
static uint32_t ed_span(const ed_t *e, uint32_t n, uint32_t *end)
{
    uint32_t t; int h;
    return ed_line(e, n, end, &t, &h);
}
static uint32_t ed_len(const ed_t *e, uint32_t n)
{
    uint32_t end, s = ed_span(e, n, &end);
    return end - s;
}
static int ed_insert(ed_t *e, uint32_t at, const char *s, uint32_t n)
{
    uint32_t i;
    if (e->len + n > e->cap) return -1;
    for (i = e->len; i > at; i--) e->buf[i-1+n] = e->buf[i-1];
    for (i = 0; i < n; i++) e->buf[at+i] = s[i];
    e->len += n; e->changed = 1;
    return 0;
}
static void ed_delete(ed_t *e, uint32_t at, uint32_t n)
{
    uint32_t i;
    if (at + n > e->len) n = e->len - at;
    for (i = at; i + n < e->len; i++) e->buf[i] = e->buf[i+n];
    e->len -= n; if (n) e->changed = 1;
}

/* ---- the screen ---- */

static const char ed_panel[5][77] = {
    "\xBA CURSOR:  <-- --> \xBA         UP  DOWN \xBA    DELETE    \xBA Insert Mode:    Ins \xBA",
    "\xBA  Char:     \x1B \x1A   \xBA Line:    \x18  \x19    \xBA Char:    Del \xBA Insert line:   ^N   \xBA",
    "\xBA  Word:  Home End \xBA Page: PgUp  PgDn \xBA Word:    ^T  \xBA Save: ^W  Abort:Esc \xBA",
    "\xBA  Line:    ^\x1B ^\x1A  \xBA Find:   ^KF      \xBA Line:    ^Y  \xBA Read file:     ^KR  \xBA",
    "\xBA  Reformat: ^KB   \xBA Refind: ^KL      \xBA              \xBA Write file:    ^KW  \xBA",
};
static void ed_paint(ed_t *e, uint8_t r, const char *s, uint32_t n)
{
    char row[80];
    uint32_t i;
    for (i = 0; i < 80; i++) row[i] = i < n ? s[i] : ' ';
    e->pal->paint(e->pal, r, 0, row, 80);
}
static void ed_border(ed_t *e, uint8_t r, char l, char mid, char rgt)
{
    char row[76];
    uint32_t i;
    for (i = 0; i < 76; i++) row[i] = (char)0xCD;
    row[0] = l; row[19] = row[38] = row[53] = mid; row[75] = rgt;
    ed_paint(e, r, row, 76);
}
static uint32_t ed_first(const ed_t *e) { return e->menu ? 8u : 1u; }
static uint32_t ed_rows(const ed_t *e) { return e->menu ? 16u : 23u; }
static void ed_title(ed_t *e)
{
    char row[80];
    uint32_t n = 0, i;
    const xb_ctx *x = xb_interp_ctx(e->ip);
    for (i = 0; i < 80; i++) row[i] = ' ';
    if (e->row0[0]) for (i = 0; e->row0[i] && n < 80; i++) row[n++] = e->row0[i];
    else {
        for (i = 0; "Edit: "[i]; i++) row[n++] = "Edit: "[i];
        for (i = 0; e->shown[i] && n < 80; i++) row[n++] = e->shown[i];
        if (e->insert && !x->scoreboard_off) { row[40] = 'I'; row[41] = 'n'; row[42] = 's'; }
    }
    e->pal->paint(e->pal, 0, 0, row, 80);
}
static void ed_text(ed_t *e)
{
    uint32_t r, first = ed_first(e), rows = ed_rows(e), nl = ed_lines(e);
    for (r = 0; r < rows; r++) {
        char row[80];
        uint32_t s, end, t, i, n = e->top + r;
        int hard;
        for (i = 0; i < 80; i++) row[i] = ' ';
        if (n < nl) {
            s = ed_line(e, n, &end, &t, &hard);
            for (i = 0; i < 79 && s + i < end; i++) row[i] = e->buf[s+i];
            if (end - s > 79) row[79] = '+';
            else if (t && hard) row[79] = '<';
        }
        e->pal->paint(e->pal, (uint8_t)(first + r), 0, row, 80);
    }
}
static void ed_cursor(ed_t *e)
{
    e->pal->paint(e->pal, (uint8_t)(ed_first(e) + e->line - e->top), (uint8_t)(e->col < 79 ? e->col : 79), "", 0);
}
static void ed_draw(ed_t *e)
{
    uint8_t r;
    ed_title(e);
    if (e->menu) {
        ed_border(e, 1, (char)0xC9, (char)0xCB, (char)0xBB);
        for (r = 0; r < 5; r++) ed_paint(e, (uint8_t)(2 + r), ed_panel[r], 76);
        ed_border(e, 7, (char)0xC8, (char)0xCA, (char)0xBC);
    }
    ed_text(e);
    ed_paint(e, 24, "", 0);
}

/* ---- keys ---- */

static int ed_key(ed_t *e)
{
    int32_t c = e->pal->conin_char(e->pal);
    if (c == 0) {
        c = e->pal->conin_char(e->pal);
        return c < 0 ? -1 : 0x100 | (int)c;
    }
    return (int)c;
}
/* A one-line answer typed on row 0 after `prompt`; 0, or -1 for Esc. */
static int ed_ask(ed_t *e, const char *prompt, char *out, uint32_t cap)
{
    uint32_t n = 0, p = rt_strlen(prompt);
    int k;
    out[0] = 0;
    ed_paint(e, 0, prompt, p);
    for (;;) {
        e->pal->paint(e->pal, 0, (uint8_t)(p + n), "", 0);
        k = ed_key(e);
        if (k < 0 || k == 27) return -1;
        if (k == 13) return 0;
        if (k == 8) { if (n) { out[--n] = 0; e->pal->paint(e->pal, 0, (uint8_t)(p + n), " ", 1); } continue; }
        if (k >= 32 && k < 127 && n + 1 < cap && p + n < 79) {
            char ch = (char)k;
            out[n++] = ch; out[n] = 0;
            e->pal->paint(e->pal, 0, (uint8_t)(p + n - 1), &ch, 1);
        }
    }
}
static void ed_upper(char *s)
{
    for (; *s; s++) if (*s >= 'a' && *s <= 'z') *s = (char)(*s - 32);
}
/* Row 0 message that waits for the space bar. */
static void ed_notice(ed_t *e, const char *msg)
{
    uint32_t n = rt_strlen(msg);
    int k;
    ed_paint(e, 0, msg, n);
    e->pal->paint(e->pal, 0, (uint8_t)(n + 1), "", 0);   /* one past, m12 */
    do k = ed_key(e); while (k >= 0 && k != ' ');
}

/* ---- cursor moves ---- */

static void ed_fit(ed_t *e)
{
    uint32_t n = ed_len(e, e->line);
    if (e->col > n) e->col = n;
    if (e->col > 79) e->col = 79;
}
static void ed_show(ed_t *e)
{
    if (e->line < e->top) e->top = e->line;
    if (e->line >= e->top + ed_rows(e)) e->top = e->line - ed_rows(e) + 1;
}
static int ed_space(const ed_t *e, uint32_t s, uint32_t i) { return e->buf[s+i] == ' '; }
static void ed_word_right(ed_t *e)
{
    uint32_t end, s = ed_span(e, e->line, &end), n = end - s, c = e->col;
    if (c >= 79 && n > 79) return;     /* the cursor stops at column 79 (m01) */
    if (c >= n) {
        if (e->line + 1 >= ed_lines(e)) return;
        e->line++;
        s = ed_span(e, e->line, &end); n = end - s;
        for (c = 0; c < n && ed_space(e, s, c); c++) {}
    } else {
        while (c < n && !ed_space(e, s, c)) c++;
        while (c < n && ed_space(e, s, c)) c++;
    }
    e->col = c > 79 ? 79 : c;
}
static void ed_word_left(ed_t *e)
{
    uint32_t end, s, c = e->col;
    if (c == 0) {                      /* to the previous line's end (cmd-m16) */
        if (!e->line) return;
        e->line--;
        s = ed_span(e, e->line, &end);
        e->col = end - s > 79 ? 79 : end - s;
        return;
    }
    s = ed_span(e, e->line, &end);
    while (c && ed_space(e, s, c - 1)) c--;
    while (c && !ed_space(e, s, c - 1)) c--;
    e->col = c;
}
static uint32_t ed_at(const ed_t *e)
{
    uint32_t end;
    return ed_span(e, e->line, &end) + e->col;
}

/* ---- editing ---- */

/* Typing past column 79 wraps the last word with a soft return (m08). At
 * the end of a line the margin is WordStar's (cmd-m17, m18, m19): a space
 * typed at column 64 or later ends the line after itself, and anything
 * else typed at column 66 or later takes its word down with it, or breaks
 * the line right there when the line has no space. The space stays before
 * the 8Dh 0Ah. */
#define ED_MARGIN 64u
static void ed_wrap(ed_t *e, uint32_t lim)
{
    uint32_t end, s = ed_span(e, e->line, &end), b = lim;
    while (b && e->buf[s+b-1] != ' ') b--;
    if (!b) b = lim;
    if (ed_insert(e, s + b, "\x8D\n", 2)) return;
    e->col -= b;
    e->line++;
    ed_show(e);
}
static void ed_type(ed_t *e, char ch)
{
    uint32_t end, s = ed_span(e, e->line, &end), at = s + e->col;
    int tail = at >= end;
    if (tail && ch != ' ' && e->col >= ED_MARGIN + 2) {
        ed_wrap(e, e->col);
        s = ed_span(e, e->line, &end);
        at = s + e->col;
    }
    if (!e->insert && at < end) { e->buf[at] = ch; e->changed = 1; }
    else if (ed_insert(e, at, &ch, 1)) return;
    e->col++;
    if (tail && ch == ' ' && e->col > ED_MARGIN) ed_wrap(e, e->col);
    else if (e->col >= 80) ed_wrap(e, 80);
}
/* ^KB (cmd-m11, cmd-m17): from the cursor's line to the paragraph's hard
 * return, the soft returns come out and the text is wrapped again as
 * typing wraps it. The cursor goes to column 0 of the same line. */
static void ed_reflow(ed_t *e)
{
    uint32_t end, term, s, ls, i, last = 0;
    int hard;
    for (;;) {
        (void)ed_line(e, e->line, &end, &term, &hard);
        if (!term || hard) break;
        ed_delete(e, end, 2);
    }
    s = ed_line(e, e->line, &end, &term, &hard);
    for (ls = i = s; i < end; i++) {
        uint32_t b;
        if (e->buf[i] == ' ') {
            if (i - ls < ED_MARGIN) { last = i + 1; continue; }
            b = i + 1;
        } else if (i - ls >= ED_MARGIN + 2) b = last ? last : i;
        else continue;
        if (ed_insert(e, b, "\x8D\n", 2)) break;
        end += 2; i += 2; ls = b + 2; last = 0;
    }
    e->col = 0;
}
static void ed_enter(ed_t *e)
{
    uint32_t end;
    if (e->insert) {
        if (ed_insert(e, ed_at(e), "\r\n", 2)) return;
    } else if (e->line + 1 >= ed_lines(e)) {
        (void)ed_span(e, e->line, &end);
        if (ed_insert(e, end, "\r\n", 2)) return;
    }
    e->line++; e->col = 0;
    ed_show(e);
}
static void ed_join(ed_t *e, uint32_t line)  /* remove line's terminator */
{
    uint32_t end, t;
    int hard;
    ed_line(e, line, &end, &t, &hard);
    ed_delete(e, end, t);
}
static void ed_backspace(ed_t *e)
{
    if (e->col) { e->col--; ed_delete(e, ed_at(e), 1); return; }
    if (!e->line) return;
    e->line--;
    e->col = ed_len(e, e->line);
    ed_join(e, e->line);
    ed_fit(e); ed_show(e);
}
static void ed_del(ed_t *e)
{
    if (e->col < ed_len(e, e->line)) ed_delete(e, ed_at(e), 1);
    else if (e->line + 1 < ed_lines(e)) ed_join(e, e->line);
}
static void ed_del_word(ed_t *e)
{
    uint32_t end, s = ed_span(e, e->line, &end), c = e->col, n = end - s;
    if (c >= n) { ed_del(e); return; }
    while (c < n && !ed_space(e, s, c)) c++;
    while (c < n && ed_space(e, s, c)) c++;
    ed_delete(e, s + e->col, c - e->col);
}
static void ed_del_line(ed_t *e)
{
    uint32_t end, t, s;
    int hard;
    s = ed_line(e, e->line, &end, &t, &hard);
    ed_delete(e, s, end - s + t);
    if (e->line >= ed_lines(e)) e->line = ed_lines(e) - 1;
    e->col = 0;
}
static void ed_page(ed_t *e, int down)
{
    uint32_t off = e->line - e->top, nl = ed_lines(e), step = ed_rows(e) - (down ? 5u : 4u);
    if (down) { e->top += step; if (e->top >= nl) e->top = nl - 1; }
    else e->top = e->top > step ? e->top - step : 0;
    e->line = e->top + off;
    if (e->line >= nl) e->line = nl - 1;
    e->col = 0;
}

/* ---- files ---- */

static int ed_save(ed_t *e)
{
    ibase_pal_t *p = e->pal;
    char bak[ED_NAME];
    uint32_t i, dot = 0;
    pal_fd fd;
    if (!e->changed || e->memo) return 0;
    if (e->exists) {
        for (i = 0; e->path[i]; i++) {
            bak[i] = e->path[i];
            if (e->path[i] == '.') dot = i;
            if (e->path[i] == '\\' || e->path[i] == ':' || e->path[i] == '/') dot = 0;
        }
        if (!dot) dot = i;
        bak[dot] = '.'; bak[dot+1] = 'B'; bak[dot+2] = 'A'; bak[dot+3] = 'K'; bak[dot+4] = 0;
        (void)p->remove(p, bak);
        if (p->rename(p, e->path, bak)) return -1;
    }
    fd = p->open(p, e->path, PAL_WR | PAL_CREATE | PAL_TRUNC);
    if (fd < 0) return -1;
    if (p->write(p, fd, e->buf, e->len) != (int32_t)e->len || p->write(p, fd, "\x1A", 1) != 1) {
        p->close(p, fd); return -1;
    }
    return p->close(p, fd) ? -1 : 0;
}
/* Bytes up to 1Ah, at most `room`; *more is set when the file is longer. */
static int32_t ed_read(ibase_pal_t *p, const char *name, char *to, uint32_t room, int *more)
{
    pal_fd fd = p->open(p, name, PAL_RD);
    int32_t n, i;
    char extra;
    if (fd < 0) return -1;
    n = p->read(p, fd, to, room);
    *more = n == (int32_t)room && p->read(p, fd, &extra, 1) == 1 && extra != 0x1A;
    p->close(p, fd);
    if (n < 0) return -1;
    for (i = 0; i < n; i++) if (to[i] == 0x1A) { *more = 0; return i; }
    return n;
}
static void ed_read_in(ed_t *e)
{
    char name[ED_NAME];
    int more;
    int32_t n;
    if (ed_ask(e, "Enter file name: ", name, sizeof name) || !name[0]) return;
    ed_upper(name);
    n = ed_read(e->pal, name, e->buf + e->len, e->cap - e->len, &more);
    if (n < 0) { ed_notice(e, "File does not exist. (press SPACE)"); return; }
    {   /* move the bytes read at the end into place at the cursor */
        uint32_t at = ed_at(e), k, i;
        for (k = 0; k < (uint32_t)n; k++) {
            char ch = e->buf[e->len + k];
            for (i = e->len + k; i > at + k; i--) e->buf[i] = e->buf[i-1];
            e->buf[at + k] = ch;
        }
        e->len += (uint32_t)n;
        if (n) e->changed = 1;
    }
}
static void ed_write_out(ed_t *e)
{
    char name[ED_NAME];
    pal_fd fd;
    if (ed_ask(e, "Enter file name: ", name, sizeof name) || !name[0]) return;
    ed_upper(name);
    fd = e->pal->open(e->pal, name, PAL_WR | PAL_CREATE | PAL_TRUNC);
    if (fd < 0) return;
    (void)e->pal->write(e->pal, fd, e->buf, e->len);
    (void)e->pal->write(e->pal, fd, "\x1A", 1);
    e->pal->close(e->pal, fd);
}

/* ---- the session ---- */

static void ed_leave(xb_interp *ip)
{
    ibase_pal_t *p = xb_interp_pal(ip);
    xb_ctx *x = xb_interp_ctx(ip);
    uint8_t r;
    for (r = 0; r < 25; r++) p->paint(p, r, 0,
        "                                                                                ", 80);
    x->screen_row = 0; x->screen_col = 0; x->screen_cleared = 1;
    p->paint(p, 0, 0, "", 0);
    ibase_status_repaint(ip);
}
/* Find from byte `from`: the cursor moves to the start of the match
 * (cmd-m11 found, refound); a miss waits for the space bar. */
static void ed_find(ed_t *e, uint32_t from)
{
    uint32_t n = rt_strlen(e->find), i, j, line = 0, start = 0;
    if (!n) return;
    for (i = from; i + n <= e->len; i++) {
        for (j = 0; j < n && e->buf[i+j] == e->find[j]; j++) {}
        if (j == n) break;
    }
    if (i + n > e->len) { ed_notice(e, "** Not Found ** (press SPACE)"); return; }
    for (j = 0; j < i; j++) if (e->buf[j] == '\n') { line++; start = j + 1; }
    e->line = line;
    e->col = i - start > 79 ? 79 : i - start;
}
/* The WordStar letters are the cursor keys (cmd-m15): ^S ^D ^E ^X move,
 * ^A ^F go a word, ^G deletes, ^R ^C page. */
static int ed_wordstar(int k)
{
    switch (k) {
    case 19: return K_LEFT;
    case 4: return K_RIGHT;
    case 5: return K_UP;
    case 24: return K_DOWN;
    case 1: return K_HOME;
    case 6: return K_END;
    case 7: return K_DEL;
    case 18: return K_PGUP;
    case 3: return K_PGDN;
    }
    return k;
}
/* Tab stops every four columns (cmd-m15): overtype moves the cursor,
 * insert mode fills with spaces. */
static void ed_tab(ed_t *e)
{
    uint32_t to = (e->col + 4) & ~3u, n = ed_len(e, e->line);
    if (to > 79) to = 79;
    if (!e->insert) { e->col = to > n ? n : to; return; }
    if (to > e->col && !ed_insert(e, ed_at(e), "    ", to - e->col)) e->col = to;
}
static int ed_loop(ed_t *e);
static int ed_session(ed_t *e)
{
    int more = 0;
    int32_t n = ed_read(e->pal, e->path, e->buf, ED_LIMIT, &more);
    e->exists = n >= 0;
    e->len = n > 0 ? (uint32_t)n : 0;
    e->menu = 1;
    if (more || e->len > ED_WARN) {
        const char *m = "File too large, some data may be lost.";
        uint32_t i;
        for (i = 0; m[i]; i++) e->row0[i] = m[i];
        e->row0[i] = 0;
    }
    if (e->exists) {
        char d = (char)e->pal->curdrive(e->pal);
        uint32_t i = rt_strlen(e->shown);
        for (; i + 1; i--) e->shown[i + 2] = e->shown[i];
        e->shown[0] = d; e->shown[1] = ':';
    }
    return ed_loop(e);
}
static int ed_loop(ed_t *e)
{
    int k;
    ed_draw(e);
    for (;;) {
        int menu = e->menu, ins = e->insert;
        ed_cursor(e);
        k = ed_key(e);
        if (k < 0) return -1;
        k = ed_wordstar(k);
        if (k == 11) {                    /* ^K and its letter */
            int c = ed_key(e);
            if (c >= 'a' && c <= 'z') c -= 32;
            if (c >= 1 && c <= 26) c += 64;
            if (c == 'R') ed_read_in(e);
            else if (c == 'W') ed_write_out(e);
            else if (c == 'F') {
                char what[ED_NAME];
                if (!ed_ask(e, "Find? ", what, sizeof what) && what[0]) {
                    rt_memcpy(e->find, what, rt_strlen(what) + 1);
                    ed_find(e, ed_at(e));
                }
            } else if (c == 'L') ed_find(e, ed_at(e) + 1);
            else if (c == 'B') ed_reflow(e);
            ed_title(e);
            ed_show(e);
            ed_text(e);
        } else if (k == 23 || k == K_CEND || k == K_CPGUP) {
            /* Ctrl-PgUp leaves as ^W does (cmd-m10: unchanged, nothing written). */
            if (ed_save(e)) continue;
            e->saved = 1;
            return 0;
        } else if (k == 27) {
            char a;
            if (!e->changed) return 0;
            ed_paint(e, 0, "Abort editing? (Y/N)", 20);
            e->pal->paint(e->pal, 0, 21, "", 0);
            do { k = ed_key(e); a = (char)(k & 0xDF); } while (k >= 0 && a != 'Y' && a != 'N');
            if (a == 'Y') return 0;
            ed_title(e);
            continue;
        } else switch (k) {
        case K_UP: if (e->line) { e->line--; ed_fit(e); } break;
        case K_DOWN: if (e->line + 1 < ed_lines(e)) { e->line++; ed_fit(e); } break;
        case K_LEFT:
            if (e->col) e->col--;
            else if (e->line) { e->line--; e->col = 79; ed_fit(e); }
            break;
        case K_RIGHT:
            if (e->col < ed_len(e, e->line) && e->col < 79) e->col++;
            else if (e->col >= ed_len(e, e->line) && e->line + 1 < ed_lines(e)) { e->line++; e->col = 0; }
            break;
        case K_CLEFT: e->col = 0; break;
        case K_CRIGHT: e->col = ed_len(e, e->line); ed_fit(e); break;
        case 9: ed_tab(e); break;
        case K_HOME: ed_word_left(e); break;
        case K_END: ed_word_right(e); break;
        case K_PGDN: ed_page(e, 1); break;
        case K_PGUP: ed_page(e, 0); break;
        case K_INS: case 22: e->insert = !e->insert; break;
        case K_F1:
            e->menu = !e->menu;
            if (!e->menu) e->top = e->line;
            break;
        case K_DEL: ed_del(e); break;
        case 8: ed_backspace(e); break;
        case 13: ed_enter(e); break;
        case 20: ed_del_word(e); break;
        case 25: ed_del_line(e); break;
        case 14: { uint32_t at = ed_at(e); (void)ed_insert(e, at, "\r\n", 2); } break;
        default:
            if (k >= 32 && k < 256 && k != 127) ed_type(e, (char)k);
            else continue;
        }
        /* "File too large" stays on row 0 while editing (cmd-m10, cmd-m13b typed). */
        ed_show(e);
        if (menu != e->menu) ed_draw(e);
        else {
            if (ins != e->insert) ed_title(e);
            ed_text(e);
        }
    }
}
/* The file name: MODIFY COMMAND adds .PRG when none is given. Returns 0. */
static int ed_name(ed_t *e, const char *arg, int command)
{
    uint32_t n = 0, dot = 0, i;
    while (*arg == ' ') arg++;
    while (arg[n] && arg[n] != ' ' && n + 5 < ED_NAME) {
        char ch = arg[n];
        if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
        if (ch == '.') dot = 1;
        if (ch == '\\' || ch == ':') dot = 0;
        e->path[n] = e->shown[n] = ch;
        n++;
    }
    e->path[n] = e->shown[n] = 0;
    if (!n) return -1;
    if (command && !dot) {
        for (i = 0; i < 4; i++) { e->path[n+i] = ".PRG"[i]; e->shown[n+i] = ".prg"[i]; }
        e->path[n+4] = e->shown[n+4] = 0;
    }
    return 0;
}
static int ed_run(xb_interp *ip, const char *args, int command, int *ec)
{
    ibase_pal_t *p = xb_interp_pal(ip);
    ed_t *e;
    char typed[ED_NAME];
    int rc;
    if (!p->paint || !p->conin_char) { *ec = 16; return -INTERP_ERR_EVAL; }
    e = (ed_t *)p->acquire(p, sizeof *e + ED_LIMIT + 1);
    if (!e) { *ec = 43; return -INTERP_ERR_EVAL; }
    rt_memset(e, 0, sizeof *e);
    e->ip = ip; e->pal = p; e->buf = (char *)(e + 1); e->cap = ED_LIMIT;
    if (ed_name(e, args, command)) {
        /* No name: ask on the console, as genuine III+ does (m09). */
        uint32_t n = 0;
        int k;
        p->conout(p, "\r\nEnter file name: ", 19);
        for (;;) {
            k = ed_key(e);
            if (k < 0 || k == 27) { n = 0; break; }
            if (k == 13) break;
            if (k == 8) { if (n) { n--; p->conout(p, "\b \b", 3); } continue; }
            if (k >= 32 && k < 127 && n + 6 < ED_NAME) { typed[n++] = (char)k; p->conout(p, typed + n - 1, 1); }
        }
        typed[n] = 0;
        if (!n || ed_name(e, typed, command)) {
            p->release(p, e); ed_leave(ip); *ec = 0; return CMD_OK;
        }
    }
    rc = ed_session(e);
    p->release(p, e);
    ed_leave(ip);
    *ec = 0;
    return rc < 0 ? -INTERP_ERR_EVAL : CMD_OK;
}
static int editor_hook(void *user, xb_interp *ip, const char *verb, const char *args, int *ec)
{
    int n, which;
    (void)user;
    if (!rt_kw_match(verb, "MODIFY")) return CMD_UNKNOWN;
    while (*args == ' ') args++;
    which = rt_kw_word(args, "COMMAND\0FILE\0", &n);
    if (which < 0) return CMD_UNKNOWN;
    if (args[n] && args[n] != ' ') return CMD_UNKNOWN;
    *ec = 0;
    return ed_run(ip, args + n, which == 0, ec);
}
/* The same editor on a text in memory, for the memo field (genuine III+
 * forms-edit-memo k2/k3: "Edit: " and the field name, the MODIFY COMMAND panel).
 * The caller repaints its own screen afterwards. */
int ibase_text_edit(xb_interp *ip, const char *title, char *buf,
                    uint32_t *len, uint32_t cap, int *ec)
{
    ibase_pal_t *p = xb_interp_pal(ip);
    ed_t *e;
    uint32_t i, n = *len < cap ? *len : cap;
    int rc;
    *ec = 0;
    if (!p->paint || !p->conin_char || !p->acquire) return -INTERP_ERR_EVAL;
    e = (ed_t *)p->acquire(p, sizeof *e + cap + 1);
    if (!e) return -INTERP_ERR_NOMEM;
    rt_memset(e, 0, sizeof *e);
    e->ip = ip; e->pal = p; e->buf = (char *)(e + 1); e->cap = cap;
    e->memo = 1; e->exists = 1; e->menu = 1;
    for (i = 0; title[i] && i + 1 < ED_NAME; i++) e->shown[i] = title[i];
    rt_memcpy(e->buf, buf, n);
    e->len = n;
    rc = ed_loop(e);
    if (rc == 0 && e->saved && e->changed) {
        rt_memcpy(buf, e->buf, e->len);
        *len = e->len;
        *ec = 1;
    }
    p->release(p, e);
    return rc < 0 ? -INTERP_ERR_EVAL : INTERP_OK;
}
int editor_register(xb_interp *ip);
int editor_register(xb_interp *ip)
{
    return xb_interp_add_cmd_hook(ip, editor_hook, (void *)0);
}
