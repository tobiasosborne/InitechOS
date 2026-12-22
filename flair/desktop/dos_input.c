/* Desktop input state across a DOS program (dos_input.h). */
#include "dos_input.h"

/* Scan code set 1, IBM PC AT Technical Reference, keyboard appendix: left
 * and right Shift, Ctrl, Alt, Caps Lock. E0 selects right Ctrl and Alt; E0
 * with a Shift code is a fake shift, which the cook swallows. */
static const uint8_t modifier[5] = { 0x2Au, 0x36u, 0x1Du, 0x38u, 0x3Au };
enum { CAPS = 4 };

void dos_input_begin(dos_input_t *s, int caps_down)
{
    uint8_t *p = (uint8_t *)s;
    for (unsigned i = 0u; i < sizeof *s; i++) p[i] = 0u;
    s->caps_down = caps_down != 0;
}

void dos_input_key(dos_input_t *s, uint8_t byte)
{
    unsigned ext;
    if (s->skip) { s->skip--; return; }
    if (byte == 0xE1u) { s->skip = 2u; s->ext = 0u; return; }  /* Pause */
    if (byte == 0xE0u) { s->ext = 1u; return; }
    ext = s->ext;
    s->ext = 0u;
    for (unsigned i = 0u; i < 5u; i++) {
        if ((byte & 0x7Fu) != modifier[i]) continue;
        if (ext && i != 2u && i != 3u) return;
        s->last[ext][i] = byte;
        if (i == CAPS) {
            if (byte & 0x80u) s->caps_down = 0u;
            else if (!s->caps_down) { s->caps_down = 1u; s->caps_presses ^= 1u; }
        }
        return;
    }
}

void dos_input_mouse(dos_input_t *s, uint8_t buttons)
{
    s->buttons_seen = 1u;
    s->buttons = buttons;
}

unsigned dos_input_replay(const dos_input_t *s, uint8_t *bytes)
{
    unsigned n = 0u;
    for (unsigned ext = 0u; ext < 2u; ext++)
        for (unsigned i = 0u; i < CAPS; i++) {
            if (!s->last[ext][i]) continue;
            if (ext) bytes[n++] = 0xE0u;
            bytes[n++] = s->last[ext][i];
        }
    if (s->last[0][CAPS]) {
        /* Caps Lock latches on each press after a release: one press for an
         * odd count, two to end held on an even one. */
        unsigned presses = s->caps_presses ? 1u : s->caps_down ? 2u : 0u;
        bytes[n++] = 0xBAu;
        while (presses--) {
            bytes[n++] = 0x3Au;
            if (presses || !s->caps_down) bytes[n++] = 0xBAu;
        }
    }
    return n;
}
