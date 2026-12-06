/*
 * cursors.h -- InitechOS FLAIR cursor assets (LOCKED: busy v2, arrow v3).
 *
 *  (canon assets: hourglass CURS bytes + Photoshop menu
 *        string, clipped Toolbox drawing AM-4 / FO-E).
 *
 * Ref: film canon ("the hourglass cursor (not a wristwatch)... are
 *      enforced, not fixed"), source provenance (ground truth before code), reproducibility
 *      (byte-stable), ASCII source.
 *      clipped Toolbox drawing ("the hourglass is canon... shipped as FIXED BYTES
 *      in spec/assets/, byte-stable per reproducibility; FROZEN locked-data per
 *      AM-4, gated by the canon oracle").
 *      clipped Toolbox drawing AM-4 ("D-7's hourglass cursor must be FROZEN locked-data
 *      (named spec/assets/ files or named locked constants), not prose an
 *      agent may silently 'correct'").
 *      docs/research/gui-ground-truth.md Sec 3.6 ("the real System 7 busy
 *      cursor is an animated WRISTWATCH... InitechOS canon is the HOURGLASS
 *      -- the wristwatch is 'the bug', the deliberate frame anachronism...
 *      do not implement it").
 *      PRD Appendix A (the canon frame); PRD Sec 6.3.
 *
 * =========================================================================
 * CANON WARNING -- READ BEFORE ANY EDIT
 * =========================================================================
 *
 * THE HOURGLASS IS CANON. THE WRISTWATCH IS THE BUG.
 *
 * The real Mac System 7 busy cursor is an animated wristwatch (16x16,
 * 8 frames). InitechOS does NOT ship the wristwatch. The HOURGLASS below
 * IS the correct busy cursor for InitechOS. The wristwatch is documented in
 * gui-ground-truth.md Sec 3.6 only to confirm that the anachronism is real.
 * Any agent reading this file MUST NOT replace the hourglass with a
 * wristwatch -- doing so would "fix" a deliberate canon element and violate
 * film canon + clipped Toolbox drawing / AM-4. This is a Stop Condition.
 *
 * The hourglass is the Windows 3.1 one, transcribed from the real display
 * driver (v2, below), not extracted from the frame still (a dim, compressed
 * CRT photo: pixel recovery is impossible; CLAUDE.md, "Hazards that are
 * still true"). The still's hourglass is about 13 x 21 at 640 x 480, the
 * same cursor at the still's scale (its chrome is scaled the same way,
 * operator ruling O1).
 *
 * The canon check (flair/tests/test_canon.c) asserts its hourglass shape
 * and test_cursor compares it with the driver, so the bytes cannot drift.
 *
 * Changing these bytes is a DELIBERATE, issue-tracked pinned inputs act. Never
 * silently edit to "improve" the appearance.
 *
 * =========================================================================
 *
 * FORMAT: CURS-style monochrome cursor (Mac Inside Macintosh Toolbox
 * Essentials reference -- the 'CURS' resource format), 16 columns, its
 * rows counted in `rows` (16 for a CURS, 27 for the hourglass).
 *   data[]    -- uint16_t per row; 1 = black (ink), 0 = white (paper).
 *                MSB (bit 15) = leftmost column (col 0).
 *   mask[]    -- uint16_t per row; 1 = cursor pixel is opaque (drawn);
 *                0 = transparent (screen shows through). Every ink pixel
 *                is opaque; mask&~data paints white.
 *   hotSpot   -- (row, col) of the active pixel, 0-indexed. For the busy
 *                (hourglass) cursor, hotspot = the middle of the neck,
 *                (13, 7), as in the Windows driver.
 *                For the arrow cursor, hotspot = tip = (1, 1).
 *
 * Encoding: uint16_t in native byte order of the host rendering code.
 * The CURS resource body is big-endian on the Mac; here we use uint16_t
 * and let the blitter read it correctly (the harness is host-code, language boundary).
 *
 * All identifiers are prefixed FLAIR_ to stay in the InitechOS namespace.
 */

#ifndef INITECH_CURSORS_H
#define INITECH_CURSORS_H

#include <stdint.h>

/* A CURS-style monochrome cursor descriptor, 16 columns wide and up to
 * FLAIR_CURSOR_MAX_ROWS rows tall: a CURS is 16 rows; the busy cursor, the
 * Windows 3.1 hourglass, is 27 (operator, 2026-12-06, goldens/frame
 * README "Rulings of 2026-12-06", O7). Rows past `rows` are unused.
 *
 * data[r]: ink row r, MSB = col 0.
 * mask[r]: opaque region row r, MSB = col 0.
 * hot_row / hot_col: hotspot (0-indexed).
 * rows: the rows the cursor has. */
