/*
 * apps/initech123/app/face_a.c -- 123.EXE, Initech 123's Face A: the classic Lotus
 * 1-2-3 Release 2.2 worksheet screen, drawn natively in a FLAIR window by a
 * disk-launched application (THE ARTIFACT).
 *
 * beads: initech-9u8w (I123 P1, Face A skeleton), initech-w96l (P1b: it ships
 *        as an InitechMZ .EXE on the data disk, launched from the Finder
 *        through the INT 81h Toolbox Gate -- never compiled into the kernel,
 *        epic initech-68iw).
 * Plan: docs/plans/INITECH-123-plan.md Sec 3.3 Face A (one native FlairApp
 *       window, the R2.2 chrome rendered NATIVELY in fixed character cells;
 *       ADR-0013 Sec 4: a native tenant, never a text console).
 *
 * THE SCREEN, laid out from the real 1-2-3 (../lotus123-decomp/goldens/
 * minted/MINT0x.shots/02_entered.png -- an 80 x 25 cell screen):
 *   line 0   control panel 1: "<addr>: <content>" at the left, the MODE
 *            INDICATOR ("READY") in reverse video at the right edge;
 *   line 1   control panel 2: the entry being typed (the edit line);
 *   line 2   control panel 3 (menu descriptions);
 *   line 3   the column border, reverse video: 4 blank characters over the
 *            row border, then each column's letters centred in its width;
 *   lines 4- the rows: the row number LEFT-aligned in the 4-character reverse
 *            border, then the worksheet area (whole columns only);
 *   last     the status line.
 * The cell pointer is the current cell's full column width in reverse video.
 * Reverse video is the shots' cyan bar; here NAVY with WHITE text, the
 * Toolbox's own highlight pair (spec/toolbox_gate.h Sec 7 tokens), on a WHITE
 * document field with BLACK text -- a Macintosh document window, as plan Sec
 * 3.3 puts it ("what a period Mac 1-2-3-alike would have rendered").
 * The window opens at 76 x 26 cells (FLAIR_SCREEN 640 x 480 less the menu
 * bar and the window frame), so 21 rows show where the 25-line DOS screen
 * shows 20; the worksheet area keeps the full 72 characters (8 columns of 9).
 * B12 (bead initech-89rc, audit L018): the window can be grown and shrunk,
 * so that screen is the LARGEST one; the face lays itself out for the
 * window's ACTUAL content (THE GEOMETRY below), as the DOS screen is laid
 * out for the display it has: the status line is the last whole line, the
 * mode indicator ends at the last whole character, the area shows the whole
 * columns and rows that fit, and the pointer is always among them.
 *
 * KEYS (the R2.2 READY/LABEL/VALUE/EDIT modes; MINT shots show READY):
 *   arrows move the pointer (scrolling the window); Home goes to A1;
 *   PgUp/PgDn move a screen of rows, Tab/Shift-Tab a screen of columns; F5
 *   (GOTO) jumps to a typed address; F2 (EDIT) edits the current cell (bead
 *   initech-69mz, B11; "moving the pointer" below);
 *   a printable key starts an entry -- 0-9 + - . ( @ # $ make it a VALUE,
 *   anything else a LABEL (' " ^ \ | typed first are its prefix, else the
 *   sheet's default, LABELFMT); Enter stores it; an arrow stores it and
 *   moves; Esc abandons it; Backspace edits it. A VALUE is a number or a
 *   FORMULA (bead initech-94ah: compiled by the core's formula engine and
 *   recalculated by the sheet's /Worksheet Global Recalculation settings);
 *   one 1-2-3 would refuse switches to EDIT, as 1-2-3 beeps into EDIT. F9
 *   (CALC) recalculates. '/' opens the menu; /File Retrieve and Save use the
 *   file gate.
 *   File > Quit (Ctrl-Q), the close box and /Quit Yes all pass THE ONE EXIT
 *   GUARD (request_quit, bead initech-fvnj): a clean sheet quits, unsaved
 *   work asks first (see "THE EXIT GUARD" below).
 * THE STATUS LINE carries, at its right end, the CALC and CIRC status
 * indicators (manual p. 1-5..1-6, PDF 21-22: "The status line ... the
 * status indicators"; CALC "Formulas ... need to be recalculated; press
 * CALC (F9)", CIRC a circular reference) as highlighted words; their exact
 * column is [inferred] (the look pass is bead initech-68iw.1).
 * P3 (initech-uqah): the RI-sourced slash tree, range formats/labels/names,
 * erase/protection/value/transpose, Copy/Move, F2 and F5. The shipped tree
 * contains retained commands; README.md freezes the reviewed omissions. Menus
 * load from APPS/123.MNU; the shipped sub-tree preserves original RI action
 * identities independently of its shorter visible positions.
 * The clock and "(F3)"/"[W12]" descriptors remain deferred.
 *
 * Ref: apps/initech123/core/i123.h (the model, the display rules -- graded against
 * the minted screenshots by test-i123-wk1-roundtrip); os/apps/tbx/tbx.h.
 * Freestanding C; x87 doubles (ADR-0009 Amendment DEC-01a). ASCII-clean.
 */
#include "tbx.h"
#include "tbx_save.h"   /* initech-mcep: the atomic document save */
#include "i123.h"
#include "menu.h"
#include "i123/wk1_format.h"
#include "cpanels_record.h"

const char tbx_app_name[] = "123";

/* ---- geometry ------------------------------------------------------------ */
#define WIN_L        0
#define WIN_T        20          /* one menu bar: CLAUDE.md, Hazards */
#define WIN_R        640
#define WIN_B        480
#define CW           8           /* TBX_CELL_W */
#define CH           16          /* TBX_CELL_H */
/* RE-KEYED 2026-10-16 (bead initech-tdnl.51, stated): the document content
 * starts inside the left body rail (frame.left + 6, CalcDocContentRect), so
 * the 640-px window's content is 613 px wide (was 618): 76 whole cells (was
 * 77). X0 stays the 1-px left margin (613 - 608 = 5 spare), so every
 * content-local x of the face is unchanged except the right-anchored items
 * (the MODE indicator, CIRC/CALC), which move one cell left. */
#define SCR_COLS     76          /* 613-px content / 8: the widest face */
#define SCR_LINES    26          /* 417-px content / 16: the tallest   */
#define X0           1           /* content-local left margin (613 - 608 = 5 spare) */
#define BORDER_W     4           /* the row-number border */
#define LINE_PANEL1  0
#define LINE_PANEL2  1
#define LINE_PANEL3  2
#define LINE_BORDER  3
#define LINE_ROW0    4

/* ---- THE GEOMETRY (B12, bead initech-89rc) ----------------------------------
 * ONE geometry for paint, pointer-follow and hit-test: g_cols whole
 * characters by g_lines whole lines of the window's content NOW, read through
 * the Toolbox (spec/toolbox_gate.h Sec 3 CONTENT_SIZE -- the tenant's
 * portRect; the shell grows the window and the updateEvt follows, MTE
 * Listing 4-13/4-14) on every updateEvt. Character c spans content x 1 + 8c
 * .. 8 + 8c and line L spans y 16L .. 16L + 15 (the 8 x 16 cells, Sec 7a), so
 * a W x H content holds (W - X0) / 8 characters and H / 16 lines. From them,
 * by the R2.2 screen (manual pp. 1-3/1-4): the area is the characters right
 * of the row border, the rows are the lines between the column border and
 * the status line, the status line is the last line. Bounds (authored): at
 * most the 76 x 26 face the buffers hold (the largest content the desktop
 * allows); at least GEO_MIN_COLS characters -- the smallest frame the Window
 * Manager allows, FLAIR_CHROME_WINDOW_MIN_W 96 px, has a 69-px content of 8
 * -- and one row, so the arithmetic below never underflows (line one keeps
 * room for "A1:" and a 5-letter mode); a smaller window just clips. */
#define GEO_MIN_COLS 8u
static uint8_t g_cols = SCR_COLS, g_lines = SCR_LINES;
static int32_t g_content_height;
static int32_t g_scroll_height TBX_IN_IMAGE = -1;
static int32_t g_scroll_value TBX_IN_IMAGE = -1;
static uint32_t cols(void) { return g_cols; }
static uint32_t vis_rows(void) { return g_lines - (LINE_ROW0 + 1u); }
#define AREA_CHARS   (cols() - BORDER_W)
#define VIS_ROWS     vis_rows()
#define LINE_STATUS  ((int)(LINE_ROW0 + vis_rows()))

/* Ref: Lotus 1-2-3 R2.2 Reference Manual pp. 1-16/1-17 (PDF 32/33):
 * an entry may contain 240 characters, independent of the screen width. */
#define ENTRY_MAX    240u
#define ENTRY_LIMIT  ENTRY_MAX

#define MENU_FILE    129
#define ITEM_QUIT    1

/* PS/2 set-1 make codes (event.c cooks message = vkey << 8 | ascii) */
#define VK_ESC       0x01
#define VK_BSPC      0x0E
#define VK_ENTER     0x1C
#define VK_HOME      0x47
#define VK_END       0x4F
#define VK_INS       0x52
#define VK_DEL       0x53
#define VK_UP        0x48
#define VK_LEFT      0x4B
#define VK_RIGHT     0x4D
#define VK_DOWN      0x50
#define VK_F9        0x43        /* CALC (manual p. 12-32, PDF 276) */
/* B11 (initech-69mz): Ref manual pp. 1-9/1-10/1-11 (PDF 25..27). Tab is
 * cooked '\t' (event.c); PgUp/PgDn arrive E0-prefixed, ascii 0. */
#define VK_TAB       0x0F
#define VK_F2        0x3C        /* EDIT */
#define VK_F4        0x3E        /* ABS */
#define VK_F5        0x3F        /* GOTO */
#define VK_PGUP      0x49
#define VK_PGDN      0x51

/* ---- the menu bar (spec/toolbox_gate.h Sec 9) ---------------------------- */
static const tbx_menuitem_t file_items[] = {
    { "Quit", 0, 'Q', 0, 1, 0, { 0, 0, 0 } },
};
static const tbx_menuinfo_t menus[] = {
    { MENU_FILE, 0, "File", file_items, 1, 0 },
};
static const tbx_menubar_t mbar = { menus, 1, 1, 0 };

/* ---- state ----------------------------------------------------------------
 * The sheet store is private (BSS: the e_minalloc area, no file bytes); the
 * line buffer is handed to the Toolbox, so it lives in the image. */
#define SHEET_CELLS  2048u
#define SHEET_MEM    (SHEET_CELLS * (uint32_t)sizeof(i123_cell_t) + I123_CARRY_CAP + 32768u)
/* initech-tdnl.91: read into the other bank, then swap only on success.
 * Authored, no local reference for these capacity/transaction policies.
 * Gate spans accept BSS, never automatic objects on the shared kernel stack. */
static uint8_t       g_mem[2][SHEET_MEM];
static i123_sheet_t  g_sheet;
/* bead initech-94ah: the recalculation workspace (one, for whichever bank is
 * live) and the spare context @D* criteria formulas evaluate in. */
static uint8_t       g_calc_mem[I123_CALC_BYTES(SHEET_CELLS)];
static uint8_t       g_nest_mem[I123_CALC_BYTES(16u)];
static i123_calc_t   g_cx, g_cx_nest;
/* TBX_CLOCK writes only to module/BSS, never the shared kernel stack.
 * Ref: tbx.h clock contract; Lotus Reference p. 13-46 (@NOW). */
static cp_time_t     g_clock;

static void refresh_clock(void)
{
    g_cx.have_now = 0;
    if (tbx_get_clock(&g_clock) == TBX_OK)
        i123_calc_clock(&g_cx, g_clock.year, g_clock.month, g_clock.day,
                        g_clock.hour, g_clock.minute, g_clock.second);
}
static uint32_t     g_bank;
static uint8_t      g_wk[65536];
static uint32_t     g_wk_len;
static char         g_name[TBX_FILE_PATH_MAX], g_path[TBX_FILE_PATH_MAX], g_current[TBX_FILE_PATH_MAX];
static char g_directory[TBX_FILE_PATH_MAX];
static int resolve_path(const char *input, const char *base, char *out);
static void file_front_paint(void);
static void file_front_key(char ch,uint8_t vk);
static void file_front_start(unsigned op,unsigned category);
static int file_front_editing(void);
static uint32_t     g_nlen;
static int          g_menu_index, g_replacing;
static const char  *g_notice;
static char         g_status[SCR_COLS + 1];

static int32_t  g_win TBX_IN_IMAGE = 0;
static char     g_line[SCR_COLS + 1] TBX_IN_IMAGE = { 0 };
/* Private workspace: put_line copies through g_line before drawing. Ref:
 * tbx.h memory rule / Toolbox Gate Sec 8: the loader zeroes private .bss. */
static char     g_edit[ENTRY_MAX + 1];
static uint32_t g_elen TBX_IN_IMAGE = 0;
static uint32_t g_epos TBX_IN_IMAGE = 0;
static int g_overwrite TBX_IN_IMAGE = 0;
static uint32_t g_edit_left;
static struct {
    uint32_t start;
    uint16_t col, row, left, top;
    uint16_t anchor_col, anchor_row;
    unsigned form;
    int anchored;
} g_point;
/* Reference 12-33..35 and fixtures/zero: this is session display state,
 * independent of cell contents, protection, dirty state and WK1 records. */
static char g_zero[ENTRY_MAX+1];
static uint32_t g_zero_len;
static int g_zero_edit, g_zero_choice;
static const char *const ZERO_NAMES[]={"No","Yes","Label"};
static const char *const ZERO_DESCS[]={"Display zero values",
    "Display blanks for zero values","Replace zeros with a specified label"};

enum { M_READY, M_LABEL, M_VALUE, M_EDIT, M_POINT, M_MAIN, M_FILE, M_GET, M_SAVE, M_REPLACE, M_QUIT, M_NOTICE, M_RANGE, M_ZERO, M_BROWSE, M_DIRECTORY, M_FILE_ERASE, M_GET_MISSING };
static int      g_mode TBX_IN_IMAGE = M_READY;
static const char MODE_TEXT[][6] = { "READY", "LABEL", "VALUE", " EDIT", "POINT",
    "MENU", "MENU", "FILES", "FILES", "MENU", "MENU", "ERROR", "POINT", "MENU", "FILES", " EDIT", "MENU", "ERROR" };
/* B11: an error 1-2-3 shows on the STATUS line (manual p. 1-5, PDF 21: "in
 * place of the date-and-time indicator"; ESC or ENTER clears it). */
static const char *g_error;

