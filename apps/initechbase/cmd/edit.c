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
#include "ibase/textedit.h"

int edit_register(xb_interp *ip);

#define ED_MAXF 128

typedef struct {
    int area, mode, menu, nf;
    int append;               /* APPEND: past the last record is a new one */
    int bar;                  /* the status bar is shown on row 22 */
    int del;                  /* Ctrl-U toggled the shown record's mark */
    int top;                  /* the first field of the page shown */
    uint32_t at;              /* INSERT: the number the new record takes */
    uint8_t field[ED_MAXF];   /* descriptor index of each form row */
    uint32_t memo[ED_MAXF];   /* by descriptor: a new record's memo block,
                                 written, the record not yet pointing to it */
} edit_form;

/* The record number the form shows: INSERT's new record (forms-insert-a e1, e5;
 * forms-insert-b b6), or the current one, past the last at EOF(). */
static uint32_t ed_shown(xb_interp *ip, const edit_form *f)
{
    wa_env *env = xb_interp_env(ip);
    if (f->at) return f->at;
    return wa_eof(env, f->area) ? wa_nrec(env, f->area) + 1u : wa_recno(env, f->area);
}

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
    int del = f->at ? f->del : (wa_record_deleted(env, f->area) > 0) != (f->del != 0);
    if (!f->bar || !pal->status) return;
    pal->status(pal, f->mode | IBASE_STATUS_REPAINT | (del ? IBASE_STATUS_DEL : 0),
                t ? dbf_name(t) : "", ed_shown(ip, f), wa_nrec(env, f->area));
}

/* A page of fields runs from row 7 under the help box (row 1 without it)
 * to row 21, or to row 17 with the bar (forms-edit-wide x1, x5, x8;
 * edit-wide w4). */
static int ed_rows(const edit_form *f) { return (f->bar ? 17 : 21) - (f->menu ? 7 : 1) + 1; }
static int ed_fit(const edit_form *f)
{
    int n = f->nf - f->top, r = ed_rows(f);
    return n < r ? n : r;
}

/* Paint the form for the current record without its cells: the page, the
 * record number (STATUS OFF), the help box, the bar and the names of the
 * page's fields. Returns how many fields the page shows. */
static int ed_frame(xb_interp *ip, const edit_form *f)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    wa_env *env = xb_interp_env(ip);
    const set_state *ss = set_get_state(ip);
    dbf_table *t = wa_table(env, f->area);
    uint8_t std = ss ? (uint8_t)ss->color_standard : 0x07;
    int base = f->menu ? 7 : 1, n = ed_fit(f), r, i;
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
        uint32_t n = ed_shown(ip, f);
        rt_memcpy(line, "Record No.       ", 17);
        for (i = 16; i >= 10; i--) { line[i] = (char)('0' + n % 10u); n /= 10u; if (!n) break; }
        ed_paint(pal, 0, 0, line, 17);
        (void)pal_insert(pal, pal_insert(pal, -1));   /* cmd-m25: Ins beside it */
    }
    if (f->menu)
        for (r = 0; r < 6; r++) ed_paint(pal, r + 1, 0, ed_menu[r], 78);
    for (i = 0; i < n; i++) {
        const char *name = dbf_field(t, f->field[f->top + i])->name;
        ed_paint(pal, base + i, 0, name, (uint32_t)rt_strlen(name));
    }
    return n;
}

/* Show the page from field f->top: the frame, then the cells of its fields
 * with what has been typed in them. */
static void ed_page(xb_interp *ip, const edit_form *f)
{
    xb_ctx *ctx = xb_interp_ctx(ip);
    int base = f->menu ? 7 : 1, n = ed_frame(ip, f), i;
    for (i = 0; i < n && (uint32_t)(f->top + i) < ctx->ngets; i++) {
        xb_get *g = &ctx->gets[f->top + i];
        g->row = (uint8_t)(base + i);
        ibase_get_paint(ip, g);
    }
}

/* The form for the current record, or with `blank` for a record not yet
 * added: every field's cell is a pending GET, so what is typed on one page
 * stays pending on the others and Esc abandons it all (forms-edit-wide2
 * y1); the page from f->top is shown. A memo field's cell reads memo, with
 * text or without (forms-edit-types f1, forms-edit-memo k1). */
