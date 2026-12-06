/*
 * apps/initechword/app/face_a.c -- WORD.EXE, InitechWord's Face A: the WordPerfect
 * 5.1 editing screen, drawn natively in a FLAIR window by a disk-launched
 * application (THE ARTIFACT).
 *
 * Uses the SDK INT 81h Toolbox gate.
 *
 * THE SCREEN, laid out from the real WordPerfect 5.1 (../wordperfect51-
 * decomp/goldens/minted/MINT0x.shots, an 80 x 25 text screen): the editing
 * area from line 0, text from column 0 (the 1" left margin is the screen's
 * left edge), and the STATUS LINE on the last line -- at its left the
 * document's name once it has one ("C:\WP51\MINT01", MINT01.shots/
 * 04_saved.png), at its right "Doc 1 Pg 1 Ln 1" Pos 1"": the "Doc .. Ln"
 * group RIGHT-aligned to end at column 67 and "Pos" at column 69 whatever
 * the widths (01_edit "Ln 1"" starts at column 52, MINT02 02_typed "Ln
 * 1.17"" at 49; "Pos" at 69 in both). Caps Lock shows "POS" (Reference
 * Manual, Caps Lock "Status Line", PDF 74). The window is 76 x 24 cells
 * (FLAIR_SCREEN 640 x 480 less the menu bands and the frame), so 23 lines
 * of text show where the DOS screen shows 24; the 65-column line (1"/1"
 * margins at 10 pitch, include/iword/wp5_format.h) and the whole status line
 * fit. WordPerfect's blue field is the Toolbox's NAVY with WHITE text
 * (toolbox_gate.h Sec 7 tokens); the cursor is the cell in reverse
 * video (WP's is the hardware underline; a cell API has no underline --
 * authored adaptation). A hard page shows as a row of '=' BELOW its line,
 * a screen row of its own that is no document line (MINT03.shots/
 * 02_typed.png: the empty hard-page line, then the bar; ../wordperfect51-
 * decomp mint/shots_wpMINT09/08_edit_top.png: "Page one." then the bar).
 *
 * KEYS. Typing, Enter (hard return), Backspace, Delete, the arrows, End (the
 * end of the line) and WP's HOME PREFIX (slice 3, below). Word wrap as
 * WordPerfect stores it (apps/initechword/core/edit.c).
 * ATTRIBUTE CODES (bead initech-jojk, P2 slice 1; apps/initechword/core/codes.c):
 *   F6 Bold, F8 Underline -- "both an on and off code are inserted, with the
 *                   cursor resting just before the off code"; the key again
 *                   moves past it (Reference Manual, Attributes p. 36-37).
 *   Ctrl-F8 Font    the Font menu on the status line, then 1 Size (all
 *                   seven), 2 Appearance (all nine) or 3 Normal; the menu
 *                   lines and the sixteen attribute numbers are the real WP
 *                   5.1's (include/iword/reveal_codes.h; slice 3, MINT28).
 *                   Base Font and Print Color are omitted (README).
 *   Alt-F3 Reveal   the split screen: the document, the status line, the
 *   Codes           ruler, the codes pane (every code by its label, the
 *                   cursor's unit highlighted; 10 rows, the 11th blank as
 *                   WP leaves it, MINT16) and "Press Reveal Codes to restore
 *                   screen". In Reveal Codes, Backspace / Delete on an
 *                   attribute code delete it and its partner (MINT08); on the
 *                   editing screen WP asks "Delete [BOLD]? No (Yes)" (the
 *                   code's label; MINT11 01_bs_prompt / 02_del_prompt): y
 *                   deletes the pair, any other key steps over the code.
 * SLICE 2 (bead initech-jojk; the real WP.EXE in ../wordperfect51-decomp
 * mint/wpMINT09..16.steps, re/mint-results-003.md; apps/initechword/core/block.c):
 *   Tab, F4         [Tab] / [->Indent]: to the next tab stop; an indent
 *                   holds the rest of its paragraph at that margin (MINT09).
 *   Ctrl-Enter      a hard page: the bar below its line (MINT09).
 *   Alt-F4 Block    on / off; "Block on" at the left of the status line
 *                   (MINT12 01_block_on; WP blinks it, drawn steady here),
 *                   the block from the anchor to the cursor highlighted
 *                   (WP's red band; the Toolbox has GRAY: BLACK on GRAY,
 *                   authored), the cursor cell outside it. While Block is on
 *                   only the cursor keys, Alt-F4, Ctrl-F4, Delete /
 *                   Backspace, Alt-F3 and F1 / Esc (Block off) act.
 *   Ctrl-F4 Move    with Block on: "Move: 1 Block: 0", then 1: "1 Move;
 *                   2 Copy; 3 Delete: 0" (MINT12 03/04 without the omitted
 *                   choices, README). 1 Move cuts and 2 Copy copies
 *                   the block, then "Move cursor; press Enter to retrieve."
 *                   (05_move_prompt, with Doc .. Pos at the right): the
 *                   cursor keys move, Enter puts it in front of the cursor;
 *                   3 Delete deletes it. Tabular Column, Rectangle and
 *                   Append are omitted (README); another key is ignored.
 *   Delete / Bksp   with Block on: "Delete Block? No (Yes)" (09_delete_prompt):
 *                   y deletes it, any other key keeps it.
 * SLICE 3 (bead initech-jojk; the real WP.EXE in ../wordperfect51-decomp
 * mint/wpMINT21..24.steps, re/mint-results-004.md):
 *   Shift-F8 Format the Format screen (mint/shots_wpMINT21/01_format_menu),
 *                   1 Line: the Format: Line screen (02_format_line) with the
 *                   values at the cursor; 3 Justification "1 Left; 2 Center;
 *                   3 Right; 4 Full: 0" on the bottom row (MINT22
 *                   02_just_menu); 7 Margins: the Left then the Right field
 *                   take a measurement in inches (04_left_typed "1.3_",
 *                   05_right_field), Enter after each; F7 back to the
 *                   document, Enter / 0 back to Format, Enter / 0 there to
 *                   the document. The other selections are omitted
 *                   (README; the key is ignored). Each setting goes in as WP puts
 *                   it (apps/initechword/core/edit.c iw_ed_margins / iw_ed_just).
 *   The document sits on the paper as WP shows it: screen column 0 is 1"
 *                   whatever the margins (MINT21 text at column 3 under
 *                   1.3"), a centered / right-justified line where the
 *                   justification puts it (MINT22 04_typed), Pos the paper
 *                   position (MINT23 "Pos 1.25""); the Reveal Codes ruler
 *                   follows the margins at the cursor (include/iword/
 *                   reveal_codes.h "the ruler").
 *   6 Line Spacing  a number, Enter (MINT25 01/02, MINT30): [Ln Spacing:]
 *                   at the cursor. A line takes its spacing rounded to the
 *                   nearest whole row, the extra rows blank below it, and the
 *                   screen scrolls by rows (MINT25 03_typed / 04_reveal,
 *                   MINT26, MINT30); Ln counts the spacing (MINT25 2.83").
 *   Home            a PREFIX (Reference Manual p. 103-104; MINT27): Home,
 *                   Left / Home, Home, Left the line's first character past
 *                   its codes, Home x3, Left before them, Home, Right the
 *                   line's end, Home, Up / Home, Down the screen's top /
 *                   bottom line, Home, Home, Up / Down the document's top
 *                   (after its formatting codes; x3 before them) / end.
 *   Block + F6, F8, Ctrl-F8 ("Attribute: 1 Size; 2 Appearance: 0")
 *                   the attribute given to the block (p. 37; MINT28).
 *   Ctrl-F4         with Block off: "Move: 1 Sentence; 2 Paragraph; 3 Page;
 *                   4 Retrieve: 0" -- 1..3 highlight the text and offer the
 *                   block's menu (MINT31), 4 "Retrieve: 1 Block; ..." puts
 *                   the last moved / copied text back (MINT29 14, MINT31 15).
 * The text between the codes is drawn in its face through DRAWCELLS (bold,
 * italic, underline synthesized by the Font Manager rules, spec/
 * toolbox_gate.h Sec 7a STYLE). WordPerfect itself shows attributes as
 * colours on a colour text screen (MINT01.shots/02_typed.png: bold bright
 * white, underline on grey; MINT06: italic yellow); the four Toolbox colour
 * tokens cannot, so Face A draws the face itself -- authored adaptation. The
 * ruler band is BLACK on GRAY where WP's is red (same reason).
 *   F10 Save        "Document to be Saved: " (Reference Manual, Exit p. 195,
 *                   PDF 213; Save p. 564, PDF 582): the current name is
 *                   offered, a character typed first replaces it (Save p.
 *                   565, PDF 583), Enter saves; an existing file asks
 *                   "Replace A:\NAME? No (Yes)" (the prompt form of Macros,
 *                   PDF 399, "Replace YOURMAC.WPM? No (Yes)"): y replaces,
 *                   any other key asks for a name again (Save p. 565).
 *   Shift-F10       "Document to be Retrieved: " (Directories, PDF 137):
 *   Retrieve        "The document appears on the screen at the cursor"
 *                   (Retrieve p. 553, PDF 571) -- onto a clear screen it
 *                   becomes the document (its own prefix kept, so it saves
 *                   back byte for byte); into a document, its text is
 *                   inserted at the cursor. A missing file: "ERROR: File Not
 *                   Found" (p. 554, PDF 572); not a 5.1 document: "ERROR:
 *                   Incompatible File Format" (Appendix E, PDF 767; the
 *                   "ERROR: " prefix as the File Not Found message shows it).
 *   F7 Exit         THE ONE EXIT GUARD (bead initech-fvnj pattern), see below.
 *   F1 Cancel       backs out of any prompt to the document (Exit p. 193,
 *                   PDF 211: "press Cancel (F1) at the Save or Exit prompts
 *                   to return to the document"); Esc does the same
 *                   (authored convenience).
 * Drive "A:\" in the names shown stands for the data volume (as 123.EXE
 * shows "A:\*.wk1"); WordPerfect adds no extension (MINT01 was saved as
 * "MINT01", 04_saved.png).
 *
 * THE EXIT GUARD. Every way out -- F7, File > Exit (Ctrl-Q) and the close
 * box (TBX_GOAWAY_ASK) -- comes to request_exit(). F7 always asks, as WP
 * does (Exit p. 193: "Whenever you exit a WordPerfect document, you are
 * always asked if you want to save"); the Macintosh routes end at once when
 * nothing is unsaved and otherwise ask the same questions. The questions are
 * WordPerfect's own, on the status line (A Brief Lesson p. 21, PDF 38):
 * "Save Document? Yes (No)" -- with "(Text was not modified)" at the right
 * end when nothing changed (Exit p. 193) -- y / Enter (the default, "the
 * option not in parentheses") saves through the F10 flow, n goes on; then
 * "Exit WP? No (Yes)": y ends InitechWord, n / Enter clears the screen for a
 * new document (Exit p. 193 step 4). F1 / Esc at either keeps the document.
 *
 * Messages not in the manual (the size refusals) are authored, no local
 * reference. Freestanding C, ASCII-clean, deterministic.
 */
#include "tbx.h"
#include "tbx_save.h"   /* initech-mcep: the atomic document save */
#include "iword/commands.h"
#include "iword.h"
#include "iword/wp5_format.h"
#include "iword/reveal_codes.h"
#include "iword/settings.h"
#include "iword/listfiles.h"
#include "cpanels_record.h"           /* cp_time_t: the TBX_CLOCK record */

const char tbx_app_name[] = "WORD";

/* ---- geometry (CLAUDE.md: one menu bar; OLD/screens-today.md Geometry) ---- */
#define WIN_L        0
#define WIN_T        20
#define WIN_R        640
#define WIN_B        480
#define CW           8           /* TBX_CELL_W */
#define CH           16          /* TBX_CELL_H */
/* RE-KEYED 2026-10-16 (bead initech-tdnl.51, stated): 613-px content since
 * the content starts inside the left body rail (frame.left + 6), so 76 whole
 * cells (was 77, 618 px); X0 stays 1. */
#define SCR_COLS     76
#define SCR_LINES    24
#define X0           1
#define MAX_EDIT_ROWS (SCR_LINES - 1)
#define LINE_STATUS  (g_rows - 1)
#define EDIT_ROWS    ((uint32_t)(g_rows > 1 ? LINE_STATUS : 1))
/* RE-KEYED 2026-10-16 (bead initech-tdnl.51, stated): one column left of the
 * measured WordPerfect columns (Doc..Ln ending at 67, "Pos" at 69) because the
 * field is 76 cells now, not 77: "Pos 2.3"" (8 cells) must still end inside
 * it. The group keeps its measured shape and spacing. */
#define STATUS_DOC_END 66                /* "... Ln 1"" ends at column 66 */
#define STATUS_POS   68                  /* "Pos" at column 68            */
/* REVEAL CODES (Alt-F3; include/iword/reveal_codes.h). WordPerfect's 25-line
 * screen splits into the document (lines 0-10), the status line (11), the
 * ruler (12), the 11-row codes pane (13-23) and "Press Reveal Codes to
 * restore screen" (24). The window has 24 lines, so the document part is one
 * line shorter (10 rows) and the rest is WordPerfect's, row for row. */

#define FG           TBX_COLOR_WHITE
#define BG           TBX_COLOR_NAVY

#define MENU_FILE    129
#define ITEM_RETRIEVE 1
#define ITEM_SAVE    2
#define ITEM_EXIT    3

/* PS/2 set-1 make codes (event.c cooks message = vkey << 8 | ascii) */
#define VK_ESC       0x01
#define VK_BSPC      0x0E
#define VK_TAB       0x0F
#define VK_ENTER     0x1C
#define VK_F1        0x3B
#define VK_F2        0x3C
#define VK_F3        0x3D
#define VK_F4        0x3E
#define VK_F6        0x40
#define VK_F7        0x41
#define VK_F8        0x42
#define VK_F10       0x44
#define VK_HOME      0x47
#define VK_UP        0x48
#define VK_LEFT      0x4B
#define VK_RIGHT     0x4D
#define VK_END       0x4F
#define VK_DOWN      0x50
#define VK_DEL       0x53
#define VK_PGUP      0x49
#define VK_PGDN      0x51

/* ---- the menu bar (toolbox_gate.h Sec 9): WP 5.1's File menu
 * (Reference Manual, "Select Save from the File menu" p. 564, "Select
 * Retrieve from the File menu" p. 553, "Select Exit from the File menu"
 * p. 193). ^Q on Exit is the FLAIR Quit chord every tenant answers. */
static const tbx_menuitem_t file_items[] = {
    { "Retrieve", 0, 0,   0, 1, 0, { 0, 0, 0 } },
    { "Save",     0, 0,   0, 1, 0, { 0, 0, 0 } },
    { "Exit",     0, 'Q', 0, 1, 0, { 0, 0, 0 } },
};
static const tbx_menuinfo_t menus[] = {
    { MENU_FILE, 0, "File", file_items, 3, 0 },
};
static const tbx_menubar_t mbar = { menus, 1, 1, 0 };

/* ---- the document --------------------------------------------------------
 * Two document banks: one holds the current document's ORIGINAL (prefix +
 * body, the piece table's read-only buffer), the other is scratch -- a file
 * is read into it, a save is flattened into it, and on success it becomes
 * the original (so a save also compacts the piece table). All BSS (the
 * e_minalloc area): file buffers may be BSS (toolbox_gate.h Sec 10). */
#ifndef IWORD_SMALL_BUFFERS
/* W11 real WP5.1 edit/save/reopen crosses 64 KiB. One more 4 KiB page
 * fits the unchanged 512 KiB tenant BSS limit, including clipboard and undo. */
#define BANK        (17u * 4096u)
#define ADD_CAP     65536u
#define PIECES      8192u
#define ROOM_PIECES 2048u        /* compact below this many free pieces   */
#define ROOM_ADD    8192u        /* ... or this many free add bytes       */
#else
/* The host face test only (test-iword-face): tiny buffers, so a few
 * thousand keys exercise compaction and the size refusal. NEVER shipped. */
#define BANK        4096u
#define ADD_CAP     1024u
#define PIECES      96u
#define ROOM_PIECES 32u
#define ROOM_ADD    256u
#endif
/* The inactive bank also holds the transient List Files DOS records. */
#define LF_SCAN_BYTES (TBX_FIND_MAX_RECS * TBX_FIND_REC_BYTES)
#define BANK_STORAGE ((BANK) < LF_SCAN_BYTES ? LF_SCAN_BYTES : (BANK))
static uint8_t       g_bank[2][BANK_STORAGE];
static uint32_t      g_live;                /* the bank holding the original */
static uint8_t       g_add[ADD_CAP];
static iw_piece_t    g_pc[PIECES];
static iw_ed_t       g_ed;
static const uint8_t *g_prefix;
static uint32_t      g_prefix_len;
static uint32_t      g_top;                 /* first line on the screen */
static uint32_t      g_skip;                /* ... and how many of its rows are
                                             * above the screen (a spaced line's
                                             * blank rows; slice 3, MINT25
                                             * 04_reveal: WP scrolls by rows) */

/* ---- the screen ----------------------------------------------------------
 * A row is its text, the face of every cell (IW_A_* == the txFace bits the
 * Toolbox synthesizes: bold 1, italic 2, underline 4), its colours and one
 * reverse-video run (the cursor). A row is drawn only when it differs from
 * what the screen has: the whole row plain in one DRAWCELLS run, then every
 * styled stretch over it in its face (fg | face << 8, toolbox_gate.h
 * Sec 7/7a), then the reverse run -- so a row with no codes draws exactly as
 * P1 drew it. */
typedef struct row {
    char    t[SCR_COLS + 1];
    uint8_t a[SCR_COLS];
    uint8_t fg, bg, inv_col, inv_len;
    uint8_t blk_col, blk_len;           /* the block's run (BLACK on GRAY) */
} row_t;
static int32_t  g_win TBX_IN_IMAGE = 0;
static int      g_cols = SCR_COLS, g_rows = SCR_LINES;
static uint32_t g_content_width, g_content_height;
static uint32_t g_scroll_row, g_scroll_limit, g_scroll_stride;
static int32_t  g_scroll_extent, g_scroll_value;
static uint8_t  g_scrolled;
static char     g_line[SCR_COLS + 1] TBX_IN_IMAGE = { 0 };
static row_t    g_shadow[SCR_LINES];
static uint8_t  g_shadow_ok[SCR_LINES];
static uint8_t  g_caps;
static uint8_t  g_reveal;                   /* Alt-F3: Reveal Codes is on */
static uint8_t  g_clip[BANK];               /* the Move / Copy buffer        */
static uint32_t g_clip_n;

/* ---- prompts --------------------------------------------------------------- */
enum { M_EDIT, M_SAVE_NAME, M_GET_NAME, M_REPLACE, M_SAVEQ, M_EXITQ, M_ERROR, M_FONT, M_APPEAR,
       M_DELCODE, M_DELBLOCK, M_MOVE, M_MOVEBLK, M_RETRIEVE,
       M_FORMAT, M_FMTLINE, M_FMTJUST, M_FMTMARL, M_FMTMARR,
       M_SIZE, M_FONTBLK, M_MOVENB, M_RETMENU, M_FMTSP, M_GRAY, M_SEARCH,
       M_RCONF, M_RSEARCH, M_RTEXT, M_RASK, M_UNDO,
       M_SETUP, M_ENV, M_UNITS, M_UNITVALUE, M_BACKUP, M_BACKUPVALUE,
       M_LISTDIR, M_LIST, M_LISTSUB, M_LOOK, M_LISTRQ,
       M_LFDELETE, M_LFNAME, M_LFREPLACE, M_LFERROR, M_LFNOTICE, M_GOTO };
static int      g_mode = M_EDIT;
static int      g_err_return;               /* the prompt an ERROR returns to */
static const char *g_err;
static const char *g_status_notice;          /* editor status, never an input mode */
/* WP 5.1 Reference pp. 963-966, Template pp. 5-6. Unavailable functions
 * show the manual's name in the period-grayed status line. The six unmapped
 * modified F11/F12 slots have no command name (p. 966 note 4). */
static const char *g_gray;
static uint8_t g_search_back;
/* Search strings are unit streams, distinct from the document's paired-code
 * insertion model. F6 twice gives [BOLD][bold] (Reference p. 572). */
#define QUERY_CAP 256u
static uint8_t g_query[QUERY_CAP];
static uint32_t g_query_n, g_query_cur;
static uint8_t g_query_fresh;
/* Replace: Reference pp. 551-553. Input streams keep complete code units.
 * Search and replacement are separate; inserted text is never searched again. */
static uint8_t g_find[QUERY_CAP], g_replacement[QUERY_CAP];
static uint32_t g_find_n, g_replacement_n, g_rs, g_re;
static uint32_t g_replace_landing;
static uint8_t g_confirm, g_replace_seen;
/* Reference pp. 697-698: three deletion GROUPS, delimited by cursor motion.
 * Backspace/Delete paired attribute codes are deliberately not retained.
 * Block copies use the MINT12..15 self-contained unit stream. */
/* Fixed arenas respect the existing 512 KiB tenant BSS contract. A group
 * beyond this arena is refused before deletion, never silently discarded. */
#define UNDO_CAP (BANK / 2u)
static uint8_t g_undo[3][UNDO_CAP], g_deleted[UNDO_CAP];
#define g_preview (g_bank[1u - g_live])
static uint32_t g_undo_n[3], g_undo_count, g_undo_sel, g_undo_at;
static uint8_t g_undo_join;
static uint8_t g_settings[IW_SETTINGS_SIZE], g_settings_io[IW_SETTINGS_SIZE+1];
static uint8_t g_unit_target;
static uint32_t query_label(char *out, uint32_t cap);
/* List Files offers an absolute A:\ name: room for the root-relative
 * Toolbox path plus the three display-only drive characters. */
