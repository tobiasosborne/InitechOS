/*
 * tests/test_iword_listfiles.c -- the HOST oracle of InitechWord's
 * List Files (F5) and Look (factory C; bead initech-qvgd, IWORD P3 remainder).
 *
 * WHAT IS UNDER TEST: the real apps/initechword/app/face_a.c over the real document
 * core and apps/initechword/core/listfiles.c, driven through tbx_app_event by the
 * recording Toolbox mock of test_iword_face.c, whose FILE_FIND / DISK_FREE /
 * CLOCK answer a FIXED directory: the List Files fixture volume of the real
 * WP 5.1 mint (../wordperfect51-decomp mint/work/LISTF/mkfixture.sh, v3),
 * typed into the table below by hand from that recipe (names, sizes,
 * attributes, stamps), its free bytes (1,313,280: mdir of lf005.img) and the
 * mint's DOS clock (03/01/1992 09:00, lf_root.conf). The files' bytes come
 * from argv[2], a host directory the Makefile fills from the same sources.
 *
 * WHERE THE EXPECTED SCREENS COME FROM (CLAUDE.md, The constitution: independent oracles -- never from face_a.c or
 * include/iword/listfiles.h): argv[1], the mint's cell-exact transcriptions
 * grids/LF14_*.txt (decode2.py; md5-pinned by the Makefile).
 * THIS file maps WP's 80 x 25 onto the face's 76 x 24 with its OWN statement
 * of the adaptation rule (the face drops the list's last row and WP's blank
 * row 23; it deletes WP columns 59-60 of header row 1, 0/22/39/63 of a list
 * row, 46-48 of the F5 prompt, 50-53 of the Look header, 51 of the editing
 * screen's status line (face_a.c's tdnl.51 shift), and cuts every other
 * row at 76) and FIRST checks that every deleted / cut cell is blank on the
 * real screen -- so the comparison loses no WordPerfect cell. Colours: a red
 * WP cell (bg aa0000: band or selection bar) must be BLACK on GRAY; a bright
 * one (fg ffffff) bold; unbuilt List Files menu items GRAY (1/2/3/6/8 live per the PM ruling).
 *
 * usage: test_iword_listfiles <grids-dir> <host-files-dir>
 *        test_iword_listfiles <grids-dir> <host-files-dir> <serial> <free>
 *          the EMULATOR leg (test-flair-iword-listfiles): the TENANT-GATE
 *          DRAWCELLS / FILLRECT lines of the QEMU serial capture are replayed
 *          into the same recording mock, a snapshot taken as each keyDown is
 *          delivered (TENANT-EVT what=3), and every snapshot graded against
 *          the mint shot of the same key by the same comparisons. Two
 *          substitutions, both independent of the artifact: the Free figure
 *          is <free>, mdir's "bytes free" of the booted volume copy (the stock
 *          volume's APPS / DOS make it differ from the mint's); the clock is
 *          the mint's own 03-01-92 09:00a because the harness pins the guest
 *          RTC to 1992-03-01T09:00:00 (clock=vm) and kills the run at a 30 s
 *          wall-clock deadline (appl-boot --timeout-ms 30000), so the guest
 *          minute cannot leave 09:00.
 * Mutants: IWORD_MUT_LF_COLUMN (every right-aligned figure one
 * column right), IWORD_MUT_LF_ZERO_DATE (a zero DOS date printed as a stamp). ASCII-clean. Deterministic.
 */
#define IWORD_LIST_STRESS
#define main iword_p12_main
#include "test_iword_face.c"
#undef main

