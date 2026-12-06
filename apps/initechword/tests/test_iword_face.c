/*
 * tests/test_iword_face.c -- the HOST oracle of WORD.EXE, the
 * InitechWord Face A application (factory C; bead initech-l4tj, IWORD P1).
 *
 * WHAT IS UNDER TEST. The real apps/initechword/app/face_a.c, compiled on the host
 * over the real document core, with the Toolbox Gate replaced by a
 * shared SDK recording Toolbox: the
 * cells the app draws land in a 76 x 24 screen with their colours, EXIT is
 * recorded; file verbs use SDK memory with explicit scratch import/export. Each LAUNCH is
 * a fork()ed child -- a pristine image, as a real launch loads -- and a
 * relaunch reads what an earlier launch saved.
 *
 * WHERE THE EXPECTED VALUES COME FROM (CLAUDE.md, The constitution: independent oracles -- never from
 * face_a.c), restated here by hand:
 *   - the screen: ../wordperfect51-decomp/goldens/minted/MINT0x.shots (an
 *     80-column screen; the status line "Doc 1 Pg 1 Ln 1" Pos 1"" starts at
 *     column 52 in 01_edit.png, "Doc 1 Pg 1 Ln 1.17" Pos 2.6"" at column 49
 *     in MINT02 02_typed.png, i.e. the Ln group ends at column 67 and "Pos"
 *     is at column 69; the saved name at the left, "C:\WP51\MINT01" in
 *     04_saved.png);
 *   - the wrap: MINT01.WP5 @0x188 (65 characters, then the space is the SRt);
 *   - the prompts and messages: the WordPerfect 5.1 Reference Manual
 *     (initech-manuals-ref/wordperfect51/WPDOS51Reference.pdf): "Document to
 *     be Saved:" (PDF 213), "Document to be Retrieved:" (PDF 137), "Save
 *     Document? Yes (No)" and "Exit WP? No (Yes)" (PDF 38), "(Text was not
 *     modified)" (PDF 211), "Replace <name>? No (Yes)" (PDF 399), "ERROR:
 *     File Not Found" (PDF 572), "Incompatible File Format" (PDF 767), Cancel
 *     F1 backs out of the Save / Exit prompts (PDF 211), "Pos" -> "POS" with
 *     Caps Lock (PDF 74);
 *   - the exit guard: F7 always asks (PDF 211); the Macintosh close box and
 *     File > Exit end a clean document at once (the initech-fvnj rule).
 * The saved bytes are judged INDEPENDENTLY by the Makefile with ../wordperfect
 * 51-decomp/tools/wp5_ref.py and the real MINT02.WP5 prefix.
 *
 * usage: test_iword_face <empty-scratch-dir>
 *        (built with -DIWORD_SMALL_BUFFERS: the compaction / size-limit leg)
 * F7 (bead initech-jojk, P2 slice 1) drives the attribute keys and Reveal
 * Codes; its expected strings are typed here from the real WP 5.1 screens
 * (../wordperfect51-decomp mint/shots_wpMINT06/01_font_menu.png,
 * 01_appearance_menu.png, 03_reveal.png; goldens/minted/MINT0x.shots/
 * 03_reveal.png) and its expected codes from the Reference Manual
 * (Attributes p. 36-37) and MINT06/MINT08 -- never from include/iword/
 * reveal_codes.h or face_a.c. The saved CODES file is judged by the
 * Makefile with wp5_ref.py.
 *
 * F8..F10 (bead initech-jojk, P2 slice 2): Block / Move and Delete Block
 * (MINT12), the "Delete [code]? No (Yes)" question (MINT11), tabs, indents and
 * hard pages on the screen and in Reveal Codes (MINT09) -- every prompt line,
 * row and status line typed here from those shots (../wordperfect51-decomp
 * mint/shots_wpMINT09/08_edit_top.png, 03_reveal.png; shots_wpMINT11/
 * 01_bs_prompt.png, 02_del_prompt.png; shots_wpMINT12/01_block_on.png,
 * 02_block_hl.png, 03_move_menu.png, 04_block_menu.png, 05_move_prompt.png,
 * 06_moved.png, 09_delete_prompt.png, 10_deleted.png). The TABS file F10
 * saves is judged by the Makefile: its body == MINT09's, byte for byte.
 *
 * F11..F15 (bead initech-jojk, P2 slice 3): the Format screens and the
 * justification on the screen (MINT21, MINT22), line spacing on the screen
 * and the status line, scrolling by rows (MINT25, MINT26, MINT30), the Home
 * prefix keys (MINT27), attributes given to a block and the Size menu
 * (MINT28), Move without a block (MINT31) -- typed from those shots.
 *
 * Mutants (test-iword-face-mutant): IWORD_MUT_NO_WRAP (F1 rows),
 * IWORD_MUT_SAVE_NOTHING (F1 saved size), IWORD_MUT_NO_FACE (F7 faces),
 * IWORD_MUT_NO_BLOCK_ON (F8 "Block on"); slice 3: IWORD_MUT_NO_CENTER (F11
 * the centered line), IWORD_MUT_SP_CEIL (F12 1.33 on two rows),
 * IWORD_MUT_LINE_SCROLL (F12 the window never starts on a blank row).
 * ASCII-clean. Deterministic.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include "chrome_metrics.h" /* public single-menu-bar geometry */

#include "face_driver.h"
#include "../app/face_a.c"   /* the application under test */
#include "cpanels_record.h"              /* cp_time_t: the TBX_CLOCK mock */
#include "face_abi.h"

/* ---- driving the application ------------------------------------------- */
#define SHIFT ((int32_t)FLAIR_EVT_MOD_SHIFT_KEY)
static void ev(int32_t what, int32_t msg, int32_t mods)
{
    tbx_event_t e;
    memset(&e, 0, sizeof e);
    e.what = what; e.message = msg; e.modifiers = mods;
    tbx_app_event(&e);
}
static void tk(char c)
{
    if (c == '\r') ev(keyDown, (0x1C << 8) | '\r', 0);
    else if (c == 8) ev(keyDown, (0x0E << 8) | 8, 0);
    else ev(keyDown, (uint8_t)c, 0);
}
static void tks(const char *s) { while (*s) tk(*s++); }
static void fkey(int vk, int32_t mods) { ev(keyDown, vk << 8, mods); }
#define F1   0x3B
#define F3   0x3D
#define F6   0x40
#define F8   0x42
#define F7   0x41
#define F10  0x44
#define ESC  0x01
static __attribute__((unused)) void close_box(void) { ev(TBX_EVT_GOAWAY, 1, 0); }
static __attribute__((unused)) void menu(int item) { ev(TBX_EVT_MENU, TBX_MENU_WORD(129, item), 0); }

/* m_scr[line] == want padded with blanks to SCR_W (76) columns */
static int row_is(int line, const char *want)
{
    char w[SCR_W + 1];
    size_t n = strlen(want);
    memset(w, ' ', SCR_W); w[SCR_W] = 0;
    memcpy(w, want, n > SCR_W ? SCR_W : n);
    if (strcmp(m_scr[line], w) == 0) return 1;
    fprintf(stderr, "    row %d is   [%s]\n    row %d want [%s]\n", line, m_scr[line], line, w);
    return 0;
}
/* The status line: `left` at column 0, then the Doc group ending at column
 * 66 and "Pos" at column 68: the MINT shots' 67 / 69, moved one column left
 * by the 76-cell field (bead initech-tdnl.51, stated) so "Pos 2.3"" (8
 * cells) still ends inside it; the group's shape and spacing are the shots'. */
static __attribute__((unused)) int status_line_is(int line, const char *left, const char *ln, const char *pos, int caps)
{
    char w[SCR_W + 1], doc[40];
    memset(w, ' ', SCR_W); w[SCR_W] = 0;
    memcpy(w, left, strlen(left));
    /* (slice 3, stated: a Pos too long for the field -- "3.85"" -- moves
     * the whole group left by the overflow) */
    size_t sh = 72 + strlen(pos) > SCR_W ? 72 + strlen(pos) - SCR_W : 0;
    snprintf(doc, sizeof doc, "Doc 1 Pg 1 Ln %s", ln);
    memcpy(w + 67 - sh - strlen(doc), doc, strlen(doc));
    memcpy(w + 68 - sh, caps ? "POS " : "Pos ", 4);
    memcpy(w + 72 - sh, pos, strlen(pos));
    return row_is(line, w);
}
static __attribute__((unused)) int status_is(const char *left, const char *ln, const char *pos, int caps)
{
    return status_line_is(23, left, ln, pos, caps);
}
/* exactly one reverse-video cell, at (line, col) */
static __attribute__((unused)) int cursor_at(int line, int col)
{
    int n = 0, ok = 0;
    for (int i = 0; i < 23; i++) for (int j = 0; j < SCR_W; j++) if (m_inv[i][j]) { n++; if (i == line && j == col) ok = 1; }
    if (n == 1 && ok) return 1;
    fprintf(stderr, "    cursor: %d reverse cells; want one at (%d,%d)\n", n, line, col);
    return 0;
}
static long file_size(const char *name)
{ char hp[1024]; FILE *f; long n; host_name(name, hp); f = fopen(hp, "rb"); if (!f) return -1; fseek(f, 0, SEEK_END); n = ftell(f); fclose(f); return n; }

static void launch(const char *name, void (*script)(void))
{
    pid_t p;
    fflush(stdout); fflush(stderr);
    p = fork();
    if (p < 0) { perror("fork"); exit(2); }
    if (p == 0) {
        tbx_host_reset();
        m_clock = (cp_time_t){1992,3,1,9,0,0,0};
        fixture_import();
        for (int i = 0; i < SCR_H; i++) { memset(m_scr[i], ' ', SCR_W); m_scr[i][SCR_W] = 0; }
        if (tbx_app_main() != 0) { CHECK(0, "F0", "tbx_app_main failed"); _exit(0); }
        ev(updateEvt, 0, 0);
        script();
        _exit(0);
    }
    int st = 0;
    waitpid(p, &st, 0);
    if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) { g_ctr[0]++; g_ctr[1]++; fprintf(stderr, "  FAIL %s: the launch died (status 0x%x)\n", name, st); }
}

#ifndef IWORD_SMALL_BUFFERS
#define PARA "Initech word processing is here. The quick brown fox jumps over the lazy dog."
#define ROW0 "Initech word processing is here. The quick brown fox jumps over"
#define ROW1 "the lazy dog."

