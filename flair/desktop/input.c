/* Extracted production input; reference: legacy-final kmain.c. */
#include "desktop_internal.h"
#include "dos_input.h"

void flair_consumed_key(uint8_t sc)
{
    (void)kbd_translate(&g_flair_consumed_keys, sc);
}

volatile uint32_t g_flair_mouse_activity;

int g_flair_cursor_visible;

int g_flair_cursor_x;

int g_flair_cursor_y;

static void kbd_post_byte(uint8_t sc)
{
    flair_raw_event_t raw;
    raw.kind = (uint32_t)FLAIR_RAW_KEYBOARD;
    raw.tick = flair_tick_count();
    raw.payload = (uint32_t)sc;
    (void)flair_raw_post(&g_flair_kbd_ring, &raw);
}

static int mouse_post_raw(int dx, int dy, uint8_t buttons)
{
    flair_raw_event_t raw;
    raw.kind = (uint32_t)FLAIR_RAW_MOUSE;
    raw.tick = flair_tick_count();
    raw.payload = mouse_pack_raw_payload(dx, dy, buttons);
    return flair_raw_post(&g_flair_kbd_ring, &raw);
}

/* A DOS program owns input: only the state the desktop resumes with is kept
 * (dos_input.h). */
static dos_input_t g_dos_input;

/* Both run with interrupts off, around a change of input owner. */
void flair_live_dos_input_begin(const kbd_state_t *keys)
{
    dos_input_begin(&g_dos_input, keys->caps_down);
}

/* Cooked, not dropped: the Event Manager keeps its modifier state. */
static void drain_queued(void)
{
    uint32_t end = g_flair_kbd_ring.head;
    EventRecord ignored;
    while (g_flair_kbd_ring.tail != end)
        (void)GetNextEvent(&g_flair_kbd_ring, 0u, &ignored);
}

/* Cook the events queued before the DOS program, then what its session did
 * to the modifiers and the buttons, delivering none of it. */
void flair_live_dos_input_end(void)
{
    uint8_t bytes[DOS_INPUT_REPLAY_MAX];
    unsigned n = dos_input_replay(&g_dos_input, bytes);
    drain_queued();
    for (unsigned i = 0u; i < n; i++) kbd_post_byte(bytes[i]);
    if (g_dos_input.buttons_seen)
        mouse_post_raw(0, 0, g_dos_input.buttons);
    drain_queued();
}

__attribute__((unused))
void flair_live_kbd_post(uint8_t sc)
{
    if (kbd_input_owner() == KBD_OWNER_DOS) dos_input_key(&g_dos_input, sc);
    else kbd_post_byte(sc);
}

__attribute__((unused))
void flair_live_mouse_post(int dx, int dy, uint8_t buttons)
{
    if (kbd_input_owner() == KBD_OWNER_DOS) dos_input_mouse(&g_dos_input, buttons);
    else if (mouse_post_raw(dx, dy, buttons)) g_flair_mouse_activity++;
}

void flair_live_yield(void)
{
    __asm__ __volatile__("hlt");
}

void flair_live_emit_evt(const EventRecord *ev)
{
    serial_puts("FLAIR-EVT what=");
    serial_putu((uint32_t)ev->what);
    serial_puts(" where=");
    serial_puti((int32_t)ev->where.h);
    serial_putc(',');
    serial_puti((int32_t)ev->where.v);
    serial_puts(" msg=");
    serial_puthex32(ev->message & 0xFFFFu);
    serial_putc('\n');
}

void flair_live_cursor_track(const EventRecord *ev)
{
    int x;
    int y;
    if (g_flair_mouse_activity == 0u) return;
    x = (int)ev->where.h;
    y = (int)ev->where.v;
    if (!g_flair_cursor_visible) {
        flair_cursor_show(x, y);
        g_flair_cursor_visible = 1;
    } else {
        if (x == g_flair_cursor_x && y == g_flair_cursor_y) return;
        flair_cursor_move(x, y);
    }
    g_flair_cursor_x = x;
    g_flair_cursor_y = y;
    serial_puts("FLAIR-CURSOR x=");
    serial_puti((int32_t)x);
    serial_puts(" y=");
    serial_puti((int32_t)y);
    serial_putc('\n');
}