static int ed_show(xb_interp *ip, const edit_form *f, int blank, int *ec)
{
    dbf_table *t = wa_table(xb_interp_env(ip), f->area);
    int base = f->menu ? 7 : 1, i, rc;

    for (i = 0; i < f->nf; i++) {
        const dbf_field_t *fd = dbf_field(t, f->field[i]);
        /* A cell off the page takes its row when its page is shown. */
        int row = base + (i >= f->top && i < f->top + ed_fit(f) ? i - f->top : 0);
        if (fd->type == 'M') rc = ibase_get_memo(ip, row, 12, f->field[i], ec);
        else if (blank) rc = ibase_get_blank(ip, row, 12, fd->name, ec);
        else {
            const uint8_t *raw;
            uint16_t len, k = 0;
            rc = ibase_get_field(ip, row, 12, fd->name, ec);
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
    ed_page(ip, f);
    if (ec) *ec = 0;
    return INTERP_OK;
}

/* Store the record shown: its typed fields, then Ctrl-U's mark, written as
 * DELETE and RECALL write it (forms-edit-del u6: Ctrl-U, PgUp marks
 * record 3). */
static int ed_store(xb_interp *ip, int area, int *del, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    dbf_table *t = wa_table(env, area);
    uint32_t recno = wa_recno(env, area);
    int rc = ibase_gets_write(ip, ec);
    if (rc || !*del) return rc;
    *del = 0;
    rc = wa_record_deleted(env, area) > 0 ? dbf_recall(t, recno) : dbf_delete(t, recno);
    if (rc == DBF_OK) rc = dbf_flush(t);
    if (rc != DBF_OK) { if (ec) *ec = 0; return -INTERP_ERR_EVAL; }
    (void)wa_refresh(env, area, recno);
    return INTERP_OK;
}
static int ed_save(xb_interp *ip, edit_form *f, int *ec) { return ed_store(ip, f->area, &f->del, ec); }

/* A refused table write as the editors report it. */
static int ed_fail(int rc, int *ec)
{
    if (ec) *ec = rc == -DBF_ERR_NOMEM ? 43 : rc == -DBF_ERR_NOSPC ? 56 :
                  rc == -DBF_ERR_WRITE ? 1001 : 111;
    return -INTERP_ERR_EVAL;
}

/* Point the record just added at the memos written for it while it was a
 * blank form (forms-append-memo a5, a6: MEMO2 in block 4, record 2 points
 * to it). */
static int ed_point(xb_interp *ip, const edit_form *f, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    dbf_table *t = wa_table(env, f->area);
    uint32_t r = wa_recno(env, f->area);
    int i, any = 0, rc = DBF_OK;

    for (i = 0; rc == DBF_OK && i < f->nf; i++)
        if (f->memo[f->field[i]]) {
            rc = dbf_memo_point(t, r, f->field[i], f->memo[f->field[i]]);
            any = 1;
        }
    if (!any) return INTERP_OK;
    if (rc == DBF_OK) rc = dbf_flush(t);
    if (rc != DBF_OK) (void)dbf_reload_records(t);
    (void)wa_refresh(env, f->area, r);
    return rc == DBF_OK ? INTERP_OK : ed_fail(rc, ec);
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
    rc = ed_point(ip, f, ec);
    return rc ? rc : ed_save(ip, f, ec);
}

static int ed_step(int code);

/* Ctrl-Home on a memo cell edits the record's memo with the program
 * editor under "Edit: <field>" (forms-edit-memo k2, k3; include/ibase/textedit.h).
 * Ctrl-End or Ctrl-W stores the text as a new block of the .DBT, the record
 * pointing to it, as genuine III+ writes it (forms-edit-memo exports: block 3,
 * HELLOsentinel); Esc keeps the memo. The form comes back with what was
 * typed in it and the cursor on the memo cell (k4). On a record not yet
 * added (APPEND, INSERT) the editor starts empty and Ctrl-End writes the
 * text to the .DBT there and then, though the record is not added until
 * the form is saved: Esc leaves the block unused (forms-append-memo a2-a4,
 * block 3 HELLO), and the record saved points to it (a5, a6). A memo
 * typed counts as a change to the new record (not captured on its own).
 * Ctrl-Home elsewhere, or again on a new record's memo already written,
 * does nothing here: not yet captured. */
static int ed_memo(xb_interp *ip, edit_form *f, int blank, ibase_read_form *rf, int *ec)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    wa_env *env = xb_interp_env(ip);
    xb_ctx *ctx = xb_interp_ctx(ip);
    const xb_get *g = rf->cur < ctx->ngets ? &ctx->gets[rf->cur] : (const xb_get *)0;
    const char *name;
    char *buf;
    uint32_t len = 0;
    int rc, changed = 0;
    xb_val v;

    if (!g || g->kind != 4 || !pal->acquire) return INTERP_OK;
    if (blank && f->memo[g->field]) return INTERP_OK;
    name = dbf_field(wa_table(env, f->area), g->field)->name;
    v.t = XB_C;
    if (!blank) {
        rc = xb_interp_eval(ip, name, &v, ec);
        if (rc) return rc;
    }
    buf = (char *)pal->acquire(pal, 5001u);
    if (!buf) { if (ec) *ec = 43; return -INTERP_ERR_EVAL; }
    if (!blank && (v.t == XB_M || v.t == XB_C)) {
        len = v.u.c.len > 5000u ? 5000u : v.u.c.len;
        rt_memcpy(buf, v.u.c.p, len);
    }
    rc = ibase_text_edit(ip, name, buf, &len, 5000u, &changed);
    if (rc == INTERP_OK && changed && blank) {
        uint32_t block = 0;
        int drc = dbf_memo_append(wa_table(env, f->area), (const uint8_t *)buf, len, &block);
        if (drc == DBF_OK) { f->memo[g->field] = block; rf->any_change = 1; }
        else rc = ed_fail(drc, ec);
    } else if (rc == INTERP_OK && changed) {
        v.t = XB_C; v.u.c.p = buf; v.u.c.len = (uint16_t)len;
        rc = ibase_write_field(ip, f->area, wa_recno(env, f->area), g->field, &v, ec);
    }
    pal->release(pal, buf);
    if (rc) return rc;
    ed_page(ip, f);
    if (ec) *ec = 0;
    return INTERP_OK;
}

/* Read the form until a key leaves the record. F1, Ctrl-U and the pages
 * act inside it, and Ctrl-Home opens the memo editor. */
static int ed_read(xb_interp *ip, edit_form *f, int blank, ibase_read_form *rf, int *ec)
{
    for (;;) {
        int rc, step, rows = ed_rows(f);
        rf->lo = (uint32_t)f->top;
        rf->hi = (uint32_t)(f->top + ed_fit(f));
        if (rf->cur < rf->lo || rf->cur >= rf->hi) { rf->cur = rf->lo; rf->pos = 0; }
        rc = ibase_read_form_run(ip, rf, ec);
        if (rc) return rc;
        if (!rf->code) {
            if (rf->key == IBASE_KEY_F1) {
                /* F1 hides the help box, or brings it back: the page keeps
                 * its first field, the cells move with what has been typed
                 * in them and the cursor goes to the first (forms-edit-nav
                 * a2, forms-edit-wide x5, forms-edit-wide2 y3, y4). */
                f->menu = !f->menu;
                ed_page(ip, f);
                rf->cur = (uint32_t)f->top; rf->pos = 0;
            } else if (rf->key == 21) { f->del = !f->del; ed_status(ip, f); }
            else if (rf->key == IBASE_KEY_CTRLHOME) {
                rc = ed_memo(ip, f, blank, rf, ec);
                if (rc) return rc;
            }
            continue;
        }
        /* Past a page that is not the last, the next one, which starts
         * with the last field of this one (forms-edit-wide x2, x6;
         * forms-edit-wide2 y2, y6); before a page that is not the first,
         * the previous one (x4, x7). The cursor goes to the page's second
         * field either way. Past the record's ends, the record is left. */
        step = ed_step(rf->code);
        if (step > 0 && f->top + rows < f->nf) f->top += rows - 1;
        else if (step < 0 && f->top > 0) f->top = f->top > rows - 1 ? f->top - (rows - 1) : 0;
        else return INTERP_OK;
        ed_page(ip, f);
        rf->cur = (uint32_t)f->top + 1u; rf->pos = 0;
    }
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
        f->del = 0; f->top = 0;
        rt_memset(f->memo, 0, sizeof f->memo);
        if (blank && wa_nrec(env, f->area) &&
            (wa_nav_go_bottom(env, f->area) != NAV_OK || wa_nav_skip(env, f->area, 1) != NAV_OK))
            return INTERP_OK;
        rc = ed_show(ip, f, blank, ec);
        rf.enter_ends = blank;
        if (rc == INTERP_OK) rc = ed_read(ip, f, blank, &rf, ec);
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
    if (pal->paint) {
        const xb_ctx *x = xb_interp_ctx(ip);
        /* Under SCOREBOARD ON row 0 is its own again (cmd-m25 back). */
        if (!x->set_status && !x->scoreboard_off) (void)pal->paint(pal, 0, 0, "                                                                                ", 80);
        (void)pal->paint(pal, 0, 0, "", 0);
    }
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
static int ed_fields(const dbf_table *t, const char *p, uint8_t *field, int *nf, int *ec)
{
    *nf = 0;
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
        if (*nf < ED_MAXF) field[(*nf)++] = (uint8_t)found;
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
        rc = ed_fields(t, fields, f.field, &f.nf, ec);
        if (rc) return rc;
    } else {
        for (i = 0; i < (int)dbf_nfields(t) && i < ED_MAXF; i++) f.field[f.nf++] = (uint8_t)i;
    }
    if (n && wa_nav_goto(env, f.area, n) != NAV_OK) { if (ec) *ec = 5; return -INTERP_ERR_EVAL; }
    /* forms-append-b p6: EDIT on an empty table, End of file encountered. */
    if (wa_eof(env, f.area)) { if (ec) *ec = 4; return -INTERP_ERR_EVAL; }
    return ed_finish(ip, ed_run(ip, &f, ec), ec);
}

/* Make record k a new blank one as INSERT does (forms-insert-a e3, e6;
 * forms-insert-b b5; forms-insert-memo b8): the records from k move down
 * one with their marks and memo pointers (dbf_insert_blank), and record k
 * is blank and unmarked. A refused write leaves the table as it was. */
static int ed_gap(xb_interp *ip, int area, uint32_t k, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    dbf_table *t = wa_table(env, area);
    int rc = dbf_insert_blank(t, k);

    if (rc == DBF_OK) rc = dbf_flush(t);
    if (rc != DBF_OK) (void)dbf_reload_records(t);
    (void)wa_refresh(env, area, k);
    wa_nav_reset(area);
    if (rc == DBF_OK && wa_nav_goto(env, area, k) != NAV_OK) rc = -DBF_ERR_IO;
    return rc == DBF_OK ? INTERP_OK : ed_fail(rc, ec);
}

/* Place INSERT's record: at k, or with an index open at the end, as APPEND
 * BLANK places one (forms-insert-b b7: record 7, in key order), and at
 * the end past the last record (b6, b7: record 6). */
static int ed_place(xb_interp *ip, const edit_form *f, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    int rc;
    if (!wa_index_count(env, f->area) && f->at <= wa_nrec(env, f->area))
        return ed_gap(ip, f->area, f->at, ec);
    rc = ibase_do(ip, "APPEND BLANK");
    if (rc && ec) *ec = ibase_last_error(ip);
    return rc;
}

/* INSERT [BLANK] [BEFORE]: a new record after the current one, or before
 * it (forms-insert-a e1-e6, forms-insert-b b1-b7). The form shows Rec:
 * k/count for the number it will take. Every key that saves inserts the
 * record, typed in or not (b1), and leaves, PgDn too (b4); Esc inserts
 * nothing and leaves on record k (b2, b3). BLANK inserts a blank record
 * with no form (e4). In a table with a memo field the records move with
 * their memo pointers (forms-insert-memo b8). */
static int ed_insert(xb_interp *ip, const char *args, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    edit_form f;
    ibase_read_form rf;
    dbf_table *t;
    const char *p = ed_skip(args);
    int blank = 0, len, rc, i;

    rc = xb_interp_ensure_table(ip, ec);
    if (rc <= 0) return rc < 0 ? rc : INTERP_OK;
    rt_memset(&f, 0, sizeof f);
    f.area = wa_selected(env); f.mode = IBASE_STATUS_INSERT; f.menu = 1;
    f.bar = xb_interp_ctx(ip)->set_status;
    t = wa_table(env, f.area);
    if (rt_kw_word(p, "BLANK\0", &len) == 0) { blank = 1; p = ed_skip(p + len); }
    if (rt_kw_word(p, "BEFORE\0", &len) == 0) { f.at = 1u; p = ed_skip(p + len); }
    if (*p) { if (ec) *ec = 10; return -INTERP_ERR_SYNTAX; }
    f.at = wa_eof(env, f.area) ? wa_nrec(env, f.area) + 1u
                               : wa_recno(env, f.area) + (f.at ? 0u : 1u);
    if (blank) {
        rc = ed_place(ip, &f, ec);
        if (rc == INTERP_OK && ec) *ec = 0;
        return rc;
    }
    for (i = 0; i < (int)dbf_nfields(t) && i < ED_MAXF; i++) f.field[f.nf++] = (uint8_t)i;
    rt_memset(&rf, 0, sizeof rf);
    rf.defer = 1;
    rc = ed_show(ip, &f, 1, ec);
    if (rc == INTERP_OK) rc = ed_read(ip, &f, 1, &rf, ec);
    if (rc == INTERP_OK && rf.code != 12) {
        rc = ed_place(ip, &f, ec);
        if (rc == INTERP_OK) rc = ed_point(ip, &f, ec);
        if (rc == INTERP_OK) rc = ed_save(ip, &f, ec);
    } else if (rc == INTERP_OK && f.at <= wa_nrec(env, f.area))
        (void)wa_nav_goto(env, f.area, f.at);
    ibase_gets_clear(ip);
    return ed_finish(ip, rc, ec);
}

/* ---- BROWSE ---------------------------------------------------------- */

/* BROWSE's help box: the record form's frame with its own rows 2-5
 * (forms-browse-a r1, screen-mint browse). */
static const char br_menu[4][79] = {
    "\xBA CURSOR   <-- --> \xBA         UP   DOWN   \xBA    DELETE    \xBA Insert Mode:  Ins  \xBA",
    "\xBA  Char:     \x1B  \x1A  \xBA Record:  \x18     \x19    \xBA Char:   Del  \xBA Exit:        ^End  \xBA",
    "\xBA  Field: Home End \xBA Page:  PgUp  PgDn   \xBA Field:  ^Y   \xBA Abort:        Esc  \xBA",
    "\xBA  Pan:     ^\x1B ^\x1A  \xBA Help:   F1          \xBA Record: ^U   \xBA Set Options: ^Home \xBA",
};

typedef struct {
    int area, menu, nf, del;
    int adding;               /* the row past the last record is a new one */
    int row;                  /* the current record's row below the first */
    uint32_t top;             /* the record on the first row */
    uint8_t field[ED_MAXF];   /* descriptor index of each column */
    uint8_t col[ED_MAXF];     /* its first screen column */
    uint8_t width[ED_MAXF];   /* its width: the wider of name and cells */
} br_form;

/* Records run from row 8 under the help box (row 2 without it) to row 18,
 * under a heading row (forms-browse-a r1, r6; forms-browse-c t1: eleven
 * records, rows 19-21 blank). Down on the last row moves the records up
 * one (t2, t3); PgDn and PgUp move them a window less one (t4-t6). */
static int br_first(const br_form *f) { return f->menu ? 8 : 2; }
static int br_rows(const br_form *f) { return 19 - br_first(f); }
static int br_low(const br_form *f) { return br_rows(f) - 1; }

/* A cell's width as its GET shows it: a date takes eight cells and a memo
 * four (memo). */
static int br_cells(const dbf_field_t *fd)
{
    if (fd->type == 'D') return 8;
    if (fd->type == 'M') return 4;
    return fd->field_len;
}

/* The columns: each field as wide as the wider of its name and its cells,
 * one blank between them, while they fit in 80 (forms-browse-a r1:
 * NAME------ CITY-------- BAL-----). */
static void br_layout(const dbf_table *t, br_form *f)
{
    int i, n = 0, col = 0;
    for (i = 0; i < f->nf; i++) {
        const dbf_field_t *fd = dbf_field(t, f->field[i]);
        int w = (int)rt_strlen(fd->name), c = br_cells(fd);
        if (c > w) w = c;
        if (col + w > 80) break;
        f->field[n] = f->field[i]; f->col[n] = (uint8_t)col; f->width[n] = (uint8_t)w;
        n++; col += w + 1;
    }
    f->nf = n;
}

/* The bar reads BROWSE under STATUS OFF too, with Rec: n/count, EOF/count
 * on the new record and Del while the record is marked (forms-browse-a
 * r1, forms-browse-b s5, s6). */
static void br_status(xb_interp *ip, const br_form *f)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    wa_env *env = xb_interp_env(ip);
    dbf_table *t = wa_table(env, f->area);
    uint32_t n = wa_nrec(env, f->area);
    int del = f->adding ? f->del : (wa_record_deleted(env, f->area) > 0) != (f->del != 0);
    if (!pal->status) return;
    pal->status(pal, IBASE_STATUS_BROWSE | IBASE_STATUS_REPAINT | (del ? IBASE_STATUS_DEL : 0),
                t ? dbf_name(t) : "", f->adding ? n + 1u : wa_recno(env, f->area), n);
}

