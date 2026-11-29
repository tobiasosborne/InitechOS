/*
 * test_finder_ops.c -- the R3.4a Finder FILE-OPERATIONS oracle (THE ORACLE).
 *
 * beads: initech-34dh (drag-move + drag-to-Trash staging; reslice 1/3 of
 *        initech-tdnl.11).
 *
 * Ref: os/flair/finder_ops.h (the contract under test: the drop-target table,
 *        the refusal ladder and its ORDER, Trash staging, kind=5 origins),
 *      os/flair/finder_icon.h :: finder_icon_draw_hilite (the highlighted
 *        drop-target look; IM VI p. 2-19..2-20),
 *      os/flair/finder_desktop.h (the kind=5 field mapping),
 *      docs/design/GUI-remediation-R3-finder-design.md F1.4 / F1.5 / F2.2,
 *      harness/proptest/test_finder_windows.c (the scene + mock-binding
 *        pattern this file follows).
 *      CLAUDE.md Law 2 (every expectation HAND-AUTHORED; HER-02), Rule 1,
 *        Rule 6 (mutation-proven), Rule 12.
 *
 * THE MOCK VOLUME. A tiny mutable directory model stands in for the FAT
 * backend: enumerate walks it, move transplants an entry between two of its
 * directories (refusing a taken name with ERR_EXISTS, exactly the contract
 * finder_windows.h states), unlink deletes, trash_name returns the name when
 * free and otherwise the HAND-WRITTEN rule trunc5 + "001" (the only collision
 * these legs create). It deliberately does NOT detect cycles: the Finder's own
 * folder-into-itself rung is what O5 grades, so the NO_CYCLE mutant has
 * nothing to hide behind. The REAL backend's cycle walk, suffix ladder and
 * start_cluster preservation are graded by test-fat12-move (tdnl.26) and by
 * the emulator gate's mtools differential.
 *
 * THE SCENE (hand-derived from finder_windows.h Sec 2/3 + CalcDocContentRect):
 *   slot 0 = APPS   frame (20,60)..(380,280)  content (26,82)..(359,259)
 *   slot 1 = ROOT   frame (40,80)..(400,300)  content (46,102)..(379,279)
 *   (content bottom = frame.bottom - 21 since bead initech-tdnl.35: contRgn
 *   stops at the horizontal scroll bar, window.c CalcDocContentRect)
 *   (content left = frame.left + 6 since bead initech-tdnl.51: contRgn starts
 *   inside the left body rail -- every content-relative x here is +5)
 *   ROOT icons row-major: README.TXT (94,106)  APPS (222,106)
 *   APPS icons:           TENANTFX.EXE (74,86)
 *   ROOT is in FRONT; APPS shows only its left strip x [26,40).
 *   desktop: volume sprite (584,8), Trash sprite (584,404) (seed_defaults on
 *   the (0,0)..(640,480) bounds: margin_r 24, margin_t 8, trash_bottom 76).
 *
 * LEGS
 *   O1 resolve: every row of the drop-target table, incl. "the dragged
 *      folder itself is NOT a folder target" and a WINDOW-RELATIVE re-hit after
 *      the root window is moved.
 *   O2 hilite: track on/off/same + the painted pixels of the highlighted
 *      folder strike (face -> #777777 idx 119, shade -> #3F3F3F idx 63, ink
 *      stays black 0) against the plain strike (face 1, shade 6).
 *   O3 move into a folder icon; the other icons do NOT re-flow.
 *   O4 move between windows; lands where dropped, relative to the content.
 *   O5 the refusal ladder: samedir, cycle, exists, err -- and NOTHING changes.
 *   O6 Trash staging: transplanted (not deleted), origin recorded; a name
 *      collision suffixes (NEWFO001) and sets the renamed flag.
 *   O7 the kind=5 codec against a hand-authored 80-byte image + reload.
 *   O8 moving an item back OUT of \TRASH drops its origin record.
 *   O13 the Trash window (bead initech-tdnl.39): lists the staged items,
 *      titled "Trash", singleton; put back = a plain move into the lowest
 *      FREE cell of the open root window; no \TRASH -> ERR_NOTRASH.
 *
 *   O15 Special > Restart / Shut Down (bead initech-tdnl.78): the shell puts
 *      every open window's view state away at dispatch, as a close would, so
 *      the kernel's DESKTOP.DB commit that follows carries it.
 *
 * MUTANTS: FINDER_OPS_MUT_TRASH_NO_STAGE (O6), FINDER_OPS_MUT_NO_CYCLE (O5),
 *          FINDER_OPS_MUT_NO_ORIGIN (O6/O7), FINDER_DESK_MUT_NO_HILITE (O2),
 *          FINDER_WIN_MUT_TRASH_ROOT + FINDER_OPS_MUT_COUNT_CELL (O13),
 *          FINDER_WIN_MUT_POWER_NO_SAVE (O15).
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "region_algebra.h"
#include "region.h"
#include "surface.h"
#include "window.h"
#include "finder_desktop.h"
#include "finder_windows.h"
#include "finder_ops.h"
#include "finder_cmd.h"
#include "test_assert.h"

TEST_HARNESS();

static rgn_rect_t mk_rect(int16_t t, int16_t l, int16_t b, int16_t r)
{
    rgn_rect_t x; x.top = t; x.left = l; x.bottom = b; x.right = r; return x;
}

enum { ST_ROWS = 64, ST_POOL = 512 };
typedef struct rgn_store {
    region_t  r;
    rgn_row_t rows[ST_ROWS];
    int16_t   pool[ST_POOL];
} rgn_store_t;

static void store_attach(rgn_store_t *s)
{
    s->r.rows = s->rows; s->r.cap_rows = ST_ROWS;
    s->r.x_pool = s->pool; s->r.x_pool_cap = ST_POOL;
    region_set_empty(&s->r);
}

/* ---------------------------------------------------------------------------
 * The mutable mock volume.
 * ------------------------------------------------------------------------- */
enum { MV_DIRS = 4, MV_ENTS = 26 };   /* 26: leg O11 root, 24 shown + 2 hidden */
enum { CL_ROOT = 0, CL_APPS = 2, CL_TRASH = 3, CL_NEWFOLD = 9 };

typedef struct mv_ent {
    char name[14]; uint8_t attr; finder_dir_id_t cluster; uint32_t size;
    uint16_t date, time;
} mv_ent_t;
typedef struct mv_dir { finder_dir_id_t cl; int n; mv_ent_t e[MV_ENTS]; } mv_dir_t;

typedef struct mock {
    mv_dir_t d[MV_DIRS];
    char     scratch[FINDER_DESK_NAME_MAX];
    int      move_calls, unlink_calls;
    int      force_move_rc;      /* != 0 -> move() returns this, changes nothing */
    int      no_trash;           /* 1 -> trash_dir() reports none               */
    const char *refuse;          /* unlink of this name fails (O14)             */
    char     log[256];           /* O14: the purge ops, in order                */
} mock_t;

static mv_dir_t *mv_dir(mock_t *m, finder_dir_id_t cl)
{
    for (int i = 0; i < MV_DIRS; i++) if (m->d[i].cl == cl) return &m->d[i];
    return NULL;
}
static int mv_find(const mv_dir_t *d, const char *n)
{
    for (int i = 0; i < d->n; i++) if (strcmp(d->e[i].name, n) == 0) return i;
    return -1;
}
static void mv_add(mv_dir_t *d, const char *n, uint8_t attr, finder_dir_id_t cl)
{
    memset(&d->e[d->n], 0, sizeof d->e[d->n]);
    strncpy(d->e[d->n].name, n, 13); d->e[d->n].attr = attr;
    d->e[d->n].cluster = cl; d->n++;
}
static void mv_del(mv_dir_t *d, int i)
{
    for (int k = i; k + 1 < d->n; k++) d->e[k] = d->e[k + 1];
    d->n--;
}
static int mv_has(mock_t *m, finder_dir_id_t cl, const char *n)
{
    mv_dir_t *d = mv_dir(m, cl);
    return d != NULL && mv_find(d, n) >= 0;
}

static int m_enum(void *u, finder_dir_id_t cl, finder_enum_cb cb, void *cu)
{
    mock_t *m = (mock_t *)u;
    mv_dir_t *d = mv_dir(m, cl);
    if (d == NULL) return 0;
    for (int i = 0; i < d->n; i++) {
        finder_dirent_t e = {0}; int rc;
        memset(m->scratch, 0, sizeof m->scratch);
        strncpy(m->scratch, d->e[i].name, sizeof m->scratch - 1);
        e.name83 = m->scratch; e.attribute = d->e[i].attr; e.size = d->e[i].size;
        e.date = d->e[i].date; e.time = d->e[i].time;
        e.start_cluster = d->e[i].cluster;
        rc = cb(&e, cu);
        memset(m->scratch, 'Z', sizeof m->scratch - 1);
        if (rc != 0) return rc;
    }
    return 0;
}
static int m_mkdir(void *u, const char *n, finder_dir_id_t p) { (void)u; (void)n; (void)p; return 0; }
static int m_move(void *u, const char *src, finder_dir_id_t sd, const char *dst, finder_dir_id_t dd)
{
    mock_t *m = (mock_t *)u;
    mv_dir_t *s = mv_dir(m, sd), *d = mv_dir(m, dd);
    const char *nn = (dst != NULL && dst[0] != '\0') ? dst : src;
    int i;
    m->move_calls++;
    if (m->force_move_rc != 0) return m->force_move_rc;
    if (s == NULL || d == NULL) return (int)FINDER_WIN_ERR_MOVE;
    if (sd == dd) return (int)FINDER_WIN_ERR_SAMEDIR;
    i = mv_find(s, src);
    if (i < 0) return (int)FINDER_WIN_ERR_MOVE;
    if (mv_find(d, nn) >= 0) return (int)FINDER_WIN_ERR_EXISTS;
    mv_add(d, nn, s->e[i].attr, s->e[i].cluster);
    d->e[d->n - 1].size = s->e[i].size;      /* a move keeps the bytes      */
    d->e[d->n - 1].date = s->e[i].date;
    d->e[d->n - 1].time = s->e[i].time;
    mv_del(s, i);
    return 0;
}
static int m_trash_name(void *u, const char *n, finder_dir_id_t dir, char *out)
{
    mock_t *m = (mock_t *)u;
    if (!mv_has(m, dir, n)) { strcpy(out, n); return 0; }
    /* the only collision these legs create is an extension-less name */
    memset(out, 0, FINDER_DESK_NAME_MAX);
    strncpy(out, n, 5); strcat(out, "001");
    return 0;
}
static int m_trash_dir(void *u, unsigned drive) { (void)drive; return ((mock_t *)u)->no_trash ? -1 : CL_TRASH; }
static int m_unlink(void *u, const char *n, finder_dir_id_t dir)
{
    mock_t *m = (mock_t *)u;
    mv_dir_t *d = mv_dir(m, dir);
    int i;
    m->unlink_calls++;
    if (d == NULL || (i = mv_find(d, n)) < 0) return (int)FINDER_WIN_ERR_MOVE;
    if (m->refuse != NULL && strcmp(n, m->refuse) == 0) return (int)FINDER_WIN_ERR_MOVE;
    snprintf(m->log + strlen(m->log), sizeof m->log - strlen(m->log),
             "U:%s@%u ", n, (unsigned)dir);
    mv_del(d, i);
    return 0;
}
/* O14: remove an EMPTY subdirectory; a non-empty one is refused NOTEMPTY,
 * exactly the finder_fs_t rmdir contract. */
static int m_rmdir(void *u, const char *n, finder_dir_id_t dir)
{
    mock_t *m = (mock_t *)u;
    mv_dir_t *d = mv_dir(m, dir), *sub;
    int i;
    if (d == NULL || (i = mv_find(d, n)) < 0) return (int)FINDER_WIN_ERR_MOVE;
    sub = mv_dir(m, d->e[i].cluster);
    if (sub != NULL && sub->n != 0) return (int)FINDER_WIN_ERR_NOTEMPTY;
    snprintf(m->log + strlen(m->log), sizeof m->log - strlen(m->log),
             "R:%s@%u ", n, (unsigned)dir);
    mv_del(d, i);
    return 0;
}

