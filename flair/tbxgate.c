/*
 * os/flair/tbxgate.c -- the Initech Toolbox Gate (INT 81h) + the one-slot
 * disk-tenant host (THE ARTIFACT;, GUI-remediation R3.7).
 *
 * See tbxgate.h for the contract and the serial vocabulary. Implemented from
 * Toolbox gate records in tbxgate.h (disk tenant lifecycle..4) and
 * Part C (deltas 1-7) -- NOT from the struck D1.3/D1.4 prose:
 *   - event delivery is PUSH-CALLBACK through a KERNEL-OWNED vtable
 *     (disk_tenant_procs: open=NULL, event=disk_tenant_event, idle=NULL,
 *     close=disk_tenant_close); returning from the tenant's eventProc IS the
 *     cooperative yield (tenant lifecycle). No park/resume, no stack swap, no
 *     KEEP_RESIDENT trap, no shipping watchdog (BC-4);
 *   - the FlairTenantRec is LINK-SYNTHESIZED data the kernel only validates;
 *   - registration is windowless (FlairProcess_admit); the first NEWWINDOW asks
 *     for affirmation, which the pump performs through FlairProcess_activate
 *     once the tenant has RETURNED (tenant code is never re-entered from inside
 *     its own trap);
 *   - teardown happens between pump iterations (tbx_reap), never mid-handler;
 *     the code block is carved FIRST and freed LAST (code->handle->records->
 *     data, strict reverse on the way out -- disk tenant lifecycle / Part C item 6);
 *   - a fault inside the tenant image is triaged to FlairProcess_kill; every
 *     other fault still halts fail-loud (Part C item 7).
 *
 * SETMBAR (; spec/toolbox_gate.h Sec 9; D2.1 row 12): the
 * tenant's MenuBar graph lives in its relocated image; v_setmbar validates the
 * WHOLE graph against [imageBase, imageBase+imageLen) and installs the pointer
 * as FlairApp.menubar. Band 2 itself is never drawn here: the pump's ONE swap
 * path (kmain flair_live_finish_tenant_switch -> flair_live_tenant_bar) shows
 * it at affirmation, and teardown's head change restores the survivor's bar.
 *
 * Mutation knobs (mutation checks; each defined ONLY by its mutant image, NEVER in a
 * real build):
 *   no slot guard patch  the one-slot check always says "free" (DOUBLE_LAUNCH)
 *   exit leak patch      the code block is never freed on exit (EXIT_LEAK)
 *   mbar not swapped patch  SETMBAR validates + returns 0 but never installs
 *                          the bar (MBAR_NOT_SWAPPED: band 2 keeps the fallback)
 *   mbar no bounds patch SETMBAR's image-range checks compiled out
 *                          (MBAR_NO_BOUNDS: an out-of-image bar is accepted)
 *   menu not delivered patch  a menu choice in the tenant's own bar is
 *                          never pushed (the pre- behaviour: a
 *                          FLAIR-MENU serial line and nothing else)
 *   drawmbar noop patch  DRAWMENUBAR reports success but never asks for the
 *                          band-2 redraw (band 2 keeps the old bar)
 *   draw not presented patch  tbx_take_drew never reports a draw (the
 *                          pre- pump: a tenant's keyDown /
 *                          mouseDown drawing is not presented)
 *   ax full eax patch    the AX demux keys on all of EAX (test-flair-
 *                          routing leg X2: EAX=0xBEEF0001 is not REGISTER)
 *   arg offset patch     the cdecl args are read one dword low (leg X3)
 *   (+ the two tbxmenu.h knobs, menu key plain patch / _ANY_BAR, which a
 *    -D on this TU reaches through the header)
 *
 * THE ALERT AND THE ASKING CLOSE BOX (; spec Sec 11): ALERT
 * validates and COPIES the question into the slot and returns; the pump runs
 * the shell-owned modal alert once the tenant has returned (tbx_take_alert)
 * and pushes the answer (tbx_alert_answer). A window made with goAway ==
 * TBX_GOAWAY_ASK reports its close box as TBX_EVT_GOAWAY (tbx_close_ask).
 *
 * MENU CHOICES (; spec/toolbox_gate.h Sec 6a): the SHELL
 * runs MenuSelect / MenuKey over the tenant's own bar and tbx_menu_choice
 * PUSHES the result word as a TBX_EVT_MENU event through the same kernel-owned
 * vtable every other event uses. DRAWMENUBAR only raises a flag; the pump
 * redraws band 2 when the tenant has returned (tbx_take_mbar_redraw).
 *
 * Freestanding: no libc. ASCII-clean. Deterministic:
 * every serial number is a pure function of the boot's allocation order.
 */
#include <stdint.h>

#include "tbxgate.h"
#include "process.h"
#include "window.h"
#include "heap.h"
#include "blitter.h"
#include "flair_look.h"
#include "region_algebra.h"
#include "window_record.h"
#include "event_model.h"
#include "chrome_metrics.h"
#include "event.h"           /* FLAIR_SCREEN_W / FLAIR_SCREEN_H               */
#include "tbx.h"
#include "text.h"            /* chicago_advance / chicago_cell_bits (Chicago 12;
                              * the tables are text.o's ONE copy)           */
#include "flair_platform.h" /* host services; no kernel implementation headers */
#include "menu.h"            /* MenuBar/MenuInfo/MenuItem + the Sec 5 layout   */
#include "tbxmenu.h"         /* the menu route + the flat FlairEvent copy      */
#include "tbxfile.h"         /* DOS adapter; spec Sec 10,      */
#include "scrap.h"           /* the shell's desk scrap; spec Sec 12 */
#include "dialog.h"
#include "cp_dialog_items.h"
#include "cpanels_record.h"
#include "winscroll.h"       /* the standard bars; spec Sec 15     */

#include "tbx_layout.h" /* SDK wire pins and manager layout comparisons */

/* NEWWINDOW WDEF byte 4: the Mac's noGrowDocProc, a document window with no
 * grow box and (in FLAIR, which owns the bars) no scroll bars; frame-owner
 * request W1. The SDK is asked to publish it as TBX_WDEF_NOGROW with this
 * value (phase3/word-owner.md requests); until then a tenant passes
 * 4 << TBX_WDEF_SHIFT. */


/* Tenant transfer and non-returning crash unwind are platform services. */

/* ===========================================================================
 * 1. STATE -- ONE slot (D1-3 / disk tenant lifecycle V1 scope).
 * ===========================================================================*/

/* A region plus its caller-supplied backing, carved from the tenant's RECORDS
 * arena (AC-2: everything the shell reads at teardown lives there). The visible
 * region of a window among several can be ragged, so the scratch pair is sized
 * above the three per-window regions. */
enum { TBX_ROWS = 32, TBX_POOL = 128, TBX_SROWS = 64, TBX_SPOOL = 256 };
typedef struct tbx_rgn {
    region_t  r;
    rgn_row_t rows[TBX_ROWS];
    int16_t   pool[TBX_POOL];
} tbx_rgn_t;
typedef struct tbx_srgn {
    region_t  r;
    rgn_row_t rows[TBX_SROWS];
    int16_t   pool[TBX_SPOOL];
} tbx_srgn_t;

typedef struct tbx_slot {
    uint8_t      *block;        /* the carved code block (NULL == slot free)  */
    flair_platform_plan plan;         /* psp / load base / module / entry           */
    flair_platform_files         files;       /* KERNEL-owned JFT; never the image PSP       */
    FlairApp     *app;          /* non-NULL once REGISTERed                   */
    uint32_t      evbuf;        /* validated flat FlairEvent address          */
    uint32_t      eventproc;    /* validated flat eventProc address           */
    WindowRecord *win;          /* selected by the current drawing token     */
    WindowRecord *wins[TBX_TENANT_WINDOWS]; /* creation-order opaque tokens */
    uint8_t       nwins, ask_close[TBX_TENANT_WINDOWS];
    tbx_srgn_t   *sa, *sb;      /* draw-clip scratch                          */
    uint8_t       in_call;      /* tenant code is executing                   */
    uint8_t       in_update;    /* an updateEvt is being delivered            */
    uint8_t       affirm;       /* first NEWWINDOW asked for affirmation      */
    uint8_t       exit_req;     /* TBX_EXIT seen                              */
    uint8_t       crashed;      /* fault triaged inside the image             */
    uint8_t       torn_down;    /* terminate/kill already ran (close hook)    */
    uint8_t       mbar_redraw;  /* DRAWMENUBAR asked for a band-2 redraw      */
    uint8_t       quit_requested, quit_pending;
    uint32_t      paint_fills, paint_blanks; /* completed drawing in callback */
    uint8_t       drew;         /* a draw verb reached the offscreen (8zii)   */
    uint8_t       alert;        /* an ALERT waits for the pump (fvnj)         */
    uint8_t       alert_lines, alert_btns;
    char          alert_text[TBX_ALERT_LINES][TBX_ALERT_LINE_MAX];
    char          alert_btn[3][TBX_ALERT_LABEL_MAX];
    uint8_t       in_mousedown; /* a mouseDown is being delivered (Sec 14)    */
    flair_point_t down_where;   /* that mouseDown's point (Sec 14)            */
    uint8_t       track;        /* TRACKMOUSE asked; the pump tracks (Sec 14) */
    uint8_t       sf;           /* 0 none, 1 GetFile, 2 PutFile asked (Sec 13) */
    uint32_t      sf_reply;     /* validated reply buffer (Sec 13)             */
    char          sf_prompt[TBX_SF_PROMPT_MAX];
    char          sf_name[TBX_SF_NAME_MAX];
    WindowScroll *scroll;       /* the window's bars, records arena (Sec 15)   */
    uint8_t       bar_dirty;    /* SETSCROLL changed the bar: chrome repaint   */
    uint8_t       fcopy;        /* a FILECOPY waits for the pump (bf2)        */
    char          fc_caption[TBX_ALERT_LINE_MAX];
    char          fc_src[TBX_FILE_PATH_MAX];
    char          fc_dst[TBX_FILE_PATH_MAX];
    int32_t       exit_rc;
    char          file[16];     /* the 8.3 file name (markers)                */
    uint16_t      directory;    /* executable's parent on the system volume */
} tbx_slot_t;

static tbx_host_t g_host;
static tbx_slot_t g_slot;

/* The registered app name. OUTSIDE the slot on purpose: FlairApp.name points
 * here, and FlairProcess_close_window hands that pointer back to the pump to
 * print AFTER teardown ("the stable app-name pointer", process.h) -- so it
 * must survive the slot clear. Overwritten only by the next REGISTER. */
static char       g_app_name[FLAIR_TENANT_NAME_MAX];

/* ===========================================================================
 * 2. SMALL FREESTANDING HELPERS (serial formatting; no libc)
 * ===========================================================================*/
static void tputs(const char *s)
{
    if (g_host.puts != 0 && s != 0) g_host.puts(s);
}

static void tputu(uint32_t v)
{
    char b[11];
    int i = 10;
    b[i] = '\0';
    do { b[--i] = (char)('0' + (v % 10u)); v /= 10u; } while (v != 0u && i > 0);
    tputs(&b[i]);
}

static void tputi(int32_t v)
{
    if (v < 0) { tputs("-"); tputu((uint32_t)(-(v + 1)) + 1u); }
    else tputu((uint32_t)v);
}

static void tputx(uint32_t v, int digits)
{
    static const char H[] = "0123456789abcdef";
    char b[9];
    int n = (digits > 8) ? 8 : digits;
    for (int i = 0; i < n; i++)
        b[i] = H[(v >> ((n - 1 - i) * 4)) & 0xFu];
    b[n] = '\0';
    tputs(b);
}

static void tbx_zero(void *p, uint32_t n)
{
    uint8_t *b = (uint8_t *)p;
    for (uint32_t i = 0; i < n; i++) b[i] = 0u;
}

/* Fail loud: marker + HALTED, then a deterministic halt. */
__attribute__((noreturn)) static void tbx_panic(const char *why)
{
    tputs("PANIC tbx: ");
    tputs(why);
    tputs("\nHALTED\n");
    flair_platform_panic(why);
}

/* ===========================================================================
 * 3. IMAGE-RANGE VALIDATION (the FlairTenantRec rules, spec Sec 5)
 * ===========================================================================*/
static int in_image(uint32_t addr, uint32_t len)
{
    uint32_t lo = g_slot.plan.load_base;
    uint32_t hi = lo + g_slot.plan.module_len;
    if (g_slot.block == 0) return 0;
    if (addr < lo || addr > hi) return 0;
    if (len > hi - addr) return 0;
    return 1;
}

/* A NUL-terminated string wholly inside the image, at most `max` bytes incl.
 * the NUL. Returns its length, or -1. */
static int32_t image_str(uint32_t addr, uint32_t max)
{
    for (uint32_t i = 0; i < max; i++) {
        if (!in_image(addr + i, 1u)) return -1;
        if (*(const volatile uint8_t *)(uintptr_t)(addr + i) == 0u)
            return (int32_t)i;
    }
    return -1;
}

