/* test_control.c -- the FLAIR Control Manager property suite (THE ORACLE).
 *
 *  ("FLAIR Control Manager: buttons, scrollbars, progress bar").
 * Ref:   clipped Toolbox drawing ("Control Manager -- ControlRecord {value/min/max,
 *          contrlHilite, contrlRect}; part-codes inButton, inCheckBox,
 *          inUpButton/inDownButton/inPageUp/inPageDown/inThumb. Buttons,
 *          scrollbars, the FILE COPY progress bar."); MTE Ch 5 "The Control
 *          Manager"; spec/chrome_metrics.h (FLAIR_CHROME_SCROLLBAR_W=16).
 *        os/flair/control.{c,h} (the unit under test; the artifact freestanding C).
 *../system7-decomp/specs/sys8/scrollbars.md Sec 1-5 (sampled
 *          Platinum face, thumb anatomy, and disabled state).
 *        harness/render/render.{c,h} (host render skeleton, the dual-compile path
 *          that runs the SAME freestanding draw code on a host offscreen).
 *        harness/proptest/test_chrome.c + test_window.c (the harness idiom this
 *          suite mirrors: TEST_HARNESS/CHECK/TEST_SUMMARY + seeded LCG + render).
 *        independent checks (the oracle is the truth), film canon (look like the frame),
 *        mutation checks (mutation-proven), reproducibility (seeded LCG + deterministic),
 *        ASCII source.
 *
 * THE PROPERTIES (in order of decisiveness):
 *
 *  1. SCROLLBAR MATH: thumb position (ctrl_thumb_y) derived from value/min/max
 *     is correct AND INVERTIBLE: for a sampled set of values the forward pass
 *     (value -> thumb_y) followed by the inverse (thumb_y -> value) roundtrips
 *     to the original value (modulo integer rounding to the nearest step).
 *     The 16 px scrollbar width, 15 px fixed thumb, and arrow-button geometry
 *     are verified. Proportional sizing stays deferred until R1.5 supplies a
 *     visible/content range; position remains value/min/max driven.
 *     TestControl returns the right part code per region:
 *       up-arrow / page-up / thumb / page-down / down-arrow.
 *
 *  2. VALUE CLAMPING: SetControlValue clamps to [min,max]; out-of-range values
 *     are stored as min or max, never exceeding the range.
 *
 *  3. PROGRESS BAR: value/max -> filled pixel width via ctrl_progress_fill_px
 *     is correct; 0% -> 0 px, 100% -> inner_w px, 50% -> inner_w/2 px.
 *     Edge cases: value==0, value==max.
 *
 *  4. BUTTON: TestControl returns inButton inside the contrlRect, 0 outside.
 *     TrackControl with a pts[] sequence entirely inside returns inButton;
 *     TrackControl releasing outside returns 0. Centered Chicago title x
 *     via text_measure / text_center_in.
 *
 *  5. DRAW: render a checked checkbox + push button + vertical scrollbar +
 *     progress bar into
 *     a host 8bpp offscreen via the render skeleton (the dual-compile path).
 *     Assert key pixels:
 *       - Checked checkbox: the exact 12x12 sampled raised tile + shaded X.
 *       - Button: sampled rounded-corner ramp, asymmetric bevel, and face.
 *       - Scrollbar: five-value recessed well; raised arrow tiles; black
 *         separators; a 15 px two-tone teal thumb with four grip lines and
 *         companions; and the distinct flat disabled face.
 *       - Progress bar: the filled band (CTRL_ACCENT) occupies exactly
 *         ctrl_progress_fill_px pixels of the inner width; the remaining
 *         inner area is CTRL_WHITE.
 *
 * regression patches, each MUST drive this oracle RED:
 *   thumb off patch  -- thumb y computed with wrong factor.
 *                                => property 1 (scrollbar math) goes RED.
 *   no clamp patch   -- SetControlValue does not clamp.
 *                                => property 2 (clamping) goes RED.
 *   thumb 16 patch           -- restores the heritage 16 px thumb.
 *                                => thumb metric/anatomy leg goes RED.
 *   disabled enabled look patch -- disabled bar uses the enabled face.
 *                                => disabled-state leg goes RED.
 *   check fill patch      -- checked box relapses to accent fill.
 *                                => exact checked-box profile goes RED.
 *   btn flat patch        -- push button loses its Platinum bevel.
 *                                => corner/bevel pixel legs go RED.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "render.h"             /* host render skeleton (-Iharness/render)     */
#include "control.h"            /* the Control Manager under test (-Ios/flair) */
#include "chrome_metrics.h"     /* FLAIR_CHROME_SCROLLBAR_W (-Ispec)           */
#include "chrome_fidelity_golden.h" /* independent sampled scrollbar rows       */
#include "text.h"               /* text_measure / text_center_in (-Ios/flair)  */
#include "test_assert.h"        /* TEST_HARNESS/CHECK/TEST_SUMMARY (-Iseed)    */
#include "alert_capture.h"
#include "progress_golden.h"   /*: the minted CDEF 5 captures */

TEST_HARNESS();

/* ===========================================================================
 * Seeded LCG (reproducibility -- deterministic across runs; mirrors test_window/region)
 * ===========================================================================*/
static uint32_t g_seed = 0x4354524Cu; /* "CTRL" */
static uint32_t lcg(void)
{
    g_seed = g_seed * 1103515245u + 12345u;
    return g_seed;
}

/* ===========================================================================
 * RENDER HELPERS  (mirrors test_chrome.c render_one idiom)
 * ===========================================================================*/
static int render_one(render_ctx_t *ctx, uint32_t bpp)
{
    render_boot_info_t boot;
    memset(&boot, 0, sizeof boot);
    boot.lfb_bpp    = bpp;
    boot.lfb_width  = 640u;
    boot.lfb_height = 480u;
    boot.lfb_pitch  = 0u;      /* tight */
    return render_ctx_init(ctx, &boot);
}

/* Palette index at (x,y) in the 8bpp offscreen. */
static uint32_t pidx(const render_ctx_t *ctx, uint32_t x, uint32_t y)
{
    return render_pixel_index(ctx, x, y);
}

static uint32_t checked_profile_idx(char cell)
{
    switch (cell) {
    case 'K': return FG_CTRL_FRAME_IDX;
    case 'W': return FG_CTRL_HIGHLIGHT_IDX;
    case 'a': return FG_CTRL_WIDGET_EDGE_IDX;
    case 'e': return FG_CTRL_FACE_IDX;
    case 'g': return FG_CTRL_DARK_SHADOW_IDX;
    case 'c': return FG_CTRL_SHADOW_IDX;
    default:  return 0xFFFFFFFFu;
    }
}

static int count_rgb(const render_ctx_t *ctx,
                     int x0, int y0, int x1, int y1, uint32_t want)
{
    int n = 0;
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            if (render_pixel_rgb(ctx, (uint32_t)x, (uint32_t)y) == want) {
                n++;
            }
        }
    }
    return n;
}

/* ===========================================================================
 * PROPERTY 1 -- SCROLLBAR MATH: thumb y correctness + INVERTIBILITY
 *
 * For a set of sampled values (0%, 25%, 50%, 75%, 100% of range, plus a
 * seeded random set), verify:
 *   (a) ctrl_thumb_y(ctrl) places the thumb within the track region.
 *   (b) ctrl_value_from_thumb_y(ctrl, ctrl_thumb_y(ctrl)) roundtrips to the
 *       original value (within +-1 due to integer division truncation).
 *   (c) The part codes: a point in the up-arrow button -> inUpButton; just
 *       above the thumb -> inPageUp; inside the thumb -> inThumb; below the
 *       thumb -> inPageDown; in the down-arrow -> inDownButton.
 * ===========================================================================*/
