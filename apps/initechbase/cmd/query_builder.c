/* cmd/query_builder.c -- CREATE QUERY and MODIFY QUERY, the query designer
 * (GOLDEN-MASTER item 5).
 *
 * Every screen, text, key and file byte is from genuine dBASE III PLUS 1.1 on
 * DOS 3.30 (tests/xbase_prog_diff/screen-mint/forms-qd01 to qd51, replayed
 * whole by test_ibase_forms_replay); "qd08" below is the case of that number.
 * The drawing and the line editor are the label and report designers'
 * (ibase/designer.h).
 */
#include <stdint.h>

#include "ibase/designer.h"
#include "ibase/interp.h"
#include "ibase/nav.h"
#include "ibase/ovl.h"
#include "ibase/query_file.h"
#include "ibase/rt.h"

#define T IBASE_OVL_TEXT(generate)
#define D IBASE_OVL_DATA(generate)
#define G ibase_ds

enum { QD_FILTER, QD_NEST, QD_DISPLAY, QD_EXIT };
enum { F_FIELD, F_OP, F_EXPR, F_CONNECT, F_LINE };
enum { K_ENTER = 13, K_CTRL_N = 14, K_CTRL_U = 21, K_ESC = 27, K_F1 = 0x13B, K_F10 = 0x144, K_UP = 0x148,
       K_PGUP = 0x149, K_LEFT = 0x14B, K_RIGHT = 0x14D, K_DOWN = 0x150, K_PGDN = 0x151, K_INS = 0x152 };
#define QD_FIELDS 18                    /* lines in a page of the field list */
#define NO_OP UINT16_MAX                /* no comparison chosen yet */

typedef struct {
    ibase_query_file file;              /* count is brought up to date by qd_count */
    wa_env *env;
    int area, row;                      /* the condition being worked on */
    int nest[4];                        /* the line numbers entered last */
    int at, all;                        /* the field list's number and count */
    int abandon;                        /* Exit opens on Abandon (qd39) */
    int rec;                            /* the bar keeps the preview's record (qd24) */
} qd_state;
static qd_state *qd_p;                  /* on the stack of one command */
#define Q (*qd_p)

static D const char qd_text[][80] = {
    "Select a field name for the filter condition.",
    "Select a comparison operator for the filter condition.",
    "Enter an expression or constant for the filter condition.",
    "Select a logical connector for the filter condition.",
    "Enter the line number of the query form to edit next.",
    "Enter the line number of the query form to start nesting.",
    "Enter the line number of the query form to stop nesting.",
    "Enter the line number of the query form to remove left parenthesis.",
    "Enter the line number of the query form to remove right parenthesis.",
    "Display records in the database that meet the query condition.",
    "Select - \x11\xC4\xD9.  Leave prompt pad - \x1B\x1A.",
    "Next/Previous record - PgDn/PgUp.  Toggle query form - F1.  Leave option - \x1B\x1A.",
    "Enter a field name or an expression.  F10 for a field menu.  Finish with \x11\xC4\xD9.",
    "This field must contain a valid dBASE expression.  Press any key to continue.",
    "This field must contain a valid numeric expression.  Press any key to continue.",
    "This field must contain a valid date expression. Press any key to continue.",
    "The query table is full.  Press any key to continue.",
    "No records pass through filter.",
    "Empty database file.",
    "Cannot display using an invalid filter.  Leave Display option.",
    "Leave prompt pad - \x1B\x1A.",
    "Press any key to resume query.",
    "Cannot save an invalid filter.  Press any key to continue.",
    "RANGE is 1 to 7 (press SPACE)" };
enum { X_FILTER, X_NEST = 5, X_DISPLAY = 9, X_PAD, X_PREVIEW, X_EXPR, X_BAD, X_BADNUM, X_BADDATE, X_FULL, X_NONE,
       X_EMPTY, X_NOSHOW, X_LEAVE, X_RESUME, X_NOSAVE, X_RANGE };

static D const char qd_item[5][20] = { "Field Name", "Operator", "Constant/Expression", "Connect", "Line Number" };
static D const uint8_t qd_row[5] = { 2, 3, 4, 5, 7 };
static D const char qd_nest[6][11] = { " Add", "   Start:", "   End:  ", " Remove", "   Start:", "   End:  " };
/* The comparisons of a character, of a numeric or date and of a logical field:
 * the list's lines, whose text from the fifth cell on is the table's (qd07). */