static char     g_name[TBX_FILE_PATH_MAX + 4]; /* the name being typed     */
static uint32_t g_nlen;
static uint8_t  g_fresh;                    /* the offered name: a key replaces it */
static char     g_session_drive;             /* the registered file session */
static char     g_path[TBX_FILE_PATH_MAX];  /* "NAME" for the file verbs     */
/* "A:\NAME" or, retrieved from List Files, "A:\DOCS\NAME" (mint 005 LF11_12) */
static char     g_current[TBX_FILE_PATH_MAX + 4]; /* once saved/retrieved   */
static char     g_shown[TBX_FILE_PATH_MAX + 4];   /* of the name being used */
static uint8_t  g_exiting;                  /* the save is part of F7 Exit  */
static uint8_t  g_quit_reply;               /* native Exit still awaits input */
/* the Format: Line margin fields (Shift-F8 1 7): the text typed so far, the
 * left value taken (WPU), whether anything was typed */
static char     g_field[12];
static uint32_t g_flen;
static uint32_t g_fleft, g_fright;
static uint8_t  g_ftyped;
static uint8_t  g_fleft_set, g_foverlap;
static uint32_t g_fsp;                      /* the spacing typed (8.8 fixed) */
static uint8_t  g_home;                     /* Home presses pending: WP's Home
                                             * is a prefix key (slice 3)     */
static uint8_t  g_sel;                      /* the block is Ctrl-F4 1/2/3's  */
static uint32_t g_hin;                      /* the Homes pressed before this key */
/* Go To (Ctrl-Home; bead initech-1zk9, Reference p. 223-224): the page
 * number typed at "Go to " (fixtures/iword-goto 14_goto_3, 22_goto_12), and
 * the cursor's place before the last jump, for Go To twice (p. 224
 * "Previous Position"; 28_goto_twice) -- NO_PREV once the document changes. */
#define GOTO_DIGITS  5u                       /* authored cap: page 99999 */
#define NO_PREV      0xFFFFFFFFu
static char     g_goto[GOTO_DIGITS + 1];
static uint32_t g_goto_n;
static uint32_t g_prev = NO_PREV;
static int32_t  g_kmods;                     /* the modifiers of this key */

/* ---- small helpers --------------------------------------------------------- */
static uint32_t slen(const char *s) { uint32_t n = 0; while (s[n]) n++; return n; }
static void scopy(char *d, const char *s) { uint32_t i = 0; do { d[i] = s[i]; } while (s[i++]); }
static char upper(char c) { return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c; }

static void put_cells(int line, int col, const char *s, uint32_t n, uint32_t fg, uint32_t bg)
{
    uint32_t i;
    if (col >= g_cols) return;
    if (n > (uint32_t)(g_cols - col)) n = (uint32_t)(g_cols - col);
    for (i = 0; i < n; i++) g_line[i] = s[i];
    g_line[n] = '\0';
    (void)tbx_draw_cells(g_win, X0 + col * CW, line * CH, g_line, fg, bg);
}

static void row_clear(row_t *r)
{
    for (uint32_t i = 0; i < SCR_COLS; i++) { r->t[i] = ' '; r->a[i] = 0; }
    r->t[SCR_COLS] = 0;
    r->fg = (uint8_t)FG;
    r->bg = (uint8_t)BG;
    r->inv_col = r->inv_len = 0;
    r->blk_col = r->blk_len = 0;
}

/* Draw row `line` as `r` unless the screen has it. */
/* IW_A_GRAY (face-local, never a txFace bit): the cell is drawn GRAY -- a
 * List Files menu item InitechWord does not perform (include/iword/listfiles.h
 * IW_LF_ITEMS). g_row_off moves a painter's rows down (the Look body,
 * WP rows 3.. of the Look screen). */
#define IW_A_GRAY   0x80u
static int g_row_off;
static void put_row(int line, const row_t *r)
{
    line += g_row_off;
    if (line < 0 || line >= g_rows) return;
    const row_t *o = &g_shadow[line];
    int same = g_shadow_ok[line] && o->fg == r->fg && o->bg == r->bg &&
               o->inv_col == r->inv_col && o->inv_len == r->inv_len &&
               o->blk_col == r->blk_col && o->blk_len == r->blk_len;
    uint32_t c;
    for (c = 0; same && c < SCR_COLS; c++) if (o->t[c] != r->t[c] || o->a[c] != r->a[c]) same = 0;
    if (same) return;
    g_shadow[line] = *r;
    g_shadow_ok[line] = 1;
    put_cells(line, 0, r->t, SCR_COLS, r->fg, r->bg);
    for (c = 0; c < SCR_COLS; ) {
        uint8_t f = r->a[c];
        uint32_t s0 = c;
        if (!f) { c++; continue; }
        while (c < SCR_COLS && r->a[c] == f) c++;
        put_cells(line, (int)s0, r->t + s0, c - s0,
                  (uint32_t)((f & IW_A_GRAY) ? TBX_COLOR_GRAY : r->fg) | TBX_TEXT_FACE(f & 0x07u), r->bg);
    }
    if (r->blk_len) put_cells(line, r->blk_col, r->t + r->blk_col, r->blk_len,
                             g_mode == M_UNDO ? BG : TBX_COLOR_BLACK,
                             g_mode == M_UNDO ? FG : TBX_COLOR_GRAY);
    if (r->inv_len) put_cells(line, r->inv_col, r->t + r->inv_col, r->inv_len, r->bg, r->fg);
}

/* A row of plain text (the status line, the messages). */
static void put_text_row(int line, const char *s)
{
    static row_t r;
    row_clear(&r);
    for (uint32_t i = 0; s[i] && i < SCR_COLS; i++) r.t[i] = s[i];
    put_row(line, &r);
}

/* ---- the document's bytes in a bank ---------------------------------------- */
static void doc_reset(void)
{
    iw_doc_init(&g_ed.doc, g_add, ADD_CAP, g_pc, PIECES, BANK - IW_WP5_DEFAULT_DOCSTART);
    iw_ed_init(&g_ed, IW_WP5_WRAP_COLS);
    g_prefix = iw_wp5_default_prefix(&g_prefix_len);
    g_top = 0;
    g_skip = 0;
    g_scrolled = 0;
    g_undo_count = 0; g_undo_join = 0;
    g_prev = NO_PREV;
}

/* Flatten prefix + body into the spare bank; *n = its length. */
static int flatten(uint32_t *n)
{
    /* the prefix records whether the cursor is before the end (0x103) */
    return iw_wp5_write(g_prefix, g_prefix_len, &g_ed.doc, g_ed.cur, g_bank[1u - g_live], BANK, n);
}

/* The spare bank (prefix + body, n bytes, already validated or flattened)
 * becomes the original. Positions do not move: the bytes are the same. */
static void adopt(uint32_t n, uint32_t prefix_len)
{
    uint32_t cur = g_ed.cur;
    uint8_t dirty = g_ed.dirty;
    uint32_t goal = g_ed.goal;
    g_live = 1u - g_live;
    g_prefix = g_bank[g_live];
    g_prefix_len = prefix_len;
    iw_doc_init(&g_ed.doc, g_add, ADD_CAP, g_pc, PIECES, BANK - prefix_len);
    iw_doc_load(&g_ed.doc, g_bank[g_live] + prefix_len, n - prefix_len);
    g_ed.cur = cur;
    g_ed.dirty = dirty;
    g_ed.goal = goal;
}

/* Compaction: the document's bytes become one original (one piece, an
 * empty add buffer). Always fits: the document never outgrows a bank. */
static void compact(void)
{
    uint32_t n;
    if (flatten(&n) == IW_OK) adopt(n, g_prefix_len);
}

/* Keep room for the next edit (the piece table grows with every edit). */
static void ensure_room(void)
{
    if (g_ed.doc.pc_cap - g_ed.doc.npc >= ROOM_PIECES && g_ed.doc.add_cap - g_ed.doc.add_len >= ROOM_ADD) return;
    compact();
}

/* One edit. IW_E_FULL either refused the edit (nothing changed: compact
 * and try once more) or stopped the re-wrap after it (the length changed:
 * compact and finish the wrap -- reflow is idempotent). */
enum { ED_TYPE, ED_ENTER, ED_BACKSPACE, ED_DELETE, ED_ATTR, ED_NORMAL, ED_TAB, ED_INDENT,
       ED_HPAGE, ED_ANSWER, ED_CUT, ED_COPY, ED_RETRIEVE, ED_MARGINS, ED_JUST, ED_SPACING };
static int edit_once(int op, uint8_t ch)
{
    switch (op) {
    case ED_TYPE:      return iw_ed_type(&g_ed, ch);
    case ED_ENTER:     return iw_ed_enter(&g_ed);
    case ED_BACKSPACE: return iw_ed_backspace(&g_ed);
    case ED_ATTR:      return iw_ed_block_attr(&g_ed, ch); /* ch = attribute number;
                                                          * Block on: given to it */
    case ED_NORMAL:    return iw_ed_normal(&g_ed);
    case ED_TAB:       return iw_ed_tab(&g_ed);
    case ED_INDENT:    return iw_ed_indent(&g_ed);
    case ED_HPAGE:     return iw_ed_hpage(&g_ed);
    case ED_ANSWER:    return iw_ed_answer(&g_ed, ch);   /* ch = yes */
    case ED_CUT:       return iw_ed_block_cut(&g_ed, ch ? g_clip : 0, sizeof g_clip, &g_clip_n);
    case ED_COPY:      return iw_ed_block_copy(&g_ed, g_clip, sizeof g_clip, &g_clip_n);
    case ED_RETRIEVE:  return iw_ed_retrieve(&g_ed, g_clip, g_clip_n);
    case ED_MARGINS:   return iw_ed_margins(&g_ed, g_fleft, g_fright);
    case ED_JUST:      return iw_ed_just(&g_ed, ch);      /* ch = IW_WP5_JUST_* */
    case ED_SPACING:   return iw_ed_spacing(&g_ed, g_fsp);
    default:           return iw_ed_delete(&g_ed);
    }
}
static int edit(int op, uint8_t ch)
{
    uint32_t before = g_ed.doc.len;
    uint32_t ds = g_ed.cur, dt = ds, dn = 0;
    int rc, fx;
    g_prev = NO_PREV;                         /* Go To twice: no place to go back to */
    ensure_room();
    if (op == ED_BACKSPACE && ds) ds = iw_unit_prev(&g_ed.doc, ds);
    else if (op == ED_DELETE && dt < before) dt = iw_unit_next(&g_ed.doc, dt);
    else if (op == ED_ANSWER && ch) { ds = g_ed.ask; dt = iw_unit_next(&g_ed.doc, ds); }
    else if (op == ED_CUT && !ch && g_ed.blk != IW_NO_BLOCK) {
        uint32_t anchor = g_ed.blk;
        iw_ed_block_span(&g_ed, &ds, &dt);
        int copied = iw_ed_block_copy(&g_ed, g_deleted, UNDO_CAP, &dn);
        g_ed.blk = anchor;
        if (copied != IW_OK) return IW_E_FULL;
    }
    if (dt > ds && !dn) {
        if (dt-ds > UNDO_CAP) return IW_E_FULL;
        /* Paired attributes removed with Backspace/Delete are not restored
         * (p. 697). Other complete units retain their P2 byte identity. */
        for (uint32_t p = ds; p < dt; p = iw_unit_next(&g_ed.doc, p)) {
            uint32_t n = iw_unit_next(&g_ed.doc, p)-p;
            int c = iw_doc_byte(&g_ed.doc, p);
            if (c == 0xC3 || c == 0xC4) continue;
            dn += iw_doc_read(&g_ed.doc, p, g_deleted+dn, n);
        }
    }
    if (dn && g_undo_join && g_undo_count && (ds == g_undo_at || dt == g_undo_at) &&
        g_undo_n[0] + dn > UNDO_CAP) return IW_E_FULL;
    rc = edit_once(op, ch);
    if (rc == IW_E_FULL) {
        compact();
        if (g_ed.doc.len == before) rc = edit_once(op, ch);
        else {
            rc = IW_OK;
            if (g_ed.cur > 0u) rc = iw_reflow_para(&g_ed.doc, g_ed.cur - 1u, g_ed.width);
            if (rc == IW_OK || rc == IW_E_FULL) rc = iw_reflow_para(&g_ed.doc, g_ed.cur, g_ed.width);
        }
    }
    /* WordPerfect's bookkeeping after every edit (iw_ed_fixup: the tab /
     * indent / hard-page geometry, C6, D4) -- idempotent, so a refusal for
     * room is compacted away and run again */
    fx = iw_ed_fixup(&g_ed);
    if (fx == IW_E_FULL) { compact(); fx = iw_ed_fixup(&g_ed); }
    if (rc == IW_OK && dn && g_ed.doc.len < before) {
        uint32_t limit = 3;
        int join = g_undo_join && g_undo_count && (ds == g_undo_at || dt == g_undo_at);
        if (!join) {
            if (g_undo_count < limit) g_undo_count++;
            for (uint32_t j = g_undo_count-1; j; j--) {
                g_undo_n[j] = g_undo_n[j-1];
                for (uint32_t i = 0; i < g_undo_n[j]; i++) g_undo[j][i] = g_undo[j-1][i];
            }
            g_undo_n[0] = 0;
        }
        if (dn + g_undo_n[0] <= UNDO_CAP) {
            int prepend = join && dt == g_undo_at && ds < dt;
            if (prepend) {
                for (uint32_t i = g_undo_n[0]; i; i--) g_undo[0][i+dn-1] = g_undo[0][i-1];
                for (uint32_t i = 0; i < dn; i++) g_undo[0][i] = g_deleted[i];
            } else for (uint32_t i = 0; i < dn; i++) g_undo[0][g_undo_n[0]+i] = g_deleted[i];
            g_undo_n[0] += dn; g_undo_at = ds; g_undo_join = 1;
        }
    }
    return rc == IW_OK ? fx : rc;
}

/* Delete Word uses the same undo and attribute-preserving cut as a
 * deleted block. A refused edit keeps the original cursor and no block. */
static int delete_word(void)
{
    uint32_t start, end, cursor = g_ed.cur, len = g_ed.doc.len;
    iw_ed_word_span(&g_ed, &start, &end);
    if (start == end) return IW_OK;
    g_ed.blk = start;
    g_ed.cur = end;
    int rc = edit(ED_CUT, 0);
    g_ed.blk = IW_NO_BLOCK;
    if (rc != IW_OK && g_ed.doc.len == len) g_ed.cur = cursor;
    return rc;
}

/* ---- painting ------------------------------------------------------------------ */
/* Line `ln` into row `r`; `*state` is the attribute state at ln->start and
 * leaves as the state at ln->end (the codes are walked, zero width). */
/* Line `ln` into row `r`, every unit at its column (a tab or an indent is
 * blank up to its stop; the line starts at its margin, ln->col0); `*state`
 * is the attribute state at ln->start and leaves as the state at ln->end
 * (the codes are walked, zero width). With Block on, the cells of the units
 * in [bs, bt) are the block's run. */
/* The screen column of relative column c on line ln (slice 3: the paper
 * position, screen column 0 at 1"). */
static uint32_t scol(const iw_line_t *ln, uint32_t c)
{
    return IW_SCREEN_COL(IW_LINE_SX(ln, c));
}

static void row_text(const iw_line_t *ln, uint32_t *state, row_t *r, uint32_t bs, uint32_t bt)
{
    uint32_t p = ln->start, c = ln->col0, b0 = SCR_COLS, b1 = 0;
    row_clear(r);
    while (p < ln->end) {
        int k = iw_unit_kind(&g_ed.doc, p);
        uint32_t q = iw_unit_next(&g_ed.doc, p), c1 = c;
        if (p < ln->text_end) {
            uint32_t sc = scol(ln, c);
            if (k == IW_U_TEXT || k == IW_U_HSPACE) {
                if (sc < SCR_COLS) {
                    r->t[sc] = k == IW_U_TEXT ? (char)iw_doc_byte(&g_ed.doc, p) : ' ';
                    r->a[sc] = (uint8_t)iw_attr_faces(*state);
                }
                c1 = c + 1u;
            } else if (k == IW_U_TAB || k == IW_U_INDENT) {
                c1 = iw_line_col(&g_ed.doc, ln, q);      /* blank, plain */
            }
            if (p >= bs && p < bt && c1 > c) {
                if (sc < b0) b0 = sc;
                if (scol(ln, c1) > b1) b1 = scol(ln, c1);
            }
        }
        if (k == IW_U_CODE) *state = iw_attr_step(&g_ed.doc, p, *state);
        c = c1;
        p = q;
    }
    if (b1 > SCR_COLS) b1 = SCR_COLS;
    if (b0 < b1) { r->blk_col = (uint8_t)b0; r->blk_len = (uint8_t)(b1 - b0); }
}

/* Keep the cursor's line among the `rows` screen rows, scrolling by rows as
 * WordPerfect does (MINT25 04_reveal: the window may start on a spaced
 * line's blank row; never on a hard page's bar -- a line and its bar go
 * together, as before slice 3). */
static void follow(const iw_where_t *w, uint32_t rows)
{
    static iw_line_t lines[MAX_EDIT_ROWS + 1];
    if (w->line < g_top || (w->line == g_top && g_skip)) { g_top = w->line; g_skip = 0; }
    if (w->line >= g_top + rows) { g_top = w->line - (rows - 1u); g_skip = 0; }
    for (;;) {
        uint32_t n = w->line - g_top, got, k, r = 0, bar;
        int32_t d;
        if (n > MAX_EDIT_ROWS) n = MAX_EDIT_ROWS;
        got = iw_ed_lines(&g_ed, g_top, n, lines);
        for (k = 0; k < got && k < n; k++) r += iw_line_rows(&lines[k], 0, &bar);
        r -= g_skip;
        if (r < rows) return;
        d = (int32_t)(r - (rows - 1u));
        /* the top moves down d rows */
        while (d > 0) {
            uint32_t nr;
            (void)iw_ed_lines(&g_ed, g_top, 1u, lines);
            nr = iw_line_rows(&lines[0], 0, &bar);
            if (g_skip + (uint32_t)d <= nr - bar - 1u) { g_skip += (uint32_t)d; d = 0; }
            else { d -= (int32_t)(nr - g_skip); g_top++; g_skip = 0; }
        }
    }
}

/* The first and last lines whose text row is on the screen (Home, Up /
 * Home, Down). */
static void screen_lines(uint32_t rows, uint32_t *first, uint32_t *last)
{
    static iw_line_t lines[MAX_EDIT_ROWS + 1];
    uint32_t got = iw_ed_lines(&g_ed, g_top, rows + 1u, lines), k, bar;
    int32_t r = -(int32_t)g_skip;
    int any = 0;
    *first = *last = g_top;
    for (k = 0; k < got && r < (int32_t)rows; k++) {
        if (r >= 0) {
            if (!any) *first = g_top + k;
            *last = g_top + k;
            any = 1;
        }
        r += (int32_t)iw_line_rows(&lines[k], k + 1u == got && got < rows + 1u, &bar);
    }
}

static uint32_t doc_rows(void)
{
    return g_reveal ? (uint32_t)(g_rows >= 5 ? (g_rows - 3) / 2 : 1) : EDIT_ROWS;
}

/* The native bar follows Toolbox Gate Sec 15. Its range covers the
 * document's display rows, including spacing and hard page bars. */
static void publish_scroll(void)
{
    uint32_t room = g_content_height < 32767u ? 32767u - g_content_height : 0u;
    int32_t extent = 0, value = 0;
    g_scroll_limit = 0;
    if (g_mode == M_EDIT && room && g_content_height) {
        uint32_t above = 0, rows = doc_rows();
        uint32_t total = iw_ed_screen_extent(&g_ed, g_top, &above);
        g_scroll_limit = total > rows ? total - rows : 0u;
        uint32_t px = g_scroll_limit * CH;
        g_scroll_stride = px > room ? (px + room - 1u) / room : 1u;
        uint32_t range = px / g_scroll_stride;
        g_scroll_row = above + g_skip;
        if (g_scroll_row > g_scroll_limit) g_scroll_row = g_scroll_limit;
        if (range) {
            extent = (int32_t)(g_content_height + range);
            value = (int32_t)(g_scroll_row * CH / g_scroll_stride);
        }
    }
    if (extent != g_scroll_extent || value != g_scroll_value) {
        int32_t actual = tbx_set_scroll(g_win, extent, value);
        if (actual >= 0) {
            g_scroll_extent = extent;
            g_scroll_value = actual;
        }
    }
}

static void update_view(void)
{
    int32_t size = tbx_content_size(g_win);
    if (size < 0) return;
    uint32_t height = (uint32_t)size >> 16;
    g_content_width = (uint32_t)size & 0xFFFFu;
    uint32_t cols = g_content_width > X0 ? (g_content_width - X0) / CW : 0u;
    g_cols = cols < SCR_COLS ? (int)cols : SCR_COLS;
    if (height != g_content_height) {
        /* The shell can clamp the bar while resizing. Preserve the view. */
        g_content_height = height;
        g_rows = height / CH < SCR_LINES ? (int)(height / CH) : SCR_LINES;
        if (g_scrolled && g_rows) {
            uint32_t top = 0, total = iw_ed_screen_extent(&g_ed, g_top, &top);
            uint32_t rows = doc_rows(), limit = total > rows ? total - rows : 0u;
            if (top + g_skip > limit) iw_ed_screen_seek(&g_ed, limit, &g_top, &g_skip);
        }
        g_scroll_extent = -1;
        return;
    }
    if (g_mode != M_EDIT || !g_scroll_limit) return;
    int32_t value = tbx_get_scroll(g_win);
    if (value < 0 || value == g_scroll_value) return;
    int32_t delta = value - g_scroll_value;
    int32_t row = (int32_t)g_scroll_row;
    int32_t page = height > 2u * CH ? (int32_t)height - CH : CH;
    int32_t overlap = doc_rows() > 1u ? (int32_t)doc_rows() - 1 : 1;
    if (!value) row = 0;
    else if (value >= g_scroll_extent - (int32_t)height) row = (int32_t)g_scroll_limit;
    else if (delta == CH || delta == -CH) row += delta / CH;
    else if (delta == page || delta == -page) row += delta > 0 ? overlap : -overlap;
    else row = (int32_t)(((uint32_t)value * g_scroll_stride + CH / 2u) / CH);
    if (row < 0) row = 0;
    if ((uint32_t)row > g_scroll_limit) row = (int32_t)g_scroll_limit;
    iw_ed_screen_seek(&g_ed, (uint32_t)row, &g_top, &g_skip);
    g_scrolled = 1;
    g_scroll_value = value;
}

