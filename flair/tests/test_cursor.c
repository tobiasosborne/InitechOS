/*
 * test_cursor.c -- independent host oracle for FLAIR CursorMgr.
 *
 *  (GUI remediation R0.1).
 * Ref: PRD Sec 6.3 (FLAIR Event/Window Managers and event-trace oracles);
 *      docs/plans/GUI-remediation-plan.md R0.1 (16x16 CURS, hotspot,
 *      save-under, ShieldCursor); Inside Macintosh: Imaging With QuickDraw,
 *      cursor ('CURS') resource layout (16 data words, 16 mask words, MSB-left,
 *      then hotspot). independent checks / Rules 1, 6, 11, and 12.
 *
 * M009: expected cells are recovered at runtime from the
 * independent Mac OS 8 captures (cursor_capture.h), never artifact constants.
 * A trivial reference blitter also checks clipping, placement and restoration.
 *
 * The busy cursor (operator, 2026-12-06, goldens/frame README O7: "the
 * windows hourglass") is graded against the real Windows 3.1 VGA display
 * driver, read here with a reader of its own: the NE resource table
 * (Microsoft, "Executable-File Header Format", resource table: alignment
 * shift, TYPEINFO / NAMEINFO records), the cursor group OCR_WAIT (32514)
 * of RT_GROUP_CURSOR, and its RT_CURSOR: hotspot words, a 1-bit DIB of
 * twice the cursor's height, XOR rows then AND rows, bottom-up. Every cell
 * of the 32 x 32 cursor, placed by the driver's hotspot, must be drawn as
 * the driver draws it (AND 0: XOR 0 black, XOR 1 white; AND 1 XOR 0 left
 * alone), at zero tolerance.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cursor.h"
#include "test_assert.h"
#include "cursor_capture.h"

TEST_HARNESS();

enum { FB_W = 48, FB_H = 40, CURS_DIM = 16 };

/* Re-keyed from the independent capture pair, not spec/assets/cursors.h. */
static uint16_t golden_data[CURS_DIM];
static uint16_t golden_mask[CURS_DIM];

static uint32_t rng_state = 0xC0750A11u;

static uint32_t rng_next(void)
{
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state;
}

static uint32_t bytes_per_pixel(uint32_t bpp)
{
    return bpp / 8u;
}

static void reference_put(uint8_t *fb, uint32_t pitch, uint32_t bpp,
                          int x, int y, int white)
{
    uint8_t *p = fb + (uint32_t)y * pitch +
                 (uint32_t)x * bytes_per_pixel(bpp);
    uint8_t v = white ? 0xFFu : 0x00u;

    if (bpp == 8u) {
        p[0] = white ? 1u : 0u;
    } else if (bpp == 24u) {
        p[0] = v; p[1] = v; p[2] = v;
    } else {
        p[0] = v; p[1] = v; p[2] = v; p[3] = 0u;
    }
}

/* Trivial independent CURS blitter: fixed 16x16 loops, captured hotspot (1,1),
 * mask 0 leaves the destination unchanged, data selects black vs white. */
static void reference_draw(uint8_t *fb, uint32_t pitch, uint32_t bpp,
                           int w, int h, int x, int y)
{
    int ox = x - 1;
    int oy = y - 1;
    for (int row = 0; row < CURS_DIM; row++) {
        for (int col = 0; col < CURS_DIM; col++) {
            int px = ox + col;
            int py = oy + row;
            uint16_t bit = (uint16_t)(0x8000u >> col);
            if (px < 0 || py < 0 || px >= w || py >= h ||
                !(golden_mask[row] & bit)) {
                continue;
            }
            reference_put(fb, pitch, bpp, px, py,
                          !(golden_data[row] & bit));
        }
    }
}

static void fill_random(uint8_t *fb, size_t n)
{
    for (size_t i = 0; i < n; i++) fb[i] = (uint8_t)rng_next();
}

