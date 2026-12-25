/*
 * cmd/format.c -- running a format file (GOLDEN-MASTER item 5).
 *
 * Genuine dBASE III PLUS 1.1, make mint-forms, screen-mint/forms-r01 to
 * forms-r16:
 *   - only the file's @ lines and its READs count; any other line is passed
 *     over without a word, an unknown one too (r04, r05);
 *   - a READ ends a page: PgDn and PgUp, and the keys that leave the page's
 *     last or first GET, go on to the next or the previous one, and past the
 *     ends to the next record or out (r02, r03); a READ on the last line
 *     makes an empty page after it (r05);
 *   - an error in a line ends the command and shows that line, not the
 *     command that ran the format (r04);
 *   - what was typed on every page is stored when the form is left with a
 *     save key; Esc abandons all of it, in READ too (r03).
 */
#include "ibase/lifetime.h"
#include <stdint.h>
#include "ibase/interp.h"
#include "ibase/workarea.h"
#include "ibase/dbf.h"
#include "ibase/eval.h"
#include "ibase/rt.h"
#include "ibase/pal.h"
#include "ibase/set.h"
#include "ibase/forms.h"
#include "ibase/format.h"
#include "ibase/textedit.h"

#define FM_LINE 254

/* The next logical line: a trailing semicolon joins the line after it.
 * Returns the offset after it, or 0 past the end; *n is -1 when the line is
 * longer than a command may be. */
static uint32_t fm_next(const ibase_format *f, uint32_t at, char *line, int *n)
{
    uint32_t k = 0;
    int more = 1;
    *n = 0;
    if (at >= f->len) return 0;
    while (more && at < f->len) {
        uint32_t end = at, stop;
        while (end < f->len && f->text[end] != '\n' && f->text[end] != '\r') end++;
        for (stop = end; stop > at && (f->text[stop - 1] == ' ' || f->text[stop - 1] == '\t'); stop--) { }
        more = stop > at && f->text[stop - 1] == ';';
        if (more) stop--;
        for (; at < stop; at++) {
            if (k == FM_LINE) *n = -1;
            else line[k++] = f->text[at];
        }
        at = end;
        if (at < f->len && f->text[at] == '\r') at++;
        if (at < f->len && f->text[at] == '\n') at++;
    }
    line[k] = 0;
    if (*n == 0) *n = (int)k;
    return at;
}
static const char *fm_skip(const char *p) { while (*p == ' ' || *p == '\t') p++; return p; }
static int fm_read(const char *line)
{
    int n = rt_kw_match(fm_skip(line), "READ");
    return n > 0;
}

int ibase_format_begin(xb_interp *ip, ibase_format *f, int *ec)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    wa_env *env = xb_interp_env(ip);
    const char *name = wa_format(env, wa_selected(env), (int *)0);
    char line[FM_LINE + 1];
    uint32_t at, got = 0;
    int32_t size, k;
    pal_fd fd;
    int n;

    rt_memset(f, 0, sizeof *f);
    if (!*name) return 0;
    fd = pal->open(pal, name, PAL_RD);
    if (fd < 0) { if (ec) *ec = 1; return -INTERP_ERR_EVAL; }
    size = pal->seek(pal, fd, 0, PAL_SEEK_END);
    if (size < 0 || pal->seek(pal, fd, 0, PAL_SEEK_SET) < 0) {
        (void)pal->close(pal, fd);
        if (ec) *ec = 29;
        return -INTERP_ERR_EVAL;
    }
    f->text = (char *)pal->acquire(pal, (uint32_t)size + 1u);
    if (!f->text) { (void)pal->close(pal, fd); if (ec) *ec = 43; return -INTERP_ERR_NOMEM; }
    while (got < (uint32_t)size && (k = pal->read(pal, fd, f->text + got, (uint32_t)size - got)) > 0)
        got += (uint32_t)k;
    (void)pal->close(pal, fd);
    if (got != (uint32_t)size) { ibase_format_end(ip, f); if (ec) *ec = 29; return -INTERP_ERR_EVAL; }
    for (f->len = 0; f->len < got && f->text[f->len] != 0x1A; f->len++) { }
    f->pages = 1;
    for (at = 0; (at = fm_next(f, at, line, &n)) != 0; )
        if (n >= 0 && fm_read(line) && f->pages < IBASE_FORMAT_PAGES) f->off[f->pages++] = at;
    return 1;
}
void ibase_format_end(xb_interp *ip, ibase_format *f)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    if (f->text) pal->release(pal, f->text);
    f->text = (char *)0;
}
void ibase_format_restart(ibase_format *f) { f->page = f->shown = 0; }

/* A field of a record not yet added shows empty cells, and so does a number
 * (as in the record editors' own form) or a logical field that APPEND BLANK
 * left blank (forms-r12 read). */
