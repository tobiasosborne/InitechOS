/*
 * qemu_main.c -- CLI wrapper around the QEMU oracle harness
 *
 * beads: initech-f2s ("QEMU harness ...").
 * Ref:   PRD Sec 8 (the QEMU signals); CLAUDE.md Law 2 (oracle is truth),
 *        Rule 2 (fail fast/loud), Rule 12 (ASCII-clean).
 *
 * Manual driver for the harness. Exit status mirrors the oracle verdict:
 *   0  -> result.ok (launched, no timeout, no triple fault, no guest
 *         errors, and the expected marker -- if any -- was found)
 *   1  -> the guest run failed an expectation (a real RED signal)
 *   2  -> harness-level / usage error
 *
 * This makes the wrapper usable directly as a gate from make/shell.
 *
 * Usage:
 *   qemu_harness --kernel <elf> [--expect "MARKER"] [--screendump]
 *                [--gdb] [--timeout-ms N] [--name LABEL] [--out DIR]
 *   qemu_harness --disk <img.raw> [...]
 */

#include "qemu.h"
#include "run_status.h"

#include <stdio.h>
#include <errno.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>

static void usage(const char *argv0)
{
    fprintf(stderr,
        "usage: %s (--kernel ELF | --disk IMG) [options]\n"
        "  --boot-rw          open the --disk boot image writable (default: private overlay,\n"
        "                     a read-only share, so concurrent runs under make -j do not collide)\n"
        "  --disk2 IMG        attach a 2nd raw disk on the IDE primary SLAVE\n"
        "                     (if=ide,index=1); the kernel mounts it over ATA\n"
        "  --expect MARKER    assert MARKER substring present on serial\n"
        "  --keys SPEC        inject keystrokes via QMP send-key after boot;\n"
        "                     SPEC is comma-separated qcode tokens, e.g.\n"
        "                     \"d,i,r,ret\" (letters/digits, ret, spc); a token\n"
        "                     may be a CHORD, e.g. \"ctrl-n\" (one send-key with\n"
        "                     both qcodes pressed together)\n"
        "  --speaker-wav FILE record the PC speaker to FILE (wav)\n"
        "  --keys-after MARK  wait for MARK on serial before injecting --keys\n"
        "                     (else a fixed startup delay is used); ALSO gates\n"
        "                     --mouse injection (same trigger)\n"
        "  --keys-after-ms N  QEMU CPU idle budget for --keys-after (4000 ms);\n"
        "                     new serial bytes renew it, within --timeout-ms\n"
        "  --keys-ack MARK    wait for a NEW guest release echo after each\n"
        "                     --keys stroke, --mouse k stroke or Kkey:0;\n"
        "                     e.g. 'FLAIR-EVT what=4 ' (no bare modifiers);\n"
        "                     uses explicit make/break, no QMP hold timer;\n"
        "                     missing echo stops injection and fails the run\n"
        "  --quit-after MARK  after all input, wait for MARK on serial before\n"
        "                     quitting qemu (the guest's work-complete marker;\n"
        "                     CPU idle budget = timeout-1000, renewed by serial\n"
        "                     progress; shares --timeout-ms, ends on exit;\n"
        "                     unseen => quit_after_found=0, OK=0)\n"
        "  --quit-after-count N\n"
        "                     wait for the N-th occurrence of the --quit-after\n"
        "                     MARK (default 1) -- a rebooted guest re-prints its\n"
        "                     boot markers on the same serial capture\n"
        "  --allow-reboot     omit -no-reboot: a guest reset (e.g. the 8042\n"
        "                     0xFE pulse of Special > Restart) REBOOTS the VM\n"
        "                     instead of exiting qemu; triple-fault detection\n"
        "                     (the -d log strings) is unchanged\n"
        "  --legacy-quit      initech-qed1: explicit opt-out of the bare-\n"
        "                     injection safety check below. Reserved for a\n"
        "                     genuinely fire-and-forget leg (documented in the\n"
        "                     Makefile comment right above the invocation).\n"
        "  --mouse SPEC       inject relative-mouse events via QMP input-send-\n"
        "                     event after boot; SPEC is comma-separated tokens:\n"
        "                     \"m<dx>:<dy>\" move, \"l1\"/\"l0\" left btn down/up,\n"
        "                     \"r1\"/\"r0\" right, \"M1\"/\"M0\" middle (IRQ12),\n"
        "                     \"k<chord>\" one keystroke IN STREAM ORDER, e.g.\n"
        "                     \"kctrl-n\" (the only way to key AFTER a click),\n"
        "                     \"K<key>:<0|1>\" one key press/release, e.g.\n"
        "                     \"Kctrl:1\" ... \"Kctrl:0\", \"w<ms>\" hold all state\n"
        "  --screendump       QMP screendump to <out>/<name>.ppm\n"
        "  --screendump-after MARK\n"
        "                     wait for MARK on serial before the --screendump\n"
        "                     grab (the guest signals paint-complete); the\n"
        "                     wall-clock timeout stays the hard backstop\n"
        "  --screendump-after-count N\n"
        "                     the --screendump-after MARK must have been seen\n"
        "                     N times on serial (default 1)\n"
        "  --record           dump one PPM frame per injected input event\n"
        "                     (plus an initial and a final frame) to\n"
        "                     <out>/<name>_frame_%%05d.ppm -- the raw material\n"
        "                     for the ffmpeg clip (make record-flair)\n"
        "  --record-settle-ms N\n"
        "                     paint-settle drain before each frame grab\n"
        "                     (default 120)\n"
        "  --record-end-marker MARK\n"
        "                     the guest's end-of-life marker (FLAIR-LIVE-OK);\n"
        "                     every --record event injected after MARK is on\n"
        "                     serial went to a halted guest: counted, shouted,\n"
        "                     and the run is NOT ok (bead initech-mfrb)\n"
        "  --record-sync      take each --record frame only at a guest-served\n"
        "                     sync point (COM2 request/ack handshake; needs a\n"
        "                     -DFLAIR_RECORD_SYNC kernel; bead initech-x8gsi.1)\n"
        "  --rtc-base ISO     pin the guest RTC to a fixed instant via\n"
        "                     `-rtc base=ISO` (e.g. 2026-06-09T12:34:56) so the\n"
        "                     clock oracle is deterministic\n"
        "  --rtc-wall         let the guest RTC follow the host clock (default: pinned\n"
        "                     to 1992-03-01T09:00:00 unless --rtc-base is given)\n"
        "  --rtc-deterministic\n"
        "                     tie the pinned RTC to instructions-retired\n"
        "                     (`-icount shift=4,sleep=on -accel tcg`) instead\n"
        "                     of host wall-clock time, so an exact-second\n"
        "                     assertion holds under host load (initech-lmkp)\n"
        "  --gdb              add -s -S (gdb stub on :1234, halted)\n"
        "  --timeout-ms N     wall-clock kill deadline (default %d)\n"
        "  --name LABEL       output filename label (default \"qemu\")\n"
        "  --out DIR          output dir (default \"build\")\n"
        "  --serial-stdout    echo captured serial text to stdout\n",
        argv0, QEMU_DEFAULT_TIMEOUT_MS);
}

