/*
 * sdk/rt/tbx.h -- the C binding to the Initech Toolbox Gate (INT 81h):
 * what a disk-launched application written in C includes (THE ARTIFACT).
 *
 * bead: initech-w96l (I123 P1b -- the general part: a C application can be a
 *       disk tenant; reused by every later C application, InitechWord next).
 * Ref:  sdk/include/toolbox_gate.h -- THE locked ABI; every number below is its
 *         (the vector, the AX codes, the argument order and arity, the
 *         FlairTenantRec, the flat FlairEvent, the colour tokens, the MenuBar
 *         record layouts -- _Static_assert-pinned in tbx_rt.c);
 *       os/apps/tenantfx.asm (the hand-assembled fixture this generalizes:
 *         the same record, the same push-callback model);
 *       spec/event_model.h (the Event Manager codes; MTE Table 2-1);
 *       ADR-0003-AMENDMENT-DEC-08a (the InitechMZ flat-32 container; the
 *         Makefile's tenant-exe-rules links, relocates and wraps it);
 *       ADR-0013 Sec 3.4 (yield-is-return: the app NEVER loops waiting for
 *         events; the kernel calls tbx_app_event and the return is the yield).
 *
 * THE SHAPE OF AN APPLICATION (the C counterpart of tenantfx.asm):
 *
 *     const char tbx_app_name[] = "MYAPP";      at most 11 chars (spec Sec 5)
 *     int  tbx_app_main(void)    the entry: tbx_register(), SETMBAR, a window,
 *                                then RETURN (the app stays resident)
 *     void tbx_app_event(const tbx_event_t *ev)
 *                                every event, pushed by the kernel; RETURN to
 *                                yield. updateEvt: repaint the window whose
 *                                token (NEWWINDOW's 1..TBX_TENANT_WINDOWS,
 *                                creation order) is the Message, never a
 *                                resident pointer (IM I-59, MTE p. 2-7: the message
 *                                names the window; initech-3zcsf).
 *                                keyDown/mouseDown:
 *                                act and draw (the pump presents what a tenant
 *                                drew once it returns -- bead initech-8zii).
 *                                TBX_EVT_MENU: Message = (menuID<<16)|item.
 *
 * DRAWING MEMORY. The kernel validates drawing/menu/registration pointers
 * against the LOADED MODULE (spec Sec 5/Sec 7: the record, the event
 * buffer, a string to draw, a MenuBar graph). Code, constants and initialised
 * data are in the module; zero-filled data (.bss, the InitechMZ e_minalloc
 * area) is NOT. So a buffer the app fills at run time and then passes to
 * tbx_draw_text / tbx_draw_cells must be declared TBX_IN_IMAGE; big private
 * state (a worksheet store) belongs in .bss, which costs no file bytes.
 * File/scrap/clock transports instead accept module/BSS storage (see below);
 * automatic shared-stack objects are refused by both validation paths.
 *
 * Freestanding C (no libc; tbx_rt.c supplies memcpy/memset/memmove/memcmp,
 * which the compiler may call for struct copies). ASCII-clean (Rule 12).
 */
#ifndef INITECH_APPS_TBX_H
#define INITECH_APPS_TBX_H

#include <stdint.h>
#include "toolbox_gate.h"
#include "event_model.h"
#include "cpanels_record.h"

/* A writable object the Toolbox may read: forced into the loaded module. */
#define TBX_IN_IMAGE __attribute__((section(".data")))

/* The flat FlairEvent (spec Sec 6): six int32 scalars at the locked offsets. */
typedef struct tbx_event {
    int32_t what;        /* FLAIR_EVBUF_WHAT_OFF   0 */
    int32_t message;     /* FLAIR_EVBUF_MSG_OFF    4 */
    int32_t modifiers;   /* FLAIR_EVBUF_MODS_OFF   8 */
    int32_t when;        /* FLAIR_EVBUF_WHEN_OFF  12 */
    int32_t whereh;      /* FLAIR_EVBUF_WHEREH_OFF 16 (GLOBAL coordinates) */
    int32_t wherev;      /* FLAIR_EVBUF_WHEREV_OFF 20 */
} tbx_event_t;

/* The MenuBar resource (spec Sec 9 = os/flair/menu.h Sec 3, i386 layout). */
typedef struct tbx_menuitem {
    const char *text;
    uint8_t     mark, cmd_char, style, enabled, is_divider;
    uint8_t     pad[3];
} tbx_menuitem_t;

typedef struct tbx_menuinfo {
    int16_t               menu_id;
    int16_t               pad;
    const char           *title;
    const tbx_menuitem_t *items;
    uint16_t              n_items;
    int16_t               menu_width;   /* a kernel cache: author 0 */
} tbx_menuinfo_t;

typedef struct tbx_menubar {
    const tbx_menuinfo_t *menus;
    uint16_t              n_menus;
    uint8_t               has_apple, pad;
} tbx_menubar_t;