/* Row 24 says what the keys do, centred: View and edit fields., or Add
 * new records. on a new record (forms-browse-a r1, forms-browse-b s6). */
static void br_say(xb_interp *ip, const br_form *f, uint8_t std)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    const char *s = f->adding ? "Add new records." : "View and edit fields.";
    uint32_t n = rt_strlen(s);
    char line[80];
    rt_memset(line, ' ', sizeof line);
    rt_memcpy(line + (80u - n) / 2u, s, n);
    if (pal->set_attr) pal->set_attr(pal, std);
    ed_paint(pal, 24, 0, line, 80);
}

/* Declare the cells of the record the area is on (blank: a new one) on
 * screen row `row`, as the record form's (forms-browse-c t2: an empty
 * number shows its point). */
static int br_cells_get(xb_interp *ip, const br_form *f, int row, int blank, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    dbf_table *t = wa_table(env, f->area);
    int i, rc = INTERP_OK;
    for (i = 0; i < f->nf && rc == INTERP_OK; i++) {
        const dbf_field_t *fd = dbf_field(t, f->field[i]);
        if (fd->type == 'M') rc = ibase_get_memo(ip, row, f->col[i], f->field[i], ec);
        else if (blank) rc = ibase_get_blank(ip, row, f->col[i], fd->name, ec);
        else {
            const uint8_t *raw;
            uint16_t len, k = 0;
            rc = ibase_get_field(ip, row, f->col[i], fd->name, ec);
            if (!rc && fd->type == 'N' &&
                dbf_field_bytes(t, wa_recno(env, f->area), fd, &raw, &len) == DBF_OK) {
                while (k < len && raw[k] == ' ') k++;
                if (k == len) {
                    xb_ctx *ctx = xb_interp_ctx(ip);
                    ibase_get_empty(ip, &ctx->gets[ctx->ngets - 1u]);
                }
            }
        }
    }
    return rc;
}