/* F1 THE GATE'S FLOW (what test-flair-iword drives in the emulator): type a
 * paragraph that wraps, F10 save, F7 n n (a new document), Shift-F10
 * retrieve -- the text comes back. */
static void t_flow(void)
{
    CHECK(tbx_host.nwindows == 1 &&
          tbx_host.windows[0].t == FLAIR_CHROME_MENUBAR_H,
          "geometry", "window starts immediately below the public menu bar");
    CHECK(status_is("", "1\"", "1\"", 0), "F1", "empty document: Doc 1 Pg 1 Ln 1\" Pos 1\" (01_edit.png)");
    CHECK(cursor_at(0, 0), "F1", "the cursor at the top left");
    tks(PARA);
    CHECK(row_is(0, ROW0) && row_is(1, ROW1) && row_is(2, ""), "F1", "the paragraph wraps after \"over\" (65 columns)");
    CHECK(status_is("", "1.17\"", "2.3\"", 0), "F1", "line 2, column 13: Ln 1.17\" Pos 2.3\"");
    CHECK(cursor_at(1, 13), "F1", "the cursor after \"dog.\"");
    fkey(F10, 0);
    CHECK(row_is(23, "Document to be Saved: "), "F1", "F10 asks \"Document to be Saved: \" (PDF 213)");
    tks("memo");
    CHECK(row_is(23, "Document to be Saved: memo"), "F1", "the typed name shows");
    tk('\r');
    CHECK(status_is("A:\\MEMO", "1.17\"", "2.3\"", 0), "F1", "saved: the name at the left of the status line (04_saved.png)");
    CHECK(file_size("MEMO") == 327 + 77, "F1", "MEMO holds the 327-byte prefix + the 77-byte body");
    fkey(F7, 0);
    CHECK(row_is(23, "Save Document? Yes (No)                              (Text was not modified)"), "F1",
          "F7 asks, with (Text was not modified) at the right end (PDF 211)");
    tk('n');
    CHECK(row_is(23, "Exit WP? No (Yes)"), "F1", "n: \"Exit WP? No (Yes)\" (PDF 38)");
    tk('n');
    CHECK(m_exit_calls == 0, "F1", "Exit WP? n does not end InitechWord");
    CHECK(row_is(0, "") && row_is(1, "") && status_is("", "1\"", "1\"", 0), "F1", "n: a clear screen, a new document");
    fkey(F10, SHIFT);
    CHECK(row_is(23, "Document to be Retrieved: "), "F1", "Shift-F10 asks \"Document to be Retrieved: \" (PDF 137)");
    tks("memo\r");
    CHECK(row_is(0, ROW0) && row_is(1, ROW1), "F1", "the retrieved text shows again, wrapped where WP wraps");
    CHECK(status_is("A:\\MEMO", "1\"", "1\"", 0), "F1", "retrieved onto a clear screen: its name, the cursor at the top");
    CHECK(cursor_at(0, 0), "F1", "the cursor at the top of the retrieved document");
    CHECK(m_exit_calls == 0, "F1", "still running");
}

/* F2 RELAUNCH: MEMO is on disk; retrieve it in a fresh launch, keep editing. */
static void t_relaunch(void)
{
    fkey(F10, SHIFT);
    tks("MEMO\r");
    CHECK(row_is(0, ROW0) && row_is(1, ROW1), "F2", "a fresh launch retrieves MEMO");
    /* End, Down, End: the cursor walks the lines */
    fkey(0x4F, 0);
    CHECK(cursor_at(0, 63) && status_is("A:\\MEMO", "1\"", "7.3\"", 0), "F2", "End: the end of line 1 (column 63)");
    fkey(0x50, 0);
    CHECK(cursor_at(1, 13), "F2", "Down from column 63 lands at the end of the short line 2");
    /* F10 offers the current name; save as COPY (a character replaces it) */
    fkey(F10, 0);
    CHECK(row_is(23, "Document to be Saved: MEMO"), "F2", "F10 offers the current name (PDF 583)");
    tks("copy\r");
    CHECK(status_is("A:\\COPY", "1.17\"", "2.3\"", 0), "F2", "saved as COPY");
    /* Up, then Home, Left (slice 3: Home is WP's prefix key, Reference
     * Manual p. 103; MINT27): to the very start; type X; F10 Enter: Replace? */
    fkey(0x48, 0);
    fkey(0x47, 0);
    fkey(0x4B, 0);   /* Left */
    tk('X');
    CHECK(row_is(0, "X" ROW0), "F2", "X typed at the start (the line still fits: 64 columns)");
    fkey(F10, 0);
    tk('\r');
    CHECK(row_is(23, "Replace A:\\COPY? No (Yes)"), "F2", "an existing file asks Replace? No (Yes) (PDF 399/583)");
    tk('n');
    CHECK(row_is(23, "Document to be Saved: COPY"), "F2", "n: prompted for a filename again (PDF 583)");
    tk('\r');
    tk('y');
    CHECK(status_is("A:\\COPY", "1\"", "1.1\"", 0), "F2", "y: replaced; back to the document");
}

/* F3 THE EXIT GUARD. */
static void t_clean_close(void)
{
    close_box();
    CHECK(m_exit_calls == 1 && m_exit_rc == 0, "F3", "a clean document: the close box ends at once");
}
static void t_clean_menu(void)
{
    menu(3);
    CHECK(m_exit_calls == 1 && m_exit_rc == 0, "F3", "a clean document: File > Exit (Ctrl-Q) ends at once");
}
static void t_clean_f7(void)
{
    fkey(F7, 0);
    CHECK(m_exit_calls == 0 && row_is(23, "Save Document? Yes (No)                              (Text was not modified)"),
          "F3", "F7 always asks (PDF 211)");
    tk('n');
    tk('y');
    CHECK(m_exit_calls == 1 && m_exit_rc == 0, "F3", "n then Exit WP? y ends InitechWord");
}
static void t_dirty_close_cancel(void)
{
    tks("Unsaved work");
    close_box();
    CHECK(m_exit_calls == 0 && row_is(23, "Save Document? Yes (No)"), "F3", "dirty: the close box asks, no (Text was not modified)");
    fkey(F1, 0);
    CHECK(m_exit_calls == 0 && row_is(0, "Unsaved work") && status_is("", "1\"", "2.2\"", 0), "F3", "F1 Cancel keeps the document (PDF 211)");
    menu(3);
    CHECK(row_is(23, "Save Document? Yes (No)"), "F3", "dirty: File > Exit asks");
    fkey(ESC, 0);
    CHECK(m_exit_calls == 0 && row_is(0, "Unsaved work"), "F3", "Esc cancels too");
    fkey(F7, 0);
    tk('n');
    fkey(F1, 0);
    CHECK(m_exit_calls == 0 && row_is(0, "Unsaved work"), "F3", "F1 at Exit WP? keeps the document");
}
static void t_dirty_save_exit(void)
{
    tks("Keep me");
    menu(3);
    tk('y');
    CHECK(row_is(23, "Document to be Saved: "), "F3", "Save Document? y: the save prompt");
    tks("guard\r");
    CHECK(m_exit_calls == 0 && row_is(23, "Exit WP? No (Yes)"), "F3", "saved, then Exit WP? No (Yes)");
    CHECK(file_size("GUARD") == 327 + 7, "F3", "GUARD saved before the exit question");
    tk('y');
    CHECK(m_exit_calls == 1 && m_exit_rc == 0, "F3", "y ends InitechWord");
}
static void t_dirty_enter_default(void)
{
    tks("Default");
    fkey(F7, 0);
    tk('\r');
    CHECK(row_is(23, "Document to be Saved: "), "F3", "Enter = Yes, the option not in parentheses (PDF 38)");
    fkey(F1, 0);
    CHECK(m_exit_calls == 0 && row_is(0, "Default") && status_is("", "1\"", "1.7\"", 0), "F3", "F1 at the save prompt returns to the document");
}

/* F4 ERRORS and Caps Lock. */
static void t_errors(void)
{
    FILE *f;
    char hp[1024];
    fkey(F10, SHIFT);
    tks("nofile\r");
    CHECK(row_is(23, "ERROR: File Not Found"), "F4", "a missing file: ERROR: File Not Found (PDF 572)");
    tk(' ');
    CHECK(row_is(23, "Document to be Retrieved: nofile"), "F4", "then the filename is redisplayed (PDF 572)");
    fkey(F1, 0);
    host_name("JUNK", hp);
    /* A WordPerfect signature on something that is not a 5.1 document; a
     * plain DOS text file is retrieved as text (test_iword_retrieve). */
    f = fopen(hp, "wb"); fputs("\xff" "WPC not a WordPerfect 5.1 document\r\n", f); fclose(f);
    fkey(F10, SHIFT);
    tks("junk\r");
    CHECK(row_is(23, "ERROR: Incompatible File Format"), "F4", "not a 5.1 document: Incompatible File Format (PDF 767)");
    fkey(F1, 0);
    fkey(F1, 0);
    fkey(F10, 0);
    tks("a.b.c\r");
    CHECK(row_is(23, "ERROR: Invalid file name"), "F4", "a name that is not 8.3 is refused");
    fkey(F1, 0);
    fkey(F1, 0);
    ev(keyDown, 'a', (int32_t)FLAIR_EVT_MOD_ALPHA_LOCK);
    CHECK(status_is("", "1\"", "1.1\"", 1), "F4", "Caps Lock: POS (PDF 74)");
    CHECK(m_exit_calls == 0, "F4", "errors never end InitechWord");
}

/* F5 RETRIEVE INTO A DOCUMENT: at the cursor (PDF 571). */
static void t_into(void)
{
    tks("Hi ");
    fkey(F10, SHIFT);
    tks("memo\r");
    /* RE-KEYED 2026-10-16 (bead initech-jojk slice 3, stated): a line holds
     * 66 characters at 1"/1" -- one may START on the right margin
     * (../wordperfect51-decomp mint/work/WP51/MINT22 @0x147, 01_wrap_edge.png;
     * include/iword/wp5_format.h WRAP); "...jumps over" is 66. */
    CHECK(row_is(0, "Hi Initech word processing is here. The quick brown fox jumps over") &&
          row_is(1, "the lazy dog."), "F5", "the file's text inserted at the cursor, re-wrapped");
    CHECK(status_is("", "1\"", "1.3\"", 0), "F5", "the on-screen document keeps no name of its own; cursor stays");
}


