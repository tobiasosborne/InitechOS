/*
 * cmd/edit.c -- the record editors (GOLDEN-MASTER item 5): EDIT and CHANGE
 * show one record as a full-screen form and move between records.
 *
 * Every cell edits through the GET engine (include/ibase/forms.h), so a
 * field takes keys exactly as @...GET/READ does. The form, the keys and the
 * status bar are genuine III+ 1.1's, minted with make mint-forms in
 * tests/xbase_prog_diff/screen-mint/forms-edit-nav, forms-edit-ends, forms-edit-keys and
 * forms-edit-types:
 *   - the help box on rows 1-6 (F1 hides and shows it), each field's name
 *     at column 0 and its cells at column 12 from row 7 (row 1 without the
 *     box);
 *   - STATUS OFF: "Record No." and the record number on row 0; STATUS ON:
 *     row 0 blank and EDIT or CHANGE, the table and Rec: n/count on the bar;
 *   - PgDn, and Enter on the last field, save and show the next record;
 *     PgUp the previous one; PgUp on the first record and PgDn on the last
 *     leave at BOF() or EOF(); Ctrl-W and Ctrl-End save and leave; Esc and
 *     Ctrl-Q leave without the field being typed;
 *   - the screen stays as it was when the editor leaves, and the dot
 *     prompt takes the bottom row of the viewport without scrolling.
 */
#include "ibase/lifetime.h"
#include <stdint.h>
#include "ibase/interp.h"
#include "ibase/workarea.h"
#include "ibase/nav.h"
#include "ibase/dbf.h"
#include "ibase/eval.h"
#include "ibase/rt.h"
#include "ibase/pal.h"
#include "ibase/set.h"
#include "ibase/screen.h"
#include "ibase/forms.h"
#include "ibase/edit.h"

int edit_register(xb_interp *ip);

#define ED_MAXF 128

typedef struct {
    int area, mode, menu, nf;
    int append;               /* APPEND: past the last record is a new one */
    int bar;                  /* the status bar is shown on row 22 */
    int del;                  /* Ctrl-U toggled the shown record's mark */
    uint8_t field[ED_MAXF];   /* descriptor index of each form row */
} edit_form;

/* The help box (forms-edit-nav a1, forms-edit-keys c1): CP437 double lines, the
 * arrows are 1B, 1A, 18 and 19. */
#define ED_H18 "\xCD\xCD\xCD\xCD\xCD\xCD\xCD\xCD\xCD\xCD\xCD\xCD\xCD\xCD\xCD\xCD\xCD\xCD"
#define ED_H21 ED_H18 "\xCD\xCD\xCD"
#define ED_H14 "\xCD\xCD\xCD\xCD\xCD\xCD\xCD\xCD\xCD\xCD\xCD\xCD\xCD\xCD"
#define ED_H20 ED_H18 "\xCD\xCD"
static const char ed_menu[6][79] = {
    "\xC9" ED_H18 "\xCB" ED_H21 "\xCB" ED_H14 "\xCB" ED_H20 "\xBB",
    "\xBA CURSOR   <-- --> \xBA         UP   DOWN   \xBA    DELETE    \xBA Insert Mode:  Ins  \xBA",
    "\xBA  Char:     \x1B  \x1A  \xBA Field:   \x18     \x19    \xBA Char:   Del  \xBA Exit/Save:   ^End  \xBA",
    "\xBA  Word:  Home End \xBA Page:  PgUp  PgDn   \xBA Field:  ^Y   \xBA Abort:        Esc  \xBA",
    "\xBA                  \xBA Help:   F1          \xBA Record: ^U   \xBA Memo:        ^Home \xBA",
    "\xC8" ED_H18 "\xCA" ED_H21 "\xCA" ED_H14 "\xCA" ED_H20 "\xBC",
};

static const char *ed_skip(const char *p)
{
    while (*p == ' ' || *p == '\t') p++;
    return p;
}
static char ed_up(char c) { return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c; }

static void ed_paint(ibase_pal_t *pal, int row, int col, const char *text, uint32_t n)
{
    if (pal->paint && n) (void)pal->paint(pal, (uint8_t)row, (uint8_t)col, text, n);
}

