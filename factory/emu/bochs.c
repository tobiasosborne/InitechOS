/*
 * bochs.c -- InitechOS Bochs oracle harness (the Bochs leg of the
 * tri-emulator gate). beads: initech-564. See bochs.h for the contract.
 *
 * FACTORY code, C11 + POSIX.1-2008 (fork/exec/waitpid, AF_INET socket,
 * nanosleep, clock_gettime). C-only (Law 3): the RFB unblock that the Python
 * diagnosis helper (rfb_unblock.py) prototyped is implemented here in C.
 *
 * Why each piece (Law 1, grounded in this session's bd memories):
 *  - WORKING config = legacy 64K BIOS + the LGPL vgabios + cpu pentium; the
 *    latest BIOS triple-faults (CMOV / IDT.limit=0) on this Bochs 2.7 build.
 *  - This Bochs is a DEBUGGER build: `-rc <file>` with `c` auto-continues.
 *  - The only headless display plugin is rfb, which blocks ~30s for a VNC
 *    client; we connect + do the RFB 3.3 handshake (sec type None) and hold
 *    the socket (draining it so Bochs never blocks on a full send buffer).
 *  - Serial is captured via `com1: mode=file`. The guest hlt-loops, so the run
 *    times out unless a completion marker was requested; the verdict is
 *    markers + fault scan (PRD Sec 8; initech-cqej reboot-and-wait).
 *  - Tests clone the boot disk privately by default. The user launcher
 *    supplies both writable disks. No other run's disk lock is removed.
 */
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700   /* realpath(3) (XSI; glibc gates it on XOPEN_EXTENDED) */

#include "bochs.h"
#include "run_status.h"
#include "bochs_trace.h"
#include "bochs_tz.h"
#include "rfb_port.h"
#include "console_symbols.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define BOCHS_BIN "bochs"
#define SECTOR_BYTES 512
/* Fixed CHS used for the raw tracer image: heads*spt = 64 sectors/cylinder.
 * The tracer is 128 sectors -> exactly 2 cylinders (bd memory). */
#define BOCHS_HEADS 2
#define BOCHS_SPT   32

/* ---- small self-contained helpers (mirrors qemu.c; kept local to this TU) -- */

static long long mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void sleep_ms(int ms)
{
    struct timespec req;
    req.tv_sec  = ms / 1000;
    req.tv_nsec = (long)(ms % 1000) * 1000000L;
    while (nanosleep(&req, &req) != 0 && errno == EINTR) {
        /* resume the remaining interval */
    }
}

static int join_path(char *dst, size_t cap, const char *dir, const char *file)
{
    int n = snprintf(dst, cap, "%s/%s", dir, file);
    return (n < 0 || (size_t)n >= cap) ? -1 : 0;
}

/* Read a whole file into a heap NUL-terminated buffer; *len = bytes (no NUL).
 * Returns NULL if the file is absent/unreadable (caller treats as empty). */
/* Guest progress for --renew-ms (factory/README.md, Emulator exit status):
 * by default any new serial byte. A frontend that knows which lines are
 * meaningful (desktop-bochs: not clock heartbeats) supplies its own. */
#ifndef BOCHS_SERIAL_PROGRESS
static int bochs_serial_grew(const char *path, off_t *seen)
{
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size <= *seen) return 0;
    *seen = st.st_size;
    return 1;
}
#define BOCHS_SERIAL_PROGRESS(path, seen) bochs_serial_grew((path), (seen))
#endif
static char *read_file(const char *path, size_t *len)
{
    if (len) *len = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz < 0) { fclose(f); return NULL; }
    rewind(f);
    char *buf = malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[got] = '\0';
    if (len) *len = got;
    return buf;
}

/* Strip every '\r' in place (Bochs serial may emit CRLF; our markers are
 * line-exact LF, matching the QEMU capture). Adjusts *len. */
static void strip_cr(char *s, size_t *len)
{
    size_t w = 0;
    for (size_t r = 0; s[r]; r++) {
        if (s[r] != '\r') s[w++] = s[r];
    }
    s[w] = '\0';
    if (len) *len = w;
}

/* A live capture may end mid-line. Count only COMPLETE exact lines, allowing
 * the UART's CRLF. Ref: bochs.h expect_marker contract, spec/flair_power_
 * traces.mk: one boot marker cannot certify a completed restart (Rule 5). */
static int serial_marker_count(const char *text, const char *marker)
{
    int count = 0;
    size_t want = strlen(marker);
    const char *line = text;
    const char *nl;
    while ((nl = strchr(line, '\n')) != NULL) {
        size_t n = (size_t)(nl - line);
        if (n && line[n - 1] == '\r') n--;
#ifdef BOCHS_MUTATE_MARKER_SUBSTRING
        const char *hit = strstr(line, marker);
        if (hit && hit + want <= nl) count++;
#else
        if (n == want && memcmp(line, marker, n) == 0) count++;
#endif
        line = nl + 1;
    }
#ifdef BOCHS_MUTATE_PARTIAL_LINE
    if (strcmp(line, marker) == 0) count++;
#endif
    return count;
}

static bool serial_completion(const char *text, const char *marker, int count)
{
#ifdef BOCHS_MUTATE_NO_REBOOT_WAIT
    count = 1;                /* Rule 6: falsely finish on the first boot. */
#endif
    return serial_marker_count(text, marker) >= (count > 0 ? count : 1);
}

/* ---- disk geometry ------------------------------------------------------- */

/* Compute the cylinder count for the fixed 2/32 geometry. Returns -1 if the
 * image size is not a whole number of cylinders (Rule 2 -- fail loud rather
 * than hand Bochs a geometry that does not match the image). */
static long disk_cylinders(const char *disk_path)
{
    struct stat st;
    if (stat(disk_path, &st) != 0) return -1;
    long sectors = (long)(st.st_size / SECTOR_BYTES);
    long per_cyl = (long)BOCHS_HEADS * BOCHS_SPT;
    if (sectors <= 0 || (sectors % per_cyl) != 0) return -1;
    return sectors / per_cyl;
}

/* ---- bochsrc generation -------------------------------------------------- */

static int write_bochsrc(const char *path, const BochsConfig *cfg,
                         const char *serial_path, long cylinders,
                         long data_cylinders)
{
    const char *bios = cfg->bios_path    ? cfg->bios_path    : BOCHS_DEFAULT_BIOS;
    const char *vga  = cfg->vgabios_path ? cfg->vgabios_path : BOCHS_DEFAULT_VGABIOS;

    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    /* The WORKING combo (bd memory bochs-boot-solved-initech-6pj). vbe is
     * the default extension: the LGPL vgabios offers 0101h 640x480x8 with an
     * LFB, which IO.SYS takes since initech-2gva (WL-0170 corrected the old
     * "ENOMODE" claim). display_library rfb is the only headless option. */
    fprintf(f,
        "romimage: file=%s\n"
        "vgaromimage: file=%s\n"
        "megs: %s\n"
        "vga: extension=%s\n"
        "cpu: model=pentium, ips=50000000\n"
        "ata0-master: type=disk, path=\"%s\", mode=flat, cylinders=%ld, heads=%d, spt=%d\n",
        bios, vga, getenv("INITECH_TEST_RAM_MB") ? getenv("INITECH_TEST_RAM_MB") : "32", cfg->vga_extension ? cfg->vga_extension : "vbe",
        cfg->disk_path, cylinders, BOCHS_HEADS, BOCHS_SPT);
    if (cfg->data_disk_path) {
        fprintf(f,
        "ata0-slave: type=disk, path=\"%s\", mode=flat, cylinders=%ld, heads=%d, spt=%d\n",
        cfg->data_disk_path, data_cylinders, BOCHS_HEADS, BOCHS_SPT);
    }
    fprintf(f,
        "boot: disk\n"
        "com1: enabled=1, mode=file, dev=%s\n",
        serial_path);
    {
        const char *sync = bochs_trace_clock_sync(cfg->keys_script != NULL);
        if (cfg->rtc_time0 > 0)
            fprintf(f, "clock: sync=%s, time0=%ld\n", sync, cfg->rtc_time0);
        else
            fprintf(f, "clock: sync=%s\n", sync);
    }
    fputs("display_library: rfb\n", f);
    /* Bochs 2.7's ALSA mixer can abort at startup without a host PCM device.
     * Use the documented dummy audio backend for headless runs (initech-j9qde). */
    fputs("sound: driver=dummy\n", f);
    if (cfg->keys_script || cfg->speaker_log)
        fprintf(f, "debug: action=ignore%s%s\n",
                cfg->keys_script ? ", keyboard=report" : "",
                cfg->speaker_log ? ", pit=report" : "");
    if (cfg->keys_script && strchr(cfg->keys_script, ':'))
        fputs("mouse: type=ps2, enabled=1\n", f);
    fclose(f);
    return 0;
}