#define DD(y, m, d) ((uint16_t)((((y) - 1980) << 9) | ((m) << 5) | (d)))
#define TT(h, mi)   ((uint16_t)(((h) << 11) | ((mi) << 5)))
static const m_dirent_t k_dir[] = {
    /* the root (mkfixture.sh v3: the booted InitechOS data volume's root,
     * entry for entry, in its directory order; DESKTOP.DB and TRASH with
     * zero time and date words, as the kernel makes them) */
    { "", "README.TXT",   0x20, 0,       DD(1980, 1, 1), 169 },
    { "", "APPS",         0x10, TT(0, 0), DD(1980, 1, 1), 0 },
    { "", "DOS",          0x10, TT(0, 0), DD(1980, 1, 1), 0 },
    { "", "AUTOEXEC.BAT", 0x20, 0,       DD(1980, 1, 1), 24 },
    { "", "DOCS",         0x10, TT(8, 0), DD(1992, 2, 29), 0 },
    { "", "DESKTOP.DB",   0x22, 0,       0,              8 },
    { "", "TRASH",        0x12, 0,       0,              0 },
    { "APPS\\", "MARKER.TXT", 0x20, 0, DD(1992, 3, 2), 41 },
    { "APPS\\", "OTHER.BIN",  0x20, 0, DD(1992, 3, 2), 41 },
    /* DOCS, in its directory order; "." and ".." as DOS returns them */
    { "DOCS\\", ".",          0x10, TT(8, 0),   DD(1992, 2, 29), 0 },
    { "DOCS\\", "..",         0x10, TT(8, 0),   DD(1992, 2, 29), 0 },
    { "DOCS\\", "ARCHIVE",    0x10, TT(8, 10),  DD(1992, 2, 29), 0 },
    { "DOCS\\", "WORK",       0x10, TT(22, 15), DD(1992, 3, 1),  0 },
    { "DOCS\\", "MEMO",       0x20, TT(9, 5),   DD(1992, 3, 9),  495 },
    { "DOCS\\", "LETTER.WP5", 0x20, TT(23, 59), DD(1991, 12, 31), 483 },
    { "DOCS\\", "TABS.DOC",   0x20, TT(12, 0),  DD(1990, 10, 20), 627 },
    { "DOCS\\", "README.TXT", 0x20, TT(0, 30),  DD(1989, 7, 4),  16 },
    { "DOCS\\", "ZERO.TXT",   0x20, TT(0, 0),   DD(1980, 1, 1),  0 },
    { "DOCS\\", "BIG.DAT",    0x20, TT(13, 45), DD(1993, 1, 15), 12345 },
    { "DOCS\\", "HUGE.BIN",   0x20, TT(23, 58), DD(1999, 12, 31), 123456 },
    { "DOCS\\", "HIDDEN.SYS", 0x22, TT(1, 0),   DD(1990, 1, 1),  2 },
};

/* ---- one transcribed WP screen ---------------------------------------- */
typedef struct wp_screen {
    unsigned char t[25][80];
    unsigned int fg[25][80], bg[25][80];
} wp_screen_t;
static const char *g_grids;
static int g_emu;
static void patch_free(struct wp_screen *s);

static unsigned int hex6(const char *p) { return (unsigned int)strtoul(p, 0, 16); }
static int load(const char *shot, wp_screen_t *s)
{
    char path[512], line[4096];
    FILE *f;
    int rows = 0;
    snprintf(path, sizeof path, "%s/%s.txt", g_grids, shot);
    f = fopen(path, "r");
    if (!f) { fprintf(stderr, "  cannot read %s\n", path); return 0; }
    memset(s, 0, sizeof *s);
    while (fgets(line, sizeof line, f)) {
        int r;
        if (line[0] >= '0' && line[0] <= '9' && line[2] == '|') {
            const char *p = line + 3;
            int c = 0;
            r = (line[0] - '0') * 10 + (line[1] - '0');
            while (c < 80 && *p) {
                if (p[0] == '\\' && p[1] == 'x') { s->t[r][c++] = (unsigned char)strtoul(p + 2, 0, 16) & 0xFFu; p += 4; }
                else s->t[r][c++] = (unsigned char)*p++;
            }
            rows++;
        } else if (line[0] >= '0' && line[0] <= '9' && line[2] == ' ') {
            char *p = line + 3;
            r = (line[0] - '0') * 10 + (line[1] - '0');
            while (*p && *p != '\n') {
                int a = (int)strtol(p, &p, 10), b;
                p++;                                   /* '-' */
                b = (int)strtol(p, &p, 10);
                p++;                                   /* ':' */
                unsigned int fg = hex6(p), bg = hex6(p + 7);
                p += 13;
                for (int c = a; c <= b && c < 80; c++) { s->fg[r][c] = fg; s->bg[r][c] = bg; }
                while (*p == ' ') p++;
            }
        }
    }
    fclose(f);
    if (g_emu && !memcmp(s->t[1] + 26, "Free:", 5)) patch_free(s);
    return rows == 25;
}