/* THE EXIT GUARD's state (bead initech-fvnj). g_dirty: a committed edit not
 * yet in a file -- set by every successful commit, cleared ONLY by a
 * successful Save or Retrieve, or by Worksheet Erase (a fresh sheet).
 * g_asking: the alert is up (one question at a time). g_quit_after_save: the
 * alert's Save started the /File Save flow, so its success ends the session;
 * any other way out of the flow (Esc, Replace > Cancel, an error notice)
 * drops it and the sheet stays open and dirty. */
static uint8_t  g_dirty, g_asking, g_quit_after_save;
/* initech-li7r: a quit request answered PENDING (sdk toolbox_gate.h
 * QUIT_REPLY) that is still waiting for the alert or the Save flow. */
static uint8_t  g_quit_pending;

/* Ref: R2.2 Reference Manual p. 5-1 menu tree, pp. 1-13/14 placement/keys;
 * ../lotus123-decomp/goldens/lotus-123-2.2-installed-ref/extracted/installed/
 * 123.RI: File line 0x15f, Retrieve description 0x2ef8/prompt 0x2f43,
 * Save description 0x2f63/prompt 0x2f92. Save screen: MINT01.shots/
 * 03_save_prompt.png. A: replaces the reference's C: (our data drive).
 * Refusal/error/typed-file guidance and the drive substitution are authored,
 * no local reference. No advertised command silently succeeds. */
static const char REPLACE_LINE[] = "Cancel  Replace";
/* THE ALERT'S WORDS (spec/toolbox_gate.h Sec 11; CR separates lines). Line 1
 * is the real 1-2-3's own warning, 123.RI 0x370 "WORKSHEET CHANGES NOT
 * SAVED!  End 1-2-3 anyway?", first sentence verbatim. Lines 2-3 and the
 * button words are the Macintosh Save-changes idiom: a PRODUCT ADAPTATION
 * (bead initech-fvnj; the DOS 1-2-3 has no dialog box), authored, no local
 * reference for their wording. The mapping onto the period workflow (p. 9-1:
 * "If you selected Yes and you have changed data in the worksheet but not
 * saved it, 1-2-3 displays another No/Yes menu"):
 *   Cancel     == that second No  ("Returns to READY mode so you can use
 *                 /File Save to save the worksheet");
 *   Don't Save == that second Yes ("Ends 1-2-3 session without saving");
 *   Save       == the Mac addition: /File Save now, then end the session. */
static const char QUIT_TEXT[] =
    "WORKSHEET CHANGES NOT SAVED!\rSave changes to the worksheet\rbefore quitting?";
static const char REPLACE_NAMES[2][8] = { "Cancel", "Replace" };
/* One menu stack, preserving the highlighted item on Esc. */
static uint16_t g_level, g_levels[12], g_actions[12], g_positions[12];
static uint32_t g_depth, g_desc_offset;
static int g_top, g_action, g_stage, g_arg, g_dc, g_dr;
/* Original RI action identities. Visible positions live only in g_positions
 * and g_menu_index; pruning never changes these dispatch identities. */
enum { MI_WS_GLOBAL=0,MI_WS_COLUMN=3,MI_WS_ERASE=4,
       MI_G_FORMAT=0,MI_G_LABEL=1,MI_G_WIDTH=2,MI_G_RECALC=3,MI_G_PROTECTION=4,
       MI_COLUMN_RANGE=4,MI_R_FORMAT=0,MI_R_LABEL=1,MI_R_NAME=3,MI_NAME_LABELS=2,
       MI_FILE_ERASE=4,MI_FILE_LIST=5,MI_FILE_IMPORT=6 };
static uint8_t g_format;
static i123_rect_t g_from;
static char g_range_text[ENTRY_MAX+1], g_named[16];
static double g_fill_defaults[3] TBX_IN_IMAGE = {0.0,1.0,8191.0};
static double g_fill_values[3];
static char g_fill_range[ENTRY_MAX+1],g_fill_text[3][ENTRY_MAX+1];
static uint32_t g_rlen;
static uint16_t g_ac, g_ar, g_pc, g_pr;
static uint16_t g_goto_left, g_goto_top;
static int g_goto_edit;
static int g_anchor;
static const char *g_prompt;
enum { A_COPY=1, A_MOVE, A_VALUE, A_TRANS, A_ERASE, A_FORMAT, A_LABEL,
       A_PROT, A_UNPROT, A_NAME, A_NAME_DELETE, A_NAME_LABELS, A_NAME_TABLE,
       A_WIDTH, A_GLOBAL_WIDTH, A_ITERATION, A_GOTO, A_RANGE_WIDTH, A_RANGE_RESET, A_FILL };

/* R2.2 Reference p.1-25; fixtures/i123-copy: POINT is separate from typed
 * range text (EDIT). The real escape.png restores the anchor cell;
 * Backspace restores POINT entry (backspace.png). */
static int pointable(void)
{
    return g_action<=A_UNPROT ? !(g_action==A_FORMAT&&!g_stage&&g_arg) :
        (g_action==A_NAME&&g_stage)||g_action==A_NAME_LABELS||g_action==A_NAME_TABLE||g_action==A_GOTO||
        (g_action==A_RANGE_WIDTH&&!g_stage)||g_action==A_RANGE_RESET||(g_action==A_FILL&&!g_stage);
}
/* R2.2 frames t_wcs, t_wgc, t_wgfc, t_rff, t_iter (fixtures/prompt-defaults):
 * a numeric prompt opens on its default, which Enter accepts and typing
 * replaces: 2 decimal places, the current or global width, the iteration
 * count. The decimal and iteration prompts show EDIT, the widths POINT. */
static int number_prompt(void)
{
    return (g_action==A_FORMAT&&!g_stage&&g_arg)||g_action==A_WIDTH||
           g_action==A_GLOBAL_WIDTH||g_action==A_ITERATION;
}
/* R2.2 frames t3_wcs_right, t3_wcs_left, t3_wgc_right (fixtures/prompt-defaults
 * T3, initech-n85cx): at Column Set-Width and Global Column-Width, Right and
 * Left widen and narrow the column by one at once, redrawn behind the prompt,
 * and the prompt shows the new width; Enter keeps it. The preview is written
 * into the published sheet and the original remembered; anything but Enter
 * puts it back. */
static int g_wprev;
static uint16_t g_wprev_col, g_wprev_old;
static uint32_t global_width(const i123_sheet_t *sh)
{ return (uint32_t)(sh->win1[WK1_W1_WIDTH]|(sh->win1[WK1_W1_WIDTH+1]<<8)); }
static void width_step(int dir)
{
    uint16_t col=i123_cursor_col(&g_sheet);
    uint32_t w=g_action==A_WIDTH?i123_colwidth(&g_sheet,col):global_width(&g_sheet);
    if(!g_wprev) {
        g_wprev=1;g_wprev_col=col;
        g_wprev_old=g_action==A_WIDTH?g_sheet.colw[col]:(uint16_t)global_width(&g_sheet);
    }
    if((dir<0&&w<=1)||(dir>0&&w>=240))return;
    w=(uint32_t)((int)w+dir);
    if(g_action==A_WIDTH)(void)i123_set_colwidth(&g_sheet,col,(uint8_t)w);
    else {g_sheet.win1[WK1_W1_WIDTH]=(uint8_t)w;g_sheet.win1[WK1_W1_WIDTH+1]=0;}
}
static int width_undo(void)
{
    if(!g_wprev)return 0;
    g_wprev=0;
    if(g_action==A_WIDTH)(void)i123_set_colwidth(&g_sheet,g_wprev_col,(uint8_t)g_wprev_old);
    else {g_sheet.win1[WK1_W1_WIDTH]=(uint8_t)(g_wprev_old&0xFFu);g_sheet.win1[WK1_W1_WIDTH+1]=(uint8_t)(g_wprev_old>>8);}
    return 1;
}
static void point_text(char *s)
{
    if(number_prompt()) {
        double d=g_action==A_FORMAT?2.0:g_action==A_ITERATION?(double)g_sheet.calccount:
            g_action==A_WIDTH?(double)i123_colwidth(&g_sheet,i123_cursor_col(&g_sheet)):
            (double)global_width(&g_sheet);
        i123_number_text(d,s,32);return;
    }
    if(g_action==A_FILL && g_stage>0 && g_stage<4) {
        i123_number_text(g_fill_defaults[g_stage-1],s,32);return;
    }
    if(g_action==A_RANGE_WIDTH && g_stage) {
        i123_number_text((double)i123_colwidth(&g_sheet,g_from.c0),s,32);
        return;
    }
    uint16_t c=i123_cursor_col(&g_sheet),r=i123_cursor_row(&g_sheet);
    uint32_t n=0;
    if(g_anchor && !(g_action==A_FILL&&g_ac==c&&g_ar==r)) {n=i123_addr_text(g_ac,g_ar,s);s[n++]='.';s[n++]='.';}
    i123_addr_text(c,r,s+n);
}

/* ---- small helpers ------------------------------------------------------- */
static uint32_t slen(const char *s)
{
    uint32_t n = 0;
    while (s[n]) n++;
    return n;
}

static void put_line(int line, int col, const char *s, uint32_t n, uint32_t fg, uint32_t bg)
{
    uint32_t i;
    /* B12: nothing past the window's last whole character (g_cols <= 76) */
    if ((uint32_t)col >= cols()) return;
    if (col + n > cols()) n = cols() - (uint32_t)col;
    for (i = 0; i < n; i++) g_line[i] = s[i];
    g_line[n] = '\0';
    (void)tbx_draw_cells(g_win, X0 + col * CW, line * CH, g_line, fg, bg);
}

static void pad_into(char *dst, uint32_t width, const char *src)
{
    uint32_t i = 0;
    for (; src[i] && i < width; i++) dst[i] = src[i];
    for (; i < width; i++) dst[i] = ' ';
    dst[width] = '\0';
}

static void copy_text(char *dst, const char *src)
{ uint32_t i = 0; do { dst[i] = src[i]; } while (src[i++]); }

static void panel_line(int line, const char *s)
{
    char tmp[SCR_COLS + 1];
    pad_into(tmp, SCR_COLS, s);
    put_line(line, 0, tmp, SCR_COLS, TBX_COLOR_BLACK, TBX_COLOR_WHITE);
}
static void reset_fill_defaults(void)
{ g_fill_defaults[0]=0.0;g_fill_defaults[1]=1.0;g_fill_defaults[2]=8191.0; }

/* Reference Fill fields occupy Start/Step/Stop slots at 0/26/52. Narrow
 * native windows show the active scalar field rather than hiding it. */
static void paint_fill(void)
{
    static const char *const names[]={"Start: ","Step: ","Stop: "};
    const char *range_prompt="Enter fill range: ";
    char line[SCR_COLS+1],number[32];uint32_t n=0;
    for(uint32_t i=0;range_prompt[i]&&n<SCR_COLS;i++)line[n++]=range_prompt[i];
    for(uint32_t i=0;g_fill_range[i]&&n<SCR_COLS;i++)line[n++]=g_fill_range[i];
    line[n]=0;panel_line(LINE_PANEL2,line);
    for(n=0;n<SCR_COLS;n++)line[n]=' ';
    line[SCR_COLS]=0;
    unsigned active=(unsigned)(g_stage<4?g_stage-1:2);
    unsigned first=cols()<65?active:0;
    for(unsigned i=first;i<=active;i++) {
        uint32_t at=cols()<65?0:26*i,limit=cols()<65?cols():at+26;
        if(limit>cols())limit=cols();
        for(unsigned k=0;names[i][k]&&at<limit;k++)line[at++]=names[i][k];
        const char *value=g_fill_text[i];
        if(i==active && g_stage<4) {
            if(g_rlen)value=g_range_text;
            else{i123_number_text(g_fill_defaults[i],number,sizeof number);value=number;}
        }
        uint32_t len=slen(value),room=limit>at?limit-at:0;
        if(i==active&&g_mode==M_RANGE&&room)room--;
        uint32_t skip=i==active&&len>room?len-room:0;
        for(uint32_t k=skip;value[k]&&at<limit;k++)line[at++]=value[k];
        if(i==active&&g_mode==M_RANGE&&at<limit)line[at]='_';
    }
    panel_line(LINE_PANEL3,line);
}

static int slash_menu(void)
{
    return g_mode == M_MAIN || g_mode == M_FILE || g_mode == M_QUIT;
}

#define DESC_HINT_WIDTH 5u  /* " PgDn" or " PgUp" */
static void paint_menu_description(const char *desc)
{
    uint32_t len = slen(desc);
    if (len <= cols()) {
        panel_line(LINE_PANEL3, desc);
        return;
    }
    /* Keep the 123.RI text verbatim and leave the selected item visible.
     * The native description window overlaps pages through a split word. */
    uint32_t width = cols() - DESC_HINT_WIDTH;
    char line[SCR_COLS + 1];
    pad_into(line, width, desc + g_desc_offset);
    copy_text(line + width, g_desc_offset + width < len ? " PgDn" : " PgUp");
    panel_line(LINE_PANEL3, line);
}