static D const char qd_op[22][28] = {
    " =  Matches", " <> Does not match", "    Begins with", "    Does not begin with", "    Ends with",
    "    Does not end with", " $  Contains", "    Does not contain", "    Is contained in",
    "    Is not contained in", " >  Comes after", " >= Comes after or matches", " <  Comes before",
    " <= Comes before or matches",
    " =  Equals", " >  More than", " >= More than or equal", " <  Less than", " <= Less than or equal",
    " <> Not equal to",
    " Is True", " Is False" };
static D const char qd_with[5][25] = {
    " No combination", " Combine with .AND.", " Combine with .OR.", " Combine with .AND..NOT.",
    " Combine with .OR..NOT." };
static D const char qd_connect[5][12] = { "", " .AND.", " .OR.", " .AND..NOT.", " .OR..NOT." };

/* A message in 0F, or 07 on line 24, and the cursor after it. */
static T void qd_say(int r, int text)
{
    const char *s = qd_text[text];
    lg_center(r, r == 23 ? 0x0F : 7, s);
    lg_cursor(r, (80 - lg_len(s)) / 2 + lg_len(s));
}
static T void qd_copy(char *cell, const char *s, int n)
{
    int i;
    for (i = 0; s[i] && i < n; i++) cell[i] = s[i];
}
static T int qd_type(const ibase_query_line *line)
{
    xb_val v;
    int old = wa_bypass_fields(Q.env, 1), t = XB_U;
    if (line->field[0] && !wa_resolve(Q.env, line->field, (uint16_t)lg_len(line->field), &v)) t = v.t;
    wa_bypass_fields(Q.env, old);
    return t;
}
/* The first line in qd_op of a type's comparisons, and how many in *n. */
static T int qd_ops(int type, int *n)
{
    *n = type == XB_C ? 14 : type == XB_L ? 2 : type == XB_N || type == XB_D ? 6 : 0;
    return type == XB_C ? 0 : type == XB_L ? 20 : 14;
}
/* What the menu and the table show of a condition's comparison. */
static T const char *qd_opname(const ibase_query_line *line)
{
    int type = qd_type(line), n, at = qd_ops(type, &n);
    if (!line->field[0] || line->op >= n) return "";
    return type == XB_L ? "Is" : qd_op[at + line->op] + 4;
}

/* The conditions, rows 10 to 20 (qd01, qd04, qd33). */
static T void qd_table(void)
{
    static D const uint8_t bar[6] = { 0, 7, 20, 43, 65, 78 };
    static D const char joint[3][7] = { "\xDA\xC2\xC2\xC2\xC2\xBF", "\xC3\xC5\xC5\xC5\xC5\xB4", "\xC0\xC1\xC1\xC1\xC1\xD9" };
    char b[80];
    int i, j;
    for (i = 0; i < 3; i++) {
        rt_memset(b, 0xC4, 79);
        for (j = 0; j < 6; j++) b[bar[j]] = joint[i][j];
        lg_put(i == 2 ? 20 : 10 + 2 * i, 0, 7, b, 79);
    }
    for (i = -1; i < IBASE_QUERY_LINES; i++) {
        const ibase_query_line *l = &Q.file.line[i < 0 ? 0 : i];
        rt_memset(b, ' ', 79);
        for (j = 0; j < 6; j++) b[bar[j]] = (char)0xB3;
        if (i < 0) {
            qd_copy(b + 2, "Line", 4); qd_copy(b + 9, "Field", 5); qd_copy(b + 22, "Operator", 8);
            qd_copy(b + 45, "Constant/Expression", 19); qd_copy(b + 67, "Connect", 7);
        } else {
            b[2] = (char)('1' + i);
            qd_copy(b + 9, l->field, 11);
            qd_copy(b + 22, qd_opname(l), 21);
            qd_copy(b + 45, l->expression, 20);
            qd_copy(b + 67, qd_connect[l->connect], 11);
            for (j = 0; j < l->opens; j++) b[7 - j] = '(';
            for (j = 0; j < l->closes; j++) b[65 + j] = ')';
        }
        lg_put(i < 0 ? 11 : 13 + i, 0, 7, b, 79);
    }
}