/* The view identity (bead initech-uios): the fat12_dir_identity rule over the
 * mock tree -- the parent lists a DIRECTORY `n` whose cluster is `cl`. */
static int m_dir_ident(void *u, finder_dir_id_t cl, finder_dir_id_t parent, const char *n)
{
    mock_t *m = (mock_t *)u;
    mv_dir_t *p = mv_dir(m, parent);
    int i;
    if (cl == 0u) return (int)FINDER_WIN_OK;
    if (p == NULL || (i = mv_find(p, n)) < 0) return (int)FINDER_WIN_ERR_STALE;
    return ((p->e[i].attr & 0x10u) != 0u && p->e[i].cluster == cl)
         ? (int)FINDER_WIN_OK : (int)FINDER_WIN_ERR_STALE;
}

/* ---------------------------------------------------------------------------
 * The scene.
 * ------------------------------------------------------------------------- */
enum { SCRW = 640, SCRH = 480 };
typedef struct scene {
    WindowMgr      wm;
    rgn_store_t    desk, sa, sb, sc;
    finder_shell_t sh;
    flair_heap_t records, icons;
    _Alignas(16) uint8_t record_bytes[65536], icon_bytes[262144];
    mock_t         mock;
    finder_fs_t    fs;
    uint8_t        px[SCRW * SCRH];
    bitmap_t       bm;
} scene_t;

static scene_t S;   /* large; static storage */

static void scene_init(scene_t *s)
{
    rgn_rect_t frame = mk_rect(0, 0, SCRH, SCRW);
    int slot = -1, single = 0;

    memset(s, 0, sizeof *s);
    store_attach(&s->desk); store_attach(&s->sa);
    store_attach(&s->sb);   store_attach(&s->sc);
    WindowMgr_init(&s->wm, frame, &s->desk.r, &s->sa.r, &s->sb.r, &s->sc.r);
    flair_heap_init(&s->records,s->record_bytes,sizeof s->record_bytes);
    flair_heap_init(&s->icons,s->icon_bytes,sizeof s->icon_bytes);
    (void)finder_shell_storage_init(&s->sh,&s->records,&s->icons);
    s->sh.wm = &s->wm;
    finder_desk_init(&s->sh.desk, s->sh.desk_icons,
                     (uint16_t)FINDER_DESK_MAX_ICONS, frame);
    finder_desk_seed_defaults(&s->sh.desk);

    s->mock.d[0].cl = CL_ROOT;  s->mock.d[1].cl = CL_APPS;
    s->mock.d[2].cl = CL_TRASH; s->mock.d[3].cl = CL_NEWFOLD;
    mv_add(&s->mock.d[0], "README.TXT", 0x20u, 5);
    mv_add(&s->mock.d[0], "APPS",       0x10u, CL_APPS);
    mv_add(&s->mock.d[0], "DESKTOP.DB", 0x22u, 6);
    mv_add(&s->mock.d[0], "TRASH",      0x10u, CL_TRASH);
    mv_add(&s->mock.d[1], "TENANTFX.EXE", 0x20u, 7);

    s->fs.enumerate  = m_enum;
    s->fs.mkdir      = m_mkdir;
    s->fs.move       = m_move;
    s->fs.trash_name = m_trash_name;
    s->fs.trash_dir  = m_trash_dir;
    s->fs.unlink     = m_unlink;
    s->fs.rmdir      = m_rmdir;
    s->fs.dir_ident  = m_dir_ident;
    s->fs.user       = &s->mock;
    finder_shell_bind_fs(&s->sh, &s->fs);

    s->bm.base = s->px; s->bm.pitch = SCRW; s->bm.width = SCRW;
    s->bm.height = SCRH; s->bm.bpp = 8u; s->bm.bytes_per_pixel = 1u;

    (void)finder_win_open(&s->sh, 0u, CL_APPS, "APPS", 0u, &slot, &single);  /* 0 */
    (void)finder_win_open(&s->sh, 0u, CL_ROOT, "", 1u, &slot, &single);      /* 1 */
    /* Keep this operations fixture at its documented literal frames. Default
     * placement moved up 20px by the operator's single-bar ruling and is
     * graded independently in test_finder_windows. */
    MoveWindow(&s->wm, &s->sh.windows[0].rec, 20, 60);
    MoveWindow(&s->wm, &s->sh.windows[1].rec, 40, 80);
    finder_win_sync_geometry(&s->sh.windows[0]);
    finder_win_sync_geometry(&s->sh.windows[1]);
}

static int idx_of(const finder_desk_t *fd, const char *n)
{
    for (int i = 0; i < (int)fd->n; i++) if (strcmp(fd->icons[i].name, n) == 0) return i;
    return -1;
}

#define ROOT 1
#define APPW 0

/* ===========================================================================
 * O1 -- TARGET RESOLUTION
 * ===========================================================================*/
static void leg_resolve(void)
{
    finder_tgt_t t;
    int readme, apps;

    scene_init(&S);
    readme = idx_of(&S.sh.windows[ROOT].view, "README.TXT");
    apps   = idx_of(&S.sh.windows[ROOT].view, "APPS");
    CHECK(readme == 0 && apps == 1, "O1 scene: the root window lists README.TXT then APPS");
    CHECK(S.sh.windows[ROOT].view.icons[1].x == 222 && S.sh.windows[ROOT].view.icons[1].y == 106,
          "O1 scene: APPS sits at the hand-derived cell (222,106)");

    t = finder_ops_resolve(&S.sh, ROOT, readme, 238, 122);
    CHECK(t.kind == FINDER_TGT_FOLDER && t.slot == ROOT && t.idx == 1 && t.dir == CL_APPS,
          "O1 over the APPS folder icon -> FOLDER (into APPS)");
    t = finder_ops_resolve(&S.sh, ROOT, apps, 238, 122);
    CHECK(t.kind == FINDER_TGT_REPOSITION,
          "O1 a folder dragged over ITSELF is a reposition, never a folder target");
    t = finder_ops_resolve(&S.sh, ROOT, readme, 300, 250);
    CHECK(t.kind == FINDER_TGT_REPOSITION && t.slot == ROOT,
          "O1 bare content of the icon's OWN window -> REPOSITION");
    t = finder_ops_resolve(&S.sh, ROOT, readme, 30, 200);
    CHECK(t.kind == FINDER_TGT_WINDOW && t.slot == APPW && t.dir == CL_APPS,
          "O1 the visible strip of ANOTHER disk window -> WINDOW (into its dir)");
    t = finder_ops_resolve(&S.sh, ROOT, readme, 600, 420);
    CHECK(t.kind == FINDER_TGT_TRASH && t.slot == -1 && t.idx == 1,
          "O1 over the desktop Trash icon -> TRASH");
    t = finder_ops_resolve(&S.sh, ROOT, readme, 600, 24);
    CHECK(t.kind == FINDER_TGT_VOLUME && t.dir == 0u,
          "O1 over the volume icon -> VOLUME (the root)");
    t = finder_ops_resolve(&S.sh, ROOT, readme, 500, 360);
    CHECK(t.kind == FINDER_TGT_NONE, "O1 bare desktop -> NONE");
    t = finder_ops_resolve(&S.sh, ROOT, readme, 200, 90);
    CHECK(t.kind == FINDER_TGT_NONE, "O1 a window TITLE BAR -> NONE");

    /* WINDOW-RELATIVE: move the root window by (+100,+60). The APPS icon is
     * now on screen at (322,166)+(16,16); the hit must follow the window. */
    MoveWindow(&S.wm, &S.sh.windows[ROOT].rec, 140, 140);
    t = finder_ops_resolve(&S.sh, ROOT, readme, 338, 182);
    CHECK(t.kind == FINDER_TGT_FOLDER && t.idx == 1,
          "O1 after a window move the folder target follows the WINDOW (relative hit)");
}

/* ===========================================================================
 * O2 -- THE HIGHLIGHTED DROP TARGET
 * ===========================================================================*/
static uint8_t pix(int x, int y) { return S.px[y * SCRW + x]; }

static void leg_hilite(void)
{
    finder_tgt_t cur, nx;
    finder_window_t *rw;

    scene_init(&S);
    rw = &S.sh.windows[ROOT];
    memset(&cur, 0, sizeof cur); cur.idx = -1; cur.slot = -1;

    nx = finder_ops_resolve(&S.sh, ROOT, 0, 238, 122);
    CHECK(finder_ops_track_hilite(&S.sh, &cur, &nx) == 1, "O2 entering a folder target changes the highlight");
    CHECK(rw->view.icons[1].hilite == 1, "O2 the APPS folder is now highlighted");
    CHECK(finder_ops_track_hilite(&S.sh, &cur, &nx) == 0, "O2 staying on it changes nothing");

    memset(S.px, 0xEE, sizeof S.px);
    finder_win_paint(rw, &S.bm, NULL);
    /* APPS sprite at (222,106). Folder v2 map (spec/assets/finder_icons.h,
     * tdnl.53): row 16 col 10 'L' (LAV_LIGHT face), row 16 col 21 'D'
     * (LAV_DARK edge), row 16 col 0 '#'. Highlighted, the measured selection
     * function maps LAV_LIGHT -> LAV_SEL (canon slot 14) and LAV_DARK ->
     * NAVY_SEL (slot 15); black stays black (desk_icons.h DESK_IC_SELECTED). */
    CHECK(pix(232, 122) == 14, "O2 highlighted FACE pixel is LAV_SEL #545487 (canon slot 14)");
    CHECK(pix(243, 122) == 15, "O2 highlighted EDGE pixel is NAVY_SEL #000087 (canon slot 15)");
    CHECK(pix(222, 122) == 0,  "O2 the INK outline stays black");
    /* README.TXT (94,106) is NOT a target: its face stays GRAY_F3 (the
     * document strike's row 10 col 12 'w', canon ramp idx 243). */
    CHECK(pix(94 + 12, 106 + 10) == 243, "O2 a non-target icon keeps its unselected face");

    nx = finder_ops_resolve(&S.sh, ROOT, 0, 300, 250);
    CHECK(finder_ops_track_hilite(&S.sh, &cur, &nx) == 1, "O2 leaving the folder changes the highlight");
    CHECK(rw->view.icons[1].hilite == 0, "O2 ... and clears it");
    memset(S.px, 0xEE, sizeof S.px);
    finder_win_paint(rw, &S.bm, NULL);
    CHECK(pix(232, 122) == 11 && pix(243, 122) == 13,
          "O2 the un-highlighted folder is LAV_LIGHT face / LAV_DARK edge again");

    nx = finder_ops_resolve(&S.sh, ROOT, 0, 600, 420);
    (void)finder_ops_track_hilite(&S.sh, &cur, &nx);
    CHECK(S.sh.desk.icons[1].hilite == 1, "O2 the desktop Trash highlights too");
}

/* ===========================================================================
 * O3 -- MOVE INTO A FOLDER ICON
 * ===========================================================================*/
static void leg_into_folder(void)
{
    finder_tgt_t t;
    finder_move_result_t r;
    finder_window_t *rw;
    finder_win_status_t st;

    scene_init(&S);
    rw = &S.sh.windows[ROOT];
    t  = finder_ops_resolve(&S.sh, ROOT, 0, 238, 122);
    st = finder_ops_drop(&S.sh, ROOT, 0, &t, 222, 106, &r);
    CHECK(st == FINDER_WIN_OK && r.status == FINDER_WIN_OK && r.op == FINDER_OP_MOVE,
          "O3 README.TXT dropped on APPS commits a MOVE");
    CHECK(r.from_dir == 0u && r.to_dir == CL_APPS && strcmp(r.name, "README.TXT") == 0,
          "O3 the result names the item, from=0 and to=APPS");
    CHECK(mv_has(&S.mock, CL_APPS, "README.TXT") && !mv_has(&S.mock, CL_ROOT, "README.TXT"),
          "O3 the VOLUME now has README.TXT in APPS and not in the root");
    CHECK(rw->view.n == 1 && idx_of(&rw->view, "README.TXT") < 0,
          "O3 the root window lost exactly that icon (2 shown -> 1; tdnl.56)");
    CHECK(rw->view.icons[0].x == 222 && rw->view.icons[0].y == 106,
          "O3 the remaining icons do NOT re-flow (APPS stays at (222,106))");
    CHECK(r.dst_slot == APPW && idx_of(&S.sh.windows[APPW].view, "README.TXT") == 1,
          "O3 the open APPS window shows the arrival");
    CHECK(S.sh.windows[APPW].view.icons[1].x == 202 && S.sh.windows[APPW].view.icons[1].y == 86,
          "O3 ... in the next free grid cell (74+128, 86)");
    CHECK(S.sh.n_origins == 0u && r.db_dirty == 0u, "O3 a plain move records no origin");
}