/* WP5.1 Reference, Mouse Support: the cursor moves to a clicked character.
 * FLAIR delivers a global point; the viewport can be moved independently. */
static void click_document(const tbx_event_t *event)
{
    if (g_mode != M_EDIT) return;
    int32_t point = tbx_global_to_local(g_win, event->whereh, event->wherev);
    int32_t x = (int16_t)point, y = (int16_t)((uint32_t)point >> 16);
    uint32_t rows = doc_rows();
    if (x < 0 || y < 0 || (uint32_t)x >= g_content_width ||
        (uint32_t)y >= g_content_height || (uint32_t)y / CH >= rows) return;

    static iw_line_t lines[MAX_EDIT_ROWS + 1];
    uint32_t got = iw_ed_lines(&g_ed, g_top, rows + 1u, lines);
    uint32_t r = (uint32_t)y / CH + g_skip, i = 0, bar;
    if (!got) return;
    while (i + 1u < got) {
        uint32_t span = iw_line_rows(&lines[i], 0, &bar);
        if (r < span) break;
        r -= span;
        i++;
    }
    uint32_t col = x > X0 ? (uint32_t)(x - X0) / CW : 0;
    if (i + 1u == got && r) col = SCR_COLS;
    iw_ed_click(&g_ed, &lines[i], col);
    g_scrolled = g_undo_join = g_home = 0;
}

/* WP Reference 698-700; raw VGA fixtures/status-units. Coordinates enter
 * before inch-string rounding. n/d is WPU; u uses line/column coordinates
 * supplied by the fixed Courier-10, six-lines-per-inch document geometry. */
static uint32_t status_measure(uint32_t n, uint32_t d, uint8_t unit, char *out)
{
    uint32_t h, len=0, k=0;char digits[12];
    if(unit=='c'){n*=254u;d*=1200u;}
    else if(unit=='p')n*=6u;
    else if(unit=='w')n*=100u;
    else if(unit=='u'){n*=100u;unit=0;}
    else d*=12u;
    h=(n+d/2u)/d;
    uint32_t whole=h/100u;
    do{digits[k++]=(char)('0'+whole%10u);whole/=10u;}while(whole);
    while(k)out[len++]=digits[--k];
    if(h%100u){out[len++]='.';out[len++]=(char)('0'+h/10u%10u);if(h%10u)out[len++]=(char)('0'+h%10u);}
    if(unit)out[len++]=(char)unit;
    out[len]=0;return len;
}

static void paint_status(const iw_where_t *w, int line)
{
    if (g_mode == M_EDIT && g_status_notice) {
        put_text_row(line, g_status_notice);
        return;
    }
    char s[SCR_COLS + 1], num[12], doc[32];
    uint32_t n, i, k, query_cursor = 0;
    for (i = 0; i < SCR_COLS; i++) s[i] = ' ';
    s[SCR_COLS] = 0;
    if (g_mode == M_EDIT || g_mode == M_RETRIEVE) {
        /* left: the document's name; "Block on" while Block is on (MINT12
         * 01_block_on); the Move prompt while a block waits (05_move_prompt) */
        const char *left = g_mode == M_RETRIEVE ? IW_MOVE_RETRIEVE :
                           g_ed.blk != IW_NO_BLOCK ? IW_BLOCK_ON : g_current;
        for (i = 0; left[i] && i < 40u; i++) s[i] = left[i];
        /* "Doc 1 Pg <p> Ln <ln>" ending at column STATUS_DOC_END */
        scopy(doc, "Doc 1 Pg ");
        n = slen(doc);
        {
            uint32_t pg = w->page, t = 0;
            char tmp[12];
            do { tmp[t++] = (char)('0' + pg % 10u); pg /= 10u; } while (pg);
            while (t) doc[n++] = tmp[--t];
        }
        doc[n++] = ' '; doc[n++] = 'L'; doc[n++] = 'n'; doc[n++] = ' ';
        /* Ln from the line's height down the page (slice 3: the spacing,
         * MINT25 "Ln 2.83""; single spacing gives P1's 1" + lines / 6) */
        k = g_settings[5]=='u' ? status_measure(256u+w->y,256u,'u',num) :
            status_measure(1200u*256u+w->y*200u,256u,g_settings[5],num);
        for (i = 0; i < k; i++) doc[n++] = num[i];
        doc[n] = 0;
        {
            /* Pos: the paper position (slice 3, MINT23 "Pos 1.25""; at 1"/1"
             * it is 1" + column / 10 as before). RE-KEYED 2026-10-16 (bead
             * initech-jojk slice 3, stated): a value with two decimals
             * ("Pos 3.85"", MINT32 03_typed) is one cell longer than the
             * 76-cell field leaves after column 68 -- the whole group (Doc ..
             * Ln and Pos) moves left by the overflow so the inch mark stays,
             * its shape and spacing kept (authored adaptation of WP's 80
             * columns, as tdnl.51's one-column move) */
            char pos[12];
            uint32_t pk = status_measure(w->x,g_settings[5]=='u'?120u:1u,g_settings[5],pos);
            if (g_mode == M_EDIT && g_cols < SCR_COLS) {
                /* Keep page/position readable even when the original
                 * right-aligned status group no longer fits. */
                if ((uint32_t)g_cols >= n + pk + 6u) {
                    uint32_t start = (uint32_t)g_cols - n - pk - 5u;
                    s[start - 1u] = ' ';
                    scopy(s + start, doc);
                    scopy(s + start + n, " Pos ");
                    scopy(s + start + n + 5u, pos);
                } else {
                    scopy(s, "Pos ");
                    scopy(s + 4u, pos);
                }
                put_text_row(line, s);
                return;
            }
            uint32_t sh = STATUS_POS + 4u + pk > SCR_COLS ? STATUS_POS + 4u + pk - SCR_COLS : 0u;
            for (i = 0; i < n; i++) s[STATUS_DOC_END + 1 - sh - n + i] = doc[i];
            s[STATUS_POS - sh] = 'P';
            s[STATUS_POS - sh + 1] = g_caps ? 'O' : 'o';
            s[STATUS_POS - sh + 2] = g_caps ? 'S' : 's';
            for (i = 0; i < pk; i++) s[STATUS_POS - sh + 4 + i] = pos[i];
        }
        if (g_mode == M_RETRIEVE) {
            /* "Enter" bright in WP's prompt: drawn bold here */
            static row_t r;
            row_clear(&r);
            for (i = 0; i < SCR_COLS; i++) r.t[i] = s[i];
            for (i = 0; i < 5u; i++) r.a[IW_MOVE_ENTER_COL + i] = IW_A_BOLD;
            put_row(line, &r);
            return;
        }
    } else {
        const char *t = "";
        char replace[48];
        if (g_mode == M_SAVE_NAME) t = "Document to be Saved: ";
        else if (g_mode == M_GET_NAME) t = "Document to be Retrieved: ";
        else if (g_mode == M_SAVEQ) t = "Save Document? Yes (No)";
        else if (g_mode == M_EXITQ) t = "Exit WP? No (Yes)";
        else if (g_mode == M_ERROR) t = g_err;
        else if (g_mode == M_GRAY) t = g_gray;
        else if (g_mode == M_RCONF) {
            t = "w/Confirm? No (Yes)";
        }
        else if (g_mode == M_RASK) t = "Confirm? No (Yes)";  /* WP5.1 wp-CONF */
        else if (g_mode == M_GOTO) t = "Go to ";      /* goto.steps 13_goto_prompt */
        else if (g_mode == M_UNDO) t = "Undelete 1 Restore; 2 Previous Deletion: 0";
        else if (g_mode == M_RTEXT) t = "Replace with:";
        else if (g_mode == M_SEARCH || g_mode == M_RSEARCH) {
            t = g_search_back ? "<- Srch:" : "-> Srch:";
        }
        else if (g_mode == M_FONT) t = "1 Size; 2 Appearance; 3 Normal: 0";
        else if (g_mode == M_FONTBLK) t = IW_FONT_BLK_MENU;   /* MINT28 07 */
        else if (g_mode == M_SIZE) t = IW_SIZE_MENU;           /* MINT28 11 / 18 */
        else if (g_mode == M_APPEAR) t = IW_APPEAR_MENU;
        else if (g_mode == M_MOVE) t = "Move: 1 Block: 0";
        else if (g_mode == M_MOVENB) t = IW_MOVE_NB_MENU;      /* MINT31 02 */
        else if (g_mode == M_RETMENU) t = "Retrieve: 1 Block: 0";
        else if (g_mode == M_MOVEBLK) t = "1 Move; 2 Copy; 3 Delete: 0";
        else if (g_mode == M_DELBLOCK) t = IW_DEL_BLOCK;
        else if (g_mode == M_DELCODE) {
            /* "Delete [BOLD]? No (Yes)": the code's own Reveal label */
            char lab[24];
            scopy(replace, IW_DEL_CODE_PRE);
            n = slen(replace);
            (void)iw_code_label(&g_ed.doc, g_ed.ask, lab, sizeof lab);
            for (i = 0; lab[i] && n < 40u; i++) replace[n++] = lab[i];
            scopy(replace + n, IW_DEL_CODE_POST);
            t = replace;
        }
        else if (g_mode == M_REPLACE) {
            n = 0;
            scopy(replace, "Replace ");
            n = slen(replace);
            for (i = 0; g_shown[i] && n < 40u; i++) replace[n++] = g_shown[i];
            scopy(replace + n, "? No (Yes)");
            t = replace;
        }
        if ((g_mode == M_SAVE_NAME || g_mode == M_GET_NAME) &&
            slen(t) + g_nlen >= (uint32_t)g_cols && g_cols < SCR_COLS) {
            const char *label = g_mode == M_SAVE_NAME ? "Save as" : "Retrieve";
            const char *name = g_name;
            if (g_nlen > (uint32_t)g_cols) name += g_nlen - (uint32_t)g_cols;
            put_text_row(line - 1, label);
            put_text_row(line, name);
            return;
        }
        if (g_cols < 23 && (g_mode == M_SAVEQ || g_mode == M_EXITQ || g_mode == M_REPLACE)) {
            put_text_row(line - 1, g_mode == M_SAVEQ ? "Save?" : g_mode == M_EXITQ ? "Exit?" : "Replace?");
            put_text_row(line, "Y/N  F1");
            return;
        }
        n = 0;
        for (i = 0; t[i] && n < SCR_COLS; i++) s[n++] = t[i];
        if (g_mode == M_SEARCH || g_mode == M_RSEARCH || g_mode == M_RTEXT)
            query_cursor = n + query_label(s + n, SCR_COLS - n + 1);
        if (g_mode == M_SAVE_NAME || g_mode == M_GET_NAME)
            for (i = 0; i < g_nlen && n < SCR_COLS; i++) s[n++] = g_name[i];
        if (g_mode == M_GOTO)
            for (i = 0; i < g_goto_n && n < SCR_COLS; i++) s[n++] = g_goto[i];
        if (g_mode == M_SAVEQ && !g_ed.dirty) {
            const char *nm = "(Text was not modified)";
            k = slen(nm);
            for (i = 0; i < k; i++) s[SCR_COLS - k + i] = nm[i];
        }
    }
    if (g_mode == M_GRAY || g_mode == M_SEARCH || g_mode == M_RSEARCH || g_mode == M_RTEXT) {
        row_t r;
        row_clear(&r);
        for (i = 0; i < SCR_COLS; i++) r.t[i] = s[i];
        if (g_mode == M_GRAY) r.fg = TBX_COLOR_GRAY;
        else {
            r.inv_col = (uint8_t)query_cursor; r.inv_len = 1;
        }
        put_row(line, &r);
    } else put_text_row(line, s);
}

/* The document rows 0 .. rows-1, the cursor in reverse video, a spaced
 * line's blank rows and a hard page's bar below its line, the block (if on)
 * in its run. */
static void paint_doc(const iw_where_t *w, uint32_t rows)
{
    static iw_line_t lines[MAX_EDIT_ROWS + 1];
    static row_t r;
    uint32_t got, li, i = 0, state = 0, bs = 1u, bt = 0, skip;
    int ccol;
    if (g_mode != M_EDIT || !g_scrolled) follow(w, rows);
    skip = g_skip;
    got = iw_ed_lines(&g_ed, g_top, rows + 1u, lines);
    if (got) state = iw_attr_state(&g_ed.doc, lines[0].start);
    if (g_ed.blk != IW_NO_BLOCK) iw_ed_block_span(&g_ed, &bs, &bt);
    ccol = (int)(IW_SCREEN_COL(w->sx) < SCR_COLS ? IW_SCREEN_COL(w->sx) : SCR_COLS - 1u);
    for (li = 0; li < got && i < rows; li++) {
        uint32_t bar, n = iw_line_rows(&lines[li], li + 1u == got && got < rows + 1u, &bar), k;
        row_text(&lines[li], &state, &r, bs, bt);
        if (g_top + li == w->line) {
            r.inv_col = (uint8_t)ccol;
            r.inv_len = 1;
            /* the cursor cell is never in the block's band (MINT12 02/12a) */
            if (r.blk_len && ccol >= r.blk_col && ccol < r.blk_col + r.blk_len) {
                if (ccol == r.blk_col) { r.blk_col++; r.blk_len--; }
                else if (ccol == r.blk_col + r.blk_len - 1) r.blk_len--;
            }
        }
        for (k = 0; k < n && i < rows; k++) {
            if (skip) { skip--; continue; }
            if (k == 0) { put_row((int)i++, &r); continue; }
            row_clear(&r);
            if (bar && k == n - 1u)
                for (uint32_t c = 0; c < SCR_COLS; c++) r.t[c] = '=';
            put_row((int)i++, &r);
        }
    }
    while (i < rows) { row_clear(&r); put_row((int)i++, &r); }
}

/* Reveal Codes: the ruler, the codes pane and the restore message. */
static char g_pane[IW_RV_PANE_ROWS][SCR_COLS + 1];
static void paint_reveal(const iw_where_t *w)
{
    static row_t r;
    iw_pane_t pane;
    uint32_t i, x;
    int top = (int)doc_rows();
    int pane_start = top + (g_rows >= 4) + (g_rows >= 5);
    uint32_t pane_rows = pane_start < LINE_STATUS ? (uint32_t)(LINE_STATUS - pane_start) : 0u;
    row_clear(&r);
    r.fg = (uint8_t)TBX_COLOR_BLACK;           /* authored: WP's band is red */
    r.bg = (uint8_t)TBX_COLOR_GRAY;
    /* the tab marks every 0.5" from the left margin - 1" (relative tabs),
     * the margins as braces (on a stop) or brackets (include/iword/
     * reveal_codes.h "the ruler"; MINT21 09_reveal, MINT23 03_reveal_mid) */
    x = w->lm >= 2u * IW_WP5_TAB_STEP_WPU ? w->lm - 2u * IW_WP5_TAB_STEP_WPU : w->lm % IW_WP5_TAB_STEP_WPU;
    for (; IW_SCREEN_COL(x) < SCR_COLS; x += IW_WP5_TAB_STEP_WPU)
        if (x >= IW_WP5_LEFT_WPU) r.t[IW_SCREEN_COL(x)] = (char)IW_RV_RULER_TAB;
    if (IW_SCREEN_COL(w->lm) < SCR_COLS) r.t[IW_SCREEN_COL(w->lm)] = IW_RV_RULER_LEFT;
    if (IW_SCREEN_COL(w->rm) < SCR_COLS)
        r.t[IW_SCREEN_COL(w->rm)] = (w->rm >= w->lm && (w->rm - w->lm) % IW_WP5_TAB_STEP_WPU == 0u)
                                    ? IW_RV_RULER_RIGHT : IW_RV_RULER_RBRACK;
    if (g_rows >= 5) put_row(top + 1, &r);
    if (pane_rows) {
        iw_reveal_pane(&g_ed, (uint32_t)g_cols, pane_rows, &g_pane[0][0], SCR_COLS + 1u, &pane);
        for (i = 0; i < pane_rows; i++) {
            row_clear(&r);
            for (uint32_t c = 0; g_pane[i][c] && c < SCR_COLS; c++) r.t[c] = g_pane[i][c];
            if (pane.cur_len && pane.cur_row == i) { r.inv_col = (uint8_t)pane.cur_col; r.inv_len = (uint8_t)pane.cur_len; }
            put_row(pane_start + (int)i, &r);
        }
    }
    put_text_row(LINE_STATUS, g_cols < (int)(sizeof IW_RV_MESSAGE - 1u) ? "Alt-F3" : IW_RV_MESSAGE);
}

/* ---- the Format screens (Shift-F8; slice 3) ------------------------------------ */
typedef struct fmt_row { uint8_t row, col; const char *text; } fmt_row_t;
/* Surviving WP numbers/geometry; full reference transcriptions remain in
 * reveal_codes.h. No descriptor advertises an omitted branch. */
static const fmt_row_t FMT_MAIN[] = {
    {0,0,"Format"}, {2,5,"1 - Line"}, {3,14,"Line Spacing"},
    {4,14,"Justification"}, {5,14,"Margins Left/Right"}
};
static const fmt_row_t FMT_LINE[] = {
    {0,0,"Format: Line"}, {7,5,"3 - Justification"},
    {13,5,"6 - Line Spacing"}, {15,5,"7 - Margins - Left"}, {16,19,"Right"}
};

static void put_at(row_t *r, uint32_t col, const char *t)
{
    for (uint32_t i = 0; t[i] && col + i < SCR_COLS; i++) r->t[col + i] = t[i];
}

/* A margin as the Format: Line screen shows it ("1"", "1.3"") */
static void put_inches(row_t *r, uint32_t col, uint32_t wpu)
{
    char num[12];
    (void)iw_fmt_inches(wpu / 12u, num);
    put_at(r, col, num);
}

static void paint_format(const iw_where_t *w)
{
    static row_t rows[SCR_LINES];
    static const char *const JN[4] = IW_FMT_JUST_NAMES;
    uint32_t i, n = g_mode == M_FORMAT ? sizeof FMT_MAIN/sizeof FMT_MAIN[0] : sizeof FMT_LINE/sizeof FMT_LINE[0];
    const fmt_row_t *t = g_mode == M_FORMAT ? FMT_MAIN : FMT_LINE;
    char sel[16];
    int compact = g_rows < 18;
    uint32_t just_row = compact ? 1u : 7u, spacing_row = compact ? 2u : 13u;
    uint32_t left_row = compact ? 3u : 15u, right_row = compact ? 4u : 16u;
    uint32_t value_col = compact ? 18u : IW_FMT_VALUE_COL;
    for (i = 0; i < SCR_LINES; i++) row_clear(&rows[i]);
    for (i = 0; i < n; i++) {
        /* WP's 25 rows in 24: the Format screen drops its blank row 1 */
        uint32_t r = t[i].row;
        if (!t[i].text || !t[i].text[0]) continue;
        if (g_mode == M_FORMAT && r > 0u) r--;
        if (compact && g_mode != M_FORMAT) r = i;
        put_at(&rows[r], compact ? 0u : t[i].col, t[i].text);
    }
    if (g_mode != M_FORMAT) {
        if (compact) {
            put_at(&rows[spacing_row], 0, "6 - Line Spacing");
            row_clear(&rows[left_row]);
            row_clear(&rows[right_row]);
            put_at(&rows[left_row], 0, "7 - Left Margin");
            put_at(&rows[right_row], 0, "    Right Margin");
        }
        put_at(&rows[just_row], value_col, JN[w->just < 4u ? w->just : 1u]);
        {
            /* the spacing at the cursor (slice 3; MINT25 02_spacing_set "2",
             * MINT30 02_spacing_225 "2.25"): hundredths, trailing zeros
             * dropped (IW_FMT_V_SPACING "1" at rest) */
            char num[12];
            uint32_t k = iw_fmt_inches((w->sp * 100u + IW_WP5_SPACING_ONE / 2u) / IW_WP5_SPACING_ONE, num);
            num[k - 1u] = 0;
            put_at(&rows[spacing_row], value_col, num);
        }
        put_inches(&rows[left_row], value_col, w->lm);
        put_inches(&rows[right_row], value_col, IW_WP5_PAPER_WPU - w->rm);
        if (g_mode == M_FMTMARL || g_mode == M_FMTMARR || g_mode == M_FMTSP) {
            /* the field being typed: the value until a key replaces it, then
             * the text typed and the cursor after it (04_left_typed "1.3_";
             * the spacing field likewise, MINT25 01_spacing_field) */
            row_t *fr = &rows[g_mode == M_FMTMARL ? left_row : g_mode == M_FMTMARR ? right_row : spacing_row];
            if (g_mode == M_FMTMARR) put_inches(&rows[left_row], value_col, g_fleft);
            if (fr >= &rows[LINE_STATUS] || (uint32_t)g_cols <= value_col + 6u) {
                fr = &rows[g_rows > 1 ? LINE_STATUS - 1 : 0];
                row_clear(fr);
                const char *label = g_mode == M_FMTMARL ? "L " : g_mode == M_FMTMARR ? "R " : "Sp ";
                put_at(fr, 0, label);
                value_col = slen(label);
                if (g_mode != M_FMTSP) put_inches(fr, value_col, g_mode == M_FMTMARL ? w->lm : IW_WP5_PAPER_WPU - w->rm);
            }
            if (g_ftyped) {
                for (i = value_col; i < SCR_COLS; i++) fr->t[i] = ' ';
                for (i = 0; i < g_flen; i++) fr->t[value_col + i] = g_field[i];
                fr->inv_col = (uint8_t)(value_col + g_flen);
            } else {
                fr->inv_col = (uint8_t)value_col;
            }
            fr->inv_len = 1;
        }
    }
    if (g_mode == M_FMTJUST) {
        row_clear(&rows[LINE_STATUS]);
        put_at(&rows[LINE_STATUS], 0, IW_FMT_JUST_PROMPT);
    } else {
        scopy(sel, IW_FMT_SELECTION);
        i = slen(sel);
        sel[i] = (g_mode == M_FMTMARL || g_mode == M_FMTMARR) ? '7' : g_mode == M_FMTSP ? '6' : '0';
        sel[i + 1] = 0;
        row_clear(&rows[LINE_STATUS]);
        put_at(&rows[LINE_STATUS], 0, sel);
        if (g_mode == M_FORMAT || g_mode == M_FMTLINE) {
            rows[LINE_STATUS].inv_col = (uint8_t)i;
            rows[LINE_STATUS].inv_len = 1;
        }
    }
    if (g_foverlap) {
        row_clear(&rows[LINE_STATUS]);
        put_at(&rows[LINE_STATUS], 0, g_cols < 22 ? "Overlap" : "ERROR: Margins overlap");
    }
    for (i = 0; i < SCR_LINES; i++) put_row((int)i, &rows[i]);
}