/* Paint everything but the current record's cells: the page, the help
 * box, the heading, the other records in the standard colour (only the
 * current record's cells are in the enhanced one, forms-browse-a r1), the
 * bar and row 24. Leaves the area on the current record. */
static int br_paint(xb_interp *ip, const br_form *f, int all, int *ec)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    wa_env *env = xb_interp_env(ip);
    xb_ctx *ctx = xb_interp_ctx(ip);
    const set_state *ss = set_get_state(ip);
    dbf_table *t = wa_table(env, f->area);
    uint8_t std = ss ? (uint8_t)ss->color_standard : 0x07;
    uint32_t cur = wa_recno(env, f->area);
    int cur_eof = wa_eof(env, f->area), first = br_first(f), r, i, rc = INTERP_OK;
    char line[80];

    br_status(ip, f);
    rt_memset(line, ' ', sizeof line);
    if (pal->set_attr) pal->set_attr(pal, std);
    for (r = 0; r < 25; r++) if (r != 22) ed_paint(pal, r, 0, line, 80);
    if (f->menu) {
        ed_paint(pal, 1, 0, ed_menu[0], 78);
        for (r = 0; r < 4; r++) ed_paint(pal, r + 2, 0, br_menu[r], 78);
        ed_paint(pal, 6, 0, ed_menu[5], 78);
    }
    for (i = 0; i < f->nf; i++) {
        const char *name = dbf_field(t, f->field[i])->name;
        uint32_t k = rt_strlen(name);
        rt_memset(line, '-', f->width[i]);
        rt_memcpy(line, name, k);
        ed_paint(pal, first - 1, f->col[i], line, f->width[i]);
    }
    if (wa_nav_goto(env, f->area, f->top) == NAV_OK) {
        for (r = 0; r < br_rows(f) && !wa_eof(env, f->area) && rc == INTERP_OK; r++) {
            if (all || r != f->row || f->adding) {
                uint32_t g, g0 = ctx->ngets;
                rc = br_cells_get(ip, f, first + r, 0, ec);
                if (pal->set_attr) pal->set_attr(pal, std);
                for (g = g0; g < ctx->ngets; g++)
                    ed_paint(pal, ctx->gets[g].row, ctx->gets[g].col,
                             ctx->gets[g].buf, (uint32_t)ctx->gets[g].width);
                ibase_gets_trim(ip, g0);
            }
            if (wa_nav_skip(env, f->area, 1) != NAV_OK) break;
        }
    }
    if (cur_eof) {
        if (wa_nrec(env, f->area)) {
            (void)wa_nav_go_bottom(env, f->area);
            (void)wa_nav_skip(env, f->area, 1);
        }
    } else (void)wa_nav_goto(env, f->area, cur);
    br_say(ip, f, std);
    return rc;
}

