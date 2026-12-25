/* cmd/view_design.c -- CREATE VIEW and MODIFY VIEW, the view designer
 * (GOLDEN-MASTER item 5). It works on the open files themselves: Set Up opens
 * and closes them, Relate relates them, and Save writes what is open then
 * (cmd/view_file.c). Abandon puts the files back as they were.
 *
 * Every screen, text, key and file byte is from genuine dBASE III PLUS 1.1 on
 * DOS 3.30 (tests/xbase_prog_diff/screen-mint/forms-vd01 to vd42, replayed
 * whole by test_ibase_forms_replay); "vd08" below is the case of that number.
 * What no capture settles is marked [inferred]. The drawing and the line
 * editor are the label and report designers' (ibase/designer.h).
 */
#include <stdint.h>

#include "ibase/designer.h"
#include "ibase/dbf_format.h"
#include "ibase/interp.h"
#include "ibase/workarea.h"
#include "ibase/nav.h"
#include "ibase/ndx.h"
#include "ibase/eval.h"
#include "ibase/value.h"
#include "ibase/rt.h"
#include "ibase/ovl.h"
#include "ibase/query_file.h"
#include "ibase/view_file.h"

#define T IBASE_OVL_TEXT(generate)
#define D IBASE_OVL_DATA(generate)
#define G ibase_ds

enum { VD_SETUP, VD_RELATE, VD_FIELDS, VD_OPTIONS, VD_EXIT };
enum { K_ENTER = 13, K_ESC = 27, K_LEFT = 0x14B, K_RIGHT = 0x14D, K_F10 = 0x144 };
#define VD_FILES 18                     /* databases in a page of Set Up */
#define VD_LIST  17                     /* lines in a page of the other lists */
#define VD_EXPR  254                    /* the longest expression */

typedef struct {
    ibase_view_state old;               /* the open files at the start */
    ibase_view view;
    char data[IBASE_VIEW_BYTES];        /* the view file, read or written */
    uint8_t off[WA_NAREAS][DBF_MAX_FIELDS / 8];     /* fields left out */
    char filter[IBASE_QUERY_FILTER], format[WA_FORMAT_CAP];
    int home;                           /* the area they came from */
    int last, root;                     /* the area opened last; the chain's first, or 0 */
    int touched;                        /* a file was opened, closed or related */
    int top;                            /* the first database in Set Up's page */
    char *files, *other;                /* 13 bytes a name */
    int nfiles, nother, mark[NDX_PER_AREA], nmark;
    const char *msg;                    /* line 23; it stays until the next change of menu */
    int nav, error, accept;             /* what else lines 23 and 24 show */
    int kids[WA_NAREAS], nkid, kid;     /* Relate's second list, while it is open */
    int left;                           /* the child a relation was taken from, or 0 */
    char text[80];
} vd_state;
static vd_state *vd_p;                  /* acquired for one command */
#define V (*vd_p)

static D const char vd_text[][82] = {
    "Position selection bar - \x18\x19. Select - \x11\xC4\xD9. Close files - Esc. Leave menu - \x1B\x1A.",
    "Select database file(s) to be represented in this view.",
    "Select up to seven index files. The first file selected is the master index.",
    "Select the database that will initiate the relation.",
    "Select the database file that will accept the relation.",
    "Relate the files using RECNO() or another numeric expression",
    "Two files must be in use in order to set a relation.",
    "No files available to form this relation.",
    "Full screen view allows only one continuous relation chain.",
    "Select a database from which to choose fields.",
    "Select the fields to include in this view.  Marked fields are already selected.",
    "Enter a logical expression to filter the records in this view.",
    "Select a screen format to use with full-screen commands for this view.",
    "At least one file must be in use for this operation.",
    "No Format files are present in current directory." };
enum { X_INDEX, X_FILES, X_SEVEN, X_PARENT, X_CHILD, X_RECNO, X_TWO, X_NONE, X_CHAIN, X_FROM, X_FIELDS,
       X_FILTER, X_FORMAT, X_ONE, X_NOFORMAT };
static D const char vd_key[] = "The master index key expression is ";