/* ===========================================================================
 * O4 -- MOVE BETWEEN WINDOWS
 * ===========================================================================*/
static void leg_between(void)
{
    finder_tgt_t t;
    finder_move_result_t r;
    finder_window_t *aw, *rw;
    int k;

    scene_init(&S);
    aw = &S.sh.windows[APPW]; rw = &S.sh.windows[ROOT];
    /* drag TENANTFX.EXE out of the APPS window into the ROOT window body */
    t = finder_ops_resolve(&S.sh, APPW, 0, 300, 250);
    CHECK(t.kind == FINDER_TGT_WINDOW && t.slot == ROOT && t.dir == 0u,
          "O4 the root window body is a WINDOW target for an APPS icon");
    /* RE-KEYED (tdnl.35, stated): the drop point was (284,234); its 47-row
     * cell (to 281) now crosses ROOT's content bottom 279 (the horizontal
     * scroll bar is no longer content), so it would be clamped and this leg
     * would stop grading "no clamp". (284,214) keeps the cell inside. */
    CHECK(finder_ops_drop(&S.sh, APPW, 0, &t, 284, 214, &r) == FINDER_WIN_OK,
          "O4 the drop commits");
    CHECK(mv_has(&S.mock, CL_ROOT, "TENANTFX.EXE") && !mv_has(&S.mock, CL_APPS, "TENANTFX.EXE"),
          "O4 the volume moved TENANTFX.EXE from APPS to the root");
    CHECK(aw->view.n == 0u, "O4 the APPS window is empty");
    k = idx_of(&rw->view, "TENANTFX.EXE");
    CHECK(k == 2 && rw->view.icons[k].kind == FINDER_ICON_APP,
          "O4 the root window gained it as an APPLICATION icon");
    CHECK(rw->view.icons[k].x == 284 && rw->view.icons[k].y == 214,
          "O4 ... exactly where it was dropped (content-relative, no clamp)");
}

/* ===========================================================================
 * O5 -- THE REFUSAL LADDER (and nothing changes)
 * ===========================================================================*/
static void refused(const finder_tgt_t *t, int slot, int idx,
                    finder_win_status_t want, const char *reason, const char *why)
{
    finder_move_result_t r;
    uint16_t n0 = S.sh.windows[slot].view.n;
    int moves0 = S.mock.move_calls;
    int nroot = S.mock.d[0].n, napps = S.mock.d[1].n, ntr = S.mock.d[2].n;
    finder_win_status_t st = finder_ops_drop(&S.sh, slot, idx, t, 0, 0, &r);

    CHECK(st == want && r.status == want, why);
    CHECK(strcmp(finder_ops_reason(st), reason) == 0, "O5 the reason string is the locked spelling");
    CHECK(S.sh.windows[slot].view.n == n0, "O5 a refusal leaves the window model untouched");
    CHECK(S.mock.d[0].n == nroot && S.mock.d[1].n == napps && S.mock.d[2].n == ntr,
          "O5 a refusal leaves the volume untouched");
    (void)moves0;
}

static void leg_ladder(void)
{
    finder_tgt_t t;

    scene_init(&S);
    t = finder_ops_resolve(&S.sh, ROOT, 0, 600, 24);          /* volume = root */
    refused(&t, ROOT, 0, FINDER_WIN_ERR_SAMEDIR, "samedir",
            "O5 a root item onto the volume icon is refused SAMEDIR");
    CHECK(S.mock.move_calls == 0, "O5 samedir is decided by the Finder, before the backend");

    /* cycle: the APPS folder dropped into the APPS window body */
    t = finder_ops_resolve(&S.sh, ROOT, 1, 30, 200);
    CHECK(t.kind == FINDER_TGT_WINDOW && t.dir == CL_APPS, "O5 (setup) the APPS window is the target");
    refused(&t, ROOT, 1, FINDER_WIN_ERR_CYCLE, "cycle",
            "O5 a folder dropped into ITSELF is refused CYCLE");
    CHECK(S.mock.move_calls == 0, "O5 the folder-into-itself rung never reaches the backend");

    /* exists: a README.TXT already waits in APPS */
    mv_add(&S.mock.d[1], "README.TXT", 0x20u, 8);
    t = finder_ops_resolve(&S.sh, ROOT, 0, 238, 122);
    refused(&t, ROOT, 0, FINDER_WIN_ERR_EXISTS, "exists",
            "O5 a taken name at the destination is refused EXISTS");
    mv_del(&S.mock.d[1], 1);

    /* err: the backend fails for any other reason */
    S.mock.force_move_rc = (int)FINDER_WIN_ERR_MOVE;
    refused(&t, ROOT, 0, FINDER_WIN_ERR_MOVE, "err", "O5 any other backend refusal is ERR");
    S.mock.force_move_rc = (int)FINDER_WIN_ERR_MOVE_UNCERTAIN;
    refused(&t, ROOT, 0, FINDER_WIN_ERR_MOVE_UNCERTAIN, "uncertain",
            "O5 an unconfirmed move reaches the caller as uncertain");
    S.mock.force_move_rc = 0;

    /* notrash: a volume with no \TRASH refuses the Trash drop loudly, AS
     * ITSELF (RE-KEY, bead initech-vnl4 / audit 2026-10-23 desktop L001: the
     * kernel needs the reason to try to make \TRASH or offer Delete Now;
     * before, it was the generic ERR and the user was told "could not be
     * moved" with no way out). */
    S.mock.no_trash = 1;
    t = finder_ops_resolve(&S.sh, ROOT, 0, 600, 420);
    refused(&t, ROOT, 0, FINDER_WIN_ERR_NOTRASH, "notrash", "O5 no \\TRASH -> the Trash drop is NOTRASH, never a guess");
    S.mock.no_trash = 0;
}

/* ===========================================================================
 * O12 -- THE IDENTITY GUARD (beads initech-tdnl.73 / .75; audit pass 3 H03 +
 * H05). The root \TRASH and \DESKTOP.DB are not listed (test-finder-windows
 * L5b), so no gesture can press them -- but the move/trash path must refuse
 * them BY IDENTITY even if a model reaches them (a stale view, a later
 * command): reason "service", the backend never called, nothing changes.
 * Nor may a move CREATE one: a user's TRASH folder dropped into the root.
 * Mutant FINDER_OPS_MUT_NO_SERVICE_GUARD goes RED here.
 * ===========================================================================*/
static void leg_service_guard(void)
{
    finder_tgt_t t;
    finder_desk_t *rv;
    int ti, di;

    scene_init(&S);
    rv = &S.sh.windows[ROOT].view;
    CHECK(idx_of(rv, "TRASH") < 0 && idx_of(rv, "DESKTOP.DB") < 0 && rv->n == 2u,
          "O12 (setup) the root view lists neither TRASH nor DESKTOP.DB");
    /* A path that reaches them anyway: append both to the root model, as the
     * pre-tdnl.56 listing had them (cells 2 and 3). */
    CHECK(finder_win_reserve_icons(&S.sh,ROOT,4u)==FINDER_WIN_OK,
          "O12 (setup) reserve storage for the hostile stale model");
    ti = finder_desk_add(rv, FINDER_ICON_FOLDER, "TRASH", 243, 86, 1u);
    finder_desk_set_cluster(rv, ti, CL_TRASH);
    di = finder_desk_add(rv, FINDER_ICON_FILE, "DESKTOP.DB", 175, 86, 1u);
    CHECK(ti >= 0 && di >= 0, "O12 (setup) the stale entries are in the model");

    /* the audit's H03 move: \TRASH dropped onto the APPS folder icon */
    t = finder_ops_resolve(&S.sh, ROOT, ti, 238, 122);
    CHECK(t.kind == FINDER_TGT_FOLDER && t.dir == CL_APPS, "O12 (setup) APPS is the target");
    refused(&t, ROOT, ti, FINDER_WIN_ERR_SERVICE, "service",
            "O12 the root TRASH dropped on APPS is refused SERVICE (H03)");
    /* the audit's H05 move: \DESKTOP.DB dropped onto the desktop Trash */
    t = finder_ops_resolve(&S.sh, ROOT, di, 600, 420);
    CHECK(t.kind == FINDER_TGT_TRASH, "O12 (setup) the Trash is the target");
    refused(&t, ROOT, di, FINDER_WIN_ERR_SERVICE, "service",
            "O12 the root DESKTOP.DB dropped on the Trash is refused SERVICE (H05)");
    CHECK(S.mock.move_calls == 0 && S.mock.unlink_calls == 0,
          "O12 the service refusals never reach the backend");
    CHECK(mv_has(&S.mock, CL_ROOT, "TRASH") && mv_has(&S.mock, CL_ROOT, "DESKTOP.DB") &&
          !mv_has(&S.mock, CL_APPS, "TRASH") && !mv_has(&S.mock, CL_TRASH, "DESKTOP.DB"),
          "O12 the volume still holds \\TRASH and \\DESKTOP.DB at the root");

    /* the DESTINATION identity: a user's own TRASH folder inside APPS dragged
     * into the root window body would become a second root TRASH */
    scene_init(&S);
    mv_add(&S.mock.d[1], "TRASH", 0x10u, CL_NEWFOLD);
    (void)finder_win_populate(&S.sh, APPW);
    ti = idx_of(&S.sh.windows[APPW].view, "TRASH");
    CHECK(ti >= 0, "O12 (setup) a TRASH folder inside APPS IS listed (not the service)");
    t = finder_ops_resolve(&S.sh, APPW, ti, 300, 250);
    CHECK(t.kind == FINDER_TGT_WINDOW && t.dir == CL_ROOT, "O12 (setup) the root window body is the target");
    refused(&t, APPW, ti, FINDER_WIN_ERR_SERVICE, "service",
            "O12 a move that would CREATE a root TRASH is refused SERVICE");
    CHECK(S.mock.move_calls == 0, "O12 ... before the backend");
}

/* ===========================================================================
 * O6 -- TRASH STAGING
 * ===========================================================================*/
