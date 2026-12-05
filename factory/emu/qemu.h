/*
 * qemu.h -- InitechOS QEMU oracle harness (public API)
 *
 * beads: initech-f2s ("QEMU harness: boot, serial capture, gdb stub,
 *        QMP screendump, triple-fault detect")
 * Ref:   PRD Sec 8 "Oracle & Test Infrastructure" -- the QEMU signals:
 *          gdb stub (-s -S) + symbols; QMP `screendump`; `-serial` printf;
 *          `-d int,guest_errors,cpu_reset`; triple-fault detect.
 *        CLAUDE.md Law 2 ("the oracle is the truth") -- a false-green
 *          harness is the worst possible outcome, so the result struct
 *          surfaces every failure mode explicitly.
 *        CLAUDE.md Rule 2 ("fail fast, fail loud").
 *        CLAUDE.md Rule 12 (ASCII-clean source).
 *
 * The harness launches `qemu-system-i386` on a freestanding guest binary
 * and returns structured debug signals. It is FACTORY code -- C only
 * (CLAUDE.md Law 3). It never drives gdb itself; it only wires the flags.
 *
 * Boot mechanism (per the multiboot1 spec): with `-kernel <elf>` QEMU's
 * built-in loader lands a multiboot1 ELF in 32-bit protected mode, A20 on,
 * flat segments -- so the self-test fixtures do NOT need the real
 * MBR/A20/GDT boot (that is a separate task: the tracer boot, M1).
 * A raw disk image can be booted instead via `disk_path`, for when the
 * real OS image exists.
 *
 * Ownership: the caller fills a QemuConfig (all string fields point to
 * caller-owned storage that must outlive the qemu_run call). qemu_run
 * fills a QemuResult whose owned heap buffers (serial_text) must be freed
 * with qemu_result_free. Path fields in QemuResult point into the result's
 * own fixed-size buffers; they are valid until qemu_result_free.
 */

#ifndef INITECH_HARNESS_EMU_QEMU_H
#define INITECH_HARNESS_EMU_QEMU_H

#include <stdbool.h>
#include <stddef.h>

/* Sane fixed bound for a constructed filesystem path. */
#define QEMU_PATH_MAX 1024

/*
 * QemuConfig -- how to launch the guest. Caller owns all pointers.
 *
 * Exactly one of kernel_path / disk_path selects the boot mechanism:
 *   - kernel_path != NULL : `-kernel <elf>` multiboot1 boot (the self-test
 *     and seed smoke path use this).
 *   - disk_path   != NULL : `-drive format=raw,file=<img>` raw-disk boot
 *     (for the real OS image; mutually exclusive with kernel_path).
 * If both are set kernel_path wins; if neither, qemu_run fails loudly.
 */