static void test_scrollbar_math(void)
{
    /* Build a standard scrollbar: 16px wide, 200 px tall, value range 0..100 */
    ControlRecord sb;
    rgn_rect_t r;
    r.top = 50; r.left = 200; r.bottom = 250; r.right = 216;
    control_init(&sb, scrollBar, r, 0, 0, 100, 1, "");

    int track_top = (int)r.top    + SB_ARROW;  /* = 50 + 16 = 66              */
    int track_bot = (int)r.bottom - SB_ARROW;  /* = 250 - 16 = 234            */
    int track_h   = track_bot - track_top;      /* = 168                       */
    int thumb_h   = SB_THUMB_MIN;               /* = 16                        */
    char msg[200];

    /* Width assertion: FLAIR_CHROME_SCROLLBAR_W */
    snprintf(msg, sizeof msg,
             "scrollbar rect width must be FLAIR_CHROME_SCROLLBAR_W=%d",
             FLAIR_CHROME_SCROLLBAR_W);
    CHECK((int)r.right - (int)r.left == FLAIR_CHROME_SCROLLBAR_W, msg);

    /* Arrow button size assertion: SB_ARROW == FLAIR_CHROME_SCROLLBAR_W */
    snprintf(msg, sizeof msg,
             "SB_ARROW (%d) must equal FLAIR_CHROME_SCROLLBAR_W (%d)",
             SB_ARROW, FLAIR_CHROME_SCROLLBAR_W);
    CHECK(SB_ARROW == FLAIR_CHROME_SCROLLBAR_W, msg);
    CHECK(SB_THUMB_MIN == FG_SB_THUMB_MIN,
          "Control Manager thumb floor must be sampled 15 px, not heritage 16 px");

    /* Track height sanity. */
    CHECK(track_h > thumb_h, "track_h must be larger than thumb_h for a 200px bar");

    /* Sampled values: 0, 25, 50, 75, 100 */
    int test_vals[5] = { 0, 25, 50, 75, 100 };
    for (int i = 0; i < 5; i++) {
        SetControlValue(&sb, (int16_t)test_vals[i]);
        int16_t ty = ctrl_thumb_y(&sb);

        snprintf(msg, sizeof msg,
                 "thumb_y (value=%d) must be >= track_top (%d)",
                 test_vals[i], track_top);
        CHECK((int)ty >= track_top, msg);

        snprintf(msg, sizeof msg,
                 "thumb_y (value=%d) must be <= track_bot - thumb_h (%d)",
                 test_vals[i], track_bot - thumb_h);
        CHECK((int)ty <= track_bot - thumb_h, msg);

        /* INVERTIBILITY: round-trip value -> thumb_y -> value */
        int16_t recovered = ctrl_value_from_thumb_y(&sb, ty);
        snprintf(msg, sizeof msg,
                 "thumb roundtrip: value %d -> ty=%d -> recovered=%d (must be within 1)",
                 test_vals[i], (int)ty, (int)recovered);
        /* Integer division may introduce up to 1 unit of error. */
        int diff = (int)recovered - test_vals[i];
        if (diff < 0) {
            diff = -diff;
        }
        CHECK(diff <= 1, msg);
    }

    /* Value=0: thumb at track_top. */
    SetControlValue(&sb, 0);
    CHECK(ctrl_thumb_y(&sb) == (int16_t)track_top,
          "at value=0 thumb_y must be track_top");

    /* Value=100 (max): thumb at track_bot - thumb_h. */
    SetControlValue(&sb, 100);
    int16_t ty_max = ctrl_thumb_y(&sb);
    snprintf(msg, sizeof msg,
             "at value=max thumb_y=%d must be track_bot - thumb_h = %d",
             (int)ty_max, track_bot - thumb_h);
    CHECK((int)ty_max == track_bot - thumb_h, msg);

    /* Value=50: thumb at midpoint of moveable range. */
    SetControlValue(&sb, 50);
    {
        int moveable = track_h - thumb_h;
        int expected = track_top + 50 * moveable / 100;
        int16_t ty50 = ctrl_thumb_y(&sb);
        snprintf(msg, sizeof msg,
                 "at value=50 thumb_y=%d must equal expected mid=%d",
                 (int)ty50, expected);
        int d = (int)ty50 - expected;
        if (d < 0) {
            d = -d;
        }
        CHECK(d <= 1, msg);
    }

    /* LCG random sample: 20 values, all roundtrip within 2 */
    for (int t = 0; t < 20; t++) {
        int v = (int)(lcg() % 101);   /* [0, 100] */
        SetControlValue(&sb, (int16_t)v);
        int16_t ty = ctrl_thumb_y(&sb);
        int16_t rv = ctrl_value_from_thumb_y(&sb, ty);
        int d = (int)rv - v;
        if (d < 0) {
            d = -d;
        }
        snprintf(msg, sizeof msg,
                 "LCG scrollbar roundtrip: v=%d -> ty=%d -> rv=%d (diff %d, must be <=1)",
                 v, (int)ty, (int)rv, d);
        CHECK(d <= 1, msg);
    }

    /* ===========================================================================
     * PART-CODE TESTS: TestControl returns the right code per region.
     * ===========================================================================*/
    SetControlValue(&sb, 50);

    /* Up-arrow button region: pt at top of scrollbar. */
    {
        flair_point_t pt;
        pt.v = r.top + 4;             /* well inside up-arrow button            */
        pt.h = r.left + (FLAIR_CHROME_SCROLLBAR_W / 2);
        int16_t code = TestControl(&sb, pt);
        CHECK(code == inUpButton, "point in up-arrow button -> inUpButton");
    }
    /* Down-arrow button region. */
    {
        flair_point_t pt;
        pt.v = r.bottom - 4;          /* well inside down-arrow button          */
        pt.h = r.left + (FLAIR_CHROME_SCROLLBAR_W / 2);
        int16_t code = TestControl(&sb, pt);
        CHECK(code == inDownButton, "point in down-arrow button -> inDownButton");
    }
    /* Thumb region: use ctrl_thumb_y to locate the thumb and probe its center. */
    {
        int16_t ty  = ctrl_thumb_y(&sb);
        flair_point_t pt;
        pt.v = (int16_t)((int)ty + SB_THUMB_MIN / 2);
        pt.h = r.left + (FLAIR_CHROME_SCROLLBAR_W / 2);
        int16_t code = TestControl(&sb, pt);
        CHECK(code == inThumb, "point in thumb -> inThumb");
    }
    /* Page-up: between up-arrow bottom and thumb top. */
    {
        int16_t ty  = ctrl_thumb_y(&sb);
        int pup_y = (track_top + (int)ty) / 2;  /* midway in page-up region    */
        if (pup_y >= track_top && pup_y < (int)ty) {
            flair_point_t pt;
            pt.v = (int16_t)pup_y;
            pt.h = r.left + (FLAIR_CHROME_SCROLLBAR_W / 2);
            int16_t code = TestControl(&sb, pt);
            CHECK(code == inPageUp, "point above thumb in track -> inPageUp");
        }
    }
    /* Page-down: between thumb bottom and down-arrow top. */
    {
        int16_t ty  = ctrl_thumb_y(&sb);
        int pdn_y = ((int)ty + SB_THUMB_MIN + track_bot) / 2;
        if (pdn_y > (int)ty + SB_THUMB_MIN && pdn_y < track_bot) {
            flair_point_t pt;
            pt.v = (int16_t)pdn_y;
            pt.h = r.left + (FLAIR_CHROME_SCROLLBAR_W / 2);
            int16_t code = TestControl(&sb, pt);
            CHECK(code == inPageDown, "point below thumb in track -> inPageDown");
        }
    }
    /* Point outside the scrollbar rect -> 0. */
    {
        flair_point_t pt;
        pt.v = r.top - 5;
        pt.h = r.left + 4;
        int16_t code = TestControl(&sb, pt);
        CHECK(code == 0, "point above scrollbar rect -> 0");
    }
}

/* ===========================================================================
 * PROPERTY 2 -- VALUE CLAMPING
 * ===========================================================================*/