static uint32_t rd32(uint32_t addr)
{
    return *(const volatile uint32_t *)(uintptr_t)addr;
}

static uint32_t rd16(uint32_t addr)
{
    return *(const volatile uint16_t *)(uintptr_t)addr;
}

/* ===========================================================================
 * 4. THE SLOT GUARD + THE CARVE CALLBACK
 * ===========================================================================*/
static int slot_occupied(void)
{
    return g_slot.block != 0;
}

static void *carve_code(uint32_t len, void *user)
{
    (void)user;
    return flair_alloc(g_host.master, FLAIR_CLASS_GENERAL, len);
}

/* ===========================================================================
 * 5. THE KERNEL-OWNED VTABLE (disk tenant lifecycle)
 * ===========================================================================*/
static void disk_tenant_event(FlairApp *self, const EventRecord *ev);
static void disk_tenant_close(FlairApp *self);

static const FlairAppProcs disk_tenant_procs = {
    (int (*)(FlairApp *, const FlairLaunchParams *))0,   /* open: entry ran   */
    disk_tenant_event,                                   /* event (REQUIRED)  */
    (void (*)(FlairApp *))0,                             /* idle              */
    disk_tenant_close                                    /* close             */
};

/* Run tenant code at `fn`. A crash unwinds here (flair_platform_tenant_call returns 1)
 * with the fault already recorded by tbx_fault_triage. */
static void run_tenant(uint32_t fn)
{
    int crashed;
    if (g_slot.in_call) tbx_panic("tenant code re-entered from inside a trap");
    g_slot.in_call = 1u;
    g_slot.paint_fills = 0u;
    g_slot.paint_blanks = 0u;
    crashed = flair_platform_tenant_call(fn, g_slot.plan.psp_addr);
    g_slot.in_call = 0u;
    g_slot.in_update = 0u;
    if (crashed) g_slot.crashed = 1u;
    if (g_slot.paint_fills || g_slot.paint_blanks) {
        tputs("TENANT-GATE paint fills=");
        tputu(g_slot.paint_fills);
        tputs(" blanks=");
        tputu(g_slot.paint_blanks);
        tputs("\n");
    }
}

/* Push-callback delivery: copy the cooked EventRecord into the tenant's flat
 * FlairEvent (widening each field to int32) and call its eventProc. Returning
 * IS the yield. A dying/crashed tenant receives nothing more. */
static void disk_tenant_event(FlairApp *self, const EventRecord *ev)
{
    volatile int32_t *eb;

    if (self == (FlairApp *)0 || self != g_slot.app)
        tbx_panic("event for an app that is not the resident disk tenant");
    if (ev == (const EventRecord *)0) return;
    if (g_slot.exit_req || g_slot.crashed || g_slot.torn_down) return;

    tputs("TENANT-EVT what=");
    tputu((uint32_t)ev->what);
    tputs("\n");

    eb = (volatile int32_t *)(uintptr_t)g_slot.evbuf;
    tbx_evbuf_fill(eb, ev);

    g_slot.in_update = (ev->what == (uint16_t)updateEvt) ? 1u : 0u;
    g_slot.in_mousedown = (ev->what == (uint16_t)mouseDown) ? 1u : 0u;
    if (g_slot.in_mousedown) g_slot.down_where = ev->where;
    run_tenant(g_slot.eventproc);
    g_slot.in_mousedown = 0u;
}

/* The close hook FlairProcess_terminate calls (step 1). V1 tenants register no
 * close callback, so NO tenant code runs here; it only records that the AC-2
 * trio teardown is under way so tbx_reap frees the code block after it. */
static void disk_tenant_close(FlairApp *self)
{
    if (self == g_slot.app) g_slot.torn_down = 1u;
}

/* ===========================================================================
 * 6. DRAWING (clipped: visible INTERSECT content [INTERSECT update])
 * ===========================================================================*/
static void srgn_attach(tbx_srgn_t *s)
{
    s->r.rows = s->rows; s->r.cap_rows = TBX_SROWS;
    s->r.x_pool = s->pool; s->r.x_pool_cap = TBX_SPOOL;
    region_set_empty(&s->r);
}

static void rgn_attach(tbx_rgn_t *s)
{
    s->r.rows = s->rows; s->r.cap_rows = TBX_ROWS;
    s->r.x_pool = s->pool; s->r.x_pool_cap = TBX_POOL;
    region_set_empty(&s->r);
}

/* Build the draw clip for the window into g_slot.sa->r (returned). */
static const region_t *draw_clip(void)
{
    WindowRecord *w = g_slot.win;
    ComputeVisible(g_host.wm, w, &g_slot.sa->r);
    region_op(&g_slot.sb->r, &g_slot.sa->r, w->contRgn, RGN_OP_INTERSECT);
    if (g_slot.in_update) {
        region_op(&g_slot.sa->r, &g_slot.sb->r, w->updateRgn, RGN_OP_INTERSECT);
        return &g_slot.sa->r;
    }
    return &g_slot.sb->r;
}

static uint32_t color_px(uint32_t tok)
{
    int part;
    switch (tok) {
    case TBX_COLOR_BLACK: part = (int)FLAIR_PART_FRAME;        break;
    case TBX_COLOR_GRAY:  part = (int)FLAIR_PART_BTNFACE;      break;
    case TBX_COLOR_NAVY:  part = (int)FLAIR_PART_CAPTION_NAVY; break;
    case TBX_COLOR_SLICE: part = (int)FLAIR_PART_SLICE;        break;
    case TBX_COLOR_SLICE_SIDE: part = (int)FLAIR_PART_SLICE_SIDE; break;
    default:              part = (int)FLAIR_PART_CONTENT;      break;
    }
    return flair_look_pixel_depth(g_host.surface->bpp, part);
}

/* spec/toolbox_gate.h Sec 7: the run is the proportional Chicago 12 string
 * (the sum of the NFNT 5478 advances, ) in the tenant's
 * txFace, its bg box exactly the styled width and one
 * CHICAGO_CELL_H line tall -- the Font Manager's ONE clipped run. */
static void draw_text(int32_t gx, int32_t gy, const char *s, unsigned font,
                      unsigned size, unsigned face, uint32_t fg, uint32_t bg,
                      const region_t *clip)
{
    text_clip_t k = { clip, 0, 0, 0, 0, 0 };
    /* spec Sec 7 FONT + SIZE: the
     * txFont of fg bits 16..23 and the txSize of bits 24..31, through the ONE
     * mapping (text.c text_font_from_txfont_size). */
    (void)text_draw_run(g_host.surface, (int)gx, (int)gy, s,
                        text_font_from_txfont_size((int)font, (int)size), face,
                        fg, bg, &k);
}

/* ===========================================================================
 * 7. THE VERBS
 * ===========================================================================*/
static int32_t v_register(uint32_t rec)
{
    uint32_t namep, evb, proc;
    int32_t nlen;

    if (g_slot.exit_req || g_slot.crashed) return TBX_ERR_NOTREG;
    if (g_slot.app != (FlairApp *)0) {
        tputs("TENANT-SLOT-BUSY name=");
        tputs(g_slot.file);
        tputs("\n");
        return TBX_ERR_BUSY;
    }
    if (!in_image(rec, WIRE_SIZE(tbx_rec_t, FLAIR_TENANT_REC_BYTES))) {
        tputs("TENANT-REGISTER-BAD why=rec-outside-image\n");
        return TBX_ERR_BADREC;
    }
    namep = rd32(rec + WIRE_OFF(tbx_rec_t, name, FLAIR_TENANT_REC_NAME_OFF));
    evb   = rd32(rec + WIRE_OFF(tbx_rec_t, evbuf, FLAIR_TENANT_REC_EVB_OFF));
    proc  = rd32(rec + WIRE_OFF(tbx_rec_t, proc, FLAIR_TENANT_REC_PROC_OFF));
    if (rd32(rec + WIRE_OFF(tbx_rec_t, tag, FLAIR_TENANT_REC_TAG_OFF)) != FLAIR_TENANT_REC_TAG) {
        tputs("TENANT-REGISTER-BAD why=tag\n");
        return TBX_ERR_BADREC;
    }
    if (rd32(rec + WIRE_OFF(tbx_rec_t, image_base, FLAIR_TENANT_REC_BASE_OFF)) != g_slot.plan.load_base ||
        rd32(rec + WIRE_OFF(tbx_rec_t, image_len, FLAIR_TENANT_REC_LEN_OFF)) != g_slot.plan.module_len) {
        tputs("TENANT-REGISTER-BAD why=image-mismatch\n");
        return TBX_ERR_BADREC;
    }
    nlen = image_str(namep, FLAIR_TENANT_NAME_MAX);
    if (nlen <= 0 || !in_image(evb, sizeof(tbx_event_t)) || !in_image(proc, 1u)) {
        tputs("TENANT-REGISTER-BAD why=pointer-outside-image\n");
        return TBX_ERR_BADREC;
    }
    for (int32_t i = 0; i <= nlen; i++)
        g_app_name[i] = *(const volatile char *)(uintptr_t)(namep + (uint32_t)i);

    g_slot.app = FlairProcess_admit(g_host.list, g_host.master,
                                    &disk_tenant_procs, g_app_name,
                                    TBX_TENANT_RECORDS_BUDGET,
                                    TBX_TENANT_DATA_BUDGET);
    if (g_slot.app == (FlairApp *)0) {
        tputs("TENANT-REGISTER-FAIL nomem\n");
        return TBX_ERR_NOMEM;
    }
    g_slot.evbuf     = evb;
    g_slot.eventproc = proc;
    tputs("TENANT-REGISTER ok app=");
    tputs(g_app_name);
    tputs("\n");
    return TBX_OK;
}

static int32_t v_newwindow(const uint32_t *a)
{
    int32_t l = (int32_t)a[0], t = (int32_t)a[1], r = (int32_t)a[2],
            b = (int32_t)a[3];
    FlairApp *app = g_slot.app;
    WindowRecord *rec;
    tbx_rgn_t *rs, *rc, *ru;
    rgn_rect_t fr;

    if (app == (FlairApp *)0 || g_slot.exit_req) return TBX_ERR_NOTREG;
    if (g_slot.nwins == TBX_TENANT_WINDOWS) return TBX_ERR_BUSY;
    uint32_t goaway = a[4] & 0xFFu, wdef = a[4] & ~0xFFu;
    /* Sec 5 screen domain: bound every endpoint before subtraction. */
    if (l < 0 || l > FLAIR_SCREEN_W || r < 0 || r > FLAIR_SCREEN_W ||
        t < FLAIR_CHROME_MENUBAR_H || t > FLAIR_SCREEN_H ||
        b < FLAIR_CHROME_MENUBAR_H || b > FLAIR_SCREEN_H ||
        r - l < 96 || b - t < 64 ||
        goaway > TBX_GOAWAY_ASK ||                /* Sec 11: 0, 1 or 2 */
        (wdef != 0u && wdef != TBX_WDEF_RDOC && wdef != TBX_WDEF_NOGROW))
        return TBX_ERR_BADARG;

    rec = (WindowRecord *)flair_alloc(&app->records_arena, FLAIR_CLASS_HANDLE,
                                      (uint32_t)sizeof *rec);
    rs = (tbx_rgn_t *)flair_alloc(&app->records_arena, FLAIR_CLASS_REGION,
                                  (uint32_t)sizeof *rs);
    rc = (tbx_rgn_t *)flair_alloc(&app->records_arena, FLAIR_CLASS_REGION,
                                  (uint32_t)sizeof *rc);
    ru = (tbx_rgn_t *)flair_alloc(&app->records_arena, FLAIR_CLASS_REGION,
                                  (uint32_t)sizeof *ru);
    if (g_slot.sa == 0) g_slot.sa = (tbx_srgn_t *)flair_alloc(&app->records_arena,
                                          FLAIR_CLASS_REGION,
                                          (uint32_t)sizeof(tbx_srgn_t));
    if (g_slot.sb == 0) g_slot.sb = (tbx_srgn_t *)flair_alloc(&app->records_arena,
                                          FLAIR_CLASS_REGION,
                                          (uint32_t)sizeof(tbx_srgn_t));
    if (rec == 0 || rs == 0 || rc == 0 || ru == 0 || g_slot.sa == 0 ||
        g_slot.sb == 0)
        return TBX_ERR_NOMEM;   /* the arena dies with the app at teardown */

    tbx_zero(rec, (uint32_t)sizeof *rec);
    rgn_attach(rs); rgn_attach(rc); rgn_attach(ru);
    srgn_attach(g_slot.sa); srgn_attach(g_slot.sb);
    rec->strucRgn   = &rs->r;
    rec->contRgn    = &rc->r;
    rec->updateRgn  = &ru->r;
    rec->nextWindow = (WindowRecord *)0;

    fr.left = (int16_t)l; fr.top = (int16_t)t;
    fr.right = (int16_t)r; fr.bottom = (int16_t)b;
    if (wdef == TBX_WDEF_RDOC)
        NewWindow(g_host.wm, rec, fr, CalcRDocContentRect(fr),
                  (int16_t)documentKind, (int16_t)rDocProc,
                  (uint8_t)(goaway != 0u ? 1u : 0u));
    else if (wdef == TBX_WDEF_NOGROW)
        NewPlainDocumentWindow(g_host.wm, rec, fr, (int16_t)documentKind,
                               (uint8_t)(goaway != 0u ? 1u : 0u));
    else
        NewDocumentWindow(g_host.wm, rec, fr, (int16_t)documentKind,
                          (uint8_t)(goaway != 0u ? 1u : 0u));
    rec->refCon  = (int32_t)(uintptr_t)app;   /* the demux key, Sec 3.1 */
    app->windows = rec;
    g_slot.win   = rec;
    g_slot.wins[g_slot.nwins] = rec;
    g_slot.ask_close[g_slot.nwins++] = (uint8_t)(goaway == TBX_GOAWAY_ASK);  /* Sec 11 */
    g_slot.affirm = 1u;                       /* disk tenant lifecycle */
    return (int32_t)g_slot.nwins;
}

