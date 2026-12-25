/* ASSIST: dBASE III PLUS 1.1's pull-down menus (GOLDEN-MASTER item 5).
 *
 * The menus build one command line above the status bar and hand it to the
 * program driver, as if it had been typed at the dot prompt; no command is
 * carried out here. Every position, colour and message is read off genuine
 * DBASE.EXE 1.1 (tests/xbase_prog_diff/screen-mint, forms-a01 to forms-a13).
 *   bar    : Left and Right change the menu, as does a menu's first letter;
 *            Home and End go to the first and last (a01). Up and Down go
 *            round the choices that can be used, PgUp and PgDn to the first
 *            and last. A choice that cannot be used is in the plain colour
 *            behind its first cell (a01).
 *   lists  : drives, files, fields and the rest open beside the menu, on the
 *            left where there is no room (a02, a08). A list shows 17 rows;
 *            Down past the last row moves it on by 17 (a11).
 *   search : field, operator, constant, then .AND., .OR. or the end (a04).
 *   scope  : the command's own default, ALL, NEXT, RECORD or REST (a03).
 *   run    : rows 1 to 21 are cleared and the output begins on row 21, with
 *            TALK in effect; an error shows its text alone (a05, a06).
 *            Commands with a screen of their own, USE, SET DEFAULT TO, SKIP
 *            and GOTO come straight back; the others wait for a key.
 *   leave  : Esc clears the page (a01); a program goes on after ASSIST (a09).
 *
 * The menus are overlay ASSIST. It returns before the command runs, so that
 * the command may load an overlay of its own; what must outlive the visit
 * (the open menu, the choice in each, the line) stands in A. */
#include <stdint.h>
#include "ibase/interp.h"
#include "ibase/eval.h"
#include "ibase/rt.h"
#include "ibase/pal.h"
#include "ibase/dbf.h"
#include "ibase/forms.h"
#include "ibase/set.h"
#include "ibase/workarea.h"
#include "ibase/help.h"
#include "ibase/ovl.h"

int proc_run(xb_interp *ip, const char *prg);
int assist_register(xb_interp *ip);

#define AS_CAP 254              /* a command line's longest text */

static struct {
    xb_interp *ip;
    ibase_pal_t *pal;
    dbf_table *tbl;             /* the selected area's table, or 0 */
    int menu, sel[8];           /* the open menu, the choice in each (item index) */
    int located;                /* a LOCATE has run: Continue can be used */
    int pause;                  /* the command's output waits for a key */
    int n;
    char cmd[AS_CAP + 2];
    /* the open action box: its left column, the parts used, the bar */
    int action, act_left, used, act;
    int fields_ok, one;         /* field list allowed; the default scope is NEXT 1 */
    int info;                   /* the field box's row */
    int mask;                   /* the field types a field list may take */
    char *files;                /* the file list, 13 bytes a name */
    int nfiles, error;
    uint8_t *picked;            /* fields used, or an index file's order */
    int npicked;
} A;

/* ---- the choices ---- */

enum { I_USE, I_QUIT,
       C_DBF, C_FRM, C_LBL,
       U_APPEND, U_EDIT, U_DISPLAY, U_BROWSE, U_REPLACE, U_DELETE, U_RECALL, U_PACK,
       P_SEEK, P_LOCATE, P_CONTINUE, P_SKIP, P_GOTO,
       R_LIST, R_DISPLAY, R_REPORT, R_LABEL, R_SUM, R_AVERAGE, R_COUNT,
       O_INDEX, O_SORT, O_COPY,
       M_DBF, M_FRM, M_LBL,
       T_DRIVE, T_COPY, T_DIR, T_RENAME, T_ERASE, T_STRUCT,
       I_FORMAT, I_QUERY, I_VIEW, C_SCR, C_VUE, C_QRY, M_SCR, M_VUE, M_QRY };

/* menu, a rule above it, what it is, its name, row 24, its command. */
typedef struct { uint8_t menu, rule, id; char name[20], help[72], cmd[18]; } as_item;
static IBASE_OVL_DATA(assist) const as_item as_items[] = {
    { 0, 0, I_USE,      "Database file",       "Select a database file.", "USE" },
    { 0, 1, I_FORMAT,   "Format for Screen",   "Select a screen design for updating with APPEND and EDIT.", "SET FORMAT TO" },
    { 0, 0, I_QUERY,    "Query",               "Select a query file to filter records in this database file.", "SET FILTER TO FILE" },
    { 0, 1, I_VIEW,     "View",                "Select a view to use.", "SET VIEW TO" },
    { 0, 1, I_QUIT,     "Quit InitechBase",    "Finish this session of ASSIST and QUIT InitechBase.", "QUIT" },
    { 1, 0, C_DBF,      "Database file",       "Create a database file structure.", "CREATE" },
    { 1, 0, C_SCR,      "Format",              "Create a screen design.", "CREATE SCREEN" },
    { 1, 0, C_VUE,      "View",                "Create a view file.", "CREATE VIEW" },
    { 1, 0, C_QRY,      "Query",               "Create a query to access specified records in this database file.", "CREATE QUERY" },
    { 1, 0, C_FRM,      "Report",              "Create a report layout.", "CREATE REPORT" },
    { 1, 0, C_LBL,      "Label",               "Create a label format.", "CREATE LABEL" },
    { 2, 0, U_APPEND,   "Append",              "Add new records to the bottom of this database file.", "APPEND" },
    { 2, 1, U_EDIT,     "Edit",                "Edit the contents of this database file, one record at a time.", "EDIT" },
    { 2, 0, U_DISPLAY,  "Display",             "Display the contents of this database file.", "DISPLAY" },
    { 2, 1, U_BROWSE,   "Browse",              "Edit the contents of this database file, several records at a time.", "BROWSE" },
    { 2, 0, U_REPLACE,  "Replace",             "Update the individual fields of this database file.", "REPLACE" },
    { 2, 1, U_DELETE,   "Delete",              "Mark specified records for deletion.", "DELETE" },
    { 2, 0, U_RECALL,   "Recall",              "Restore specified records marked for deletion.", "RECALL" },
    { 2, 0, U_PACK,     "Pack",                "Permanently erase records marked for deletion.", "PACK" },
    { 3, 0, P_SEEK,     "Seek",                "Search for an index key that matches the specified expression.", "SEEK" },
    { 3, 1, P_LOCATE,   "Locate",              "Search for the first record meeting a specified condition.", "LOCATE" },
    { 3, 0, P_CONTINUE, "Continue",            "Search for next record meeting the LOCATE condition.", "CONTINUE" },
    { 3, 1, P_SKIP,     "Skip",                "Position the file pointer by skipping records.", "SKIP" },
    { 3, 0, P_GOTO,     "Goto Record",         "Move the file pointer to a specific record number.", "GOTO" },
    { 4, 0, R_LIST,     "List",                "List the contents of this database file to the screen or printer.", "LIST" },
    { 4, 0, R_DISPLAY,  "Display",             "Display the contents of this database file.", "DISPLAY" },
    { 4, 0, R_REPORT,   "Report",              "Display this database file using an existing report layout.", "REPORT FORM" },
    { 4, 0, R_LABEL,    "Label",               "Display this database file using an existing label format.", "LABEL FORM" },
    { 4, 1, R_SUM,      "Sum",                 "Display the totals of the specified numeric fields.", "SUM" },
    { 4, 0, R_AVERAGE,  "Average",             "Display the averages of specified numeric fields.", "AVERAGE" },
    { 4, 0, R_COUNT,    "Count",               "Display the record count of this database file.", "COUNT" },
    { 5, 0, O_INDEX,    "Index",               "Create an index file to access records in a specified order.", "INDEX ON" },
    { 5, 0, O_SORT,     "Sort",                "Create a sorted database file.", "SORT ON" },
    { 5, 1, O_COPY,     "Copy",                "Copy records from one database file to another.", "COPY TO" },
    { 6, 0, M_DBF,      "Database file",       "Change the structure of this database file.", "MODIFY STRUCTURE" },
    { 6, 0, M_SCR,      "Format",              "Change the structure of an existing screen design.", "MODIFY SCREEN" },
    { 6, 0, M_VUE,      "View",                "Change the structure of an existing view file.", "MODIFY VIEW" },
    { 6, 0, M_QRY,      "Query",               "Change the structure of an existing query file.", "MODIFY QUERY" },
    { 6, 0, M_FRM,      "Report",              "Change the structure of an existing report layout.", "MODIFY REPORT" },
    { 6, 0, M_LBL,      "Label",               "Change the structure of an existing label format.", "MODIFY LABEL" },
    { 7, 0, T_DRIVE,    "Set drive",           "Change the default disk drive.", "SET DEFAULT TO" },
    { 7, 0, T_COPY,     "Copy file",           "Duplicate the contents of an existing file to create a new file.", "COPY FILE" },
    { 7, 0, T_DIR,      "Directory",           "Display the contents of a disk directory.", "DIR" },
    { 7, 0, T_RENAME,   "Rename",              "Rename an existing file.", "RENAME" },
    { 7, 0, T_ERASE,    "Erase",               "Remove an existing file from the disk directory.", "ERASE" },
    { 7, 0, T_STRUCT,   "List structure",      "Display the structure of this database file.", "DISPLAY STRUCTURE" }
};
#define AS_ITEMS ((int)(sizeof as_items / sizeof as_items[0]))
/* The menus' left and right columns, and their titles on the bar. */
static IBASE_OVL_DATA(assist) const uint8_t as_edge[8][2] = {
    {0,22}, {8,24}, {16,26}, {24,38}, {34,44}, {44,52}, {53,69}, {60,77} };
