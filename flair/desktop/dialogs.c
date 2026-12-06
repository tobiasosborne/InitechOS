/* Extracted production dialogs; reference: legacy-final kmain.c. */
#include "desktop_internal.h"

rgn_rect_t fta_rect(int l, int t, int r, int b)
{
    rgn_rect_t x;
    x.left = (int16_t)l; x.top = (int16_t)t; x.right = (int16_t)r; x.bottom = (int16_t)b;
    return x;
}

void fta_rgn(finder_win_rgn_t *s)
{
    s->r.rows = s->rows;
    s->r.cap_rows = FINDER_WIN_RGN_ROWS;
    s->r.x_pool = s->pool;
    s->r.x_pool_cap = FINDER_WIN_RGN_POOL;
    region_set_empty(&s->r);
}

DialogRecord g_al_dr;

DialogItem g_al_it[3 + FINDER_ALERT_LINES + 1];

ControlRecord g_al_btn[3];

finder_win_rgn_t g_al_rs, g_al_rc, g_al_ru;

void flair_live_alert_open_icon(flair_live_ctx_t *ctx, const boot_info_t *bi,
                                       const char *const *text, int n,
                                       const char *const *btn, int nb, int draw,
                                       unsigned icon)
{
    static const int16_t bx[3][2] = { { 435, 494 }, { 363, 422 }, { 211, 295 } };
    int k, ni = (icon != FTA_NO_ICON) ? 1 : 0;
    for (k = 0; k < nb; k++)
        control_init(&g_al_btn[k], pushButton, fta_rect(bx[k][0], 158, bx[k][1], 178),
                     0, 0, 1, 1, btn[k]);
    for (k = 0; k < nb + n; k++) {
        g_al_it[k].type = (k < nb) ? ctrlItem : statText;
        g_al_it[k].ctrl = (k < nb) ? &g_al_btn[k] : (ControlRecord *)0;
        g_al_it[k].rect = (k < nb) ? g_al_btn[k].contrlRect
                             : fta_rect(211, 97 + 16 * (k - nb),
                                        211 + FINDER_ALERT_TEXT_W,
                                        97 + 16 * (k - nb + 1));
        g_al_it[k].text = (k < nb) ? (const char *)0 : text[k - nb];
        g_al_it[k].enabled = (uint8_t)((k < nb) ? 1 : 0);
        g_al_it[k]._pad[0] = g_al_it[k]._pad[1] = g_al_it[k]._pad[2] = 0u;
    }
    if (ni) {
        g_al_it[k].type = iconItem;
        g_al_it[k].ctrl = (ControlRecord *)0;
        g_al_it[k].text = (const char *)0;
        g_al_it[k].rect = fta_rect(156, 100,
                                      156 + 32, 100 + 32);
        g_al_it[k].enabled = 0u;
        g_al_it[k]._pad[0] = (uint8_t)icon;
        g_al_it[k]._pad[1] = g_al_it[k]._pad[2] = 0u;
    }
    fta_rgn(&g_al_rs); fta_rgn(&g_al_rc); fta_rgn(&g_al_ru);
    (void)NewDialog(&g_al_dr, fta_rect(133, 87, 507, 191), "", g_al_it,
                    (uint16_t)(nb + n + ni), 1u ,
                    (uint16_t)(nb > 1 ? 2 : 1) ,
                    (WindowMgr *)0, &g_al_rs.r, &g_al_rc.r, &g_al_ru.r);
    g_al_dr.window.port.portBits.bm = ctx->off;
    g_al_dr.window.port.visRgn = (region_t *)0;
    g_al_dr.window.port.clipRgn = (region_t *)0;
    g_al_dr.window.port.portRect = region_get_bbox(g_al_dr.window.strucRgn);
    if (draw
        ) {
        DrawDialog(&g_al_dr);
        flair_desktop_present(bi, &ctx->off);
    }
}

void flair_live_alert_open(flair_live_ctx_t *ctx, const boot_info_t *bi,
                           const char *const *text, int n,
                           const char *const *btn, int nb, int draw)
{
    flair_live_alert_open_icon(ctx, bi, text, n, btn, nb, draw, FTA_NO_ICON);
}

uint16_t flair_live_alert_run(flair_live_ctx_t *ctx, const boot_info_t *bi)
{
    uint16_t hit = 0u;
    uint32_t t0 = flair_tick_count();
    int cancel = 0;
    for (;;) {
        EventRecord ev;
        int g = WaitNextEvent(&g_flair_kbd_ring, everyEvent, &ev, 3u);
        flair_live_cursor_track(&ev);
        if (g) {
            flair_live_emit_evt(&ev);
        }
        if (DialogModalDispatch(&g_al_dr, &ev, (dialog_modal_block_fn)0,
                                (void *)0) == FLAIR_MODAL_CAPTURE &&
            DialogHandleEvent(&g_al_dr, &ev, (dialog_filter_fn)0, &hit))
            break;
        if (g_al_dr.trackingItem || ev.what == mouseUp)
            flair_desktop_present(bi, &ctx->off);
        if (flair_live_track_cut(t0, &cancel)) { hit = g_al_dr.cancelItem; break; }
    }
    DisposeDialog(&g_al_dr, (WindowMgr *)0);
    WindowMgr_invalidate_desktop(ctx->wm, fta_rect(133, 87, 507, 191));
    finder_desk_repaint(ctx, bi);
    return hit;
}