static int check_win(uint32_t tok)
{
    if (g_slot.app == 0 || g_slot.exit_req || tok < 1u || tok > g_slot.nwins)
        return 0;
    g_slot.win = g_slot.wins[tok - 1u];
    return 1;
}

/* R4.5 transport: temporary DialogRecord over the tenant's existing window.
 * Manager-owned drawing/hits only; validated flat items, no retained pointers.
 * Ref: spec/cp_dialog.h and DialogHandleEvent's global coordinate contract. */
static int32_t v_dialog(const uint32_t *a)
{
    if (!check_win(a[0]) || a[2] == 0 || a[2] > CP_MAX_ITEMS ||
        !in_image(a[1],a[2]*sizeof(cp_item_t)) || a[3]>a[2] || a[4]>a[2] ||
        (a[5] && !in_image(a[5],sizeof(tbx_event_t)))) return TBX_ERR_BADARG;
    const cp_item_t *flat=(const cp_item_t *)(uintptr_t)a[1];
    rgn_rect_t c=region_get_bbox(g_slot.win->contRgn);
    for(unsigned i=0;i<a[2];i++)
        if(flat[i].type>3 || flat[i].left<0 || flat[i].top<0 ||
           flat[i].right<=flat[i].left || flat[i].bottom<=flat[i].top ||
           flat[i].right>c.right-c.left || flat[i].bottom>c.bottom-c.top ||
           image_str((uint32_t)(uintptr_t)flat[i].text,64)<0) return TBX_ERR_BADARG;
    DialogRecord d={0}; DialogItem items[CP_MAX_ITEMS]; ControlRecord controls[CP_MAX_ITEMS];
    d.window=*g_slot.win;
    cp_dialog_items(&d,items,controls,flat,a[2],c.left,c.top);
    d.defaultItem=(uint16_t)a[3]; d.cancelItem=(uint16_t)a[4];
    if(a[5]) {
        const tbx_event_t *v=(const tbx_event_t *)(uintptr_t)a[5];EventRecord e={0};uint16_t hit=0;
        e.what=(uint16_t)v->what;e.message=(uint32_t)v->message;e.modifiers=(uint16_t)v->modifiers;
        e.when=(uint32_t)v->when;
        if(e.what!=mouseDown && e.what!=keyDown && e.what!=autoKey)return TBX_ERR_BADARG;
        e.where.h=(int16_t)v->whereh;e.where.v=(int16_t)v->wherev;
        /*: a control press now TRACKS (draws pressed, fires on the
         * mouseUp inside). This one-shot transport rebuilds the record per
         * call, so no later mouseUp can reach it: the tenant's click is a
         * press + release at one point, completed here through the same
         * tracking path (pressed, then idle, drawn in the window's port). */
        d.window.port.portBits.bm=*g_host.surface;
        d.window.port.visRgn=(region_t *)draw_clip();
        d.window.port.clipRgn=d.window.port.visRgn;
        d.window.port.portRect=WindowFrameRect(g_slot.win);
        d.window.windowDefProcVariant=movableDBoxProc;
        int r=DialogHandleEvent(&d,&e,0,&hit);
        if(!r && d.trackingItem && e.what==mouseDown) {
            e.what=mouseUp;
            r=DialogHandleEvent(&d,&e,0,&hit);
        }
        return r?(int32_t)hit:0;
    }
    d.window.port.portBits.bm=*g_host.surface;
    d.window.port.visRgn=(region_t *)draw_clip();
    d.window.port.clipRgn=d.window.port.visRgn;
    d.window.port.portRect=WindowFrameRect(g_slot.win);
    d.window.windowDefProcVariant=movableDBoxProc;
    DrawDialog(&d);g_slot.drew=1;
    tputs("CPANEL title=");tputs(flat[a[2]-1].text);tputs("\n");return 0;
}

/* CONTENTORIGIN: the content's top-left, GLOBAL --
 * the same origin FILLRECT/TEXTDRAW add to their content-local coordinates,
 * so (whereH - left, whereV - top) is the tenant's GlobalToLocal. */
static int32_t v_contentorigin(const uint32_t *a)
{
    rgn_rect_t c;
    if (!check_win(a[0])) return TBX_ERR_BADARG;
    c = region_get_bbox(g_slot.win->contRgn);
    return (int32_t)(((uint32_t)(uint16_t)c.top << 16) | (uint32_t)(uint16_t)c.left);
}

/* CONTENT_SIZE (; spec/toolbox_gate.h Sec 3 note): the
 * content's width and height -- the tenant's portRect after the shell grew
 * the window (MTE Listing 4-14 MyResizeWindow). (h << 16) | w; 0 collapsed. */
static int32_t v_content_size(const uint32_t *a)
{
    rgn_rect_t c;
    if (!check_win(a[0])) return TBX_ERR_BADARG;
    if (region_is_empty(g_slot.win->contRgn)) return 0;
    c = region_get_bbox(g_slot.win->contRgn);
    return (int32_t)(((uint32_t)(uint16_t)(c.bottom - c.top) << 16) |
                     (uint32_t)(uint16_t)(c.right - c.left));
}

static int32_t v_setwtitle(const uint32_t *a)
{
    if (!check_win(a[0])) return TBX_ERR_BADARG;
    if (image_str(a[1], 64u) < 0) return TBX_ERR_BADARG;
    SetWTitle(g_host.wm, g_slot.win, (const char *)(uintptr_t)a[1]);
    return TBX_OK;
}

static int32_t v_textdraw(const uint32_t *a)
{
    rgn_rect_t c;
    uint32_t face, font, size;
    if (!check_win(a[0])) return TBX_ERR_BADARG;
    if (image_str(a[3], 81u) < 0) return TBX_ERR_BADARG;
    /* fg = colour token | txFace << 8 (spec Sec 7, )
     *      | txFont << 16 (spec Sec 7 FONT, ) */
    face = (a[4] >> TBX_TEXT_FACE_SHIFT) & 0xFFu;
    font = (a[4] >> TBX_TEXT_FONT_SHIFT) & 0xFFu;
    size = a[4] >> TBX_TEXT_SIZE_SHIFT;
    /* | txSize << 24 (spec Sec 7 SIZE, ): 0, or 12 with
     * applFont (Geneva 12); any other pair is an unowned strike -> BADARG */
    if ((a[4] & 0xFFu) >= TBX_COLOR_COUNT ||
        font > TBX_TEXT_FONT_MAX || (size != 0u && (size != 12u || font != 1u)) ||
        (face & ~TBX_TEXT_FACE_OK) != 0u || a[5] >= TBX_COLOR_COUNT)
        return TBX_ERR_BADARG;
    if (g_host.surface == (const bitmap_t *)0) return TBX_OK;
    c = region_get_bbox(g_slot.win->contRgn);
    draw_text((int32_t)c.left + (int32_t)a[1], (int32_t)c.top + (int32_t)a[2],
              (const char *)(uintptr_t)a[3], (unsigned)font, (unsigned)size,
              (unsigned)face, color_px(a[4] & 0xFFu), color_px(a[5]), draw_clip());
    g_slot.drew = 1u;
    return TBX_OK;
}

/* DRAWCELLS (spec Sec 7a; ): the run in the fixed 8x16 cell
 * font -- every cell opaque: its box in bg, then the strike's set bits in fg
 * (MSB = leftmost, os/initechdos/console.h's glyph format), through the same clip
 * as TEXTDRAW. STYLE: fg bits 8..15 are a txFace, each
 * glyph row synthesized by THE Font Manager rule text_synth_row (text.h) about
 * TBX_CELL_BASELINE, the underline drawn by the text_draw_run rule (offset,
 * thickness, halo); the run keeps its 8-px cells and nothing leaves its box. */
static int32_t v_drawcells(const uint32_t *a)
{
    const bitmap_t *dst = g_host.surface;
    const region_t *clip;
    const char *s;
    rgn_rect_t c, box;
    int32_t gx, gy, len, bx1;
    uint32_t fg, bg, face;

    if (!check_win(a[0])) return TBX_ERR_BADARG;
    len = image_str(a[3], TBX_CELLS_MAX_RUN + 1u);
    if (len < 0) return TBX_ERR_BADARG;
    face = (a[4] >> TBX_TEXT_FACE_SHIFT) & 0xFFu;
    if ((a[4] & 0xFFu) >= TBX_COLOR_COUNT || (a[4] >> 16) != 0u ||
        (face & ~TBX_TEXT_FACE_OK) != 0u || a[5] >= TBX_COLOR_COUNT)
        return TBX_ERR_BADARG;
    if (dst == (const bitmap_t *)0) return TBX_OK;
    s  = (const char *)(uintptr_t)a[3];
    c  = region_get_bbox(g_slot.win->contRgn);
    gx = (int32_t)c.left + (int32_t)a[1];
    gy = (int32_t)c.top + (int32_t)a[2];
    fg = color_px(a[4] & 0xFFu);
    bg = color_px(a[5]);
    clip = draw_clip();
    bx1 = gx + len * (int32_t)TBX_CELL_W;
    box.left = (int16_t)gx; box.top = (int16_t)gy;
    box.right = (int16_t)bx1;
    box.bottom = (int16_t)(gy + (int32_t)TBX_CELL_H);
    blitter_fill_rect_clipped(dst, box, bg, clip);
    if (g_host.cellfont != (const uint8_t *)0) {
        /* ink on the underline row, one bit per run column from -1 (halo) */
        uint32_t ul[(TBX_CELLS_MAX_RUN * TBX_CELL_W + 2u + 31u) / 32u];
        const int32_t ur = (int32_t)TBX_CELL_BASELINE + TEXT_UL_OFFSET;
        for (uint32_t i = 0; i < sizeof ul / sizeof ul[0]; i++) ul[i] = 0u;
        for (int32_t k = 0; k < len; k++) {
            const uint8_t *gl = g_host.cellfont +
                                (uint32_t)(uint8_t)s[k] * TBX_CELL_H;
            for (int32_t r = 0; r < (int32_t)TBX_CELL_H; r++) {
                int32_t py = gy + r;
                uint32_t m = text_synth_row((uint32_t)gl[r] << (24 - TEXT_OVERHANG),
                                            face, (int)TBX_CELL_BASELINE - (int)r);
                if (m == 0u || py < 0 || py >= (int32_t)dst->height) continue;
                for (int32_t b = 31; b >= 0; b--) {
                    int32_t px = gx + k * (int32_t)TBX_CELL_W + (31 - b) - TEXT_OVERHANG;
                    if ((m & (1u << b)) == 0u) continue;
                    if (r == ur) {
                        int32_t q = px - gx + 1;
                        if (q >= 0 && q < (int32_t)(sizeof ul * 8u)) ul[q >> 5] |= 1u << (q & 31);
                    }
                    if (px < gx || px >= bx1) continue;          /* the box */
                    if (px < 0 || px >= (int32_t)dst->width) continue;
                    if (!region_contains_point(clip, (int16_t)px, (int16_t)py))
                        continue;
                    surface_put_pixel(dst, (uint32_t)py * dst->pitch +
                                           (uint32_t)px * dst->bytes_per_pixel, fg);
                }
            }
        }
        if ((face & TEXT_FACE_UNDERLINE) && gy + ur >= 0 && gy + ur < (int32_t)dst->height) {
            for (int32_t col = 0; col < len * (int32_t)TBX_CELL_W; col++) {
                int32_t px = gx + col, gap = 0;
                for (int32_t h = -TEXT_UL_SHADOW; h <= TEXT_UL_SHADOW; h++) {
                    int32_t q = col + h + 1;
                    if (q >= 0 && q < (int32_t)(sizeof ul * 8u) && (ul[q >> 5] & (1u << (q & 31)))) gap = 1;
                }
                if (gap || px < 0 || px >= (int32_t)dst->width) continue;
                if (!region_contains_point(clip, (int16_t)px, (int16_t)(gy + ur))) continue;
                surface_put_pixel(dst, (uint32_t)(gy + ur) * dst->pitch +
                                       (uint32_t)px * dst->bytes_per_pixel, fg);
            }
        }
    }
    g_slot.drew = 1u;
    return TBX_OK;
}