static void paint_command(void)
{
    if(g_mode==M_BROWSE||g_mode==M_DIRECTORY||g_mode==M_FILE_ERASE){file_front_paint();return;}
    if(g_mode==M_ZERO) {
        uint32_t x=g_zero_choice==0?0u:g_zero_choice==1?4u:9u;
        panel_line(LINE_PANEL2,"No  Yes  Label");
        put_line(LINE_PANEL2,(int)x,ZERO_NAMES[g_zero_choice],slen(ZERO_NAMES[g_zero_choice]),TBX_COLOR_WHITE,TBX_COLOR_NAVY);
        panel_line(LINE_PANEL3,ZERO_DESCS[g_zero_choice]);return;
    }
    if (slash_menu()) {
        const i123_menu_level_t *lv = &i123_menu_levels[g_level];
        char line[512]; uint32_t n = 0, x = 0;
        for (uint32_t i = 0; i < lv->count; i++) {
            const char *nm = i123_menu_string(i123_menu_items[lv->first+i].name);
            if ((int)i == g_menu_index) x = n;
            for (uint32_t k = 0; nm[k]; k++) line[n++] = nm[k];
            if (i+1 < lv->count) { line[n++] = ' '; line[n++] = ' '; }
        }
        line[n] = 0;
        const i123_menu_item_t *it = &i123_menu_items[lv->first+g_menu_index];
        const char *nm = i123_menu_string(it->name);
        uint32_t skip = x+slen(nm)>cols() ? x : 0;
        panel_line(LINE_PANEL2, line+skip);
        put_line(LINE_PANEL2, (int)(x-skip), nm, slen(nm), TBX_COLOR_WHITE, TBX_COLOR_NAVY);
        paint_menu_description(i123_menu_string(it->desc));
    } else if (g_mode == M_GET || g_mode == M_SAVE || g_mode == M_GET_MISSING) {
        int missing = g_mode == M_GET_MISSING;
        const char *prompt = g_mode == M_SAVE ? "Enter name of file to save: " : "Name of file to retrieve: ";
        const char *name = missing ? g_path : g_name, *pattern = "";
        if (!g_nlen && !missing) {
            if (g_mode == M_SAVE && g_current[0]) name = g_current;
            else {
                name = g_directory;
                pattern = g_mode == M_GET ? "*.wk?" : "*.wk1";
            }
        }
        char tmp[SCR_COLS + 1]; uint32_t n = 0;
        for (uint32_t i = 0; prompt[i] && n < SCR_COLS; i++) tmp[n++] = prompt[i];
        for (uint32_t i = 0; name[i] && n < SCR_COLS; i++) tmp[n++] = name[i];
        if (*pattern && n < SCR_COLS && n && tmp[n - 1u] != '\\') tmp[n++] = '\\';
        for (uint32_t i = 0; pattern[i] && n < SCR_COLS; i++) tmp[n++] = pattern[i];
        if (!missing && g_nlen && n < SCR_COLS) tmp[n++] = '_';
        tmp[n] = 0; panel_line(LINE_PANEL2, tmp);
        panel_line(LINE_PANEL3, missing ? "" : "Type a file name; Enter accepts, Esc backs up");
    } else if(g_action==A_FILL&&g_stage>0&&(g_mode==M_RANGE||g_error)) {
        paint_fill();
    } else if (g_mode == M_RANGE || g_error) {
        /* B11: the GOTO error keeps the prompt and its text on line two
         * (mint keys 10_f5_bad, fixtures/i123-keys). */
        char line[SCR_COLS+1]; uint32_t n = 0;
        for (uint32_t k = 0; g_prompt[k] && n < SCR_COLS; k++) line[n++] = g_prompt[k];
        if (g_rlen) {
            for (uint32_t k = 0; k < g_rlen && n < SCR_COLS; k++) line[n++] = g_range_text[k];
        } else if (!(g_action == A_GOTO && g_goto_edit)) {
            char addr[32]; point_text(addr); uint32_t k = slen(addr);
            for (uint32_t j = 0; j < k && n < SCR_COLS; j++) line[n++] = addr[j];
        }
        if (n < SCR_COLS) line[n++] = '_';
        line[n] = 0; panel_line(LINE_PANEL2, line); panel_line(LINE_PANEL3, "");
    } else if (g_mode == M_REPLACE) {
        panel_line(LINE_PANEL2, REPLACE_LINE);
        uint32_t x = 0;
        for (int i = 0; i < g_menu_index; i++) x += slen(REPLACE_NAMES[i])+2;
        put_line(LINE_PANEL2,(int)x,REPLACE_NAMES[g_menu_index],slen(REPLACE_NAMES[g_menu_index]),TBX_COLOR_WHITE,TBX_COLOR_NAVY);
        panel_line(LINE_PANEL3,g_menu_index==0?"Cancel command -- Leave existing file on disk intact":
            "Update the file on disk with the current file");
    } else {
        panel_line(LINE_PANEL2, g_notice);
        panel_line(LINE_PANEL3, "Press Enter or Esc to return to the worksheet");
    }
}

/* ---- the view -------------------------------------------------------------
 * B06 (bead initech-3qtt, audit L008): a first column wider than the area is
 * SHOWN, clipped to the area -- heading centred, value aligned, pointer drawn
 * over the visible part only -- as the real 1-2-3 R2.2 shows a 76- or 240-
 * wide column in its 72-character area (fixtures/i123-width 03_w76, 05_w240,
 * 13_w240_labels, 15_back_a1); a later column that does not fit WHOLE is not
 * shown (11_w67: B is absent beside a 67-wide A). The ONE visible width,
 * i123_colwidth clipped to the area, is what border, rows, pointer and the
 * hit-test walk; only the view's first column can ever be clipped. */
static uint32_t area_cols(void)
{
    uint32_t n = i123_cols_fitting(&g_sheet, i123_view_left(&g_sheet), AREA_CHARS);
    if (!n) n = 1u;
    return n;
}
static uint32_t vis_width(uint16_t col)
{
    uint32_t w = i123_colwidth(&g_sheet, col);
    return w < AREA_CHARS ? w : AREA_CHARS;
}

/* Character offset of column `col` in the worksheet area, or -1 off-view. */
static int col_x(uint16_t col)
{
    uint16_t left = i123_view_left(&g_sheet);
    uint32_t x = 0, n = area_cols();
    if (col < left || col >= left + n) return -1;
    for (uint16_t c = left; c < col; c++) x += i123_colwidth(&g_sheet, c);
    return (int)x;
}

/* Keep the pointer on screen; returns 1 when the view moved. */
static int follow_pointer(void)
{
    uint16_t cc = i123_cursor_col(&g_sheet), cr = i123_cursor_row(&g_sheet);
    uint16_t left = i123_view_left(&g_sheet), top = i123_view_top(&g_sheet);
    uint16_t nl = left, nt = top;
    if (cr < nt) nt = cr;
    if (cr >= nt + VIS_ROWS) nt = (uint16_t)(cr - (VIS_ROWS - 1));
    if (cc < nl) nl = cc;
    while (cc >= nl + i123_cols_fitting(&g_sheet, nl, AREA_CHARS)) nl++;
    if (nl > cc) nl = cc;   /* B12: a column wider than the window stays first */
    if (nl == left && nt == top) return 0;
    i123_set_view(&g_sheet, nl, nt);
    return 1;
}

/* B12: THE GEOMETRY from the content size (see above). A refused query keeps
 * the last geometry; a collapsed window (0) takes the minimum until the
 * update that comes with its re-expansion. */
static void geometry(void)
{
    int32_t sz = tbx_content_size(g_win);
    uint32_t w = (uint32_t)sz & 0xFFFFu, h = (uint32_t)sz >> 16;
    if (sz < 0) return;
    g_content_height = (int32_t)h;
    w = w > X0 ? (w - X0) / CW : 0u;
    h /= CH;
    if (w < GEO_MIN_COLS) w = GEO_MIN_COLS;
    if (w > SCR_COLS) w = SCR_COLS;
    if (h < LINE_ROW0 + 2u) h = LINE_ROW0 + 2u;
    if (h > SCR_LINES) h = SCR_LINES;
    if (w != g_cols) g_desc_offset = 0;
    g_cols = (uint8_t)w;
    g_lines = (uint8_t)h;
}

/* Toolbox Sec 15 reports a value only. Interpret its 16-pixel arrow and
 * height-minus-16 page deltas as row steps. A page retains one visible row
 * (initech-cr024). Interpret other values as thumb positions over the full
 * sheet, with three units per row to fit the gate's 32767 limit. Leave one
 * track step at either end so the gate cannot clip those deltas. */
#define SCROLL_ROW_UNITS 3
#define SCROLL_ARROW_UNITS 16
static int32_t scroll_page_units(void)
{
    int32_t page = g_content_height - SCROLL_ARROW_UNITS;
    return page > SCROLL_ARROW_UNITS ? page : SCROLL_ARROW_UNITS;
}

static void sync_scroll(void)
{
    int32_t row = i123_view_top(&g_sheet);
    int32_t margin = scroll_page_units();
    int32_t max = 2 * margin + SCROLL_ROW_UNITS * (I123_MAX_ROWS - 1);
    int32_t value = margin + row * SCROLL_ROW_UNITS;
    if (!row) value = 0;
    if (row == I123_MAX_ROWS - 1) value = max;
    if (g_scroll_height == g_content_height && g_scroll_value == value) return;
    g_scroll_value = tbx_set_scroll(g_win, g_content_height + max, value);
    if (g_scroll_value >= 0) g_scroll_height = g_content_height;
}

static void read_scroll(void)
{
    /* SizeWindow can clamp the old bar before updateEvt arrives. Keep the
     * worksheet's position and publish its new extent on a resize. */
    if (g_scroll_height != g_content_height) return;
    int32_t value = tbx_get_scroll(g_win);
    if (value < 0 || value == g_scroll_value) return;
    int32_t delta = value - g_scroll_value;
    g_scroll_value = value;
    if (g_mode != M_READY || g_asking) return;
    int32_t page = scroll_page_units();
    int32_t rows = VIS_ROWS > 1 ? (int32_t)VIS_ROWS - 1 : 1;
    int32_t target = i123_view_top(&g_sheet);
    if (delta == SCROLL_ARROW_UNITS || delta == -SCROLL_ARROW_UNITS)
        target += delta > 0 ? 1 : -1;
    else if (delta == page || delta == -page)
        target += delta > 0 ? rows : -rows;
    else
        target = (value - page) / SCROLL_ROW_UNITS;
    if (target < 0) target = 0;
    if (target >= (int32_t)I123_MAX_ROWS) target = I123_MAX_ROWS - 1;
    uint16_t top = (uint16_t)target;
    uint16_t row = i123_cursor_row(&g_sheet);
    if (row < top) row = top;
    if (row >= top + VIS_ROWS) row = (uint16_t)(top + VIS_ROWS - 1);
    i123_set_cursor(&g_sheet, i123_cursor_col(&g_sheet), row);
    i123_set_view(&g_sheet, i123_view_left(&g_sheet), top);
}

/* ---- painting --------------------------------------------------------------- */
static void paint_panel(void)
{
    char buf[SCR_COLS + 1], addr[16], content[I123_FTEXT_MAX];
    const i123_cell_t *c;
    uint32_t n, k;
    /* Prompted for an address, 1-2-3 shows POINT until a character is
     * typed, then EDIT (manual p. 1-6; mint keys 06/07, COPY01 04_copy_from). */
    const char *mode = MODE_TEXT[(g_mode == M_RANGE && (g_rlen||(g_action==A_FILL&&g_stage)||
                                g_action==A_ITERATION||(g_action==A_FORMAT&&!g_stage&&g_arg)||
                                (g_action==A_GOTO&&g_goto_edit))) ||
                                (g_mode==M_BROWSE&&file_front_editing()) ? M_EDIT : g_mode];
    uint32_t mlen = slen(mode);

    /* line 1: "A1: 'Hello" ... "READY" (the shots: address, colon, space) */
    n = i123_addr_text(i123_cursor_col(&g_sheet), i123_cursor_row(&g_sheet), addr);
    for (k = 0; k < n; k++) buf[k] = addr[k];
    buf[n++] = ':';
    buf[n++] = ' ';
    c = i123_find(&g_sheet, i123_cursor_col(&g_sheet), i123_cursor_row(&g_sheet));
    i123_cell_content(&g_sheet, c, content, sizeof content);
    for (k = 0; content[k] && n < cols() - mlen - 1u; k++) buf[n++] = content[k];
    buf[n] = '\0';
    {
        char tmp[SCR_COLS + 1];
        pad_into(tmp, cols() - mlen, buf);
        put_line(LINE_PANEL1, 0, tmp, cols() - mlen, TBX_COLOR_BLACK, TBX_COLOR_WHITE);
    }
    put_line(LINE_PANEL1, (int)(cols() - mlen), mode, mlen, TBX_COLOR_WHITE, TBX_COLOR_NAVY);
}

static void paint_edit_line(void)
{
    if (g_mode >= M_MAIN) { paint_command(); return; }
    if(g_zero_edit) {
        const char *prompt="Enter label (can include label prefix): ";
        uint32_t at=slen(prompt),room=cols()>at?cols()-at:1u;
        uint32_t first=g_epos>=room?g_epos-room+1u:0u;
        char text[SCR_COLS+1];uint32_t n=0;
        for(uint32_t i=0;prompt[i]&&n<cols();i++)text[n++]=prompt[i];
        for(uint32_t i=first;i<g_elen&&n<cols();i++)text[n++]=g_edit[i];
        if(g_epos==g_elen&&n<cols())text[n++]='_';
        text[n]=0;panel_line(LINE_PANEL2,text);panel_line(LINE_PANEL3,"");
        if(g_epos<g_elen&&at<cols())put_line(LINE_PANEL2,(int)(at+g_epos-first),g_edit+g_epos,1,TBX_COLOR_WHITE,TBX_COLOR_NAVY);
        return;
    }
    /* The R2.2 long-line captures keep the viewport still while the
     * insertion point stays visible. Use the actual window width here. */
    char line[SCR_COLS + 1];
    uint32_t cursor = g_mode == M_EDIT ? g_epos : g_elen;
    uint32_t width = cols();
    if (g_mode != M_EDIT) g_edit_left = 0;
    if (cursor < g_edit_left) g_edit_left = cursor;
    if (cursor - g_edit_left >= width) g_edit_left = cursor - width + 1u;
    uint32_t visible = g_elen - g_edit_left;
    pad_into(line, width, g_edit + g_edit_left);
    if (g_mode != M_READY && cursor == g_elen && visible < width) line[visible] = '_';
    put_line(LINE_PANEL2, 0, line, width, TBX_COLOR_BLACK, TBX_COLOR_WHITE);
    if (g_mode == M_EDIT && cursor < g_elen)
        put_line(LINE_PANEL2, (int)(cursor - g_edit_left), g_edit + cursor, 1, TBX_COLOR_WHITE, TBX_COLOR_NAVY);
    /* Captured INS/OVR indicator, 24 columns from the status line's end. */
    put_line(LINE_STATUS, (int)cols()-24, g_mode==M_EDIT ? (g_overwrite?"OVR":"INS") : "   ",
             3, TBX_COLOR_BLACK, TBX_COLOR_WHITE);
    panel_line(LINE_PANEL3, "");
}

static void paint_border(void)
{
    char tmp[SCR_COLS + 1];
    uint32_t x = BORDER_W, n = area_cols();
    uint16_t left = i123_view_left(&g_sheet);
    for (uint32_t i = 0; i < SCR_COLS; i++) tmp[i] = ' ';
    tmp[SCR_COLS] = '\0';
    for (uint32_t k = 0; k < n; k++) {
        char name[4];
        uint32_t w = vis_width((uint16_t)(left + k));
        uint32_t nl = i123_col_name((uint16_t)(left + k), name);
        uint32_t at = x + (w > nl ? (w - nl) / 2u : 0u);
        for (uint32_t j = 0; j < nl && at + j < SCR_COLS; j++) tmp[at + j] = name[j];
        x += w;
    }
    put_line(LINE_BORDER, 0, tmp, SCR_COLS, TBX_COLOR_WHITE, TBX_COLOR_NAVY);
}