static int format_mode(void)
{
    return g_mode == M_FORMAT || g_mode == M_FMTLINE || g_mode == M_FMTJUST || g_mode == M_FMTMARL || g_mode == M_FMTMARR ||
           g_mode == M_FMTSP;
}

/* Minimal Setup, Reference pp. 574-575; Environment 3 / Backup 1 (p. 42),
 * Units 8 and its two independent selections (pp. 698-700). Unavailable
 * entries retain their printed names in gray. Layout fits the native face. */
static int setup_mode(void) { return g_mode >= M_SETUP && g_mode <= M_BACKUPVALUE; }
static const char *unit_name(uint8_t u)
{
    switch (u) {
    case '"': case 'i': return "Inches"; case 'c': return "Centimeters"; case 'p': return "Points";
    case 'w': return "1200ths of an inch"; case 'u': return "WordPerfect 4.2 units";
    default: return "?";
    }
}
static void setup_row(int line, const char *text, int gray)
{
    row_t r; row_clear(&r); put_at(&r, 0, text);
    if (gray) r.fg = TBX_COLOR_GRAY;
    put_row(line, &r);
}
static void setup_value(int line, const char *text, const char *value)
{
    row_t r; row_clear(&r); put_at(&r, 0, text); put_at(&r, slen(text)+2, value); put_row(line, &r);
}
static void paint_setup(void)
{
    int compact = g_rows < 14;
    for (int i = 0; i < g_rows; i++) put_text_row(i, "");
    if (g_mode == M_SETUP) {
        setup_row(0, "Setup", 0);
        setup_row(compact ? 1 : 6, "3 Environment", 0);
    } else if (g_mode == M_ENV) {
        setup_row(0, "Setup: Environment", 0);
        setup_row(compact ? 1 : 4, "1 Backup Options", 0);
        setup_row(compact ? 2 : 6, "8 Units of Measure", 0);
    } else if (g_mode == M_UNITS || g_mode == M_UNITVALUE) {
        setup_row(0, "Setup: Units of Measure", 0);
        setup_row(compact ? 1 : 4, "Display and Entry of Numbers: Inches", 0);
        setup_value(compact ? 2 : 6, "2 Status Line Display", unit_name(g_settings[5]));
        setup_row(compact ? 3 : 10, "i Inches; c Centimeters; p Points", 0);
        setup_row(compact ? 4 : 12, "w 1200ths of an inch; u WordPerfect 4.2 units", 0);
    } else {
        setup_row(0, "Setup: Backup", 0);
        setup_value(compact ? 1 : 6, "2 Original Document Backup", g_settings[6] ? "Yes" : "No");
    }
    if (g_mode == M_UNITVALUE) setup_row(LINE_STATUS, g_cols < 17 ? "I/C/P/W/U" : "Units of Measure:", 0);
    else if (g_mode == M_BACKUPVALUE) setup_row(LINE_STATUS, g_cols < 34 ? "Y/N  F1" : "Original Document Backup? No (Yes)", 0);
    else setup_row(LINE_STATUS, "Selection: 0", 0);
}

static int lf_mode(void);
static void paint_lf(void);
static void paint_face(void)
{
    iw_where_t w;
    if (setup_mode()) { paint_setup(); return; }
    if (lf_mode()) { paint_lf(); return; }
    if (g_mode == M_UNDO) {
        /* Preview is a borrowed temporary document. The live piece table,
         * add arena, original bytes, cursor and dirty flag never change. */
        iw_ed_t saved = g_ed;
        iw_piece_t pc;
        uint32_t n = g_undo_count ? g_undo_n[g_undo_sel] : 0, at = g_ed.cur;
        if (g_ed.doc.len+n <= BANK) {
            (void)iw_doc_read(&g_ed.doc, 0, g_preview, at);
            for (uint32_t i = 0; i < n; i++) g_preview[at+i] = g_undo[g_undo_sel][i];
            (void)iw_doc_read(&g_ed.doc, at, g_preview+at+n, g_ed.doc.len-at);
            iw_doc_init(&g_ed.doc, 0, 0, &pc, 1, BANK);
            iw_doc_load(&g_ed.doc, g_preview, saved.doc.len+n);
            g_ed.blk = at; g_ed.cur = at+n;
        }
        iw_ed_where(&g_ed, &w); paint_doc(&w, EDIT_ROWS); paint_status(&w, LINE_STATUS);
        g_ed = saved;
        iw_doc_invalidate();
        return;
    }
    iw_ed_where(&g_ed, &w);
    if (format_mode()) {
        paint_format(&w);
        return;
    }
    if (!g_reveal) {
        paint_doc(&w, EDIT_ROWS);
        paint_status(&w, LINE_STATUS);
        return;
    }
    paint_doc(&w, doc_rows());
    if (g_rows < 4 && g_mode != M_EDIT) paint_status(&w, LINE_STATUS);
    else {
        if (g_rows >= 4) paint_status(&w, (int)doc_rows());
        paint_reveal(&w);
    }
}

static void paint(void)
{
    if (g_rows && g_cols) paint_face();
    publish_scroll();
}

static void paint_all(void)
{
    for (int i = 0; i < SCR_LINES; i++) g_shadow_ok[i] = 0;
    (void)tbx_fill_rect(g_win, 0, 0, WIN_R, WIN_B, BG);
    paint();
}

/* ---- files ------------------------------------------------------------------------ */
static void error(const char *msg, int back)
{
    g_err = msg;
    g_err_return = back;
    g_mode = M_ERROR;
}

static void settings_defaults(void)
{
    for (uint32_t i = 0; i < 4; i++) g_settings[i] = IW_SETTINGS_MAGIC[i];
    g_settings[4] = IW_SETTINGS_DEFAULT_UNIT;
    g_settings[5] = '"'; /* WP's default inches spelling; explicit i is distinct. */
    g_settings[6] = g_settings[7] = 0;
}
static void settings_load(void)
{
    int32_t h, n, cl;
    uint32_t pos = 0;
    settings_defaults();
    h = tbx_file_open(IW_SETTINGS_PATH, TBX_FILE_READ_ONLY);
    if (h < 0) return;
    do {
        n = tbx_file_read(h, g_settings_io+pos, sizeof g_settings_io-pos);
        if (n <= 0 || (uint32_t)n > sizeof g_settings_io-pos) break;
        pos += (uint32_t)n;
    } while (pos < sizeof g_settings_io);
    cl = tbx_file_close(h);
    if (n < 0 || pos != IW_SETTINGS_SIZE || cl < 0) return;
    for (uint32_t i = 0; i < 4; i++) if (g_settings_io[i] != IW_SETTINGS_MAGIC[i]) return;
    if (g_settings_io[6] > 1 || g_settings_io[7] || unit_name(g_settings_io[4])[0] == '?' ||
        unit_name(g_settings_io[5])[0] == '?') return;
    for (uint32_t i = 0; i < IW_SETTINGS_SIZE; i++) g_settings[i] = g_settings_io[i];
    g_settings[4] = 'i'; /* Omitted entry selector; do not rewrite on load. */
}
static int settings_save(void)
{
    int32_t n;
    for (uint32_t i = 0; i < IW_SETTINGS_SIZE; i++) g_settings_io[i] = g_settings[i];
    /* initech-mcep: the atomic save -- a settings write that does not fit
     * keeps the old settings file. */
    n = tbx_file_save(IW_SETTINGS_PATH, g_settings_io, IW_SETTINGS_SIZE);
    return n == (int32_t)IW_SETTINGS_SIZE ? IW_OK : IW_E_FULL;
}
static void setup_key(char ch, uint8_t vk)
{
    if (vk == VK_F1 || vk == VK_ESC) { g_mode = M_EDIT; paint_all(); return; }
    if (vk == VK_F7) {
        g_mode = g_mode == M_SETUP ? M_EDIT : g_mode == M_ENV ? M_SETUP : M_ENV;
        paint_all(); return;
    }
    if (g_mode == M_SETUP && ch == '3') g_mode = M_ENV;
    else if (g_mode == M_ENV && ch == '8') g_mode = M_UNITS;
    else if (g_mode == M_ENV && ch == '1') g_mode = M_BACKUP;
    else if (g_mode == M_UNITS && ch == '2') { g_unit_target = 5; g_mode = M_UNITVALUE; }
    else if (g_mode == M_BACKUP && ch == '2') g_mode = M_BACKUPVALUE;
    else if (g_mode == M_UNITVALUE || g_mode == M_BACKUPVALUE) {
        uint8_t at = g_mode == M_UNITVALUE ? g_unit_target : 6, old = g_settings[at], value;
        if (g_mode == M_UNITVALUE) {
            value = (uint8_t)ch;
            if (unit_name(value)[0] == '?') return;
        } else {
            if (ch != 'y' && ch != 'Y' && ch != 'n' && ch != 'N') return;
            value = ch == 'y' || ch == 'Y';
        }
        g_settings[at] = value;
        if (settings_save() != IW_OK) {
            g_settings[at] = old; error("ERROR: File I/O error", M_EDIT); return;
        }
        g_mode = at == 6 ? M_BACKUP : M_UNITS;
    }
}

static void show_file_path(char *shown, const char *path)
{
    if (path[0] && path[1] == ':') {
        scopy(shown, path);
        return;
    }
    shown[0] = g_session_drive; shown[1] = ':'; shown[2] = '\\';
    scopy(shown + 3, path);
}

static void offer_name(void)
{
    /* the current name is offered; the first character typed replaces it */
    uint32_t i = 0;
    const char *src = g_current;
    if (src[0] && src[0] == g_session_drive) src += 3;
    for (; src[i] && i < sizeof g_name - 1u; i++) g_name[i] = src[i];
    g_name[i] = 0;
    g_nlen = i;
    g_fresh = 1;
}

/* WP5.1 Save p. 564 (PDF 582): 8.3 components with an optional extension.
 * Unqualified names are root-relative to the registered session; a named
 * drive remains on the operand sent to the gate when it differs. */
static int name_character(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '_' || c == '-' || c == '!';
}

static int take_name(void)
{
    uint32_t at = 0, dot = 0, base = 0, ext = 0, out = 0;
    char drive = g_session_drive;
    if (g_nlen >= 2u && g_name[1] == ':') {
        drive = upper(g_name[0]);
        if (drive < 'A' || drive > 'Z') return 0;
        at = 2;
    }
    if (at < g_nlen && (g_name[at] == '\\' || g_name[at] == '/')) at++;
    if (drive != g_session_drive) {
        g_path[out++] = drive; g_path[out++] = ':'; g_path[out++] = '\\';
    }
    if (at == g_nlen || g_nlen - at + out >= sizeof g_path) return 0;
    for (uint32_t i = at; i < g_nlen; i++) {
        char c = upper(g_name[i]);
        if (c == '\\' || c == '/') {
            if (base == 0u || base > 8u || ext > 3u || i + 1u == g_nlen) return 0;
            dot = base = ext = 0;
            c = '\\';
        } else if (c == '.') {
            if (dot) return 0;
            dot = 1;
        } else {
            /* BK! is WP's original-document backup extension. */
            if (!name_character(c)) return 0;
            if (dot) ext++; else base++;
        }
        g_path[out++] = c;
    }
    if (base == 0u || base > 8u || ext > 3u) return 0;
    g_path[out] = 0;
    show_file_path(g_shown, g_path);
    return 1;
}

static void after_save(void)
{
    scopy(g_current, g_shown);
    g_ed.dirty = 0;
    if (g_exiting) { g_mode = M_EXITQ; return; }
    g_mode = M_EDIT;
}

#include "save.h"

static void write_file(void)
{
    uint32_t n = 0, wn;
    int32_t rc;
    /* Flatten BEFORE the save touches the disk (the 123.EXE preflight,
     * initech-tdnl.91). */
    if (flatten(&n) != IW_OK) { error("ERROR: Document too large", M_EDIT); return; }
    wn = n;
    rc = word_save(wn);
    if (rc == TBX_ERR_DOS(39)) rc = 0; /* copy-save's full-disk result */
    if (rc < 0) { error("ERROR: File I/O error", M_SAVE_NAME); return; }
    if ((uint32_t)rc != wn) {
        /* Appendix E, PDF 763 */
        error("ERROR: Disk Full--Press Any Key to Continue", M_SAVE_NAME);
        return;
    }
    adopt(n, g_prefix_len);          /* the saved bytes are the new original */
    after_save();
}

static void save_named(void)
{
    int32_t h;
    if (!take_name()) { error("ERROR: Invalid file name", M_SAVE_NAME); return; }
    h = tbx_file_open(g_path, TBX_FILE_READ_ONLY);
    if (h >= 0) {
        if (tbx_file_close(h) < 0) { error("ERROR: File I/O error", M_SAVE_NAME); return; }
        g_mode = M_REPLACE;
        return;
    }
    if (h != TBX_ERR_DOS(2)) { error("ERROR: File I/O error", M_SAVE_NAME); return; }
    write_file();
}

/* DOS text in. Real WP 5.1 retrieves a file that is not a WordPerfect
 * document (no FF 'WPC' signature) as text: CR LF and a lone LF end a line
 * with [HRt], a lone CR becomes a space, Ctrl-Z ends the file and a Tab
 * becomes a tab code (captures DOSTEXT, NOTES, MIXED, ZEND and LFONLY,
 * saved back as T1..T5.WP5, initech-6a1n4). The n text bytes at buf[0] are
 * moved to the end of the bank and rewritten in place after `plen` bytes of
 * `prefix`; the body length is *out. The tab code's payload is left to
 * iw_ed_fixup, which gives it the [Tab] sub-code WordPerfect writes for the
 * Tab key; the capture's imported tab carries sub-code 00. Bytes outside
 * printable ASCII (WP turns them into extended characters or keeps them
 * as control bytes) are not taken: IW_E_CODE. IW_E_FULL when the body
 * cannot fit the bank. */
static int text_in(uint8_t *buf, uint32_t n, const uint8_t *prefix, uint32_t plen, uint32_t *out)
{
    static const uint8_t tab[IW_WP5_C1_LEN] = { IW_WP5_C1, IW_WP5_C1_TAB, 0, 0, 0, 0, 0, 0, IW_WP5_C1 };
    uint32_t i, tabs = 0, src, w = plen;
    for (i = 0; i < n && buf[i] != 0x1Au; i++) {
        uint8_t c = buf[i];
        if (c == '\t') tabs++;
        else if (c != '\r' && c != '\n' && (c < 0x20u || c > 0x7Eu)) return IW_E_CODE;
    }
    n = i;
    /* the writer never overtakes the reader: each byte read writes at most
     * IW_WP5_C1_LEN bytes, the extra only for a tab */
    if (plen + n + tabs * (IW_WP5_C1_LEN - 1u) > BANK) return IW_E_FULL;
    src = BANK - n;
    for (i = n; i > 0; i--) buf[src + i - 1u] = buf[i - 1u];
    for (i = 0; i < plen; i++) buf[i] = prefix[i];
    for (i = 0; i < n; i++) {
        uint8_t c = buf[src + i];
        if (c == '\r' && i + 1u < n && buf[src + i + 1u] == '\n') { buf[w++] = IW_WP5_HRT; i++; }
        else if (c == '\r') buf[w++] = ' ';
        else if (c == '\n') buf[w++] = IW_WP5_HRT;
        else if (c == '\t') { for (uint32_t k = 0; k < IW_WP5_C1_LEN; k++) buf[w++] = tab[k]; }
        else buf[w++] = c;
    }
    *out = w - plen;
    return IW_OK;
}

/* g_path / g_shown into the document; an error returns to `back` (the
 * Retrieve prompt, or the List Files screen). */
static void retrieve_text(uint8_t *buf, uint32_t n, int back)
{
    uint32_t plen = 0, body = 0;
    int fresh = g_ed.doc.len == 0u;
    const uint8_t *prefix = fresh ? iw_wp5_default_prefix(&plen) : (const uint8_t *)0;
    int rc = text_in(buf, n, prefix, plen, &body);
    if (rc == IW_E_CODE) { error("ERROR: Incompatible File Format", back); return; }
    if (rc != IW_OK) { error("ERROR: Document too large", back); return; }
    if (fresh) {
        /* onto a clear screen: the text is the document, under its name */
        g_ed.cur = 0;
        g_ed.goal = 0xFFFFFFFFu;
        adopt(plen + body, plen);
        g_top = 0;
        g_skip = 0;
        scopy(g_current, g_shown);
    } else {
        uint32_t at = g_ed.cur;
        if (iw_doc_insert(&g_ed.doc, at, buf, body) != IW_OK) {
            error("ERROR: Document too large", back == M_GET_NAME ? M_EDIT : back);
            return;
        }
    }
    /* the lines are wrapped and the tab codes laid out, as after any edit */
    rc = iw_reflow_all(&g_ed.doc, g_ed.width);
    if (rc == IW_E_FULL) { compact(); rc = iw_reflow_all(&g_ed.doc, g_ed.width); }
    rc = iw_ed_fixup(&g_ed);
    if (rc == IW_E_FULL) { compact(); (void)iw_ed_fixup(&g_ed); }
    g_ed.dirty = fresh ? 0u : 1u;
    g_mode = M_EDIT;
}

static void retrieve_file(int back)
{
    uint8_t *buf;
    int32_t h, size, rc = 0, closed;
    uint32_t pos = 0;
    iw_wp5_t w;
    /* Into a document the file's text is copied into the add buffer: make
     * the room FIRST, while the spare bank is still free to compact into
     * (the file is read into that bank next). */
    if (g_ed.doc.len != 0u) compact();
    buf = g_bank[1u - g_live];
    h = tbx_file_open(g_path, TBX_FILE_READ_ONLY);
    if (h < 0) { error("ERROR: File Not Found", back); return; }
    size = tbx_file_seek(h, 0, TBX_FILE_FROM_END);
    if (size >= 0) rc = tbx_file_seek(h, 0, TBX_FILE_FROM_START);
    if (size >= 0 && rc >= 0 && (uint32_t)size <= BANK) {
        while (pos < (uint32_t)size) {
            rc = tbx_file_read(h, buf + pos, (uint32_t)size - pos);
            if (rc <= 0 || (uint32_t)rc > (uint32_t)size - pos) break;
            pos += (uint32_t)rc;
        }
    }
    closed = tbx_file_close(h);
    if (size < 0 || (uint32_t)size > BANK) { error("ERROR: Document too large", back); return; }
    if (pos != (uint32_t)size || closed < 0) { error("ERROR: File Not Found", back); return; }
    if (pos < 4u || buf[0] != 0xFFu || buf[1] != 'W' || buf[2] != 'P' || buf[3] != 'C') {
        retrieve_text(buf, pos, back);
        return;
    }
    int parsed = iw_wp5_read(buf, pos, &w);
    /* Real WP5.1 W06 recovery, conformance/captures/W06-save/AFTER.WP5:
     * a final C3 0C regains its missing mirror. Appended text stays Bold.
     * Keep the codec strict; no other damaged code has a recovery capture. */
    if (parsed == IW_E_CODE && pos < BANK && w.err_off + 2u == pos &&
        buf[pos-2u] == IW_WP5_ATTR_ON && buf[pos-1u] == IW_WP5_ATTR_BOLD) {
        buf[pos++] = IW_WP5_ATTR_ON;
        parsed = iw_wp5_read(buf, pos, &w);
    }
    if (parsed != IW_OK) { error("ERROR: Incompatible File Format", back); return; }
    if (g_ed.doc.len == 0u) {
        /* onto a clear screen: the file IS the document now */
        g_ed.cur = 0;
        g_ed.goal = 0xFFFFFFFFu;
        g_ed.dirty = 0;
        adopt(pos, w.prefix_len);
        g_ed.dirty = 0;
        g_top = 0;
    g_skip = 0;
        scopy(g_current, g_shown);
    } else {
        /* into the document, at the cursor (Retrieve p. 553); the
         * on-screen document keeps its own name and prefix (p. 555) */
        uint32_t at = g_ed.cur;
        if (iw_doc_insert(&g_ed.doc, at, w.body, w.body_len) != IW_OK) {
            error("ERROR: Document too large", back == M_GET_NAME ? M_EDIT : back);
            return;
        }
        (void)iw_reflow_para(&g_ed.doc, at + w.body_len, g_ed.width);
        (void)iw_reflow_para(&g_ed.doc, at, g_ed.width);
        g_ed.dirty = 1;
    }
    g_mode = M_EDIT;
}

