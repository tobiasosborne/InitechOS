/*
 * test_finder_windows.c -- the R3.3 Finder DISK WINDOWS oracle (THE ORACLE).
 *
 * beads: initech-tdnl.10 (GUI remediation R3.3 "disk windows").
 *
 * Ref: os/flair/finder_windows.h (the contract under test, the LOCKED grid and
 *        name-ladder conventions, the binding seam and its callback-lifetime
 *        rule, and every stated deviation),
 *      docs/design/GUI-remediation-R3-finder-design.md F1.1 (the kind
 *        heuristic, the VOLLABEL skip, the fixed caps, the callback-copy rule),
 *        F1.2/F3.3 (the invisible grid + row-major Clean Up), F1.3 (the LOCKED
 *        24-byte DESKTOP.DB record, kind=4 folder-view), F3.3 (spatial
 *        singleton, per-folder view state keyed by dir_start), F5.2 (the
 *        SPATIAL_DUP mutant),
 *      harness/proptest/test_finder_desktop.c (the arena-backed WindowMgr scene
 *        pattern and the hand-authored-golden discipline this file follows).
 *      CLAUDE.md Law 2 (the oracle is the truth -- every expectation below is
 *        HAND-AUTHORED, never computed by the code it grades; HER-02), Rule 1
 *        (red->green), Rule 2 (fail loud), Rule 6 (mutation-proven), Rule 11,
 *        Rule 12 (ASCII-clean).
 *
 * WHAT IT GRADES
 *   L1 KIND HEURISTIC. A hand-written table of (name, attribute) -> icon kind:
 *      directory bit wins over everything; ".EXE" (either case) is an app;
 *      ".EXEC"/"EXE"/"X.EXE" edge cases; everything else a document.
 *   L2 VOLUME-LABEL SKIP. The Finder -- not the FAT layer -- drops the volume
 *      label; a directory and a plain file are kept.
 *   L3 THE GRID. Column count and row-major cell origins hand-computed from the
 *      LOCKED pitch/inset against a HAND-AUTHORED content rect, so the
 *      expectations borrow nothing from the Window Manager.
 *   L4 THE NAME LADDER. "NEWFOLD" first; then the lowest free of NEWFOL02..99;
 *      near-misses ("NEWFOL01", "NEWFOLDX", "NEWFOL02.TXT") do NOT consume a
 *      rung; a saturated ladder FAILS LOUD.
 *   L5 ENUMERATION -> RECORDS, through a MOCK binding whose dirent name buffer
 *      is DELIBERATELY SCRIBBLED the instant each callback returns. Grades the
 *      resulting listing (order, names, kinds, folder clusters) against a
 *      hand-authored expectation -- which is simultaneously the use-after-return
 *      tooth: a retained name pointer reads 'Z's and every name check goes RED.
 *   L6 SPATIAL SINGLETON + CAPS. Reopening a folder RAISES its window and
 *      consumes no second slot; four windows fill the table and the fifth is
 *      FINDER_WIN_ERR_FULL; a 70-entry directory keeps 64 icons and reports 6
 *      dropped.
 *   L7 CLEAN UP. Scatter the icons, snap, and compare against hand-computed
 *      row-major coordinates plus the exact moved count.
 *   L8 THE kind=4 CODEC. encode_all against a HAND-AUTHORED 80-byte image
 *      (2 desktop records + 1 view record), the keyed lookup, and the
 *      shell's in-memory view set loaded back from those same bytes.
 *   L9 VIEW PERSISTENCE. Move a window, close it (which saves), reopen it, and
 *      assert the frame came back to the SAVED origin, not the cascade default.
 *   L12 PURGED VIEWS (bead initech-uios, audit L002). Over a MUTABLE mock
 *      volume with lowest-free cluster allocation: Empty Trash with the
 *      parent / child / grandchild windows open closes all three through the
 *      Window Manager (only the Trash window stays listed), clears the
 *      retired selection from the command context and drops their kind=4
 *      records; a New Folder that lands in the freed cluster opens a NEW
 *      window at the default frame; a stale view whose cluster was recycled
 *      into a live directory under the SAME parent refuses New Folder with
 *      FINDER_WIN_ERR_STALE and issues no mkdir; a partial purge (a locked
 *      file) keeps the surviving folder's window open, re-listed and writable.
 *
 * INDEPENDENCE (Law 2 / HER-02 boundary)
 *   - Every kind, name, coordinate, count and DB byte below is written out by
 *     hand from the design document and the header contract.
 *   - The grid legs are graded against a HAND-AUTHORED content rect. Where a
 *     leg necessarily uses a REAL window, the expectation is hand-authored
 *     ARITHMETIC on that window's content rect (which the Window Manager
 *     produces and test-window/test-chrome already grade) -- the grid math, the
 *     thing under test here, is never asked to check itself.
 *
 * MUTANTS (Rule 6), all -D knobs on the IMPLEMENTATION TU:
 *   FINDER_WIN_MUT_SINGLETON_DUP    -- L6's singleton property collapses.
 *   FINDER_WIN_MUT_VOLLABEL_SHOWN   -- L2/L5's listings gain the volume label.
 *   FINDER_WIN_MUT_CLEANUP_UNSORTED -- L7's snapped coordinates mirror.
 *   FINDER_WIN_MUT_PURGE_KEEPS_VIEWS -- L12's purged views stay open.
 *   FINDER_WIN_MUT_VIEW_UNCHECKED   -- L12's stale view writes a folder.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "region_algebra.h"    /* the LOCKED region contract (-Ispec)          */
#include "region.h"            /* rgn_row_t caps (-Ios/flair/region)         */
#include "surface.h"           /* bitmap_t (-Ios/flair)                        */
#include "window.h"            /* WindowMgr + MoveWindow (-Ios/flair)          */
#include "finder_desktop.h"    /* the icon model + the DB codec                */
#include "finder_windows.h"    /* the module under test                        */
#include "test_assert.h"       /* TEST_HARNESS/CHECK/TEST_SUMMARY (-Iseed)     */

TEST_HARNESS();