static void property_show_hide(void)
{
    static const int edge_x[8] = { 0, FB_W - 1, 0, FB_W - 1,
                                   FB_W / 2, 0, FB_W - 1, FB_W / 2 };
    static const int edge_y[8] = { 0, 0, FB_H - 1, FB_H - 1,
                                   0, FB_H / 2, FB_H / 2, FB_H - 1 };

    for (int i = 0; i < 500; i++) {
        uint32_t bpp = (i % 3 == 0) ? 8u : (i % 3 == 1) ? 24u : 32u;
        uint32_t pitch = (uint32_t)FB_W * bytes_per_pixel(bpp) + 8u;
        size_t size = (size_t)pitch * FB_H;
        uint8_t *fb = (uint8_t *)malloc(size);
        uint8_t *before = (uint8_t *)malloc(size);
        int x = (i < 8) ? edge_x[i] : (int)(rng_next() % FB_W);
        int y = (i < 8) ? edge_y[i] : (int)(rng_next() % FB_H);

        if (!fb || !before) {
            fprintf(stderr, "test_cursor: OOM\n");
            exit(2);
        }
        fill_random(fb, size);
        memcpy(before, fb, size);
        flair_cursor_init(fb, pitch, FB_W, FB_H, bpp);
        flair_cursor_show(x, y);
        flair_cursor_hide();
        CHECK(memcmp(fb, before, size) == 0,
              "show+hide restores every framebuffer and padding byte");
        free(before);
        free(fb);
    }
}

static void canonical_golden_and_hotspot(void)
{
    const uint32_t bpp = 32u;
    const uint32_t pitch = FB_W * 4u + 8u;
    const size_t size = (size_t)pitch * FB_H;
    const int x = 18;
    const int y = 12;
    uint8_t *fb = (uint8_t *)malloc(size);
    uint8_t *expected = (uint8_t *)malloc(size);
    int min_x = FB_W, min_y = FB_H, max_x = -1, max_y = -1;

    if (!fb || !expected) exit(2);
    memset(fb, 0x5Au, size);
    memcpy(expected, fb, size);
    reference_draw(expected, pitch, bpp, FB_W, FB_H, x, y);

    flair_cursor_init(fb, pitch, FB_W, FB_H, bpp);
    flair_cursor_show(x, y);
    int differences = 0;
    for (int row = 0; row < 16; row++) {
        for (int col = 0; col < 16; col++) {
            size_t off = (size_t)(y - 1 + row) * pitch + (size_t)(x - 1 + col) * 4u;
            differences += memcmp(fb + off, expected + off, 4) != 0;
        }
    }
    printf("cursor M009 %s: %d/256 differing cells (zero tolerance)\n",
           differences ? "RED" : "PASS", differences);
    CHECK(memcmp(fb, expected, size) == 0,
          "CursorMgr matches the independent Mac capture, every ink/paper/clear cell");

    for (int py = 0; py < FB_H; py++) {
        for (int px = 0; px < FB_W; px++) {
            const uint8_t *a = fb + (size_t)py * pitch + (size_t)px * 4u;
            if (a[0] != 0x5Au || a[1] != 0x5Au ||
                a[2] != 0x5Au || a[3] != 0x5Au) {
                if (px < min_x) min_x = px;
                if (px > max_x) max_x = px;
                if (py < min_y) min_y = py;
                if (py > max_y) max_y = py;
            }
        }
    }
    CHECK(min_x == x - 1, "hotspot places the left mask edge at x-1");
    CHECK(max_x == x + 9, "hotspot places the right mask edge at x+9");
    CHECK(min_y == y - 1, "hotspot places the top mask edge at y-1");
    CHECK(max_y == y + 14, "hotspot places the bottom mask edge at y+14");

    flair_cursor_hide();
    free(expected);
    free(fb);
}

static void shield_nesting(void)
{
    const uint32_t bpp = 24u;
    const uint32_t pitch = FB_W * 3u + 8u;
    const size_t size = (size_t)pitch * FB_H;
    uint8_t *fb = (uint8_t *)malloc(size);
    uint8_t *base = (uint8_t *)malloc(size);
    uint8_t *shown = (uint8_t *)malloc(size);

    if (!fb || !base || !shown) exit(2);
    fill_random(fb, size);
    memcpy(base, fb, size);
    flair_cursor_init(fb, pitch, FB_W, FB_H, bpp);
    flair_cursor_show(20, 15);
    memcpy(shown, fb, size);

    flair_cursor_shield();
    CHECK(memcmp(fb, base, size) == 0, "first shield erases the cursor");
    flair_cursor_shield();
    CHECK(memcmp(fb, base, size) == 0, "nested shield remains erased");
    flair_cursor_unshield();
    CHECK(memcmp(fb, base, size) == 0,
          "first unshield does not redraw through the outer shield");
    flair_cursor_unshield();
    CHECK(memcmp(fb, shown, size) == 0,
          "final unshield redraws the cursor byte-identically");
    flair_cursor_hide();
    CHECK(memcmp(fb, base, size) == 0,
          "hide after nested shield cycle restores the original surface");

    free(shown);
    free(base);
    free(fb);
}