/* The name of a path, in capitals, at most 12 characters, in b. */
static T const char *vd_name(char b[14], const char *path)
{
    const char *s = path;
    int i;
    for (; *path; path++) if (*path == ':' || *path == '\\' || *path == '/') s = path + 1;
    for (i = 0; s[i] && i < 12; i++) b[i] = s[i] >= 'a' && s[i] <= 'z' ? (char)(s[i] - 32) : s[i];
    b[i] = 0;
    return b;
}
static T const char *vd_file(char b[14], int area) { return vd_name(b, dbf_name(wa_table(xb_interp_env(G.ip), area))); }
static T int vd_same(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}
/* The area that has the file of Set Up's line i open, or 0. */
static T int vd_open(int i)
{
    char b[14];
    int a;
    for (a = 1; a <= WA_NAREAS; a++)
        if (wa_is_open(xb_interp_env(G.ip), a) && vd_same(vd_file(b, a), V.files + 13 * i)) return a;
    return 0;
}
/* The open areas in order, into list; how many. */
static T int vd_areas(int list[WA_NAREAS])
{
    int a, n = 0;
    for (a = 1; a <= WA_NAREAS; a++) if (wa_is_open(xb_interp_env(G.ip), a)) list[n++] = a;
    return n;
}
static T int vd_child(int a) { unsigned n; return wa_relation_target(xb_interp_env(G.ip), a, &n); }
/* The area expressions are for: the chain's first file, else the file opened
 * last (vd20, vd21). It is the selected one while the designer runs. */
static T int vd_select(void)
{
    int list[WA_NAREAS], a = V.root ? V.root : V.last;
    if (!a) a = vd_areas(list) ? list[0] : 0;
    if (a) (void)wa_select(xb_interp_env(G.ip), a);
    return a;
}
/* The chain's first file: one that has a relation and accepts none. */
static T int vd_first(void)
{
    int a, p;
    for (a = 1; a <= WA_NAREAS; a++) {
        if (!vd_child(a)) continue;
        for (p = 1; p <= WA_NAREAS && vd_child(p) != a; p++) ;
        if (p > WA_NAREAS) return a;
    }
    return 0;
}
/* The files of the current directory with the extension, in its order. */
static T char *vd_find(const char *pattern, int *count)
{
    pal_find f;
    int rc, n = 0, i = 0;
    char *p = 0;
    *count = 0;
    if (!G.pal->find) return 0;
    for (rc = G.pal->find(G.pal, pattern, &f); !rc && n < 2000; rc = G.pal->find(G.pal, 0, &f)) n++;
    if (!n || !(p = (char *)G.pal->acquire(G.pal, (uint32_t)n * 13u))) return 0;
    for (rc = G.pal->find(G.pal, pattern, &f); !rc && i < n; rc = G.pal->find(G.pal, 0, &f))
        (void)vd_name(p + 13 * i++, f.name);
    *count = i;
    return p;
}
static T int vd_others(const char *pattern)
{
    if (V.other) G.pal->release(G.pal, V.other);
    V.other = vd_find(pattern, &V.nother);
    return V.nother;
}
/* A line of a list: w cells, the mark or a blank, then the text. */
static T void vd_item(int row, int col, int w, int a, int mark, const char *s)
{
    char b[48];
    int n = lg_len(s);
    rt_memset(b, ' ', (uint32_t)w);
    if (mark) b[0] = 0x10;
    rt_memcpy(b + 1, s, (uint32_t)(n < w - 1 ? n : w - 1));
    lg_put(row, col, a, b, w);
}
static T void vd_line23(void)
{
    if (V.nav) lg_center(23, 0x0F, lg_text[T_NAV]);
    else lg_center(23, 0x0F, V.msg ? V.msg : "");
    if (V.error) lg_put(23, 0, 7, "Error:", 6);
}
static T void vd_say(const char *msg) { V.msg = msg; V.nav = V.error = 0; }
static T void vd_nav(void) { V.nav = 1; V.error = 0; }
/* Options' two lines; the value from column 57, the marker before it when
 * its list is open. */