/* ---- the adaptation, stated here (see the header) ---------------------- */
enum { K_PLAIN, K_HDR1, K_LIST, K_PROMPT, K_LOOKHDR, K_STATUS };
static int deleted(int kind, int c)
{
    switch (kind) {
    case K_HDR1:    return c == 59 || c == 60;
    case K_LIST:    return c == 0 || c == 22 || c == 39 || c == 63;
    case K_PROMPT:  return c >= 46 && c <= 48;
    case K_LOOKHDR: return c >= 50 && c <= 53;
    /* the editing screen's status line: face_a.c's stated tdnl.51 shift of
     * the "Doc .. Pos" group one cell left (the blank before "Doc") */
    case K_STATUS:  return c == 51;
    default:        return 0;
    }
}
/* WP row `w` of `s` fitted: out[76] text, fo/bo colours, and whether every
 * dropped cell was blank */
static int fit(const wp_screen_t *s, int w, int kind, unsigned char *out, unsigned int *fo, unsigned int *bo)
{
    int n = 0, lossless = 1;
    for (int c = 0; c < 80; c++) {
        if (deleted(kind, c) || n >= SCR_W) { if (s->t[w][c] != ' ') lossless = 0; continue; }
        out[n] = s->t[w][c]; fo[n] = s->fg[w][c]; bo[n] = s->bg[w][c]; n++;
    }
    while (n < SCR_W) { out[n] = ' '; fo[n] = bo[n] = 0x0000aa; n++; }
    return lossless;
}

/* The face's row `f` against WP row `w`: text cell for cell; with colours
 * (`attrs`), red -> BLACK on GRAY, bright -> bold; on a menu row (`menu`) the
 * unbuilt items GRAY (1/2/3/6/8 live, initech-7aou). */
static void cmp_row(const char *id, const wp_screen_t *s, int f, int w, int kind, int attrs, int menu)
{
    if(menu && ((w==23 && s->t[w][0]=='1') || (w==24 && s->t[w][0]=='6'))){
        /* Approved subtraction, separately authored from the shipping table.
         * The immutable full WP capture remains the naming/number authority. */
        const char *want=w==23?"1 Retrieve; 2 Delete; 3 Move/Rename;":"6 Look; 8 Copy; N Name Search: 6";
        CHECK(row_is(f,want),id,"approved shortened List Files manifest");
        for(int c=0;c<SCR_W;c++)CHECK(m_col[f][c]==0x03,id,"no gray command-name advertisement");
        return;
    }
    unsigned char t[SCR_W];
    unsigned int fo[SCR_W], bo[SCR_W];
    char gray[SCR_W];
    char msg[160];
    int ok = 1, bad = -1;
    CHECK(fit(s, w, kind, t, fo, bo), id, "the face's cut / deleted WP cells are blank on the real screen");
    for (int c = 0; c < SCR_W; c++) if ((unsigned char)m_scr[f][c] != t[c]) { ok = 0; if (bad < 0) bad = c; }
    snprintf(msg, sizeof msg, "row %d == WP row %d cell for cell", f, w);
    if (!ok) fprintf(stderr, "  %s face row %d: |%.76s|\n  %s mint row %d: |%.76s| (first diff col %d)\n",
                     id, f, m_scr[f], id, w, (const char *)t, bad);
    CHECK(ok, id, msg);
    if (!attrs) return;
    memset(gray, 0, sizeof gray);
    if (menu) {
        /* an item: a bright digit or N followed by a blank, to its ';' / ':' */
        for (int c = 0; c + 1 < SCR_W; c++) {
            int e;
            if (fo[c] != 0xffffffu || t[c + 1] != ' ' || !((t[c] >= '1' && t[c] <= '9') || t[c] == 'N')) continue;
            for (e = c + 2; e < SCR_W && t[e] != ';' && t[e] != ':'; e++) {}
            if (e >= SCR_W) continue;
            if (t[c] != '1' && t[c] != '2' && t[c] != '3' && t[c] != '6' && t[c] != '8') for (int k = c; k <= e; k++) gray[k] = 1;
        }
    }
    ok = 1; bad = -1;
    for (int c = 0; c < SCR_W; c++) {
        int want_col, want_bold;
        if (bo[c] == 0xaa0000u) { want_col = 0x12; want_bold = 0; }
        else { want_col = gray[c] ? 0x23 : 0x03; want_bold = fo[c] == 0xffffffu && !gray[c]; }
        if (m_inv[f][c]) continue;                      /* the cursor cell */
        if (m_col[f][c] != want_col || (!gray[c] && t[c] != ' ' && (m_face[f][c] & 1) != want_bold)) {
            ok = 0; if (bad < 0) bad = c;
        }
    }
    snprintf(msg, sizeof msg, "row %d colours: red -> BLACK on GRAY, bright -> bold, unperformed items GRAY", f);
    if (!ok) fprintf(stderr, "  %s row %d col %d: col 0x%02x face %d (mint fg %06x bg %06x)\n", id, f, bad,
                     m_col[f][bad], m_face[f][bad], fo[bad], bo[bad]);
    CHECK(ok, id, msg);
}

