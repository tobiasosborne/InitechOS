/*
 * kernel/tests/test_console.c -- host blit-math oracle for the LFB text console.
 *
 * FACTORY host test (the repository contract: factory is C, libc OK on the host).
 * Reuses the seed test_assert.h idiom (CHECK / TEST_HARNESS / TEST_SUMMARY) so
 * the binary exits NON-ZERO on any failed check (the repository contract -- never false-green).
 *
 * This is the RED->GREEN gate for kernel/console.c::console_draw_glyph (the
 * load-bearing pixel math) and the cursor/wrap/scroll logic. The SAME
 * console.c compiles freestanding in the kernel and hosted here; the host
 * allocates a fake framebuffer (640x480) + a fake boot_info pointing at it, and
 * a fake font with hand-defined synthetic glyphs (solid / empty / single-bit).
 *
 * Ref (the repository contract): docs/research/boot-to-text-ground-truth.md Sec 1.2 (glyph
 *   format: MSB=0x80=leftmost pixel, set bit = ink); Sec 5 Risk 2 (bpp 32/24
 *   packing; pixel addr = lfb + y*pitch + x*(bpp/8)); kernel/console.h.
 *
 * Asserted properties:
 *   - solid glyph at (col,row) inks exactly 8x16 pixels, with the spacing
 *     and neighboring pixels left in the background color;
 *   - empty glyph leaves the cell all-bg;
 *   - a single-bit row (0x80) inks ONLY the leftmost pixel (MSB-left
 *     correctness -- the classic flipped-bit bug);
 *   - putc advances the cursor; '\n' -> next row, col 0; wrap at col 80;
 *     scroll at row 25 (content moves up one cell row, last row cleared);
 *   - 24bpp packing inks the right B,G,R triples.
 *
 * ASCII-clean (the repository contract). No timestamps (the repository contract). The fake framebuffer is
 * heap-allocated (host only); console.c itself never allocates.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "test_assert.h"   /* seed/, on -Iseed         */
#include "console.h"       /* os/initechdos/, on -Ios/initechdos */

TEST_HARNESS();

#define FB_W 640
#define FB_H 480

#define VBE_ROW_HEIGHT 19u

static uint32_t vbe_row_y(uint32_t row)
{
    return 2u + row * VBE_ROW_HEIGHT;
}

/* boot_info addresses are uint32_t (the 32-bit artifact's physical addresses).
 * This host harness may be 64-bit, where a heap/global pointer does NOT fit in
 * uint32_t. Allocate the fake framebuffer/font in the low 4 GiB (MAP_32BIT) so
 * (uint32_t)(uintptr_t)p round-trips losslessly -- mirroring the artifact's
 * world where every LFB/font address is < 4 GiB. Falls back to a low fixed-hint
 * mmap if MAP_32BIT is unavailable (the repository contract -- abort the test, never false-green
 * on a truncated pointer). */