/* ---- RFB 3.3 unblock (the headless key) ---------------------------------- */

static int recvn(int fd, void *buf, size_t n, long long deadline)
{
    unsigned char *p = buf;
    size_t got = 0;
    while (got < n) {
        long long left=deadline-mono_ms();
        if(left<=0)return -1;
        struct pollfd ready={.fd=fd,.events=POLLIN};
        int rc=poll(&ready,1,(int)left);
        if(rc<0 && errno==EINTR)continue;
        if(rc<=0)return -1;
        ssize_t r = recv(fd, p + got, n - got, MSG_DONTWAIT);
        if (r == 0) return -1;                /* peer closed */
        if (r < 0) {
            if (errno == EINTR || errno==EAGAIN || errno==EWOULDBLOCK) continue;
            return -1;
        }
        got += (size_t)r;
    }
    return 0;
}

/* Connect to the Bochs RFB server (retrying until it opens the port or the
 * deadline passes), complete the RFB 3.3 handshake (security type None), and
 * return the connected socket fd (caller holds + drains it). Returns -1 on
 * failure. *out_handshook set to 1 if the handshake completed. */
static int rfb_unblock(int port, long long deadline_ms, int *out_handshook)
{
    *out_handshook = 0;
    int fd = -1;
    while (mono_ms() < deadline_ms) {
        fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0) {
            fprintf(stderr, "bochs_run: RFB socket: %s\n", strerror(errno));
            return -1;
        }
        struct sockaddr_in sa;
        memset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_port = htons((unsigned short)port);
        sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) == 0) break;
        close(fd);
        fd = -1;
        sleep_ms(200);
    }
    if (fd < 0) return -1;

    /* Handshake: recv 12-byte server ProtocolVersion, send our 3.3, recv the
     * 4-byte security type (1 == None), send the 1-byte shared ClientInit. */
    char ver[12];
    if (recvn(fd, ver, 12, deadline_ms) != 0) { close(fd); return -1; }
    if (send(fd, "RFB 003.003\n", 12, 0) != 12) { close(fd); return -1; }
    unsigned char sec[4];
    if (recvn(fd, sec, 4, deadline_ms) != 0) { close(fd); return -1; }
    unsigned long sectype = ((unsigned long)sec[0] << 24) | ((unsigned long)sec[1] << 16) |
                            ((unsigned long)sec[2] << 8) | sec[3];
    if (sectype == 0) { close(fd); return -1; }   /* server refused */
    unsigned char shared = 1;
    if (send(fd, &shared, 1, 0) != 1) { close(fd); return -1; }
    *out_handshook = 1;

    /* Non-blocking from here so the drain in the poll loop never stalls. */
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl >= 0) fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    return fd;
}

/* ---- RFB server-message shadow (initech-u9gf) ---------------------------- *
 * The handshake above leaves the server's ServerInit and every later message
 * on the socket. Instead of discarding them, parse them (RFC 6143 Sec 7.3.2,
 * 7.6) into a shadow of the server framebuffer. Bochs 2.7 pushes raw
 * FramebufferUpdates on its own (rfb.cc flush/SendUpdate) and serves the
 * fixed 8-bit BGR233 pixel format (rfb.cc BGR233Format, ServerInit); we never
 * send SetPixelFormat/SetEncodings, so any other format or encoding is a
 * protocol surprise and fails loud (Rule 2) rather than producing pixels. */
typedef struct {
    int fd;
    FILE *input_log;             /* independent Bochs keyboard consumption */
    long long input_deadline;
    unsigned char *rx;
    size_t len, cap;
    bool have_init;
    unsigned w, h;
    unsigned char *fb;           /* w*h BGR233 codes                          */
    unsigned long full_frames;   /* raw rects covering the whole window       */
    bool closed;
    bool guest_err;              /* err is guest evidence (initech-9ee2m)    */
    char err[160];
} RfbShadow;

static unsigned be16(const unsigned char *p) { return ((unsigned)p[0] << 8) | p[1]; }
static unsigned long be32(const unsigned char *p)
{
    return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) |
           ((unsigned long)p[2] << 8) | p[3];
}

static void rfb_fail(RfbShadow *r, const char *why)
{
    if (!r->err[0]) snprintf(r->err, sizeof(r->err), "%s", why);
}

/* initech-9ee2m: every RFB failure is the harness's own transport (a send,
 * the server's protocol, Bochs's own scan code generation, the log), so the
 * run is incomplete (exit 3), except the guest's consumption of the keys it
 * was given: a hung or wrong guest stops reading port 60h, a verdict. */
static void rfb_guest_fail(RfbShadow *r, const char *why)
{
    if (!r->err[0]) r->guest_err = true;
    rfb_fail(r, why);
}

/* Parse ONE complete message at p[0..n); returns bytes consumed, 0 if more
 * bytes are needed, -1 on a protocol violation (r->err set). */
static long rfb_parse_one(RfbShadow *r, const unsigned char *p, size_t n)
{
    if (!r->have_init) {
        if (n < 24) return 0;
        size_t need = 24 + (size_t)be32(p + 20);
        if (n < need) return 0;
        r->w = be16(p);
        r->h = be16(p + 2);
        /* bpp depth bigEndian trueColour rMax gMax bMax rSh gSh bSh */
        if (p[4] != 8 || p[5] != 8 || p[7] != 1 || be16(p + 8) != 7 ||
            be16(p + 10) != 7 || be16(p + 12) != 3 || p[14] != 0 ||
            p[15] != 3 || p[16] != 6) {
            rfb_fail(r, "ServerInit pixel format is not BGR233");
            return -1;
        }
        if (r->w == 0 || r->h == 0 || r->w > 4096 || r->h > 4096) {
            rfb_fail(r, "ServerInit geometry out of range");
            return -1;
        }
        r->fb = calloc((size_t)r->w * r->h, 1);
        if (!r->fb) { rfb_fail(r, "out of memory"); return -1; }
        r->have_init = true;
        return (long)need;
    }
    if (n < 1) return 0;
    switch (p[0]) {
    case 0: {                                   /* FramebufferUpdate */
        if (n < 4) return 0;
        unsigned rects = be16(p + 2);
        size_t off = 4;
        for (unsigned i = 0; i < rects; i++) {   /* size pass: all present? */
            if (n < off + 12) return 0;
            unsigned long enc = be32(p + off + 8);
            if (enc != 0) { rfb_fail(r, "non-raw rectangle encoding"); return -1; }
            off += 12 + (size_t)be16(p + off + 4) * be16(p + off + 6);
            if (n < off) return 0;
        }
        off = 4;
        for (unsigned i = 0; i < rects; i++) {   /* apply pass */
            unsigned x = be16(p + off), y = be16(p + off + 2);
            unsigned w = be16(p + off + 4), h = be16(p + off + 6);
            off += 12;
            if (x + w > r->w || y + h > r->h) {
                rfb_fail(r, "rectangle outside the ServerInit window");
                return -1;
            }
            for (unsigned row = 0; row < h; row++)
                memcpy(r->fb + (size_t)(y + row) * r->w + x, p + off + (size_t)row * w, w);
            off += (size_t)w * h;
            if (x == 0 && y == 0 && w == r->w && h == r->h) r->full_frames++;
        }
        return (long)off;
    }
    case 1:                                     /* SetColourMapEntries */
        if (n < 6) return 0;
        if (n < 6 + 6 * (size_t)be16(p + 4)) return 0;
        return (long)(6 + 6 * (size_t)be16(p + 4));
    case 2:                                     /* Bell */
        return 1;
    case 3:                                     /* ServerCutText */
        if (n < 8) return 0;
        if (n < 8 + (size_t)be32(p + 4)) return 0;
        return (long)(8 + (size_t)be32(p + 4));
    default:
        rfb_fail(r, "unknown server message type");
        return -1;
    }
}

/* Read everything available (non-blocking) and apply complete messages.
 * Also the drain that keeps Bochs from blocking on a full send buffer. */
static void rfb_pump(RfbShadow *r)
{
    if (r->fd < 0 || r->closed) return;
    for (;;) {
        if (r->cap - r->len < 65536) {
            size_t ncap = r->cap ? r->cap * 2 : 1u << 20;
            unsigned char *nb = realloc(r->rx, ncap);
            if (!nb) { rfb_fail(r, "out of memory"); r->closed = true; return; }
            r->rx = nb;
            r->cap = ncap;
        }
        ssize_t got = recv(r->fd, r->rx + r->len, r->cap - r->len, 0);
        if (got > 0) { r->len += (size_t)got; continue; }
        if (got == 0) r->closed = true;
        break;   /* EWOULDBLOCK/EINTR/error: stop for now */
    }
    if (r->err[0]) { r->len = 0; return; }       /* stream unparseable: drain */
    size_t used = 0;
    for (;;) {
        long c = rfb_parse_one(r, r->rx + used, r->len - used);
        if (c < 0) { r->len = 0; return; }
        if (c == 0) break;
        used += (size_t)c;
    }
    memmove(r->rx, r->rx + used, r->len - used);
    r->len -= used;
}