static IBASE_OVL_DATA(assist) const uint8_t as_title[8][2] = {
    {0,8}, {8,8}, {16,8}, {24,10}, {34,10}, {44,10}, {53,8}, {60,7} };
static IBASE_OVL_DATA(assist) const char as_bar[] =
    " Set Up  Create  Update  Position  Retrieve  Organize Modify Tools  ";
static IBASE_OVL_DATA(assist) const char as_letters[] = "SCUPROMT";

static IBASE_OVL_DATA(assist) const char as_nav[][80] = {
    "Move selection bar - \x18\x19. Select - \x11\xC4\xD9.  Leave menu - \x1B\x1A. Help - F1. Exit - Esc.",
    "Position selection bar - \x18\x19.  Select - \x11\xC4\xD9.  Leave menu - \x1B\x1A.",
    "Position selection bar - \x18\x19.  Select - \x11\xC4\xD9.",
    "Select a logical operator for the FOR clause.",
    "Select a logical operator for the WHILE clause.",
    "Enter new value.  Finish with \x11\xC4\xD9.",
    "Enter an expression.  F10 for a field menu.  Finish with \x11\xC4\xD9.",
    "Enter 'Y' or 'N'.",
    "Press any key to continue work in ASSIST.",
    "No files of the requested type are present.  Press any key to continue.",
    "Select a disk drive to search.",
    "Specify a file name.",
    "Select a file type.",
    "Select a comparison operator.",
    "Enter a constant for comparison.",
    "Select up to seven index files.  The first file selected is the master index.",
    "Specify whether the database file is indexed or not.",
    "Specify whether the output is to be printed or not." };
enum { N_MAIN, N_LEAVE, N_PICK, N_FOR, N_WHILE, N_VALUE, N_EXPR, N_YN, N_ANY, N_NONE,
       N_DRIVE, N_FILE, N_TYPE, N_COMPARE, N_CONST, N_INDEX, N_INDEXED, N_PRINT };

/* The lists: what a row says and, for some, row 24. */
enum { K_DRIVE, K_FILE, K_INDEX, K_FIELD, K_ACTION, K_SCOPE, K_OP, K_CONN, K_GOTO, K_TYPE };
static IBASE_OVL_DATA(assist) const uint8_t as_width[10] = { 6, 16, 23, 15, 28, 17, 31, 22, 11, 23 };
static IBASE_OVL_DATA(assist) const char as_action_text[5][28] = {
    "Execute the command", "Specify scope", "Construct a field list",
    "Build a search condition", "Build a scope condition" };
static IBASE_OVL_DATA(assist) const char as_action_help[5][68] = {
    "Perform the command displayed above the status bar.",
    "Select a range of records to process.",
    "Specify which fields to include in this retrieval.",
    "Specify the conditional limits of this command with a FOR clause.",
    "Specify the conditional limits of the scope with a WHILE clause." };
static IBASE_OVL_DATA(assist) const char as_scope_text[5][16] = {
    "Default scope", "ALL", "NEXT", "RECORD", "REST" };
static IBASE_OVL_DATA(assist) const char as_scope_help[6][80] = {
    "Process the default number of records.  Default for this operation is ALL.",
    "Process all records.",
    "Process a specified number of records beginning with the current record.",
    "Process a specific record.",
    "Process all records beginning with the current record.",
    "Process the default number of records.  Default for this operation is NEXT 1." };
static IBASE_OVL_DATA(assist) const char as_op_text[6][32] = {
    "=  Equal To", "<= Less Than or Equal To", "<  Less Than",
    ">  Greater Than", ">= Greater Than or Equal To", "<> Not Equal To" };
static IBASE_OVL_DATA(assist) const char as_conn_text[3][20] = {
    "No more conditions", "Combine with .AND.", "Combine with .OR." };
static IBASE_OVL_DATA(assist) const char as_goto_text[3][8] = { "TOP", "BOTTOM", "RECORD" };
static IBASE_OVL_DATA(assist) const char as_goto_help[3][56] = {
    "Position the file pointer to the top of the file.",
    "Position the file pointer to the bottom of the file.",
    "Position the file pointer to a specific record." };
static IBASE_OVL_DATA(assist) const char as_type_text[10][20] = {
    ".dbf Database Files", ".ndx Index Files", ".fmt Format Files", ".lbl Label Files",
    ".frm Report Files", ".txt Text Files", ".vue View Files", ".qry Query Files",
    ".scr Screen Files", ".*   All Files" };

static IBASE_OVL_DATA(assist) const char as_label[][48] = {
    "Enter a numeric value:",
    "Enter a character string (without quotes):",
    "Enter a date value:",
    "Enter an expression:",
    "Is the file indexed? [Y/N]",
    "Direct the output to the printer? [Y/N]",
    "Enter an index key expression:",
    "Enter the name of the file:",
    "Enter a number or a numeric expression:",
    "Enter '.T.', '.F.', or a logical expression:",
    "The HELP file is not available." };
enum { L_NUM, L_CHAR, L_DATE, L_SEEK, L_INDEXED, L_PRINT, L_KEY, L_NAME, L_NEXPR, L_LEXPR, L_NOHELP };
/* The advice above the index key and a file's name. */
static IBASE_OVL_DATA(assist) const char as_advice[2][4][50] = {
    { "The index key can be any character, numeric, or", "date expression involving one or more fields in",
      "the database file.  It is usually a single field.", "" },
    { "Enter a file name (consisting of up to 8", "letters or digits) followed by a period and",
      "a file name extension (consisting of up to 3", "letters or digits.)" } };

/* ---- drawing ---- */