static int32_t v_fillrect(const uint32_t *a)
{
    rgn_rect_t c, r;
    if (!check_win(a[0])) return TBX_ERR_BADARG;
    if (a[5] >= TBX_COLOR_COUNT) return TBX_ERR_BADARG;
    if ((int32_t)a[1] >= (int32_t)a[3] || (int32_t)a[2] >= (int32_t)a[4])
        return TBX_ERR_BADARG;
    if (g_host.surface == (const bitmap_t *)0) return TBX_OK;
    c = region_get_bbox(g_slot.win->contRgn);
    /* SDK Sec 7: clip in the caller's wide local domain before adding the
     * origin or narrowing. An offscreen coordinate must never wrap onscreen. */
    int32_t l=(int32_t)a[1],t=(int32_t)a[2],right=(int32_t)a[3],bottom=(int32_t)a[4];
    int32_t width=(int32_t)c.right-c.left,height=(int32_t)c.bottom-c.top;
    if(l<0) l=0;
    if(t<0) t=0;
    if(right>width) right=width;
    if(bottom>height) bottom=height;
    if(l>=right || t>=bottom) return TBX_OK;
    r.left=(int16_t)(c.left+l); r.top=(int16_t)(c.top+t);
    r.right=(int16_t)(c.left+right); r.bottom=(int16_t)(c.top+bottom);
    blitter_fill_rect_clipped(g_host.surface, r, color_px(a[5]), draw_clip());
    g_slot.drew = 1u;
    return TBX_OK;
}

/* SETMBAR (spec Sec 9; ). The image-range half of the
 * validation goes through MB_IN so the MBAR_NO_BOUNDS mutant can compile
 * exactly that half out and nothing else. */
#define MB_IN(a, n) in_image((a), (n))

/* An ASCIZ string of at most TBX_MBAR_STR_MAX-1 chars wholly in the image:
 * its length, or -1. */
static int32_t mb_str(uint32_t a)
{
    for (uint32_t i = 0; i < TBX_MBAR_STR_MAX; i++) {
        if (!MB_IN(a + i, 1u)) return -1;
        if (*(const volatile uint8_t *)(uintptr_t)(a + i) == 0u)
            return (int32_t)i;
    }
    return -1;
}

static int32_t mbar_bad(const char *why)
{
    tputs("TENANT-SETMBAR-BAD why=");
    tputs(why);
    tputs("\n");
    return TBX_ERR_BADARG;
}

static int32_t v_setmbar(uint32_t bar)
{
    uint32_t menus, n, x;

    /* Sec 9 V3: legal before AND after the first window --
     * the V2 "before NEWWINDOW only" rule existed only for want of
     * DRAWMENUBAR. */
    if (g_slot.app == (FlairApp *)0 || g_slot.exit_req) return TBX_ERR_NOTREG;
    if (!MB_IN(bar, WIRE_SIZE(tbx_menubar_t, TBX_MBAR_BYTES))) return mbar_bad("bar-outside-image");
    menus = rd32(bar + WIRE_OFF(tbx_menubar_t, menus, TBX_MBAR_MENUS_OFF));
    n     = rd16(bar + WIRE_OFF(tbx_menubar_t, n_menus, TBX_MBAR_COUNT_OFF));
    if (n > TBX_MBAR_MAX_MENUS) return mbar_bad("too-many-menus");
    if (n != 0u && !MB_IN(menus, n * WIRE_SIZE(tbx_menuinfo_t, TBX_MINFO_BYTES)))
        return mbar_bad("menus-outside-image");
    /* menu.h Sec 5: the Apple slot, then text_measure(title) + PAD + RPAD per
     * title -- the proportional Chicago 12 width (spec/toolbox_gate.h Sec 9;
     * ), summed from the validated in-image bytes. */
    x = (*(const volatile uint8_t *)(uintptr_t)(bar + WIRE_OFF(tbx_menubar_t, has_apple, TBX_MBAR_APPLE_OFF)) != 0u)
            ? (uint32_t)FLAIR_MENU_APPLE_W : 0u;
    for (uint32_t k = 0; k < n; k++) {
        uint32_t m     = menus + k * WIRE_SIZE(tbx_menuinfo_t, TBX_MINFO_BYTES);
        uint32_t items = rd32(m + WIRE_OFF(tbx_menuinfo_t, items, TBX_MINFO_ITEMS_OFF));
        uint32_t ni    = rd16(m + WIRE_OFF(tbx_menuinfo_t, n_items, TBX_MINFO_COUNT_OFF));
        int32_t  tl    = mb_str(rd32(m + WIRE_OFF(tbx_menuinfo_t, title, TBX_MINFO_TITLE_OFF)));
        if ((int16_t)rd16(m + WIRE_OFF(tbx_menuinfo_t, menu_id, TBX_MINFO_ID_OFF)) < 1) return mbar_bad("menu-id");
        if (tl < 1) return mbar_bad("title");
        {
            uint32_t ta = rd32(m + WIRE_OFF(tbx_menuinfo_t, title, TBX_MINFO_TITLE_OFF));
            for (int32_t i = 0; i < tl; i++)
                x += (uint32_t)chicago_advance(
                         (int)*(const volatile uint8_t *)(uintptr_t)(ta + (uint32_t)i));
        }
        x += (uint32_t)(FLAIR_MENU_TITLE_PAD + FLAIR_MENU_TITLE_RPAD);
        if (ni > TBX_MBAR_MAX_ITEMS) return mbar_bad("too-many-items");
        if (ni != 0u && !MB_IN(items, ni * WIRE_SIZE(tbx_menuitem_t, TBX_MITEM_BYTES)))
            return mbar_bad("items-outside-image");
        for (uint32_t i = 0; i < ni; i++)
            if (mb_str(rd32(items + i * WIRE_SIZE(tbx_menuitem_t, TBX_MITEM_BYTES) + WIRE_OFF(tbx_menuitem_t, text, TBX_MITEM_TEXT_OFF))) < 0)
                return mbar_bad("item-text");
    }
    if (x > (uint32_t)FLAIR_SCREEN_W) return mbar_bad("too-wide");
    g_slot.app->menubar = (MenuBar *)(uintptr_t)bar;
    return TBX_OK;
}

/* DRAWMENUBAR (spec Sec 3 / Sec 9 V3; ). Band 2 belongs
 * to the pump (its offset port, its present), so the verb only asks; the
 * pump's tenant service redraws from the foreground app's installed bar once
 * the tenant has RETURNED (tbx_take_mbar_redraw). */
static int32_t v_drawmenubar(void)
{
    if (g_slot.app == (FlairApp *)0 || g_slot.exit_req) return TBX_ERR_NOTREG;
    g_slot.mbar_redraw = 1u;
    return TBX_OK;
}

/* Copy `len` bytes at `src` into `dst` (NUL-terminated); 1 iff they fit in
 * `cap` and measure at most `w` Chicago 12 pixels. */
static int alert_copy(char *dst, uint32_t cap, const char *src, int32_t len,
                      uint32_t w)
{
    uint32_t run = 0u;
    if (len <= 0 || (uint32_t)len >= cap) return 0;
    for (int32_t i = 0; i < len; i++) {
        dst[i] = src[i];
        run += (uint32_t)chicago_advance((int)(unsigned char)src[i]);
    }
    dst[len] = '\0';
    return run <= w;
}

/* TBX_ALERT (spec Sec 11): validate + copy now, show when the tenant returns. */
static int32_t v_alert(const uint32_t *a)
{
    static const uint32_t bw[3] = { TBX_ALERT_BTN_TEXT_W, TBX_ALERT_BTN_TEXT_W,
                                    TBX_ALERT_OTHER_TEXT_W };
    const char *t = (const char *)(uintptr_t)a[0];
    int32_t len = image_str(a[0], 3u * TBX_ALERT_LINE_MAX);
    uint32_t n = 0u, nb = 0u;
    int32_t s0 = 0;

    if (g_slot.app == (FlairApp *)0 || g_slot.exit_req) return TBX_ERR_NOTREG;
    if (g_slot.alert) return TBX_ERR_BUSY;
    if (len <= 0) return TBX_ERR_BADARG;
    for (int32_t i = 0; i <= len; i++) {
        if (i < len && t[i] != '\r') continue;
        if (n >= TBX_ALERT_LINES ||
            !alert_copy(g_slot.alert_text[n], TBX_ALERT_LINE_MAX, t + s0, i - s0,
                        TBX_ALERT_TEXT_W))
            return TBX_ERR_BADARG;
        n++;
        s0 = i + 1;
    }
    for (uint32_t k = 1; k < 4; k++) {
        if (a[k] == 0u) break;                    /* the button row ends here */
        len = image_str(a[k], TBX_ALERT_LABEL_MAX);
        if (!alert_copy(g_slot.alert_btn[nb], TBX_ALERT_LABEL_MAX,
                        (const char *)(uintptr_t)a[k], len, bw[nb]))
            return TBX_ERR_BADARG;
        nb++;
    }
    if (nb == 0u || (nb < 3u && a[3] != 0u)) return TBX_ERR_BADARG;
    g_slot.alert_lines = (uint8_t)n;
    g_slot.alert_btns  = (uint8_t)nb;
    g_slot.alert = 1u;
    return TBX_OK;
}

/* ---- Sec 12 THE SCRAP (, absorbing ) ---- */
static uint32_t img_lo(void)  { return g_slot.plan.load_base; }
static uint32_t img_len(void) { return g_slot.plan.block_len - TBX_TENANT_PSP_BYTES; }

static int32_t v_scrap_put(const uint32_t *a)
{
    FlairScrap *sc = g_host.scrap;
    if (sc == (FlairScrap *)0) return TBX_ERR_BADCODE;   /* no shell scrap */
    if (a[1] > FLAIR_SCRAP_MAX_PAYLOAD || !tbxf_span(img_lo(), img_len(), a[0], a[1]))
        return TBX_ERR_BADARG;                  /* checked BEFORE ZeroScrap */
    FlairZeroScrap(sc);
    if (FlairPutScrap(sc, FLAIR_SCRAP_TYPE_TEXT, (const void *)(uintptr_t)a[0], a[1]) != 0)
        return TBX_ERR_BADARG;
    tputs("TENANT-SCRAP put n="); tputu(a[1]);
    tputs(" count="); tputi(FlairInfoScrap(sc)); tputs("\n");
    return TBX_OK;
}

static int32_t v_scrap_get(const uint32_t *a)
{
    FlairScrap *sc = g_host.scrap;
    uint32_t got = 0u, need = 0u;
    int32_t r;
    if (sc == (FlairScrap *)0) return TBX_ERR_BADCODE;
    /* the length first (IM GetScrap with a NIL destination) */
    r = FlairGetScrap(sc, FLAIR_SCRAP_TYPE_TEXT, (void *)0, FLAIR_SCRAP_MAX_PAYLOAD, &need);
    if (r == -1) {
        r = TBX_ERR_NOTYPE;
    } else if (a[0] == 0u) {
        r = (int32_t)need;
    } else if (a[1] < need || !tbxf_span(img_lo(), img_len(), a[0], need)) {
        r = TBX_ERR_BADARG;                     /* never a partial paste */
    } else {
        r = FlairGetScrap(sc, FLAIR_SCRAP_TYPE_TEXT, (void *)(uintptr_t)a[0], a[1], &got);
        r = (r < 0) ? TBX_ERR_BADARG : (int32_t)got;
    }
    tputs("TENANT-SCRAP get n="); tputi(r); tputs("\n");
    return r;
}

/* ---- Sec 13 STANDARD FILE (asked now, answered by the pump) ------------ */
static int sf_copy(char *dst, uint32_t cap, uint32_t src, int32_t lo_ok)
{
    int32_t n = image_str(src, cap);
    if (n < lo_ok || (uint32_t)n >= cap) return 0;
    for (int32_t i = 0; i <= n; i++) dst[i] = *(const volatile char *)(uintptr_t)(src + (uint32_t)i);
    return 1;
}

static int32_t v_sf(uint32_t ax, const uint32_t *a)
{
    uint32_t reply = (ax == TBX_SFGETFILE) ? a[0] : a[2];
    if (g_slot.app == (FlairApp *)0 || g_slot.exit_req) return TBX_ERR_NOTREG;
    if (g_slot.sf != 0u || g_slot.alert) return TBX_ERR_BUSY;
    if (!tbxf_span(img_lo(), img_len(), reply, TBX_SF_REPLY_BYTES)) return TBX_ERR_BADARG;
    if (ax == TBX_SFPUTFILE) {
        if (!sf_copy(g_slot.sf_prompt, TBX_SF_PROMPT_MAX, a[0], 1) ||
            !sf_copy(g_slot.sf_name, TBX_SF_NAME_MAX, a[1], 0))
            return TBX_ERR_BADARG;
    }
    g_slot.sf_reply = reply;
    g_slot.sf = (ax == TBX_SFGETFILE) ? 1u : 2u;
    return TBX_OK;
}

