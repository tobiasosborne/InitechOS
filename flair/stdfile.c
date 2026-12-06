/*
 * os/flair/stdfile.c -- FLAIR Standard File (SFGetFile) implementation
 * (first cut: the navigate/select/return logic).
 *
 *  (FLAIR Phase 4.5 -- SFGetFile first cut).
 * Ref:   stdfile.h (the full source provenance citation block: IM-I Standard File Package,
 *        the SFGetFile/SFReply model, tenant lifecycle, and the local building
 *        blocks os/flair/list.h + os/flair/dialog.h + os/initechdos/fat12.h).
 *        independent checks (oracle truth, never by-construction), language boundary (artifact
 *        C, freestanding, no libc), fail loudly, mutation checks (mutation-proven),
 *        deterministic output, ASCII source.
 *
 * THE FILE LIST IS BUILT ON THE REAL FlairList (os/flair/list.{c,h}): see
 * sf_rebuild_list below -- FlairList_init + FlairLAddRow + FlairLSetCell. We do
 * NOT reinvent a list; the List Manager is a reusable platform service.
 *
 * regression patches COVERAGE (mutation checks -- each patch must COMPILE and go RED):
 *
 *   return wrong cell patch
 *     FlairSF_doOpen returns the FIXED entry index 0 regardless of the actual
 *     selection. Oracle step 5 selects row 2 ("TPS.TXT") and expects doOpen to
 *     return "TPS.TXT"; the mutant returns entries[0] = "REPORT.DBF" -> RED.
 *
 *   no navigate patch
 *     FlairSF_navigate does NOT re-enumerate (it returns OK without pushing the
 *     path / rebuilding the list), leaving the PARENT list in place. Oracle
 *     step 3 navigates into "DATA" and expects count==2 / row 0 == "Q1.WKS";
 *     the mutant leaves count==3 / row 0 == "REPORT.DBF" -> RED.
 *
 *   cancel good patch
 *     FlairSF_doCancel sets reply.good = 1 instead of 0. Oracle step 6 expects
 *     good == 0 after Cancel -> RED.
 *
 * ARTIFACT code: freestanding, no libc, no malloc. <stdint.h>/<stddef.h> only
 * (via stdfile.h -> list.h). Dual-compiles for the host oracle and the
 * -m32 -ffreestanding -nostdlib kernel type-check.
 *
 * ASCII-clean. Deterministic.
 */
#include <stdint.h>
#include <stddef.h>

#include "stdfile.h"
#include "event_model.h"

/* --------------------------------------------------------------------------
 * Freestanding byte helpers -- no libc, no string.h.
 * -------------------------------------------------------------------------- */

/* sf_strlen: length of a NUL-terminated string, capped at `cap` (never reads
 * past the buffer; returns `cap` if no NUL is found within it). */
static int16_t sf_strlen(const char *s, int16_t cap)
{
    int16_t n = 0;
    while (n < cap && s[n] != '\0') {
        n++;
    }
    return n;
}

/* sf_bytecopy: copy n bytes src->dst (non-overlapping). */
static void sf_bytecopy(void *dst, const void *src, size_t n)
{
    uint8_t       *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    size_t         i;
    for (i = 0; i < n; i++) {
        d[i] = s[i];
    }
}

/* sf_byteset: set n bytes at dst to val. */
static void sf_byteset(void *dst, uint8_t val, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    size_t   i;
    for (i = 0; i < n; i++) {
        d[i] = val;
    }
}

/* sf_name_copy: copy a NUL-terminated 8.3 name into a FLAIR_SF_NAME_MAX buffer,
 * always NUL-terminating (truncation-safe; the source is always <= 12 chars by
 * the 8.3 contract, but we cap defensively -- bounds checking prevents overruns). */