/* Without a field, only the field and the line number can be chosen (qd01). */
static T int qd_can(int item) { return item == F_FIELD || item == F_LINE || Q.file.line[Q.row].field[0]; }
/* The next choice from item i on, going round. */
static T int qd_next(int i, int step)
{
    do i = (i + step + 5) % 5; while (!qd_can(i));
    return i;
}
static T void qd_row_text(char b[45], int i)
{
    const ibase_query_line *l = &Q.file.line[Q.row];
    rt_memset(b, ' ', 45);
    qd_copy(b + 1, qd_item[i], 19);
    if (i == F_LINE) b[21] = (char)('1' + Q.row);
    else qd_copy(b + 21, i == F_FIELD ? l->field : i == F_OP ? qd_opname(l) : i == F_EXPR ? l->expression :
                 qd_connect[l->connect], 24);
}
static T void qd_clear(void) { int r; for (r = 1; r < 10; r++) lg_fill(r, 0, 7, ' ', 80); }
/* The whole page: the open menu, the table and the lines at the bottom. */
static T void qd_menu(void)
{
    char b[45];
    int i, sel = G.sel[G.menu], k = sel + 1, n = G.menu == QD_NEST ? 4 : 2;
    lg_bar();
    qd_clear();
    qd_table();
    lg_center(23, 0x0F, lg_text[T_NAV]);
    if (G.menu == QD_FILTER) {
        lg_box(1, 0, 8, 46);
        lg_fill(6, 1, 7, 0xC4, 45);
        for (i = k = n = 0; i < 5; i++) {
            qd_row_text(b, i);
            if (qd_can(i)) { n++; if (i <= sel) k++; }
            lg_put(qd_row[i], 1, i == sel ? 0x78 : 0x0F, b, qd_can(i) ? 45 : 1);
            if (!qd_can(i)) lg_put(qd_row[i], 2, 7, b + 1, 44);
        }
        lg_center(24, 7, qd_text[X_FILTER + sel]);
    } else if (G.menu == QD_NEST) {
        lg_box(1, 19, 8, 33);
        for (i = 0; i < 6; i++) {
            int item = i - (i > 2) - 1;
            rt_memset(b, ' ', 13);
            qd_copy(b, qd_nest[i], 10);
            if (i % 3) b[9] = (char)('0' + Q.nest[item]);
            lg_put(2 + i, 20, i % 3 && item == sel ? 0x78 : 0x0F, b, i % 3 ? 13 : 1);
            if (i % 3 == 0) lg_put(2 + i, 21, 7, b + 1, 12);
        }
        lg_center(24, 7, qd_text[X_NEST + sel]);
    } else if (G.menu == QD_EXIT) {
        lg_box(1, 60, 4, 71);
        lg_put(2, 61, sel ? 0x0F : 0x78, " Save     ", 10);
        lg_put(3, 61, sel ? 0x78 : 0x0F, " Abandon  ", 10);
        lg_center(24, 7, lg_text[sel ? T_ABANDON : T_SAVE]);
    }
    if (!Q.rec) lg_status(k, n);
    if (G.menu == QD_DISPLAY) {
        if (!Q.rec) lg_fill(22, 46, 0x70, ' ', 19);
        lg_center(24, 7, qd_text[X_DISPLAY]);
        qd_say(23, X_PAD);
    } else if (G.menu == QD_FILTER) lg_cursor(qd_row[sel], 1);
    else lg_cursor(G.menu == QD_NEST ? 3 + sel + (sel > 1) : 2 + sel, G.menu == QD_NEST ? 20 : 61);
}

/* The view's or the file's next field after *area and *field. */
static T const dbf_field_t *qd_field(int index, int *area, int *count)
{
    int field = -1, n = 0;
    *area = Q.area;
    while (wa_next_field(Q.env, area, &field)) if (n++ == index) return dbf_field(wa_table(Q.env, *area), field);
    if (count) *count = n;
    return 0;
}
/* The field list (qd03, qd05, qd06, qd36). Memo fields are shown but cannot
 * be chosen. A view's field is named with its file's alias. 1 and the name. */