/* FramebufferUpdateRequest, non-incremental, the whole window: Bochs then
 * marks the whole window dirty (rfb.cc rfbFramebufferUpdateRequest) and its
 * next flush() sends it as ONE raw rectangle. */
static bool rfb_request_full(RfbShadow *r)
{
    if (r->fd < 0 || !r->have_init) return false;
    unsigned char m[10] = { 3, 0, 0, 0, 0, 0,
                            (unsigned char)(r->w >> 8), (unsigned char)r->w,
                            (unsigned char)(r->h >> 8), (unsigned char)r->h };
    size_t sent = 0;
    long long until = mono_ms() + 2000;
    while (sent < sizeof(m) && mono_ms() < until) {
        ssize_t k = send(r->fd, m + sent, sizeof(m) - sent, 0);
        if (k > 0) { sent += (size_t)k; continue; }
        if (k < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) break;
        rfb_pump(r);
        sleep_ms(5);
    }
    return sent == sizeof(m);
}

/* Ref: docs/research/initechbase-bochs-rfb.md, RFC 6143 Sec 7.5.4.
 * Keep the accepted trace vocabulary explicit; an unknown token is never
 * silently dropped. This is factory input, not an OS keyboard shortcut. */
static unsigned rfb_key(const char *s, size_t n)
{
    BochsTraceStep step;
    return bochs_trace_parse(s, n, &step) && step.kind == BX_KEY ? step.key : 0;
}

/* IBM PC/AT set-1 scan codes; X11 keysyms are the RFC 6143 wire values.
 * These are independent of the guest's keyboard translator. */
static unsigned rfb_input_scan(unsigned key, unsigned char scan[2], bool down)
{
    static const struct { const char *keys; unsigned first; } rows[]={
        {"1234567890",0x02},{"qwertyuiop",0x10},
        {"asdfghjkl",0x1e},{"zxcvbnm",0x2c}
    };
    unsigned code=0,extended=0;
    for(unsigned i=0;i<sizeof rows/sizeof rows[0];i++) {
        const char *p=key<128?strchr(rows[i].keys,(int)key):NULL;
        if(p && key)code=rows[i].first+(unsigned)(p-rows[i].keys);
    }
    if(key>=0xffbe && key<=0xffc7)code=0x3b+key-0xffbe;
    static const struct { unsigned key,code,extended; } special[]={
        {0xffe3,0x1d,0},{0xffe1,0x2a,0},{0xffe9,0x38,0},
        {0xff1b,0x01,0}, /* Bochs 2.7 iodev/scancodes.cc, BX_KEY_ESC. */
        {0xff0d,0x1c,0},{0xff08,0x0e,0},{' ',0x39,0},{'.',0x34,0},{'/',0x35,0},
        /* Bochs 2.7 iodev/scancodes.cc, BX_KEY_SEMICOLON/BACKSLASH/MINUS. */
        {';',0x27,0},{'\\',0x2b,0},{'-',0x0c,0},
        {0xff50,0x47,1},{0xff52,0x48,1},{0xff55,0x49,1},
        {0xff51,0x4b,1},{0xff53,0x4d,1},{0xff57,0x4f,1},
        {0xff54,0x50,1},{0xff56,0x51,1},{0xff63,0x52,1},{0xffff,0x53,1},
        {0xffb7,0x47,0},{0xffb8,0x48,0},{0xffb9,0x49,0},
        {0xffb4,0x4b,0},{0xffb6,0x4d,0},{0xffb1,0x4f,0},
        {0xffb2,0x50,0},{0xffb3,0x51,0},{0xffb0,0x52,0},{0xffae,0x53,0}
    };
    for(unsigned i=0;i<sizeof special/sizeof special[0];i++)
        if(key==special[i].key){code=special[i].code;extended=special[i].extended;}
    if(!code)return 0;
    scan[0]=extended?0xe0:(unsigned char)(code|(down?0:0x80));
    scan[extended?1:0]=(unsigned char)(code|(down?0:0x80));
    return extended?2:1;
}

/* Only complete records advance the live log cursor. An interrupted writer
 * may leave half a record; the next poll must reread it, not lose its suffix. */
static bool rfb_input_line(FILE *log, char *line, size_t cap)
{
    long start=ftell(log);
    if(!fgets(line,(int)cap,log)){clearerr(log);return false;}
    if(!strchr(line,'\n')){fseek(log,start,SEEK_SET);return false;}
    return true;
}

static bool rfb_input_quiet(RfbShadow *r)
{
    if(!r->input_log)return true;
    char line[1024];
    while(rfb_input_line(r->input_log,line,sizeof line))
        if(strstr(line,"gen_scancode():")) {
            rfb_fail(r,"unsolicited or replayed keyboard event");return false;
        }
    return true;
}

/* Bochs 2.7 gui/rfb.cc shares a producer/consumer event array using a plain
 * check-then-set flag. Sending the next event while the old batch is being
 * consumed can race that array's reset. Keep one keyboard event in flight.
 * keyboard.cc logs gen_scancode, translated bytes and READ(60). The last READ
 * acknowledges guest consumption AFTER handle_events returned and cleared the
 * batch, rather than just TCP receipt. Never resend on a missing acknowledgement.
 * Source: https://github.com/bochs-emu/Bochs/tree/REL_2_7_FINAL/bochs
 * Sentinel ecox5: O release, extra O press/release, then intended 1/2/3.
 */
static bool rfb_input_wait(RfbShadow *r, unsigned key, bool down)
{
    if(!r->input_log)return true; /* byte-only host transport fixtures */
    unsigned char expected[2];unsigned count=rfb_input_scan(key,expected,down);
    if(!count){rfb_fail(r,"no keyboard acknowledgement mapping");return false;}
    unsigned generated=0,read=0,events=0;
    long long until=mono_ms()+10000;
    if(r->input_deadline && until>r->input_deadline)until=r->input_deadline;
    do {
        char line[1024];
        while(rfb_input_line(r->input_log,line,sizeof line)) {
            const char *p=strstr(line,"gen_scancode(): ");
            unsigned value;
            if(p && strstr(p,"BX_KEY_")) {
                if(++events!=1 || !strstr(p,down?" pressed":" released")) {
                    rfb_fail(r,"duplicated or out-of-order keyboard event");return false;
                }
            } else if(p && sscanf(p,"gen_scancode(): writing translated %x",&value)==1) {
                if(events!=1 || generated>=count || value!=expected[generated++]) {
                    rfb_fail(r,"wrong or duplicated keyboard scan code");return false;
                }
            } else if((p=strstr(line,"READ(60) = ")) && events &&
                      sscanf(p,"READ(60) = %x",&value)==1) {
                if(read>=generated || value!=expected[read++]) {
                    rfb_guest_fail(r,"wrong or duplicated keyboard consumption");return false;
                }
            }
        }
        if(read==count)return true;
        if(r->closed || r->err[0])break;
        rfb_pump(r);
        sleep_ms(2);
    } while(mono_ms()<until);
    rfb_guest_fail(r,"keyboard consumption acknowledgement missing");return false;
}

static bool rfb_key_event(RfbShadow *r, unsigned key, bool down)
{
    if(!rfb_input_quiet(r))return false;
    unsigned char m[8] = { 4, down ? 1 : 0, 0, 0,
        (unsigned char)(key >> 24), (unsigned char)(key >> 16),
        (unsigned char)(key >> 8), (unsigned char)key };
    size_t sent = 0;
    long long until = mono_ms() + 2000;
    while (sent < sizeof m && mono_ms() < until) {
        ssize_t k = send(r->fd, m + sent, sizeof m - sent, MSG_NOSIGNAL);
        if (k > 0) { sent += (size_t)k; continue; }
        if (k < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) break;
        rfb_pump(r);
        sleep_ms(5);
    }
    if (sent != sizeof m) rfb_fail(r, "cannot send KeyEvent");
    return sent == sizeof m && rfb_input_wait(r,key,down);
}

/* RFC 6143 Sec 7.5.5. As with KeyEvent, interrupted/partial sends must
 * finish the packet or fail loud; never leave a truncated RFB message. */
static bool rfb_pointer_event(RfbShadow *r, unsigned x, unsigned y, unsigned buttons)
{
    unsigned char m[6] = {5, (unsigned char)buttons,
        (unsigned char)(x >> 8), (unsigned char)x,
        (unsigned char)(y >> 8), (unsigned char)y};
    size_t sent = 0;
    long long until = mono_ms() + 2000;
    while (sent < sizeof m && mono_ms() < until) {
        ssize_t k = send(r->fd, m + sent, sizeof m - sent, MSG_NOSIGNAL);
        if (k > 0) { sent += (size_t)k; continue; }
        if (k < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) break;
        rfb_pump(r);
        sleep_ms(5);
    }
    if (sent != sizeof m) rfb_fail(r, "cannot send PointerEvent");
    return sent == sizeof m;
}