static void paint_row(uint32_t vis)
{
    char num[8], tmp[SCR_COLS + 1], row[SCR_COLS + 1];
    uint16_t r = (uint16_t)(i123_view_top(&g_sheet) + vis);
    int line = LINE_ROW0 + (int)vis;
    uint32_t n = 0;
    /* B11: a window placed by GOTO may run past row 8192; those lines show
     * an empty border and no cells (mint keys 42_a8190). */
    if (r >= I123_MAX_ROWS) { panel_line(line, ""); put_line(line, 0, "    ", BORDER_W, TBX_COLOR_WHITE, TBX_COLOR_NAVY); return; }
    {
        char a[16];
        uint32_t k = i123_addr_text(0, r, a);   /* "A<row>": skip the letter */
        for (uint32_t j = 1; j < k; j++) num[n++] = a[j];
        num[n] = '\0';
    }
    pad_into(tmp, BORDER_W, num);
    put_line(line, 0, tmp, BORDER_W, TBX_COLOR_WHITE, TBX_COLOR_NAVY);
    i123_render_row_zero(&g_sheet, r, i123_view_left(&g_sheet), AREA_CHARS, row,g_zero,g_zero_len);
    pad_into(tmp, SCR_COLS - BORDER_W, row);
    put_line(line, BORDER_W, tmp, SCR_COLS - BORDER_W, TBX_COLOR_BLACK, TBX_COLOR_WHITE);
}

static void paint_pointer(void)
{
    uint16_t cc = i123_cursor_col(&g_sheet), cr = i123_cursor_row(&g_sheet);
    uint16_t c0=cc,c1=cc,r0=cr,r1=cr;
    if ((g_mode == M_RANGE && !g_rlen && g_anchor) ||
        (g_mode == M_POINT && g_point.anchored)) {
        uint16_t ac = g_mode == M_POINT ? g_point.anchor_col : g_ac;
        uint16_t ar = g_mode == M_POINT ? g_point.anchor_row : g_ar;
        if (ac < cc) c0 = ac; else c1 = ac;
        if (ar < cr) r0 = ar; else r1 = ar;
    }
    char text[256];
    for(uint32_t r=i123_view_top(&g_sheet);r<=r1&&r<i123_view_top(&g_sheet)+VIS_ROWS;r++)
        for(uint32_t c=i123_view_left(&g_sheet);c<=c1&&c<i123_view_left(&g_sheet)+area_cols();c++) {
            if(c<c0||r<r0)continue;
            uint32_t w=vis_width((uint16_t)c);
            i123_render_row_zero(&g_sheet,(uint16_t)r,(uint16_t)c,w,text,g_zero,g_zero_len);
            put_line(LINE_ROW0+(int)(r-i123_view_top(&g_sheet)),BORDER_W+col_x((uint16_t)c),text,w,TBX_COLOR_WHITE,TBX_COLOR_NAVY);
        }
}

static void paint_rows(void)
{
    for (uint32_t v = 0; v < VIS_ROWS; v++) paint_row(v);
    paint_pointer();
}

/* The status line: the notice at the left, the CALC / CIRC indicators at
 * the right end (see THE STATUS LINE above). */
static void paint_status(void)
{
    panel_line(LINE_STATUS, g_error ? g_error : g_status);
    if (g_sheet.circ)
        put_line(LINE_STATUS, (int)cols() - 4, "CIRC", 4, TBX_COLOR_WHITE, TBX_COLOR_NAVY);
    if (g_sheet.calc)
        put_line(LINE_STATUS, (int)cols() - 9, "CALC", 4, TBX_COLOR_WHITE, TBX_COLOR_NAVY);
}

/* After a recalculation every visible value may have moved. */
static int sheet_has_formula(void)
{
    for (uint32_t i = 0; i < g_sheet.ncells; i++)
        if (g_sheet.cells[i].kind == I123_K_FORMULA) return 1;
    return 0;
}

static void paint_all(void)
{
    sync_scroll();
    (void)tbx_fill_rect(g_win, 0, 0, WIN_R, WIN_B, TBX_COLOR_WHITE);
    paint_panel();
    paint_edit_line();
    paint_border();
    paint_rows();
    paint_status();
    if(g_mode==M_BROWSE)file_front_paint();
}

/* ---- moving the pointer (B11, initech-69mz) ---------------------------------
 * THE one viewport path for every pointer-movement key: arrows, Home, GOTO,
 * PgUp/PgDn, Tab/Shift-Tab. Put the pointer at (c,r) with the window's
 * upper-left at (left,top), let follow_pointer keep the pointer visible,
 * and repaint what changed. Ground truth: the real 1-2-3 R2.2 driven under
 * DOSBox-X, fixtures/i123-keys/ (keys*.steps + the captures). */
static void place(uint16_t c, uint16_t r, uint16_t left, uint16_t top)
{
    uint16_t orow = i123_cursor_row(&g_sheet);
    uint16_t ol = i123_view_left(&g_sheet), ot = i123_view_top(&g_sheet);
    i123_set_cursor(&g_sheet, c, r);
    i123_set_view(&g_sheet, left, top);
    (void)follow_pointer();
    if (i123_view_left(&g_sheet) != ol || i123_view_top(&g_sheet) != ot) {
        sync_scroll();
        paint_border();
        paint_rows();
    } else {
        if (orow >= ot && orow < ot + VIS_ROWS) paint_row((uint32_t)(orow - ot));
        paint_pointer();
    }
    paint_panel();
}
static void here(uint16_t c, uint16_t r)
{ place(c, r, i123_view_left(&g_sheet), i123_view_top(&g_sheet)); }

/* GOTO (F5, manual p. 1-11): a target already on screen only moves the
 * pointer (COPY01 08_show_C20: C20 from A1, no scroll); one off screen
 * becomes the window's upper-left cell (mint keys 08_f5_z100, 09, 37_goto_a21,
 * 60_goto_d21 -- both axes, even one row past the bottom). */
static void go_to(uint16_t c, uint16_t r)
{
    uint16_t left = i123_view_left(&g_sheet), top = i123_view_top(&g_sheet);
    if (c < left || c >= left + area_cols() || r < top || r >= top + VIS_ROWS) { left = c; top = r; }
    place(c, r, left, top);
}

static void command_paint(void) { paint_panel(); paint_edit_line(); }
static void notice(const char *s)
{
    g_quit_after_save = 0; g_notice = s; g_mode = M_NOTICE; command_paint();
}
static void ready(void)
{
    if(width_undo())paint_all();
    g_zero_edit=0;
    g_desc_offset=0;
    g_quit_after_save = 0; g_mode = M_READY; g_elen = 0; g_edit[0] = 0; g_nlen = 0; command_paint();
    if(g_anchor){g_anchor=0;paint_rows();}
    if (g_error) { g_error = 0; paint_status(); }
}
static void file_error(int32_t rc)
{
    notice(rc == TBX_ERR_DOS(2) ? "File not found" :
           rc == TBX_ERR_DOS(3) ? "Path not found" : "File I/O error");
}
static void file_status(const char *verb)
{
    uint32_t n = 0;
    while (verb[n]) { g_status[n] = verb[n]; n++; }
    for (uint32_t i = 0; g_path[i] && n < SCR_COLS; i++) g_status[n++] = g_path[i];
    g_status[n] = 0;
}
/* Validate DOS 8.3 fields, including characters beyond the copied length.
 * R2.2 Save truncates the final stem and extension (initech-fyjsi). */