static T int qd_fields(char name[IBASE_QUERY_NAME])
{
    int n, m, sel = 0, top = 0, area, i, k = 0, at, all;
    const dbf_field_t *f;
    (void)qd_field(-1, &area, &n);
    m = n < QD_FIELDS ? n : QD_FIELDS;
    lg_center(23, 0x0F, lg_text[T_NAV]);
    for (i = all = 0; i < n; i++) if (qd_field(i, &area, 0)->type != 'M') { if (!all++) sel = i; }
    if (!all) return 0;
    for (;;) {
        (void)gen_step(0, &sel, &top, n, QD_FIELDS);
        for (i = at = 0; i <= sel; i++) if (qd_field(i, &area, 0)->type != 'M') at++;
        f = qd_field(sel, &area, 0);
        gen_field_box(10, 0, area, f);
        lg_box(1, 51, 2 + m, 65);
        for (i = 0; i < m; i++) {
            char b[13];
            int a;
            f = qd_field(top + i, &a, 0);
            rt_memset(b, ' ', 13);
            qd_copy(b + 1, f->name, 11);
            lg_put(2 + i, 52, top + i == sel ? 0x78 : 0x0F, b, 13);
            if (f->type == 'M') lg_put(2 + i, 53, 7, b + 1, 12);
        }
        lg_status(Q.at = at, Q.all = all);
        lg_cursor(2 + sel - top, 52);
        k = lg_key();
        if (k == K_ENTER) break;
        if (k < 0 || k == K_ESC || k == K_LEFT || k == K_RIGHT) return 0;
        i = k == K_UP || k == K_PGDN ? n - 1 : 1;
        if (!gen_step(k, &sel, &top, n, QD_FIELDS)) continue;
        while (qd_field(sel, &area, 0)->type == 'M') sel = (sel + i) % n;
    }
    f = qd_field(sel, &area, 0);
    i = 0;
    if (wa_fields_enabled(Q.env)) {
        const char *a = wa_alias(Q.env, area);
        i = lg_len(a);
        rt_memcpy(name, a, (uint32_t)i);
        name[i++] = '-'; name[i++] = '>';
    }
    rt_memcpy(name + i, f->name, (uint32_t)lg_len(f->name) + 1u);
    return 1;
}
/* A list of n lines of w cells in a box at row r (qd03, qd07): the one
 * chosen, or -1. */
static T int qd_list(const char *line, int w, int n, int r, int c1)
{
    int i, k, sel = 0, top = 0;
    char b[28];
    for (;;) {
        lg_box(r, 47, r + n + 1, c1);
        for (i = 0; i < n; i++) {
            rt_memset(b, ' ', 28);
            qd_copy(b, line + i * w, w);
            lg_put(r + 1 + i, 48, i == sel ? 0x78 : 0x0F, b, c1 - 48);
        }
        lg_status(sel + 1, n);
        lg_cursor(r + 1 + sel, 48);
        k = lg_key();
        if (k == K_ENTER) return sel;
        if (k < 0 || k == K_ESC || k == K_LEFT || k == K_RIGHT) return -1;
        (void)gen_step(k, &sel, &top, n, n);
    }
}
/* A line number entered in the three cells after the marker (qd09, qd10,
 * qd51): 1 to 7, or 0 when it is left as it was. Digits overwrite the cells;
 * Up and Down count on from the number there; any other key ends it. */
static T int qd_number(int row, int col, int v)
{
    char b[3];
    int new = 0, k, i, set = 1, pos = 0, was = v;
    lg_center(23, 0x0F, lg_text[T_INT]);
    for (;;) {
        if (set) {
            b[0] = v > 99 ? (char)('0' + v / 100) : ' ';
            b[1] = v > 9 ? (char)('0' + v / 10 % 10) : ' ';
            b[2] = (char)('0' + v % 10);
            pos = 0;
        }
        lg_put(row, col, 0x70, "\x10", 1);
        lg_put(row, col + 1, 0x70, b, 3);
        if (new && set && (v < 1 || v > 7)) {
            lg_center(24, 7, qd_text[X_RANGE]);
            lg_cursor(row, col + 4);
            while ((k = lg_key()) >= 0 && k != ' ') ;
            lg_fill(24, 0, 7, ' ', 80);
        }
        lg_cursor(row, col + 1 + pos);
        k = lg_key();
        if (k < 0 || k == K_ESC) return 0;
        set = 0;
        if (k >= '0' && k <= '9') { b[pos] = (char)k; new = 1; if (pos < 2) pos++; continue; }
        if (k == K_LEFT || k == K_RIGHT) {
            if (k == K_LEFT && pos) pos--;
            if (k == K_RIGHT && pos < 2) pos++;
            continue;
        }
        if (k == K_INS) { lg_insert(); continue; }
        if (k != K_ENTER && k < 0x100) continue;
        for (v = i = 0; i < 3 && b[i] == ' '; i++) ;
        for (; i < 3 && b[i] >= '0' && b[i] <= '9'; i++) v = v * 10 + b[i] - '0';
        set = 1;
        if (k == K_UP || k == K_DOWN) {
            new = 1;
            v += k == K_UP ? 1 : -1;
            if (v < 1) v = 7;
            if (v > 7) v = 1;
        } else if (!new || (v >= 1 && v <= 7)) return v == was && !v ? 0 : v;
    }
}
/* The constant or expression (qd08, qd14, qd34, qd45): Enter, Up, Down and the
 * other keys that leave the line take it when its type is the field's; Esc
 * keeps the one before. F10 puts a field's name after it. */