static T void vd_option(int i, int a, int mark)
{
    char b[31], f[14];
    const char *s = i ? vd_name(f, V.format) : V.filter;
    int n = lg_len(s);
    rt_memset(b, ' ', 31);
    rt_memcpy(b + 1, i ? "Format:" : "Filter:", 7);
    rt_memcpy(b + 10, s, (uint32_t)(n < 21 ? n : 21));
    lg_put(2 + i, 47, a, b, 31);
    if (mark) lg_put(2 + i, 56, 0x70, "\x10", 1);
}
static T void vd_chain(void)
{
    char b[96], f[14];
    int a = V.root, n, k;
    lg_fill(21, 0, 7, ' ', 80);
    if (G.menu != VD_RELATE) return;
    rt_memcpy(b, "Relation chain: ", 16);
    for (n = 16, k = 0; a && k < WA_NAREAS; k++, a = vd_child(a)) {
        int w = lg_len(vd_file(f, a));
        if (k && n < 78) { b[n++] = '-'; b[n++] = '>'; }
        if (n + w > 80) w = 80 - n;                     /* [inferred] */
        rt_memcpy(b + n, f, (uint32_t)w); n += w;
    }
    lg_put(21, 0, 7, b, n);
}
/* The files that can accept a relation, each with the one it has (vd08). */
static T void vd_kids(void)
{
    wa_env *env = xb_interp_env(G.ip);
    int list[WA_NAREAS], i, p, w;
    unsigned n;
    char b[46], f[14];
    (void)vd_areas(list);
    p = list[G.sel[VD_RELATE]];
    lg_box(2, 33, 3 + V.nkid, 79);
    for (i = 0; i < V.nkid; i++) {
        rt_memset(b, ' ', 45);
        w = lg_len(vd_file(f, V.kids[i]));
        rt_memcpy(b + 1, f, (uint32_t)w);
        if (wa_relation_target(env, p, &n) == V.kids[i])
            rt_memcpy(b + 15, wa_relation_text(env, p), n < 29 ? n : 29);
        lg_put(3 + i, 34, i == V.kid ? 0x78 : 0x0F, b, 45);
        if (V.kids[i] == V.left) lg_fill(3 + i, 49, 7, ' ', 29);
    }
    lg_status(V.kid + 1, V.nkid);
    lg_center(24, 7, vd_text[X_CHILD]);
    lg_cursor(3 + V.kid, 34);
}
static T int vd_items(void)
{
    int list[WA_NAREAS], n;
    if (G.menu == VD_SETUP) return V.nfiles;
    if (G.menu >= VD_OPTIONS) return 2;
    n = vd_areas(list);
    return n ? n : 1;
}
T void vd_menu(void)
{
    static D const uint8_t col[3] = { 0, 16, 28 };
    int list[WA_NAREAS], i, n = vd_items(), sel = G.sel[G.menu], c, w = 15, help;
    char f[14];
    for (i = 1; i < 21; i++) lg_fill(i, 0, 7, ' ', 80);
    lg_bar();
    vd_chain();
    lg_status(sel + 1, n);
    vd_line23();
    if (G.menu == VD_SETUP) {
        int m = n < VD_FILES ? n : VD_FILES;
        (void)gen_step(0, &G.sel[0], &V.top, n, VD_FILES);
        lg_box(1, 0, 2 + m, 16);
        for (i = 0; i < m; i++)
            vd_item(2 + i, 1, 15, V.top + i == sel ? 0x78 : 0x0F, vd_open(V.top + i), V.files + 13 * (V.top + i));
        lg_center(24, 7, vd_text[X_FILES]);
        lg_cursor(2 + sel - V.top, 1);
        return;
    }
    if (G.menu <= VD_FIELDS) {
        c = col[G.menu];
        if (!vd_areas(list)) w = 25;
        lg_box(1, c, 2 + n, c + w + 1);
        for (i = 0; i < n; i++)
            vd_item(2 + i, c + 1, w, i == sel ? 0x78 : 0x0F, 0, w == 25 ? "No database is in USE." : vd_file(f, list[i]));
        help = G.menu == VD_FIELDS ? X_FROM : V.accept ? X_CHILD : X_PARENT;
    } else if (G.menu == VD_OPTIONS) {
        c = 46;
        lg_box(1, 46, 4, 78);
        vd_option(0, sel ? 0x0F : 0x78, 0);
        vd_option(1, sel ? 0x78 : 0x0F, 0);
        help = sel ? X_FORMAT : X_FILTER;
    } else {
        c = 61;
        lg_box(1, 61, 4, 71);
        vd_item(2, 62, 9, sel ? 0x0F : 0x78, 0, "Save");
        vd_item(3, 62, 9, sel ? 0x78 : 0x0F, 0, "Abandon");
        lg_center(24, 7, lg_text[sel ? T_ABANDON : T_SAVE]);
        lg_cursor(2 + sel, 62);
        return;
    }
    lg_center(24, 7, vd_text[help]);
    lg_cursor(2 + sel, c + 1);
    if (V.nkid) vd_kids();
}
/* An error's text in V.text, with the wait for a key or without. */
static T void vd_error(int ec, int wait)
{
    static D const char any[] = "  Press any key to continue.";
    xb_ctx *x = xb_interp_ctx(G.ip);
    int n;
    V.text[0] = 0;
    if (x->message) (void)x->message((unsigned)ec, V.text, sizeof V.text - sizeof any);
    if (!wait) { vd_say(V.text); return; }
    n = lg_len(V.text);
    rt_memcpy(V.text + n, any, sizeof any);
    n = lg_len(V.text);
    lg_center(23, 0x0F, V.text);
    lg_cursor(23, (80 - n) / 2 + n);
    (void)lg_key();
}
/* Whether the index marked last can be the file's: 3 when another file has it
 * open (vd03), 19 when its key is no expression of the file or of another type
 * (vd02, vd34). */
