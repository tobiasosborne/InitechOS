/* console.h -- InitechDOS 80x25 LFB text console (the VGA 8x16 ROM font path).
 *
 * beads: initech-yqb ("8x16 text console over the linear framebuffer").
 * Ref:   PRD Sec 5 ("Text: 80x25 rendered by blitting the VGA 8x16 ROM font
 *        into the LFB"); docs/research/boot-to-text-ground-truth.md Sec 1.2
 *        (glyph format: 256 glyphs x 16 bytes, 1 byte/row, MSB=0x80=leftmost
 *        pixel, set bit = ink) + Sec 5 Risk 2 (the blitter MUST branch on
 *        lfb_bpp -- 32 vs 24 -- never assume 32; Bochs/86Box may give 24);
 *        os/initechdos/boot_info.h (the handoff contract). CLAUDE.md, The constitution (oracle
 *        is truth), The constitution (fail loud), The constitution (reproducible), The constitution (ASCII).
 *
 * ARTIFACT code: freestanding (-ffreestanding -nostdlib), <stdint.h> only, no
 * libc, no malloc. The SAME translation unit (console.c) compiles hosted for
 * the factory blit-math oracle (harness reuses test_assert.h) -- so this header
 * is hosted-clean too (stdint only). The console binds the framebuffer params
 * and font pointer from boot_info; all drawing goes through a single
 * bpp-branching glyph blit (the load-bearing pixel math).
 */
#ifndef INITECH_CONSOLE_H
#define INITECH_CONSOLE_H

#include <stdint.h>
#include "boot_info.h"
#include "idt.h"

/* The cell grid is at most 80x25. ROM glyphs are always 8x16 pixels. */
#define CONSOLE_COLS      80
#define CONSOLE_ROWS      25
#define CONSOLE_CELL_W    8
#define CONSOLE_GLYPH_H    16
#define CONSOLE_FONT_GLYPHS 256
#define CONSOLE_FONT_BYTES  (CONSOLE_FONT_GLYPHS * CONSOLE_GLYPH_H) /* 4096 */

/* Return codes (The constitution -- init refuses rather than scribbles on bad input). */
#define CONSOLE_OK         0
#define CONSOLE_ERR_NULL   1  /* NULL console or boot_info                 */
#define CONSOLE_ERR_ADDR   2  /* lfb_addr == 0 (no framebuffer)            */
#define CONSOLE_ERR_BPP    3  /* lfb_bpp not in {8, 24, 32}                */
#define CONSOLE_ERR_FONT   4  /* font_addr == 0 (no font stash)            */
#define CONSOLE_ERR_GEOMETRY 5 /* degenerate dims: width/height 0, or       */
                               /* pitch < width*(bpp/8) (bcg.11)            */

/* 8bpp standard-VGA fallback (initech-6pj): when no VBE LFB is available (e.g.
 * on Bochs, where the BIOS offers no 640x480 linear mode), stage2 falls back to
 * standard VGA mode 0x13 (320x200x256, linear @ 0xA0000). In that mode each
 * framebuffer byte is a PALETTE INDEX, not packed RGB. The console writes these
 * two indices; the kernel programs the VGA DAC so index BG renders as seafoam
 * and index FG as the light-gray ink (the 24/32bpp paths pack RGB directly and
 * ignore these). Ref: docs/research + the Bochs ground-truth (bd memory
 * bochs-boot-solved-initech-6pj). */
#define CONSOLE_BG_IDX     1u   /* seafoam    (kernel programs DAC reg 1)   */
#define CONSOLE_FG_IDX     15u  /* light gray (kernel programs DAC reg 15)  */

/* A packed framebuffer pixel value. For 32bpp it is the XRGB8888 dword
 * (0x00RRGGBB); for 24bpp the low 24 bits hold 0xRRGGBB (stored B,G,R). The
 * pack helper produces the right value for the bound bpp; the blit writes it
 * per the bpp branch. */
typedef uint32_t console_color_t;