static T void qd_expression(ibase_query_line *line, int type)
{
    char b[IBASE_QUERY_EXPRESSION + 1], name[IBASE_QUERY_NAME];
    int pos, off = 0, k, i, ec;
    xb_val v;
    rt_memcpy(b, line->expression, (uint32_t)lg_len(line->expression) + 1u);
    pos = lg_len(b);
    for (;;) {
        qd_say(23, X_EXPR);
        k = gen_edit(b, IBASE_QUERY_EXPRESSION, 4, 22, 23, &pos, &off, 2);
        if (k < 0 || k == K_ESC) return;
        if (k == K_F10) {
            i = qd_fields(name);
            pos = lg_len(b);
            if (i) for (i = 0; name[i] && pos < IBASE_QUERY_EXPRESSION; i++) { b[pos++] = name[i]; b[pos] = 0; }
            rt_memcpy(line->expression, b, (uint32_t)lg_len(b) + 1u);
            i = Q.at;
            k = Q.all;
            qd_menu();
            lg_status(i, k);            /* the bar keeps the field's number (qd08) */
            continue;
        }
        if (!b[0] || (type == XB_D && ibase_query_date(b))) break;
        i = xb_interp_eval(G.ip, b, &v, &ec);
        if (!i && (int)v.t == type) break;
        qd_say(23, type == XB_D ? X_BADDATE : type == XB_N && !i ? X_BADNUM : X_BAD);
        if (lg_key() < 0) return;
    }
    rt_memcpy(line->expression, b, (uint32_t)lg_len(b) + 1u);
}
/* The marker of the item being worked on. */
static T void qd_mark(int item)
{
    lg_put(qd_row[item], 21, 0x70, "\x10", 1);
}
/* Enter on an item of Set Filter; the bar then goes on to the next. */
static T void qd_choose(void)
{
    ibase_query_line *line = &Q.file.line[Q.row];
    int item = G.sel[QD_FILTER], type = qd_type(line), n, at, i;
    char name[IBASE_QUERY_NAME];
    qd_mark(item);
    if (item == F_FIELD) {
        if (qd_fields(name) && rt_strncmp(line->field, name, sizeof name)) {
            rt_memcpy(line->field, name, (uint32_t)lg_len(name) + 1u);
            line->op = NO_OP;
            line->expression[0] = 0;
        }
    } else if (item == F_OP) {
        at = qd_ops(type, &n);
        i = n ? qd_list(qd_op[at], sizeof qd_op[0], n, 1, type == XB_C ? 76 : 71) : -1;
        if (i >= 0) {
            line->op = (uint16_t)i;
            if (type == XB_L) rt_memcpy(line->expression, i ? "False" : "True", 6);
        }
    } else if (item == F_EXPR) {
        if (type != XB_L) qd_expression(line, type);
    } else if (item == F_CONNECT) {
        i = qd_list(qd_with[0], sizeof qd_with[0], 5, 2, 73);
        if (i >= 0) line->connect = (uint8_t)i;
        if (i > 0) {                    /* the line it combines with (qd13, qd21) */
            Q.row = (Q.row + 1) % IBASE_QUERY_LINES;
            G.sel[QD_FILTER] = F_FIELD;
            return;
        }
    } else if ((i = qd_number(7, 21, Q.row + 1)) != 0) Q.row = i - 1;
    G.sel[QD_FILTER] = qd_next(item, 1);
}
/* Nest: a line takes three parentheses a side, and the table no more closing
 * ones than opening ones; more are passed over (qd33, qd44, qd47). */
