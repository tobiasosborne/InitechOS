/*
 * os/flair/control.c -- FLAIR Control Manager (THE ARTIFACT).
 *
 *  ("FLAIR Control Manager: buttons, scrollbars, progress
 *        bar"). See control.h for the full contract, separation of product C from host tools, and
 *        verbatim Inside Macintosh source citations.
 *
 * ERA AXIS: Mac OS 8 Platinum is the FLAIR BASE. The scrollbar,
 * unpressed push button, and checked checkbox use sampled Platinum anatomy.
 * The unchecked checkbox, pressed button, and radio remain explicitly tagged
 * golden gaps; their retained heritage paths are not promoted as Platinum.
 *
 * Freestanding artifact code: draws push buttons, check boxes, radio buttons,
 * vertical scrollbars, and the FILE COPY progress bar into a GrafPort, writing
 * ONLY through the surface module + blitter (clipped Toolbox drawing/C-2: no second pixel
 * path). Dimensions derive from the LOCKED constants in spec/chrome_metrics.h.
 * Hit-testing and tracking are pure geometry + value math (deterministic;
 * reproducibility). No libc. No malloc. No 2026-isms.
 *
 * COLOR MODEL (C-8; clipped Toolbox drawing/3.3). control.c is a
 * DECORATION policy: it keeps control GEOMETRY but names NO color.  It names a
 * wctb-keyed PART (FLAIR_PART_*) and resolves PART -> destination pixel ONLY
 * through the ONE policy seam flair_look_pixel(port, PART)
 * (os/flair/flair_look.h).  This TU ships ZERO 0xRRGGBB literal, ZERO
 * INITECH_*_RGB, ZERO index->RGB switch -- the C-8 cut-line.
 *
 * REGRESSION PATCHES:
 *   thumb off patch  -- thumb position math uses wrong scale factor
 *                                (multiply by 2 instead of divide by range);
 *                                => scrollbar thumb y and value<->thumb tests RED.
 *   no clamp patch   -- SetControlValue does NOT clamp to [min,max];
 *                                => clamping tests RED.
 *   thumb 16 patch           -- heritage 16px thumb replaces sampled 15px.
 *   disabled enabled look patch -- disabled bar paints the enabled anatomy.
 *   check fill patch -- checked checkbox relapses to the accent fill.
 *   btn flat patch -- unpressed push button loses its sampled bevel.
 *   no default ring patch -- Dialog Manager default ring is suppressed.
 *   progress flat patch -- the progress bar relapses to the retired flat bar.
 *
 * Ref: control.h (the full API contract + source provenance citations);
 *      spec/chrome_metrics.h (LOCKED native metrics);
 *      os/flair/blitter.h (region-clipped fill);
 *      os/flair/text.h (Chicago button label + centering);
 *      os/flair/surface.h (the ONE pixel writer);
 *      spec/grafport.h (GrafPort, flair_point_t);
 *      source provenance/2/3, explicit error handling/6/11/12.
 */

#include <stdint.h>
#include <stddef.h>

#include "control.h"
#include "surface.h"            /* surface_fill_span (-Ios/flair)               */
#include "blitter.h"            /* blitter_fill_rect_clipped (-Ios/flair)       */
#include "text.h"               /* text_measure / text_draw / text_center_in    */
#include "chrome_metrics.h"     /* FLAIR_CHROME_SCROLLBAR_W (-Ispec)            */
#include "region_algebra.h"     /* region_contains_point (-Ispec)              */
#include "flair_look.h"         /* flair_look_pixel + FLAIR_PART_* (the seam)   */
#include "progress_platinum.h"   /* CDEF 5 anatomy, locked spec-data (-Ispec)    */

/* same fail-loud path as REGION_ENGINE (explicit error handling, PRD Appendix B). */
#if defined(__STDC_HOSTED__) && __STDC_HOSTED__
#include <stdlib.h>
#define CTRL_PANIC() abort()
#else
#define CTRL_PANIC() __builtin_trap()
#endif
#define CTRL_REQUIRE(p) do { if (!(p)) CTRL_PANIC(); } while (0)

/* ===========================================================================
 * PART NAMESPACE  (C-8; the wctb-keyed roles control draw names -- NOT colors)
 * The control draw code names these semantic PARTs and resolves PART ->
 * destination pixel through the ONE policy seam flair_look_pixel.  The names
 * below are local aliases onto FLAIR_PART_* so the draw code reads naturally
 * (CTRL_BLACK == frame ink, CTRL_WHITE == content,...).  No index, no color.
 * ===========================================================================*/
enum {
    CTRL_BLACK      = FLAIR_PART_FRAME,        /* frame lines / borders         */
    CTRL_WHITE      = FLAIR_PART_CONTENT,      /* content body / button face    */
    CTRL_DESKTOP    = FLAIR_PART_DESKTOP,      /* desktop background            */
    CTRL_TITLE_INK  = FLAIR_PART_TEXT,         /* title ink / dark frame        */
    CTRL_ACCENT     = FLAIR_PART_CAPTION_NAVY, /* accent (hilite fill)          */
    CTRL_CONTROL    = FLAIR_PART_BTNFACE,      /* retained control face          */
    CTRL_PLAT_FACE  = FLAIR_PART_PLAT_FACE,    /* sampled E7 control face         */
    CTRL_PLAT_SHADOW = FLAIR_PART_PLAT_WELL,   /* sampled C0 bevel/moat shadow    */
    CTRL_PLAT_DARK_SHADOW = FLAIR_PART_PLAT_STRIPE_DARK, /* sampled 96 shadow */
    CTRL_PLAT_WIDGET_EDGE = FLAIR_PART_PLAT_WIDGET_EDGE, /* sampled A5 edge   */
    CTRL_PLAT_DARK_RING = FLAIR_PART_PLAT_DARK_RING, /* sampled 3F smoothing */
    CTRL_PLAT_CORNER = FLAIR_PART_PLAT_TILE_SHADOW, /* sampled CD smoothing  */
    CTRL_SB_THUMB_HL = FLAIR_PART_SB_THUMB_HL,
    CTRL_SB_THUMB_FACE = FLAIR_PART_SB_THUMB_FACE,
    CTRL_SB_THUMB_SHADOW = FLAIR_PART_SB_THUMB_SHADOW,
    CTRL_SB_THUMB_GRIP = FLAIR_PART_SB_THUMB_GRIP,
    /* Progress bar (spec/progress_platinum.h): the clut-208 rungs take the
     * scroll thumb's ratified H/P/S/R roles (Platinum base OQ-2/OQ-3, flair_look.c
     * ); the #000077 cap takes the menu title's dark edge. */
    CTRL_PROG_H     = FLAIR_PART_SB_THUMB_HL,
    CTRL_PROG_P     = FLAIR_PART_SB_THUMB_FACE,
    CTRL_PROG_S     = FLAIR_PART_SB_THUMB_SHADOW,
    CTRL_PROG_R     = FLAIR_PART_SB_THUMB_GRIP,
    CTRL_PROG_CAP   = FLAIR_PART_MENU_TITLE_HILITE_SHADOW,
    CTRL_PROG_TRACK_EDGE = FLAIR_PART_PLAT_INACTIVE_FRAME, /* #777777 */
    /* Pressed push button (; mint-010, sys8/controls.md Sec 5.3):
     * the sunken rims and the darkened face, each an existing ramp row. */
    CTRL_PRESS_RIM   = FLAIR_PART_PLAT_PRESSED_RIM,    /* #666666 outer TL */
    CTRL_PRESS_LIGHT = FLAIR_PART_PLAT_INACTIVE_FRAME, /* #777777 inner TL */
    CTRL_PRESS_FACE  = FLAIR_PART_PLAT_INACTIVE_TEXT   /* #878787 face     */
};

/* ===========================================================================
 * PIXEL VALUE HELPER  (C-8 policy seam; the ONE PART->pixel resolution)
 * ===========================================================================*/
/* ctrl_px resolves a wctb-keyed PART to the destination pixel for this port's
 * depth via the ONE policy seam flair_look_pixel (os/flair/flair_look.h).
 * control.c names NO color and carries NO index->RGB switch (C-8). */
static uint32_t ctrl_px(const GrafPort *port, int part)
{
    return flair_look_pixel(port, part);
}

/* ===========================================================================
 * CLIPPING HELPER  (same contract as chrome.c clip_in; D-1/D-2)
 * ===========================================================================*/