/* The current record's cells, on its row. */
static int br_show(xb_interp *ip, br_form *f, int *ec)
{
    int rc = br_paint(ip, f, 0, ec);
    if (rc == INTERP_OK) rc = br_cells_get(ip, f, br_first(f) + f->row, f->adding, ec);
    return rc;
}

/* Down past the last record asks on row 23 (forms-browse-a r3); Y adds
 * records (forms-browse-b s6), any other key does not (forms-browse-a r4). */
static int br_ask_add(xb_interp *ip)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    static const char q[] = " ===> Add new records? (Y/N) ";
    int k;
    /* Bright from column 25 to 53, the cursor after it (r3). */
    if (pal->message) pal->message(pal, 25, 0x0F, q, sizeof q - 1u, 54);
    k = ibase_get_read_key(pal);
    if (pal->message) pal->message(pal, 0, 0x07, "", 0, 0);
    return k == 'Y' || k == 'y';
}

/* The record below the current one: Down holds the cursor at row 18 while
 * more records follow (forms-browse-c t2, t3). */
static void br_down_row(br_form *f, wa_env *env)
{
    if (f->row < br_low(f)) { f->row++; return; }
    if (wa_nav_goto(env, f->area, f->top) == NAV_OK && wa_nav_skip(env, f->area, 1) == NAV_OK)
        f->top = wa_recno(env, f->area);
}