static T int vd_match(int area)
{
    ndx_index *x = V.nmark ? wa_index(xb_interp_env(G.ip), area, V.nmark - 1) : 0;
    xb_val v;
    char m[14], b[14];
    int ec = 0, a, i;
    if (!x) return 0;
    (void)vd_name(m, ndx_name(x));
    for (a = 1; a <= WA_NAREAS; a++)
        for (i = 0; a != area && i < wa_index_count(xb_interp_env(G.ip), a); i++)
            if (vd_same(m, vd_name(b, ndx_name(wa_index(xb_interp_env(G.ip), a, i))))) return 3;
    if (xb_interp_eval(G.ip, ndx_key_expr(x), &v, &ec) || ec) return 19;
    return (v.t == XB_C) == (ndx_key_type(x) == 0) ? 0 : 19;
}
/* USE for the area, with the indexes marked in V.mark. */
static T int vd_use(int area, const char *file)
{
    char b[16 + 7 + NDX_PER_AREA * 14];
    int i, n = lg_len(file), ec = 0;
    rt_memcpy(b, file, (uint32_t)n);
    for (i = 0; i < V.nmark; i++) {
        const char *s = V.other + 13 * V.mark[i];
        if (i) b[n++] = ',';
        else { rt_memcpy(b + n, " INDEX ", 7); n += 7; }
        rt_memcpy(b + n, s, (uint32_t)lg_len(s)); n += lg_len(s);
    }
    b[n] = 0;
    (void)wa_select(xb_interp_env(G.ip), area);
    if (!ibase_use_args(G.ip, b, &ec) && !ec && (ec = vd_match(area)) == 0) return 0;
    if (wa_is_open(xb_interp_env(G.ip), area)) { int e; (void)ibase_use_args(G.ip, "", &e); }
    return ec ? ec : 29;
}
/* The index files of the database just opened (vd03, vd04): Enter marks one,
 * the first marked is the master, the seventh ends the list. Left and Right keep them, Esc closes them. */
static T void vd_indexes(int area, int row)
{
    char file[14];
    int sel = 0, top = 0, i, j, k, m, ec;
    V.nmark = 0;
    if (!vd_others("*.NDX")) return;
    (void)vd_name(file, V.files + 13 * G.sel[0]);
    m = V.nother < VD_LIST ? V.nother : VD_LIST;
    vd_say(vd_text[X_INDEX]);
    vd_menu();
    lg_put(row, 1, 0x70, "\x10", 1);
    lg_box(2, 17, 3 + m, 33);
    lg_center(24, 7, vd_text[X_SEVEN]);
    for (;;) {
        for (i = 0; i < m; i++) {
            for (j = 0; j < V.nmark && V.mark[j] != top + i; j++) ;
            vd_item(3 + i, 18, 15, top + i == sel ? 0x78 : 0x0F, j < V.nmark, V.other + 13 * (top + i));
        }
        lg_status(sel + 1, V.nother);
        lg_cursor(3 + sel - top, 18);
        k = lg_key();
        if (gen_step(k, &sel, &top, V.nother, VD_LIST)) continue;
        if (k == K_ENTER) {
            for (j = 0; j < V.nmark && V.mark[j] != sel; j++) ;
            if (j < V.nmark) continue;                  /* the mark stays (vd04) */
            V.mark[V.nmark++] = sel;
            if ((ec = vd_use(area, file)) != 0) {
                V.nmark--;
                (void)vd_use(area, file);
                vd_error(ec == 15 ? 19 : ec, 0);        /* no index file at all (vd29) */
                vd_line23();
            }
            if (V.nmark == NDX_PER_AREA) break;
        } else if (k == K_LEFT || k == K_RIGHT) break;
        else if (k < 0 || k == K_ESC) { if (V.nmark) { V.nmark = 0; (void)vd_use(area, file); } break; }
    }
}
/* Set Up's Enter: the file is opened in the first free area, or closed with
 * the relations it has a part in (vd02, vd19). */