/* ===========================================================================
 * Shared scaffolding.
 * ===========================================================================*/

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
 * THE MOCK BINDING -- and the use-after-return tooth.
 *
 * Each entry's formatted name is copied into ONE shared scratch buffer, handed
 * to the callback, and then -- the instant the callback returns -- OVERWRITTEN
 * with 'Z'. That is a faithful, hostile model of the real
 * fat12_dirent_cb contract ("valid only for the duration of the call ... the
 * next sector read overwrites it"). Any name the module retained by POINTER
 * rather than by VALUE reads as 'ZZZZZZZZZZZZ' by the time L5 inspects it.
 * ------------------------------------------------------------------------- */
typedef struct mock_entry {
    const char *name;
    uint8_t     attr;
    uint32_t    size;
    finder_dir_id_t    cluster;
} mock_entry_t;

typedef struct mock_dir {
    finder_dir_id_t            dir_start;
    const mock_entry_t *ents;
    int                 n;
} mock_dir_t;

typedef struct mock_fs {
    const mock_dir_t *dirs;
    int               n_dirs;
    char              scratch[FINDER_DESK_NAME_MAX];
    int               fail;          /* 1 == enumerate() reports a backend error */
    int               mkdir_rc;      /* what mkdir() returns                     */
    char              mkdir_name[FINDER_DESK_NAME_MAX];
    finder_dir_id_t          mkdir_parent;
    int               mkdir_calls;
} mock_fs_t;

static int mock_enumerate(void *user, finder_dir_id_t dir_start,
                          finder_enum_cb cb, void *cb_user)
{
    mock_fs_t *m = (mock_fs_t *)user;
    const mock_dir_t *d = NULL;

    if (m->fail) return -1;
    for (int i = 0; i < m->n_dirs; i++)
        if (m->dirs[i].dir_start == dir_start) { d = &m->dirs[i]; break; }
    if (d == NULL) return 0;                 /* an empty directory              */

    for (int i = 0; i < d->n; i++) {
        finder_dirent_t e = {0};
        int rc;

        memset(m->scratch, 0, sizeof m->scratch);
        strncpy(m->scratch, d->ents[i].name, sizeof m->scratch - 1);

        e.name83        = m->scratch;
        e.attribute     = d->ents[i].attr;
        e.size          = d->ents[i].size;
        e.start_cluster = d->ents[i].cluster;
        rc = cb(&e, cb_user);

        /* THE TOOTH: the borrowed buffer dies here, exactly as the real sector
         * buffer does on the next read. */
        memset(m->scratch, 'Z', sizeof m->scratch - 1);
        m->scratch[sizeof m->scratch - 1] = '\0';

        if (rc != 0) return rc;
    }
    return 0;
}

static int mock_mkdir(void *user, const char *name83, finder_dir_id_t parent)
{
    mock_fs_t *m = (mock_fs_t *)user;
    m->mkdir_calls++;
    memset(m->mkdir_name, 0, sizeof m->mkdir_name);
    strncpy(m->mkdir_name, name83, sizeof m->mkdir_name - 1);
    m->mkdir_parent = parent;
    return m->mkdir_rc;
}

/* The view identity (finder_fs_t dir_ident, bead initech-uios): `dir` is
 * live iff the parent's listing holds a DIRECTORY `name83` -> `dir`, the same
 * rule fat12_dir_identity applies, evaluated over the hand-authored tree. */
static int mock_dir_ident(void *user, finder_dir_id_t dir, finder_dir_id_t parent,
                          const char *name83)
{
    mock_fs_t *m = (mock_fs_t *)user;
    if (dir == 0u) return (int)FINDER_WIN_OK;
    for (int i = 0; i < m->n_dirs; i++) {
        if (m->dirs[i].dir_start != parent) continue;
        for (int k = 0; k < m->dirs[i].n; k++)
            if ((m->dirs[i].ents[k].attr & 0x10u) != 0u &&
                m->dirs[i].ents[k].cluster == dir &&
                strcmp(m->dirs[i].ents[k].name, name83) == 0)
                return (int)FINDER_WIN_OK;
    }
    return (int)FINDER_WIN_ERR_STALE;
}

typedef struct scene {
    WindowMgr      wm;
    rgn_store_t    desk, sa, sb, sc;
    finder_shell_t sh;
    flair_heap_t records, icons;
    _Alignas(16) uint8_t record_bytes[65536], icon_bytes[262144];
    mock_fs_t      mock;
    finder_fs_t    fs;
} scene_t;

static void scene_init(scene_t *s, const mock_dir_t *dirs, int n_dirs)
{
    rgn_rect_t frame = mk_rect(0, 0, 480, 640);

    memset(s, 0, sizeof *s);
    store_attach(&s->desk); store_attach(&s->sa);
    store_attach(&s->sb);   store_attach(&s->sc);
    WindowMgr_init(&s->wm, frame, &s->desk.r, &s->sa.r, &s->sb.r, &s->sc.r);

    flair_heap_init(&s->records,s->record_bytes,sizeof s->record_bytes);
    flair_heap_init(&s->icons,s->icon_bytes,sizeof s->icon_bytes);
    (void)finder_shell_storage_init(&s->sh,&s->records,&s->icons);
    s->sh.wm      = &s->wm;
    s->sh.surface = NULL;
    s->sh.app     = NULL;
    finder_desk_init(&s->sh.desk, s->sh.desk_icons,
                     (uint16_t)FINDER_DESK_MAX_ICONS, frame);

    s->mock.dirs     = dirs;
    s->mock.n_dirs   = n_dirs;
    s->mock.mkdir_rc = (int)FINDER_WIN_OK;
    s->fs.enumerate  = mock_enumerate;
    s->fs.mkdir      = mock_mkdir;
    s->fs.dir_ident  = mock_dir_ident;
    s->fs.user       = &s->mock;
    finder_shell_bind_fs(&s->sh, &s->fs);
}

/* ===========================================================================
 * L1 -- THE ICON-KIND HEURISTIC  (design F1.1, hand table)
 * ===========================================================================*/
static void leg_kind(void)
{
    struct { const char *name; uint8_t attr; finder_icon_kind_t want; const char *why; }
    T[] = {
      { "APPS",       0x10u, FINDER_ICON_FOLDER, "L1 the directory bit is a FOLDER" },
      { "SETUP.EXE",  0x10u, FINDER_ICON_FOLDER, "L1 the directory bit BEATS the .EXE suffix" },
      { "SETUP.EXE",  0x20u, FINDER_ICON_APP,    "L1 a plain .EXE is an APPLICATION" },
      { "setup.exe",  0x00u, FINDER_ICON_APP,    "L1 the .EXE test is case-INsensitive" },
      { "SETUP.eXe",  0x20u, FINDER_ICON_APP,    "L1 ... in either direction, per character" },
      { "TURBO.COM",  0x20u, FINDER_ICON_APP,    "L1 installed Turbo Initech is a DOS program" },
      { "command.com",0x20u, FINDER_ICON_APP,    "L1 COM extensions are case-insensitive" },
      { "EXTRAS.COM", 0x10u, FINDER_ICON_FOLDER, "L1 directory attributes beat COM extensions" },
      { "README.TXT", 0x20u, FINDER_ICON_FILE,   "L1 a plain file is a DOCUMENT" },
      { "DESKTOP.DB", 0x02u, FINDER_ICON_FILE,   "L1 a HIDDEN file is still a document (F1.1 rules out only the volume label)" },
      { "EXE",        0x20u, FINDER_ICON_FILE,   "L1 a bare \"EXE\" name is NOT an app (no dot)" },
      { ".EXE",       0x20u, FINDER_ICON_APP,    "L1 a dot-EXE with an empty base still ends .EXE" },
      { "A.EXEC",     0x20u, FINDER_ICON_FILE,   "L1 \".EXEC\" does not end in \".EXE\"" },
      { "",           0x20u, FINDER_ICON_FILE,   "L1 an empty name is a document, never a crash" },
    };

    for (unsigned i = 0; i < sizeof T / sizeof T[0]; i++)
        CHECK(finder_win_kind_of(T[i].name, T[i].attr) == T[i].want, T[i].why);
}

/* ===========================================================================
 * L2 -- THE VOLUME-LABEL SKIP  (design F1.1)
 * ===========================================================================*/
static void leg_skip(void)
{
    CHECK(finder_win_skip_entry(0x08u) == 1,
          "L2 a VOLUME-LABEL entry is skipped BY THE FINDER (the FAT layer "
          "deliberately passes it through)");
    CHECK(finder_win_skip_entry(0x10u) == 0, "L2 a directory is kept");
    CHECK(finder_win_skip_entry(0x20u) == 0, "L2 a plain file is kept");
    CHECK(finder_win_skip_entry(0x02u) == 0,
          "L2 a HIDDEN entry is KEPT this slice (the stated F1.1 scope note)");
}

/* ===========================================================================
 * L3 -- THE INVISIBLE GRID  (native 128px columns; inset 48,4)
 * ---------------------------------------------------------------------------
 * HAND-AUTHORED content rect (100,50)..(400,250):
 *   width 300; cols = 300 / 128 = 2.
 *   cell(i): x = 100 + 48 + (i % 2) * 128, y = 50 + 4 + (i / 2) * 52
 * ===========================================================================*/
static void leg_grid(void)
{
    rgn_rect_t c = mk_rect(50, 100, 250, 400);
    struct { int i; int16_t x, y; } W[] = {
        { 0, 148,  54 }, { 1, 276,  54 }, { 2, 148, 106 }, { 3, 276, 106 },
        { 4, 148, 158 }, { 7, 276, 210 }, { 8, 148, 262 }, { 11, 276, 314 },
    };

    CHECK(finder_win_grid_cols(c) == 2,
          "L3 a 300-px content rect fits two native 128-pixel columns");
    CHECK(finder_win_grid_cols(mk_rect(0, 0, 100, 60)) == 1,
          "L3 a rect too narrow for one pitch still reports ONE column "
          "(never zero -- a zero would divide by zero in the row-major map)");
    CHECK(finder_win_grid_cols(mk_rect(0, 0, 100, 128)) == 1,
          "L3 exactly one pitch is one column");
    CHECK(finder_win_grid_cols(mk_rect(0, 0, 100, 256)) == 2,
          "L3 two pitches are two columns");

    for (unsigned k = 0; k < sizeof W / sizeof W[0]; k++) {
        int16_t x = -1, y = -1;
        finder_win_grid_origin(c, W[k].i, &x, &y);
        CHECK(x == W[k].x && y == W[k].y,
              "L3 the row-major cell origin matches the hand-computed grid");
    }

    /* Operator 2026-11-13: reclaim 20 menu rows, keeping the 20px gap below
     * the sole bar. Defaults start at row 40 and cascade by (20,20). */
    for (int slot = 0; slot < 8; slot++) {
        rgn_rect_t f = finder_win_default_frame(slot);
        CHECK(f.left == (int16_t)(20 + slot * 20) &&
              f.top  == (int16_t)(40 + slot * 20),
              "L3 the default frame cascades 20 px per slot");
        CHECK((f.right - f.left) == 360 && (f.bottom - f.top) == 220,
              "L3 every default frame is the same 360x220 size");
    }
}

/* ===========================================================================
 * L4 -- THE NEW-FOLDER NAME LADDER  (the LOCKED convention, header Sec 4)
 * ===========================================================================*/
static void ladder_case(const char *const *names, int n,
                        const char *want, const char *why)
{
    char table[128][FINDER_DESK_NAME_MAX];
    char out[FINDER_DESK_NAME_MAX];
    finder_win_status_t st;

    memset(table, 0, sizeof table);
    for (int i = 0; i < n; i++) {
        strncpy(table[i], names[i], FINDER_DESK_NAME_MAX - 1);
        table[i][FINDER_DESK_NAME_MAX - 1] = '\0';
    }
    memset(out, 0, sizeof out);
    st = finder_win_next_folder_name(
            (const char (*)[FINDER_DESK_NAME_MAX])table, n, out);
    CHECK(st == FINDER_WIN_OK && strcmp(out, want) == 0, why);
}

static void leg_ladder(void)
{
    static const char *e0[] = { "README.TXT", "APPS" };
    static const char *e1[] = { "NEWFOLD" };
    static const char *e2[] = { "NEWFOLD", "NEWFOL02" };
    static const char *e3[] = { "NEWFOLD", "NEWFOL03" };
    static const char *e4[] = { "newfold" };
    static const char *e5[] = { "NEWFOL01", "NEWFOLDX", "NEWFOL02.TXT" };
    static const char *e6[] = { "NEWFOLD", "NEWFOL02", "NEWFOL03", "NEWFOL05" };

    ladder_case(NULL, 0, "NEWFOLD",
                "L4 an empty directory gets the un-suffixed NEWFOLD");
    ladder_case(e0, 2, "NEWFOLD",
                "L4 unrelated names do not consume a rung");
    ladder_case(e1, 1, "NEWFOL02",
                "L4 NEWFOLD taken -> the ladder starts at 02");
    ladder_case(e2, 2, "NEWFOL03",
                "L4 lowest-free-first walks up the ladder");
    ladder_case(e3, 2, "NEWFOL02",
                "L4 lowest-free-first fills a GAP before extending");
    ladder_case(e4, 1, "NEWFOL02",
                "L4 the collision test is case-insensitive (FAT 8.3 is)");
    ladder_case(e5, 3, "NEWFOLD",
                "L4 near-misses (01, a longer stem, an extension) consume NO rung");
    ladder_case(e6, 4, "NEWFOL04",
                "L4 the first free rung above a run of taken ones");

    /* Saturation FAILS LOUD (Rule 2): it never invents a 100th spelling. */
    {
        char table[100][FINDER_DESK_NAME_MAX];
        char out[FINDER_DESK_NAME_MAX];
        int n = 0;
        memset(table, 0, sizeof table);
        strcpy(table[n++], "NEWFOLD");
        for (int i = 2; i <= 99; i++) {
            table[n][0] = 'N'; table[n][1] = 'E'; table[n][2] = 'W';
            table[n][3] = 'F'; table[n][4] = 'O'; table[n][5] = 'L';
            table[n][6] = (char)('0' + i / 10);
            table[n][7] = (char)('0' + i % 10);
            table[n][8] = '\0';
            n++;
        }
        CHECK(finder_win_next_folder_name(
                  (const char (*)[FINDER_DESK_NAME_MAX])table, n, out) ==
              FINDER_WIN_ERR_NAMES,
              "L4 a saturated ladder is FINDER_WIN_ERR_NAMES, never a made-up name");
    }
}

/* ===========================================================================
 * L5 -- ENUMERATION -> ICON RECORDS  (through the hostile mock binding)
 * ===========================================================================*/

/* The hand-authored root directory. Deliberately shaped like the flagship
 * volume plus an application and a volume label. */
static const mock_entry_t ROOT_ENTS[] = {
    { "INITECH",    0x08u,   0u,  0u },   /* the VOLUME LABEL -- must be SKIPPED */
    { "README.TXT", 0x20u, 114u,  5u },
    { "APPS",       0x10u,   0u,  7u },
    { "DESKTOP.DB", 0x22u,  56u,  9u },
    { "TRASH",      0x12u,   0u, 11u },
    { "SETUP.EXE",  0x20u, 999u, 13u },
};
static const mock_entry_t APPS_ENTS[] = {
    /* A real FAT subdirectory starts with "." and ".." (bead initech-tdnl.14:
     * the mock without them let the Finder list them on the guest). */
    { ".",          0x10u,   0u,  7u },
    { "..",         0x10u,   0u,  0u },
    { "CALC.EXE",   0x20u, 200u, 21u },
    { "SUB",        0x10u,   0u, 23u },
};
static const mock_dir_t MOCK_DIRS[] = {
    { 0u,  ROOT_ENTS, (int)(sizeof ROOT_ENTS / sizeof ROOT_ENTS[0]) },
    { 7u,  APPS_ENTS, (int)(sizeof APPS_ENTS / sizeof APPS_ENTS[0]) },
};

static void leg_enumerate(void)
{
    static scene_t s;
    int slot = -1, singleton = -1;
    /* HAND-AUTHORED expected listing: the volume label dropped, the Finder's
     * own root bookkeeping (\DESKTOP.DB, \TRASH -- beads initech-tdnl.56/.73/
     * .75) dropped, everything else in on-disk order, with the kind heuristic
     * applied by hand. */
    struct { const char *name; finder_icon_kind_t kind; finder_dir_id_t cluster; } W[] = {
        { "README.TXT", FINDER_ICON_FILE,   0u },
        { "APPS",       FINDER_ICON_FOLDER, 7u },
        { "SETUP.EXE",  FINDER_ICON_APP,    0u },
    };
    finder_desk_t *v;
    rgn_rect_t content;
    int cols;

    scene_init(&s, MOCK_DIRS, (int)(sizeof MOCK_DIRS / sizeof MOCK_DIRS[0]));

    CHECK(finder_win_open(&s.sh, 0u, 0u, "", 1u, &slot, &singleton) == FINDER_WIN_OK,
          "L5 the root disk window opens");
    CHECK(slot == 0 && singleton == 0,
          "L5 the first open takes slot 0 and is NOT a singleton raise");
    CHECK(strcmp(s.sh.windows[0].rec.titleHandle, "Drive A Files") == 0,
          "L5 the ROOT window carries the frame-canonical title (design F3.3)");

    v = &s.sh.windows[0].view;
    CHECK(v->n == 3u,
          "L5 three entries survive (6 on disk: the volume label, DESKTOP.DB and TRASH dropped)");
    CHECK(s.sh.windows[0].dropped == 0u, "L5 nothing hit the icon cap");

    for (unsigned i = 0; i < sizeof W / sizeof W[0] && i < v->n; i++) {
        CHECK(strcmp(v->icons[i].name, W[i].name) == 0,
              "L5 the listed name matches the hand-authored expectation "
              "(and was COPIED, not retained -- the mock scribbles the buffer)");
        CHECK(v->icons[i].kind == (uint8_t)W[i].kind,
              "L5 the icon kind matches the hand-applied heuristic");
        CHECK(v->icons[i].dir_start == W[i].cluster,
              "L5 a FOLDER carries its own first cluster; everything else 0");
    }

    /* The freshly populated window is already CLEAN: hand-authored arithmetic
     * on the window's own content rect (which the Window Manager produced and
     * test-window/test-chrome grade -- the GRID math is what is under test). */
    content = region_get_bbox(s.sh.windows[0].rec.contRgn);
    cols = ((int)content.right - (int)content.left) / 128;
    if (cols < 1) cols = 1;
    for (int i = 0; i < (int)v->n; i++) {
        int16_t wx = (int16_t)((int)content.left + 48 + (i % cols) * 128);
        int16_t wy = (int16_t)((int)content.top  +  4 + (i / cols) * 52);
        CHECK(v->icons[i].x == wx && v->icons[i].y == wy,
              "L5 a freshly opened window is already snapped row-major");
    }

    /* A backend failure is reported, not papered over, and leaves NO window. */
    {
        static scene_t f;
        int fslot = -1;
        scene_init(&f, MOCK_DIRS, 2);
        f.mock.fail = 1;
        CHECK(finder_win_open(&f.sh, 0u, 0u, "", 1u, &fslot, NULL) ==
              FINDER_WIN_ERR_ENUM,
              "L5 an enumerate() failure is FINDER_WIN_ERR_ENUM");
        CHECK(f.sh.windows[0].open == 0u,
              "L5 ... and leaves no half-built window claiming to show a directory");
    }
}

/* ===========================================================================
 * L5b -- THE FINDER'S OWN BOOKKEEPING IS NOT AN ITEM  (beads initech-tdnl.56 /
 * .73 / .75; audit pass 3 H03 + H05). Hand-authored: the ROOT \TRASH and
 * \DESKTOP.DB are dropped from the listing whatever their slot, case or
 * attribute; the SAME names inside a subfolder (the reviewer's stranded
 * APPS\TRASH) are ordinary items; a near-miss name (TRASH.TXT, DESKTOP) is
 * an ordinary item. Mutant FINDER_WIN_MUT_SERVICE_SHOWN goes RED here.
 * ===========================================================================*/
static const mock_entry_t SVC_ROOT[] = {
    { "INITECH",    0x08u,   0u,  0u },   /* the label: skipped (F1.1)        */
    { "TRASH",      0x10u,   0u, 11u },   /* slot 1: the NEW root \TRASH      */
    { "NEWFOLD",    0x10u,   0u, 13u },
    { "TRASH.TXT",  0x20u,  10u, 15u },   /* near miss: an ordinary document  */
    { "APPS",       0x10u,   0u,  7u },
    { "desktop.db", 0x22u,  80u,  9u },   /* case-insensitive identity        */
    { "DESKTOP",    0x10u,   0u, 17u },   /* near miss: an ordinary folder    */
};
static const mock_entry_t SVC_APPS[] = {
    { ".",          0x10u,   0u,  7u },
    { "..",         0x10u,   0u,  0u },
    { "TENANTFX.EXE", 0x20u, 684u, 21u },
    { "TRASH",      0x10u,   0u, 31u },   /* STRANDED: an ordinary folder here */
    { "DESKTOP.DB", 0x20u,   8u, 33u },   /* a user's file of that name: shown */
};
static const mock_dir_t SVC_DIRS[] = {
    { 0u, SVC_ROOT, (int)(sizeof SVC_ROOT / sizeof SVC_ROOT[0]) },
    { 7u, SVC_APPS, (int)(sizeof SVC_APPS / sizeof SVC_APPS[0]) },
};

static void leg_service(void)
{
    static scene_t s;
    int slot = -1;
    static const char *const WR[] = { "NEWFOLD", "TRASH.TXT", "APPS", "DESKTOP" };
    static const char *const WA[] = { "TENANTFX.EXE", "TRASH", "DESKTOP.DB" };
    finder_desk_t *v;
    int bad = 0;

    CHECK(finder_win_is_service(0u, "TRASH") && finder_win_is_service(0u, "DESKTOP.DB") &&
          finder_win_is_service(0u, "Trash") && finder_win_is_service(0u, "desktop.db"),
          "L5b the root TRASH and DESKTOP.DB are service identities (any case)");
    CHECK(!finder_win_is_service(7u, "TRASH") && !finder_win_is_service(7u, "DESKTOP.DB") &&
          !finder_win_is_service(0u, "TRASH.TXT") && !finder_win_is_service(0u, "DESKTOP") &&
          !finder_win_is_service(0u, "TRASHX") && !finder_win_is_service(0u, "APPS") &&
          !finder_win_is_service(0u, NULL),
          "L5b the same names below the root, near misses and NULL are NOT service");

    scene_init(&s, SVC_DIRS, 2);
    CHECK(finder_win_open(&s.sh, 0u, 0u, "", 1u, &slot, NULL) == FINDER_WIN_OK && slot == 0,
          "L5b the root window opens over the damaged volume");
    v = &s.sh.windows[0].view;
    CHECK(v->n == 4u,
          "L5b the root lists 4 of 7 entries: the label, TRASH and DESKTOP.DB are hidden");
    for (int i = 0; i < 4 && i < (int)v->n; i++)
        if (strcmp(v->icons[i].name, WR[i]) != 0) bad = 1;
    CHECK(!bad, "L5b the root listing is NEWFOLD, TRASH.TXT, APPS, DESKTOP in disk order");
    /* The hidden entries take no grid cell: icon i sits in cell i. */
    CHECK(v->n >= 4u && v->icons[2].x == v->icons[0].x &&
          v->icons[3].x == v->icons[0].x + 128 && v->icons[3].y == v->icons[0].y+52,
          "L5b the shown icons are packed into cells 0..3 (no hole where TRASH was)");

    CHECK(finder_win_open(&s.sh, 0u, 7u, "APPS", 0u, &slot, NULL) == FINDER_WIN_OK && slot == 1,
          "L5b the APPS window opens");
    v = &s.sh.windows[1].view;
    bad = (v->n != 3u);
    for (int i = 0; i < 3 && i < (int)v->n; i++)
        if (strcmp(v->icons[i].name, WA[i]) != 0) bad = 1;
    CHECK(!bad, "L5b a TRASH folder and DESKTOP.DB file INSIDE APPS are ordinary visible items");
    CHECK(v->n >= 2u && v->icons[1].kind == (uint8_t)FINDER_ICON_FOLDER &&
          v->icons[1].dir_start == 31u,
          "L5b the stranded APPS\\TRASH is a FOLDER carrying its own cluster (it opens)");
}

/* ===========================================================================
 * L6 -- SPATIAL SINGLETON + THE CAPS  (design F3.3 / F1.1; mutant SPATIAL_DUP)
 * ===========================================================================*/

/* A 70-entry directory: the per-window cap is 64, so 6 must be reported. */
static mock_entry_t BIG_ENTS[70];
static mock_dir_t   BIG_DIRS[1];

static void leg_singleton(void)
{
    static scene_t s;
    int a = -1, b = -1, sa = -1, sb = -1;
    int open_count;

    scene_init(&s, MOCK_DIRS, 2);

    CHECK(finder_win_open(&s.sh, 0u, 0u, "", 1u, &a, &sa) == FINDER_WIN_OK,
          "L6 the root window opens");
    CHECK(finder_win_open(&s.sh, 0u, 7u, "APPS", 0u, &b, &sb) == FINDER_WIN_OK,
          "L6 a folder window opens");
    CHECK(a == 0 && b == 1 && sa == 0 && sb == 0,
          "L6 two DIFFERENT directories take two different slots");
    /* tdnl.14: a subdirectory lists its CONTENTS -- "." and ".." are skipped,
     * so the first icon is the first real entry. */
    CHECK(s.sh.windows[1].view.n == 2u &&
          strcmp(s.sh.windows[1].view.icons[0].name, "CALC.EXE") == 0 &&
          s.sh.windows[1].view.icons[0].kind == (uint8_t)FINDER_ICON_APP &&
          strcmp(s.sh.windows[1].view.icons[1].name, "SUB") == 0,
          "L6 a folder window skips the \".\" and \"..\" entries");

    /* THE SINGLETON PROPERTY (design F3.3): reopening brings the EXISTING
     * window forward -- same slot, singleton=1, no third slot consumed. */
    {
        int c = -1, sc = -1;
        CHECK(finder_win_open(&s.sh, 0u, 7u, "APPS", 0u, &c, &sc) == FINDER_WIN_OK,
              "L6 reopening an open folder succeeds");
        CHECK(c == 1, "L6 ... in the SAME slot");
        CHECK(sc == 1, "L6 ... and reports singleton=1 (a raise, not an open)");
    }
    open_count = 0;
    for (int i = 0; i < s.sh.window_cap; i++) if (s.sh.windows[i].open) open_count++;
    CHECK(open_count == 2,
          "L6 exactly TWO windows exist after three opens of two directories "
          "(the SPATIAL_DUP mutant makes this three)");
    CHECK(finder_win_find(&s.sh, 7u) == 1,
          "L6 the lookup keyed by dir_start finds the folder's window");
    CHECK(finder_win_find(&s.sh, 4242u) == -1,
          "L6 an unopened directory has no window");
    CHECK(finder_win_slot_of(&s.sh, &s.sh.windows[1].rec) == 1,
          "L6 a WindowRecord demuxes back to its slot");

    /* The window table is FIXED CAPACITY and fails loud when full. */
    {
        int d = -1;
        CHECK(finder_win_open(&s.sh, 0u, 21u, "SUBA", 0u, &d, NULL) == FINDER_WIN_OK,
              "L6 a third window opens");
        CHECK(finder_win_open(&s.sh, 0u, 23u, "SUBB", 0u, &d, NULL) == FINDER_WIN_OK,
              "L6 a fourth window opens");
        CHECK(finder_win_open(&s.sh, 0u, 25u, "SUBC", 0u, &d, NULL) ==
              FINDER_WIN_OK,
              "L6 the FIFTH opens within the records budget -- no "
              "silently dropped open (tdnl.63)");
    }

    /* The per-window icon cap: 70 entries -> 64 kept, 6 reported. */
    {
        static scene_t big;
        static char names[70][FINDER_DESK_NAME_MAX];
        int slot = -1;

        for (int i = 0; i < 70; i++) {
            snprintf(names[i], sizeof names[i], "F%02d.TXT", i);
            BIG_ENTS[i].name    = names[i];
            BIG_ENTS[i].attr    = 0x20u;
            BIG_ENTS[i].size    = 1u;
            BIG_ENTS[i].cluster = (uint16_t)(100 + i);
        }
        BIG_DIRS[0].dir_start = 0u;
        BIG_DIRS[0].ents      = BIG_ENTS;
        BIG_DIRS[0].n         = 70;

        scene_init(&big, BIG_DIRS, 1);
        CHECK(finder_win_open(&big.sh, 0u, 0u, "", 1u, &slot, NULL) == FINDER_WIN_OK,
              "L6 a 70-entry directory still opens");
        CHECK(big.sh.windows[0].view.n == 70u,
              "L6 the window keeps all 70 icons");
        CHECK(big.sh.windows[0].dropped == 0u,
              "L6 ... and drops no entries");
        CHECK(strcmp(big.sh.windows[0].view.icons[0].name, "F00.TXT") == 0 &&
              strcmp(big.sh.windows[0].view.icons[63].name, "F63.TXT") == 0,
              "L6 the kept 64 are the FIRST 64 in on-disk order");
    }
}

/* ===========================================================================
 * L7 -- CLEAN UP  (design F3.3 row-major; mutant CLEANUP_UNSORTED)
 * ===========================================================================*/
static void leg_cleanup(void)
{
    static scene_t s;
    int slot = -1;
    finder_desk_t *v;
    rgn_rect_t content;
    int cols;
    int moved;

    scene_init(&s, MOCK_DIRS, 2);
    CHECK(finder_win_open(&s.sh, 0u, 0u, "", 1u, &slot, NULL) == FINDER_WIN_OK,
          "L7 the root window opens");
    v = &s.sh.windows[0].view;

    CHECK(finder_win_cleanup(&s.sh, 0) == 0,
          "L7 Clean Up on an ALREADY clean window moves nothing");

    /* Scatter every icon to a hand-picked non-grid position. */
    for (int i = 0; i < (int)v->n; i++) {
        v->icons[i].x = (int16_t)(200 + i);
        v->icons[i].y = (int16_t)(150 + 2 * i);
    }
    moved = finder_win_cleanup(&s.sh, 0);
    CHECK(moved == (int)v->n, "L7 every scattered icon reports as MOVED");

    content = region_get_bbox(s.sh.windows[0].rec.contRgn);
    cols = ((int)content.right - (int)content.left) / 128;
    if (cols < 1) cols = 1;
    for (int i = 0; i < (int)v->n; i++) {
        int16_t wx = (int16_t)((int)content.left + 48 + (i % cols) * 128);
        int16_t wy = (int16_t)((int)content.top  +  4 + (i / cols) * 52);
        CHECK(v->icons[i].x == wx && v->icons[i].y == wy,
              "L7 Clean Up snaps ROW-MAJOR in record order (the "
              "CLEANUP_UNSORTED mutant mirrors this)");
    }

    /* Selected-items-first is explicitly NOT period (design F3.3): selecting a
     * later icon must not change where anything lands. */
    {
        int16_t was_x = v->icons[0].x, was_y = v->icons[0].y;
        finder_desk_select_only(v, 3);
        for (int i = 0; i < (int)v->n; i++) { v->icons[i].x = 300; v->icons[i].y = 300; }
        (void)finder_win_cleanup(&s.sh, 0);
        CHECK(v->icons[0].x == was_x && v->icons[0].y == was_y,
              "L7 a selection does NOT reorder the snap (plain row-major)");
    }
}

/* ===========================================================================
 * L8 -- THE kind=4 CODEC  (design F1.3; HAND-AUTHORED bytes, Law 2 / HER-02)
 * ---------------------------------------------------------------------------
 * 8-byte header + THREE 24-byte records = 80 bytes:
 *   header : 'I','D','B','1'  ver=1 (LE)  n=3 (LE)
 *   rec 0  : kind 1 (volume-pos), dir_start 0, "INITECH", x=584 (0x0248),
 *            y=48 (0x0030), view_bits 0, pad 0
 *   rec 1  : kind 2 (trash-pos),  dir_start 0, "Trash",   x=584, y=404 (0x0194)
 *   rec 2  : kind 4 (folder-view),dir_start 7 (0x0007), "APPS", x=100 (0x0064),
 *            y=80 (0x0050), view_bits 0, pad 0
 * ===========================================================================*/
static const uint8_t DB_GOLDEN[80] = {
    /* header */
    'I','D','B','1', 0x01,0x00, 0x03,0x00,
    /* rec 0 -- volume-pos "INITECH" @ (584,48) */
    0x01, 0x00, 0x00,0x00,
    'I','N','I','T','E','C','H', 0x00,0x00,0x00,0x00,0x00,0x00,
    0x48,0x02, 0x30,0x00, 0x00,0x00, 0x00,
    /* rec 1 -- trash-pos "Trash" @ (584,404) */
    0x02, 0x00, 0x00,0x00,
    'T','r','a','s','h', 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x48,0x02, 0x94,0x01, 0x00,0x00, 0x00,
    /* rec 2 -- folder-view for cluster 7 ("APPS") @ (100,80) */
    0x04, 0x00, 0x07,0x00,
    'A','P','P','S', 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x64,0x00, 0x50,0x00, 0x00,0x00, 0x00
};

static void leg_db(void)
{
    finder_desk_t fd;
    finder_desk_icon_t icons[FINDER_DESK_MAX_ICONS];
    finder_view_rec_t views[2];
    finder_view_rec_t got;
    uint8_t buf[FINDER_DB_MAX_BYTES];
    uint32_t n;
    static scene_t s;

    memset(icons, 0, sizeof icons);
    finder_desk_init(&fd, icons, (uint16_t)FINDER_DESK_MAX_ICONS,
                     mk_rect(40, 0, 480, 640));
    (void)finder_desk_add(&fd, FINDER_ICON_VOLUME, "INITECH", 584, 48, 1u);
    (void)finder_desk_add(&fd, FINDER_ICON_TRASH,  "Trash",   584, 404, 0u);

    memset(views, 0, sizeof views);
    views[0].dir_start = 7u;
    strcpy(views[0].name83, "APPS");
    views[0].x = 100u; views[0].y = 80u; views[0].view_bits = 0u;

    memset(buf, 0xAA, sizeof buf);
    n = finder_desk_db_encode_all(&fd, views, 1u, buf, (uint32_t)sizeof buf);
    CHECK(n == 80u, "L8 encode_all writes 8 + 3*24 = 80 bytes");
    CHECK(memcmp(buf, DB_GOLDEN, sizeof DB_GOLDEN) == 0,
          "L8 the encoded image is BYTE-IDENTICAL to the hand-authored golden");

    /* With NO view records the output must still be the R3.2 shape, so the
     * locked 56-byte on-disk assertion of the emu gate is untouched. */
    memset(buf, 0, sizeof buf);
    n = finder_desk_db_encode_all(&fd, NULL, 0u, buf, (uint32_t)sizeof buf);
    CHECK(n == 56u, "L8 with no view records the image is the R3.2 56 bytes");
    CHECK(buf[6] == 0x02 && buf[7] == 0x00,
          "L8 ... and its record count is 2, exactly as before");
    CHECK(memcmp(buf + 8, DB_GOLDEN + 8, 48) == 0,
          "L8 ... with the two desktop records byte-identical");

    CHECK(finder_desk_db_encode_all(&fd, views, 1u, buf, 79u) == 0u,
          "L8 encode_all refuses a too-small buffer (never overflows, Rule 2)");

    /* The keyed lookup. */
    memset(&got, 0xAA, sizeof got);
    CHECK(finder_desk_db_find_view(DB_GOLDEN, sizeof DB_GOLDEN, 7u, &got) == 1,
          "L8 the kind=4 record for cluster 7 is found");
    CHECK(got.x == 100u && got.y == 80u && got.view_bits == 0u &&
          strcmp(got.name83, "APPS") == 0,
          "L8 ... and decodes to the hand-authored fields");
    CHECK(finder_desk_db_find_view(DB_GOLDEN, sizeof DB_GOLDEN, 9u, &got) == 0,
          "L8 an absent key is 0 (absent), not an error");
    {
        uint8_t bad[80];
        memcpy(bad, DB_GOLDEN, sizeof bad);
        bad[0] = 'X';
        CHECK(finder_desk_db_find_view(bad, sizeof bad, 7u, &got) ==
              (int)FINDER_DB_ERR_MAGIC,
              "L8 a corrupt image reports the validation status, not a hit");
    }
    CHECK(finder_desk_db_validate(DB_GOLDEN, sizeof DB_GOLDEN) == FINDER_DB_OK,
          "L8 a 3-record image validates (the capacity extension is live)");

    /* The shell's in-memory view set, loaded from those same bytes. */
    scene_init(&s, MOCK_DIRS, 2);
    CHECK(finder_shell_load_views(&s.sh, DB_GOLDEN, sizeof DB_GOLDEN) == 1u,
          "L8 the shell takes exactly ONE kind=4 record from the image");
    CHECK(s.sh.n_views == 1u, "L8 ... and holds one view record");
    CHECK(finder_shell_find_view(&s.sh, 7u) != NULL &&
          finder_shell_find_view(&s.sh, 7u)->x == 100u,
          "L8 ... keyed by dir_start, with the decoded origin");
    CHECK(finder_shell_find_view(&s.sh, 0u) == NULL,
          "L8 the desktop records did NOT become view records");
    {
        uint8_t bad[80];
        memcpy(bad, DB_GOLDEN, sizeof bad);
        bad[4] = 0x02;   /* a future version */
        CHECK(finder_shell_load_views(&s.sh, bad, sizeof bad) == 0u,
              "L8 a corrupt image contributes NO view records (regenerate-default)");
        CHECK(s.sh.n_views == 0u, "L8 ... and clears the set");
    }
}

/* ===========================================================================
 * L9 -- VIEW PERSISTENCE ACROSS CLOSE + REOPEN  (design F3.3)
 * ===========================================================================*/
static void leg_persist(void)
{
    static scene_t s;
    int slot = -1;
    rgn_rect_t f0, f1, f2;

    scene_init(&s, MOCK_DIRS, 2);
    CHECK(finder_win_open(&s.sh, 0u, 7u, "APPS", 0u, &slot, NULL) == FINDER_WIN_OK,
          "L9 a folder window opens");
    f0 = WindowFrameRect(&s.sh.windows[slot].rec);
    CHECK(f0.left == 20 && f0.top == 40,
          "L9 with no saved record it opens at the slot-0 cascade default");

    MoveWindow(&s.wm, &s.sh.windows[slot].rec, 150, 200);
    f1 = WindowFrameRect(&s.sh.windows[slot].rec);
    CHECK(f1.left == 150 && f1.top == 200, "L9 the window really moved");

    CHECK(finder_win_close(&s.sh, slot) == FINDER_WIN_OK, "L9 the window closes");
    CHECK(s.sh.windows[slot].open == 0u, "L9 ... and its slot is free");
    CHECK(s.sh.n_views == 1u, "L9 closing SAVED a view record");
    CHECK(finder_shell_find_view(&s.sh, 7u) != NULL &&
          finder_shell_find_view(&s.sh, 7u)->x == 150u &&
          finder_shell_find_view(&s.sh, 7u)->y == 200u,
          "L9 ... carrying the moved frame origin, keyed by dir_start");
    CHECK(strcmp(finder_shell_find_view(&s.sh, 7u)->name83, "APPS") == 0,
          "L9 ... and the folder's 8.3 name");

    slot = -1;
    CHECK(finder_win_open(&s.sh, 0u, 7u, "APPS", 0u, &slot, NULL) == FINDER_WIN_OK,
          "L9 the folder reopens");
    f2 = WindowFrameRect(&s.sh.windows[slot].rec);
    CHECK(f2.left == 150 && f2.top == 200,
          "L9 ... at the SAVED origin, not the cascade default");
    CHECK((f2.right - f2.left) == (f0.right - f0.left) &&
          (f2.bottom - f2.top) == (f0.bottom - f0.top),
          "L9 ... at the DEFAULT size (the locked 24-byte record has no size "
          "field -- the stated deviation, finder_desktop.h Sec 9)");

    /* An idempotent save reports NO change, so the caller never rewrites the
     * DESKTOP.DB for nothing. */
    CHECK(finder_shell_note_view(&s.sh, 7u, "APPS", 150u, 200u, 0u) == 0,
          "L9 re-noting an identical record reports no change");
    CHECK(finder_shell_note_view(&s.sh, 7u, "APPS", 151u, 200u, 0u) == 1,
          "L9 a different origin DOES report a change");
}

/* ===========================================================================
 * L10 -- NEW FOLDER through the binding  (the ladder + the error mapping)
 * ===========================================================================*/
static void leg_new_folder(void)
{
    static scene_t s;
    int slot = -1;
    char name[FINDER_DESK_NAME_MAX];
    finder_dir_id_t parent = 0xFFFFu;

    scene_init(&s, MOCK_DIRS, 2);
    CHECK(finder_win_open(&s.sh, 0u, 7u, "APPS", 0u, &slot, NULL) == FINDER_WIN_OK,
          "L10 a folder window opens");

    memset(name, 0, sizeof name);
    CHECK(finder_win_new_folder(&s.sh, slot, name, &parent) == FINDER_WIN_OK,
          "L10 New Folder succeeds");
    CHECK(strcmp(name, "NEWFOLD") == 0,
          "L10 ... with the LOCKED un-suffixed first ladder name");
    CHECK(parent == 7u, "L10 ... created in the WINDOW'S directory");
    CHECK(s.mock.mkdir_calls == 1 && strcmp(s.mock.mkdir_name, "NEWFOLD") == 0 &&
          s.mock.mkdir_parent == 7u,
          "L10 ... via exactly ONE mkdir on the binding, with that name+parent");

    /* A full parent maps to the DIR_FULL status the caller reports loudly. */
    s.mock.mkdir_rc = (int)FINDER_WIN_ERR_DIRFULL;
    CHECK(finder_win_new_folder(&s.sh, slot, name, &parent) ==
          FINDER_WIN_ERR_DIRFULL,
          "L10 a full parent directory surfaces as FINDER_WIN_ERR_DIRFULL");
    s.mock.mkdir_rc = (int)FINDER_WIN_ERR_MKDIR;
    CHECK(finder_win_new_folder(&s.sh, slot, name, &parent) ==
          FINDER_WIN_ERR_MKDIR,
          "L10 any other backend refusal surfaces as FINDER_WIN_ERR_MKDIR");

    /* No binding at all is a refusal, never a pretend-success. */
    {
        static scene_t nb;
        scene_init(&nb, MOCK_DIRS, 2);
        nb.sh.have_fs = 0u;
        CHECK(finder_win_new_folder(&nb.sh, 0, name, &parent) ==
              FINDER_WIN_ERR_NULL,
              "L10 with no FAT binding every disk verb refuses (Rule 2)");
    }
}

/* ===========================================================================
 * L11 -- THE COMMAND SPINE, END TO END  (design F4.4; the exec hook + the
 *        keyboard lookup that the live Ctrl chord rides)
 * ---------------------------------------------------------------------------
 * The live path is: kmain decodes the modifier -> MenuKey over the real Finder
 * bar (bead initech-tdnl.12; it was finder_cmd_key_lookup in tdnl.10) ->
 * finder_dispatch(ctx, result, "key") -> the shell's exec hook -> a
 * finder_cmd_outcome_t that kmain reads back and reports.
 *
 * EVERYTHING FROM THE RESULT WORD ONWARD IS GRADED HERE. The chord->row map
 * moved to harness/proptest/test_finder_menu.c leg D when the bar landed, and
 * the modifier decode lives in kmain (not host-buildable) -- but it IS driven
 * end to end from the emulator now: harness/emu/qemu.c gained QMP send-key
 * CHORD tokens (spec/flair_disk_windows_traces.mk), so the Ctrl-N leg of
 * test-flair-disk-windows exercises the real PS/2 path.
 * ===========================================================================*/
static void leg_cmd_spine(void)
{
    static scene_t s;
    FinderCtx ctx;
    const finder_cmd_t *c;
    const finder_cmd_outcome_t *o;
    int slot = -1;

    /* The row Cmd-N resolves to. THE CHORD->ROW MAP ITSELF MOVED (bead
     * initech-tdnl.12): kmain no longer scans this table for a command key, it
     * runs menu.h's MenuKey over the real Finder bar, which additionally
     * honours the live enable bytes and the divider rule. That map is graded by
     * harness/proptest/test_finder_menu.c leg D -- strictly stronger than the
     * table scan it replaced. What THIS leg still owns is everything after the
     * lookup: the result word, the shell hook, the outcome. So the row is
     * addressed the way the MOUSE path addresses it, by (menu,item) from F4.2 --
     * File menu 512, item 1 == New Folder. */
    c = finder_cmd_lookup(512, 1);
    CHECK(c != NULL && c->id == FCMD_NEW_FOLDER, "L11 File>New Folder is 512/1");
    CHECK(finder_cmd_lookup(512, 3) != NULL &&
          finder_cmd_lookup(512, 3)->id == FCMD_CLOSE_WINDOW,
          "L11 File>Close Window is 512/4");
    CHECK(finder_cmd_lookup(512, 2)->id == FCMD_OPEN, "L11 File>Open is 512/2");
    CHECK(finder_cmd_lookup(512, 99) == NULL,
          "L11 an inert V1 row (Print) has NO command row -- dispatch says so");
    CHECK(finder_cmd_lookup(512, 0) == NULL,
          "L11 item 0 is not an IM item number (items are 1-based)");
    CHECK(finder_cmd_result(c) ==
          (((uint32_t)(uint16_t)c->menu_id << 16) | c->item_1based),
          "L11 the row packs back into the IM result word");
    CHECK(finder_cmd_lookup(c->menu_id, c->item_1based) == c,
          "L11 ... which the mouse path's lookup resolves to the SAME row");
    CHECK(finder_cmd_result(NULL) == 0u,
          "L11 a NULL row packs to 0 -- IM's \"nothing chosen\", ignored by dispatch");

    /* The hook: dispatch really reaches the shell and really creates a folder. */
    scene_init(&s, MOCK_DIRS, 2);
    memset(&ctx, 0, sizeof ctx);
    finder_shell_bind_ctx(&s.sh, &ctx);
    CHECK(ctx.exec != NULL && ctx.shell == (void *)&s.sh,
          "L11 binding the context installs the shell as the execution hook");

    CHECK(finder_win_open(&s.sh, 0u, 7u, "APPS", 0u, &slot, NULL) == FINDER_WIN_OK,
          "L11 a folder window opens");
    finder_shell_sync_ctx(&s.sh);
    CHECK(ctx.front_is_diskwin == 1u,
          "L11 ... and the Close Window predicate now reads TRUE");

    CHECK(finder_shell_take_outcome(&s.sh) == NULL,
          "L11 no command has run yet, so there is no outcome to report");

    finder_dispatch(&ctx, finder_cmd_result(c), "key");
    o = finder_shell_take_outcome(&s.sh);
    CHECK(o != NULL, "L11 dispatching Cmd-N produced an outcome");
    CHECK(o->id == FCMD_NEW_FOLDER && o->status == FINDER_WIN_OK,
          "L11 ... reporting a successful New Folder");
    CHECK(strcmp(o->name83, "NEWFOLD") == 0 && o->parent == 7u,
          "L11 ... with the ladder name and the front window's directory");
    CHECK(s.mock.mkdir_calls == 1,
          "L11 ... via exactly one mkdir on the binding");
    CHECK(finder_shell_take_outcome(&s.sh) == NULL,
          "L11 taking the outcome CLEARS it (a command is never reported twice)");

    /* Clean Up rides the same spine. */
    {
        finder_desk_t *v = &s.sh.windows[slot].view;
        for (int i = 0; i < (int)v->n; i++) { v->icons[i].x = 500; v->icons[i].y = 400; }
        finder_dispatch(&ctx, ((uint32_t)515u << 16) | 1u, "mouse");  /* Special > Clean Up */
        o = finder_shell_take_outcome(&s.sh);
        CHECK(o != NULL && o->id == FCMD_CLEANUP && o->status == FINDER_WIN_OK,
              "L11 the MOUSE path reaches the same hook (Special > Clean Up)");
        CHECK(o->moved > 0, "L11 ... and really snapped the scattered icons");
    }

    /* A DISABLED command never reaches the hook: Close Window with no disk
     * window front is refused by the predicate inside finder_dispatch. */
    {
        static scene_t d;
        FinderCtx dctx;
        memset(&dctx, 0, sizeof dctx);
        scene_init(&d, MOCK_DIRS, 2);
        finder_shell_bind_ctx(&d.sh, &dctx);
        finder_shell_sync_ctx(&d.sh);
        CHECK(dctx.front_is_diskwin == 0u, "L11 with no window front the predicate is FALSE");
        finder_dispatch(&dctx, finder_cmd_result(finder_cmd_lookup(512, 3)), "key");
        CHECK(finder_shell_take_outcome(&d.sh) == NULL,
              "L11 a predicate-disabled command never reaches the shell hook");
    }
}

/* ===========================================================================
 * L12 -- EMPTY TRASH RETIRES EVERY VIEW OF A REMOVED FOLDER; A STALE VIEW
 *        AUTHORISES NO WRITE  (bead initech-uios, audit L002)
 * ---------------------------------------------------------------------------
 * Ref: finder_windows.h Sec 10d + Sec 12; REPORT.md L002 (a window kept a
 * purged folder's cluster; New Folder wrote an orphan into it);
 * Apple_Macintosh_System_Software_Users_Guide_V6.0.pdf printed p. 112 (PDF
 * p. 132): "When you discard a folder, the folder and all its contents
 * disappear" and nothing can be recovered once the Trash is emptied; p. 112
 * also: individually locked documents cannot be thrown away (the partial
 * purge, WL-0100). docs/research/fat12-ground-truth.md Sec 3: a freed cluster
 * is free (0x000) and is handed out again -- the mock allocates LOWEST FREE,
 * the fat12_find_free rule, so reuse is deterministic and hand-predictable.
 *
 * THE PURGE VOLUME (hand-authored; a MUTABLE mock with real allocation):
 *   root(0): TRASH<2>
 *   TRASH<2>: A<3>
 *   A<3>: CHILD<4>, KEEP.TXT[6]      CHILD<4>: GRAND<5>     GRAND<5>: NOTE.TXT[7]
 * ===========================================================================*/
enum { PV_DIRS = 8, PV_ENTS = 8, PV_CLUSTERS = 32 };
typedef struct pv_ent { char name[14]; uint8_t attr; finder_dir_id_t cl; } pv_ent_t;
typedef struct pv_dir { int used; finder_dir_id_t cl; int n; pv_ent_t e[PV_ENTS]; } pv_dir_t;
typedef struct pv {
    pv_dir_t d[PV_DIRS];
    uint8_t  busy[PV_CLUSTERS];       /* 1 == allocated                       */
    char     scratch[FINDER_DESK_NAME_MAX];
    int      mkdir_calls;
} pv_t;

static pv_dir_t *pv_dir(pv_t *m, finder_dir_id_t cl)
{
    for (int i = 0; i < PV_DIRS; i++)
        if (m->d[i].used && m->d[i].cl == cl) return &m->d[i];
    return NULL;
}
static int pv_find(const pv_dir_t *d, const char *n)
{
    for (int i = 0; i < d->n; i++) if (strcmp(d->e[i].name, n) == 0) return i;
    return -1;
}
static void pv_add(pv_t *m, finder_dir_id_t dir, const char *n, uint8_t attr, finder_dir_id_t cl)
{
    pv_dir_t *d = pv_dir(m, dir);
    memset(&d->e[d->n], 0, sizeof d->e[d->n]);
    strncpy(d->e[d->n].name, n, 13);
    d->e[d->n].attr = attr; d->e[d->n].cl = cl; d->n++;
    if (cl != 0u) m->busy[cl] = 1u;
    if ((attr & 0x10u) != 0u) {
        for (int i = 0; i < PV_DIRS; i++)
            if (!m->d[i].used) {
                memset(&m->d[i], 0, sizeof m->d[i]);
                m->d[i].used = 1; m->d[i].cl = cl;
                break;
            }
    }
}
static void pv_del(pv_t *m, pv_dir_t *d, int i)
{
    finder_dir_id_t cl = d->e[i].cl;
    pv_dir_t *sub = ((d->e[i].attr & 0x10u) != 0u) ? pv_dir(m, cl) : NULL;
    if (sub != NULL) sub->used = 0;
    if (cl != 0u) m->busy[cl] = 0u;               /* FREED (0x000)         */
    for (int k = i; k + 1 < d->n; k++) d->e[k] = d->e[k + 1];
    d->n--;
}
static int pv_enum(void *u, finder_dir_id_t cl, finder_enum_cb cb, void *cu)
{
    pv_t *m = (pv_t *)u;
    pv_dir_t *d = pv_dir(m, cl);
    if (d == NULL) return 0;          /* a freed cluster lists nothing       */
    for (int i = 0; i < d->n; i++) {
        finder_dirent_t e = {0}; int rc;
        memset(m->scratch, 0, sizeof m->scratch);
        strncpy(m->scratch, d->e[i].name, sizeof m->scratch - 1);
        e.name83 = m->scratch; e.attribute = d->e[i].attr; e.size = 100u;
        e.start_cluster = d->e[i].cl;
        rc = cb(&e, cu);
        memset(m->scratch, 'Z', sizeof m->scratch - 1);
        if (rc != 0) return rc;
    }
    return 0;
}
/* mkdir allocates the LOWEST FREE cluster (fat12_find_free); a parent that is
 * not a live directory is the FAT layer's FAT12_ERR_STALE_DIR -> ERR_MKDIR. */
static int pv_mkdir(void *u, const char *n, finder_dir_id_t parent)
{
    pv_t *m = (pv_t *)u;
    pv_dir_t *p = pv_dir(m, parent);
    m->mkdir_calls++;
    if (p == NULL || pv_find(p, n) >= 0) return (int)FINDER_WIN_ERR_MKDIR;
    for (uint16_t c = 2u; c < PV_CLUSTERS; c++)
        if (!m->busy[c]) { pv_add(m, parent, n, 0x10u, c); return 0; }
    return (int)FINDER_WIN_ERR_MKDIR;
}
static int pv_unlink(void *u, const char *n, finder_dir_id_t dir)
{
    pv_t *m = (pv_t *)u;
    pv_dir_t *d = pv_dir(m, dir);
    int i;
    if (d == NULL || (i = pv_find(d, n)) < 0) return (int)FINDER_WIN_ERR_MOVE;
    pv_del(m, d, i);
    return 0;
}
static int pv_rmdir(void *u, const char *n, finder_dir_id_t dir)
{
    pv_t *m = (pv_t *)u;
    pv_dir_t *d = pv_dir(m, dir), *sub;
    int i;
    if (d == NULL || (i = pv_find(d, n)) < 0) return (int)FINDER_WIN_ERR_MOVE;
    sub = pv_dir(m, d->e[i].cl);
    if (sub != NULL && sub->n != 0) return (int)FINDER_WIN_ERR_NOTEMPTY;
    pv_del(m, d, i);
    return 0;
}
static int pv_trash_dir(void *u, unsigned drive) { (void)drive; (void)u; return 2; }
static int pv_ident(void *u, finder_dir_id_t cl, finder_dir_id_t parent, const char *n)
{
    pv_t *m = (pv_t *)u;
    pv_dir_t *p = pv_dir(m, parent);
    int i;
    if (cl == 0u) return (int)FINDER_WIN_OK;
    if (p == NULL || (i = pv_find(p, n)) < 0) return (int)FINDER_WIN_ERR_STALE;
    return ((p->e[i].attr & 0x10u) != 0u && p->e[i].cl == cl)
         ? (int)FINDER_WIN_OK : (int)FINDER_WIN_ERR_STALE;
}

typedef struct pscene {
    WindowMgr      wm;
    rgn_store_t    desk, sa, sb, sc;
    finder_shell_t sh;
    flair_heap_t records, icons;
    _Alignas(16) uint8_t record_bytes[65536], icon_bytes[262144];
    pv_t           pv;
    finder_fs_t    fs;
    FinderCtx      ctx;
} pscene_t;

static void pscene_init(pscene_t *s, int locked_variant)
{
    rgn_rect_t frame = mk_rect(0, 0, 480, 640);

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

    s->pv.d[0].used = 1; s->pv.d[0].cl = 0u;              /* the root          */
    pv_add(&s->pv, 0u, "TRASH", 0x10u, 2u);
    pv_add(&s->pv, 2u, "A", 0x10u, 3u);
    if (!locked_variant) {
        pv_add(&s->pv, 3u, "CHILD", 0x10u, 4u);
        pv_add(&s->pv, 3u, "KEEP.TXT", 0x20u, 6u);
        pv_add(&s->pv, 4u, "GRAND", 0x10u, 5u);
        pv_add(&s->pv, 5u, "NOTE.TXT", 0x20u, 7u);
    } else {
        /* A<3>: LOCKED.TXT (read-only), SUB<4>: X.TXT */
        pv_add(&s->pv, 3u, "LOCKED.TXT", 0x21u, 6u);
        pv_add(&s->pv, 3u, "SUB", 0x10u, 4u);
        pv_add(&s->pv, 4u, "X.TXT", 0x20u, 7u);
    }
    s->fs.enumerate = pv_enum;
    s->fs.mkdir     = pv_mkdir;
    s->fs.unlink    = pv_unlink;
    s->fs.rmdir     = pv_rmdir;
    s->fs.trash_dir = pv_trash_dir;
    s->fs.dir_ident = pv_ident;
    s->fs.user      = &s->pv;
    finder_shell_bind_fs(&s->sh, &s->fs);
    finder_shell_bind_ctx(&s->sh, &s->ctx);
}

/* How many windows the Window Manager itself still lists. */
static int wm_count(const WindowMgr *wm)
{
    int n = 0;
    for (WindowPtr w = wm->front; w != NULL; w = w->nextWindow) n++;
    return n;
}

static void leg_purge_views(void)
{
    static pscene_t s;
    int t = -1, a = -1, c = -1, g = -1, single = -1, nf = -1;
    uint16_t purged = 0u, refused = 0u;
    uint8_t dirty = 0u;
    char name[FINDER_DESK_NAME_MAX];
    finder_dir_id_t parent = 0u;
    finder_win_status_t st;

    /* ---- A: the nested views all close ---------------------------------- */
    pscene_init(&s, 0);
    CHECK(finder_win_open_trash(&s.sh, &t, NULL) == FINDER_WIN_OK && t == 0,
          "L12 the Trash window opens in slot 0");
    CHECK(finder_win_open(&s.sh, 2u, 3u, "A", 0u, &a, NULL) == FINDER_WIN_OK && a == 1,
          "L12 the PARENT folder A (in the Trash) opens in slot 1");
    CHECK(finder_win_open(&s.sh, 3u, 4u, "CHILD", 0u, &c, NULL) == FINDER_WIN_OK && c == 2,
          "L12 the CHILD folder opens in slot 2");
    CHECK(finder_win_open(&s.sh, 4u, 5u, "GRAND", 0u, &g, NULL) == FINDER_WIN_OK && g == 3,
          "L12 the GRANDCHILD folder opens in slot 3");
    CHECK(wm_count(&s.wm) == 4, "L12 the Window Manager lists the four windows");
    /* A selection inside the doomed front window, and remembered views keyed
     * by the doomed clusters. */
    s.sh.windows[3].view.icons[0].selected = 1u;
    finder_shell_sync_ctx(&s.sh);
    CHECK(s.ctx.front_is_diskwin == 1u && s.ctx.selection_count == 1u,
          "L12 the context sees GRAND front with NOTE.TXT selected");
    (void)finder_shell_note_view(&s.sh, 3u, "A", 300u, 200u, 0u);
    (void)finder_shell_note_view(&s.sh, 4u, "CHILD", 310u, 210u, 0u);

    st = finder_shell_empty_trash(&s.sh, &purged, &refused, &dirty);
    CHECK(st == FINDER_WIN_OK && purged == 5u && refused == 0u,
          "L12 the purge removes NOTE.TXT, GRAND, CHILD, KEEP.TXT, A (5, none refused)");
    CHECK(!s.sh.windows[1].open && !s.sh.windows[2].open && !s.sh.windows[3].open,
          "L12 every view of a purged folder is CLOSED (parent, child, grandchild)");
    CHECK(s.sh.purge_closed == 0x0Eu,
          "L12 purge_closed names exactly slots 1, 2 and 3");
    CHECK(wm_count(&s.wm) == 1 && s.wm.front == &s.sh.windows[0].rec,
          "L12 ... through the Window Manager: only the Trash window is still listed");
    CHECK(s.sh.windows[0].open && s.sh.windows[0].view.n == 0u,
          "L12 the Trash window stays open and lists nothing");
    CHECK(s.ctx.front_is_diskwin == 1u && s.ctx.selection_count == 0u &&
          s.ctx.selection_openable == 0u && s.ctx.trash_nonempty == 0u,
          "L12 the command context no longer holds the retired selection");
    CHECK(finder_shell_find_view(&s.sh, 3u) == NULL &&
          finder_shell_find_view(&s.sh, 4u) == NULL && dirty == 1u,
          "L12 the purged folders' kind=4 view records are dropped (DB dirty)");

    /* ---- B: cluster reuse revives nothing ------------------------------- */
    memset(name, 0, sizeof name);
    CHECK(finder_win_new_folder(&s.sh, 0, name, &parent) == FINDER_WIN_OK &&
          strcmp(name, "NEWFOLD") == 0 && parent == 2u,
          "L12 New Folder in the Trash window makes \\TRASH\\NEWFOLD");
    CHECK(s.pv.d[0].n == 1 && pv_dir(&s.pv, 2u)->n == 1 &&
          pv_dir(&s.pv, 2u)->e[0].cl == 3u,
          "L12 ... allocated into cluster 3, the purged A's (lowest free)");
    CHECK(finder_win_open(&s.sh, 2u, 3u, "NEWFOLD", 0u, &nf, &single) == FINDER_WIN_OK &&
          single == 0 && nf == 1,
          "L12 opening NEWFOLD builds a NEW window (no surviving view of cluster 3)");
    {
        rgn_rect_t def = finder_win_default_frame(1), got;
        got = WindowFrameRect(&s.sh.windows[nf].rec);
        CHECK(got.left == def.left && got.top == def.top,
              "L12 ... at the cascaded default, not the purged A's remembered (300,200)");
    }
    /* A stale view (the shape the pre-L002 purge left behind): CHILD's old
     * (4, A<3>, "CHILD") while cluster 4 is reused by NEWFOLD\R2 -- a live
     * directory whose parent IS 3, so only the name tells them apart. */
    CHECK(finder_win_new_folder(&s.sh, nf, name, &parent) == FINDER_WIN_OK &&
          pv_dir(&s.pv, 3u)->n == 1 && pv_dir(&s.pv, 3u)->e[0].cl == 4u,
          "L12 New Folder inside NEWFOLD reuses cluster 4 (CHILD's)");
    CHECK(finder_win_open(&s.sh, 3u, 4u, "CHILD", 0u, &c, NULL) == FINDER_WIN_OK,
          "L12 (fixture) a stale view (4, 3, CHILD) is forced open");
    {
        int before = s.pv.mkdir_calls;
        st = finder_win_new_folder(&s.sh, c, name, &parent);
        CHECK(st == FINDER_WIN_ERR_STALE && s.pv.mkdir_calls == before,
              "L12 New Folder through a STALE view -> FINDER_WIN_ERR_STALE, no mkdir issued");
        CHECK(finder_win_check_live(&s.sh, nf) == FINDER_WIN_OK &&
              finder_win_check_live(&s.sh, 0) == FINDER_WIN_OK,
              "L12 ... while the live NEWFOLD and Trash views still check live");
    }

    /* ---- C: a partial purge keeps the surviving folder's view ----------- */
    pscene_init(&s, 1);
    CHECK(finder_win_open_trash(&s.sh, &t, NULL) == FINDER_WIN_OK &&
          finder_win_open(&s.sh, 2u, 3u, "A", 0u, &a, NULL) == FINDER_WIN_OK &&
          finder_win_open(&s.sh, 3u, 4u, "SUB", 0u, &c, NULL) == FINDER_WIN_OK &&
          a == 1 && c == 2 && s.sh.windows[1].view.n == 2u,
          "L12 (partial) Trash, A (LOCKED.TXT + SUB) and SUB open in slots 0..2");
    st = finder_shell_empty_trash(&s.sh, &purged, &refused, &dirty);
    CHECK(st == FINDER_WIN_ERR_LOCKED && purged == 2u && refused == 2u,
          "L12 (partial) X.TXT + SUB go; LOCKED.TXT and therefore A are refused");
    CHECK(!s.sh.windows[2].open && s.sh.purge_closed == 0x04u,
          "L12 (partial) the removed SUB's view closes");
    CHECK(s.sh.windows[1].open && s.sh.windows[0].open && wm_count(&s.wm) == 2,
          "L12 (partial) the SURVIVING folder A keeps its window (and the Trash its own)");
    CHECK(s.sh.windows[1].view.n == 1u &&
          strcmp(s.sh.windows[1].view.icons[0].name, "LOCKED.TXT") == 0,
          "L12 (partial) A's window re-lists: LOCKED.TXT only, no icon for the freed SUB");
    CHECK(finder_win_check_live(&s.sh, 1) == FINDER_WIN_OK &&
          finder_win_new_folder(&s.sh, 1, name, &parent) == FINDER_WIN_OK && parent == 3u,
          "L12 (partial) the surviving view is still writable (New Folder in A)");
}

/* ===========================================================================
 * L13 -- FILE > OPEN LAUNCHES A SELECTED APPLICATION (bead initech-fbo4,
 * audit 2026-10-23 desktop L004)
 *
 * GROUND TRUTH: Apple_Macintosh_System_Software_Users_Guide_V6.0.pdf PDF
 * p. 45 "Open the TeachText icon, either by double-clicking it or by
 * selecting it and choosing Open from the File menu" (an APPLICATION); PDF
 * p. 38 double-clicking is "another way to do the same thing". So a selected
 * application lights File > Open (SELECTION_OPENABLE) and Open asks for the
 * launch a double-click asks for. The shell cannot launch (tbx_launch is the
 * kernel's): it NAMES the launch in the outcome (launch / launch83 /
 * launch_dir) and kmain hands it to the ONE launch verb (flair_live_launch_app,
 * graded end to end by test-flair-finder-open). A document still does not
 * light Open (tdnl.38: nothing opens it).
 * ===========================================================================*/
static void leg_open_app(void)
{
    static scene_t s;
    FinderCtx ctx;
    const finder_cmd_t *c;
    const finder_cmd_outcome_t *o;
    finder_desk_t *v;
    int slot = -1;

    scene_init(&s, MOCK_DIRS, (int)(sizeof MOCK_DIRS / sizeof MOCK_DIRS[0]));
    memset(&ctx, 0, sizeof ctx);
    finder_shell_bind_ctx(&s.sh, &ctx);
    c = finder_cmd_lookup(512, 2);
    CHECK(c != NULL && c->id == FCMD_OPEN, "L13 File>Open is 512/2");

    CHECK(finder_win_open(&s.sh, 0u, 0u, "", 1u, &slot, NULL) == FINDER_WIN_OK && slot == 0,
          "L13 the root disk window opens in slot 0");
    v = &s.sh.windows[0].view;
    CHECK(v->n == 3u && v->icons[0].kind == (uint8_t)FINDER_ICON_FILE &&
          v->icons[1].kind == (uint8_t)FINDER_ICON_FOLDER &&
          v->icons[2].kind == (uint8_t)FINDER_ICON_APP,
          "L13 the root lists README.TXT (document), APPS (folder), SETUP.EXE (application)");

    /* ---- a DOCUMENT alone: Open stays dark (tdnl.38 holds) ---------------- */
    v->icons[0].selected = 1u;
    finder_shell_sync_ctx(&s.sh);
    CHECK(ctx.selection_count == 1u && ctx.selection_openable == 0u,
          "L13 a selected DOCUMENT does not light Open");
    finder_dispatch(&ctx, finder_cmd_result(c), "key");
    CHECK(finder_shell_take_outcome(&s.sh) == NULL,
          "L13 ... and the predicate refuses the dispatch (no outcome)");
    v->icons[0].selected = 0u;

    /* ---- an APPLICATION alone: Open lights and NAMES the launch ---------- */
    v->icons[2].selected = 1u;
    finder_shell_sync_ctx(&s.sh);
    CHECK(ctx.selection_count == 1u && ctx.selection_openable == 1u &&
          finder_pred_selection_openable(&ctx) == 1u,
          "L13 a selected APPLICATION lights File > Open (SELECTION_OPENABLE)");
    finder_dispatch(&ctx, finder_cmd_result(c), "key");
    o = finder_shell_take_outcome(&s.sh);
    CHECK(o != NULL && o->id == FCMD_OPEN && o->status == FINDER_WIN_OK,
          "L13 Cmd-O on the application is a successful Open");
    CHECK(o != NULL && o->launch == 1u && strcmp(o->launch83, "SETUP.EXE") == 0 &&
          o->launch_dir == 0u,
          "L13 ... whose outcome names the launch: SETUP.EXE from the window's directory (root, cluster 0)");
    CHECK(o != NULL && o->moved == 0 && o->slot == 0,
          "L13 ... opened no folder window (moved=0) and names the front slot");
    CHECK(wm_count(&s.wm) == 1 && s.sh.windows[1].open == 0u,
          "L13 ... and no window was opened for the application");
    CHECK(s.mock.mkdir_calls == 0, "L13 ... and the binding was not written");
    v->icons[2].selected = 0u;

    /* ---- a FOLDER alone: unchanged -- a window, no launch ---------------- */
    {
        static scene_t f;
        FinderCtx fctx;
        int fslot = -1;
        scene_init(&f, MOCK_DIRS, (int)(sizeof MOCK_DIRS / sizeof MOCK_DIRS[0]));
        memset(&fctx, 0, sizeof fctx);
        finder_shell_bind_ctx(&f.sh, &fctx);
        CHECK(finder_win_open(&f.sh, 0u, 0u, "", 1u, &fslot, NULL) == FINDER_WIN_OK,
              "L13 (folder) the root window opens");
        f.sh.windows[0].view.icons[1].selected = 1u;
        finder_shell_sync_ctx(&f.sh);
        CHECK(fctx.selection_openable == 1u, "L13 (folder) a selected folder lights Open");
        finder_dispatch(&fctx, finder_cmd_result(c), "key");
        o = finder_shell_take_outcome(&f.sh);
        CHECK(o != NULL && o->status == FINDER_WIN_OK && o->slot == 1 &&
              strcmp(o->name83, "APPS") == 0 && o->moved == 1,
              "L13 (folder) Open opens APPS in slot 1, as before");
        CHECK(o != NULL && o->launch == 0u && o->launch83[0] == '\0',
              "L13 (folder) ... and names NO launch");
    }

    /* ---- MIXED: a folder AND an application: the window opens AND the
     *      launch is named, from the ORIGINAL window's directory ----------- */
    {
        static scene_t m;
        FinderCtx mctx;
        int mslot = -1;
        scene_init(&m, MOCK_DIRS, (int)(sizeof MOCK_DIRS / sizeof MOCK_DIRS[0]));
        memset(&mctx, 0, sizeof mctx);
        finder_shell_bind_ctx(&m.sh, &mctx);
        CHECK(finder_win_open(&m.sh, 0u, 0u, "", 1u, &mslot, NULL) == FINDER_WIN_OK,
              "L13 (mixed) the root window opens");
        m.sh.windows[0].view.icons[1].selected = 1u;   /* APPS      */
        m.sh.windows[0].view.icons[2].selected = 1u;   /* SETUP.EXE */
        finder_shell_sync_ctx(&m.sh);
        CHECK(mctx.selection_count == 2u && mctx.selection_openable == 1u,
              "L13 (mixed) two selected, Open lit");
        finder_dispatch(&mctx, finder_cmd_result(c), "mouse");
        o = finder_shell_take_outcome(&m.sh);
        CHECK(o != NULL && o->status == FINDER_WIN_OK && o->moved == 1 &&
              strcmp(o->name83, "APPS") == 0 && wm_count(&m.wm) == 2,
              "L13 (mixed) the folder window opened");
        CHECK(o != NULL && o->launch == 1u && strcmp(o->launch83, "SETUP.EXE") == 0 &&
              o->launch_dir == 0u,
              "L13 (mixed) ... and the application launch is named, from the root (not the new window)");
    }

    /* ---- BOUNDARY (PM review, fbo4): a listing is dynamic (finder_win_open
     *      sizes the icon block from the count), so 256 selected applications
     *      are possible -- the count must not wrap to 0 (a uint8_t did: Open
     *      then reported success and kmain launched nothing). ------------- */
    {
        enum { NAPP = 256 };
        static char         names[NAPP][FINDER_DESK_NAME_MAX];
        static mock_entry_t big[NAPP];
        static mock_dir_t   dirs[sizeof MOCK_DIRS / sizeof MOCK_DIRS[0] + 1];
        static scene_t b;
        FinderCtx bctx;
        int bslot = -1;
        for (int i = 0; i < NAPP; i++) {
            snprintf(names[i], sizeof names[i], "A%03d.EXE", i);
            big[i].name = names[i]; big[i].attr = 0x20u;
            big[i].size = 1u; big[i].cluster = (uint16_t)(100 + i);
        }
        memcpy(dirs, MOCK_DIRS, sizeof MOCK_DIRS);
        dirs[sizeof MOCK_DIRS / sizeof MOCK_DIRS[0]].dir_start = 31u;
        dirs[sizeof MOCK_DIRS / sizeof MOCK_DIRS[0]].ents = big;
        dirs[sizeof MOCK_DIRS / sizeof MOCK_DIRS[0]].n = NAPP;
        scene_init(&b, dirs, (int)(sizeof dirs / sizeof dirs[0]));
        memset(&bctx, 0, sizeof bctx);
        finder_shell_bind_ctx(&b.sh, &bctx);
        CHECK(finder_win_open(&b.sh, 0u, 31u, "BIG", 0u, &bslot, NULL) == FINDER_WIN_OK &&
              b.sh.windows[bslot].view.n == (uint16_t)NAPP,
              "L13 (256) a folder of 256 applications lists all 256");
        for (int i = 0; i < NAPP; i++) b.sh.windows[bslot].view.icons[i].selected = 1u;
        finder_shell_sync_ctx(&b.sh);
        CHECK(bctx.selection_count == (uint16_t)NAPP && bctx.selection_openable == 1u,
              "L13 (256) all 256 selected, Open lit");
        finder_dispatch(&bctx, finder_cmd_result(c), "key");
        o = finder_shell_take_outcome(&b.sh);
        CHECK(o != NULL && o->status == FINDER_WIN_OK && o->moved == 0,
              "L13 (256) Open succeeds and opens no window");
        CHECK(o != NULL && o->launch == (uint16_t)NAPP &&
              strcmp(o->launch83, "A000.EXE") == 0 && o->launch_dir == 31u,
              "L13 (256) ... and names the launch with the FULL count 256 (no uint8_t wrap to 0): A000.EXE from BIG");
    }
}

/* ===========================================================================
 * L14 -- FILE > OPEN ON A SELECTED DESKTOP DISK (bead initech-xrnwk)
 *
 * GROUND TRUTH: Apple_Macintosh_System_Software_Users_Guide_V6.0.pdf
 * (SHA-256 4b92373b...adf2c9) printed p.186 / PDF p.206, ch.7 step 2:
 * "If it's not already open, select the hard disk icon and choose Open from
 * the File menu. You can also double-click the icon to open it." So a
 * selected desktop disk lights File > Open and the command asks for the same
 * root-window open as the double-click (finder_open_volume, which prints
 * FINDER-OPEN-VOLUME). The general rule (PDF p.38/p.45, L13) gives the Trash
 * the same route. The shell cannot paint or report: it NAMES the desktop
 * open in the outcome and the resident glue calls the one existing verb.
 * ===========================================================================*/
static void leg_open_desk(void)
{
    static scene_t s;
    FinderCtx ctx;
    const finder_cmd_t *c = finder_cmd_lookup(512, 2);
    const finder_cmd_outcome_t *o;
    int vol, tr;

    scene_init(&s, MOCK_DIRS, (int)(sizeof MOCK_DIRS / sizeof MOCK_DIRS[0]));
    CHECK(finder_desk_seed_defaults(&s.sh.desk) == 0,
          "L14 (fixture) the desktop holds the volume and the Trash");
    memset(&ctx, 0, sizeof ctx);
    finder_shell_bind_ctx(&s.sh, &ctx);
    vol = finder_desk_find_kind(&s.sh.desk, FINDER_ICON_VOLUME);
    tr  = finder_desk_find_kind(&s.sh.desk, FINDER_ICON_TRASH);
    CHECK(vol == 0 && tr == 1 && wm_count(&s.wm) == 0,
          "L14 volume record 0, Trash record 1, no window open");

    /* ---- nothing selected: Open stays dark ------------------------------ */
    finder_shell_sync_ctx(&s.sh);
    CHECK(ctx.front_is_diskwin == 0u && ctx.selection_count == 0u &&
          ctx.selection_openable == 0u,
          "L14 an empty desktop selection does not light Open");

    /* ---- the disk selected: Open lights and names the volume open ------- */
    s.sh.desk.icons[vol].selected = 1u;
    finder_shell_sync_ctx(&s.sh);
    CHECK(ctx.selection_count == 1u && ctx.selection_openable == 1u &&
          finder_pred_selection_openable(&ctx) == 1u,
          "L14 a selected desktop DISK lights File > Open (Users Guide p.186)");
    finder_dispatch(&ctx, finder_cmd_result(c), "key");
    o = finder_shell_take_outcome(&s.sh);
    CHECK(o != NULL && o->id == FCMD_OPEN && o->status == FINDER_WIN_OK &&
          o->slot == -1,
          "L14 Cmd-O on the selected disk is a successful desktop Open");
    CHECK(o != NULL && o->open_volume == 1u && o->open_trash == 0u &&
          o->moved == 0 && o->launch == 0u,
          "L14 ... naming the root disk window, no folder, Trash or launch");
    CHECK(wm_count(&s.wm) == 0 && s.mock.mkdir_calls == 0,
          "L14 ... the shell itself opened nothing and wrote nothing");
    s.sh.desk.icons[vol].selected = 0u;

    /* ---- the Trash selected: names the Trash open ----------------------- */
    s.sh.desk.icons[tr].selected = 1u;
    finder_shell_sync_ctx(&s.sh);
    CHECK(ctx.selection_openable == 1u, "L14 a selected desktop Trash lights Open");
    finder_dispatch(&ctx, finder_cmd_result(c), "mouse");
    o = finder_shell_take_outcome(&s.sh);
    CHECK(o != NULL && o->status == FINDER_WIN_OK && o->open_trash == 1u &&
          o->open_volume == 0u && o->slot == -1,
          "L14 ... and Open names the Trash window only");

    /* ---- both selected: both named ------------------------------------- */
    s.sh.desk.icons[vol].selected = 1u;
    finder_shell_sync_ctx(&s.sh);
    finder_dispatch(&ctx, finder_cmd_result(c), "key");
    o = finder_shell_take_outcome(&s.sh);
    CHECK(o != NULL && o->status == FINDER_WIN_OK && o->open_trash == 1u &&
          o->open_volume == 1u,
          "L14 the disk and the Trash selected: Open names both");

    /* ---- a window front: its own selection still governs ---------------- */
    {
        int slot = -1;
        s.sh.desk.icons[tr].selected = 0u;
        s.sh.desk.icons[vol].selected = 0u;
        CHECK(finder_win_open(&s.sh, 0u, 0u, "", 1u, &slot, NULL) == FINDER_WIN_OK,
              "L14 (window) the root disk window opens");
        s.sh.desk.icons[vol].selected = 1u;
        s.sh.desktop_selection = 1u;
        finder_shell_sync_ctx(&s.sh);
        CHECK(ctx.front_is_diskwin && ctx.selection_openable,
              "selecting a disk with a Finder window open enables Open");
        s.sh.windows[slot].view.icons[1].selected = 1u;  /* APPS */
        finder_shell_sync_ctx(&s.sh);
        const char *inputs[] = {"mouse", "key"};
        for (unsigned i = 0; i < sizeof inputs / sizeof inputs[0]; i++) {
            finder_dispatch(&ctx, finder_cmd_result(c), inputs[i]);
            o = finder_shell_take_outcome(&s.sh);
            CHECK(o && o->status == FINDER_WIN_OK && o->open_volume &&
                  o->moved == 0 && wm_count(&s.wm) == 1,
                  "Open targets the desktop disk even with a window folder selected");
        }
        /* The post-landing review of c2cc4c0f showed that Select All paints
         * the front window's items while a desktop disk is still selected. */
        const finder_cmd_t *select_all = finder_cmd_lookup(513, 1);
        finder_dispatch(&ctx, finder_cmd_result(select_all), "key");
        o = finder_shell_take_outcome(&s.sh);
        CHECK(o && o->id == FCMD_SELECT_ALL && o->slot == slot && o->moved == 3,
              "Ctrl-A selects the three front window items");
        finder_shell_sync_ctx(&s.sh);
        finder_dispatch(&ctx, finder_cmd_result(c), "key");
        o = finder_shell_take_outcome(&s.sh);
        CHECK(o != NULL && o->status == FINDER_WIN_OK && o->moved == 1 &&
              strcmp(o->name83, "APPS") == 0 && o->open_volume == 0u &&
              o->open_trash == 0u,
              "after Ctrl-A, Ctrl-O opens APPS from the front window selection");
    }
}

int main(void)
{
    leg_kind();
    leg_skip();
    leg_grid();
    leg_ladder();
    leg_enumerate();
    leg_service();
    leg_singleton();
    leg_cleanup();
    leg_db();
    leg_persist();
    leg_new_folder();
    leg_cmd_spine();
    leg_purge_views();
    leg_open_app();
    leg_open_desk();
    return TEST_SUMMARY("test-finder-windows");
}