/* Put record `target` on the screen: the current record, its row the
 * count of records from the first row to it. */
static void br_place(br_form *f, wa_env *env, uint32_t target)
{
    int r = 0;
    if (wa_nav_goto(env, f->area, f->top) == NAV_OK)
        while (wa_recno(env, f->area) != target && r < br_rows(f) - 1 &&
               wa_nav_skip(env, f->area, 1) == NAV_OK && !wa_eof(env, f->area)) r++;
    f->row = r;
    (void)wa_nav_goto(env, f->area, target);
}

/* The new record's row below the last record. */
static void br_to_new(br_form *f, wa_env *env)
{
    uint32_t last;
    (void)wa_nav_go_bottom(env, f->area);
    last = wa_recno(env, f->area);
    br_place(f, env, last);
    br_down_row(f, env);
    (void)wa_nav_go_bottom(env, f->area);
    (void)wa_nav_skip(env, f->area, 1);
    (void)last;
}

/* Store the record left with a save key: a new record is added only when
 * something was typed (forms-browse-b s7), then the cells and Ctrl-U's
 * mark, as the record form stores them. */
static int br_save(xb_interp *ip, br_form *f, const ibase_read_form *rf, int *ec)
{
    if (f->adding) {
        int rc;
        if (!rf->any_change) return INTERP_OK;
        rc = ibase_do(ip, "APPEND BLANK");
        if (rc) { if (ec) *ec = ibase_last_error(ip); return rc; }
    }
    return ed_store(ip, f->area, &f->del, ec);
}