static void leg_trash(void)
{
    finder_tgt_t t;
    finder_move_result_t r;

    scene_init(&S);
    t = finder_ops_resolve(&S.sh, ROOT, 0, 600, 420);
    CHECK(finder_ops_drop(&S.sh, ROOT, 0, &t, 0, 0, &r) == FINDER_WIN_OK && r.op == FINDER_OP_TRASH,
          "O6 README.TXT dropped on the Trash is STAGED");
    CHECK(mv_has(&S.mock, CL_TRASH, "README.TXT"),
          "O6 the volume holds README.TXT inside \\TRASH (transplanted, NOT deleted)");
    CHECK(!mv_has(&S.mock, CL_ROOT, "README.TXT"), "O6 ... and no longer in the root");
    CHECK(S.mock.unlink_calls == 0, "O6 staging never deletes");
    CHECK(r.renamed == 0u && strcmp(r.as, "README.TXT") == 0, "O6 no collision -> no rename");
    CHECK(S.sh.n_origins == 1u && S.sh.origins[0].dir_start == 0u &&
          strcmp(S.sh.origins[0].name83, "README.TXT") == 0 && S.sh.origins[0].flags == 0u &&
          r.db_dirty == 1u,
          "O6 a kind=5 origin {dir 0, README.TXT, flags 0} is recorded");

    /* collision: a NEWFOLD is already in the Trash; trash another one */
    mv_add(&S.mock.d[2], "NEWFOLD", 0x10u, 10);
    mv_add(&S.mock.d[0], "NEWFOLD", 0x10u, CL_NEWFOLD);
    (void)finder_win_populate(&S.sh, ROOT);
    {
        int k = idx_of(&S.sh.windows[ROOT].view, "NEWFOLD");
        CHECK(k >= 0, "O6 (setup) the second NEWFOLD is listed");
        CHECK(finder_ops_drop(&S.sh, ROOT, k, &t, 0, 0, &r) == FINDER_WIN_OK,
              "O6 a colliding folder still stages");
    }
    CHECK(r.renamed == 1u && strcmp(r.as, "NEWFO001") == 0,
          "O6 the collision is suffixed trunc5+001 -> NEWFO001 (TRASH-RENAME)");
    CHECK(mv_has(&S.mock, CL_TRASH, "NEWFO001") && mv_has(&S.mock, CL_TRASH, "NEWFOLD"),
          "O6 the Trash now holds BOTH folders");
    CHECK(S.sh.n_origins == 2u && strcmp(S.sh.origins[1].name83, "NEWFO001") == 0 &&
          S.sh.origins[1].flags == FINDER_ORIGIN_FLAG_RENAMED,
          "O6 the second origin carries the staged name and the renamed flag");

    /* A target whose directory IS \TRASH stages exactly like the desktop
     * Trash (origin recorded), never a plain move. RE-KEYED at tdnl.56: the
     * root's own TRASH folder icon is no longer listed, so the property is
     * graded through a WINDOW on \TRASH (the shape the desktop Trash's Open
     * will take) with the APPS folder dropped into its body. */
    {
        int slot = -1, k = idx_of(&S.sh.windows[ROOT].view, "APPS");
        CHECK(finder_win_open(&S.sh, 0u, CL_TRASH, "TRASH", 0u, &slot, NULL) == FINDER_WIN_OK,
              "O6 (setup) a window on \\TRASH opens (front)");
        t = finder_ops_resolve(&S.sh, ROOT, k, 300, 250);
        CHECK(t.kind == FINDER_TGT_WINDOW && t.dir == CL_TRASH, "O6 (setup) the \\TRASH window body is a window target");
        CHECK(finder_ops_drop(&S.sh, ROOT, k, &t, 300, 250, &r) == FINDER_WIN_OK &&
              r.op == FINDER_OP_TRASH && S.sh.n_origins == 3u &&
              mv_has(&S.mock, CL_TRASH, "APPS"),
              "O6 a drop into the \\TRASH window is Trash STAGING (origin recorded)");
    }
}


/* ===========================================================================
 * O7 -- THE kind=5 CODEC
 * ===========================================================================*/
static const uint8_t DB7[] = {
    'I','D','B','1', 0x01,0x00, 0x03,0x00,
    /* volume-pos (584,8) */
    0x01,0x00, 0x00,0x00, 'V','O','L',0,0,0,0,0,0,0,0,0,0, 0x48,0x02, 0x08,0x00, 0x00,0x00, 0x00,
    /* trash-pos (584,404) */
    0x02,0x00, 0x00,0x00, 'T','r','a','s','h',0,0,0,0,0,0,0,0, 0x48,0x02, 0x94,0x01, 0x00,0x00, 0x00,
    /* trash-origin: flags 1, origin dir 2, name NEWFO001 */
    0x05,0x01, 0x02,0x00, 'N','E','W','F','O','0','0','1',0,0,0,0,0, 0x00,0x00, 0x00,0x00, 0x00,0x00, 0x00,
};

static void leg_codec(void)
{
    uint8_t buf[FINDER_DB_MAX_BYTES];
    finder_origin_rec_t o, back[4];
    finder_desk_t fd; finder_desk_icon_t ic[4];
    uint32_t n;

    finder_desk_init(&fd, ic, 4, mk_rect(0, 0, 480, 640));
    finder_desk_seed_defaults(&fd);
    finder_desk_set_name(&fd, 0, "VOL");
    memset(&o, 0, sizeof o);
    o.dir_start = 2; o.flags = FINDER_ORIGIN_FLAG_RENAMED; strcpy(o.name83, "NEWFO001");
    memset(buf, 0xCC, sizeof buf);
    n = finder_desk_db_encode_full(&fd, NULL, 0, &o, 1, buf, sizeof buf);
    CHECK(n == sizeof DB7 && memcmp(buf, DB7, sizeof DB7) == 0,
          "O7 encode_full == the hand-authored 80-byte image (icons, then kind=5)");
    CHECK(finder_desk_db_get_origins(DB7, sizeof DB7, back, 4) == 1 &&
          back[0].dir_start == 2 && back[0].flags == 1 && strcmp(back[0].name83, "NEWFO001") == 0,
          "O7 the kind=5 record decodes back");
    scene_init(&S);
    CHECK(finder_shell_load_origins(&S.sh, DB7, sizeof DB7) == 1 && S.sh.n_origins == 1,
          "O7 the shell reloads its origin set at boot");
    CHECK(finder_desk_db_encode_full(&fd, NULL, 0, &o, 1, buf, 79u) == 0u,
          "O7 a short buffer is refused (fail loud)");

    /* a staged item reaches the encoder (end-to-end: drop -> origins -> bytes) */
    scene_init(&S);
    {
        finder_tgt_t t = finder_ops_resolve(&S.sh, ROOT, 0, 600, 420);
        finder_move_result_t r;
        (void)finder_ops_drop(&S.sh, ROOT, 0, &t, 0, 0, &r);
    }
    n = finder_desk_db_encode_full(&S.sh.desk, NULL, 0, S.sh.origins, S.sh.n_origins,
                                   buf, sizeof buf);
    CHECK(n == 80u && buf[56] == 0x05 && buf[57] == 0x00 && buf[58] == 0x00 &&
          memcmp(buf + 60, "README.TXT", 11) == 0,
          "O7 the staged README.TXT serialises as kind=5 {flags 0, dir 0, README.TXT}");
}

/* ===========================================================================
 * O8 -- OUT OF THE TRASH AGAIN
 * ===========================================================================*/
static void leg_untrash(void)
{
    finder_tgt_t t;
    finder_move_result_t r;
    int slot = -1, single = 0, k;

    scene_init(&S);
    t = finder_ops_resolve(&S.sh, ROOT, 0, 600, 420);
    (void)finder_ops_drop(&S.sh, ROOT, 0, &t, 0, 0, &r);
    CHECK(S.sh.n_origins == 1u, "O8 (setup) one staged item");
    (void)finder_win_close(&S.sh, APPW);
    CHECK(finder_win_open(&S.sh, 0u, CL_TRASH, "TRASH", 0u, &slot, &single) == FINDER_WIN_OK,
          "O8 (setup) open the TRASH window");
    k = idx_of(&S.sh.windows[slot].view, "README.TXT");
    CHECK(k >= 0, "O8 (setup) the Trash window lists README.TXT");
    t.kind = FINDER_TGT_VOLUME; t.slot = -1; t.idx = 0; t.dir = 0u;
    CHECK(finder_ops_drop(&S.sh, slot, k, &t, 0, 0, &r) == FINDER_WIN_OK && r.op == FINDER_OP_MOVE,
          "O8 dragging it onto the volume is a plain move back to the root");
    CHECK(mv_has(&S.mock, CL_ROOT, "README.TXT") && S.sh.n_origins == 0u && r.db_dirty == 1u,
          "O8 ... and its origin record is dropped");
}

/* ===========================================================================
 * O13 -- THE TRASH WINDOW (bead initech-tdnl.39; audit F04). Hand-derived
 * from finder_windows.h Sec 2/3 + CalcDocContentRect: the scene's two windows
 * hold slots 0 and 1, so the Trash window takes slot 2 at the cascaded frame
 * (20+2*20, 60+2*20) = (60,100)..(420,320), content (66,122)..(399,299); its
 * cell 0 sprite is (66+48, 102+4) = (114,106).
 *   - it lists EXACTLY the staged items (README.TXT, a document), titled
 *     "Trash", flagged is_trash, keyed by \TRASH's cluster;
 *   - the root window still hides TRASH (the 37334ee rule is untouched);
 *   - a second open raises it (one window over \TRASH, singleton=1);
 *   - dragging README.TXT out of it onto the volume puts it back: a plain
 *     move to the root, the kind=5 origin dropped, the Trash window empty;
 *     the open root window shows it in the LOWEST FREE cell (94,106) -- not
 *     on APPS, which kept cell 1 (222,106) when README left (no re-flow);
 *   - a volume with no \TRASH refuses the open (ERR_NOTRASH), no window.
 * MUTANTS: FINDER_WIN_MUT_TRASH_ROOT (the window lists the root) and
 * FINDER_OPS_MUT_COUNT_CELL (the put-back lands on APPS) go RED here.
 * ===========================================================================*/
static int count_open(void)
{
    int n = 0;
    for (int i = 0; i < S.sh.window_cap; i++) n += S.sh.windows[i].open ? 1 : 0;
    return n;
}

static void leg_trash_window(void)
{
    finder_tgt_t t;
    finder_move_result_t r;
    finder_window_t *tw, *rw;
    int slot = -1, single = -1, slot2 = -1, k, ntrash = 0;

    scene_init(&S);
    rw = &S.sh.windows[ROOT];
    t = finder_ops_resolve(&S.sh, ROOT, 0, 600, 420);
    CHECK(finder_ops_drop(&S.sh, ROOT, 0, &t, 0, 0, &r) == FINDER_WIN_OK &&
          S.sh.n_origins == 1u, "O13 (setup) README.TXT staged into \\TRASH");

    CHECK(finder_win_open_trash(&S.sh, &slot, &single) == FINDER_WIN_OK &&
          slot == 2 && single == 0, "O13 the Trash opens a NEW window in slot 2");
    tw = &S.sh.windows[2];
    CHECK(tw->open && tw->is_trash == 1u && tw->is_root == 0u &&
          strcmp(tw->rec.titleHandle, "Trash") == 0,
          "O13 the window is the Trash window, titled \"Trash\"");
    CHECK(tw->dir_start == CL_TRASH && tw->view.n == 1u &&
          strcmp(tw->view.icons[0].name, "README.TXT") == 0 &&
          tw->view.icons[0].kind == FINDER_ICON_FILE,
          "O13 the Trash window lists exactly the staged README.TXT");
    CHECK(tw->view.icons[0].x == 114 && tw->view.icons[0].y == 106,
          "O13 ... in slot-2 cell (114,106), 20px reclaimed by the ruling");
    CHECK(rw->view.n == 1u && idx_of(&rw->view, "TRASH") < 0 &&
          idx_of(&rw->view, "DESKTOP.DB") < 0,
          "O13 the root window still lists neither TRASH nor DESKTOP.DB");

    CHECK(finder_win_open_trash(&S.sh, &slot2, &single) == FINDER_WIN_OK &&
          slot2 == 2 && single == 1, "O13 a second open RAISES the Trash window");
    for (int i = 0; i < S.sh.window_cap; i++)
        if (S.sh.windows[i].open && S.sh.windows[i].dir_start == CL_TRASH) ntrash++;
    CHECK(ntrash == 1 && count_open() == 3, "O13 ... and there is still ONE window over \\TRASH");

    /* PUT BACK: README.TXT dragged out of the Trash window onto the volume. */
    t = finder_ops_resolve(&S.sh, 2, 0, 600, 24);
    CHECK(t.kind == FINDER_TGT_VOLUME, "O13 (setup) the volume icon is the target");
    CHECK(finder_ops_drop(&S.sh, 2, 0, &t, 0, 0, &r) == FINDER_WIN_OK &&
          r.op == FINDER_OP_MOVE && r.from_dir == CL_TRASH && r.to_dir == 0u,
          "O13 dragging it out onto the volume is a plain MOVE from \\TRASH to the root");
    CHECK(mv_has(&S.mock, CL_ROOT, "README.TXT") && !mv_has(&S.mock, CL_TRASH, "README.TXT"),
          "O13 the volume has README.TXT back in the root, gone from \\TRASH");
    CHECK(S.sh.n_origins == 0u && r.db_dirty == 1u,
          "O13 its kind=5 origin is dropped (DB dirty)");
    CHECK(tw->view.n == 0u, "O13 the Trash window is empty");
    k = idx_of(&rw->view, "README.TXT");
    CHECK(k >= 0 && rw->view.icons[k].x == 94 && rw->view.icons[k].y == 106,
          "O13 the root window shows it in the lowest FREE cell (94,106), not on APPS");
    CHECK(rw->view.icons[idx_of(&rw->view, "APPS")].x == 222,
          "O13 ... and APPS kept its cell (222,106)");

    /* No \TRASH on the volume: refused loudly, nothing opened. */
    (void)finder_win_close(&S.sh, 2);
    S.mock.no_trash = 1;
    slot = 7;
    CHECK(finder_win_open_trash(&S.sh, &slot, &single) == FINDER_WIN_ERR_NOTRASH &&
          slot == -1 && count_open() == 2,
          "O13 a volume with no \\TRASH refuses the open (ERR_NOTRASH), no window");
    S.mock.no_trash = 0;
}