/* ---- Sec 14 MOUSE TRACKING --------------------------------------------- */
static int32_t v_trackmouse(void)
{
    if (g_slot.app == (FlairApp *)0 || g_slot.exit_req) return TBX_ERR_NOTREG;
    if (!g_slot.in_mousedown) return TBX_ERR_BADARG;
    g_slot.track = 1u;
    return TBX_OK;
}

/* ---- Sec 15 THE VERTICAL SCROLL BAR ------------------------------------ */
static int32_t v_setscroll(const uint32_t *a)
{
    rgn_rect_t c;
    if (!check_win(a[0])) return TBX_ERR_BADARG;
    if (a[1] > 32767u || a[2] > 32767u) return TBX_ERR_BADARG;
    if ((g_slot.win->widgetFlags & FLAIR_WINDOW_PLAIN_BODY) != 0u)
        return TBX_ERR_BADARG;                /* no gutter to put a bar in */
    if (g_slot.scroll == (WindowScroll *)0) {
        WindowScroll *ws = (WindowScroll *)flair_alloc(&g_slot.app->records_arena,
                                                       FLAIR_CLASS_HANDLE,
                                                       (uint32_t)sizeof *ws);
        if (ws == (WindowScroll *)0) return TBX_ERR_NOMEM;
        tbx_zero(ws, (uint32_t)sizeof *ws);
        for (int k = 0; k < WSCROLL_AXES; k++) ws->axis[k].drag_pos = -1;
        WindowScrollAttach(g_host.wm, ws, g_slot.win);
        g_slot.scroll = ws;
    }
    c = region_get_bbox(g_slot.win->contRgn);
    (void)wscroll_set_extent(&g_slot.scroll->axis[WSCROLL_V], (int)a[1],
                             (int)(c.bottom - c.top));
    (void)wscroll_set_value(&g_slot.scroll->axis[WSCROLL_V], (int)a[2]);
    WindowMgr_invalidate(g_host.wm, g_slot.win,
                         wscroll_bar_rect(WindowFrameRect(g_slot.win), WSCROLL_V));
    g_slot.bar_dirty = 1u;
    return (int32_t)g_slot.scroll->axis[WSCROLL_V].value;
}

static int32_t v_getscroll(const uint32_t *a)
{
    if (!check_win(a[0])) return TBX_ERR_BADARG;
    return g_slot.scroll ? (int32_t)g_slot.scroll->axis[WSCROLL_V].value : 0;
}

static int32_t v_global_to_local(const uint32_t *a)
{
    rgn_rect_t c;
    int32_t h = (int32_t)a[1], v = (int32_t)a[2];
    if (!check_win(a[0])) return TBX_ERR_BADARG;
    if (h < -32768 || h > 32767 || v < -32768 || v > 32767) return TBX_ERR_BADARG;
    c = region_get_bbox(g_slot.win->contRgn);
    h -= c.left;
    v -= c.top;
    return (int32_t)(((uint32_t)(uint16_t)(int16_t)v << 16) | (uint32_t)(uint16_t)(int16_t)h);
}

/* One INT 21h call under the tenant's shadow PSP with the root CWD (the
 * tbxf_call discipline, spec Sec 10); the caller reads the whole frame. */
static void tenant_dos(flair_platform_regs *f)
{
    flair_platform_dos(&g_slot.files,f);
}

/* TBX_FILE_FIND / TBX_DISK_FREE (spec Sec 10a; ): the List
 * Files screen's directory and its "Free:" figure (WordPerfect 5.1, mint 005).
 * The whole FINDFIRST/FINDNEXT walk runs inside one gate call (a tenant runs
 * to its RETURN, tenant lifecycle), into a kernel DTA that replaces the
 * kernel's own for the call only. */
/* DOS 3.3 PRM AH=4Eh: 21 resume bytes followed by the SDK find payload.
 * The platform owns the DOS record; the gate only copies its opaque bytes. */
static uint8_t g_fd_dta[TBX_FIND_REC_DTA_OFF + TBX_FIND_REC_BYTES];
static char        g_fd_pat[TBX_FILE_PATH_MAX];
static int32_t v_file_find(const uint32_t *a)
{
    flair_platform_regs f;
    uint32_t n = 0u, old, i;
    int report_overflow = (a[1] & TBX_FIND_REPORT_OVERFLOW) != 0;
    int overflow = 0;
    const char *p = (const char *)(uintptr_t)a[0];
    if (!tbxf_path(img_lo(), img_len(), a[0]) ||
        (a[1] & ~(0xFFu | TBX_FIND_REPORT_OVERFLOW)) || a[3] > TBX_FIND_MAX_RECS ||
        !tbxf_span(img_lo(), img_len(), a[2], a[3] * TBX_FIND_REC_BYTES))
        return TBX_ERR_BADARG;
    for (i = 0u; p[i]; i++) g_fd_pat[i] = p[i];
    g_fd_pat[i] = 0;
    old = flair_platform_swap_dta((uint32_t)(uintptr_t)&g_fd_dta);
    tbx_zero(&f, (uint32_t)sizeof f);
    f.eax = 0x4E00u; f.ecx = a[1] & 0xFFu; f.edx = (uint32_t)(uintptr_t)g_fd_pat;
    tenant_dos(&f);
    while (!(f.eflags & 1u)) {
        if (n < a[3]) {
            const uint8_t *src = (const uint8_t *)&g_fd_dta + TBX_FIND_REC_DTA_OFF;
            uint8_t *dst = (uint8_t *)(uintptr_t)(a[2] + n * TBX_FIND_REC_BYTES);
            for (i = 0u; i < TBX_FIND_REC_BYTES; i++) dst[i] = src[i];
            n++;
        } else if (report_overflow) {
            overflow = 1;
            break;
        }
        tbx_zero(&f, (uint32_t)sizeof f);
        f.eax = 0x4F00u;
        tenant_dos(&f);
    }
    (void)flair_platform_swap_dta(old);
    if (overflow) return TBX_ERR_OVERFLOW;
    if ((report_overflow || n == 0u) &&
        (f.eax & 0xFFFFu) != 0x12u && (f.eax & 0xFFFFu) != 0x02u)
        return TBX_ERR_DOS(f.eax & 0xFFFFu);
    return (int32_t)n;
}

static int32_t v_file_drive(void)
{
    /* IBM DOS 3.30 Technical Reference p. 6-81. The file-session binding
     * installs its default drive for this call and restores the caller's. */
    flair_platform_regs f = {0};
    f.eax = 0x1900u;
    flair_platform_dos(&g_slot.files, &f);
    return (int32_t)(f.eax & 0xffu);
}

static int32_t v_disk_free(void)
{
    flair_platform_regs f;
    tbx_zero(&f, (uint32_t)sizeof f);
    f.eax = 0x3600u;                      /* DL 0: the default (data) drive */
    tenant_dos(&f);
    if ((f.eax & 0xFFFFu) == 0xFFFFu) return TBX_ERR_DOS(0x0Fu);
    return (int32_t)((f.eax & 0xFFFFu) * (f.ebx & 0xFFFFu) * (f.ecx & 0xFFFFu));
}

/* TBX_FILECOPY (spec Sec 12; ): validate + copy now, run the
 * FILE COPY box when the tenant returns (the TBX_ALERT shape). */
static int fc_path_copy(char *dst, uint32_t p)
{
    int32_t len = image_str(p, TBX_FILE_PATH_MAX);
    if (len <= 0 || (uint32_t)len >= TBX_FILE_PATH_MAX) return 0;
    for (int32_t i = 0; i <= len; i++) dst[i] = ((const char *)(uintptr_t)p)[i];
    return 1;
}
/* Cut `cap` to the live caption item: the longest prefix that leaves room
 * for "..." within FLAIR_LIVECOPY_TEXT_W Chicago 12 pixels. */
static void fc_caption_fit(char *cap)
{
    uint32_t run = 0u, keep_run = 0u;
    int32_t i, keep = 0;
    const uint32_t dots = 3u * (uint32_t)chicago_advance('.');
    for (i = 0; cap[i] != '\0'; i++)
        run += (uint32_t)chicago_advance((int)(unsigned char)cap[i]);
    if (run <= FLAIR_LIVECOPY_TEXT_W) return;
    for (i = 0; cap[i] != '\0'; i++) {
        uint32_t adv = (uint32_t)chicago_advance((int)(unsigned char)cap[i]);
        if (keep_run + adv + dots > FLAIR_LIVECOPY_TEXT_W) break;
        keep_run += adv; keep = i + 1;
    }
    if (keep > (int32_t)TBX_ALERT_LINE_MAX - 4) keep = (int32_t)TBX_ALERT_LINE_MAX - 4;
    cap[keep] = '.'; cap[keep + 1] = '.'; cap[keep + 2] = '.'; cap[keep + 3] = '\0';
}
static int32_t v_filecopy(const uint32_t *a)
{
    const char *t = (const char *)(uintptr_t)a[0];
    int32_t len = image_str(a[0], TBX_ALERT_LINE_MAX);

    if (g_slot.app == (FlairApp *)0 || g_slot.exit_req) return TBX_ERR_NOTREG;
    if (g_slot.alert || g_slot.fcopy) return TBX_ERR_BUSY;
    if (len <= 0) return TBX_ERR_BADARG;
    for (int32_t i = 0; i < len; i++) if (t[i] == '\r') return TBX_ERR_BADARG;
    /* The published limit is TBX_FILECOPY_TEXT_W (initech-hj8hn). The live
     * box is the still's (dialog.c) and its caption item is only
     * FLAIR_LIVECOPY_TEXT_W wide, so a longer caption is kept to what fits
     * there and ends in the period's three dots. */
    if (!alert_copy(g_slot.fc_caption, TBX_ALERT_LINE_MAX, t, len,
                    TBX_FILECOPY_TEXT_W) ||
        !fc_path_copy(g_slot.fc_src, a[1]) || !fc_path_copy(g_slot.fc_dst, a[2]))
        return TBX_ERR_BADARG;
    fc_caption_fit(g_slot.fc_caption);
    g_slot.fcopy = 1u;
    return TBX_OK;
}

static int32_t v_exit(uint32_t rc)
{
    if (g_slot.app == (FlairApp *)0) return TBX_ERR_NOTREG;
    g_slot.exit_req = 1u;
    g_slot.exit_rc  = (int32_t)rc;
    return TBX_OK;
}

#include "cp_service.h"

/* ===========================================================================
 * 8. THE GATE -- AX demux + the per-call TENANT-GATE trace (disk tenant lifecycle)
 * ===========================================================================*/
static void trace_str(const char *key, uint32_t p)
{
    tputs(key);
    if (image_str(p, 81u) >= 0) {
        tputs("\"");
        tputs((const char *)(uintptr_t)p);
        tputs("\"");
    } else {
        tputs("?");
    }
}

static void trace_int(const char *key, uint32_t v)
{
    tputs(key);
    tputi((int32_t)v);
}

