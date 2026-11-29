/* Linked only into the scratch image by run.sh. The existing resident
 * prompt still handles Enter, ordinary input and all DOS disk services.
 * The external harness drives Ctrl-T (text), Ctrl-G (graphics), Ctrl-U
 * (sample the timer). This file implements one switch per keystroke. */
#include "boot_info.h"
#include "console.h"
#include "mouse.h"
#include "pic.h"
#include "pit.h"

extern void desktop_console_restore(void);
extern void serial_puts(const char *);
extern void serial_putc(char);
extern void serial_putu(uint32_t);
extern void serial_puthex32(uint32_t);
extern void serial_puti(int32_t);
extern void irq12_entry(void);

extern uint32_t spike_video(int text, unsigned dac_bits);
extern void __real_startup(void);
extern int __real_kbd_getchar(void);
extern void __real_console_cursor_wait(console_t *, uint32_t, int);

static console_t *console;
static int text_mode;
static volatile int mouse_dx, mouse_dy;
static volatile unsigned mouse_buttons, mouse_sequence;
static unsigned reported_mouse;
static uint8_t page[CONSOLE_PAGE_BYTES];

void __wrap_console_cursor_wait(console_t *con, uint32_t ticks, int active)
{
    console = con;
    if (!text_mode)
        __real_console_cursor_wait(con, ticks, active);
}

static void mouse_packet(int dx, int dy, uint8_t buttons)
{
    mouse_dx = dx;
    mouse_dy = dy;
    mouse_buttons = buttons;
    mouse_sequence++;
}

void __wrap_startup(void)
{
    __real_startup();
    /* DOS normally leaves the mouse to FLAIR. Install the same IRQ and
     * driver before the prompt, so the test can check them after switching. */
    unsigned flags;
    __asm__ volatile ("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
    idt_install_irq(PIC_SLAVE_BASE + 4u, (void *)irq12_entry);
    mouse_init();
    mouse_set_event_hook(mouse_packet);
    pic_unmask_irq12();
    __asm__ volatile ("pushl %0; popfl" : : "r"(flags) : "memory", "cc");
}

static void sample_mouse(void)
{
    unsigned flags;
    __asm__ volatile ("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
    unsigned sequence = mouse_sequence, buttons = mouse_buttons;
    int dx = mouse_dx, dy = mouse_dy;
    __asm__ volatile ("pushl %0; popfl" : : "r"(flags) : "memory", "cc");
    if (sequence == reported_mouse)
        return;
    reported_mouse = sequence;
    serial_puts("\nVGA-MOUSE seq=");
    serial_putu(sequence);
    serial_puts(" dx=");
    serial_puti(dx);
    serial_puts(" dy=");
    serial_puti(dy);
    serial_puts(" buttons=");
    serial_putu(buttons);
    serial_putc('\n');
}

static void prepare_font(void)
{
    /* Keep the boot VGA strike readable, with a hand-drawn 8x16 diamond
     * in the @ slot so the capture can distinguish the loaded font. */
    const uint8_t diamond[16] = {
        0, 0, 0x18, 0x3c, 0x7e, 0xff, 0xff, 0x7e,
        0x3c, 0x18, 0, 0, 0, 0, 0, 0
    };
    const uint8_t *rom = (const uint8_t *)(uintptr_t)boot_info()->font_addr;
    uint8_t *font = (uint8_t *)0x3000;
    for (unsigned i = 0; i < CONSOLE_FONT_BYTES; ++i)
        font[i] = rom[i];
    for (unsigned i = 0; i < sizeof diamond; ++i)
        font['@' * 16u + i] = diamond[i];
}

static void show_text(void)
{
    static const char label[] = "@  INITECHDOS VGA TEXT MODE  @";
    volatile uint8_t *vram = (volatile uint8_t *)0xb8000;
    for (unsigned i = 0; i < CONSOLE_PAGE_BYTES - 2; ++i)
        vram[i] = page[i];
    for (unsigned i = 0; i < sizeof label - 1; ++i) {
        unsigned cell = (22u * CONSOLE_COLS + 2u + i) * 2u;
        vram[cell] = (uint8_t)label[i];
        vram[cell + 1] = 0x1f;
    }
}

/* The emulators share the Bochs VBE Display Interface. Bochs 2.7 omits
 * the LFB bit from both 4F03h and DISPI readback. Check the geometry in
 * DISPI and exercise the mapped linear aperture above the first bank. */
static uint16_t dispi_read(uint16_t reg)
{
    uint16_t result;
    __asm__ volatile ("outw %0, %1" : : "a"(reg), "d"((uint16_t)0x1ce));
    __asm__ volatile ("inw %1, %0" : "=a"(result) : "d"((uint16_t)0x1cf));
    return result;
}

static int video_matches(int text, uint32_t reply)
{
    uint16_t enable = dispi_read(4);
    if (text)
        return reply == 0x5003u && !(enable & 1u);
    if ((reply & ~0x40000000u) != 0x0101004fu || !(enable & 1u) ||
        dispi_read(1) != 640 || dispi_read(2) != 480 || dispi_read(3) != 8)
        return 0;
    volatile uint8_t *lfb = (volatile uint8_t *)(uintptr_t)boot_info()->lfb_addr;
    volatile uint8_t *pixel = lfb + 479u * boot_info()->lfb_pitch + 639u;
    uint8_t before = *pixel, probe = (uint8_t)(before ^ 0x5a);
    *pixel = probe;
    uint8_t actual = *pixel;
    *pixel = before;
    return actual == probe;
}

static void switch_video(int text)
{
    if (!console || text == text_mode)
        return;
    if (boot_info()->lfb_bpp != 8 || boot_info()->lfb_width != 640 ||
        boot_info()->lfb_height != 480) {
        serial_puts("\nVGA-BAD boot mode\n");
        return;
    }
    if (text) {
        __real_console_cursor_wait(console, pit_ticks(), 0);
        console_save_page(console, page);
        prepare_font();
    }
    uint32_t reply = spike_video(text, boot_info()->lfb_dac_bits);
    if (!video_matches(text, reply)) {
        serial_puts("\nVGA-BAD reply=");
        serial_puthex32(reply);
        serial_putc('\n');
        return;
    }
    text_mode = text;
    if (text)
        show_text();
    else {
        desktop_console_restore();
        console_restore_page(console, page);
    }
    if (text) {
        serial_puts("\nVGA-TEXT mode=03\n");
    } else {
        serial_puts("\nVGA-GRAPHICS mode=4101 reply=");
        serial_puthex32(reply);
        serial_putc('\n');
    }
}

int __wrap_kbd_getchar(void)
{
    sample_mouse();
    int c = __real_kbd_getchar();
    switch (c) {
    case 'T' - '@': switch_video(1); return -1;
    case 'G' - '@': switch_video(0); return -1;
    case 'U' - '@':
        serial_puts("\nVGA-PIT ticks=");
        serial_putu(pit_ticks());
        serial_putc('\n');
        return -1;
    default: return c;
    }
}