static void sf_name_copy(char *dst, const char *src)
{
    int16_t i = 0;
    while (i < (int16_t)(FLAIR_SF_NAME_MAX - 1) && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

/* --------------------------------------------------------------------------
 * sf_rebuild_list -- load a page of directory entries into the FlairList.
 *
 * THIS is where the file list is built ON the real List Manager: FlairList_init
 * binds the list to the stored cellSize/rView, FlairLAddRow appends one row per
 * entry (auto single-column), and FlairLSetCell writes each 8.3 name into
 * column 0. selFlags is set to lOnlyOne so FlairLClick single-selects.
 *
 * Fail loud: an underlying FlairList op failing -> FLAIR_SF_ERR_LIST.
 * Returns FLAIR_SF_OK on success.
 * -------------------------------------------------------------------------- */
static int sf_rebuild_list(FlairStandardFile *sf, int16_t first)
{
    int16_t rows = (int16_t)(sf->count - first);
    int16_t i;
    int     r;

    if (rows > FLAIR_LIST_MAX_ROWS) rows = FLAIR_LIST_MAX_ROWS;
    FlairList_init(&sf->list, sf->cellSize, sf->rView);
    sf->list_top = first;

    /* Single-selection policy (mirror IM-I Standard File: one highlighted
     * item). FlairLClick consults selFlags & lOnlyOne to deselect others. */
    sf->list.selFlags = FLAIR_LSEL_ONLY_ONE;

    r = FlairLAddRow(&sf->list, rows, -1);
    if (r != FLAIR_LIST_OK) {
        return FLAIR_SF_ERR_LIST;
    }

    for (i = 0; i < rows; i++) {
        Cell    c;
        int16_t len;
        const char *name = sf->entries[first + i].name;
        c.h = 0;                     /* column 0 (single-column file list)       */
        c.v = i;                     /* row i                                    */
        len = sf_strlen(name, (int16_t)FLAIR_SF_NAME_MAX);
        r = FlairLSetCell(&sf->list, name, len, c);
        if (r != FLAIR_LIST_OK) {
            return FLAIR_SF_ERR_LIST;
        }
    }
    return FLAIR_SF_OK;
}

/* --------------------------------------------------------------------------
 * sf_sort -- the list is alphabetized: "The directory title ... is above the
 * alphabetized list of the directory's contents" (Macintosh System Software
 * User's Guide 6.0, p. 97, Directory dialog boxes). Upper and lower case
 * compare alike; folders and files are mixed. Stable insertion sort, so
 * equal names keep the provider's order. A FAT directory is in creation
 * order, so without this a newly saved file sat at the bottom of a long
 * list, out of view.
 * -------------------------------------------------------------------------- */
static int sf_name_before(const char *a, const char *b)
{
    int16_t i;
    for (i = 0; i < (int16_t)FLAIR_SF_NAME_MAX; i++) {
        char x = a[i], y = b[i];
        if (x >= 'a' && x <= 'z') x = (char)(x - 'a' + 'A');
        if (y >= 'a' && y <= 'z') y = (char)(y - 'a' + 'A');
        if (x != y) return (uint8_t)x < (uint8_t)y;
        if (x == '\0') return 0;
    }
    return 0;
}

static void sf_sort(FlairSFEntry *e, int n)
{
    int i, j;
    for (i = 1; i < n; i++) {
        FlairSFEntry t;
        sf_bytecopy(&t, &e[i], sizeof t);
        for (j = i; j > 0 && sf_name_before(t.name, e[j - 1].name); j--)
            sf_bytecopy(&e[j], &e[j - 1], sizeof t);
        sf_bytecopy(&e[j], &t, sizeof t);
    }
}

/* --------------------------------------------------------------------------
 * sf_enumerate -- call the provider for `path`, validate, and store into
 * sf->entries[]/sf->count. Fail loud: provider error ->
 * FLAIR_SF_ERR_PROVIDER; count > MAX -> FLAIR_SF_ERR_OVERFLOW.
 * Does NOT touch sf->path (the caller owns the path transition).
 * -------------------------------------------------------------------------- */
static int sf_enumerate(FlairStandardFile *sf, const char *path)
{
    /* A provider may fill part of its output before reporting an error or
     * overflow. Keep the displayed directory intact until enumeration succeeds. */
    FlairSFEntry pending[FLAIR_SF_MAX_ENTRIES];
    int n;
    sf_byteset(pending, 0, sizeof pending);
    n = sf->provider(path, pending, FLAIR_SF_MAX_ENTRIES, sf->user);
    if (n < 0) {
        return FLAIR_SF_ERR_PROVIDER;
    }
    if (n > (int)FLAIR_SF_MAX_ENTRIES) {
        return FLAIR_SF_ERR_OVERFLOW;
    }
    sf_sort(pending, n);
    sf_bytecopy(sf->entries, pending, (size_t)n * sizeof pending[0]);
    sf->count = (int16_t)n;
    return FLAIR_SF_OK;
}

/* --------------------------------------------------------------------------
 * sf_set_path / sf_child_path / sf_parent_path -- the "/"-rooted component
 * stack. Root is "/"; a child of "/" is "/NAME"; a child of "/DATA" is
 * "/DATA/NAME"; the parent of "/DATA/SUB" is "/DATA"; the parent of "/DATA" is
 * "/". Pure string math; fail loud on overflow.
 * -------------------------------------------------------------------------- */

/* sf_set_path: store `path` (NUL-terminated, length `len`) into sf->path. */
static void sf_set_path(FlairStandardFile *sf, const char *path, int16_t len)
{
    sf_bytecopy(sf->path, path, len);
    sf->path[len] = '\0';
    sf->path_len = len;
}

/* sf_child_path: write the child path (sf->path descended into `name`) into
 * `out` (capacity FLAIR_SF_PATH_MAX) and set *out_len. Returns FLAIR_SF_OK or
 * FLAIR_SF_ERR_PATH if it would overflow. */
static int sf_child_path(const FlairStandardFile *sf, const char *name,
                         char *out, int16_t *out_len)
{
    int16_t plen = sf->path_len;
    int16_t nlen = sf_strlen(name, (int16_t)FLAIR_SF_NAME_MAX);
    int16_t need;
    int16_t pos;

    /* "/" already ends in '/': child = path + name. Otherwise insert a '/'. */
    int needs_slash = (plen > 0 && sf->path[plen - 1] != '/');

    need = (int16_t)(plen + (needs_slash ? 1 : 0) + nlen); /* excludes NUL */
    if (need >= (int16_t)FLAIR_SF_PATH_MAX) {
        return FLAIR_SF_ERR_PATH;
    }

    pos = 0;
    sf_bytecopy(out + pos, sf->path, plen);
    pos = plen;
    if (needs_slash) {
        out[pos] = '/';
        pos = (int16_t)(pos + 1);
    }
    sf_bytecopy(out + pos, name, nlen);
    pos = (int16_t)(pos + nlen);
    out[pos] = '\0';
    *out_len = pos;
    return FLAIR_SF_OK;
}

/* sf_parent_path: write the parent of sf->path into `out` and set *out_len.
 * The root ("/") has no parent (returns the root unchanged). */
static void sf_parent_path(const FlairStandardFile *sf, char *out,
                           int16_t *out_len)
{
    int16_t plen = sf->path_len;
    int16_t last = -1;
    int16_t i;

    if (plen <= 1) {                 /* "/" or empty: already at the root        */
        out[0] = '/';
        out[1] = '\0';
        *out_len = 1;
        return;
    }

    for (i = 0; i < plen; i++) {
        if (sf->path[i] == '/') {
            last = i;
        }
    }
    if (last <= 0) {                 /* parent is the root                       */
        out[0] = '/';
        out[1] = '\0';
        *out_len = 1;
        return;
    }
    sf_bytecopy(out, sf->path, last);
    out[last] = '\0';
    *out_len = last;
}

/* Return the directory index of the selected row on the page, or -1. */
static int16_t sf_current_sel(const FlairStandardFile *sf)
{
    int16_t i;
    for (i = 0; i < sf->list.dataBounds.bottom; i++) {
        Cell c;
        c.h = 0;
        c.v = i;
        if (FlairLGetSelect(&sf->list, c) == 1) {
            return (int16_t)(sf->list_top + i);
        }
    }
    return -1;
}

/* ==========================================================================
 * Public API.
 * ========================================================================== */

int FlairSF_open(FlairStandardFile *sf, FlairSFEnumProc provider, void *user,
                 Cell cellSize, rgn_rect_t rView)
{
    int rc;

    if (!sf || !provider) {
        return FLAIR_SF_ERR_NULL;
    }

    /* Zero the record for a deterministic initial state. */
    sf_byteset(sf, 0, sizeof(*sf));

    sf->provider = provider;
    sf->user     = user;
    sf->cellSize = cellSize;
    sf->rView    = rView;

    /* Start at the root. */
    sf_set_path(sf, "/", 1);

    rc = sf_enumerate(sf, sf->path);
    if (rc != FLAIR_SF_OK) {
        return rc;
    }
    return sf_rebuild_list(sf, 0);
}

int16_t FlairSF_count(const FlairStandardFile *sf)
{
    if (!sf) {
        return 0;                    /* defensive (mirrors FlairLClick NULL guard)*/
    }
    return sf->count;
}

void FlairSF_select(FlairStandardFile *sf, int16_t index)
{
    int16_t i;
    Cell    c;

    if (!sf) {
        return;                      /* defensive NULL guard                     */
    }
    if (index < 0 || index >= sf->count) {
        return;                      /* out of range: select nothing             */
    }

    if (index < sf->list_top || index >= sf->list_top + sf->list.dataBounds.bottom) {
        int16_t first = (int16_t)(index / FLAIR_LIST_MAX_ROWS * FLAIR_LIST_MAX_ROWS);
        if (sf_rebuild_list(sf, first) != FLAIR_SF_OK) return;
    }
    /* Mirror lOnlyOne: clear every row on the page, then select the entry. */
    c.h = 0;
    for (i = 0; i < sf->list.dataBounds.bottom; i++) {
        c.v = i;
        FlairLSetSelect(&sf->list, 0, c);
    }
    c.v = (int16_t)(index - sf->list_top);
    FlairLSetSelect(&sf->list, 1, c);
}

int FlairSF_click(FlairStandardFile *sf, flair_point_t localPt)
{
    Cell hit;
    int  r;

    if (!sf) {
        return -1;                   /* defensive NULL guard                     */
    }

    /* FlairLClick applies lOnlyOne single-selection and reports the hit cell. */
    r = FlairLClick(&sf->list, localPt, &hit);
    if (r != 1) {
        return -1;                   /* miss                                     */
    }
    return sf->list_top + hit.v;
}

int FlairSF_navigate(FlairStandardFile *sf, int16_t index)
{
    char    child[FLAIR_SF_PATH_MAX];
    int16_t child_len;
    int     rc;

    if (!sf) {
        return FLAIR_SF_ERR_NULL;
    }
    if (index < 0 || index >= sf->count) {
        return FLAIR_SF_ERR_RANGE;   /* fail loud                        */
    }
    if (!sf->entries[index].is_dir) {
        return FLAIR_SF_ERR_NOTDIR;  /* navigate only descends into folders      */
    }

    /* Build the child path (used by both the canonical and mutant builds, so
     * the helper stays referenced -- the mutant must still COMPILE, mutation checks). */
    rc = sf_child_path(sf, sf->entries[index].name, child, &child_len);
    if (rc != FLAIR_SF_OK) {
        return rc;
    }

    /* Re-enumerate the child, then COMMIT (path + list) only on success so a
     * provider error leaves the parent view intact. */
    rc = sf_enumerate(sf, child);
    if (rc != FLAIR_SF_OK) {
        return rc;
    }
    sf_set_path(sf, child, child_len);
    return sf_rebuild_list(sf, 0);
}

int FlairSF_up(FlairStandardFile *sf)
{
    char    parent[FLAIR_SF_PATH_MAX];
    int16_t parent_len;
    int     rc;

    if (!sf) {
        return FLAIR_SF_ERR_NULL;
    }
    if (sf->path_len <= 1) {
        return FLAIR_SF_OK;          /* already at the root: no-op               */
    }

    sf_parent_path(sf, parent, &parent_len);
    rc = sf_enumerate(sf, parent);
    if (rc != FLAIR_SF_OK) {
        return rc;
    }
    sf_set_path(sf, parent, parent_len);
    return sf_rebuild_list(sf, 0);
}

void FlairSF_doOpen(FlairStandardFile *sf, FlairSFReply *reply)
{
    int16_t sel;

    if (!sf || !reply) {
        return;                      /* defensive NULL guard                     */
    }

    sel = sf_current_sel(sf);        /* canonical: read the List Manager state   */


    if (sel < 0 || sel >= sf->count) {
        /* Nothing selected: Open confirms nothing (IM-I: Open is disabled). */
        reply->good = 0;
        reply->fName[0] = '\0';
        reply->is_dir = 0;
        return;
    }

    if (sf->entries[sel].is_dir) {
        /* FOLDER-ON-OPEN (IM-I): navigate into it; do NOT confirm. Copy the
         * folder name FIRST (navigate overwrites entries[]). */
        sf_name_copy(reply->fName, sf->entries[sel].name);
        reply->is_dir = 1;
        reply->good   = 0;           /* not-yet-confirmed (we descended)         */
        /* doOpen is a void SFReply API. A failed descent therefore
         * returns the same explicit no-selection reply as Cancel,
         * preserving the transactional list/path in FlairSF_navigate. */
        if (FlairSF_navigate(sf, sel) != FLAIR_SF_OK) {
            reply->is_dir = 0;
            reply->fName[0] = '\0';
        }
        return;
    }

    /* FILE-ON-OPEN (IM-I): confirm with the chosen file's name. */
    sf_name_copy(reply->fName, sf->entries[sel].name);
    reply->is_dir = 0;
    reply->good   = 1;               /* SFReply.good = TRUE                      */
}

void FlairSF_doCancel(FlairStandardFile *sf, FlairSFReply *reply)
{
    (void)sf;
    if (!reply) {
        return;                      /* defensive NULL guard                     */
    }

    reply->good = 0;                 /* SFReply.good = FALSE on Cancel (IM-I)    */
    reply->fName[0] = '\0';
    reply->is_dir = 0;
}

/* Inside Macintosh: Files p. 3-6 uses TextEdit in StandardPutFile.
 * Mac OS 8.1 s8_sf_saveas_default.png shows the selected suggestion. */
static char sf_name_upper(uint8_t ch)
{
    return (char)(ch >= 'a' && ch <= 'z' ? ch - 'a' + 'A' : ch);
}

void FlairSFName_init(FlairSFName *field, const char *suggested)
{
    char name[FLAIR_SF_NAME_MAX];
    int16_t len = sf_strlen(suggested, FLAIR_SF_NAME_MAX - 1);
    for (int16_t i = 0; i < len; i++)
        name[i] = sf_name_upper((uint8_t)suggested[i]);
    FlairTE_init(&field->edit, 0, FLAIR_TE_JUST_LEFT);
    field->edit.crOnly = -1;
    FlairTESetText(&field->edit, name, len);
    field->edit.text[len] = '\0';
    field->anchor = 0;
    FlairTESetSelect(&field->edit, 0, len);
}

static void sf_name_move(FlairSFName *field, int16_t cursor, int extend)
{
    if (!extend) field->anchor = cursor;
    FlairTESetSelect(&field->edit, field->anchor, cursor);
}

void FlairSFName_click(FlairSFName *field, int16_t x, int extend)
{
    sf_name_move(field, FlairTEGetOffset(&field->edit, x, 0), extend);
}

void FlairSFName_selection(const FlairSFName *field, int16_t *left, int16_t *right)
{
    int16_t y;
    FlairTEGetPoint(&field->edit, field->edit.selStart, left, &y);
    FlairTEGetPoint(&field->edit, field->edit.selEnd, right, &y);
}

int FlairSFName_key(FlairSFName *field, uint32_t message, uint16_t modifiers)
{
    FlairTE *te = &field->edit;
    uint8_t ch = (uint8_t)message, key = (uint8_t)(message >> 8);
    int extend = (modifiers & FLAIR_EVT_MOD_SHIFT_KEY) != 0;
    int16_t cursor = field->anchor == te->selStart ? te->selEnd : te->selStart;

    if (modifiers & (FLAIR_EVT_MOD_CONTROL_KEY | FLAIR_EVT_MOD_CMD_KEY)) {
        if (sf_name_upper(ch) != 'A') return 0;
        field->anchor = 0;
        FlairTESetSelect(te, 0, te->teLength);
        return 1;
    }

    if (ch == 0 && key != 0x53u) {
        switch (key) {
        case 0x47: cursor = 0; break;                     /* Home */
        case 0x4F: cursor = te->teLength; break;          /* End */
        case 0x4B:
            if (!extend && te->selStart != te->selEnd) cursor = te->selStart;
            else if (cursor > 0) cursor--;
            break;
        case 0x4D:
            if (!extend && te->selStart != te->selEnd) cursor = te->selEnd;
            else if (cursor < te->teLength) cursor++;
            break;
        default: return 0;
        }
        sf_name_move(field, cursor, extend);
        return 1;
    }

    if (key == 0x53u && (ch == 0 || ch == 0x7fu)) {        /* Delete */
        if (te->selStart == te->selEnd && cursor < te->teLength)
            FlairTESetSelect(te, cursor, (int16_t)(cursor + 1));
        FlairTEDelete(te);
    } else if (ch == 0x08u) {
        FlairTEKey(te, (char)ch);
    } else if (ch > 0x20u && ch < 0x7Fu) {
        int unselected = te->teLength - (te->selEnd - te->selStart);
        if (unselected >= FLAIR_SF_NAME_MAX - 1) return 1;
        FlairTEKey(te, sf_name_upper(ch));
    } else {
        return 0;
    }
    field->anchor = te->selStart;
    te->text[te->teLength] = '\0';
    return 1;
}
