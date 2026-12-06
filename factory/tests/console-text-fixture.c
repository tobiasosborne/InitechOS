/* Fixtures for console_text (initech-1azxs): a stand-in video BIOS whose
 * 8x16 font has made-up glyphs, and screendumps drawn with them. The
 * decoder must read back the literal text drawn here, whatever the font.
 * Colours: kernel/console.c CONSOLE_FG_* light grey, CONSOLE_BG_* seafoam.
 * Usage: console-text-fixture <out dir>
 * Writes rom.bin, screen.ppm (expected text in tests/console-text.sh),
 * stray.ppm (one pixel neither colour) and cursor2.ppm (two cursors). */
#include <stdio.h>
#include <string.h>

static unsigned char rom[1024 + 256 * 16 + 512];
static unsigned char px[480][640][3];
static const unsigned char fg[3] = {0xC0, 0xC0, 0xC0}, bg[3] = {0x6F, 0xA0, 0x8E};

static unsigned char *glyph(int ch) { return rom + 1024 + ch * 16; }

static void draw(int row, int col, int ch, int cursor)
{
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 8; x++) {
            int ink = (glyph(ch)[y] >> (7 - x)) & 1;
            if (cursor && y >= 14) ink = 1;
            memcpy(px[row * 16 + y][col * 8 + x], ink ? fg : bg, 3);
        }
}

static int save(const char *dir, const char *name)
{
    char path[4096];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) return 1;
    fprintf(f, "P6\n640 480\n255\n");
    fwrite(px, 1, sizeof px, f);
    return fclose(f) != 0;
}

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    /* Junk around the table, then glyphs: 00h and 20h blank, DBh solid,
     * and a distinct made-up pattern for each printable character. */
    for (size_t i = 0; i < sizeof rom; i++) rom[i] = (unsigned char)(i * 7u + 3u);
    for (int ch = 0; ch < 256; ch++)
        for (int y = 0; y < 16; y++)
            glyph(ch)[y] = ch == 0 || ch == 0x20 ? 0
                         : ch == 0xDB ? 0xFF
                         : y < 2 ? 0 : (unsigned char)(ch ^ (y * 0x11));
    char path[4096];
    snprintf(path, sizeof path, "%s/rom.bin", argv[1]);
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(rom, 1, sizeof rom, f) != sizeof rom || fclose(f)) return 1;

    for (int y = 0; y < 480; y++)
        for (int x = 0; x < 640; x++) memcpy(px[y][x], bg, 3);
    static const char *text[] = { "Initech DOS 3.30", "", "A:\\>DIR *.TXT", "A:\\>" };
    for (int r = 0; r < 4; r++)
        for (int c = 0; text[r][c]; c++) draw(r, c, text[r][c], 0);
    draw(24, 79, '~', 0);
    draw(3, 4, ' ', 1);                       /* the cursor on a blank cell */
    if (save(argv[1], "screen.ppm")) return 1;
    draw(2, 4, 'D', 1);                       /* a second cursor is refused */
    if (save(argv[1], "cursor2.ppm")) return 1;
    draw(2, 4, 'D', 0);
    px[40][20][0] = 0x01;                     /* stray pixel in row 3, col 3 */
    return save(argv[1], "stray.ppm");
}
