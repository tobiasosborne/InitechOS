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
#include "ibase/format.h"

int edit_register(xb_interp *ip);

#define ED_MAXF 128

typedef struct {
    int area, mode, menu, nf;
    int append;               /* APPEND: past the last record is a new one */
    int bar;                  /* the status bar is shown on row 22 */
    int del;                  /* Ctrl-U toggled the shown record's mark */
    int top;                  /* the first field of the page shown */
    uint32_t at;              /* INSERT: the number the new record takes */
    uint32_t carry;           /* record carried into the new one */
    const char *only, *during; /* EDIT's FOR and WHILE conditions, or 0 */
    uint32_t left;            /* NEXT: the records still to show, 0 no limit */
    uint8_t field[ED_MAXF];   /* descriptor index of each form row */
    uint32_t memo[ED_MAXF];   /* by descriptor: a new record's memo block,
                                 written, the record not yet pointing to it */
    ibase_format fmt;         /* SET FORMAT TO's pages in place of the form */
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
        ibase_get_delims(ip, g);
    }
}

/* The form for the current record, or with `blank` for a record not yet
 * added: every field's cell is a pending GET, so what is typed on one page
 * stays pending on the others and Esc abandons it all (forms-edit-wide2
 * y1); the page from f->top is shown. A memo field's cell reads memo, with
 * text or without (forms-edit-types f1, forms-edit-memo k1). A field's
 * GET moves one column on for SET DELIMITERS ON's mark, and so does a memo's
 * cell (forms-set-a a5). */