static T void vd_setup(void)
{
    wa_env *env = xb_interp_env(G.ip);
    const char *file = V.files + 13 * G.sel[0];
    int a = vd_open(G.sel[0]), b, ec;
    if (a) {
        for (b = 1; b <= WA_NAREAS; b++) if (vd_child(b) == a) (void)wa_set_relation(env, b, "", 0, 0, 0);
        b = vd_child(a);
        if (V.root == a) V.root = b && vd_child(b) ? b : 0;
        (void)wa_set_relation(env, a, "", 0, 0, 0);
        (void)wa_select(env, a);
        (void)ibase_use_args(G.ip, "", &ec);
        if (V.last == a) V.last = 0;
        vd_nav();
    } else {
        for (a = 1; a <= WA_NAREAS && wa_is_open(env, a); a++) ;
        if (a > WA_NAREAS) { vd_nav(); V.error = 1; return; }       /* vd06 */
        V.nmark = 0;
        if ((ec = vd_use(a, file)) != 0) vd_error(ec, 1);
        else {
            V.last = a;
            rt_memset(V.off[a - 1], 0, sizeof V.off[0]);
            vd_indexes(a, 2 + G.sel[0] - V.top);
        }
        vd_nav();
    }
    V.touched = 1;
    (void)vd_select();
}
/* The relation from p to c by the expression, taken away when it is empty. */
static T int vd_relate(int p, int c, const char *e)
{
    wa_env *env = xb_interp_env(G.ip);
    char b[VD_EXPR + 8 + WA_ALIAS_CAP];
    const char *alias = wa_alias(env, c);
    int n = lg_len(e), a, ec = 0;
    V.touched = 1;
    if (!*e) { if (vd_child(p) == c) (void)wa_set_relation(env, p, "", 0, 0, 0); return 0; }
    rt_memcpy(b, e, (uint32_t)n);
    rt_memcpy(b + n, " INTO ", 6);
    rt_memcpy(b + n + 6, alias, (uint32_t)lg_len(alias) + 1u);
    /* The blank is part of the text III+ keeps (vd08). */
    if (wa_set_relation(env, p, b, (uint32_t)n + 1u, alias, &ec)) {
        if (vd_child(p) == c) (void)wa_set_relation(env, p, "", 0, 0, 0);
        return ec ? ec : 9;
    }
    if (!V.root) V.root = p;
    /* One chain: a file the relation has left behind relates no more. */
    for (a = 1; a <= WA_NAREAS; a++) {
        int i;
        for (i = V.root; i && i != a; i = vd_child(i)) ;
        if (!i) (void)wa_set_relation(env, a, "", 0, 0, 0);
    }
    return 0;
}
static T int vd_condition(const char *e)
{
    xb_val v;
    int ec = 0;
    if (!*e) return 0;
    if (xb_interp_eval(G.ip, e, &v, &ec)) return ec ? ec : 10;
    return v.t == XB_L ? 0 : 37;
}
/* An expression in dst: the filter (c = 0), or the relation from p to c. Enter
 * checks it; after a refusal Esc does not leave but gives back the text that
 * was refused, and a relation is gone with it (vd13, vd22). */