/* The BROWSE loop. Down and Up move between records keeping the field,
 * Enter past the last field goes to the next record's first, PgDn and
 * PgUp move the records ten rows (forms-browse-c t4-t6), each storing the
 * record left; Ctrl-End and Ctrl-W store it and leave, Esc leaves without
 * it (forms-browse-b s2-s4). */
static int br_run(xb_interp *ip, br_form *f, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    xb_ctx *ctx = xb_interp_ctx(ip);
    ibase_read_form rf;
    int rc;

    rt_memset(&rf, 0, sizeof rf);
    rf.defer = 1;
    rf.browse = 1;
    for (;;) {
        int code, added;
        uint32_t cur;
        f->del = 0;
        rc = br_show(ip, f, ec);
        while (rc == INTERP_OK) {
            rf.lo = 0; rf.hi = ctx->ngets;
            rc = ibase_read_form_run(ip, &rf, ec);
            if (rc || rf.code) break;
            if (rf.key == IBASE_KEY_F1) {
                /* F1 hides the help box, the records move up with the
                 * cursor (forms-browse-a r6). */
                uint32_t i;
                f->menu = !f->menu;
                if (f->row > br_rows(f) - 1) {
                    cur = wa_recno(env, f->area);
                    if (wa_nav_goto(env, f->area, f->top) == NAV_OK &&
                        wa_nav_skip(env, f->area, f->row - (br_rows(f) - 1)) == NAV_OK)
                        f->top = wa_recno(env, f->area);
                    br_place(f, env, cur);
                }
                rc = br_paint(ip, f, 0, ec);
                for (i = 0; i < ctx->ngets; i++) {
                    ctx->gets[i].row = (uint8_t)(br_first(f) + f->row);
                    ibase_get_paint(ip, &ctx->gets[i]);
                }
            } else if (rf.key == 21) { f->del = !f->del; br_status(ip, f); }
        }
        code = rf.code;
        added = f->adding && code != 12 && rf.any_change;
        if (rc == INTERP_OK && code != 12) rc = br_save(ip, f, &rf, ec);
        ibase_gets_clear(ip);
        if (rc) return rc;
        rf.any_change = 0; rf.pos = 0;
        if (code == 12 || code == 14) return INTERP_OK;
        if (code == 15) rf.cur = 0;
        if (f->adding) {
            if (code == 5 || code == 15 || code == 7) {
                if (added) br_to_new(f, env);   /* the next new record */
                continue;
            }
            /* Up or PgUp from the new record: back to the records. */
            f->adding = 0;
            if (!added) { (void)wa_nav_go_bottom(env, f->area); br_place(f, env, wa_recno(env, f->area)); continue; }
            br_place(f, env, wa_recno(env, f->area));
        }
        cur = wa_recno(env, f->area);
        if (code == 5 || code == 15) {
            uint32_t next;
            if (wa_nav_skip(env, f->area, 1) != NAV_OK || wa_eof(env, f->area)) {
                (void)wa_nav_goto(env, f->area, cur);
                /* The question leaves the record's cells unlit (forms-browse-a r3). */
                rc = br_paint(ip, f, 1, ec);
                if (rc) return rc;
                if (br_ask_add(ip)) { f->adding = 1; br_to_new(f, env); }
                continue;
            }
            next = wa_recno(env, f->area);
            br_down_row(f, env);
            (void)wa_nav_goto(env, f->area, next);
        } else if (code == 4) {
            if (wa_nav_skip(env, f->area, -1) != NAV_OK || wa_bof(env, f->area)) {
                (void)wa_nav_goto(env, f->area, cur);
                continue;
            }
            if (f->row > 0) f->row--;
            else f->top = wa_recno(env, f->area);
        } else if (code == 7 || code == 6) {
            uint32_t target;
            int step = code == 7 ? br_rows(f) - 1 : 1 - br_rows(f);
            if (wa_nav_goto(env, f->area, f->top) != NAV_OK) continue;
            if (wa_nav_skip(env, f->area, step) != NAV_OK || wa_eof(env, f->area)) {
                /* PgDn with no record ten rows on keeps the page: not yet
                 * captured. */
                (void)wa_nav_goto(env, f->area, cur);
                continue;
            }
            if (wa_bof(env, f->area)) (void)wa_nav_goto(env, f->area, wa_recno(env, f->area));
            f->top = wa_recno(env, f->area);
            /* The cursor keeps its row, or takes the last record
             * (forms-browse-c t4-t6). */
            if (wa_nav_skip(env, f->area, f->row) != NAV_OK || wa_eof(env, f->area))
                (void)wa_nav_go_bottom(env, f->area);
            target = wa_recno(env, f->area);
            br_place(f, env, target);
        }
    }
}