static int save_name_fields(char *path, int truncate)
{
    char *write = path;
    uint32_t len = 0, limit = 8;
    for (const char *part = path; ; part++) {
        char c = *part;
        if (!c || c == '\\') {
            if (!len && limit == 8) return 0;
            *write++ = c;
            if (!c) return 1;
            len = 0;
            limit = 8;
        } else if (c == '.') {
            if (!len || limit == 3) return 0;
            *write++ = c;
            len = 0;
            limit = 3;
        } else if ((uint8_t)c < '!' || c == '"' ||
                   c == '*' || c == '+' || c == ',' || c == ':' ||
                   c == ';' || c == '<' || c == '=' || c == '>' ||
                   c == '?' || c == '[' || c == ']' || c == '|') {
            return 0;
        } else if (len++ < limit) {
            *write++ = c;
        } else if (!truncate) {
            return 0;
        }
    }
}
/* The returned length excludes the implicit suffix for the Retrieve prompt. */
static uint32_t file_name(void)
{
    const char *s = g_nlen ? g_name : g_mode == M_SAVE ? g_current : "";
    /* R2.2 123.RI offset 25151. Retrieve retains its own error wording. */
    const char *invalid = g_mode == M_SAVE ? "Invalid character in file name" : "Invalid file name";
    uint32_t n = 0, dot = 0, leaf = 0;
    if (!s[0]) { notice("Enter a file name"); return 0; }
    while (s[n]) {
        if(n>=sizeof g_path-1u){notice("File name too long");return 0;}
        if (s[n] == '*' || s[n] == '?' || s[n] == ' ') { notice(invalid); return 0; }
        if (s[n] == '\\' || s[n] == '/' || s[n] == ':') { dot = 0; leaf = n + 1; }
        if (s[n] == '.') dot = 1;
        g_path[n] = s[n]; n++;
    }
    g_path[n] = 0;
    /* Shorten the leaf before adding the default extension or directory. */
    if (g_mode == M_SAVE) {
        if (!save_name_fields(g_path + leaf, 1)) { notice(invalid); return 0; }
        n = slen(g_path);
    }
    /* Ref: Reference Manual p. 5-21 (default .WK1 extension). */
    if (!dot) {
        if (n + 4u >= sizeof g_path) { notice("File name too long"); return 0; }
        const char *ext = ".wk1";
        for (uint32_t i = 0; i < 4; i++) g_path[n++] = ext[i];
    }
    g_path[n] = 0;
    /* Session Directory is a prefix over the public root-resolved file gate. */
    if (!resolve_path(g_path, g_directory, g_path) ||
        (g_mode == M_SAVE && !save_name_fields(g_path + 3, 0))) {
        notice(invalid);
        return 0;
    }
    return slen(g_path) - (dot ? 0u : 4u);
}
static void retrieve(void)
{
    uint32_t typed_path_len = file_name();
    if (!typed_path_len) return;
    int32_t h = tbx_file_open(g_path, TBX_FILE_READ_ONLY);
    if (h == TBX_ERR_DOS(2)) {
        /* R2.2 missing.txt keeps the attempted path above the diagnostic. */
        g_path[typed_path_len] = 0;
        g_error = "File does not exist";
        g_mode = M_GET_MISSING;
        command_paint();
        paint_status();
        return;
    }
    if (h < 0) { file_error(h); return; }
    int32_t n = tbx_file_seek(h, 0, TBX_FILE_FROM_END);
    int32_t rc = n < 0 ? n : tbx_file_seek(h, 0, TBX_FILE_FROM_START);
    uint32_t pos = 0;
    if (rc >= 0 && n <= (int32_t)sizeof g_wk) {
        while (pos < (uint32_t)n) {
            rc = tbx_file_read(h, g_wk + pos, (uint32_t)n - pos);
            if (rc <= 0 || (uint32_t)rc > (uint32_t)n-pos) break;
            pos += (uint32_t)rc;
        }
    }
    int32_t closed = tbx_file_close(h);
    if (n > (int32_t)sizeof g_wk) { notice("File too large"); return; }
    if (rc < 0 || closed < 0) { file_error(rc < 0 ? rc : closed); return; }
    if (pos != (uint32_t)n) { notice("File read incomplete"); return; }
    i123_sheet_t next;
    rc = i123_sheet_init(&next, g_mem[1-g_bank], sizeof g_mem[0], SHEET_CELLS);
    if (rc == I123_OK) rc = i123_wk1_read(&next, g_wk, (uint32_t)n);
    /* Real R2.2 L05 capture: missing EOF is distinct from invalid framing. */
    if (rc != I123_OK) { notice(rc == I123_E_FULL ? "Not enough worksheet memory" :
                               rc == I123_E_FORMULA_LONG ? "Formula too long" :
                               rc == I123_E_MISSING ? "Part of file is missing" : "Not a valid WK1 file"); return; }
    /* R2.2 FIRST capture: automatic Retrieve evaluates against the new
     * path even when the saved string cache is still empty. */
    if (next.calcmode == WK1_DEF_CALCMODE) {
        uint32_t seed = g_cx.rand_state;
        g_cx.filename = g_path;
        refresh_clock();
        rc = i123_recalc(&g_cx, &next);
        g_cx.filename = g_current;
        if (rc != I123_OK) {
            g_cx.rand_state = seed;
            notice("Not enough worksheet memory");
            return;
        }
    }
    /* Manual p. 5-19: retrieved data/window settings replace the worksheet.
     * Authored transaction: failures above leave the old bank intact. */
    g_sheet = next; g_bank = 1-g_bank;
    reset_fill_defaults();g_zero_len=0;g_zero[0]=0;
    g_dirty = 0;   /* initech-fvnj: the sheet IS the file now */
    copy_text(g_current, g_path); file_status("Retrieved "); ready(); paint_all();
}
static void write_sheet(void)
{
    /* Shared tbx_save.h owns staging and commit. The desktop-save ruling
     * requires the previous worksheet under its own name on reported errors;
     * this app has no separate replacement path. */
    int32_t rc = tbx_file_save(g_path, g_wk, g_wk_len);
    if (rc != (int32_t)g_wk_len) {
        /* The staged-save contract returns a short count on a full disk.
         * R2.2 full-volume Save capture and 123.RI offset 24356. */
        if (rc >= 0 || rc == TBX_ERR_DOS(39)) notice("Disk full");
        else file_error(rc);
        return;
    }
    copy_text(g_current, g_path); file_status("Saved ");
    g_dirty = 0;   /* initech-fvnj: only a successful Save (or Retrieve) cleans */
    if (g_quit_after_save) { g_quit_pending = 0; (void)tbx_exit(0); return; }   /* the alert's Save; EXIT accepts */
    ready(); paint_all();
}
static void save(void)
{
    if (!file_name()) return;
    /* Preflight codec/capacity before CREATE can truncate. Authored policy. */
    int rc = i123_wk1_write(&g_sheet, g_wk, sizeof g_wk, &g_wk_len);
    if (rc != I123_OK) { notice("Worksheet too large to save"); return; }
    int32_t h = tbx_file_open(g_path, TBX_FILE_READ_ONLY);
    if (h >= 0) {
        rc = tbx_file_close(h);
        if (rc < 0) { file_error(rc); return; }
        /* Reference p. 5-22; Backup omitted by the approved GM6 split. */
        g_replacing = 1; g_mode = M_REPLACE; g_menu_index = 0; command_paint();
    } else if (h == TBX_ERR_DOS(2)) { g_replacing = 0; write_sheet(); }
    else file_error(h);
}
static void unsupported(void)
{
    notice("Command not implemented");
}
static void request_quit(void);
static int same(const char *a, const char *b)
{ while (*a && *a == *b) { a++; b++; } return *a == *b; }
static int spare(i123_sheet_t *next)
{
    int rc = i123_sheet_init(next,g_mem[1-g_bank],sizeof g_mem[0],SHEET_CELLS);
    return rc ? rc : i123_sheet_clone(&g_sheet,next);
}
static void changed(i123_sheet_t *next)
{
    /* Recalc the candidate bank BEFORE publishing it; failure keeps the old
     * worksheet. All command mutations use the same unsaved-work guard. */
    refresh_clock();
    if (i123_after_entry(&g_cx,next)) { notice("Not enough worksheet memory"); return; }
    g_sheet = *next; g_bank = 1-g_bank; g_dirty = 1; ready(); paint_all();
}
static void point_begin(void)
{
    g_rlen=0;g_range_text[0]=0;
    g_ac=g_pc=i123_cursor_col(&g_sheet);g_ar=g_pr=i123_cursor_row(&g_sheet);
    g_anchor=pointable()&&g_action!=A_GOTO&&!(g_action<=A_TRANS&&g_stage);
    paint_all();
}
static void prompt(int action, const char *text)
{
    if (action == A_GOTO) {
        g_goto_edit = 0;
        g_goto_left = i123_view_left(&g_sheet);
        g_goto_top = i123_view_top(&g_sheet);
    }
    g_action=action; g_stage=0; g_prompt=text; g_mode=M_RANGE; point_begin();
}
static int fill_scalar(const char *input,double *value)
{
    uint32_t len=slen(input),n=0,code_len=0;
    char text[ENTRY_MAX+2];uint8_t code[1024];i123_val_t v;
    int rc=i123_parse_value(input,len,value);
    if(!rc)return I123_OK;
    if((input[0]>='A'&&input[0]<='Z')||(input[0]>='a'&&input[0]<='z')||input[0]=='_'||input[0]=='<')text[n++]='+';
    for(uint32_t i=0;i<len;i++)text[n++]=input[i];
    text[n]=0;refresh_clock();
    uint16_t col=i123_cursor_col(&g_sheet),row=i123_cursor_row(&g_sheet);
    rc=i123_formula_compile_named(&g_sheet,text,n,col,row,code,sizeof code,&code_len);
    if(!rc)rc=i123_eval(&g_cx,&g_sheet,col,row,code,code_len,&v);
    if(rc||v.t!=I123_V_NUM||!(v.n>=-1e99&&v.n<=1e99))return I123_E_VALUE;
    *value=v.n;return I123_OK;
}
static void fill_error(const char *message)
{
    g_error=message;g_mode=M_NOTICE;
    paint_panel();paint_edit_line();paint_status();
}
static void range_accept(void)
{
    char addr[32]; const char *input=g_range_text; i123_rect_t r;
    i123_sheet_t next; int rc=I123_OK;uint32_t written=0;
    if (!g_rlen) { point_text(addr); input=addr; }
    if(g_action==A_FILL && g_stage>0 && g_stage<4) {
        double value;
        if(fill_scalar(input,&value)){fill_error("Invalid number input");return;}
        unsigned index=(unsigned)(g_stage-1);
        g_fill_defaults[index]=g_fill_values[index]=value;copy_text(g_fill_text[index],input);
        if(g_stage<3){g_stage++;g_prompt=g_stage==2?"Step: ":"Stop: ";point_begin();return;}
        g_stage=4;
        rc=spare(&next);
        if(!rc) {
            rc=i123_fill_progress(&next,g_from,g_fill_values[0],g_fill_values[1],g_fill_values[2],&written);
            /* Real FULLREF and protected captures preserve these prefixes. */
            if(!rc||((rc==I123_E_FULL||rc==I123_E_PROTECTED)&&written))changed(&next);
        }
        if(rc)fill_error(rc==I123_E_PROTECTED?"Protected cell":rc==I123_E_FULL?"Memory full":"Command refused");
        return;
    }
    if ((g_action==A_NAME && g_stage==0) || g_action==A_NAME_DELETE) {
        if (!g_rlen || g_rlen>15) { notice("Invalid range name"); return; }
        copy_text(g_named,input);
        if (g_action==A_NAME) { g_stage=1; g_prompt="Enter range: "; point_begin(); return; }
        rc=spare(&next); if (!rc) rc=i123_name_delete(&next,g_named);
    } else if (g_action==A_RANGE_WIDTH && g_stage) {
        double width;
        uint32_t len=0;while(input[len])++len;
        if(i123_parse_value(input,len,&width)||width<1||width>240||(int)width!=width) {
            /* Real width-range captures: error retains the prompt; Esc
             * restores its default rather than publishing any widths. */
            g_error="Invalid number input";g_mode=M_NOTICE;
            paint_panel();paint_status();return;
        }
        rc=spare(&next);
        for(uint32_t c=g_from.c0;!rc&&c<=g_from.c1;c++)
            rc=i123_set_colwidth(&next,(uint16_t)c,(uint8_t)width);
    } else if (g_action==A_WIDTH || g_action==A_GLOBAL_WIDTH || g_action==A_ITERATION ||
               (g_action==A_FORMAT && g_stage==0 && g_arg)) {
        double x;
        if (i123_parse_value(input,slen(input),&x) || x<0 || x>240 || (int)x!=x ||
            (g_action==A_FORMAT && x>15) || (g_action==A_ITERATION && (x<1||x>50)) ||
            ((g_action==A_WIDTH||g_action==A_GLOBAL_WIDTH)&&x<1)) { notice("Illegal number"); return; }
        if (g_action==A_FORMAT) { g_format=(uint8_t)(g_format+(uint8_t)x); if(g_top==I123_ROOT_WORKSHEET){rc=spare(&next);if(!rc){next.win1[WK1_W1_FMT]=g_format;changed(&next);}return;} g_stage=1; g_prompt="Enter range to format: "; point_begin(); return; }
        (void)width_undo();
        rc=spare(&next);
        if (!rc) {
            if(g_action==A_WIDTH) rc=i123_set_colwidth(&next,i123_cursor_col(&g_sheet),(uint8_t)x);
            if(g_action==A_GLOBAL_WIDTH) {next.win1[WK1_W1_WIDTH]=(uint8_t)x;next.win1[WK1_W1_WIDTH+1]=0;}
            if(g_action==A_ITERATION)next.calccount=(uint8_t)x;
        }
    } else {
        if (i123_range_parse(&g_sheet,input,&r)) {
            /* B11: an unusable GOTO address beeps, shows ERROR and the R2.2
             * message (123.RI 0x5ece, verbatim) on the status line, and leaves
             * the pointer where it was (mint keys 10_f5_bad/11_f5_bad_esc). */
            if(g_action==A_GOTO||g_action==A_FILL){(void)tbx_trap(TBX_BEEP,0,0);g_error="Invalid cell or range address";g_mode=M_NOTICE;paint_panel();paint_status();return;}
            notice("Invalid range"); return;
        }
        if(g_action==A_GOTO) {ready();go_to(r.c0,r.r0);return;}
        if(g_action==A_FILL) {
            g_from=r;copy_text(g_fill_range,input);g_stage=1;g_prompt="Start: ";
            point_begin();return;
        }
        if(g_action==A_RANGE_WIDTH) {
            g_from=r;g_stage=1;g_prompt="Select a width for range of columns (1..240): ";
            point_begin();return;
        }
        if(g_action<=A_TRANS && !g_stage) {
            g_from=r;g_stage=1;g_rlen=0;
            g_prompt=g_action==A_MOVE?"Enter range to move TO: ":"Enter range to copy TO: ";
            point_begin();return;
        }
        rc=spare(&next);
        if(!rc && g_action==A_RANGE_RESET) {
            for(uint32_t c=r.c0;!rc&&c<=r.c1;c++)rc=i123_set_colwidth(&next,(uint16_t)c,0);
        } else if(!rc && g_action<=A_TRANS) {
            rc=i123_transfer_rect_progress(&g_sheet,&next,g_from,r,g_action-1,&written);
        } else if(!rc && g_action==A_NAME)rc=i123_name_set(&next,g_named,r);
        else if(!rc && g_action==A_NAME_LABELS)rc=i123_name_labels(&next,r,g_dc,g_dr);
        else if(!rc && g_action==A_NAME_TABLE) {
            rc=i123_name_table_progress(&next,r.c0,r.r0,&written);
        }
        else if(!rc) {
            /* Real R2.2 protection case 31: Erase visits columns first. */
            for(uint32_t col=r.c0;!rc&&col<=r.c1;col++)for(uint32_t row=r.r0;!rc&&row<=r.r1;row++) {
                const i123_cell_t *c=i123_find(&next,(uint16_t)col,(uint16_t)row);
                uint8_t fmt=c?c->fmt:WK1_FMT_FRESH_CELL;
                /* Range Label, like Format, changes presentation even on
                 * protected cells (real R2.2 protection cases 22 and 32). */
                if(g_action==A_ERASE&&next.protec&&(fmt&128)) {rc=I123_E_PROTECTED;break;}
                /* Manual p. 10-3 (PDF 221): erase data, keep format/protection. */
                if(g_action==A_ERASE&&c) {
                    rc=i123_erase(&next,(uint16_t)col,(uint16_t)row);
                    if(!rc)rc=i123_set_cell_format(&next,(uint16_t)col,(uint16_t)row,fmt);
                }
                if(g_action==A_FORMAT)rc=i123_set_cell_format(&next,(uint16_t)col,(uint16_t)row,(fmt&128)|g_format);
                if(g_action==A_PROT||g_action==A_UNPROT)rc=i123_set_cell_format(&next,(uint16_t)col,(uint16_t)row,
                    g_action==A_PROT?fmt|128:fmt&127);
                if(g_action==A_LABEL&&c&&c->kind==I123_K_LABEL)next.pool[c->off]=(uint8_t)g_arg;
                if(!rc)written++;
            }
        }
    }
    if(rc==I123_E_PROTECTED) {
        /* The real Lotus captures retain allowed prefix writes on ERROR. */
        if(written)changed(&next);
        notice("Protected cell");return;
    }
    if(g_action==A_NAME_TABLE&&rc==I123_E_ARG) {
        /* R2.2 case 27 writes the last row, then errors on its terminator. */
        if(written)changed(&next);
        notice("Invalid cell or range address");return;
    }
    if(rc) {notice(rc==I123_E_FULL?"Not enough worksheet memory":"Command refused");return;}
    changed(&next);
}
static void menu_mode(void)
{ g_mode=g_depth==1&&g_top==I123_ROOT_FILE?M_FILE:g_depth==1&&g_top==I123_ROOT_QUIT?M_QUIT:M_MAIN; }
#include "files_ui.c"
static void menu_select(void)
{
    if(g_mode==M_REPLACE) {
        if(g_menu_index==0)ready();else write_sheet();return;
    }
    const i123_menu_level_t *lv=&i123_menu_levels[g_level];
    const i123_menu_item_t *it=&i123_menu_items[lv->first+g_menu_index];
    const char *nm=i123_menu_string(it->name);
    unsigned pick=it->action;
    if(g_depth==0)g_top=(int)pick;
    if(it->child!=65535) {
        if(g_depth>=12){notice("Menu nesting error");return;}
        g_levels[g_depth]=g_level;g_positions[g_depth]=(uint16_t)g_menu_index;g_actions[g_depth++]=it->action;
        g_level=it->child;g_menu_index=0;menu_mode();command_paint();return;
    }
    if(g_top==I123_ROOT_QUIT) {int yes=pick==1;ready();if(yes)request_quit();return;}
    if(g_depth==0 && (g_top==I123_ROOT_COPY||g_top==I123_ROOT_MOVE)) {prompt(g_top==I123_ROOT_COPY?A_COPY:A_MOVE,g_top==I123_ROOT_COPY?"Enter range to copy FROM: ":"Enter range to move FROM: ");return;}
    if(g_top==I123_ROOT_FILE && g_depth==1 && pick<=1) {g_mode=pick?M_SAVE:M_GET;g_nlen=0;g_name[0]=0;command_paint();return;}
    if(g_top==I123_ROOT_FILE) {
        if(g_depth==1&&same(nm,"Directory")){g_mode=M_DIRECTORY;g_nlen=0;g_name[0]=0;command_paint();return;}
        if(g_depth==2&&(g_actions[1]==MI_FILE_ERASE||g_actions[1]==MI_FILE_LIST)&&pick<4){file_front_start(g_actions[1]==MI_FILE_ERASE?0u:1u,pick);return;}
        if(g_depth==2&&g_actions[1]==MI_FILE_IMPORT&&same(nm,"Text")){file_front_start(2u,1u);return;}
    }
    if(same(nm,"Quit")) {ready();return;}
    if(g_top==I123_ROOT_DATA&&g_depth==1&&same(nm,"Fill")){prompt(A_FILL,"Enter fill range: ");return;}
    if(g_top==I123_ROOT_RANGE) {
        if(g_depth==1) {
            if(same(nm,"Erase")) {prompt(A_ERASE,"Enter range to erase: ");return;}
            if(same(nm,"Prot")||same(nm,"Unprot")) {prompt(same(nm,"Prot")?A_PROT:A_UNPROT,same(nm,"Prot")?"Enter range to protect: ":"Enter range to unprotect: ");return;}
            if(same(nm,"Value")||same(nm,"Trans")) {prompt(same(nm,"Value")?A_VALUE:A_TRANS,"Enter range to copy FROM: ");return;}
        }
        /* /Range Format (including Date and Time); supported formats only. */
        if(g_depth>=2 && g_actions[1]==MI_R_FORMAT) {
            if(g_depth==2) {
                static const uint8_t f[]={0x00,0x10,0x20,0x40,0x71,0x70,0x30,0,0x75,0x76,0x7f};
                g_format=f[pick];g_arg=pick<4||pick==6;
                prompt(A_FORMAT,g_arg?"Enter number of decimal places (0..15): ":"Enter range to format: ");return;
            }
            if(g_depth==3&&pick<3) {g_format=(uint8_t)(0x72+pick);g_arg=0;prompt(A_FORMAT,"Enter range to format: ");return;}
            if(g_depth==4&&pick<2) {g_format=(uint8_t)(0x77+pick);g_arg=0;prompt(A_FORMAT,"Enter range to format: ");return;}
        }
        if(g_depth==2&&g_actions[1]==MI_R_LABEL) {g_arg=pick==0?'\'':pick==1?'"':'^';prompt(A_LABEL,"Enter range of labels: ");return;}
        if(g_depth==2&&g_actions[1]==MI_R_NAME) {
            if(pick==0){prompt(A_NAME,"Enter name: ");return;}
            if(pick==1){prompt(A_NAME_DELETE,"Enter name to delete: ");return;}
            if(pick==3){i123_sheet_t next;if(spare(&next)){notice("Not enough worksheet memory");return;}i123_name_delete(&next,0);changed(&next);return;}
            if(pick==4){prompt(A_NAME_TABLE,"Enter range for table: ");return;}
        }
        if(g_depth==3&&g_actions[1]==MI_R_NAME&&g_actions[2]==MI_NAME_LABELS) {
            g_dc=pick==0?1:pick==2?-1:0;g_dr=pick==1?1:pick==3?-1:0;
            prompt(A_NAME_LABELS,"Enter label range: ");return;
        }
    }
    if(g_top==I123_ROOT_WORKSHEET) {
        if(g_depth==2&&g_actions[1]==MI_WS_GLOBAL&&same(nm,"Zero")) {
            g_zero_choice=0;g_mode=M_ZERO;command_paint();return;
        }
        if(g_depth==3&&g_actions[1]==MI_WS_COLUMN&&g_actions[2]==MI_COLUMN_RANGE) {
            prompt(pick==0?A_RANGE_WIDTH:A_RANGE_RESET,"Enter range for column width change: ");return;
        }
        if(g_depth>=3&&g_actions[1]==MI_WS_GLOBAL&&g_actions[2]==MI_G_FORMAT) {
            if(g_depth==3) {
                static const uint8_t f[]={0,0x10,0x20,0x40,0x71,0x70,0x30,0,0x75,0x76};
                g_format=f[pick];g_arg=pick<4||pick==6;
                if(g_arg){prompt(A_FORMAT,"Enter number of decimal places (0..15): ");return;}
            } else if(g_depth==4&&pick<3)g_format=(uint8_t)(0x72+pick);
            else if(g_depth==5&&pick<2)g_format=(uint8_t)(0x77+pick);
            else {unsupported();return;}
            i123_sheet_t next;if(!spare(&next)){next.win1[WK1_W1_FMT]=g_format;changed(&next);}return;
        }
        if(g_depth==3&&g_actions[1]==MI_WS_GLOBAL&&g_actions[2]==MI_G_LABEL) {
            i123_sheet_t next;if(!spare(&next)){next.labelfmt=(uint8_t)(pick==0?'\'':pick==1?'"':'^');changed(&next);}return;
        }
        if(g_depth==2&&g_actions[1]==MI_WS_ERASE) {
            if(pick==0){ready();return;}
            i123_sheet_t next;
            if (!i123_sheet_init(&next, g_mem[1-g_bank], sizeof g_mem[0], SHEET_CELLS)) {
                reset_fill_defaults();
                g_zero_len=0;g_zero[0]=0;
                g_current[0] = 0;
                uint32_t bank = g_bank;
                changed(&next);
                /* R2.2 T2 driver.log (fixtures/prompt-defaults): /Quit Yes
                 * after Erase ends at once; a fresh sheet holds no changes. */
                if (g_bank != bank) g_dirty = 0;
            }
            return;
        }
        if(g_depth==2&&g_actions[1]==MI_WS_COLUMN) {
            if(pick==0){prompt(A_WIDTH,"Enter column width (1..240): ");return;}
            if(pick==1){i123_sheet_t next;if(!spare(&next)){i123_set_colwidth(&next,i123_cursor_col(&g_sheet),0);changed(&next);}return;}
        }
        if(g_depth==2&&g_actions[1]==MI_WS_GLOBAL&&pick==MI_G_WIDTH){prompt(A_GLOBAL_WIDTH,"Enter global column width (1..240): ");return;}
        if(g_depth==3&&g_actions[1]==MI_WS_GLOBAL&&g_actions[2]==MI_G_RECALC) {
            if(pick==5){prompt(A_ITERATION,"Enter iteration count (1..50): ");return;}
            i123_sheet_t next;if(spare(&next)){notice("Not enough worksheet memory");return;}
            if(pick<3)next.calcorder=(uint8_t)(pick==2?255:pick);
            else next.calcmode=(uint8_t)(pick==3?255:0);
            changed(&next);return;
        }
        if(g_depth==3&&g_actions[1]==MI_WS_GLOBAL&&g_actions[2]==MI_G_PROTECTION) {
            i123_sheet_t next;if(spare(&next)){notice("Not enough worksheet memory");return;}
            next.protec=(uint8_t)(pick==0?255:0);changed(&next);return;
        }
    }
    unsupported();
}
static void menu_back(void)
{
    if(!g_depth) {ready();return;}
    g_depth--;g_level=g_levels[g_depth];g_menu_index=g_positions[g_depth];menu_mode();command_paint();
}
static void command_key(char ch, uint8_t vk)
{
    if(g_mode==M_BROWSE||g_mode==M_DIRECTORY||g_mode==M_FILE_ERASE){file_front_key(ch,vk);return;}
    if(g_mode==M_ZERO) {
        if(vk==VK_ESC||ch==27){menu_mode();command_paint();return;}
        if(vk==VK_LEFT||vk==VK_UP)g_zero_choice=(g_zero_choice+2)%3;
        else if(vk==VK_RIGHT||vk==VK_DOWN||ch==' ')g_zero_choice=(g_zero_choice+1)%3;
        else if(vk==VK_HOME)g_zero_choice=0;
        else {
            if(ch>='a'&&ch<='z')ch-=32;
            int selected=vk==VK_ENTER||ch=='\r';
            for(int i=0;i<3;i++)if(ch==ZERO_NAMES[i][0]){g_zero_choice=i;selected=1;}
            if(selected) {
                if(g_zero_choice==2) {
                    g_zero_edit=1;g_mode=M_EDIT;g_elen=g_zero_len;g_epos=g_elen;g_overwrite=0;
                    for(uint32_t i=0;i<=g_elen;i++)g_edit[i]=g_zero[i];
                    paint_panel();paint_edit_line();return;
                }
                g_zero_len=(uint32_t)g_zero_choice;g_zero[0]=g_zero_len?'"':0;g_zero[g_zero_len]=0;
                ready();paint_all();return;
            }
        }
        command_paint();return;
    }
    if(g_mode==M_NOTICE && g_error && g_action==A_RANGE_WIDTH && g_stage &&
       (vk==VK_ESC||ch==0x1b||vk==VK_ENTER||ch=='\r')) {
        g_error=0;g_mode=M_RANGE;g_rlen=0;g_range_text[0]=0;
        command_paint();paint_status();return;
    }
    if(ch==3 || vk==0x46) {ready();return;} /* Ctrl-Break/Ctrl-C */
    if(vk==VK_ESC||ch==0x1b) {
        if (g_mode == M_RANGE && g_action == A_GOTO) {
            /* R2.2 gotoesc1/2 and pointesc: erase EDIT, return to POINT,
             * then cancel the preview and restore the starting view. */
            if (g_goto_edit) {
                if (!g_rlen) g_goto_edit = 0;
                g_rlen = 0;
                g_range_text[0] = 0;
                command_paint();
            } else {
                ready();
                place(g_pc, g_pr, g_goto_left, g_goto_top);
            }
            return;
        }
        if(g_mode==M_RANGE&&!g_rlen&&g_anchor) {g_anchor=0;i123_set_cursor(&g_sheet,g_ac,g_ar);follow_pointer();paint_all();return;}
        if(slash_menu()){g_desc_offset=0;menu_back();return;}
        if(g_mode==M_SAVE&&g_quit_after_save){ready();return;}
        if(g_mode==M_GET||g_mode==M_SAVE||g_mode==M_RANGE){if(width_undo())paint_all();menu_mode();command_paint();return;}
        if(g_mode==M_REPLACE){g_mode=M_SAVE;g_nlen=0;command_paint();return;}
        ready();return;
    }
    /* R2.2 Reference p. 1-5: Enter or Esc clears a diagnostic. */
    if(g_mode==M_NOTICE||g_mode==M_GET_MISSING){if(vk==VK_ENTER||ch=='\r')ready();return;}
    if(g_mode==M_RANGE) {
        if(vk==VK_ENTER||ch=='\r'){range_accept();return;}
        if(vk==VK_BSPC||ch==8){if(g_rlen)g_rlen--;else if(pointable()) {g_anchor=0;i123_set_cursor(&g_sheet,g_pc,g_pr);follow_pointer();}}
        else if(ch=='.'&&!g_rlen&&pointable()) {g_anchor=1;g_ac=i123_cursor_col(&g_sheet);g_ar=i123_cursor_row(&g_sheet);}
        else if(ch>=' '&&ch<='~'&&g_rlen<sizeof g_range_text-1){
            if (g_action == A_GOTO) g_goto_edit = 1;
            g_anchor=0;g_range_text[g_rlen++]=ch;
        }
        else if((g_action==A_WIDTH||g_action==A_GLOBAL_WIDTH)&&!g_rlen&&(vk==VK_LEFT||vk==VK_RIGHT))
            width_step(vk==VK_RIGHT?1:-1);
        else if(vk==VK_UP||vk==VK_DOWN||vk==VK_LEFT||vk==VK_RIGHT) {
            int c=i123_cursor_col(&g_sheet),r=i123_cursor_row(&g_sheet);
            c+=vk==VK_RIGHT?1:vk==VK_LEFT?-1:0;r+=vk==VK_DOWN?1:vk==VK_UP?-1:0;
            if(c>=0&&c<256&&r>=0&&r<8192){i123_set_cursor(&g_sheet,(uint16_t)c,(uint16_t)r);follow_pointer();paint_all();}
        }
        g_range_text[g_rlen]=0;paint_all();return;
    }
    if(g_mode==M_GET||g_mode==M_SAVE) {
        if(vk==VK_ENTER||ch=='\r'){if(g_mode==M_GET)retrieve();else save();return;}
        if(vk==VK_BSPC||ch==8){if(g_nlen)g_nlen--;}
        else if(ch>=' '&&ch<='~') {
            if(g_nlen>=sizeof g_name-1){notice("File name too long");return;}
            g_name[g_nlen++]=ch;
        }
        g_name[g_nlen]=0;command_paint();return;
    }
    if (slash_menu() && (vk == VK_PGDN || vk == VK_PGUP)) {
        const i123_menu_item_t *it = &i123_menu_items[i123_menu_levels[g_level].first + g_menu_index];
        uint32_t len = slen(i123_menu_string(it->desc));
        if (len > cols()) {
            uint32_t width = cols() - DESC_HINT_WIDTH;
            uint32_t step = width / 2u, last = len - width;
            if (vk == VK_PGDN) {
                g_desc_offset += step;
                if (g_desc_offset > last) g_desc_offset = last;
            } else if (g_desc_offset) {
                g_desc_offset = ((g_desc_offset - 1u) / step) * step;
            }
            command_paint();
        }
        return;
    }
    g_desc_offset=0;
    uint32_t count=g_mode==M_REPLACE?2:i123_menu_levels[g_level].count;
    if(vk==VK_ENTER||ch=='\r'){menu_select();return;}
    if(vk==VK_LEFT||vk==VK_UP)g_menu_index=(g_menu_index+(int)count-1)%(int)count;
    else if(vk==VK_RIGHT||vk==VK_DOWN||ch==' ')g_menu_index=(g_menu_index+1)%(int)count;
    else if(vk==VK_HOME)g_menu_index=0;
    else {
        if(ch>='a'&&ch<='z')ch-=32;
        for(uint32_t i=0;i<count;i++) {
            const char *nm=g_mode==M_REPLACE?REPLACE_NAMES[i]:i123_menu_string(i123_menu_items[i123_menu_levels[g_level].first+i].name);
            if(nm[0]==ch){g_menu_index=(int)i;menu_select();return;}
        }
    }
    command_paint();
}