/* F7 CODES (bead initech-jojk): F6 Bold, F8 Underline, Ctrl-F8 2 4 Italic,
 * Ctrl-F8 3 Normal; Alt-F3 Reveal Codes; Backspace on a code in Reveal
 * Codes takes its partner; the document saves with its codes. */
#define CTRL ((int32_t)FLAIR_EVT_MOD_CONTROL_KEY)
#define ALT  ((int32_t)FLAIR_EVT_MOD_OPTION_KEY)
/* faces of row `line` cols [from, to) all == f */
static int faces_are(int line, int from, int to, int f)
{
    for (int c = from; c < to; c++)
        if (m_face[line][c] != f) { fprintf(stderr, "    row %d col %d face %d, want %d\n", line, c, m_face[line][c], f); return 0; }
    return 1;
}
/* the reverse-video run of row `line`: [col, col + n) and nothing else */
static int inv_run(int line, int col, int n)
{
    for (int c = 0; c < SCR_W; c++) {
        int want = c >= col && c < col + n;
        if ((m_inv[line][c] != 0) != want) { fprintf(stderr, "    row %d col %d reverse %d, want %d\n", line, c, m_inv[line][c], want); return 0; }
    }
    return 1;
}
static void t_codes(void)
{
    tks("Plain ");
    fkey(F6, 0);                         /* [BOLD][bold], the cursor between */
    tks("bold");
    fkey(F6, 0);                         /* past [bold] */
    tk(' ');
    fkey(F8, 0);
    tks("under");
    fkey(F8, 0);
    tk(' ');
    fkey(F8, CTRL);
    CHECK(row_is(23, "1 Size; 2 Appearance; 3 Normal: 0"), "F7",
          "Ctrl-F8: the Font menu on the status line (01_font_menu.png)");
    tk('2');
    CHECK(row_is(23, "1 Bold 2 Undln 3 Dbl Und 4 Italc 5 Outln 6 Shadw 7 Sm Cap 8 Redln 9 Stkout: 0"), "F7",
          "2: the Appearance menu (01_appearance_menu.png)");
    tk('4');
    tks("slant");
    fkey(F8, CTRL); tk('2'); tk('4');    /* re-selecting turns it off (p. 36) */
    CHECK(row_is(0, "Plain bold under slant"), "F7", "the codes take no column");
    CHECK(faces_are(0, 0, 6, 0) && faces_are(0, 6, 10, 1) && faces_are(0, 10, 11, 0) &&
          faces_are(0, 11, 16, 4) && faces_are(0, 16, 17, 0) && faces_are(0, 17, 22, 2), "F7",
          "faces: bold 1 on \"bold\", underline 4 on \"under\", italic 2 on \"slant\", plain between");
    CHECK(status_is("", "1\"", "3.2\"", 0), "F7", "Pos counts text only: column 22 -> Pos 3.2\"");
    /* Ctrl-F8 3 Normal: F6 x, Normal, y -> x bold, y plain */
    tk(' ');
    fkey(F6, 0); tk('x');
    fkey(F8, CTRL); tk('3');
    tk('y');
    CHECK(row_is(0, "Plain bold under slant xy") && faces_are(0, 23, 24, 1) && faces_are(0, 24, 25, 0), "F7",
          "Ctrl-F8 3 Normal steps past [bold]: x bold, y plain");
    fkey(F10, 0);
    tks("codes\r");
    CHECK(file_size("CODES") == 327 + 49, "F7", "CODES: the prefix + 25 characters + 8 codes (24 bytes)");
    {
        char hp[1024];
        unsigned char b[400];
        FILE *f;
        size_t k;
        host_name("CODES", hp);
        f = fopen(hp, "rb");
        k = f ? fread(b, 1, sizeof b, f) : 0;
        if (f) fclose(f);
        CHECK(k == 376u && b[0x103] == 0x00, "F7", "saved with the cursor at the end: 0x00 at 0x103, as WP wrote MINT10/15/18 (re/mint-results-003.md)");
    }
    /* Alt-F3: Reveal Codes (MINT0x 03_reveal.png layout, 24 lines) */
    fkey(F3, ALT);
    CHECK(row_is(0, "Plain bold under slant xy") && row_is(9, ""), "F7", "Alt-F3: the document on top");
    CHECK(status_line_is(10, "A:\\CODES", "1\"", "3.5\"", 0), "F7", "the status line above the ruler");
    {
        char ruler[SCR_W + 1];
        memset(ruler, ' ', SCR_W); ruler[SCR_W] = 0;
        for (int c = 5; c < SCR_W; c += 5) ruler[c] = 0x1E;
        ruler[0] = '{'; ruler[65] = '}';
        CHECK(row_is(11, ruler) && m_col[11][0] == ((TBX_COLOR_BLACK << 4) | TBX_COLOR_GRAY), "F7",
              "the ruler: { at the left margin, a tab mark every 5 columns, } at column 65 (03_reveal.png)");
    }
    CHECK(row_is(12, "Plain [BOLD]bold[bold] [UND]under[und] [ITALC]slant[italc] [BOLD]x[bold]y") &&
          row_is(13, "") && row_is(22, ""), "F7", "the codes pane: every code by its WP 5.1 label");
    CHECK(inv_run(12, 73, 1), "F7", "the pane cursor: one cell after the last label (end of document)");
    CHECK(row_is(23, "Press Reveal Codes to restore screen"), "F7", "the restore message on the last line");
    /* Left x4 (y, [bold], x, [BOLD]): the cursor on [BOLD]; Right: on x;
     * Backspace: [BOLD] goes, [bold] with it */
    fkey(0x4B, 0); fkey(0x4B, 0); fkey(0x4B, 0); fkey(0x4B, 0);
    CHECK(inv_run(12, 59, 6), "F7", "the cursor on a code highlights its whole label ([BOLD], 05_reveal_top.png)");
    fkey(0x4D, 0);
    CHECK(inv_run(12, 65, 1), "F7", "Right: the cursor on x");
    tk(8);
    CHECK(row_is(12, "Plain [BOLD]bold[bold] [UND]under[und] [ITALC]slant[italc] xy") && inv_run(12, 59, 1),
          "F7", "Backspace on [BOLD] in Reveal Codes deletes [bold] too (MINT08 03b)");
    CHECK(faces_are(0, 23, 25, 0), "F7", "x is plain again");
    fkey(F3, ALT);
    CHECK(row_is(10, "") && row_is(12, "") && status_is("A:\\CODES", "1\"", "3.3\"", 0), "F7",
          "Alt-F3 again: the full editing screen");
    /* the editing screen asks before a code goes (MINT11 01_bs_prompt) */
    fkey(0x4F, 0);
    tk(8); tk(8); tk(8); tk(8);
    CHECK(row_is(0, "Plain bold under slant") && faces_are(0, 17, 22, 2), "F7",
          "outside Reveal Codes Backspace deletes text, and stops at a code ([italc] stays)");
    CHECK(row_is(23, "Delete [italc]? No (Yes)"), "F7", "Backspace on [italc]: \"Delete [italc]? No (Yes)\" (MINT11 01_bs_prompt form)");
    tk('n');
    CHECK(row_is(0, "Plain bold under slant") && status_is("A:\\CODES", "1\"", "3.2\"", 0), "F7", "n: the code stays");
    CHECK(m_exit_calls == 0, "F7", "still running");
}

/* F8 BLOCK AND MOVE (MINT12): Alt-F4, the band, Ctrl-F4 1 1, Enter. */
#define TAB_KEY() ev(keyDown, (0x0F << 8) | '\t', 0)
#define LEFT  0x4B
#define RIGHT 0x4D
#define END   0x4F
#define DEL   0x53
#define F4    0x3E
static int band(int line, int col, int n)
{
    int ok = 1;
    for (int c = 0; c < SCR_W; c++) {
        int want = c >= col && c < col + n, is = m_col[line][c] == ((TBX_COLOR_BLACK << 4) | TBX_COLOR_GRAY) && !m_inv[line][c];
        if (want != is) { fprintf(stderr, "    row %d col %d in the band %d, want %d\n", line, c, is, want); ok = 0; break; }
    }
    return ok;
}
static void t_block(void)
{
    tk('\r');
    tks("Alpha Beta Gamma.");
    for (int i = 0; i < 11; i++) fkey(LEFT, 0);
    fkey(F4, ALT);
    CHECK(status_is("Block on", "1.17\"", "1.6\"", 0), "F8", "Alt-F4: Block on at the left of the status line (01_block_on)");
    for (int i = 0; i < 5; i++) fkey(RIGHT, 0);
    CHECK(band(1, 6, 5) && cursor_at(1, 11) && status_is("Block on", "1.17\"", "2.1\"", 0), "F8",
          "Right x5: \"Beta \" in the band, the cursor on G (02_block_hl)");
    tk('x');
    CHECK(row_is(1, "Alpha Beta Gamma."), "F8", "typing does nothing while Block is on");
    fkey(F4, CTRL);
    CHECK(row_is(23, "Move: 1 Block: 0"), "F8", "Ctrl-F4 with Block on (03_move_menu)");
    tk('1');
    CHECK(row_is(23, "1 Move; 2 Copy; 3 Delete: 0"), "F8", "1 Block (04_block_menu)");
    tk('1');
    CHECK(row_is(1, "Alpha Gamma.") && status_is("Move cursor; press Enter to retrieve.", "1.17\"", "1.6\"", 0) &&
          faces_are(23, 19, 24, 1) && faces_are(23, 0, 19, 0), "F8",
          "1 Move: the block is cut, \"Move cursor; press Enter to retrieve.\" with Doc .. Pos, Enter bright (05_move_prompt)");
    fkey(END, 0);
    tk('\r');
    CHECK(row_is(1, "Alpha Gamma.Beta ") && status_is("", "1.17\"", "2.2\"", 0) && cursor_at(1, 12), "F8",
          "End, Enter: retrieved in front of the cursor, which stays (06_moved Pos 2.2\")");
    /* Delete with Block on (09_delete_prompt / 10_deleted); Home, Left to
     * the line's start (slice 3: Home is a prefix key, MINT27) */
    fkey(0x47, 0);
    fkey(LEFT, 0);
    fkey(F4, ALT);
    for (int i = 0; i < 6; i++) fkey(RIGHT, 0);
    fkey(DEL, 0);
    CHECK(row_is(23, "Delete Block? No (Yes)"), "F8", "Delete with Block on (09_delete_prompt)");
    tk('n');
    CHECK(row_is(1, "Alpha Gamma.Beta ") && status_is("Block on", "1.17\"", "1.6\"", 0), "F8", "n: the block stays");
    fkey(DEL, 0);
    tk('y');
    CHECK(row_is(1, "Gamma.Beta ") && status_is("", "1.17\"", "1\"", 0), "F8", "y: the block is deleted, Block off (10_deleted)");
    CHECK(m_exit_calls == 0, "F8", "still running");
}