#define AF IBASE_OVL_TEXT(assist)
static AF int as_len(const char *s) { int n = 0; while (s[n]) n++; return n; }
static AF void as_put(int r, int c, int a, const char *s, int n)
{
    A.pal->set_attr(A.pal, (uint8_t)a);
    A.pal->paint(A.pal, (uint8_t)r, (uint8_t)c, s, (uint32_t)n);
}
static AF void as_fill(int r, int c, int a, int ch, int n)
{
    char b[80];
    rt_memset(b, ch, (uint32_t)n);
    as_put(r, c, a, b, n);
}
static AF void as_cursor(int r, int c) { A.pal->paint(A.pal, (uint8_t)r, (uint8_t)c, "", 0); }
/* Row 23 or 24, centred: row 23's text in 0F, the blanks round it in 07. */
static AF void as_line(int r, const char *s)
{
    char b[80];
    int n = as_len(s), at = (80 - n) / 2;
    rt_memset(b, ' ', 80);
    rt_memcpy(b + at, s, (uint32_t)n);
    as_put(r, 0, 7, b, 80);
    if (r == 23) as_put(r, at, 0x0F, b + at, n);
}
/* A box, double or single, blank inside, all in 07. */
static AF void as_box(int r0, int c0, int r1, int w, int single)
{
    char b[80];
    int r;
    rt_memset(b, single ? 0xC4 : 0xCD, (uint32_t)w);
    b[0] = (char)(single ? 0xDA : 0xC9); b[w - 1] = (char)(single ? 0xBF : 0xBB);
    as_put(r0, c0, 7, b, w);
    b[0] = (char)(single ? 0xC0 : 0xC8); b[w - 1] = (char)(single ? 0xD9 : 0xBC);
    as_put(r1, c0, 7, b, w);
    rt_memset(b, ' ', (uint32_t)w);
    b[0] = b[w - 1] = (char)(single ? 0xB3 : 0xBA);
    for (r = r0 + 1; r < r1; r++) as_put(r, c0, 7, b, w);
}
/* One choice of w cells: highlighted, open to use, or (state 0) not. */
static AF void as_choice(int r, int c, int w, const char *text, int state)
{
    char b[80];
    int n = as_len(text);
    rt_memset(b, ' ', (uint32_t)w);
    rt_memcpy(b + 1, text, (uint32_t)n);
    as_put(r, c, state == 2 ? 0x78 : 0x0F, b, state ? w : 1);
    if (!state) as_put(r, c + 1, 7, b + 1, w - 1);
}
/* "Opt: k/n" on the bar while no table is open; with one the record stands
 * there (a01, a02). */
static AF void as_opt(int k, int n)
{
    char b[20];
    int p = 5;
    if (A.tbl) return;
    rt_memset(b, ' ', 19);
    rt_memcpy(b, "Opt: ", 5);
    if (!n) rt_memcpy(b + 5, "None", 4);
    else {
        if (k >= 100) b[p++] = (char)('0' + k / 100 % 10);
        if (k >= 10) b[p++] = (char)('0' + k / 10 % 10);
        b[p++] = (char)('0' + k % 10); b[p++] = '/';
        if (n >= 100) b[p++] = (char)('0' + n / 100 % 10);
        if (n >= 10) b[p++] = (char)('0' + n / 10 % 10);
        b[p] = (char)('0' + n % 10);
    }
    as_put(22, 46, 0x70, b, 19);
}
/* The command line so far; a long one shows its last 70 characters (a11). */
static AF void as_command(void)
{
    char b[80];
    int from = A.n > 70 ? A.n - 70 : 0;
    rt_memset(b, ' ', 80);
    if (A.n) {
        rt_memcpy(b, "Command: ", 9);
        rt_memcpy(b + 9, A.cmd + from, (uint32_t)(A.n - from));
    }
    as_put(21, 0, 7, b, 80);
}
/* Append to the command; 0 when it no longer fits a command line. */
static AF int as_add(const char *s, int n)
{
    if (A.n + n > AS_CAP) return 0;
    rt_memcpy(A.cmd + A.n, s, (uint32_t)n);
    A.n += n;
    A.cmd[A.n] = 0;
    as_command();
    return 1;
}
static AF int as_adds(const char *s) { return as_add(s, as_len(s)); }

/* ---- the bar and the menus ---- */

static AF int as_id(void) { return as_items[A.sel[A.menu]].id; }
static AF int as_usable(int id)
{
    wa_env *env = xb_interp_env(A.ip);
    switch (id) {
    case I_USE: case I_FORMAT: case I_QUERY: case I_VIEW: case M_SCR: case I_QUIT: case C_DBF: case T_DRIVE: case T_COPY: case T_DIR:
    case T_RENAME: case T_ERASE: return 1;
    case C_SCR: case C_VUE: case C_QRY: case C_FRM: case C_LBL: case M_VUE: return 1;
    case P_SEEK: return A.tbl && wa_master_order(env, wa_selected(env)) > 0;
    case P_CONTINUE: return A.tbl && A.located;
    }
    return A.tbl != 0;
}
/* The next choice of the open menu from i in direction d that can be used,
 * going round; the same one when there is no other. */
static AF int as_step(int i, int d)
{
    int k;
    for (k = 0; k < AS_ITEMS; k++) {
        i = (i + d + AS_ITEMS) % AS_ITEMS;
        if (as_items[i].menu == A.menu && as_usable(as_items[i].id)) return i;
    }
    return -1;
}
static AF int as_menu_top(void)
{
    int i = 0;
    while (as_items[i].menu != A.menu) i++;
    return i;
}
static AF int as_menu_bottom(void)
{
    int i, r = 2;
    for (i = 0; i < AS_ITEMS; i++) if (as_items[i].menu == A.menu) r += 1 + as_items[i].rule;
    return r;
}
/* The clock is painted when the time has changed since it was last on the
 * page, as the designers paint it (cmd/report.c lg_bar). */
static AF void as_clock(void)
{
    xb_ctx *x = xb_interp_ctx(A.ip);
    uint8_t h = 0, m = 0, s = 0;
    char t[12];
    uint32_t now;
    int i;
    if (A.pal->time) A.pal->time(A.pal, &h, &m, &s);
    now = (uint32_t)(0x1000000 | h << 16 | m << 8 | s);
    if (x->gen_clock == now) return;
    x->gen_clock = now;
    i = h % 12 ? h % 12 : 12;
    t[0] = (char)('0' + i / 10); t[1] = (char)('0' + i % 10); t[2] = ':';
    t[3] = (char)('0' + m / 10); t[4] = (char)('0' + m % 10); t[5] = ':';
    t[6] = (char)('0' + s / 10); t[7] = (char)('0' + s % 10); t[8] = ' ';
    t[9] = h < 12 ? 'a' : 'p'; t[10] = 'm';
    as_put(0, 68, 0x70, t, 11);
}
/* Rows 1 to 20: the menu, and the action box when it is open. */
static AF void as_page(void)
{
    int i, r = 2, c = as_edge[A.menu][0], w = as_edge[A.menu][1] - c + 1;
    for (i = 1; i < 21; i++) as_fill(i, 0, 7, ' ', 80);
    as_box(1, c, as_menu_bottom(), w, 0);
    for (i = 0; i < AS_ITEMS; i++) {
        if (as_items[i].menu != A.menu) continue;
        if (as_items[i].rule) as_fill(r++, c + 1, 7, 0xC4, w - 2);
        as_choice(r++, c + 1, w - 2, as_items[i].name,
                  !as_usable(as_items[i].id) ? 0 : i == A.sel[A.menu] ? 2 : 1);
    }
    if (!A.action) return;
    as_box(2, A.act_left, 8, 28, 0);
    for (i = 0; i < 5; i++)
        as_choice(3 + i, A.act_left + 1, 26, as_action_text[i],
                  A.used >> i & 1 ? 0 : i == A.act ? 2 : 1);
}
static AF int as_item_row(int item)
{
    int i, r = 1;
    for (i = 0; i <= item; i++)
        if (as_items[i].menu == A.menu) r += 1 + as_items[i].rule;
    return r;
}
static AF void as_item_line(void) { as_line(24, as_items[A.sel[A.menu]].help); }
/* The page with the bar on a menu's choice. */
static AF void as_main(void)
{
    int i, k = 0, n = 0;
    const uint8_t *t = as_title[A.menu];
    A.n = 0; A.cmd[0] = 0; A.action = 0;
    if (!as_usable(as_id())) {
        i = as_step(as_menu_top() + AS_ITEMS - 1, 1);
        A.sel[A.menu] = i < 0 ? as_menu_top() : i;
    }
    as_put(0, 0, 0x0F, as_bar, 68);
    as_put(0, t[0], 0x70, as_bar + t[0], t[1]);
    as_clock();
    as_page();
    as_command();
    for (i = 0; i < AS_ITEMS; i++)
        if (as_items[i].menu == A.menu && as_usable(as_items[i].id)) {
            n++;
            if (i <= A.sel[A.menu]) k++;
        }
    as_opt(k, n);
    as_line(23, as_nav[N_MAIN]);
    if (n) as_item_line(); else as_line(24, "");
    as_cursor(as_item_row(A.sel[A.menu]), as_edge[A.menu][0] + 1);
}
/* Where a list beside the menu begins. */
static AF int as_beside(int w)
{
    return A.menu < 6 ? as_edge[A.menu][1] + 1 : as_edge[A.menu][0] - w;
}
/* The row under the open boxes: a value or a field's description goes there. */
static AF int as_below(void)
{
    int r = as_menu_bottom();
    return (A.action && r < 8 ? 8 : r) + 1;
}