void flair_live_tenant_alert(flair_live_ctx_t *ctx, const boot_info_t *bi)
{
    const char *text[TBX_ALERT_LINES], *btn[3];
    uint32_t n, nb, hit;
    if (!tbx_take_alert(text, &n, btn, &nb)) return;
    flair_live_alert_open(ctx, bi, text, (int)n, btn, (int)nb, 1);
    for (uint32_t i = 0; i < n; i++) {
        serial_puts("TENANT-ALERT-LINE ");
        serial_puts(text[i]);
        serial_putc('\n');
    }
    serial_puts("TENANT-ALERT up lines=");
    serial_putu(n);
    serial_puts(" buttons=");
    serial_putu(nb);
    serial_putc('\n');
    hit = flair_live_alert_run(ctx, bi);
    serial_puts("TENANT-ALERT-HIT item=");
    serial_putu(hit);
    serial_putc('\n');
    tbx_alert_answer(hit);
    flair_live_tenant_service(ctx, bi);
}

void flair_live_tenant_scrollbar(flair_live_ctx_t *ctx, const boot_info_t *bi)
{
    if (!tbx_take_bar_dirty()) return;
    desktop_paint_damage(ctx->wm, &ctx->off, ctx->comp);
    flair_desktop_present(bi, &ctx->off);
}

void flair_live_tenant_track(flair_live_ctx_t *ctx, const boot_info_t *bi)
{
    flair_point_t last;
    EventRecord ev;
    uint32_t t0, moves = 0u;
    int cancel = 0;
    if (!tbx_take_track(&last)) return;
    t0 = flair_tick_count();
    ev.where = last;
    for (;;) {
        int g = WaitNextEvent(&g_flair_kbd_ring, everyEvent, &ev, 1u);
        flair_live_cursor_track(&ev);
        if (g) flair_live_emit_evt(&ev);
        if (g && ev.what == (uint16_t)mouseUp) break;
        if (flair_live_track_cut(t0, &cancel)) break;
        if (ev.where.h != last.h || ev.where.v != last.v) {
            last = ev.where;
            moves++;
            tbx_track_push(0, last);
            if (tbx_take_drew()) flair_desktop_present(bi, &ctx->off);
        }
    }
    if (ev.what != (uint16_t)mouseUp) ev.where = last;
    serial_puts("TENANT-TRACK up h=");
    serial_puti((int32_t)ev.where.h);
    serial_puts(" v=");
    serial_puti((int32_t)ev.where.v);
    serial_puts(" moves=");
    serial_putu(moves);
    serial_putc('\n');
    tbx_track_push(1, ev.where);
    flair_live_tenant_service(ctx, bi);
}

const sf_geom_t g_sf_geom[2] = {
    { 348, 193, 68, 176, 13, 7, 250, 38, 66, 0, 110, 141 },
    { 356, 250, 73, 181, 18, 8, 258, 38, 66, 93, 136, 167 },
};

FlairStandardFile g_sf;

DialogRecord g_sf_dr;

DialogItem g_sf_it[3];

ControlRecord g_sf_btn[5];

finder_win_rgn_t g_sf_rs, g_sf_rc, g_sf_ru;

int sf_upper(int c) { return (c >= 'a' && c <= 'z') ? c - 32 : c; }

int sf_ieq(const char *a, const char *b)
{
    while (*a != '\0' && sf_upper(*a) == sf_upper(*b)) { a++; b++; }
    return sf_upper(*a) == sf_upper(*b);
}

int sf_walk_cb(const finder_dirent_t *d, void *user)
{
    sf_walk_t *w = (sf_walk_t *)user;
    if ((d->attribute & 0x0Au) != 0u) return 0;
    if (d->name83[0] == '.') return 0;
    if (finder_win_is_service(w->at, d->name83)) return 0;
    if (w->want != (const char *)0) {
        if ((d->attribute & 0x10u) != 0u && sf_ieq(d->name83, w->want)) {
            w->dir = d->start_cluster;
            return 1;
        }
        return 0;
    }
    if (w->n >= w->max) return 2;
    {
        FlairSFEntry *e = &w->out[w->n++];
        int i = 0;
        for (; d->name83[i] != '\0' && i < FLAIR_SF_NAME_MAX - 1; i++)
            e->name[i] = d->name83[i];
        e->name[i] = '\0';
        e->is_dir = (uint8_t)((d->attribute & 0x10u) != 0u);
        e->size = d->size;
    }
    return 0;
}

/* The Desktop level (initech-yr9w3). Macintosh System 7 Standard File: the
 * Desktop button lists the mounted disks, and opening one shows its top
 * level. FlairStandardFile keeps one "/"-rooted path; the disk it is rooted
 * on lives here: g_sf_root is the disk's top directory identity, g_sf_drive
 * the DOS prefix of every reply on it ("" for the startup disk, whose
 * replies stay relative as before, "A:\" for DATA). While g_sf_desk is set
 * the root lists the disks on the desktop, in desktop order. */
static int g_sf_desk;
static finder_dir_id_t g_sf_root;
static char g_sf_drive[4];
static char g_sf_label[FINDER_ICON_NAME_MAX];
static struct { char name[FINDER_ICON_NAME_MAX]; finder_dir_id_t dir; } g_sf_vols[FINDER_VOLUME_SLOTS];
static int g_sf_nvols;