static void retrieve_named(void)
{
    if (!take_name()) { error("ERROR: Invalid file name", M_GET_NAME); return; }
    retrieve_file(M_GET_NAME);
}

/* ---- List Files (F5) and Look -------------------------------------------------
 * bead initech-qvgd (IWORD P3 remainder). Every screen as the REAL WordPerfect
 * 5.1 drew it on a fixed FAT12 volume (../wordperfect51-decomp mint/work/
 * LISTF/mint-results-005.md; the rows composed by apps/initechword/core/listfiles.c
 * from include/iword/listfiles.h, then fitted to the 76 cells):
 *   F5            "Dir A:\*.*" + the hint on the status line (LF11_01); the
 *                 default directory is the data volume's root (InitechWord
 *                 has no other). Typing replaces the offered specification
 *                 (WP5.1 phase 4 audit); Enter lists it and F1/Esc cancels.
 *   the list      header rows, two entries per row, the menu (LF11_06);
 *                 arrows as WP moves (Right on the right entry goes to the
 *                 next row's left one, LF10 07..11); 6 / Enter on a
 *                 directory, "." or ".." puts "Dir <path>" under the list
 *                 (LF11_05), Enter lists it with ".. Parent" selected
 *                 (LF11_06), F1 returns (LF03_19); 6 / Enter on a file: Look;
 *                 1 on a file: Retrieve (onto an empty document at once,
 *                 LF11_12; else "Retrieve into current document? No (Yes)",
 *                 LF12_03); F7 back to the document (LF03_17); Esc does
 *                 nothing (LF03_16); F1 back to the document (authored).
 *                 2/3/8: selected-file operations (initech-7aou, real WP ops mint).
 *                 N: Name Search. 4 5 7 9 are omitted, not drawn (README).
 *   Look          "File: <path>  WP5.1  Revised: <stamp>" band, the
 *                 document from row 3 as the editing screen wraps it, "Look:
 *                 1 Next Doc; 2 Prev Doc: 0" (LF11_09); Esc and Space back
 *                 to the list (LF11_10, LF04_07), F7 too (Reference Look).
 *                 Cursor keys scroll both document types. F1 and 1/2 at
 *                 the end of the list return to it (tests/fixtures/look).
 * Hidden entries are listed (LF11_06 HIDDEN.SYS); the find attribute is
 * hidden + system + directory. */
/* FILE_FIND returns the number written, so leave one record to detect a
 * full result. The limit counts DOS entries, including "." and "..". */
#define LF_MAX (TBX_FIND_MAX_RECS - 1u)
static iw_lf_ent_t g_lf_ent[LF_MAX];
static uint32_t    g_lf_n, g_lf_sel, g_lf_top, g_lf_used, g_lf_files, g_lf_doc, g_lf_free;
static char        g_lf_dir[TBX_FILE_PATH_MAX];    /* "" = the root, or "DOCS\"   */
static char        g_lf_mask[13];
static char        g_lf_sub[TBX_FILE_PATH_MAX];    /* the directory offered       */
static cp_time_t   g_lf_clock;
static iw_lf_clock_t g_lf_now;
static uint32_t    g_look_n, g_look_cur, g_look_top, g_look_skip;
static uint8_t     g_look_wp;
static iw_wp5_t    g_look_w;
static uint16_t    g_look_date, g_look_time;
static char        g_look_path[TBX_FILE_PATH_MAX + 4];
static char        g_lf_src[TBX_FILE_PATH_MAX], g_lf_dst[TBX_FILE_PATH_MAX];
static char        g_lf_question[2u * TBX_FILE_PATH_MAX];
static uint8_t     g_lf_op;                  /* '2' Delete, '3' Move, '8' Copy */
static uint8_t     g_lf_full;
static const uint8_t LF_DEL_HDR1[] = IW_LF_DEL_HDR1;
static const uint8_t LF_DEL_LIST[] = IW_LF_DEL_LIST;
static const uint8_t LF_DEL_LOOK[] = IW_LF_DEL_LOOK;
static uint8_t g_lf_search;
static char g_lf_prefix[14];
static uint32_t g_lf_prefix_n;

/* WP5.1 Reference 351-352 and fixtures/name-search raw VGA: first prefix
 * match, otherwise its lexical predecessor, clamped to the class endpoints.
 * A slash selects the directory class rather than regular files. */
static void lf_name_search(void)
{
    uint32_t first=0xffffffffu, prior=0xffffffffu;
    int dirs=g_lf_prefix[0]=='/' || g_lf_prefix[0]=='\\';
    const char *query=g_lf_prefix+dirs;
    if(!query[0])return;
    for(uint32_t s=2;s<g_lf_n+2u;s++){
        const iw_lf_ent_t *e=&g_lf_ent[s-2u];
        if(!!(e->attr&IW_LF_ATTR_DIR)!=dirs)continue;
        if(first==0xffffffffu)first=s;
        uint32_t i=0;while(query[i]&&upper(query[i])==upper(e->name[i]))i++;
        if(!query[i]){g_lf_sel=s;return;}
        if(upper(e->name[i])<upper(query[i]))prior=s;
    }
    if(prior!=0xffffffffu)g_lf_sel=prior;
    else if(first!=0xffffffffu)g_lf_sel=first;
}

static const char *g_lf_notice;
static char g_lf_notice_path[TBX_FILE_PATH_MAX];
static int g_lf_notice_return;
static int lf_mode(void) { return g_mode >= M_LISTDIR && g_mode <= M_LFNOTICE; }
static uint32_t lf_list_rows(void) { return g_rows >= 6 ? (uint32_t)(g_rows - 5) : 1u; }
static uint32_t look_body_row(void) { return g_rows >= 5 ? IW_LF_LOOK_BODY_ROW : g_rows >= 3 ? 1u : 0u; }
static uint32_t look_rows(void)
{
    int body = (int)look_body_row();
    return LINE_STATUS > body ? (uint32_t)(LINE_STATUS - body) : 1u;
}
static void lf_scroll_selection(void)
{
    uint32_t row = g_lf_sel / 2u, rows = lf_list_rows();
    if (row < g_lf_top) g_lf_top = row;
    if (row >= g_lf_top + rows) g_lf_top = row - (rows - 1u);
}
static uint32_t lf_slots(void) { return g_lf_n + 2u; }
static int lf_is_file(uint32_t slot)
{
    return slot >= 2u && !(g_lf_ent[slot - 2u].attr & IW_LF_ATTR_DIR);
}

/* scopy of a + b into d (cap TBX_FILE_PATH_MAX); 0 when it does not fit */
static int lf_cat(char *d, const char *a, const char *b)
{
    uint32_t n = slen(a), m = slen(b);
    if (n + m + 1u > TBX_FILE_PATH_MAX) return 0;
    scopy(d, a); scopy(d + n, b);
    return 1;
}

/* List `dir` ("" or "DOCS\"), the slot `sel` selected. */
static int32_t lf_open(const char *dir, const char *mask, uint32_t sel)
{
    /* static: the gate refuses automatic buffers (tbx.h, spec Sec 10) */
    static char pat[TBX_FILE_PATH_MAX];
    uint8_t *records = g_bank[1u - g_live];
    int32_t n, fr;
    if (!lf_cat(pat, dir, mask)) { error("ERROR: Invalid drive/path specification", M_EDIT); return TBX_ERR_BADARG; }
    n = tbx_file_find(pat, IW_LF_FIND_ATTR, records, LF_MAX + 1u);
    /* authored: WP's message for a bad directory was not minted */
    if (n < 0) { error("ERROR: File Not Found", M_EDIT); return n; }
    if ((uint32_t)n > LF_MAX) {
        error("ERROR: Too many directory entries (511 maximum)", M_EDIT);
        return TBX_ERR_NOMEM;
    }
    g_lf_n = iw_lf_load(records, (uint32_t)n, g_lf_ent, LF_MAX, &g_lf_used, &g_lf_files);
    if (dir[0] && dir[1] == ':') g_lf_free = IW_LF_FREE_UNKNOWN;
    else {
        fr = tbx_disk_free();
        g_lf_free = fr > 0 ? (uint32_t)fr : 0u;
    }
    if (tbx_get_clock(&g_lf_clock) != TBX_OK) { g_lf_clock.year = 1980; g_lf_clock.month = 1; g_lf_clock.day = 1;
                                               g_lf_clock.hour = 0; g_lf_clock.minute = 0; }
    g_lf_now.year = g_lf_clock.year; g_lf_now.month = g_lf_clock.month; g_lf_now.day = g_lf_clock.day;
    g_lf_now.hour = g_lf_clock.hour; g_lf_now.minute = g_lf_clock.minute;
    /* spec IW_LF_DOCSIZE_EXTRA: 0 for an empty document [mint], else the
     * bytes F10 would write + 193 [inferred, three minted points] */
    g_lf_doc = 0;
    if (g_ed.doc.len) { uint32_t fn; if (flatten(&fn) == IW_OK) g_lf_doc = fn + IW_LF_DOCSIZE_EXTRA; }
    scopy(g_lf_dir, dir);
    scopy(g_lf_mask, mask);
    g_lf_sel = sel < lf_slots() ? sel : 0u;
    g_lf_top = 0;
    g_lf_search = 0;
    g_mode = M_LIST;
    return TBX_OK;
}

#include "lf_query.h"

/* the directory slot `slot` names: "." the listed one, ".." its parent */
static int lf_slot_dir(uint32_t slot, char *out)
{
    if (slot == 0u) { scopy(out, g_lf_dir); return 1; }
    if (slot == 1u) {
        scopy(out, g_lf_dir);
        out[lf_parent_len(out, slen(out))] = 0;
        return 1;
    }
    return lf_cat(out, g_lf_dir, g_lf_ent[slot - 2u].name) && lf_cat(out, out, "\\");
}

/* Resolve the selected file and write its fully qualified display path. */
static int lf_file_path(char *shown)
{
    if (!lf_is_file(g_lf_sel) || !lf_cat(g_path, g_lf_dir, g_lf_ent[g_lf_sel - 2u].name)) return 0;
    show_file_path(shown, g_path);
    return 1;
}

static void lf_retrieve(void)
{
    if (!lf_file_path(g_shown)) { g_mode = M_LIST; return; }
    retrieve_file(M_LIST);
}

/* Selected-file adapter, initech-7aou. Ref: WP Reference List Files PDF
 * 364-370; real WP prompts in fixtures/iword-listfiles-ops. A path is pinned
 * when the question opens; refreshing the list must never retarget it. */
static void lf_error(int32_t rc)
{
    g_lf_full = rc == TBX_ERR_DOS(39);
    g_err = rc == TBX_ERR_DOS(39) ? IW_LF_DISK_FULL :
            rc == TBX_ERR_DOS(2) ? "ERROR: File not found" :
            (rc == TBX_ERR_DOS(3) || rc == TBX_ERR_DOS(15)) ? "ERROR: Invalid drive/path specification" :
                                  "ERROR: Access denied";
    g_mode = M_LFERROR;
}

static int lf_same(const char *a, const char *b)
{
    uint32_t i = 0;
    while (a[i] && a[i] == b[i]) i++;
    return a[i] == b[i];
}

static void lf_question(const char *verb, const char *path)
{
    scopy(g_lf_question, verb);
    show_file_path(g_lf_question + slen(g_lf_question), path);
    scopy(g_lf_question + slen(g_lf_question), IW_LF_NO_YES);
}

static int32_t lf_refresh(void)
{
    char dir[TBX_FILE_PATH_MAX], path[TBX_FILE_PATH_MAX];
    const char *keep = g_lf_op == '8' ? g_lf_src : g_lf_dst;
    uint32_t sel = g_lf_sel;
    scopy(dir, g_lf_dir);
    int32_t rc=lf_open(dir, g_lf_mask, 0u);
    if(rc<0)return rc;
    g_lf_sel = sel < lf_slots() ? sel : lf_slots() - 1u;
    /* Real WP shots 32/33: Copy retains the source; Rename follows its
     * new alphabetical position. Delete selects the next remaining entry. */
    if (g_lf_op != '2') for (uint32_t i = 0; i < g_lf_n; i++) {
        if (lf_cat(path, g_lf_dir, g_lf_ent[i].name) && lf_same(path, keep)) { g_lf_sel = i + 2u; break; }
    }
    lf_scroll_selection();
    return TBX_OK;
}

static int lf_protected(const char *path)
{
    static uint8_t rec[TBX_FIND_REC_BYTES];
    int32_t n = tbx_file_find(path, IW_LF_FIND_ATTR, rec, 1u);
    if (n < 0 && n != TBX_ERR_DOS(2) && n != TBX_ERR_DOS(18)) { lf_error(n); return 1; }
    if (n > 0 && (rec[TBX_FIND_REC_ATTR_OFF] & 0x11u)) { lf_error(TBX_ERR_DOS(5)); return 1; }
    return 0;
}

#include "lf_move.h"

static void lf_perform(void)
{
    int32_t rc;
    int source_left=0;
    if (g_lf_op != '8' && lf_protected(g_lf_src)) return;
    if (g_lf_op == '2') rc = tbx_file_delete(g_lf_src);
    else {
        if (lf_same(g_lf_src, g_lf_dst)) { g_mode = M_LIST; return; }
        if (lf_protected(g_lf_dst)) return;
        rc = g_lf_op == '3' ? lf_move_file(&source_left) : tbx_file_copy_save(g_lf_src, g_lf_dst);
    }
    if (rc < 0) { lf_error(rc); return; }
    rc=lf_refresh();
    if(g_lf_op=='3'){
        if(source_left || rc<0){
            g_lf_notice=source_left?"File moved; source remains:":"File moved; list unavailable:";
            scopy(g_lf_notice_path,source_left?g_lf_src:g_lf_dst);
            g_lf_notice_return=rc<0?M_EDIT:M_LIST;
            g_mode=M_LFNOTICE;
        }
        if (g_lf_free != IW_LF_FREE_UNKNOWN) {
            int32_t free = tbx_disk_free();
            g_lf_free = free > 0 ? (uint32_t)free : 0u;
        }
    }
}

static void lf_begin(char op)
{
    /* Directories are not file operands (real WP shots 19/20). Never hand
     * Current, Parent or a directory to a file verb. */
    if (!lf_file_path(g_shown)) return;
    scopy(g_lf_src, g_path);
    g_lf_op = (uint8_t)op;
    g_lf_full = 0;
    if (op == '2') { lf_question(IW_LF_DELETE, g_lf_src); g_mode = M_LFDELETE; }
    else {
        g_name[0] = 0; g_nlen = 0; g_fresh = 0;
        if (op == '3') { scopy(g_name, g_shown); g_nlen = slen(g_name); g_fresh = 1; }
        g_mode = M_LFNAME;
    }
}

/* Resolve relative to the listed directory or to the named drive root.
 * Validate 8.3 components before applying FAT's empty-extension alias. */
static int lf_destination(void)
{
    static char input[sizeof g_name], joined[TBX_FILE_PATH_MAX];
    static uint8_t rec[TBX_FIND_REC_BYTES];
    uint32_t len = g_nlen, at = 0;
    int absolute = 0, ok;
    int32_t n;
    char list_drive = g_lf_dir[0] && g_lf_dir[1] == ':' ? g_lf_dir[0] : g_session_drive;
    char drive = list_drive;
    scopy(input, g_name);
    if (input[0] && input[1] == ':') {
        drive = upper(input[0]);
        if (drive < 'A' || drive > 'Z') return 0;
        at = 2;
    }
    if (input[at] == '\\' || input[at] == '/') {
        absolute = 1;
        at++;
    }
    if (!input[at] && !absolute) return 0;
    char root[4] = {drive, ':', '\\', 0};
    const char *base = drive == list_drive && !absolute ? g_lf_dir :
                       drive != g_session_drive ? root : "";
    if (!lf_cat(joined, base, input + at)) return 0;
    for (uint32_t i = 0; joined[i]; i++) {
        joined[i] = upper(joined[i]);
        if (joined[i] == '/') joined[i] = '\\';
    }
    at = slen(joined);
    int is_root = at == (drive != g_session_drive ? 3u : 0u);
    if (!is_root && joined[at - 1u] == '\\') joined[--at] = 0;
    if (is_root) { rec[0] = IW_LF_ATTR_DIR; n = 1; }
    else n = tbx_file_find(joined, IW_LF_FIND_ATTR, rec, 1u);
    if (n > 0 && (rec[0] & IW_LF_ATTR_DIR)) {
        const char *leaf = g_lf_src;
        for (uint32_t i = 0; g_lf_src[i]; i++) if (g_lf_src[i] == '\\') leaf = g_lf_src + i + 1u;
        if (!is_root && !lf_cat(joined, joined, "\\")) return 0;
        if (!lf_cat(joined, joined, leaf)) return 0;
    }
    scopy(g_name, joined); g_nlen = slen(g_name);
    ok = take_name();
    scopy(g_name, input); g_nlen = len;
    if (ok) {
        uint32_t out = 0;
        /* fat12.c parse_name83: NAME and NAME. have identical padded
         * fields. take_name already refused second dots and empty bases.
         * Normalize EVERY component before either same-file check, or a
         * replacement Move can copy over itself and delete the only copy. */
        for (uint32_t i = 0; g_path[i]; i++) {
            if (g_path[i] == '.' && (!g_path[i + 1u] || g_path[i + 1u] == '\\')) continue;
            g_lf_dst[out++] = g_path[i];
        }
        g_lf_dst[out] = 0;
    }
    return ok;
}

static void lf_operation_key(char ch, uint8_t vk)
{
    if (g_mode == M_LFNOTICE) { g_mode=g_lf_notice_return; return; }
    if (g_mode == M_LFERROR) {
        if (g_lf_full && vk != VK_F1 && vk != VK_ESC && ch != 0x1B) lf_perform();
        else g_mode = M_LIST;
        return;
    }
    if (vk == VK_F1 || vk == VK_ESC || ch == 0x1B) { g_mode = M_LIST; return; }
    if (g_mode == M_LFDELETE || g_mode == M_LFREPLACE) {
        if (upper(ch) == 'Y') lf_perform(); else g_mode = M_LIST;
        return;
    }
    if (vk == VK_ENTER || ch == '\r') {
        int32_t h;
        if (!lf_destination()) { g_err = "ERROR: Invalid file name"; g_mode = M_LFERROR; return; }
        if (lf_same(g_lf_src, g_lf_dst)) { g_mode = M_LIST; return; }
        h = tbx_file_open(g_lf_dst, TBX_FILE_READ_ONLY);
        if (h >= 0) {
            (void)tbx_file_close(h);
            lf_question(IW_LF_REPLACE, g_lf_dst); g_mode = M_LFREPLACE;
        } else if (h == TBX_ERR_DOS(2)) lf_perform();
        else lf_error(h);
    } else if (vk == VK_BSPC || ch == 8) { g_fresh = 0; if (g_nlen) g_name[--g_nlen] = 0; }
    else if (ch >= ' ' && ch <= '~') {
        if (g_fresh) { g_nlen = 0; g_fresh = 0; }
        if (g_nlen < sizeof g_name - 1u) { g_name[g_nlen++] = ch; g_name[g_nlen] = 0; }
    }
}

/* Look: the file into the spare bank (at most a bank; a longer text file
 * shows its first BANK bytes) */
static void lf_look(void)
{
    uint8_t *buf = g_bank[1u - g_live];
    int32_t h, rc = 1;
    uint32_t pos = 0;
    if (!lf_file_path(g_look_path)) { lf_error(TBX_ERR_DOS(3)); return; }
    h = tbx_file_open(g_path, TBX_FILE_READ_ONLY);
    if (h < 0) { error("ERROR: File Not Found", M_LIST); return; }
    while (pos < BANK && rc > 0) {
        rc = tbx_file_read(h, buf + pos, BANK - pos);
        if (rc > 0 && (uint32_t)rc <= BANK - pos) pos += (uint32_t)rc; else break;
    }
    int32_t closed = tbx_file_close(h);
    if (rc < 0 || (rc > 0 && pos < BANK) || closed < 0) {
        lf_error(TBX_ERR_DOS(5));
        return;
    }
    g_look_n = pos;
    g_look_wp = iw_wp5_read(buf, pos, &g_look_w) == IW_OK;
    g_look_date = g_lf_ent[g_lf_sel - 2u].date;
    g_look_time = g_lf_ent[g_lf_sel - 2u].time;
    g_look_cur = 0xFFFFFFFFu;                    /* placed at the first paint */
    g_look_top = g_look_skip = 0;
    g_mode = M_LOOK;
}

/* Selection follows the preview, including when the next file is gone.
 * At either end of the directory, return to List Files on the current file. */
static void lf_look_adjacent(int dir)
{
    for (int slot = (int)g_lf_sel + dir; slot >= 2 && slot < (int)lf_slots(); slot += dir) {
        if (!lf_is_file((uint32_t)slot)) continue;
        g_lf_sel = (uint32_t)slot;
        lf_look();
        return;
    }
    g_mode = M_LIST;
}

/* Plain-text positions are byte offsets at each LF-delimited line start.
 * A final CRLF terminates the last line without adding a blank line. */
static uint32_t look_text_step(uint32_t pos, int dir)
{
    const uint8_t *text = g_bank[1u - g_live];
    if (dir < 0) {
        if (pos) pos--;
        while (pos && text[pos - 1u] != '\n') pos--;
        return pos;
    }
    uint32_t next = pos;
    while (next < g_look_n && text[next] != '\n') next++;
    return next + 1u < g_look_n ? next + 1u : pos;
}

