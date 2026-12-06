/*
 * os/flair/finder_ops.c -- the R3.4a Finder FILE OPERATIONS (THE ARTIFACT).
 *
 * beads: initech-34dh (reslice 1/3 of initech-tdnl.11).
 * Ref:   os/flair/finder_ops.h -- the contract: what the user sees and the
 *          period references, the drop-target table, the refusal ladder and
 *          its order, Trash staging + kind=5 origins, the serial lines the
 *          kernel prints, and the mutant knobs;
 *        docs/design/GUI-remediation-R3-finder-design.md F1.4/F1.5/F2.2/F3.1.
 *
 * Artifact C per ADR-0002: freestanding, no allocation, no libc, no serial
 * (os/flair files never call serial_puts -- the kernel prints the outcome),
 * deterministic, ASCII-only. Dual-compiles for harness/proptest/
 * test_finder_ops.c.
 * ADR-0014 lane 2: this resident model keeps drag resolution, highlighting,
 * boot-time origin loading and the enumeration callback. Operation bodies
 * live in finder_ops.c; resident callers resolve to ordinary C calls.
 */
#include "finder_ops_private.h"

static char fo_upper(char c)
{
    return (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
}

/* Case-insensitive 8.3 compare (FAT names are case-insensitive). */
static int fo_ieq(const char *a, const char *b)
{
    if (a == (const char *)0 || b == (const char *)0) return 0;
    while (*a != '\0' && fo_upper(*a) == fo_upper(*b)) { a++; b++; }
    return fo_upper(*a) == fo_upper(*b);
}

/* The icon model a target's slot names (the desktop for -1), re-based onto
 * the window's current content rect (finder_win_view, bead initech-tdnl.34). */
static finder_desk_t *fo_surface(finder_shell_t *sh, int slot)
{
    if (slot < 0) return &sh->desk;
    return finder_win_view(sh, slot);
}

/* A global point re-based onto window `fw`'s icon model: the offset INTO the
 * window's content rect, added to the model's own origin. Every caller syncs
 * the model first (finder_win_view, bead initech-tdnl.34), so the model's
 * bounds ARE the content rect and this is the identity; it stays written
 * relative so drop targeting cannot drift if that ever stops being true. */
static void fo_to_view(const finder_window_t *fw, int16_t h, int16_t v,
                       int16_t *vh, int16_t *vv)
{
    rgn_rect_t c = region_get_bbox(fw->rec.contRgn);
    *vh = (int16_t)(fw->view.bounds.left + (h - c.left));
    *vv = (int16_t)(fw->view.bounds.top  + (v - c.top));
}

/* ===========================================================================
 * TARGET RESOLUTION
 * ===========================================================================*/

finder_tgt_t finder_ops_resolve(finder_shell_t *sh, int src_slot,
                                int src_idx, int16_t h, int16_t v)
{
    finder_tgt_t t;
    flair_point_t pt;
    WindowPtr w = (WindowPtr)0;
    flair_part_code_t part;

    t.kind = (uint8_t)FINDER_TGT_NONE;
    t.slot = -1;
    t.idx  = -1;
    t.dir  = 0u;
    if (sh == (finder_shell_t *)0 || sh->wm == (WindowMgr *)0) return t;

    pt.h = h;
    pt.v = v;
    part = FindWindow(sh->wm, pt, &w);

    if (part == inContent) {
        const finder_window_t *fw;
        int16_t vh, vv;
        int s = finder_win_slot_of(sh, w);
        int j;

        if (s < 0) return t;            /* another tenant's window: no target */
        (void)finder_win_view(sh, s);   /* re-base onto the live content rect */
        fw = &sh->windows[s];
        fo_to_view(fw, h, v, &vh, &vv);
        j = finder_desk_hit(&fw->view, vh, vv);
        int group_member = s == src_slot && j >= 0 &&
            (j == src_idx || (src_idx >= 0 && src_idx < fw->view.n &&
             fw->view.icons[src_idx].selected && fw->view.icons[j].selected));
        if (j >= 0 && !group_member &&
            fw->view.icons[j].kind == (uint8_t)FINDER_ICON_FOLDER) {
            t.kind = (uint8_t)FINDER_TGT_FOLDER;
            t.slot = (int8_t)s;
            t.idx  = (int16_t)j;
            t.dir  = fw->view.icons[j].dir_start;
        } else if (s == src_slot) {
            t.kind = (uint8_t)FINDER_TGT_REPOSITION;
            t.slot = (int8_t)s;
        } else {
            t.kind = (uint8_t)FINDER_TGT_WINDOW;
            t.slot = (int8_t)s;
            t.dir  = fw->dir_start;
        }
        return t;
    }

    if (part == inDesk) {
        int j = finder_desk_hit(&sh->desk, h, v);
        if (j < 0) return t;
        if (sh->desk.icons[j].kind == (uint8_t)FINDER_ICON_TRASH) {
            t.kind = (uint8_t)FINDER_TGT_TRASH;
            t.idx  = (int16_t)j;
        } else if (sh->desk.icons[j].kind == (uint8_t)FINDER_ICON_VOLUME) {
            t.kind = (uint8_t)FINDER_TGT_VOLUME;
            t.idx  = (int16_t)j;
            t.dir  = sh->desk.icons[j].dir_start;
        }
    }
    return t;
}

int finder_ops_tgt_hilites(const finder_tgt_t *t)
{
    if (t == (const finder_tgt_t *)0 || t->idx < 0) return 0;
    return t->kind == (uint8_t)FINDER_TGT_FOLDER ||
           t->kind == (uint8_t)FINDER_TGT_VOLUME ||
           t->kind == (uint8_t)FINDER_TGT_TRASH;
}

static void fo_set_hilite(finder_shell_t *sh, const finder_tgt_t *t,
                          uint8_t on)
{
    finder_desk_t *fd = fo_surface(sh, (int)t->slot);
    rgn_rect_t cell;

    if (fd == (finder_desk_t *)0 || t->idx < 0 || t->idx >= (int16_t)fd->n)
        return;
    fd->icons[t->idx].hilite = on;
    cell = finder_desk_cell_rect(fd, (int)t->idx);
    if (t->slot < 0) finder_desk_invalidate(sh->wm, cell, cell);
    else             finder_win_invalidate(sh, (int)t->slot, cell, cell);
}

int finder_ops_track_hilite(finder_shell_t *sh, finder_tgt_t *cur,
                            const finder_tgt_t *next)
{
    int ch = finder_ops_tgt_hilites(cur);
    int nh = finder_ops_tgt_hilites(next);

    if (sh == (finder_shell_t *)0 || cur == (finder_tgt_t *)0 ||
        next == (const finder_tgt_t *)0)
        return 0;
    if (ch == nh && (!ch || (cur->slot == next->slot && cur->idx == next->idx))) {
        *cur = *next;
        return 0;
    }
    if (ch) fo_set_hilite(sh, cur, 0u);
    if (nh) fo_set_hilite(sh, next, 1u);
    *cur = *next;
    return 1;
}

/* ===========================================================================
 * THE DROP
 * ===========================================================================*/

uint16_t finder_shell_load_origins(finder_shell_t *sh, const uint8_t *buf,
                                   uint32_t len)
{
    int n;
    if (sh == (finder_shell_t *)0) return 0u;
    sh->n_origins = 0u;
    n = finder_desk_db_get_origins(buf, len, sh->origins,
                                   (uint16_t)FINDER_DB_MAX_ORIGINS);
    if (n <= 0) return 0u;
    sh->n_origins = (uint16_t)n;
    return (uint16_t)n;
}

int fo_entry_cb(const finder_dirent_t *e, void *u)
{
    fo_entry_probe_t *p = (fo_entry_probe_t *)u;
    if (!fo_ieq(e->name83, p->name)) return 0;
    p->meta.attribute = e->attribute;
    p->meta.size = e->size;
    p->meta.date = e->date;
    p->meta.time = e->time;
    p->cluster=e->start_cluster;
    p->found = 1;
    return 1;
}
/* Ref: ADR-0014 DEC-14-8/-10; finder_ops.h refusal ladder and origins.
 * User-initiated move, Replace, Put Away and Trash rename bodies, desktop component.
 * Host suites include this same source; production reaches ordinary C calls. */
#include "finder_ops_private.h"
static void fo_copy83(char *dst, const char *src)
{
    uint32_t i = 0u;
    if (src != (const char *)0) {
        while (i < (uint32_t)(FINDER_DESK_NAME_MAX - 1) && src[i] != '\0') {
            dst[i] = src[i];
            i++;
        }
    }
    while (i < (uint32_t)FINDER_DESK_NAME_MAX) dst[i++] = '\0';
}

static void fo_zero(void *p, uint32_t n)
{
    uint8_t *b = (uint8_t *)p;
    for (uint32_t i = 0u; i < n; i++) b[i] = 0u;
}

static void fo_follow(finder_shell_t *sh,const finder_desk_icon_t *ic,
                       finder_dir_id_t parent,const char *name)
{
    int slot;
    if(ic->kind!=FINDER_ICON_FOLDER) return;
    slot=finder_win_find(sh,ic->dir_start);
    if(slot<0 || sh->windows[slot].is_root) return;
    sh->windows[slot].parent=parent;
    fo_copy83(sh->windows[slot].name83,name);
    SetWTitle(sh->wm,&sh->windows[slot].rec,name);
}

static int fo_slot_ok(const finder_shell_t *sh, int slot)
{
    return sh != (const finder_shell_t *)0 &&
           slot >= 0 && slot < sh->window_cap && sh->windows[slot].open;
}

static char fo_action_upper(char c)
{
    return (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
}

static int fo_action_ieq(const char *a, const char *b)
{
    if (a == (const char *)0 || b == (const char *)0) return 0;
    while (*a != '\0' && fo_action_upper(*a) == fo_action_upper(*b)) { a++; b++; }
    return fo_action_upper(*a) == fo_action_upper(*b);
}

static void fo_action_to_view(const finder_window_t *fw, int16_t h, int16_t v,
                       int16_t *vh, int16_t *vv)
{
    rgn_rect_t c = region_get_bbox(fw->rec.contRgn);
    *vh = (int16_t)(fw->view.bounds.left + (h - c.left));
    *vv = (int16_t)(fw->view.bounds.top  + (v - c.top));
}
const char *finder_ops_reason(finder_win_status_t st)
{
    if (st == FINDER_WIN_ERR_MOVE_UNCERTAIN) return "uncertain";
    if (st == FINDER_WIN_ERR_WRITEPROTECT) return "write-protect";
    if (st == FINDER_WIN_ERR_SAMEDIR) return "samedir";
    if (st == FINDER_WIN_ERR_CYCLE)   return "cycle";
    if (st == FINDER_WIN_ERR_EXISTS)  return "exists";
    if (st == FINDER_WIN_ERR_SERVICE) return "service";
    if (st == FINDER_WIN_ERR_LOCKED)  return "locked";
    if (st == FINDER_WIN_ERR_STALE)   return "stale";
    if (st == FINDER_WIN_ERR_NOTRASH) return "notrash";
    return "err";
}

static finder_win_status_t fo_refuse(finder_move_result_t *out,
                                     finder_win_status_t st)
{
    out->status = st;
    return st;
}

/* The icon can predate a lock. Query the binding at the destructive boundary.
 * Ref: Apple_Macintosh_System_Software_Users_Guide_V6.0.pdf pp. 88, 112
 * (unlock before discarding); audit L118. No local Finder message reference. */




/* Remove icon `idx` from a window's model, keeping every other icon exactly
 * where it is (a period Finder window does not re-flow when an item leaves). */
/* The window's per-entry FAT metadata (finder_window_t.meta: size, date,
 * time, attribute -- the list view's columns and sort keys) is a PARALLEL
 * array, same indices as the icons: it shifts with them, or every survivor
 * past `idx` would be drawn and sorted with its neighbour's size and date
 * (review of bead initech-vnl4: Put Away now removes in place, where it used
 * to re-enumerate). Each icon carries its own `selected`, so the selection
 * shifts with it.
 * MUTANT FINDER_OPS_MUT_REMOVE_NO_META (contract; test-finder-ops O16): the icons
 * shift, the metadata does not. NEVER in a real build. */
static void fo_remove_icon(finder_window_t *w, int idx)
{
    for (int i = idx; i + 1 < (int)w->view.n; i++) {
        w->view.icons[i] = w->view.icons[i + 1];
        if (w->meta != (finder_win_meta_t *)0) w->meta[i] = w->meta[i + 1];
    }
    w->view.n = (uint16_t)(w->view.n - 1u);
    if (w->key_focus == idx + 1) w->key_focus = 0u;
    else if (w->key_focus > idx + 1) w->key_focus--;
    finder_click_reset(&w->click);       /* stored indices shifted             */
}

/* "The next free row-major grid cell" (finder_ops.h): the LOWEST cell whose
 * sprite origin no icon of `dw` occupies. Found by bead initech-tdnl.39's put
 * back: the cell used to be indexed by the icon COUNT, which lands ON an icon
 * whenever an earlier item left the window -- a period window does not
 * re-flow (fo_remove_icon) -- so README.TXT put back from the Trash into a
 * root window still showing APPS in cell 1 was drawn on top of APPS. At most
 * n+1 cells are tried, so the walk always ends. */
static void fo_free_cell(finder_window_t *dw, int16_t *x, int16_t *y)
{
    rgn_rect_t doc = finder_win_doc_rect(dw);
    for (int c = 0;; c++) {
        int i = 0;
        finder_win_grid_origin(doc, c, x, y);
        while (i < (int)dw->view.n &&
               (dw->view.icons[i].x != *x || dw->view.icons[i].y != *y))
            i++;
        if (i == (int)dw->view.n) return;
    }
}

static int fo_origin_room(const finder_shell_t *sh, finder_dir_id_t dir, uint16_t need)
{
    unsigned count = 0, drive = finder_dir_drive(dir, sh->volume_drive);
    for (uint16_t i = 0; i < sh->n_origins; i++)
        if (finder_dir_drive(sh->origins[i].dir_start, sh->volume_drive) == drive)
            count++;
    return count + need <= FINDER_DB_MAX_ORIGINS &&
           sh->n_origins + need <= FINDER_ALL_ORIGINS;
}

static void fo_origin_add(finder_shell_t *sh, finder_move_result_t *out)
{
    int idx = finder_shell_trash_origin(sh, out->to_dir, out->as);
    if (idx < 0) {
        if (!fo_origin_room(sh, out->from_dir, 1u)) {
            out->origin_lost = 1u;
            return;
        }
        idx = sh->n_origins++;
    }
    finder_origin_rec_t *o = &sh->origins[idx];
    o->dir_start = out->from_dir;
    o->flags = out->renamed ? (uint8_t)FINDER_ORIGIN_FLAG_RENAMED : 0u;
    fo_copy83(o->name83, out->as);
    fo_copy83(o->original83, out->name);
    out->db_dirty = 1u;
}

/* An item left its volume's Trash by ordinary move or Put Away. */
static void fo_origin_drop(finder_shell_t *sh, finder_dir_id_t dir,
                           const char *name, finder_move_result_t *out)
{
    int idx = finder_shell_trash_origin(sh, dir, name);
    if (idx < 0) return;
    sh->n_origins--;
    for (int k = idx; k < sh->n_origins; k++)
        sh->origins[k] = sh->origins[k + 1];
    out->db_dirty = 1u;
}

static int fo_trash_window(const finder_shell_t *sh, finder_dir_id_t dir)
{
    for (int i = 0; i < sh->window_cap; i++)
        if (sh->windows[i].open && sh->windows[i].is_trash) return i;
    return finder_win_find(sh, dir);
}

finder_win_status_t finder_ops_prepare_drop(finder_shell_t *sh, int src_slot,
    int src_idx, const finder_tgt_t *t, uint16_t count,
    finder_win_meta_t *meta, finder_move_result_t *out)
{
    finder_window_t *w;
    finder_desk_icon_t ic;
    fo_entry_probe_t probe = {0};
    int td = -1;
    int is_trash;
    finder_dir_id_t dst;
    int dslot;

    if (out == (finder_move_result_t *)0) return FINDER_WIN_ERR_NULL;
    fo_zero(out, (uint32_t)sizeof *out);
    out->dst_slot = -1;
    out->status   = FINDER_WIN_ERR_MOVE;

    if (!fo_slot_ok(sh, src_slot) || t == (const finder_tgt_t *)0 ||
        src_idx < 0 || src_idx >= (int)sh->windows[src_slot].view.n)
        return fo_refuse(out, FINDER_WIN_ERR_MOVE);

    (void)finder_win_view(sh, src_slot);     /* re-based (tdnl.34)            */
    w  = &sh->windows[src_slot];
    ic = w->view.icons[src_idx];             /* a COPY: the array may shift   */
    fo_copy83(out->name, ic.name);
    fo_copy83(out->as, ic.name);
    out->from_dir = finder_win_item_dir(w, src_idx);

    /* The Finder's own \TRASH / \DESKTOP.DB never move, by IDENTITY, even if
     * a path reaches them (they are not listed -- finder_win_is_service): the
     * audit's H03 move of \TRASH stranded the staged items and broke the
     * Trash. Checked first, before the backend is touched. */
    if (finder_win_is_service(out->from_dir, ic.name))
        return fo_refuse(out, FINDER_WIN_ERR_SERVICE);
    if (t->kind != (uint8_t)FINDER_TGT_WINDOW &&
        t->kind != (uint8_t)FINDER_TGT_FOLDER &&
        t->kind != (uint8_t)FINDER_TGT_VOLUME &&
        t->kind != (uint8_t)FINDER_TGT_TRASH)
        return fo_refuse(out, FINDER_WIN_ERR_MOVE);
    if (!sh->have_fs ||
        sh->fs.move == (int (*)(void *, const char *, finder_dir_id_t,
                                const char *, finder_dir_id_t))0)
        return fo_refuse(out, FINDER_WIN_ERR_MOVE);

    td = finder_shell_trash_dir(sh, out->from_dir);
    if (t->kind == (uint8_t)FINDER_TGT_TRASH ||
        (t->kind == FINDER_TGT_WINDOW && fo_slot_ok(sh, t->slot) &&
         sh->windows[t->slot].is_trash)) {
        out->op = (uint8_t)FINDER_OP_TRASH;
        /* No \TRASH (bead initech-vnl4, audit 2026-10-23 desktop L001): said
         * as itself, so the kernel can try to make it and -- on a full disk --
         * offer Delete Now instead of a dead-end "could not be moved". */
        if (td < 0) return fo_refuse(out, FINDER_WIN_ERR_NOTRASH);
        dst = (finder_dir_id_t)td;
    } else {
        dst = t->dir;
    }
    is_trash = (td >= 0 && dst == (finder_dir_id_t)td);
    out->op     = (uint8_t)(is_trash ? FINDER_OP_TRASH : FINDER_OP_MOVE);
    out->to_dir = dst;

    /* ... nor may a move CREATE one (a user's own TRASH folder dropped into
     * the root would become the staging directory's twin). */
    if (finder_win_is_service(dst, ic.name))
        return fo_refuse(out, FINDER_WIN_ERR_SERVICE);
    /* THE LADDER, in order (finder_ops.h). */
    if (dst == out->from_dir) return fo_refuse(out, FINDER_WIN_ERR_SAMEDIR);
    /* Bead initech-uios (audit L002): the windows the gesture runs through
     * must still BE their folders -- a drag out of, or into, the view of a
     * purged / recycled directory writes nothing (finder_windows.h Sec 10d). */
    {
        finder_win_status_t live = finder_win_check_live(sh, src_slot);
        if (live == FINDER_WIN_OK && t->slot >= 0 && (int)t->slot != src_slot)
            live = finder_win_check_live(sh, (int)t->slot);
        if (live != FINDER_WIN_OK) return fo_refuse(out, live);
    }
    if (ic.kind == (uint8_t)FINDER_ICON_FOLDER && dst == ic.dir_start)
        return fo_refuse(out, FINDER_WIN_ERR_CYCLE);

    /* Design F3.1: a move preserves the live directory entry's metadata.
     * Copy it while the callback is valid, before storage or icon compaction
     * changes the source. The cached source view may predate a write/lock.
     * Ref: finder_windows.h callback lifetime + meta contract; initech-iebt. */
    probe.name = ic.name; probe.found = 0;
    if (sh->fs.enumerate == (int (*)(void *, finder_dir_id_t, finder_enum_cb, void *))0 ||
        sh->fs.enumerate(sh->fs.user, out->from_dir, fo_entry_cb, &probe) < 0 ||
        !probe.found)
        return fo_refuse(out, FINDER_WIN_ERR_ENUM);

    *meta = probe.meta;

    /* Apple Macintosh Manual, Finder: dragging to another disk copies.
     * The shell runs FILE COPY before committing any change to the views. */
    if (finder_dir_drive(out->from_dir, sh->volume_drive) !=
        finder_dir_drive(dst, sh->volume_drive)) {
        out->op = FINDER_OP_COPY;
        if ((probe.meta.attribute & FINDER_ATTR_DIRECTORY) != 0u) {
            /* A folder copies with its contents (initech-gxrz9); the shell
             * copies the tree one dragged folder at a time. */
            if (count != 1u) return fo_refuse(out, FINDER_WIN_ERR_MOVE);
            out->is_dir = 1u;
        }
        if (count == 1u) return fo_refuse(out, FINDER_WIN_COPY_READY);
    }

    if (is_trash) {
        char as[FINDER_DESK_NAME_MAX];
        if ((probe.meta.attribute & FINDER_ATTR_READONLY) != 0u)
            return fo_refuse(out, FINDER_WIN_ERR_LOCKED);
        /* Every member must have a Put Away record. A full origin table
         * still has the existing single-item fallback. */
        if (count > 1u && !fo_origin_room(sh, out->from_dir, count))
            return fo_refuse(out, FINDER_WIN_ERR_MEMORY);
        if (sh->fs.trash_name == (int (*)(void *, const char *, finder_dir_id_t,
                                          char *))0)
            return fo_refuse(out, FINDER_WIN_ERR_MOVE);
        fo_zero(as, (uint32_t)sizeof as);
        if (sh->fs.trash_name(sh->fs.user, ic.name, dst, as) !=
            (int)FINDER_WIN_OK || as[0] == '\0')
            return fo_refuse(out, FINDER_WIN_ERR_MOVE);
        fo_copy83(out->as, as);
        out->renamed = fo_action_ieq(out->as, ic.name) ? 0u : 1u;
    }

    /* tdnl.61: reserve the destination view BEFORE committing storage. */
    dslot = is_trash ? fo_trash_window(sh, dst) : finder_win_find(sh, dst);
    if (dslot >= 0 && dslot != src_slot) {
        unsigned n = (unsigned)sh->windows[dslot].view.n + count;
        finder_win_status_t reserve = n > 65535u ? FINDER_WIN_ERR_MEMORY :
            finder_win_reserve_icons(sh, dslot, (uint16_t)n);
        if (reserve != FINDER_WIN_OK) return fo_refuse(out, reserve);
    }
    out->dst_slot = (int16_t)dslot;
    return fo_refuse(out, out->op == FINDER_OP_COPY ? FINDER_WIN_COPY_READY : FINDER_WIN_OK);
}

finder_win_status_t finder_ops_write_drop(finder_shell_t *sh,
                                        finder_move_result_t *out)
{
    int rc = sh->fs.move(sh->fs.user, out->name, out->from_dir,
                         out->renamed ? out->as : (const char *)0, out->to_dir);
    if (rc != (int)FINDER_WIN_OK) {
        out->dst_slot = -1;
        if (rc == (int)FINDER_WIN_ERR_SAMEDIR || rc == (int)FINDER_WIN_ERR_CYCLE ||
            rc == (int)FINDER_WIN_ERR_EXISTS || rc == (int)FINDER_WIN_ERR_DISKFULL ||
            rc == (int)FINDER_WIN_ERR_WRITEPROTECT ||
            rc == (int)FINDER_WIN_ERR_MOVE_UNCERTAIN)
            return fo_refuse(out, (finder_win_status_t)rc);
        return fo_refuse(out, FINDER_WIN_ERR_MOVE);
    }

    return FINDER_WIN_OK;
}

void finder_ops_finish_drop(finder_shell_t *sh, int src_slot, int src_idx,
    const finder_tgt_t *t, int16_t gx, int16_t gy,
    const finder_win_meta_t *meta, finder_move_result_t *out)
{
    finder_window_t *w = &sh->windows[src_slot];
    finder_desk_icon_t ic = w->view.icons[src_idx];
    finder_dir_id_t dst = out->to_dir;
    int dslot = out->dst_slot;

    fo_follow(sh, &ic, dst, out->as);
    {
        rgn_rect_t old_cell = finder_desk_cell_rect(&w->view, src_idx);
        finder_win_invalidate(sh, src_slot, old_cell, old_cell);
        fo_remove_icon(w, src_idx);
    }

    if (dslot >= 0 && dslot != src_slot) {
        finder_window_t *dw = &sh->windows[dslot];
        int16_t x = 0, y = 0;
        int nidx;

        (void)finder_win_sync_geometry(dw);  /* land on the CURRENT content  */
        if (t->kind == (uint8_t)FINDER_TGT_WINDOW && (int)t->slot == dslot) {
            /* Dropped on the window body: it lands WHERE IT WAS DROPPED,
             * measured relative to that window's content and held inside it
             * by the same clamp a same-window drop uses. */
            fo_action_to_view(dw, gx, gy, &x, &y);
            finder_desk_clamp(&dw->view, &x, &y);
        } else {
            /* Dropped on a folder ICON (or the volume / Trash) whose window
             * happens to be open: the next free row-major grid cell. */
            /* The grid is in DOCUMENT coordinates (finder_windows.h Sec
             * 10c): the cell may lie below the visible rows of a scrolled
             * window, which the scroll bar then reaches -- so no clamp. */
            fo_free_cell(dw, &x, &y);
        }
        nidx = finder_desk_add(&dw->view, (finder_icon_kind_t)ic.kind,
                               out->as, x, y, 1u);
        if (nidx < 0) {
            dw->dropped = (uint16_t)(dw->dropped + 1u);   /* the cap bit      */
        } else {
            dw->meta[nidx] = *meta;
            dw->meta[nidx].container = dst;
            if (ic.kind == (uint8_t)FINDER_ICON_FOLDER)
                finder_desk_set_cluster(&dw->view, nidx, ic.dir_start);
        }
        finder_win_invalidate_all(sh, dslot);
        out->dst_slot = (int16_t)dslot;
    }

    if (out->op == FINDER_OP_TRASH) {
        fo_origin_add(sh, out);
    } else {
        int td = finder_shell_trash_dir(sh, out->from_dir);
        if (td >= 0 && out->from_dir == (finder_dir_id_t)td)
            fo_origin_drop(sh, out->from_dir, ic.name, out);
    }
}

finder_win_status_t finder_ops_drop(finder_shell_t *sh, int src_slot,
                                    int src_idx, const finder_tgt_t *t,
                                    int16_t gx, int16_t gy,
                                    finder_move_result_t *out)
{
    finder_win_meta_t meta;
    finder_win_status_t status =
        finder_ops_prepare_drop(sh, src_slot, src_idx, t, 1u, &meta, out);
    if (status != FINDER_WIN_OK) return status;
    status = finder_ops_write_drop(sh, out);
    if (status != FINDER_WIN_OK) return status;
    finder_ops_finish_drop(sh, src_slot, src_idx, t, gx, gy, &meta, out);
    /* \TRASH may have gained or lost an item: the FULL icon and the Empty
     * Trash predicate follow (bead initech-6k12). */
    (void)finder_shell_recount_trash(sh);
    return FINDER_WIN_OK;
}

/* tdnl.57: Replace uses the existing staging path. The displaced item is
 * recoverable in Trash; if the incoming move fails it is put back. */
finder_win_status_t finder_ops_replace(finder_shell_t *sh,int slot,int idx,
                                      const finder_tgt_t *t,int16_t x,int16_t y,
                                      finder_move_result_t *out)
{
    finder_move_result_t backup;
    finder_desk_icon_t displaced;
    fo_entry_probe_t probe;
    finder_win_status_t st;
    char name[FINDER_DESK_NAME_MAX];
    int td, rc, dw, tw;
    if(!fo_slot_ok(sh,slot) || !t || !sh->fs.move || !sh->fs.trash_name ||
        !sh->fs.trash_dir || !sh->fs.enumerate) return fo_refuse(out,FINDER_WIN_ERR_NULL);
    if(idx<0 || idx>=sh->windows[slot].view.n) return fo_refuse(out,FINDER_WIN_ERR_NULL);
    if(!fo_origin_room(sh,t->dir,1u)) return fo_refuse(out,FINDER_WIN_ERR_MEMORY);
    fo_copy83(name,sh->windows[slot].view.icons[idx].name);
    probe.name=name;probe.found=0;
    if(sh->fs.enumerate(sh->fs.user,t->dir,fo_entry_cb,&probe)<0 || !probe.found)
        return fo_refuse(out,FINDER_WIN_ERR_MOVE);
    if(probe.meta.attribute & FINDER_ATTR_READONLY) return fo_refuse(out,FINDER_WIN_ERR_LOCKED);
    fo_zero(&displaced,sizeof displaced);
    displaced.kind=(probe.meta.attribute & FINDER_ATTR_DIRECTORY)?FINDER_ICON_FOLDER:FINDER_ICON_FILE;
    displaced.dir_start=probe.cluster;
    td=finder_shell_trash_dir(sh,t->dir);
    if (td < 0 && sh->fs.reserve_trash) {
        rc = sh->fs.reserve_trash(sh->fs.user, t->dir);
        if (rc != FINDER_WIN_OK) return fo_refuse(out, (finder_win_status_t)rc);
        td = finder_shell_trash_dir(sh, t->dir);
    }
    if(td<0 || (finder_dir_id_t)td==t->dir) return fo_refuse(out,FINDER_WIN_ERR_MOVE);
    fo_zero(&backup,sizeof backup);
    backup.from_dir=t->dir;backup.to_dir=(finder_dir_id_t)td;
    fo_copy83(backup.name,name);
    rc=sh->fs.trash_name(sh->fs.user,name,(finder_dir_id_t)td,backup.as);
    if(rc!=FINDER_WIN_OK) return fo_refuse(out,(finder_win_status_t)rc);
    backup.renamed=(uint8_t)!fo_action_ieq(backup.name,backup.as);
    tw=fo_trash_window(sh,(finder_dir_id_t)td);dw=finder_win_find(sh,t->dir);
    if(tw>=0) {
        st=finder_win_reserve_icons(sh,tw,(uint16_t)(sh->windows[tw].view.n+1u));
        if(st!=FINDER_WIN_OK) return fo_refuse(out,st);
    }
    rc=sh->fs.move(sh->fs.user,name,t->dir,backup.as,(finder_dir_id_t)td);
    if(rc!=FINDER_WIN_OK) return fo_refuse(out,(finder_win_status_t)rc);
    fo_follow(sh,&displaced,(finder_dir_id_t)td,backup.as);
    if(dw>=0) (void)finder_win_populate(sh,dw);
    st=finder_ops_drop(sh,slot,idx,t,x,y,out);
    if(st!=FINDER_WIN_OK) {
        if(sh->fs.move(sh->fs.user,backup.as,(finder_dir_id_t)td,name,t->dir)!=FINDER_WIN_OK) {
            fo_origin_add(sh,&backup);
            out->db_dirty=1u;
        } else fo_follow(sh,&displaced,t->dir,name);
    } else {
        fo_origin_add(sh,&backup);
        out->db_dirty=1u;
    }
    if(dw>=0) { (void)finder_win_populate(sh,dw);finder_win_invalidate_all(sh,dw); }
    if(tw>=0) { (void)finder_win_populate(sh,tw);finder_win_invalidate_all(sh,tw); }
    (void)finder_shell_recount_trash(sh);
    return st;
}

typedef struct fo_seek { const char *name; } fo_seek_t;
static int fo_seek_cb(const finder_dirent_t *e, void *user)
{
    return fo_ieq(e->name83, ((const fo_seek_t *)user)->name);
}

/* initech-0oohc: a Put Away whose move may have landed. As after an
 * unconfirmed drag (finder_group_drop), rebuild every open listing and the
 * Trash count from the volume. The origin record goes only when a complete
 * scan of the Trash folder proves the item has left it. */
static void fo_put_away_uncertain(finder_shell_t *sh, const finder_desk_icon_t *ic,
                                  finder_dir_id_t src, const finder_origin_rec_t *o)
{
    finder_move_result_t result;
    fo_seek_t seek = { o->name83 };
    if (sh->fs.enumerate(sh->fs.user, src, fo_seek_cb, &seek) == 0) {
        fo_follow(sh, ic, o->dir_start, o->original83);
        fo_zero(&result, sizeof result);
        fo_origin_drop(sh, src, o->name83, &result);
    }
    finder_shell_refresh_windows(sh);
    (void)finder_shell_recount_trash(sh);
}

/* tdnl.57: persisted origin, including the spelling before a Trash collision.
 * Legacy renamed records lacking kind=6 refuse rather than guess. */
finder_win_status_t finder_ops_put_away(finder_shell_t *sh,int slot,int idx)
{
    finder_window_t *w;
    finder_origin_rec_t origin;
    finder_win_status_t st;
    finder_move_result_t result;
    int found, dest, rc;
    finder_dir_id_t src;
    if(!fo_slot_ok(sh,slot) || !sh->fs.move) return FINDER_WIN_ERR_NULL;
    w=&sh->windows[slot];
    if(idx<0 || idx>=w->view.n || !w->is_trash) return FINDER_WIN_ERR_MOVE;
    src = finder_win_item_dir(w, idx);
    found = finder_shell_trash_origin(sh, src, w->view.icons[idx].name);
    if(found<0) return FINDER_WIN_ERR_MOVE;
    origin=sh->origins[found];
    if(!origin.original83[0]) return FINDER_WIN_ERR_MOVE;
    st=finder_win_check_live(sh,slot);
    if(st!=FINDER_WIN_OK) return st;
    dest=finder_win_find(sh,origin.dir_start);
    if(dest>=0) {
        st=finder_win_reserve_icons(sh,dest,(uint16_t)(sh->windows[dest].view.n+1u));
        if(st!=FINDER_WIN_OK) return st;
    }
    rc=sh->fs.move(sh->fs.user,origin.name83,src,
                   origin.original83,origin.dir_start);
    if(rc==FINDER_WIN_ERR_MOVE_UNCERTAIN) {
        finder_desk_icon_t ic=w->view.icons[idx];
        fo_put_away_uncertain(sh,&ic,src,&origin);
        return FINDER_WIN_ERR_MOVE_UNCERTAIN;
    }
    if(rc!=FINDER_WIN_OK) return (finder_win_status_t)rc;
    fo_follow(sh,&w->view.icons[idx],origin.dir_start,origin.original83);
    fo_zero(&result,sizeof result);
    fo_origin_drop(sh,src,origin.name83,&result);
    /* bead initech-vnl4 (audit docs/audits/2026-10-23-desktop REPORT.md L006):
     * the item LEAVES the Trash window -- remove just its icon, the way a
     * drag out does (fo_remove_icon: a period window does not re-flow). A
     * re-enumeration here cleared every OTHER selected icon, so Put Away of
     * a multiple selection restored one item and silently stopped. "Put Away
     * returns any selected documents, folders, or applications ... in the
     * Trash window back to the folders and disks they belong to"
     * (Apple_Macintosh_System_Software_Users_Guide_V6.0.pdf printed p. 117).
     * fw_do_put_away walks the selection from the END, so removing index idx
     * shifts no icon it has yet to visit. */
    fo_remove_icon(w,idx);
    finder_win_invalidate_all(sh,slot);
    if(dest>=0) { (void)finder_win_populate(sh,dest);finder_win_invalidate_all(sh,dest); }
    (void)finder_shell_recount_trash(sh);
    return FINDER_WIN_OK;
}