/* ===========================================================================
 * O14 -- EMPTY TRASH (bead initech-6k12). Hand-authored throughout:
 *   - the count is every item at every depth: README.TXT, the APPS folder,
 *     and APPS\TENANTFX.EXE = 3 items. This fixture has no allocation data;
 *   - Special > Empty Trash (menu 515 item 2) through the ONE spine reports 3
 *     and deletes NOTHING -- the purge is the alert's OK, not the dispatch;
 *   - the alert's words, wrapped by hand at 285 px from the corpus Chicago 12
 *     advances (../system7-decomp specs/fonts/chicago.md):
 *       "The Trash contains 3 items, which use 1K"   269 px
 *       "of disk space. Are you sure you want to"    262 px
 *       "remove these items permanently?"            228 px
 *   - the purge is DEPTH-FIRST: unlink README.TXT in \TRASH (3), descend into
 *     APPS (2), unlink TENANTFX.EXE, back up, remove APPS from \TRASH;
 *   - an item that will not go is refused, and so is the folder holding it.
 * MUTANT: FINDER_WIN_MUT_EMPTY_NO_CONFIRM (the purge at dispatch) goes RED.
 * ===========================================================================*/
static void leg_empty_trash(void)
{
    FinderCtx fx;
    const finder_cmd_outcome_t *o;
    finder_tgt_t t;
    finder_move_result_t r;
    uint16_t purged = 9u, refused = 9u;
    uint8_t dirty = 0u;
    int slot = -1, k;
    char lines[FINDER_ALERT_LINES][FINDER_ALERT_LINE_MAX];

    scene_init(&S);
    S.mock.d[0].e[0].size = 114u;            /* README.TXT                   */
    S.mock.d[1].e[0].size = 684u;            /* APPS\TENANTFX.EXE            */
    memset(&fx, 0, sizeof fx);
    finder_shell_bind_ctx(&S.sh, &fx);
    CHECK(finder_shell_recount_trash(&S.sh) == 0 && S.sh.trash_items == 0u &&
          S.sh.desk.trash_full == 0u && fx.trash_nonempty == 0u,
          "O14 an empty Trash: no items, the EMPTY icon, Empty Trash dark");

    t = finder_ops_resolve(&S.sh, ROOT, 0, 600, 420);
    CHECK(finder_ops_drop(&S.sh, ROOT, 0, &t, 0, 0, &r) == FINDER_WIN_OK &&
          S.sh.trash_items == 1u && S.sh.desk.trash_full == 1u &&
          S.sh.trash_icon_dirty == 1u,
          "O14 the first staged item turns the Trash FULL (icon flagged for the pump)");
    /* The painter draws the FULL strike: the v2 FULL map (desk_icons.h,
     * tdnl.53) has ink at row 14 col 23 -- the bulging paper's edge -- where
     * the EMPTY strike is clear; the EMPTY strike's lid handle ink at row 0
     * col 9 is clear in FULL. Trash sprite at (584,404): (607,418), (593,404). */
    memset(S.px, 0xEE, sizeof S.px);
    finder_desk_paint(&S.sh.desk, &S.bm, NULL);
    CHECK(pix(607, 418) == 0 && pix(593, 404) == 0xEE,
          "O14 the desktop Trash is PAINTED full (FULL ink at row 14 col 23; no EMPTY handle)");
    S.sh.trash_icon_dirty = 0u;
    k = idx_of(&S.sh.windows[ROOT].view, "APPS");
    t = finder_ops_resolve(&S.sh, ROOT, k, 600, 420);
    CHECK(finder_ops_drop(&S.sh, ROOT, k, &t, 0, 0, &r) == FINDER_WIN_OK &&
          S.sh.trash_items == 3u && S.sh.trash_bytes == FINDER_TRASH_BYTES_UNKNOWN &&
          S.sh.trash_icon_dirty == 0u,
          "O14 the Trash counts 3 items at every depth; still FULL, no flip");
    finder_shell_sync_ctx(&S.sh);
    CHECK(fx.trash_nonempty == 1u, "O14 TRASH_NONEMPTY follows the count");

    finder_dispatch(&fx, ((uint32_t)515u << 16) | 2u, "mouse");
    o = finder_shell_take_outcome(&S.sh);
    CHECK(o != NULL && o->id == FCMD_EMPTY_TRASH && o->status == FINDER_WIN_OK &&
          o->moved == 3, "O14 Special > Empty Trash reaches the shell and reports 3 items");
    CHECK(S.mock.unlink_calls == 0 && mv_has(&S.mock, CL_TRASH, "README.TXT") &&
          mv_has(&S.mock, CL_TRASH, "APPS") && mv_has(&S.mock, CL_APPS, "TENANTFX.EXE"),
          "O14 dispatch alone deletes nothing -- the purge waits for the alert's OK");

    CHECK(finder_trash_alert_text(3u, 798u, lines) == 3 &&
          strcmp(lines[0], "The Trash contains 3 items, which use 1K") == 0 &&
          strcmp(lines[1], "of disk space. Are you sure you want to") == 0 &&
          strcmp(lines[2], "remove these items permanently?") == 0 && lines[3][0] == '\0',
          "O14 the alert's words, wrapped at 285 px of Chicago 12 (hand-derived)");
    CHECK(finder_trash_alert_text(1u, 114u, lines) == 3 &&
          strcmp(lines[0], "The Trash contains 1 item, which uses 1K") == 0 &&
          strcmp(lines[1], "of disk space. Are you sure you want to") == 0 &&
          strcmp(lines[2], "remove this item permanently?") == 0,
          "O14 the singular agreement (1 item, which uses ... this item)");

    CHECK(finder_win_open_trash(&S.sh, &slot, NULL) == FINDER_WIN_OK &&
          S.sh.windows[slot].view.n == 2u,
          "O14 (setup) the Trash window lists README.TXT and APPS");
    S.mock.log[0] = '\0';
    CHECK(finder_shell_empty_trash(&S.sh, &purged, &refused, &dirty) == FINDER_WIN_OK &&
          purged == 3u && refused == 0u && dirty == 1u,
          "O14 OK purges 3, refuses 0, and drops the origin records (DB dirty)");
    CHECK(strcmp(S.mock.log, "U:README.TXT@3 U:TENANTFX.EXE@2 R:APPS@3 ") == 0,
          "O14 the purge is DEPTH-FIRST: README.TXT, then APPS's file, then APPS");
    CHECK(S.mock.d[2].n == 0 && S.mock.d[1].n == 0 && S.sh.n_origins == 0u,
          "O14 \\TRASH is empty, the folder's contents are gone, no origin is left");
    CHECK(S.sh.windows[slot].view.n == 0u && S.sh.trash_items == 0u &&
          S.sh.desk.trash_full == 0u && S.sh.trash_icon_dirty == 1u,
          "O14 the open Trash window empties and the icon flips back to EMPTY");
    finder_shell_sync_ctx(&S.sh);
    CHECK(fx.trash_nonempty == 0u, "O14 Empty Trash goes dark again");
    memset(S.px, 0xEE, sizeof S.px);
    finder_desk_paint(&S.sh.desk, &S.bm, NULL);
    CHECK(pix(607, 418) == 0xEE && pix(593, 404) == 0,
          "O14 ... and is PAINTED empty again (the EMPTY handle at row 0 col 9; no paper)");

    /* An item that will not go. */
    scene_init(&S);
    mv_add(&S.mock.d[0], "NEWFOLD", 0x10u, CL_NEWFOLD);
    mv_add(&S.mock.d[3], "STUCK.TXT", 0x20u, 11);
    (void)finder_win_populate(&S.sh, ROOT);
    k = idx_of(&S.sh.windows[ROOT].view, "NEWFOLD");
    t = finder_ops_resolve(&S.sh, ROOT, k, 600, 420);
    (void)finder_ops_drop(&S.sh, ROOT, k, &t, 0, 0, &r);
    k = idx_of(&S.sh.windows[ROOT].view, "README.TXT");
    (void)finder_ops_drop(&S.sh, ROOT, k, &t, 0, 0, &r);
    CHECK(S.sh.trash_items == 3u && S.sh.n_origins == 2u,
          "O14 (setup) NEWFOLD (holding STUCK.TXT) and README.TXT staged");
    S.mock.refuse = "STUCK.TXT";
    CHECK(finder_shell_empty_trash(&S.sh, &purged, &refused, &dirty) == FINDER_WIN_OK &&
          purged == 1u && refused == 2u,
          "O14 a file that will not go is REFUSED, and so is its folder (purged=1 refused=2)");
    CHECK(mv_has(&S.mock, CL_TRASH, "NEWFOLD") && mv_has(&S.mock, CL_NEWFOLD, "STUCK.TXT") &&
          !mv_has(&S.mock, CL_TRASH, "README.TXT") && S.sh.n_origins == 1u &&
          strcmp(S.sh.origins[0].name83, "NEWFOLD") == 0 &&
          S.sh.trash_items == 2u && S.sh.desk.trash_full == 1u,
          "O14 the refused folder keeps its origin record and the Trash stays FULL");
    S.mock.refuse = NULL;
}

/* ===========================================================================
 * O9 -- THE ICONS FOLLOW THE WINDOW (bead initech-tdnl.34; audit F01)
 *
 * Every expectation is HAND-DERIVED from the window's NEW content origin plus
 * the grid (finder_windows.h Sec 2: inset 48/4, pitch 128x52) -- never read
 * back out of the model under test. CalcDocContentRect(frame) = (left+6,
 * top+22) .. (right-21, bottom-21) (spec/chrome_metrics.h: frame 1, title 22,
 * body bar 4, scroll bar 16; the bottom edge stops at the horizontal scroll
 * bar since bead initech-tdnl.35 -- RE-KEYED from bottom-1, stated).
 *   RE-KEYED (bead initech-tdnl.51, stated): the content left edge is
 *   left+6 (inside the left body rail: frame 1 + bar 4 + inner line 1), so
 *   every content-relative x below is +5 from its tdnl.35 value.
 *   ROOT moved to (140,140): content (146,162)..(479,339)
 *     README.TXT sprite (146+48, 162+4)      = (194,166)
 *     APPS       sprite (146+48+128, 162+4)  = (322,166)
 *   zoomed (window.c ZoomWindow over the 640x480 desktop, margins 4/40/4/4):
 *     frame (4,40)..(636,476), content (10,62)..(615,475)
 *     APPS sprite (10+48+128, 42+4) = (186,46)
 * Every consumer of the stored cells is graded: paint, hit-test, the rubber
 * band, the cell rect (the drag outline's start + the zoom-back destination),
 * the clamp + drag commit, Clean Up, New-Folder re-populate, grow, zoom,
 * restore, collapse and expand.
 * MUTANT: FINDER_WIN_MUT_ABS_COORDS (the pre-fix absolute model) goes RED.
 * ===========================================================================*/