int main(int argc, char **argv)
{
    QemuConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    int serial_stdout = 0;

    bool rtc_wall = false; /* --rtc-wall: the one opt-out from the pinned default */
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
#define NEED_ARG()                                            \
    do {                                                      \
        if (i + 1 >= argc) {                                  \
            fprintf(stderr, "%s: %s needs an argument\n",     \
                    argv[0], a);                              \
            return 2;                                         \
        }                                                     \
    } while (0)
        if (strcmp(a, "--kernel") == 0) {
            NEED_ARG();
            cfg.kernel_path = argv[++i];
        } else if (strcmp(a, "--disk") == 0) {
            NEED_ARG();
            cfg.disk_path = argv[++i];
        } else if (strcmp(a, "--disk2") == 0) {
            NEED_ARG();
            cfg.data_disk_path = argv[++i];
        } else if (strcmp(a, "--expect") == 0) {
            NEED_ARG();
            cfg.expect_marker = argv[++i];
        } else if (strcmp(a, "--keys") == 0) {
            NEED_ARG();
            cfg.keys_spec = argv[++i];
        } else if (strcmp(a, "--keys-after") == 0) {
            NEED_ARG();
            cfg.keys_after = argv[++i];
        } else if (strcmp(a, "--keys-after-ms") == 0) {
            NEED_ARG();
            cfg.keys_after_ms = atoi(argv[++i]);
        } else if (strcmp(a, "--keys-ack") == 0) {
            NEED_ARG();
            cfg.keys_ack = argv[++i];
        } else if (strcmp(a, "--quit-after") == 0) {
            NEED_ARG();
            cfg.quit_after = argv[++i];
        } else if (strcmp(a, "--quit-after-count") == 0) {
            NEED_ARG();
            cfg.quit_after_count = atoi(argv[++i]);
        } else if (strcmp(a, "--allow-reboot") == 0) {
            cfg.allow_reboot = true;
        } else if (strcmp(a, "--boot-rw") == 0) {
            cfg.boot_rw = true;
        } else if (strcmp(a, "--legacy-quit") == 0) {
            cfg.legacy_quit = true;
        } else if (strcmp(a, "--mouse") == 0) {
            NEED_ARG();
            cfg.mouse_spec = argv[++i];
        } else if (strcmp(a, "--screendump") == 0) {
            cfg.enable_qmp_screendump = true;
        } else if (strcmp(a, "--screendump-after") == 0) {
            NEED_ARG();
            cfg.screendump_after = argv[++i];
        } else if (strcmp(a, "--screendump-after-count") == 0) {
            NEED_ARG();
            cfg.screendump_after_count = atoi(argv[++i]);
        } else if (strcmp(a, "--record") == 0) {
            cfg.record_frames = true;
        } else if (strcmp(a, "--record-settle-ms") == 0) {
            NEED_ARG();
            cfg.record_settle_ms = atoi(argv[++i]);
        } else if (strcmp(a, "--record-end-marker") == 0) {
            NEED_ARG();
            cfg.record_end_marker = argv[++i];
        } else if (strcmp(a, "--record-sync") == 0) {
            cfg.record_sync = true;
        } else if (strcmp(a, "--rtc-base") == 0) {
            NEED_ARG();
            cfg.rtc_base = argv[++i];
        } else if (strcmp(a, "--speaker-wav") == 0) {
            NEED_ARG();
            cfg.speaker_wav = argv[++i];
        } else if (strcmp(a, "--rtc-deterministic") == 0) {
            cfg.rtc_deterministic = true;
        } else if (strcmp(a, "--rtc-wall") == 0) {
            rtc_wall = true;
        } else if (strcmp(a, "--gdb") == 0) {
            cfg.enable_gdb = true;
        } else if (strcmp(a, "--timeout-ms") == 0) {
            NEED_ARG();
            cfg.timeout_ms = atoi(argv[++i]);
        } else if (strcmp(a, "--name") == 0) {
            NEED_ARG();
            cfg.name = argv[++i];
        } else if (strcmp(a, "--out") == 0) {
            NEED_ARG();
            cfg.output_dir = argv[++i];
        } else if (strcmp(a, "--serial-stdout") == 0) {
            serial_stdout = 1;
        } else if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0) {
            usage(argv[0]);
            return 2;
        } else {
            fprintf(stderr, "%s: unknown argument: %s\n", argv[0], a);
            usage(argv[0]);
            return 2;
        }