static T void qd_nesting(void)
{
    int item = G.sel[QD_NEST], row = 3 + item + (item > 1), v = qd_number(row, 28, Q.nest[item]), i, balance = 0;
    uint8_t *n;
    if (!v) return;
    Q.nest[item] = v;
    for (i = 0; i < IBASE_QUERY_LINES; i++) balance += Q.file.line[i].opens - Q.file.line[i].closes;
    n = item & 1 ? &Q.file.line[v - 1].closes : &Q.file.line[v - 1].opens;
    if (item > 1) { if (*n) --*n; }
    else if (*n < 3 && (item == 0 || balance > 0)) ++*n;
}
/* ^N puts a blank line before this one, ^U takes this one out (qd10, qd27). */
static T void qd_shift(int insert)
{
    ibase_query_line *l = Q.file.line;
    int i, last = IBASE_QUERY_LINES - 1;
    if (insert) {
        if (l[last].field[0]) { qd_say(23, X_FULL); (void)lg_key(); return; }
        for (i = last; i > Q.row; i--) l[i] = l[i - 1];
    } else for (i = Q.row; i < last; i++) l[i] = l[i + 1];
    rt_memset(&l[insert ? Q.row : last], 0, sizeof *l);
    G.sel[QD_FILTER] = F_FIELD;
}

/* How many lines are filled in. The conditions that count end at the first
 * without a connection (qd48). */
static T void qd_count(void)
{
    int i;
    for (i = Q.file.count = 0; i < IBASE_QUERY_LINES; i++) if (Q.file.line[i].field[0]) Q.file.count++;
}
static T void qd_blank(int r0, int r1) { for (; r0 <= r1; r0++) lg_fill(r0, 0, 7, ' ', 80); }
/* One field of the record at row r (qd11, qd32, qd49); the column after it. */
static T int qd_value(int r, const dbf_field_t *f, int area)
{
    xb_ctx *x = xb_interp_ctx(G.ip);
    char b[72], name[IBASE_QUERY_NAME];
    const char *a = wa_alias(Q.env, area);
    int n = lg_len(a), w = f->type == 'M' ? 4 : f->field_len, old;
    xb_val v;
    if (w > 69) w = 69;
    rt_memcpy(name, a, (uint32_t)n);
    name[n++] = '-'; name[n++] = '>';
    rt_memcpy(name + n, f->name, (uint32_t)lg_len(f->name) + 1u);
    rt_memset(b, ' ', sizeof b);
    old = wa_bypass_fields(Q.env, 1);
    if (f->type == 'M') rt_memcpy(b, "memo", 4);
    else if (!wa_resolve(Q.env, name, (uint16_t)lg_len(name), &v)) {
        if (v.t == XB_C) rt_memcpy(b, v.u.c.p, v.u.c.len < (uint32_t)w ? v.u.c.len : (uint32_t)w);
        else if (v.t == XB_N) dec_format_display(v.u.n, w, f->dec_count, b);
        else if (v.t == XB_L) b[0] = v.u.l ? 'T' : 'F';
        else if (v.t == XB_D) w = (int)rt_date_format(v.u.d, x->set_date_fmt, x->set_century, b, 0);
    }
    wa_bypass_fields(Q.env, old);
    lg_put(r, 0, 7, f->name, lg_len(f->name));
    lg_put(r, 11, 0x70, b, w);
    return 11 + w > 79 ? 79 : 11 + w;
}
static T int qd_digits(char *b, uint32_t v)
{
    char t[10];
    int n = 0, i;
    do t[n++] = (char)('0' + v % 10); while ((v /= 10) != 0);
    for (i = 0; i < n; i++) b[i] = t[n - 1 - i];
    return n;
}
static T void qd_record(int first, int page, int *row, int *col)
{
    const dbf_field_t *f;
    char b[19];
    int i, area, r = 1, c = 0;
    qd_blank(1, page > 8 ? 20 : 9);
    lg_fill(21, 0, 7, ' ', 80);
    if (page == 8) qd_table();
    for (i = 0; i < page && (f = qd_field(first + i, &area, 0)) != 0; i++) c = qd_value(r = 2 + i, f, area);
    rt_memset(b, ' ', 19);
    rt_memcpy(b, "Rec: ", 5);
    i = 5 + qd_digits(b + 5, wa_recno(Q.env, Q.area));
    b[i++] = '/';
    (void)qd_digits(b + i, wa_nrec(Q.env, Q.area));
    lg_put(22, 46, 0x70, b, 19);
    lg_center(23, 0x0F, qd_text[X_PREVIEW]);
    lg_cursor(*row = r, *col = c);
}
/* The menu a letter names (qd12, and in a preview qd18), or -1. */
static T int qd_letter(int k)
{
    int i;
    if (k >= 'a' && k <= 'z') k -= 32;
    for (i = 0; i < 4; i++) if ("SNDE"[i] == k) return i;
    return -1;
}
/* The records that meet the conditions, one at a time (qd11, qd24, qd26,
 * qd32): the key that ended it, or 0 with a message in its place. The records
 * and the filter are then as they were. */