static int ed_cells(xb_interp *ip, const edit_form *f, int blank, int *ec)
{
    dbf_table *t = wa_table(xb_interp_env(ip), f->area);
    const set_state *ss = set_get_state(ip);
    int i, rc;

    for (i = 0; i < f->nf; i++) {
        const dbf_field_t *fd = dbf_field(t, f->field[i]);
        /* A cell takes its row when its page is shown. */
        if (fd->type == 'M') rc = ibase_get_memo(ip, 0, ss && ss->delimiters ? 13 : 12, f->field[i], ec);
        else if (blank) rc = ibase_get_blank(ip, 0, 12, fd->name, ec);
        else {
            const uint8_t *raw;
            uint16_t len, k = 0;
            rc = ibase_get_field(ip, 0, 12, fd->name, ec);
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
    return INTERP_OK;
}
static void ed_restore_position(wa_env *env, int area, uint32_t current, int eof)
{
    if (eof) wa_nav_missing(env, area, current);
    else (void)wa_goto(env, area, current);
}

static int ed_format_page(xb_interp *ip, edit_form *f, int page, int blank, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    uint32_t source = blank ? f->carry : 0;
    if (source) wa_set_format_source(env, f->area, source);
    int rc = ibase_format_page(ip, &f->fmt, page, blank && !source, f->bar, ec);
    if (source) wa_set_format_source(env, f->area, 0);
    return rc;
}

static int ed_show(xb_interp *ip, edit_form *f, int blank, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    uint32_t source = blank ? f->carry : 0, current = wa_recno(env, f->area);
    int eof = wa_eof(env, f->area), rc = INTERP_OK;
    if (f->fmt.text) {
        ibase_format_restart(&f->fmt);
        ed_status(ip, f);
        return ed_format_page(ip, f, 0, blank, ec);
    }
    ibase_gets_quiet(1);
    if (source && wa_goto(env, f->area, source) != WA_OK) { if (ec) *ec = 29; rc = -INTERP_ERR_EVAL; }
    if (!rc) rc = ed_cells(ip, f, blank && !source, ec);
    if (source) ed_restore_position(env, f->area, current, eof);
    ibase_gets_quiet(0);
    if (rc) return rc;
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

/* A format can also edit memory variables and fields in another area.
 * The carried append has already stored the selected area's fields. */
static int ed_finish_carried(xb_interp *ip, int area, int *ec)
{
    xb_ctx *ctx = xb_interp_ctx(ip);
    for (unsigned i = 0; i < ctx->ngets; i++) {
        xb_get *g = &ctx->gets[i];
        if (g->area == area && (g->kind == 1 || g->kind == 5)) g->changed = 0;
    }
    return ibase_gets_write(ip, ec);
}

/* Add the record typed on a blank form, as APPEND BLANK adds one, then
 * store its cells (forms-append-a d3, forms-append-b p3 and p5). An
 * untouched form adds nothing (forms-append-a d4). */
static int ed_add(xb_interp *ip, edit_form *f, const ibase_read_form *rf, int *ec)
{
    int rc;
    if (f->carry) {
        rc = ibase_append_carried(ip, f->carry, f->memo, 0, ec);
        return rc ? rc : ed_finish_carried(ip, f->area, ec);
    }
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
    char *buf;
    uint32_t len;
    int rc;
    xb_val v;

    if (!g || g->kind != 4 || !pal->acquire) return INTERP_OK;
    if (blank && f->memo[g->field]) return INTERP_OK;
    if (blank && f->carry && g->area == f->area) {
        uint32_t current = wa_recno(env, f->area);
        int eof = wa_eof(env, f->area);
        if (wa_goto(env, f->area, f->carry) != WA_OK) {
            if (ec) *ec = 29;
            rc = -INTERP_ERR_EVAL;
        } else rc = ibase_memo_text(ip, g->area, g->field, 0, &buf, &len, ec);
        ed_restore_position(env, f->area, current, eof);
        if (rc) return rc;
    } else rc = ibase_memo_text(ip, g->area, g->field, blank, &buf, &len, ec);
    if (rc == INTERP_OK && buf && blank) {
        uint32_t block = 0;
        int drc = dbf_memo_append(wa_table(env, f->area), (const uint8_t *)buf, len, &block);
        if (drc == DBF_OK) { f->memo[g->field] = block; rf->any_change = 1; }
        else rc = ed_fail(drc, ec);
    } else if (rc == INTERP_OK && buf) {
        v.t = XB_C; v.u.c.p = buf; v.u.c.len = (uint16_t)len;
        rc = ibase_write_field(ip, g->area, wa_recno(env, g->area), g->field, &v, ec);
    }
    if (buf) pal->release(pal, buf);
    if (rc) return rc;
    if (f->fmt.text) return ed_format_page(ip, f, f->fmt.page, blank, ec);
    ed_page(ip, f);
    if (ec) *ec = 0;
    return INTERP_OK;
}

/* Read the form until a key leaves the record. F1, Ctrl-U and the pages
 * act inside it, and Ctrl-Home opens the memo editor. */
static int ed_read(xb_interp *ip, edit_form *f, int blank, ibase_read_form *rf, int *ec)
{
    for (;;) {
        int rc, step, rows = ed_rows(f), page = f->fmt.page;
        rf->page = f->fmt.text != 0;
        rf->lo = rf->page ? f->fmt.get[page] : (uint32_t)f->top;
        rf->hi = rf->page ? f->fmt.get[page + 1] : (uint32_t)(f->top + ed_fit(f));
        if (rf->cur < rf->lo || rf->cur >= rf->hi) { rf->cur = rf->lo; rf->pos = 0; }
        rc = ibase_read_form_run(ip, rf, ec);
        if (rc) return rc;
        if (!rf->code) {
            if (rf->key == IBASE_KEY_F1 && f->fmt.text) { }   /* forms-r04 f1 */
            else if (rf->key == IBASE_KEY_F1) {
                /* F1 hides the help box, or brings it back: the page keeps
                 * its first field, the cells move with what has been typed
                 * in them and the cursor goes to the first (forms-edit-nav
                 * a2, forms-edit-wide x5, forms-edit-wide2 y3, y4). */
                f->menu = !f->menu;
                xb_interp_ctx(ip)->menu_off = !f->menu;  /* the next editor too (forms-menu-b) */
                ed_page(ip, f);
                rf->cur = (uint32_t)f->top; rf->pos = 0;
            } else if (rf->key == 21) {
                /* Not on a record not yet added (forms-app-a a1, a7). */
                if (!blank) { f->del = !f->del; ed_status(ip, f); }
            }
            else {   /* Ctrl-Home, or Ctrl-PgDn (forms-edit-memo2 m3) */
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
        if (rf->page) {
            page += step;
            if (!step || page < 0 || page >= f->fmt.pages) return INTERP_OK;
            rc = ed_format_page(ip, f, page, blank, ec);
            if (rc) return rc;
            rf->cur = f->fmt.get[page]; rf->pos = 0;
            continue;
        }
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

/* Whether the current record is shown: 1, 0 when FOR passes it over, -1
 * when WHILE ends the command on it. */
static int ed_wanted(xb_interp *ip, const edit_form *f, int *out, int *ec)
{
    int rc = INTERP_OK, t = 1;
    if (f->during) rc = xb_interp_cond(ip, f->during, &t, ec);
    if (rc == INTERP_OK && !t) { *out = -1; return rc; }
    if (rc == INTERP_OK && f->only) rc = xb_interp_cond(ip, f->only, &t, ec);
    *out = t != 0;
    return rc;
}
/* Go `step` records on from the one left, over those FOR passes. *more is 0
 * when the command ends: past either end of the table, on the record after
 * NEXT's last (forms-scope-a a2, forms-scope-b b6), or on the one WHILE
 * refuses (b4). PgUp goes back past where REST or NEXT began (b2, b5). */
static int ed_move(xb_interp *ip, edit_form *f, int step, int *more, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    int rc, shown = 0;
    *more = 0;
    while (!shown) {
        (void)wa_nav_skip(env, f->area, step);
        if (step < 0 ? wa_bof(env, f->area) : wa_eof(env, f->area)) return INTERP_OK;
        if (step > 0 && f->left && !--f->left) return INTERP_OK;
        rc = ed_wanted(ip, f, &shown, ec);
        if (rc) return rc;
        if (shown < 0) return INTERP_OK;
    }
    *more = 1;
    return INTERP_OK;
}

/* The form loop. Returns INTERP_OK when the operator leaves the editor.
 * Typed fields and Ctrl-U's mark are stored only when the record is left
 * with a save key; Esc and Ctrl-Q abandon them (forms-edit-move m3,
 * forms-edit-keys c2, forms-edit-del u6). Before the first record the
 * editor leaves at BOF() (forms-edit-ends b1); past the last EDIT leaves at
 * EOF() (b3) and APPEND shows a blank form for a new record
 * (forms-append-a d1-d3), from which PgUp goes back to the last record
 * (forms-append-b p3) and any other exit leaves on it (p1, p4; d4). */
static int ed_records(xb_interp *ip, edit_form *f, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    ibase_read_form rf;
    int rc, step, blank = f->append;

    rt_memset(&rf, 0, sizeof rf);
    rf.defer = 1;
    for (;;) {
        f->del = 0; f->top = 0; f->carry = 0;
        rt_memset(f->memo, 0, sizeof f->memo);
        if (blank && wa_nrec(env, f->area)) {
            if (wa_nav_go_bottom(env, f->area) != NAV_OK) return INTERP_OK;
            /* APPEND inherits the last physical record even under an index
             * (forms-carry-c). Navigation still follows the active order. */
            if (xb_interp_ctx(ip)->carry) f->carry = wa_nrec(env, f->area);
            if (wa_nav_skip(env, f->area, 1) != NAV_OK) return INTERP_OK;
        }
        rc = ed_show(ip, f, blank, ec);
        rf.enter_ends = blank;
        if (rc == INTERP_OK) rc = ed_read(ip, f, blank, &rf, ec);
        if (rc == INTERP_OK) {
            if (rf.code != 12) rc = blank ? ed_add(ip, f, &rf, ec) : ed_save(ip, f, ec);
            else if (!blank && f->del) wa_toggle_cached_delete(env, f->area);
        }
        ibase_gets_clear(ip);
        if (rc) return rc;
        step = ed_step(rf.code);
        if (blank) {
            int added = rf.code != 12 && (rf.any_change || f->carry);
            if (step > 0 && added) { /* the next new record */ }
            else {
                if (!added && wa_nrec(env, f->area)) (void)wa_nav_go_bottom(env, f->area);
                if (step >= 0 || !wa_nrec(env, f->area)) return INTERP_OK;
                /* PgUp goes back to the last record added, not to the last
                 * in the index's order (forms-set-c c7). */
                (void)wa_nav_goto(env, f->area, wa_nrec(env, f->area));
                blank = 0;
            }
        } else {
            int more;
            if (!step) return INTERP_OK;
            rc = ed_move(ip, f, step, &more, ec);
            if (rc) return rc;
            if (!more) {
                if (!f->append || step < 0) return INTERP_OK;
                blank = 1;
            }
        }
        rf.cur = 0; rf.pos = 0; rf.any_change = 0;
    }
}

static int ed_run(xb_interp *ip, edit_form *f, int *ec)
{
    int rc = ibase_format_begin(ip, &f->fmt, ec);
    if (rc < 0) return rc;
    rc = ed_records(ip, f, ec);
    ibase_format_end(ip, &f->fmt);
    return rc;
}

/* The editors leave the form on the screen; the dot prompt takes the
 * bottom row without scrolling (forms-edit-nav a5, forms-edit-ends b1/b3,
 * forms-edit-keys c1, forms-append-a d4). */
static int ed_finish(xb_interp *ip, int rc, int *ec)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    /* A format's error is told where the format stopped (forms-r04). */
    if (pal->paint && !xb_interp_ctx(ip)->fault_line[0]) {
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
    f.area = wa_selected(env); f.mode = status_mode; f.menu = !xb_interp_ctx(ip)->menu_off; f.append = 1;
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

/* Split a command's text (copied into buf) at its clause words, listed as
 * rt_kw_word lists them: clause[k] is what follows word k, head what stands
 * before the first. The words may come in any order (forms-scope-a a6) and
 * count only outside quotes and parentheses. */
static int ed_clauses(const char *args, char *buf, uint32_t cap, const char *words, int n,
                      char **clause, char **head, int *ec)
{
    char *q, *e, **into = head, quote = 0;
    int i, depth = 0, len = 0;
    uint32_t k;

    args = ed_skip(args);
    k = rt_strlen(args);
    if (k >= cap) { if (ec) *ec = 10; return -INTERP_ERR_SYNTAX; }
    rt_memcpy(buf, args, k + 1u);
    for (i = 0; i < n; i++) clause[i] = 0;
    *head = buf;
    for (q = buf; ; q++) {
        int word = -1, end = !*q;
        if (!end && quote) { if (*q == quote) quote = 0; continue; }
        if (*q == '"' || *q == '\'' || *q == '[') { quote = *q == '[' ? ']' : *q; continue; }
        if (*q == '(') depth++;
        else if (*q == ')') depth--;
        else if (!end && !depth && (q == buf || q[-1] == ' ' || q[-1] == '\t'))
            word = rt_kw_word(q, words, &len);
        if (!end && word < 0) continue;
        /* The clause before ends here, without its trailing blanks. */
        for (e = q; e > *into && (e[-1] == ' ' || e[-1] == '\t'); e--) { }
        if (e == *into) *into = (char *)"";
        else *e = 0;
        if (end) return INTERP_OK;
        for (q += len; *q == ' ' || *q == '\t'; q++) { }
        into = &clause[word];
        *into = q--;
    }
}

/* EDIT and CHANGE [<expN>] [ALL | REST | NEXT <expN> | RECORD <expN>]
 * [FIELDS <list>] [FOR <expL>] [WHILE <expL>] (forms-scope-a, -b). FOR on
 * its own takes the whole table, WHILE begins at the current record; a bare
 * number only says where to begin (forms-edit-nav). When no record is to be
 * shown nothing is painted, and there is no message (forms-scope-b b7). */
static int ed_edit(xb_interp *ip, int mode, const char *args, int *ec)
{
    enum { EC_FIELDS, EC_ALL, EC_REST, EC_NEXT, EC_RECORD, EC_FOR, EC_WHILE, EC_N };
    wa_env *env = xb_interp_env(ip);
    edit_form f;
    dbf_table *t;
    char text[256], *clause[EC_N], *head;
    const char *number;
    int rc, i, shown = 1;

    rc = xb_interp_ensure_table(ip, ec);
    if (rc <= 0) return rc < 0 ? rc : INTERP_OK;
    rt_memset(&f, 0, sizeof f);
    f.area = wa_selected(env); f.mode = mode; f.menu = !xb_interp_ctx(ip)->menu_off;
    f.bar = xb_interp_ctx(ip)->set_status;
    t = wa_table(env, f.area);

    rc = ed_clauses(args, text, sizeof text, "FIELDS\0ALL\0REST\0NEXT\0RECORD\0FOR\0WHILE\0",
                    EC_N, clause, &head, ec);
    if (rc) return rc;
    f.only = clause[EC_FOR]; f.during = clause[EC_WHILE];
    if ((clause[EC_ALL] && *clause[EC_ALL]) || (clause[EC_REST] && *clause[EC_REST]) ||
        rt_kw_word(head, "NOAPPEND\0NOMENU\0NOFOLLOW\0", (int *)0) >= 0) {
        const char *q = clause[EC_ALL] && *clause[EC_ALL] ? clause[EC_ALL] :
                        clause[EC_REST] && *clause[EC_REST] ? clause[EC_REST] : head;
        xb_interp_ctx(ip)->error_tail = rt_strlen(q);   /* forms-scope-d d3 */
        if (ec) *ec = 36;
        return -INTERP_ERR_SYNTAX;
    }
    if ((f.only && !*f.only) || (f.during && !*f.during)) { if (ec) *ec = 10; return -INTERP_ERR_SYNTAX; }
    if (clause[EC_FIELDS]) {
        rc = ed_fields(t, clause[EC_FIELDS], f.field, &f.nf, ec);
        if (rc) return rc;
        for (i = 0; i < f.nf; ++i)
            if (!wa_field_visible(env,f.area,f.field[i])) { if (ec) *ec=12; return -INTERP_ERR_EVAL; }
    } else {
        for (i = 0; i < (int)dbf_nfields(t) && i < ED_MAXF; i++)
            if (wa_field_visible(env,f.area,i)) f.field[f.nf++] = (uint8_t)i;
    }
    if (!f.nf) { if (ec) *ec=47; return -INTERP_ERR_EVAL; }
    number = clause[EC_NEXT] ? clause[EC_NEXT] : clause[EC_RECORD] ? clause[EC_RECORD] : *head ? head : 0;
    if (number) {
        xb_val v;
        if (!*number) { if (ec) *ec = 10; return -INTERP_ERR_SYNTAX; }
        rc = xb_interp_eval(ip, number, &v, ec);
        if (rc && number == head && ec && *ec == 12) {   /* a word, not a number (forms-scope-d d4) */
            xb_interp_ctx(ip)->error_tail = rt_strlen(head);
            *ec = 36;
        }
        if (rc) return rc;
        if (v.t != XB_N) { if (ec) *ec = 27; return -INTERP_ERR_EVAL; }
        if (clause[EC_NEXT]) {
            if (!(v.u.n >= 1.0)) return INTERP_OK;
            f.left = v.u.n > 1e9 ? 0 : (uint32_t)v.u.n;
        } else {
            if (!(v.u.n >= 1.0 && v.u.n <= (double)wa_nrec(env, f.area)) ||
                wa_nav_goto(env, f.area, (uint32_t)v.u.n) != NAV_OK) {
                if (ec) *ec = 5;
                return -INTERP_ERR_EVAL;
            }
            if (clause[EC_RECORD]) f.left = 1;
        }
    } else if (clause[EC_ALL] || (f.only && !f.during && !clause[EC_REST])) (void)wa_nav_go_top(env, f.area);
    /* Past the last record EDIT begins on the last (forms-app-c c5); on an
     * empty table it is End of file encountered. (forms-append-b p6). */
    if (wa_eof(env, f.area) && wa_nrec(env, f.area)) (void)wa_nav_go_bottom(env, f.area);
    if (wa_eof(env, f.area)) { if (ec) *ec = 4; return -INTERP_ERR_EVAL; }
    rc = ed_wanted(ip, &f, &shown, ec);
    if (rc == INTERP_OK && !shown) rc = ed_move(ip, &f, 1, &shown, ec);
    if (rc) return rc;
    if (shown <= 0) { if (ec) *ec = 0; return INTERP_OK; }
    return ed_finish(ip, ed_run(ip, &f, ec), ec);
}

/* Make record k a new blank one as INSERT does (forms-insert-a e3, e6;
 * forms-insert-b b5; forms-insert-memo b8): the records from k move down
 * one with their marks and memo pointers (dbf_insert_blank), and record k
 * is blank and unmarked. A refused write leaves the table as it was. */
static int ed_gap(xb_interp *ip, const edit_form *f, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    int area = f->area, code = 0;
    uint32_t k = f->at;
    dbf_table *t = wa_table(env, area);
    int rc = dbf_insert_blank(t, k);

    if (rc == DBF_OK && f->carry) code = ibase_fill_carried(ip, f->carry, k, f->memo);
    if (rc == DBF_OK && !code) rc = dbf_flush(t);
    if (rc != DBF_OK || code) (void)dbf_reload_records(t);
    (void)wa_refresh(env, area, k);
    wa_nav_reset(area);
    if (code) { if (ec) *ec = code; return -INTERP_ERR_EVAL; }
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
        return ed_gap(ip, f, ec);
    if (f->carry) return ibase_append_carried(ip, f->carry, f->memo, 0, ec);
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
    f.area = wa_selected(env); f.mode = IBASE_STATUS_INSERT; f.menu = !xb_interp_ctx(ip)->menu_off;
    f.bar = xb_interp_ctx(ip)->set_status;
    t = wa_table(env, f.area);
    /* Genuine III+ accepts either order (forms-insert-c). */
    int before = 0;
    for (int i = 0; i < 2; i++) {
        int word = rt_kw_word(p, "BLANK\0BEFORE\0", &len);
        if (word == 0 && !blank) blank = 1;
        else if (word == 1 && !before) before = 1;
        else break;
        p = ed_skip(p + len);
    }
    if (*p) { if (ec) *ec = 10; return -INTERP_ERR_SYNTAX; }
    f.at = wa_eof(env, f.area) || wa_index_count(env, f.area)
        ? wa_nrec(env, f.area) + 1u : wa_recno(env, f.area) + (before ? 0u : 1u);
    if (blank) {
        rc = ed_place(ip, &f, ec);
        if (rc == INTERP_OK && ec) *ec = 0;
        return rc;
    }
    if (xb_interp_ctx(ip)->carry) f.carry = f.at - 1u;
    for (i = 0; i < (int)dbf_nfields(t) && i < ED_MAXF; i++) f.field[f.nf++] = (uint8_t)i;
    rt_memset(&rf, 0, sizeof rf);
    rf.defer = 1;
    rc = ibase_format_begin(ip, &f.fmt, ec);
    if (rc < 0) return rc;
    rc = ed_show(ip, &f, 1, ec);
    if (rc == INTERP_OK) rc = ed_read(ip, &f, 1, &rf, ec);
    ibase_format_end(ip, &f.fmt);
    if (rc == INTERP_OK && rf.code != 12) {
        rc = ed_place(ip, &f, ec);
        if (rc == INTERP_OK && f.carry) rc = ed_finish_carried(ip, f.area, ec);
        if (rc == INTERP_OK && !f.carry) rc = ed_point(ip, &f, ec);
        if (rc == INTERP_OK && !f.carry) rc = ed_save(ip, &f, ec);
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
    int area, menu, del;
    int adding;               /* the row past the last record is a new one */
    int row;                  /* the current record's row below the first */
    uint32_t top;             /* the record on the first row */
    uint32_t carry;           /* record carried into a new row */
    int nf;                   /* the fields listed */
    uint8_t field[ED_MAXF];   /* descriptor index of each */
    int lock;                 /* the first fields stay on a pan */
    int off;                  /* the first field shown past them */
    int freeze;               /* the one field to edit, or -1 */
    int clip;                 /* WIDTH: a character column's most, 0 none */
    int nomenu, nofollow, noappend, century;
    int nlist;                /* rows of `list`, 0: the rows follow the order */
    uint32_t list[24];        /* the records shown while new ones are added */
    int mute;                 /* row 24 stays blank (br_idle) */
    int n;                    /* the columns on the screen */
    uint8_t idx[80];          /* the listed field of each */
    uint8_t col[80];          /* its first screen column */
    uint16_t width[80];       /* its width: the wider of name and cells */
    int high;                 /* screen rows of one record */
} br_form;

/* Records run from row 8 under the help box (row 2 without it) to row 18,
 * under a heading row (forms-browse-a r1, r6; forms-browse-c t1: eleven
 * records, rows 19-21 blank). Down on the last row moves the records up
 * one (t2, t3); PgDn and PgUp move them a window less one (t4-t6). */
static int br_first(const br_form *f) { return f->menu ? 8 : 2; }
static int br_rows(const br_form *f) { int r = (19 - br_first(f)) / f->high; return r > 0 ? r : 1; }
static int br_low(const br_form *f) { return br_rows(f) - 1; }
static int br_row(const br_form *f, int r) { return br_first(f) + r * f->high; }

/* A cell's width as its GET shows it: a date takes eight cells, or ten under
 * SET CENTURY ON (forms-set-a a1), and a memo four (memo). WIDTH narrows character fields only (forms-phrase-a d3,
 * forms-phrase-d e1). */
static int br_cells(const br_form *f, const dbf_field_t *fd)
{
    if (fd->type == 'D') return f->century ? 10 : 8;
    if (fd->type == 'M') return 4;
    return fd->field_len;
}
static int br_clips(const br_form *f, const dbf_field_t *fd)
{
    return f->clip && fd->type == 'C' && fd->field_len > f->clip;
}

/* The columns: each field as wide as the wider of its name and its cells,
 * one blank between them, while they fit in 80 (forms-browse-a r1:
 * NAME------ CITY-------- BAL-----), the locked fields first and the rest
 * from the one panned to (forms-phrase-a d6-d8). A field wider than the
 * screen is shown alone and takes several rows (forms-phrase-c w3). */
static void br_layout(const dbf_table *t, br_form *f)
{
    int i = 0, n = 0, col = 0;
    f->high = 1;
    while (i < f->nf && n < 80) {
        const dbf_field_t *fd;
        int w, c;
        if (i >= f->lock && i < f->off) i = f->off;
        if (i >= f->nf) break;
        fd = dbf_field(t, f->field[i]);
        w = (int)rt_strlen(fd->name); c = br_cells(f, fd);
        if (f->clip && fd->type == 'C') {
            if (w > f->clip) w = f->clip;
            if (c > f->clip) c = f->clip;
        }
        if (c > w) w = c;
        if (col + w > 80 && n) break;
        f->idx[n] = (uint8_t)i++; f->col[n] = (uint8_t)col; f->width[n] = (uint16_t)w;
        n++; col += w + 1;
        if (w > 80) { f->high = (w + 79) / 80; break; }
    }
    f->n = n;
}
/* The column that shows listed field i, or -1. */
static int br_column(const br_form *f, int i)
{
    int c;
    for (c = 0; c < f->n; c++) if (f->idx[c] == i) return c;
    return -1;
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

static uint8_t br_std(xb_interp *ip)
{
    const set_state *ss = set_get_state(ip);
    return ss ? (uint8_t)ss->color_standard : 0x07;
}
static void br_put(xb_interp *ip, int row, int col, uint8_t attr, const char *s, uint32_t n)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    if (pal->set_attr) pal->set_attr(pal, attr);
    ed_paint(pal, row, col, s, n);
}
/* A line of text centred on a row, the rest of the row blank. */
static void br_centre(xb_interp *ip, int row, uint8_t attr, const char *s)
{
    uint32_t n = rt_strlen(s);
    char line[80];
    rt_memset(line, ' ', sizeof line);
    br_put(ip, row, 0, br_std(ip), line, 80);
    br_put(ip, row, (int)(80u - n) / 2, attr, s, n);
}

/* Declare a record's cells without showing them: the record the area is
 * on, or a new one (blank), as the record form's (forms-browse-c t2: an
 * empty number shows its point). `shown`: only the columns on the screen,
 * in their order; else every listed field, so that what is typed in one
 * keeps through a pan (forms-pan-b a1). */
static int br_cells_get(xb_interp *ip, const br_form *f, int blank, int shown, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    dbf_table *t = wa_table(env, f->area);
    uint32_t source = blank ? f->carry : 0, current = wa_recno(env, f->area);
    int k, n = shown ? f->n : f->nf, rc = INTERP_OK;
    ibase_gets_quiet(1);
    if (source && wa_goto(env, f->area, source) != WA_OK) { if (ec) *ec = 29; rc = -INTERP_ERR_EVAL; }
    for (k = 0; k < n && rc == INTERP_OK; k++) {
        int i = f->field[shown ? f->idx[k] : k];
        const dbf_field_t *fd = dbf_field(t, i);
        if (fd->type == 'M') rc = ibase_get_memo(ip, 0, 0, i, ec);
        else if (blank && !source) rc = ibase_get_blank(ip, 0, 0, fd->name, ec);
        else {
            const uint8_t *raw;
            uint16_t len, b = 0;
            rc = ibase_get_field(ip, 0, 0, fd->name, ec);
            if (!rc && fd->type == 'N' &&
                dbf_field_bytes(t, wa_recno(env, f->area), fd, &raw, &len) == DBF_OK) {
                while (b < len && raw[b] == ' ') b++;
                if (b == len) {
                    xb_ctx *ctx = xb_interp_ctx(ip);
                    ibase_get_empty(ip, &ctx->gets[ctx->ngets - 1u]);
                }
            }
        }
    }
    if (source) wa_nav_missing(env, f->area, current);
    ibase_gets_quiet(0);
    return rc;
}
/* A cell in the standard colour, as the other records' are. */
static void br_plain(xb_interp *ip, const br_form *f, const xb_get *g, int c, int row)
{
    uint32_t n = g->width, k;
    if (n > f->width[c]) n = f->width[c];
    for (k = 0; k < n; k += 80u)
        br_put(ip, row + (int)(k / 80u), f->col[c], br_std(ip),
               g->buf + g->shift + k, n - k < 80u ? n - k : 80u);
}

/* Paint everything but the current record's cells: the page, the help
 * box, the heading, the other records in the standard colour (only the
 * current record's cells are in the enhanced one, forms-browse-a r1), the
 * bar and row 24, which says what the keys do (forms-browse-b s6). Leaves
 * the area on the current record. */
static int br_paint(xb_interp *ip, const br_form *f, int all, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    xb_ctx *ctx = xb_interp_ctx(ip);
    dbf_table *t = wa_table(env, f->area);
    uint8_t std = br_std(ip);
    uint32_t cur = wa_recno(env, f->area);
    int cur_eof = wa_eof(env, f->area), r, i, rc = INTERP_OK;
    char line[80];

    br_status(ip, f);
    rt_memset(line, ' ', sizeof line);
    for (r = 0; r < 24; r++) if (r != 22) br_put(ip, r, 0, std, line, 80);
    if (f->menu) {
        br_put(ip, 1, 0, std, ed_menu[0], 78);
        for (r = 0; r < 4; r++) br_put(ip, r + 2, 0, std, br_menu[r], 78);
        br_put(ip, 6, 0, std, ed_menu[5], 78);
    }
    for (i = 0; i < f->n; i++) {
        const char *name = dbf_field(t, f->field[f->idx[i]])->name;
        uint32_t k = rt_strlen(name), w = f->width[i] > 80 ? 80u : f->width[i];
        rt_memset(line, '-', w);
        rt_memcpy(line, name, k < w ? k : w);
        br_put(ip, br_first(f) - 1, f->col[i], std, line, w);
    }
    if (wa_nav_goto(env, f->area, f->top) == NAV_OK) {
        for (r = 0; r < br_rows(f) && !wa_eof(env, f->area) && rc == INTERP_OK; r++) {
            if (f->nlist && (r >= f->nlist || wa_nav_goto(env, f->area, f->list[r]) != NAV_OK)) break;
            if (all || r != f->row || f->adding) {
                uint32_t g0 = ctx->ngets;
                rc = br_cells_get(ip, f, 0, 1, ec);
                for (i = 0; g0 + (uint32_t)i < ctx->ngets; i++)
                    br_plain(ip, f, &ctx->gets[g0 + (uint32_t)i], i, br_row(f, r));
                ibase_gets_trim(ip, g0);
            }
            if (!f->nlist && wa_nav_skip(env, f->area, 1) != NAV_OK) break;
        }
    }
    if (cur_eof) {
        if (wa_nrec(env, f->area)) {
            (void)wa_nav_go_bottom(env, f->area);
            (void)wa_nav_skip(env, f->area, 1);
        }
    } else (void)wa_nav_goto(env, f->area, cur);
    br_centre(ip, 24, std, f->adding ? "Add new records." : "View and edit fields.");
    return rc;
}

/* The page with the current record's pending cells on its row. Of a frozen
 * record only the frozen cell is lit (forms-phrase-a d5). */
static int br_page(xb_interp *ip, br_form *f, int *ec)
{
    xb_ctx *ctx = xb_interp_ctx(ip);
    const dbf_table *t = wa_table(xb_interp_env(ip), f->area);
    int c, rc;
    /* Fewer records fit under the help box, or of a field of several rows:
     * the current one stays on the screen (forms-browse-a r6). */
    if (f->row > br_low(f)) {
        wa_env *env = xb_interp_env(ip);
        uint32_t cur = wa_recno(env, f->area);
        int eof = wa_eof(env, f->area);
        if (wa_nav_goto(env, f->area, f->top) == NAV_OK &&
            wa_nav_skip(env, f->area, f->row - br_low(f)) == NAV_OK)
            f->top = wa_recno(env, f->area);
        f->row = br_low(f);
        if (eof) { (void)wa_nav_go_bottom(env, f->area); (void)wa_nav_skip(env, f->area, 1); }
        else (void)wa_nav_goto(env, f->area, cur);
    }
    rc = br_paint(ip, f, 0, ec);
    if (rc) return rc;
    if (!ctx->ngets) rc = br_cells_get(ip, f, f->adding, 0, ec);
    for (c = 0; rc == INTERP_OK && c < f->n; c++) {
        xb_get *g = &ctx->gets[f->idx[c]];
        g->row = (uint8_t)br_row(f, f->row); g->col = f->col[c];
        g->view = br_clips(f, dbf_field(t, f->field[f->idx[c]])) ? (uint16_t)f->clip : 0;
        if (f->freeze >= 0 && f->freeze != f->idx[c]) br_plain(ip, f, g, c, g->row);
        else ibase_get_paint(ip, g);
    }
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
        while (wa_recno(env, f->area) != target && r < br_low(f) &&
               wa_nav_skip(env, f->area, 1) == NAV_OK && !wa_eof(env, f->area)) r++;
    f->row = r;
    (void)wa_nav_goto(env, f->area, target);
}
/* Record `target` on the first row (forms-opt-b p1, p3, p5). */
static void br_head(br_form *f, wa_env *env, uint32_t target)
{
    f->top = target; f->row = 0;
    (void)wa_nav_goto(env, f->area, target);
}

/* The new record's row below the last record. */
static void br_to_new(xb_interp *ip, br_form *f, wa_env *env)
{
    (void)wa_nav_go_bottom(env, f->area);
    f->carry = xb_interp_ctx(ip)->carry && !wa_eof(env, f->area) ? wa_recno(env, f->area) : 0;
    br_place(f, env, wa_recno(env, f->area));
    br_down_row(f, env);
    (void)wa_nav_go_bottom(env, f->area);
    (void)wa_nav_skip(env, f->area, 1);
}

/* While records are added they stay in the rows where they were typed, though
 * an index puts them elsewhere (forms-set-c c1). br_keep notes the rows above
 * the new one before it is stored, br_added puts it below them. */
static void br_keep(br_form *f, wa_env *env)
{
    if (f->nlist || wa_nav_goto(env, f->area, f->top) != NAV_OK) return;
    while (f->nlist < f->row && f->nlist < 23 && !wa_eof(env, f->area)) {
        f->list[f->nlist++] = wa_recno(env, f->area);
        if (wa_nav_skip(env, f->area, 1) != NAV_OK) break;
    }
}
static void br_added(br_form *f, wa_env *env, uint32_t recno)
{
    int i;
    if (f->nlist >= br_low(f) && f->nlist > 0) {
        f->nlist = br_low(f);
        for (i = 1; i < f->nlist; i++) f->list[i - 1] = f->list[i];
        f->list[f->nlist - 1] = recno;
    } else f->list[f->nlist++] = recno;
    f->row = f->nlist;
    if (f->carry) f->carry = recno;
    (void)wa_nav_go_bottom(env, f->area);
    (void)wa_nav_skip(env, f->area, 1);
}

/* The record `step` from `from` in the order, 0 past either end; the area
 * stays where it was. */
static uint32_t br_near(const br_form *f, wa_env *env, uint32_t from, int step)
{
    uint32_t cur = wa_recno(env, f->area), n = 0;
    if (wa_nav_goto(env, f->area, from) == NAV_OK && wa_nav_skip(env, f->area, step) == NAV_OK &&
        !wa_eof(env, f->area) && !wa_bof(env, f->area)) n = wa_recno(env, f->area);
    (void)wa_nav_goto(env, f->area, cur);
    return n;
}
/* The first row PgDn or PgUp moves to: ten records on or back, or the last
 * or the first record (forms-pan-c b1-b3). */
static uint32_t br_turn(const br_form *f, wa_env *env, int down)
{
    uint32_t cur = wa_recno(env, f->area), n = br_near(f, env, f->top, down ? br_low(f) : -br_low(f));
    if (n) return n;
    if (down) (void)wa_nav_go_bottom(env, f->area); else (void)wa_nav_go_top(env, f->area);
    n = wa_recno(env, f->area);
    (void)wa_nav_goto(env, f->area, cur);
    return n;
}

/* Store the record left with a save key: a new record is added only when
 * something was typed (forms-browse-b s7), then the cells and Ctrl-U's
 * mark, as the record form stores them. */
static int br_save(xb_interp *ip, br_form *f, const ibase_read_form *rf, int *ec)
{
    if (f->adding) {
        int rc;
        if (f->carry) return ibase_append_carried(ip, f->carry, 0, f->del, ec);
        if (!rf->any_change) return INTERP_OK;
        rc = ibase_do(ip, "APPEND BLANK");
        if (rc) { if (ec) *ec = ibase_last_error(ip); return rc; }
    }
    return ed_store(ip, f->area, &f->del, ec);
}

/* Ctrl-Right and Ctrl-Left move the unlocked columns by one field, the
 * cursor staying with its field where it can (forms-pan-a a2-a8). */
static void br_pan(const dbf_table *t, br_form *f, ibase_read_form *rf, int right)
{
    if (right) {
        if (f->idx[f->n - 1] + 1 >= f->nf) return;
        if (f->off + 1 < f->nf) f->off++;
        if (rf->cur) rf->cur--;
    } else {
        if (f->off <= f->lock) return;
        f->off--;
        rf->cur++;
    }
    br_layout(t, f);
    if (rf->cur >= (uint32_t)f->n) rf->cur = (uint32_t)f->n - 1u;
}

/* ---- Set Options (Ctrl-Home) ------------------------------------------ */

enum { BO_BOTTOM, BO_TOP, BO_LOCK, BO_RECORD, BO_FREEZE };
static const struct { uint8_t col; char name[13]; char help[80]; } bo_item[5] = {
    { 0,  " Bottom ",     "Go to end of the file." },
    { 15, " Top ",        "Go to the beginning of the file." },
    { 27, " Lock ",       "Enter number of fields on the left that are to remain stationary during a pan." },
    { 40, " Record No. ", "Go to a specified record number in the file." },
    { 59, " Freeze ",     "Enter a single field name to edit." },
};
/* The entry boxes of the last three, on rows 1-3 over the help box
 * (forms-opt-c l1, forms-opt-b p4, forms-opt-d f2). */
static const struct { uint8_t left, right, col, width; char ask[37]; } bo_box[3] = {
    { 27, 72, 66, 4,  "Change number of columns to lock to:" },
    { 39, 76, 65, 9,  "Enter new record number:" },
    { 33, 76, 63, 11, "Enter field name to freeze:" },
};

/* The titles with the chosen one lit, and the clock, painted when the time
 * has changed since a designer or this menu last showed it (forms-opt-a
 * o1; cmd/report.c lg_bar). */
static void bo_bar(xb_interp *ip, int sel)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    uint8_t v[3] = { 0, 0, 0 };
    uint32_t now;
    char t[80];
    int i, h;
    rt_memset(t, ' ', sizeof t);
    br_put(ip, 0, 0, 0x0F, t, 68);
    for (i = 0; i < 5; i++)
        br_put(ip, 0, bo_item[i].col, i == sel ? 0x70 : 0x0F, bo_item[i].name, rt_strlen(bo_item[i].name));
    br_centre(ip, 23, 0x0F, "Position selection bar with \x1B\x1A.  Select with \x11\xC4\xD9.");
    br_centre(ip, 24, br_std(ip), bo_item[sel].help);
    if (pal->time) pal->time(pal, &v[0], &v[1], &v[2]);
    now = 0x1000000u | (uint32_t)v[0] << 16 | (uint32_t)v[1] << 8 | v[2];
    if (xb_interp_ctx(ip)->gen_clock != now) {
        xb_interp_ctx(ip)->gen_clock = now;
        h = v[0]; v[0] = (uint8_t)(h % 12 ? h % 12 : 12);
        for (i = 0; i < 3; i++) {
            t[i * 3] = (char)('0' + v[i] / 10); t[i * 3 + 1] = (char)('0' + v[i] % 10);
            t[i * 3 + 2] = i < 2 ? ':' : ' ';
        }
        t[9] = h < 12 ? 'a' : 'p'; t[10] = 'm';
        br_put(ip, 0, 68, 0x70, t, 11);
    }
}
static void bo_box_paint(xb_interp *ip, int b)
{
    int l = bo_box[b].left, w = bo_box[b].right - l + 1, r;
    char line[80];
    for (r = 1; r <= 3; r++) {
        rt_memset(line, r == 2 ? ' ' : '\xCD', (uint32_t)w);
        line[0] = r == 1 ? '\xC9' : r == 2 ? '\xBA' : '\xC8';
        line[w - 1] = r == 1 ? '\xBB' : r == 2 ? '\xBA' : '\xBC';
        if (r == 2) rt_memcpy(line + 1, bo_box[b].ask, rt_strlen(bo_box[b].ask));
        br_put(ip, r, l, br_std(ip), line, (uint32_t)w);
    }
}
/* An entry in box b: its text without blanks in out. 0 when Esc left it.
 * An entry refused is cleared and asked for again: a field name with
 * "Field not found." (forms-pan-c b4), a number without a word
 * (forms-opt-b p7). */
static int bo_enter(xb_interp *ip, br_form *f, int b, int *value, int *ec)
{
    dbf_table *t = wa_table(xb_interp_env(ip), f->area);
    ibase_pal_t *pal = xb_interp_pal(ip);
    const char *say = "Enter new value.  Finish with \x11\xC4\xD9.";
    for (;;) {
        ibase_get_edit st;
        xb_get g;
        char text[12];
        int i, n = 0, k, ok = 1;
        uint32_t v = 0;
        bo_box_paint(ip, b);
        br_centre(ip, 23, 0x0F, say);
        rt_memset(&st, 0, sizeof st);
        if (ibase_get_init(ip, &g, 2, bo_box[b].col, XB_C, bo_box[b].width, 0, "")) {
            if (ec) *ec = 43;
            return -INTERP_ERR_EVAL;
        }
        ibase_get_cursor(ip, &g, 0);
        for (;;) {   /* Down ends an entry as Enter does (forms-opt-e x6) */
            k = ibase_get_read_key(pal);
            if (k < 0 || k == IBASE_KEY_ESC || k == IBASE_KEY_ENTER || k == IBASE_KEY_DOWN) break;
            if (k > 0 && k < IBASE_KEY_F1) (void)ibase_get_key(ip, &g, &st, k);
        }
        for (i = 0; i < g.width; i++) if (g.buf[i] != ' ') text[n++] = ed_up(g.buf[i]);
        text[n] = 0;
        ibase_get_free(ip, &g);
        if (k < 0) { if (ec) *ec = 29; return -INTERP_ERR_EVAL; }
        if (k == IBASE_KEY_ESC) return 0;
        if (b == BO_FREEZE - BO_LOCK) {
            if (!n) { *value = -1; return 1; }  /* none: unfreeze (forms-opt-d f7) */
            for (i = 0; i < f->nf; i++) {
                const char *name = dbf_field(t, f->field[i])->name;
                for (k = 0; name[k] && ed_up(name[k]) == text[k]; k++) { }
                if (!name[k] && !text[k]) { *value = i; return 1; }
            }
            say = "Field not found.";
            continue;
        }
        for (i = 0; i < n; i++) {
            if (text[i] < '0' || text[i] > '9') ok = 0;
            else v = v * 10u + (uint32_t)(text[i] - '0');
        }
        if (b == BO_RECORD - BO_LOCK ? !v || v > wa_nrec(xb_interp_env(ip), f->area)
                                     : v > (uint32_t)f->nf) ok = 0;   /* forms-opt-e x5 */
        if (ok) { *value = (int)v; return 1; }
    }
}
/* The menu, until an option is taken or Esc leaves it (forms-opt-a
 * o1-o8): Right and Down go to the next title, Left to the one before, a
 * title's letter takes it. *go: the record to put on the first row. */
static int br_options(xb_interp *ip, br_form *f, ibase_read_form *rf, uint32_t *go, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    ibase_pal_t *pal = xb_interp_pal(ip);
    int sel = BO_BOTTOM;
    for (;;) {
        int k, i, take = 0, v = 0, rc;
        bo_bar(ip, sel);
        if (pal->paint) (void)pal->paint(pal, 0, (uint8_t)(bo_item[sel].col + 1), "", 0);
        k = ibase_get_read_key(pal);
        if (k < 0) { if (ec) *ec = 29; return -INTERP_ERR_EVAL; }
        if (k == IBASE_KEY_ESC) return INTERP_OK;
        if (k == IBASE_KEY_RIGHT || k == IBASE_KEY_DOWN) sel = (sel + 1) % 5;
        else if (k == IBASE_KEY_LEFT) sel = (sel + 4) % 5;
        else if (k == IBASE_KEY_ENTER) take = 1;
        else for (i = 0; i < 5; i++)
            if (k < 128 && ed_up((char)k) == bo_item[i].name[1]) { sel = i; take = 1; }
        if (!take) continue;
        if (sel == BO_BOTTOM || sel == BO_TOP) {
            uint32_t cur = wa_recno(env, f->area);
            int eof = wa_eof(env, f->area);
            if (sel == BO_TOP) (void)wa_nav_go_top(env, f->area);
            else (void)wa_nav_go_bottom(env, f->area);
            *go = wa_recno(env, f->area);
            if (eof) { (void)wa_nav_go_bottom(env, f->area); (void)wa_nav_skip(env, f->area, 1); }
            else (void)wa_nav_goto(env, f->area, cur);
            return INTERP_OK;
        }
        bo_bar(ip, sel);
        rc = bo_enter(ip, f, sel - BO_LOCK, &v, ec);
        if (rc < 0) return rc;
        if (!rc) return INTERP_OK;   /* Esc: back to the records (forms-opt-b p8) */
        if (sel == BO_RECORD) { *go = (uint32_t)v; return INTERP_OK; }
        if (sel == BO_LOCK) {
            f->lock = v;
            br_layout(wa_table(env, f->area), f);
        } else {
            f->freeze = v;
            f->mute = v >= 0 && br_column(f, v) < 0;
            rf->cur = 0;
        }
        return INTERP_OK;
    }
}

/* The frozen field is not on the screen: no cell to edit, the cursor after
 * the last column (forms-opt-h h3), row 24 blank when the menu's Freeze led
 * here (forms-opt-e x1-x3). Panning, the menu, F1 and the exits work; other
 * keys do nothing here. */
static int br_idle(xb_interp *ip, const br_form *f, ibase_read_form *rf, int *ec)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    int col = f->col[f->n - 1] + f->width[f->n - 1], k;
    if (f->mute) br_centre(ip, 24, br_std(ip), "");
    if (pal->paint) (void)pal->paint(pal, (uint8_t)br_row(f, f->row), (uint8_t)(col < 79 ? col : 79), "", 0);
    k = ibase_get_read_key(pal);
    if (k < 0) { if (ec) *ec = 29; return -INTERP_ERR_EVAL; }
    rf->key = k;
    rf->code = k == IBASE_KEY_ESC || k == 17 ? 12 : k == IBASE_KEY_CTRLEND || k == 23 ? 14 : 0;
    return INTERP_OK;
}

/* The BROWSE loop. Down and Up move between records keeping the field,
 * Enter past the last field goes to the next record's first, PgDn and
 * PgUp move the records ten rows (forms-browse-c t4-t6), each storing the
 * record left; Ctrl-End and Ctrl-W store it and leave, Esc leaves without
 * it (forms-browse-b s2-s4). */
static int br_run(xb_interp *ip, br_form *f, int *ec)
{
    wa_env *env = xb_interp_env(ip);
    dbf_table *t = wa_table(env, f->area);
    ibase_read_form rf;
    int rc;

    rt_memset(&rf, 0, sizeof rf);
    rf.defer = 1;
    rf.browse = 1;
    rf.map = f->idx;
    for (;;) {
        int code, added, moved = 0;
        uint32_t cur, go = 0, prev = 0, next = 0, turn = 0;
        f->del = 0;
        rc = br_page(ip, f, ec);
        while (rc == INTERP_OK) {
            rf.lo = 0; rf.hi = (uint32_t)f->n;
            if (f->freeze >= 0 && br_column(f, f->freeze) < 0) rc = br_idle(ip, f, &rf, ec);
            else {
                if (f->freeze >= 0) {
                    rf.lo = (uint32_t)br_column(f, f->freeze); rf.hi = rf.lo + 1u;
                    if (rf.cur != rf.lo) { rf.cur = rf.lo; rf.pos = 0; }
                }
                rc = ibase_read_form_run(ip, &rf, ec);
            }
            if (rc || rf.code) break;
            if (rf.key == 21) { f->del = !f->del; br_status(ip, f); continue; }
            if (rf.key == IBASE_KEY_F1) {        /* forms-browse-a r6 */
                f->menu = !f->menu;
                xb_interp_ctx(ip)->menu_off = !f->menu;
                rf.pos = 0;                      /* forms-long-a l5 */
            }
            else if (rf.key == IBASE_KEY_CTRLLEFT || rf.key == IBASE_KEY_CTRLRIGHT) {
                br_pan(t, f, &rf, rf.key == IBASE_KEY_CTRLRIGHT);
                rf.pos = 0;
            } else if (rf.key == IBASE_KEY_CTRLHOME) {
                if (f->nomenu) continue;             /* forms-phrase-a d2 */
                rc = br_options(ip, f, &rf, &go, ec);
                rf.pos = 0;                          /* forms-pan-b a3, a5 */
                if (rc || go) break;
            }
            rc = br_page(ip, f, ec);
        }
        code = rf.code;
        cur = wa_recno(env, f->area);
        if (rc == INTERP_OK && rf.any_change && !f->adding && code != 12) {
            prev = br_near(f, env, cur, -1); next = br_near(f, env, cur, 1);
            turn = br_turn(f, env, code == 7);
            moved = 1;
        }
        added = f->adding && code != 12 && (rf.any_change || f->carry);
        if (added) br_keep(f, env);
        if (rc == INTERP_OK && code != 12) rc = br_save(ip, f, &rf, ec);
        ibase_gets_clear(ip);
        if (rc) return rc;
        /* A record whose new key moves it in the order goes to the first
         * row, and the key acts from there (forms-phrase-b n2,
         * forms-phrase-d e3-e5); under NOFOLLOW the key acts where the
         * record was (n3, e6). */
        if (moved) moved = prev != br_near(f, env, cur, -1) || next != br_near(f, env, cur, 1);
        if (moved && !f->nofollow) br_head(f, env, cur);
        rf.any_change = 0; rf.pos = 0;
        if (go) { f->adding = 0; f->nlist = 0; br_head(f, env, go); continue; }
        if (code == 12 || code == 14) return INTERP_OK;
        if (code == 15) rf.cur = 0;
        /* The save has left SET DELETED or the filter no record to show
         * (forms-set-d d6). */
        cur = wa_recno(env, f->area);
        if (!f->adding && (wa_nav_go_top(env, f->area) != NAV_OK || wa_eof(env, f->area))) {
            if (ec) *ec = 4;
            return -INTERP_ERR_EVAL;
        }
        if (!f->adding) (void)wa_nav_goto(env, f->area, cur);
        if (f->adding) {
            if (code == 5 || code == 15 || code == 7) {
                if (added) br_added(f, env, wa_nrec(env, f->area));  /* the next new record */
                continue;
            }
            /* Up or PgUp from the new record: back to the records. */
            f->adding = 0; f->nlist = 0;
            if (!added) { (void)wa_nav_go_bottom(env, f->area); br_place(f, env, wa_recno(env, f->area)); continue; }
            br_place(f, env, wa_recno(env, f->area));
        }
        cur = wa_recno(env, f->area);
        if (moved && f->nofollow) {
            if (code == 7 || code == 6) f->top = turn;
            else if (code == 4 ? prev : next) { br_head(f, env, code == 4 ? prev : next); continue; }
        } else {
            /* Up goes to the row above, though SET DELETED or a filter now
             * passes its record over (forms-set-b b5). */
            prev = f->row > 1 ? br_near(f, env, f->top, f->row - 1) : f->row ? f->top : br_near(f, env, cur, -1);
            next = br_near(f, env, cur, 1);
            if (code == 7 || code == 6) f->top = br_turn(f, env, code == 7);
        }
        if (code == 5 || code == 15) {
            if (!next) {
                if (f->noappend || moved) continue;   /* forms-phrase-b n1, n2 */
                /* The question leaves the record's cells unlit (forms-browse-a r3). */
                rc = br_paint(ip, f, 1, ec);
                if (rc) return rc;
                if (br_ask_add(ip)) { f->adding = 1; br_to_new(ip, f, env); }
                continue;
            }
            br_down_row(f, env);
            (void)wa_nav_goto(env, f->area, next);
        } else if (code == 4) {
            if (!prev) continue;
            if (f->row > 0) f->row--;
            else f->top = prev;
            (void)wa_nav_goto(env, f->area, prev);
        } else if (code == 7 || code == 6) {
            /* The cursor keeps its row, or takes the last record
             * (forms-browse-c t4-t6). */
            next = f->row ? br_near(f, env, f->top, f->row) : f->top;
            if (!next) { (void)wa_nav_go_bottom(env, f->area); next = wa_recno(env, f->area); }
            br_place(f, env, next);
        }
    }
}

/* LOCK's and WIDTH's number. */
static int br_number(xb_interp *ip, const char *s, int least, int *out, int *ec)
{
    xb_val v;
    int rc;
    if (!*s) { if (ec) *ec = 10; return -INTERP_ERR_SYNTAX; }
    rc = xb_interp_eval(ip, s, &v, ec);
    if (rc) return rc;
    if (v.t != XB_N) { if (ec) *ec = 27; return -INTERP_ERR_EVAL; }
    if (!(v.u.n >= (double)least)) { if (ec) *ec = 10; return -INTERP_ERR_SYNTAX; }
    *out = v.u.n > 254.0 ? 254 : (int)v.u.n;
    return INTERP_OK;
}

/* BROWSE [FIELDS <list>] [LOCK <expN>] [FREEZE <field>] [NOFOLLOW]
 * [NOMENU] [WIDTH <expN>] [NOAPPEND]: the records as rows under the help
 * box, the current one's cells to edit (forms-browse-a, -b, -c;
 * forms-phrase-a to -e, which also have the errors). */
static int br_browse(xb_interp *ip, const char *args, int *ec)
{
    enum { BC_FIELDS, BC_LOCK, BC_FREEZE, BC_NOFOLLOW, BC_NOMENU, BC_WIDTH, BC_NOAPPEND, BC_N };
    wa_env *env = xb_interp_env(ip);
    br_form f;
    dbf_table *t;
    char text[256], *clause[BC_N], *head, line[80];
    int rc, i;

    rc = xb_interp_ensure_table(ip, ec);
    if (rc <= 0) return rc < 0 ? rc : INTERP_OK;
    rt_memset(&f, 0, sizeof f);
    f.area = wa_selected(env); f.menu = !xb_interp_ctx(ip)->menu_off; f.freeze = -1; f.high = 1;
    f.century = set_get_century(ip);
    t = wa_table(env, f.area);
    rc = ed_clauses(args, text, sizeof text,
                    "FIELDS\0LOCK\0FREEZE\0NOFOLLOW\0NOMENU\0WIDTH\0NOAPPEND\0", BC_N, clause, &head, ec);
    if (rc) return rc;
    for (i = -1; i < BC_N; i++) {   /* text that belongs to no phrase (forms-phrase-f r5) */
        const char *q = i < 0 ? head : i == BC_NOFOLLOW || i == BC_NOMENU || i == BC_NOAPPEND ? clause[i] : 0;
        if (!q || !*q) continue;
        xb_interp_ctx(ip)->error_tail = rt_strlen(q);
        if (ec) *ec = 36;
        return -INTERP_ERR_SYNTAX;
    }
    f.nofollow = clause[BC_NOFOLLOW] != 0; f.nomenu = clause[BC_NOMENU] != 0;
    f.noappend = clause[BC_NOAPPEND] != 0;
    if (clause[BC_FIELDS]) {
        rc = ed_fields(t, clause[BC_FIELDS], f.field, &f.nf, ec);
        if (rc) return rc;
        for (i = 0; i < f.nf; ++i)
            if (!wa_field_visible(env,f.area,f.field[i])) { if (ec) *ec=12; return -INTERP_ERR_EVAL; }
    } else {
        for (i = 0; i < (int)dbf_nfields(t) && i < ED_MAXF; i++)
            if (wa_field_visible(env,f.area,i)) f.field[f.nf++] = (uint8_t)i;
    }
    if (!f.nf) { if (ec) *ec=47; return -INTERP_ERR_EVAL; }
    if (clause[BC_LOCK]) {
        rc = br_number(ip, clause[BC_LOCK], 0, &f.lock, ec);
        if (rc) return rc;
        if (f.lock > f.nf) { if (ec) *ec = 46; return -INTERP_ERR_EVAL; }   /* forms-opt-i i6 */
        f.off = f.lock;
    }
    if (clause[BC_WIDTH]) {
        rc = br_number(ip, clause[BC_WIDTH], 1, &f.clip, ec);
        if (rc) return rc;
    }
    if (clause[BC_FREEZE]) {
        uint8_t field[ED_MAXF];
        int n;
        rc = ed_fields(t, clause[BC_FREEZE], field, &n, ec);
        if (rc) return rc;
        for (i = 0; i < f.nf; i++) if (f.field[i] == field[0]) { f.freeze = i; break; }
        /* A field left out of FIELDS is a syntax error (forms-phrase-f r6). */
        if (n != 1 || f.freeze < 0) { if (ec) *ec = 10; return -INTERP_ERR_SYNTAX; }
    }
    /* An empty table has nothing to browse, and says nothing (forms-empty-a h1). */
    if (!wa_nrec(env, f.area)) return INTERP_OK;
    if (wa_eof(env, f.area)) (void)wa_nav_go_bottom(env, f.area);
    f.top = wa_recno(env, f.area);
    br_layout(t, &f);
    if (f.freeze >= 0 && br_column(&f, f.freeze) < 0) {
        /* A frozen field that is not on the screen: the page is shown and
         * left there (forms-phrase-e g4). */
        rc = br_paint(ip, &f, 1, ec);
        return ed_finish(ip, rc, ec);
    }
    rc = br_run(ip, &f, ec);
    ibase_gets_clear(ip);
    /* BROWSE leaves the page clear (forms-browse-a r8, forms-browse-b s3). */
    rt_memset(line, ' ', sizeof line);
    for (i = 0; i < 25; i++) if (i != 22) br_put(ip, i, 0, br_std(ip), line, 80);
    if (rc) br_centre(ip, 24, br_std(ip), "Enter a dBASE III PLUS command.");   /* forms-set-d d6 */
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