#undef NEED_ARG
    }

    if (!cfg.kernel_path && !cfg.disk_path) {
        fprintf(stderr, "%s: need --kernel or --disk\n", argv[0]);
        usage(argv[0]);
        return 2;
    }

    if (cfg.quit_after_count > 1 &&
        (cfg.quit_after == NULL || cfg.quit_after[0] == '\0')) {
        fprintf(stderr, "%s: --quit-after-count needs --quit-after\n", argv[0]);
        return 2;
    }

    /* initech-qed1: a gate that injects --keys/--mouse and asserts on guest
     * output must not rely on the legacy "QMP quit ~400 ms after the last
     * injected key" path (qemu.c qmp_session step 5) to have given the guest
     * enough time to print. Under host load the guest may not have printed
     * yet when the harness quits, and the gate goes RED for no reason but
     * host business -- CLAUDE.md Law 2: a gate that can go RED because the
     * HOST was busy is not an oracle. Require the caller to name a completion
     * marker (--quit-after), a post-input screendump budget (--screendump-
     * after, which the harness waits on before grabbing the frame the gate
     * actually grades) or --record (per-event frames, settled + grabbed
     * before the legacy quit), or to explicitly opt out via --legacy-quit
     * (reserved for a genuinely fire-and-forget leg, e.g. an absence-only
     * assertion or a guest that intentionally hangs -- see the Makefile
     * comment at the call site). Rule 6 proof: HARNESS_MUTATE_NO_BARE_KEYS_CHECK
     * disables this block so make test-harness-bare-keys-mutant can show a
     * deliberately-bare invocation passing where the real harness refuses. */
    {
        bool has_injection = (cfg.keys_spec && cfg.keys_spec[0] != '\0') ||
                             (cfg.mouse_spec && cfg.mouse_spec[0] != '\0');
        bool has_completion = (cfg.quit_after && cfg.quit_after[0] != '\0') ||
                              (cfg.screendump_after && cfg.screendump_after[0] != '\0') ||
                              cfg.record_frames;
#ifndef HARNESS_MUTATE_NO_BARE_KEYS_CHECK
        if (has_injection && !has_completion && !cfg.legacy_quit) {
            fprintf(stderr,
                "%s: --keys/--mouse given without --quit-after, a post-input\n"
                "  screendump budget (--screendump-after / --record), or an\n"
                "  explicit --legacy-quit opt-out.\n"
                "  The harness quits ~400 ms after the last injected key/mouse\n"
                "  event; a gate that can go RED because the HOST was busy is\n"
                "  not an oracle (CLAUDE.md Law 2; bead initech-qed1). Name the\n"
                "  guest's completion marker, or pass --legacy-quit with a\n"
                "  Makefile comment explaining why this leg is genuinely\n"
                "  fire-and-forget.\n", argv[0]);
            return 2;
        }
#else
        (void)has_injection;
        (void)has_completion;
#endif
    }

    QemuResult res;
    /* Rule 11 (reproducible everything): no gate may depend on the wall clock. The R3.6
     * menu-bar clock paints the guest RTC, so an unpinned run that crosses a minute
     * changes menu-bar pixels (seen on test-flair-app-launch 2026-10-17). Every run
     * boots at a fixed instant unless a gate pins its own --rtc-base; --rtc-wall is
     * the documented, explicit opt-out. */
    if (!rtc_wall && (cfg.rtc_base == NULL || cfg.rtc_base[0] == '\0'))
        cfg.rtc_base = "1992-03-01T09:00:00";
    if (qemu_run(&cfg, &res) != 0) {
        fprintf(stderr, "%s: harness failure\n", argv[0]);
        emu_record_infra("qemu_harness", EMU_EXIT_HARNESS, 0, 0, 0, 0);
        qemu_result_free(&res);
        return 2;
    }

    if (serial_stdout) {
        fputs(res.serial_text, stdout);
        if (res.serial_len > 0 && res.serial_text[res.serial_len - 1] != '\n') {
            fputc('\n', stdout);
        }
    }

    /* Report card to stderr so --serial-stdout stays clean. */
    fprintf(stderr,
        "[harness] launched=%d timed_out=%d exit=%d signal=%d\n"
        "[harness] serial_len=%zu marker_found=%d (expect=%s)\n"
        "[harness] triple_fault=%d cpu_reset=%d guest_errors=%d\n"
        "[harness] keys_sent=%d mouse_events_sent=%d screendump_taken=%d path=%s\n"
        "[harness] frames_taken=%d\n"
        "[harness] quit_after_found=%d (quit_after=%s)\n",
        res.launched, res.timed_out, res.exit_code, res.term_signal,
        res.serial_len, res.marker_found,
        cfg.expect_marker ? cfg.expect_marker : "(none)",
        res.triple_fault, res.cpu_reset_count, res.guest_errors,
        res.keys_sent, res.mouse_events_sent, res.screendump_taken,
        res.screendump_taken ? res.screendump_path : "(none)",
        res.frames_taken,
        res.quit_marker_found,
        cfg.quit_after ? cfg.quit_after : "(none)");
    /* Only record runs that name an end marker get the line (bead
     * initech-mfrb), so every other gate's report card is unchanged. */
    if (cfg.record_frames && cfg.record_end_marker) {
        fprintf(stderr,
            "[harness] record_events_after_end=%d first_dead_event=%d "
            "(end_marker=%s)\n",
            res.record_events_after_end, res.record_first_dead_event,
            cfg.record_end_marker);
    }
    fprintf(stderr, "[harness] OK=%d\n", res.ok);

    /* factory/README.md, Emulator exit status: an incomplete run is never a verdict. */
    /* isa-debug-exit makes every guest verdict exit odd ((v << 1) | 1); 0 is
     * a normal quit. Any other status is QEMU's own failure. */
    int bad_exit = res.term_signal == 0 && res.exit_code != 0 && (res.exit_code & 1) == 0;
    int abnormal = emu_ended_abnormally(res.reap_failed, res.term_signal, res.harness_stopped, bad_exit) ||
                   res.qmp_infra;
    if (res.qmp_infra)
        fprintf(stderr, "[harness] INCOMPLETE: the QMP session failed on the harness's own channel\n");
    else if (abnormal)
        fprintf(stderr, "[harness] INCOMPLETE: qemu ended abnormally (exit=%d signal=%d harness_stopped=%d reap_failed=%d)\n",
                res.exit_code, res.term_signal, res.harness_stopped, res.reap_failed);
    int rc = emu_run_status(res.ok, res.launched, res.timed_out, res.serial_len, res.triple_fault, abnormal);
    emu_record_infra("qemu_harness", rc, res.launched, res.timed_out, res.serial_len, abnormal);
    /* Keep the fault trace on successful runs for the outside smoke oracle. */
    qemu_result_free(&res);
    return rc;
}