typedef struct {
    const char *kernel_path;   /* multiboot1 ELF for `-kernel` (or NULL).   */
    const char *disk_path;     /* raw disk image for `-drive` (or NULL).    */
    const char *data_disk_path;/* FAT12 data volume: a SECOND -drive on the
                                  IDE primary SLAVE (if=ide,index=1). NULL if
                                  not attached. The boot disk_path stays the
                                  primary master (index=0). Used so the kernel
                                  can mount a real filesystem over ATA.       */

    const char *output_dir;    /* dir for serial/log/qmp/ppm files; if NULL
                                  defaults to "build". Must already exist.  */
    const char *name;          /* short label for output filenames; if NULL
                                  defaults to "qemu". ASCII, no slashes.    */

    int timeout_ms;            /* wall-clock kill deadline; <=0 => default
                                  (QEMU_DEFAULT_TIMEOUT_MS). Critical:
                                  freestanding guests can hang.             */

    bool enable_gdb;           /* add `-s -S`: gdb stub on :1234, CPU halted
                                  at reset. Harness does NOT drive gdb.     */
    bool enable_qmp_screendump;/* open a QMP socket, handshake, screendump
                                  to <output_dir>/<name>.ppm, then quit.    */

    const char *expect_marker; /* if non-NULL, a substring asserted present
                                  in the captured serial text (sets
                                  result->marker_found).                    */

    /* QMP keystroke injection (beads initech-43b). When keys_spec is non-NULL,
     * the harness -- after the guest boots -- sends QMP `send-key` events over
     * the QMP socket so a key typed on the host reaches the guest keyboard
     * (IRQ1). The spec is a comma-separated list of qcode tokens: single
     * letters a-z / digits 0-9 map to their qcode; the words "ret"/"spc" map to
     * Return/Space (see keys_to_qcode in qemu.c for the full set). Requires the
     * QMP socket, so it implies enable_qmp_screendump's QMP plumbing -- if
     * keys_spec is set the harness opens the QMP socket even without a
     * screendump. */
    const char *keys_spec;     /* comma-separated qcode tokens, or NULL.     */
    /* If non-NULL, the harness waits until this substring appears on the
     * captured serial BEFORE injecting keys (the robust trigger: the guest
     * tells us it is ready). If NULL, a fixed startup delay is used instead.  */
    const char *keys_after;    /* serial marker to wait for, or NULL.        */
    /* No-progress budget for keys_after, in QEMU CPU ms; <=0 => 4000 ms.
     * Host starvation does not consume it; new guest serial bytes renew it
     * (initech-7r2). The QMP session's ready/completion
     * waits share the caller's absolute timeout_ms wall deadline.
     * --keys-after-ms overrides this idle budget, not the wall deadline. */
    int keys_after_ms;

    /* initech-ptzy; PRD Sec 6.3/8; spec/event_model.h Sec 5.
     * Opt-in backpressure: one NEW serial marker per completed keystroke.
     * Applies to --keys, --mouse k<chord>, and K<key>:0 (explicit release).
     * The guest must emit exactly one marker per stroke/chord (e.g.
     * "FLAIR-EVT what=4 " for one nonmodifier key with optional modifiers).
     * Bare modifiers swallowed by the guest cannot use this option.
     * Paced strokes use explicit make/break, without send-key's hold timer.
     * NULL retains the existing injection behaviour. */
    const char *keys_ack;

    /* COMPLETION marker (beads initech-6gkm, --quit-after). By default the
     * harness sends QMP `quit` ~400 ms after the last injected input -- so a
     * guest still working (a long AUTOEXEC batch, a multi-pass compile) is
     * TRUNCATED mid-run. When non-NULL, the harness instead waits for this
     * substring on the serial capture (idle budget = timeout_ms - 1000 CPU ms,
     * renewed by new guest serial bytes, bounded by timeout_ms; ends
     * early if qemu exits) before quitting. Not seen => quit_marker_found=0, OK=0.
     * Requires --keys/--mouse or --screendump (it lives in the QMP session). */
    const char *quit_after;    /* serial marker to wait for, or NULL.        */
    /* How many occurrences of quit_after to wait for (bead initech-tdnl.78,
     * --quit-after-count). <=1 => the first (the 6gkm behaviour, unchanged).
     * A guest that REBOOTS prints its boot markers again on the SAME serial
     * capture (the -serial file survives a guest reset), so "FLAIR-LIVE-READY
     * twice" is the only way to say "the restarted system came back up". */
    int quit_after_count;

    /* Let the guest RESET (bead initech-tdnl.78, --allow-reboot). Default
     * false: the harness passes -no-reboot, so ANY guest reset -- a triple
     * fault or a deliberate 8042 pulse -- EXITS qemu. A gate that grades
     * Special > Restart needs the reset to REBOOT instead, so it sets this and
     * omits -no-reboot. Triple-fault DETECTION is unaffected: it keys on the
     * -d log strings ("Triple fault" / "check_exception old: 0x8"), which QEMU
     * writes on the fault path whether or not -no-reboot is given; a faulting
     * guest under this flag reboots until the wall-clock timeout instead of
     * exiting, which is still RED (timed_out + triple_fault). */
    bool allow_reboot;

    /* --boot-rw (initech-2kkqr / initech-b9oa): the raw-disk BOOT image is
     * opened through a private disposable qcow2 overlay by DEFAULT, so concurrent runs
     * share one read-only boot image instead of colliding on QEMU's
     * exclusive write lock (QEMU exiting at launch under -j), and no gate can
     * leak boot-disk state into the next. Guest writes to the boot disk go to
     * a throwaway overlay under <out>/.qemu-tmp/run-XXXXXX (also TMPDIR).
     * boot_rw opens it writable, for a gate that must
     * write the boot disk in place and read it back. The data disk (--disk2)
     * is never snapshotted. */
    bool boot_rw;

    /* Explicit opt-out of the initech-qed1 bare-injection safety check (see
     * qemu_main.c). A gate that passes --keys/--mouse with NEITHER
     * --quit-after NOR a post-input screendump budget (--screendump-after or
     * --record) can go RED purely because the host was busy and the legacy
     * ~400 ms post-injection quit fired before the guest printed (Law 2: a
     * gate that can go RED because the HOST was busy is not an oracle). The
     * CLI wrapper (qemu_main.c) refuses that combination UNLESS this flag is
     * set -- reserved for a leg that is genuinely fire-and-forget (e.g. an
     * absence-only assertion, where waiting longer cannot manufacture output
     * that will never come, or a guest that intentionally hangs forever).
     * The Makefile recipe must carry a comment saying which case it is. */
    bool legacy_quit;

    /* QMP RELATIVE MOUSE injection (beads initech-5l5z FO-6 / FO-8). When
     * mouse_spec is non-NULL, the harness -- after the guest boots -- sends QMP
     * `input-send-event` events over the same QMP socket so a moving / clicking
     * mouse reaches the guest PS/2 aux device (IRQ12). The spec is a comma-
     * separated list of tokens (see qmp_inject_mouse in qemu.c):
     *   "m<dx>:<dy>"  one relative move by signed (dx,dy), e.g. "m20:0";
     *   "l1"/"l0"     left button down/up;  "r1"/"r0" right; "M1"/"M0" middle.
     * It uses the SAME keys_after trigger as --keys (so it fires after the
     * guest's ready marker, e.g. FLAIR-HOOK-SET). The gate injects MULTIPLE
     * (>=2) events so the no-EOI-wedge property is assertable: a second distinct
     * FLAIR-MOUSE line can only appear if the dual-PIC EOI re-armed the slave.
     * Like keys_spec, mouse_spec implies the QMP socket is opened. */
    const char *mouse_spec;    /* comma-separated mouse tokens, or NULL.     */

    /* Pure-screendump synchronisation (beads initech-3pe). When a screendump is
     * requested (enable_qmp_screendump) with NO keys, the harness otherwise
     * dumps the framebuffer the instant QMP connects -- a wall-clock race: under
     * a loaded host the guest may not have PAINTED yet, so the screendump is
     * blank and the ppm gate goes RED non-deterministically. If this marker is
     * non-NULL, the harness WAITS for the substring on the serial capture
     * (the guest signals paint-complete) BEFORE screendumping, removing the race
     * for guests that DO paint, just slower under load. For the HELD-STATE
     * markers only (FLAIR-MENU-DROP/XDROP) it instead checks between injected
     * events, so the frame is captured before the next token changes the
     * state; every OTHER marker keeps the legacy end-of-injection wait+dump
     * (gates like test-initechbase-boot pass a marker already on serial before
     * injection and rely on the dump landing after all keys).
     * The wall-clock timeout remains the hard backstop: if the marker never
     * appears within budget the harness DOES NOT screendump. The gate's
     * required-file check then fails loud, rather than grading an unrelated
     * best-effort frame that can mask a missing behavioral milestone (bead
     * initech-b3hl; Law 2). NULL => legacy immediate-dump behaviour. */
    const char *screendump_after; /* serial marker to wait for, or NULL.     */
    /* --screendump-after-count N (bead initech-ipu5.7): the marker must have
     * been seen N times (the manual screens end on output whose text also
     * appeared earlier in the session). <=1 = first occurrence. */
    int screendump_after_count;

    /* Interaction VIDEO record mode (beads initech-l9cd). When true, the
     * harness dumps ONE framebuffer PPM per injected input event (keys and
     * mouse), plus an initial frame after the keys_after ready marker and a
     * final frame after the last event settles, into
     *   <output_dir>/<name>_frame_%05d.ppm
     * The frame sequence is the raw material for the ffmpeg-encoded clip
     * (make record-flair). Determinism posture (Rule 11): the input trace is
     * locked spec-data and each event is followed by a record_settle_ms drain
     * before its frame is grabbed, so the sequence is event-synchronized, not
     * wall-clock-sampled; the reproducibility check (record-flair-repro)
     * verifies byte-identical output empirically. Requires QMP (implied). */
    bool record_frames;        /* per-event PPM frame dumps on/off.           */
    int  record_settle_ms;     /* paint-settle drain before each frame grab;
                                  <=0 => default 120 ms.                      */
    /* The guest's END-OF-LIFE marker for record mode (bead initech-mfrb).
     * A bounded record image runs its pump for a fixed tick budget, then
     * prints this marker (FLAIR-LIVE-OK) and halts with cli;hlt. Every event
     * the harness injects AFTER that is lost -- the frames keep coming (the
     * framebuffer is frozen, not gone) and nothing else notices. MEASURED on
     * iword_typing: 19 of 77 keystrokes went to a halted guest. When non-NULL,
     * the harness checks the serial capture BEFORE each injected event and
     * counts the events sent after the marker (record_events_after_end); any
     * nonzero count makes the run NOT ok (Law 2, Rule 2). NULL == no check. */
    const char *record_end_marker;
    /* RECORD-SYNC capture handshake (bead initech-x8gsi.1). When true (record
     * mode only), QEMU gets a second UART (COM2) on a FIFO pair the harness
     * writes, every key token is queued in ONE QMP command, and each frame is
     * taken ONLY at a guest-served sync point: the harness sends the settle
     * (in guest ticks); the -DFLAIR_RECORD_SYNC record kernel
     * (os/initechdos/rec_sync.h) answers at its first input-idle point that long
     * after the input with "REC-SYNC n=<k> ..." and blocks, clock stopped,
     * while the harness grabs the frame and queues the next token's input;
     * then it resumes on a PIT edge. Pair with rtc_deterministic (-icount) so
     * guest time does not depend on host speed (make record-flair passes
     * both). A frame therefore never depends on how far a busy guest got
     * before a wall-clock grab (the record-flair-repro races). A sync that
     * does not come within the budget fails the run (Law 2), never falls back
     * to a timed grab. Requires a FLAIR_RECORD_SYNC kernel. */
    bool record_sync;

    /* Pinned RTC base (beads initech-yv9). When non-NULL, the harness passes
     * `-rtc base=<rtc_base>` to QEMU so the guest's emulated MC146818 RTC starts
     * at a FIXED, KNOWN wall-clock instant instead of host time. REQUIRED for the
     * clock oracle (test-datetime): without it the guest reads nondeterministic
     * host time and the date/time assertions cannot be deterministic (Rule 11).
     * Format is QEMU's: an ISO timestamp like "2026-06-09T12:34:56" (UTC; QEMU's
     * default clock=host means the base is taken as the guest's wall clock). */
    const char *rtc_base;      /* "-rtc base=<this>", or NULL for host time.  */
    /* PC speaker output as a wav file (-audiodev wav, pcspk-audiodev), or NULL.
     * Read back by speaker-events for BEL evidence (initech-5beoa). */
    const char *speaker_wav;

    /* Deterministic virtual time (beads initech-lmkp). `-rtc base=...,clock=vm`
     * ties the emulated MC146818 RTC to QEMU's vm_clock, but by DEFAULT the
     * vm_clock still advances with host WALL-CLOCK time while the vCPU is
     * running (TCG has no notion of "guest instructions retired" unless told
     * to count them) -- so under host CPU contention the guest takes longer
     * in REAL time to reach the same boot point, the vm_clock has advanced
     * further, and a pinned-second assertion (test-datetime's exact SEC=56)
     * goes red non-deterministically (observed 2026-09-26, cert-03). When
     * true, the harness additionally passes `-icount shift=N,sleep=on` with a
     * FIXED (non-"auto") shift: this makes vm_clock a pure function of
     * INSTRUCTIONS RETIRED (2^N ns per instruction) instead of wall-clock
     * time, and `sleep=on` makes a halted (HLT) vCPU jump the virtual clock
     * straight to the next timer deadline instead of accruing real elapsed
     * time while parked -- so the reading at any fixed point in the boot
     * instruction stream is identical regardless of host load. (shift=auto is
     * explicitly NOT used here: per `man qemu-system-i386` it "automatically
     * adjusts to keep virtual time within a few seconds of real time", which
     * reintroduces exactly the host-load coupling this flag exists to
     * remove.) Requires an accelerator that supports icount -- KVM does not,
     * so the harness also forces `-accel tcg` when this is set (this harness
     * never requests KVM by default, so today that is a no-op safety net, not
     * a behavior change). Opt-in per gate: only test-datetime passes this;
     * every other gate's timing/bytes are untouched (Rule 11 scoped, not a
     * blanket policy change). Does NOT loosen the exact-second assertion --
     * it removes the source of nondeterminism the assertion was tripping
     * over (CLAUDE.md Law 2 stop-condition: strengthen, never relax, an
     * oracle). */
    bool rtc_deterministic;
} QemuConfig;