static void leg_follow(void)
{
    finder_window_t *rw;
    finder_desk_t *v;
    rgn_rect_t cell;
    int16_t x, y;
    rgn_rect_t oc, nc;

    scene_init(&S);
    rw = &S.sh.windows[ROOT];
    MoveWindow(&S.wm, &rw->rec, 140, 140);

    /* paint: the icons are drawn inside the NEW content, not at the old cells */
    memset(S.px, 0xEE, sizeof S.px);
    finder_win_paint(rw, &S.bm, NULL);
    CHECK(pix(322 + 0, 166 + 16) == 0 && pix(322 + 10, 166 + 16) == 11,
          "O9 paint: APPS is drawn at the moved cell (322,166) (v2 row 16: ink col 0, LAV_LIGHT col 10)");
    CHECK(pix(222 + 0, 106 + 16) == 0xEE && pix(222 + 10, 106 + 16) == 0xEE,
          "O9 paint: nothing is drawn at APPS's OLD cell (222,106) outside the moved content");

    /* hit-test + selection through THE accessor every gesture uses */
    v = finder_win_view(&S.sh, ROOT);
    CHECK(v != NULL && finder_desk_hit(v, 338, 182) == 1,
          "O9 hit: a click on the moved APPS centre (338,182) hits APPS");
    CHECK(finder_desk_hit(v, 238, 122) == -1,
          "O9 hit: the OLD APPS centre (238,122) is not an icon any more");
    CHECK(finder_desk_marquee_select(v, finder_band_rect(315, 160, 360, 200)) == 1 &&
          v->icons[1].selected == 1 && v->icons[0].selected == 0,
          "O9 rubber band: a band around the moved APPS cell selects exactly APPS");
    finder_desk_deselect_all(v);

    /* the cell rect: the drag outline's start and the zoom-back destination */
    cell = finder_desk_cell_rect(v, 1);
    CHECK(cell.top == 166 && cell.left <= 322 && cell.right >= 322 + 32 &&
          cell.bottom == 166 + 47,
          "O9 cell rect (outline start / zoom-back home) is the moved cell, top 166, bottom 213");

    /* the clamp + a same-window drag commit hold the icon in the NEW content */
    x = 0; y = 0;
    finder_desk_clamp(v, &x, &y);
    CHECK(x == 146 && y == 162, "O9 clamp: the content's top-left is the moved (146,162)");
    CHECK(finder_desk_drag_commit(v, 0, 1000, 1000, &oc, &nc) == FINDER_DROP_MOVED &&
          v->icons[0].x == 479 - 32 && v->icons[0].y == 339 - 47,
          "O9 drag commit clamps into the moved content: README.TXT at (447,292)");

    /* Clean Up snaps onto the grid of the CURRENT content */
    CHECK(finder_win_cleanup(&S.sh, ROOT) == 1 &&
          rw->view.icons[0].x == 194 && rw->view.icons[0].y == 166 &&
          rw->view.icons[1].x == 322 && rw->view.icons[1].y == 166,
          "O9 Clean Up re-grids onto the moved content: README (194,166), APPS (322,166), moved=1");

    /* grow: the origin stays, the clamp follows the new size */
    SizeWindow(&S.wm, &rw->rec, 200, 150);   /* frame (140,140)..(340,290) */
    v = finder_win_view(&S.sh, ROOT);
    x = 1000; y = 1000;
    finder_desk_clamp(v, &x, &y);
    CHECK(v->icons[1].x == 322 && v->icons[1].y == 166 && x == 319 - 32 && y == 269 - 47,
          "O9 grow: icons keep their place; the clamp is the GROWN content (319,269)");
    SizeWindow(&S.wm, &rw->rec, 360, 220);   /* back to the default size */

    /* zoom, then restore */
    (void)ZoomWindow(&S.wm, &rw->rec);
    v = finder_win_view(&S.sh, ROOT);
    /* Operator 2026-11-13: zoom top 40 -> 20; content/icon rows follow. */
    CHECK(finder_desk_hit(v, 186 + 16, 46 + 16) == 1 && v->icons[1].x == 186 && v->icons[1].y == 46,
          "O9 zoom: APPS follows the zoomed content to (186,46)");
    memset(S.px, 0xEE, sizeof S.px);
    finder_win_paint(rw, &S.bm, NULL);
    CHECK(pix(186 + 0, 46 + 16) == 0, "O9 zoom: APPS is PAINTED at (186,46)");
    (void)ZoomWindow(&S.wm, &rw->rec);
    v = finder_win_view(&S.sh, ROOT);
    CHECK(finder_desk_hit(v, 338, 182) == 1 && v->icons[1].x == 322,
          "O9 restore: APPS is back at (322,166)");

    /* collapse leaves the model alone; expand re-bases nothing it need not */
    (void)CollapseWindow(&S.wm, &rw->rec);
    v = finder_win_view(&S.sh, ROOT);
    CHECK(v->bounds.left == 146 && v->bounds.top == 162 && v->bounds.right == 479 &&
          v->bounds.bottom == 339 && v->icons[1].x == 322,
          "O9 collapse: an EMPTY content region does not collapse the model's bounds");
    (void)CollapseWindow(&S.wm, &rw->rec);
    v = finder_win_view(&S.sh, ROOT);
    CHECK(finder_desk_hit(v, 338, 182) == 1, "O9 expand: APPS is hit where it is drawn");

    /* New Folder (re-populate) lays the grid over the moved content */
    MoveWindow(&S.wm, &rw->rec, 40, 80);
    CHECK(finder_win_populate(&S.sh, ROOT) == FINDER_WIN_OK &&
          rw->view.icons[1].x == 222 && rw->view.icons[1].y == 106,
          "O9 re-populate after moving back to (40,80): APPS on the original grid (222,106)");
    MoveWindow(&S.wm, &rw->rec, 140, 140);
    CHECK(finder_win_populate(&S.sh, ROOT) == FINDER_WIN_OK &&
          rw->view.icons[1].x == 322 && rw->view.icons[1].y == 166,
          "O9 re-populate in the moved window: APPS on the moved grid (322,166)");

    /* a drop INTO a folder of the moved window (the emu gate's last leg) */
    {
        finder_tgt_t t = finder_ops_resolve(&S.sh, ROOT, 0, 338, 182);
        finder_move_result_t r;
        CHECK(t.kind == FINDER_TGT_FOLDER && t.idx == 1 &&
              finder_ops_drop(&S.sh, ROOT, 0, &t, 322, 166, &r) == FINDER_WIN_OK &&
              mv_has(&S.mock, CL_APPS, "README.TXT"),
              "O9 README.TXT dropped on the moved APPS moves into APPS");
    }
}

/* ===========================================================================
 * O10 -- SELECT ALL + ARRANGE (BY NAME) through THE command spine
 * (beads initech-tdnl.36 / .67; audit F03 / G10). Hand-derived: the root
 * window (slot 1, content (46,102)) lists README.TXT, APPS in that order (the
 * mock's DESKTOP.DB and TRASH are the Finder's own and hidden since tdnl.56);
 * by NAME (case-insensitive 8.3 order) it is APPS, README.TXT, so the cells
 * (94,106) (222,106) go to APPS, README.TXT -- both icons move.
 * MUTANT FINDER_WIN_MUT_ARRANGE_NOOP (rank by listing order) goes RED.
 * ===========================================================================*/
static void leg_select_arrange(void)
{
    FinderCtx fx;
    finder_window_t *rw;
    const finder_cmd_outcome_t *o;

    scene_init(&S);
    rw = &S.sh.windows[ROOT];
    memset(&fx, 0, sizeof fx);
    finder_shell_bind_ctx(&S.sh, &fx);

    finder_shell_sync_ctx(&S.sh);
    finder_dispatch(&fx, ((uint32_t)513u << 16) | 1u, "mouse");   /* Select All */
    o = finder_shell_take_outcome(&S.sh);
    CHECK(o != NULL && o->id == FCMD_SELECT_ALL && o->slot == ROOT && o->moved == 2 &&
          finder_desk_selection_count(&rw->view) == 2u,
          "O10 Edit > Select All selects BOTH shown icons of the front window (F03)");

    finder_shell_sync_ctx(&S.sh);
    finder_dispatch(&fx, ((uint32_t)514u << 16) | 9u, "mouse");  /* Arrange   */
    o = finder_shell_take_outcome(&S.sh);
    CHECK(o != NULL && o->id == FCMD_ARRANGE_BY_NAME && o->status == FINDER_WIN_OK &&
          o->moved == 2,
          "O10 View > Arrange (by Name) ran on the front window and moved 2 icons (G10)");
    CHECK(rw->view.n == 2u &&
          rw->view.icons[1].x == 94  && rw->view.icons[1].y == 106 &&   /* APPS       */
          rw->view.icons[0].x == 222 && rw->view.icons[0].y == 106,     /* README.TXT */
          "O10 the icons are in NAME order on the grid: APPS, README.TXT");

    /* An unimplemented command never executes silently: dispatched anyway
     * (the bar would never hand it out), the shell declines it. */
    /* RE-KEY (bead initech-tdnl.78, stated): Restart left the "no" side of
     * this row when it was implemented; O15 grades it. Get Info stays "no". */
    CHECK(finder_shell_implements(FCMD_GET_INFO) == 1 &&
          finder_shell_implements(FCMD_SELECT_ALL) == 1 &&
          finder_shell_implements(FCMD_ARRANGE_BY_NAME) == 1,
          "O10 the shell's execution table: Select All + Arrange + bounded Get Info yes");
}

/* ===========================================================================
 * O11 -- THE ICON VIEW SCROLLS (bead initech-tdnl.35; audit F02)
 *
 * The root gets 22 more files, F00.TXT..F21.TXT (24 SHOWN entries -- the
 * mock's DESKTOP.DB and TRASH are hidden since tdnl.56, so two more files
 * than before -- twelve rows of two), re-populated. Every number by hand (finder_windows.h Sec 2/3/10c,
 * winscroll.h, CalcDocContentRect):
 *   ROOT frame (40,80)..(400,300); content (46,102)..(379,279): 177 high.
 *   last row r=11 -> document height 4+572+47+4 = 627;
 *   vertical max 627-177 = 450, page 177-16 = 161.
 *   two full 128px columns fit in the 333px content: horizontal max 0.
 *   F18.TXT is index 20 (row 10, col 0), unscrolled sprite (94,626).
 *   Three down-arrow steps -> value 48 -> (94,578); three page-down steps
 *   clamp to value 450 -> (94,176), with its whole cell visible.
 * MUTANT: FINDER_WIN_MUT_SCROLL_PAINT_ONLY (paint shifts, the model does not)
 * draws F18 at (94,176) but the click there misses it -> "O11 hit" RED.
 * ===========================================================================*/