static T int qd_preview(void)
{
    char filter[IBASE_QUERY_FILTER], former[IBASE_QUERY_FILTER];
    uint32_t pos[WA_NAREAS];
    int eof[WA_NAREAS], bof[WA_NAREAS], first = 0, ec = 0, k = 0, page = 8, a, pass, fields;
    wa_env *env = Q.env;
    int area = Q.area;
    (void)qd_field(-1, &a, &fields);
    rt_memcpy(former, wa_filter_text(env, area), rt_strlen(wa_filter_text(env, area)) + 1);
    qd_count();
    if (ibase_query_filter(G.ip, &Q.file, filter) || wa_set_filter(G.ip, area, filter, &ec)) {
        qd_say(23, X_NOSHOW);
        qd_say(24, X_LEAVE);
        return 0;
    }
    for (a = 1; a <= WA_NAREAS; ++a) {
        pos[a - 1] = wa_recno(env, a);
        eof[a - 1] = wa_eof(env, a);
        bof[a - 1] = wa_bof(env, a);
    }
    if (wa_nav_go_top(env, area) || wa_eof(env, area)) qd_say(23, wa_nrec(env, area) ? X_NONE : X_EMPTY);
    else for (;;) {
        uint32_t here = wa_recno(env, area);
        int r, c;
        qd_record(first, page, &r, &c);
    key:
        do k = lg_key(); while (k >= 0 && k != K_PGDN && k != K_PGUP && k != K_F1 && k != K_LEFT && k != K_RIGHT &&
                                k != K_ENTER && k != K_ESC && qd_letter(k) < 0);
        if (k == K_F1) { page = page == 8 ? 20 : 8; continue; }
        if (k == K_PGDN && first + page < fields) { first += page; continue; }
        if (k != K_PGDN && k != K_PGUP) break;
        if (wa_nav_skip(env, area, k == K_PGDN ? 1 : -1) || wa_eof(env, area) || wa_bof(env, area))
        {
            (void)wa_nav_goto(env, area, here);
            /* No record before it: PgUp on its later fields clears them (qd35). */
            if (k == K_PGUP && first) { qd_blank(1, page > 8 ? 20 : 9); lg_cursor(r, c); goto key; }
        } else first = 0;
    }
    wa_restore_filter(env, area, former);
    /* Parents before their descendants, so that a relation does not move a
     * child already back in its place. The relations have no cycle. */
    for (pass = 0; pass < WA_NAREAS; ++pass)
        for (a = 1; a <= WA_NAREAS; ++a)
            if (pos[a - 1] && pos[a - 1] <= wa_nrec(env, a) && wa_recno(env, a) != pos[a - 1])
                (void)wa_nav_goto(env, a, pos[a - 1]);
    for (a = 1; a <= WA_NAREAS; ++a) {
        wa_nav_set_eof(env, a, eof[a - 1]);
        wa_nav_set_bof(env, a, bof[a - 1]);
    }
    return k;
}
/* Save: the file, and its filter on the file in use. 1 saved, 0 refused with
 * the message shown (qd20), -1 with *ec. */
