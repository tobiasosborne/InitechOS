/*
 * os/flair/dialog.c -- FLAIR Dialog Manager (THE ARTIFACT).
 *
 * (Dialog Manager: ModalDialog, FILE COPY box, item lists)
 *
 * ERA AXIS: Mac OS 8 Platinum is the FLAIR BASE. The movable modal
 * delegates its title band to the Platinum chrome mechanism; retained dialog
 * manager semantics and dBoxProc geometry remain explicitly heritage-tagged.
 *
 * Freestanding artifact code. Implements the Dialog Manager (FLAIR Layer 3,
 * clipped Toolbox drawing): the modal FILE COPY box (film canon canon, PRD Sec 6.5), item
 * list management, Platinum dBoxProc frame drawing, ModalDialog cooperative
 * loop, and FindDialogItem hit-testing.
 *
 * FREESTANDING CONSTRAINTS:
 *   No libc (no stdio, stdlib, string.h). No malloc. No host OS calls.
 *   The dual-compile trick: freestanding on kernel; hosted for the oracle.
 *   Only <stdint.h> + <stddef.h> + local locked headers.
 *
 * REGRESSION PATCHES (mutation checks -- named mutants, oracle-proven):
 *   border patch       -- DrawDialog uses wrong border width (8 px
 *                                 instead of the sampled 3); oracle RED.
 *   alert slab patch      -- restore the pre-L023 7-px black slab.
 *   hit static patch   -- FindDialogItem + ModalDialog return statText
 *                                 items as enabled; oracle must go RED.
 *   filecopy msg patch -- FileCopyDialog uses a different (wrong)
 *                                 message string; oracle must go RED.
 *   titleless modal patch -- FileCopyDialog reverts to the OLD
 *                                 titleless dBoxProc chrome (no title bar)
 *                                 instead of the
 *                                 moveable titled modal; oracle must go RED
 *                                 (film canon, ).
 *   progress zero patch -- FileCopyDialog reverts the progress bar's
 *                                 initial value to 0 (the old bug) instead of
 *                                 FLAIR_CANON_FILECOPY_PROGRESS; oracle must
 *                                 go RED (film canon, ).
 *   MODAL_PASSTHROUGH          -- dispatch classification lets outside clicks
 *                                 reach FindWindow behind the modal; oracle RED
 *.
 *
 * DRAW MODEL:
 *   dBoxProc dialogs (the NewDialog default): black outline plus two raised
 *   bevel rows, the outer row tinted (controls.md Sec 6, L023).
 *   movableDBoxProc dialogs (the FILE COPY modal; ): a
 *   Platinum title band + a PLAIN 1-px frame (os/flair/chrome.h
 *   flair_draw_movable_dbox_chrome -- the SAME title-bar composer
 *   flair_draw_document_window uses; NOT a hand-rolled second chrome path).
 *   The movable modal's E7 content carries a white TL / C0 BR inset bevel;
 *   the titleless frame's inner bevel is white/B3 (controls.md Sec 6).
 *   Items are drawn in order: statText via text_draw
 *   (Chicago), ctrlItem via DrawControl. All drawing flows through the
 *   dialog's GrafPort and is clipped to visRgn INTERSECT clipRgn (clipped Toolbox drawing
 *   D-1/D-2 invariant).
 *
 * MODALDIALOG LOOP MODEL (clipped Toolbox drawing cooperative):
 *   Drains flair_raw_ring via WaitNextEvent in task context. Returns itemHit
 *   on: mouseDown in enabled non-statText item (after TrackControl), Return
 *   -> defaultItem, Escape -> cancelItem, filterProc returning non-zero.
 *   On sleepTicks==0 with empty ring returns itemHit=0 immediately.
 *
 * Ref: dialog.h (the full contract, source provenance citations, FLAIR_CANON_FILECOPY_MSG).
 *      spec/chrome_metrics.h (FLAIR_CHROME_DIALOG_BORDER = 7).
 *      os/flair/text.h (text_draw, FONT_CHICAGO).
 *      os/flair/control.h (DrawControl, TrackControl).
 *      os/flair/blitter.h (blitter_fill_rect_clipped).
 *      os/flair/surface.h (surface_fill_span, bitmap_t).
 *      os/flair/event.h (WaitNextEvent, EventRecord, flair_raw_ring_t).
 *      spec/event_model.h (mouseDown, keyDown, updateEvt, etc.).
 *      source provenance/2/3/4, explicit error handling/6/11/12.
 */
#include <stdint.h>
#include <stddef.h>

#include "dialog.h"
#include "progress_platinum.h"
#include "surface.h"          /* surface_fill_span (-Ios/flair)               */
#include "blitter.h"          /* blitter_fill_rect_clipped (-Ios/flair)       */
#include "text.h"             /* text_draw / text_measure / FONT_CHICAGO       */
#include "chrome.h"           /* flair_draw_movable_dbox_chrome (-Ios/flair)   */
#include "chrome_metrics.h"   /* FLAIR_CHROME_DIALOG_BORDER (-Ispec)           */
#include "window.h"           /* CalcDocContentRect (the live FILE COPY body)  */
#include "region_algebra.h"   /* region_contains_point (-Ispec)               */
#include "event_model.h"      /* flair_event_what_t, EventRecord (-Ispec)      */
#include "flair_look.h"       /* flair_look_pixel + FLAIR_PART_* (the seam)    */
#include "alert_icons.h"      /* FLAIR_ALERT_ICON_CAUTION (-Ispec/assets)      */

/* ---------------------------------------------------------------------------
 * FAIL-LOUD: dual panic (kernel infinite loop / hosted abort).
 * Mirrors window.c WIN_PANIC and control.c pattern exactly.
 * ------------------------------------------------------------------------- */
#if defined(__STDC_HOSTED__) && __STDC_HOSTED__ == 1
#  include <stdlib.h>   /* abort -- hosted only */
#  define DIALOG_PANIC(msg)  abort()
#else
#  define DIALOG_PANIC(msg)  do { for (;;) { } } while (0)
#endif

/* ---------------------------------------------------------------------------
 * PART NAMESPACE (C-8; the wctb-keyed roles the dialog draw names -- NOT colors)
 * Local aliases onto FLAIR_PART_* so the dialog frame/items read naturally.
 * dialog.c names a PART and resolves PART -> destination pixel through the ONE
 * policy seam flair_look_pixel.  No index, no color (the C-8 cut-line).
 * ------------------------------------------------------------------------- */
enum {
    DLG_BLACK     = FLAIR_PART_FRAME,    /* frame lines / borders               */
    DLG_WHITE     = FLAIR_PART_CONTENT,  /* sampled white highlight             */
    DLG_FACE      = FLAIR_PART_PLAT_FACE,/* sampled Platinum E7 content face     */
    DLG_SHADOW    = FLAIR_PART_PLAT_WELL,/* sampled Platinum C0 inset shadow     */
    DLG_DESKTOP   = FLAIR_PART_DESKTOP,  /* desktop background                  */
    DLG_TEXT_INK  = FLAIR_PART_TEXT,     /* text / static text foreground       */
    DLG_ALERT_LIGHT = FLAIR_PART_ALERT_LIGHT,
    DLG_ALERT_SHADOW = FLAIR_PART_ALERT_SHADOW,
    DLG_FRAME_SHADOW = FLAIR_PART_PLAT_FRAME_SHADOW
};