/* The bar: the editor's name, the table, Rec: n/count (EOF/count past the
 * last record) and Del while the record shown is marked (forms-edit-move
 * m5, forms-edit-del u1). STATUS OFF shows no bar. */
static void ed_status(xb_interp *ip, const edit_form *f)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    wa_env *env = xb_interp_env(ip);
    dbf_table *t = wa_table(env, f->area);
    uint32_t n = wa_nrec(env, f->area);
    uint32_t r = wa_eof(env, f->area) ? n + 1u : wa_recno(env, f->area);
    int del = (wa_record_deleted(env, f->area) > 0) != (f->del != 0);
    if (!f->bar || !pal->status) return;
    pal->status(pal, f->mode | IBASE_STATUS_REPAINT | (del ? IBASE_STATUS_DEL : 0),
                t ? dbf_name(t) : "", r, n);
}

/* Paint the form for the current record without its cells: the page, the
 * record number (STATUS OFF), the help box, the bar and each field's name.
 * Returns the number of fields that fit. */
static int ed_frame(xb_interp *ip, const edit_form *f)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    wa_env *env = xb_interp_env(ip);
    const set_state *ss = set_get_state(ip);
    dbf_table *t = wa_table(env, f->area);
    uint8_t std = ss ? (uint8_t)ss->color_standard : 0x07;
    int bottom = f->bar ? 21 : 24, base = f->menu ? 7 : 1, r, i;
    char blank[80];

    /* The bar first: a bar under STATUS OFF (CREATE) switches the page
     * model to the bar's layout, which clears it. */
    ed_status(ip, f);
    rt_memset(blank, ' ', sizeof blank);
    if (pal->set_attr) pal->set_attr(pal, std);
    for (r = 0; r < 25; r++)
        if (!(f->bar && r == 22)) ed_paint(pal, r, 0, blank, 80);
    if (!f->bar) {
        /* forms-edit-keys c1: "Record No." and the number in seven columns. */
        char line[17];
        uint32_t n = wa_eof(env, f->area) ? wa_nrec(env, f->area) + 1u : wa_recno(env, f->area);
        rt_memcpy(line, "Record No.       ", 17);
        for (i = 16; i >= 10; i--) { line[i] = (char)('0' + n % 10u); n /= 10u; if (!n) break; }
        ed_paint(pal, 0, 0, line, 17);
    }
    if (f->menu)
        for (r = 0; r < 6; r++) ed_paint(pal, r + 1, 0, ed_menu[r], 78);
    for (i = 0; i < f->nf && base + i <= bottom; i++) {
        const char *name = dbf_field(t, f->field[i])->name;
        ed_paint(pal, base + i, 0, name, (uint32_t)rt_strlen(name));
    }
    return i;
}

/* The form for the current record, or with `blank` for a record not yet
 * added, its cells the pending GETs. A memo field's cell reads memo, with
 * text or without (forms-edit-types f1, edit-memo k1). */
static int ed_show(xb_interp *ip, const edit_form *f, int blank, int *ec)
{
    dbf_table *t = wa_table(xb_interp_env(ip), f->area);
    int base = f->menu ? 7 : 1, n = ed_frame(ip, f), i, rc;

    for (i = 0; i < n; i++) {
        const dbf_field_t *fd = dbf_field(t, f->field[i]);
        if (fd->type == 'M') rc = ibase_get_memo(ip, base + i, 12, f->field[i], ec);
        else if (blank) rc = ibase_get_blank(ip, base + i, 12, fd->name, ec);
        else {
            const uint8_t *raw;
            uint16_t len, k = 0;
            rc = ibase_get_field(ip, base + i, 12, fd->name, ec);
            /* A number APPEND BLANK left blank shows empty cells
             * (forms-append-b p3), not 0.00. */
            if (!rc && fd->type == 'N' &&
                dbf_field_bytes(t, wa_recno(xb_interp_env(ip), f->area), fd, &raw, &len) == DBF_OK) {
                while (k < len && raw[k] == ' ') k++;
                if (k == len) {
                    xb_ctx *ctx = xb_interp_ctx(ip);
                    ibase_get_empty(ip, &ctx->gets[ctx->ngets - 1u]);
                }
            }
        }
        if (rc) return rc;
    }
    if (ec) *ec = 0;
    return INTERP_OK;
}