/* BROWSE [FIELDS <list>]: the records as rows under the help box, the
 * current one's cells to edit (forms-browse-a, -b, -c). Its other phrases
 * are on the README's omission list (#36). */
static int br_browse(xb_interp *ip, const char *args, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    ibase_pal_t *pal = xb_interp_pal(ip);
    br_form f;
    dbf_table *t;
    const char *p = ed_skip(args);
    char line[80];
    int rc, i, len;

    rc = xb_interp_ensure_table(ip, ec);
    if (rc <= 0) return rc < 0 ? rc : INTERP_OK;
    rt_memset(&f, 0, sizeof f);
    f.area = wa_selected(env); f.menu = 1;
    t = wa_table(env, f.area);
    if (*p) {
        if (rt_kw_word(p, "FIELDS\0", &len) != 0) { if (ec) *ec = 36; return -INTERP_ERR_SYNTAX; }
        rc = ed_fields(t, p + len, f.field, &f.nf, ec);
        if (rc) return rc;
    } else {
        for (i = 0; i < (int)dbf_nfields(t) && i < ED_MAXF; i++) f.field[f.nf++] = (uint8_t)i;
    }
    br_layout(t, &f);
    if (!wa_nrec(env, f.area)) { if (ec) *ec = 4; return -INTERP_ERR_EVAL; }
    if (wa_eof(env, f.area)) (void)wa_nav_go_bottom(env, f.area);
    f.top = wa_recno(env, f.area);
    rc = br_run(ip, &f, ec);
    ibase_gets_clear(ip);
    /* BROWSE leaves the page clear (forms-browse-a r8, forms-browse-b s3). */
    rt_memset(line, ' ', sizeof line);
    for (i = 0; i < 25; i++) if (i != 22) ed_paint(pal, i, 0, line, 80);
    return ed_finish(ip, rc, ec);
}

static int edit_cmd_hook(void *user, xb_interp *ip, const char *verb,
                         const char *args, int *ec)
{
    (void)user;
    if (ec) *ec = 0;
    switch (rt_kw_index(verb, "EDIT\0CHANGE\0APPEND\0INSERT\0BROWSE\0")) {
    case 0: return ed_edit(ip, IBASE_STATUS_EDIT, args, ec);
    case 1: return ed_edit(ip, IBASE_STATUS_CHANGE, args, ec);
    case 2:
        /* APPEND BLANK and APPEND FROM belong to cmd/mutate.c. */
        if (*ed_skip(args)) return CMD_UNKNOWN;
        return ibase_edit_append(ip, IBASE_STATUS_APPEND, ec);
    case 3: return ed_insert(ip, args, ec);
    case 4: return br_browse(ip, args, ec);
    default: return CMD_UNKNOWN;
    }
}

int edit_register(xb_interp *ip)
{
    return xb_interp_add_cmd_hook(ip, edit_cmd_hook, (void *)0);
}