static void sf_copy(char *to, const char *from, int max)
{
    int i = 0;
    for (; from[i] != '\0' && i < max - 1; i++) to[i] = from[i];
    to[i] = '\0';
}

static int sf_list_volumes(FlairSFEntry *out, int16_t max)
{
    g_sf_nvols = 0;
    if (g_finder_desk == (finder_desk_t *)0) return 0;
    for (unsigned i = 0u; i < g_finder_desk->n &&
                          g_sf_nvols < (int)FINDER_VOLUME_SLOTS; i++) {
        const finder_desk_icon_t *ic = &g_finder_desk->icons[i];
        if (ic->kind != (uint8_t)FINDER_ICON_VOLUME) continue;
        sf_copy(g_sf_vols[g_sf_nvols].name, ic->name, FINDER_ICON_NAME_MAX);
        g_sf_vols[g_sf_nvols].dir = ic->dir_start;
        if (g_sf_nvols < max) {
            FlairSFEntry *e = &out[g_sf_nvols];
            sf_copy(e->name, ic->name, FLAIR_SF_NAME_MAX);
            e->is_dir = 1u;
            e->size = 0u;
        }
        g_sf_nvols++;
    }
    return g_sf_nvols;
}

static void sf_on_volume(finder_dir_id_t root, const char *label)
{
    g_sf_desk = 0;
    g_sf_root = root;
    g_sf_drive[0] = '\0';
    if ((root >> 16) != 0u) {
        g_sf_drive[0] = (char)('A' + finder_dir_drive(root, g_finder_drive));
        g_sf_drive[1] = ':'; g_sf_drive[2] = '\\'; g_sf_drive[3] = '\0';
    }
    sf_copy(g_sf_label, label, FINDER_ICON_NAME_MAX);
}

int sf_provider(const char *path, FlairSFEntry *out, int16_t max, void *user)
{
    sf_walk_t w;
    char comp[FLAIR_SF_NAME_MAX];
    const char *p = path;
    int rc;
    (void)user;
    if (g_sf_desk) {
        int n = sf_list_volumes(out, max);
        return n > max ? (int)max + 1 : n;
    }
    w.dir = g_sf_root;
    while (*p == '/') p++;
    while (*p != '\0') {
        int n = 0;
        while (*p != '\0' && *p != '/' && n < FLAIR_SF_NAME_MAX - 1) comp[n++] = *p++;
        comp[n] = '\0';
        while (*p == '/') p++;
        w.want = comp; w.at = w.dir; w.n = 0; w.max = 0; w.out = out;
        rc = finder_fat_enumerate((void *)0, w.at, sf_walk_cb, &w);
        if (rc != 1) return -1;
    }
    w.want = (const char *)0; w.at = w.dir; w.n = 0; w.max = max; w.out = out;
    rc = finder_fat_enumerate((void *)0, w.at, sf_walk_cb, &w);
    if (rc < 0) return -1;
    return rc == 2 ? (int)max + 1 : (int)w.n;
}

void sf_fill(flair_live_ctx_t *ctx, int l, int t, int r, int b, int part)
{
    blitter_fill_rect_clipped(&ctx->off, fta_rect(l, t, r, b),
                              flair_look_pixel_depth(ctx->off.bpp, part),
                              (const region_t *)0);
}

void sf_frame(flair_live_ctx_t *ctx, int l, int t, int r, int b)
{
    sf_fill(ctx, l, t, r, t + 1, (int)FLAIR_PART_FRAME);
    sf_fill(ctx, l, b - 1, r, b, (int)FLAIR_PART_FRAME);
    sf_fill(ctx, l, t, l + 1, b, (int)FLAIR_PART_FRAME);
    sf_fill(ctx, r - 1, t, r, b, (int)FLAIR_PART_FRAME);
}

void sf_text(flair_live_ctx_t *ctx, int x, int y, const char *s,
                    int fg, int bg)
{
    (void)text_draw_run(&ctx->off, x, y, s, FONT_CHICAGO, 0u,
                        flair_look_pixel_depth(ctx->off.bpp, fg),
                        flair_look_pixel_depth(ctx->off.bpp, bg),
                        (const text_clip_t *)0);
}

int sf_dos_path(const char *name, char *out)
{
    const char *p = g_sf.path;
    unsigned dir_len = 0, name_len = 0, k = 0, drive_len = 0;
    while (*p == '/') p++;
    while (p[dir_len] != '\0') dir_len++;
    while (name[name_len] != '\0') name_len++;
    while (g_sf_drive[drive_len] != '\0') drive_len++;
    /* Toolbox Gate §13: the good reply holds the complete DOS path and NUL. */
    if (drive_len + dir_len + (dir_len != 0) + name_len >= TBX_SF_REPLY_BYTES)
        return FLAIR_SF_ERR_PATH;

    for (; k < drive_len; k++) out[k] = g_sf_drive[k];
    for (; *p != '\0'; p++)
        out[k++] = (*p == '/') ? '\\' : *p;
    if (k > drive_len) out[k++] = '\\';
    for (; *name != '\0'; name++) out[k++] = (char)sf_upper(*name);
    out[k] = '\0';
    return FLAIR_SF_OK;
}