/* forms-edit-nav a2: F1 hides the help box and the fields move up with
 * what has been typed in them; F1 again brings it back. */
static void ed_help(xb_interp *ip, edit_form *f)
{
    xb_ctx *ctx = xb_interp_ctx(ip);
    uint32_t i;
    f->menu = !f->menu;
    (void)ed_frame(ip, f);
    for (i = 0; i < ctx->ngets; i++) {
        ctx->gets[i].row = (uint8_t)((f->menu ? 7 : 1) + (int)i);
        ibase_get_paint(ip, &ctx->gets[i]);
    }
}

/* Store the record shown: its typed fields, then Ctrl-U's mark, written as
 * DELETE and RECALL write it (forms-edit-del u6: Ctrl-U, PgUp marks
 * record 3). */
static int ed_save(xb_interp *ip, edit_form *f, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    dbf_table *t = wa_table(env, f->area);
    uint32_t recno = wa_recno(env, f->area);
    int rc = ibase_gets_write(ip, ec);
    if (rc || !f->del) return rc;
    f->del = 0;
    rc = wa_record_deleted(env, f->area) > 0 ? dbf_recall(t, recno) : dbf_delete(t, recno);
    if (rc == DBF_OK) rc = dbf_flush(t);
    if (rc != DBF_OK) { if (ec) *ec = 0; return -INTERP_ERR_EVAL; }
    (void)wa_refresh(env, f->area, recno);
    return INTERP_OK;
}

/* Add the record typed on a blank form, as APPEND BLANK adds one, then
 * store its cells (forms-append-a d3, forms-append-b p3 and p5). An
 * untouched form adds nothing (forms-append-a d4). */
static int ed_add(xb_interp *ip, edit_form *f, const ibase_read_form *rf, int *ec)
{
    int rc;
    if (!rf->any_change) return INTERP_OK;
    rc = ibase_do(ip, "APPEND BLANK");
    if (rc) { if (ec) *ec = ibase_last_error(ip); return rc; }
    return ed_save(ip, f, ec);
}

/* The record a key leaves to: -1 the previous, +1 the next, 0 none. */
static int ed_step(int code)
{
    switch (code) {
    case 2: case 4: case 6:
        /* PgUp (forms-edit-nav a4), Up on the first field (forms-edit-move
         * m1) and Home at its first cell (m4). */
        return -1;
    case 3: case 5: case 7: case 15:
        /* PgDn (forms-edit-nav a3, forms-edit-keys c3), Down on the last
         * field (forms-edit-move m2), End past it (forms-edit-del u4) and
         * Enter on it. */
        return 1;
    default:
        return 0;   /* Esc, Ctrl-Q; Ctrl-W, Ctrl-End (forms-edit-keys c1) */
    }
}

/* The form loop. Returns INTERP_OK when the operator leaves the editor.
 * Typed fields and Ctrl-U's mark are stored only when the record is left
 * with a save key; Esc and Ctrl-Q abandon them (forms-edit-move m3,
 * forms-edit-keys c2, forms-edit-del u6). Before the first record the
 * editor leaves at BOF() (forms-edit-ends b1); past the last EDIT leaves at
 * EOF() (b3) and APPEND shows a blank form for a new record
 * (forms-append-a d1-d3), from which PgUp goes back to the last record
 * (forms-append-b p3) and any other exit leaves on it (p1, p4; d4). */