typedef struct {
    /* Framebuffer params, copied from boot_info at init (stable thereafter). */
    volatile uint8_t *lfb;      /* linear framebuffer base (lfb_addr)        */
    uint32_t  pitch;            /* bytes per scanline                        */
    uint32_t  bpp;              /* 8, 24 or 32 (validated at init)           */
    uint32_t  width;            /* pixels (640 LFB / 320 mode-0x13 fallback) */
    uint32_t  height;           /* pixels (480 LFB / 200 mode-0x13 fallback) */
    uint32_t  bytes_per_pixel;  /* bpp / 8 (1, 3 or 4)                        */

    const uint8_t *font;        /* 4096-byte ROM font (font_addr)            */

    uint32_t  cols;             /* CONSOLE_COLS                              */
    uint32_t  rows;             /* CONSOLE_ROWS                              */
    uint32_t  cur_col;          /* cursor column (0..cols-1)                 */
    uint32_t  cur_row;          /* 0..rows; rows is an off-grid BIOS cursor  */

    console_color_t fg;         /* packed foreground (ink) -- DEFAULT ink     */
    console_color_t bg;         /* packed background -- DEFAULT paper          */

    /* CURRENT attribute (beads initech-p96i -- ANSI.SYS wiring). console_putc /
     * the glyph draw use THESE so an ANSI SGR (ESC[..m) can recolour subsequent
     * text. Initialised to fg/bg at console_init so the no-ANSI / no-SGR output
     * path stays PIXEL-IDENTICAL to before this field existed (CLAUDE.md, The constitution:
     * the default rendering must not change). console_set_attr maps a CGA
     * attribute byte onto these; the 8bpp (mode-0x13) path has only two DAC
     * entries programmed, so there it falls back to the default fg/bg pair
     * (full 16-colour DAC reprogramming is a deferred follow-up). */
    console_color_t cur_fg;     /* current ink   (ANSI SGR target)            */
    console_color_t cur_bg;     /* current paper (ANSI SGR target)            */
    /* Temporary underline overlay while blocking on input. Saving the pixels
     * preserves a glyph/attribute already under the cursor, including 8bpp. */
    uint32_t cursor_saved[16];
    uint32_t cursor_col, cursor_row;
    int cursor_on;
    /* The text-page shadow (bead initech-6fdt; spec/tsr_contract.h Sec 3): one
     * {character, CGA attribute} pair per cell, row-major 80x25, kept in step
     * by putc / clear / scroll / erase, so a resident can save and restore the
     * screen it pops up over. cur_attr is the attribute console_set_attr last
     * set (0x07 at init, the default ink/paper). The page is one static block
     * (console.c), not part of the struct, so a stack console stays small. */
    uint8_t  cur_attr;
    uint8_t *cells;
    /* ANSI.SYS ESC[=7l: characters past end-of-line are thrown away (IBM DOS 3.30
     * TR 80X0945 p. 3-16). past_end: the last column is already written, so the
     * cursor rests on it and the next printable is discarded until a move. */
    uint8_t  nowrap;
    uint8_t  past_end;
    uint32_t row_height;       /* scanlines per text row, including spacing */
    uint32_t text_top;         /* first scanline of the text grid           */
} console_t;

/* Save the text page + cursor into buf (CONSOLE_PAGE_BYTES: the cells, then the
 * cursor row and column byte) / restore it: every cell is redrawn from its
 * {character, attribute} and the cursor is put back. */
#define CONSOLE_PAGE_BYTES (CONSOLE_COLS * CONSOLE_ROWS * 2 + 2)
/* Shared implementation for the OEM gate and its temporary INT39 alias. */
void console_page_dispatch(console_t *con, int_frame_t *frame);
void console_save_page(const console_t *con, uint8_t *buf);
void console_restore_page(console_t *con, const uint8_t *buf);
/* Update an already visible text page: redraw changed cells, then restore
 * the cursor. Use full restore after other clients have painted the LFB. */
void console_update_page(console_t *con, const uint8_t *buf);

/* Pack an (r,g,b) triple into the framebuffer pixel format for the given bpp.
 * Branches on bpp exactly like the blit (Sec 5 Risk 2). For 24bpp the result
 * holds 0x00RRGGBB; the blit writes the B,G,R bytes from it. */
console_color_t console_pack_rgb(uint32_t bpp, uint8_t r, uint8_t g, uint8_t b);

/* Bind framebuffer + font from boot_info, set default colors, clear, home the
 * cursor. Returns CONSOLE_OK or a CONSOLE_ERR_* (The constitution -- refuse bad input,
 * do not scribble). On error the console is left zeroed (unusable). */