/* <name>.rfb.pgm: the server's BGR233 code per pixel, unchanged (the graded
 * artifact). <name>.rfb.ppm: each 3/3/2-bit field widened to 0..255 for the
 * Law-4 eyeball only. */
static bool rfb_write_capture(const unsigned char *fb, unsigned w, unsigned h,
                              const char *pgm, const char *ppm)
{
    FILE *f = fopen(pgm, "wb");
    if (!f) return false;
    fprintf(f, "P5\n%u %u\n255\n", w, h);
    bool ok = fwrite(fb, 1, (size_t)w * h, f) == (size_t)w * h;
    ok = (fclose(f) == 0) && ok;
    f = fopen(ppm, "wb");
    if (!f) return false;
    fprintf(f, "P6\n%u %u\n255\n", w, h);
    for (size_t i = 0; ok && i < (size_t)w * h; i++) {
        unsigned char c = fb[i];
        unsigned char rgb[3] = { (unsigned char)((c & 7u) * 255u / 7u),
                                 (unsigned char)(((c >> 3) & 7u) * 255u / 7u),
                                 (unsigned char)(((c >> 6) & 3u) * 255u / 3u) };
        ok = fwrite(rgb, 1, 3, f) == 3;
    }
    ok = (fclose(f) == 0) && ok;
    return ok;
}

/* PointerEvent (RFC 6143 Sec 7.5.5) press+release on Bochs's header bar.
 * Bochs 2.7 dispatches a header-bar press by gui.cc headerbar_click(x), whose
 * right-gravity origin is guest_xres - xorigin (NOT the 720-wide window the
 * rfb.cc show_headerbar draws in). The right-hand buttons are 32 px wide and
 * created right-to-left power, save/restore, reset, config, SNAPSHOT
 * (gui.cc init_signal_handlers order), so snapshot is xorigin 160: for the
 * 640-wide guest it spans x in [480,512). y=16 is inside the 32-px bar. */
#define BOCHS_SNAPSHOT_XORIGIN 160
static bool rfb_click_header(RfbShadow *r, unsigned guest_xres)
{
    unsigned x = guest_xres - BOCHS_SNAPSHOT_XORIGIN + 16, y = 16;
    unsigned char m[12] = { 5, 1, (unsigned char)(x >> 8), (unsigned char)x,
                            (unsigned char)(y >> 8), (unsigned char)y,
                            5, 0, (unsigned char)(x >> 8), (unsigned char)x,
                            (unsigned char)(y >> 8), (unsigned char)y };
    size_t sent = 0;
    long long until = mono_ms() + 2000;
    while (sent < sizeof(m) && mono_ms() < until) {
        ssize_t k = send(r->fd, m + sent, sizeof(m) - sent, 0);
        if (k > 0) { sent += (size_t)k; continue; }
        if (k < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) break;
        rfb_pump(r);
        sleep_ms(5);
    }
    return sent == sizeof(m);
}

static unsigned long le32(const unsigned char *p)
{
    return (unsigned long)p[0] | ((unsigned long)p[1] << 8) |
           ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24);
}

/* Is the BMP at path complete (st_size == bfSize, which gui.cc writes
 * first)? 1 complete, 0 not yet, -1 malformed. */
static int snapshot_complete(const char *path)
{
    size_t len = 0;
    char *b = read_file(path, &len);
    int rc = 0;
    if (!b) return 0;
    if (len >= 54) {
        const unsigned char *u = (const unsigned char *)b;
        if (u[0] != 'B' || u[1] != 'M') rc = -1;
        else if (len == le32(u + 2)) rc = 1;
        else if (len > le32(u + 2)) rc = -1;
    }
    free(b);
    return rc;
}

/* Convert gui.cc's 8bpp bottom-up BMP (54-byte header, 256 BGRx palette,
 * 4-byte-aligned rows) to a top-down exact-RGB P6. *blank is set when every
 * index is 0 (vga.cc update() skips a refresh that lands in its emulated
 * vertical retrace, leaving the zeroed snapshot buffer: retry, never grade). */
static bool snapshot_to_ppm(const char *bmp, const char *ppm, bool *blank)
{
    size_t len = 0;
    unsigned char *u = (unsigned char *)read_file(bmp, &len);
    bool ok = false;
    *blank = false;
    if (!u || len < 54 + 1024) goto out;
    unsigned long off = le32(u + 10), w = le32(u + 18), h = le32(u + 22);
    unsigned bpp = (unsigned)u[28] | ((unsigned)u[29] << 8);
    if (bpp != 8 || w == 0 || h == 0 || w > 4096 || h > 4096 || off != 54 + 1024)
        goto out;
    unsigned long rlen = (w + 3) & ~3ul;
    if (len < off + rlen * h) goto out;
    *blank = true;
    for (unsigned long i = 0; i < rlen * h; i++)
        if (u[off + i]) { *blank = false; break; }
    FILE *f = fopen(ppm, "wb");
    if (!f) goto out;
    fprintf(f, "P6\n%lu %lu\n255\n", w, h);
    ok = true;
    for (unsigned long y = 0; ok && y < h; y++) {
        const unsigned char *row = u + off + (h - 1 - y) * rlen;
        for (unsigned long x = 0; ok && x < w; x++) {
            const unsigned char *pal = u + 54 + 4u * row[x];
            unsigned char rgb[3] = { pal[2], pal[1], pal[0] };
            ok = fwrite(rgb, 1, 3, f) == 3;
        }
    }
    ok = (fclose(f) == 0) && ok;
out:
    free(u);
    return ok;
}

/* ---- the run ------------------------------------------------------------- */

void bochs_result_free(BochsResult *out)
{
    if (!out) return;
    free(out->serial_text);
    out->serial_text = NULL;
}

/* No host queue: each Bochs binds its own ephemeral loopback port. Read the
 * adapter's publication in this child's freshly truncated log. */
static int bochs_listener_port(const char *path,pid_t child,long long deadline)
{
    while(mono_ms()<deadline) {
        siginfo_t status;memset(&status,0,sizeof status);
        if(waitid(P_PID,(id_t)child,&status,WEXITED|WNOHANG|WNOWAIT)<0 || status.si_pid)return 0;
        FILE *f=fopen(path,"r");int port=0;
        if(f) {port=bochs_rfb_log_port(f);fclose(f);}
        if(port)return port;
        sleep_ms(20);
    }
    fprintf(stderr,"bochs_run: no listener published by child %ld before deadline (%s)\n",(long)child,path);
    return 0;
}

/* Use the adapter beside either harness binary, even after the child
 * changes directory. The fd path also works in a checkout with spaces. */
static int bochs_preload_rfb(void)
{
    char path[BOCHS_PATH_MAX], preload[64];
    const char adapter[] = "/bochs-rfb.so";
    ssize_t n = readlink("/proc/self/exe", path, sizeof path - 1);
    if (n < 0 || n == sizeof path - 1) return -1;
    path[n] = '\0';
    char *base = strrchr(path, '/');
    if (!base || (size_t)(base - path) + sizeof adapter > sizeof path) return -1;
    memcpy(base, adapter, sizeof adapter);
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    snprintf(preload, sizeof preload, "/proc/self/fd/%d", fd);
    return setenv("LD_PRELOAD", preload, 1);
}

static int bochs_boot_copy(const char *source,char *destination)
{
    int in=open(source,O_RDONLY),out=mkstemp(destination);
    if(in<0 || out<0) {if(in>=0)close(in);if(out>=0)close(out);return -1;}
    char bytes[65536];int failed=0;
    for(;;) {
        ssize_t got=read(in,bytes,sizeof bytes);
        if(got<0 && errno==EINTR)continue;
        if(got<0) {failed=1;break;}
        if(!got)break;
        ssize_t used=0;
        while(used<got) {
            ssize_t sent=write(out,bytes+used,(size_t)(got-used));
            if(sent<0 && errno==EINTR)continue;
            if(sent<=0) {failed=1;break;}
            used+=sent;
        }
        if(failed)break;
    }
    if(close(in))failed=1;
    if(close(out))failed=1;
    return failed?-1:0;
}

#ifndef BOCHS_TRACE_TAP_KEYS
#define BOCHS_TRACE_TAP_KEYS 0
#endif
/* RFC6143 KeyEvent ordering. Each edge is sent once and acknowledged before
 * advancing the replay; a host delay never replays the previous token. */