/* F9 THE QUESTION (MINT11): "Delete [BOLD]? No (Yes)" / "Delete [bold]?". */
static void t_question(void)
{
    tk('\r');
    tks("Alpha");
    fkey(F6, 0);
    tk(8);
    CHECK(row_is(1, "Alpha") && row_is(23, "Delete [BOLD]? No (Yes)"), "F9", "Backspace after [BOLD] asks (01_bs_prompt)");
    tk('y');
    tks(" one");
    CHECK(row_is(1, "Alpha one") && faces_are(1, 0, 9, 0) && status_is("", "1.17\"", "1.9\"", 0), "F9", "y: the pair is gone (MINT11 \"Alpha one\")");
    tk('\r');
    tks("Beta");
    fkey(F6, 0);
    fkey(DEL, 0);
    CHECK(row_is(23, "Delete [bold]? No (Yes)"), "F9", "Delete before [bold] asks (02_del_prompt)");
    tk('n');
    tk('x');
    CHECK(row_is(2, "Betax") && faces_are(2, 4, 5, 0), "F9", "n: the cursor steps past [bold]; x is plain (MINT11 \"Beta[BOLD][bold]x\")");
    CHECK(m_exit_calls == 0, "F9", "still running");
}

/* F10 TABS, INDENTS, HARD PAGES (MINT09): the keys of mint/wpMINT09.steps. */
static void t_tabs(void)
{
    char bar[SCR_W + 1], st[SCR_W + 1];
    tk('\r');
    TAB_KEY(); tks("Tab at zero\r");
    tks("abc"); TAB_KEY(); tks("Tab at three\r");
    tks("abcde"); TAB_KEY(); tks("Tab at five\r");
    fkey(F4, 0); tks("Indented once and long enough that the paragraph wraps under the indent here.\r");
    fkey(F4, 0); fkey(F4, 0); tks("Twice.\r");
    tks("Page one.");
    ev(keyDown, (0x1C << 8) | '\r', CTRL);
    tks("Page two.\r");
    ev(keyDown, (0x1C << 8) | '\r', CTRL);
    tks("Page three.\r");
    memset(bar, '=', SCR_W); bar[SCR_W] = 0;
    CHECK(row_is(0, "") && row_is(1, "     Tab at zero") && row_is(2, "abc  Tab at three") &&
          row_is(3, "abcde     Tab at five") &&
          row_is(4, "     Indented once and long enough that the paragraph wraps under") &&
          row_is(5, "     the indent here.") && row_is(6, "          Twice.") && row_is(7, "Page one.") &&
          row_is(8, bar) && row_is(9, "Page two.") && row_is(10, "") && row_is(11, bar) &&
          row_is(12, "Page three.") && row_is(13, ""), "F10",
          "tabs to the stops, the indent holding its paragraph, a bar below each hard page (08_edit_top)");
    memset(st, ' ', SCR_W); st[SCR_W] = 0;
    /* Doc group ends at column 66, "Pos" at 68 on the 76-cell face (bead
     * initech-tdnl.51; see status_line_is). */
    memcpy(st + 67 - 19, "Doc 1 Pg 3 Ln 1.17\"", 19);
    memcpy(st + 68, "Pos 1\"", 6);
    CHECK(row_is(23, st) && cursor_at(13, 0), "F10", "the status line: Pg 3 Ln 1.17\" (03_reveal)");
    fkey(F10, 0);
    tks("tabs\r");
    fkey(F3, ALT);
    CHECK(row_is(12, "Page two.[HRt]") && row_is(13, "[HPg]") && row_is(14, "Page three.[HRt]") && row_is(15, "") &&
          row_is(21, "") && row_is(22, "") && inv_run(15, 0, 1), "F10",
          "Reveal Codes: [HPg] on its own row, no label for the D4 group (03_reveal)");
    fkey(F3, ALT);
    CHECK(m_exit_calls == 0, "F10", "still running");
}

/* ---- slice 3 (bead initech-jojk): every expected row, prompt and status
 * line below is typed by hand from the real WP 5.1 screens of
 * ../wordperfect51-decomp mint/shots_wpMINT21..31 (re/mint-results-004.md),
 * never from spec/iword or face_a.c. WP's screens are 80 x 25; the face is
 * 76 x 24 (the Format screens drop one blank row, the Reveal Codes document
 * part is 10 rows, not 11). */
#define UP    0x48
#define DOWN  0x50
#define HOME  0x47
static void shift_f8(void) { fkey(F8, SHIFT); }
/* "<label>" at column 5 and its value at column 40 (MINT25 01_spacing_field:
 * "     6 - Line Spacing" ... "1" under x = 360 / 9) */
static int fmt_row_is(int line, const char *label, const char *value)
{
    char w[SCR_W + 1];
    memset(w, ' ', SCR_W); w[SCR_W] = 0;
    memcpy(w + 5, label, strlen(label));
    memcpy(w + 40, value, strlen(value));
    return row_is(line, w);
}

/* F11 FORMAT (Shift-F8; MINT21 01_format_menu / 02_format_line, MINT22
 * 02_just_menu / 04_typed, MINT25 01_spacing_field / 02_spacing_set). */
static void t_format(void)
{
    tk('\r');
    shift_f8();
    CHECK(row_is(0, "Format") && row_is(1, "     1 - Line") && row_is(23, "Selection: 0"), "F11",
          "Shift-F8: the Format screen, its blank row 1 dropped (01_format_menu)");
    tk('1');
    CHECK(row_is(0, "Format: Line") && row_is(2, "") && fmt_row_is(7, "3 - Justification", "Full") &&
          fmt_row_is(13, "6 - Line Spacing", "1") && fmt_row_is(15, "7 - Margins - Left", "1\"") &&
          row_is(23, "Selection: 0"), "F11", "1 Line: the values at the cursor (02_format_line)");
    tk('6');
    CHECK(row_is(23, "Selection: 6"), "F11", "6 Line Spacing: the field (MINT25 01_spacing_field)");
    tks("2\r");
    CHECK(fmt_row_is(13, "6 - Line Spacing", "2") && row_is(23, "Selection: 0"), "F11",
          "2 Enter: Line Spacing 2 (MINT25 02_spacing_set)");
    tk('6');
    tks("1\r");
    tk('3');
    CHECK(row_is(23, "Justification: 1 Left; 2 Center; 3 Right; 4 Full: 0"), "F11", "3 Justification (MINT22 02_just_menu)");
    tk('2');
    CHECK(fmt_row_is(7, "3 - Justification", "Center"), "F11", "2 Center");
    fkey(F7, 0);
    tks("Centered justification line.");
    /* MINT22 04_typed: "Centered justification line." starts at x = 162
     * (column 18) */
    CHECK(row_is(1, "                  Centered justification line."), "F11",
          "a centered line halfway between the margins (MINT22 04_typed, column 18)");
    tk('\r');
    tks("Bold me.");
    fkey(HOME, 0); fkey(LEFT, 0);
    CHECK(status_is("", "1.33\"", "3.85\"", 0), "F11",
          "Pos 3.85\" (two decimals, MINT32 03_typed): the group moved left, the inch mark kept");
    CHECK(m_exit_calls == 0, "F11", "still running");
}

/* WP5.1 03-09-92, phase 4 audit: zero-margin and PROBE.WP5. */
static void t_zero_margins(void)
{
    shift_f8(); tks("17\r\r");
    tks("7.\r\r");
    CHECK(g_ed.doc.len == 0, "margins", "blank and unreadable fields leave the offered margins");
    tks("71.25\r");
    CHECK(fmt_row_is(15, "7 - Margins - Left", "1.25\""), "margins", "fractional left preview");
    fkey(F1, 0);
    CHECK(g_ed.doc.len == 0, "margins", "Cancel discards the pending margin");
    tks("78\r8\r");
    CHECK(row_is(23, "ERROR: Margins overlap") && g_ed.doc.len == 0 && g_ed.cur == 0,
          "margins", "overlapping margins are refused without changing the document");
    fkey(F1, 0);
    tks("70\r0.00\r");
    CHECK(fmt_row_is(15, "7 - Margins - Left", "0\"") &&
          fmt_row_is(16, "              Right", "0\""), "margins", "both zero margins appear in Format");
    fkey(F7, 0);
    tks("margins");
    fkey(F10, 0); tks("ZERO.WP5\r");
}

/* Real WP5.1 fixmargin capture. Leave the rejected pair and reopen both fields. */
static void t_margin_retry(void)
{
    shift_f8(); tks("177\r2\r");
    CHECK(row_is(23, "ERROR: Margins overlap"), "margin-retry", "refusal remains visible");
    tks("72\r1\r");
    CHECK(fmt_row_is(15, "7 - Margins - Left", "2\"") &&
          fmt_row_is(16, "              Right", "1\"") &&
          row_is(23, "Selection: 0"), "margin-retry", "7 reopens a fresh pair of inputs");
}

/* initech-czeim. Real WP5.1 03-09-92, phase 5 word audit wp-WRAPL and
 * wp-WRAP (wrapped.txt): only Full justification lets a character start
 * on the right margin position; Left, Center and Right lines end at it.
 * 1"/1" holds 65 characters under Left; 2"/1.5" holds 51 under Full and
 * 50 under Left, Center and Right. initech-avzot: the 41-character
 * centered line starts at screen column 15 in wrapped.txt (WP's D4/05
 * column 25, x 2940), half a column right of its paper position. */