static T int vd_entry(char *dst, const char *help, int row, int col, int win, int p, int c)
{
    char b[VD_EXPR + 1], old[VD_EXPR + 1], nm[12];
    int k, pos, off = 0, ec, refused = 0, i;
    for (i = 0; dst[i] && i < VD_EXPR; i++) b[i] = old[i] = dst[i];
    b[i] = old[i] = 0;
    pos = i;
    for (;;) {
        lg_center(23, 0x0F, lg_text[T_EXPR]);
        lg_center(24, 7, help);
        k = gen_edit(b, VD_EXPR, row, col + 1, win, &pos, &off, 2);
        if (k < 0) return 0;
        if (k == K_ESC) {
            if (!refused) return 0;
            if (c) refused = 0;
            rt_memcpy(b, old, sizeof b);
        } else if (k == K_ENTER || k == 23 || k == 0x175 || k == GL_FULL) {
            if (!(ec = c ? vd_relate(p, c, b) : vd_condition(b))) break;
            vd_error(ec, 1);
            refused = 1;
            rt_memcpy(old, b, sizeof b);
            if (c) old[0] = 0;
        } else if (k == K_F10) {
            pos = lg_len(b);
            if (gen_fields(nm, p, 0))
                for (i = 0; nm[i] && pos < VD_EXPR; i++) { b[pos++] = nm[i]; b[pos] = 0; }
        }
        pos = lg_len(b); off = 0;
    }
    rt_memcpy(dst, b, (uint32_t)lg_len(b) + 1u);
    return 1;
}
/* Relate's Enter: the files that can accept a relation from the bar's, and
 * the expression for one of them. */
static T void vd_accept(void)
{
    wa_env *env = xb_interp_env(G.ip);
    int list[WA_NAREAS], n = vd_areas(list), p, i, a, k, top = 0;
    unsigned len;
    char e[VD_EXPR + 1], help[80];
    if (n < 2) { vd_say(vd_text[X_TWO]); return; }
    p = list[G.sel[VD_RELATE]];
    for (a = V.root; a && a != p; a = vd_child(a)) ;
    if (V.root && !a) { vd_say(vd_text[X_CHAIN]); return; }         /* vd09 */
    for (i = 0; i < n; i++) {
        for (a = V.root; a && a != p && a != list[i]; a = vd_child(a)) ;
        if (list[i] != p && (!a || a == p)) V.kids[V.nkid++] = list[i];
    }
    if (!V.nkid) { vd_say(vd_text[X_NONE]); return; }
    V.accept = 1; V.kid = V.left = 0;
    vd_nav();
    for (;;) {
        ndx_index *master;
        int c, was;
        vd_menu();
        k = lg_key();
        if (gen_step(k, &V.kid, &top, V.nkid, VD_LIST)) continue;
        if (k != K_ENTER) break;
        c = V.kids[V.kid];
        was = vd_child(p);
        e[0] = 0;
        if (wa_relation_target(env, p, &len) == c) {
            if (len > VD_EXPR) len = VD_EXPR;
            rt_memcpy(e, wa_relation_text(env, p), len);
            while (len && e[len - 1] == ' ') len--;
            e[len] = 0;
        }
        master = wa_master_order(env, c) > 0 ? wa_index(env, c, wa_master_order(env, c) - 1) : 0;
        rt_memcpy(help, vd_text[X_RECNO], (uint32_t)lg_len(vd_text[X_RECNO]) + 1u);
        if (master) {
            const char *key = ndx_key_expr(master);
            int w = lg_len(key), m = (int)sizeof vd_key - 1;
            if (w > (int)sizeof help - 3 - m) w = (int)sizeof help - 3 - m;     /* [inferred] */
            rt_memcpy(help, vd_key, (uint32_t)m);
            rt_memcpy(help + m, key, (uint32_t)w);
            rt_memcpy(help + m + w, ".", 2);      /* its text ends in a blank */
        }
        (void)wa_select(env, p);
        (void)vd_entry(e, help, 3 + V.kid, 48, 29, p, c);
        (void)vd_select();
        if (vd_child(p) != was) V.left = vd_child(p) && was != c ? was : 0;
    }
    V.nkid = 0;
}
/* Options: the filter, or one of the directory's format files (vd12, vd14). */
static T void vd_choose(void)
{
    int a = vd_select(), sel = 0, top = 0, m, i, k;
    if (!a) { vd_say(vd_text[X_ONE]); return; }
    vd_nav();
    if (!G.sel[VD_OPTIONS]) {
        (void)vd_entry(V.filter, vd_text[X_FILTER], 2, 56, 20, a, 0);
        return;
    }
    if (!vd_others("*.FMT")) { vd_say(vd_text[X_NOFORMAT]); return; }
    m = V.nother < VD_LIST ? V.nother : VD_LIST;
    vd_menu();
    vd_option(1, 0x78, 1);
    lg_box(2, 29, 3 + m, 45);
    for (;;) {
        for (i = 0; i < m; i++)
            vd_item(3 + i, 30, 15, top + i == sel ? 0x78 : 0x0F, 0, V.other + 13 * (top + i));
        lg_status(sel + 1, V.nother);
        lg_cursor(3 + sel - top, 30);
        k = lg_key();
        if (gen_step(k, &sel, &top, V.nother, VD_LIST)) continue;
        if (k == K_ENTER) {
            const char *s = V.other + 13 * sel;
            rt_memcpy(V.format, s, (uint32_t)lg_len(s) + 1u);
            vd_say(0);
            return;
        }
        if (k == K_LEFT || k == K_RIGHT) { vd_say(vd_text[X_NOFORMAT]); return; }
        if (k < 0 || k == K_ESC) { vd_say(0); return; }     /* vd33 */
    }
}
/* Set Fields: with a field left out the view lists the others of every open
 * file, and FIELDS is ON; with none it has no list (vd18, vd37). */