void KERNEL_ASM_ABI tbx_gate_dispatch(uint8_t *frame)
{
    volatile uint32_t *eax_slot = (volatile uint32_t *)(void *)(frame + 28);
    uint32_t ax = *eax_slot & 0xFFFFu;          /* the code is AX (disk tenant lifecycle) */
    uint32_t a[TBX_ARGC_MAX] = { 0 };
    uint32_t argc = 0u;
    int32_t rc;

    /* compact storage (drawing tables): the verb -> argument-count map as data (every
     * code is below 0x100; any other AX, high bits included, has argc 0). */
    {
        static const struct { uint8_t ax, argc; } argn[] = {
        { (uint8_t)TBX_REGISTER, (uint8_t)(TBX_ARGC_REGISTER) },
        { (uint8_t)TBX_NEWWINDOW, (uint8_t)(TBX_ARGC_NEWWINDOW) },
        { (uint8_t)TBX_SETWTITLE, (uint8_t)(TBX_ARGC_SETWTITLE) },
        { (uint8_t)TBX_CONTENTORIGIN, (uint8_t)(TBX_ARGC_CONTENTORIGIN) },
        { (uint8_t)TBX_CONTENT_SIZE, (uint8_t)(TBX_ARGC_CONTENT_SIZE) },
        { (uint8_t)TBX_TEXTDRAW, (uint8_t)(TBX_ARGC_TEXTDRAW) },
        { (uint8_t)TBX_FILLRECT, (uint8_t)(TBX_ARGC_FILLRECT) },
        { (uint8_t)TBX_EXIT, (uint8_t)(TBX_ARGC_EXIT) },
        { (uint8_t)TBX_QUIT_REPLY, (uint8_t)(TBX_ARGC_QUIT_REPLY) },
        { (uint8_t)TBX_SETMBAR, (uint8_t)(TBX_ARGC_SETMBAR) },
        { (uint8_t)TBX_DRAWMENUBAR, (uint8_t)(TBX_ARGC_DRAWMENUBAR) },
        { (uint8_t)TBX_DRAWCELLS, (uint8_t)(TBX_ARGC_DRAWCELLS) },
        { (uint8_t)TBX_FILE_CREATE, (uint8_t)(TBX_ARGC_FILE_CREATE) },
        { (uint8_t)TBX_FILE_OPEN, (uint8_t)(TBX_ARGC_FILE_OPEN) },
        { (uint8_t)TBX_FILE_READ, (uint8_t)(TBX_ARGC_FILE_READ) },
        { (uint8_t)TBX_FILE_WRITE, (uint8_t)(TBX_ARGC_FILE_WRITE) },
        { (uint8_t)TBX_FILE_SEEK, (uint8_t)(TBX_ARGC_FILE_SEEK) },
        { (uint8_t)TBX_FILE_CLOSE, (uint8_t)(TBX_ARGC_FILE_CLOSE) },
        { (uint8_t)TBX_FILE_DELETE, (uint8_t)(TBX_ARGC_FILE_DELETE) },
        { (uint8_t)TBX_FILE_RENAME, (uint8_t)(TBX_ARGC_FILE_RENAME) },
        { (uint8_t)TBX_FILE_CREATE_NEW, (uint8_t)(TBX_ARGC_FILE_CREATE_NEW) },
        { (uint8_t)TBX_FILE_REPLACE, (uint8_t)(TBX_ARGC_FILE_REPLACE) },
        { (uint8_t)TBX_FILE_FIND, (uint8_t)(TBX_ARGC_FILE_FIND) },
        { (uint8_t)TBX_DISK_FREE, (uint8_t)(TBX_ARGC_DISK_FREE) },
        { (uint8_t)TBX_FILE_DRIVE, (uint8_t)(TBX_ARGC_FILE_DRIVE) },
        { (uint8_t)TBX_ALERT, (uint8_t)(TBX_ARGC_ALERT) },
        { (uint8_t)TBX_SCRAP_PUT, (uint8_t)(TBX_ARGC_SCRAP_PUT) },
        { (uint8_t)TBX_SCRAP_GET, (uint8_t)(TBX_ARGC_SCRAP_GET) },
        { (uint8_t)TBX_SFGETFILE, (uint8_t)(TBX_ARGC_SFGETFILE) },
        { (uint8_t)TBX_SFPUTFILE, (uint8_t)(TBX_ARGC_SFPUTFILE) },
        { (uint8_t)TBX_SETSCROLL, (uint8_t)(TBX_ARGC_SETSCROLL) },
        { (uint8_t)TBX_GETSCROLL, (uint8_t)(TBX_ARGC_GETSCROLL) },
        { (uint8_t)TBX_GLOBALTOLOCAL, (uint8_t)(TBX_ARGC_GLOBALTOLOCAL) },
        { (uint8_t)TBX_FILECOPY, (uint8_t)(TBX_ARGC_FILECOPY) },
        { (uint8_t)TBX_DIALOG, (uint8_t)(6) },
        { (uint8_t)TBX_SETTINGS, (uint8_t)(2) },
        { (uint8_t)TBX_CLOCK, (uint8_t)(2) },
        { (uint8_t)TBX_MEMORY, (uint8_t)(1) }
        };
        for (uint32_t k = 0; k < sizeof argn / sizeof argn[0]; k++)
            if (argn[k].ax == ax) { argc = argn[k].argc; break; }
    }
    for (uint32_t i = 0; i < argc; i++)
        a[i] = *(const volatile uint32_t *)(void *)(frame + TBX_GATE_ARG_OFFSET +
                                                    4u * i);

    if (!g_slot.in_call || g_slot.block == 0) {
        rc = TBX_ERR_NOTTENANT;           /* a stray int 81h from the kernel */
    } else {
        switch (ax) {
        case TBX_DIALOG: rc=v_dialog(a); break;
        case TBX_SETTINGS: case TBX_CLOCK: case TBX_MEMORY: case TBX_BEEP:
            rc=cp_service(ax,a);break;
        case TBX_REGISTER:  rc = v_register(a[0]); break;
        case TBX_NEWWINDOW: rc = v_newwindow(a);   break;
        case TBX_SETWTITLE: rc = v_setwtitle(a);   break;
        case TBX_CONTENTORIGIN: rc = v_contentorigin(a); break;
        case TBX_CONTENT_SIZE: rc = v_content_size(a); break;
        case TBX_TEXTDRAW:  rc = v_textdraw(a);    break;
        case TBX_FILLRECT:  rc = v_fillrect(a);    break;
        case TBX_EXIT:      rc = v_exit(a[0]);     break;
        case TBX_QUIT_REPLY:          /* toolbox_gate.h QUIT_REPLY */
            if (g_slot.app == 0 || g_slot.exit_req)
                rc = TBX_ERR_NOTREG;
            else if (a[0] != TBX_QUIT_CANCEL && a[0] != TBX_QUIT_PENDING)
                rc = TBX_ERR_BADARG;
            else {
                if (g_slot.quit_requested) {
                    g_slot.quit_pending = (uint8_t)a[0];
                    if (!g_slot.quit_pending) g_slot.quit_requested = 0u;
                }
                rc = TBX_OK;
            }
            break;
        case TBX_SETMBAR:   rc = v_setmbar(a[0]);  break;
        case TBX_DRAWMENUBAR: rc = v_drawmenubar(); break;
        case TBX_DRAWCELLS: rc = v_drawcells(a);   break;
        case TBX_ALERT:     rc = v_alert(a);       break;
        case TBX_SCRAP_PUT:
        case TBX_SCRAP_GET:
            rc = g_slot.app == 0 || g_slot.exit_req ? TBX_ERR_NOTREG
               : (ax == TBX_SCRAP_PUT ? v_scrap_put(a) : v_scrap_get(a));
            break;
        case TBX_SFGETFILE:
        case TBX_SFPUTFILE: rc = v_sf(ax, a);      break;
        case TBX_TRACKMOUSE: rc = v_trackmouse();  break;
        case TBX_SETSCROLL: rc = v_setscroll(a);   break;
        case TBX_GETSCROLL: rc = v_getscroll(a);   break;
        case TBX_GLOBALTOLOCAL: rc = v_global_to_local(a); break;
        case TBX_FILECOPY:  rc = v_filecopy(a);    break;
        case TBX_FILE_FIND:
        case TBX_DISK_FREE:
        case TBX_FILE_DRIVE:
            if (g_slot.app == 0 || g_slot.exit_req || g_slot.crashed || g_slot.torn_down)
                rc = TBX_ERR_NOTREG;
            else if (ax == TBX_FILE_FIND)
                rc = v_file_find(a);
            else if (ax == TBX_DISK_FREE)
                rc = v_disk_free();
            else
                rc = v_file_drive();
            break;
        case TBX_FILE_CREATE: case TBX_FILE_OPEN: case TBX_FILE_READ:
        case TBX_FILE_WRITE: case TBX_FILE_SEEK: case TBX_FILE_CLOSE:
        case TBX_FILE_DELETE: case TBX_FILE_RENAME: case TBX_FILE_CREATE_NEW: case TBX_FILE_REPLACE:
            rc = g_slot.app == 0 || g_slot.exit_req || g_slot.crashed || g_slot.torn_down
                ? TBX_ERR_NOTREG
                : tbxf_call(&g_slot.files, g_slot.plan.load_base,
                    g_slot.plan.block_len - TBX_TENANT_PSP_BYTES, ax, a);
            break;
        default:            rc = TBX_ERR_BADCODE;  break;
        }
    }

    /* Count successful bulk paint at callback boundaries. Keep failures,
     * graded one-pixel control probes and semantic text milestones intact. */
    if (ax == TBX_FILLRECT && rc == TBX_OK) {
        g_slot.paint_fills++;
        if (a[3] != a[1]+1u || a[4] != a[2]+1u) {
            *eax_slot = (uint32_t)rc;
            return;
        }
    }
    if ((ax == TBX_TEXTDRAW || ax == TBX_DRAWCELLS) && rc == TBX_OK) {
        /* The successful drawing call already validated this image string. */
        const char *s = (const char *)(uintptr_t)a[3];
        while (*s == ' ') s++;
        if (!*s) {
            g_slot.paint_blanks++;
            *eax_slot = (uint32_t)rc;
            return;
        }
    }
    tputs("TENANT-GATE ax=0x");
    tputx(ax, 4);
    switch (ax) {
    case TBX_REGISTER:
        tputs(" rec=+0x");
        tputx(a[0] - g_slot.plan.load_base, 4);
        break;
    case TBX_SETMBAR:
        tputs(" bar=+0x");
        tputx(a[0] - g_slot.plan.load_base, 4);
        break;
    case TBX_FILE_CREATE: case TBX_FILE_OPEN: case TBX_FILE_DELETE:
    case TBX_FILE_RENAME: case TBX_FILE_CREATE_NEW: case TBX_FILE_REPLACE:
        for (uint32_t k = 0; k <= (ax == TBX_FILE_RENAME || ax == TBX_FILE_REPLACE); k++) {
            tputs(k ? " new=" : " path=");
            if (g_slot.block != 0 && tbxf_path(g_slot.plan.load_base,
                          g_slot.plan.block_len - TBX_TENANT_PSP_BYTES, a[k])) {
                tputs("\""); tputs((const char *)(uintptr_t)a[k]); tputs("\"");
            } else tputs("?");
        }
        if (ax == TBX_FILE_OPEN) trace_int(" mode=", a[1]);
        break;
    case TBX_FILE_FIND:
        tputs(" path=");
        if (g_slot.block != 0 && tbxf_path(g_slot.plan.load_base,
                      g_slot.plan.block_len - TBX_TENANT_PSP_BYTES, a[0])) {
            tputs("\""); tputs((const char *)(uintptr_t)a[0]); tputs("\"");
        } else tputs("?");
        trace_int(" attr=", a[1]); trace_int(" max=", a[3]); break;
    default: {
        /* compact storage (drawing tables): the plain verbs' trace fields as data --
         * each field is a control byte (1..6 = a[0..5] as an integer,
         * 0x11..0x16 = a[0..5] as an image string), its label, a NUL; an
         * empty field (the explicit trailing \0) ends the list. The same
         * " key=value" bytes trace_int / trace_str always wrote. */
        static const struct { uint16_t ax; const char *d; } fields[] = {
            { TBX_NEWWINDOW, "\1 l=\0\2 t=\0\3 r=\0\4 b=\0\5 goaway=\0" },
            { TBX_SETWTITLE, "\1 win=\0\22 s=\0" },
            { TBX_CONTENTORIGIN, "\1 win=\0" },
            { TBX_CONTENT_SIZE, "\1 win=\0" },
            { TBX_TEXTDRAW, "\1 win=\0\2 x=\0\3 y=\0\24 s=\0\5 fg=\0\6 bg=\0" },
            { TBX_DRAWCELLS, "\1 win=\0\2 x=\0\3 y=\0\24 s=\0\5 fg=\0\6 bg=\0" },
            { TBX_FILLRECT, "\1 win=\0\2 l=\0\3 t=\0\4 r=\0\5 b=\0\6 c=\0" },
            { TBX_EXIT, "\1 rc=\0" },
            { TBX_ALERT, "\22 def=\0\23 cancel=\0\24 other=\0" },
            { TBX_FILECOPY, "\21 s=\0\22 src=\0\23 dst=\0" },
            { TBX_FILE_READ, "\1 h=\0\3 n=\0" },
            { TBX_FILE_WRITE, "\1 h=\0\3 n=\0" },
            { TBX_FILE_SEEK, "\1 h=\0\2 delta=\0\3 origin=\0" },
            { TBX_FILE_CLOSE, "\1 h=\0" },
            { TBX_SCRAP_PUT, "\2 n=\0" },
            { TBX_SCRAP_GET, "\2 n=\0" },
            { TBX_SFPUTFILE, "\21 prompt=\0\22 name=\0" },
            { TBX_SETSCROLL, "\1 win=\0\2 len=\0\3 value=\0" },
            { TBX_GETSCROLL, "\1 win=\0" },
            { TBX_GLOBALTOLOCAL, "\1 win=\0\2 h=\0\3 v=\0" }
        };
        for (uint32_t k = 0; k < sizeof fields / sizeof fields[0]; k++) {
            if (fields[k].ax != ax) continue;
            for (const char *p = fields[k].d; *p; ) {
                unsigned c = (unsigned char)*p++;
                uint32_t v = a[(c & 0xFu) - 1u];
                if (c & 0x10u) trace_str(p, v);
                else           trace_int(p, v);
                while (*p++) { }
            }
            break;
        }
        break;
    }
    }
    tputs(" -> ");
    tputi(rc);
    tputs("\n");
    *eax_slot = (uint32_t)rc;
}

/* ===========================================================================
 * 9. LIFECYCLE
 * ===========================================================================*/
void tbx_bind(const tbx_host_t *host)
{
    if (host == (const tbx_host_t *)0 || host->list == 0 || host->wm == 0 ||
        host->master == 0)
        tbx_panic("tbx_bind: incomplete host");
    g_host = *host;
    tbx_zero(&g_slot, (uint32_t)sizeof g_slot);
}

static void fc_files_reaped(void);
static void slot_clear(void)
{
    tbx_zero(&g_slot, (uint32_t)sizeof g_slot);
}