static void t_wrap_just(void)
{
    static const char *const s =
        "Centered double spaced text with wider margins that should wrap onto a second line here.";
    shift_f8(); tks("131"); fkey(F7, 0);
    tks("Saving tables to disk. The quick brown fox jumps over a lazy dog. End\r");
    tks("Saving tables to disk. The quick brown fox jumps over a lazy dogs. End\r");
    tks("Saving tables to disk. The quick brown fox jumps over a lazy doggo. End");
    CHECK(row_is(0, "Saving tables to disk. The quick brown fox jumps over a lazy dog.") &&
          row_is(1, "End") &&
          row_is(2, "Saving tables to disk. The quick brown fox jumps over a lazy") &&
          row_is(3, "dogs. End") &&
          row_is(4, "Saving tables to disk. The quick brown fox jumps over a lazy") &&
          row_is(5, "doggo. End"), "wrap", "Left wraps a 66-character line at 1\"/1\" (wp-WRAPL)");
    doc_reset(); paint_all();
    shift_f8(); tks("1317"); tks("2\r1.5\r"); fkey(F7, 0); tks(s); tk('\r');
    shift_f8(); tks("134"); fkey(F7, 0); tks(s); tk('\r');
    shift_f8(); tks("132"); fkey(F7, 0); tks(s); tk('\r');
    shift_f8(); tks("133"); fkey(F7, 0); tks(s);
    CHECK(row_is(0, "          Centered double spaced text with wider margins") &&
          row_is(1, "          that should wrap onto a second line here.") &&
          row_is(2, "          Centered double spaced text with wider margins that") &&
          row_is(3, "          should wrap onto a second line here.") &&
          row_is(4, "            Centered double spaced text with wider margins") &&
          row_is(5, "               that should wrap onto a second line here.") &&
          row_is(6, "              Centered double spaced text with wider margins") &&
          row_is(7, "                   that should wrap onto a second line here."),
          "wrap", "only Full holds 51 characters at 2\"/1.5\" (wp-WRAP)");
}

/* F12 LINE SPACING ON THE SCREEN (MINT25 03_typed / 04_reveal, MINT26
 * 02_typed, MINT30 03_typed). */
static void t_spacing(void)
{
    tk('\r');
    shift_f8(); tk('1'); tk('6'); tks("2\r"); fkey(F7, 0);
    tks("Double spaced paragraph that is long enough to wrap onto a second line of the page.\r");
    tks("Next.\r");
    shift_f8(); tk('1'); tk('6'); tks("1.5\r"); fkey(F7, 0);
    tks("One and a half.\rAgain.\rMid");
    shift_f8(); tk('1'); tk('6'); tks("1\r"); fkey(F7, 0);
    tks("single\rLast.");
    CHECK(row_is(0, "") && row_is(1, "Double spaced paragraph that is long enough to wrap onto a second") &&
          row_is(2, "") && row_is(3, "line of the page.") && row_is(4, "") && row_is(5, "Next.") && row_is(6, "") &&
          row_is(7, "One and a half.") && row_is(8, "") && row_is(9, "Again.") && row_is(10, "") &&
          row_is(11, "Midsingle") && row_is(12, "Last.") && row_is(13, ""), "F12",
          "2 and 1.5 take two rows, 1 one (MINT25 03_typed)");
    CHECK(status_is("", "2.83\"", "1.5\"", 0), "F12", "Ln 2.83\" = 1\" + (1+2+2+2+1.5+1.5+1)/6 (MINT25 03_typed)");
    fkey(F3, ALT);
    CHECK(row_is(12, "[Ln Spacing:1.5]One and a half.[HRt]") && row_is(13, "Again.[HRt]") &&
          row_is(14, "Mid[Ln Spacing:1]single[HRt]") && row_is(15, "Last.") && inv_run(15, 5, 1), "F12",
          "Reveal Codes: the [Ln Spacing:] labels (MINT25 04_reveal)");
    CHECK(row_is(9, "Last.") && row_is(8, "Midsingle"), "F12", "the cursor's line kept on the 10-row document part");
    fkey(F3, ALT);
    CHECK(m_exit_calls == 0, "F12", "still running");
}

/* F12b fractional spacing and scrolling by rows. */
static void t_spacing_rows(void)
{
    shift_f8(); tk('1'); tk('6'); tks("1.33\r");
    CHECK(fmt_row_is(13, "6 - Line Spacing", "1.33"), "F12", "1.33 shown as typed (MINT26 / MINT30)");
    fkey(F7, 0);
    tks("One and a third.\rTwo.\r");
    CHECK(row_is(0, "One and a third.") && row_is(1, "Two.") && row_is(2, ""), "F12",
          "1.33 takes one row: rounded to the nearest (MINT26 02_typed, MINT30 03_typed)");
    shift_f8(); tk('1'); tk('6'); tks("3\r"); fkey(F7, 0);
    tks("L0\rL1\rL2\rL3\rL4\rL5\rL6\rL7\rL8");
    /* "Two." is followed by eight triple-spaced lines: L0 on row 3 .. L6 on
     * row 21, L7 on 24 -- the screen scrolls by ROWS (MINT25 04_reveal), so
     * the top may be a blank row */
    CHECK(row_is(22, "L8") && row_is(19, "L7") && row_is(16, "L6") && row_is(0, "") && row_is(1, "L1"), "F12",
          "triple spacing scrolled by rows: the window starts on L0's last blank row");
    CHECK(m_exit_calls == 0, "F12", "still running");
}

/* F13 THE HOME PREFIX KEYS (Reference Manual p. 103-104; MINT27 02..18). */
static void t_home(void)
{
    tk('\r');
    fkey(HOME, 0); fkey(HOME, 0); fkey(UP, 0);
    shift_f8(); tk('1'); tk('3'); tk('1'); fkey(F7, 0);
    fkey(HOME, 0); fkey(HOME, 0); fkey(DOWN, 0);
    tks("Line one of the text.\rLine two goes here.\r");
    fkey(F6, 0); tks("Bold"); fkey(F6, 0); tks(" starts line three.\rFour.");
    fkey(UP, 0); fkey(HOME, 0); fkey(LEFT, 0);
    CHECK(status_is("", "1.5\"", "1\"", 0) && cursor_at(3, 0), "F13", "Up, Home, Left: the start of line three (MINT27 02)");
    fkey(F3, ALT);
    CHECK(inv_run(15, 6, 1), "F13", "... past [BOLD], on B (03_home_left_reveal)");
    fkey(F3, ALT);
    fkey(HOME, 0); fkey(RIGHT, 0);
    CHECK(status_is("", "1.5\"", "3.3\"", 0), "F13", "Home, Right: the end of the line (04_home_right)");
    fkey(HOME, 0); fkey(HOME, 0); fkey(HOME, 0); fkey(LEFT, 0);
    fkey(F3, ALT);
    CHECK(inv_run(15, 0, 6), "F13", "Home, Home, Home, Left: on [BOLD] (08_hhh_left_reveal)");
    fkey(F3, ALT);
    fkey(HOME, 0); fkey(HOME, 0); fkey(UP, 0);
    fkey(F3, ALT);
    CHECK(status_line_is(10, "", "1\"", "1\"", 0) && inv_run(12, 11, 5), "F13",
          "Home, Home, Up: after [Just:Left], on [HRt] (10_hh_up_reveal)");
    fkey(HOME, 0); fkey(HOME, 0); fkey(HOME, 0); fkey(UP, 0);
    CHECK(inv_run(12, 0, 11), "F13", "Home, Home, Home, Up: on [Just:Left] (12_hhh_up_reveal)");
    fkey(F3, ALT);
    fkey(HOME, 0); fkey(HOME, 0); fkey(DOWN, 0);
    CHECK(status_is("", "1.67\"", "1.5\"", 0), "F13", "Home, Home, Down: the end (13_hh_down)");
    fkey(UP, 0); fkey(UP, 0); fkey(HOME, 0); fkey(UP, 0);
    CHECK(status_is("", "1\"", "1\"", 0), "F13", "Home, Up: the top line of the screen (15_home_up)");
    fkey(HOME, 0); fkey(DOWN, 0);
    CHECK(status_is("", "1.67\"", "1.5\"", 0), "F13", "Home, Down: the bottom line, the column kept (16_home_down)");
    fkey(UP, 0); fkey(UP, 0); fkey(END, 0);
    CHECK(status_is("", "1.33\"", "2.9\"", 0), "F13", "End (18_end_key)");
    fkey(HOME, 0);
    tk('x');
    CHECK(row_is(2, "Line two goes here.x"), "F13", "a key after Home is itself (Home waits for an arrow)");
    CHECK(m_exit_calls == 0, "F13", "still running");
}

/* Finder sends update after the published scrollbar value changes. The
 * visible labels and the independently decoded save grade the viewport. */
static void scroll_to(int value)
{
    (void)tbx_set_scroll(1, tbx_host.scroll_len, value);
    ev(updateEvt, 1, 0);
}

static void click_cell(int row, int col)
{
    tbx_event_t e = {
        .what = mouseDown, .message = 1,
        .whereh = tbx_host.origin_h + 1 + 8 * col + 2,
        .wherev = tbx_host.origin_v + 16 * row + 8,
    };
    tbx_app_event(&e);
}

static void t_viewport(void)
{
    for (int i = 1; i <= 60; i++) {
        char label[8];
        snprintf(label, sizeof label, "ROW%02d", i);
        if (i > 1) tk('\r');
        tks(label);
    }
    fkey(HOME, 0); fkey(HOME, 0); fkey(UP, 0);
    CHECK(tbx_host.scroll_len > tbx_host.ch, "viewport", "a long document enables the bar");
    scroll_to(16);
    CHECK(row_is(0, "ROW02"), "viewport", "arrow down scrolls one row");
    scroll_to(tbx_host.scroll_val + tbx_host.ch - 16);
    CHECK(row_is(0, "ROW24"), "viewport", "page down retains one line of overlap");
    scroll_to(tbx_host.scroll_len - tbx_host.ch);
    CHECK(row_is(0, "ROW38") && row_is(22, "ROW60"), "viewport", "the thumb reaches the bottom");
    tbx_host.origin_h += 5; tbx_host.origin_v += 11;
    click_cell(0, 2); tk('X');
    CHECK(row_is(0, "ROXW38"), "viewport", "a click follows the scrolled and moved window");
    scroll_to(0);
    click_cell(0, 2); tk('Y');
    CHECK(row_is(0, "ROYW01"), "viewport", "a click returns the caret to the first line");
    fkey(F10, 0); tks("POINT.WP5\r");

    doc_reset();
    tks("alpha\r"); fkey(F6, 0); tks("bold"); fkey(F6, 0);
    fkey(F3, ALT);
    click_cell(1, 0); tk('Z');
    CHECK(row_is(1, "Zbold") && (m_face[1][0] & 1),
          "viewport", "clicking the first styled cell visits the styled text in Reveal");
}