int console_init(console_t *con, const boot_info_t *bi);

/* Blit one 8x16 glyph at cell (col,row): ink (fg) where the font bit is set,
 * bg elsewhere. Branches on bpp. This is the load-bearing pixel math. Cells
 * outside the grid are ignored (no overdraw past the framebuffer). */
void console_draw_glyph(console_t *con, uint32_t col, uint32_t row,
                        uint8_t ch, console_color_t fg, console_color_t bg);

/* Fill the entire framebuffer with the current background color. */
void console_clear(console_t *con);

/* Scroll the text area up one row: rows 1..N-1 move to 0..N-2, last row clears
 * to bg. Framebuffer memory move; never reads past the framebuffer. */
void console_scroll(console_t *con);

/* Emit one character at the cursor. Handles printable glyphs (draw + advance),
 * '\n' (col=0,row++), '\r' (col=0), '\t' (advance to next 8-col tab stop),
 * '\b' (backspace one cell). Wraps at col==cols; scrolls at row==rows. */
void console_putc(console_t *con, char ch);

/* Emit a NUL-terminated string / an explicit-length buffer. */
void console_puts(console_t *con, const char *s);
void console_write(console_t *con, const char *buf, uint32_t len);

/* ---------------------------------------------------------------------------
 * ANSI.SYS support (beads initech-p96i -- wiring the ANSI FSM into CON).
 *
 * These are the console operations the ANSI escape interpreter drives. They are
 * ADDITIVE: an artifact that never loads ANSI.SYS never calls them, so the
 * default (no-ANSI) rendering is byte/pixel-identical to before (CLAUDE.md
 * The constitution). All clamp defensively (The constitution -- never address past the grid).
 * Ref: MS-DOS 3.3 Technical Reference Ch 4 "ANSI.SYS" (CUP/ED/EL/SGR effects);
 *      IBM PC Technical Reference (1984) App B "Display Adapter" (CGA attribute
 *      byte: bits 2:0 fg nibble, bit 3 bright, bits 6:4 bg nibble, bit 7 blink).
 * -------------------------------------------------------------------------*/

/* Set the CURRENT attribute from a CGA attribute byte (as produced by ansi.c's
 * SGR dispatcher). Maps fg/bg nibbles onto cur_fg/cur_bg via the CGA 16-colour
 * palette. In 8bpp (mode 0x13) only two DAC entries exist, so cur_fg/cur_bg are
 * set to the default ink/paper there (colour approximated; deferred follow-up).
 * Passing ANSI_ATTR_DEFAULT (0x07) restores the default ink/paper exactly. */
void console_set_attr(console_t *con, uint8_t cga_attr);

/* Move the cursor to an ABSOLUTE 0-based (row, col); row==rows is off-grid.
 * Other out-of-range values clamp to the last cell. The
 * console is the single source of truth for the cursor position (the ANSI FSM
 * reconciles to this -- see int21.c ansi_apply). */
void console_set_cursor(console_t *con, uint32_t row, uint32_t col);

/* Read the current cursor position (for ANSI ESC[s save + ESC[6n DSR). */
void console_get_cursor(const console_t *con, uint32_t *row, uint32_t *col);

/* PIT-driven VGA underline: 16 virtual 60-Hz frames on, 16 off. Called only
 * from the synchronous input wait, never IRQ context. active=0 restores the
 * exact underlying pixels before echo/output or a desktop context switch. */
void console_cursor_wait(console_t *con, uint32_t ticks, int active);

/* Erase in display (ESC[<n>J). mode: 0 = cursor..end-of-screen, 1 =
 * start-of-screen..cursor, 2 = whole screen. Filled with the CURRENT paper
 * (cur_bg). The cursor does NOT move. Ref: MS-DOS 3.3 Tech Ref Ch 4 "ED". */
void console_erase_display(console_t *con, int mode);

/* Erase in line (ESC[<n>K). mode: 0 = cursor..end-of-line, 1 =
 * start-of-line..cursor, 2 = whole line. Filled with the CURRENT paper. The
 * cursor does NOT move. Ref: MS-DOS 3.3 Tech Ref Ch 4 "EL". */
void console_erase_line(console_t *con, int mode);

#endif /* INITECH_CONSOLE_H */