static T int vd_marks(void)
{
    wa_env *env = xb_interp_env(G.ip);
    int a, f, any = 0, n = 0, w;
    wa_clear_fields(env);
    for (a = 1; a <= WA_NAREAS; a++)
        for (f = 0; wa_is_open(env, a) && f < dbf_nfields(wa_table(env, a)); f++)
            any |= V.off[a - 1][f / 8] >> f % 8 & 1;
    if (!any) return 0;
    for (a = 1; a <= WA_NAREAS; a++)
        for (f = 0; wa_is_open(env, a) && f < dbf_nfields(wa_table(env, a)); f++) {
            const char *s = wa_alias(env, a), *t = dbf_field(wa_table(env, a), f)->name;
            if (V.off[a - 1][f / 8] >> f % 8 & 1) continue;
            if (n + lg_len(s) + lg_len(t) + 4 > IBASE_VIEW_BYTES) return 43;
            if (n) V.data[n++] = ',';
            w = lg_len(s); rt_memcpy(V.data + n, s, (uint32_t)w); n += w;
            V.data[n++] = '-'; V.data[n++] = '>';
            w = lg_len(t); rt_memcpy(V.data + n, t, (uint32_t)w); n += w;
        }
    V.data[n] = 0;
    return n ? wa_set_fields(env, V.data) : 0;          /* none marked at all: [inferred] */
}
/* Save: the filter and the format go to the area that is selected then, the
 * chain's first or the lowest open one. A filter that area cannot take is
 * dropped without a word (vd20). */
static T int vd_save(void)
{
    wa_env *env = xb_interp_env(G.ip);
    int list[WA_NAREAS], a, ec = 0;
    a = V.root ? V.root : vd_areas(list) ? list[0] : 1;
    (void)wa_select(env, a);
    if (V.home) {
        if (wa_is_open(env, V.home)) (void)wa_restore_filter(env, V.home, "");
        wa_set_format(env, V.home, "", 0);
    }
    if (wa_is_open(env, a)) {
        if (*V.filter && wa_set_filter(G.ip, a, V.filter, &ec)) ec = 0;
        if (*V.format) wa_set_format(env, a, V.format, 0);
        if ((ec = vd_marks()) != 0) return ec;
    }
    (void)wa_bypass_fields(env, 0);
    return ibase_view_save(G.ip, G.path, &V.view, V.data);
}
/* The designer's state from the open files. */
static T void vd_begin(void)
{
    wa_env *env = xb_interp_env(G.ip);
    int a, f, any = 0, d;
    V.root = vd_first();
    if ((V.home = vd_select()) != 0) {
        rt_memcpy(V.filter, wa_filter_text(env, V.home), rt_strlen(wa_filter_text(env, V.home)) + 1u);
        rt_memcpy(V.format, wa_format(env, V.home, &d), rt_strlen(wa_format(env, V.home, &d)) + 1u);
    }
    for (a = 1; a <= WA_NAREAS; a++)
        for (f = 0; f < DBF_MAX_FIELDS; f++) any |= wa_field_in_list(env, a, f);
    if (any)
        for (a = 1; a <= WA_NAREAS; a++)
            for (f = 0; f < DBF_MAX_FIELDS; f++)
                if (!wa_field_in_list(env, a, f)) V.off[a - 1][f / 8] |= (uint8_t)(1u << f % 8);
}
/* The name on the status line, as it was typed: in capitals, 8 and 3
 * characters after its drive and directory (vd25). */
