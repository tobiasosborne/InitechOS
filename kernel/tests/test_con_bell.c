/* BEL (07h) written to CON. DOS 3.30's CON driver hands output to the BIOS
 * teletype (INT 10h AH=0Eh), which sounds the speaker for BEL and draws
 * nothing (RBIL INT 10h AH=0Eh; IBM PC AT Technical Reference BIOS listing,
 * WRITE_TTY). ANSI.SYS passes BEL through unchanged. Both CON paths, raw and
 * ANSI, through AH=02h and a handle write, must ring once per BEL and leave
 * the text around it intact. */
#include <stdint.h>
#include <string.h>
#include "int21.h"
#include "sft.h"
#include "psp.h"
#include "test_assert.h"
#include "int21.c"

TEST_HARNESS();

static unsigned bells;
static char out[64];
static size_t out_len;
static int ansi_on;

static void bell(void) { bells++; }
static void sink(char c) { if (out_len < sizeof out - 1) out[out_len++] = c; }
static void put_char(void *ctx, uint8_t ch, uint8_t attr) { (void)ctx; (void)attr; sink((char)ch); }
static void nop_cursor(void *ctx, int a, int b) { (void)ctx; (void)a; (void)b; }
static void nop_mode(void *ctx, int m) { (void)ctx; (void)m; }
static void nop_wrap(void *ctx, int on) { (void)ctx; (void)on; }
static void nop_attr(void *ctx, uint8_t a) { (void)ctx; (void)a; }
static void get_cursor(void *ctx, int *r, int *c) { (void)ctx; *r = 0; *c = (int)out_len; }
static int gate(void) { return ansi_on; }

static void dispatch(unsigned ax, unsigned bx, unsigned cx, const void *p)
{
    int_frame_t f;
    memset(&f, 0, sizeof f);
    f.eflags = 0x202u;
    f.eax = ax; f.ebx = bx; f.ecx = cx; f.edx = (uint32_t)(uintptr_t)p;
    int21_dispatch(&f);
}

static void run(int ansi, const char *label)
{
    static const char text[] = "A\aB";
    ansi_on = ansi;
    bells = 0; out_len = 0;
    dispatch(0x0200u, 0, 0, (const void *)(uintptr_t)0x07u);
    dispatch(0x4000u, 1, 3, text);
    out[out_len] = 0;
    CHECK(bells == 2, label);
    CHECK(!strcmp(out, "AB"), "BEL draws no glyph; the text around it is unchanged");
}

int main(void)
{
    static psp_t process;
    psp_params_t params = {0};
    params.alloc_end_linear = 0x70000u;
    (void)psp_build(&process, &params);
    sft_init();
    int21_set_psp(&process);
    int21_ansi_console_t ops = {0};
    ops.put_char = put_char;
    ops.set_cursor = nop_cursor;
    ops.cursor_rel = nop_cursor;
    ops.erase_display = nop_mode;
    ops.erase_line = nop_mode;
    ops.set_wrap = nop_wrap;
    ops.set_attr = nop_attr;
    ops.get_cursor = get_cursor;
    int21_set_ansi_console(&ops);
    int21_set_ansi_gate(gate);
    int21_set_sink(sink);
    int21_set_bell(bell);
    run(0, "raw CON rings the bell for each BEL");
    run(1, "ANSI.SYS CON rings the bell for each BEL");
    return TEST_SUMMARY("con-bell");
}
