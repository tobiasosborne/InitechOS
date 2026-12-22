/* The desktop's keyboard and button state after a DOS program (dos_input.h,
 * initech-ut5oi). Reference: the real Event Manager (event.c) cooking every
 * byte of the session as it arrives, so that its ring never fills. The state
 * replayed from dos_input must leave the same modifiers, whatever was typed.
 * Sessions are random physical keyboards: keys held, repeated and released,
 * from a fixed seed; most are longer than the 256-event ring. */
#include <stdio.h>
#include "event.h"
#include "dos_input.h"
#include "test_assert.h"
TEST_HARNESS();

static flair_raw_ring_t ring;
static uint32_t seed = 19920301u;
static unsigned pick(unsigned n)
{
    seed = seed * 1103515245u + 12345u;
    return (seed >> 16) % n;
}
static void post(uint32_t kind, uint32_t payload)
{
    flair_raw_event_t raw = { .kind = kind, .tick = 0u, .payload = payload };
    EventRecord ignored;
    (void)flair_raw_post(&ring, &raw);
    (void)GetNextEvent(&ring, 0u, &ignored);
}
/* What the Finder would see: the next plain A, and its modifiers. */
static uint32_t probe(void)
{
    flair_raw_event_t raw = { .kind = FLAIR_RAW_KEYBOARD, .tick = 0u, .payload = 0x1Eu };
    EventRecord ev;
    (void)flair_raw_post(&ring, &raw);
    (void)GetNextEvent(&ring, 0xFFFFu, &ev);
    return ev.message << 16 | ev.modifiers;
}
/* Modifiers, plain keys, E0 keys and a fake shift, as they leave the port. */
static const struct { uint8_t ext, code; } keys[] = {
    {0,0x2A},{0,0x36},{0,0x1D},{0,0x38},{0,0x3A},{1,0x1D},{1,0x38},
    {0,0x1E},{0,0x30},{0,0x1C},{1,0x48},{1,0x2A}
};
enum { KEYS = sizeof keys / sizeof *keys, LONGEST = 1500 };
static uint8_t before[8], session[LONGEST * 3];
static unsigned key_bytes(uint8_t *to, unsigned k, int down)
{
    unsigned n = 0;
    if (keys[k].ext) to[n++] = 0xE0u;
    to[n++] = (uint8_t)(keys[k].code | (down ? 0u : 0x80u));
    return n;
}
int main(void)
{
    static const uint8_t pause[6] = { 0xE1, 0x1D, 0x45, 0xE1, 0x9D, 0xC5 };
    unsigned longest = 0, shifted = 0, locked = 0;
    for (unsigned run = 0; run < 400; run++) {
        int held[KEYS] = { 0 };
        unsigned nb = 0, n = 0, events = 20u + pick(LONGEST - 20u), buttons = 0;
        /* One key may already be down when the program starts. */
        if (pick(2)) { unsigned k = pick(7); held[k] = 1; nb = key_bytes(before, k, 1); }
        dos_input_t s;
        dos_input_begin(&s, held[4]);
        for (unsigned e = 0; e < events && n + 6 < sizeof session; e++) {
            unsigned k = pick(KEYS);
            if (!pick(200)) { for (unsigned i = 0; i < 6; i++) session[n++] = pause[i]; continue; }
            int down = held[k] ? pick(3) == 0 : 1;   /* a make while held is a repeat */
            n += key_bytes(session + n, k, down);
            held[k] = down;
        }
        if (n > longest) longest = n;

        flair_event_init(&ring);
        for (unsigned i = 0; i < nb; i++) post(FLAIR_RAW_KEYBOARD, before[i]);
        for (unsigned i = 0; i < n; i++) post(FLAIR_RAW_KEYBOARD, session[i]);
        buttons = pick(2);
        post(FLAIR_RAW_MOUSE, buttons);
        uint32_t want = probe();

        flair_event_init(&ring);
        for (unsigned i = 0; i < nb; i++) post(FLAIR_RAW_KEYBOARD, before[i]);
        for (unsigned i = 0; i < n; i++) dos_input_key(&s, session[i]);
        for (unsigned i = 0; i < 1000; i++) dos_input_mouse(&s, (uint8_t)(i & 1u));
        dos_input_mouse(&s, (uint8_t)buttons);
        uint8_t bytes[DOS_INPUT_REPLAY_MAX];
        unsigned m = dos_input_replay(&s, bytes);
        CHECK(m <= DOS_INPUT_REPLAY_MAX, "the replay fits its buffer");
        for (unsigned i = 0; i < m; i++) post(FLAIR_RAW_KEYBOARD, bytes[i]);
        if (s.buttons_seen) post(FLAIR_RAW_MOUSE, s.buttons);
        uint32_t got = probe();
        if (got != want) printf("run %u: %u bytes, want %08X, got %08X\n", run, n, want, got);
        CHECK(got == want, "the desktop resumes with the keyboard as it is");
        shifted += (want & FLAIR_EVT_MOD_SHIFT_KEY) != 0;
        locked += (want & FLAIR_EVT_MOD_ALPHA_LOCK) != 0;
        if (g_fails) break;
    }
    CHECK(longest > 256u && shifted > 20u && shifted < 380u && locked > 20u && locked < 380u,
          "the sessions are longer than the ring and end in both states");
    return TEST_SUMMARY("dos-input");
}