static void test_value_clamping(void)
{
    ControlRecord ctrl;
    rgn_rect_t r;
    r.top = 10; r.left = 10; r.bottom = 30; r.right = 100;
    control_init(&ctrl, pushButton, r, 50, 0, 100, 1, "OK");

    char msg[160];

    /* SetControlValue within range. */
    SetControlValue(&ctrl, 60);
    CHECK(GetControlValue(&ctrl) == 60, "SetControlValue(60) -> GetControlValue==60");

    /* SetControlValue below min -> clamped to min. */
    SetControlValue(&ctrl, -10);
    snprintf(msg, sizeof msg,
             "SetControlValue(-10) below min(0) -> clamped to 0, got %d",
             (int)GetControlValue(&ctrl));
    CHECK(GetControlValue(&ctrl) == 0, msg);

    /* SetControlValue above max -> clamped to max. */
    SetControlValue(&ctrl, 200);
    snprintf(msg, sizeof msg,
             "SetControlValue(200) above max(100) -> clamped to 100, got %d",
             (int)GetControlValue(&ctrl));
    CHECK(GetControlValue(&ctrl) == 100, msg);

    /* SetControlValue at exactly min and max: no clamping needed. */
    SetControlValue(&ctrl, 0);
    CHECK(GetControlValue(&ctrl) == 0, "SetControlValue(0)==min is exact");
    SetControlValue(&ctrl, 100);
    CHECK(GetControlValue(&ctrl) == 100, "SetControlValue(100)==max is exact");

    /* Range with non-zero min. */
    ControlRecord ctrl2;
    r.top = 10; r.left = 10; r.bottom = 30; r.right = 100;
    control_init(&ctrl2, scrollBar, r, 50, 20, 80, 1, "");
    SetControlValue(&ctrl2, 10);
    CHECK(GetControlValue(&ctrl2) == 20, "value below min(20) clamped to 20");
    SetControlValue(&ctrl2, 90);
    CHECK(GetControlValue(&ctrl2) == 80, "value above max(80) clamped to 80");
    SetControlValue(&ctrl2, 50);
    CHECK(GetControlValue(&ctrl2) == 50, "value 50 in [20,80] stored exact");

    /* LCG clamping: random out-of-range values; all must be clamped. */
    for (int t = 0; t < 20; t++) {
        int v = (int)(lcg() % 300) - 50;  /* [-50, 249] */
        SetControlValue(&ctrl, (int16_t)v);
        int got = (int)GetControlValue(&ctrl);
        int expected = v < 0 ? 0 : (v > 100 ? 100 : v);
        snprintf(msg, sizeof msg,
                 "LCG clamp: v=%d -> expected=%d, got=%d", v, expected, got);
        CHECK(got == expected, msg);
    }
}

/* ===========================================================================
 * PROPERTY 3 -- PROGRESS BAR FILL MATH
 * ===========================================================================*/
static void test_progress_bar_math(void)
{
    ControlRecord pb;
    rgn_rect_t r;
    /* A 204 px wide bar: inner_w = 204 - 2*2 (etch + frame) = 200
     * (spec/progress_platinum.h FLAIR_PROGRESS_INSET). */
    r.top = 100; r.left = 50; r.bottom = 114; r.right = 254;
    control_init(&pb, progressBar, r, 0, 0, 100, 1, "");

    int inner_w = (int)r.right - (int)r.left - 4; /* = 200 */
    char msg[160];

    CHECK(inner_w == 200, "test fixture: inner_w must be 200");

    /* 0%: filled_px == 0. */
    SetControlValue(&pb, 0);
    snprintf(msg, sizeof msg, "progress 0%% -> filled_px=0, got %d",
             (int)ctrl_progress_fill_px(&pb));
    CHECK(ctrl_progress_fill_px(&pb) == 0, msg);

    /* 100%: filled_px == inner_w. */
    SetControlValue(&pb, 100);
    snprintf(msg, sizeof msg, "progress 100%% -> filled_px=%d, got %d",
             inner_w, (int)ctrl_progress_fill_px(&pb));
    CHECK((int)ctrl_progress_fill_px(&pb) == inner_w, msg);

    /* 50%: filled_px == inner_w/2 = 100. */
    SetControlValue(&pb, 50);
    snprintf(msg, sizeof msg, "progress 50%% -> filled_px=100, got %d",
             (int)ctrl_progress_fill_px(&pb));
    CHECK((int)ctrl_progress_fill_px(&pb) == inner_w / 2, msg);

    /* 25%: 200*25/100 = 50. */
    SetControlValue(&pb, 25);
    snprintf(msg, sizeof msg, "progress 25%% -> filled_px=50, got %d",
             (int)ctrl_progress_fill_px(&pb));
    CHECK((int)ctrl_progress_fill_px(&pb) == 50, msg);

    /* 75%: 200*75/100 = 150. */
    SetControlValue(&pb, 75);
    snprintf(msg, sizeof msg, "progress 75%% -> filled_px=150, got %d",
             (int)ctrl_progress_fill_px(&pb));
    CHECK((int)ctrl_progress_fill_px(&pb) == 150, msg);

    /* Degenerate: max==0 -> 0 (no divide-by-zero). */
    ControlRecord pb2;
    r.top = 100; r.left = 50; r.bottom = 114; r.right = 254;
    control_init(&pb2, progressBar, r, 0, 0, 0, 1, "");
    CHECK(ctrl_progress_fill_px(&pb2) == 0,
          "progress bar max==0 -> fill==0 (no divide by zero)");

    /* LCG fractional values (0..100) -> filled_px == inner_w * v / max */
    for (int t = 0; t < 20; t++) {
        int v = (int)(lcg() % 101);
        SetControlValue(&pb, (int16_t)v);
        int got      = (int)ctrl_progress_fill_px(&pb);
        int expected = inner_w * v / 100;
        snprintf(msg, sizeof msg,
                 "LCG progress v=%d -> expected=%d, got=%d", v, expected, got);
        CHECK(got == expected, msg);
    }
}

/* ===========================================================================
 * PROPERTY 4 -- BUTTON HIT-TEST + TRACK + CENTERED TITLE
 * ===========================================================================*/
static void test_button_hittest_and_track(void)
{
    ControlRecord btn;
    rgn_rect_t r;
    r.top = 200; r.left = 300; r.bottom = 220; r.right = 400;
    control_init(&btn, pushButton, r, 0, 0, 1, 1, "OK");

    char msg[160];

    /* Point inside -> inButton. */
    flair_point_t in_pt;
    in_pt.v = 210; in_pt.h = 350;
    CHECK(TestControl(&btn, in_pt) == inButton,
          "point inside push button -> inButton");

    /* Point outside -> 0. */
    flair_point_t out_pt;
    out_pt.v = 190; out_pt.h = 350;
    CHECK(TestControl(&btn, out_pt) == 0,
          "point outside push button -> 0");

    /* Point at exact top edge (inside, half-open rect). */
    flair_point_t top_pt;
    top_pt.v = 200; top_pt.h = 350;
    CHECK(TestControl(&btn, top_pt) == inButton,
          "point at top edge (in half-open rect) -> inButton");

    /* Point at bottom edge (outside half-open rect). */
    flair_point_t bot_pt;
    bot_pt.v = 220; bot_pt.h = 350;
    CHECK(TestControl(&btn, bot_pt) == 0,
          "point at bottom edge (outside half-open rect) -> 0");

    /* TrackControl: sequence entirely inside -> inButton. */
    {
        flair_point_t pts[3];
        pts[0].v = 210; pts[0].h = 350;
        pts[1].v = 211; pts[1].h = 351;
        pts[2].v = 210; pts[2].h = 352;
        int16_t final_code = TrackControl(&btn, pts, 3);
        snprintf(msg, sizeof msg,
                 "TrackControl all-inside -> inButton (%d), got %d",
                 inButton, (int)final_code);
        CHECK(final_code == inButton, msg);
        /* contrlHilite restored to 0 after tracking. */
        CHECK(btn.contrlHilite == 0,
              "contrlHilite must be 0 after TrackControl completes");
    }

    /* TrackControl: sequence ends outside -> 0. */
    {
        flair_point_t pts[3];
        pts[0].v = 210; pts[0].h = 350;
        pts[1].v = 215; pts[1].h = 360;
        pts[2].v = 190; pts[2].h = 350;  /* outside */
        int16_t final_code = TrackControl(&btn, pts, 3);
        CHECK(final_code == 0,
              "TrackControl ending outside -> 0");
        CHECK(btn.contrlHilite == 0,
              "contrlHilite must be 0 after TrackControl completes (outside end)");
    }

    /* Centered title x: (rect_w - text_measure(FONT_CHICAGO, "OK")) / 2. */
    {
        int rect_w = (int)r.right - (int)r.left;
        int lw     = text_measure(FONT_CHICAGO, "OK");
        int expected_x = (rect_w - lw) / 2;
        int got_x      = text_center_in(rect_w, "OK", FONT_CHICAGO);
        snprintf(msg, sizeof msg,
                 "text_center_in(%d, 'OK', CHICAGO): expected x=%d, got %d",
                 rect_w, expected_x, got_x);
        CHECK(got_x == expected_x, msg);
        CHECK(got_x >= 0, "centered x must be >= 0");
        CHECK(got_x + lw <= rect_w,
              "centered title must fit within button width");
    }
}

/* ===========================================================================
 * PROPERTY 5 -- DRAW: render controls into a host offscreen and assert pixels
 * ===========================================================================*/