/* Registration record: native i386 pointers, locked gate field order. */
typedef struct tbx_rec {
    uint32_t tag;
    const char *name;
    const void *image_base;
    const void *image_len; /* absolute linker length, not a relocated pointer */
    tbx_event_t *evbuf;
    void (*proc)(void);
} tbx_rec_t;
/* DOS DTA payload; packed because time/date/size start at odd offsets. */
typedef struct __attribute__((packed)) tbx_find_rec {
    uint8_t attr;
    uint16_t time, date;
    uint32_t size;
    char name[13];
} tbx_find_rec_t;

/* (menuID << 16) | item -- the TBX_EVT_MENU Message (spec Sec 6a). */
#define TBX_MENU_WORD(id, item) ((int32_t)(((uint32_t)(id) << 16) | (uint32_t)(item)))

/* ---- the application provides --------------------------------------- */
extern const char tbx_app_name[];
int  tbx_app_main(void);
void tbx_app_event(const tbx_event_t *ev);

/* ---- the Toolbox (tbx_rt.c) -------------------------------------------
 * Each returns the gate's EAX: >= 0 success (NEWWINDOW: the window token),
 * negative TBX_ERR_* (spec Sec 4) -- a refused call never kills the app. */
int32_t tbx_register(void);
int32_t tbx_new_window(int32_t l, int32_t t, int32_t r, int32_t b, int32_t go_away);
int32_t tbx_set_wtitle(int32_t win, const char *title);
/* (top << 16) | left of the window's content, GLOBAL: a mouseDown at
 * (whereh, wherev) is content-local (whereh - left, wherev - top). The
 * NEWWINDOW go_away argument may carry TBX_WDEF_RDOC (the rounded desk-
 * accessory window). Spec Sec 3; bead initech-tdnl.17. */
int32_t tbx_content_origin(int32_t win);
/* (height << 16) | width of the window's content in pixels -- its portRect
 * now; read it on every updateEvt, the shell may have grown or shrunk the
 * window since (spec Sec 3 CONTENT_SIZE; bead initech-89rc). */
int32_t tbx_content_size(int32_t win);
int32_t tbx_draw_text(int32_t win, int32_t x, int32_t y, const char *s,
                      uint32_t fg, uint32_t bg);
int32_t tbx_fill_rect(int32_t win, int32_t l, int32_t t, int32_t r, int32_t b,
                      uint32_t color);
/* fg = a colour token, optionally | TBX_TEXT_FACE(bold 1 / italic 2 /
 * underline 4) -- the cells keep their 8-px grid (spec Sec 7a STYLE, bead
 * initech-jojk). */
int32_t tbx_draw_cells(int32_t win, int32_t x, int32_t y, const char *s,
                       uint32_t fg, uint32_t bg);
int32_t tbx_set_mbar(const tbx_menubar_t *bar);
int32_t tbx_draw_menubar(void);
int32_t tbx_exit(int32_t rc);
int32_t tbx_quit_reply(uint32_t state);

/* Files: spec Sec 10 (initech-tdnl.91). Buffers must be static module/BSS
 * storage; automatic buffers are on the shared kernel stack and are refused.
 * Paths resolve from the data root; errors are TBX_ERR_* / TBX_ERR_DOS(code). */
int32_t tbx_file_create(const char *path);
int32_t tbx_file_open(const char *path, uint32_t mode);
int32_t tbx_file_read(int32_t handle, void *buffer, uint32_t count);
int32_t tbx_file_write(int32_t handle, const void *buffer, uint32_t count);
int32_t tbx_file_seek(int32_t handle, int32_t delta, uint32_t origin);
int32_t tbx_file_close(int32_t handle);
int32_t tbx_file_delete(const char *path);
/* RENAME: spec Sec 10b (initech-mcep), DOS 3.3 AH=56h -- refuses an existing
 * target (TBX_ERR_DOS(5)). A document save uses tbx_file_save (tbx_save.h),
 * never CREATE over the old file. */
int32_t tbx_file_rename(const char *old_path, const char *new_path);
/* CREATE_NEW: spec Sec 10b, DOS 3.3 AH=5Bh -- an existing file is
 * TBX_ERR_DOS(0x50) and is never truncated. */
int32_t tbx_file_create_new(const char *path);
/* Both files must exist and be closed, in the same directory and volume.
 * Success adopts the stage; never delete it after success. Reported errors
 * preserve the previous destination. This is not a crash-atomicity promise. */
int32_t tbx_file_replace(const char *staged_path, const char *dest_path);
/* The directory: spec Sec 10a (initech-qvgd). FIND writes up to `max`
 * TBX_FIND_REC_BYTES records (attr, DOS time, DOS date, size, 8.3 name) of the
 * entries matching `pattern` (e.g. "DOCS\\*.*") under `attr` into `recs`
 * (static module/BSS storage) and returns how many. Pass
 * TBX_FIND_REPORT_OVERFLOW in attr to receive TBX_ERR_OVERFLOW if another
 * match exists beyond max. DISK_FREE returns the
 * data volume's free bytes (INT 21h AH=36h). */