/* WP5.1 Reference Cancel, Save and Retrieve. The native viewport is
 * eleven 16-pixel cells high here, so its final whole row is row ten. */
static void t_resize(void)
{
    tks("Keep resize text.");
    fkey(F10, 0);
    tbx_host.ch = 181;
    ev(updateEvt, 1, 0);
    CHECK(row_is(10, "Document to be Saved: "), "resize", "Save remains visible after shrinking");
    tks("ABORT");
    CHECK(row_is(10, "Document to be Saved: ABORT"), "resize", "the visible filename updates");
    fkey(F1, 0);
    CHECK(status_line_is(10, "", "1\"", "2.7\"", 0), "resize", "Cancel returns to the visible status");
    fkey(F10, SHIFT); tks("NOFILE\r");
    CHECK(row_is(10, "ERROR: File Not Found"), "resize", "the Retrieve error is visible");
    fkey(F1, 0); fkey(F1, 0);
    fkey(F1, SHIFT);
    CHECK(row_is(0, "Setup") && row_is(10, "Selection: 0"), "resize", "Setup keeps its selection row");
    fkey(F7, 0);
    fkey(F3, ALT);
    CHECK(row_is(10, "Press Reveal Codes to restore screen"), "resize", "Reveal remains visible");
    fkey(F3, ALT);
    fkey(F10, 0);
    tbx_host.ch = 45; tbx_host.cw = 69;
    ev(updateEvt, 1, 0);
    tks("ABORT");
    CHECK(!strncmp(m_scr[0], "Save as", 7) && !strncmp(m_scr[1], "ABORT", 5),
          "resize", "the smallest native frame shows the filename and its purpose");
    fkey(F1, 0);
    tbx_host.ch = 397; tbx_host.cw = 613;
    ev(updateEvt, 1, 0);
    fkey(F10, 0); tks("RESIZE.WP5\r");
}

/* WP5.1 03-09-92, phase 4 audit: word-right. */
static void t_word_right(void)
{
    tks("one two three");
    fkey(HOME, 0); fkey(HOME, 0); fkey(UP, 0);
    fkey(RIGHT, FLAIR_EVT_MOD_CONTROL_KEY); tk('X');
    CHECK(row_is(0, "one Xtwo three"), "word-right", "Ctrl-Right moves to the next word");
    doc_reset();
    tks("one,two three-four five.six\rseven\t");
    fkey(F6, 0); tks("eight"); fkey(F6, 0); tks("nineten");
    fkey(HOME, 0); fkey(HOME, 0); fkey(UP, 0);
    fkey(RIGHT, FLAIR_EVT_MOD_CONTROL_KEY); tk('X');
    fkey(RIGHT, FLAIR_EVT_MOD_CONTROL_KEY); tk('Y');
    fkey(RIGHT, FLAIR_EVT_MOD_CONTROL_KEY); tk('Z');
    CHECK(row_is(0, "one,two Xthree-four Yfive.six"), "word-right", "punctuation stays inside words");
    fkey(RIGHT, FLAIR_EVT_MOD_CONTROL_KEY); tk('W');
    CHECK(row_is(1, "Zseven    Weightnineten") && (m_face[1][10] & 1),
          "word-right", "hard return and Tab split words and typing takes the destination style");
    fkey(RIGHT, FLAIR_EVT_MOD_CONTROL_KEY); tk('V');
    CHECK(row_is(1, "Zseven    WeightninetenV"), "word-right", "an inline style change leaves the word whole");
}

/* WP5.1 03-09-92, fixtures/word-keys. Ctrl-Delete removes the word
 * owning the caret and its trailing spaces, even from inside that word. */
static void t_word_keys(void)
{
    tks("one-two  three");
    fkey(LEFT, CTRL);
    CHECK(status_is("", "1\"", "1.9\"", 0), "word-keys", "Ctrl-Left reaches three");
    fkey(LEFT, CTRL);
    CHECK(status_is("", "1\"", "1\"", 0), "word-keys", "Ctrl-Left crosses the gap and hyphenated word");
    fkey(RIGHT, CTRL); fkey(DEL, CTRL);
    CHECK(row_is(0, "one-two") && m_inv[0][9], "word-keys", "Ctrl-Delete removes three and keeps the gap");
    fkey(F10, 0); tks("WORDS.WP5\r");

    doc_reset();
    tks("alpha  beta  gamma");
    fkey(HOME, 0); fkey(LEFT, 0); fkey(RIGHT, 0); fkey(RIGHT, 0);
    fkey(DEL, CTRL);
    CHECK(row_is(0, "beta  gamma") && m_inv[0][0], "word-keys", "deletion starts at the beginning of the word");
    fkey(F1, 0); tk('1');
    CHECK(row_is(0, "alpha  beta  gamma"), "word-keys", "Undelete restores the word and its spaces");
    fkey(HOME, 0); fkey(LEFT, 0);
    for (int i = 0; i < 5; i++) fkey(RIGHT, 0);
    fkey(DEL, CTRL);
    CHECK(row_is(0, "beta  gamma"), "word-keys", "the space before beta belongs to alpha");
    doc_reset();
    tks("aaaa   bbbb cccc");
    fkey(HOME, 0); fkey(LEFT, 0);
    for (int i = 0; i < 6; i++) fkey(RIGHT, 0);
    fkey(DEL, CTRL);
    CHECK(row_is(0, "aaaa  bbbb cccc"), "word-keys", "from inside the gap, remove its remaining spaces");

    doc_reset();
    tks("bold"); fkey(F6, 0); tks("two"); fkey(F6, 0); tks("words end");
    fkey(HOME, 0); fkey(LEFT, 0); fkey(DEL, CTRL);
    CHECK(row_is(0, "end") && m_face[0][0] == 0, "word-keys", "appearance changes do not split a word");
}

static void t_word_wrapped(void)
{
    fkey(F10, SHIFT); tks("LONG.WP5\r");
    fkey(HOME, 0); fkey(HOME, 0); fkey(UP, 0);
    fkey(RIGHT, CTRL); tk('X');
    CHECK(row_is(1, "aaaaaaa Xtail"), "word-wrap", "Ctrl-Right crosses a wrapped word");
    fkey(F10, 0); tks("LONGEDIT.WP5\r");
}

/* F14 ATTRIBUTES GIVEN TO A BLOCK; THE SIZE MENU (MINT28 01..13, 17..19). */
static void t_block_attr(void)
{
    tk('\r');
    tks("abc def ghi");
    fkey(LEFT, 0); fkey(LEFT, 0); fkey(LEFT, 0);
    fkey(F4, ALT);
    fkey(END, 0);
    fkey(F6, 0);
    CHECK(faces_are(1, 8, 11, IW_A_BOLD) && faces_are(1, 0, 8, 0) && status_is("", "1.17\"", "2.1\"", 0), "F14",
          "Block, F6: the block bold, Block off, the cursor after it (MINT28 02_bolded)");
    fkey(HOME, 0); fkey(LEFT, 0);
    for (int i = 0; i < 4; i++) fkey(RIGHT, 0);
    fkey(F4, ALT);
    for (int i = 0; i < 3; i++) fkey(RIGHT, 0);
    fkey(F8, CTRL);
    CHECK(row_is(23, "Attribute: 1 Size; 2 Appearance: 0"), "F14", "Ctrl-F8 with Block on (07_font_menu_block)");
    tk('2');
    CHECK(row_is(23, "1 Bold 2 Undln 3 Dbl Und 4 Italc 5 Outln 6 Shadw 7 Sm Cap 8 Redln 9 Stkout: 0"), "F14",
          "2 Appearance (08_appear_menu_block)");
    tk('4');
    CHECK(faces_are(1, 4, 7, IW_A_ITALIC) && status_is("", "1.17\"", "1.7\"", 0), "F14", "4 Italc: \"def\" italic (09_italic)");
    fkey(F8, CTRL);
    CHECK(row_is(23, "1 Size; 2 Appearance; 3 Normal: 0"), "F14", "Ctrl-F8, Block off (17_font_menu)");
    tk('1');
    CHECK(row_is(23, "1 Suprscpt; 2 Subscpt; 3 Fine; 4 Small; 5 Large; 6 Vry Large; 7 Ext Large: 0"), "F14",
          "1 Size (18_size_menu)");
    tk('1');
    fkey(F3, ALT);
    CHECK(row_is(13, "abc [ITALC]def[italc][SUPRSCPT][suprscpt] [BOLD]ghi[bold]"), "F14",
          "1 Suprscpt: its pair at the cursor, after [italc] (labels: 21_sizes_reveal_b)");
    fkey(F3, ALT);
    CHECK(m_exit_calls == 0, "F14", "still running");
}