const char *sf_vol(void)
{
    if (g_sf_desk) return "Desktop";
    if (g_sf_label[0] != '\0') return g_sf_label;
    return g_finder_vol_label[0] ? g_finder_vol_label : "INITECH";
}

void sf_draw_static(flair_live_ctx_t *ctx, const sf_ui_t *u)
{
    const sf_geom_t *g = u->g;
    DrawDialog(&g_sf_dr);
    sf_fill(ctx, u->l + 4, u->t + 4, u->l + g->w - 4, u->t + g->h - 4,
            (int)FLAIR_PART_CONTENT);
    for (int k = 0; k < 3; k++) {
        if (k == 0) DrawControlDefaultRing(&g_sf_dr.window.port, &g_sf_btn[k]);
        DrawControl(&g_sf_dr.window.port, &g_sf_btn[k]);
    }
    DrawControl(&g_sf_dr.window.port, &g_sf_btn[3]);
    if (u->put) DrawControl(&g_sf_dr.window.port, &g_sf_btn[4]);
    if (!u->put)
        for (int x = u->l + g->btn_l; x < u->l + g->btn_l + 80; x += 2)
            sf_fill(ctx, x, u->t + 97, x + 1, u->t + 98, (int)FLAIR_PART_PLAT_INACTIVE_FRAME);
    if (u->put)
        sf_text(ctx, u->l + 23, u->t + 194, u->prompt,
                (int)FLAIR_PART_TEXT, (int)FLAIR_PART_CONTENT);
}

static rgn_rect_t sf_name_rect(const sf_ui_t *u)
{
    return fta_rect(u->l + 18, u->t + 212, u->l + 220, u->t + 234);
}

static void sf_draw_name(flair_live_ctx_t *ctx, const sf_ui_t *u)
{
    const FlairTE *te = &u->name.edit;
    rgn_rect_t r = sf_name_rect(u);
    int x = r.left + 3, y = r.top + 3;
    int16_t left, right;
    FlairSFName_selection(&u->name, &left, &right);
    int start = x + left, end = x + right;
    sf_fill(ctx, r.left, r.top, r.right, r.bottom, FLAIR_PART_CONTENT);
    sf_frame(ctx, r.left, r.top, r.right, r.bottom);
    sf_text(ctx, x, y, te->text, FLAIR_PART_TEXT, FLAIR_PART_CONTENT);
    if (te->selStart == te->selEnd) {
        sf_fill(ctx, start, y, start + 1, r.bottom - 3, FLAIR_PART_FRAME);
    } else {
        /* In the native Save capture, a fully selected name highlights
         * through the blank space at the end of the field. */
        if (te->selStart == 0 && te->selEnd == te->teLength) {
            start = r.left + 2;
            end = r.right - 2;
        }
        text_clip_t clip = {0, 0, start, r.top + 2, end, r.bottom - 2};
        sf_fill(ctx, clip.left, clip.top, clip.right, clip.bottom, FLAIR_PART_FRAME);
        (void)text_draw_run(&ctx->off, x, y, te->text, FONT_CHICAGO, 0u,
            flair_look_pixel_depth(ctx->off.bpp, FLAIR_PART_CONTENT),
            flair_look_pixel_depth(ctx->off.bpp, FLAIR_PART_FRAME), &clip);
    }
}

void sf_draw_dynamic(flair_live_ctx_t *ctx, sf_ui_t *u)
{
    const sf_geom_t *g = u->g;
    int lx = u->l + g->list_l, ly = u->t + 35;
    int lb = ly + g->rows * 18 + 2, bx = u->scroll.contrlRect.left;
    int top = GetControlValue(&u->scroll);
    const char *fold = (const char *)0;
    for (const char *q = g_sf.path; *q != '\0'; q++)
        if (*q == '/' && q[1] != '\0') fold = q + 1;
    if (fold == (const char *)0) fold = sf_vol();
    sf_fill(ctx, u->l + g->pop_l, u->t + 12, u->l + g->pop_r, u->t + 31,
            (int)FLAIR_PART_PLAT_FACE);
    sf_frame(ctx, u->l + g->pop_l, u->t + 12, u->l + g->pop_r, u->t + 31);
    sf_text(ctx, u->l + g->pop_l + 6, u->t + 12 + 2, fold,
            (int)FLAIR_PART_TEXT, (int)FLAIR_PART_PLAT_FACE);
    for (int k = 0; k < 4; k++)
        sf_fill(ctx, u->l + g->pop_r - 15 + k, u->t + 12 + 8 + k,
                u->l + g->pop_r - 8 - k, u->t + 12 + 9 + k, (int)FLAIR_PART_FRAME);
    sf_fill(ctx, lx, ly, lx + 218, lb, (int)FLAIR_PART_CONTENT);
    sf_frame(ctx, lx, ly, lx + 218, lb);
    DrawControl(&g_sf_dr.window.port, &u->scroll);
    for (int r = 0; r < g->rows && top + r < g_sf.count; r++) {
        int i = top + r, y = ly + 1 + r * 18;
        int hil = (i == u->sel);
        if (hil) sf_fill(ctx, lx + 1, y, bx, y + 18, (int)FLAIR_PART_FRAME);
        sf_text(ctx, lx + 22, y + 1, g_sf.entries[i].name,
                hil ? (int)FLAIR_PART_CONTENT : (int)FLAIR_PART_TEXT,
                hil ? (int)FLAIR_PART_FRAME : (int)FLAIR_PART_CONTENT);
    }
    sf_text(ctx, u->l + g->btn_l, u->t + 12 + 2, sf_vol(),
            (int)FLAIR_PART_TEXT, (int)FLAIR_PART_CONTENT);
    if (u->put) sf_draw_name(ctx, u);
}