/* Free the code block LAST (disk tenant lifecycle strict reverse) and report. */
static void finish(const char *via, int32_t rc)
{
    tbx_fc_close();
    /* tenant lifecycle/AC-2: shared death cleanup, never tenant memory.
     * kill skips close; writes already commit per call (int21.h WRITE_AT). */
    uint32_t n = tbxf_live(&g_slot.files);
    tbxf_reap(&g_slot.files);
    fc_files_reaped();
    if (n != 0) {
        tputs("TENANT-FILES reclaimed="); tputu(n);
        tputs(" live="); tputu(tbxf_live(&g_slot.files)); tputs("\n");
    }
    flair_free(g_host.master, FLAIR_CLASS_GENERAL, g_slot.block);
    tputs("TENANT-EXIT rc=");
    tputi(rc);
    tputs(" via=");
    tputs(via);
    tputs("\nTENANT-HEAPAVAIL n=");
    tputu(flair_heap_avail(g_host.master));
    tputs("\n");
    slot_clear();
}

static int same_executable_name(const char *left, const char *right)
{
    while (*left && *right) {
        unsigned char a = (unsigned char)*left++;
        unsigned char b = (unsigned char)*right++;
        if (a >= 'a' && a <= 'z') a -= 'a' - 'A';
        if (b >= 'a' && b <= 'z') b -= 'a' - 'A';
        if (a != b) return 0;
    }
    return *left == *right;
}

int tbx_launch(const char *name83, uint16_t dir_start)
{
    void *blk = (void *)0;
    int st;
    int i;

    if (g_host.master == (flair_heap_t *)0) tbx_panic("tbx_launch before tbx_bind");
    if (slot_occupied()) {
        /* Macintosh System Software User's Guide V6.0 p.125: selecting a
         * running accessory activates its existing window. */
        const char *resident = tbx_resident_name();
        if (resident && g_slot.directory == dir_start &&
            same_executable_name(resident, name83)) {
            g_slot.affirm = 1u;
            return TBX_OK;
        }
        tputs("TENANT-SLOT-BUSY name=");
        tputs(name83);
        tputs("\n");
        return TBX_ERR_BUSY;
    }
    slot_clear();
    st = flair_platform_load(name83, dir_start, carve_code, (void *)0, &blk,
                            &g_slot.plan);
    if (st != FLAIR_PLATFORM_LOAD_OK) {
        if (blk != (void *)0)
            flair_free(g_host.master, FLAIR_CLASS_GENERAL, blk);
        slot_clear();
        tputs("TENANT-LOAD-FAIL name=");
        tputs(name83);
        tputs(" rc=");
        tputu((uint32_t)st);
        tputs("\n");
        return (st == FLAIR_PLATFORM_LOAD_NOMEM) ? TBX_ERR_NOMEM : TBX_ERR_BADARG;
    }
    g_slot.block = (uint8_t *)blk;
    g_slot.directory = dir_start;
    tbxf_init(&g_slot.files);
    for (i = 0; i < 15 && name83[i] != '\0'; i++) g_slot.file[i] = name83[i];
    g_slot.file[i] = '\0';

    tputs("TENANT-LOAD name=");
    tputs(g_slot.file);
    tputs(" len=");
    tputu(g_slot.plan.module_len);
    tputs(" base=0x");
    tputx(g_slot.plan.load_base, 8);
    tputs("\n");

    run_tenant(g_slot.plan.entry);
    return TBX_OK;
}

FlairApp *tbx_take_affirm(void)
{
    if (!g_slot.affirm || g_slot.app == (FlairApp *)0 || g_slot.exit_req ||
        g_slot.crashed || g_slot.torn_down)
        return (FlairApp *)0;
    g_slot.affirm = 0u;
    return g_slot.app;
}

int tbx_take_mbar_redraw(void)
{
    int r = (int)g_slot.mbar_redraw;
    g_slot.mbar_redraw = 0u;
    return r;
}

int tbx_take_drew(void)
{
    int r = (int)g_slot.drew;
    g_slot.drew = 0u;
    return r;
}

int tbx_menu_choice(const MenuBar *bar, uint32_t sel, const EventRecord *src,
                    const char *how)
{
    FlairApp *app = g_slot.app;
    EventRecord mev;

    if (app == (FlairApp *)0 || g_slot.exit_req || g_slot.crashed ||
        g_slot.torn_down)
        return 0;
    if (!tbx_menu_event(app->menubar, bar, sel, src, &mev)) return 0;
    tputs("TENANT-MENU menu=");
    tputi((int32_t)MenuResultID(sel));
    tputs(" item=");
    tputu((uint32_t)MenuResultItem(sel));
    tputs(" src=");
    tputs(how);
    tputs("\n");
    disk_tenant_event(app, &mev);
    return 1;
}

int tbx_menu_key(const EventRecord *ev)
{
    FlairApp *app = g_slot.app;
    uint32_t sel;

    /* The chord is the tenant's only while it is the FOREGROUND app (its bar
     * is the one in band 2; keyboard focus follows the foreground, process.c). */
    if (app == (FlairApp *)0 || g_host.list == (FlairProcessList *)0 ||
        g_host.list->head != app)
        return 0;
    sel = tbx_menu_key_sel(app->menubar, ev);
    if (sel == 0u) return 0;
    return tbx_menu_choice(app->menubar, sel, ev, "key");
}

/* THE QUIT REQUEST (; tbxgate.h). The System 7 Finder
 * sends every running application the Quit Application event on Restart /
 * Shut Down (Inside Macintosh Vol VI, PDF p. 345), and the application's
 * handler is "the same routine" as its File > Quit -- including asking to
 * save, and cancelling (userCanceledErr, Listing 6-8, same page). The App Contract has no such event, so the request is the
 * application's OWN quit command, delivered exactly as a mouse choice would
 * be. It is found by the keyboard equivalent the Macintosh Human Interface
 * Guidelines reserve for Quit, Command-Q, not by its title: WordPerfect's is
 * File > Exit (Reference Manual p. 193; initech-qv7t). MenuKey matches the
 * letter in either case. Before it is asked the application comes to the
 * front, as one does to interact with the user over an Apple event, so a
 * save question is shown in front. */
static int tbx_is_quit(const MenuItem *it)
{
    return !it->is_divider && it->enabled &&
           (it->cmdChar == 'Q' || it->cmdChar == 'q');
}

int tbx_ask_quit(void)
{
    FlairApp *app = g_slot.app;
    const MenuBar *bar;
    EventRecord ev;

    if (app == (FlairApp *)0 || g_slot.exit_req || g_slot.crashed ||
        g_slot.torn_down)
        return 0;
    bar = app->menubar;
    if (bar == (const MenuBar *)0) return -1;
    ev.what = (uint16_t)nullEvent;
    ev.message = 0u;
    ev.when = 0u;
    ev.where.h = 0;
    ev.where.v = 0;
    ev.modifiers = 0u;
    for (uint16_t m = 0u; m < bar->n_menus; m++) {
        const MenuInfo *mi = &bar->menus[m];
        for (uint16_t k = 0u; k < mi->n_items; k++) {
            const MenuItem *it = &mi->items[k];
            if (!tbx_is_quit(it)) continue;
            if (g_host.list != (FlairProcessList *)0 && g_host.wm != (WindowMgr *)0)
                (void)FlairProcess_activate(g_host.list, g_host.wm, &ev, app);
            g_slot.mbar_redraw = 1u;
            g_slot.quit_requested = 1u;
            g_slot.quit_pending = 0u;
            return tbx_menu_choice(bar, MenuResult(mi->menuID,
                                                   (uint16_t)(k + 1u)),
                                   &ev, "quit") ? 1 : -1;
        }
    }
    return -1;
}

const char *tbx_resident_name(void)
{
    if (g_slot.app == (FlairApp *)0 || g_slot.exit_req || g_slot.crashed ||
        g_slot.torn_down)
        return (const char *)0;
    return g_slot.file;
}

int tbx_owns_window(const WindowRecord *w)
{
    if (w == 0 || g_slot.block == 0) return 0;
    for (uint32_t i = 0; i < g_slot.nwins; i++)
        if (w == g_slot.wins[i]) return 1;
    return 0;
}

int tbx_quit_pending(void)
{
    return tbx_resident_name() != 0 && g_slot.quit_pending;
}

/* Push a TBX_EVT_* the shell synthesizes (Sec 11): what + message, the rest 0
 * (deterministic, reproducibility). */
static void push_evt(uint16_t what, uint32_t msg)
{
    EventRecord e;
    tbx_zero(&e, (uint32_t)sizeof e);
    e.what = what;
    e.message = msg;
    disk_tenant_event(g_slot.app, &e);
}

static int tenant_live(void)
{
    return g_slot.app != (FlairApp *)0 && !g_slot.exit_req && !g_slot.crashed &&
           !g_slot.torn_down;
}

int tbx_close_ask(const WindowRecord *w)
{
    if (!tbx_owns_window(w) || !tenant_live()) return 0;
    for (uint32_t i = 0; i < g_slot.nwins; i++) {
        if (w != g_slot.wins[i] || !g_slot.ask_close[i]) continue;
        push_evt((uint16_t)TBX_EVT_GOAWAY, i + 1u);
        return 1;
    }
    return 0;
}

int tbx_take_alert(const char *lines[TBX_ALERT_LINES], uint32_t *n,
                   const char *btns[3], uint32_t *nb)
{
    if (!g_slot.alert || !tenant_live()) return 0;
    g_slot.alert = 0u;
    for (uint32_t i = 0; i < TBX_ALERT_LINES; i++) lines[i] = g_slot.alert_text[i];
    for (uint32_t i = 0; i < 3u; i++) btns[i] = g_slot.alert_btn[i];
    *n = g_slot.alert_lines;
    *nb = g_slot.alert_btns;
    return 1;
}

void tbx_alert_answer(uint32_t item)
{
    if (tenant_live()) push_evt((uint16_t)TBX_EVT_ALERT, item);
}

/* Sec 13: the asked Standard File dialog (once). */
int tbx_take_sf(int *put, const char **prompt, const char **name)
{
    if (g_slot.sf == 0u || !tenant_live()) return 0;
    *put = g_slot.sf == 2u;
    *prompt = g_slot.sf_prompt;
    *name = g_slot.sf_name;
    return 1;
}

int32_t tbx_sf_attributes(const char *path)
{
    /* DOS 3.30 INT 21h AX=4300h returns attributes in CX, including Hidden.
     * Resolve the name under the same file session that will open it. */
    flair_platform_regs f = {0};
    f.eax = 0x4300u;
    f.edx = (uint32_t)(uintptr_t)path;
    tenant_dos(&f);
    if (f.eflags & 1u) return TBX_ERR_DOS(f.eax & 0xffffu);
    return (int32_t)(f.ecx & 0xffffu);
}

/* Sec 13: the answer. good -> the path (<= TBX_SF_REPLY_BYTES incl. NUL) is
 * copied into the reply buffer validated at the ask; then the push. */
void tbx_sf_answer(int good, const char *path)
{
    uint32_t i = 0u;
    if (g_slot.sf == 0u) return;
    g_slot.sf = 0u;
    if (!tenant_live()) return;
    if (good) {
        volatile char *d = (volatile char *)(uintptr_t)g_slot.sf_reply;
        for (; i + 1u < TBX_SF_REPLY_BYTES && path[i] != '\0'; i++) d[i] = path[i];
        d[i] = '\0';
    }
    push_evt((uint16_t)TBX_EVT_SFREPLY, good ? 1u : 0u);
}

/* Sec 14: the asked track (once), then each sample / the release. */
int tbx_take_track(flair_point_t *from)
{
    if (!g_slot.track || !tenant_live()) { g_slot.track = 0u; return 0; }
    g_slot.track = 0u;
    *from = g_slot.down_where;
    return 1;
}

void tbx_track_push(int up, flair_point_t where)
{
    EventRecord e;
    if (!tenant_live()) return;
    tbx_zero(&e, (uint32_t)sizeof e);
    e.what = (uint16_t)TBX_EVT_TRACK;
    e.message = up ? 1u : 0u;
    e.where = where;
    disk_tenant_event(g_slot.app, &e);
}

/* Sec 15: SETSCROLL moved the bar (once): the pump repaints the chrome. */
int tbx_take_bar_dirty(void)
{
    int d = g_slot.bar_dirty;
    g_slot.bar_dirty = 0u;
    return d;
}

/* ===========================================================================
 * THE FILE COPY ENGINE (spec Sec 16; ). The shell runs the
 * modal box; these do the DOS-handle-API work on the tenant's kernel-owned
 * JFT (g_slot.files, Sec 10) so every handle dies with the tenant.
 * ===========================================================================*/
#include "file_replace.h"
static struct { int32_t src, dst, cfg; uint32_t size, done; int active, committed, closing; flair_file_replace tx; } g_fc = { .src=-1, .dst=-1, .cfg=-1 };
static uint8_t g_fc_buf[TBX_FILECOPY_CHUNK];
static uint8_t g_fc_verify[TBX_FILECOPY_CHUNK];

/* One INT 21h call under the tenant's PSP with the root CWD (tbxf_call's
 * discipline). Returns EAX, or TBX_ERR_DOS(code) on carry. */