static int ed_run(xb_interp *ip, edit_form *f, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    ibase_read_form rf;
    int rc, step, blank = f->append;

    rt_memset(&rf, 0, sizeof rf);
    rf.defer = 1;
    for (;;) {
        f->del = 0;
        if (blank && wa_nrec(env, f->area) &&
            (wa_nav_go_bottom(env, f->area) != NAV_OK || wa_nav_skip(env, f->area, 1) != NAV_OK))
            return INTERP_OK;
        rc = ed_show(ip, f, blank, ec);
        rf.enter_ends = blank;
        while (rc == INTERP_OK) {
            rc = ibase_read_form_run(ip, &rf, ec);
            if (rc || rf.code) break;
            if (rf.key == IBASE_KEY_F1) ed_help(ip, f);
            else if (rf.key == 21) { f->del = !f->del; ed_status(ip, f); }
            /* Ctrl-Home opens the memo editor: a later stack. */
        }
        if (rc == INTERP_OK && rf.code != 12)
            rc = blank ? ed_add(ip, f, &rf, ec) : ed_save(ip, f, ec);
        ibase_gets_clear(ip);
        if (rc) return rc;
        step = ed_step(rf.code);
        if (blank) {
            int added = rf.code != 12 && rf.any_change;
            if (step > 0 && added) { /* the next new record */ }
            else {
                if (!added && wa_nrec(env, f->area)) (void)wa_nav_go_bottom(env, f->area);
                if (step >= 0 || !wa_nrec(env, f->area)) return INTERP_OK;
                blank = 0;
            }
        } else {
            if (!step) return INTERP_OK;
            (void)wa_nav_skip(env, f->area, step);
            if (step < 0 && wa_bof(env, f->area)) return INTERP_OK;
            if (step > 0 && wa_eof(env, f->area)) {
                if (!f->append) return INTERP_OK;
                blank = 1;
            }
        }
        rf.cur = 0; rf.pos = 0; rf.any_change = 0;
    }
}

/* The editors leave the form on the screen; the dot prompt takes the
 * bottom row without scrolling (forms-edit-nav a5, forms-edit-ends b1/b3,
 * forms-edit-keys c1, forms-append-a d4). */
static int ed_finish(xb_interp *ip, int rc, int *ec)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    if (pal->paint) (void)pal->paint(pal, 0, 0, "", 0);
    xb_interp_ctx(ip)->screen_row = 0; xb_interp_ctx(ip)->screen_col = 0;
    ibase_status_refresh(ip);
    if (rc == INTERP_OK && ec) *ec = 0;
    return rc;
}

int ibase_edit_append(xb_interp *ip, int status_mode, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    edit_form f;
    dbf_table *t;
    int rc, i;

    rc = xb_interp_ensure_table(ip, ec);
    if (rc <= 0) return rc < 0 ? rc : INTERP_OK;
    rt_memset(&f, 0, sizeof f);
    f.area = wa_selected(env); f.mode = status_mode; f.menu = 1; f.append = 1;
    /* CREATE's APPEND shows its bar under STATUS OFF too, and no Record
     * No. (real III+ struct-s14-safety append), as the structure form
     * does (cmd/struct.c sx_status). */
    f.bar = xb_interp_ctx(ip)->set_status || status_mode == IBASE_STATUS_CREATE;
    t = wa_table(env, f.area);
    for (i = 0; i < (int)dbf_nfields(t) && i < ED_MAXF; i++) f.field[f.nf++] = (uint8_t)i;
    return ed_finish(ip, ed_run(ip, &f, ec), ec);
}

/* The field list of FIELDS <name>, <name> ... (forms-edit-types f4). */
static int ed_fields(const dbf_table *t, const char *p, edit_form *f, int *ec)
{
    f->nf = 0;
    for (;;) {
        char name[12];
        uint32_t n = 0;
        int i, found = -1;
        p = ed_skip(p);
        while ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') ||
               (*p >= '0' && *p <= '9') || *p == '_') {
            if (n < 11) name[n++] = ed_up(*p);
            p++;
        }
        name[n] = 0;
        if (!n) { if (ec) *ec = 10; return -INTERP_ERR_SYNTAX; }
        for (i = 0; i < (int)dbf_nfields(t); i++) {
            const char *fn = dbf_field(t, i)->name;
            uint32_t k = 0;
            while (fn[k] && ed_up(fn[k]) == name[k]) k++;
            if (!fn[k] && !name[k]) { found = i; break; }
        }
        if (found < 0) { if (ec) *ec = 12; return -INTERP_ERR_EVAL; }
        if (f->nf < ED_MAXF) f->field[f->nf++] = (uint8_t)found;
        p = ed_skip(p);
        if (*p == ',') { p++; continue; }
        if (*p) { if (ec) *ec = 10; return -INTERP_ERR_SYNTAX; }
        return INTERP_OK;
    }
}