void sf_select(sf_ui_t *u, int i)
{
    int top = GetControlValue(&u->scroll);
    if (g_sf.count <= 0) { u->sel = -1; return; }
    if (i < 0) i = 0;
    if (i >= g_sf.count) i = g_sf.count - 1;
    u->sel = i;
    FlairSF_select(&g_sf, (int16_t)i);
    if (i < top) SetControlValue(&u->scroll, (int16_t)i);
    else if (i >= top + u->g->rows)
        SetControlValue(&u->scroll, (int16_t)(i - u->g->rows + 1));
}

void sf_reset_view(sf_ui_t *u)
{
    int max = g_sf.count - u->g->rows;
    u->scroll.contrlMax = (int16_t)(max > 0 ? max : 0);
    u->scroll.contrlHilite = max > 0 ? 0 : 255;
    SetControlValue(&u->scroll, 0);
    u->sel = -1;
    if (!u->put) sf_select(u, 0);
}

/* Inside Macintosh: Macintosh Toolbox Essentials, "Scrolling Through a
 * Document." An arrow moves one row, the track moves one page, and the thumb
 * follows the pointer with its original grab offset. An arrow stays
 * highlighted while the button is held with the pointer inside it. */
static void sf_track_scroll(flair_live_ctx_t *ctx, const boot_info_t *bi,
                            sf_ui_t *u, int part, int16_t start_y)
{
    ControlRecord *bar = &u->scroll;
    uint32_t start = flair_tick_count();
    uint32_t repeat = start + WSCROLL_REPEAT_DELAY;
    int page = u->g->rows - 1;
    int delta = 0, cancel = 0;
    int is_arrow = part == inUpButton || part == inDownButton;
    int grab = start_y - ctrl_thumb_y(bar);
    int16_t last_y = start_y;
    switch (part) {
    case inUpButton:   delta = -1;    break;
    case inDownButton: delta =  1;    break;
    case inPageUp:     delta = -page; break;
    case inPageDown:   delta =  page; break;
    }
    if (delta) {
        if (is_arrow) bar->contrlHilite = (int16_t)part;
        SetControlValue(bar, (int16_t)(GetControlValue(bar) + delta));
        sf_draw_dynamic(ctx, u);
        flair_desktop_present(bi, &ctx->off);
    }
    for (;;) {
        EventRecord ev;
        int got = WaitNextEvent(&g_flair_kbd_ring, everyEvent, &ev, 1u);
        int released = got && ev.what == mouseUp;
        int16_t old = GetControlValue(bar);
        int16_t old_hilite = bar->contrlHilite;
        flair_live_cursor_track(&ev);
        if (got) flair_live_emit_evt(&ev);
        if (flair_live_track_cut(start, &cancel)) break;
        if (part == inThumb && ev.where.v != last_y) {
            SetControlValue(bar, ctrl_value_from_thumb_y(bar, (int16_t)(ev.where.v - grab)));
            last_y = ev.where.v;
        } else if (delta) {
            int inside = !released && TestControl(bar, ev.where) == part;
            if (is_arrow) bar->contrlHilite = (int16_t)(inside ? part : 0);
            if (inside && (int32_t)(ev.when - repeat) >= 0) {
                SetControlValue(bar, (int16_t)(old + delta));
                repeat = ev.when + WSCROLL_REPEAT_RATE;
            }
        }
        if (GetControlValue(bar) != old || bar->contrlHilite != old_hilite) {
            sf_draw_dynamic(ctx, u);
            flair_desktop_present(bi, &ctx->off);
        }
        if (released) break;
    }
    if (bar->contrlHilite != 0) {
        bar->contrlHilite = 0;
        sf_draw_dynamic(ctx, u);
        flair_desktop_present(bi, &ctx->off);
    }
}

void sf_report(const char *what, const sf_ui_t *u)
{
    serial_puts("TENANT-SF ");
    serial_puts(what);
    serial_puts(" dir=");
    if (g_sf_desk) serial_puts("Desktop");
    else {
        if (g_sf_drive[0] != '\0') { serial_putc(g_sf_drive[0]); serial_putc(':'); }
        serial_puts(g_sf.path);
    }
    serial_puts(" n=");
    serial_puti((int32_t)g_sf.count);
    if (u->put) { serial_puts(" name="); serial_puts(u->name.edit.text); }
    serial_putc('\n');
}

int sf_name_ok(const char *n)
{
    int i = 0, base = 0, ext = -1;
    if (n[0] == '\0' || n[0] == '.') return 0;
    for (; n[i] != '\0'; i++) {
        /* Toolbox Gate §13 takes a leaf name in the displayed folder.
         * A DOS path or drive prefix would change the destination. */
        if (n[i] == '\\' || n[i] == '/' || n[i] == ':') return 0;
        if (n[i] == '.') { if (ext >= 0) return 0; ext = 0; continue; }
        if (ext >= 0) ext++; else base++;
    }
    return base >= 1 && base <= 8 && ext <= 3;
}