/* ---- lists ---- */

static AF int as_type_bit(char t)
{
    return t == 'C' ? 1 : t == 'N' ? 2 : t == 'D' ? 4 : t == 'L' ? 8 : 16;
}
static AF int as_open(int kind, int i)
{
    if (kind == K_FIELD) return !A.picked[i] && (as_type_bit(dbf_field(A.tbl, i)->type) & A.mask);
    if (kind == K_ACTION) return !(A.used >> i & 1);
    if (kind == K_SCOPE) return i != 1 || A.one;
    return 1;
}
static AF void as_name(char *b, const char *s) { rt_memcpy(b, s, (uint32_t)as_len(s) + 1u); }
static AF void as_text(int kind, int i, char *b)
{
    switch (kind) {
    case K_DRIVE: b[0] = (char)('A' + i); b[1] = ':'; b[2] = 0; return;
    case K_FILE: as_name(b, A.files + i * 13); return;
    case K_INDEX:
        rt_memset(b, ' ', 19); b[19] = 0;
        rt_memcpy(b, A.files + i * 13, (uint32_t)as_len(A.files + i * 13));
        if (A.picked[i] == 1) rt_memcpy(b + 13, "Master", 6);
        else if (A.picked[i]) { b[13] = '0'; b[14] = (char)('0' + A.picked[i]); }
        return;
    case K_FIELD: as_name(b, dbf_field(A.tbl, i)->name); return;
    case K_ACTION: as_name(b, as_action_text[i]); return;
    case K_SCOPE: as_name(b, as_scope_text[i]); return;
    case K_OP: as_name(b, as_op_text[i]); return;
    case K_CONN: as_name(b, as_conn_text[i]); return;
    case K_GOTO: as_name(b, as_goto_text[i]); return;
    default: as_name(b, as_type_text[i]);
    }
}
static AF void as_number(char *b, int end, int v)
{
    do { b[end--] = (char)('0' + v % 10); v /= 10; } while (v);
}
/* The description of field i (a03). */
static AF void as_field_info(int i)
{
    static IBASE_OVL_DATA(assist) const char head[] = "\xB3 Field Name           Type       Width  Decimal \xB3";
    static IBASE_OVL_DATA(assist) const char types[5][10] = { "Character", "Numeric", "Date", "Logical", "Memo" };
    const dbf_field_t *f = dbf_field(A.tbl, i);
    wa_env *env = xb_interp_env(A.ip);
    const char *alias = wa_alias(env, wa_selected(env));
    char b[50];
    int n, k = 0;
    if (A.info + 4 > 20) return;
    as_box(A.info, 15, A.info + 4, 50, 1);
    as_put(A.info + 1, 15, 7, head, 50);
    rt_memset(b, 0xC4, 50); b[0] = (char)0xC3; b[49] = (char)0xB4;
    as_put(A.info + 2, 15, 7, b, 50);
    rt_memset(b, ' ', 50); b[0] = b[49] = (char)0xB3;
    n = as_len(alias); if (n > 8) n = 8;
    rt_memcpy(b + 2, alias, (uint32_t)n); b[2 + n] = '-'; b[3 + n] = '>';
    rt_memcpy(b + 4 + n, f->name, (uint32_t)as_len(f->name));
    while (k < 4 && !(as_type_bit(f->type) >> k & 1)) k++;
    rt_memcpy(b + 23, types[k], (uint32_t)as_len(types[k]));
    as_number(b, 37, f->field_len);
    if (f->type == 'N' && f->dec_count) as_number(b, 44, f->dec_count);
    as_put(A.info + 3, 15, 7, b, 50);
}

#define AS_ROWS 17
/* A list of n rows in a box at (row, left), the bar on *sel. Enter: 1; Esc:
 * 0; Left or Right: 2 (only from a list whose key line offers it, and from
 * the action box). */
static AF int as_list(int kind, int row, int left, int n, int *sel)
{
    int w = as_width[kind], rows = n < AS_ROWS ? n : AS_ROWS;
    int top = 0, i, key, k, on, drawn = -1, was = -1;
    char text[32];
    int leave = kind == K_DRIVE || kind == K_FIELD || kind == K_INDEX || kind == K_ACTION ||
                kind == K_OP || kind == K_CONN;
    as_box(row, left, row + rows + 1, w, 0);
    for (i = *sel; i < n && !as_open(kind, i); i++) {}
    if (i >= n) for (i = 0; i < n - 1 && !as_open(kind, i); i++) {}
    *sel = i;
    while (*sel >= top + rows) top = top + rows + AS_ROWS <= n ? top + AS_ROWS : n - rows;
    for (;;) {
        if (top != drawn) {
            for (i = 0; i < rows; i++) {
                as_text(kind, top + i, text);
                as_choice(row + 1 + i, left + 1, w - 2, text,
                          top + i == *sel ? 2 : as_open(kind, top + i));
            }
            drawn = top;
        } else if (was != *sel) {
            if (was >= 0) {
                as_text(kind, was, text);
                as_choice(row + 1 + was - top, left + 1, w - 2, text, as_open(kind, was));
            }
            as_text(kind, *sel, text);
            as_choice(row + 1 + *sel - top, left + 1, w - 2, text, 2);
        }
        if (was != *sel) {
            for (i = k = on = 0; i < n; i++) if (as_open(kind, i)) { k++; if (i <= *sel) on++; }
            as_opt(on, k);
            if (kind == K_ACTION) as_line(24, as_action_help[*sel]);
            if (kind == K_SCOPE) as_line(24, as_scope_help[!*sel && A.one ? 5 : *sel]);
            if (kind == K_GOTO) as_line(24, as_goto_help[*sel]);
            if (kind == K_FIELD) as_field_info(*sel);
        }
        was = *sel;
        as_cursor(row + 1 + *sel - top, left + 1);
        key = ibase_get_read_key(A.pal);
        switch (key) {
        case -1: case IBASE_KEY_ESC: return 0;
        case IBASE_KEY_ENTER: return 1;
        case IBASE_KEY_LEFT: case IBASE_KEY_RIGHT: if (leave) return 2; break;
        case IBASE_KEY_DOWN: case IBASE_KEY_UP:
            i = *sel;
            do i = key == IBASE_KEY_DOWN ? (i + 1) % n : (i + n - 1) % n;
            while (i != *sel && !as_open(kind, i));
            if (i < top || i >= top + rows) {
                if (key == IBASE_KEY_DOWN) top = i < top ? 0 : top + AS_ROWS + rows <= n ? top + AS_ROWS : n - rows;
                else top = i >= top + rows ? n - rows : top >= AS_ROWS ? top - AS_ROWS : 0;
                while (i >= top + rows) top++;      /* a run of used rows was passed */
                while (i < top) top--;
            }
            *sel = i;
            break;
        case IBASE_KEY_PGDN:
            /* The window's last row, then the next window's (a11). */
            if (*sel == top + rows - 1 && top + rows < n) top = top + AS_ROWS + rows <= n ? top + AS_ROWS : n - rows;
            for (i = top + rows - 1; i > top && !as_open(kind, i); i--) {}
            if (as_open(kind, i)) *sel = i; else top = drawn;
            break;
        case IBASE_KEY_PGUP:
            if (*sel == top && top) top = top >= AS_ROWS ? top - AS_ROWS : 0;
            for (i = top; i < top + rows - 1 && !as_open(kind, i); i++) {}
            if (as_open(kind, i)) *sel = i; else top = drawn;
            break;
        }
    }
}