static void look_move(uint8_t vk)
{
    int dir = vk == VK_UP || vk == VK_PGUP ? -1 : 1;
    uint32_t rows = look_rows();
    uint32_t steps = (vk == VK_PGUP || vk == VK_PGDN) && rows > 1u ? rows - 1u : 1u;
    if (!g_look_wp) {
        while (steps--) g_look_cur = look_text_step(g_look_cur, dir);
        return;
    }
    iw_ed_t saved = g_ed;
    iw_piece_t pc;
    iw_where_t w;
    iw_line_t line;
    iw_doc_init(&g_ed.doc, 0, 0, &pc, 1, BANK);
    iw_doc_load(&g_ed.doc, g_look_w.body, g_look_w.body_len);
    g_ed.cur = g_look_cur;
    iw_ed_where(&g_ed, &w);
    uint32_t target = dir < 0 ? w.line - (steps < w.line ? steps : w.line) : w.line + steps;
    uint32_t got = iw_ed_lines(&g_ed, target, 1u, &line);
    while (!got && target > w.line) got = iw_ed_lines(&g_ed, --target, 1u, &line);
    if (got && target != w.line) g_look_cur = line.start;
    g_ed = saved;
    iw_doc_invalidate();
}

static void name_edit(char ch, uint8_t vk)
{
    if (vk == VK_BSPC || ch == 8) {
        g_fresh = 0;
        if (g_nlen) g_name[--g_nlen] = 0;
    } else if (ch >= ' ' && ch <= '~') {
        if (g_fresh) { g_nlen = 0; g_fresh = 0; }
        if (g_nlen < sizeof g_name - 1u) { g_name[g_nlen++] = ch; g_name[g_nlen] = 0; }
    }
}

static void lf_key(char ch, uint8_t vk)
{
    uint32_t n = lf_slots();
    char up = upper(ch);
    if (g_mode >= M_LFDELETE && g_mode <= M_LFNOTICE) { lf_operation_key(ch, vk); return; }
    switch (g_mode) {
    case M_LISTDIR:
        if (vk == VK_ENTER || ch == '\r') lf_open_query();
        else if (vk == VK_F1 || vk == VK_ESC || ch == 0x1B) g_mode = M_EDIT;
        else name_edit(ch, vk);
        return;
    case M_LISTSUB:
        if (vk == VK_ENTER || ch == '\r') {
            /* Reference Look, Filename Patterns and the phase 4 Parent
             * capture: Enter takes the offer, typing replaces it. */
            if (g_fresh) lf_open(g_lf_sub, IW_LF_ALL, 1u); /* LF11_06: select Parent */
            else lf_open_query();
        } else if (vk == VK_F1 || vk == VK_ESC || ch == 0x1B) g_mode = M_LIST;
        else name_edit(ch, vk);
        return;
    case M_LISTRQ:
        if (up == 'Y') lf_retrieve(); else g_mode = M_LIST;
        return;
    case M_LOOK:
        if (vk == VK_F1 || vk == VK_ESC || ch == 0x1B || ch == ' ' || vk == VK_F7) g_mode = M_LIST;
        else if (ch == '1' || ch == '2') {
            lf_look_adjacent(ch == '1' ? 1 : -1);
            goto selection_visible;
        }
        else if (vk == VK_DOWN || vk == VK_UP || vk == VK_PGUP || vk == VK_PGDN) look_move(vk);
        return;
    default:
        break;
    }
    if(g_lf_search){
        if(vk==VK_ENTER||ch=='\r'||vk==VK_F7||vk==VK_F1||vk==VK_ESC||ch==0x1b){g_lf_search=0;return;}
        if(vk==VK_UP||vk==VK_DOWN||vk==VK_LEFT||vk==VK_RIGHT)g_lf_search=0;
        else {
            if(vk==VK_BSPC||ch==8){if(g_lf_prefix_n)g_lf_prefix[--g_lf_prefix_n]=0;}
            else if(ch>=' '&&ch<='~'&&g_lf_prefix_n<sizeof g_lf_prefix-1u){g_lf_prefix[g_lf_prefix_n++]=ch;g_lf_prefix[g_lf_prefix_n]=0;}
            lf_name_search();goto selection_visible;
        }
    }
    /* M_LIST */
    if (vk == VK_DOWN) { if (g_lf_sel + 2u < n) g_lf_sel += 2u; }
    else if (vk == VK_UP) { if (g_lf_sel >= 2u) g_lf_sel -= 2u; }
    else if (vk == VK_RIGHT) { if (g_lf_sel + 1u < n) g_lf_sel++; }
    else if (vk == VK_LEFT) { if (g_lf_sel) g_lf_sel--; }
    else if (vk == VK_F7 || vk == VK_F1) { g_mode = M_EDIT; return; }
    else if (ch == '6' || vk == VK_ENTER || ch == '\r') {
        if (lf_is_file(g_lf_sel)) lf_look();
        else if (lf_slot_dir(g_lf_sel, g_lf_sub)) {
            g_name[0] = 0; g_nlen = 0; g_fresh = 1;
            g_mode = M_LISTSUB;
        }
    } else if (up=='N'){g_lf_search=1;g_lf_prefix_n=0;g_lf_prefix[0]=0;}
    else if (ch == '2' || ch == '3' || ch == '8') lf_begin(ch);
    else if (ch == '1') {
        if (lf_is_file(g_lf_sel)) { if (g_ed.doc.len) g_mode = M_LISTRQ; else lf_retrieve(); }
    }
selection_visible:
    lf_scroll_selection();
}

/* a WP row fitted to the cells (`del` of `nd` columns), its bright cells
 * (`bright`: 'B' marks, at WP columns) bold */
static void lf_row(row_t *r, const char *row80, const uint8_t *del, uint32_t nd, const char *bright, uint32_t bcol)
{
    char fit[SCR_COLS + 1];
    row_clear(r);
    (void)iw_lf_fit(row80, del, nd, fit, SCR_COLS);
    for (uint32_t i = 0; i < SCR_COLS; i++) r->t[i] = fit[i];
    for (uint32_t i = 0; bright && bright[i]; i++) {
        uint32_t c;
        if (bright[i] != 'B') continue;
        c = iw_lf_face_col(bcol + i, del, nd);
        if (c < SCR_COLS) r->a[c] = (uint8_t)IW_A_BOLD;
    }
}
static void lf_band(row_t *r) { r->fg = (uint8_t)TBX_COLOR_BLACK; r->bg = (uint8_t)TBX_COLOR_GRAY; }

/* the F5 prompt / the Dir prompt row: 'Dir' and the path bright, the cursor
 * on the path's first cell (LF11_01, LF11_05) */
static void lf_show_pattern(char *path, const char *dir, const char *mask)
{
    show_file_path(path, dir);
    scopy(path + slen(path), mask);
}

static void lf_prompt_row(row_t *r, const char *path, uint32_t cursor)
{
    char row80[IW_LF_WP_COLS + 1];
    iw_lf_row_prompt(row80, path, 0);
    lf_row(r, row80, 0, 0, "BBB", 0u);
    for (uint32_t i = 0; path[i] && IW_LF_PATH_COL + i < SCR_COLS; i++)
        r->a[IW_LF_PATH_COL + i] = (uint8_t)IW_A_BOLD;
    cursor += IW_LF_PATH_COL;
    r->inv_col = (uint8_t)(cursor < SCR_COLS ? cursor : SCR_COLS - 1u);
    r->inv_len = 1;
}

static void paint_look(void)
{
    static row_t r;
    char row80[IW_LF_WP_COLS + 1];
    uint32_t i, first_row = look_body_row(), rows = look_rows();
    iw_lf_row_look(row80, g_look_path, g_look_wp, g_look_date, g_look_time);
    lf_row(&r, row80, LF_DEL_LOOK, sizeof LF_DEL_LOOK, 0, 0u);
    lf_band(&r);
    if (first_row) put_row(0, &r);
    for (i = 1; i < first_row; i++) put_text_row((int)i, "");
    if (g_look_wp) {
        /* the document as the editing screen wraps it, from row 3, through
         * a borrowed read-only editor (the M_UNDO preview pattern) */
        iw_ed_t saved = g_ed;
        uint32_t top = g_top, skip = g_skip;
        iw_piece_t pc;
        iw_where_t w;
        static iw_line_t lines[IW_LF_FACE_LOOK_ROWS + 1];
        iw_doc_init(&g_ed.doc, 0, 0, &pc, 1, BANK);
        iw_doc_load(&g_ed.doc, g_look_w.body, g_look_w.body_len);
        g_ed.blk = IW_NO_BLOCK;
        g_ed.cur = g_look_w.body_len;
        if (g_look_cur == 0xFFFFFFFFu) {
            /* "the cursor is at the bottom of the screen" (PDF p. 384): the
             * document's end, or the last row's line of a longer one */
            if (iw_ed_lines(&g_ed, 0, rows + 1u, lines) > rows)
                g_ed.cur = lines[rows - 1u].start;
            g_look_cur = g_ed.cur;
        } else g_ed.cur = g_look_cur;
        g_top = g_look_top; g_skip = g_look_skip;
        iw_ed_where(&g_ed, &w);
        g_row_off = (int)first_row;
        paint_doc(&w, rows);
        g_row_off = 0;
        g_look_top = g_top; g_look_skip = g_skip;
        g_ed = saved; g_top = top; g_skip = skip;
        iw_doc_invalidate();
    } else {
        /* a text file's lines (LF04_06), CR LF ends a line, cut at 76 */
        const uint8_t *b = g_bank[1u - g_live];
        uint32_t last = g_look_top, p;
        for (i = 1; i < rows; i++) last = look_text_step(last, 1);
        if (g_look_cur == 0xFFFFFFFFu) g_look_cur = last;
        if (g_look_cur < g_look_top) g_look_top = g_look_cur;
        else if (g_look_cur > last) {
            g_look_top = g_look_cur;
            for (i = 1; i < rows; i++) g_look_top = look_text_step(g_look_top, -1);
        }
        p = g_look_top;
        for (i = 0; i < rows; i++) {
            row_clear(&r);
            for (uint32_t c = 0; p < g_look_n && b[p] != '\n'; p++) {
                if (b[p] == '\r') continue;
                if (c < SCR_COLS) r.t[c++] = (b[p] >= ' ' && b[p] <= '~') ? (char)b[p] : ' ';
            }
            if (p < g_look_n) p++;
            put_row((int)(first_row + i), &r);
        }
    }
    {
        char m[IW_LF_WP_COLS + 1];
        iw_lf_blank(m);
        for (i = 0; IW_LF_LOOK_MENU[i]; i++) m[i] = IW_LF_LOOK_MENU[i];
        lf_row(&r, m, 0, 0, IW_LF_LOOK_BRIGHT, 0u);
        put_row(LINE_STATUS, &r);
    }
}

static void paint_lf(void)
{
    static row_t r;
    char row80[IW_LF_WP_COLS + 1], pat[TBX_FILE_PATH_MAX + 8];
    uint32_t i;
    int compact = g_rows < 6 || g_cols < 42;
    if (g_mode == M_LFNOTICE) {
        iw_where_t w;
        iw_ed_where(&g_ed,&w);paint_doc(&w,EDIT_ROWS);
        put_text_row(LINE_STATUS-2,g_lf_notice);
        uint32_t n=slen(g_lf_notice_path);
        for(unsigned line=0;line<2;line++){
            row_clear(&r);
            for(unsigned col=0;col<SCR_COLS && line*SCR_COLS+col<n;col++)
                r.t[col]=g_lf_notice_path[line*SCR_COLS+col];
            put_row(LINE_STATUS-1+(int)line,&r);
        }
        return;
    }
    if (g_mode == M_LISTDIR) {
        iw_where_t w;
        iw_ed_where(&g_ed, &w);
        paint_doc(&w, EDIT_ROWS);
        lf_show_pattern(pat, "", IW_LF_ALL);
        lf_prompt_row(&r, g_fresh ? pat : g_name, g_fresh ? 0u : g_nlen);
        put_row(LINE_STATUS, &r);
        return;
    }
    if (g_mode == M_LOOK) { paint_look(); return; }
    lf_scroll_selection();
    if (compact) {
        const char *name = g_lf_sel < 2u ? (g_lf_sel ? ".. Parent" : ". Current") : g_lf_ent[g_lf_sel - 2u].name;
        row_clear(&r);
        put_at(&r, 0, name);
        lf_band(&r);
        put_row(0, &r);
        for (int line = 1; line < LINE_STATUS; line++) put_text_row(line, "");
    } else {
        lf_show_pattern(pat, g_lf_dir, g_lf_mask);
        iw_lf_row_header0(row80, &g_lf_now, pat);
        lf_row(&r, row80, 0, 0, 0, 0u); lf_band(&r); put_row(0, &r);
        iw_lf_row_header1(row80, g_lf_doc, g_lf_free, g_lf_used, g_lf_files);
        lf_row(&r, row80, LF_DEL_HDR1, sizeof LF_DEL_HDR1, 0, 0u); lf_band(&r); put_row(1, &r);
        put_text_row(2, "");
    }
    for (i = 0; !compact && i < lf_list_rows(); i++) {
        uint32_t lr = g_lf_top + i;
        iw_lf_row_list(row80, g_lf_ent, g_lf_n, lr);
        lf_row(&r, row80, LF_DEL_LIST, sizeof LF_DEL_LIST, 0, 0u);
        if (g_lf_sel / 2u == lr) {
            /* the bar over the entry's lead blank + 38 cells (LF11_08) */
            uint32_t w0 = (g_lf_sel & 1u) ? IW_LF_SEL_RIGHT0 : IW_LF_SEL_LEFT0, c0 = SCR_COLS, c1 = 0;
            for (uint32_t c = w0; c < w0 + IW_LF_SEL_W; c++) {
                uint32_t k;
                for (k = 0; k < sizeof LF_DEL_LIST && LF_DEL_LIST[k] != c; k++) {}
                if (k < sizeof LF_DEL_LIST) continue;
                k = iw_lf_face_col(c, LF_DEL_LIST, sizeof LF_DEL_LIST);
                if (k < c0) c0 = k;
                if (k + 1u > c1) c1 = k + 1u;
            }
            if (c1 > SCR_COLS) c1 = SCR_COLS;
            if (c0 < c1) { r.blk_col = (uint8_t)c0; r.blk_len = (uint8_t)(c1 - c0); }
        }
        put_row((int)(IW_LF_LIST_ROW + i), &r);
    }
    if (g_mode >= M_LFDELETE && g_mode <= M_LFERROR) {
        const char *text = g_mode == M_LFNAME ? (g_lf_op == '3' ? IW_LF_NEW_NAME : IW_LF_COPY_TO) :
                           g_mode == M_LFERROR ? g_err : g_lf_question;
        uint32_t col;
        put_text_row(LINE_STATUS - 1, "");
        row_clear(&r);
        for (col = 0; text[col] && col < SCR_COLS; col++) r.t[col] = text[col];
        for (i = 0; i < col; i++) if (r.t[i] != ' ') r.a[i] = (uint8_t)IW_A_BOLD;
        if (g_mode == M_LFNAME) {
            for (i = 0; g_name[i] && col + i < SCR_COLS; i++) {
                r.t[col + i] = g_name[i]; r.a[col + i] = (uint8_t)IW_A_BOLD;
            }
            r.inv_col = (uint8_t)(g_fresh ? col : col + i < SCR_COLS ? col + i : SCR_COLS - 1u);
            r.inv_len = 1;
        } else if (g_mode != M_LFERROR) {
            uint32_t pre = slen(g_mode == M_LFDELETE ? IW_LF_DELETE : IW_LF_REPLACE);
            uint32_t pathlen = slen(g_mode == M_LFDELETE ? g_lf_src : g_lf_dst) + 3u;
            r.blk_col = (uint8_t)pre;
            r.blk_len = (uint8_t)(pathlen < SCR_COLS - pre ? pathlen : SCR_COLS - pre);
            for (i = 0; i < pathlen && pre + i < SCR_COLS; i++) r.a[pre + i] = 0;
            /* The default's N and alternative's Y are bright; 'o ( es)'
             * is ordinary intensity (mint 02/13/15, row 24). */
            pre += pathlen + 2u;
            if (pre < SCR_COLS) { r.inv_col = (uint8_t)pre; r.inv_len = 1; }
            if (pre + 1u < SCR_COLS) r.a[pre + 1u] = 0;
            if (pre + 3u < SCR_COLS) r.a[pre + 3u] = 0;
            for (i = pre + 5u; i < col; i++) r.a[i] = 0;
        }
        put_row(LINE_STATUS, &r);
        return;
    }
    if (g_mode == M_LISTSUB || g_mode == M_LISTRQ) {
        put_text_row(LINE_STATUS - 1, "");
        if (g_mode == M_LISTSUB) {
            lf_show_pattern(pat, g_lf_sub, IW_LF_ALL);
            lf_prompt_row(&r, g_fresh ? pat : g_name, g_fresh ? 0u : g_nlen);
            put_row(LINE_STATUS, &r);
        }
        else {
            char q[IW_LF_WP_COLS + 1];
            iw_lf_blank(q);
            for (i = 0; IW_LF_INTO_Q[i]; i++) q[i] = IW_LF_INTO_Q[i];
            lf_row(&r, q, 0, 0, IW_LF_INTO_Q_BRIGHT, 0u);
            put_row(LINE_STATUS, &r);
        }
        return;
    }
    if(g_lf_search){
        put_text_row(LINE_STATUS-1,"");row_clear(&r);put_at(&r,0,g_lf_prefix);
        put_at(&r,38,"(Name Search; Enter or arrows to Exit)");
        r.inv_col=(uint8_t)g_lf_prefix_n;r.inv_len=1;put_row(LINE_STATUS,&r);return;
    }
    if (compact) {
        put_text_row(LINE_STATUS, "6 Look; N Name Search");
        return;
    }
    for (int m = 1; m <= 2; m++) {
        char row[IW_LF_WP_COLS + 1];
        const char *t = m == 1 ? "1 Retrieve; 2 Delete; 3 Move/Rename;" : "6 Look; 8 Copy; N Name Search: 6";
        iw_lf_blank(row);
        for (i = 0; t[i]; i++) row[i] = t[i];
        lf_row(&r, row, 0, 0, m == 1 ? "B B         B B       B B" : "B B     B B     B B            B", 0u);
        put_row(LINE_STATUS - 2 + m, &r);
    }
}

/* ---- the exit guard ------------------------------------------------------------- */
enum { FROM_F7, FROM_MAC };
static void request_exit(int from)
{
    if (g_mode != M_EDIT) {
        if (from == FROM_MAC) (void)tbx_quit_reply(TBX_QUIT_CANCEL);
        return;                                /* one question at a time */
    }
    if (from == FROM_MAC && !g_ed.dirty) { (void)tbx_exit(0); return; }
    if (from == FROM_MAC) {
        g_quit_reply = 1;
        (void)tbx_quit_reply(TBX_QUIT_PENDING);
    }
    g_mode = M_SAVEQ;
}

static void clear_document(void)
{
    doc_reset();
    g_current[0] = 0;
    g_mode = M_EDIT;
}

/* ---- keys ----------------------------------------------------------------------------- */
static void name_key(char ch, uint8_t vk)
{
    if (vk == VK_ENTER || ch == '\r') {
        if (g_mode == M_SAVE_NAME) save_named(); else retrieve_named();
        return;
    }
    /* A space is KEPT (bead initech-10bx): the name is judged as typed, so
     * "BAD NAME.WP5" is refused with "ERROR: Invalid file name" (the
     * InitechWord Reference, Filenames: "a name with any other character
     * ... is refused") and is never quietly saved as BADNAME.WP5 (audit
     * docs/audits/2026-10-23-iword L015). */
    name_edit(ch, vk);
}