/* ---------------------------------------------------------------------------
 * PIXEL VALUE HELPER (C-8 policy seam; the ONE PART->pixel resolution)
 * ------------------------------------------------------------------------- */
/* dlg_px resolves a wctb-keyed PART to the destination pixel for this port's
 * depth via the ONE policy seam flair_look_pixel (os/flair/flair_look.h).
 * dialog.c names NO color and carries NO index->RGB switch (C-8). */
static uint32_t dlg_px(const GrafPort *port, int part)
{
    return flair_look_pixel(port, part);
}

/* ---------------------------------------------------------------------------
 * CLIPPING HELPER (verbatim pattern from control.c ctrl_in_clip)
 * clipped Toolbox drawing/D-2: ALL drawing clipped by visRgn INTERSECT clipRgn.
 * ------------------------------------------------------------------------- */
static int dlg_in_clip(const GrafPort *port, int x, int y)
{
    if (x < 0 || y < 0) {
        return 0;
    }
    if (port->visRgn != 0 &&
        !region_contains_point(port->visRgn, (int16_t)x, (int16_t)y)) {
        return 0;
    }
    if (port->clipRgn != 0 &&
        !region_contains_point(port->clipRgn, (int16_t)x, (int16_t)y)) {
        return 0;
    }
    return 1;
}

/* dlg_text -- a Chicago run CLIPPED like every other dialog primitive: the
 * Font Manager's text_draw_run under visRgn INTERSECT clipRgn (
 *; it was text_draw, which ignored the port's regions). */
static void dlg_text(GrafPort *port, int x, int y, const char *s,
                     uint32_t fg, uint32_t bg)
{
    text_clip_t k = { port->visRgn, port->clipRgn, 0, 0, 0, 0 };
    (void)text_draw_run(&port->portBits.bm, x, y, s, FONT_CHICAGO, 0u, fg, bg, &k);
}

/* cfill_dlg -- fill [x, x+w) on row y with PART `part`, clipped.
 * Mirrors cfill_ctrl in control.c: batches maximal in-clip runs into
 * surface_fill_span.  PART -> pixel resolution is the ONE policy seam
 * (dlg_px -> flair_look_pixel; C-8): dialog.c names a PART, never a color. */
static void cfill_dlg(GrafPort *port, int x, int y, int w, int part)
{
    if (w <= 0) {
        return;
    }
    uint32_t px = dlg_px(port, part);
    int run_start = -1;
    for (int i = 0; i <= w; i++) {
        int cx = x + i;
        int in = (i < w) ? dlg_in_clip(port, cx, y) : 0;
        if (in && run_start < 0) {
            run_start = cx;
        } else if (!in && run_start >= 0) {
            surface_fill_span(&port->portBits.bm,
                              (uint32_t)run_start, (uint32_t)y,
                              (uint32_t)(cx - run_start), px);
            run_start = -1;
        }
    }
}

/* crect_dlg -- fill solid rectangle [x0,x1) x [y0,y1) with PART `part`. */
static void crect_dlg(GrafPort *port, int x0, int y0, int x1, int y1, int part)
{
    for (int y = y0; y < y1; y++) {
        cfill_dlg(port, x0, y, x1 - x0, part);
    }
}

/* draw_dialog_content -- sampled Platinum content field.
 *
 * The body is `face` (E7, or white for the live FILE COPY) with a one-pixel
 * inset bevel: white top/left, C0 bottom/right. The surrounding dBox/movable frame supplies the black
 * bounding line. Ref:../system7-decomp/specs/sys8/controls.md Sec 1. */
static void draw_dialog_content(GrafPort *port,
                                int x0, int y0, int x1, int y1, int face)
{
    if (x1 <= x0 || y1 <= y0) {
        return;
    }
    crect_dlg(port, x0, y0, x1, y1, face);
    cfill_dlg(port, x0, y0, x1 - x0, DLG_WHITE);
    for (int y = y0; y < y1; y++) {
        cfill_dlg(port, x0, y, 1, DLG_WHITE);
    }
    if (y1 - y0 > 1) {
        cfill_dlg(port, x0 + 1, y1 - 1, x1 - x0 - 1, DLG_SHADOW);
    }
    if (x1 - x0 > 1) {
        for (int y = y0 + 1; y < y1; y++) {
            cfill_dlg(port, x1 - 1, y, 1, DLG_SHADOW);
        }
    }
}

/* ===========================================================================
 * FREESTANDING STRING HELPERS (no libc; mirror control.c pattern)
 * ===========================================================================*/