static void leg_scroll(void)
{
    finder_window_t *rw;
    finder_desk_t *v;
    char nm[14];
    int k;

    scene_init(&S);
    rw = &S.sh.windows[ROOT];
    for (int i = 0; i < 22; i++) {
        snprintf(nm, sizeof nm, "F%02d.TXT", i);
        mv_add(&S.mock.d[0], nm, 0x20u, (uint16_t)(20 + i));
    }
    CHECK(finder_win_populate(&S.sh, ROOT) == FINDER_WIN_OK && rw->view.n == 24u,
          "O11 scene: the root lists 24 entries");
    k = idx_of(&rw->view, "F18.TXT");
    CHECK(k == 20 && rw->view.icons[k].x == 94 && rw->view.icons[k].y == 626,
          "O11 F18.TXT occupies row ten at (94,626)");
    CHECK(WindowScrollOf(&S.wm, &rw->rec) == &rw->scroll &&
          rw->scroll.axis[WSCROLL_V].max == 450 &&
          rw->scroll.axis[WSCROLL_V].page == 161 &&
          rw->scroll.axis[WSCROLL_H].max == 0,
          "O11 twelve rows give vertical max 450 / page 161, horizontal DISABLED");

    for (int i = 0; i < 3; i++) (void)wscroll_step(&rw->scroll.axis[WSCROLL_V], 21);
    v = finder_win_view(&S.sh, ROOT);
    CHECK(rw->scroll.axis[WSCROLL_V].value == 48 && v->icons[k].y == 578 &&
          v->icons[0].y == 106 - 48,
          "O11 three down-arrow steps move every icon up by 48");
    for(int i=0;i<3;i++) (void)wscroll_step(&rw->scroll.axis[WSCROLL_V], 23);
    v = finder_win_view(&S.sh, ROOT);
    CHECK(rw->scroll.axis[WSCROLL_V].value == 450 && v->icons[k].x == 94 &&
          v->icons[k].y == 176,
          "O11 page down clamps at 450: F18 at (94,176)");

    /* paint, clipped to the content as the updateEvt path clips it */
    memset(S.px, 0xEE, sizeof S.px);
    finder_win_paint(rw, &S.bm, rw->rec.contRgn);
    CHECK(pix(94 + 10, 176 + 0) == 0,
          "O11 paint: F18.TXT's page top edge (DOC v2 row 0) is drawn at the scrolled cell");
    CHECK(pix(94 + 10, 350) == 0xEE && pix(74, 79) == 0xEE,
          "O11 paint: nothing below or above the content");

    /* hit-test, rubber band, Clean Up -- all through the one accessor */
    v = finder_win_view(&S.sh, ROOT);
    CHECK(finder_desk_hit(v, 94 + 16, 176 + 16) == k,
          "O11 hit: a click on F18 where it is drawn hits F18");
    CHECK(finder_desk_marquee_select(v, finder_band_rect(80, 174, 130, 225)) == 1 &&
          v->icons[k].selected == 1,
          "O11 rubber band around the drawn F18 cell selects exactly F18");
    finder_desk_deselect_all(v);
    CHECK(finder_win_cleanup(&S.sh, ROOT) == 0 && rw->view.icons[k].y == 176 &&
          finder_win_doc_rect(rw).top == 102 - 450,
          "O11 Clean Up of a scrolled window keeps the DOCUMENT grid (moved=0)");

    /* the window grows: the range shrinks and the value re-clamps */
    SizeWindow(&S.wm, &rw->rec, 360, 300);   /* content 257 high: max 315-257 = 58 */
    v = finder_win_view(&S.sh, ROOT);
    CHECK(rw->scroll.axis[WSCROLL_V].max == 370 &&
          rw->scroll.axis[WSCROLL_V].value == 370 && v->icons[k].y == 626 - 370,
          "O11 grow: max 370, value re-clamped to 370, F18 at 256");
}

/* ===========================================================================
 * O15 -- SPECIAL > RESTART / SHUT DOWN PUT EVERYTHING AWAY FIRST
 * (bead initech-tdnl.78). Ref: Apple_Macintosh_System_Software_Users_Guide_
 * V6.0.pdf PDF p. 222 (book p. 202): "When you choose Shut Down, the computer
 * is able to put everything away safely and update directory information
 * before you switch off the system"; PDF p. 141 (book p. 121): Restart and
 * Shut Down first save "any necessary information". The Finder's only
 * deferred state is an OPEN window's view (finder_win_close saves it; nothing
 * else does), so the command must note it at dispatch, BEFORE the kernel
 * commits DESKTOP.DB and resets or halts.
 * Hand-derived: both scene windows are open, nothing has ever closed, so
 * there is no view record. ROOT is moved to (140,140); APPS stays at its
 * cascaded default (20,60). Shut Down notes BOTH (moved 2) and leaves both
 * OPEN; a second Shut Down with nothing moved notes nothing (moved 0);
 * ROOT moved again to (200,150), Restart notes exactly that one (moved 1).
 * MUTANT FINDER_WIN_MUT_POWER_NO_SAVE (nothing noted) goes RED.
 * ===========================================================================*/
static void leg_power(void)
{
    FinderCtx fx;
    const finder_cmd_outcome_t *o;
    const finder_view_rec_t *vr, *va;

    scene_init(&S);
    memset(&fx, 0, sizeof fx);
    finder_shell_bind_ctx(&S.sh, &fx);
    MoveWindow(&S.wm, &S.sh.windows[ROOT].rec, 140, 140);
    CHECK(S.sh.n_views == 0u, "O15 (setup) no view record before the command");

    finder_shell_sync_ctx(&S.sh);
    finder_dispatch(&fx, ((uint32_t)515u << 16) | 5u, "mouse");   /* Shut Down */
    o = finder_shell_take_outcome(&S.sh);
    CHECK(o != NULL && o->id == FCMD_SHUTDOWN && o->status == FINDER_WIN_OK &&
          o->moved == 2,
          "O15 Special > Shut Down runs in the shell and notes 2 open-window views");
    vr = finder_shell_find_view(&S.sh, CL_ROOT);
    va = finder_shell_find_view(&S.sh, CL_APPS);
    CHECK(vr != NULL && vr->x == 140 && vr->y == 140 &&
          va != NULL && va->x == 20 && va->y == 60,
          "O15 Shut Down noted BOTH frames: ROOT (140,140), APPS (20,60)");
    CHECK(S.sh.windows[ROOT].open && S.sh.windows[APPW].open,
          "O15 the windows stay open: the kernel owns what happens next");

    finder_dispatch(&fx, ((uint32_t)515u << 16) | 5u, "mouse");
    o = finder_shell_take_outcome(&S.sh);
    CHECK(o != NULL && o->id == FCMD_SHUTDOWN && o->moved == 0,
          "O15 a second Shut Down with nothing moved notes nothing new");

    MoveWindow(&S.wm, &S.sh.windows[ROOT].rec, 200, 150);
    finder_dispatch(&fx, ((uint32_t)515u << 16) | 4u, "mouse");   /* Restart   */
    o = finder_shell_take_outcome(&S.sh);
    vr = finder_shell_find_view(&S.sh, CL_ROOT);
    CHECK(o != NULL && o->id == FCMD_RESTART && o->status == FINDER_WIN_OK &&
          o->moved == 1 && vr != NULL && vr->x == 200 && vr->y == 150,
          "O15 Special > Restart notes the moved ROOT frame (200,150) the same way");

    /* bead initech-3p1a: Special > Exit to InitechDOS leaves the desktop by
     * the SAME put-everything-away path (the kernel commits DESKTOP.DB before
     * the console hand-off), so it notes the moved ROOT frame exactly the same
     * way and leaves the windows open for the kernel. */
    MoveWindow(&S.wm, &S.sh.windows[ROOT].rec, 210, 160);
    finder_dispatch(&fx, ((uint32_t)515u << 16) | 7u, "mouse");  /* Exit DOS */
    o = finder_shell_take_outcome(&S.sh);
    vr = finder_shell_find_view(&S.sh, CL_ROOT);
    CHECK(o != NULL && o->id == FCMD_EXIT_DOS && o->status == FINDER_WIN_OK &&
          o->moved == 1 && vr != NULL && vr->x == 210 && vr->y == 160 &&
          S.sh.windows[ROOT].open,
          "O15 Special > Exit to InitechDOS notes the moved ROOT frame (210,160) the same way");
}

/* L118: attributes come from the live binding, after the window was built.
 * Ref: Apple_Macintosh_System_Software_Users_Guide_V6.0.pdf pp. 88, 112.
 * The mock move/unlink intentionally do NOT protect a file themselves. */
static void leg_locked_trash(void)
{
    finder_move_result_t r;
    finder_tgt_t t;
    uint16_t purged, refused;
    uint8_t dirty;
    scene_init(&S);
    int k = idx_of(&S.sh.windows[ROOT].view, "README.TXT");
    t = finder_ops_resolve(&S.sh, ROOT, k, 600, 420);
    S.mock.d[0].e[mv_find(&S.mock.d[0], "README.TXT")].attr |= 1u;
    CHECK(finder_ops_drop(&S.sh, ROOT, k, &t, 0, 0, &r) != FINDER_WIN_OK &&
          strcmp(finder_ops_reason(r.status), "locked") == 0,
          "L118 locked staging refused from live attributes");
    CHECK(S.mock.move_calls == 0 && S.mock.unlink_calls == 0 &&
          mv_has(&S.mock, CL_ROOT, "README.TXT") && S.sh.n_origins == 0,
          "L118 locked refusal keeps file and origins untouched");

    scene_init(&S);
    k = idx_of(&S.sh.windows[ROOT].view, "README.TXT");
    t = finder_ops_resolve(&S.sh, ROOT, k, 600, 420);
    CHECK(finder_ops_drop(&S.sh, ROOT, k, &t, 0, 0, &r) == FINDER_WIN_OK,
          "L118 unlocked staging control");
    S.mock.d[2].e[mv_find(&S.mock.d[2], "README.TXT")].attr |= 1u;
    mv_add(&S.mock.d[2], "FREE.TXT", 0x20u, 11);
    CHECK(finder_shell_empty_trash(&S.sh, &purged, &refused, &dirty) == FINDER_WIN_ERR_LOCKED &&
          purged == 1 && refused == 1,
          "L118 late lock refused during mixed purge");
    CHECK(mv_has(&S.mock, CL_TRASH, "README.TXT") &&
          !mv_has(&S.mock, CL_TRASH, "FREE.TXT") && S.sh.n_origins == 1 &&
          S.mock.unlink_calls == 1 && S.sh.desk.trash_full,
          "L118 purge keeps protected item and its origin");
}


/* ===========================================================================
 * O16 -- PUT AWAY KEEPS EACH SURVIVOR'S METADATA (bead initech-vnl4 review;
 * audit 2026-10-23 desktop L006). Put Away now removes the restored icon in
 * place (fo_remove_icon) instead of re-listing the Trash window, so the
 * window's PARALLEL metadata (finder_window_t.meta: size/date/attribute, the
 * list view's columns and sort keys) must shift with the icons. Hand-authored
 * fixture: A.TXT 111 B, B.TXT 222 B, C.TXT 333 B staged in that order; A (a
 * NON-final entry) is put away with C also selected; each survivor must still
 * carry ITS OWN size and C its selection; then the command puts both
 * remaining selected items away in one go (the L006 symptom: n=1).
 * MUTANT FINDER_OPS_MUT_REMOVE_NO_META: the icons shift, the metadata stays.
 * ===========================================================================*/
static uint32_t o16_size_of(const char *n)
{
    return !strcmp(n, "A.TXT") ? 111u : !strcmp(n, "B.TXT") ? 222u :
           !strcmp(n, "C.TXT") ? 333u : 0xFFFFFFFFu;
}

static int o16_meta_bad(const finder_window_t *w)
{
    int bad = 0;
    for (int k = 0; k < (int)w->view.n; k++)
        bad += w->meta[k].size != o16_size_of(w->view.icons[k].name);
    return bad;
}