/* Default wall-clock timeout if config->timeout_ms <= 0. */
#define QEMU_DEFAULT_TIMEOUT_MS 5000
#define QEMU_DEFAULT_LOG_CAP_BYTES 67108864ULL

/*
 * QemuResult -- structured signals captured from the run.
 *
 * `ok` is the overall verdict: QEMU launched and reaped, did NOT time out,
 * stayed within the debug-log cap, reported no triple fault, no guest errors,
 * and (if expect_marker was set)
 * the marker was found. It is the single boolean a gate should consult,
 * but every component is exposed so a gate can be precise.
 */
typedef struct {
    bool launched;             /* fork/exec of qemu succeeded.              */
    bool timed_out;            /* wall-clock deadline hit; qemu was killed. */
    int  exit_code;            /* qemu exit status (WEXITSTATUS), or -1 if
                                  killed/uncollectable.                     */
    int  term_signal;          /* signal that killed qemu, or 0.           */
    bool harness_stopped;      /* the harness signalled qemu (deadline or
                                  failed QMP) before it ended.              */
    bool reap_failed;          /* qemu's status could not be collected.     */
    bool qmp_infra;            /* the QMP session failed on the harness's
                                  own channel (transport, send, capture,
                                  screendump), not on guest evidence.       */

    char *serial_text;         /* heap-owned NUL-terminated serial capture
                                  (may be ""); free via qemu_result_free.   */
    size_t serial_len;         /* bytes captured (excludes the NUL).        */
    char serial_path[QEMU_PATH_MAX];   /* file qemu wrote serial to.        */

    bool triple_fault;         /* a triple fault / unhandled reset detected
                                  in the -d log.                            */
    int  cpu_reset_count;      /* count of cpu_reset events in the log.     */
    int  guest_errors;         /* count of guest_errors lines in the log.   */
    char log_path[QEMU_PATH_MAX];      /* the -D debug log file.            */
    bool log_limit_exceeded;   /* diagnostic storage cap killed this leg. */

    bool screendump_taken;     /* QMP screendump issued and file exists.    */
    char screendump_path[QEMU_PATH_MAX]; /* the .ppm (if screendump_taken). */

    bool marker_found;         /* expect_marker present in serial_text
                                  (false if expect_marker was NULL).        */
    bool quit_marker_found;    /* quit_after seen before the harness quit
                                  (false if quit_after was NULL).           */

    int  keys_sent;            /* count of QMP send-key events issued (beads
                                  initech-43b); 0 if keys_spec was NULL.     */
    int  mouse_events_sent;    /* count of QMP input-send-event mouse events
                                  issued (beads initech-5l5z FO-6); 0 if
                                  mouse_spec was NULL.                        */
    int  frames_taken;         /* count of record-mode frame PPMs dumped
                                  (beads initech-l9cd); 0 unless
                                  cfg->record_frames.                         */
    int  record_events_after_end; /* events injected after the guest
                                  printed cfg->record_end_marker (bead
                                  initech-mfrb); 0 unless that marker is set
                                  and the guest's life ended mid-trace.        */
    int  record_first_dead_event; /* 1-based index of the first such event;
                                  0 when none.                                */

    bool ok;                   /* overall verdict (see above).              */
} QemuResult;

/*
 * qemu_run -- launch QEMU per cfg, capture signals into out.
 *
 * Returns 0 if the harness machinery itself ran to completion (regardless
 * of whether the GUEST passed -- consult out->ok for that). Returns
 * non-zero only on harness-level failure (bad config, fork/exec failure,
 * unwritable output dir), in which case out is still zero-initialized and
 * partially filled where meaningful.
 *
 * Never hangs: a hung guest is killed at the timeout and reported via
 * out->timed_out. The caller must call qemu_result_free(out) afterwards.
 */
int qemu_run(const QemuConfig *cfg, QemuResult *out);

/* Free heap buffers owned by a QemuResult. Safe on a zeroed/partial result
 * and idempotent. */
void qemu_result_free(QemuResult *out);

#endif /* INITECH_HARNESS_EMU_QEMU_H */