static void prompt_key(char ch, uint8_t vk)
{
    int font_rc = IW_OK;
    if (g_mode == M_ERROR) { g_mode = g_err_return; return; }
    if (vk == VK_F1 || vk == VK_ESC || ch == 0x1B) {   /* Cancel */
        g_exiting = 0;
        g_ed.ask = 0xFFFFFFFFu;                         /* a question is dropped */
        /* Ctrl-F4 1/2/3's highlight goes, the cursor stays at its end
         * (MINT31 13_page_cancel) */
        if (g_sel) { g_ed.blk = IW_NO_BLOCK; g_sel = 0; }
        g_mode = M_EDIT;
        return;
    }
    switch (g_mode) {
    case M_SAVE_NAME:
    case M_GET_NAME:
        name_key(ch, vk);
        break;
    case M_REPLACE:
        if (ch == 'y' || ch == 'Y') write_file();
        else g_mode = M_SAVE_NAME;              /* "prompted for a new filename" */
        break;
    case M_SAVEQ:
        if (ch == 'y' || ch == 'Y' || vk == VK_ENTER || ch == '\r') {
            g_exiting = 1;
            offer_name();
            g_mode = M_SAVE_NAME;
        } else if (ch == 'n' || ch == 'N') {
            g_mode = M_EXITQ;
        }
        break;
    case M_EXITQ:
        if (ch == 'y' || ch == 'Y') { (void)tbx_exit(0); return; }
        if (ch == 'n' || ch == 'N' || vk == VK_ENTER || ch == '\r') { g_exiting = 0; clear_document(); }
        break;
    case M_FONT:
        /* IW_FONT_MENU: 1 Size, 2 Appearance, 3 Normal. Base Font and Print
         * Color (MINT28 25 / 27: their own screens) are a later slice: the
         * key returns to the document, as Cancel does. */
        if (ch == '1') g_mode = M_SIZE;
        else if (ch == '2') g_mode = M_APPEAR;
        else if (ch == '3') { g_mode = M_EDIT; font_rc = edit(ED_NORMAL, 0); }
        break;
    case M_FONTBLK:
        /* Block on: "Attribute: 1 Size; 2 Appearance: 0" (MINT28 07) */
        g_mode = M_EDIT;
        if (ch == '1') g_mode = M_SIZE;
        else if (ch == '2') g_mode = M_APPEAR;
        break;
    case M_SIZE:
    case M_APPEAR: {
        /* every Size / Appearance attribute, its number from the real WP's
         * bytes (MINT28; include/iword/reveal_codes.h IW_SIZE_ATTRS /
         * IW_APPEAR_ATTRS); with Block on it is given to the block (p. 37) */
        static const uint8_t SZ[7] = IW_SIZE_ATTRS;
        static const uint8_t AP[9] = IW_APPEAR_ATTRS;
        int last = g_mode == M_SIZE ? 7 : 9;
        g_mode = M_EDIT;
        if (ch >= '1' && ch <= (char)('0' + last))
            font_rc = edit(ED_ATTR, last == 7 ? SZ[ch - '1'] : AP[ch - '1']);
        break;
    }
    case M_DELCODE:
        /* "Delete [code]? No (Yes)": y deletes the pair; any other key is No
         * and steps over the code (MINT11; the option not in parentheses is
         * the default, A Brief Lesson p. 21) */
        g_mode = M_EDIT;
        font_rc = edit(ED_ANSWER, (uint8_t)(ch == 'y' || ch == 'Y'));
        break;
    case M_DELBLOCK:
        /* "Delete Block? No (Yes)": y deletes it (MINT12 09/10); No keeps
         * Block on [authored: the shot shows y only] */
        g_mode = M_EDIT;
        if (ch == 'y' || ch == 'Y') font_rc = edit(ED_CUT, 0);
        break;
    case M_MOVE:
        /* 1 Block; Tabular Column and Rectangle are not in this slice */
        if (ch == '1') g_mode = M_MOVEBLK;
        break;
    case M_MOVENB:
        /* Block off: "Move: 1 Sentence; 2 Paragraph; 3 Page; 4 Retrieve: 0"
         * (MINT31 02): 1..3 highlight the text (iw_ed_select) and offer the
         * block's menu; 4 the Retrieve menu */
        g_mode = M_EDIT;
        if (ch >= '1' && ch <= '3') {
            if (iw_ed_select(&g_ed, ch - '0') == IW_OK) { g_sel = 1; g_mode = M_MOVEBLK; }
        } else if (ch == '4') {
            g_mode = M_RETMENU;
        }
        break;
    case M_RETMENU:
        /* "Retrieve: 1 Block; ..." (MINT29 14): 1 puts the last moved /
         * copied text at the cursor again, the cursor in front (MINT31 15);
         * Tabular Column and Rectangle are not in this slice */
        if (ch == '1') { g_mode = M_EDIT; if (g_clip_n) font_rc = edit(ED_RETRIEVE, 0); }
        break;
    case M_MOVEBLK:
        /* 1 Move, 2 Copy: the block goes to the buffer, then the Move prompt;
         * 3 Delete; 4 Append (to a file) is not in this slice */
        if (ch < '1' || ch > '3') break;
        g_mode = M_EDIT;
        if (ch == '1') { font_rc = edit(ED_CUT, 1); if (font_rc == IW_OK) g_mode = M_RETRIEVE; }
        else if (ch == '2') { font_rc = edit(ED_COPY, 0); if (font_rc == IW_OK) g_mode = M_RETRIEVE; }
        else if (ch == '3') font_rc = edit(ED_CUT, 0);
        else if (g_sel) g_ed.blk = IW_NO_BLOCK;   /* a selection does not stay */
        g_sel = 0;
        break;
    default:
        g_mode = M_EDIT;
        break;
    }
    if (font_rc == IW_E_FULL) error("ERROR: Document too large", M_EDIT);
}

/* A measurement typed in inches ("2", "1.3", "1.25", an optional '"') ->
 * WPU [authored: fractions like "1 1/2" (Reference
 * Manual p. 394) are not taken]. Hundredths of an inch, 12 WPU each. */
static int parse_inches(uint32_t *wpu)
{
    uint32_t i = 0, ip = 0, fr = 0, nf = 0, digits = 0;
    while (i < g_flen && g_field[i] >= '0' && g_field[i] <= '9') {
        /* An integer part above eight already exceeds the paper. */
        if (ip <= 8u) ip = ip * 10u + (uint32_t)(g_field[i] - '0');
        i++; digits++;
    }
    if (i < g_flen && g_field[i] == '.') {
        i++;
        while (i < g_flen && g_field[i] >= '0' && g_field[i] <= '9') {
            if (nf < 2u) { fr = fr * 10u + (uint32_t)(g_field[i] - '0'); nf++; }
            i++; digits++;
        }
    }
    if (i < g_flen && g_field[i] == '"') i++;
    if (i != g_flen || digits == 0u) return 0;
    if (nf == 1u) fr *= 10u;
    *wpu = (ip * 100u + fr) * 12u;
    return 1;
}

static void field_start(void)
{
    g_flen = 0;
    g_field[0] = 0;
    g_ftyped = 0;
}

/* Shift-F8: the Format screen, Format: Line, its prompt and fields. */
static void format_key(char ch, uint8_t vk)
{
    int rc = IW_OK;
    int cancel = vk == VK_F1 || vk == VK_ESC || ch == 0x1B;
    int enter = vk == VK_ENTER || ch == '\r';
    iw_where_t w;
    int dismiss_overlap = g_foverlap && g_mode == M_FMTLINE && cancel;
    g_foverlap = 0;
    if (dismiss_overlap) return;
    switch (g_mode) {
    case M_FORMAT:
        if (ch == '1') g_mode = M_FMTLINE;
        else if (cancel || enter || ch == '0' || vk == VK_F7) g_mode = M_EDIT;
        /* a key that is no choice closes the Format screen (phase 5 word
         * audit, real WP5.1 wp-MENU format-after-down: Down) */
        else if (!ch && vk) g_mode = M_EDIT;
        break;
    case M_FMTLINE:
        if (vk == VK_F7) g_mode = M_EDIT;                    /* Exit (F7) */
        else if (cancel || enter || ch == '0') g_mode = M_FORMAT;
        else if (ch == '3') g_mode = M_FMTJUST;
        else if (ch == '7') {
            iw_ed_where(&g_ed, &w);
            g_fleft = w.lm; g_fright = IW_WP5_PAPER_WPU - w.rm;
            g_fleft_set = 0;
            g_mode = M_FMTMARL; field_start();
        }
        else if (ch == '6') { g_mode = M_FMTSP; field_start(); }     /* MINT25 01_spacing_field */
        break;
    case M_FMTJUST:
        /* "1 Left; 2 Center; 3 Right; 4 Full" (MINT22 02_just_menu) */
        g_mode = M_FMTLINE;
        if (ch == '1') rc = edit(ED_JUST, IW_WP5_JUST_LEFT);
        else if (ch == '2') rc = edit(ED_JUST, IW_WP5_JUST_CENTER);
        else if (ch == '3') rc = edit(ED_JUST, IW_WP5_JUST_RIGHT);
        else if (ch == '4') rc = edit(ED_JUST, IW_WP5_JUST_FULL);
        break;
    case M_FMTSP:
        /* Line Spacing: a number, Enter (MINT25: "2", "1.5", "1"; MINT30
         * "1.33", "2.25"); the code goes in when one was typed */
        if (cancel) { g_mode = M_FMTLINE; break; }
        if (enter) {
            uint32_t v;
            g_mode = M_FMTLINE;
            if (parse_inches(&v) && v && v < 9u * 1200u) {
                g_fsp = iw_spacing_from_hundredths(v / 12u);
                rc = edit(ED_SPACING, 0);
            }
            break;
        }
        if (vk == VK_BSPC || ch == 8) { if (g_flen) g_field[--g_flen] = 0; break; }
        if (((ch >= '0' && ch <= '9') || ch == '.') && g_flen < 10u) {
            g_field[g_flen++] = ch;
            g_field[g_flen] = 0;
            g_ftyped = 1;
        }
        break;
    case M_FMTMARL:
    case M_FMTMARR:
        if (cancel) { g_mode = M_FMTLINE; break; }
        if (enter) {
            uint32_t v;
            int valid = parse_inches(&v);
            if (valid && v >= IW_WP5_PAPER_WPU) { g_foverlap = 1; break; }
            if (g_mode == M_FMTMARL) {
                if (valid) { g_fleft = v; g_fleft_set = 1; }
                g_mode = M_FMTMARR; field_start(); break;
            }
            /* WP5.1 phase 4: 0 and 0.00 are values. An unreadable or blank
             * field keeps its offered margin. Overlap leaves the
             * pending fields and the live document intact. */
            if (valid || g_fleft_set) {
                uint32_t old_right = g_fright;
                if (valid) g_fright = v;
                rc = edit(ED_MARGINS, 0);
                if (rc == IW_E_RANGE) {
                    g_fright = old_right;
                    /* Real WP5.1 fixmargin capture: return to the Line
                     * choices so 7 reopens a clean pair of fields. */
                    g_mode = M_FMTLINE;
                    field_start();
                    g_foverlap = 1;
                    break;
                }
            }
            g_mode = M_FMTLINE;
            break;
        }
        if (vk == VK_BSPC || ch == 8) { if (g_flen) g_field[--g_flen] = 0; break; }
        /* "WordPerfect allows ten input characters for margins" (p. 394) */
        if (((ch >= '0' && ch <= '9') || ch == '.' || ch == '"') && g_flen < 10u) {
            g_field[g_flen++] = ch;
            g_field[g_flen] = 0;
            g_ftyped = 1;
        }
        break;
    default:
        g_mode = M_EDIT;
        break;
    }
    if (rc == IW_E_FULL) error("ERROR: Document too large", M_EDIT);
    if (g_mode == M_EDIT) paint_all();
}

/* The top of page `page`, that line at the top of the screen as WP draws it
 * after PgDn, PgUp and Go To <n> (fixtures/iword-goto 03_pgdn .. 07_pgup,
 * 15_goto_3_enter, 16_goto_9, 29_goto_4_soft: the page's first line on the
 * screen's first row, even with room left below the document's end). */
static uint32_t page_jump(uint32_t page)
{
    uint32_t line = 0, got = iw_ed_page_top(&g_ed, page, &line);
    g_top = line;
    g_skip = 0;
    return got;
}

/* PgUp / PgDn: "First Line on the Previous / Next Page" (Reference Manual,
 * Cursor Movement p. 104; fixtures/iword-goto 03..05 and 07: Ln 1" Pos 1",
 * 10_pgdn_col: the column not kept, 12_pgup_mid: from the middle of page 2
 * to page 1). PgDn on the last page goes to the end of the document
 * (06_pgdn_last: Ln 1.17" Pos 2.1", after "Four again."); PgUp on page 1 to
 * its top [inferred: 08_pgup_first starts there]. Alone only: with Shift,
 * Alt or Ctrl they do nothing (WP's Ctrl-PgDn deletes to the end of the
 * page, a feature InitechWord does not carry out). */
static void page_key(uint8_t vk)
{
    iw_where_t w;
    iw_ed_where(&g_ed, &w);
    if (vk == VK_PGUP) { (void)page_jump(w.page > 1u ? w.page - 1u : 1u); return; }
    if (page_jump(w.page + 1u) <= w.page) iw_ed_doc_end(&g_ed);
}

/* The cursor keys (the editing screen, Block, the Move prompt). HOME IS A
 * PREFIX KEY (slice 3; Reference Manual, Cursor Movement p. 103-104; the
 * real WP.EXE in mint/wpMINT27.steps): the arrow after one, two or three
 * Homes says where to go. `homes` = the Homes pressed just before. */
static int cursor_key(uint8_t vk, uint32_t homes)
{
    uint32_t rows = doc_rows(), first, last;
    iw_where_t w;
    if (vk == VK_HOME) { g_home = (uint8_t)(homes < 3u ? homes + 1u : 3u); return 1; }
    if (vk == VK_PGUP || vk == VK_PGDN) {
        if (g_kmods & (int32_t)(FLAIR_EVT_MOD_SHIFT_KEY | FLAIR_EVT_MOD_CONTROL_KEY | FLAIR_EVT_MOD_OPTION_KEY)) return 0;
        g_prev = g_ed.cur;                    /* p. 224: Go To twice comes back */
        page_key(vk);
        return 1;
    }
    if (homes) g_prev = g_ed.cur;             /* p. 224 "Home, arrow keys" */
    if (homes && (vk == VK_UP || vk == VK_DOWN)) {
        if (homes >= 2u) {
            /* Home, Home, Up: the top after the formatting codes; Home x3,
             * Up before them (MINT27 10 / 12); Home, Home, Down: the end */
            if (vk == VK_UP) iw_ed_doc_top(&g_ed, homes >= 3u);
            else iw_ed_doc_end(&g_ed);
            return 1;
        }
        /* Home, Up / Home, Down: the top / bottom line on the screen, the
         * column kept (MINT27 15 / 16); already there, one screen further
         * [inferred, W-18] */
        iw_ed_where(&g_ed, &w);
        screen_lines(rows, &first, &last);
        if (vk == VK_UP) iw_ed_to_line(&g_ed, w.line != first ? first : (first > rows - 1u ? first - (rows - 1u) : 0u));
        else iw_ed_to_line(&g_ed, w.line != last ? last : last + (rows - 1u));
        return 1;
    }
    if (homes && vk == VK_LEFT) {
        /* Home, Left and Home, Home, Left: past the codes in front of the
         * line's first character; Home x3, Left before them (MINT27 03 / 06
         * / 08) */
        if (homes >= 3u) iw_ed_line_start(&g_ed); else iw_ed_line_home(&g_ed);
        return 1;
    }
    if (!homes && (vk == VK_RIGHT || vk == VK_LEFT) &&
        (g_kmods & (FLAIR_EVT_MOD_SHIFT_KEY | FLAIR_EVT_MOD_OPTION_KEY | FLAIR_EVT_MOD_CONTROL_KEY))
            == FLAIR_EVT_MOD_CONTROL_KEY) {
        if (vk == VK_RIGHT) iw_ed_word_right(&g_ed);
        else iw_ed_word_left(&g_ed);
        return 1;
    }
    switch (vk) {
    case VK_UP:    iw_ed_up(&g_ed); return 1;
    case VK_DOWN:  iw_ed_down(&g_ed); return 1;
    case VK_LEFT:  iw_ed_left(&g_ed); return 1;
    case VK_RIGHT: if (homes) iw_ed_line_end(&g_ed); else iw_ed_right(&g_ed); return 1;   /* Home, Right: MINT27 04 */
    case VK_END:   iw_ed_line_end(&g_ed); return 1;     /* End = Home, Home, Right */
    default:       return 0;
    }
}

static void toggle_reveal(void)
{
    g_reveal = (uint8_t)!g_reveal;
    g_ed.reveal = g_reveal;
    paint_all();
}

/* Block on: the cursor keys stretch it; Alt-F4 / F1 / Esc turn it off;
 * Ctrl-F4 the Move menu; Delete / Backspace "Delete Block?"; Alt-F3. */
static void block_key(char ch, uint8_t vk, int32_t mods)
{
    int ctrl = (mods & (int32_t)FLAIR_EVT_MOD_CONTROL_KEY) != 0;
    int alt  = (mods & (int32_t)FLAIR_EVT_MOD_OPTION_KEY) != 0;
    int shift = (mods & (int32_t)FLAIR_EVT_MOD_SHIFT_KEY) != 0;
    int rc = IW_OK;
    if (ch == 0 && cursor_key(vk, g_hin)) return;
    if (vk == VK_F4 && alt) { iw_ed_block(&g_ed); return; }
    if (vk == VK_F4 && ctrl) { g_mode = M_MOVE; return; }
    /* an attribute given to the block (slice 3; p. 37; MINT28): F6, F8,
     * Ctrl-F8 "Attribute: 1 Size; 2 Appearance: 0" */
    if (vk == VK_F6 && !ctrl && !alt && !shift) rc = edit(ED_ATTR, IW_WP5_ATTR_BOLD);
    else if (vk == VK_F8 && !ctrl && !alt && !shift) rc = edit(ED_ATTR, IW_WP5_ATTR_UNDERLINE);
    else if (vk == VK_F8 && ctrl && !alt && !shift) { g_mode = M_FONTBLK; return; }
    if (rc == IW_E_FULL) error("ERROR: Document too large", M_EDIT);
    if (vk == VK_F6 || vk == VK_F8) return;
    if (vk == VK_F3 && alt) { toggle_reveal(); return; }
    if (vk == VK_DEL || vk == VK_BSPC || ch == 8) { g_mode = M_DELBLOCK; return; }
    if ((vk == VK_F1 && !ctrl && !alt && !shift) || vk == VK_ESC || ch == 0x1B) { iw_ed_block(&g_ed); return; }
}

/* "Move cursor; press Enter to retrieve.": the cursor keys, Enter; F1 /
 * Esc leave the text unretrieved [authored]. */
static void retrieve_key(char ch, uint8_t vk, int32_t mods)
{
    int alt = (mods & (int32_t)FLAIR_EVT_MOD_OPTION_KEY) != 0;
    int rc;
    if (ch == 0 && cursor_key(vk, g_hin)) return;
    if (vk == VK_F3 && alt) { toggle_reveal(); return; }
    if (vk == VK_ENTER || ch == '\r') {
        g_mode = M_EDIT;
        rc = edit(ED_RETRIEVE, 0);
        if (rc == IW_E_FULL) error("ERROR: Document too large", M_EDIT);
        return;
    }
    if (vk == VK_F1 || vk == VK_ESC || ch == 0x1B) g_mode = M_EDIT;
}

/* All 48 slots enter here; the table controls dispatch, including aliases.
 * Ref: include/iword/fkeys.json's local Reference citations. No modified F7
 * accidentally falls through to Exit, nor Ctrl/Alt-F10 to Save. */
static int function_key(uint8_t vk, int32_t mods)
{
    uint32_t k, m = 0, count = 0;
    int rc = IW_OK;
    if (vk >= VK_F1 && vk <= VK_F10) k = vk - VK_F1;
    else if (vk == 0x57 || vk == 0x58) k = vk - 0x57u + 10u;
    else return 0;
    if (mods & FLAIR_EVT_MOD_SHIFT_KEY) { m = 1; count++; }
    if (mods & FLAIR_EVT_MOD_OPTION_KEY) { m = 2; count++; }
    if (mods & FLAIR_EVT_MOD_CONTROL_KEY) { m = 3; count++; }
    if (count > 1) return 1;   /* outside the four rows of the WP template */
    switch (IW_COMMAND_KEYS[m][k]) {
    case IW_FK_setup: g_mode = M_SETUP; break;
    case IW_FK_undelete:
        g_undo_sel = 0; g_undo_join = 0; g_mode = M_UNDO; break;
    case IW_FK_replace:
        g_search_back = 0; g_confirm = 0; g_mode = M_RCONF; break;
    case IW_FK_search_forward: case IW_FK_search_backward:
        g_search_back = IW_COMMAND_KEYS[m][k] == IW_FK_search_backward;
        g_query_cur = g_query_n; g_query_fresh = 1; g_mode = M_SEARCH; break;
    case IW_FK_indent:    rc = edit(ED_INDENT, 0); break;
    case IW_FK_bold:      rc = edit(ED_ATTR, IW_WP5_ATTR_BOLD); break;
    case IW_FK_underline: rc = edit(ED_ATTR, IW_WP5_ATTR_UNDERLINE); break;
    case IW_FK_exit:      request_exit(FROM_F7); break;
    case IW_FK_save:      g_exiting = 0; offer_name(); g_mode = M_SAVE_NAME; break;
    case IW_FK_retrieve:  g_exiting = 0; g_nlen = 0; g_name[0] = 0; g_fresh = 0; g_mode = M_GET_NAME; break;
    case IW_FK_reveal:    toggle_reveal(); break;
    case IW_FK_block:     iw_ed_block(&g_ed); break;
    case IW_FK_format:    g_mode = M_FORMAT; break;
    case IW_FK_move:      g_mode = M_MOVENB; break;
    case IW_FK_font:      g_mode = M_FONT; break;
    case IW_FK_list:
        g_name[0] = 0; g_nlen = 0; g_fresh = 1;
        g_mode = M_LISTDIR;
        break;                                       /* List Files (F5), mint 005 */
    case IW_FK_unmapped:
        /* Reference p. 966 note 4: no command is mapped to these keys.
         * Keep the editing screen/status, rather than inventing a blank
         * disabled command. */
        break;
    default:             break;
    }
    if (rc == IW_E_FULL) error("ERROR: Document too large", M_EDIT);
    return 1;
}

/* "Go to " (Ctrl-Home; Reference Manual, Go To p. 223-224 "Go To
 * Keystrokes"; the real WP.EXE in fixtures/iword-goto/goto.steps): the
 * status line is the prompt alone (13_goto_prompt), the digits typed show
 * after it (14_goto_3, 22_goto_12) and Backspace takes one back (20_goto_bs);
 * Enter goes to the top of that page -- page 0 is page 1, a page past the
 * end is the last page (15, 16, 17, 23, 29_goto_4_soft) -- and with no
 * digits leaves the cursor where it is (21_goto_bs_enter); F1 and Esc cancel
 * (18_goto_2_esc, 19_goto_2_f1). As the FIRST key: Up / Down the top / the
 * last line of the cursor's page (25_goto_up, 26_goto_down), Ctrl-Home again
 * the place before the last jump (p. 224 "Previous Position";
 * 28_goto_twice), any other character just past its next occurrence
 * (27_goto_char; "Not Found": the cursor stays). Nothing typed here ever
 * goes into the document. [Not performed: Go To, Enter -- the next [HRt] --
 * Go To, Alt-F4 and the columns; a letter after digits, which WP echoes
 * (30_goto_2x), is ignored.] */