/* ---- values ---- */

/* The field at (row, col): w cells of a text of cap characters, which slides
 * when it is longer (an expression, a file's name). Enter: 1; Esc: 0;
 * F10, where a field menu is offered: 2. A field that is filled ends by itself
 * under SET CONFIRM OFF. */
static AF int as_edit(int row, int col, int w, int cap, char *buf, int *pos, int numeric, int f10)
{
    const set_state *ss = set_get_state(A.ip);
    int off = 0, n = as_len(buf), k, i;
    char b[80];
    for (;;) {
        if (*pos < off) off = *pos;
        if (*pos >= off + w) off = *pos - w + (*pos < cap);
        rt_memset(b, ' ', (uint32_t)w);
        for (i = 0; i < w && off + i < n; i++) b[i] = buf[off + i];
        as_put(row, col, 0x70, b, w);
        as_cursor(row, col + (*pos - off < w ? *pos - off : w - 1));
        k = ibase_get_read_key(A.pal);
        if (k < 0 || k == IBASE_KEY_ESC) return 0;
        if (k == IBASE_KEY_ENTER) return 1;
        if (k == IBASE_KEY_F10 && f10) return 2;
        switch (k) {
        case IBASE_KEY_LEFT: if (*pos) --*pos; break;
        case IBASE_KEY_RIGHT: if (*pos < n) ++*pos; break;
        case IBASE_KEY_HOME: *pos = 0; break;
        case IBASE_KEY_END: *pos = n; break;
        case IBASE_KEY_INS: (void)pal_insert(A.pal, !pal_insert(A.pal, -1)); break;
        case IBASE_KEY_BS: if (!*pos) break;
            --*pos;                                 /* fall through */
        case IBASE_KEY_DEL:
            if (*pos < n) { for (i = *pos; i < n; i++) buf[i] = buf[i + 1]; n--; }
            break;
        case 25: buf[0] = 0; n = *pos = 0; break;
        default:
            if (k < 32 || k > 126) break;
            if (numeric && !(k >= '0' && k <= '9') && k != '.' && k != '-' && k != '+') break;
            if (*pos < n && !pal_insert(A.pal, -1)) buf[*pos] = (char)k;
            else {
                if (n >= cap) break;
                for (i = ++n; i > *pos; i--) buf[i] = buf[i - 1];
                buf[*pos] = (char)k;
            }
            ++*pos;
            if (cap == w && *pos == cap && ss && !ss->confirm) return 1;
        }
    }
}
/* Drop the blanks around the text. */
static AF int as_trim(char *b)
{
    int n = as_len(b), i = 0;
    while (n && b[n - 1] == ' ') n--;
    b[n] = 0;
    while (b[i] == ' ') i++;
    if (i) { rt_memcpy(b, b + i, (uint32_t)(n - i)); b[n - i] = 0; }
    return n - i;
}
/* A box with one label and its field, centred under the menus. The text's
 * length, or -1 when the operator left it. */
static AF int as_value(int label, int w, int cap, int row, char *buf)
{
    int n = as_len(as_label[label]), bw = n + w + 5, left = (81 - bw) / 2, pos = 0;
    as_box(row, left, row + 2, bw, 0);
    as_put(row + 1, left + 2, label == L_SEEK ? 0x0F : 7, as_label[label], n);
    buf[0] = 0;
    as_line(23, as_nav[N_VALUE]);
    if (!as_edit(row + 1, left + 3 + n, w, cap, buf, &pos, label == L_NUM, 0)) return -1;
    if (label != L_CHAR) return as_trim(buf);
    for (n = as_len(buf); n && buf[n - 1] == ' '; ) buf[--n] = 0;
    return n;
}
/* [Y/N]: 1, 0, or -1 for Esc. */
static AF int as_ask(int label, int row, int left)
{
    int n = as_len(as_label[label]), k;
    as_box(row, left, row + 2, n + 8, 0);
    as_put(row + 1, left + 2, 7, as_label[label], n);
    as_fill(row + 1, left + 3 + n, 0x70, ' ', 3);
    as_line(23, as_nav[N_YN]);
    as_line(24, as_nav[label == L_INDEXED ? N_INDEXED : N_PRINT]);
    as_cursor(row + 1, left + 3 + n);
    k = ibase_get_read_key(A.pal);
    if (k < 0 || k == IBASE_KEY_ESC) return -1;
    return k == 'Y' || k == 'y';                /* any other key is No (a10) */
}
/* The boxes with the 4 lines of advice, or the one line of Create's. */
static AF int as_file_name(int advice, char *buf)
{
    int r = as_menu_bottom() + 1, i, pos = 0;
    as_box(r, 15, r + 2 + (advice ? 4 : 0), 52, 0);
    if (advice) for (i = 0; i < 4; i++, r++) as_put(r + 1, 17, 7, as_advice[1][i], as_len(as_advice[1][i]));
    as_put(r + 1, 17, 0x0F, as_label[L_NAME], 27);
    as_line(23, as_nav[N_VALUE]);
    as_line(24, as_nav[N_FILE]);
    buf[0] = 0;
    return as_edit(r + 1, 45, 20, 100, buf, &pos, 0, 0) ? as_trim(buf) : 0;
}

/* ---- files, drives and fields ---- */

static AF void as_free(void)
{
    if (A.files) A.pal->release(A.pal, A.files);
    if (A.picked) A.pal->release(A.pal, A.picked);
    A.files = 0; A.picked = 0; A.nfiles = 0; A.npicked = 0;
}
/* The drive's letter added to the command as " C:"; 0 when left. */
static AF int as_drive(void)
{
    int d = A.pal->curdrive ? A.pal->curdrive(A.pal) - 'A' : 2;
    char b[4] = " C:";
    if (d < 0 || d > 4) d = 2;
    as_line(23, as_nav[N_LEAVE]);
    as_line(24, as_nav[N_DRIVE]);
    if (as_list(K_DRIVE, 2, as_beside(6), 5, &d) != 1) return 0;
    b[1] = (char)('A' + d);
    as_page();
    return as_add(b, 3) ? b[1] : 0;
}
/* The files of the drive with the extension, in directory order. 0 when
 * there are none, after saying so. */
static AF int as_find(int drive, const char *ext)
{
    char pat[8] = "C:*.";
    pal_find f;
    int rc, n = 0, i;
    char *p;
    as_free();
    pat[0] = (char)drive;
    as_name(pat + 4, ext);
    for (rc = A.pal->find(A.pal, pat, &f); !rc && n < 2000; rc = A.pal->find(A.pal, 0, &f)) n++;
    if (n) {
        p = A.files = (char *)A.pal->acquire(A.pal, (uint32_t)n * 13u);
        if (!p) { A.error = 43; return 0; }
        for (rc = A.pal->find(A.pal, pat, &f); !rc && A.nfiles < n; rc = A.pal->find(A.pal, 0, &f), p += 13) {
            for (i = 0; i < 12 && f.name[i]; i++) p[i] = f.name[i] >= 'a' && f.name[i] <= 'z' ? (char)(f.name[i] - 32) : f.name[i];
            p[i] = 0;
            A.nfiles++;
        }
    }
    if (A.nfiles) return 1;
    as_line(23, as_nav[N_NONE]);
    as_cursor(23, 75);
    (void)ibase_get_read_key(A.pal);
    return 0;
}
/* A file of the drive put behind the command, without its extension when the
 * command supplies it. */
