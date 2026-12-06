/* ppm_rows.c -- which text cells of an InitechWord window hold any ink.
 *
 * The serial drawing trace leaves out strings that are all blanks, so a
 * row the editor clears cannot be seen there. This reads a binary PPM
 * screendump of the booted image and prints the 24 rows of 76 cells of
 * 8 x 16 pixels starting at (x0, y0): 1 for a cell in which some pixel
 * differs from the row band's top right pixel, else 0.
 * Usage: ppm_rows <file.ppm> <x0> <y0>
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int field(FILE *f)
{
    int c, v = 0;
    do {
        c = getc(f);
        if (c == '#') while (c != '\n' && c != EOF) c = getc(f);
    } while (c == ' ' || c == '\n' || c == '\r' || c == '\t');
    if (c < '0' || c > '9') return -1;
    while (c >= '0' && c <= '9') { v = v * 10 + (c - '0'); c = getc(f); }
    return v;
}

int main(int argc, char **argv)
{
    if (argc != 4) { fprintf(stderr, "usage: ppm_rows file.ppm x0 y0\n"); return 2; }
    FILE *f = fopen(argv[1], "rb");
    if (!f || getc(f) != 'P' || getc(f) != '6') { fprintf(stderr, "ppm_rows: not a P6 file\n"); return 1; }
    int w = field(f), h = field(f), max = field(f);
    if (w <= 0 || h <= 0 || max != 255) { fprintf(stderr, "ppm_rows: bad header\n"); return 1; }
    unsigned char *p = malloc((size_t)w * h * 3);
    if (!p || fread(p, 3, (size_t)w * h, f) != (size_t)w * h) { fprintf(stderr, "ppm_rows: short file\n"); return 1; }
    int x0 = atoi(argv[2]), y0 = atoi(argv[3]);
    if (x0 < 0 || y0 < 0 || x0 + 76 * 8 > w || y0 + 24 * 16 > h) { fprintf(stderr, "ppm_rows: window outside the screen\n"); return 1; }
    for (int r = 0; r < 24; r++) {
        const unsigned char *bg = p + ((size_t)(y0 + r * 16) * w + x0 + 76 * 8 - 1) * 3;
        for (int c = 0; c < 76; c++) {
            int ink = 0;
            for (int y = y0 + r * 16; y < y0 + r * 16 + 16 && !ink; y++)
                for (int x = x0 + c * 8; x < x0 + c * 8 + 8 && !ink; x++)
                    ink = memcmp(p + ((size_t)y * w + x) * 3, bg, 3) != 0;
            putchar(ink ? '1' : '0');
        }
        putchar('\n');
    }
    free(p);
    return 0;
}