static void draw_all_controls(GrafPort *port)
{
    /* Push button: [300,50) to [400,70) in port coords. */
    {
        ControlRecord btn;
        rgn_rect_t r;
        r.top = 50; r.left = 300; r.bottom = 70; r.right = 400;
        control_init(&btn, pushButton, r, 0, 0, 1, 1, "OK");
        DrawControl(port, &btn);
    }

    /* Checked checkbox: exact 12x12 sampled art, no label. */
    {
        ControlRecord check;
        rgn_rect_t r;
        r.top = 50; r.left = 450; r.bottom = 62; r.right = 462;
        control_init(&check, checkBox, r, 1, 0, 1, 1, "");
        DrawControl(port, &check);
    }

    /* Vertical scrollbar: [50,100) to [66,300) -- 16px wide, 200px tall.
     * Value=50 (midpoint). */
    {
        ControlRecord sb;
        rgn_rect_t r;
        r.top = 100; r.left = 50; r.bottom = 300; r.right = 66;
        control_init(&sb, scrollBar, r, 50, 0, 100, 1, "");
        DrawControl(port, &sb);
    }

    /* Selected radio button with a label, embedded in a dialog: [450,100)
     * to [550,116). Its 12x12 box sits at y 102..113. */
    {
        ControlRecord radio;
        rgn_rect_t r;
        r.top = 100; r.left = 450; r.bottom = 116; r.right = 550;
        control_init(&radio, radioButton, r, 1, 0, 1, 1, "Radio");
        DrawControl(port, &radio);
    }
}

static void test_draw_controls(void)
{
    render_ctx_t ctx;
    int rc = render_one(&ctx, 8u);
    CHECK(rc == 0, "render_ctx_init(8bpp) for draw test must succeed");
    if (rc != 0) {
        return;
    }

    render_run(&ctx, draw_all_controls);

    char msg[200];

    /* --- BUTTON ASSERTIONS ---
     * Button rect: [300,50) to [400,70).
     * Ref: controls.md Sec 5.1, sampled Cancel/OK controls. */
    {
        /* Top frame pixel (non-corner, center of top edge). */
        snprintf(msg, sizeof msg,
                 "button top frame center (x=350, y=50) must be CTRL_BLACK (0)");
        CHECK(pidx(&ctx, 350u, 50u) == 0u, msg);

        /* Left frame pixel (non-corner, mid-height). */
        snprintf(msg, sizeof msg,
                 "button left frame mid (x=300, y=60) must be CTRL_BLACK (0)");
        CHECK(pidx(&ctx, 300u, 60u) == 0u, msg);

        /* Right frame pixel (non-corner). */
        snprintf(msg, sizeof msg,
                 "button right frame mid (x=399, y=60) must be CTRL_BLACK (0)");
        CHECK(pidx(&ctx, 399u, 60u) == 0u, msg);

        /* Bottom frame pixel (non-corner). */
        snprintf(msg, sizeof msg,
                 "button bottom frame center (x=350, y=69) must be CTRL_BLACK (0)");
        CHECK(pidx(&ctx, 350u, 69u) == 0u, msg);

        /* M012 remeasurement: capture (363,158)/(364,158) are E7 face. */
        CHECK(pidx(&ctx, 300u, 50u) == FG_CTRL_FACE_IDX &&
              pidx(&ctx, 301u, 50u) == FG_CTRL_FACE_IDX &&
              pidx(&ctx, 302u, 50u) == FG_CTRL_DARK_RING_IDX,
              "BUTTON-CORNERS: button TL must be sampled E7/E7/3F");
        CHECK(pidx(&ctx, 302u, 51u) == FG_CTRL_CORNER_SMOOTH_IDX,
              "button rounded corner must carry sampled CD smoothing pixel");
        CHECK(pidx(&ctx, 320u, 51u) == FG_CTRL_FACE_IDX,
              "button inset top row must be sampled E7 face");
        CHECK(pidx(&ctx, 320u, 52u) == FG_CTRL_HIGHLIGHT_IDX &&
              pidx(&ctx, 302u, 60u) == FG_CTRL_HIGHLIGHT_IDX,
              "button must carry one sampled white highlight row/column");
        CHECK(pidx(&ctx, 320u, 60u) == FG_CTRL_FACE_IDX,
              "button interior face must be sampled E7");
        CHECK(pidx(&ctx, 397u, 60u) == FG_CTRL_SHADOW_IDX &&
              pidx(&ctx, 398u, 60u) == FG_CTRL_DARK_SHADOW_IDX &&
              pidx(&ctx, 320u, 67u) == FG_CTRL_SHADOW_IDX &&
              pidx(&ctx, 320u, 68u) == FG_CTRL_DARK_SHADOW_IDX,
              "button bottom/right shadow must be sampled C0 then 96");

        /* Pixel just outside button (above) should be desktop. */
        snprintf(msg, sizeof msg,
                 "pixel above button (x=350, y=49) must be desktop index (%u)",
                 (unsigned)RENDER_DESKTOP_INDEX);
        CHECK(pidx(&ctx, 350u, 49u) == (uint32_t)RENDER_DESKTOP_INDEX, msg);
    }


    /* --- CHECKED CHECKBOX ASSERTIONS ---
     * Exact transcription of s8_controls_dialog.png x=228..239,y=109..120;
     * controls.md Sec 2. This proves both the raised tile and all X/shade
     * legs, not merely a color count. */
    {
        const char *profile = FG_CHECKED_BOX_PROFILE;
        int exact = 1;
        for (int y = 0; y < FG_CHECKED_BOX_SIZE; y++) {
            for (int x = 0; x < FG_CHECKED_BOX_SIZE; x++) {
                uint32_t want = checked_profile_idx(
                    profile[y * FG_CHECKED_BOX_SIZE + x]);
                exact = exact &&
                    pidx(&ctx, (uint32_t)(450 + x), (uint32_t)(50 + y)) == want;
            }
        }
        CHECK(exact,
              "checked checkbox must match exact sampled 12x12 raised tile + shaded X");
        CHECK(pidx(&ctx, 454u, 53u) == FG_CTRL_FRAME_IDX &&
              pidx(&ctx, 457u, 55u) == FG_CTRL_DARK_SHADOW_IDX &&
              pidx(&ctx, 458u, 55u) == FG_CTRL_SHADOW_IDX,
              "checked checkbox must retain black X plus 96/C0 lower-right shade legs");
    }

    /* --- RADIO AMBIENT FACE (initech-qpslo; legacy test-flair-cpanels-radio-
     * mutant) ---
     * Mac OS 8.1 has no radio capture (controls.md Sec 8 records the gap), so
     * the radio's SHAPE is not graded here. What is graded is the colour it
     * paints around that shape: a radio lives in a dialog, so the four
     * clipped corners of its box and the background of its label run are
     * the dialog face sampled from s8_controls_dialog.png (controls.md Sec 1,
     * FG_CTRL_FACE_IDX), never the desktop the window sits on. */
    {
        int corners = pidx(&ctx, 450u, 102u) == FG_CTRL_FACE_IDX &&
                      pidx(&ctx, 461u, 102u) == FG_CTRL_FACE_IDX &&
                      pidx(&ctx, 450u, 113u) == FG_CTRL_FACE_IDX &&
                      pidx(&ctx, 461u, 113u) == FG_CTRL_FACE_IDX;
        CHECK(corners,
              "RADIO-FACE: the radio box's four clipped corners must be the "
              "sampled E7 dialog face (idx231)");
        CHECK(pidx(&ctx, 451u, 102u) == FG_CTRL_FRAME_IDX &&
              pidx(&ctx, 455u, 105u) == FG_CTRL_FRAME_IDX,
              "RADIO-FACE scene: frame and selected dot are drawn black");
        /* The label pens at box right + 4 = 466; its run is opaque. Every
         * pixel of its first column is ink (black) or face, none desktop. */
        int label = 1, face = 0;
        for (uint32_t y = 100u; y < 116u; y++) {
            uint32_t i = pidx(&ctx, 466u, y);
            label &= i == FG_CTRL_FACE_IDX || i == FG_CTRL_FRAME_IDX;
            face += i == FG_CTRL_FACE_IDX;
        }
        CHECK(label && face > 0,
              "RADIO-FACE: the label run's background is the sampled E7 dialog "
              "face, never the desktop");
    }

    /* --- SCROLLBAR ASSERTIONS ---
     * Scrollbar rect: top=100, left=50, bottom=300, right=66 (16px wide).
     * Arrow button height: SB_ARROW=16.
     * Track: y in [116, 284).
     * Value=50, range=[0,100], track_h=168, thumb_h=15.
     * thumb_y = track_top + 50*(168-15)/100 = 116 + 76 = 192.
     *
     * Left gutter divider (CTRL_BLACK=0) at x=50, y in [100,300). */
    {
        /* Left divider column. */
        snprintf(msg, sizeof msg,
                 "scrollbar left divider (x=50, y=150) must be CTRL_BLACK (0)");
        CHECK(pidx(&ctx, 50u, 150u) == 0u, msg);

        /* Five-value well above thumb: center ten columns are sampled C0. */
        /* track_top=116, thumb_y=192. Pick y=154 (in track, above thumb). */
        snprintf(msg, sizeof msg,
                 "scrollbar well above thumb (x=60, y=154) must be sampled idx192");
        CHECK(pidx(&ctx, 60u, 154u) == FG_SB_ENABLED_WELL_IDX, msg);

        /* The midpoint lies on a companion highlight (Mac crop row +7). */
        int thumb_mid_y = 192 + SB_THUMB_MIN / 2;
        snprintf(msg, sizeof msg,
                 "scrollbar thumb companion (x=60, y=%d) must be white",
                 thumb_mid_y);
        CHECK(pidx(&ctx, 60u, (uint32_t)thumb_mid_y) ==
                  FG_SB_THUMB_HIGHLIGHT_IDX, msg);

        /* Track below thumb: y=220 is in the C0 center of the well. */
        snprintf(msg, sizeof msg,
                 "scrollbar well below thumb (x=60, y=220) must be sampled idx192");
        CHECK(pidx(&ctx, 60u, 220u) == FG_SB_ENABLED_WELL_IDX, msg);

        /* Raised tile face away from the centered triangle. */
        snprintf(msg, sizeof msg,
                 "scrollbar up-arrow tile face (x=62, y=103) must be idx231");
        CHECK(pidx(&ctx, 62u, 103u) == FG_SB_ENABLED_TILE_FACE_IDX, msg);

        /* Down-arrow tile face. */
        snprintf(msg, sizeof msg,
                 "scrollbar down-arrow tile face (x=62, y=287) must be idx231");
        CHECK(pidx(&ctx, 62u, 287u) == FG_SB_ENABLED_TILE_FACE_IDX, msg);

        /* The 15px thumb is bounded by separate black separator lines. */
        snprintf(msg, sizeof msg,
                 "scrollbar thumb leading separator (x=51, y=191) must be black");
        CHECK(pidx(&ctx, 51u, 191u) == FG_SB_ENABLED_FRAME_IDX, msg);
        CHECK(pidx(&ctx, 51u, 207u) == FG_SB_ENABLED_FRAME_IDX,
              "scrollbar thumb trailing separator must follow exactly 15 thumb rows");

        /* Pixel to the left of the scrollbar should be desktop background. */
        snprintf(msg, sizeof msg,
                 "pixel left of scrollbar (x=49, y=200) must be desktop (%u)",
                 (unsigned)RENDER_DESKTOP_INDEX);
        CHECK(pidx(&ctx, 49u, 200u) == (uint32_t)RENDER_DESKTOP_INDEX, msg);
    }

    render_ctx_free(&ctx);
}

