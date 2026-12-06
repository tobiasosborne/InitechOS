/* speaker-events: what the PC speaker did during an emulator run.
 *
 *   speaker-events bochs RUN.bochs.log   (bochs_harness --speaker-log)
 *   speaker-events wav SPEAKER.wav       (qemu_harness --speaker-wav)
 *
 * Bochs: replays the PIT port writes the log reports. Control word 43h
 * selects channel 2 (bits 7-6 = 10), its access mode and counter mode; 42h
 * loads the count; the speaker sounds while port 61h has bits 0 (timer 2
 * gate) and 1 (speaker data) both set. Each off-to-on edge prints
 * "beep HZ Hz", HZ = 1193182 / count (IBM PC/AT Technical Reference,
 * 8254 timer and system port B). A final line gives "beeps N".
 *
 * QEMU: its wav audio device holds only the time the speaker sounds, so
 * the reader prints "sound MS ms HZ Hz": the sounding time, and the
 * frequency from zero crossings of the first channel. A silent run gives
 * an empty or header-only file and prints "sound 0 ms 0 Hz".
 * (initech-5beoa: F14 bell evidence.) */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fail(const char *what, const char *path)
{
    fprintf(stderr, "speaker-events: %s: %s\n", path, what);
    return 1;
}

static int bochs(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return fail("cannot open", path);
    char line[4096];
    unsigned count = 0, low = 0, access = 0, mode = 0;
    int want_high = 0, gate_on = 0, beeps = 0;
    while (fgets(line, sizeof line, f)) {
        const char *p = strstr(line, "[PIT   ] write to port 0x00");
        unsigned port, value;
        if (!p || sscanf(p, "[PIT   ] write to port 0x%x, value = 0x%x", &port, &value) != 2)
            continue;
        value &= 0xff;
        if (port == 0x43 && (value >> 6) == 2) {
            access = (value >> 4) & 3;
            mode = (value >> 1) & 7;
            want_high = 0;
        } else if (port == 0x42) {
            if (access == 1) count = value;
            else if (access == 2) count = value << 8;
            else if (access == 3) {
                if (!want_high) { low = value; want_high = 1; }
                else { count = low | (value << 8); want_high = 0; }
            }
        } else if (port == 0x61) {
            int on = (value & 3) == 3;
            if (on && !gate_on) {
                /* A count of 0 means 65536. Modes 3 and 7 give a square wave. */
                unsigned divisor = count ? count : 65536;
                if (mode == 3 || mode == 7)
                    printf("beep %u Hz\n", (unsigned)((1193182u + divisor / 2) / divisor));
                else
                    printf("beep mode %u\n", mode);
                beeps++;
            }
            gate_on = on;
        }
    }
    fclose(f);
    printf("beeps %d\n", beeps);
    return 0;
}

static uint32_t le32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static unsigned le16(const unsigned char *p) { return p[0] | p[1] << 8; }

static int wav(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return fail("cannot open", path);
    unsigned char head[12], chunk[8], fmt[16];
    size_t got = fread(head, 1, sizeof head, f);
    if (got == 0) { fclose(f); printf("sound 0 ms 0 Hz\n"); return 0; }
    if (got != sizeof head || memcmp(head, "RIFF", 4) || memcmp(head + 8, "WAVE", 4)) {
        fclose(f);
        return fail("not a RIFF WAVE file", path);
    }
    unsigned channels = 0, rate = 0, bits = 0;
    long long samples = 0, crossings = 0, first_cross = -1, last_cross = -1;
    int have_fmt = 0, last_sign = 0;
    while (fread(chunk, 1, 8, f) == 8) {
        uint32_t size = le32(chunk + 4);
        if (!memcmp(chunk, "fmt ", 4)) {
            if (size < 16 || fread(fmt, 1, 16, f) != 16) { fclose(f); return fail("short fmt chunk", path); }
            if (le16(fmt) != 1) { fclose(f); return fail("not PCM", path); }
            channels = le16(fmt + 2);
            rate = le32(fmt + 4);
            bits = le16(fmt + 14);
            if (!channels || !rate || bits != 16) { fclose(f); return fail("expected 16-bit PCM", path); }
            have_fmt = 1;
            if (fseek(f, (long)(size - 16 + (size & 1)), SEEK_CUR)) break;
        } else if (!memcmp(chunk, "data", 4) && have_fmt) {
            /* QEMU leaves the data size 0 until it closes the file; read
             * to the end in that case. */
            unsigned char frame[64];
            unsigned frame_bytes = channels * 2;
            if (frame_bytes > sizeof frame) { fclose(f); return fail("too many channels", path); }
            uint64_t left = size ? size : UINT64_MAX;
            while (left >= frame_bytes && fread(frame, 1, frame_bytes, f) == frame_bytes) {
                int16_t v = (int16_t)le16(frame);
                int sign = v > 0 ? 1 : v < 0 ? -1 : 0;
                if (sign && last_sign && sign != last_sign) {
                    if (first_cross < 0) first_cross = samples;
                    last_cross = samples;
                    crossings++;
                }
                if (sign) last_sign = sign;
                samples++;
                left -= frame_bytes;
            }
            break;
        } else if (fseek(f, (long)(size + (size & 1)), SEEK_CUR)) {
            break;
        }
    }
    fclose(f);
    if (!have_fmt) return fail("no fmt chunk", path);
    long long ms = samples * 1000 / rate;
    /* Whole half periods between the first and last crossing: over the
     * whole capture a bell cut short by the harness reads low (a 34 ms
     * square wave of 900 Hz read 885 Hz). */
    long long span = last_cross - first_cross;
    long long hz = crossings > 1 && span > 0
        ? ((crossings - 1) * (long long)rate + span) / (2 * span) : 0;
    printf("sound %lld ms %lld Hz\n", ms, hz);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "bochs")) return bochs(argv[2]);
    if (argc == 3 && !strcmp(argv[1], "wav")) return wav(argv[2]);
    fprintf(stderr, "usage: speaker-events bochs RUN.bochs.log | wav SPEAKER.wav\n");
    return 2;
}