static T int qd_save(int *ec)
{
    char filter[IBASE_QUERY_FILTER], former[IBASE_QUERY_FILTER];
    const char *active = wa_filter_text(Q.env, Q.area);
    int bad;
    rt_memcpy(former, active, rt_strlen(active) + 1);
    qd_count();
    bad = ibase_query_filter(G.ip, &Q.file, filter);
    if (!bad && wa_set_filter(G.ip, Q.area, filter, ec)) {
        if (*ec == 43) return -1;
        *ec = 0;
        bad = 1;
    }
    if (bad) {
        lg_center(24, 7, qd_text[X_NOSAVE]);
        qd_say(23, X_RESUME);
        return lg_key() < 0 ? 1 : 0;
    }
    *ec = ibase_query_write(G.ip, G.path, &Q.file);
    if (*ec) { (void)wa_restore_filter(Q.env, Q.area, former); return -1; }
    return 1;
}
/* To the menu beside, or a menu by its letter (qd12). */
static T void qd_go(int to)
{
    int i = to & 3;
    G.sel[i] = i == QD_EXIT && Q.abandon && G.menu == QD_DISPLAY;
    G.menu = i;
    Q.abandon = Q.rec = 0;
}
T int qd_run(int modify, const char *args, int *ec)
{
    qd_state state;
    int k, i, rc;
    if ((rc = gen_open(args, ".QRY")) != 0) { *ec = rc; return -1; }
    for (i = 0; G.path[i] && i < 23; i++)       /* the bar has the drive too (a19) */
        G.name[i] = (char)(G.path[i] >= 'a' && G.path[i] <= 'z' ? G.path[i] - 32 : G.path[i]);
    G.name[i] = 0;
    rt_memset(&state, 0, sizeof state);
    qd_p = &state;
    Q.env = xb_interp_env(G.ip);
    Q.area = wa_selected(Q.env);
    /* Either verb opens a query that is there (qd30). */
    if ((rc = ibase_query_read(G.pal, G.path, &Q.file)) > 1) { *ec = rc; return -1; }
    rc = 0;
    gen_begin(DS_QUERY, modify);
    lg_bar();
    for (;;) {
        int shown = 0;                  /* a message of Display's is up */
        int *sel = &G.sel[G.menu];
        qd_menu();
    key:
        k = lg_key();
        if (k < 0) break;
        if (k == K_LEFT || k == K_RIGHT) qd_go(G.menu + (k == K_LEFT ? 3 : 1));
        else if (k == K_ESC) {
            if (G.menu == QD_DISPLAY) lg_fill(24, 0, 7, ' ', 80);
            if (lg_ask(10)) break;
            Q.abandon = 1;
            Q.rec = 0;
        } else if (k == K_ENTER) {
            if (G.menu == QD_FILTER) qd_choose();
            else if (G.menu == QD_NEST) qd_nesting();
            else if (G.menu == QD_EXIT) {
                if (*sel ? lg_ask(0) : (rc = qd_save(ec)) != 0) break;
            } else {
                Q.abandon = shown;
                if (shown) continue;    /* the message goes (qd40) */
                k = qd_preview();
                if (!k) { shown = 1; goto key; }
                Q.abandon = 1;
                Q.rec = k == K_ENTER;
                if (k < 0) break;
                if (k == K_LEFT || k == K_RIGHT) { Q.abandon = 0; qd_go(G.menu + (k == K_LEFT ? 3 : 1)); }
                else if ((i = qd_letter(k)) >= 0) { Q.abandon = 0; qd_go(i); }
                if (k == K_ESC) {
                    qd_table();
                    qd_blank(21, 21);
                    lg_fill(24, 0, 7, ' ', 80);
                    if (lg_ask(10)) break;
                }
            }
        } else if (G.menu == QD_FILTER && (k == K_CTRL_N || k == K_CTRL_U)) qd_shift(k == K_CTRL_N);
        else if (G.menu != QD_DISPLAY && (k == K_UP || k == K_DOWN)) {
            i = G.menu == QD_NEST ? 4 : 2;
            *sel = G.menu == QD_FILTER ? qd_next(*sel, k == K_UP ? -1 : 1) : (*sel + (k == K_UP ? i - 1 : 1)) % i;
        } else if (G.menu != QD_DISPLAY && (k == K_PGUP || k == K_PGDN))
            *sel = k == K_PGUP ? 0 : G.menu == QD_FILTER ? 4 : G.menu == QD_NEST ? 3 : 1;
        else {
            if ((i = qd_letter(k)) >= 0) qd_go(i);
            else if (shown) goto key;
        }
    }
    return gen_leave(rc < 0 ? *ec : 0);
}