/* ===========================================================================
 * PROPERTY 5b -- PLATINUM PROGRESS BAR vs THE MINTED CAPTURES
 *
 * The expected pixels are READ FROM THE PNGs (harness/render/progress_golden.h
 * -- never spec/progress_platinum.h, the artifact's own transcription; independent checks):
 *   (a) at the golden's own width (188 x 14 etched), the three captured
 *       states (fill edge E = 193 / 274 / 375) reproduce pixel-for-pixel after
 *       the ratified lavender->teal mapping, at 8bpp AND 32bpp;
 *   (b) at the FILE COPY dialog's width every fill count f = 0..W matches the
 *       golden's column classes (8bpp, the emulator's depth).
 * progress flat patch (the retired authored bar) must go RED here.
 * ===========================================================================*/
static pg_golden_t g_pg;
static int g_pg_w, g_pg_f;
static void draw_one_progress(GrafPort *port)
{
    ControlRecord pb;
    rgn_rect_t r;
    r.left = 100; r.top = 200; r.right = (int16_t)(100 + g_pg_w); r.bottom = 200 + PG_H;
    control_init(&pb, progressBar, r, (int16_t)g_pg_f, 0, (int16_t)(g_pg_w - 4), 1, "");
    DrawControl(port, &pb);
}
static int progress_diff(int depth, int w, int f, const char *what)
{
    render_ctx_t ctx;
    int bad = 0, first = -1, fx = 0, fy = 0;
    uint32_t want0 = 0, got0 = 0;
    if (render_one(&ctx, (uint32_t)depth) != 0) {
        CHECK(0, "render_ctx_init for the progress golden");
        return 1;
    }
    g_pg_w = w; g_pg_f = f;
    render_run(&ctx, draw_one_progress);
    for (int dy = 0; dy < PG_H; dy++)
        for (int dx = 0; dx < w; dx++) {
            uint32_t want = pg_expected(&g_pg, w, f, dx, dy, depth);
            if (want == PG_NONE) continue;
            uint32_t got = render_pixel_rgb(&ctx, (uint32_t)(100 + dx), (uint32_t)(200 + dy));
            if (got != want) {
                if (first < 0) { first = 1; fx = dx; fy = dy; want0 = want; got0 = got; }
                bad++;
            }
        }
    render_ctx_free(&ctx);
    if (bad) {
        char msg[220];
        snprintf(msg, sizeof msg,
                 "PROGRESS_GOLDEN %s depth=%d w=%d f=%d: %d pixels differ "
                 "(first at +%d,+%d want #%06X got #%06X)",
                 what, depth, w, f, bad, fx, fy, (unsigned)want0, (unsigned)got0);
        CHECK(0, msg);
    }
    return bad;
}
static void test_progress_platinum_golden(void)
{
    if (!pg_golden_load(&g_pg)) {
        CHECK(0, "PROGRESS_GOLDEN: the minted s8_progress_determinate captures load");
        pg_golden_free(&g_pg);
        return;
    }
    /* (a) the three captured states at the golden's own geometry. */
    static const int edges[3] = { 193, 274, 375 };
    for (int i = 0; i < 3; i++) {
        int f = edges[i] - PG_L + 1;
        for (int d = 0; d < 2; d++) {
            int depth = d ? 32 : 8;
            render_ctx_t ctx;
            int bad = 0;
            if (render_one(&ctx, (uint32_t)depth) != 0) { CHECK(0, "render"); continue; }
            g_pg_w = PG_W; g_pg_f = f;
            render_run(&ctx, draw_one_progress);
            for (int dy = 0; dy < PG_H; dy++)
                for (int dx = 0; dx < PG_W; dx++) {
                    if ((dx == PG_W - 1 && dy == 0) || (dx == 0 && dy == PG_H - 1)) continue;
                    const unsigned char *src = i == 0 ? g_pg.start : i == 1 ? g_pg.partial : g_pg.full;
                    uint32_t want = pg_map(pg_rgb(src, PG_X0 + dx, PG_Y0 + dy), depth);
                    bad += render_pixel_rgb(&ctx, (uint32_t)(100 + dx), (uint32_t)(200 + dy)) != want;
                }
            render_ctx_free(&ctx);
            char msg[160];
            snprintf(msg, sizeof msg, "PROGRESS_GOLDEN capture E=%d depth=%d reproduced (%d pixels differ)",
                     edges[i], depth, bad);
            CHECK(bad == 0, msg);
        }
    }
    /* (b) the FILE COPY width (FileCopyDialog: 332 px etched), every f. */
    {
        int w = 332, worst = 0;
        for (int f = 0; f <= w - 4 && worst < 3; f++)
            if (progress_diff(8, w, f, "sweep")) worst++;
    }
    pg_golden_free(&g_pg);
}

/* ===========================================================================
 * PROPERTY 6 -- SCROLLBAR DRAW: verify the scrollbar left-divider column and
 * thumb placement directly from a 8bpp render, independent of the draw code.
 * (Structural pixel proof that draw and math agree.)
 * ===========================================================================*/
static void draw_sb_only(GrafPort *port)
{
    ControlRecord sb;
    rgn_rect_t r;
    r.top = 50; r.left = 100; r.bottom = 250; r.right = 116;
    control_init(&sb, scrollBar, r, 0, 0, 100, 1, "");
    DrawControl(port, &sb);
}