void sf_button(ControlRecord *c, const sf_ui_t *u, int y, const char *t)
{
    control_init(c, pushButton,
                 fta_rect(u->l + u->g->btn_l, u->t + y,
                          u->l + u->g->btn_l + 80, u->t + y + 20),
                 0, 0, 1, 1, t);
}

static void sf_directory_error(flair_live_ctx_t *ctx, const boot_info_t *bi, int error)
{
    static const char *const ok[] = { "OK" };
    const char *text[] = { "The folder could not be read." };
    if (error == FLAIR_SF_ERR_OVERFLOW)
        text[0] = "The folder has too many entries to display.";
    else if (error == FLAIR_SF_ERR_PATH)
        text[0] = "The folder path is too long.";
    flair_live_alert_open(ctx, bi, text, 1, ok, 1, 1);
    if (error == FLAIR_SF_ERR_PATH) serial_puts("TENANT-SF path too long\n");
    (void)flair_live_alert_run(ctx, bi);
}

static int sf_confirm_save(flair_live_ctx_t *ctx, const boot_info_t *bi,
                           const char *name, const char *path)
{
    /* Inside Macintosh: Files, p. 3-7 and Fig. 3-4: confirm a name
     * conflict at the destination, independent of the displayed list. */
    int32_t attr = tbx_sf_attributes(path);
    if (attr == TBX_ERR_DOS(INT21_ERR_FILE_NOT_FOUND)) return 1;
    if (attr < 0) {
        sf_directory_error(ctx, bi, FLAIR_SF_ERR_PROVIDER);
        return 0;
    }
    if (attr & (DIR_ATTR_DIRECTORY | DIR_ATTR_VOLLABEL)) {
        static const char *const ok[] = { "OK" };
        static const char *const conflict[] = {
            "That name is already in use.",
            "Choose another file name."
        };
        flair_live_alert_open(ctx, bi, conflict, 2, ok, 1, 1);
        serial_puts("TENANT-SF name conflict ");
        serial_puts(name);
        serial_putc('\n');
        (void)flair_live_alert_run(ctx, bi);
        return 0;
    }

    static char line[FINDER_ALERT_LINE_MAX];
    static const char *const buttons[] = { "Replace", "Cancel" };
    const char *text[] = { line };
    const char prefix[] = "Replace existing \"";
    int i = 0;
    for (; prefix[i] != '\0'; i++) line[i] = prefix[i];
    for (const char *p = name; *p != '\0'; p++) line[i++] = *p;
    line[i++] = '"'; line[i++] = '?'; line[i] = '\0';
    flair_live_alert_open(ctx, bi, text, 1, buttons, 2, 1);
    serial_puts("TENANT-SF replace ");
    serial_puts(name);
    serial_putc('\n');
    return flair_live_alert_run(ctx, bi) == 1;
}

static void sf_track_name(flair_live_ctx_t *ctx, const boot_info_t *bi,
                          sf_ui_t *u, const EventRecord *down)
{
    int x = sf_name_rect(u).left + 3;
    uint32_t start = flair_tick_count();
    int cancel = 0;
    int16_t last_x = down->where.h;
    u->sel = -1;
    FlairSFName_click(&u->name, (int16_t)(last_x - x),
                      (down->modifiers & FLAIR_EVT_MOD_SHIFT_KEY) != 0);
    sf_draw_name(ctx, u);
    flair_desktop_present(bi, &ctx->off);
    for (;;) {
        EventRecord ev;
        int got = WaitNextEvent(&g_flair_kbd_ring, everyEvent, &ev, 1u);
        flair_live_cursor_track(&ev);
        if (got) flair_live_emit_evt(&ev);
        if (flair_live_track_cut(start, &cancel)) break;
        if (last_x != ev.where.h) {
            last_x = ev.where.h;
            FlairSFName_click(&u->name, (int16_t)(last_x - x), 1);
            sf_draw_name(ctx, u);
            flair_desktop_present(bi, &ctx->off);
        }
        if (got && ev.what == mouseUp) break;
    }
}

/* Show the Desktop level, or the top of the disk sf_on_volume chose. */
static int sf_reopen(sf_ui_t *u)
{
    Cell cs;
    int rc;
    cs.h = 218; cs.v = 18;
    rc = FlairSF_open(&g_sf, sf_provider, (void *)0, cs,
                      fta_rect(0, 0, 218, 18 * u->g->rows));
    if (rc == FLAIR_SF_OK) sf_reset_view(u);
    sf_report(g_sf_desk ? "desktop" : "volume", u);
    return rc;
}