/* The Windows 3.1 hourglass, from VGA.DRV: 32 x 32 cells ('#' black, 'o'
 * white, '.' clear, '^' inverted) and the hotspot. 0 on success. */
static unsigned rd16(const uint8_t *p) { return (unsigned)p[0] | (unsigned)p[1] << 8; }
static uint32_t rd32(const uint8_t *p) { return rd16(p) | (uint32_t)rd16(p + 2) << 16; }
static int win31_wait_cursor(const char *path, char cells[32][32], int *hx, int *hy)
{
    static uint8_t b[1 << 17];
    FILE *f = fopen(path, "rb");
    size_t n;
    if (!f) { perror(path); return 1; }
    n = fread(b, 1, sizeof b, f);
    fclose(f);
    if (n < 0x40) return 1;
    size_t ne = rd16(b + 0x3C);
    if (ne + 0x26 > n || b[ne] != 'N' || b[ne + 1] != 'E') return 1;
    size_t rt = ne + rd16(b + ne + 0x24), p = rt + 2;
    unsigned shift = rd16(b + rt);
    size_t group = 0, group_len = 0;
    /* Twice: find the group, then the cursor it names. */
    unsigned want_type = 0x800Cu, want_id = 0x8000u | 32514u;
    for (int pass = 0; pass < 2; pass++) {
        size_t found = 0, len = 0;
        p = rt + 2;
        while (p + 8 <= n && rd16(b + p)) {
            unsigned type = rd16(b + p), count = rd16(b + p + 2);
            p += 8;
            for (unsigned i = 0; i < count && p + 12 <= n; i++, p += 12)
                if (type == want_type && rd16(b + p + 6) == want_id) {
                    found = (size_t)rd16(b + p) << shift;
                    len = (size_t)rd16(b + p + 2) << shift;
                }
        }
        if (!found || found + len > n) return 1;
        if (pass == 0) {
            group = found; group_len = len;
            /* CURSORDIR: reserved, type 2, count; first entry's id at +12 */
            if (group_len < 20 || rd16(b + group + 2) != 2 || rd16(b + group + 4) < 1) return 1;
            want_type = 0x8001u; want_id = 0x8000u | rd16(b + group + 6 + 12);
        } else {
            const uint8_t *c = b + found;
            uint32_t hs = rd32(c + 4);
            if (rd32(c + 8) != 32 || rd32(c + 12) != 64 || rd16(c + 18) != 1) return 1;
            *hx = (int)rd16(c); *hy = (int)rd16(c + 2);
            const uint8_t *xr = c + 4 + hs + 8, *an = xr + 128;
            if ((size_t)(an + 128 - b) > n) return 1;
            for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++) {
                int r = 31 - y, bit = 7 - x % 8;
                int a = an[r * 4 + x / 8] >> bit & 1, o = xr[r * 4 + x / 8] >> bit & 1;
                cells[y][x] = a ? (o ? '^' : '.') : (o ? 'o' : '#');
            }
        }
    }
    return 0;
}