static void test_scrollbar_draw_vs_math(void)
{
    render_ctx_t ctx;
    int rc = render_one(&ctx, 8u);
    CHECK(rc == 0, "render_ctx_init(8bpp) for scrollbar draw/math agree test");
    if (rc != 0) {
        return;
    }

    render_run(&ctx, draw_sb_only);

    /* Scrollbar: top=50, left=100, bottom=250, right=116 (16px wide).
     * Value=0: thumb should be at track_top = 50 + 16 = 66.
     * Verify: pixel at x=108, y=66 (thumb face, authored teal).
     *         pixel at x=100, y=150 (left divider, CTRL_BLACK=0). */
    char msg[200];

    snprintf(msg, sizeof msg,
             "scrollbar left divider (x=100, y=150) must be CTRL_BLACK (0)");
    CHECK(pidx(&ctx, 100u, 150u) == 0u, msg);

    /* At value=0, thumb_y=66. Thumb interior at x=108, y=66+7=73. */
    snprintf(msg, sizeof msg,
             "scrollbar thumb companion at value=0 (x=108, y=73) must be white");
    CHECK(pidx(&ctx, 108u, 73u) == FG_SB_THUMB_HIGHLIGHT_IDX, msg);

    /* Track above thumb at value=0: there is NO track above (thumb is at top).
     * y=81 is the trailing separator; y=82 resumes the recessed well. */
    CHECK(pidx(&ctx, 108u, 81u) == FG_SB_ENABLED_FRAME_IDX,
          "value=0 thumb trailing separator follows exactly 15 rows");
    snprintf(msg, sizeof msg,
             "scrollbar well below thumb at value=0 (x=108, y=82) must be idx150 near inset");
    CHECK(pidx(&ctx, 108u, 82u) == FG_SB_ENABLED_WELL_SHADOW0_IDX, msg);

    render_ctx_free(&ctx);
}

/* Platinum thumb uses white/teal/dark: literal crop equality at both depths
 * and in both drawers is additionally graded by test-scrollbar-look. */
static void test_scrollbar_thumb_anatomy(void)
{
    render_ctx_t ctx;
    int rc = render_one(&ctx, 32u);
    CHECK(rc == 0, "render_ctx_init(32bpp) for Platinum thumb anatomy");
    if (rc != 0) {
        return;
    }
    render_run(&ctx, draw_all_controls);

    const uint32_t teal_light = 0x8DDCDCu;
    const uint32_t highlight = 0xFFFFFFu;
    const uint32_t teal_shadow = 0x4E9BA3u;
    const uint32_t trough = 0xF3F3F3u;
    const int ty = 192;

    CHECK(render_pixel_rgb(&ctx, 51u, (uint32_t)ty) == trough &&
          render_pixel_rgb(&ctx, 52u, (uint32_t)ty) == highlight &&
          render_pixel_rgb(&ctx, 51u, (uint32_t)(ty + 1)) == highlight &&
          render_pixel_rgb(&ctx, 64u, (uint32_t)(ty + 1)) == teal_shadow &&
          render_pixel_rgb(&ctx, 51u, (uint32_t)(ty + 14)) == teal_light &&
          render_pixel_rgb(&ctx, 52u, (uint32_t)(ty + 14)) == teal_shadow,
          "Platinum thumb must carry F3 cap plus teal highlight/face/shadow anatomy");

    CHECK(count_rgb(&ctx, 55, ty + 3, 62, ty + 11, teal_shadow) == 28,
          "Platinum thumb must carry four seven-pixel dark grip lines");
    CHECK(render_pixel_rgb(&ctx, 54u, (uint32_t)(ty + 3)) == trough &&
          render_pixel_rgb(&ctx, 55u, (uint32_t)(ty + 3)) == highlight &&
          render_pixel_rgb(&ctx, 54u, (uint32_t)(ty + 5)) == trough &&
          render_pixel_rgb(&ctx, 55u, (uint32_t)(ty + 5)) == highlight &&
          render_pixel_rgb(&ctx, 54u, (uint32_t)(ty + 7)) == trough &&
          render_pixel_rgb(&ctx, 55u, (uint32_t)(ty + 7)) == highlight &&
          render_pixel_rgb(&ctx, 54u, (uint32_t)(ty + 9)) == trough &&
          render_pixel_rgb(&ctx, 55u, (uint32_t)(ty + 9)) == highlight,
          "Platinum thumb must carry four F3-capped companion highlight lines");
    CHECK(render_pixel_rgb(&ctx, 51u, (uint32_t)(ty - 1)) == 0u &&
          render_pixel_rgb(&ctx, 51u, (uint32_t)(ty + FG_SB_THUMB_MIN)) == 0u,
          "15px Platinum thumb must have black bounds outside its anatomy");

    render_ctx_free(&ctx);
}

static void draw_disabled_sb(GrafPort *port)
{
    ControlRecord sb;
    rgn_rect_t r;
    r.top = 50; r.left = 100; r.bottom = 250; r.right = 116;
    control_init(&sb, scrollBar, r, 50, 0, 100, 1, "");
    sb.contrlHilite = 255;
    DrawControl(port, &sb);
}

static void test_scrollbar_disabled_face(void)
{
    render_ctx_t ctx;
    int rc = render_one(&ctx, 8u);
    CHECK(rc == 0, "render_ctx_init(8bpp) for disabled scrollbar face");
    if (rc != 0) {
        return;
    }
    render_run(&ctx, draw_disabled_sb);

    CHECK(pidx(&ctx, 100u, 150u) == FG_SB_ENABLED_FRAME_IDX &&
          pidx(&ctx, 115u, 150u) == FG_SB_ENABLED_FRAME_IDX,
          "disabled active scrollbar keeps black bounding lines");
    CHECK(pidx(&ctx, 108u, 150u) == FG_SB_DISABLED_TROUGH_IDX,
          "disabled scrollbar interior must be flat sampled F3 trough");
    CHECK(pidx(&ctx, 108u, 65u) == FG_SB_DISABLED_SEPARATOR_IDX &&
          pidx(&ctx, 108u, 234u) == FG_SB_DISABLED_SEPARATOR_IDX,
          "disabled arrow-box separators must be sampled idx119 gray");
    CHECK(pidx(&ctx, 107u, 56u) == FG_SB_DISABLED_ARROW_IDX,
          "disabled arrow glyph must be sampled idx165 with the 8x4 shape");
    CHECK(count_rgb(&ctx, 101, 66, 115, 234, 0x8DDCDCu) == 0,
          "disabled scrollbar must have no accent thumb");

    render_ctx_free(&ctx);
}

/* ===========================================================================
 * PROPERTY 7 -- THUMB DRAG: TrackControl updates value proportionally.
 * ===========================================================================*/
static void test_thumb_drag(void)
{
    ControlRecord sb;
    rgn_rect_t r;
    r.top = 50; r.left = 100; r.bottom = 250; r.right = 116;
    control_init(&sb, scrollBar, r, 0, 0, 100, 1, "");

    /* value=0: thumb at track_top=66. Drag the thumb 50% of moveable range
     * downward. moveable = (250-16) - (50+16) - 16 = 234 - 66 - 16 = 152.
     * 50% of moveable = 76 px down. New thumb_y = 66+76=142.
     * Expected new value = ctrl_value_from_thumb_y(ctrl, 142). */
    int track_top = (int)r.top + SB_ARROW;      /* 66 */
    int track_bot = (int)r.bottom - SB_ARROW;   /* 234 */
    int track_h   = track_bot - track_top;       /* 168 */
    int thumb_h   = SB_THUMB_MIN;               /* 16 */
    int moveable  = track_h - thumb_h;           /* 152 */

    /* Initial thumb center. */
    int16_t start_y = ctrl_thumb_y(&sb); /* = track_top = 66 (at value=0) */
    CHECK((int)start_y == track_top, "at value=0 thumb starts at track_top=66");

    /* Simulate dragging from thumb center to 50% down. */
    int drag_delta = moveable / 2;   /* 76 */
    flair_point_t pts[2];
    pts[0].v = start_y + thumb_h / 2; pts[0].h = 108; /* click in thumb center */
    pts[1].v = pts[0].v + (int16_t)drag_delta; pts[1].h = 108; /* drag down */

    int16_t final_code = TrackControl(&sb, pts, 2);

    char msg[200];
    snprintf(msg, sizeof msg,
             "TrackControl thumb drag final_code: expected inThumb (%d) or 0, got %d",
             inThumb, (int)final_code);
    /* After drag to midpoint, the final point should still be in the thumb
     * or in a track region (both are valid depending on new thumb position). */
    CHECK(final_code == inThumb || final_code == inPageDown || final_code == 0, msg);

    /* After the drag, value should be approximately 50. */
    int new_val = (int)GetControlValue(&sb);
    snprintf(msg, sizeof msg,
             "after thumb drag 50%% down, value should be ~50 (got %d)", new_val);
    /* Allow +-5 tolerance for integer rounding in the track. */
    int d = new_val - 50;
    if (d < 0) {
        d = -d;
    }
    CHECK(d <= 5, msg);

    /* contrlHilite must be 0 after TrackControl. */
    CHECK(sb.contrlHilite == 0, "contrlHilite must be 0 after TrackControl");

    (void)moveable;
}