/* the List Files screen (WP rows 0..21 -> face 0..21; 23, 24 -> 22, 23) */
static void cmp_list(const char *shot)
{
    wp_screen_t s;
    if (!load(shot, &s)) { CHECK(0, shot, "mint grid readable"); return; }
    for (int w = 0; w < 25; w++) {
        int f = w <= 21 ? w : w == 22 ? -1 : w - 1;
        if (f < 0) { unsigned char t[SCR_W]; unsigned int a[SCR_W], b[SCR_W];
                     (void)fit(&s, 22, K_LIST, t, a, b);
                     CHECK(t[0] == ' ' && !memcmp(t, t + 1, SCR_W - 1), shot, "the dropped list row 22 is blank on the real screen");
                     continue; }
        cmp_row(shot, &s, f, w, w == 1 ? K_HDR1 : (w >= 3 && w <= 22) ? K_LIST : K_PLAIN,
                1, w >= 23);
    }
}

/* a document screen with a status / prompt row: WP rows 0..22 -> face 0..22,
 * WP row 24 -> face 23 (WP's row 23 is the editing area's 24th row) */
static void cmp_doc(const char *shot, int prompt_kind, int status_attrs)
{
    wp_screen_t s;
    if (!load(shot, &s)) { CHECK(0, shot, "mint grid readable"); return; }
    for (int w = 0; w <= 22; w++) cmp_row(shot, &s, w, w, K_PLAIN, 0, 0);
    /* InitechWord's frozen choices omit WP's default-directory editor. */
    if (prompt_kind == K_PROMPT) memset(s.t[24] + 49, ' ', 31);
    if (prompt_kind >= 0) cmp_row(shot, &s, 23, 24, prompt_kind, status_attrs, 0);
}

static void cmp_look(const char *shot)
{
    wp_screen_t s;
    if (!load(shot, &s)) { CHECK(0, shot, "mint grid readable"); return; }
    cmp_row(shot, &s, 0, 0, K_LOOKHDR, 1, 0);
    for (int w = 1; w <= 22; w++) cmp_row(shot, &s, w, w, K_PLAIN, 0, 0);
    cmp_row(shot, &s, 23, 24, K_PLAIN, 1, 0);
}

#define DOWN  0x50
#define UP    0x48
#define LEFT  0x4B
#define RIGHT 0x4D
#define ENTER 0x1C
#define F5    0x3F

/* LF14 (lf_root.conf on fixture v3, A:\; the keys of LF13): every key of the mint session, the shot taken
 * after it, and how the screen is graded: 'p' the document + the F5 prompt,
 * 'l' the List Files screen, 'k' Look, 'd' the document + its status line. */
static const struct { char key; const char *shot; char kind; } k_lf14[] = {
    { 'F', "LF14_01_after_f5", 'p' },      { 'E', "LF14_02_after_return", 'l' },
    { 'D', "LF14_03_after_down", 'l' },    { 'R', "LF14_04_after_right", 'l' },
    { 'E', "LF14_05_after_return", 'l' },  { 'E', "LF14_06_after_return", 'l' },
    { 'D', "LF14_07_after_down", 'l' },    { 'D', "LF14_08_after_down", 'l' },
    { 'D', "LF14_09_after_down", 'l' },    { '6', "LF14_10_after_6", 'k' },
    { 'X', "LF14_11_after_escape", 'l' },  { '1', "LF14_12_after_1", 'd' },
    { 'F', "LF14_13_after_f5", 'p' },      { 'E', "LF14_14_after_return", 'l' },
    { 'D', "LF14_15_after_down", 'l' },    { 'R', "LF14_16_after_right", 'l' },
    { 'E', "LF14_17_after_return", 'l' },  { 'E', "LF14_18_after_return", 'l' },
    { 'D', "LF14_19_after_down", 'l' },    { 'D', "LF14_20_after_down", 'l' },
    { 'D', "LF14_21_after_down", 'l' },    { '1', "LF14_22_after_1", 'l' },
    { 'n', "LF14_23_after_n", 'l' },       { '1', "LF14_24_after_1", 'l' },
    { 'y', "LF14_25_after_y", 'd' },
};
#define LF14_KEYS ((int)(sizeof k_lf14 / sizeof k_lf14[0]))
static void press(char k)
{
    switch (k) {
    case 'F': fkey(F5, 0); break;
    case 'E': fkey(ENTER, 0); break;
    case 'D': fkey(DOWN, 0); break;
    case 'R': fkey(RIGHT, 0); break;
    case 'X': fkey(ESC, 0); break;
    default:  tk(k); break;
    }
}
static void grade(int i)
{
    const char *shot = k_lf14[i].shot;
    switch (k_lf14[i].kind) {
    case 'p': cmp_doc(shot, K_PROMPT, 1);
              CHECK(m_inv[23][4], shot, "the cursor on the path's first cell (mint cursor (24,4))"); break;
    case 'l': cmp_list(shot); break;
    case 'k': cmp_look(shot); break;
    default:  cmp_doc(shot, K_STATUS, 0); break;
    }
}