static T void vd_title(void)
{
    const char *s = G.path;
    int i, n = 0, part = 0, max = 8;
    for (i = 0; s[i] && n < (int)sizeof G.name - 1; i++) {
        char c = s[i] >= 'a' && s[i] <= 'z' ? (char)(s[i] - 32) : s[i];
        if (c == ':' || c == '\\' || c == '/' || c == '.') { part = -1; max = c == '.' ? 3 : 8; }
        if (part < max) { G.name[n++] = c; part++; }
    }
    G.name[n] = 0;
}
/* The view file into the open files: 0, also when there is none, or a code. */
static T int vd_load(void)
{
    int rc = ibase_view_read(G.pal, G.path, &V.view, V.data);
    if (rc == 1) return 0;
    V.touched = 1;
    return rc ? rc : ibase_view_apply(G.ip, &V.view);
}
/* 1 after Save, 0 when it was abandoned and the files are back. */
static T int vd_loop(int *ec)
{
    int k, rc, n;
    vd_nav();
    for (;;) {
        n = vd_items();
        vd_menu();
        k = lg_key();
        if (k < 0) break;
        if (G.menu == VD_SETUP && (k == 0x149 || k == 0x151)) { (void)gen_step(k, &G.sel[0], &V.top, n, VD_FILES); continue; }
        if ((rc = gen_move(k, 5, n)) != 0) {
            if (rc == 2) { vd_nav(); V.accept = V.top = 0; }
            continue;
        }
        if (k == K_ESC) {
            if (lg_ask(21)) break;
            vd_nav(); V.accept = 0;
        } else if (k != K_ENTER) vd_nav();                      /* vd06 */
        else if (G.menu == VD_SETUP) vd_setup();
        else if (G.menu == VD_RELATE) vd_accept();
        else if (G.menu == VD_OPTIONS) vd_choose();
        else if (G.menu == VD_FIELDS) {
            int list[WA_NAREAS];
            if (!vd_areas(list)) continue;
            lg_center(24, 7, vd_text[X_FIELDS]);
            n = list[G.sel[VD_FIELDS]];
            (void)gen_fields(0, n, V.off[n - 1]);
        } else if (!G.sel[VD_EXIT]) { *ec = vd_save(); return 1; }
        else if (lg_ask(0)) break;
        else vd_say(lg_text[T_YN]);                             /* vd15: line 23 stays */
    }
    if (V.touched && (rc = ibase_view_restore(G.ip, &V.old)) != 0) *ec = rc;
    return 0;
}
T int vd_run(int modify, const char *args, int *ec)
{
    ibase_pal_t *p;
    wa_env *env;
    int rc = gen_open(args, ".VUE"), selected, i;
    if (rc == 36) {                                     /* a second word (vd38) */
        while (*args == ' ') args++;
        while (*args != ' ') args++;
        while (*args == ' ') args++;
        xb_interp_ctx(G.ip)->error_tail = (uint16_t)rt_strlen(args);
        rc = 10;
    }
    if (rc) { *ec = rc; return -1; }
    p = G.pal;
    env = xb_interp_env(G.ip);
    if (!(vd_p = (vd_state *)p->acquire(p, sizeof V))) { *ec = 43; return -1; }
    rt_memset(&V, 0, sizeof V);
    if (!(V.files = vd_find("*.DBF", &V.nfiles))) {
        static D const char none[] = "\r\nNo DBF files are present.";
        p->release(p, vd_p); vd_p = 0;
        xb_interp_output(G.ip, none, sizeof none - 1);
        return 0;
    }
    selected = wa_selected(env);
    if (!(rc = ibase_view_keep(G.ip, &V.old))) rc = vd_load();
    /* Abandon opens the files again, so the first index is the master (vd26). */
    for (i = 0; i < WA_NAREAS; i++) if (V.old.order[i] > 1) V.old.order[i] = 1;
    if (!rc) {
        int bypass = wa_bypass_fields(env, 1);
        gen_begin(DS_VIEW, modify);
        vd_title();
        vd_begin();
        if (!vd_loop(ec)) (void)wa_select(env, selected);
        (void)wa_bypass_fields(env, bypass);
    } else *ec = rc;
    G.kind = DS_LABEL;
    if (V.other) p->release(p, V.other);
    p->release(p, V.files);
    p->release(p, vd_p); vd_p = 0;
    return rc ? -1 : gen_leave(*ec);
}