static void goto_key(char ch, uint8_t vk, int32_t mods)
{
    int first = g_goto_n == 0u;
    uint32_t was = g_ed.cur, page = 0, i;
    if (vk == VK_F1 || vk == VK_ESC || ch == 0x1B) { g_mode = M_EDIT; return; }
    if (vk == VK_ENTER || ch == '\r') {
        g_mode = M_EDIT;
        if (first) return;
        for (i = 0; i < g_goto_n; i++) page = page * 10u + (uint32_t)(g_goto[i] - '0');
        (void)page_jump(page);
        g_prev = was;
        return;
    }
    if (vk == VK_BSPC || ch == 8) { if (g_goto_n) g_goto[--g_goto_n] = 0; return; }
    if (ch >= '0' && ch <= '9') {
        if (g_goto_n < GOTO_DIGITS) { g_goto[g_goto_n++] = ch; g_goto[g_goto_n] = 0; }
        return;
    }
    if (!first) { if (ch || vk) g_mode = M_EDIT; return; }
    if (ch == 0 && (vk == VK_UP || vk == VK_DOWN)) {
        if (vk == VK_UP) { iw_where_t w; iw_ed_where(&g_ed, &w); (void)iw_ed_page_top(&g_ed, w.page, 0); }
        else (void)iw_ed_page_bottom(&g_ed);
        g_prev = was;
        g_mode = M_EDIT;
        return;
    }
    if (ch == 0 && vk == VK_HOME && (mods & (int32_t)FLAIR_EVT_MOD_CONTROL_KEY)) {
        g_mode = M_EDIT;
        if (g_prev != NO_PREV && g_prev <= g_ed.doc.len && iw_is_boundary(&g_ed.doc, g_prev)) {
            g_ed.cur = g_prev;
            g_ed.goal = 0xFFFFFFFFu;
            g_prev = was;
        }
        return;
    }
    if (ch >= ' ' && ch <= '~') {
        g_mode = M_EDIT;
        if (iw_ed_goto_char(&g_ed, (uint8_t)ch) == IW_OK) g_prev = was;
        return;
    }
    /* Any other key is no answer: it closes Go to and is taken by the
     * closing (phase 5 word audit, real WP5.1 wp-GOTO after-f7-1). */
    if (ch || vk) g_mode = M_EDIT;
}

static void edit_key(char ch, uint8_t vk, int32_t mods)
{
    int ctrl  = (mods & (int32_t)FLAIR_EVT_MOD_CONTROL_KEY) != 0;
    int rc = IW_OK;
    if (g_ed.blk != IW_NO_BLOCK) {
        /* p. 966 note 3: the aliases work in Block as well. */
        int chord = mods & (FLAIR_EVT_MOD_SHIFT_KEY | FLAIR_EVT_MOD_CONTROL_KEY | FLAIR_EVT_MOD_OPTION_KEY);
        if (vk == 0x57 && !chord) { vk = VK_F3; mods |= FLAIR_EVT_MOD_OPTION_KEY; }
        if (vk == 0x58 && !chord) { vk = VK_F4; mods |= FLAIR_EVT_MOD_OPTION_KEY; }
        block_key(ch, vk, mods); return;
    }
    if (!ch && function_key(vk, mods)) return;
    if (!ch && vk == VK_HOME && ctrl) {   /* Go To (Ctrl-Home), p. 223 */
        g_goto_n = 0; g_goto[0] = 0;
        g_mode = M_GOTO;
        return;
    }
    if (ch == '\t' || vk == VK_TAB) {   /* Tab: [Tab] (MINT09) */
        rc = edit(ED_TAB, 0);
    } else if (ch == 0) {                /* function and cursor keys */
        switch (vk) {
        case VK_DEL:
            rc = ctrl && !g_hin && !(mods & (FLAIR_EVT_MOD_OPTION_KEY | FLAIR_EVT_MOD_SHIFT_KEY))
                 ? delete_word() : edit(ED_DELETE, 0);
            break;
        default:       (void)cursor_key(vk, g_hin); break;
        }
    } else if (ch == '\r' || ch == '\n' || vk == VK_ENTER) {
        rc = edit(ctrl ? ED_HPAGE : ED_ENTER, 0);      /* Ctrl-Enter: hard page */
    } else if (ch == 8 || vk == VK_BSPC) {
        rc = edit(ED_BACKSPACE, 0);
    } else if (ch >= ' ' && ch <= '~') {
        rc = edit(ED_TYPE, (uint8_t)ch);
    }
    if (rc == IW_E_ASK) g_mode = M_DELCODE;             /* "Delete [code]?" */
    if (rc == IW_E_FULL) error("ERROR: Document too large", M_EDIT);
}

/* A borrowed read-only view over the query. Never uses the document's add
 * buffer, pairing, fixup, dirty flag or reflow. Reference pp. 572-573. */
static void query_view(iw_doc_t *q, iw_piece_t *pc)
{
    iw_doc_init(q, 0, 0, pc, 1, QUERY_CAP);
    iw_doc_load(q, g_query, g_query_n);
}

static uint32_t query_label(char *out, uint32_t cap)
{
    iw_doc_t q; iw_piece_t pc;
    /* Native 76-column adaptation of the Reference's editable Search field
     * (p. 572): scroll the query to keep the insertion cell in view. Labels
     * and cursor use complete units; no code's bytes become text. */
    static char text[QUERY_CAP * 16];
    uint32_t p = 0, n = 0, cur = 0, left;
    query_view(&q, &pc);
    while (p < q.len && n + 48 < sizeof text) {
        if (p == g_query_cur) cur = n;
        if (iw_unit_kind(&q, p) == IW_U_TEXT) text[n++] = (char)iw_doc_byte(&q, p);
        else {
            char lab[48];
            (void)iw_code_label(&q, p, lab, sizeof lab);
            for (uint32_t i = 0; lab[i]; i++) text[n++] = lab[i];
        }
        p = iw_unit_next(&q, p);
    }
    if (g_query_cur == q.len) cur = n;
    left = cur >= cap - 1 ? cur - (cap - 2) : 0;
    for (uint32_t i = left; i < n && i - left + 1 < cap; i++) out[i-left] = text[i];
    return cur - left;
}

static void query_insert(const uint8_t *s, uint32_t n)
{
    if (g_query_fresh) { g_query_n = g_query_cur = 0; g_query_fresh = 0; }
    if (g_query_n + n > QUERY_CAP) return;
    for (uint32_t i = g_query_n; i > g_query_cur; i--) g_query[i + n - 1] = g_query[i - 1];
    for (uint32_t i = 0; i < n; i++) g_query[g_query_cur + i] = s[i];
    g_query_cur += n; g_query_n += n;
}

/* One complete span. The old P2 model remains the sole byte-format writer:
 * reflow and fixup recompute position-bearing codes (MINT09..32).
 * Reference p. 552 and the WP5.1 phase 4 Replace capture: with lowercase
 * query and replacement, a capital initial in the match gives Cat for
 * both Dog and DOG. */
static int replace_match(void)
{
    uint8_t r[QUERY_CAP];
    int lower = 1;
    for (uint32_t i = 0; i < g_find_n; i++)
        if (g_find[i] >= 'A' && g_find[i] <= 'Z') lower = 0;
    for (uint32_t i = 0; i < g_replacement_n; i++) {
        r[i] = g_replacement[i];
        if (r[i] >= 'A' && r[i] <= 'Z') lower = 0;
    }
    /* WP5.1 Reference p. 552 and replace-review: capitalization belongs
     * to the first character. A leading digit ends the test. */
    int initial = iw_doc_byte(&g_ed.doc, g_rs);
    if (lower && initial >= 'A' && initial <= 'Z' &&
        g_replacement_n && r[0] >= 'a' && r[0] <= 'z')
        r[0] -= 'a' - 'A';
    ensure_room();
    /* Refuse BEFORE the delete if an insert cannot fit. The small fixed
     * query cap and P2's room reserve also leave room for code fixup. */
    if (g_ed.doc.len - (g_re-g_rs) + g_replacement_n > g_ed.doc.max_len ||
        g_ed.doc.add_cap - g_ed.doc.add_len < g_replacement_n ||
        g_ed.doc.pc_cap - g_ed.doc.npc < 4u) return IW_E_FULL;
    (void)iw_doc_delete(&g_ed.doc, g_rs, g_re-g_rs);
    if (g_replacement_n && iw_doc_insert(&g_ed.doc, g_rs, r, g_replacement_n) != IW_OK) return IW_E_FULL;
    g_ed.cur = g_search_back ? g_rs : g_rs + g_replacement_n;
    /* Keep the next search boundary separate from the editing caret.
     * Fixup adjusts both positions when it adds or removes bookkeeping. */
    g_ed.blk = g_rs + iw_unit_len(r, g_replacement_n, 0);
    g_ed.dirty = 1; g_ed.goal = 0xFFFFFFFFu;
    (void)iw_reflow_all(&g_ed.doc, g_ed.width);
    int rc = iw_ed_fixup(&g_ed);
    g_replace_landing = g_ed.blk;
    g_ed.blk = IW_NO_BLOCK;
    return rc;
}

static void replace_next(void)
{
    iw_doc_t q; iw_piece_t pc;
    uint32_t from = g_ed.cur;
    /* Real WP5.1 backward Replace initially excludes a match that ends
     * at the caret. Once underway, adjacent earlier matches still count. */
    if (g_search_back && !g_replace_seen && from) from = iw_unit_prev(&g_ed.doc, from);
    iw_doc_init(&q, 0, 0, &pc, 1, QUERY_CAP); iw_doc_load(&q, g_find, g_find_n);
    g_ed.blk = IW_NO_BLOCK;
    while (iw_search(&g_ed.doc, &q, from, g_search_back, &g_rs, &g_re) == IW_OK) {
        g_replace_seen = 1;
        if (g_confirm) { g_ed.blk = g_rs; g_ed.cur = g_re; g_mode = M_RASK; return; }
        if (replace_match() != IW_OK) { error("ERROR: Document too large", M_EDIT); return; }
        from = g_ed.cur;
    }
    /* WP5.1 confirmed/f10 and nomatch/f10: neither completing the
     * last question nor a no-match notice owns the next edit command. */
    g_mode = M_EDIT;
    if (g_replace_landing != IW_NO_BLOCK) g_ed.cur = g_replace_landing;
    if (!g_replace_seen) g_status_notice = "* Not found *";
}

static void search_key(char ch, uint8_t vk, int32_t mods)
{
    iw_doc_t q; iw_piece_t pc;
    uint32_t p, n, s, e;
    int plain = !(mods & (FLAIR_EVT_MOD_SHIFT_KEY | FLAIR_EVT_MOD_OPTION_KEY | FLAIR_EVT_MOD_CONTROL_KEY));
    query_view(&q, &pc);
    if (vk == VK_F1) {
        g_mode = M_EDIT; return;
    }
    if (vk == VK_F2 || vk == VK_ESC || ch == 0x1B) {
        if (g_mode == M_RSEARCH) {
            if (!g_query_n) { g_mode = M_EDIT; return; }
            g_find_n = g_query_n;
            for (uint32_t i = 0; i < g_find_n; i++) g_find[i] = g_query[i];
            g_query_n = g_query_cur = 0; g_query_fresh = 0; g_mode = M_RTEXT; return;
        }
        if (g_mode == M_RTEXT) {
            g_replacement_n = g_query_n;
            for (uint32_t i = 0; i < g_replacement_n; i++) g_replacement[i] = g_query[i];
            /* Retain the search string for F2/F2, never the replacement. */
            g_query_n = g_find_n; g_query_cur = g_query_n;
            for (uint32_t i = 0; i < g_find_n; i++) g_query[i] = g_find[i];
            g_replace_landing = IW_NO_BLOCK;
            g_replace_seen = 0;
            replace_next(); return;
        }
        if (iw_search(&g_ed.doc, &q, g_ed.cur, g_search_back, &s, &e) == IW_OK) {
            g_ed.cur = g_search_back ? s : e; g_ed.goal = 0xFFFFFFFFu; g_mode = M_EDIT;
        } else {
            error("* Not found *", M_EDIT);
        }
        return;
    }
    if ((vk == VK_UP || vk == VK_DOWN) && g_mode != M_RTEXT) { g_search_back = vk == VK_UP; return; }
    if (vk == VK_LEFT || vk == VK_RIGHT) {
        g_query_fresh = 0;
        if (vk == VK_LEFT && g_query_cur) g_query_cur = iw_unit_prev(&q, g_query_cur);
        if (vk == VK_RIGHT && g_query_cur < q.len) g_query_cur = iw_unit_next(&q, g_query_cur);
        return;
    }
    if (vk == VK_BSPC || ch == 8 || vk == VK_DEL) {
        g_query_fresh = 0;
        p = g_query_cur;
        if (vk != VK_DEL) { if (!p) return; p = iw_unit_prev(&q, p); }
        if (p == q.len) return;
        n = iw_unit_next(&q, p) - p;
        for (uint32_t i = p; i + n < g_query_n; i++) g_query[i] = g_query[i + n];
        g_query_n -= n; g_query_cur = p; return;
    }
    /* Reference p. 553 allows Tab, Indent and Hard Page in replacement.
     * Their position-bearing payloads are the existing MINT09/P2 codes;
     * replace_match's fixup fills the coordinates at the destination. */
    if (vk == VK_TAB || ch == '\t') {
        static const uint8_t tab[9] = {0xC1,2,0,0,0,0,0,0,0xC1};
        query_insert(tab, sizeof tab); return;
    }
    if (vk == VK_F4 && plain) {
        static const uint8_t indent[11] = {0xC2,0,0x58,2,0,0,0,0,0,0,0xC2};
        query_insert(indent, sizeof indent); return;
    }
    if (vk == VK_ENTER && (mods & FLAIR_EVT_MOD_CONTROL_KEY)) {
        uint8_t pg = IW_WP5_HPG; query_insert(&pg, 1); return;
    }
    /* Appearance in replacement text needs WP's Alt-R macro (p. 553),
     * which P3 does not claim. Codes ARE searchable/deletable as tokens. */
    if (plain && (vk == VK_F6 || vk == VK_F8) && g_mode != M_RTEXT) {
        uint8_t attr = vk == VK_F6 ? IW_WP5_ATTR_BOLD : IW_WP5_ATTR_UNDERLINE;
        uint8_t code[3];
        uint32_t state = g_query_fresh ? 0 : iw_attr_state(&q, g_query_cur);
        code[0] = code[2] = (state & (1u << attr)) ? 0xC4 : 0xC3; code[1] = attr;
        query_insert(code, 3); return;
    }
    /* WP5.1 Reference p. 573 and ctrlapply: Ctrl-M is a soft return in
     * both fields. FLAIR delivers a printable M and a Control modifier. */
    int m_key = ch == 'm' || ch == 'M';
    if ((mods & FLAIR_EVT_MOD_CONTROL_KEY) && (m_key || ch == '\r')) {
        uint8_t c = IW_WP5_SRT; query_insert(&c, 1);
    } else if (ch >= ' ' && ch <= '~') { uint8_t c = (uint8_t)ch; query_insert(&c, 1); }
    else if (vk == VK_ENTER) { uint8_t c = IW_WP5_HRT; query_insert(&c, 1); }
}

static void replace_key(char ch, uint8_t vk)
{
    if (vk == VK_F1) { g_ed.blk = IW_NO_BLOCK; g_mode = M_EDIT; return; }
    if (g_mode == M_RCONF) {
        if (ch != 'y' && ch != 'Y' && ch != 'n' && ch != 'N' && vk != VK_ENTER) return;
        g_confirm = ch == 'y' || ch == 'Y';
        g_query_n = g_query_cur = 0; g_query_fresh = 0; g_mode = M_RSEARCH; return;
    }
    /* Real WP5.1 wp-CONF: "Confirm? No (Yes)" defaults to No, so only Y
     * replaces; Enter, N and any other key skip the match. */
    if (ch || vk) {
        int yes = ch == 'y' || ch == 'Y';
        g_ed.blk = IW_NO_BLOCK;
        if (yes) {
            if (replace_match() != IW_OK) { error("ERROR: Document too large", M_EDIT); return; }
        } else g_ed.cur = g_search_back ? g_rs : g_re;
        replace_next();
    }
}

static void undo_key(char ch, uint8_t vk)
{
    int restore = ch == '1';
    if (vk == VK_F1 || vk == VK_ESC) {
        g_mode = M_EDIT; return;
    }
    if (restore) {
        g_mode = M_EDIT;
        if (g_undo_count) {
            ensure_room();
            int rc = iw_ed_retrieve(&g_ed, g_undo[g_undo_sel], g_undo_n[g_undo_sel]);
            if (rc == IW_OK) rc = iw_ed_fixup(&g_ed);
            if (rc != IW_OK) error("ERROR: Document too large", M_EDIT);
        }
    } else if ((ch == '2' || vk == VK_UP) && g_undo_sel+1 < g_undo_count) g_undo_sel++;
    else if (vk == VK_DOWN && g_undo_sel) g_undo_sel--;
}

/* Omitted template slots are unmapped in every input mode, while retained
 * keys (notably contextual F1/F7) still belong to the active prompt. */
static int omitted_function(uint8_t vk,int32_t mods)
{
    unsigned k,m=0,count=0;
    if(vk>=VK_F1&&vk<=VK_F10)k=vk-VK_F1;
    else if(vk==0x57||vk==0x58)k=vk-0x57u+10u;
    else return 0;
    if(mods&FLAIR_EVT_MOD_SHIFT_KEY){m=1;count++;}
    if(mods&FLAIR_EVT_MOD_OPTION_KEY){m=2;count++;}
    if(mods&FLAIR_EVT_MOD_CONTROL_KEY){m=3;count++;}
    return count>1||IW_COMMAND_KEYS[m][k]==IW_FK_unmapped;
}
static void key(int32_t message, int32_t mods)
{
    char ch = (char)(message & 0xFF);
    uint8_t vk = (uint8_t)((message >> 8) & 0xFF);
    if(!ch&&omitted_function(vk,mods))return;
    uint32_t cur_before = g_ed.cur;
    int mode_before = g_mode;
    g_caps = (mods & (int32_t)FLAIR_EVT_MOD_ALPHA_LOCK) != 0;
    g_ed.reveal = g_reveal;                       /* a new document resets it */
    g_kmods = mods;
    g_scrolled = 0;
    g_status_notice = 0;
    g_hin = g_home;                               /* Home is a prefix: it waits */
    g_home = 0;                                   /* for the next key (slice 3) */
    if (vk == VK_LEFT || vk == VK_RIGHT || vk == VK_UP || vk == VK_DOWN || vk == VK_HOME || vk == VK_END)
        g_undo_join = 0;
    if (g_mode == M_GRAY) g_mode = M_EDIT;
    if (g_mode == M_EDIT) edit_key(ch, vk, mods);
    else if (g_mode == M_SEARCH || g_mode == M_RSEARCH || g_mode == M_RTEXT) search_key(ch, vk, mods);
    else if (g_mode == M_RCONF || g_mode == M_RASK) replace_key(ch, vk);
    else if (g_mode == M_UNDO) undo_key(ch, vk);
    else if (setup_mode()) setup_key(ch, vk);
    else if (format_mode()) format_key(ch, vk);
    else if (g_mode == M_RETRIEVE) retrieve_key(ch, vk, mods);
    else if (g_mode == M_GOTO) goto_key(ch, vk, mods);
    else if (lf_mode()) lf_key(ch, vk);
    else prompt_key(ch, vk);
    /* Reference p. 697: ANY cursor motion ends a deletion group, including
     * Search. The motion caused by the deletion itself remains in its group. */
    if (g_ed.cur != cur_before &&
        !((mode_before == M_EDIT || mode_before == M_GRAY) && (vk == VK_DEL || vk == VK_BSPC || ch == 8)) &&
        !((mode_before == M_DELCODE || mode_before == M_DELBLOCK) && (ch == 'y' || ch == 'Y')) &&
        !(mode_before == M_MOVEBLK && ch == '3')) g_undo_join = 0;
    paint();
}

/* ---- the application ---------------------------------------------------------------- */
int tbx_app_main(void)
{
    if (tbx_register() != TBX_OK) return 1;
    int32_t drive = tbx_file_drive();
    if (drive < 0 || drive >= 26) { (void)tbx_exit(1); return 1; }
    g_session_drive = (char)('A' + drive);
    doc_reset();
    settings_load();
    (void)tbx_set_mbar(&mbar);
    g_win = tbx_new_window(WIN_L, WIN_T, WIN_R, WIN_B, (int32_t)TBX_GOAWAY_ASK);
    if (g_win <= 0) {
        (void)tbx_exit(1);
        return 1;
    }
    (void)tbx_set_wtitle(g_win, "InitechWord");
    return 0;
}

void tbx_app_event(const tbx_event_t *ev)
{
    switch (ev->what) {
    case updateEvt:
        update_view();
        paint_all();
        break;
    case mouseDown:
        g_status_notice = 0;
        click_document(ev);
        paint();
        break;
    case keyDown:
    case autoKey:
        key(ev->message, ev->modifiers);
        break;
    case TBX_EVT_MENU:
        g_status_notice = 0;
        if (ev->message == TBX_MENU_WORD(MENU_FILE, ITEM_EXIT)) {
            request_exit(FROM_MAC);
            paint();
        } else if (g_mode == M_EDIT) {
            if (ev->message == TBX_MENU_WORD(MENU_FILE, ITEM_SAVE) && g_ed.blk == IW_NO_BLOCK) { offer_name(); g_exiting = 0; g_mode = M_SAVE_NAME; }
            else if (ev->message == TBX_MENU_WORD(MENU_FILE, ITEM_RETRIEVE)) { g_nlen = 0; g_name[0] = 0; g_mode = M_GET_NAME; }
            paint();
        }
        break;
    case TBX_EVT_GOAWAY:
        g_status_notice = 0;
        request_exit(FROM_MAC);
        paint();
        break;
    default:
        break;
    }
    if (g_quit_reply && (g_mode == M_EDIT || g_mode == M_ERROR)) {
        g_quit_reply = 0;
        (void)tbx_quit_reply(TBX_QUIT_CANCEL);
    }
}