static void fm_cell(xb_interp *ip, xb_get *g, int blank)
{
    wa_env *env = xb_interp_env(ip);
    dbf_table *t = wa_table(env, g->area);
    const uint8_t *raw;
    uint16_t len, k = 0;
    uint32_t source = wa_format_source(env, g->area);

    if (g->kind != 1) return;
    if (blank && g->area == wa_selected(env)) { g->kind = 5; ibase_get_empty(ip, g); return; }
    if (!source && wa_eof(env, g->area)) { g->kind = 5; ibase_get_empty(ip, g); return; }
    if ((g->type != XB_N && g->type != XB_L) ||
        dbf_field_bytes(t, source ? source : wa_recno(env, g->area),
                        dbf_field(t, g->field), &raw, &len) != DBF_OK) return;
    while (k < len && raw[k] == ' ') k++;
    if (k == len) { g->kind = 5; ibase_get_empty(ip, g); }
}

int ibase_format_page(xb_interp *ip, ibase_format *f, int page, int blank, int bar, int *ec)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    xb_ctx *ctx = xb_interp_ctx(ip);
    const set_state *ss = set_get_state(ip);
    char line[256], blanks[80];
    uint32_t at = f->off[page], first = ctx->ngets, i;
    int r, n, rc = INTERP_OK, code = 0;
    uint8_t row = 0;

    rt_memset(blanks, ' ', sizeof blanks);
    if (pal->set_attr) pal->set_attr(pal, ss ? (uint8_t)ss->color_standard : 0x07);
    if (pal->paint) {
        for (r = 0; r < 25; r++)
            if (!(bar && r == 22)) (void)pal->paint(pal, (uint8_t)r, 0, blanks, 80);
        (void)pal->paint(pal, 0, 0, "", 0);
    }
    ctx->screen_row = ctx->screen_col = 0;
    f->page = page;
    while (rc == INTERP_OK && (at = fm_next(f, at, line, &n)) != 0) {
        const char *p;
        if (n < 0) { rc = -INTERP_ERR_SYNTAX; code = 18; break; }
        if (fm_read(line)) break;
        p = fm_skip(line);
        if (*p != '@') continue;
        rc = ibase_expand_macros(ip, line, &code);
        ctx->error_tail = 0;
        row = (uint8_t)ctx->screen_row;
        if (rc == INTERP_OK) rc = ibase_at_command(ip, fm_skip(fm_skip(line) + 1), &code);
        if (rc == INTERP_OK && ctx->deferred_error) {
            code = ctx->deferred_error; ctx->deferred_error = 0;
            rc = -INTERP_ERR_EVAL;
        }
    }
    if (rc != INTERP_OK) {
        /* The error shows the format's own line, under the last row the
         * format reached (forms-r04). */
        if (pal->paint) (void)pal->paint(pal, row > 24 ? 24 : row, 0, "", 0);
        rt_memcpy(ctx->fault_line, line, rt_strlen(line) + 1u);
        ibase_gets_clear(ip);
        if (ec) *ec = code;
        return rc;
    }
    if (page < f->shown) {
        /* Shown before: the cells keep what was typed in them. */
        for (i = 0; first + i < ctx->ngets && f->get[page] + i < f->get[page + 1]; i++) {
            xb_get *g = &ctx->gets[f->get[page] + i];
            ibase_get_paint(ip, g);
            ibase_get_delims(ip, g);
        }
        ibase_gets_trim(ip, first);
    } else {
        for (i = first; i < ctx->ngets; i++) fm_cell(ip, &ctx->gets[i], blank);
        f->get[page] = first;
        f->get[page + 1] = ctx->ngets;
        f->shown = page + 1;
    }
    if (ec) *ec = 0;
    return INTERP_OK;
}

int ibase_memo_text(xb_interp *ip, int area, int field, int blank,
                    char **out, uint32_t *len, int *ec)
{
    ibase_pal_t *pal = xb_interp_pal(ip);
    wa_env *env = xb_interp_env(ip);
    const char *name = dbf_field(wa_table(env, area), field)->name;
    int rc = INTERP_OK, saved = 0, sel = wa_selected(env);
    char *buf;
    xb_val v;

    *out = (char *)0; *len = 0;
    v.t = XB_U;
    if (!blank && !wa_eof(env, area)) {
        (void)wa_select(env, area);
        rc = xb_interp_eval(ip, name, &v, ec);
        (void)wa_select(env, sel);
        if (rc) return rc;
    }
    buf = (char *)pal->acquire(pal, 5001u);
    if (!buf) { if (ec) *ec = 43; return -INTERP_ERR_EVAL; }
    if (v.t == XB_M || v.t == XB_C) {
        *len = v.u.c.len > 5000u ? 5000u : v.u.c.len;
        rt_memcpy(buf, v.u.c.p, *len);
    }
    rc = ibase_text_edit(ip, name, buf, len, 5000u, &saved);
    if (rc == INTERP_OK && saved) *out = buf;
    else pal->release(pal, buf);
    if (rc == INTERP_OK && ec) *ec = 0;
    return rc;
}