static int ctrl_in_clip(const GrafPort *port, int x, int y)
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

/* ctrl_text -- a Chicago label CLIPPED like every other control primitive:
 * the Font Manager's text_draw_run under visRgn INTERSECT clipRgn (
 *; it was text_draw, which ignored the port's regions). */
static void ctrl_text(GrafPort *port, int x, int y, const char *s,
                      uint32_t fg, uint32_t bg)
{
    text_clip_t k = { port->visRgn, port->clipRgn, 0, 0, 0, 0 };
    (void)text_draw_run(&port->portBits.bm, x, y, s, FONT_CHICAGO, 0u, fg, bg, &k);
}

/* cfill_ctrl -- fill [x, x+w) on row y with PART `part`, clipped.
 * Mirrors chrome.c cfill; batches maximal in-clip runs into surface_fill_span.
 * PART -> pixel resolution is the ONE policy seam (ctrl_px -> flair_look_pixel;
 * C-8): control.c names a PART, never a color. */
static void cfill_ctrl(GrafPort *port, int x, int y, int w, int part)
{
    if (w <= 0) {
        return;
    }
    uint32_t px = ctrl_px(port, part);
    int run_start = -1;
    for (int i = 0; i <= w; i++) {
        int cx = x + i;
        int in = (i < w) ? ctrl_in_clip(port, cx, y) : 0;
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

/* crect_ctrl -- fill solid rectangle [x0,x1) x [y0,y1) with PART `part`. */
static void crect_ctrl(GrafPort *port, int x0, int y0, int x1, int y1, int part)
{
    for (int y = y0; y < y1; y++) {
        cfill_ctrl(port, x0, y, x1 - x0, part);
    }
}

/* cframe_ctrl -- 1 px hollow outline [x0,x1) x [y0,y1) with PART `part`. */
static void cframe_ctrl(GrafPort *port, int x0, int y0, int x1, int y1, int part)
{
    if (x1 <= x0 || y1 <= y0) {
        return;
    }
    cfill_ctrl(port, x0, y0,     x1 - x0, part);      /* top           */
    cfill_ctrl(port, x0, y1 - 1, x1 - x0, part);      /* bottom        */
    for (int y = y0; y < y1; y++) {
        cfill_ctrl(port, x0,     y, 1, part);          /* left          */
        cfill_ctrl(port, x1 - 1, y, 1, part);          /* right         */
    }
}

/* ===========================================================================
 * STRING HELPERS  (freestanding; no libc strlen / strncpy)
 * ===========================================================================*/
static void flair_strlcpy(char *dst, const char *src, uint32_t dsz)
{
    if (dsz == 0 || dst == 0) {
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

/* ===========================================================================
 * control_init
 * ===========================================================================*/
void control_init(ControlRecord *ctrl,
                  flair_ctrl_type_t type,
                  rgn_rect_t rect,
                  int16_t value, int16_t min_val, int16_t max_val,
                  int16_t vis,
                  const char *title)
{
    CTRL_REQUIRE(ctrl);
    if (ctrl == 0) {
        return;                                 /* fail-loud guard      */
    }
    ctrl->contrlType    = type;
    ctrl->contrlRect    = rect;
    ctrl->contrlMin     = min_val;
    ctrl->contrlMax     = max_val;
    /* Clamp initial value to [min,max] */
    if (value < min_val) {
        value = min_val;
    }
    if (value > max_val) {
        value = max_val;
    }
    ctrl->contrlValue   = value;
    ctrl->contrlHilite  = 0;
    ctrl->contrlVis     = vis;
    ctrl->contrlRfCon   = 0;
    flair_strlcpy(ctrl->contrlTitle, title ? title : "",
                  (uint32_t)CTRL_TITLE_MAX);
}

/* ===========================================================================
 * SetControlValue  (clamped to [min,max]; explicit error handling)
 * ===========================================================================*/
void SetControlValue(ControlRecord *ctrl, int16_t value)
{
    CTRL_REQUIRE(ctrl);
    if (ctrl == 0) {
        return;                                 /* fail-loud guard      */
    }
    if (value < ctrl->contrlMin) {
        value = ctrl->contrlMin;
    }
    if (value > ctrl->contrlMax) {
        value = ctrl->contrlMax;
    }
    ctrl->contrlValue = value;
}

/* ===========================================================================
 * GetControlValue
 * ===========================================================================*/
int16_t GetControlValue(const ControlRecord *ctrl)
{
    CTRL_REQUIRE(ctrl);
    if (ctrl == 0) {
        return 0;
    }
    return ctrl->contrlValue;
}

/* ===========================================================================
 * THUMB MATH  (value <-> pixel; source provenance: Inside Macintosh IV thumb convention)
 *
 * Track region (port-local):
 *   track_top = contrlRect.top + SB_ARROW
 *   track_bot = contrlRect.bottom - SB_ARROW
 *   track_h   = track_bot - track_top
 *
 * Thumb height: SB_THUMB_MIN (15 px -- fixed until R1.5 supplies a content
 * range for proportional sizing; ).
 *
 * Thumb top y (forward, value -> pixel):
 *   range = contrlMax - contrlMin
 *   if (range == 0 || track_h <= thumb_h) -> thumb_y = track_top
 *   else -> thumb_y = track_top +
 *             (contrlValue - contrlMin) * (track_h - thumb_h) / range
 *
 * Inverse (pixel -> value):
 *   if (track_h <= thumb_h) -> value = contrlMin
 *   else -> value = contrlMin +
 *             (thumb_y - track_top) * range / (track_h - thumb_h)
 *   clamped to [contrlMin, contrlMax].
 * ===========================================================================*/
int16_t ctrl_thumb_y(const ControlRecord *ctrl)
{
    int top      = (int)ctrl->contrlRect.top;
    int bot      = (int)ctrl->contrlRect.bottom;
    int track_top = top + SB_ARROW;
    int track_bot = bot - SB_ARROW;
    int track_h   = track_bot - track_top;
    int thumb_h   = SB_THUMB_MIN;
    int range     = (int)ctrl->contrlMax - (int)ctrl->contrlMin;

    if (track_h <= thumb_h || range <= 0) {
        return (int16_t)track_top;
    }

    int offset = ((int)ctrl->contrlValue - (int)ctrl->contrlMin)
                 * (track_h - thumb_h) / range;

    int ty = track_top + offset;
    if (ty < track_top) {
        ty = track_top;
    }
    if (ty > track_bot - thumb_h) {
        ty = track_bot - thumb_h;
    }
    return (int16_t)ty;
}

int16_t ctrl_value_from_thumb_y(const ControlRecord *ctrl, int16_t thumb_y)
{
    int top      = (int)ctrl->contrlRect.top;
    int bot      = (int)ctrl->contrlRect.bottom;
    int track_top = top + SB_ARROW;
    int track_bot = bot - SB_ARROW;
    int track_h   = track_bot - track_top;
    int thumb_h   = SB_THUMB_MIN;
    int range     = (int)ctrl->contrlMax - (int)ctrl->contrlMin;

    if (track_h <= thumb_h || range <= 0) {
        return ctrl->contrlMin;
    }

    int moveable = track_h - thumb_h;
    int offset   = (int)thumb_y - track_top;
    if (offset < 0) {
        offset = 0;
    }
    if (offset > moveable) {
        offset = moveable;
    }

    int v = (int)ctrl->contrlMin + offset * range / moveable;

    if (v < (int)ctrl->contrlMin) {
        v = (int)ctrl->contrlMin;
    }
    if (v > (int)ctrl->contrlMax) {
        v = (int)ctrl->contrlMax;
    }
    return (int16_t)v;
}

/* ===========================================================================
 * PROGRESS BAR FILL MATH  (spec/progress_platinum.h VALUE -> FILL)
 * filled_px = inner_w * contrlValue / contrlMax   (integer division)
 * inner_w = contrlRect width - 2 * FLAIR_PROGRESS_INSET (etch + black frame)
 * The count INCLUDES the black edge column (golden: f = E - 191).
 * ===========================================================================*/
int16_t ctrl_progress_fill_px(const ControlRecord *ctrl)
{
    int inner_w = (int)ctrl->contrlRect.right - (int)ctrl->contrlRect.left -
                  2 * FLAIR_PROGRESS_INSET;
    if (inner_w <= 0 || ctrl->contrlMax <= 0) {
        return 0;
    }
    int v = (int)ctrl->contrlValue;
    if (v <= 0) {
        return 0;
    }
    if (v >= (int)ctrl->contrlMax) {
        return (int16_t)inner_w;
    }
    return (int16_t)(inner_w * v / (int)ctrl->contrlMax);
}

/* ===========================================================================
 * DRAW DISPATCH
 * ===========================================================================*/

/* Run tables (kernel size, drawing tables): one row code, a start (>= 0: x0 + n;
 * < 0: x1 + n), a length (> 0: n px; <= 0: w + n px) and a PART, painted in
 * table order over the rect [x0,x1) x [y0,y1). Row codes: y0, y1-1, y0+1,
 * y0+2, the straight body y0+3..y1-4, y0+3, y1-4, y1-3, y1-2. */
enum { R_TOP, R_BOT, R_1, R_2, R_BODY, R_3, R_B4, R_B3, R_B2 };
typedef struct { uint8_t row; int8_t x, n; uint8_t part; } btn_run_t;
#define BR(r, x, n, p) { (uint8_t)(r), (int8_t)(x), (int8_t)(n), (uint8_t)(p) }

static void ctrl_runs(GrafPort *port, int x0, int y0, int x1, int y1,
                      const btn_run_t *t, int nt)
{
    static const int8_t yoff[] = { 0, -1, 1, 2, 0, 3, -4, -3, -2 };
    for (int i = 0; i < nt; i++) {
        int r = t[i].row, ya, yb;
        if (r == R_BODY) { ya = y0 + 3; yb = y1 - 4; }
        else ya = yb = (yoff[r] >= 0 ? y0 : y1) + yoff[r];
        int x = (t[i].x >= 0 ? x0 : x1) + t[i].x;
        int n = t[i].n > 0 ? t[i].n : (x1 - x0) + t[i].n;
        for (int y = ya; y <= yb; y++) {
            cfill_ctrl(port, x, y, n, t[i].part);
        }
    }
}

/* 2-D rect tables (compact storage, drawing tables): each entry is one crect_ctrl
 * whose edges are offsets from the box's left/top or (CR_*R/B) its
 * right/bottom edge, painted in table order. */
typedef struct { int8_t x0, y0, x1, y1; uint8_t f, part; } ctrl_rect_t;
#define CR_X0R 1u
#define CR_X1R 2u
#define CR_Y0B 4u
#define CR_Y1B 8u
#define CRX(x0, y0, x1, y1, f, p) { (int8_t)(x0), (int8_t)(y0), (int8_t)(x1), (int8_t)(y1), (uint8_t)(f), (uint8_t)(p) }
static void ctrl_rects(GrafPort *port, int l, int t, int r, int b,
                       const ctrl_rect_t *tab, int n)
{
    for (int i = 0; i < n; i++) {
        unsigned f = tab[i].f;
        crect_ctrl(port, ((f & CR_X0R) ? r : l) + tab[i].x0,
                   ((f & CR_Y0B) ? b : t) + tab[i].y0,
                   ((f & CR_X1R) ? r : l) + tab[i].x1,
                   ((f & CR_Y1B) ? b : t) + tab[i].y1, tab[i].part);
    }
}

/* draw_push_button -- sampled Mac OS 8.1 Platinum push button, idle and
 * PRESSED (contrlHilite == inButton while the mouse is held inside).
 *
 * The 20px class uses the exact asymmetric edge families measured on both
 * s8_alert_modal buttons: E7 inset, white highlight, C0/96 shadow, and the
 * E7/3F/CD rounded corners. The pressed state is the mint-010 capture
 * (s8_alert_ok_pressed.png): the same black frame and 3F corners, the inside
 * sunk -- 66 outer / 77 inner on the top+left, 87 face, 96 inner / A5 outer
 * on the bottom+right, white label. Default and plain buttons press alike.
 * Ref:../system7-decomp/specs/sys8/controls.md Sec 5.1/5.3;
 *../system7-decomp/re/mint-results-010.md Sec 2. */
static void draw_push_button(GrafPort *port, const ControlRecord *ctrl)
{
    int x0 = (int)ctrl->contrlRect.left;
    int y0 = (int)ctrl->contrlRect.top;
    int x1 = (int)ctrl->contrlRect.right;
    int y1 = (int)ctrl->contrlRect.bottom;
    int w  = x1 - x0;
    int h  = y1 - y0;
    if (w < 4 || h < 4) {
        return;
    }

    int hilited = (ctrl->contrlHilite == inButton);
    int disabled = ctrl->contrlHilite == 255;
    int face_part = hilited ? CTRL_PRESS_FACE : CTRL_PLAT_FACE;

    if (disabled) {
        /* Mac OS 8.1 StandardPutFile's Eject button has a flat E7 face and
         * an A5 frame, with two pixels clipped from each end of the cap. */
        int ink = CTRL_PLAT_WIDGET_EDGE;
        crect_ctrl(port, x0 + 1, y0 + 1, x1 - 1, y1 - 1, CTRL_PLAT_FACE);
        cfill_ctrl(port, x0 + 2, y0, w - 4, ink);
        cfill_ctrl(port, x0 + 2, y1 - 1, w - 4, ink);
        cfill_ctrl(port, x0 + 1, y0 + 1, 1, ink);
        cfill_ctrl(port, x1 - 2, y0 + 1, 1, ink);
        cfill_ctrl(port, x0 + 1, y1 - 2, 1, ink);
        cfill_ctrl(port, x1 - 2, y1 - 2, 1, ink);
        crect_ctrl(port, x0, y0 + 2, x0 + 1, y1 - 2, ink);
        crect_ctrl(port, x1 - 1, y0 + 2, x1, y1 - 2, ink);
    } else {
        crect_ctrl(port, x0, y0, x1, y1, CTRL_PLAT_FACE);
        /* The anatomy as run tables (kernel size, drawing tables): one row code,
         * a start (>= 0: x0 + n; < 0: x1 + n), a length (> 0: n px;
         * <= 0: w + n px) and a PART. Both tables are transcriptions of the
         * captures; the order is the paint order (the two inner corner
         * steps land after the straight body).
         *
         * IDLE -- M012 /: decoded s8_alert_modal.png four 4x4
         * patches x363..366 / x418..421, y158..161 / y174..177.
         * Legend: e=E7E7E7, k=000000, d=3F3F3F, c=CDCDCD, w=FFFFFF,
         * s=C0C0C0, g=969696. Rows are left-to-right, top-to-bottom:
         * TL eedk ekce dcww keww     TR kdee ecke wecd esgk
         * BL kewe dces ekcg eedk     BR ssgk sggd ggke kdee
         * The outer two top/bottom corner pixels are FACE, not a gray
         * fringe. Ref:../system7-decomp/specs/sys8/controls.md Sec 5.1.
         *
         * PRESSED -- mint-010 Sec 2 (s8_alert_ok_pressed.png, OK
         * x435..493 y158..177): the same black frame and 3F corners, the
         * inside sunk -- 66 outer / 77 inner on the top+left, 87 face,
         * 96 inner / A5 outer on the bottom+right. The 12 pixels outside
         * the rounded frame keep the idle face (the dialog face, or the
         * default ring's moat drawn after this). Ref: controls.md Sec 5.3;
         *../system7-decomp/re/mint-results-010.md Sec 2. */
        static const btn_run_t idle[] = {
            BR(R_TOP, 2, 1, CTRL_PLAT_DARK_RING), BR(R_TOP, 3, -6, CTRL_BLACK),
            BR(R_TOP, -3, 1, CTRL_PLAT_DARK_RING),
            BR(R_BOT, 2, 1, CTRL_PLAT_DARK_RING), BR(R_BOT, 3, -6, CTRL_BLACK),
            BR(R_BOT, -3, 1, CTRL_PLAT_DARK_RING),
            BR(R_1, 1, 1, CTRL_BLACK), BR(R_1, 2, 1, CTRL_PLAT_CORNER),
            BR(R_1, -3, 1, CTRL_PLAT_CORNER), BR(R_1, -2, 1, CTRL_BLACK),
            BR(R_2, 0, 1, CTRL_PLAT_DARK_RING), BR(R_2, 1, 1, CTRL_PLAT_CORNER),
            BR(R_2, 2, -5, CTRL_WHITE), BR(R_2, -3, 1, CTRL_PLAT_FACE),
            BR(R_2, -2, 1, CTRL_PLAT_CORNER), BR(R_2, -1, 1, CTRL_PLAT_DARK_RING),
            BR(R_BODY, 0, 1, CTRL_BLACK), BR(R_BODY, 1, 1, CTRL_PLAT_FACE),
            BR(R_BODY, 2, 1, CTRL_WHITE), BR(R_BODY, -3, 1, CTRL_PLAT_SHADOW),
            BR(R_BODY, -2, 1, CTRL_PLAT_DARK_SHADOW), BR(R_BODY, -1, 1, CTRL_BLACK),
            BR(R_3, 3, 1, CTRL_WHITE), BR(R_B4, -4, 1, CTRL_PLAT_SHADOW),
            BR(R_B3, 0, 1, CTRL_PLAT_DARK_RING), BR(R_B3, 1, 1, CTRL_PLAT_CORNER),
            BR(R_B3, 2, 1, CTRL_PLAT_FACE), BR(R_B3, 3, -6, CTRL_PLAT_SHADOW),
            BR(R_B3, -3, 2, CTRL_PLAT_DARK_SHADOW), BR(R_B3, -1, 1, CTRL_PLAT_DARK_RING),
            BR(R_B2, 1, 1, CTRL_BLACK), BR(R_B2, 2, 1, CTRL_PLAT_CORNER),
            BR(R_B2, 3, -6, CTRL_PLAT_DARK_SHADOW), BR(R_B2, -3, 1, CTRL_PLAT_DARK_SHADOW),
            BR(R_B2, -2, 1, CTRL_BLACK)
        };
        static const btn_run_t pressed[] = {
            BR(R_TOP, 2, 1, CTRL_PLAT_DARK_RING), BR(R_TOP, 3, -6, CTRL_BLACK),
            BR(R_TOP, -3, 1, CTRL_PLAT_DARK_RING),
            BR(R_BOT, 2, 1, CTRL_PLAT_DARK_RING), BR(R_BOT, 3, -6, CTRL_BLACK),
            BR(R_BOT, -3, 1, CTRL_PLAT_DARK_RING),
            /* y0+1: black corner steps around a full 66 rim row. */
            BR(R_1, 1, 1, CTRL_BLACK), BR(R_1, 2, -4, CTRL_PRESS_RIM),
            BR(R_1, -2, 1, CTRL_BLACK),
            /* y0+2: 3F | 66 66 | 77... 77 | 87 | 96 | 3F */
            BR(R_2, 0, 1, CTRL_PLAT_DARK_RING), BR(R_2, 1, 2, CTRL_PRESS_RIM),
            BR(R_2, 3, -6, CTRL_PRESS_LIGHT), BR(R_2, -3, 1, CTRL_PRESS_FACE),
            BR(R_2, -2, 1, CTRL_PLAT_DARK_SHADOW), BR(R_2, -1, 1, CTRL_PLAT_DARK_RING),
            /* body: black, 66 rim, 77 light, 87 face, 96, A5, black */
            BR(R_BODY, 0, 1, CTRL_BLACK), BR(R_BODY, 1, 1, CTRL_PRESS_RIM),
            BR(R_BODY, 2, 1, CTRL_PRESS_LIGHT), BR(R_BODY, 3, -6, CTRL_PRESS_FACE),
            BR(R_BODY, -3, 1, CTRL_PLAT_DARK_SHADOW),
            BR(R_BODY, -2, 1, CTRL_PLAT_WIDGET_EDGE), BR(R_BODY, -1, 1, CTRL_BLACK),
            BR(R_3, 3, 1, CTRL_PRESS_LIGHT), BR(R_B4, -4, 1, CTRL_PLAT_DARK_SHADOW),
            /* y1-3: 3F | 66 | 87 | 96... 96 | A5 A5 | 3F */
            BR(R_B3, 0, 1, CTRL_PLAT_DARK_RING), BR(R_B3, 1, 1, CTRL_PRESS_RIM),
            BR(R_B3, 2, 1, CTRL_PRESS_FACE), BR(R_B3, 3, -6, CTRL_PLAT_DARK_SHADOW),
            BR(R_B3, -3, 2, CTRL_PLAT_WIDGET_EDGE), BR(R_B3, -1, 1, CTRL_PLAT_DARK_RING),
            /* y1-2: black | 96 | A5... A5 | black */
            BR(R_B2, 1, 1, CTRL_BLACK), BR(R_B2, 2, 1, CTRL_PLAT_DARK_SHADOW),
            BR(R_B2, 3, -5, CTRL_PLAT_WIDGET_EDGE), BR(R_B2, -2, 1, CTRL_BLACK)
        };
        const btn_run_t *t = hilited ? pressed : idle;
        int nt = hilited ? (int)(sizeof pressed / sizeof pressed[0])
                         : (int)(sizeof idle / sizeof idle[0]);
        ctrl_runs(port, x0, y0, x1, y1, t, nt);
    }

    /* Chicago label, centered. */
    int ink_part = disabled ? CTRL_PLAT_WIDGET_EDGE : (hilited ? CTRL_WHITE : CTRL_BLACK);
    uint32_t fg = ctrl_px(port, ink_part);
    uint32_t bg = ctrl_px(port, face_part);
    int label_w = text_measure(FONT_CHICAGO, ctrl->contrlTitle);
    int label_h = text_cell_height(FONT_CHICAGO);
    int lx = x0 + text_center_in(w, ctrl->contrlTitle, FONT_CHICAGO);
    int ly = y0 + (h - label_h) / 2;
    if (ly < y0 + 1) {
        ly = y0 + 1;
    }
    if (label_w > 0) {
        if (w > 6 && h > 6) {
            /* M011 /: s8_alert_modal.png x365..418 has 54 white
             * pixels at y160 and 53 C0 + one E7 at y175. The Chicago cell
             * includes blank rows outside its ink; clip its opaque erase to
             * the inner face, preserving both bevel rows and columns.
             * Ref: controls.md Sec 5.1 (Cancel x363..421,y158..177). */
            text_clip_t k = {port->visRgn, port->clipRgn,
                             x0 + 3, y0 + 3, x1 - 3, y1 - 3};
            (void)text_draw_run(&port->portBits.bm, lx, ly, ctrl->contrlTitle,
                                FONT_CHICAGO, 0u, fg, bg, &k);
        }
    }
}

static int checked_box_part(char cell, int pressed, int disabled) __attribute__((unused));
static int checked_box_part(char cell, int pressed, int disabled)
{
    if (disabled)
        return cell == 'K' ? CTRL_PLAT_WIDGET_EDGE : CTRL_PLAT_FACE;
    switch (cell) {
    case 'K': return CTRL_BLACK;
    case 'W': return pressed ? CTRL_PRESS_LIGHT : CTRL_WHITE;
    case 'a': return pressed ? FLAIR_PART_PLAT_FRAME_SHADOW : CTRL_PLAT_WIDGET_EDGE;
    case 'e': return pressed ? CTRL_PLAT_DARK_SHADOW : CTRL_PLAT_FACE;
    case 'g': return pressed ? CTRL_PRESS_RIM : CTRL_PLAT_DARK_SHADOW;
    case 'c': return pressed ? CTRL_PRESS_LIGHT : CTRL_PLAT_SHADOW;
    default:  return CTRL_BLACK;
    }
}

/* draw_check_box -- exact sampled checked art, retained unchecked gap.
 *
 * The checked branch is the 12x12 controls.md Sec 2 transcription: black
 * outline, raised 10x10 E7 tile, and black X with 96/C0 shade. Every available
 * Checked and unchecked holds from the Mac OS 8.1 Appearance control panel
 * give the pressed palette. The unchecked idle branch keeps its older art. */
static void draw_check_box(GrafPort *port, const ControlRecord *ctrl)
{
    int x0 = (int)ctrl->contrlRect.left;
    int y0 = (int)ctrl->contrlRect.top;
    int x1 = (int)ctrl->contrlRect.right;
    int y1 = (int)ctrl->contrlRect.bottom;
    int h  = y1 - y0;

    enum { BOX_SZ = 12 };   /* controls.md Sec 2: sampled 12 px footprint     */
    int box_y = y0 + (h - BOX_SZ) / 2;
    int pressed = ctrl->contrlHilite == inCheckBox;
    int disabled = ctrl->contrlHilite == 255;
    if (box_y < y0) {
        box_y = y0;
    }

    if (ctrl->contrlValue != 0 || pressed) {
        static const char profile[BOX_SZ * BOX_SZ + 1] =
            "KKKKKKKKKKKK"
            "KWWWWWWWWWeK"
            "KWeKeeeeKeaK"
            "KWeKKeeKKgaK"
            "KWeeKKKKgcaK"
            "KWeeeKKgceaK"
            "KWeeKKKKeeaK"
            "KWeKKgcKKeaK"
            "KWeKgceeKgaK"
            "KWeeceeeecaK"
            "KeaaaaaaaaaK"
            "KKKKKKKKKKKK";
        for (int y = 0; y < BOX_SZ; y++) {
            for (int x = 0; x < BOX_SZ; x++) {
                char cell = profile[y * BOX_SZ + x];
                if (ctrl->contrlValue == 0 && x > 0 && y > 0 &&
                    x < BOX_SZ - 1 && y < BOX_SZ - 1 && cell != 'W' && cell != 'a')
                    cell = 'e';
                cfill_ctrl(port, x0 + x, box_y + y, 1,
                           checked_box_part(cell, pressed, disabled));
            }
        }
    } else {
        crect_ctrl(port, x0, box_y, x0 + BOX_SZ, box_y + BOX_SZ,
                   disabled ? CTRL_PLAT_FACE : CTRL_WHITE);
        cframe_ctrl(port, x0, box_y, x0 + BOX_SZ, box_y + BOX_SZ,
                    disabled ? CTRL_PLAT_WIDGET_EDGE : CTRL_BLACK);
    }

    /* Title to the right of the box. */
    if (ctrl->contrlTitle[0]) {
        int label_h = text_cell_height(FONT_CHICAGO);
        int ly = y0 + (h - label_h) / 2;
        if (ly < y0) {
            ly = y0;
        }
        uint32_t fg = ctrl_px(port, disabled ? CTRL_PLAT_WIDGET_EDGE : CTRL_BLACK);
        uint32_t bg = ctrl_px(port, CTRL_PLAT_FACE);
        ctrl_text(port, x0 + BOX_SZ + 4, ly, ctrl->contrlTitle, fg, bg);
    }
    (void)x1;  /* suppress unused-variable warning (x1 not needed past box) */
}

static void draw_radio_profile(GrafPort *port, int x, int y, const char *profile,
                               int background, int mark)
{
    static const uint8_t parts[] = {
        ['K'] = CTRL_BLACK,
        ['a'] = CTRL_PLAT_WIDGET_EDGE,
        ['b'] = FLAIR_PART_PLAT_FRAME_SHADOW,
        ['c'] = CTRL_PLAT_CORNER,
        ['d'] = CTRL_PLAT_DARK_RING,
        ['e'] = CTRL_PLAT_FACE,
        ['g'] = CTRL_PLAT_DARK_SHADOW,
        ['m'] = CTRL_PRESS_FACE,
        ['s'] = CTRL_PRESS_LIGHT,
        ['x'] = CTRL_PRESS_RIM,
    };
    for (int row = 0; row < 12; row++) {
        for (int col = 0; col < 12; col++) {
            unsigned char cell = (unsigned char)profile[row * 12 + col];
            cfill_ctrl(port, x + col, y + row, 1, cell == '.' ? background : parts[cell]);
        }
    }
    if (mark >= 0) {
        crect_ctrl(port, x + 3, y + 4, x + 9, y + 8, mark);
        crect_ctrl(port, x + 4, y + 3, x + 8, y + 9, mark);
    }
}

/* draw_radio_button -- System-7 radio button.
 *
 * 12 px circle (approximated as a framed square + corner pixels cleared) at
 * left; filled dot if selected. Title to the right.
 * Ref: IM-I Ch 5. */
static void draw_radio_button(GrafPort *port, const ControlRecord *ctrl)
{
    /* R4.5: a radio is embedded in a dialog, not on the desktop. Keep the
     * existing unminted shape; its ambient face follows the already sampled
     * control/dialog face (s8_controls_dialog.png, sys8/controls.md sec1). */
    const int background=CTRL_PLAT_FACE;
    int x0 = (int)ctrl->contrlRect.left;
    int y0 = (int)ctrl->contrlRect.top;
    int y1 = (int)ctrl->contrlRect.bottom;
    int h  = y1 - y0;

    enum { RADIO_SZ = 12 };
    int box_y = y0 + (h - RADIO_SZ) / 2;
    int disabled = ctrl->contrlHilite == 255;
    if (box_y < y0) {
        box_y = y0;
    }

    if (disabled) {
        /* Mac OS 8.1 General Controls, Insertion Point Blinking, when
         * Appearance is frontmost. The outline and dot use the same ink. */
        static const char inactive[] =
            "....aaaa...."
            "..aaeeeeaa.."
            ".aeeeeeeeea."
            ".aeeeeeeeea."
            "aeeeeeeeeeea"
            "aeeeeeeeeeea"
            "aeeeeeeeeeea"
            "aeeeeeeeeeea"
            ".aeeeeeeeea."
            ".aeeeeeeeea."
            "..aaeeeeaa.."
            "....aaaa....";
        draw_radio_profile(port, x0, box_y, inactive, background,
                           ctrl->contrlValue != 0 ? CTRL_PLAT_WIDGET_EDGE : -1);
    } else if (ctrl->contrlHilite == inCheckBox) {
        /* Mac OS 8.1 Memory, RAM Disk On at (167,145), held with both
         * values. Use the dialog face wherever the strike is transparent. */
        static const char pressed[] =
            "....dKKd...."
            "..dKxxxxxK.."
            ".dxxssmmmgK."
            ".Kxssmmgggx."
            "dxssmmgggabx"
            "KxsmmgggaabK"
            "KxmmgggaabbK"
            "dxmgggaabbcx"
            ".dmggaabbcs."
            ".xggaabbccK."
            "..dxbbbcsK.."
            "....xKKx....";
        draw_radio_profile(port, x0, box_y, pressed, background,
                           ctrl->contrlValue != 0 ? CTRL_BLACK : -1);
    } else {
        /* White fill + black frame with cleared corner pixels. */
        crect_ctrl(port, x0, box_y, x0 + RADIO_SZ, box_y + RADIO_SZ, CTRL_WHITE);
        cframe_ctrl(port, x0, box_y, x0 + RADIO_SZ, box_y + RADIO_SZ, CTRL_BLACK);
        cfill_ctrl(port, x0,              box_y,              1, background);
        cfill_ctrl(port, x0 + RADIO_SZ-1, box_y,              1, background);
        cfill_ctrl(port, x0,              box_y + RADIO_SZ-1, 1, background);
        cfill_ctrl(port, x0 + RADIO_SZ-1, box_y + RADIO_SZ-1, 1, background);
        if (ctrl->contrlValue != 0)
            crect_ctrl(port, x0 + 3, box_y + 3,
                       x0 + RADIO_SZ - 3, box_y + RADIO_SZ - 3, CTRL_BLACK);
    }

    /* Title to the right. */
    if (ctrl->contrlTitle[0]) {
        int label_h = text_cell_height(FONT_CHICAGO);
        int ly = y0 + (h - label_h) / 2;
        if (ly < y0) {
            ly = y0;
        }
        uint32_t fg = ctrl_px(port, disabled ? CTRL_PLAT_WIDGET_EDGE : CTRL_BLACK);
        uint32_t bg = ctrl_px(port, background);
        ctrl_text(port, x0 + RADIO_SZ + 4, ly, ctrl->contrlTitle, fg, bg);
    }
}

/* Exact 8x4 Platinum arrow glyphs: widths 2/4/6/8. */
/* The 4-row arrow glyph: up when `grow` (rows 2,4,6,8 wide), else down. */
static void draw_ctrl_triangle(GrafPort *port, int cx, int top, int grow, int part)
{
    for (int row = 0; row < 4; row++) {
        int width = grow ? 2 + 2 * row : 8 - 2 * row;
        cfill_ctrl(port, cx - width / 2, top + row, width, part);
    }
}
#define draw_ctrl_up_triangle(p, cx, top, part) draw_ctrl_triangle((p), (cx), (top), 1, (part))
#define draw_ctrl_down_triangle(p, cx, top, part) draw_ctrl_triangle((p), (cx), (top), 0, (part))

static void draw_ctrl_scroll_tile(GrafPort *port,
                                  int x0, int y0, int x1, int y1, int pressed)
{
    /* Match the Finder's held tile in chrome.c. */
    static const ctrl_rect_t held[] = {
        CRX(0, 0, 0, 0, CR_X1R | CR_Y1B, FLAIR_PART_PLAT_WIDGET_EDGE),
        CRX(0, 0, -1, 1, CR_X1R, FLAIR_PART_PLAT_STRIPE_DARK),
        CRX(0, 0, 1, 0, CR_Y1B, FLAIR_PART_PLAT_STRIPE_DARK),
        CRX(1, -1, 0, 0, CR_Y0B | CR_X1R | CR_Y1B, FLAIR_PART_PLAT_WELL),
        CRX(-1, 1, 0, 0, CR_X0R | CR_X1R | CR_Y1B, FLAIR_PART_PLAT_WELL)
    };
    if (pressed) {
        ctrl_rects(port, x0, y0, x1, y1, held, (int)(sizeof held / sizeof held[0]));
        return;
    }
    /* The same raised tile as chrome.c draw_scroll_tile, as a rect table. */
    static const ctrl_rect_t tile[] = {
        CRX(0, 0, 0, 0, CR_X1R | CR_Y1B, FLAIR_PART_PLAT_FACE),
        CRX(0, 0, -1, 1, CR_X1R, FLAIR_PART_CONTENT),
        CRX(0, 0, 1, 0, CR_Y1B, FLAIR_PART_CONTENT),
        CRX(1, -1, 0, 0, CR_Y0B | CR_X1R | CR_Y1B, FLAIR_PART_PLAT_TILE_SHADOW),
        CRX(-1, 0, 0, 0, CR_X0R | CR_X1R | CR_Y1B, FLAIR_PART_PLAT_TILE_SHADOW),
        CRX(-1, 0, 0, 1, CR_X0R | CR_X1R, FLAIR_PART_PLAT_FACE),
        CRX(0, -1, 1, 0, CR_Y0B | CR_Y1B, FLAIR_PART_PLAT_FACE),
    };
    ctrl_rects(port, x0, y0, x1, y1, tile, (int)(sizeof tile / sizeof tile[0]));
}

static void draw_ctrl_scroll_well(GrafPort *port,
                                  int x0, int y0, int x1, int y1)
{
    if (x1 <= x0 || y1 <= y0) {
        return;
    }
    static const ctrl_rect_t well[] = {
        CRX(0, 0, 1, 0, CR_Y1B, FLAIR_PART_PLAT_STRIPE_DARK),
        CRX(1, 0, 2, 0, CR_Y1B, FLAIR_PART_PLAT_WIDGET_EDGE),
        CRX(2, 0, 2 + FLAIR_CHROME_SCROLL_WELL_FILL_ROWS, 0, CR_Y1B, FLAIR_PART_PLAT_WELL),
        CRX(-2, 0, -1, 0, CR_X0R | CR_X1R | CR_Y1B, FLAIR_PART_PLAT_TILE_SHADOW),
        CRX(-1, 0, 0, 0, CR_X0R | CR_X1R | CR_Y1B, FLAIR_PART_PLAT_FRAME_FACE)
    };
    ctrl_rects(port, x0, y0, x1, y1, well, (int)(sizeof well / sizeof well[0]));
    cfill_ctrl(port, x0, y0, x1 - x0, FLAIR_PART_PLAT_STRIPE_DARK);
    if (y0 + 1 < y1) {
        cfill_ctrl(port, x0, y0 + 1, x1 - x0,
                   FLAIR_PART_PLAT_WIDGET_EDGE);
    }
}

/* Transpose of the sampled horizontal 15x14 thumb matrix. Colour substitution
 * lives only in flair_look.c; test-scrollbar-look grades both actual drawers. */
static void draw_ctrl_scroll_thumb(GrafPort *port,
                                   int x0, int x1, int ty, int thumb_h)
{
    /* Face, then the leading/top and left highlight, trailing/bottom and
     * right shadow (rect table over x0..x1 x ty..ty+thumb_h). */
    static const ctrl_rect_t ramp[] = {
        CRX(0, 0, 0, 0, CR_X1R | CR_Y1B, CTRL_SB_THUMB_FACE),
        CRX(0, 0, 1, 1, 0u, FLAIR_PART_PLAT_TROUGH),
        CRX(1, 0, -1, 1, CR_X1R, CTRL_SB_THUMB_HL),
        CRX(0, 1, 1, -1, CR_Y1B, CTRL_SB_THUMB_HL),
        CRX(-1, 1, 0, -1, CR_X0R | CR_X1R | CR_Y1B, CTRL_SB_THUMB_SHADOW),
        CRX(1, -1, 0, 0, CR_Y0B | CR_X1R | CR_Y1B, CTRL_SB_THUMB_SHADOW)
    };
    ctrl_rects(port, x0, ty, x1, ty + thumb_h, ramp, (int)(sizeof ramp / sizeof ramp[0]));

    /* Four dark seven-pixel grip lines, with six-pixel highlight companions
     * one axis pixel earlier and an F3 cap at cross offset 3. */
    for (int line = 0; line < 4; line++) {
        int companion_y = ty + 3 + 2 * line;
        int grip_y = companion_y + 1;
        cfill_ctrl(port, x0 + 3, companion_y, 1,
                   FLAIR_PART_PLAT_TROUGH);
        cfill_ctrl(port, x0 + 4, companion_y, 6, CTRL_SB_THUMB_HL);
        cfill_ctrl(port, x0 + 4, grip_y, 7, CTRL_SB_THUMB_GRIP);
    }
}

/* draw_scrollbar -- vertical Mac OS 8.1 Platinum scrollbar.
 *
 * Enabled: black frame/separators, raised arrow tiles, recessed five-value
 * well, and a fixed 15px accent thumb positioned by value/min/max.
 * Disabled (contrlHilite==255): flat F3 interior, gray separators/arrows, no
 * thumb. Proportional sizing is honestly deferred to R1.5 /.
 * Ref:../system7-decomp/specs/sys8/scrollbars.md Sec 1-5 (SAMPLED). */
static void draw_scrollbar(GrafPort *port, const ControlRecord *ctrl)
{
    int x0 = (int)ctrl->contrlRect.left;
    int y0 = (int)ctrl->contrlRect.top;
    int x1 = (int)ctrl->contrlRect.right;
    int y1 = (int)ctrl->contrlRect.bottom;
    int h = y1 - y0;
    int btn = SB_ARROW;
    int disabled = ctrl->contrlHilite == 255;

    if (x1 - x0 != FLAIR_CHROME_SCROLLBAR_W ||
        h < 2 * btn + SB_THUMB_MIN) {
        return;
    }

    int top_sep = y0 + btn - 1;
    int bottom_sep = y1 - btn;
    int track_top = top_sep + 1;
    int track_bot = bottom_sep;
    int cx = x0 + FLAIR_CHROME_SCROLLBAR_W / 2;

    crect_ctrl(port, x0 + 1, y0 + 1, x1 - 1, y1 - 1,
               FLAIR_PART_PLAT_TROUGH);
    cframe_ctrl(port, x0, y0, x1, y1, CTRL_BLACK);

    if (disabled) {
        cfill_ctrl(port, x0 + 1, top_sep, x1 - x0 - 2,
                   FLAIR_PART_PLAT_INACTIVE_FRAME);
        cfill_ctrl(port, x0 + 1, bottom_sep, x1 - x0 - 2,
                   FLAIR_PART_PLAT_INACTIVE_FRAME);
        draw_ctrl_up_triangle(port, cx, y0 + 6,
                              FLAIR_PART_PLAT_WIDGET_EDGE);
        draw_ctrl_down_triangle(port, cx, y1 - 10,
                                FLAIR_PART_PLAT_WIDGET_EDGE);
        return;
    }

    int thumb_h = SB_THUMB_MIN;
    int ty = (int)ctrl_thumb_y(ctrl);
    int leading_sep = ty - 1;
    int trailing_sep = ty + thumb_h;
    int sep_part = FLAIR_PART_FRAME;

    draw_ctrl_scroll_well(port, x0 + 1, track_top,
                          x1 - 1, leading_sep);
    draw_ctrl_scroll_well(port, x0 + 1, trailing_sep + 1,
                          x1 - 1, track_bot);
    draw_ctrl_scroll_thumb(port, x0 + 1, x1 - 1, ty, thumb_h);
    draw_ctrl_scroll_tile(port, x0 + 1, y0 + 1, x1 - 1, top_sep,
                          ctrl->contrlHilite == inUpButton);
    draw_ctrl_scroll_tile(port, x0 + 1, bottom_sep + 1,
                          x1 - 1, y1 - 1, ctrl->contrlHilite == inDownButton);

    cfill_ctrl(port, x0 + 1, top_sep, x1 - x0 - 2, sep_part);
    cfill_ctrl(port, x0 + 1, bottom_sep, x1 - x0 - 2, sep_part);
    cfill_ctrl(port, x0 + 1, leading_sep, x1 - x0 - 2, sep_part);
    cfill_ctrl(port, x0 + 1, trailing_sep, x1 - x0 - 2, sep_part);
    draw_ctrl_up_triangle(port, cx, y0 + 6, FLAIR_PART_FRAME);
    draw_ctrl_down_triangle(port, cx, y1 - 10, FLAIR_PART_FRAME);
}

/* draw_progress_bar -- the Mac OS 8.1 Platinum DETERMINATE progress bar
 * (Appearance CDEF 5), the FILE COPY bar (PRD Sec 6.5, ).
 *
 * Every pixel class is spec/progress_platinum.h, transcribed from the minted
 * Finder copy window (../system7-decomp/re/mint-results-s8-progress.md). The
 * lavender rungs resolve through the ratified lavender->teal roles (Platinum base
 * OQ-2/OQ-3; the scroll thumb's H/P/S/R mapping, flair_look.c ):
 * no new colour row. A rect that is not FLAIR_PROGRESS_H tall draws nothing
 * (the only measured CDEF 5 height; never a guessed stretch, source provenance).
 * progress flat patch  relapses to the retired flat bar. */
static int prog_part(char c)
{
    switch (c) {
    case '1': return CTRL_PROG_H;       /* #DADAFF -> white            */
    case '2': return CTRL_PROG_P;       /* #B3B3FF -> teal             */
    case '3': return CTRL_PROG_S;       /* #8787DA -> dark teal        */
    case '4': return CTRL_PROG_R;       /* #5454B3 -> dark teal        */
    case 'D': return CTRL_PROG_CAP;     /* #000077 -> menu dark edge   */
    case 'K': return CTRL_BLACK;
    case '7': return CTRL_PROG_TRACK_EDGE; /* #777777                  */
    case 'A': return CTRL_PLAT_WIDGET_EDGE; /* #A5A5A5                 */
    case 'C': return CTRL_PLAT_CORNER;  /* #CDCDCD                     */
    case 'E': return CTRL_PLAT_FACE;    /* #E7E7E7                     */
    case 'L': return CTRL_PLAT_SHADOW;  /* #C0C0C0                     */
    default:  return CTRL_WHITE;        /* 'W' #FFFFFF                 */
    }
}

static void draw_progress_bar(GrafPort *port, const ControlRecord *ctrl)
{
    int x0 = (int)ctrl->contrlRect.left;
    int y0 = (int)ctrl->contrlRect.top;
    int x1 = (int)ctrl->contrlRect.right;
    int y1 = (int)ctrl->contrlRect.bottom;
    if (y1 - y0 != FLAIR_PROGRESS_H || x1 - x0 < 2 * FLAIR_PROGRESS_INSET + 1) {
        return;
    }
    /* Etched outer edge and the black frame. */
    cfill_ctrl(port, x0, y0, x1 - x0 - 1, CTRL_PLAT_SHADOW);
    for (int y = y0; y < y1 - 1; y++) cfill_ctrl(port, x0, y, 1, CTRL_PLAT_SHADOW);
    cfill_ctrl(port, x0 + 1, y1 - 1, x1 - x0 - 1, CTRL_WHITE);
    for (int y = y0 + 1; y < y1; y++) cfill_ctrl(port, x1 - 1, y, 1, CTRL_WHITE);
    cframe_ctrl(port, x0 + 1, y0 + 1, x1 - 1, y1 - 1, CTRL_BLACK);

    int L = x0 + FLAIR_PROGRESS_INSET, R = x1 - 1 - FLAIR_PROGRESS_INSET;
    int f = (int)ctrl_progress_fill_px(ctrl);
    int E = L + f - 1;                 /* the black edge column (f > 0)  */
    int T = f > 0 ? E + 1 : L;         /* first track column             */
    for (int r = 0; r < FLAIR_PROGRESS_ROWS; r++) {
        int y = y0 + FLAIR_PROGRESS_INSET + r;
        for (int x = L; x <= R; x++) {
            char c;
            if (f > 0 && x == E) {
                c = 'K';
            } else if (f > 0 && x < E) {
                if (f <= FLAIR_PROGRESS_SOLID_MAX) c = '4';
                else if (x == L)     c = '3';
                else if (x == L + 1) c = FLAIR_PROGRESS_COL1[r];
                else if (x == E - 1) c = FLAIR_PROGRESS_CAP1[r];
                else if (x == E - 2) c = FLAIR_PROGRESS_CAP2[r];
                else if (x == E - 3) c = FLAIR_PROGRESS_CAP3[r];
                else                 c = FLAIR_PROGRESS_BODY[r];
            } else if (x == T) {
                c = '7';
            } else if (x == T + 1) {
                c = 'A';
            } else if (r == 0) {
                c = x == R ? 'C' : 'A';
            } else if (r == FLAIR_PROGRESS_ROWS - 1) {
                c = 'E';
            } else {
                c = x == R ? 'E' : 'C';
            }
            cfill_ctrl(port, x, y, 1, prog_part(c));
        }
    }
}

/* DrawControlDefaultRing -- Dialog Manager defaultItem decoration.
 *
 * The ring bounds are InsetRect(button,-3,-3). The two-pixel moat is E7/C0
 * on top/left and C0/96 on bottom/right. The button is drawn afterward and
 * covers the moat's inner boundary. Ref: controls.md Sec 5.2. */
void DrawControlDefaultRing(GrafPort *port, const ControlRecord *ctrl)
{
    CTRL_REQUIRE(port && ctrl);
    if (port == 0 || ctrl == 0 || ctrl->contrlType != pushButton ||
        !ctrl->contrlVis) {
        return;
    }
    int bx0 = (int)ctrl->contrlRect.left;
    int by0 = (int)ctrl->contrlRect.top;
    int bx1 = (int)ctrl->contrlRect.right;
    int by1 = (int)ctrl->contrlRect.bottom;
    int x0 = bx0 - 3;
    int y0 = by0 - 3;
    int x1 = bx1 + 3;
    int y1 = by1 + 3;

    if (bx1 <= bx0 || by1 <= by0) {
        return;
    }

    /* The expanded bounds [x0,x1) x [y0,y1) (x0 = bx0 - 3...) as one run
     * table, in the original paint order: the sampled E7 field, the
     * one-pixel rounded black ring with its 3F smoothing pixels, then the
     * straight moat legs (E7/C0 top+left, C0/96 bottom+right); DrawControl
     * overlays the central button next. */
    static const btn_run_t ring[] = {
        BR(R_TOP, 0, 0, CTRL_PLAT_FACE), BR(R_1, 0, 0, CTRL_PLAT_FACE),
        BR(R_2, 0, 0, CTRL_PLAT_FACE),
        BR(R_B3, 0, 0, CTRL_PLAT_FACE), BR(R_B2, 0, 0, CTRL_PLAT_FACE),
        BR(R_BOT, 0, 0, CTRL_PLAT_FACE),
        BR(R_BODY, 0, 3, CTRL_PLAT_FACE), BR(R_BODY, -3, 3, CTRL_PLAT_FACE),
        BR(R_TOP, 3, -6, CTRL_BLACK), BR(R_BOT, 3, -6, CTRL_BLACK),
        BR(R_BODY, 0, 1, CTRL_BLACK), BR(R_BODY, -1, 1, CTRL_BLACK),
        BR(R_TOP, 2, 1, CTRL_PLAT_DARK_RING), BR(R_TOP, -3, 1, CTRL_PLAT_DARK_RING),
        BR(R_BOT, 2, 1, CTRL_PLAT_DARK_RING), BR(R_BOT, -3, 1, CTRL_PLAT_DARK_RING),
        BR(R_1, 1, 1, CTRL_BLACK), BR(R_1, -2, 1, CTRL_BLACK),
        BR(R_B2, 1, 1, CTRL_BLACK), BR(R_B2, -2, 1, CTRL_BLACK),
        BR(R_2, 0, 1, CTRL_PLAT_DARK_RING), BR(R_2, -1, 1, CTRL_PLAT_DARK_RING),
        BR(R_B3, 0, 1, CTRL_PLAT_DARK_RING), BR(R_B3, -1, 1, CTRL_PLAT_DARK_RING),
        BR(R_1, 3, -6, CTRL_PLAT_FACE), BR(R_2, 3, -6, CTRL_PLAT_SHADOW),
        BR(R_BODY, 1, 1, CTRL_PLAT_FACE), BR(R_BODY, 2, 1, CTRL_PLAT_SHADOW),
        BR(R_BODY, -3, 1, CTRL_PLAT_SHADOW), BR(R_BODY, -2, 1, CTRL_PLAT_DARK_SHADOW),
        BR(R_B3, 3, -6, CTRL_PLAT_SHADOW), BR(R_B2, 3, -6, CTRL_PLAT_DARK_SHADOW)
    };
    ctrl_runs(port, x0, y0, x1, y1, ring, (int)(sizeof ring / sizeof ring[0]));
    /* R4.5 independent whole-ring gate exposed the old radius-3 corners.
     * Ref: s8_alert_modal.png x432..496,y155..180: radius4, asymmetric
     * sampled smoothing/moat. These are the four 5x5 corner crops; straight
     * legs above remain stretchable. The oracle reads the PNG independently.
     * Named mutant restores the old corners. */
    static const char corners[4][5][6]={
        {"...dK","..K..",".K..C","d..CS","K.CSK"},
        {"Kd...",".AK..","CCHK.","SCCGd","KSCSK"},
        {"K.CSK","dACCS",".KHCC","..KGS","...dK"},
        {"KSCSK","SCGSd","CGSK.","SSK..","Kd..."}
    };
    for(unsigned k=0;k<4;k++)for(int y=0;y<5;y++)for(int x=0;x<5;x++) {
        char c=corners[k][y][x];int part=CTRL_PLAT_FACE;
        if(c=='K')part=CTRL_BLACK;else if(c=='d')part=CTRL_PLAT_DARK_RING;
        else if(c=='C')part=CTRL_PLAT_SHADOW;else if(c=='S')part=CTRL_PLAT_DARK_SHADOW;
        else if(c=='A')part=FLAIR_PART_PLAT_FRAME_FACE;else if(c=='H')part=CTRL_PLAT_CORNER;
        else if(c=='G')part=CTRL_PLAT_WIDGET_EDGE;
        cfill_ctrl(port,(k&1?x1-5:x0)+x,(k&2?y1-5:y0)+y,1,part);
    }

}

/* ===========================================================================
 * DrawControl (dispatch by contrlType)
 * ===========================================================================*/
void DrawControl(GrafPort *port, ControlRecord *ctrl)
{
    CTRL_REQUIRE(port && ctrl);
    if (port == 0 || ctrl == 0) {
        return;                                 /* fail-loud guard      */
    }
    if (!ctrl->contrlVis) {
        return;
    }

    switch (ctrl->contrlType) {
    case pushButton:
        draw_push_button(port, ctrl);
        break;
    case checkBox:
        draw_check_box(port, ctrl);
        break;
    case radioButton:
        draw_radio_button(port, ctrl);
        break;
    case scrollBar:
        draw_scrollbar(port, ctrl);
        break;
    case progressBar:
        draw_progress_bar(port, ctrl);
        break;
    default:
        break;   /* unknown type: no-op (fail-soft for forward compat)         */
    }
}

/* ===========================================================================
 * POINT-IN-RECT HELPER  (pure geometry; no clip check needed for hit-testing)
 * ===========================================================================*/
static int pt_in_rect(flair_point_t pt, rgn_rect_t r)
{
    return (pt.h >= r.left && pt.h < r.right &&
            pt.v >= r.top  && pt.v < r.bottom);
}

/* ===========================================================================
 * TestControl -- hit-test a point; return part code or 0.
 * ===========================================================================*/
int16_t TestControl(const ControlRecord *ctrl, flair_point_t pt)
{
    CTRL_REQUIRE(ctrl);
    if (ctrl && ctrl->contrlHilite == 255) return 0;
    if (ctrl == 0 || !ctrl->contrlVis) {
        return 0;
    }

    /* Quick outer bounds check. */
    if (!pt_in_rect(pt, ctrl->contrlRect)) {
        return 0;
    }

    switch (ctrl->contrlType) {
    case pushButton:
        return inButton;

    case checkBox:
    case radioButton:
        return inCheckBox;

    case scrollBar: {
        int x0  = (int)ctrl->contrlRect.left;
        int y0  = (int)ctrl->contrlRect.top;
        int x1  = (int)ctrl->contrlRect.right;
        int y1  = (int)ctrl->contrlRect.bottom;
        int btn = SB_ARROW;
        int h   = y1 - y0;

        /* Must be at least wide enough to have a scrollbar. */
        /* exactly the draw_scrollbar geometry predicate. */
        if (x1 - x0 != FLAIR_CHROME_SCROLLBAR_W || h < 2 * btn + SB_THUMB_MIN)
            return 0;

        int y = (int)pt.v;
        (void)x0; (void)x1;

        /* Up-arrow button: [y0, y0+btn) */
        if (y < y0 + btn) {
            return inUpButton;
        }
        /* Down-arrow button: [y1-btn, y1) */
        if (y >= y1 - btn) {
            return inDownButton;
        }

        /* Track region: [y0+btn, y1-btn) */
        int16_t ty     = ctrl_thumb_y(ctrl);
        int     thumb_h = SB_THUMB_MIN;
        int     thumb_bot = (int)ty + thumb_h;

        if (y >= (int)ty && y < thumb_bot) {
            return inThumb;
        }
        if (y < (int)ty) {
            return inPageUp;
        }
        return inPageDown;
    }

    case progressBar:
        /* Progress bars are display-only; no sub-parts to hit. */
        return inButton;

    default:
        return inButton;
    }
}

/* ===========================================================================
 * TrackControl -- follow a point sequence; return final part code.
 *
 * Deterministic: pure function of pts[] and ctrl state. No hardware,
 * no ISR, no PIT. For thumb drag, updates contrlValue proportionally.
 * ===========================================================================*/
int16_t TrackControl(ControlRecord *ctrl,
                     const flair_point_t *pts, uint32_t n_pts)
{
    CTRL_REQUIRE(ctrl && pts);
    if (ctrl && ctrl->contrlHilite == 255) return 0;
    if (ctrl == 0 || pts == 0 || n_pts == 0) {
        return 0;
    }

    /* Determine the initial part from the first point. */
    int16_t initial_part = TestControl(ctrl, pts[0]);
    if (initial_part == 0) {
        ctrl->contrlHilite = 0;
        return 0;
    }

    /* Hilite the pressed part. */
    ctrl->contrlHilite = initial_part;

    /* For thumb drag: remember the initial thumb_y. */
    int16_t drag_start_y  = 0;
    if (initial_part == inThumb) {
        drag_start_y = ctrl_thumb_y(ctrl);
    }

    int16_t last_part = initial_part;
    for (uint32_t i = 1; i < n_pts; i++) {
        flair_point_t cur = pts[i];
        int16_t cur_part  = TestControl(ctrl, cur);

        if (initial_part == inThumb) {
            /* Thumb drag: update value proportionally from vertical delta. */
            /* Compute new thumb_y by offsetting from drag_start_y. */
            int delta   = (int)cur.v - (int)pts[0].v;
            int new_ty  = (int)drag_start_y + delta;
            int16_t new_val = ctrl_value_from_thumb_y(ctrl, (int16_t)new_ty);
            SetControlValue(ctrl, new_val);
            /* Update last_part based on whether still in thumb region. */
            last_part = TestControl(ctrl, cur);
        } else {
            /* Non-thumb parts: hilite only while inside the original part. */
            if (cur_part == initial_part) {
                ctrl->contrlHilite = initial_part;
                last_part = initial_part;
            } else {
                ctrl->contrlHilite = 0;
                last_part = 0;
            }
        }
    }

    /* Restore hilite after tracking. */
    ctrl->contrlHilite = 0;

    /* Return the part code of the final point, or 0 if outside. */
    return last_part;
}
