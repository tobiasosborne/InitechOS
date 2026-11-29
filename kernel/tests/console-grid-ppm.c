/* Read the emulator's P6 screendump independently of the console.
 * initech-vjg2r: 25 rows fill scanlines 2..476 on the 480-line display.
 * CP437 B3h and DBh must carry ink through their spacing rows.
 */
#include <stdio.h>
#include <string.h>

enum { WIDTH = 640, HEIGHT = 480 };
static unsigned char pixels[HEIGHT][WIDTH][3];

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    FILE *f = fopen(argv[1], "rb");
    if (!f) {
        perror(argv[1]);
        return 2;
    }
    unsigned w, h, maxval;
    if (fscanf(f, "P6 %u %u %u", &w, &h, &maxval) != 3 ||
        w != WIDTH || h != HEIGHT || maxval != 255 || fgetc(f) != '\n' ||
        fread(pixels, 1, sizeof pixels, f) != sizeof pixels) {
        fprintf(stderr, "Expected a 640x480 P6 screendump: %s\n", argv[1]);
        fclose(f);
        return 2;
    }
    fclose(f);

    const unsigned char *paper = pixels[10][16];
    int rule_present = 0;
    for (int x = 0; x < 8; x++)
        if (memcmp(pixels[10][x], paper, 3) != 0) rule_present = 1;
    int top = -1, bottom = -1;
    for (int y = 0; y < HEIGHT; y++) {
        if (memcmp(pixels[y][8], paper, 3) == 0) continue;
        if (top == -1) top = y;
        bottom = y;
    }
    int gap = -1;
    for (int y = 2; y <= 476; y++) {
        if (memcmp(pixels[y], pixels[10], 8 * 3) != 0) {
            gap = y;
            break;
        }
    }
    printf("Row 25 block spans scanlines %d..%d (expected 458..476)\n", top, bottom);
    if (!rule_present) fprintf(stderr, "B3h column has no ink\n");
    if (gap >= 0) fprintf(stderr, "B3h column interrupted at scanline %d\n", gap);
    return top != 458 || bottom != 476 || !rule_present || gap >= 0;
}