/* ---- entry ----------------------------------------------------------------- */
static int is_value_start(char ch)
{
    return (ch >= '0' && ch <= '9') || ch == '+' || ch == '-' || ch == '.' ||
           ch == '(' || ch == '@' || ch == '#' || ch == '$';
}

static int is_prefix(char ch)
{
    return ch == '\'' || ch == '"' || ch == '^' || ch == '\\' || ch == '|';
}

/* Store the entry in the current cell; 0 on success (back to READY). */
static int commit(void)
{
    uint16_t cc = i123_cursor_col(&g_sheet), cr = i123_cursor_row(&g_sheet);
    uint16_t top = i123_view_top(&g_sheet);
    const i123_cell_t *locked=i123_find(&g_sheet,cc,cr);
    g_error = 0;
    /* B02 review (initech-3s12): an ABSENT cell is the default 0xFF, bit 7
     * set -- protected under /WGP Enable unless /Range Unprot gave it a
     * BLANK (wk1-format.md Sec 4.1 / Format byte bit 7; manual p. 10-3). */
    if(g_sheet.protec&&((locked?locked->fmt:WK1_FMT_FRESH_CELL)&128)) {notice("Protected cell");return 1;}
    refresh_clock();
    /* EDIT completes as a label unless the entry starts like a value (p. 1-16:
     * the first character decides; mint keys 05 "'HelloX", 49 "HelloZ"). */
    int label = g_mode == M_LABEL || (g_mode == M_EDIT && !is_value_start(g_edit[0]));
    int number = 0;
    double x = 0.0;
    if (!label) {
        /* Reference p. 1-19: a leading dollar enters a number, independently
         * of its display format. Strip it only at the entry boundary, so
         * absolute references (+$A$1) keep their formula meaning. */
        uint32_t prefix = 0;
        /* Real NUMENTRY.WK1: $-12.34 / $+12.34 are numbers; -$ / +$
         * are refused. $A$1 remains a formula after numeric parsing fails. */
        if (g_elen > 1 && g_edit[0] == '$') prefix = 1;
        number = i123_parse_value(g_edit + prefix, g_elen - prefix, &x) == I123_OK;
    }
    /* A formula's string cache can exhaust memory after its cell was
     * written. Recalculate on the spare bank whenever that can happen. */
    int staged = (!label && !number) ||
                 (g_sheet.calcmode == WK1_DEF_CALCMODE && sheet_has_formula());
    int no_slot = !locked && g_sheet.ncells == g_sheet.cap;
    i123_sheet_t next;
    i123_sheet_t *sheet = staged ? &next : &g_sheet;
    uint32_t seed = g_cx.rand_state;
    int rc = staged ? spare(&next) : I123_OK;
    if (rc == I123_OK && label) {
        if (g_elen > 0u && is_prefix(g_edit[0]))
            rc = i123_set_label(sheet, cc, cr, (uint8_t)g_edit[0], g_edit + 1, g_elen - 1u);
        else
            rc = i123_set_label(sheet, cc, cr, sheet->labelfmt, g_edit, g_elen);
        if (rc == I123_OK) rc = i123_after_entry(&g_cx, sheet);
    } else if (rc == I123_OK && number) {
        rc = i123_set_number(sheet, cc, cr, x);
        if (rc == I123_OK) rc = i123_after_entry(&g_cx, sheet);
    } else if (rc == I123_OK) {
        rc = i123_enter_formula(&g_cx, sheet, cc, cr, g_edit, g_elen);
    }
    if (rc != I123_OK) {
        g_cx.rand_state = seed;
        /* R2.2 123.RI offsets 24300 and 24185. The native worksheet's
         * smaller cell array and byte pool exhaust independently. */
        if (rc == I123_E_FULL) {
            g_error = no_slot ? "Worksheet full" : "Memory full";
            (void)tbx_trap(TBX_BEEP, 0, 0);
        }
        g_mode = M_EDIT;   /* 1-2-3 beeps and drops into EDIT */
        g_epos = g_elen;
        g_overwrite = 0;
        paint_panel();
        paint_edit_line();
        if (g_error) paint_status();
        return 1;
    }
    if (staged) { g_sheet = next; g_bank = 1-g_bank; }
    g_dirty = 1;        /* initech-fvnj: a committed edit is unsaved work */
    g_mode = M_READY;
    g_elen = 0;
    g_edit[0] = '\0';
    if (sheet_has_formula()) paint_rows();          /* values may have moved */
    else if (cr >= top && cr < top + VIS_ROWS) paint_row((uint32_t)(cr - top));
    paint_pointer();
    paint_panel();
    paint_edit_line();
    paint_status();
    return 0;
}