static void busy_is_the_windows_hourglass(const char *driver)
{
    char cells[32][32];
    int hx = 0, hy = 0;
    enum { W = 64, H = 64, X = 32, Y = 32 };
    memset(cells, '.', sizeof cells);
    static uint32_t fb[W * H];
    CHECK(win31_wait_cursor(driver, cells, &hx, &hy) == 0,
          "VGA.DRV yields its OCR_WAIT cursor");
    for (int i = 0; i < W * H; i++) fb[i] = 0x123456u;
    flair_cursor_init(fb, W * 4u, W, H, 32);
    flair_cursor_show(X, Y);
    flair_cursor_set_busy(1);
    int differences = 0, opaque = 0, outside = 0;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        int cx = x - X + hx, cy = y - Y + hy;
        char want = (cx >= 0 && cx < 32 && cy >= 0 && cy < 32) ? cells[cy][cx] : '.';
        uint32_t got = fb[y * W + x];
        int ok = want == '#' ? got == 0u : want == 'o' ? got == 0xFFFFFFu :
                 want == '.' ? got == 0x123456u : 0;
        differences += !ok;
        opaque += want == '#' || want == 'o';
        outside += !(cx >= 0 && cx < 32 && cy >= 0 && cy < 32) && got != 0x123456u;
    }
    printf("busy cursor vs Windows 3.1 OCR_WAIT: %d differing cells of %d (%d opaque), zero tolerance\n",
           differences, W * H, opaque);
    CHECK(opaque > 0 && differences == 0,
          "the busy cursor is the Windows 3.1 hourglass, every black/white/clear cell at its hotspot");
    CHECK(outside == 0, "nothing is drawn outside the Windows cursor's 32 x 32 cell");
    flair_cursor_set_busy(0);
    flair_cursor_hide();
    int bad = 0;
    for (int i = 0; i < W * H; i++) bad |= fb[i] != 0x123456u;
    CHECK(!bad, "the taller busy cursor erases without trails");
}

static void move_restores_old_site(void)
{
    const uint32_t bpp = 32u;
    const uint32_t pitch = FB_W * 4u + 8u;
    const size_t size = (size_t)pitch * FB_H;
    uint8_t *fb = (uint8_t *)malloc(size);
    uint8_t *base = (uint8_t *)malloc(size);
    uint8_t *expected = (uint8_t *)malloc(size);

    if (!fb || !base || !expected) exit(2);
    fill_random(fb, size);
    memcpy(base, fb, size);
    memcpy(expected, fb, size);
    reference_draw(expected, pitch, bpp, FB_W, FB_H, 32, 22);

    flair_cursor_init(fb, pitch, FB_W, FB_H, bpp);
    flair_cursor_show(8, 8);
    flair_cursor_move(32, 22);
    CHECK(memcmp(fb, expected, size) == 0,
          "move restores the old site and draws only at the new site");
    flair_cursor_hide();
    CHECK(memcmp(fb, base, size) == 0,
          "hide after move restores the whole buffer byte-identically");

    free(expected);
    free(base);
    free(fb);
}

int main(int argc, char **argv)
{
    char cells[256];
    if (argc != 4) {
        fprintf(stderr, "usage: %s s8_alert_modal.png s8_desktop_menubar.png VGA.DRV\n", argv[0]);
        return 2;
    }
    if (cursor_capture_cells(argv[1], argv[2], cells)) return 2;
    for (int row = 0; row < 16; row++) {
        for (int col = 0; col < 16; col++) {
            char cell = cells[row * 16 + col];
            if (cell == '#') golden_data[row] |= (uint16_t)(0x8000u >> col);
            if (cell != '.') golden_mask[row] |= (uint16_t)(0x8000u >> col);
        }
    }
    property_show_hide();
    canonical_golden_and_hotspot();
    shield_nesting();
    move_restores_old_site();
    busy_is_the_windows_hourglass(argv[3]);
    /* PRD Appendix A hourglass pixels; retained from the legacy film host
     * gate's BUSY_HOURGLASS and BUSY_RESTORE legs: the end caps' corners
     * and the neck's outline, 13 rows above and 7 left of the hotspot. */
    {
        uint32_t fb[40 * 40];
        for (int i = 0; i < 40 * 40; i++) fb[i] = 0x123456;
        flair_cursor_init(fb, 160, 40, 40, 32);
        flair_cursor_show(20, 20);
        flair_cursor_set_busy(1);
        CHECK(fb[7 * 40 + 13] == 0 && fb[7 * 40 + 27] == 0 &&
              fb[33 * 40 + 13] == 0 && fb[20 * 40 + 18] == 0 &&
              fb[20 * 40 + 20] == 0xFFFFFFu,
              "Saving selects the hourglass at hotspot 13,7");
        flair_cursor_shield();
        flair_cursor_set_busy(0);
        flair_cursor_unshield();
        CHECK(fb[7 * 40 + 13] == 0x123456 && fb[33 * 40 + 13] == 0x123456,
              "changing shape restores the previous save-under");
        flair_cursor_hide();
        int bad = 0;
        for (int i = 0; i < 40 * 40; i++) bad |= fb[i] != 0x123456;
        CHECK(!bad, "busy cursor leaves no trails");
    }
    return TEST_SUMMARY("test_cursor");
}