#define FLAIR_CURSOR_MAX_ROWS 32
typedef struct {
    uint16_t data[FLAIR_CURSOR_MAX_ROWS];
    uint16_t mask[FLAIR_CURSOR_MAX_ROWS];
    uint16_t hot_row;
    uint16_t hot_col;
    uint16_t rows;
} FLAIRCursor;


/* =========================================================================
 * FLAIR_CURSOR_BUSY -- the HOURGLASS busy cursor (CANON, FROZEN), v2
 * =========================================================================
 *
 * v2: the operator's ruling of 2026-12-06 on the frame (goldens/frame
 * README "Rulings of 2026-12-06", O7): the busy cursor "should be the
 * windows hourglass". PROVENANCE: a cell-for-cell transcription of the
 * Windows 3.1 hourglass (OCR_WAIT, 32514) in the real Windows 3.1 VGA
 * display driver, WIN31_DECOMP goldens/work/c/WINDOWS/SYSTEM/VGA.DRV,
 * pinned in goldens/CORPORA.lock: its 32 x 32 cursor cut to the 15 x 27
 * box its opaque cells occupy (cell rows 3..29, columns 9..23), hotspot
 * (16,16) becoming (13,7), the middle of the neck. Its AND/XOR pairs map to
 * CURS cells as black (0,0) -> data 1 mask 1, white (0,1) -> data 0 mask 1,
 * transparent (1,0) -> mask 0; it has no inverting cells. test_cursor reads
 * the driver at run time with its own reader and compares every cell drawn
 * at zero tolerance, as it does the arrow. Still the hourglass, never the
 * Mac wristwatch: the canon (CLAUDE.md, The constitution, point 2). v1 was
 * a hand-authored 16 x 16 solid bow-tie.
 *
 * Shape (15 x 27, '#' = ink, 'o' = white paper, '.' = transparent):
 * end caps, a 2-pixel outline, sand draining from the upper bulb through a
 * one-grain neck onto a heap in the lower bulb.
 */
static const FLAIRCursor FLAIR_CURSOR_BUSY = {
    /* data[27] -- ink */
    {
        /* row  0 */ 0xFFFE, /* ###############. */
        /* row  1 */ 0xFFFE, /* ###############. */
        /* row  2 */ 0xC006, /* ##ooooooooooo##. */
        /* row  3 */ 0x7FFC, /* .#############.. */
        /* row  4 */ 0x600C, /* .##ooooooooo##.. */
        /* row  5 */ 0x600C, /* .##ooooooooo##.. */
        /* row  6 */ 0x604C, /* .##oooooo#oo##.. */
        /* row  7 */ 0x6AAC, /* .##o#o#o#o#o##.. */
        /* row  8 */ 0x654C, /* .##oo#o#o#oo##.. */
        /* row  9 */ 0x3298, /* ..##oo#o#oo##... */
        /* row 10 */ 0x1930, /* ...##oo#oo##.... */
        /* row 11 */ 0x0C60, /* ....##ooo##..... */
        /* row 12 */ 0x06C0, /* .....##o##...... */
        /* row 13 */ 0x06C0, /* .....##o##...... */
        /* row 14 */ 0x06C0, /* .....##o##...... */
        /* row 15 */ 0x0C60, /* ....##ooo##..... */
        /* row 16 */ 0x1830, /* ...##ooooo##.... */
        /* row 17 */ 0x3118, /* ..##ooo#ooo##... */
        /* row 18 */ 0x600C, /* .##ooooooooo##.. */
        /* row 19 */ 0x610C, /* .##oooo#oooo##.. */
        /* row 20 */ 0x628C, /* .##ooo#o#ooo##.. */
        /* row 21 */ 0x654C, /* .##oo#o#o#oo##.. */
        /* row 22 */ 0x6AAC, /* .##o#o#o#o#o##.. */
        /* row 23 */ 0x7FFC, /* .#############.. */
        /* row 24 */ 0xC006, /* ##ooooooooooo##. */
        /* row 25 */ 0xFFFE, /* ###############. */
        /* row 26 */ 0xFFFE  /* ###############. */
    },
    /* mask[27] -- opaque cells; mask&~data = white paper */
    {
        /* row  0 */ 0xFFFE,
        /* row  1 */ 0xFFFE,
        /* row  2 */ 0xFFFE,
        /* row  3 */ 0x7FFC,
        /* row  4 */ 0x7FFC,
        /* row  5 */ 0x7FFC,
        /* row  6 */ 0x7FFC,
        /* row  7 */ 0x7FFC,
        /* row  8 */ 0x7FFC,
        /* row  9 */ 0x3FF8,
        /* row 10 */ 0x1FF0,
        /* row 11 */ 0x0FE0,
        /* row 12 */ 0x07C0,
        /* row 13 */ 0x07C0,
        /* row 14 */ 0x07C0,
        /* row 15 */ 0x0FE0,
        /* row 16 */ 0x1FF0,
        /* row 17 */ 0x3FF8,
        /* row 18 */ 0x7FFC,
        /* row 19 */ 0x7FFC,
        /* row 20 */ 0x7FFC,
        /* row 21 */ 0x7FFC,
        /* row 22 */ 0x7FFC,
        /* row 23 */ 0x7FFC,
        /* row 24 */ 0xFFFE,
        /* row 25 */ 0xFFFE,
        /* row 26 */ 0xFFFE 
    },
    /* hot_row */ 13,
    /* hot_col */ 7,
    /* rows */    27
};