/* CALC (F9): recalculate now (manual p. 12-32, PDF 276). */
static void calc_key(void)
{
    refresh_clock();
    if (i123_recalc(&g_cx, &g_sheet) != I123_OK) {
        notice("Not enough memory to recalculate");
        return;
    }
    paint_rows();
    paint_status();
}

static void move_by(int dc, int dr)
{
    uint16_t oc = i123_cursor_col(&g_sheet), orow = i123_cursor_row(&g_sheet);
    int nc = (int)oc + dc, nr = (int)orow + dr;
    if (nc < 0) nc = 0;
    if (nr < 0) nr = 0;
    if (nc >= (int)I123_MAX_COLS) nc = (int)I123_MAX_COLS - 1;
    if (nr >= (int)I123_MAX_ROWS) nr = (int)I123_MAX_ROWS - 1;
    here((uint16_t)nc, (uint16_t)nr);
}

/* PGDN / PGUP (manual p. 1-10: "one screen"): the pointer AND the window move
 * VIS_ROWS rows, the pointer keeping its place on screen (mint keys 12_pgdn
 * A1->A21 rows 21-40 on the 20-row DOS screen, 15_pgdn_mid A4->A24, 39 A20->
 * A40, 65 A25->A5); each clamps at row 1 (66: A7 with top 5 -> A1, top 1).
 * Near row 8192 the pointer stops on the last row (43_a8190_pgdn: A8190 ->
 * A8192, window unmoved). */
static void page_rows(int down)
{
    uint16_t c = i123_cursor_col(&g_sheet), r = i123_cursor_row(&g_sheet);
    uint16_t left = i123_view_left(&g_sheet), top = i123_view_top(&g_sheet);
    if (down) {
        if ((uint32_t)r + VIS_ROWS < I123_MAX_ROWS) { r = (uint16_t)(r + VIS_ROWS); top = (uint16_t)(top + VIS_ROWS); }
        else r = (uint16_t)(I123_MAX_ROWS - 1u);
    } else {
        r = (uint16_t)(r >= VIS_ROWS ? r - VIS_ROWS : 0);
        top = (uint16_t)(top >= VIS_ROWS ? top - VIS_ROWS : 0);
    }
    place(c, r, left, top);
}

/* TAB / SHIFT-TAB in READY (manual pp. 1-9/1-10: "right [left] one screen",
 * not one cell): the window moves by the columns it shows and the pointer
 * lands on its FIRST column (mint keys 16 A1->I1, 32 D1->I1, 63 H1->P1;
 * 18 Q1->I1, 36 K1->C1, 62 H1->A1; at IV, 41: no move). Authored where no
 * capture reaches: unequal widths count the columns now shown. */
static void page_cols(int right)
{
    uint32_t left = i123_view_left(&g_sheet), n = area_cols();
    if (right) left = left + n < I123_MAX_COLS ? left + n : I123_MAX_COLS - 1u;
    else left = left > n ? left - n : 0;
    place((uint16_t)left, i123_cursor_row(&g_sheet), (uint16_t)left, i123_view_top(&g_sheet));
}

/* R2.2 Reference p. 1-11 and fixtures/references: relative, absolute,
 * absolute row, absolute column, then relative. Two bits mark the axes. */
static unsigned next_form(unsigned form)
{
    static const uint8_t next[] = {3, 0, 1, 2};
    return next[form];
}

static int ref_letter(char ch)
{
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z');
}

static int ref_digit(char ch) { return ch >= '0' && ch <= '9'; }

static int ref_char(char ch)
{
    return ref_letter(ch) || ref_digit(ch) || ch == '$' || ch == '.' || ch == '_';
}

/* Rewrite one endpoint, preserving column spelling and leading zeroes. */
static uint32_t reference_form(const char *s, uint32_t n, char *out)
{
    uint32_t col = s[0] == '$', row = col, end, w = 0;
    while (row < n && ref_letter(s[row])) row++;
    if (row == col || row - col > 2) return 0;
    unsigned form = (col ? 1u : 0u) | (row < n && s[row] == '$' ? 2u : 0u);
    end = row + (form >> 1);
    uint32_t digits = end;
    while (end < n && ref_digit(s[end])) end++;
    if (end != n || end == digits) return 0;
    form = next_form(form);
    if (form & 1u) out[w++] = '$';
    while (col < row) out[w++] = s[col++];
    if (form & 2u) out[w++] = '$';
    while (digits < n) out[w++] = s[digits++];
    return w;
}

static void edit_absolute(void)
{
    if (!is_value_start(g_edit[0])) return;

    /* Take the last operand at or before the insertion point. Skip
     * operators and parentheses, but never scan through a string, a
     * function name, or a more recent non-reference operand. */
    uint32_t start = 0, end = 0;
    for (uint32_t p = 0; p < g_elen && p <= g_epos;) {
        if (g_edit[p] == '"') {
            end = start = p++;
            while (p < g_elen && g_edit[p++] != '"') {}
        } else if (g_edit[p] == '@' || ref_char(g_edit[p])) {
            start = p++;
            while (p < g_elen && ref_char(g_edit[p])) p++;
            end = p;
        } else p++;
    }
    if (start == end) return;

    char replacement[ENTRY_MAX + 5u];
    uint32_t sep = start;
    while (sep < end && g_edit[sep] != '.') sep++;
    uint32_t len = reference_form(g_edit + start, sep - start, replacement);
    if (!len) return;
    if (sep < end) {
        replacement[len++] = g_edit[sep++];
        if (sep < end && g_edit[sep] == '.') replacement[len++] = g_edit[sep++];
        uint32_t last = sep < end ? reference_form(g_edit + sep, end - sep, replacement + len) : 0;
        if (!last) return;
        len += last;
    }
    replacement[len] = '\0';
    i123_rect_t checked;
    if (i123_range_parse(&g_sheet, replacement, &checked) != I123_OK) return;

    uint32_t new_end = start + len, size = g_elen - end + new_end;
    if (size > ENTRY_LIMIT) { (void)tbx_trap(TBX_BEEP, 0, 0); return; }
    if (new_end > end) {
        for (uint32_t i = g_elen + 1u; i > end; i--) g_edit[i - 1u + new_end - end] = g_edit[i - 1u];
    } else {
        for (uint32_t i = end; i <= g_elen; i++) g_edit[new_end + i - end] = g_edit[i];
    }
    for (uint32_t i = 0; i < len; i++) g_edit[start + i] = replacement[i];
    g_elen = size;
    g_epos = g_epos + new_end >= end + start ? g_epos + new_end - end : start;
    paint_edit_line();
}

static uint32_t point_address(uint16_t col, uint16_t row, char *out)
{
    char address[8];
    i123_addr_text(col, row, address);
    uint32_t p = 0, n = 0;
    if (g_point.form & 1u) out[n++] = '$';
    while (ref_letter(address[p])) out[n++] = address[p++];
    if (g_point.form & 2u) out[n++] = '$';
    while (address[p]) out[n++] = address[p++];
    return n;
}

/* The point preview is only the tail of the pending formula. Its entry
 * cell and viewport are restored before accepting or cancelling it. */
static int point_preview(uint16_t col, uint16_t row)
{
    char tail[19];
    uint32_t n = 0;
    if (g_point.anchored) {
        n = point_address(g_point.anchor_col, g_point.anchor_row, tail);
        tail[n++] = '.';
        tail[n++] = '.';
    }
    n += point_address(col, row, tail + n);
    if (g_point.start + n > ENTRY_LIMIT) { (void)tbx_trap(TBX_BEEP, 0, 0); return 0; }
    for (uint32_t i = 0; i < n; i++) g_edit[g_point.start + i] = tail[i];
    g_elen = g_point.start + n;
    g_edit[g_elen] = '\0';
    g_mode = M_POINT;
    here(col, row);
    paint_rows();
    paint_edit_line();
    return 1;
}

static void point_end(int accept)
{
    if (!accept) {
        g_elen = g_point.start;
        g_edit[g_elen] = '\0';
    }
    g_mode = M_VALUE;
    place(g_point.col, g_point.row, g_point.left, g_point.top);
    if (g_point.anchored) paint_rows();
    paint_edit_line();
}

static int point_can_start(void)
{
    if (!g_elen || !is_value_start(g_edit[0])) return 0;
    if (g_mode == M_EDIT ? g_epos != g_elen : g_mode != M_VALUE) return 0;
    int quoted = 0;
    for (uint32_t i = 0; i < g_elen; i++) if (g_edit[i] == '"') quoted = !quoted;
    if (quoted) return 0;
    switch (g_edit[g_elen - 1u]) {
    case '+': case '-': case '*': case '/': case '^': case '=':
    case '<': case '>': case '(': case ',': case ';':
        return 1;
    default:
        return 0;
    }
}

static int point_key(char ch, uint8_t vk)
{
    int dc = (vk == VK_RIGHT) - (vk == VK_LEFT);
    int dr = (vk == VK_DOWN) - (vk == VK_UP);
    uint16_t c = i123_cursor_col(&g_sheet), r = i123_cursor_row(&g_sheet);
    if (dc || dr) {
        if (g_mode != M_POINT) {
            if ((g_mode == M_EDIT && dc) || !point_can_start()) return 0;
            g_point.start = g_elen;
            g_point.col = c; g_point.row = r;
            g_point.left = i123_view_left(&g_sheet); g_point.top = i123_view_top(&g_sheet);
            g_point.anchored = 0; g_point.form = 0;
        }
        int nc = c + dc, nr = r + dr;
        if (nc >= 0 && nc < (int)I123_MAX_COLS && nr >= 0 && nr < (int)I123_MAX_ROWS)
            (void)point_preview((uint16_t)nc, (uint16_t)nr);
        return 1;
    }
    if (g_mode != M_POINT) return 0;
    if (vk == VK_F4 && !ch) {
        unsigned old = g_point.form;
        g_point.form = next_form(old);
        if (!point_preview(c, r)) g_point.form = old;
    } else if (vk == VK_BSPC || ch == 8) {
        int anchored = g_point.anchored;
        g_point.anchored = 0;
        if (!point_preview(g_point.col, g_point.row)) g_point.anchored = anchored;
    } else if (ch == '.' && !g_point.anchored) {
        g_point.anchor_col = c; g_point.anchor_row = r; g_point.anchored = 1;
        if (!point_preview(c, r)) g_point.anchored = 0;
    } else if (vk == VK_ESC || ch == 27) {
        point_end(0);
    } else if (vk == VK_ENTER || ch == '\r' || (ch >= ' ' && ch <= '~')) {
        point_end(1);
        return 0;
    }
    return 1;
}

/* Complete the entry being typed or edited; 0 = READY now. An EDIT line
 * emptied (by Esc) completes as no entry: the cell keeps what it had (mint
 * keys 45/46 F2, Esc, Enter; 48 F2 on an empty cell, Enter). */
static int finish(void)
{
    if (g_mode == M_POINT) point_end(1);
    if (g_mode == M_EDIT && !g_elen) { g_mode = M_READY; paint_panel(); paint_edit_line(); return 0; }
    return commit();
}

/* EDIT (F2, manual p. 1-11): from READY, the current cell's contents go on
 * the edit line in EDIT mode (mint keys 02_f2 "'Hello", 44 "123", 47 empty);
 * in EDIT it switches to LABEL or VALUE by the entry's first character, and
 * while typing it switches to EDIT (p. 1-22 "Editing As You Type"). The
 * in-line keys follow pp. 1-22/1-23 and tests/fixtures/edit: the prefix is
 * editable, End reaches the insertion point after the last character, and
 * each new EDIT starts in insert mode. */
static void edit_key(void)
{
    if (g_mode == M_READY) {
        i123_cell_content(&g_sheet, i123_find(&g_sheet, i123_cursor_col(&g_sheet), i123_cursor_row(&g_sheet)),
                          g_edit, sizeof g_edit);
        g_elen = slen(g_edit);
        g_mode = M_EDIT;
    } else if (g_mode != M_EDIT) g_mode = M_EDIT;
    else if (g_elen) g_mode = is_value_start(g_edit[0]) ? M_VALUE : M_LABEL;
    g_epos = g_elen;
    g_overwrite = 0;
    paint_panel();
    paint_edit_line();
}