/* ===========================================================================
 * main -- run all properties; report.
 * ===========================================================================*/
/* Ref: s8_alert_modal.png Cancel [363,422)x[158,178), controls.md Sec 5.1.
 * M011 rows x=365..418: y160 has 54 white; y175 has 53 C0 and one E7.
 * M012 patches: x363..366/418..421, y158..161/174..177, 64 pixels.
 * Expectations are decoded from the historical PNG on EVERY run.
 */
static void draw_capture_button(GrafPort *port)
{
    ControlRecord btn;
    rgn_rect_t rect = {158, 363, 178, 422};
    control_init(&btn, pushButton, rect, 0, 0, 1, 1, "Cancel");
    DrawControl(port, &btn);
}

static void test_capture_button(void)
{
    unsigned char *gold = alert_capture_load();
    CHECK(gold != NULL, "BUTTON-CAPTURE: independent PNG must decode");
    if (!gold) return;
    for (unsigned bpp = 8; bpp <= 32; bpp += 24) {
        render_ctx_t ctx;
        int rc = render_one(&ctx, bpp);
        CHECK(rc == 0, "BUTTON-CAPTURE: render context must initialize");
        if (rc) continue;
        render_run(&ctx, draw_capture_button);
        int row_bad = 0, corner_bad = 0, white = 0, shadow = 0, face = 0;
        for (int x = 365; x <= 418; x++) {
            uint32_t hi = render_pixel_rgb(&ctx, (unsigned)x, 160);
            uint32_t lo = render_pixel_rgb(&ctx, (unsigned)x, 175);
            row_bad += hi != alert_capture_rgb(gold, x, 160);
            row_bad += lo != alert_capture_rgb(gold, x, 175);
            white += hi == 0xFFFFFFu;
            shadow += lo == 0xC0C0C0u;
            face += lo == 0xE7E7E7u;
        }
        for (int y = 158; y <= 177; y++) {
            if (y >= 162 && y < 174) continue;
            for (int x = 363; x <= 421; x++) {
                if (x >= 367 && x < 418) continue;
                corner_bad += render_pixel_rgb(&ctx, (unsigned)x, (unsigned)y) !=
                              alert_capture_rgb(gold, x, y);
            }
        }
        printf("BUTTON-CAPTURE depth=%u: rows bad=%d white=%d shadow=%d face=%d; corners=%d/64 matched\n",
               bpp, row_bad, white, shadow, face, 64 - corner_bad);
        CHECK(row_bad == 0 && white == 54 && shadow == 53 && face == 1,
              "BUTTON-LABEL-BEVEL: full labeled highlight/shadow rows equal capture");
        CHECK(corner_bad == 0, "BUTTON-CORNERS: four patches equal runtime capture (64/64)");
        render_ctx_free(&ctx);
    }
    free(gold);
}

/* RING-CORNERS (initech-qpslo; legacy test-flair-cpanels-date-mutant). The
 * default OK of s8_alert_modal.png: ring bounds x432..496, y155..180
 * (controls.md Sec 5.2), so the button is [435,494) x [158,178), the sampled
 * 59x20 class. The button is painted first and the ring last, as
 * DrawDialog does (dialog.c: the corner moat overlaps the button box). Graded: the four 5x5 corner crops of the ring bounds --
 * the rounded black ring, its smoothing pixels, the moat and the button
 * corner they meet -- exact against the PNG decoded on every run. The
 * straight legs are graded by test_dialog's DEFAULT ring leg. */
static void draw_capture_default_ok(GrafPort *port)
{
    ControlRecord btn;
    rgn_rect_t rect = {158, 435, 178, 494};
    control_init(&btn, pushButton, rect, 0, 0, 1, 1, "OK");
    DrawControl(port, &btn);
    DrawControlDefaultRing(port, &btn);
}

static void test_capture_ring_corners(void)
{
    static const int cx[2] = { 432, 492 }, cy[2] = { 155, 176 };
    unsigned char *gold = alert_capture_load();
    CHECK(gold != NULL, "RING-CORNERS: independent PNG must decode");
    if (!gold) return;
    for (unsigned bpp = 8; bpp <= 32; bpp += 24) {
        render_ctx_t ctx;
        int bad = 0;
        if (render_one(&ctx, bpp) != 0) {
            CHECK(0, "RING-CORNERS: render context must initialize");
            continue;
        }
        render_run(&ctx, draw_capture_default_ok);
        for (int k = 0; k < 4; k++)
            for (int y = 0; y < 5; y++)
                for (int x = 0; x < 5; x++) {
                    int gx = cx[k & 1] + x, gy = cy[k >> 1] + y;
                    uint32_t got = render_pixel_rgb(&ctx, (unsigned)gx, (unsigned)gy);
                    uint32_t want = alert_capture_rgb(gold, gx, gy);
                    if (got != want && bad < 6)
                        printf("RING-CORNERS depth=%u (%d,%d): capture %06X ours %06X\n",
                               bpp, gx, gy, (unsigned)want, (unsigned)got);
                    bad += got != want;
                }
        printf("RING-CORNERS depth=%u: %d/100 matched\n", bpp, 100 - bad);
        CHECK(bad == 0, "RING-CORNERS: the default ring's four 5x5 rounded corners "
                        "equal s8_alert_modal.png (100/100)");
        render_ctx_free(&ctx);
    }
    free(gold);
}

/*: the PRESSED default OK, host leg. The expected pixels are the
 * mint-010 pair (s8_alert_ok_pressed.png + _tl.png, composed pointer-free by
 * harness/render/alert_capture.h) decoded on EVERY run -- never a palette or
 * this file's own table. Graded: OK x435..493 y158..177 minus the 12
 * pixels outside the rounded frame (moat/face behind it), exact, except the
 * label zone where only the two pressed inks are allowed (Chicago is not the
 * native Charcoal strike). */
static void draw_pressed_ok(GrafPort *port)
{
    ControlRecord btn;
    rgn_rect_t rect = {158, 435, 178, 494};
    control_init(&btn, pushButton, rect, 0, 0, 1, 1, "OK");
    btn.contrlHilite = inButton;
    DrawControl(port, &btn);
}

static int pressed_outside_frame(int x, int y)
{
    int dx = x == 435 ? 0 : x == 436 ? 1 : x == 493 ? 0 : x == 492 ? 1 : 9;
    int dy = y == 158 ? 0 : y == 159 ? 1 : y == 177 ? 0 : y == 176 ? 1 : 9;
    return dx + dy <= 1;
}

static void test_capture_pressed(void)
{
    unsigned char *a = alert_capture_load_path(
        "../system7-decomp/goldens/captures/s8_alert_ok_pressed.png");
    unsigned char *b = alert_capture_load_path(
        "../system7-decomp/goldens/captures/s8_alert_ok_pressed_tl.png");
    unsigned char *gold = malloc((size_t)640 * 480 * 3);
    CHECK(a && b && gold, "PRESSED-CAPTURE: the mint-010 pair must decode");
    if (!a || !b || !gold) { free(a); free(b); free(gold); return; }
    CHECK(pressed_capture_compose(a, b, gold) == 0,
          "PRESSED-PAIR: the two captures agree outside both pointer boxes");
    for (unsigned bpp = 8; bpp <= 32; bpp += 24) {
        render_ctx_t ctx;
        int rc = render_one(&ctx, bpp);
        CHECK(rc == 0, "PRESSED-CAPTURE: render context must initialize");
        if (rc) continue;
        render_run(&ctx, draw_pressed_ok);
        int bad = 0, zone = 0, ink = 0, n = 0;
        for (int y = 158; y <= 177; y++)
            for (int x = 435; x <= 493; x++) {
                if (pressed_outside_frame(x, y)) continue;
                uint32_t got = render_pixel_rgb(&ctx, (unsigned)x, (unsigned)y);
                n++;
                if (x >= PRESSED_LBL_X0 && x <= PRESSED_LBL_X1 &&
                    y >= PRESSED_LBL_Y0 && y <= PRESSED_LBL_Y1) {
                    ink += got == 0xFFFFFFu;
                    zone += got != 0x878787u && got != 0xFFFFFFu;
                } else {
                    bad += got != alert_capture_rgb(gold, x, y);
                }
            }
        printf("PRESSED-CAPTURE depth=%u: %d/%d bevel/frame pixels matched; label zone off-ink=%d white=%d\n",
               bpp, n - bad, n, zone, ink);
        CHECK(bad == 0 && zone == 0 && ink > 0,
              "PRESSED-CAPTURE: held OK equals the native mint-010 pressed button");
        render_ctx_free(&ctx);
    }
    free(a); free(b); free(gold);
}