static AF int as_file(int drive, const char *ext)
{
    int i = 0, n = 0;
    const char *s;
    as_item_line();
    if (!as_find(drive, ext)) return 0;
    as_line(23, as_nav[N_PICK]);
    if (as_list(K_FILE, 2, as_beside(16), A.nfiles, &i) != 1) return 0;
    s = A.files + i * 13;
    while (s[n] && (ext[0] == '*' || s[n] != '.')) n++;
    as_page();
    return as_add(s, n);
}
/* Up to seven index files, the first the master (a02). */
static AF int as_indexes(int drive)
{
    int i = 0, k, n;
    const char *s;
    char b[16];
    if (!as_adds(" INDEX")) return 0;
    if (!as_find(drive, "NDX")) return 0;
    A.picked = (uint8_t *)A.pal->acquire(A.pal, (uint32_t)A.nfiles);
    if (!A.picked) { A.error = 43; return 0; }
    rt_memset(A.picked, 0, (uint32_t)A.nfiles);
    as_line(23, as_nav[N_LEAVE]);
    as_line(24, as_nav[N_INDEX]);
    while ((k = as_list(K_INDEX, 2, as_beside(23), A.nfiles, &i)) == 1) {
        if (!A.picked[i]) {
            s = A.files + i * 13;
            b[0] = A.npicked ? ',' : ' '; b[1] = ' ';
            for (n = 0; s[n] && s[n] != '.'; n++) b[n + 2] = s[n];
            if (!as_add(A.npicked ? b : b + 1, A.npicked ? n + 2 : n + 1)) return 0;
            A.picked[i] = (uint8_t)++A.npicked;
        }
        if (A.npicked == 7 || A.npicked == A.nfiles) break;
        i = (i + 1) % A.nfiles;
    }
    if (A.npicked) return 1;
    if (!k) return 0;
    A.n -= 6; A.cmd[A.n] = 0;                       /* none after all */
    return 1;
}
static AF int as_fields_start(int mask)
{
    int n = dbf_nfields(A.tbl), i, any = 0;
    as_free();
    A.mask = mask;
    A.picked = (uint8_t *)A.pal->acquire(A.pal, (uint32_t)n);
    if (!A.picked) { A.error = 43; return 0; }
    rt_memset(A.picked, 0, (uint32_t)n);
    for (i = 0; i < n; i++) any |= as_open(K_FIELD, i);
    return any;
}
/* One field from the list at the left edge: 1 with its number, 0, or 2. */
static AF int as_one_field(int *f)
{
    int k;
    as_line(23, as_nav[N_LEAVE]);
    k = as_list(K_FIELD, 2, 0, dbf_nfields(A.tbl), f);
    as_page();
    return k;
}
/* Fields joined by commas after `first`; each can be taken once. -1 when the
 * operator pressed Esc, else how many. */
static AF int as_field_list(const char *first, int mask)
{
    int i = 0, k, n = dbf_nfields(A.tbl), left;
    if (!as_fields_start(mask)) return 0;
    as_line(23, as_nav[N_LEAVE]);
    A.info = as_below();
    for (;;) {
        k = as_list(K_FIELD, 2, 0, n, &i);
        if (!k) return -1;
        if (k == 2) return A.npicked;
        if (!as_adds(A.npicked ? ", " : first) || !as_adds(dbf_field(A.tbl, i)->name)) return -1;
        A.picked[i] = 1; A.npicked++;
        for (left = 0, k = 0; k < n; k++) left += as_open(K_FIELD, k);
        if (!left) return A.npicked;
    }
}
static AF void as_expression_box(int label)
{
    int i;
    if (label != L_KEY) {
        i = as_len(as_label[label]);
        as_box(2, 28, 5, i + 4, 0);
        as_put(3, 30, 7, as_label[label], i);
        return;
    }
    as_box(7, 15, 12, 55, 0);
    for (i = 0; i < 3; i++) as_put(8 + i, 17, 7, as_advice[0][i], as_len(as_advice[0][i]));
    as_put(11, 17, 0x0F, as_label[L_KEY], 30);
}
/* An expression, with its field menu on F10. Its length, 0 when left. */
static AF int as_expression(int label, char *buf)
{
    int row = label == L_KEY ? 11 : 4, col = label == L_KEY ? 48 : label == L_NEXPR ? 39 : 42;
    int pos = 0, k, i, f = 0;
    buf[0] = 0;
    for (;;) {
        as_expression_box(label);
        as_line(23, as_nav[N_EXPR]);
        k = as_edit(row, col, 20, 100, buf, &pos, 0, 1);
        if (k != 2) return k ? as_trim(buf) : 0;
        if (!as_fields_start(15)) continue;
        A.info = as_id() == O_INDEX ? 13 : as_below();
        if (as_one_field(&f) == 1) {
            const char *s = dbf_field(A.tbl, f)->name;
            int n = as_len(s), m = as_len(buf);
            if (m + n <= 100) {
                for (i = m; i >= pos; i--) buf[i + n] = buf[i];
                rt_memcpy(buf + pos, s, (uint32_t)n);
                pos += n;
            }
        }
    }
}
/* ---- the parts of a command ---- */

/* A constant for field f, as a search or REPLACE takes it. */
static AF int as_constant(int f)
{
    const dbf_field_t *d = dbf_field(A.tbl, f);
    char b[104];
    int n, w = d->field_len > 30 ? 30 : d->field_len;
    if (d->type == 'C') {
        if (!as_adds(" '")) return 0;
        n = as_value(L_CHAR, w, d->field_len > 100 ? 100 : d->field_len, as_below(), b);
        return n >= 0 && as_add(b, n) && as_adds("'");
    }
    if (d->type == 'D') {
        if (!as_adds(" CTOD('")) return 0;
        n = as_value(L_DATE, 8, 8, as_below(), b);
        return n >= 0 && as_add(b, n) && as_adds("')");
    }
    n = as_value(L_NUM, w, w, as_below(), b);
    return n > 0 && as_adds(" ") && as_add(b, n);
}
/* FOR or WHILE: field, operator, constant, connector (a04). 0: given up, and
 * the clause is off the command. */