static void listfiles_test(void)
{
    m_clock = (cp_time_t){1992,3,1,9,0,0,0};
    m_dirents = k_dir; m_ndirents = (int)(sizeof k_dir / sizeof k_dir[0]);
    m_free = 1313280;                    /* mdir of lf005.img v3 */
    for (int i = 0; i < LF14_KEYS; i++) {
        press(k_lf14[i].key);
        grade(i);
        if (i == 22) {
            /* host-only, on the list after n (each must leave LF14_23): Esc
             * does nothing (LF03_16), Space leaves Look (LF04_07), the gray
             * items' keys are ignored */
            fkey(ESC, 0);            cmp_list("LF14_23_after_n");
            tk('6'); tk(' ');        cmp_list("LF14_23_after_n");
            tks("4579"); cmp_list("LF14_23_after_n");
        }
    }
    CHECK(g_mode == M_EDIT && g_ed.dirty, "LF14_25", "y retrieved into the document (now modified)");
    printf("listfiles: %d mint screens compared\n", LF14_KEYS + 3);
}

/* WordPerfect 5.1 phase 4 captures: APPS lists its files, *.TXT selects
 * MARKER.TXT alone, and Parent offers the root's *.* again. */
/* Real WP 5.1 03-09-92, DOS 3.30, QEMU. See fixtures/look/README.md. */
static void look_navigation_test(void)
{
    char text[80 * 9 + 1];
    fixture_import();
    m_dir = NULL;
    m_dirents = NULL;
    const tbx_host_file_t *first = tbx_host_file("DOCS\\MEMO");
    const tbx_host_file_t *last = tbx_host_file("DOCS\\LETTER.WP5");
    for (int i = 0; i < 80; i++) snprintf(text + 9 * i, 10, "LINE%03d\r\n", i + 1);
    if (!first || !last ||
        !tbx_host_put_file("LOOK\\FIRST.WP5", first->data, first->size) ||
        !tbx_host_put_file("LOOK\\LAST.WP5", last->data, last->size) ||
        !tbx_host_put_file("LOOK\\LONG.TXT", text, sizeof text - 1u)) exit(2);
    fkey(F1, 0);                             /* acknowledge the large-list refusal */
    doc_reset();
    tks("Keep active.");
    fkey(F5, 0); tks("\\LOOK\\*.*\rnFIRST\r6");
    CHECK(strstr(m_scr[0], "FIRST.WP5"), "look", "starts on the selected WP document");
    tk('2');
    CHECK(strstr(m_scr[0], "Directory"), "look", "previous at the first file returns to the list");
    if (g_mode == M_LOOK) fkey(ESC, 0);
    tks("61");
    CHECK(strstr(m_scr[0], "LAST.WP5"), "look", "next opens the next WP document");
    tk('1');
    CHECK(strstr(m_scr[0], "LONG.TXT") && row_is(3, "LINE001"),
          "look", "next opens text at its first screen");
    fkey(DOWN, 0);
    CHECK(row_is(3, "LINE002") && row_is(22, "LINE021"), "look", "down scrolls one line");
    fkey(UP, 0);
    CHECK(row_is(3, "LINE002"), "look", "up first moves within the visible screen");
    for (int i = 0; i < 19; i++) fkey(UP, 0);
    CHECK(row_is(3, "LINE001"), "look", "up returns to the start");
    for (int i = 0; i < 81; i++) fkey(DOWN, 0);
    CHECK(row_is(22, "LINE080"), "look", "down reaches the final line and stops");
    fkey(F1, 0);
    CHECK(strstr(m_scr[0], "Directory"), "look", "F1 returns to List Files");
    if (g_mode == M_LOOK) fkey(ESC, 0);
    tk('6');
    CHECK(strstr(m_scr[0], "LONG.TXT") && row_is(3, "LINE001"),
          "look", "reopening starts over on the last viewed file");
    tk('2');
    CHECK(strstr(m_scr[0], "LAST.WP5"), "look", "previous opens the preceding file");
    tks("11");
    CHECK(strstr(m_scr[0], "Directory"), "look", "next at the last file returns to the list");
    if (g_mode == M_LOOK) fkey(ESC, 0);
    /* The file can disappear or become unreadable after Find listed it. */
    tbx_host.file_error[TBX_FILE_READ] = 5;
    tk('6');
    CHECK(row_is(23, "ERROR: Access denied"), "look", "a read failure is reported");
    tbx_host.file_error[TBX_FILE_READ] = 0;
    fkey(F1, 0); fkey(F7, 0);
    CHECK(row_is(0, "Keep active.") && m_inv[0][12],
          "look", "Look leaves the unsaved document and caret intact");
}

