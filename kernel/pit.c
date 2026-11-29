/* pit.c -- Intel 8254 PIT channel 0 tick. See pit.h for citations.
 *
 * beads: initech-3rs.
 * Ref:   Intel 8254 datasheet (channel 0 -> IRQ0; cmd port 0x43, ch0 data port
 *        0x40; mode byte 0x36 = ch0/lohi/mode3/binary; divisor written LSB then
 *        MSB; input clock 1.193182 MHz; divisor 0 == 65536); Intel 8259A EOI
 *        (OCW2 0x20 -> master cmd port 0x20). CLAUDE.md, The constitution, The constitution,
 *        The constitution.
 *
 * pit_divisor_for_hz is PURE (host-tested); pit_init/pit_irq_handler/pit_ticks
 * are kernel-only.
 */

#include "pit.h"
#include "io.h"

/* 8254 ports (8254 datasheet; standard ISA). */
#define PIT_CH0_DATA  0x40u   /* channel 0 counter data port      */
#define PIT_CMD       0x43u   /* mode/command register            */

/* Mode byte: channel 0 (bits 7:6 = 00), access lo/hi (bits 5:4 = 11), mode 3
 * square wave (bits 3:1 = 011), binary (bit 0 = 0) -> 0x36. Ref: 8254 Table. */
#define PIT_MODE_CH0_LOHI_M3  0x36u

/* 8259A master command port + non-specific EOI. Ref: 8259A datasheet. */
#define PIC1_CMD  0x20u
#define PIC_EOI   0x20u

uint16_t pit_divisor_for_hz(uint32_t target_hz)
{
    if (target_hz == 0u) {
        return 0u;   /* 8254: divisor 0 == 65536 (slowest, ~18.2 Hz) */
    }
    /* Round to nearest: (input + hz/2) / hz. PIT_INPUT_HZ fits in 32 bits and
     * target_hz >= 1, so no overflow for the +hz/2 nudge. */
    uint32_t div = (PIT_INPUT_HZ + target_hz / 2u) / target_hz;
    if (div >= 65536u) {
        return 0u;   /* too large for the 16-bit counter -> 65536 sentinel */
    }
    if (div == 0u) {
        div = 1u;    /* defensive: never write a 0 divisor for a fast target */
    }
    return (uint16_t)div;
}

/* The monotonic tick counter. volatile: the IRQ0 handler writes it, the
 * cooperative loop reads it; the compiler must not cache either side. */
static volatile uint32_t g_ticks;

/* Optional per-tick hook (ADR-0006 E-D3a / FO-4). DEFAULT NULL: pit_irq_handler
 * is byte-identical to the legacy increment+EOI for every kernel that never
 * calls pit_set_tick_hook(), so pit.o stays shared across all kernels with no
 * behavioural change (CLAUDE.md, The constitution). Only the FLAIR-live kernel installs a
 * non-NULL hook (flair_tick_advance). file-static; written once from task
 * context BEFORE `sti`, read in ISR context -- no concurrency (the hook is set
 * while IRQs are masked, then never changed). */
static void (*g_tick_hook)(void) = 0;

void pit_set_tick_hook(void (*fn)(void))
{
    g_tick_hook = fn;
}

void pit_init(void)
{
    g_ticks = 0u;

    uint16_t div = pit_divisor_for_hz(PIT_TICK_HZ);

    /* Mode byte, then divisor LSB then MSB (lo/hi access mode). Ref: 8254. */
    outb(PIT_CMD, PIT_MODE_CH0_LOHI_M3);
    outb(PIT_CH0_DATA, (uint8_t)(div & 0xFFu));
    outb(PIT_CH0_DATA, (uint8_t)((div >> 8) & 0xFFu));
}


/* PC speaker beep (BEL on CON). The AT BIOS teletype sounds BEL through
 * timer channel 2 at count 1331 (896 Hz), gated by port 61h bits 0 and 1,
 * for about half a second. The tone runs on its own; the tick turns it off,
 * so CON output does not wait. Ref: IBM PC AT Technical Reference, BIOS
 * WRITE_TTY/BEEP; 8254 datasheet (channel 2 data 42h, command 43h). */
#define PIT_CH2_DATA        0x42u
#define PIT_MODE_CH2_LOHI_M3 0xB6u
#define PIT_BEEP_COUNT      1331u
#define PIT_BEEP_TICKS      48u     /* 0.48 s at PIT_TICK_HZ */
#define SPEAKER_PORT        0x61u
#define SPEAKER_GATES       0x03u   /* timer 2 gate | speaker data */
static volatile uint32_t g_beep_until;
static volatile uint8_t g_beeping;

void pit_speaker_beep(void)
{
    outb(PIT_CMD, PIT_MODE_CH2_LOHI_M3);
    outb(PIT_CH2_DATA, (uint8_t)(PIT_BEEP_COUNT & 0xFFu));
    outb(PIT_CH2_DATA, (uint8_t)(PIT_BEEP_COUNT >> 8));
    g_beep_until = g_ticks + PIT_BEEP_TICKS;
    g_beeping = 1u;
    outb(SPEAKER_PORT, (uint8_t)(inb(SPEAKER_PORT) | SPEAKER_GATES));
}

void pit_irq_handler(void)
{
    g_ticks++;
    if (g_beeping && (int32_t)(g_ticks - g_beep_until) >= 0) {
        g_beeping = 0u;
        outb(SPEAKER_PORT, (uint8_t)(inb(SPEAKER_PORT) & ~SPEAKER_GATES));
    }


    /* FLAIR live event loop tick hook (ADR-0006 E-D3a / FO-4): invoked AFTER
     * g_ticks++ (and the mutant blocks above) and BEFORE the PIC EOI below,
     * iff a non-NULL hook was installed via pit_set_tick_hook(). DEFAULT NULL,
     * so every kernel that does not install a hook runs the IDENTICAL legacy
     * increment+EOI path (The constitution byte-stability of all pit.o-linking kernels).
     * The FLAIR-live kernel installs flair_tick_advance() here -- ISR-enqueue-
     * only minimum (a single volatile counter increment; ADR-0004 D-4). */
    if (g_tick_hook) {
        g_tick_hook();
    }

    /* End-of-interrupt to the master 8259A (OCW2 non-specific EOI). */
    outb(PIC1_CMD, PIC_EOI);
}

uint32_t pit_ticks(void)
{
    return g_ticks;
}