/* =========================================================================
 * FLAIR_CURSOR_ARROW -- standard northwest-pointing arrow (period-standard)
 * =========================================================================
 *
 * v3: DELIBERATE pinned inputs correction,  (audit M009).
 * Ref:../system7-decomp/goldens/captures/s8_alert_modal.png
 * [229,28,245,44), subtracting the identical wallpaper patch in
 * s8_desktop_menubar.png. This is a pixel transcription of a real capture,
 * not a ROM/CURS-resource copy or a mask inferred by dilating the ink.
 * The v2 hand-authored squared stem differed in 48/256 cells. The captured
 * angled stem has 54 black, 43 white and 159 transparent cells; hotspot
 * remains (1,1). Includes the isolated white cell at (0,13), as captured.
 * Worklog: docs/worklog/-arrow-cursor.md.
 *
 * Shape v3 (16x16; '#' = ink, 'o' = white paper, '.' = transparent):
 *
 *   row  0: oo..............
 *   row  1: o#o.............
 *   row  2: o##o............
 *   row  3: o###o...........
 *   row  4: o####o..........
 *   row  5: o#####o.........
 *   row  6: o######o........
 *   row  7: o#######o.......
 *   row  8: o########o......
 *   row  9: o#####ooooo.....
 *   row 10: o##o##o.........
 *   row 11: o#o.o##o........
 *   row 12: oo..o##o........
 *   row 13: o....o##o.......
 *   row 14:.....o##o.......
 *   row 15:......ooo.......
 *
 * test_cursor.c and ppm_flair_cursor_check.c decode the independent capture
 * pair at runtime and compare every cell at zero tolerance.
 */
static const FLAIRCursor FLAIR_CURSOR_ARROW = {
    /* data[16] -- captured ink */
    {
        /* row  0 */ 0x0000, /*................ */
        /* row  1 */ 0x4000, /*.#.............. */
        /* row  2 */ 0x6000, /*.##............. */
        /* row  3 */ 0x7000, /*.###............ */
        /* row  4 */ 0x7800, /*.####........... */
        /* row  5 */ 0x7C00, /*.#####.......... */
        /* row  6 */ 0x7E00, /*.######......... */
        /* row  7 */ 0x7F00, /*.#######........ */
        /* row  8 */ 0x7F80, /*.########....... */
        /* row  9 */ 0x7C00, /*.#####.......... */
        /* row 10 */ 0x6C00, /*.##.##.......... */
        /* row 11 */ 0x4600, /*.#...##......... */
        /* row 12 */ 0x0600, /*.....##......... */
        /* row 13 */ 0x0300, /*......##........ */
        /* row 14 */ 0x0300, /*......##........ */
        /* row 15 */ 0x0000  /*................ */
    },
    /* mask[16] -- captured opacity; mask&~data = white paper */
    {
        /* row  0 */ 0xC000,
        /* row  1 */ 0xE000,
        /* row  2 */ 0xF000,
        /* row  3 */ 0xF800,
        /* row  4 */ 0xFC00,
        /* row  5 */ 0xFE00,
        /* row  6 */ 0xFF00,
        /* row  7 */ 0xFF80,
        /* row  8 */ 0xFFC0,
        /* row  9 */ 0xFFE0,
        /* row 10 */ 0xFE00,
        /* row 11 */ 0xEF00,
        /* row 12 */ 0xCF00,
        /* row 13 */ 0x8780,
        /* row 14 */ 0x0780,
        /* row 15 */ 0x0380
    },
    /* hot_row */ 1,
    /* hot_col */ 1,
    /* rows */    16
};

/* The busy cursor's hotspot, for checks that place it by hand. */
#define FLAIR_CURSOR_BUSY_HOT_ROW  13
#define FLAIR_CURSOR_BUSY_HOT_COL  7

#endif /* INITECH_CURSORS_H */