static AF int as_condition(int is_while)
{
    int start = A.n, f, i, more = 0, k;
    char op[4];
    for (;;) {
        f = 0;
        if (!as_fields_start(15)) break;
        A.info = as_below();
        if (as_one_field(&f) != 1) break;
        if (!as_adds(more ? " " : is_while ? " WHILE " : " FOR ") || !as_adds(dbf_field(A.tbl, f)->name)) break;
        if (dbf_field(A.tbl, f)->type != 'L') {
            i = 0;
            as_line(23, as_nav[is_while ? N_WHILE : N_FOR]);
            as_line(24, as_nav[N_COMPARE]);
            k = as_list(K_OP, 9, A.act_left, 6, &i);
            as_page();
            if (k != 1) break;
            op[0] = ' '; op[1] = as_op_text[i][0]; op[2] = as_op_text[i][1];
            if (!as_add(op, op[2] == ' ' ? 2 : 3) || !as_constant(f)) break;
            as_page();
        }
        i = 0;
        as_line(23, as_nav[N_PICK]);
        as_line(24, as_nav[N_FOR]);
        k = as_list(K_CONN, 9, A.act_left + 6, 3, &i);
        as_page();
        if (k != 1) break;
        if (!i) return 1;
        if (!as_adds(i == 1 ? " .AND." : " .OR.")) break;
        more = 1;
    }
    A.n = start; A.cmd[A.n] = 0;
    as_page();
    as_command();
    return 0;
}
static AF int as_scope(void)
{
    int i = 0, start = A.n, n;
    char b[16];
    as_line(23, as_nav[N_PICK]);
    if (as_list(K_SCOPE, 9, A.act_left + 11, 5, &i) == 1) {
        if (!i) return 1;
        if (as_adds(" ") && as_adds(as_scope_text[i])) {
            if (i == 1 || i == 4) return 1;
            n = as_value(L_NUM, 10, 10, 16, b);
            if (n > 0 && as_adds(" ") && as_add(b, n)) return 1;
        }
    }
    A.n = start; A.cmd[A.n] = 0;
    as_command();
    return 0;
}
/* The action box: 1 to carry the command out, 0 to go back to the menu. */
static AF int as_actions(int fields, int one)
{
    int done, i, start, id = as_id();
    A.action = 1; A.one = one; A.act = 0;
    A.used = fields ? 0 : 1 << 2;
    A.act_left = A.menu == 5 ? 16 : as_edge[A.menu][1] + 1;
    as_page();
    as_line(23, as_nav[N_PICK]);
    for (;;) {
        if (as_list(K_ACTION, 2, A.act_left, 5, &A.act) != 1) return 0;
        done = 0;
        start = A.n;
        switch (A.act) {
        case 0: return 1;
        case 1: done = as_scope(); break;
        case 2:
            done = as_field_list(id == O_COPY ? " FIELDS " : " ",
                                 id == R_SUM || id == R_AVERAGE ? 2 : 31) > 0;
            if (!done) { A.n = start; A.cmd[A.n] = 0; as_command(); }
            break;
        default: done = as_condition(A.act == 4);
        }
        if (done) A.used |= 1 << A.act;
        for (i = 0; i < 5; i++) {
            A.act = (A.act + 1) % 5;
            if (!(A.used >> A.act & 1)) break;
        }
        as_page();
    }
}
/* REPLACE: fields and their values, then the action box (a05). */
static AF int as_replace(void)
{
    char b[104];
    int f, k, any = 0, type, n;
    for (;;) {
        f = 0;
        if (!as_fields_start(15)) return 0;
        A.info = as_below();
        k = as_one_field(&f);
        if (k == 2 && any) return as_actions(0, 1);
        if (k != 1) return 0;
        type = dbf_field(A.tbl, f)->type;
        if (!as_adds(any ? ", " : " ") || !as_adds(dbf_field(A.tbl, f)->name) || !as_adds(" WITH")) return 0;
        if (type == 'N' || type == 'L') {
            n = as_expression(type == 'N' ? L_NEXPR : L_LEXPR, b);
            if (!n || !as_adds(" ") || !as_add(b, n)) return 0;
        } else if (!as_constant(f)) return 0;
        as_page();
        any = 1;
    }
}
/* " TO", the drive, and a new file's name. */
static AF int as_target(int to, int advice)
{
    char b[104];
    int n;
    if (to && !as_adds(" TO")) return 0;
    if (!as_drive()) return 0;
    n = as_file_name(advice, b);
    as_page();
    return n && as_add(b, n);
}

/* ---- the choices carried out ---- */

/* Build the command of the choice under the bar. 1 when it is complete. */
static AF int as_build(void)
{
    static IBASE_OVL_DATA(assist) const char ext[8][4] = { "DBF", "FRM", "LBL", "*", "FMT", "QRY", "VUE", "SCR" };
    int id = as_id(), d, i = 0, k, n;
    char b[104];
    A.pause = 0;
    A.n = 0;
    if (!as_adds(as_items[A.sel[A.menu]].cmd)) return 0;
    switch (id) {
    case I_USE:
        if (!(d = as_drive()) || !as_file(d, ext[0])) return 0;
        k = as_ask(L_INDEXED, 2, as_beside(34));
        as_page();
        return k == 1 ? as_indexes(d) : !k;
    case I_FORMAT: case I_QUERY: case I_VIEW:
        return (d = as_drive()) != 0 && as_file(d, ext[id == I_FORMAT ? 4 : id == I_QUERY ? 5 : 6]);
    case C_DBF: case C_SCR: case C_VUE: case C_QRY: case C_FRM: case C_LBL: return as_target(0, 0);
    case M_SCR: case M_VUE: case M_QRY: case M_FRM: case M_LBL:
        return (d = as_drive()) != 0 && as_file(d, ext[id == M_SCR ? 7 : id == M_VUE ? 6 : id == M_QRY ? 5 : id == M_FRM ? 1 : 2]);
    case U_REPLACE: A.pause = 1; return as_replace();
    case U_DISPLAY: case R_DISPLAY: A.pause = 1; return as_actions(1, 1);
    case U_DELETE: case U_RECALL: A.pause = 1; return as_actions(0, 1);
    case P_LOCATE: case R_COUNT: A.pause = 1; return as_actions(0, 0);
    case R_SUM: case R_AVERAGE: A.pause = 1; return as_actions(1, 0);
    case U_PACK: case P_CONTINUE: A.pause = 1; return 1;
    case P_SEEK:
        A.pause = 1;
        as_line(24, as_nav[N_CONST]);
        n = as_value(L_SEEK, 20, 100, as_below(), b);
        return n > 0 && as_adds(" ") && as_add(b, n);
    case P_SKIP:
        n = as_value(L_NUM, 11, 11, as_below(), b);
        return n >= 0 && (!n || (as_adds(" ") && as_add(b, n)));
    case P_GOTO:
        as_line(23, as_nav[N_PICK]);
        if (as_list(K_GOTO, 2, as_beside(11), 3, &i) != 1 || !as_adds(" ") || !as_adds(as_goto_text[i])) return 0;
        if (i < 2) return 1;
        n = as_value(L_NUM, 10, 10, as_below(), b);
        return n > 0 && as_adds(" ") && as_add(b, n);
    case R_REPORT: case R_LABEL:
        if (!(d = as_drive()) || !as_file(d, ext[id == R_REPORT ? 1 : 2])) return 0;  /* fall through */
    case R_LIST: case T_STRUCT:
        A.pause = 1;
        if (id != T_STRUCT && !as_actions(id == R_LIST, 0)) return 0;
        A.action = 0;
        as_page();
        as_command();
        k = as_ask(L_PRINT, as_menu_bottom() + 1, 17);
        return k == 1 ? as_adds(" TO PRINT") : !k;
    case O_INDEX:
        A.pause = 1;
        n = as_expression(L_KEY, b);
        as_page();
        return n && as_adds(" ") && as_add(b, n) && as_target(1, 1);
    case O_SORT:
        A.pause = 1;
        if (as_field_list(" ", 7) < 0) return 0;
        as_page();
        return as_target(1, 1);
    case O_COPY: A.pause = 1; return as_target(0, 1) && as_actions(1, 0);
    case T_DRIVE: return as_drive() != 0;
    case T_COPY: case T_RENAME:
        A.pause = 1;
        if (!(d = as_drive()) || !as_file(d, ext[3])) return 0;
        if (id == T_COPY) return as_target(1, 1);
        n = as_adds(" TO") ? as_file_name(1, b) : 0;
        return n && as_adds(" ") && as_add(b, n);
    case T_ERASE: A.pause = 1; return (d = as_drive()) != 0 && as_file(d, ext[3]);
    case T_DIR:
        A.pause = 1;
        if (!as_drive()) return 0;
        as_line(23, as_nav[N_PICK]);
        as_line(24, as_nav[N_TYPE]);
        if (as_list(K_TYPE, 2, as_beside(23), 10, &i) != 1) return 0;
        return as_adds("*") && as_add(as_type_text[i], i == 9 ? 2 : 4);
    }
    return 1;       /* QUIT, APPEND, EDIT, BROWSE, MODIFY STRUCTURE */
}
/* F1: InitechBase's own page on the choice under the bar (a01). */
static AF void as_help(void)
{
    char name[28], *page, *s;
    uint32_t len = 0;
    int i, n;
    rt_memcpy(name, "ASSIST ", 7);
    as_name(name + 7, as_items[A.sel[A.menu]].cmd);
    page = ibase_help_page(A.ip, name, &len);
    for (i = 1; i < 21; i++) as_fill(i, 0, 7, ' ', 80);
    as_line(23, as_nav[N_ANY]);
    if (!page) {
        as_box(2, 0, 4, 80, 1);
        as_put(3, 3, 7, as_label[L_NOHELP], as_len(as_label[L_NOHELP]));
    } else {
        /* The box fits its text, one blank row above and below (a01). */
        for (i = 0, s = page; s < page + len && i < 10; i++) s += as_len(s) + 1;
        as_box(2, 0, i + 5, 80, 1);
        for (i = 0, s = page; s < page + len && i < 10; i++, s += n + 1) {
            n = as_len(s);
            if (n) as_put(i ? i + 4 : 4, i ? 3 : 38 - n / 2, i ? 7 : 0x0F, s, n > 75 ? 75 : n);
        }
        A.pal->release(A.pal, page);
    }
    as_cursor(23, 60);
    (void)ibase_get_read_key(A.pal);
}