static void key(int32_t message, int32_t mods)
{
    char ch = (char)(message & 0xFF);
    uint8_t vk = (uint8_t)((message >> 8) & 0xFF);
    int mv = 0;   /* 1 Up 2 Down 3 Left 4 Right 5 PgUp 6 PgDn 7 Tab 8 Shift-Tab */

    if (ch==3 || vk==0x46) { if (g_mode == M_POINT) point_end(0); ready(); return; }
    if (g_mode == M_EDIT && g_error) {
        g_error = 0;
        paint_status();
        paint_edit_line();
        if (vk == VK_ENTER || ch == '\r' || vk == VK_ESC || ch == 27) return;
    }
    /* 123.RI 0x5a5a, verbatim; mint keys 06_f5_prompt (+ current address). */
    if (vk==VK_F5 && !ch && g_mode==M_READY) {prompt(A_GOTO,"Enter address to go to: ");return;}
    if (g_mode >= M_MAIN) { command_key(ch, vk); return; }
    if (!g_zero_edit && point_key(ch, vk)) return;
    if (vk == VK_F2 && !ch && !g_zero_edit) { edit_key(); return; }
    if (vk == VK_F4 && !ch && g_mode == M_EDIT && !g_zero_edit) { edit_absolute(); return; }

    if (g_mode == M_EDIT) {
        uint32_t step = (mods & FLAIR_EVT_MOD_CONTROL_KEY) ? 5u : 1u;
        if (vk == VK_LEFT || vk == VK_RIGHT || vk == VK_TAB ||
            vk == VK_HOME || vk == VK_END || vk == VK_INS || vk == VK_DEL ||
            vk == VK_BSPC || ch == 8) {
            if (vk == VK_HOME) g_epos = 0;
            else if (vk == VK_END) g_epos = g_elen;
            else if (vk == VK_INS) g_overwrite = !g_overwrite;
            else if (vk == VK_LEFT || (vk == VK_TAB && (mods & FLAIR_EVT_MOD_SHIFT_KEY))) {
                if (vk == VK_TAB) step = 5;
                g_epos = g_epos > step ? g_epos-step : 0;
            } else if (vk == VK_RIGHT || vk == VK_TAB) {
                if (vk == VK_TAB) step = 5;
                g_epos = g_epos+step < g_elen ? g_epos+step : g_elen;
            } else {
                uint32_t p = g_epos;
                if ((vk == VK_BSPC || ch == 8) && p) p = --g_epos;
                else if (vk == VK_BSPC || ch == 8) { paint_edit_line(); return; }
                if (p < g_elen) {
                    for (uint32_t i=p; i<g_elen; ++i) g_edit[i]=g_edit[i+1];
                    --g_elen;
                }
            }
            paint_edit_line(); return;
        }
        if (ch >= ' ' && ch <= '~') {
            if (g_elen >= ENTRY_LIMIT && !(g_overwrite && g_epos < g_elen)) {
                (void)tbx_trap(TBX_BEEP, 0, 0); return;
            }
            if (!g_overwrite || g_epos == g_elen) {
                for (uint32_t i=g_elen; i>g_epos; --i) g_edit[i]=g_edit[i-1];
                ++g_elen;
            }
            g_edit[g_epos++] = ch; g_edit[g_elen] = 0;
            paint_edit_line(); return;
        }
    }

    if(g_zero_edit) {
        if(vk==VK_ESC||ch==27) {
            if(!g_elen){g_zero_edit=0;g_mode=M_ZERO;}
            g_elen=g_epos=0;g_edit[0]=0;paint_panel();paint_edit_line();return;
        }
        if(vk==VK_ENTER||ch=='\r') {
            uint32_t offset=0;
            char p=g_edit[0];
            if(!g_elen||(p!='\''&&p!='"'&&p!='^'&&p!='\\')){g_zero[0]='"';offset=1;}
            g_zero_len=g_elen+offset;
            if(g_zero_len>ENTRY_MAX)g_zero_len=ENTRY_MAX;
            for(uint32_t i=offset;i<g_zero_len;i++)g_zero[i]=g_edit[i-offset];
            g_zero[g_zero_len]=0;ready();paint_all();return;
        }
        return;
    }
    if (ch == 0) {
        mv = vk == VK_UP ? 1 : vk == VK_DOWN ? 2 : vk == VK_LEFT ? 3 : vk == VK_RIGHT ? 4 :
             vk == VK_PGUP ? 5 : vk == VK_PGDN ? 6 : 0;
        if (vk == VK_F9 && g_mode == M_READY) { calc_key(); return; }
        if (vk == VK_HOME && g_mode == M_READY) { here(0, 0); return; }
    }
    if (vk == VK_TAB && ch == '\t') mv = (mods & FLAIR_EVT_MOD_SHIFT_KEY) ? 8 : 7;
    if (mv) {
        /* Typing, a pointer-movement key completes the entry and moves (p.
         * 1-16; mint keys 67 "abc" Tab -> I1, 68 "xyz" PgDn -> A21). In EDIT
         * only Up/Down/PgUp/PgDn complete (pp. 1-8/1-10, mint keys 49);
         * Left/Right/Tab have already moved the EDIT cursor above. */
        if (g_mode != M_READY && finish() != 0) return;   /* a bad value stays in EDIT */
        if (mv > 6) page_cols(mv == 7);
        else if (mv > 4) page_rows(mv == 6);
        else move_by(mv == 3 ? -1 : mv == 4 ? 1 : 0, mv == 1 ? -1 : mv == 2 ? 1 : 0);
        return;
    }
    if (vk == VK_ESC || ch == 0x1B) {
        if (g_mode != M_READY) {
            /* EDIT: Esc "Erases all characters in entry" (p. 1-23); Esc on the
             * empty line returns to READY, the cell unchanged (mint keys
             * 03_f2_esc1 / 04_f2_esc2; 51_bad_value_esc after a bad value). */
            if (g_mode != M_EDIT || !g_elen)
                g_mode = M_READY;
            g_elen = 0;
            g_epos = 0;
            g_edit[0] = '\0';
            paint_panel();
            paint_edit_line();
        }
        return;
    }
    if (g_mode == M_READY) {
        if (ch == '/' || ch == '<') { g_mode = M_MAIN; g_level=0;g_depth=0; g_menu_index = 0; command_paint(); return; }
        if (ch < ' ' || ch > '~') return;
        g_mode = is_value_start(ch) ? M_VALUE : M_LABEL;
        g_edit[0] = ch;
        g_elen = 1;
        g_edit[g_elen] = '\0';
        paint_panel();
        paint_edit_line();
        return;
    }
    if (vk == VK_ENTER || ch == '\r') {
        (void)finish();
        return;
    }
    if (vk == VK_BSPC || ch == 0x08) {
        if (g_elen > 0u) g_elen--;
        g_edit[g_elen] = '\0';
        paint_edit_line();
        return;
    }
    if (ch >= ' ' && ch <= '~') {
        /* Ref: manual pp. 1-16/1-17 cap; B13 brief specifies beep/ignore
         * for excess input. spec/cp_dialog.h supplies the speaker gate. */
        if (g_elen >= ENTRY_LIMIT) { (void)tbx_trap(TBX_BEEP, 0, 0); return; }
        g_edit[g_elen++] = ch;
        g_edit[g_elen] = '\0';
        paint_edit_line();
    }
}

/* ---- the mouse (B31, bead initech-umfi; astra audit L017) -------------------
 * A mouseDown in the worksheet area selects the visible cell under it. The
 * R2.2 manual is mouse-less: direct selection is the native document-window
 * expectation of the audit, AUTHORED (from memory, no local reference).
 * The screen it reads is pp. 1-3/1-4 (PDF 19/20): the control panel (lines
 * 0..2), the column letters in the top border, the row numbers in the left
 * border, the status line -- none of these selects anything. The cell comes
 * from THE geometry paint uses: the window's first column/row (Tab, PgDn,
 * GOTO and the arrows move it), per-column widths walked over area_cols()'s
 * WHOLE columns (paint_border's walk; B06: an oversized first column at its
 * visible width), VIS_ROWS rows; the blank strip right
 * of the last whole column selects nothing. Since B12 (bead initech-89rc)
 * those are THE GEOMETRY of the window's actual content, the same numbers
 * paint and pointer-follow use, so after a resize a click maps to what the
 * window now shows (a click on the moved-up status line selects nothing).
 * A click while an entry is typed or edited completes it first, as a
 * pointer-movement key does (manual p. 1-16, PDF 32: "simultaneously
 * complete the entry and move the cell pointer"); EDIT completes too
 * (AUTHORED: the click is not one of EDIT's in-line cursor keys); a value
 * that does not parse stays in EDIT and the pointer stays. Menus, prompts
 * and notices ignore clicks. */
static void cell_click(const tbx_event_t *ev)
{
    int32_t org = tbx_content_origin(g_win);
    int ch = (ev->whereh - (int16_t)org - X0) / CW - BORDER_W;
    int line = (ev->wherev - (org >> 16)) / CH - LINE_ROW0;
    uint16_t c = i123_view_left(&g_sheet), r = i123_view_top(&g_sheet);
    if (org < 0 || g_mode >= M_MAIN || ch < 0 || line < 0 || line >= (int)VIS_ROWS) return;
    r = (uint16_t)(r + line);
    if (r >= I123_MAX_ROWS) return;
    for (uint32_t n = area_cols(); n; n--, c++)
        if ((ch -= (int)vis_width(c)) < 0) {
            if (g_mode == M_READY || !finish()) here(c, r);
            return;
        }
}

/* ---- THE EXIT GUARD (bead initech-fvnj; astra audit L008) --------------------
 * Every user route out of the session comes HERE: File > Quit and its Ctrl-Q
 * (one TBX_EVT_MENU, spec/toolbox_gate.h Sec 6a), the window's close box (an
 * asking close box, TBX_GOAWAY_ASK -> TBX_EVT_GOAWAY, Sec 11) and /Quit Yes.
 * Unsaved work = a committed edit not yet in a file (g_dirty) OR an entry
 * still being typed (LABEL / VALUE / EDIT: the R2.2 modes in which keystrokes
 * are building a cell). A clean sheet ends at once -- through TBX_EXIT, the
 * normal teardown, never suppressed. Unsaved work asks with the Toolbox alert
 * (Sec 11), whose answer arrives as TBX_EVT_ALERT (quit_answer). If the
 * alert cannot be shown the session does NOT end (fail safe, CLAUDE.md, The constitution: a
 * refused question is never a silent discard) and the status line says so. */
static int entry_pending(void)
{
    return !g_zero_edit && (g_mode == M_LABEL || g_mode == M_VALUE || g_mode == M_EDIT || g_mode == M_POINT);
}

static void request_quit(void)
{
    if (!g_dirty && !entry_pending()) { (void)tbx_exit(0); return; }
    if (g_asking) return;
    if (tbx_alert(QUIT_TEXT, "Save", "Cancel", "Don't Save") != TBX_OK) {
        copy_text(g_status, "Quit cancelled: the save question could not be shown");
        panel_line(LINE_STATUS, g_status);
        return;
    }
    g_asking = 1;
    /* The answer needs more user events: keep a Finder Restart / Shut Down
     * waiting (Inside Macintosh VI Listing 6-8; outside a request a reply
     * changes nothing). tbx_app_event declines once the question is over. */
    g_quit_pending = 1;
    (void)tbx_quit_reply(TBX_QUIT_PENDING);
}

/* The alert's answer (spec Sec 11: 1 default = Save, 2 cancel, 3 other). The
 * shell has already repainted what the alert covered (updateEvt). Anything
 * but Save / Don't Save is Cancel: the safe reading. */
static void quit_answer(int32_t item)
{
    g_asking = 0;
    if (item == (int32_t)TBX_ALERT_OTHER) { g_quit_pending = 0; (void)tbx_exit(0); return; }   /* Don't Save: EXIT accepts */
    if (item != (int32_t)TBX_ALERT_DEFAULT) {
        return;      /* Cancel: the sheet, the mode and the typed entry stay */
    }
    /* Save. A pending entry is part of the work: store it first, exactly as
     * Enter would; a value that does not parse drops into EDIT (1-2-3's beep)
     * and the quit is off. Authored policy, no local reference. */
    if (entry_pending() && finish() != 0) return;
    /* THE /File Save flow of initech-tdnl.91, unchanged (the prompt offers the
     * current file; an existing file asks Cancel / Replace / Backup). Its
     * success ends the session (write_sheet); every other way out keeps it. */
    g_quit_after_save = 1;
    g_mode = M_SAVE; g_menu_index = 1; g_nlen = 0; g_name[0] = 0;
    command_paint();
}

/* ---- the application ------------------------------------------------------- */
int tbx_app_main(void)
{
    if (tbx_register() != TBX_OK) return 1;
    if (!file_session_start() ||
        i123_sheet_init(&g_sheet, g_mem[0], (uint32_t)sizeof g_mem[0], SHEET_CELLS) != I123_OK ||
        i123_calc_init(&g_cx_nest, g_nest_mem, (uint32_t)sizeof g_nest_mem, 16u, (i123_calc_t *)0) != I123_OK ||
        i123_calc_init(&g_cx, g_calc_mem, (uint32_t)sizeof g_calc_mem, SHEET_CELLS, &g_cx_nest) != I123_OK) {
        (void)tbx_exit(1);
        return 1;
    }
    g_cx.filename = g_current;
    {
        /* The x87 control word Initech 123 computes under (ADR-0009
         * Amendment DEC-01a Sec 4, settled by test-i123-formula): 0x037F,
         * the kernel's boot word -- all exceptions masked, 64-bit
         * significand, round to nearest. Loaded explicitly: the policy is
         * the application's. */
        static const uint16_t cw = 0x037Fu;
        __asm__ __volatile__ ("fldcw %0" : : "m"(cw));
    }
#ifdef I123_MENU_DISK
    /* Root-relative: the resource lives on the volume the Toolbox binds for
     * this application (the C: system disk), never on a mounted data volume. */
    int32_t mh=tbx_file_open("\\APPS\\123.MNU",TBX_FILE_READ_ONLY);
    uint32_t got=0;int32_t mn=0;
    if(mh>=0) {
        do {mn=tbx_file_read(mh,g_wk+got,(uint32_t)sizeof g_wk-got);if(mn>0)got+=(uint32_t)mn;}while(mn>0&&got<sizeof g_wk);
        if(tbx_file_close(mh)<0)mn=-1;
    }
    if(mh<0||mn<0||i123_menu_load(g_wk,got)) {(void)tbx_exit(1);return 1;}
#else
    i123_menu_init();
#endif
    (void)tbx_set_mbar(&mbar);
    /* initech-fvnj: the close box ASKS (spec Sec 11) -- the guard decides. */
    g_win = tbx_new_window(WIN_L, WIN_T, WIN_R, WIN_B, (int32_t)TBX_GOAWAY_ASK);
    if (g_win <= 0) {
        (void)tbx_exit(1);
        return 1;
    }
    (void)tbx_set_wtitle(g_win, "Initech 123");
    return 0;
}

void tbx_app_event(const tbx_event_t *ev)
{
    switch (ev->what) {
    case updateEvt:
        /* B12: the shell may have grown or shrunk the window since the last
         * update (MTE Listing 4-14 MyResizeWindow: adjust the contents to the
         * new size, then draw): re-read the content, keep the pointer in the
         * view it allows, then paint. */
        geometry();
        read_scroll();
        (void)follow_pointer();
        paint_all();
        break;
    case keyDown:
    case autoKey:
        key(ev->message, ev->modifiers);
        break;
    case mouseDown:
        cell_click(ev);
        break;
    case TBX_EVT_MENU:
        if (ev->message == TBX_MENU_WORD(MENU_FILE, ITEM_QUIT)) request_quit();
        break;
    case TBX_EVT_GOAWAY:
        request_quit();
        break;
    case TBX_EVT_ALERT:
        quit_answer(ev->message);
        break;
    default:
        break;
    }
    /* The question and its Save flow are over without EXIT: Cancel, Esc,
     * Replace > Cancel or a failed save. The worksheet stays open. */
    if (g_quit_pending && !g_asking && !g_quit_after_save) {
        g_quit_pending = 0;
        (void)tbx_quit_reply(TBX_QUIT_CANCEL);
    }
}