static bool bochs_key_step(RfbShadow *rfb, const BochsTraceStep *step,
                           unsigned key, bool *down, bool tap)
{
    if(step->ctrl && !*down && !rfb_key_event(rfb,0xffe3,true))return false;
    if(step->shift && !*down && !rfb_key_event(rfb,0xffe1,true))return false;
    if(step->alt && !*down && !rfb_key_event(rfb,0xffe9,true))return false;
    if(!rfb_key_event(rfb,key,!*down))return false;
    *down=!*down;
    if(tap && *down) {
        if(!rfb_key_event(rfb,key,false))return false;
        *down=false;
    }
    if(step->alt && !*down && !rfb_key_event(rfb,0xffe9,false))return false;
    if(step->shift && !*down && !rfb_key_event(rfb,0xffe1,false))return false;
    if(step->ctrl && !*down && !rfb_key_event(rfb,0xffe3,false))return false;
    return true;
}
/* True when the unsent rest of a trace holds anything but plain "w<ms>"
 * pauses. A journey that ends "kctrl-q,w150" quits on the key, so its
 * completion marker can arrive while only the pause is left
 * (2026-12-06, six concurrent desktop smokes: InitechWord session). */
static bool trace_rest_has_input(const char *rest)
{
    while (*rest) {
        size_t n = strcspn(rest, ",");
        bool pause = n >= 2 && rest[0] == 'w';
        for (size_t i = 1; pause && i < n; i++)
            if (rest[i] < '0' || rest[i] > '9') pause = false;
        if (!pause) return true;
        rest += n;
        if (*rest == ',') rest++;
    }
    return false;
}
static bool bochs_verdict(const BochsConfig *cfg, const BochsResult *out,
                          bool input_complete)
{
    bool process_ok = out->reaped &&
        ((out->exit_code == 0 && out->term_signal == 0) ||
         (out->shutdown_requested && out->term_signal == SIGTERM && out->exit_code == -1));
    return process_ok && out->launched && out->rfb_unblocked && !out->timed_out && !out->triple_fault &&
           !out->trace_late &&
           (!cfg->keys_script || input_complete) &&
           (!cfg->expect_marker || out->marker_found) &&
           (!cfg->quit_after || out->quit_marker_found) &&
           (!cfg->screendump_after || (out->screendump_ok && out->snapshot_ok));
}

/* InitechBase stage 2: the exact 80x25 text page and cursor of the stopped
 * guest, without OCR. The debugger build breaks to its prompt on SIGINT;
 * writemem copies linear memory to a file; c resumes. Layout checks as in
 * apps/initechbase/tests/screen_capture.c (console_t prefix: cols, rows,
 * cur_col, cur_row at +28/+32/+36/+40; 4002-byte screen_file.h record). */
static int bochs_prompt_after(const char *log, long *seen, long long until)
{
    while (mono_ms() < until) {
        size_t len = 0;
        char *txt = read_file(log, &len);
        if (txt && (long)len > *seen) {
            char *hit = NULL, *p = txt + *seen;
            while ((p = strstr(p, "<bochs:")) != NULL) { hit = p; p++; }
            if (hit) { *seen = (long)len; free(txt); return 1; }
        }
        free(txt);
        sleep_ms(20);
    }
    return 0;
}
static int bochs_mem(int fd, const char *log, long *seen, const char *tmp,
                     uint32_t addr, size_t size, unsigned char *out)
{
    char cmd[BOCHS_PATH_MAX + 64];
    FILE *f;
    int n = snprintf(cmd, sizeof cmd, "writemem \"%s\" 0x%08x %zu\n", tmp, addr, size);
    remove(tmp);
    if (n < 0 || (size_t)n >= sizeof cmd || write(fd, cmd, (size_t)n) != n) return -1;
    if (!bochs_prompt_after(log, seen, mono_ms() + 10000)) return -1;
    f = fopen(tmp, "rb");
    if (!f) return -1;
    n = fread(out, 1, size, f) == size && fgetc(f) == EOF;
    fclose(f);
    remove(tmp);
    return n ? 0 : -1;
}
/* ring_pending (may be NULL): set to the number of bytes still in the
 * console's cooked keyboard ring at the moment of capture. */
static int bochs_text_capture(pid_t pid, int fd, const char *log, const char *elf,
                              const char *dir, const char *name, int *ring_pending)
{
    uint32_t page, con, ring = 0;
    unsigned char ptr[4], head[44], s[4002];
    char tmp[BOCHS_PATH_MAX], path[BOCHS_PATH_MAX];
    size_t len = 0;
    char *txt;
    long seen;
    if (console_symbols_ring(elf, &page, &con, ring_pending ? &ring : NULL) != 0) {
        fprintf(stderr, "bochs_run: %s lacks the console symbols\n", elf); return -1;
    }
    if (snprintf(tmp, sizeof tmp, "%s/.%s.mem", dir, name) >= (int)sizeof tmp ||
        snprintf(path, sizeof path, "%s/%s.screen", dir, name) >= (int)sizeof path) return -1;
    txt = read_file(log, &len); free(txt); seen = (long)len;
    if (kill(pid, SIGINT) != 0 || !bochs_prompt_after(log, &seen, mono_ms() + 10000)) {
        fprintf(stderr, "bochs_run: T%s: the debugger did not stop the guest\n", name); return -1;
    }
    int ok = bochs_mem(fd, log, &seen, tmp, con, 4, ptr) == 0;
    uint32_t cp = (uint32_t)ptr[0] | (uint32_t)ptr[1] << 8 | (uint32_t)ptr[2] << 16 | (uint32_t)ptr[3] << 24;
    ok = ok && cp && bochs_mem(fd, log, &seen, tmp, cp, sizeof head, head) == 0;
#define LE(o) ((uint32_t)head[o] | (uint32_t)head[o+1] << 8 | (uint32_t)head[o+2] << 16 | (uint32_t)head[o+3] << 24)
    if (ok && !(LE(28) == 80u && LE(32) == 25u && LE(36) < 80u && LE(40) <= 25u)) {
        fprintf(stderr, "bochs_run: T%s: console=%08x grid=%ux%u cursor=%u,%u (layout mismatch)\n",
                name, cp, LE(28), LE(32), LE(40), LE(36));
        ok = 0;
    }
    ok = ok && bochs_mem(fd, log, &seen, tmp, page, 4000, s) == 0;
    if (ok) { s[4000] = (unsigned char)LE(40); s[4001] = (unsigned char)LE(36); }
#undef LE
    if (ok && ring_pending) {
        unsigned char idx[4];
        ok = bochs_mem(fd, log, &seen, tmp, ring + 32u, sizeof idx, idx) == 0;
        unsigned head = idx[0] | idx[1] << 8, tail = idx[2] | idx[3] << 8;
        if (ok && (head > 31u || tail > 31u)) {
            fprintf(stderr, "bochs_run: T%s: keyboard ring head=%u tail=%u (layout mismatch)\n", name, head, tail);
            ok = 0;
        }
        if (ok) *ring_pending = (int)((head - tail) & 31u);
    }
    /* Resume in every case: a capture never leaves the guest stopped. */
    if (write(fd, "c\n", 2) != 2) ok = 0;
    if (!ok) { fprintf(stderr, "bochs_run: T%s: text page capture FAILED\n", name); return -1; }
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(s, 1, sizeof s, f) != sizeof s) { if (f) fclose(f); return -1; }
    if (fclose(f) != 0) return -1;
    fprintf(stderr, "[bochs] text page %s captured (cursor %u,%u)\n", path, s[4000], s[4001]);
    return 0;
}