/* The overlay's entry: work the menus until a command is ready (1) or the
 * operator leaves (0). */
static AF int assist_ovl_entry(int k, xb_interp *ip, const char *args, int *ec)
{
    int key, i, was;
    wa_env *env = xb_interp_env(ip);
    (void)args;
    A.ip = ip; A.pal = xb_interp_pal(ip);
    if (k) {                                        /* a new ASSIST */
        A.menu = 0; A.located = 0;
        for (i = AS_ITEMS - 1; i >= 0; i--) A.sel[as_items[i].menu] = i;
    }
    ibase_status_repaint(ip);
    for (;;) {
        A.tbl = wa_table(env, wa_selected(env));
        as_main();
    again:
        key = ibase_get_read_key(A.pal);
        i = A.sel[A.menu];
        was = A.menu;
        switch (key) {
        case -1: case IBASE_KEY_ESC: return 0;
        case IBASE_KEY_LEFT: A.menu = (A.menu + 7) % 8; break;
        case IBASE_KEY_RIGHT: A.menu = (A.menu + 1) % 8; break;
        case IBASE_KEY_HOME: A.menu = 0; break;
        case IBASE_KEY_END: A.menu = 7; break;
        case IBASE_KEY_UP: i = as_step(i, -1); break;
        case IBASE_KEY_DOWN: i = as_step(i, 1); break;
        case IBASE_KEY_PGUP: i = as_step(as_menu_top() + AS_ITEMS - 1, 1); break;
        case IBASE_KEY_PGDN: i = as_step(as_menu_top(), -1); break;
        case IBASE_KEY_F1: if (as_usable(as_id())) as_help(); break;
        case IBASE_KEY_ENTER:
            if (!as_usable(as_id())) goto again;
            A.error = 0;
            i = as_build();
            as_free();
            if (A.error) { *ec = A.error; return -INTERP_ERR_NOMEM; }
            if (i) {
                for (i = 1; i < 25; i++) if (i != 22) as_fill(i, 0, 7, ' ', 80);
                as_cursor(21, 0);
                return 1;
            }
            i = -1;
            break;
        default:
            for (i = 0; i < 8 && as_letters[i] != (key >= 'a' && key <= 'z' ? key - 32 : key); i++) {}
            if (i == 8 || i == A.menu) goto again;
            A.menu = i;
            i = -1;
        }
        if (i >= 0 && as_items[i].menu == A.menu) A.sel[A.menu] = i;
        if (was != A.menu) A.sel[A.menu] = as_menu_top();   /* no menu keeps its place (a14) */
    }
}
IBASE_OVL_HEADER(assist, IBASE_OVL_ASSIST, assist_ovl_entry);

/* ---- resident: the command itself ---- */

/* Carry out the line as the dot prompt would, with TALK in effect; an error
 * shows its message alone. What stands after it (a05 to a08) waits for a key. */
static int assist_command(xb_interp *ip, const char *line, int pause)
{
    ibase_pal_t *p = xb_interp_pal(ip);
    xb_ctx *x = xb_interp_ctx(ip);
    static const char any[] = "Press any key to continue work in ASSIST.";
    char text[128];
    int rc, ec = 0, talk;
    x->screen_row = 21; x->screen_col = 0;
    p->set_attr(p, 0x07);
    (void)set_history_typed(ip, line, rt_strlen(line), &ec);
    talk = set_talk(ip, 1);
    x->error_tail = 0;
    rc = proc_run(ip, line);
    set_talk(ip, talk);
    x->dot_command = 1;
    if (rc == INTERP_RC_QUIT || rc == INTERP_RC_CANCEL) return rc;
    if (rc != INTERP_OK) {
        x->report_fault = 0;
        if (!x->message || !x->message((unsigned)ibase_last_error(ip), text, sizeof text)) text[0] = 0;
        xb_interp_output(ip, text, rt_strlen(text));
        if (ibase_last_error(ip) == 56) xb_interp_output(ip, x->full_name, rt_strlen(x->full_name));
        x->full_name[0] = 0;
        xb_interp_output(ip, "\r\n", 2);
        pause = 1;
    }
    /* Query with no database open asks for one; a name not given stays to be
     * read (a18). */
    if (rt_strncmp(line, "SET FILTER", 10) == 0 && !wa_table(xb_interp_env(ip), wa_selected(xb_interp_env(ip)))) pause = 1;
    if (pause) {
        /* The bar still shows the record from before the command (a02). */
        if (p->message) p->message(p, 19, 0x0F, any, sizeof any - 1u, 60);
        rc = p->conin_char(p);
        if (!rc) (void)p->conin_char(p);
        if (p->message) p->message(p, 0, 0, "", 0, 0);
    }
    return INTERP_OK;
}
static int assist_hook(void *user, xb_interp *ip, const char *verb, const char *args, int *ec)
{
    ibase_pal_t *p = xb_interp_pal(ip);
    xb_ctx *x = xb_interp_ctx(ip);
    char line[AS_CAP + 2], blank[80];
    uint8_t dot, status;
    int rc, first = 1, r;
    (void)user;
    if (!rt_kw_match(verb, "ASSIST")) return CMD_UNKNOWN;
    /* The menus need the console; a redirected session is refused (#16). */
    if (!p->paint || !p->conin_char || !p->acquire || !p->find || !pal_console_attached(p) || x->assist)
        return CMD_UNKNOWN;
    if (*args) { *ec = 36; return -INTERP_ERR_SYNTAX; }
    dot = x->dot_command; status = x->set_status;
    x->assist = 1; x->dot_command = 1; x->set_status = 1;
    for (;;) {
        rc = IBASE_OVL_CALL(IBASE_OVL_ASSIST, assist_ovl_entry, first, ip, "", ec);
        first = 0;
        if (rc != 1) break;
        rt_memcpy(line, A.cmd, sizeof line);
        rc = assist_command(ip, line, A.pause);
        if (rc) break;
        if (rt_strncmp(line, "LOCATE", 6) == 0) A.located = 1;
        if (rt_strncmp(line, "USE ", 4) == 0) A.located = 0;
    }
    x->assist = 0; x->dot_command = dot; x->set_status = status;
    p->set_attr(p, 0x07);
    rt_memset(blank, ' ', sizeof blank);
    for (r = 0; r < 25; r++) p->paint(p, (uint8_t)r, 0, blank, 80);
    x->screen_row = 0; x->screen_col = 0; x->screen_cleared = 1;
    p->paint(p, 0, 0, "", 0);
    ibase_status_repaint(ip);
    if (rc >= 0) *ec = 0;
    return rc;
}
int assist_register(xb_interp *ip)
{
    return xb_interp_add_cmd_hook(ip, assist_hook, (void *)0);
}