static void listfiles_typed_test(void)
{
    doc_reset();
    tks("Keep active.");
    fkey(F5, 0); tks("\\APPS");
    CHECK(row_is(23, "Dir \\APPS"), "typed-dir", "typing replaces the offered path");
    tk('\r');
    CHECK(strstr(m_scr[0], "Directory A:\\APPS\\*.*") &&
          strstr(m_scr[4], "MARKER") && strstr(m_scr[4], "OTHER"),
          "typed-dir", "the subdirectory and its entries appear");
    fkey(F7, 0); fkey(F5, 0); tks("a:/apps/*.txt\r");
    CHECK(strstr(m_scr[0], "Directory A:\\APPS\\*.TXT") &&
          strstr(m_scr[4], "MARKER") && !strstr(m_scr[4], "OTHER"),
          "typed-dir", "a wildcard selects only the matching files");
    /* WP5.1 review list2 capture: Enter at Parent offers the root.
     * An explicit path replaces the offer and can name a single file. */
    fkey(RIGHT, 0); tk('\r'); tks("\\APPS\\OTHER.BIN");
    CHECK(row_is(23, "Dir \\APPS\\OTHER.BIN"), "parent-path", "the typed path is visible");
    tk('\r');
    CHECK(strstr(m_scr[0], "Directory A:\\APPS\\OTHER.BIN") &&
          strstr(m_scr[4], "OTHER") && !strstr(m_scr[4], "MARKER"),
          "parent-path", "Enter opens the typed path");
    fkey(RIGHT, 0); tk('\r'); tks("\\MISSING\\"); fkey(F1, 0);
    CHECK(strstr(m_scr[0], "Directory A:\\APPS\\OTHER.BIN"),
          "parent-path", "F1 leaves the current list open");
    tk('\r'); tk('\r');
    CHECK(strstr(m_scr[0], "Directory A:\\*.*"), "typed-dir", "Parent offers the root");
    fkey(F7, 0); fkey(F5, 0); tks("\\APPS"); fkey(F1, 0);
    CHECK(g_mode == M_EDIT && row_is(0, "Keep active."), "typed-dir", "Cancel returns to the document");
    fkey(F5, 0);
    tbx_host.file_error[TBX_FILE_FIND] = 3;
    tks("\\MISSING\\\r");
    tbx_host.file_error[TBX_FILE_FIND] = 0;
    CHECK(row_is(23, "ERROR: Invalid drive/path specification") && g_ed.cur == 12,
          "typed-dir", "an invalid directory leaves the document and cursor intact");
    /* WP 5.1 review retrybad/typed.vga: a bad path does not own the
     * next edit keystroke once the user is back at the document. */
    tk('x');
    CHECK(row_is(0, "Keep active.x"), "typed-dir", "typing after a bad query edits the document");
    CHECK(tbx_host_mount('C', 1) && tbx_host_put_file("C:\\APPS\\DRIVE.TXT", "X", 1),
          "typed-dir", "alternate volume fixture");
    fkey(F5, 0); tks("c:\\apps\\*.txt\r");
    CHECK(strstr(m_scr[0], "Directory C:\\APPS\\*.TXT") &&
          strstr(m_scr[4], "DRIVE") && strstr(m_scr[1], "--"),
          "typed-dir", "an explicit drive lists its own files");
    fkey(RIGHT, 0); tk('\r'); tk('\r');
    CHECK(strstr(m_scr[0], "Directory C:\\*.*"), "typed-dir", "Parent stays on the selected drive");
    fkey(F7, 0);
    /* Real WP 5.1 legalname capture, DOS and WordPerfect p. 154. */
    CHECK(tbx_host_put_file("APPS\\BUDGET$1.TXT", "X", 1), "typed-dir", "legal filename fixture");
    fkey(F5, 0); tks("\\APPS\\BUDGET$1.TXT\r");
    CHECK(strstr(m_scr[0], "Directory A:\\APPS\\BUDGET$1.TXT") &&
          strstr(m_scr[4], "BUDGET$1"),
          "typed-dir", "List Files accepts the dollar sign in a DOS name");
    fkey(F7, 0);
}