/* EDIT and CHANGE [<expN> | RECORD <expN>] [FIELDS <list>]. The other
 * scopes and conditions are on the README's omission list (#36). */
static int ed_edit(xb_interp *ip, int mode, const char *args, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    edit_form f;
    dbf_table *t;
    char expr[256];
    const char *p = ed_skip(args), *fields = 0, *q;
    uint32_t n = 0;
    int rc, len, i;

    rc = xb_interp_ensure_table(ip, ec);
    if (rc <= 0) return rc < 0 ? rc : INTERP_OK;
    rt_memset(&f, 0, sizeof f);
    f.area = wa_selected(env); f.mode = mode; f.menu = 1;
    f.bar = xb_interp_ctx(ip)->set_status;
    t = wa_table(env, f.area);

    /* Split off FIELDS: the first word FIELDS outside quotes. */
    {
        char quote = 0;
        for (q = p; *q; q++) {
            if (quote) { if (*q == quote) quote = 0; continue; }
            if (*q == '"' || *q == '\'' || *q == '[') { quote = *q == '[' ? ']' : *q; continue; }
            if ((q == p || q[-1] == ' ' || q[-1] == '\t') &&
                rt_kw_word(q, "FIELDS\0", &len) == 0) { fields = q + len; break; }
        }
        if (!fields) q = p + rt_strlen(p);
    }
    while (q > p && (q[-1] == ' ' || q[-1] == '\t')) q--;
    if (q > p) {
        xb_val v;
        if (rt_kw_word(p, "NEXT\0ALL\0REST\0FOR\0WHILE\0NOAPPEND\0NOMENU\0NOFOLLOW\0", (int *)0) >= 0) {
            if (ec) *ec = 36;
            return -INTERP_ERR_SYNTAX;
        }
        if (rt_kw_word(p, "RECORD\0", &len) == 0) p = ed_skip(p + len);
        if (q <= p || (uint32_t)(q - p) >= sizeof expr) { if (ec) *ec = 10; return -INTERP_ERR_SYNTAX; }
        rt_memcpy(expr, p, (uint32_t)(q - p)); expr[q - p] = 0;
        rc = xb_interp_eval(ip, expr, &v, ec);
        if (rc) return rc;
        if (v.t != XB_N) { if (ec) *ec = 27; return -INTERP_ERR_EVAL; }
        {
            double d = v.u.n;
            if (!(d >= 1.0 && d <= (double)wa_nrec(env, f.area))) { if (ec) *ec = 5; return -INTERP_ERR_EVAL; }
            n = (uint32_t)d;
        }
    }
    if (fields) {
        rc = ed_fields(t, fields, &f, ec);
        if (rc) return rc;
    } else {
        for (i = 0; i < (int)dbf_nfields(t) && i < ED_MAXF; i++) f.field[f.nf++] = (uint8_t)i;
    }
    if (n && wa_nav_goto(env, f.area, n) != NAV_OK) { if (ec) *ec = 5; return -INTERP_ERR_EVAL; }
    /* forms-append-b p6: EDIT on an empty table, End of file encountered. */
    if (wa_eof(env, f.area)) { if (ec) *ec = 4; return -INTERP_ERR_EVAL; }
    return ed_finish(ip, ed_run(ip, &f, ec), ec);
}

static int edit_cmd_hook(void *user, xb_interp *ip, const char *verb,
                         const char *args, int *ec)
{
    (void)user;
    if (ec) *ec = 0;
    switch (rt_kw_index(verb, "EDIT\0CHANGE\0APPEND\0")) {
    case 0: return ed_edit(ip, IBASE_STATUS_EDIT, args, ec);
    case 1: return ed_edit(ip, IBASE_STATUS_CHANGE, args, ec);
    case 2:
        /* APPEND BLANK and APPEND FROM belong to cmd/mutate.c. */
        if (*ed_skip(args)) return CMD_UNKNOWN;
        return ibase_edit_append(ip, IBASE_STATUS_APPEND, ec);
    default: return CMD_UNKNOWN;
    }
}

int edit_register(xb_interp *ip)
{
    return xb_interp_add_cmd_hook(ip, edit_cmd_hook, (void *)0);
}