int32_t tbx_file_find(const char *pattern, uint32_t attr, void *recs, uint32_t max);
int32_t tbx_disk_free(void);
/* Drive used by unqualified file paths in the registered session.
 * IBM DOS 3.30 AH=19h numbering (A=0, C=2). Requires a live registration. */
int32_t tbx_file_drive(void);
/* TBX_CLOCK mode 0 (spec/cp_dialog.h, R4.5): the DOS date and time into
 * `t`, a cp_time_t (spec/cpanels_record.h) in module/BSS storage. */


/* The alert: spec Sec 11 (initech-fvnj). Lines of `text` are separated by
 * '\r'; `cancel` / `other` may be 0. Returns 0 when the alert is ASKED for;
 * the answer arrives later as a TBX_EVT_ALERT event (Message = 1 default,
 * 2 cancel, 3 other). A window made with go_away == TBX_GOAWAY_ASK reports
 * its close box as a TBX_EVT_GOAWAY event instead of being closed. */
int32_t tbx_alert(const char *text, const char *def, const char *cancel,
                  const char *other);

/* InitechText's platform services (bead initech-tdnl.16; spec Sec 12-15).
 * The Scrap: put replaces the desk scrap's TEXT (ZeroScrap + PutScrap); get
 * copies it (buf 0: the length only) or answers TBX_ERR_NOTYPE. Standard File:
 * ASKED here, ANSWERED by a TBX_EVT_SFREPLY event (Message 1: `reply`, which
 * must be TBX_SF_REPLY_BYTES of module/BSS storage, holds the DOS path).
 * tbx_track_mouse: inside a mouseDown, asks the shell to follow the pointer
 * (TBX_EVT_TRACK events, Message 0 moved / 1 released). The vertical bar:
 * set the document height + value, read the value back after an updateEvt.
 * tbx_global_to_local: the IM Point (v << 16 | h) in content coordinates. */
int32_t tbx_scrap_put(const void *buf, uint32_t len);
int32_t tbx_scrap_get(void *buf, uint32_t bufsz);
int32_t tbx_sf_getfile(char *reply);
int32_t tbx_sf_putfile(const char *prompt, const char *name, char *reply);
int32_t tbx_track_mouse(void);
int32_t tbx_set_scroll(int32_t win, int32_t content_len, int32_t value);
int32_t tbx_get_scroll(int32_t win);
int32_t tbx_global_to_local(int32_t win, int32_t h, int32_t v);
/* The FILE COPY box: spec Sec 16 (initech-bf2). Asks the shell to copy
 * `src` to a new `dst` (data-volume paths) under the modal FILE COPY box
 * captioned `caption`, its Platinum bar filling at PROGRESS_BAR_RATE from
 * APPS\MICHAEL.CFG. Returns 0 when ASKED; the result arrives later as a
 * TBX_EVT_FILECOPY event (Message = bytes copied, or a negative error). */
int32_t tbx_file_copy(const char *caption, const char *src, const char *dst);

/* Existing Control Panels transports (cp_dialog.h); no new trap codes.
 * CLOCK has one canonical binding with both read and set modes. */
int32_t tbx_clock(uint32_t mode, cp_time_t *time);
int32_t tbx_get_clock(void *time); /* compatibility alias: CLOCK read mode */
int32_t tbx_settings(uint32_t mode, uint8_t record[CP_RECORD_BYTES]);
int32_t tbx_memory(uint32_t out[4]);
int32_t tbx_beep(void);
int32_t tbx_dialog(int32_t win, const cp_item_t *items, uint32_t n,
                   uint32_t def, uint32_t cancel, const tbx_event_t *event);

/* The raw trap: AX = code, `argc` dwords pushed cdecl (args[0] lowest).
 * tbx_rt.c's asm reads its three arguments from the stack and returns with a
 * plain RET, so the declaration pins cdecl (caller pops) and regparm(0) (no
 * register arguments) explicitly: a tenant built with the register/callee-
 * pops convention (123.EXE: -mregparm=3 -mrtd, bead initech-f5wr) still calls
 * it cdecl. Both are the i386 defaults, so a default-ABI tenant compiles to
 * the same bytes; the x86-64 host mocks (test-i123-quit, test-itext-route)
 * see no attribute. */
#if defined(__i386__)
#define TBX_TRAP_ABI __attribute__((cdecl, regparm(0)))
#else
#define TBX_TRAP_ABI
#endif
TBX_TRAP_ABI int32_t tbx_trap(uint32_t code, uint32_t argc, const uint32_t *args);

#endif /* INITECH_APPS_TBX_H */