int sf_run(flair_live_ctx_t *ctx, const boot_info_t *bi, sf_ui_t *u,
                  char *out)
{
    const sf_geom_t *g = u->g;
    uint32_t t0 = flair_tick_count(), last_click = 0u;
    int last_row = -1, cancel = 0, good = 0, k;
    int lx, ly, right;
    const char *name = u->name.edit.text;
    u->l = (FLAIR_SCREEN_W - g->w) / 2;
    u->t = (FLAIR_SCREEN_H - g->h) / 2;
    lx = u->l + g->list_l;
    ly = u->t + 35;
    right = lx + 218;
    control_init(&u->scroll, scrollBar,
                 fta_rect(right - FLAIR_CHROME_SCROLLBAR_W, ly, right,
                          ly + g->rows * 18 + 2), 0, 0, 0, 1, "");
    sf_reset_view(u);
    sf_button(&g_sf_btn[0], u, g->def_y, u->put ? "Save" : "Open");
    sf_button(&g_sf_btn[1], u, g->cancel_y, "Cancel");
    sf_button(&g_sf_btn[2], u, g->desk_y, "Desktop");
    sf_button(&g_sf_btn[3], u, g->eject_y, "Eject");
    sf_button(&g_sf_btn[4], u, g->new_y, "New");
    g_sf_btn[3].contrlHilite = 255;
    g_sf_btn[4].contrlHilite = 255;
    for (k = 0; k < 3; k++) {
        g_sf_it[k].type = ctrlItem;
        g_sf_it[k].ctrl = &g_sf_btn[k];
        g_sf_it[k].rect = g_sf_btn[k].contrlRect;
        g_sf_it[k].text = (const char *)0;
        g_sf_it[k].enabled = 1u;
        g_sf_it[k]._pad[0] = g_sf_it[k]._pad[1] = g_sf_it[k]._pad[2] = 0u;
    }
    fta_rgn(&g_sf_rs); fta_rgn(&g_sf_rc); fta_rgn(&g_sf_ru);
    (void)NewDialog(&g_sf_dr, fta_rect(u->l, u->t, u->l + g->w, u->t + g->h), "",
                    g_sf_it, 3u, 1u, 2u, (WindowMgr *)0,
                    &g_sf_rs.r, &g_sf_rc.r, &g_sf_ru.r);
    g_sf_dr.window.port.portBits.bm = ctx->off;
    g_sf_dr.window.port.visRgn = (region_t *)0;
    g_sf_dr.window.port.clipRgn = (region_t *)0;
    g_sf_dr.window.port.portRect = region_get_bbox(g_sf_dr.window.strucRgn);
    sf_draw_static(ctx, u);
    sf_draw_dynamic(ctx, u);
    flair_desktop_present(bi, &ctx->off);
    sf_report(u->put ? "put up" : "get up", u);
    for (;;) {
        EventRecord ev;
        uint16_t hit = 0u;
        int act = 0;
        int directory_error = FLAIR_SF_OK;
        int g2 = WaitNextEvent(&g_flair_kbd_ring, everyEvent, &ev, 3u);
        flair_live_cursor_track(&ev);
        if (flair_live_track_cut(t0, &cancel)) { act = 2; }
        else if (!g2) continue;
        else {
            flair_live_emit_evt(&ev);
            if (DialogModalDispatch(&g_sf_dr, &ev, (dialog_modal_block_fn)0,
                                    (void *)0) != FLAIR_MODAL_CAPTURE)
                continue;
            if (ev.what == (uint16_t)keyDown || ev.what == (uint16_t)autoKey) {
                uint8_t a = (uint8_t)(ev.message & 0xFFu);
                uint8_t vk = (uint8_t)((ev.message >> 8) & 0xFFu);
                if (vk == 0x48u && a == 0u) { sf_select(u, u->sel - 1); }
                else if (vk == 0x50u && a == 0u) { sf_select(u, u->sel + 1); }
                else if (u->put && FlairSFName_key(&u->name, ev.message, ev.modifiers)) {
                    u->sel = -1;
                } else if (DialogHandleEvent(&g_sf_dr, &ev, (dialog_filter_fn)0, &hit)) {
                    act = (int)hit;
                }
            } else if (ev.what == (uint16_t)mouseDown) {
                int part = TestControl(&u->scroll, ev.where);
                if (part) {
                    last_row = -1;
                    sf_track_scroll(ctx, bi, u, part, ev.where.v);
                } else if (u->put && wscroll_pt_in(sf_name_rect(u), ev.where)) {
                    last_row = -1;
                    sf_track_name(ctx, bi, u, &ev);
                } else if (ev.where.h > lx && ev.where.h < u->scroll.contrlRect.left &&
                    ev.where.v > ly && ev.where.v < ly + 1 + g->rows * 18) {
                    int row = GetControlValue(&u->scroll) + (ev.where.v - ly - 1) / 18;
                    if (row < g_sf.count) {
                        if (row == last_row &&
                            ev.when - last_click <= (uint32_t)flair_double_click_ticks)
                            act = 1;
                        sf_select(u, row);
                        last_row = row;
                        last_click = ev.when;
                    }
                } else if (ev.where.h >= u->l + g->pop_l && ev.where.h < u->l + g->pop_r &&
                           ev.where.v >= u->t + 12 && ev.where.v < u->t + 31) {
                    if (g_sf.path[1] == '\0' && !g_sf_desk) {
                        g_sf_desk = 1;              /* above a disk's top */
                        directory_error = sf_reopen(u);
                    } else {
                        directory_error = FlairSF_up(&g_sf);
                        if (directory_error == FLAIR_SF_OK) sf_reset_view(u);
                    }
                } else if (DialogHandleEvent(&g_sf_dr, &ev, (dialog_filter_fn)0, &hit)) {
                    act = (int)hit;
                }
            } else if (ev.what == (uint16_t)mouseUp && g_sf_dr.trackingItem) {
                if (DialogHandleEvent(&g_sf_dr, &ev, (dialog_filter_fn)0, &hit))
                    act = (int)hit;
            }
            if (g_sf_dr.trackingItem || ev.what == (uint16_t)mouseUp)
                flair_desktop_present(bi, &ctx->off);
        }
        if (act == 2) break;
        if (act == 3) {
            g_sf_desk = 1;
            directory_error = sf_reopen(u);
        } else if (act == 1) {
            if (g_sf_desk) {
                /* Only a disk opens here; nothing is saved on the Desktop. */
                /* The list is alphabetized (stdfile.c): find the disk by its
                 * name. A FAT label has at most 11 characters, so the list's
                 * 12-character names are whole. */
                int v = -1;
                for (int j = 0; u->sel >= 0 && u->sel < g_sf.count && j < g_sf_nvols && v < 0; j++) {
                    int k = 0;
                    while (k < FLAIR_SF_NAME_MAX - 1 && g_sf_vols[j].name[k] != '\0' &&
                           g_sf_vols[j].name[k] == g_sf.entries[u->sel].name[k]) k++;
                    if (g_sf.entries[u->sel].name[k] == '\0' &&
                        (k == FLAIR_SF_NAME_MAX - 1 || g_sf_vols[j].name[k] == '\0')) v = j;
                }
                if (v >= 0) {
                    sf_on_volume(g_sf_vols[v].dir, g_sf_vols[v].name);
                    directory_error = sf_reopen(u);
                }
            } else if (u->sel >= 0 && g_sf.entries[u->sel].is_dir) {
                directory_error = FlairSF_navigate(&g_sf, (int16_t)u->sel);
                if (directory_error == FLAIR_SF_OK)
                    sf_reset_view(u);
            } else if (u->put ? sf_name_ok(name) : u->sel >= 0) {
                const char *leaf = u->put ? name : g_sf.entries[u->sel].name;
                directory_error = sf_dos_path(leaf, out);
                if (directory_error == FLAIR_SF_OK) {
                    if (!u->put || sf_confirm_save(ctx, bi, leaf, out)) {
                        good = 1;
                        break;
                    }
                    sf_draw_static(ctx, u);
                }
            } else if (u->put) {
                static const char *const nl[2] = {
                    "That is not a valid DOS file name.",
                    "Use up to 8 letters, a dot, then 3 more." };
                static const char *const ok[1] = { "OK" };
                flair_live_alert_open(ctx, bi, nl, 2, ok, 1, 1);
                serial_puts("TENANT-SF badname ");
                serial_puts(name);
                serial_putc('\n');
                (void)flair_live_alert_run(ctx, bi);
                sf_draw_static(ctx, u);
                sf_draw_dynamic(ctx, u);
                flair_desktop_present(bi, &ctx->off);
                continue;
            }
        }
        if (directory_error != FLAIR_SF_OK) {
            sf_directory_error(ctx, bi, directory_error);
            sf_draw_static(ctx, u);
        }
        sf_draw_dynamic(ctx, u);
        flair_desktop_present(bi, &ctx->off);
    }
    DisposeDialog(&g_sf_dr, (WindowMgr *)0);
    WindowMgr_invalidate_desktop(ctx->wm, fta_rect(u->l, u->t, u->l + g->w, u->t + g->h));
    finder_desk_repaint(ctx, bi);
    return good;
}