/* The Toolbox clips its output to the requested capacity. Generate the
 * audit directory (342 bytes per file) without the host fake's file limit. */
static unsigned stress_files, stress_dots;
static int32_t stress_find(const char *pattern, uint32_t attr, void *buf, uint32_t max)
{
    tbx_find_rec_t *records = buf;
    const char *want = stress_dots ? "BULK\\*.*" : "*.*";
    if (strcmp(pattern, want) || attr != 0x16u) return TBX_ERR_DOS(3);
    unsigned n = stress_files + stress_dots;
    if (n > max) n = max;
    for (unsigned i = 0; i < n; i++) {
        tbx_find_rec_t *rec = &records[i];
        memset(rec, 0, sizeof *rec);
        if (i < stress_dots) {
            rec->attr = 0x10u;
            strcpy(rec->name, i ? ".." : ".");
        } else {
            rec->attr = 0x20u;
            rec->size = 342u;
            snprintf(rec->name, sizeof rec->name, "F%03u.TXT", i - stress_dots);
        }
    }
    return (int32_t)n;
}

static void listfiles_large_test(void)
{
    const struct {
        unsigned files, dots;
        int complete;
    } cases[] = {
        {254, 2, 1}, {255, 2, 1}, {256, 0, 1}, {270, 2, 1},
        {509, 2, 1}, {511, 0, 1}, {510, 2, 0}, {513, 0, 0}
    };
    uint8_t document[4096], after[sizeof document];
    uint32_t length = iw_doc_read(&g_ed.doc, 0, document, sizeof document);
    m_list_find = stress_find;
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        stress_files = cases[i].files;
        stress_dots = cases[i].dots;
        int32_t rc = lf_open(stress_dots ? "BULK\\" : "", "*.*", 0);
        paint_all();
        if (cases[i].complete) {
            char last[13];
            snprintf(last, sizeof last, "F%03u.TXT", stress_files - 1u);
            CHECK(rc == TBX_OK && g_mode == M_LIST &&
                  g_lf_n == stress_files && g_lf_files == stress_files &&
                  g_lf_used == 342u * stress_files &&
                  !strcmp(g_lf_ent[g_lf_n - 1u].name, last), last,
                  "complete listing, exact totals and last filename");
        } else {
            CHECK(rc < 0 && g_mode == M_ERROR &&
                  strstr(m_scr[LINE_STATUS], "Too many directory entries"),
                  "large-list", "show a refusal instead of incomplete totals");
        }
    }
    m_list_find = NULL;
    CHECK(length > 0 && iw_doc_read(&g_ed.doc, 0, after, sizeof after) == length &&
          !memcmp(document, after, length) && g_ed.dirty,
          "large-list", "listing leaves the live document and its edits intact");
}