int bochs_run(const BochsConfig *cfg, BochsResult *out)
{
    if (!cfg || !out) return -1;
    memset(out, 0, sizeof(*out));
    out->exit_code = -1;
    if (!cfg->disk_path) {
        fprintf(stderr, "bochs_run: disk_path is required\n");
        return -1;
    }
    if (cfg->quit_after_count > 1 && (!cfg->quit_after || !cfg->allow_reboot)) {
        fprintf(stderr, "bochs_run: a repeated boot wait needs --quit-after and --allow-reboot\n");
        return -1;
    }
    if (!!cfg->keys_script != !!cfg->keys_after ||
        (cfg->keys_script && !*cfg->keys_script)) {
        fprintf(stderr, "bochs_run: nonempty --keys requires --keys-after (and conversely)\n");
        return -1;
    }
    for (const char *p = cfg->keys_script; p && *p;) {
        const char *end = strchr(p, ',');
        BochsTraceStep step;
        if (!bochs_trace_parse(p, end ? (size_t)(end - p) : strlen(p), &step) ||
            (end && !end[1])) {
            fprintf(stderr, "bochs_run: unsupported key script token\n");
            return -1;
        }
        p = end ? end + 1 : NULL;
    }

    const char *dir  = cfg->output_dir ? cfg->output_dir : "build";
    const char *name = cfg->name       ? cfg->name       : "bochs";
    int timeout_ms = (cfg->timeout_ms > 0) ? cfg->timeout_ms : BOCHS_DEFAULT_TIMEOUT_MS;
    int port = (cfg->rfb_port > 0) ? cfg->rfb_port : BOCHS_DEFAULT_RFB_PORT;
    if (port != BOCHS_DEFAULT_RFB_PORT) {
        fprintf(stderr, "bochs_run: RFB ports are assigned by the host\n");
        return -1;
    }

    long cyl = disk_cylinders(cfg->disk_path);
    if (cyl < 0) {
        fprintf(stderr, "bochs_run: %s size is not a whole 2x32 geometry\n",
                cfg->disk_path);
        return -1;
    }
    long data_cyl = -1;
    if (cfg->data_disk_path) {
        data_cyl = disk_cylinders(cfg->data_disk_path);
        if (data_cyl < 0) {
            fprintf(stderr, "bochs_run: %s size is not a whole 2x32 geometry\n",
                    cfg->data_disk_path);
            return -1;
        }
    }

    char rc_path[BOCHS_PATH_MAX], fn[256];
    snprintf(fn, sizeof(fn), "%s.rc", name);
    if (join_path(rc_path, sizeof(rc_path), dir, fn) != 0) return -1;
    snprintf(fn, sizeof(fn), "%s.bochsrc", name);
    if (join_path(out->bochsrc_path, sizeof(out->bochsrc_path), dir, fn) != 0) return -1;
    snprintf(fn, sizeof(fn), "%s.serial", name);
    if (join_path(out->serial_path, sizeof(out->serial_path), dir, fn) != 0) return -1;
    snprintf(fn, sizeof(fn), "%s.bochs.log", name);
    if (join_path(out->log_path, sizeof(out->log_path), dir, fn) != 0) return -1;
    snprintf(fn, sizeof(fn), "%s.rfb.pgm", name);
    if (join_path(out->rfb_pgm_path, sizeof(out->rfb_pgm_path), dir, fn) != 0) return -1;
    snprintf(fn, sizeof(fn), "%s.rfb.ppm", name);
    if (join_path(out->rfb_ppm_path, sizeof(out->rfb_ppm_path), dir, fn) != 0) return -1;
    snprintf(fn, sizeof(fn), "%s.snap.bmp", name);
    if (join_path(out->snap_bmp_path, sizeof(out->snap_bmp_path), dir, fn) != 0) return -1;
    snprintf(fn, sizeof(fn), "%s.snap.ppm", name);
    if (join_path(out->snap_ppm_path, sizeof(out->snap_ppm_path), dir, fn) != 0) return -1;
    char bochs_snap[BOCHS_PATH_MAX];     /* where gui.cc writes, cwd=dir */
    if (join_path(bochs_snap, sizeof(bochs_snap), dir, "snapshot.bmp") != 0) return -1;
    /* Screendump runs Bochs with cwd=dir: every path Bochs sees is absolute
     * (the report keeps the caller's relative spellings). */
    BochsConfig rcfg = *cfg;
    if (!cfg->write_boot_disk) {
        if (join_path(out->boot_path, sizeof out->boot_path, dir, ".bochs-boot.XXXXXX") ||
            bochs_boot_copy(cfg->disk_path, out->boot_path)) {
            fprintf(stderr, "bochs_run: cannot create private boot copy\n");
            return -1;
        }
        rcfg.disk_path = out->boot_path;
    }
    char *abs_dir = NULL, *abs_disk = NULL, *abs_data = NULL, *abs_bios = NULL,
         *abs_vga = NULL;
    char abs_serial[BOCHS_PATH_MAX], abs_bochsrc[BOCHS_PATH_MAX], abs_rcfile[BOCHS_PATH_MAX];
    const char *child_serial = out->serial_path, *child_rc = rc_path,
               *child_bochsrc = out->bochsrc_path;
    /* Bochs writes its snapshot as snapshot.bmp in its working directory, so
     * a trace with S<name> steps runs it in the output directory too. */
    /* Detected by the token's letter, never by parsing: desktop-bochs makes
     * the parser perform its W waits. Only snapshot steps begin with S. */
    bool has_snap = false;
    for (const char *p = cfg->keys_script; p && *p;) {
        const char *end = strchr(p, ',');
        if (p[0] == 'S') has_snap = true;
        p = end ? end + 1 : NULL;
    }
    if (cfg->screendump_after || has_snap) {
        abs_dir = realpath(dir, NULL);
        abs_disk = realpath(rcfg.disk_path, NULL);
        abs_data = cfg->data_disk_path ? realpath(cfg->data_disk_path, NULL) : NULL;
        abs_bios = realpath(cfg->bios_path ? cfg->bios_path : BOCHS_DEFAULT_BIOS, NULL);
        abs_vga = realpath(cfg->vgabios_path ? cfg->vgabios_path : BOCHS_DEFAULT_VGABIOS, NULL);
        bool okp = abs_dir && abs_disk && abs_bios && abs_vga &&
                   (!cfg->data_disk_path || abs_data);
        snprintf(fn, sizeof(fn), "%s.serial", name);
        okp = okp && join_path(abs_serial, sizeof(abs_serial), abs_dir, fn) == 0;
        snprintf(fn, sizeof(fn), "%s.rc", name);
        okp = okp && join_path(abs_rcfile, sizeof(abs_rcfile), abs_dir, fn) == 0;
        snprintf(fn, sizeof(fn), "%s.bochsrc", name);
        okp = okp && join_path(abs_bochsrc, sizeof(abs_bochsrc), abs_dir, fn) == 0;
        if (!okp) {
            fprintf(stderr, "bochs_run: cannot resolve absolute paths for the screendump run\n");
            free(abs_dir); free(abs_disk); free(abs_data); free(abs_bios); free(abs_vga);
            return -1;
        }
        rcfg.disk_path = abs_disk;
        rcfg.data_disk_path = abs_data;
        rcfg.bios_path = abs_bios;
        rcfg.vgabios_path = abs_vga;
        child_serial = abs_serial;
        child_rc = abs_rcfile;
        child_bochsrc = abs_bochsrc;
    }

    /* A launch failure must never show an earlier run's content. */
    remove(out->serial_path);
    remove(out->log_path); /* discovery must never read an earlier run's port */
    remove(out->rfb_pgm_path);   /* a failed capture must not leave stale pixels */
    remove(out->rfb_ppm_path);
    remove(out->snap_bmp_path);
    remove(out->snap_ppm_path);
    remove(bochs_snap);

    /* rc file: auto-continue the debugger build. */
    {
        FILE *f = fopen(rc_path, "wb");
        if (!f) { fprintf(stderr, "bochs_run: cannot write %s\n", rc_path); return -1; }
        fputs("c\n", f);
        fclose(f);
    }
    int wrc = write_bochsrc(out->bochsrc_path, &rcfg, child_serial, cyl, data_cyl);
    free(abs_disk); free(abs_data); free(abs_bios); free(abs_vga);
    if (wrc != 0) {
        free(abs_dir);
        fprintf(stderr, "bochs_run: cannot write %s\n", out->bochsrc_path);
        return -1;
    }

    /* SIGPIPE off: a dropped RFB socket must not kill the harness. */
    signal(SIGPIPE, SIG_IGN);

    /* T<name> text captures drive the debugger through a stdin pipe; only
     * then, so an ordinary run's debugger stop still meets EOF and exits. */
    const char *text_elf = getenv("INITECH_TEXT_SCREEN_ELF");
    int dbg[2] = { -1, -1 };
    if (text_elf && *text_elf && pipe(dbg) != 0) { free(abs_dir); return -1; }
    pid_t pid = fork();
    if (pid < 0) {
        free(abs_dir);
        fprintf(stderr, "bochs_run: fork failed: %s\n", strerror(errno));
        return -1;
    }
    if (pid == 0) {
        /* Child: stdout+stderr -> log, stdin <- /dev/null. */
        int logfd = open(out->log_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        int nullfd = open("/dev/null", O_RDONLY);
        if (logfd >= 0) { dup2(logfd, 1); dup2(logfd, 2); }
        if (dbg[0] >= 0) { dup2(dbg[0], 0); close(dbg[0]); close(dbg[1]); }
        else if (nullfd >= 0) dup2(nullfd, 0);
        /* UTC for time0 and for a guest-set clock (emu/bochs_tz.h). */
        if (cfg->rtc_time0 > 0) setenv("TZ", BOCHS_CHILD_TZ, 1);
        if (bochs_preload_rfb() != 0) {
            fputs("bochs_run: cannot preload sibling bochs-rfb.so\n", stderr);
            _exit(126);
        }
        if (abs_dir && chdir(abs_dir) != 0) _exit(126);
        char *argv[] = {
            (char *)BOCHS_BIN, (char *)"-q",
            (char *)"-f", (char *)child_bochsrc,
            (char *)"-rc", (char *)child_rc,
            NULL
        };
        execvp(BOCHS_BIN, argv);
        _exit(127);   /* exec failed */
    }

    free(abs_dir);               /* the child has its own copy */
    if (dbg[0] >= 0) close(dbg[0]);
    out->launched = true;
    long long start = mono_ms();
    long long deadline = start + timeout_ms;
    long long renew_ceiling = start + 3LL * timeout_ms;
    off_t renew_seen = 0;

    /* Unblock the RFB wait so Bochs proceeds (give it part of the budget to
     * open the port). */
    int handshook = 0;
    long long rfb_deadline = start + (timeout_ms / 2 < 10000 ? 10000 : timeout_ms / 2);
    if (rfb_deadline > deadline) rfb_deadline = deadline;
    port=bochs_listener_port(out->log_path,pid,rfb_deadline);
    out->rfb_port=port;
    int rfb_fd = port?rfb_unblock(port, rfb_deadline, &handshook):-1;
    out->rfb_unblocked = (handshook != 0);
    RfbShadow rfb;
    memset(&rfb, 0, sizeof(rfb));
    rfb.fd = rfb_fd;
    rfb.input_deadline=deadline;
    if(cfg->keys_script) {
        rfb.input_log=fopen(out->log_path,"r");
        if(!rfb.input_log)rfb_fail(&rfb,"cannot open keyboard acknowledgement log");
    }

    /* Poll the SAME capture across guest RESET; never restart Bochs or clear
     * serial at reset. Ref: qemu.c wait_for_serial_marker_live and the locked
     * power traces. Missing completion is RED, even if expect_marker arrived.
     * Without quit_after the original deadline-driven boot legs are unchanged.
     *
     * Screendump (initech-u9gf): after the marker, request a full frame; once
     * one arrives (and a settle interval of guest run time has passed), keep
     * requesting full frames until two consecutive ones are byte-identical.
     * Only that stable frame is written: a frame torn by a paint in flight
     * cannot be graded (Law 2). */
    enum { SD_WAIT, SD_FIRST, SD_STABLE, SD_SNAP, SD_DONE } sd = SD_WAIT;
    unsigned long want_full = 0;
    long long sd_t = 0;
    unsigned char *snap = NULL;
    int status = 0;
    bool reaped = false, completed_shutdown = false;
    const char *key_next = cfg->keys_script;
    bool keys_started = false, key_down = false, quit_before_keys = false;
    long long key_at = 0;
    char *settle_page = NULL;          /* last T page while settling */
    size_t settle_len = 0;
    long long settle_deadline = 0;
    BochsTracePointer pointer = { .x = 320, .y = 240 };
    for (;;) {
        pid_t w = waitpid(pid, &status, WNOHANG);
        if (w == pid) { reaped = true; break; }
        if (w < 0 && errno != EINTR) break;
        rfb_pump(&rfb);
        if(rfb.err[0])break;
        if (cfg->renew_ms > 0) {
            int grew = BOCHS_SERIAL_PROGRESS(out->serial_path, &renew_seen);
            long long moved = emu_deadline_renew(deadline, renew_ceiling, mono_ms(), cfg->renew_ms, grew);
            if (moved != deadline) out->renewals++;
            deadline = moved;
            if (rfb.input_deadline) rfb.input_deadline = deadline;
        }
        if (key_next && !keys_started) {
            char *txt = read_file(out->serial_path, NULL);
            keys_started = txt && serial_marker_count(txt, cfg->keys_after) > 0;
            /* A leg may quit on the replay's own start marker (INITECHBASE's
             * SHELL-READY); only a completion that arrives mid-replay means
             * the guest ended before its input did. */
            quit_before_keys = keys_started && cfg->quit_after &&
                               serial_completion(txt, cfg->quit_after,
                                                 cfg->quit_after_count);
            free(txt);
        }
        if (key_next && keys_started && rfb.have_init && mono_ms() >= key_at) {
            const char *end = strchr(key_next, ',');
            BochsTraceStep step;
#ifdef BOCHS_TRACE_BIND_IDLE
            BOCHS_TRACE_BIND_IDLE(&rfb);
#endif
            if (!bochs_trace_parse(key_next, end ? (size_t)(end - key_next) : strlen(key_next), &step)) break;
            int delay = BOCHS_TRACE_STEP_MS;
            if (step.kind == BX_KEY) {
                if (!bochs_key_step(&rfb, &step,
                        rfb_key(key_next, end ? (size_t)(end-key_next) : strlen(key_next)),
                        &key_down, BOCHS_TRACE_TAP_KEYS)) break;
                if (BOCHS_TRACE_TAP_KEYS) delay *= 2;
                delay = BOCHS_TRACE_KEY_MS;
            } else if (step.kind == BX_WAIT) delay = step.delay;
            else if (step.kind == BX_SNAP) {
                /* The header-bar snapshot button writes Bochs's own
                 * lossless VGA picture; retry a retrace-skipped blank. */
                char bmp[BOCHS_PATH_MAX], ppm[BOCHS_PATH_MAX];
                const char *dir = cfg->output_dir ? cfg->output_dir : ".";
                bool got = false, blank = false;
                if (snprintf(bmp, sizeof bmp, "%s/%s.bmp", dir, step.name) >= (int)sizeof bmp ||
                    snprintf(ppm, sizeof ppm, "%s/%s.ppm", dir, step.name) >= (int)sizeof ppm) break;
                for (int tries = 0; tries < 3 && !got; tries++) {
                    remove(bochs_snap);
                    if (!rfb_click_header(&rfb, 640)) break;
                    long long until = mono_ms() + 15000;
                    int c = 0;
                    while (mono_ms() < until && (c = snapshot_complete(bochs_snap)) == 0) { rfb_pump(&rfb); sleep_ms(20); }
                    if (c <= 0 || rename(bochs_snap, bmp) != 0) break;
                    got = snapshot_to_ppm(bmp, ppm, &blank) && !blank;
                }
                if (!got) { fprintf(stderr, "bochs_run: S%s: snapshot FAILED\n", step.name); out->text_capture_failed = true; break; }
                fprintf(stderr, "[bochs] snapshot %s\n", ppm);
                delay = 0;
            }
            else if (step.kind == BX_TEXT) {
                const char *text_dir = cfg->output_dir ? cfg->output_dir : ".";
                const char *budget = getenv("INITECH_TEXT_SCREEN_SETTLE_MS");
                int settle_ms = budget ? atoi(budget) : 0, pending = 0;
                if (dbg[1] < 0 || bochs_text_capture(pid, dbg[1], out->log_path, text_elf,
                                                     text_dir, step.name, settle_ms > 0 ? &pending : NULL) != 0) {
                    if (dbg[1] < 0) fprintf(stderr, "bochs_run: T%s needs INITECH_TEXT_SCREEN_ELF\n", step.name);
                    out->text_capture_failed = true;
                    break;
                }
                delay = 0;
                /* INITECH_TEXT_SCREEN_SETTLE_MS=N (initech-5beoa, forms stage
                 * 2b): capture again every 100 ms until the console's keyboard
                 * ring is empty and two consecutive pages are byte-identical,
                 * failing after N ms. */
                if (settle_ms > 0) {
                    char screen[4096];
                    size_t len = 0;
                    char *page = NULL;
                    if (snprintf(screen, sizeof screen, "%s/%s.screen", text_dir, step.name) < (int)sizeof screen)
                        page = read_file(screen, &len);
                    if (!page) { out->text_capture_failed = true; break; }
                    if (pending || !settle_page || len != settle_len || memcmp(settle_page, page, len)) {
                        if (!settle_page) settle_deadline = mono_ms() + settle_ms;
                        free(settle_page);
                        settle_page = page;
                        settle_len = len;
                        if (mono_ms() >= settle_deadline) {
                            fprintf(stderr, "bochs_run: T%s: page still changing or %d keys unread after %d ms\n",
                                    step.name, pending, settle_ms);
                            out->text_capture_failed = true;
                            break;
                        }
                        key_at = mono_ms() + 100;
                        continue;
                    }
                    free(page);
                    free(settle_page);
                    settle_page = NULL;
                }
            } else {
                unsigned x, y, buttons;
                int consumed = bochs_trace_pointer_next(&pointer, &step, &x, &y, &buttons);
                if (!rfb_pointer_event(&rfb, x, y, buttons)) break;
#ifdef BOCHS_TRACE_POINTER_SETTLE
                /* Phase 4 on: the model is at the clipped corner or later. */
                if (pointer.phase >= 4 &&
                    !BOCHS_TRACE_POINTER_SETTLE(&rfb, &pointer)) break;
#endif
                delay = pointer.hold_ms;
                if (!consumed) { key_at = mono_ms() + delay; continue; }
                /* Consecutive button edges replay a click or double-click.
                 * Two movement delays plus RFB polling can exceed Finder's
                 * 20-tick double-click interval before the second press. */
                if (step.kind == BX_BUTTON && end && end[1] == 'l')
                    delay = BOCHS_TRACE_KEY_MS;
            }
            if (!key_down) {
                if (step.kind == BX_KEY) out->keys_sent++;
                key_next = end ? end + 1 : NULL;
            }
            key_at = mono_ms() + delay;
        }
        if (cfg->quit_after || (cfg->screendump_after && sd == SD_WAIT)) {
            char *txt = read_file(out->serial_path, NULL);
            bool complete = cfg->quit_after && txt &&
                            serial_completion(txt, cfg->quit_after,
                                              cfg->quit_after_count);
            if (cfg->screendump_after && sd == SD_WAIT && !key_next && txt &&
                serial_marker_count(txt, cfg->screendump_after) > 0) {
                out->screendump_marker_found = true;
                if (rfb_request_full(&rfb)) {
                    want_full = rfb.full_frames + 1;
                    sd_t = mono_ms() + 1000;
                    sd = SD_FIRST;
                } else {
                    rfb_fail(&rfb, "cannot send FramebufferUpdateRequest");
                }
            }
            free(txt);
            /* Fail loud (Rule 2): under the old free-running Bochs clock the
             * copybreak guest reached FLAIR-LIVE-OK and halted before the
             * first RFB packet, and the rest of the trace went to a dead
             * guest while the driver still said OK=1 (initech-kxrk). */
            if (complete && key_next && keys_started && !key_down &&
                !quit_before_keys) {
                if (trace_rest_has_input(key_next)) {
                    out->trace_late = true;
                    break;
                }
                key_next = NULL;    /* only pauses were left */
            }
            if (complete && !cfg->screendump_after && !key_next) {
                completed_shutdown = true;
                break;
            }
        }
        if (sd == SD_FIRST && rfb.full_frames >= want_full && mono_ms() >= sd_t) {
            free(snap);
            snap = malloc((size_t)rfb.w * rfb.h);
            if (!snap) { rfb_fail(&rfb, "out of memory"); break; }
            memcpy(snap, rfb.fb, (size_t)rfb.w * rfb.h);
            if (!rfb_request_full(&rfb)) break;
            want_full = rfb.full_frames + 1;
            sd_t = mono_ms() + 500;
            sd = SD_STABLE;
        } else if (sd == SD_STABLE && rfb.full_frames >= want_full && mono_ms() >= sd_t) {
            if (memcmp(snap, rfb.fb, (size_t)rfb.w * rfb.h) == 0) {
                out->screendump_ok =
                    rfb_write_capture(rfb.fb, rfb.w, rfb.h,
                                      out->rfb_pgm_path, out->rfb_ppm_path);
                if (!out->screendump_ok) break;
                /* The lossless twin, taken while the frame is stable. The
                 * guest width is the RFB window minus nothing Bochs reports;
                 * the only VBE geometry the guest may set here is 640. */
                if (!rfb_click_header(&rfb, 640)) break;
                out->snapshot_tries = 1;
                sd_t = mono_ms() + 15000;
                sd = SD_SNAP;
                continue;
            }
            memcpy(snap, rfb.fb, (size_t)rfb.w * rfb.h);
            if (!rfb_request_full(&rfb)) break;
            want_full = rfb.full_frames + 1;
            sd_t = mono_ms() + 500;
        }
        if (sd == SD_SNAP) {
            int c = snapshot_complete(bochs_snap);
            if (c < 0) break;                    /* malformed: RED, not graded */
            if (c > 0) {
                bool blank = false;
                if (rename(bochs_snap, out->snap_bmp_path) != 0) break;
                out->snapshot_ok = snapshot_to_ppm(out->snap_bmp_path,
                                                   out->snap_ppm_path, &blank);
                if (out->snapshot_ok && blank && out->snapshot_tries < 3) {
                    out->snapshot_ok = false;    /* retrace-skipped refresh */
                    remove(out->snap_ppm_path);
                    if (!rfb_click_header(&rfb, 640)) break;
                    out->snapshot_tries++;
                    sd_t = mono_ms() + 15000;
                } else {
                    sd = SD_DONE;
                    completed_shutdown = out->snapshot_ok && out->screendump_ok;
                    break;
                }
            } else if (mono_ms() >= sd_t) {
                break;
            }
        }
        if (rfb.err[0] && cfg->screendump_after) break;
        if (mono_ms() >= deadline) {
            out->timed_out = true;
            break;
        }
        sleep_ms(sd == SD_WAIT && !key_next ? 100 : 20);
    }
    /* A frontend marker wait or snapshot may consume the remaining budget.
     * Completion observed inside that callback cannot extend the deadline. */
    if (mono_ms() >= deadline) out->timed_out = true;
    out->deadline_ms = deadline - start;
    free(snap);
    free(settle_page);
    out->rfb_width = rfb.w;
    out->rfb_height = rfb.h;
    out->rfb_full_frames = rfb.full_frames;
    snprintf(out->rfb_error, sizeof(out->rfb_error), "%s", rfb.err);
    out->rfb_infra = rfb.err[0] && !rfb.guest_err;
    free(rfb.rx);
    free(rfb.fb);

    /* Recheck before signalling: a spontaneously dead child is not our stop. */
    if (!reaped && waitpid(pid, &status, WNOHANG) == pid) reaped = true;
    if (!reaped) {
        out->harness_stopped = true;
        if (kill(pid, SIGTERM) == 0 && completed_shutdown)
            out->shutdown_requested = true;
        long long grace = mono_ms() + 1500;
        while (mono_ms() < grace) {
            if (waitpid(pid, &status, WNOHANG) == pid) { reaped = true; break; }
            sleep_ms(50);
        }
        if (!reaped) {
            kill(pid, SIGKILL);
            pid_t waited;
            do { waited = waitpid(pid, &status, 0); } while (waited < 0 && errno == EINTR);
            reaped = waited == pid;
        }
    }
    if (rfb_fd >= 0) close(rfb_fd);
    if (dbg[1] >= 0) close(dbg[1]);

    out->reaped = reaped;
    if (reaped && WIFEXITED(status)) {
        out->exit_code = WEXITSTATUS(status);
        out->term_signal = 0;
    } else if (reaped && WIFSIGNALED(status)) {
        out->exit_code = -1;
        out->term_signal = WTERMSIG(status);
    } else {
        out->exit_code = -1;
    }

    /* Only our unique private clone belongs to this harness. Never remove
     * locks beside source images or caller-supplied writable data. */
    if (!cfg->write_boot_disk) {
        char lock[BOCHS_PATH_MAX];
        if (snprintf(lock, sizeof(lock), "%s.lock", out->boot_path) < (int)sizeof(lock))
            remove(lock);
    }

    /* Serial capture. */
    {
        size_t len = 0;
        char *txt = read_file(out->serial_path, &len);
        if (txt) { strip_cr(txt, &len); out->serial_text = txt; out->serial_len = len; }
        else { out->serial_text = calloc(1, 1); out->serial_len = 0; }
    }

    /* Fault scan: a triple fault on this Bochs shows as the CPU "3rd (13)
     * exception" line and/or an interrupt with "IDT.limit = 0x0" in the log. */
    {
        size_t llen = 0;
        char *log = read_file(out->log_path, &llen);
        if (log) {
            if (strstr(log, "3rd (13) exception") != NULL ||
                strstr(log, "IDT.limit = 0x0") != NULL) {
                out->triple_fault = true;
            }
            free(log);
        }
    }

    /* Marker: line-exact (the marker on its own line), matching the Makefile
     * grep "^MARKER$" semantics, so a substring of a longer line never
     * false-passes. */
    if (cfg->expect_marker && out->serial_text) {
        size_t mlen = strlen(cfg->expect_marker);
        const char *s = out->serial_text;
        while (*s) {
            const char *nl = strchr(s, '\n');
            size_t linelen = nl ? (size_t)(nl - s) : strlen(s);
            if (linelen == mlen && memcmp(s, cfg->expect_marker, mlen) == 0) {
                out->marker_found = true;
                break;
            }
            if (!nl) break;
            s = nl + 1;
        }
    }

    if (cfg->quit_after && out->serial_text) {
        out->quit_markers_seen = serial_marker_count(out->serial_text, cfg->quit_after);
        out->quit_marker_found = serial_completion(out->serial_text, cfg->quit_after,
                                                   cfg->quit_after_count);
    }

    (void)rfb_input_quiet(&rfb);
    if(rfb.input_log)fclose(rfb.input_log);
    snprintf(out->rfb_error, sizeof(out->rfb_error), "%s", rfb.err);
    out->rfb_infra = rfb.err[0] && !rfb.guest_err;
    out->ok = bochs_verdict(cfg, out, !key_next && !rfb.err[0]);
    return 0;
}