static int32_t fc_op(uint32_t ax, uint32_t bx, uint32_t cx, uint32_t dx, uint32_t di)
{
    flair_platform_regs f = { 0 };
    f.eax = ax; f.ebx = bx; f.ecx = cx; f.edx = dx; f.edi=di;
    flair_platform_dos(&g_slot.files,&f);
    return (f.eflags & 1u) ? TBX_ERR_DOS(f.eax & 0xffffu) : (int32_t)f.eax;
}
static int32_t fc_dos(uint32_t ax, uint32_t bx, uint32_t cx, uint32_t dx)
{ return fc_op(ax,bx,cx,dx,0); }

int tbx_take_filecopy(const char **caption, const char **src, const char **dst)
{
    if (!g_slot.fcopy || !tenant_live()) return 0;
    g_slot.fcopy = 0u;
    *caption = g_slot.fc_caption;
    *src = g_slot.fc_src;
    *dst = g_slot.fc_dst;
    return 1;
}

/* A failed CLOSE does not transfer ownership. Retry a transient refusal once;
 * retain the handle for a later cleanup if both attempts fail. Return the
 * first error even when cleanup succeeds, preserving the caller's result. */
static int32_t fc_close_owned(int32_t *handle)
{
    if(*handle<0) return TBX_OK;
    int32_t rc=fc_dos(0x3e00u,(uint32_t)*handle,0,0);
    if(rc>=0) { *handle=-1; return TBX_OK; }
    if(fc_dos(0x3e00u,(uint32_t)*handle,0,0)>=0) *handle=-1;
    return rc;
}
int32_t tbx_fc_rate(void)
{
    static const char key[] = TBX_FILECOPY_RATE_KEY;
    static char cfg[TBX_FILECOPY_CFG_MAX + 1];
    if(g_fc.cfg>=0) {
        int32_t pending=fc_close_owned(&g_fc.cfg);
        if(pending<0) return pending;
    }
    int32_t h = fc_dos(0x3d00u, 0u, 0u, (uint32_t)(uintptr_t)TBX_FILECOPY_CFG_PATH);
    int32_t n, rate = -1;
    if (h < 0) return h;
    g_fc.cfg=h;
    n = fc_dos(0x3f00u, (uint32_t)h, TBX_FILECOPY_CFG_MAX, (uint32_t)(uintptr_t)cfg);
    int32_t cl=fc_close_owned(&g_fc.cfg);
    if (n < 0) return n;
    if (cl < 0) return cl;
    cfg[n] = 0;
    for (int32_t i = 0; i < n && rate < 0; ) {
        uint32_t k = 0u;
        while (key[k] && cfg[i + (int32_t)k] == key[k]) k++;
        if (!key[k]) {
            int32_t j = i + (int32_t)k;
            rate = 0;
            if (cfg[j] < '0' || cfg[j] > '9') return TBX_ERR_BADARG;
            while (cfg[j] >= '0' && cfg[j] <= '9' && rate <= (int32_t)TBX_FILECOPY_RATE_MAX)
                rate = rate * 10 + (cfg[j++] - '0');
        }
        while (i < n && cfg[i] != '\n') i++;   /* next line */
        i++;
    }
    if (rate < (int32_t)TBX_FILECOPY_RATE_MIN || rate > (int32_t)TBX_FILECOPY_RATE_MAX)
        return TBX_ERR_BADARG;
    return rate;
}

int32_t tbx_fc_open(uint32_t *size)
{
    int32_t end;
    if(g_fc.closing) tbx_fc_close();
    if(g_fc.active || g_fc.cfg>=0) return TBX_ERR_BUSY;
    if(!size ||
       flair_platform_path_is_device(g_slot.fc_src) ||
       flair_platform_path_is_device(g_slot.fc_dst)) return TBX_ERR_BADARG;
    g_fc.active=1; g_fc.committed=0;
    g_fc.done = 0u;
    g_fc.src = fc_dos(0x3d00u, 0u, 0u, (uint32_t)(uintptr_t)g_slot.fc_src);
    if (g_fc.src < 0) { int32_t e = g_fc.src; g_fc.src = -1; tbx_fc_close(); return e; }
    /* Compare the resolved volume/directory/slot as well as spelling. This
     * covers every alias DOS accepts, including the bound volume's letter. */
    g_fc.dst=fc_dos(0x3d00u,0,0,flair_file_ptr(g_slot.fc_dst));
    if(g_fc.dst>=0) {
        flair_platform_file_info a,b;
        int same=!flair_platform_file_info_get(&g_slot.files,(uint8_t)g_fc.src,&a) ||
                 !flair_platform_file_info_get(&g_slot.files,(uint8_t)g_fc.dst,&b) ||
                 (a.drive==b.drive && a.directory==b.directory && a.slot==b.slot);
        int32_t cl=fc_dos(0x3e00u,(uint32_t)g_fc.dst,0,0);
        if(cl>=0) g_fc.dst=-1;
        if(same || cl<0) { tbx_fc_close(); return same?TBX_ERR_BADARG:cl; }
    } else {
        int32_t rc=g_fc.dst; g_fc.dst=-1;
        if(rc!=TBX_ERR_DOS(2)) { tbx_fc_close(); return rc; }
    }
    end = fc_dos(0x4202u, (uint32_t)g_fc.src, 0u, 0u);     /* size = seek end */
    if (end < 0 || fc_dos(0x4200u, (uint32_t)g_fc.src, 0u, 0u) < 0) {
        tbx_fc_close();
        return end < 0 ? end : TBX_ERR_BADARG;
    }
    g_fc.size = (uint32_t)end;
    g_fc.dst = flair_file_stage(&g_fc.tx,g_slot.fc_dst,fc_op);
    if (g_fc.dst < 0) { int32_t e = g_fc.dst; g_fc.dst = -1; tbx_fc_close(); return e; }
    *size = g_fc.size;
    return TBX_OK;
}

int32_t tbx_fc_step(uint32_t upto)
{
    int32_t rc;
    if(!g_fc.active) return TBX_ERR_BADARG;
    if(g_fc.committed) return (int32_t)g_fc.done;
    if (upto > g_fc.size) upto = g_fc.size;
    while (g_fc.done < upto) {
        uint32_t want = upto - g_fc.done;
        if (want > TBX_FILECOPY_CHUNK) want = TBX_FILECOPY_CHUNK;
        int32_t got = fc_dos(0x3f00u, (uint32_t)g_fc.src, want, (uint32_t)(uintptr_t)g_fc_buf);
        if (got <= 0) { rc=got<0?got:TBX_ERR_BADARG; goto fail; }
        int32_t put = fc_dos(0x4000u, (uint32_t)g_fc.dst, (uint32_t)got,
                             (uint32_t)(uintptr_t)g_fc_buf);
        if (put != got) { rc=put<0?put:TBX_ERR_DOS(0x1d); goto fail; }
        g_fc.done += (uint32_t)got;
    }
    return (int32_t)g_fc.done;
fail:
    tbx_fc_close();
    return rc;
}

/* Publication is an explicit modal completion, never a progress tick. An
 * empty source otherwise reaches size on the first zero-percent tick. */
int32_t tbx_fc_commit(void)
{
    int32_t rc;
    if(!g_fc.active || g_fc.done!=g_fc.size) return TBX_ERR_BADARG;
    if(g_fc.committed) return (int32_t)g_fc.done;
    {
        rc=fc_dos(0x3e00u,(uint32_t)g_fc.dst,0,0);
        if(rc<0) goto fail;
        g_fc.dst=-1;
        /* Read the closed stage and compare every byte with the source. */
        rc=fc_dos(0x3d00u,0,0,flair_file_ptr(g_fc.tx.stage));
        if(rc<0) goto fail;
        g_fc.dst=rc;
        rc=fc_dos(0x4200u,(uint32_t)g_fc.src,0,0);
        if(rc<0) goto fail;
        for(uint32_t checked=0;checked<g_fc.size;) {
            uint32_t want=g_fc.size-checked;
            if(want>TBX_FILECOPY_CHUNK) want=TBX_FILECOPY_CHUNK;
            int32_t got=fc_dos(0x3f00u,(uint32_t)g_fc.src,want,flair_file_ptr(g_fc_buf));
            if(got<=0 || (uint32_t)got>want) { rc=got<0?got:TBX_ERR_BADARG; goto fail; }
            uint32_t read=0;
            while(read<(uint32_t)got) {
                int32_t n=fc_dos(0x3f00u,(uint32_t)g_fc.dst,(uint32_t)got-read,flair_file_ptr(g_fc_verify+read));
                if(n<=0 || (uint32_t)n>(uint32_t)got-read) { rc=n<0?n:TBX_ERR_BADARG; goto fail; }
                read+=(uint32_t)n;
            }
            for(uint32_t i=0;i<(uint32_t)got;i++) if(g_fc_buf[i]!=g_fc_verify[i]) { rc=TBX_ERR_DOS(0x1d); goto fail; }
            checked+=(uint32_t)got;
        }
        rc=fc_dos(0x3e00u,(uint32_t)g_fc.src,0,0);
        if(rc<0) goto fail;
        g_fc.src=-1;
        rc=fc_dos(0x3e00u,(uint32_t)g_fc.dst,0,0);
        if(rc<0) goto fail;
        g_fc.dst=-1;
        uint16_t cleanup=0;
        uint16_t error=flair_platform_file_replace(&g_slot.files,g_fc.tx.stage,g_slot.fc_dst,&cleanup);
        rc=error ? TBX_ERR_DOS(error) : TBX_OK;
        if(rc==TBX_ERR_DOS(2))
            rc=fc_op(0x5600,0,0,flair_file_ptr(g_fc.tx.stage),flair_file_ptr(g_slot.fc_dst));
        if(rc<0) goto fail;
        g_fc.tx.staged=0; /* Adopted: never unlink after commit. */
        g_fc.committed=1;
    }
    return (int32_t)g_fc.done;
fail:
    tbx_fc_close();
    return rc;
}

int32_t tbx_fc_close(void)
{
    g_fc.closing=1;
    int32_t src=fc_close_owned(&g_fc.src);
    int32_t dst=fc_close_owned(&g_fc.dst);
    int32_t cfg=fc_close_owned(&g_fc.cfg);
    if(g_fc.src>=0 || g_fc.dst>=0 || g_fc.cfg>=0) {
        g_fc.active=1;
        if(g_fc.src>=0) return src;
        if(g_fc.dst>=0) return dst;
        return cfg;
    }
    flair_file_discard(&g_fc.tx,fc_op);
    if(g_fc.tx.staged) { g_fc.active=1; return TBX_ERR_BUSY; }
    g_fc.active=g_fc.closing=0;
    return TBX_OK;
}

static void fc_files_reaped(void)
{
    /* The binding has reclaimed the tenant JFT. Do not carry those numeric
     * handles into a new tenant; only the owned stage name may need cleanup. */
    g_fc.src=g_fc.dst=g_fc.cfg=-1;
    tbx_fc_close();
}

void tbx_filecopy_answer(int32_t result)
{
    if (tenant_live()) push_evt((uint16_t)TBX_EVT_FILECOPY, (uint32_t)result);
}

int tbx_reap(void)
{
    if (g_slot.block == 0 || g_slot.in_call) return 0;

    if (g_slot.app == (FlairApp *)0) {
        /* The entry returned (or crashed) without registering: nothing was
         * installed; the code block is the only thing to return. Not a
         * watchdog -- the tenant already gave the CPU back (BC-4). */
        if (g_slot.crashed) {
            finish("crash", -1);
            return -1;
        } else {
            tputs("TENANT-UNREGISTERED name=");
            tputs(g_slot.file);
            tputs("\n");
            flair_free(g_host.master, FLAIR_CLASS_GENERAL, g_slot.block);
            slot_clear();
            return -2;
        }
        return 0;
    }
    if (g_slot.torn_down) {                 /* close box ran terminate already */
        finish("close", 0);
        return 1;
    }
    if (g_slot.crashed) {                   /* death: never close, never re-enter */
        FlairProcess_kill(g_host.list, g_host.wm, g_host.master, g_slot.app);
        finish("crash", -1);
        return -1;
    }
    if (g_slot.exit_req) {
        int32_t rc = g_slot.exit_rc;
        FlairProcess_terminate(g_host.list, g_host.wm, g_host.master,
                               g_slot.app);
        finish("exit", rc);
        return 1;
    }
    return 0;
}

void tbx_fault_triage(uint32_t vector, uint32_t eip)
{
    uint32_t lo, hi;
    if (!g_slot.in_call || g_slot.block == 0) return;   /* not tenant code */
    lo = g_slot.plan.load_base;
    hi = lo + g_slot.plan.module_len;
    if (eip < lo || eip >= hi) return;   /* a kernel fault during a trap: HALT */
    tputs("TENANT-CRASH vec=");
    tputu(vector);
    tputs(" eip=+0x");
    tputx(eip - lo, 4);
    tputs("\n");
    flair_platform_tenant_abort();                  /* unwinds to run_tenant; noreturn */
}