static void *alloc_low(size_t n)
{
    void *p = MAP_FAILED;
#ifdef MAP_32BIT
    p = mmap(NULL, n, PROT_READ | PROT_WRITE,
             MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
#endif
    if (p == MAP_FAILED) {
        return NULL;
    }
    if ((uintptr_t)p > 0xFFFFFFFFu) {
        munmap(p, n);
        return NULL;
    }
    return p;
}

/* Synthetic glyph codes in the fake font. */
#define GLYPH_SOLID  'S'   /* sixteen 0xFF rows  -> full 8x16 ink */
#define GLYPH_EMPTY  'E'   /* sixteen 0x00 rows  -> all bg        */
#define GLYPH_LEFT   'L'   /* sixteen 0x80 rows  -> leftmost px   */

/* Build a 4096-byte font with the three synthetic glyphs; everything else 0. */
static void build_font(uint8_t font[CONSOLE_FONT_BYTES])
{
    memset(font, 0, CONSOLE_FONT_BYTES);
    for (int r = 0; r < CONSOLE_GLYPH_H; r++) {
        font[(unsigned)GLYPH_SOLID * CONSOLE_GLYPH_H + r] = 0xFF;
        font[(unsigned)GLYPH_EMPTY * CONSOLE_GLYPH_H + r] = 0x00;
        font[(unsigned)GLYPH_LEFT  * CONSOLE_GLYPH_H + r] = 0x80;
        font[0xB1 * CONSOLE_GLYPH_H + r] = (r % 2 == 0) ? 0xAA : 0x55;
    }
}

/* Make a boot_info pointing at a host buffer. */
static boot_info_t make_bi(void *fb, uint32_t bpp, void *font)
{
    boot_info_t bi;
    bi.lfb_addr   = (uint32_t)(uintptr_t)fb;
    bi.lfb_bpp    = bpp;
    bi.lfb_pitch  = (uint32_t)FB_W * (bpp / 8u);
    bi.lfb_width  = FB_W;
    bi.lfb_height = FB_H;
    bi.font_addr  = (uint32_t)(uintptr_t)font;
    return bi;
}

/* Read a pixel as canonical 0x00RRGGBB from a fake framebuffer of given bpp. */
static uint32_t fb_get(const uint8_t *fb, uint32_t pitch, uint32_t bpp,
                       uint32_t x, uint32_t y)
{
    uint32_t bpp_bytes = bpp / 8u;
    uint32_t off = y * pitch + x * bpp_bytes;
    if (bpp == 8) {
        return fb[off];          /* mode 0x13: one byte = a palette index */
    }
    if (bpp == 32) {
        uint32_t d;
        memcpy(&d, fb + off, 4);
        return d & 0x00FFFFFFu; /* drop the X byte */
    }
    /* 24bpp: bytes are B,G,R. */
    return ((uint32_t)fb[off + 2] << 16) |
           ((uint32_t)fb[off + 1] << 8)  |
           ((uint32_t)fb[off + 0]);
}

/* Count fg pixels inside cell (col,row); also check no fg leaked into the
 * 1-pixel border immediately around the cell. */
static void check_solid_cell(console_t *con, const uint8_t *fb, uint32_t col,
                             uint32_t y0, uint32_t row_height, uint32_t fg, uint32_t bg)
{
    uint32_t x0 = col * CONSOLE_CELL_W;
    int inside_fg = 0, inside_bad = 0;

    for (uint32_t dy = 0; dy < CONSOLE_GLYPH_H; dy++) {
        for (uint32_t dx = 0; dx < CONSOLE_CELL_W; dx++) {
            uint32_t px = fb_get(fb, con->pitch, con->bpp, x0 + dx, y0 + dy);
            if (px == fg) inside_fg++;
            else inside_bad++;
        }
    }
    CHECK(inside_fg == CONSOLE_CELL_W * CONSOLE_GLYPH_H,
          "solid glyph inks exactly 8x16 = 128 fg pixels in its cell");
    CHECK(inside_bad == 0, "the solid glyph itself has no non-fg pixels");

    int spacing_bg = 1;
    for (uint32_t dy = CONSOLE_GLYPH_H; dy < row_height; dy++)
        for (uint32_t dx = 0; dx < CONSOLE_CELL_W; dx++)
            if (fb_get(fb, con->pitch, con->bpp, x0 + dx, y0 + dy) != bg)
                spacing_bg = 0;
    CHECK(spacing_bg, "ordinary glyph spacing uses the cell's background");

    /* Neighbor cells must remain bg (no overdraw -- the classic blit bug). The
     * pixel just left of the cell, just right, just above, just below. */
    if (x0 >= 1) {
        CHECK(fb_get(fb, con->pitch, con->bpp, x0 - 1, y0) == bg,
              "no overdraw to the left of the cell");
    }
    CHECK(fb_get(fb, con->pitch, con->bpp, x0 + CONSOLE_CELL_W, y0) == bg,
          "no overdraw to the right of the cell");
    if (y0 >= 1) {
        CHECK(fb_get(fb, con->pitch, con->bpp, x0, y0 - 1) == bg,
              "no overdraw above the cell");
    }
    CHECK(fb_get(fb, con->pitch, con->bpp, x0, y0 + row_height) == bg,
          "no overdraw below the cell");
}

int main(void)
{
    uint8_t *font = alloc_low(CONSOLE_FONT_BYTES);
    CHECK(font != NULL, "alloc fake font in low 4 GiB (MAP_32BIT)");
    if (!font) return TEST_SUMMARY("test_console");
    build_font(font);

    /* ===================== 32bpp path ===================== */
    {
        size_t fb_bytes = (size_t)FB_W * FB_H * 4u;
        uint8_t *fb = alloc_low(fb_bytes);
        CHECK(fb != NULL, "alloc 32bpp fake framebuffer in low 4 GiB");
        if (!fb) return TEST_SUMMARY("test_console");

        boot_info_t bi = make_bi(fb, 32, font);
        console_t con;
        int rc = console_init(&con, &bi);
        CHECK(rc == CONSOLE_OK, "console_init OK on a valid 32bpp boot_info");

        uint32_t fg = con.fg, bg = con.bg;

        /* After init the whole framebuffer is bg. */
        CHECK(fb_get(fb, con.pitch, con.bpp, 0, 0) == bg,
              "init clears (0,0) to bg");
        CHECK(fb_get(fb, con.pitch, con.bpp, FB_W - 1, FB_H - 1) == bg,
              "init clears the last pixel to bg");

        /* --- solid glyph boundary correctness at an interior cell --- */
        console_draw_glyph(&con, 3, 2, GLYPH_SOLID, fg, bg);
        check_solid_cell(&con, fb, 3, vbe_row_y(2), VBE_ROW_HEIGHT, fg, bg);

        /* A synthetic checkerboard alternates through all three extra lines. */
        console_draw_glyph(&con, 0, 0, 0xB1, fg, bg);
        CHECK(fb_get(fb, con.pitch, con.bpp, 0, 18) == fg &&
              fb_get(fb, con.pitch, con.bpp, 0, 19) == bg &&
              fb_get(fb, con.pitch, con.bpp, 0, 20) == fg,
              "CP437 shade continues alternating past the glyph");

        /* --- empty glyph leaves the cell all bg --- */
        console_draw_glyph(&con, 5, 4, GLYPH_EMPTY, fg, bg);
        {
            int allbg = 1;
            for (uint32_t dy = 0; dy < VBE_ROW_HEIGHT; dy++)
                for (uint32_t dx = 0; dx < CONSOLE_CELL_W; dx++)
                    if (fb_get(fb, con.pitch, con.bpp, 5*CONSOLE_CELL_W+dx,
                               vbe_row_y(4) + dy) != bg) allbg = 0;
            CHECK(allbg, "empty glyph leaves its cell all bg");
        }

        /* --- single-bit (0x80) row inks ONLY the leftmost pixel (MSB-left) --- */
        console_draw_glyph(&con, 7, 6, GLYPH_LEFT, fg, bg);
        {
            uint32_t x0 = 7 * CONSOLE_CELL_W, y0 = vbe_row_y(6);
            CHECK(fb_get(fb, con.pitch, con.bpp, x0 + 0, y0) == fg,
                  "0x80 row inks the LEFTMOST pixel (col 0)");
            int rest_bg = 1;
            for (uint32_t dx = 1; dx < CONSOLE_CELL_W; dx++)
                if (fb_get(fb, con.pitch, con.bpp, x0 + dx, y0) != bg) rest_bg = 0;
            CHECK(rest_bg, "0x80 row leaves columns 1..7 bg (MSB-left correctness)");
        }

        /* --- cursor: putc advances col; '\n' -> next row col 0 --- */
        con.cur_col = 0; con.cur_row = 0;
        console_putc(&con, (char)GLYPH_SOLID);
        CHECK(con.cur_col == 1 && con.cur_row == 0, "putc advances cursor col by 1");
        console_putc(&con, '\n');
        CHECK(con.cur_col == 0 && con.cur_row == 1, "'\\n' -> col 0, next row");

        /* --- wrap at col 80 --- */
        con.cur_col = CONSOLE_COLS - 1; con.cur_row = 3;
        console_putc(&con, (char)GLYPH_SOLID);
        CHECK(con.cur_col == 0 && con.cur_row == 4,
              "writing the last column wraps to col 0 of the next row");

        /* --- scroll at the last row: a sentinel cell moves up by one row --- */
        /* ESC[=7l state: IBM DOS 3.30 TR 80X0945 p. 3-16, "characters past
         * end-of-line are thrown away"; row 24 fills without scrolling. */
        con.nowrap = 1;
        con.cur_col = 0; con.cur_row = CONSOLE_ROWS - 1;
        console_set_cursor(&con, 0u, 0u);
        console_putc(&con, 'T');
        console_set_cursor(&con, CONSOLE_ROWS - 1, 0u);
        for (int i = 0; i < CONSOLE_COLS; i++) console_putc(&con, (char)GLYPH_SOLID);
        CHECK(con.cur_row == CONSOLE_ROWS - 1 && con.cur_col == CONSOLE_COLS - 1,
              "nowrap: 80 chars on row 24 leave the cursor at 24,79");
        CHECK(con.cells[0] == (uint8_t)'T', "nowrap: row 0 did not scroll");
        CHECK(con.cells[(CONSOLE_ROWS*CONSOLE_COLS - 1u)*2u] == (uint8_t)GLYPH_SOLID,
              "nowrap: the last cell holds the written glyph");
        console_putc(&con, 'Q');
        CHECK(con.cells[(CONSOLE_ROWS*CONSOLE_COLS - 1u)*2u] == (uint8_t)GLYPH_SOLID &&
              con.cur_col == CONSOLE_COLS - 1, "nowrap: a character past end-of-line is thrown away");
        console_set_cursor(&con, CONSOLE_ROWS - 1, CONSOLE_COLS - 1);
        console_putc(&con, 'R');
        CHECK(con.cells[(CONSOLE_ROWS*CONSOLE_COLS - 1u)*2u] == (uint8_t)'R',
              "nowrap: a cursor move makes the last column writable again");
        console_set_cursor(&con, CONSOLE_ROWS - 1, CONSOLE_COLS - 4);
        console_putc(&con, '\t');
        CHECK(con.cur_row == CONSOLE_ROWS - 1 && con.cur_col == CONSOLE_COLS - 1 &&
              con.cells[0] == (uint8_t)'T', "nowrap: TAB past the last stop clamps, no scroll");
        con.nowrap = 0;
        con.past_end = 0;
        console_clear(&con);
        /* Put a solid sentinel at row 24, col 0; then a '\n' on row 24 must
         * scroll, leaving the sentinel content now at row 23. */
        con.cur_col = 0; con.cur_row = CONSOLE_ROWS - 1;     /* row 24 */
        console_putc(&con, (char)GLYPH_SOLID);               /* draw at (0,24) */
        CHECK(con.cur_col == 1 && con.cur_row == CONSOLE_ROWS - 1,
              "putc on last row advances col without scrolling yet");
        /* Verify the sentinel is at row 24 before scroll. */
        CHECK(fb_get(fb, con.pitch, con.bpp, 0, vbe_row_y(CONSOLE_ROWS - 1)) == fg,
              "sentinel inked at row 24 cell origin before scroll");
        con.cur_col = 0;
        console_putc(&con, '\n');   /* on last row -> scroll, stay on row 24 */
        CHECK(con.cur_row == CONSOLE_ROWS - 1 && con.cur_col == 0,
              "'\\n' on last row scrolls and stays on the last row");
        /* The sentinel that was at row 24 is now at row 23. */
        CHECK(fb_get(fb, con.pitch, con.bpp, 0, vbe_row_y(CONSOLE_ROWS - 2)) == fg,
              "after scroll, the row-24 sentinel content moved up to row 23");
        /* And the last row is now cleared to bg at that pixel. */
        CHECK(fb_get(fb, con.pitch, con.bpp, 0, vbe_row_y(CONSOLE_ROWS - 1)) == bg,
              "after scroll, the last text row is cleared to bg");

        munmap(fb, fb_bytes);
    }

    /* ===================== 24bpp path ===================== */
    {
        size_t fb_bytes = (size_t)FB_W * FB_H * 3u;
        uint8_t *fb = alloc_low(fb_bytes);
        CHECK(fb != NULL, "alloc 24bpp fake framebuffer in low 4 GiB");
        if (!fb) return TEST_SUMMARY("test_console");

        boot_info_t bi = make_bi(fb, 24, font);
        console_t con;
        int rc = console_init(&con, &bi);
        CHECK(rc == CONSOLE_OK, "console_init OK on a valid 24bpp boot_info");
        CHECK(con.bytes_per_pixel == 3, "24bpp -> 3 bytes per pixel");

        uint32_t fg = con.fg, bg = con.bg;

        /* Solid glyph inks the right BGR triples in 24bpp. */
        console_draw_glyph(&con, 2, 1, GLYPH_SOLID, fg, bg);
        {
            uint32_t x0 = 2 * CONSOLE_CELL_W, y0 = vbe_row_y(1);
            uint32_t off = y0 * con.pitch + x0 * 3u;
            /* fg canonical is 0x00RRGGBB; stored bytes must be B,G,R. */
            CHECK(fb[off + 0] == (uint8_t)(fg & 0xFF),       "24bpp B byte == fg blue");
            CHECK(fb[off + 1] == (uint8_t)((fg >> 8) & 0xFF), "24bpp G byte == fg green");
            CHECK(fb[off + 2] == (uint8_t)((fg >> 16) & 0xFF),"24bpp R byte == fg red");
            CHECK(fb_get(fb, con.pitch, con.bpp, x0, y0) == fg,
                  "24bpp solid pixel reads back as fg");
        }
        /* MSB-left in 24bpp too. */
        console_draw_glyph(&con, 4, 3, GLYPH_LEFT, fg, bg);
        {
            uint32_t x0 = 4 * CONSOLE_CELL_W, y0 = vbe_row_y(3);
            CHECK(fb_get(fb, con.pitch, con.bpp, x0, y0) == fg,
                  "24bpp 0x80 row inks leftmost pixel");
            CHECK(fb_get(fb, con.pitch, con.bpp, x0 + 1, y0) == bg,
                  "24bpp 0x80 row leaves col 1 bg");
        }

        munmap(fb, fb_bytes);
    }

    /* ============ 8bpp mode-0x13 fallback path (320x200) ============ */
    /* The standard-VGA fallback (initech-6pj): a 320x200x256 LINEAR framebuffer
     * where each byte is a palette index. Verifies bpp=8 acceptance, the
     * resolution-derived 40x12 cell grid (vs 80x25 for the 640x480 LFB), index
     * rendering, MSB-left correctness, and scroll -- all on the real fallback
     * geometry so a wrong cols/rows would overrun this exact-size buffer. */
    {
        const uint32_t W8 = 320, H8 = 200;
        size_t fb_bytes = (size_t)W8 * H8 * 1u;
        uint8_t *fb = alloc_low(fb_bytes);
        CHECK(fb != NULL, "alloc 8bpp 320x200 fake framebuffer in low 4 GiB");
        if (!fb) return TEST_SUMMARY("test_console");

        boot_info_t bi;
        bi.lfb_addr   = (uint32_t)(uintptr_t)fb;
        bi.lfb_bpp    = 8;
        bi.lfb_pitch  = W8;            /* 1 byte/pixel */
        bi.lfb_width  = W8;
        bi.lfb_height = H8;
        bi.font_addr  = (uint32_t)(uintptr_t)font;

        console_t con;
        int rc = console_init(&con, &bi);
        CHECK(rc == CONSOLE_OK, "console_init OK on a valid 8bpp boot_info");
        CHECK(con.bytes_per_pixel == 1, "8bpp -> 1 byte per pixel");
        CHECK(con.cols == 40, "320px wide -> 40 cell columns (320/8)");
        CHECK(con.rows == 12, "200px tall -> 12 cell rows (200/16)");
        CHECK(con.fg == CONSOLE_FG_IDX, "8bpp fg bound to CONSOLE_FG_IDX (palette index)");
        CHECK(con.bg == CONSOLE_BG_IDX, "8bpp bg bound to CONSOLE_BG_IDX (palette index)");

        uint32_t fg = con.fg, bg = con.bg;

        /* init clears to the bg index everywhere. */
        CHECK(fb_get(fb, con.pitch, con.bpp, 0, 0) == bg,
              "8bpp init clears (0,0) to bg index");
        CHECK(fb_get(fb, con.pitch, con.bpp, W8 - 1, H8 - 1) == bg,
              "8bpp init clears the last pixel to bg index");

        /* solid glyph at an interior cell inks fg index, no overdraw. */
        console_draw_glyph(&con, 3, 2, GLYPH_SOLID, fg, bg);
        check_solid_cell(&con, fb, 3, 2 * 16, 16, fg, bg);

        /* MSB-left: 0x80 row inks only the leftmost pixel. */
        console_draw_glyph(&con, 5, 4, GLYPH_LEFT, fg, bg);
        {
            uint32_t x0 = 5 * CONSOLE_CELL_W, y0 = 4 * CONSOLE_GLYPH_H;
            CHECK(fb_get(fb, con.pitch, con.bpp, x0, y0) == fg,
                  "8bpp 0x80 row inks leftmost pixel (index)");
            CHECK(fb_get(fb, con.pitch, con.bpp, x0 + 1, y0) == bg,
                  "8bpp 0x80 row leaves col 1 bg (MSB-left)");
        }

        /* scroll: sentinel on the last row moves up one cell row. */
        con.cur_col = 0; con.cur_row = con.rows - 1;
        console_putc(&con, (char)GLYPH_SOLID);
        CHECK(fb_get(fb, con.pitch, con.bpp, 0, (con.rows-1)*CONSOLE_GLYPH_H) == fg,
              "8bpp sentinel inked at last row before scroll");
        con.cur_col = 0;
        console_putc(&con, '\n');
        CHECK(con.cur_row == con.rows - 1 && con.cur_col == 0,
              "8bpp '\\n' on last row scrolls and stays on the last row");
        CHECK(fb_get(fb, con.pitch, con.bpp, 0, (con.rows-2)*CONSOLE_GLYPH_H) == fg,
              "8bpp after scroll, last-row sentinel moved up one row");
        CHECK(fb_get(fb, con.pitch, con.bpp, 0, (con.rows-1)*CONSOLE_GLYPH_H) == bg,
              "8bpp after scroll, last text row cleared to bg index");

        munmap(fb, fb_bytes);
    }

    /* ===================== fail-loud init guards ===================== */
    {
        /* A valid-looking bi whose error fields we mutate; lfb_addr/font_addr
         * point at the low-memory font buffer (only the guard fields matter --
         * each bad case returns before any framebuffer write). */
        boot_info_t bi = make_bi(font, 32, font);
        console_t con;

        CHECK(console_init(NULL, &bi) == CONSOLE_ERR_NULL, "NULL console -> ERR_NULL");
        CHECK(console_init(&con, NULL) == CONSOLE_ERR_NULL, "NULL boot_info -> ERR_NULL");

        boot_info_t bad = bi; bad.lfb_addr = 0;
        CHECK(console_init(&con, &bad) == CONSOLE_ERR_ADDR, "lfb_addr 0 -> ERR_ADDR");

        bad = bi; bad.lfb_bpp = 16;
        CHECK(console_init(&con, &bad) == CONSOLE_ERR_BPP, "bpp 16 -> ERR_BPP");

        bad = bi; bad.font_addr = 0;
        CHECK(console_init(&con, &bad) == CONSOLE_ERR_FONT, "font_addr 0 -> ERR_FONT");

        /* bcg.11: degenerate geometry must be rejected, not silently accepted.
         * (Each returns before any framebuffer write, so fb=font is safe here.) */
        bad = bi; bad.lfb_width = 0;
        CHECK(console_init(&con, &bad) == CONSOLE_ERR_GEOMETRY, "width 0 -> ERR_GEOMETRY");
        bad = bi; bad.lfb_height = 0;
        CHECK(console_init(&con, &bad) == CONSOLE_ERR_GEOMETRY, "height 0 -> ERR_GEOMETRY");
        bad = bi; bad.lfb_pitch = 0;
        CHECK(console_init(&con, &bad) == CONSOLE_ERR_GEOMETRY, "pitch 0 -> ERR_GEOMETRY");
        bad = bi; bad.lfb_pitch = bi.lfb_width * (bi.lfb_bpp / 8u) - 1u;
        CHECK(console_init(&con, &bad) == CONSOLE_ERR_GEOMETRY,
              "pitch < width*bpp -> ERR_GEOMETRY");
    }

    /* ===================== padded-pitch path (bcg.11) ===================== *
     * Bochs/86Box modes can give a pitch LARGER than width*bpp (scanline
     * padding). The blit must use `pitch`, not width*bpp, for the row stride.
     * Build a 32bpp fb with 64 padding bytes per scanline; assert a glyph lands
     * on the correct scanline and the padding gap stays untouched. */
    {
        uint32_t bpp = 32u, bpx = bpp / 8u;
        uint32_t pad = 64u;
        uint32_t pitch = (uint32_t)FB_W * bpx + pad;
        size_t fb_bytes = (size_t)pitch * FB_H;
        uint8_t *fb = alloc_low(fb_bytes);
        CHECK(fb != NULL, "alloc padded-pitch framebuffer");
        if (fb) {
            boot_info_t bi;
            bi.lfb_addr   = (uint32_t)(uintptr_t)fb;
            bi.lfb_bpp    = bpp;
            bi.lfb_pitch  = pitch;
            bi.lfb_width  = FB_W;
            bi.lfb_height = FB_H;
            bi.font_addr  = (uint32_t)(uintptr_t)font;

            console_t con;
            int rc = console_init(&con, &bi);
            CHECK(rc == CONSOLE_OK, "console_init OK on a padded-pitch boot_info");
            CHECK(con.pitch == pitch, "console honors the padded pitch (not width*bpp)");

            uint32_t fg = con.fg, bg = con.bg;
            /* fb_get inside check_solid_cell uses con.pitch -- a width*bpp stride
             * in console.c would put the glyph on the wrong scanline and fail. */
            console_draw_glyph(&con, 3, 2, GLYPH_SOLID, fg, bg);
            check_solid_cell(&con, fb, 3, vbe_row_y(2), VBE_ROW_HEIGHT, fg, bg);

            /* The padding past `width` on a glyph scanline must be untouched
             * (still zero): a stride bug would scribble bg/ink into it. */
            {
                uint32_t row = vbe_row_y(2);              /* a glyph scanline */
                size_t   pad_off = (size_t)row * pitch + (size_t)FB_W * bpx;
                int      pad_clean = 1;
                for (uint32_t i = 0; i < pad; i++)
                    if (fb[pad_off + i] != 0) pad_clean = 0;
                CHECK(pad_clean, "scanline padding past width is left untouched");
            }
            munmap(fb, fb_bytes);
        }
    }

    /* ============ ANSI.SYS console extensions (beads initech-p96i) ============
     * console_set_attr / console_set_cursor / console_get_cursor /
     * console_erase_line / console_erase_display, and the LOAD-BEARING claim:
     * the cur_fg/cur_bg DEFAULT path is pixel-identical to drawing with fg/bg
     * (the repository contract -- the no-ANSI rendering must not change). 32bpp path. */
    {
        size_t fb_bytes = (size_t)FB_W * FB_H * 4u;
        uint8_t *fb = alloc_low(fb_bytes);
        CHECK(fb != NULL, "alloc 32bpp fb for ANSI console-extension tests");
        if (fb) {
            boot_info_t bi = make_bi(fb, 32, font);
            console_t con;
            int rc = console_init(&con, &bi);
            CHECK(rc == CONSOLE_OK, "console_init OK (ANSI-ext block)");

            uint32_t fg = con.fg, bg = con.bg;

            /* --- default-attribute pixel identity --- */
            CHECK(con.cur_fg == con.fg && con.cur_bg == con.bg,
                  "init: cur_fg/cur_bg default EQUAL to fg/bg (the repository contract pixel-identity)");
            /* A glyph drawn via console_putc (which uses cur_fg/cur_bg) is the
             * SAME pixels as one drawn with fg/bg explicitly. */
            con.cur_row = 1; con.cur_col = 1;
            console_putc(&con, (char)GLYPH_SOLID);
            check_solid_cell(&con, fb, 1, vbe_row_y(1), VBE_ROW_HEIGHT, fg, bg);

            /* --- console_set_cursor clamps to the grid --- */
            console_set_cursor(&con, 4, 9);
            CHECK(con.cur_row == 4 && con.cur_col == 9, "set_cursor lands at (4,9)");
            console_set_cursor(&con, 9999, 9999);
            CHECK(con.cur_row == con.rows - 1 && con.cur_col == con.cols - 1,
                  "set_cursor clamps an out-of-range target to the last cell");
            /* Real III+ at-to-b/TE: off-page cursor carries through SAVE and
             * RESTORE; drawing, erase and blink must not touch even the spare
             * framebuffer scanlines below the text band (the repository contract). */
            {
                uint8_t page[CONSOLE_PAGE_BYTES], after[CONSOLE_PAGE_BYTES];
                console_set_cursor(&con,con.rows,0);
                CHECK(con.cur_row==con.rows && con.cur_col==0,"BIOS off-grid cursor retained");
                console_save_page(&con,page);
                uint32_t before=0,now=0;
                for(uint32_t j=0;j<con.pitch*con.height;j++) before=before*33u+fb[j];
                console_cursor_wait(&con,0,1);
                console_draw_glyph(&con,0,con.rows,GLYPH_SOLID,con.fg,con.bg);
                console_erase_line(&con,2);
                console_putc(&con,'X');
                for(uint32_t j=0;j<con.pitch*con.height;j++) now=now*33u+fb[j];
                CHECK(before==now && !con.cursor_on,"off-grid draw/erase/blink never index framebuffer");
                console_save_page(&con,after);
                CHECK(!memcmp(page,after,CONSOLE_PAGE_BYTES-2),"off-grid putc never indexes page");
                console_restore_page(&con,page);
                CHECK(con.cur_row==con.rows && con.cur_col==0,"page restore retains row 25");
                page[2*(2*CONSOLE_COLS+3)]=GLYPH_SOLID;
                page[2*(2*CONSOLE_COLS+3)+1]=7;
                console_update_page(&con,page);
                CHECK(con.cur_row==con.rows && con.cur_col==0,"page update retains row 25");
                console_save_page(&con,after);
                CHECK(!memcmp(page,after,sizeof page),"page update preserves exact cells and attributes");
                CHECK(fb_get(fb,con.pitch,con.bpp,3*8,vbe_row_y(2))==con.fg,"page update paints the changed solid cell");
                uint32_t visible=fb_get(fb,con.pitch,con.bpp,3*8,vbe_row_y(2));
                console_update_page(&con,page);
                CHECK(fb_get(fb,con.pitch,con.bpp,3*8,vbe_row_y(2))==visible,"repeated page update leaves stable pixels");
            }

            /* --- console_get_cursor reads it back --- */
            {
                uint32_t r = 99, c = 99;
                console_set_cursor(&con, 7, 3);
                console_get_cursor(&con, &r, &c);
                CHECK(r == 7 && c == 3, "get_cursor reads back the set position");
            }

            /* --- console_set_attr: default 0x07 maps back to fg/bg (seafoam) --- */
            console_set_attr(&con, 0x47u);   /* some non-default attr first */
            console_set_attr(&con, 0x07u);   /* ANSI default / ESC[0m */
            CHECK(con.cur_fg == con.fg && con.cur_bg == con.bg,
                  "set_attr(0x07) restores the console default ink/paper (seafoam-safe)");

            /* --- console_set_attr: bright red (CGA attr 0x0C) gives a red ink --- */
            console_set_attr(&con, 0x0Cu);   /* fg nibble 0x0C = bright red */
            {
                uint32_t want = console_pack_rgb(con.bpp, 0xFF, 0x55, 0x55); /* CGA 12 */
                CHECK(con.cur_fg == want,
                      "set_attr(0x0C) sets cur_fg to bright-red (CGA palette 12)");
            }
            /* A glyph now draws in bright red, not the default ink. */
            console_set_cursor(&con, 6, 6);
            console_putc(&con, (char)GLYPH_SOLID);
            {
                uint32_t red = console_pack_rgb(con.bpp, 0xFF, 0x55, 0x55);
                CHECK(fb_get(fb, con.pitch, con.bpp, 6*CONSOLE_CELL_W, vbe_row_y(6)) == red,
                      "a glyph drawn after set_attr(0x0C) is inked bright red");
            }
            console_set_attr(&con, 0x07u);   /* back to default for the erase tests */

            /* --- console_erase_line mode 2: whole current line -> cur_bg --- */
            console_set_cursor(&con, 2, 0);
            for (uint32_t c = 0; c < 10; c++) console_putc(&con, (char)GLYPH_SOLID);
            console_set_cursor(&con, 2, 0);
            console_erase_line(&con, 2);
            {
                int all_bg = 1;
                for (uint32_t c = 0; c < 10; c++)
                    if (fb_get(fb, con.pitch, con.bpp, c*CONSOLE_CELL_W, vbe_row_y(2)) != bg)
                        all_bg = 0;
                CHECK(all_bg, "erase_line(2) clears the whole current row to bg");
            }

            /* --- console_erase_line mode 0: cursor..end-of-line --- */
            console_set_cursor(&con, 3, 0);
            for (uint32_t c = 0; c < 6; c++) console_putc(&con, (char)GLYPH_SOLID);
            console_set_cursor(&con, 3, 3);   /* erase from col 3 to end */
            console_erase_line(&con, 0);
            CHECK(fb_get(fb, con.pitch, con.bpp, 2*CONSOLE_CELL_W, vbe_row_y(3)) == fg,
                  "erase_line(0) leaves cells BEFORE the cursor (col 2) inked");
            CHECK(fb_get(fb, con.pitch, con.bpp, 4*CONSOLE_CELL_W, vbe_row_y(3)) == bg,
                  "erase_line(0) clears cells FROM the cursor (col 4) to end");

            /* --- console_erase_display mode 2: whole screen -> cur_bg --- */
            console_set_cursor(&con, 5, 5);
            console_putc(&con, (char)GLYPH_SOLID);
            console_erase_display(&con, 2);
            CHECK(fb_get(fb, con.pitch, con.bpp, 5*CONSOLE_CELL_W, vbe_row_y(5)) == bg,
                  "erase_display(2) clears the whole screen to bg");

            /* --- erase fills with the CURRENT paper, not the default --- *
             * Set a bright-blue background (CGA attr bg nibble 1 -> 0x10) and
             * erase: the cleared cells must be bright-blue, proving erase honours
             * cur_bg (the ANSI "erase with current attribute" contract). */
            console_set_attr(&con, 0x10u);    /* bg nibble 1 = blue; fg nibble 0 */
            console_set_cursor(&con, 8, 0);
            console_putc(&con, (char)GLYPH_SOLID);
            uint32_t blue = 0x0000AAu;
            CHECK(fb_get(fb, con.pitch, con.bpp, 0, vbe_row_y(8) + 18) == blue,
                  "a non-default background fills the spacing below ink");
            console_set_attr(&con, 0x07u);
            console_erase_line(&con, 2);
            CHECK(fb_get(fb, con.pitch, con.bpp, 0, vbe_row_y(8) + 18) == bg,
                  "erasing a row clears its old spacing to the current background");
            console_set_attr(&con, 0x10u);
            console_erase_line(&con, 2);
            CHECK(fb_get(fb, con.pitch, con.bpp, 0, vbe_row_y(8)) == blue,
                  "erase fills with the current background");

            munmap(fb, fb_bytes);
        }
    }

    munmap(font, CONSOLE_FONT_BYTES);
    return TEST_SUMMARY("test_console");
}