static uint32_t flair_strlen(const char *s)
{
    if (!s) {
        return 0;
    }
    uint32_t n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

static void flair_strlcpy_dlg(char *dst, const char *src, uint32_t dsz)
{
    if (dsz == 0 || !dst) {
        return;
    }
    uint32_t i = 0;
    if (src) {
        while (src[i] && i + 1 < dsz) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

/* flair_strcmp: reserved for future use (editText comparison, M5+). */
static int flair_strcmp(const char *a, const char *b)
    __attribute__((unused));
static int flair_strcmp(const char *a, const char *b)
{
    if (!a || !b) {
        return (a == b) ? 0 : (a ? 1 : -1);
    }
    while (*a && *b && *a == *b) {
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

/* ===========================================================================
 * HELPER: zero-fill a DialogRecord (no memset; freestanding)
 * ===========================================================================*/
static void dialog_zero(DialogRecord *dp)
    __attribute__((unused));
static void dialog_zero(DialogRecord *dp)
{
    uint8_t *p = (uint8_t *)dp;
    uint32_t n = (uint32_t)sizeof(DialogRecord);
    for (uint32_t i = 0; i < n; i++) {
        p[i] = 0;
    }
}

/* ===========================================================================
 * NewDialog / GetNewDialog
 * ===========================================================================*/
DialogPtr NewDialog(DialogRecord   *storage,
                    rgn_rect_t      bounds,
                    const char     *title,
                    DialogItem     *items,
                    uint16_t        itemCount,
                    uint16_t        defaultItem,
                    uint16_t        cancelItem,
                    WindowMgr      *wm,
                    region_t       *strucRgn,
                    region_t       *contRgn,
                    region_t       *updateRgn)
{
    if (!storage || !items || itemCount == 0 || !strucRgn || !contRgn || !updateRgn) {
        DIALOG_PANIC("NewDialog: NULL required argument (Rule 2)");
        return 0;
    }

    /* Zero the record. */
    dialog_zero(storage);

    /* Set up item list. */
    storage->items       = items;
    storage->itemCount   = itemCount;
    storage->defaultItem = defaultItem;
    storage->cancelItem  = cancelItem;
    storage->editField   = 0;
    storage->editBuf[0]  = '\0';
    storage->window_manager = wm;

    /* Set up the embedded WindowRecord.
     * Ref: IM-I Ch 6 -- the dialog window is dBoxProc variant with dialogKind.
     *      spec/window_record.h: dBoxProc=1, dialogKind=2. */
    WindowRecord *wr = &storage->window;
    region_set_empty(strucRgn);
    region_set_empty(contRgn);
    region_set_empty(updateRgn);
    wr->strucRgn = strucRgn;
    wr->contRgn = contRgn;
    wr->updateRgn = updateRgn;
    wr->port.portRect = bounds;

    if (wm) {
        /* Register with the Window Manager (adds to z-order list, sets up
         * strucRgn/contRgn from bounds, hilited=1, visible=1). */
        NewWindow(wm, wr, bounds, bounds, (int16_t)dialogKind,
                  (int16_t)dBoxProc, 0 /* no goAway for dialog */);
    } else {
        /* Standalone dialog (not in the full z-order): manually initialize
         * the WindowRecord fields that NewWindow would set. */
        wr->windowKind         = (int16_t)dialogKind;
        wr->windowDefProcVariant = (int16_t)dBoxProc;
        wr->visible            = 1;
        wr->hilited            = 1;
        wr->goAwayFlag         = 0;
        wr->spareFlag          = 0;
        wr->nextWindow         = 0;
        wr->refCon             = 0;
        wr->titleWidth         = 0;

        /* Initialize regions to cover bounds. */
        region_set_rect(strucRgn, bounds);
        region_set_rect(contRgn,  bounds);
        region_set_empty(updateRgn);

    }

    /* The ONE kernel-held title seam (D2-3 / future FLAIR_SETWTITLE).  wm may
     * be NULL for the documented standalone Dialog Manager construction. */
    SetWTitle(wm, wr, title);

    return storage;
}

DialogPtr GetNewDialog(DialogRecord *storage,
                       rgn_rect_t    bounds,
                       const char   *title,
                       DialogItem   *items,
                       uint16_t      itemCount,
                       uint16_t      defaultItem,
                       uint16_t      cancelItem,
                       WindowMgr    *wm,
                       region_t     *strucRgn,
                       region_t     *contRgn,
                       region_t     *updateRgn)
{
    /* Ref: IM-I Ch 6 "GetNewDialog" -- uses the same initialization as
     * NewDialog; the resource-fork distinction is deferred (PRD Sec 6.4). */
    return NewDialog(storage, bounds, title, items, itemCount,
                     defaultItem, cancelItem, wm,
                     strucRgn, contRgn, updateRgn);
}

/* ===========================================================================
 * DisposeDialog
 * ===========================================================================*/
void DisposeDialog(DialogPtr dp, WindowMgr *wm)
{
    if (!dp) {
        DIALOG_PANIC("DisposeDialog: NULL DialogPtr (Rule 2)");
        return;
    }
    if (wm) {
        DisposeWindow(wm, &dp->window);
    }
    /* Zero the record to invalidate it (safe to reuse storage). */
    dialog_zero(dp);
}

/* dlg_draw_icon -- an iconItem. Inside Macintosh Vol I
 * p. I-419: an alert's icon item names an ICON resource -- Stop 0, Note 1,
 * Caution 2. FLAIR carries ONE captured strike, FLAIR_ALERT_ICON_CAUTION
 * (spec/assets/alert_icons.h, transcribed from the mint-008 Empty Wastebasket
 * alert); Stop and Note have no local golden, so they draw nothing rather
 * than an invented icon. The 32x32 strike is drawn at the item's
 * top-left, nibble 0 transparent, every pixel through the ONE policy seam
 * (FLAIR_PART_ICON_CLUT + ordinal - 1; C-8) and clipped like every other
 * dialog primitive. The finder_icon blitter is not linked here: dialog.o
 * ships in kernels that carry no Finder.
 * regression patches no icon patch: the iconItem is a no-op again -- the
 * alert probe's caution cells go RED. NEVER in a real build. */
/* compact storage (packed storage): the freestanding kernel keeps the CAUTION
 * strike packed (os/flair/asset_lz_data.h, generated from the unchanged
 * locked alert_icons.h) and unpacks it into BSS on first use; a hosted build
 * reads the locked table. test-asset-lz proves decode == locked (pinned inputs).
 * The no icon patch mutant stubs the only caller, so the helper is
 * compiled out with it (-Werror=unused-function). */
#if !defined(__STDC_HOSTED__) || !__STDC_HOSTED__
#define ASSET_LZ_ALERT
#include "asset_lz.h"
#include "asset_lz_data.h"
static const FLAIRDeskIcon *dlg_caution_strike(void)
{
    static FLAIRDeskIcon store;
    static uint8_t ready;
    _Static_assert(sizeof store == ASSET_LZ_ALERT_RAW, "one packed FLAIRDeskIcon record");
    if (!ready) {
        asset_lz_unpack((uint8_t *)&store, ASSET_LZ_ALERT_RAW, asset_lz_alert);
        ready = 1u;
    }
    return &store;
}
#else
static const FLAIRDeskIcon *dlg_caution_strike(void) { return &FLAIR_ALERT_ICON_CAUTION; }
#endif

static void dlg_draw_icon(GrafPort *port, int x0, int y0, unsigned id)
{
    const FLAIRDeskIcon *icon = (const FLAIRDeskIcon *)0;
    if (id == DIALOG_ICON_ID_CAUTION) icon = dlg_caution_strike();
    if (icon == (const FLAIRDeskIcon *)0) return;
    for (int r = 0; r < DESK_ICON_DIM; r++) {
        for (int c = 0; c < DESK_ICON_DIM; c++) {
            int k = desk_icon_colour(icon, r, c);
            if (k == (int)DESK_IC_CLEAR) continue;
            cfill_dlg(port, x0 + c, y0 + r, 1, (int)FLAIR_PART_ICON_CLUT + k - 1);
        }
    }
}

/* L023: Platinum dBox frame, measured from s8_alert_modal.png
 * x133..506,y87..190 (controls.md Sec 6). Inward at x300:
 * y87 black, y88 FFB3B3, y89 white, y90 E7 face;
 * y190 black, y189 FF8787, y188 B3, y187 E7 face.
 * At y140, x133/134/135/136 and x506/505/504/503 give the same bands.
 * The structure->content layout inset remains the locked heritage 7;
 * its old solid-black paint was not the Platinum appearance contract.
 */
#  define DLG_BORDER_W 3  /* Capture: outline plus two bevel rows. */

static void draw_alert_frame(GrafPort *port, int left, int top,
                              int right, int bottom)
{
    static const int light[] = {DLG_BLACK, DLG_ALERT_LIGHT, DLG_WHITE};
    static const int dark[] = {DLG_BLACK, DLG_ALERT_SHADOW, DLG_FRAME_SHADOW};
    crect_dlg(port, left, top, right, bottom, DLG_FACE);
    for (int i = 0; i < DLG_BORDER_W; i++) {
        int hi = i < 3 ? light[i] : DLG_BLACK;
        int lo = i < 3 ? dark[i] : DLG_BLACK;
        int l = left + i, t = top + i, r = right - i, b = bottom - i;
        cfill_dlg(port, l, t, r - l, hi);
        for (int y = t + 1; y < b; y++) {
            cfill_dlg(port, l, y, 1, hi);
            cfill_dlg(port, r - 1, y, 1, lo);
        }
        cfill_dlg(port, l + 1, b - 1, r - l - 1, lo);
    }
    /* Capture corner joins: (504,89) and (135,188) are FFB3B3,
     * belonging to the outer light bevel rather than the inner white. */
    cfill_dlg(port, right - 3, top + 2, 1, DLG_ALERT_LIGHT);
    cfill_dlg(port, left + 2, bottom - 3, 1, DLG_ALERT_LIGHT);
}

/* The live copy dialog opts into a standard Platinum close box. Its gesture
 * follows TrackGoAway: press, track excursions, then release inside once. */
#define DIALOG_CLOSE_TRACKING 0xffffu
static int dialog_close_hit(DialogPtr dp, flair_point_t p)
{
    rgn_rect_t b=dp->window.port.portRect;
    int x=b.left+FLAIR_CHROME_CLOSE_LEFT_OFF, y=b.top+FLAIR_CHROME_WIDGET_TOP_OFF;
    return dp->window.goAwayFlag && dp->cancelItem &&
           dp->window.windowDefProcVariant==(int16_t)movableDBoxProc &&
           p.h>=x && p.h<x+FLAIR_CHROME_WIDGET_FOOTPRINT &&
           p.v>=y && p.v<y+FLAIR_CHROME_WIDGET_FOOTPRINT;
}
/* The live FILE COPY's zoom and collapse boxes are the still's furniture;
 * the modal neither zooms nor collapses, and a press there is no drag. */
static int dialog_inert_box_hit(DialogPtr dp, flair_point_t p)
{
    rgn_rect_t b=dp->window.port.portRect;
    int ri=b.right-1, y=b.top+FLAIR_CHROME_WIDGET_TOP_OFF;
    int zx=ri-FLAIR_CHROME_ZOOM_RIGHT_OFF, cx=ri-FLAIR_CHROME_COLLAPSE_RIGHT_OFF;
    if(!dp->fileCopyStyle || p.v<y || p.v>=y+FLAIR_CHROME_WIDGET_FOOTPRINT) return 0;
    return (p.h>=zx && p.h<zx+FLAIR_CHROME_WIDGET_FOOTPRINT) ||
           (p.h>=cx && p.h<cx+FLAIR_CHROME_WIDGET_FOOTPRINT);
}
static void dialog_close_draw(DialogPtr dp,int pressed)
{
    flair_draw_window_widget(&dp->window.port,flair_look_default_skin(),
                             dp->window.port.portRect,inGoAway,pressed);
}
void DrawDialog(DialogPtr dp)
{
    if (!dp) {
        DIALOG_PANIC("DrawDialog: NULL DialogPtr (Rule 2)");
        return;
    }

    GrafPort *port = &dp->window.port;
    rgn_rect_t bounds = port->portRect;

    int left   = (int)bounds.left;
    int top    = (int)bounds.top;
    int right  = (int)bounds.right;
    int bottom = (int)bounds.bottom;
    /* The live FILE COPY's body is the still's white (goldens/frame/
     * colours.tsv filecopy_content); every other dialog keeps E7. */
    int face = dp->fileCopyStyle ? DLG_WHITE : DLG_FACE;

    if (dp->fileCopyStyle &&
        dp->window.windowDefProcVariant == (int16_t)movableDBoxProc) {
        /* --- The live FILE COPY: the still's document-style window
         * (dialog.h FileCopyCancelableDialog). White content, then the
         * shared Platinum document chrome (title band with close, zoom and
         * collapse, body rails, disabled scroll bars, grow grip), then the
         * header strip: face grey under the title, a black rule below it,
         * across the content (goldens/frame: the still's strip runs to
         * y=206 at 640 x 480, preview.ppm rows 331-353 at x=700). */
        rgn_rect_t c = CalcDocContentRect(bounds);
        int rule = (int)c.top + FLAIR_LIVECOPY_STRIP_H;
        crect_dlg(port, c.left, c.top, c.right, c.bottom, DLG_WHITE);
        flair_draw_document_window(port, flair_look_default_skin(), bounds,
                                   dp->window.titleHandle, 1,
                                   (uint8_t)FLAIR_WINDOW_WIDGET_ALL);
        crect_dlg(port, c.left, c.top, c.right, rule, DLG_FACE);
        crect_dlg(port, c.left, rule, c.right, rule + 1, DLG_BLACK);
    } else if (dp->window.windowDefProcVariant == (int16_t)movableDBoxProc) {
        /* --- movableDBoxProc: the moveable titled modal.
         * A pinstripe title bar + a PLAIN 1-px frame, via chrome.c's SHARED
         * title-bar composer (the same one flair_draw_document_window uses --
         * "do not hand-roll new chrome"). Content fill FIRST (below the title
         * band, inside the 1px frame), THEN the chrome draw (band + outer
         * frame) on top -- mirrors the dBoxProc division of labor below
         * (fill content, then draw the border). */
        int fr = FLAIR_CHROME_FRAME;                      /* 1 px            */
        int content_top = top + FLAIR_CHROME_TITLEBAR_H;  /* locked 22px band */

        draw_dialog_content(port, left + fr, content_top,
                            right - fr, bottom - fr, face);
        flair_draw_movable_dbox_chrome(port, flair_look_default_skin(),
                                       bounds, dp->window.titleHandle);
        if(dp->window.goAwayFlag) dialog_close_draw(dp,0);
    } else {
        /* dBoxProc: the sampled Platinum modal frame (L023). */
        draw_alert_frame(port, left, top, right, bottom);
    }

    /* --- Draw each item. */
    uint16_t n = dp->itemCount;
    for (uint16_t i = 0; i < n; i++) {
        DialogItem *item = &dp->items[i];

        switch (item->type) {
        case statText: {
            /* Static text: draw with Chicago font (systemFont; clipped Toolbox drawing).
             * Ref: IM-I Ch 6; clipped Toolbox drawing "Chicago (system/dialog)". */
            if (item->text) {
                dlg_text(port, (int)item->rect.left, (int)item->rect.top,
                         item->text, dlg_px(port, DLG_TEXT_INK),
                         dlg_px(port, face));
            }
            break;
        }
        case editText: {
            /* Editable text: draw current editBuf content.
             * Ref: IM-I Ch 6 "editText" items. */
            const char *txt = (dp->editField == (uint16_t)(i + 1))
                              ? dp->editBuf : item->text;
            if (txt) {
                dlg_text(port, (int)item->rect.left, (int)item->rect.top,
                         txt, dlg_px(port, DLG_TEXT_INK),
                         dlg_px(port, face));
            }
            break;
        }
        case ctrlItem: {
            /* Control item: delegate to DrawControl.
             * Ref: IM-I Ch 6 "ctrlItem"; MTE Ch 6. */
            if (item->ctrl) {
                DrawControl(port, item->ctrl);
                if (dp->fileCopyStyle &&
                    item->ctrl->contrlType == progressBar) {
                    /* The live FILE COPY's fill is the still's solid blue
                     * (goldens/frame/colours.tsv progress_fill). The CDEF's
                     * etch, frame, black edge column and track stay: only
                     * the filled run left of the edge column is repainted. */
                    int f = (int)ctrl_progress_fill_px(item->ctrl);
                    rgn_rect_t r = item->ctrl->contrlRect;
                    if (f > 1) {
                        crect_dlg(port, r.left + FLAIR_PROGRESS_INSET,
                                  r.top + FLAIR_PROGRESS_INSET,
                                  r.left + FLAIR_PROGRESS_INSET + f - 1,
                                  r.bottom - FLAIR_PROGRESS_INSET,
                                  FLAIR_PART_FILECOPY_PROGRESS);
                    }
                }
                /* The ring's sampled corner moat overlaps the button's
                 * bounding box. Paint it last; its centre stays untouched. */
                if ((uint16_t)(i + 1) == dp->defaultItem &&
                    item->ctrl->contrlType == pushButton) {
                    DrawControlDefaultRing(port, item->ctrl);
                }
            }
            break;
        }
        case iconItem:
            /*: the item's ICON resource ID rides in
             * _pad[0] (dialog.h); only CAUTION has a captured strike. */
            dlg_draw_icon(port, (int)item->rect.left, (int)item->rect.top,
                          DIALOG_ITEM_ICON_ID(item));
            break;
        case userItem:
        default:
            /* User items: caller handles; no-op here. */
            break;
        }
    }
}

/* ===========================================================================
 * ShowDialog
 * ===========================================================================*/
void ShowDialog(DialogPtr dp)
{
    if (!dp) {
        DIALOG_PANIC("ShowDialog: NULL DialogPtr (Rule 2)");
        return;
    }
    dp->window.visible = 1;
}

/* ===========================================================================
 * TRUE-MODAL DISPATCH SEAM.
 *
 * This classification lives ABOVE FindWindow. FindWindow must keep returning
 * the true geometric hit for non-dispatch callers, while the event pump must
 * never let a frontmost modal click/key reach a window behind it. Period dBox
 * click-outside feedback was SysBeep; the kernel has no beep, so the caller's
 * blockProc emits the required FLAIR-MODAL-BLOCK marker instead.
 * ===========================================================================*/
flair_modal_disposition_t DialogModalDispatch(
    const DialogPtr dp, const EventRecord *ev,
    dialog_modal_block_fn blockProc, void *blockUser)
{
    if (dp == (DialogPtr)0 || ev == (const EventRecord *)0 ||
        !dp->window.visible)
        return FLAIR_MODAL_PASSTHROUGH;

    if (dp->trackingItem && (ev->what == mouseUp || ev->what == nullEvent))
        return FLAIR_MODAL_CAPTURE;
    if (ev->what == (uint16_t)mouseDown ||
        ev->what == (uint16_t)mouseUp) {
        if (!region_contains_point(dp->window.strucRgn,
                                   ev->where.h, ev->where.v)) {
            if (ev->what == (uint16_t)mouseDown && blockProc != 0)
                blockProc(ev->where, blockUser);
            return FLAIR_MODAL_BLOCK;
        }

        if (ev->what == (uint16_t)mouseDown &&
            dp->window.windowDefProcVariant == (int16_t)movableDBoxProc) {
            if(dialog_close_hit(dp,ev->where)) return FLAIR_MODAL_CAPTURE;
            if(dialog_inert_box_hit(dp,ev->where)) return FLAIR_MODAL_CAPTURE;
            rgn_rect_t bounds = region_get_bbox(dp->window.strucRgn);
            if (ev->where.v >= bounds.top &&
                ev->where.v < (int16_t)(bounds.top +
                                         FLAIR_CHROME_TITLEBAR_H))
                return FLAIR_MODAL_DRAG;
        }
        return FLAIR_MODAL_CAPTURE;
    }

    /* keyDown/autoKey and every other cooked event stay on the modal side of
     * the seam. In particular, no key can reach the active document behind it. */
    return FLAIR_MODAL_CAPTURE;
}

static rgn_rect_t dialog_offset_rect(rgn_rect_t r, int16_t dh, int16_t dv)
{
    int32_t left = (int32_t)r.left + dh;
    int32_t right = (int32_t)r.right + dh;
    int32_t top = (int32_t)r.top + dv;
    int32_t bottom = (int32_t)r.bottom + dv;
    if (left < INT16_MIN || left > INT16_MAX ||
        right < INT16_MIN || right > INT16_MAX ||
        top < INT16_MIN || top > INT16_MAX ||
        bottom < INT16_MIN || bottom > INT16_MAX)
        DIALOG_PANIC("MoveDialog: coordinate overflow");
    r.left = (int16_t)left;
    r.right = (int16_t)right;
    r.top = (int16_t)top;
    r.bottom = (int16_t)bottom;
    return r;
}

void MoveDialog(DialogPtr dp, int16_t dh, int16_t dv)
{
    rgn_rect_t struc;
    rgn_rect_t cont;
    rgn_rect_t update;

    if (dp == (DialogPtr)0) {
        DIALOG_PANIC("MoveDialog: NULL DialogPtr");
        return;
    }
    if (dh == 0 && dv == 0) return;

    struc = dialog_offset_rect(region_get_bbox(dp->window.strucRgn), dh, dv);
    cont = dialog_offset_rect(region_get_bbox(dp->window.contRgn), dh, dv);
    region_set_rect(dp->window.strucRgn, struc);
    region_set_rect(dp->window.contRgn, cont);
    if (!region_is_empty(dp->window.updateRgn)) {
        update = dialog_offset_rect(region_get_bbox(dp->window.updateRgn), dh, dv);
        region_set_rect(dp->window.updateRgn, update);
    }
    dp->window.port.portRect = dialog_offset_rect(dp->window.port.portRect,
                                                   dh, dv);

    for (uint16_t i = 0; i < dp->itemCount; i++) {
        dp->items[i].rect = dialog_offset_rect(dp->items[i].rect, dh, dv);
        if (dp->items[i].ctrl != (ControlRecord *)0)
            dp->items[i].ctrl->contrlRect = dialog_offset_rect(
                dp->items[i].ctrl->contrlRect, dh, dv);
    }
}

/* ===========================================================================
 * FindDialogItem
 *
 * Ref: IM-I Ch 6 "FindDItem" (p. I-419); MTE Ch 6 "FindDialogItem."
 * QuickDraw half-open rect: left <= pt.h < right AND top <= pt.v < bottom.
 *
 * MUTATION:
 *   hit static patch: returns statText items as if enabled, so
 *   ModalDialog would return them on click. Oracle must go RED.
 * ===========================================================================*/
uint16_t FindDialogItem(const DialogPtr dp, flair_point_t pt)
{
    if (!dp) {
        return 0;
    }
    for (uint16_t i = 0; i < dp->itemCount; i++) {
        const DialogItem *item = &dp->items[i];
        if (pt.h >= item->rect.left && pt.h < item->rect.right &&
            pt.v >= item->rect.top  && pt.v < item->rect.bottom) {
            return (uint16_t)(i + 1);  /* 1-based */
        }
    }
    return 0;
}

/* ===========================================================================
 * GetDialogItem / SetDialogItem
 * ===========================================================================*/
void GetDialogItem(const DialogPtr            dp,
                   uint16_t                   itemIndex,
                   flair_dialog_item_type_t  *type,
                   rgn_rect_t                *rect)
{
    if (!dp || itemIndex == 0 || itemIndex > dp->itemCount) {
        DIALOG_PANIC("GetDialogItem: NULL dp or out-of-range itemIndex (Rule 2)");
        return;
    }
    const DialogItem *item = &dp->items[itemIndex - 1];
    if (type) {
        *type = item->type;
    }
    if (rect) {
        *rect = item->rect;
    }
}

void SetDialogItem(DialogPtr                 dp,
                   uint16_t                  itemIndex,
                   flair_dialog_item_type_t  type,
                   rgn_rect_t                rect,
                   const char               *text,
                   ControlRecord            *ctrl,
                   uint8_t                   enabled)
{
    if (!dp || itemIndex == 0 || itemIndex > dp->itemCount) {
        DIALOG_PANIC("SetDialogItem: NULL dp or out-of-range itemIndex (Rule 2)");
        return;
    }
    DialogItem *item = &dp->items[itemIndex - 1];
    item->type    = type;
    item->rect    = rect;
    item->text    = text;
    item->ctrl    = ctrl;
    item->enabled = enabled;
}

/* ===========================================================================
 * GetDialogItemText / SetDialogItemText
 * ===========================================================================*/
void GetDialogItemText(const DialogPtr dp, uint16_t itemIndex,
                       char *buf, uint32_t bufsz)
{
    if (!dp || itemIndex == 0 || itemIndex > dp->itemCount || !buf || bufsz == 0) {
        DIALOG_PANIC("GetDialogItemText: invalid argument (Rule 2)");
        return;
    }
    const DialogItem *item = &dp->items[itemIndex - 1];
    const char *src = item->text ? item->text : "";
    if (item->type == editText && dp->editField == itemIndex) {
        src = dp->editBuf;
    }
    flair_strlcpy_dlg(buf, src, bufsz);
}

void SetDialogItemText(DialogPtr dp, uint16_t itemIndex, const char *text)
{
    if (!dp || itemIndex == 0 || itemIndex > dp->itemCount) {
        DIALOG_PANIC("SetDialogItemText: invalid argument (Rule 2)");
        return;
    }
    DialogItem *item = &dp->items[itemIndex - 1];
    item->text = text;
    if (item->type == editText) {
        flair_strlcpy_dlg(dp->editBuf,
                          text ? text : "",
                          (uint32_t)DIALOG_ITEM_TEXT_MAX);
        dp->editField = itemIndex;
    }
}

/* Redraw ONE control item in place ( press feedback): the control,
 * then -- for the default push button -- its ring, in DrawDialog's order so
 * the ring's moat lands over the button's outside corners. */
static void dialog_draw_ctrl_item(DialogPtr dp, uint16_t idx) __attribute__((unused));
static void dialog_draw_ctrl_item(DialogPtr dp, uint16_t idx)
{
    DialogItem *item = &dp->items[idx - 1u];
    if (item->type != ctrlItem || !item->ctrl) return;
    DrawControl(&dp->window.port, item->ctrl);
    if (idx == dp->defaultItem && item->ctrl->contrlType == pushButton)
        DrawControlDefaultRing(&dp->window.port, item->ctrl);
}

/* BeginUpdate/EndUpdate, Inside Macintosh: Macintosh Toolbox Essentials
 * ch. 4. Keep the caller's clip and repaint only the currently visible
 * portion of this window's accumulated damage. */
static void dialog_draw_update(DialogPtr dp, uint32_t window)
{
    WindowRecord *w = &dp->window;
    if (!dp->window_manager) {
        DrawDialog(dp);
        return;
    }
    if (window != (uint32_t)(uintptr_t)w || region_is_empty(w->updateRgn))
        return;
    WindowMgr_clip_update_to_visible(dp->window_manager, w);
    if (!region_is_empty(w->updateRgn)) {
        region_t *visible = w->port.visRgn;
        w->port.visRgn = w->updateRgn;
        DrawDialog(dp);
        w->port.visRgn = visible;
    }
    WindowMgr_validate(w);
}

/* Handle one event. Kept separate so the shell-owned live pump and the
 * cooperative ModalDialog loop share exactly one modal behavior path. */
int DialogHandleEvent(DialogPtr dp, EventRecord *ev,
                      dialog_filter_fn filterProc, uint16_t *itemHit)
{
    if (!dp || !ev || !itemHit) {
        DIALOG_PANIC("DialogHandleEvent: NULL required argument");
        return 0;
    }

    if(dp->trackingItem==DIALOG_CLOSE_TRACKING && dp->window.goAwayFlag &&
       ev->what != updateEvt) {
        int inside=dialog_close_hit(dp,ev->where);
        if(ev->what==mouseUp) {
            dp->trackingItem=0;
            dialog_close_draw(dp,0);
            if(inside) { *itemHit=dp->cancelItem; return 1; }
        } else if(ev->what==nullEvent) dialog_close_draw(dp,inside);
        return 0;
    }
    if(ev->what==mouseDown && dialog_close_hit(dp,ev->where)) {
        dp->trackingItem=DIALOG_CLOSE_TRACKING;
        dialog_close_draw(dp,1);
        return 0;
    }

    /*. The cooked stream supplies mouse motion as nullEvent and the
     * final mouseUp. Keep the original item through excursions/reentry;
     * TrackControl grades the two endpoint samples on release. Ref: IM
     * Control Manager, system7-decomp/specs/toolbox/control-manager.md. */
    if (dp->trackingItem && ev->what != updateEvt) {
        uint16_t idx = dp->trackingItem;
        DialogItem *item = &dp->items[idx - 1u];
        ControlRecord *c = item->ctrl;
        if (ev->what == nullEvent || ev->what == mouseUp) {
            int16_t part = TestControl(c, ev->where);
            int16_t hilite = part ? part : 0;
            if (ev->what == mouseUp) {
                flair_point_t pts[2];
                pts[0].h = item->rect.left; pts[0].v = item->rect.top;
                pts[1] = ev->where;
                part = TrackControl(c, pts, 2u);
                hilite = 0;
                dp->trackingItem = 0u;
            }
            if (ev->what == mouseUp || c->contrlHilite != hilite) {
                c->contrlHilite = hilite;
                /*: the button draws PRESSED while the held mouse is
                 * inside it and idle when it leaves or is released
                 * (mint-010: s8_alert_ok_pressed / _held_outside). */
                dialog_draw_ctrl_item(dp, idx);
            }
            if (ev->what == mouseUp && part) { *itemHit = idx; return 1; }
        }
        return 0;
    }
    if (filterProc) {
        uint16_t fitem = 0;
        if (filterProc(dp, ev, &fitem)) {
            *itemHit = fitem;
            return 1;
        }
    }

    switch (ev->what) {
    case mouseDown: {
        /* ONE COORDINATE SPACE. A FLAIR dialog's items
         * live where they are DRAWN: DrawDialog paints each item at its
         * rect, FileCopyDialog builds its rects as bounds + offset, and
         * MoveDialog moves the rects with the window -- all GLOBAL. This hit
         * test used to subtract portRect first, so a click on a drawn button
         * missed it (no live dialog had an enabled control until the Empty
         * Trash alert, which is how it was found). The click is hit-tested in
         * the same global space the item was drawn in.
         * regression patches local hit patch restores the subtraction:
         * test-dialog's click legs go RED. */
        flair_point_t pt = ev->where;
        uint16_t idx = FindDialogItem(dp, pt);
        if (idx == 0) break;
        DialogItem *item = &dp->items[idx - 1];
        if (item->enabled && item->type != statText) {
            if (item->type == ctrlItem && item->ctrl) {
                if (TestControl(item->ctrl, pt)) {
                    dp->trackingItem = idx;
                    item->ctrl->contrlHilite = TestControl(item->ctrl, pt);
                    /*: pressed feedback at mouseDown (mint-010). */
                    dialog_draw_ctrl_item(dp, idx);
                }
            } else {
                *itemHit = idx;
                return 1;
            }
        }
        break;
    }

    case keyDown:
    case autoKey: {
        uint8_t ascii = (uint8_t)(ev->message & 0xFFu);
        uint8_t vkey = (uint8_t)((ev->message >> 8u) & 0xFFu);
        int is_return = (ascii == 0x0Du || ascii == 0x0Au ||
                         ascii == 0x03u || vkey == 0x1Cu);
        int is_escape = (ascii == 0x1Bu || vkey == 0x01u);
        if (is_return && dp->defaultItem != 0) {
            *itemHit = dp->defaultItem;
            return 1;
        }
        if (is_escape && dp->cancelItem != 0) {
            *itemHit = dp->cancelItem;
            return 1;
        }
        break;
    }

    case updateEvt:
        dialog_draw_update(dp, ev->message);
        break;

    case nullEvent:
    default:
        break;
    }
    return 0;
}

static int dialog_pending_update(DialogPtr dp, dialog_filter_fn filterProc,
                                 uint16_t *itemHit)
{
    WindowRecord *w = &dp->window;
    if (!dp->window_manager || !w->visible || region_is_empty(w->updateRgn))
        return 0;
    EventRecord event = {.what = updateEvt, .message = (uint32_t)(uintptr_t)w};
    return DialogHandleEvent(dp, &event, filterProc, itemHit);
}

/* ===========================================================================
 * ModalDialog -- cooperative modal event loop.
 * Ref: IM-I Ch 6; clipped Toolbox drawing/D-6. DialogHandleEvent is also the live pump's
 * captured-event path, so nested and inverted shell-owned modal delivery agree.
 * ===========================================================================*/
void ModalDialog(DialogPtr dp, flair_raw_ring_t *ring,
                 dialog_filter_fn filterProc, uint32_t sleepTicks,
                 uint16_t *itemHit)
{
    if (!dp || !ring || !itemHit) {
        DIALOG_PANIC("ModalDialog: NULL required argument (Rule 2)");
        return;
    }
    *itemHit = 0;

    if (dialog_pending_update(dp, filterProc, itemHit)) return;
    for (;;) {
        EventRecord ev;
        int got = WaitNextEvent(ring, 0xFFFFu, &ev, sleepTicks);
        if (dialog_pending_update(dp, filterProc, itemHit)) return;
        if (!got && sleepTicks == 0) return;
        if (DialogHandleEvent(dp, &ev, filterProc, itemHit)) return;
    }
}

/* ===========================================================================
 * FileCopyDialog -- canonical FILE COPY modal dialog (film canon, PRD Sec 6.5)
 *
 * Layout (canonical position for 640x480 desktop):
 *   bounds:      left=140, top=200, right=500, bottom=280  (360 x 80 px)
 *   Item 1 (statText): "Saving tables to disk..."
 *     rect: left=14, top=25, right=346, bottom=41  (below the title band)
 *   Item 2 (ctrlItem/progressBar): 0..100
 *     rect: left=14, top=49, right=346, bottom=63  (below the title band;
 *     14 rows = the minted Platinum CDEF 5 etched height, )
 *
 * Ref: PRD Sec 6.5 / Appendix A -- the canon FILE COPY box dimensions and
 *      message string from the Office Space reference frame.
 *
 * MUTATION:
 *   filecopy msg patch: uses a WRONG message string (not the canon
 *   FLAIR_CANON_FILECOPY_MSG). Oracle must go RED (film canon enforced).
 * ===========================================================================*/

/* Canonical FILE COPY bounds (640x480 desktop; PRD Appendix A). */
#define FILECOPY_LEFT    140
#define FILECOPY_TOP     200
#define FILECOPY_RIGHT   500
#define FILECOPY_BOTTOM  280

/* Item rects in dialog-local coordinates (measured from dialog top-left).
 * FLAIR_CHROME_TITLEBAR_H (19 px; spec/chrome_metrics.h) precedes the content
 * area now that the modal is the moveable titled chrome (movableDBoxProc,
 * ) instead of the old dBoxProc 7-px border -- these
 * offsets were shifted down to clear the title band (were 12/28/36/56 under
 * the old 7px-border layout; the same 16px text-row height and 8px/20px
 * gaps/bar-height are preserved, just re-based off the taller title band). */
#define FILECOPY_TEXT_TOP     25
#define FILECOPY_TEXT_BOTTOM  41
#define FILECOPY_BAR_TOP      49
#define FILECOPY_BAR_BOTTOM   63   /* FLAIR_PROGRESS_H = 14: the measured CDEF 5
                                     * etched height (,
                                     * spec/progress_platinum.h) */
#define FILECOPY_ITEM_LEFT    14
#define FILECOPY_ITEM_RIGHT   346

DialogPtr FileCopyDialog(DialogRecord  *storage,
                         DialogItem    *itemStorage,
                         ControlRecord *ctrlStorage,
                         region_t      *strucRgn,
                         region_t      *contRgn,
                         region_t      *updateRgn)
{
    if (!storage || !itemStorage || !ctrlStorage ||
        !strucRgn || !contRgn || !updateRgn) {
        DIALOG_PANIC("FileCopyDialog: NULL required argument (Rule 2)");
        return 0;
    }

    /* --- Canonical FILE COPY message string.
     * film canon (PRD Sec 6.5 / Appendix A): MUST be byte-exact.
     * filecopy msg patch: substitutes a wrong string (oracle RED). */
    static const char *canon_msg = FLAIR_CANON_FILECOPY_MSG;
    /* Ref: PRD Sec 6.5 / Appendix A -- Office Space frame canon;
     *      do NOT paraphrase */

    /* --- Dialog bounds (global coords). */
    rgn_rect_t bounds;
    bounds.left   = (int16_t)FILECOPY_LEFT;
    bounds.top    = (int16_t)FILECOPY_TOP;
    bounds.right  = (int16_t)FILECOPY_RIGHT;
    bounds.bottom = (int16_t)FILECOPY_BOTTOM;

    /* --- Item 1: static text ("Saving tables to disk...").
     * enabled=0: statText items are display-only (never returned by ModalDialog).
     * Ref: IM-I Ch 6 "statText items cannot be enabled." */
    rgn_rect_t text_rect;
    text_rect.left   = (int16_t)(FILECOPY_LEFT + FILECOPY_ITEM_LEFT);
    text_rect.top    = (int16_t)(FILECOPY_TOP  + FILECOPY_TEXT_TOP);
    text_rect.right  = (int16_t)(FILECOPY_LEFT + FILECOPY_ITEM_RIGHT);
    text_rect.bottom = (int16_t)(FILECOPY_TOP  + FILECOPY_TEXT_BOTTOM);

    itemStorage[0].type    = statText;
    itemStorage[0].rect    = text_rect;
    itemStorage[0].text    = canon_msg;
    itemStorage[0].ctrl    = 0;
    itemStorage[0].enabled = 0;
    itemStorage[0]._pad[0] = 0;
    itemStorage[0]._pad[1] = 0;
    itemStorage[0]._pad[2] = 0;

    /* --- Item 2: progress bar control (the FILE COPY progress indicator).
     * Ref: clipped Toolbox drawing ("the FILE COPY progress bar"; control.h progressBar);
     *      PRD Sec 6.5. enabled=0: the progress bar is display-only. */
    rgn_rect_t bar_rect;
    bar_rect.left   = (int16_t)(FILECOPY_LEFT + FILECOPY_ITEM_LEFT);
    bar_rect.top    = (int16_t)(FILECOPY_TOP  + FILECOPY_BAR_TOP);
    bar_rect.right  = (int16_t)(FILECOPY_LEFT + FILECOPY_ITEM_RIGHT);
    bar_rect.bottom = (int16_t)(FILECOPY_TOP  + FILECOPY_BAR_BOTTOM);

    /* --- Canon progress bar initial value (, film canon).
     * progress zero patch: reverts to the old bug (value=0, which
     * ctrl_progress_fill_px renders as NO fill at all) -> oracle must go RED. */
    /* Ref: dialog.h FLAIR_CANON_FILECOPY_PROGRESS (docs/FLAIR-GUI-bug-hunt-
     * 2026-06-28.md #25: "preview.png reference shows the bar ~65-70% filled
     * solid blue"; canon = the documented midpoint, 68). */
    const int16_t canon_progress = (int16_t)FLAIR_CANON_FILECOPY_PROGRESS;

    control_init(ctrlStorage,
                 progressBar,
                 bar_rect,
                 canon_progress /* initial value: FLAIR_CANON_FILECOPY_PROGRESS */,
                 0    /* min */,
                 100  /* max */,
                 1    /* vis */,
                 "");

    itemStorage[1].type    = ctrlItem;
    itemStorage[1].rect    = bar_rect;
    itemStorage[1].text    = 0;
    itemStorage[1].ctrl    = ctrlStorage;
    itemStorage[1].enabled = 0;
    itemStorage[1]._pad[0] = 0;
    itemStorage[1]._pad[1] = 0;
    itemStorage[1]._pad[2] = 0;

    /* --- The moveable titled modal window (, film canon).
     * titleless modal patch: reverts to the OLD titleless dBoxProc
     * chrome (empty title, NewDialog's default dBoxProc variant left as-is)
     * -> oracle must go RED. */
    /* Ref: dialog.h FLAIR_CANON_FILECOPY_TITLE ("FILE COPY"; PRD Appendix A). */
    static const char *canon_title = FLAIR_CANON_FILECOPY_TITLE;

    /* --- Initialize the DialogRecord (no WindowMgr for standalone). NewDialog
     * always sets windowDefProcVariant = dBoxProc (the correct default for
     * every OTHER/generic dialog); FileCopyDialog upgrades it below because
     * the FILE COPY modal specifically is the moveable-titled reference. */
    DialogPtr dp = NewDialog(storage, bounds,
                             canon_title,
                             itemStorage, 2u,
                             0u /* no default item */,
                             0u /* no cancel item */,
                             0  /* no WindowMgr */,
                             strucRgn, contRgn, updateRgn);

    /* Upgrade to movableDBoxProc (5; MTE Table 4-1;../system7-decomp/specs/
     * toolbox/window-manager.md line 173 "movable modal dialog box (title
     * bar, no grow/zoom)"). DrawDialog dispatches on this field to draw the
     * pinstripe title bar + plain 1px frame instead of the 7px dBoxProc
     * border (os/flair/chrome.h flair_draw_movable_dbox_chrome). */
    if (dp) {
        dp->window.windowDefProcVariant = (int16_t)movableDBoxProc;
    }

    return dp;
}

/* The live copy is placed at the still's FILE COPY (goldens/frame/
 * geometry.tsv: COPY (150,171)-(480,274), caption COPYCAPTION from (158,213),
 * fill COPYBAR (160,234)-(420,250)); frame-owner request L1. The still has
 * no Cancel; GM3 keeps one. Its horizontal scroll bar fills the still's
 * foot, so Cancel sits at the right of the caption row, 8 px inside the
 * vertical scroll bar and centred on the caption's rows (initech-agzye; it
 * was under the bar, with the box 11 rows taller than the still's). The bar
 * keeps the measured CDEF 5 height (FILECOPY_BAR_*, 14 rows), centred on the
 * still's 16 fill rows. */
#define LIVECOPY_LEFT        150
#define LIVECOPY_TOP         171
#define LIVECOPY_RIGHT       480
#define LIVECOPY_BOTTOM      274
#define LIVECOPY_CANCEL_W     72
#define LIVECOPY_CANCEL_H     20
#define LIVECOPY_TEXT_LEFT   158
#define LIVECOPY_TEXT_TOP    213
#define LIVECOPY_BAR_LEFT    160
#define LIVECOPY_BAR_RIGHT   420
#define LIVECOPY_BAR_TOP     235

DialogPtr FileCopyCancelableDialog(DialogRecord *storage, DialogItem *items,
                                  ControlRecord *controls, region_t *struc,
                                  region_t *content, region_t *update)
{
    DialogPtr dp=FileCopyDialog(storage,items,controls,struc,content,update);
    if(!dp) return dp;
    rgn_rect_t bounds={ LIVECOPY_TOP, LIVECOPY_LEFT, LIVECOPY_BOTTOM, LIVECOPY_RIGHT };
    /* The document chrome draws a one-pixel shadow right of and below the
     * box; the structure owns that band so close and move damage repaint it.
     * A rectangle, not the notched L: MoveDialog moves structures as boxes. */
    rgn_rect_t shadowed=bounds;
    shadowed.right=(int16_t)(shadowed.right+FLAIR_CHROME_SHADOW_OFFSET);
    shadowed.bottom=(int16_t)(shadowed.bottom+FLAIR_CHROME_SHADOW_OFFSET);
    region_set_rect(struc,shadowed);
    region_set_rect(content,bounds);
    dp->window.port.portRect=bounds;
    dp->window.goAwayFlag=1;
    rgn_rect_t text={ LIVECOPY_TEXT_TOP, LIVECOPY_TEXT_LEFT,
                      (int16_t)(LIVECOPY_TEXT_TOP+FILECOPY_TEXT_BOTTOM-FILECOPY_TEXT_TOP),
                      (int16_t)(LIVECOPY_LEFT+FLAIR_LIVECOPY_TEXT_RIGHT) };
    items[0].rect=text;
    rgn_rect_t bar={ LIVECOPY_BAR_TOP, LIVECOPY_BAR_LEFT,
                     (int16_t)(LIVECOPY_BAR_TOP+FILECOPY_BAR_BOTTOM-FILECOPY_BAR_TOP),
                     LIVECOPY_BAR_RIGHT };
    items[1].rect=bar;
    controls[0].contrlRect=bar;
    rgn_rect_t c=CalcDocContentRect(bounds);
    rgn_rect_t button={ (int16_t)(text.top+(text.bottom-text.top-LIVECOPY_CANCEL_H)/2),
                        (int16_t)(c.right-8-LIVECOPY_CANCEL_W),
                        (int16_t)(text.top+(text.bottom-text.top-LIVECOPY_CANCEL_H)/2+LIVECOPY_CANCEL_H),
                        (int16_t)(c.right-8) };
    control_init(&controls[1],pushButton,button,0,0,1,1,"Cancel");
    DialogItem cancel={0};
    cancel.type=ctrlItem; cancel.rect=button; cancel.ctrl=&controls[1]; cancel.enabled=1;
    items[2]=cancel;
    dp->itemCount=3; dp->cancelItem=3;
    dp->fileCopyStyle=1;
    return dp;
}

/* Suppress unused-function warnings for internal helpers (freestanding builds
 * may not exercise every path in a single TU; ASCII source-clean). */
static void _dlg_suppress_unused(void)
    __attribute__((unused));
static void _dlg_suppress_unused(void)
{
    (void)flair_strlen;
    (void)flair_strcmp;
}