/* F15 MOVE WITHOUT A BLOCK (MINT31 02..15; MINT29 14). */
static void t_move_nb(void)
{
    tk('\r');
    tks("First sentence here. Second sentence follows.  Third one.\rPara two line.\rLast para.");
    fkey(HOME, 0); fkey(HOME, 0); fkey(UP, 0); fkey(DOWN, 0);
    for (int i = 0; i < 25; i++) fkey(RIGHT, 0);
    fkey(F4, CTRL);
    CHECK(row_is(23, "Move: 1 Sentence; 2 Paragraph; 3 Page; 4 Retrieve: 0"), "F15", "Ctrl-F4, Block off (02_move_menu)");
    tk('1');
    CHECK(band(1, 21, 26) && row_is(23, "1 Move; 2 Copy; 3 Delete: 0"), "F15",
          "1 Sentence: \"Second sentence follows.  \" highlighted (03_sentence)");
    tk('1');
    CHECK(row_is(1, "First sentence here. Third one.") &&
          status_is("Move cursor; press Enter to retrieve.", "1.17\"", "3.1\"", 0), "F15", "1 Move: cut (05_move_prompt)");
    fkey(HOME, 0); fkey(HOME, 0); fkey(DOWN, 0);
    tk('\r');
    CHECK(row_is(3, "Last para.Second sentence follows.") && status_is("", "1.5\"", "2\"", 0), "F15",
          "Enter: retrieved, the cursor in front (06_retrieved)");
    fkey(HOME, 0); fkey(HOME, 0); fkey(UP, 0); fkey(DOWN, 0); fkey(DOWN, 0); fkey(RIGHT, 0); fkey(RIGHT, 0);
    fkey(F4, CTRL);
    tk('2');
    CHECK(band(2, 0, 14), "F15", "2 Paragraph: \"Para two line.\" highlighted (08_paragraph)");
    tk('2');
    CHECK(status_is("Move cursor; press Enter to retrieve.", "1.5\"", "1\"", 0), "F15",
          "2 Copy: the cursor at the paragraph's end (09_copy_prompt)");
    fkey(HOME, 0); fkey(HOME, 0); fkey(DOWN, 0);
    tk('\r');
    CHECK(row_is(3, "Last para.Second sentence follows.  Para two line.") && status_is("", "1.5\"", "4.6\"", 0), "F15",
          "Enter: the paragraph with its [HRt] (10_para_copied)");
    fkey(F4, CTRL);
    tk('3');
    fkey(F1, 0);
    CHECK(status_is("", "1.67\"", "1\"", 0), "F15", "3 Page, F1: the cursor at the page's end (13_page_cancel)");
    fkey(F4, CTRL);
    tk('4');
    CHECK(row_is(23, "Retrieve: 1 Block: 0"), "F15", "4 Retrieve (14_retrieve_menu)");
    tk('1');
    CHECK(row_is(4, "Para two line.") && status_is("", "1.67\"", "1\"", 0), "F15",
          "1 Block: the paragraph again, the cursor in front (15_retrieved_again)");
    CHECK(m_exit_calls == 0, "F15", "still running");
}

/* initech-mxjjh. Real WP5.1 03-09-92, phase 5 word audit wp-PARA
 * (para-at-eof.txt, copy-chosen.txt, retrieved.txt, PARA.WP5): on the
 * empty last line, Move > Paragraph takes the paragraph above it. */
static void t_move_para_eof(void)
{
    tks("First para.\rSecond para.\r");
    fkey(F4, CTRL); tk('2');
    CHECK(row_is(23, "1 Move; 2 Copy; 3 Delete: 0") && band(1, 0, 12), "para-eof",
          "2 Paragraph on the empty last line selects the paragraph above (para-at-eof)");
    tk('2');
    CHECK(status_is("Move cursor; press Enter to retrieve.", "1.33\"", "1\"", 0), "para-eof",
          "2 Copy: the cursor stays on the empty last line (copy-chosen)");
    fkey(HOME, 0); fkey(HOME, 0); fkey(UP, 0); tk('\r');
    CHECK(row_is(0, "Second para.") && row_is(1, "First para.") && row_is(2, "Second para.") &&
          row_is(3, ""), "para-eof", "Enter retrieves the copy at the top (retrieved, PARA.WP5)");
}

/* initech-nkxkf. Real WP5.1 03-09-92, phase 5 word audit wp-GOTO
 * (after-f7-1, after-f7-2, after-n) and wp-MENU (format-after-down): a
 * key that is not an answer closes Go To (F7 is taken by the closing) and
 * the Format screen (Down), and the next key acts on the document. */
static void t_prompt_cancel(void)
{
    tks("First line.\rSecond line.");
    fkey(HOME, CTRL);
    CHECK(row_is(23, "Go to"), "prompt-cancel", "Ctrl-Home asks Go to (goto-prompt)");
    fkey(F7, 0);
    CHECK(g_mode == M_EDIT && row_is(1, "Second line.") && g_ed.cur == g_ed.doc.len, "prompt-cancel",
          "F7 at Go to closes it and nothing else (after-f7-1)");
    fkey(F7, 0);
    CHECK(g_mode == M_SAVEQ, "prompt-cancel", "the second F7 asks to save (after-f7-2)");
    tk('n');
    CHECK(g_mode == M_EXITQ && row_is(1, "Second line."), "prompt-cancel", "n answers No and asks Exit WP? (after-n)");
    fkey(F1, 0);
    doc_reset(); paint_all();
    tks("One two three.");
    shift_f8();
    CHECK(row_is(0, "Format"), "prompt-cancel", "Shift-F8 shows Format (format-menu)");
    fkey(DOWN, 0);
    tk('y');
    CHECK(g_mode == M_EDIT && row_is(0, "One two three.y"), "prompt-cancel",
          "Down closes Format and y is typed (format-after-down)");
}

/* ---- F16 PAGES: PgUp / PgDn and Go To (bead initech-1zk9; audit
 * docs/audits/2026-10-23-iword L024 / L025). Every expected status line and
 * row is typed by hand from the REAL WordPerfect 5.1 driven by fixtures/
 * iword-goto/goto.steps (the shots beside it) -- never from face_a.c or
 * edit.c. The document is the mint's: its first key (Return) left a blank
 * first line, then two hard pages, "Page three." and 54 Returns (the soft
 * page after IW_WP5_LINES_PER_PAGE lines), "Page four soft." / "Four
 * again.". Reference Manual, Cursor Movement p. 104; Go To p. 223-224. */
#define PGUP  0x49
#define PGDN  0x51
/* the status line with the page: as status_line_is, "Doc 1 Pg <pg> Ln .." */
static int status_pg(int pg, const char *ln, const char *pos)
{
    char w[SCR_W + 1], doc[40];
    memset(w, ' ', SCR_W); w[SCR_W] = 0;
    memcpy(w, "A:\\NAV1", 7);                /* saved before the navigation */
    snprintf(doc, sizeof doc, "Doc 1 Pg %d Ln %s", pg, ln);
    memcpy(w + 67 - strlen(doc), doc, strlen(doc));
    memcpy(w + 68, "Pos ", 4);
    memcpy(w + 72, pos, strlen(pos));
    return row_is(23, w);
}
static void ctrl_home(void) { fkey(HOME, CTRL); }
static int same_file(const char *a, const char *b)
{
    char ha[1024], hb[1024];
    FILE *fa, *fb;
    int ca, cb, same = 1;
    host_name(a, ha); host_name(b, hb);
    fa = fopen(ha, "rb"); fb = fopen(hb, "rb");
    if (!fa || !fb) { if (fa) fclose(fa); if (fb) fclose(fb); return 0; }
    do { ca = fgetc(fa); cb = fgetc(fb); if (ca != cb) same = 0; } while (same && ca != EOF);
    fclose(fa); fclose(fb);
    return same;
}
static void t_pages(void)
{
    tk('\r');
    tks("Page one line one.\rPage one line two.");
    ev(keyDown, (0x1C << 8) | '\r', CTRL);
    tks("Page two line one.\rPage two second line here.");
    ev(keyDown, (0x1C << 8) | '\r', CTRL);
    tks("Page three.");
    for (int i = 0; i < 54; i++) tk('\r');
    tks("Page four soft.\rFour again.");
    fkey(F10, 0); tks("nav1\r");
    CHECK(status_pg(4, "1.17\"", "2.1\""), "F16", "typed: Pg 4 Ln 1.17\" Pos 2.1\" (01_typed: the soft page after 54 lines)");
    fkey(HOME, 0); fkey(HOME, 0); fkey(UP, 0);
    CHECK(status_pg(1, "1\"", "1\""), "F16", "Home, Home, Up (02_top)");
    fkey(PGDN, 0);
    CHECK(status_pg(2, "1\"", "1\"") && row_is(0, "Page two line one.") && cursor_at(0, 0), "F16",
          "PgDn: the first line of page 2, at the top of the screen (03_pgdn)");
    fkey(PGDN, 0);
    CHECK(status_pg(3, "1\"", "1\"") && row_is(0, "Page three.") && cursor_at(0, 0), "F16", "PgDn: page 3 (04_pgdn2)");
    fkey(PGDN, 0);
    CHECK(status_pg(4, "1\"", "1\"") && row_is(0, "Page four soft.") && row_is(1, "Four again.") && row_is(2, "") &&
          cursor_at(0, 0), "F16", "PgDn: the soft page 4 (05_pgdn3)");
    fkey(PGDN, 0);
    CHECK(status_pg(4, "1.17\"", "2.1\""), "F16", "PgDn on the last page: the end of the document (06_pgdn_last)");
    fkey(PGUP, 0);
    CHECK(status_pg(3, "1\"", "1\"") && row_is(0, "Page three.") && cursor_at(0, 0), "F16", "PgUp: page 3 (07_pgup)");
    fkey(HOME, 0); fkey(HOME, 0); fkey(UP, 0);
    fkey(PGUP, 0);
    CHECK(status_pg(1, "1\"", "1\""), "F16", "PgUp on page 1 stays at its top (08_pgup_first)");
    for (int i = 0; i < 5; i++) fkey(RIGHT, 0);
    fkey(DOWN, 0);
    CHECK(status_pg(1, "1.33\"", "1.4\""), "F16", "Right x5, Down (09_col5_line2)");
    fkey(PGDN, 0);
    CHECK(status_pg(2, "1\"", "1\""), "F16", "PgDn: the column is not kept (10_pgdn_col)");
    fkey(DOWN, 0);
    for (int i = 0; i < 10; i++) fkey(RIGHT, 0);
    CHECK(status_pg(2, "1.17\"", "2\""), "F16", "Down, Right x10 (11_p2_line2)");
    fkey(PGUP, 0);
    CHECK(status_pg(1, "1\"", "1\"") && row_is(1, "Page one line one."), "F16", "PgUp from mid page 2: page 1 (12_pgup_mid)");
    fkey(PGDN, CTRL); fkey(PGDN, SHIFT); fkey(PGUP, ALT);
    CHECK(status_pg(1, "1\"", "1\""), "F16", "Ctrl-PgDn, Shift-PgDn, Alt-PgUp do nothing");
    fkey(HOME, 0); fkey(HOME, 0); fkey(UP, 0);
    ctrl_home();
    CHECK(row_is(23, "Go to "), "F16", "Ctrl-Home: \"Go to \" alone on the status line (13_goto_prompt)");
    tk('3');
    CHECK(row_is(23, "Go to 3"), "F16", "Go To digits: the 3 shows on the prompt (14_goto_3)");
    tk('\r');
    CHECK(status_pg(3, "1\"", "1\"") && row_is(0, "Page three.") && cursor_at(0, 0), "F16",
          "Go To 3 Enter: the top of page 3 (15_goto_3_enter)");
    ctrl_home(); tk('9'); tk('\r');
    CHECK(status_pg(4, "1\"", "1\"") && row_is(0, "Page four soft."), "F16", "Go To 9: past the end, the last page (16_goto_9)");
    ctrl_home(); tk('0'); tk('\r');
    CHECK(status_pg(1, "1\"", "1\""), "F16", "Go To 0: page 1 (17_goto_0)");
    ctrl_home(); tk('2'); fkey(ESC, 0);
    CHECK(status_pg(1, "1\"", "1\"") && row_is(1, "Page one line one."), "F16", "Go To 2, Esc: cancelled, nothing typed (18_goto_2_esc)");
    ctrl_home(); tk('2'); fkey(F1, 0);
    CHECK(status_pg(1, "1\"", "1\"") && row_is(1, "Page one line one."), "F16", "Go To 2, F1: cancelled (19_goto_2_f1)");
    fkey(HOME, 0); fkey(HOME, 0); fkey(UP, 0);
    ctrl_home(); tk('2'); tk(8);
    CHECK(row_is(23, "Go to "), "F16", "Go To 2, Backspace: the 2 is gone (20_goto_bs)");
    tk('\r');
    CHECK(status_pg(1, "1\"", "1\"") && row_is(0, ""), "F16", "Enter with no number: the cursor stays (21_goto_bs_enter)");
    ctrl_home(); tk('1'); tk('2');
    CHECK(row_is(23, "Go to 12"), "F16", "Go To 12 (22_goto_12)");
    tk('\r');
    CHECK(status_pg(4, "1\"", "1\""), "F16", "Go To 12 Enter: the last page (23_goto_12_enter)");
    ctrl_home(); tk('2'); tk('\r');
    fkey(DOWN, 0); fkey(RIGHT, 0); fkey(RIGHT, 0); fkey(RIGHT, 0);
    CHECK(status_pg(2, "1.17\"", "1.3\""), "F16", "Go To 2, Down, Right x3 (24_p2_mid)");
    ctrl_home(); fkey(UP, 0);
    CHECK(status_pg(2, "1\"", "1\""), "F16", "Go To, Up: the top of the page (25_goto_up)");
    ctrl_home(); fkey(DOWN, 0);
    CHECK(status_pg(2, "1.17\"", "1\""), "F16", "Go To, Down: the page's last line (26_goto_down)");
    fkey(HOME, 0); fkey(HOME, 0); fkey(UP, 0);
    ctrl_home(); tk('w');
    CHECK(status_pg(1, "1.33\"", "2.6\""), "F16", "Go To, w: just past the next w (27_goto_char)");
    ctrl_home(); ctrl_home();
    CHECK(status_pg(1, "1\"", "1\""), "F16", "Go To twice: back where the cursor was (28_goto_twice)");
    ctrl_home(); tk('4'); tk('\r');
    CHECK(status_pg(4, "1\"", "1\"") && row_is(0, "Page four soft."), "F16", "Go To 4: the soft page (29_goto_4_soft)");
    ctrl_home(); tk('Z');
    CHECK(status_pg(4, "1\"", "1\"") && row_is(0, "Page four soft."), "F16", "Go To, Z: not found, the cursor stays (p. 223 Not Found)");
    ctrl_home(); tk('7'); tk('7'); fkey(ESC, 0);
    fkey(F7, 0);
    CHECK(row_is(23, "Save Document? Yes (No)                              (Text was not modified)"), "F16",
          "Go To digits never went into the document: (Text was not modified)");
    fkey(F1, 0);
    fkey(HOME, 0); fkey(HOME, 0); fkey(DOWN, 0);   /* where NAV1 was saved from */
    fkey(F10, 0); tks("nav2\r");
    CHECK(same_file("NAV1", "NAV2"), "F16", "NAV2 saved after the navigation is NAV1 byte for byte");
    CHECK(m_exit_calls == 0, "F16", "still running");
}