#include "expect_abort.h"
static void test_hardening(void)
{
    ControlRecord c;
    rgn_rect_t rect = { 10, 10, 30, 26 };
    flair_point_t pt = { 18, 18 };
    control_init(&c, pushButton, rect, 0, 0, 100, 1, "OK");
    for (int type = pushButton; type <= progressBar; type++) {
        c.contrlType = (flair_ctrl_type_t)type;
        c.contrlHilite = 255;
        CHECK(TestControl(&c, pt) == 0, "ct5n disabled control never hits");
        CHECK(TrackControl(&c, &pt, 1) == 0 && c.contrlHilite == 255,
              "ct5n disabled tracking preserves hilite");
    }
    c.contrlHilite = 0;
    c.contrlType = scrollBar;
    for (int h = 1; h < 47; h++) {
        c.contrlRect.bottom = (int16_t)(10 + h);
        pt.v = 10;
        CHECK(TestControl(&c, pt) == 0,
              "44la/mktj invisible short scrollbar cannot hit");
    }
    EXPECT_ABORT(SetControlValue(NULL, 1), "gxo2 SetControlValue NULL panics");
    EXPECT_ABORT((void)GetControlValue(NULL), "gxo2 GetControlValue NULL panics");
    EXPECT_ABORT((void)TestControl(NULL, pt), "gxo2 TestControl NULL panics");
    EXPECT_ABORT(DrawControl(NULL, &c), "gxo2 DrawControl NULL port panics");
    EXPECT_ABORT(control_init(NULL, pushButton, rect, 0, 0, 1, 1, ""),
                 "gxo2 control_init NULL panics");
    EXPECT_ABORT((void)TrackControl(NULL, &pt, 1), "gxo2 TrackControl NULL panics");
}

/* Mac OS 8.1 Appearance (checkbox at 228,109) and Memory (RAM Disk
 * On at 167,145), captured while holding the mouse over the label. */
static void test_pressed_choices(void)
{
    render_ctx_t ctx;
    int rc = render_one(&ctx, 32u);
    CHECK(rc == 0, "render pressed choices");
    if (rc != 0) return;
    rgn_rect_t bounds = {.left = 20, .top = 30, .right = 100, .bottom = 42};
    ControlRecord ctrl;
    control_init(&ctrl, checkBox, bounds, 0, 0, 1, 1, "");
    ctrl.contrlHilite = inCheckBox;
    DrawControl(&ctx.port, &ctrl);
    CHECK(render_pixel_rgb(&ctx, 21, 31) == 0x777777u &&
          render_pixel_rgb(&ctx, 23, 33) == 0x969696u &&
          render_pixel_rgb(&ctx, 30, 33) == 0xB3B3B3u,
          "held checkbox shows the Appearance sunken bevel and face");
    SetControlValue(&ctrl, 1);
    DrawControl(&ctx.port, &ctrl);
    CHECK(render_pixel_rgb(&ctx, 23, 32) == 0 &&
          render_pixel_rgb(&ctx, 21, 31) == 0x777777u,
          "held checked box keeps its mark over the sunken tile");

    control_init(&ctrl, radioButton, bounds, 0, 0, 1, 1, "");
    ctrl.contrlHilite = inCheckBox;
    DrawControl(&ctx.port, &ctrl);
    CHECK(render_pixel_rgb(&ctx, 23, 35) == 0x878787u &&
          render_pixel_rgb(&ctx, 21, 36) == 0x666666u &&
          render_pixel_rgb(&ctx, 25, 35) == 0x969696u,
          "held radio shows the Memory sunken face and rim");
    SetControlValue(&ctrl, 1);
    DrawControl(&ctx.port, &ctrl);
    CHECK(render_pixel_rgb(&ctx, 25, 35) == 0 &&
          render_pixel_rgb(&ctx, 21, 36) == 0x666666u,
          "held selected radio keeps its dot over the sunken circle");
    render_ctx_free(&ctx);
}

/* Mac OS 8.1 StandardPutFile Eject at (399,99), inactive Appearance
 * checkbox (228,109), and inactive General Controls radio (429,85). */
static void test_disabled_controls(void)
{
    render_ctx_t ctx;
    int rc = render_one(&ctx, 32u);
    CHECK(rc == 0, "render disabled controls");
    if (rc != 0) return;
    ControlRecord ctrl;
    rgn_rect_t bounds = {.left = 20, .top = 30, .right = 100, .bottom = 50};
    control_init(&ctrl, pushButton, bounds, 0, 0, 1, 1, "Eject");
    ctrl.contrlHilite = 255;
    DrawControl(&ctx.port, &ctrl);
    CHECK(render_pixel_rgb(&ctx, 60, 30) == 0xA5A5A5u &&
          render_pixel_rgb(&ctx, 35, 32) == 0xE7E7E7u,
          "disabled push button has the flat grey Eject outline");
    unsigned label = 0, black = 0;
    for (int y = 33; y < 47; y++) {
        for (int x = 42; x < 78; x++) {
            uint32_t rgb = render_pixel_rgb(&ctx, (uint32_t)x, (uint32_t)y);
            label += rgb == 0xA5A5A5u;
            black += rgb == 0;
        }
    }
    CHECK(label > 0 && black == 0, "disabled push button label is grey");

    bounds.bottom = 42;
    control_init(&ctrl, checkBox, bounds, 1, 0, 1, 1, "");
    ctrl.contrlHilite = 255;
    DrawControl(&ctx.port, &ctrl);
    CHECK(render_pixel_rgb(&ctx, 20, 35) == 0xA5A5A5u &&
          render_pixel_rgb(&ctx, 25, 36) == 0xA5A5A5u &&
          render_pixel_rgb(&ctx, 21, 31) == 0xE7E7E7u,
          "disabled checkbox keeps a grey mark in a flat tile");
    SetControlValue(&ctrl, 0);
    DrawControl(&ctx.port, &ctrl);
    CHECK(render_pixel_rgb(&ctx, 25, 36) == 0xE7E7E7u,
          "disabled unchecked box has no mark");

    control_init(&ctrl, radioButton, bounds, 1, 0, 1, 1, "");
    ctrl.contrlHilite = 255;
    DrawControl(&ctx.port, &ctrl);
    CHECK(render_pixel_rgb(&ctx, 25, 30) == 0xA5A5A5u &&
          render_pixel_rgb(&ctx, 25, 36) == 0xA5A5A5u &&
          render_pixel_rgb(&ctx, 21, 34) == 0xE7E7E7u,
          "disabled radio keeps a grey dot in a flat circle");
    SetControlValue(&ctrl, 0);
    DrawControl(&ctx.port, &ctrl);
    CHECK(render_pixel_rgb(&ctx, 25, 36) == 0xE7E7E7u,
          "disabled unselected radio has no dot");
    render_ctx_free(&ctx);
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "--hardening-captures") == 0) {
        /* No fabricated pixels. controls.md Sec 5/8 explicitly records these
         * as missing. This leg remains RED until independent captures exist. */
        fprintf(stderr, "FAIL: missing Mac OS 8.1 disabled progress capture\n");
        fprintf(stderr, "FAIL whs3: missing Mac OS 8.1 pressed push-button corners and radio label capture\n");
        return 1;
    }
    (void)argc; (void)argv;

    printf("test-control: FLAIR Control Manager oracle\n");
    test_hardening();

    test_scrollbar_math();
    test_value_clamping();
    test_progress_bar_math();
    test_button_hittest_and_track();
    test_draw_controls();
    test_progress_platinum_golden();
    test_capture_button();
    test_capture_pressed();
    test_pressed_choices();
    test_disabled_controls();
    test_capture_ring_corners();
    test_scrollbar_draw_vs_math();
    test_scrollbar_thumb_anatomy();
    test_scrollbar_disabled_face();
    test_thumb_drag();

    return TEST_SUMMARY("test-control");
}