/* ---- the emulator leg ---------------------------------------------------- */
typedef struct snap {
    char scr[SCR_H][SCR_W + 1], inv[SCR_H][SCR_W];
    unsigned char face[SCR_H][SCR_W], col[SCR_H][SCR_W];
} snap_t;
#define MAX_SNAP 32
static snap_t g_snap[MAX_SNAP];
static void take(int k)
{
    if (k < 0 || k >= MAX_SNAP) return;
    memcpy(g_snap[k].scr, m_scr, sizeof m_scr); memcpy(g_snap[k].inv, m_inv, sizeof m_inv);
    memcpy(g_snap[k].face, m_face, sizeof m_face); memcpy(g_snap[k].col, m_col, sizeof m_col);
}
static void restore(int k)
{
    memcpy(m_scr, g_snap[k].scr, sizeof m_scr); memcpy(m_inv, g_snap[k].inv, sizeof m_inv);
    memcpy(m_face, g_snap[k].face, sizeof m_face); memcpy(m_col, g_snap[k].col, sizeof m_col);
}
static uint32_t g_emu_free;
/* the mint shot with its Free figure replaced by the emulator volume's */
static void patch_free(wp_screen_t *s)
{
    char num[16];
    uint32_t v = g_emu_free;
    int n = 0, k = 0, c;
    char t[16];
    do { if (k == 3) { t[n++] = ','; k = 0; } t[n++] = (char)('0' + v % 10u); v /= 10u; k++; } while (v);
    for (c = 0; c < n; c++) num[c] = t[n - 1 - c];
    for (c = 31; c <= 41; c++) s->t[1][c] = ' ';           /* "Free:" is 26..30 */
    for (c = 0; c < n; c++) s->t[1][42 - n + c] = (unsigned char)num[c];
}
#define EMU_KEYS LF14_KEYS
static void listfiles_serial(const char *path)
{
    static char line[8192];
    FILE *f = fopen(path, "r");
    int keys = 0, up = 0;
    CHECK(f != 0, "listfiles-serial", "serial capture exists");
    if (!f) return;
    for (int i = 0; i < SCR_H; i++) { memset(m_scr[i], '?', SCR_W); m_scr[i][SCR_W] = 0; }
    while (fgets(line, sizeof line, f)) {
        unsigned x, y, fg, bg;
        char *q, *e;
        if (strstr(line, "TENANT-REGISTER ok app=WORD")) up = 1;
        if (!up) continue;
        if (!strncmp(line, "TENANT-EVT what=3", 17)) { take(keys); keys++; continue; }
        if (!strncmp(line, "TENANT-GATE ax=0x0031 win=1 ", 28)) { (void)tbx_fill_rect(1, 0, 0, 0, 0, 0); continue; }
        if (strncmp(line, "TENANT-GATE ax=0x0033 win=1 x=", 30)) continue;
        if (sscanf(line + 30, "%u y=%u", &x, &y) != 2 || !(q = strstr(line, " s=\"")) || !(e = strstr(q, "\" fg=")) ||
            sscanf(e, "\" fg=%u bg=%u", &fg, &bg) != 2) { CHECK(0, "listfiles-serial", "a DRAWCELLS trace line parses"); continue; }
        *e = 0;
        (void)tbx_draw_cells(1, (int32_t)x, (int32_t)y, q + 4, fg, bg);
    }
    fclose(f);
    take(keys);
    CHECK(up, "listfiles-serial", "WORD registered in the emulator");
    if (keys != EMU_KEYS) fprintf(stderr, "  %d keyDown events delivered to WORD, the locked trace has %d\n", keys, EMU_KEYS);
    CHECK(keys == EMU_KEYS, "listfiles-serial", "every key of the locked trace reached WORD");
    if (keys != EMU_KEYS) return;
    for (int i = 0; i < LF14_KEYS; i++) {
        restore(i + 1);                    /* the screen after key i + 1 */
        grade(i);
    }
    printf("listfiles-serial: %d keys, %d mint screens compared\n", keys, LF14_KEYS);
}

int main(int argc, char **argv)
{
    static int counters[2];
    g_ctr = counters;
    if (argc != 3 && argc != 5) return 2;
    g_grids = argv[1];
    m_dir = argv[2];
    if (argc == 5) {
        g_emu = 1;
        g_emu_free = (uint32_t)strtoul(argv[4], 0, 10);
        listfiles_serial(argv[3]);
        printf("test-iword-listfiles (emulator): %d checks, %d failures\n", counters[0], counters[1]);
        if (counters[1]) fprintf(stderr, "RED-REASON listfiles-serial: the emulator's List Files screens vs the real WP 5.1 (mint 005)\n");
        return counters[1] ? 1 : 0;
    }
    if (tbx_app_main()) return 2;
    paint_all();
    listfiles_test();
    listfiles_typed_test();
    listfiles_large_test();
    look_navigation_test();
    printf("test-iword-listfiles: %d checks, %d failures\n", counters[0], counters[1]);
    if (counters[1]) fprintf(stderr, "RED-REASON listfiles: the real WP 5.1 List Files screens (mint 005)\n");
    return counters[1] ? 1 : 0;
}