/* ---- F17 FILE NAMES WITH SPACES (bead initech-10bx; audit L015): a space
 * typed at "Document to be Saved:" / "Document to be Retrieved:" stays in the
 * name, so the name is refused -- pubs/manuals/initechword-reference/
 * ref-f.tex "Filenames": letters, digits, - and _ (now also ! for the
 * captured .BK! backup); spaces are refused with ERROR: Invalid file name, and
 * never quietly turned into another, existing, name. */
static void t_names(void)
{
    long before;
    tks("Sentinel text");
    fkey(F10, 0); tks("badname.wp5\r");
    CHECK(status_is("A:\\BADNAME.WP5", "1\"", "2.3\"", 0), "F17", "the sentinel BADNAME.WP5 saved");
    fkey(F10, 0); tks("keep\r");
    before = file_size("BADNAME.WP5");
    fkey(F7, 0); tk('n'); tk('n');
    tks("Other");
    fkey(F10, 0); tks("bad name.wp5");
    CHECK(row_is(23, "Document to be Saved: bad name.wp5"), "F17", "the space shows as typed");
    tk('\r');
    CHECK(row_is(23, "ERROR: Invalid file name"), "F17", "Save \"bad name.wp5\": ERROR: Invalid file name");
    tk(' ');
    CHECK(row_is(23, "Document to be Saved: bad name.wp5"), "F17", "a key returns to the prompt, the name kept for correcting");
    CHECK(file_size("BADNAME.WP5") == before && same_file("BADNAME.WP5", "KEEP"), "F17",
          "BADNAME.WP5 (the name without the space) is untouched");
    for (int i = 0; i < 9; i++) tk(8);
    tks("name");
    CHECK(row_is(23, "Document to be Saved: badname"), "F17", "Backspace corrects the name");
    tk('\r');
    CHECK(status_is("A:\\BADNAME", "1\"", "1.5\"", 0) && file_size("BADNAME") > 0, "F17", "the corrected name saves");
    fkey(F10, 0); tks(" lead\r");
    CHECK(row_is(23, "ERROR: Invalid file name"), "F17", "a leading space is refused");
    tk(' '); fkey(F1, 0);
    fkey(F10, 0); tks("trail \r");
    CHECK(row_is(23, "ERROR: Invalid file name") && file_size("TRAIL") < 0, "F17", "a trailing space is refused, TRAIL not written");
    tk(' '); fkey(F1, 0);
    fkey(F7, 0); tk('n'); tk('n');
    fkey(F10, SHIFT); tks("bad name.wp5\r");
    CHECK(row_is(23, "ERROR: Invalid file name"), "F17", "Retrieve \"bad name.wp5\": ERROR: Invalid file name");
    tk(' ');
    CHECK(row_is(23, "Document to be Retrieved: bad name.wp5") && row_is(0, ""), "F17",
          "Retrieve did not bring in BADNAME.WP5's text");
    CHECK(m_exit_calls == 0, "F17", "still running");
}

#else
/* F6 SMALL BUFFERS: thousands of keys through compaction to the size limit;
 * the saved text is the typed text (judged here by the model: SRt = ' '). */
static char g_model[8192];
static void t_small(void)
{
    uint32_t n = 0, r = 0x1234u;
    int errors = 0;
    for (int i = 0; i < 6000; i++) {
        char c;
        r ^= r << 13; r ^= r >> 17; r ^= r << 5;
        c = (r % 7u == 0u) ? ' ' : (char)('a' + r % 26u);
        tk(c);
        if (m_scr[23][0] == 'E') { errors++; tk(' '); /* any key: back */ break; }
        g_model[n++] = c;
    }
    CHECK(errors == 1, "F6", "the size limit is refused visibly (ERROR: Document too large)");
    CHECK(n == 4096u - 327u, "F6", "the document filled to the bank exactly");
    fkey(F10, 0);
    tks("big\r");
    CHECK(file_size("BIG") == 4096, "F6", "saved: prefix + the full body");
    {
        char hp[1024];
        static unsigned char b[8192];
        FILE *f;
        size_t k;
        host_name("BIG", hp);
        f = fopen(hp, "rb");
        k = f ? fread(b, 1, sizeof b, f) : 0;
        if (f) fclose(f);
        int same = k == 4096u;
        for (uint32_t i = 0; same && i < n; i++) {
            char c = (char)(b[327 + i] == 0x0D ? ' ' : b[327 + i]);
            if (c != g_model[i]) same = 0;
        }
        CHECK(same, "F6", "the saved text is the typed text across compactions");
    }
}
#endif

int main(int argc, char **argv)
{
    if (argc != 2) { fprintf(stderr, "usage: %s <scratch-dir>\n", argv[0]); return 2; }
    m_dir = argv[1];
    g_ctr = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (g_ctr == MAP_FAILED) { perror("mmap"); return 2; }
    g_ctr[0] = g_ctr[1] = 0;
#ifdef IWORD_SMALL_BUFFERS
    launch("small", t_small);
#else
    launch("flow", t_flow);
    launch("relaunch", t_relaunch);
    launch("clean_close", t_clean_close);
    launch("clean_menu", t_clean_menu);
    launch("clean_f7", t_clean_f7);
    launch("dirty_close_cancel", t_dirty_close_cancel);
    launch("dirty_save_exit", t_dirty_save_exit);
    launch("dirty_enter_default", t_dirty_enter_default);
    launch("block", t_block);
    launch("question", t_question);
    launch("tabs", t_tabs);
    launch("errors", t_errors);
    launch("into", t_into);
    launch("codes", t_codes);
    launch("format", t_format);
    launch("zero_margins", t_zero_margins);
    launch("margin_retry", t_margin_retry);
    launch("wrap_just", t_wrap_just);
    launch("spacing", t_spacing);
    launch("spacing_rows", t_spacing_rows);
    launch("home", t_home);
    launch("viewport", t_viewport);
    launch("resize", t_resize);
    launch("word_right", t_word_right);
    launch("word_keys", t_word_keys);
    launch("word_wrapped", t_word_wrapped);
    launch("block_attr", t_block_attr);
    launch("move_nb", t_move_nb);
    launch("move_para_eof", t_move_para_eof);
    launch("prompt_cancel", t_prompt_cancel);
    launch("pages", t_pages);
    launch("names", t_names);
#endif
    printf("test_iword_face: %d checks, %d failures\n", g_ctr[0], g_ctr[1]);
    return g_ctr[1] == 0 ? 0 : 1;
}