void flair_live_tenant_sf(flair_live_ctx_t *ctx, const boot_info_t *bi)
{
    static sf_ui_t u;
    static char out[TBX_SF_REPLY_BYTES];
    const char *prompt, *name;
    int put, good = 0, rc;
    Cell cs;
    rgn_rect_t rv;
    if (!tbx_take_sf(&put, &prompt, &name)) return;
    u.put = put;
    u.prompt = prompt;
    u.g = &g_sf_geom[put ? 1 : 0];
    FlairSFName_init(&u.name, name);
    out[0] = '\0';
    cs.h = 218; cs.v = 18;
    rv = fta_rect(0, 0, 218, 18 * u.g->rows);
    sf_on_volume(0u, "");                     /* every dialog opens on C: */
    rc = FlairSF_open(&g_sf, sf_provider, (void *)0, cs, rv);
    if (rc != FLAIR_SF_OK) {
        serial_puts("TENANT-SF fail open\n");
        sf_directory_error(ctx, bi, rc);
    } else {
        good = sf_run(ctx, bi, &u, out);
    }
    serial_puts("TENANT-SF-REPLY good=");
    serial_putu((uint32_t)good);
    if (good) { serial_puts(" path="); serial_puts(out); }
    serial_putc('\n');
    tbx_sf_answer(good, out);
    flair_live_tenant_service(ctx, bi);
}

DialogRecord g_fc_dr;

DialogItem g_fc_it[2];

ControlRecord g_fc_bar;

finder_win_rgn_t g_fc_rs, g_fc_rc, g_fc_ru;

void flair_live_tenant_filecopy(flair_live_ctx_t *ctx, const boot_info_t *bi)
{
    const char *cap, *src, *dst;
    if (tbx_take_filecopy(&cap, &src, &dst))
        finder_filecopy_run(ctx, bi, cap, src, dst);
}