static void leg_putaway_meta(void)
{
    static const char *const names[3] = { "A.TXT", "B.TXT", "C.TXT" };
    FinderCtx ctx = {0};
    finder_move_result_t r;
    finder_tgt_t t;
    finder_window_t *w;
    int slot = -1, k, a, b, c;

    scene_init(&S);
    for (k = 0; k < 3; k++) {
        mv_add(&S.mock.d[0], names[k], 0x20u, (uint16_t)(40 + k));
        S.mock.d[0].e[S.mock.d[0].n - 1].size = o16_size_of(names[k]);
    }
    CHECK(finder_win_populate(&S.sh, ROOT) == FINDER_WIN_OK, "O16 (setup) the root lists A, B, C");
    for (k = 0; k < 3; k++) {
        int i = idx_of(&S.sh.windows[ROOT].view, names[k]);
        t = finder_ops_resolve(&S.sh, ROOT, i, 600, 420);
        CHECK(i >= 0 && finder_ops_drop(&S.sh, ROOT, i, &t, 0, 0, &r) == FINDER_WIN_OK &&
              r.op == FINDER_OP_TRASH, "O16 (setup) each of A, B, C is staged");
    }
    CHECK(finder_win_open_trash(&S.sh, &slot, NULL) == FINDER_WIN_OK, "O16 (setup) the Trash window opens");
    if (slot < 0) return;
    w = &S.sh.windows[slot];
    CHECK(w->view.n == 3u && w->meta != NULL, "O16 (setup) the Trash window lists three entries with metadata");
    if (w->view.n != 3u || w->meta == NULL) return;
    CHECK(o16_meta_bad(w) == 0, "O16 (setup) each listed entry carries its own size");

    a = idx_of(&w->view, "A.TXT");
    c = idx_of(&w->view, "C.TXT");
    CHECK(a >= 0 && c >= 0 && a + 1 < (int)w->view.n, "O16 (setup) A.TXT is a NON-final entry");
    if (a < 0 || c < 0) return;
    w->view.icons[c].selected = 1u;
    w->view.icons[a].selected = 1u;
    CHECK(finder_ops_put_away(&S.sh, slot, a) == FINDER_WIN_OK && mv_has(&S.mock, CL_ROOT, "A.TXT"),
          "O16 Put Away restores the non-final A.TXT");
    CHECK(w->view.n == 2u && o16_meta_bad(w) == 0,
          "O16 every SURVIVOR keeps its own metadata (B.TXT 222, C.TXT 333) after the in-place removal");
    b = idx_of(&w->view, "B.TXT");
    c = idx_of(&w->view, "C.TXT");
    CHECK(b >= 0 && c >= 0 && w->view.icons[c].selected && !w->view.icons[b].selected,
          "O16 ... and the selection rides with its icon (C selected, B not)");
    if (b < 0 || c < 0) return;

    w->view.icons[b].selected = 1u;
    finder_shell_bind_ctx(&S.sh, &ctx);
    CHECK(ctx.exec(ctx.shell, FCMD_PUT_AWAY) && S.sh.last.moved == 2 &&
          S.sh.last.status == FINDER_WIN_OK,
          "O16 Put Away of a TWO-item selection restores both (L006: not n=1)");
    CHECK(mv_has(&S.mock, CL_ROOT, "B.TXT") && mv_has(&S.mock, CL_ROOT, "C.TXT") &&
          S.sh.windows[slot].view.n == 0u && S.sh.n_origins == 0u,
          "O16 ... B.TXT and C.TXT are home, the Trash window is empty, no origin left");
}

/* O17 -- initech-iebt. Design F3.1: a move transplants the directory entry,
 * preserving size/attributes/timestamps. finder_window_t.meta is the parallel
 * list-column/sort-key array (finder_windows.h). These literals are independent
 * of the source window: change the binding AFTER populate, then poison the
 * unused destination slot. Cover folder, body, volume and renamed Trash drops.
 * The callback's scratch name is destroyed on return, as in every other leg. */
static void leg_drop_meta(void)
{
    static const uint8_t kinds[] = {
        FINDER_TGT_FOLDER, FINDER_TGT_WINDOW, FINDER_TGT_VOLUME, FINDER_TGT_TRASH
    };
    for (unsigned c = 0; c < sizeof kinds / sizeof kinds[0]; c++) {
        finder_move_result_t r;
        finder_tgt_t t = {0};
        int src = (c == 1 || c == 2) ? APPW : ROOT;
        int dst = (c == 0) ? APPW : ROOT;
        const char *name = (c == 3) ? "NEWFOLD" :
                           (src == ROOT) ? "README.TXT" : "TENANTFX.EXE";
        const char *arrival = (c == 3) ? "NEWFO001" : name;
        uint32_t size = (c == 3) ? 0u : 34567u;
        uint8_t attr = (c == 3) ? 0x30u : 0x21u;
        finder_window_t *dw;
        mv_dir_t *sd;
        int k, n;

        scene_init(&S);
        if (c == 3) {
            mv_add(&S.mock.d[0], name, 0x10u, CL_NEWFOLD);
            mv_add(&S.mock.d[2], name, 0x20u, 19u);
            CHECK(finder_win_populate(&S.sh, ROOT) == FINDER_WIN_OK &&
                  finder_win_open_trash(&S.sh, &dst, NULL) == FINDER_WIN_OK,
                  "O17 (setup) the folder and colliding Trash entry are visible");
            if (dst < 0) return;
        }
        sd = mv_dir(&S.mock, S.sh.windows[src].dir_start);
        k = mv_find(sd, name);
        sd->e[k].size = size;
        sd->e[k].date = 0x2421u; sd->e[k].time = 0x5260u;
        sd->e[k].attr = attr;
        dw = &S.sh.windows[dst]; n = dw->view.n;
        CHECK(finder_win_reserve_icons(&S.sh, dst, (uint16_t)(n + 1)) == FINDER_WIN_OK,
              "O17 (setup) reserve the destination metadata slot");
        memset(&dw->meta[n], 0xA5, sizeof dw->meta[n]);
        t.kind = kinds[c]; t.slot = (int8_t)dst; t.dir = dw->dir_start;
        k = idx_of(&S.sh.windows[src].view, name);
        CHECK(k >= 0 && finder_ops_drop(&S.sh, src, k, &t, 284, 214, &r) == FINDER_WIN_OK,
              "O17 each target commits the directory-entry move");
        k = idx_of(&dw->view, arrival);
        CHECK(k == n && r.dst_slot == dst && dw->view.n == n + 1,
              "O17 the arrival is appended to the already-open destination");
        if (k < 0) continue;
        CHECK(dw->meta[k].size == size && dw->meta[k].date == 0x2421u &&
              dw->meta[k].time == 0x5260u && dw->meta[k].attribute == attr,
              "O17 arrival metadata matches the LIVE directory record (size/date/time/attributes)");
        CHECK((c != 3) || (r.renamed && dw->view.icons[k].dir_start == CL_NEWFOLD),
              "O17 a renamed folder retains its directory cluster and metadata");
        CHECK(dw->meta[0].size == 0u && dw->meta[0].date == 0u &&
              dw->meta[0].time == 0u && dw->meta[0].attribute == 0x20u,
              "O17 existing destination metadata is preserved");
    }
}

/* O18 -- initech-0f9v. Delete Now's contract is finder_windows.h Sec 12 and
 * audit 2026-10-23-desktop L001; folder discard/lock ground truth is the local
 * Apple Macintosh System Software User's Guide V6.0, printed pp. 88, 112, 262.
 * Hand-authored tree: APPS/{TENANTFX.EXE, NEWFOLD/{FREE.TXT, LOCKED.TXT}}.
 * The mock does NOT enforce read-only: only the Finder can protect the file.
 * No Trash is available. Existing folder windows and kind=4 records exercise
 * both the shared descendant retirement and Delete Now's own root retirement.
 * Refused descendants leave a partial purge: unlocked siblings go, all live
 * folder views are re-listed, the protected branch and its records survive. */
static void leg_delete_folder(void)
{
    for (int mode = 0; mode < 4; mode++) {
        FinderCtx ctx = {0};
        finder_window_t *rw, *aw, *cw;
        uint16_t purged = 99u;
        uint8_t dirty = 99u;
        int child = -1, k;

        scene_init(&S);
        S.mock.no_trash = 1;
        mv_del(&S.mock.d[0], mv_find(&S.mock.d[0], "TRASH"));
        mv_add(&S.mock.d[1], "NEWFOLD", 0x10u, CL_NEWFOLD);
        mv_add(&S.mock.d[3], "FREE.TXT", 0x20u, 11u);
        mv_add(&S.mock.d[3], "LOCKED.TXT", 0x20u, 12u);
        CHECK(finder_win_populate(&S.sh, APPW) == FINDER_WIN_OK &&
              finder_win_open(&S.sh, CL_APPS, CL_NEWFOLD, "NEWFOLD", 0u,
                              &child, NULL) == FINDER_WIN_OK,
              "O18 (setup) the nested folder has an open window");
        if (child < 0) return;
        rw = &S.sh.windows[ROOT]; aw = &S.sh.windows[APPW];
        cw = &S.sh.windows[child];
        (void)finder_shell_save_view(&S.sh, ROOT);
        (void)finder_shell_save_view(&S.sh, APPW);
        (void)finder_shell_save_view(&S.sh, child);
        cw->view.icons[0].selected = 1u;
        finder_shell_bind_ctx(&S.sh, &ctx);
        CHECK(S.sh.n_views == 3u && ctx.selection_count == 1u,
              "O18 (setup) three saved views and a child selection");
        /* Late locks deliberately leave the source icons/metadata stale. */
        if (mode == 1) S.mock.d[3].e[1].attr |= 1u;
        if (mode == 2) S.mock.refuse = "LOCKED.TXT";
        if (mode == 3) S.mock.d[0].e[mv_find(&S.mock.d[0], "APPS")].attr |= 1u;
        k = idx_of(&rw->view, "APPS");
        CHECK(finder_shell_delete_item(&S.sh, ROOT, k, &purged, &dirty) ==
              ((mode == 1 || mode == 3) ? FINDER_WIN_ERR_LOCKED :
               (mode == 2) ? FINDER_WIN_ERR_MOVE : FINDER_WIN_OK),
              "O18 Delete Now reports clean, locked or backend-refused folder status");
        if (mode == 0) {
            CHECK(purged == 5u && dirty == 1u &&
                  strcmp(S.mock.log, "U:TENANTFX.EXE@2 U:FREE.TXT@9 U:LOCKED.TXT@9 R:NEWFOLD@2 R:APPS@0 ") == 0,
                  "O18 Delete Now purges the folder DEPTH-FIRST, counting children and root");
            CHECK(!mv_has(&S.mock, CL_ROOT, "APPS") && S.mock.d[1].n == 0 &&
                  S.mock.d[3].n == 0 && rw->view.n == 1u &&
                  strcmp(rw->view.icons[0].name, "README.TXT") == 0,
                  "O18 the deleted tree is absent from disk and the parent window");
            CHECK(!aw->open && !cw->open && aw->view.n == 0u && cw->view.n == 0u &&
                  S.sh.purge_closed == ((1u << APPW) | (1u << child)) && count_open() == 1,
                  "O18 Delete Now retires BOTH the root folder view and its descendant");
            CHECK(S.sh.n_views == 1u && finder_shell_find_view(&S.sh, CL_ROOT) != NULL &&
                  finder_shell_find_view(&S.sh, CL_APPS) == NULL &&
                  finder_shell_find_view(&S.sh, CL_NEWFOLD) == NULL && ctx.selection_count == 0u,
                  "O18 deleted folders lose saved views and command selection");
        } else if (mode != 3) {
            CHECK(purged == 2u && dirty == 0u &&
                  strcmp(S.mock.log, "U:TENANTFX.EXE@2 U:FREE.TXT@9 ") == 0 &&
                  mv_has(&S.mock, CL_NEWFOLD, "LOCKED.TXT"),
                  "O18 a refused descendant survives; unlocked siblings are purged");
            CHECK(aw->open && cw->open && S.sh.purge_closed == 0u && S.sh.n_views == 3u &&
                  rw->view.n == 2u && aw->view.n == 1u && cw->view.n == 1u &&
                  strcmp(aw->view.icons[0].name, "NEWFOLD") == 0 &&
                  strcmp(cw->view.icons[0].name, "LOCKED.TXT") == 0 &&
                  cw->meta[0].attribute == ((mode == 1) ? 0x21u : 0x20u),
                  "O18 surviving folder windows and records remain, listings refresh after partial purge");
        } else {
            CHECK(purged == 0u && dirty == 0u && S.mock.log[0] == '\0' &&
                  S.mock.unlink_calls == 0 && aw->view.n == 2u && cw->view.n == 2u &&
                  S.sh.n_views == 3u && S.sh.purge_closed == 0u,
                  "O18 a late lock on the root folder prevents the entire walk");
        }
        CHECK(mv_has(&S.mock, CL_ROOT, "README.TXT") && S.mock.move_calls == 0 &&
              S.mock.d[2].n == 0 && S.sh.n_origins == 0u,
              "O18 Delete Now leaves the sibling alone and never stages into Trash");
    }
}

int main(void)
{
    leg_scroll();
    leg_follow();
    leg_select_arrange();
    leg_resolve();
    leg_hilite();
    leg_into_folder();
    leg_between();
    leg_ladder();
    leg_service_guard();
    leg_trash();
    leg_codec();
    leg_untrash();
    leg_trash_window();
    leg_empty_trash();
    leg_locked_trash();
    leg_power();
    leg_putaway_meta();
    leg_drop_meta();
    leg_delete_folder();
    return TEST_SUMMARY("test_finder_ops");
}
