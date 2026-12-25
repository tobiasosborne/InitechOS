# Local product factory

emu/ owns the C QEMU and Bochs drivers claimed from attic/harness/emu.
image/ owns the legacy FAT boot-volume builder and its independent C layout
checker, plus product assembly. `make` builds host tools into build/factory;
`make image` assembles already-built components; `make smoke` drives the actual
product disk set, copies the writable disk per run, checks serial lines and
uses mtools to read written bytes independently. All factory programs are C,
make or POSIX shell. No target test personalities or remote automation.

Tier 0 rejects host-specific home paths in factory shell scripts. parity.sh
uses smoke-desktop.sh's LEGACY_TREE default ($HOME/Projects/InitechOS-legacy),
with INITECH_LEGACY retained as its first-choice override.

QEMU smoke uses 8 MiB, CPU 486, acpi=off and -d int,guest_errors,cpu_reset.
Two power-on CPU Reset records are required; any additional reset, triple
fault cascade or guest error fails. Full logs and stderr survive success.
Bochs retains the legacy BIOS/RFB driver and key pacing, 8 MiB and its installed
pentium CPU model (this distro's Bochs build does not offer a 486 model).
The DOS session disables its VBE extension to require VGA13 fallback; the
desktop session uses the normal LGPL BIOS with extension=vbe and mode 0101.
Run logs/config/transcripts are in build/smoke. The Bochs driver discovers each child's published RFB listener and uses private run outputs; ordinary smokes
hold no global emulator queue. run-bochs is a serial-emitting harness run;
interactive graphical operation is available with the generated bochsrc.

## Emulator exit status

qemu_harness and bochs_harness (emu/run_status.h) exit 0 when the run
completed and its verdict passed, 1 when it completed and the verdict failed,
2 when the harness itself failed, and 3 when the guest run never completed:
the emulator did not launch, the deadline expired, it ended with no serial
output and no triple fault, or it ended abnormally without a triple fault
however much serial it had printed: killed by a signal the harness did not
send (OOM SIGKILL, SIGSEGV), not reaped, or an exit status that is no guest
verdict (QEMU: even and nonzero, since isa-debug-exit is always odd; Bochs:
any nonzero exit before the harness stopped it). Only 1 is product evidence.
A QEMU QMP session that failed on the harness's own channel (socket,
send, capture, screendump) is incomplete too; only a W or quit-after marker
the guest never printed is a verdict (qmp_infra; tests/qemu-trace.c).
Likewise a Bochs RFB failure (a send, the server's protocol, Bochs's own
scan codes, the acknowledgement log) is incomplete; only the guest's
consumption of a key it was given (port 60h read wrong or never) is a
verdict (rfb_infra; tests/emu-cli.sh, tests/test_bochs_keys.c).
tests/emu-cli.sh links the real qemu_main.c and bochs_main.c to a scripted
run (tests/emu-cli-stub.c) and grades each ending (review F2).

bochs_harness --renew-ms N renews the run's deadline while the guest makes
progress: each progress observation moves it to now + N, never earlier and
never past three times --timeout-ms; without progress it does not move
(emu_deadline_renew, tests/emu-exit.c). Progress is new serial output, or,
in desktop-bochs, a new meaningful journey line (heartbeats excluded, the
session-wide cursor shared with the W waits), also after the trace has
ended while the guest finishes. The report prints timeout_ms, renew_ms,
renewals and the final deadline_ms. The DOS smoke's Bochs leg and every
Bochs desktop session pass it (DESKTOP_RENEW_MS, default 30000). Receipts:
under 16 CPU hogs the DOS leg at a 12 s deadline timed out with the old
harness and passed renewed (35 renewals, 19.3 s); a stalled guest still
timed out at 12 s with none. Under 12 hogs the InitechCalc session timed
out at its fixed 90 s on main and passed renewed in 246 s. QEMU has no
renewal yet: its callers' wall deadlines stay absolute. When
`INITECH_INFRA_LOG` is set, exits 2 and 3 append one line to that file; the
mutation runner reads it, so a test script that ignores the harness status
still cannot turn an incomplete run into a kill (testlib/README.md, Kill
contract). tests/emu-exit.c grades the rule.

session.txt is the shared keyboard session. keys.c maps text to QMP tokens.
Bochs's shorter VER/DIR session uses its RFB key vocabulary. Source behavior is
the frozen legacy shell and the period references in each imported driver.
The smoke checks are literal independent expectations, not computed from the
shell implementation. The CHKDSK and file checks fail if the program never
returns, even if keyboard echo includes the final command. repro.sh builds
from clean twice and compares boot/data/kernel SHA-256. bigkernel-check.sh
checks the accepted loader spike's independent 128 KiB checksum on both CPUs.

The legacy harnesses retain optional GUI input, capture, pacing and fault-test
support for future desktop smoke imports. Their old factory self-test gates
were not imported. Add focused driver tests when changing these features.

The completion-only QEMU path now opens QMP for --quit-after even when there
are no injected keys or screenshots. This is exercised by the oversized and
low-memory checks; the legacy wrapper otherwise timed out despite receiving
the expected serial line.

smoke-programs.sh is the second session, invoked by `make smoke-programs` and
by `make smoke`. dos/tests-programs.mk assembles normal INT21 probes into
build/dos/test-programs. A separate mtools-minted data disk carries them; the
product disks contain none. Both emulators compare literal service results,
the real-DOS FCB captures and persisted files. Bochs uses its existing wait
steps between commands so disk-heavy probes do not overflow the keyboard ring.
The exact WRITE-READBACK-OK line is required in addition to failure-marker
rejection and independent OUT.TXT byte comparison. `make smoke-write-readback`
rejects a disposable WRITE probe that writes/closes correctly and exits before
READ, while independently proving the persisted literal bytes remain correct.
It requires an existing product image; `make smoke-programs` covers the normal
probe on both emulators. PROGRAM_SMOKE_PROGRAMS selects the disposable probe
directory for this control; its default remains build/dos/test-programs.

Tier 0 also verifies goldens/dataloss: all pinned capture bytes, mtools disk
readback and independent Lotus/WordPerfect reader dumps. These are reference
observations only; DOS failed-COPY and WordPerfect recovery policy still need
the operator's decision before any product behavior changes.

smoke-desktop.sh is the product Finder/application journey on both emulators.
It checks a worksheet through mtools and the independent Lotus corpus reader,
retains key PPMs and compares unchanged regions to a live legacy capture.
red-desktop.sh kills worksheet empty-save, restored-file-cap and Word empty-save patch mutants in isolated
source/build copies, after a passing baseline and two matching semantic kills.
All four factory patch runners and InitechBase's target runner check archive creation before extraction, for
source snapshots and reused build outputs alike. A producer error stops setup
before any mutant kill can be credited; a complete stream with a failing tar
status is still an acquisition failure. Host controls inject that exact case.
`make -C factory mutants` runs it; no production source is patched in place. Missing
QEMU W progress markers now stop replay rather than continuing input into an
unexpected UI. trace-input-test.c pins the slash/chord RFB transport values.
The image list is system/working-volume.list; AUTOEXEC.BAT ends with FLAIR.

Bochs journey serial waits keep draining RFB framebuffer updates. A blocked
display client can otherwise stop guest drawing before a serial marker is
emitted. desktop-primitives-test.c proves progress requires transport pumping;
ordinary factory tier 0 runs it. Marker and session timeout limits are unchanged.

`make image` builds system/'s components before linking (two make
invocations) and image/system-fresh.sh refuses a system.elf older than any
prerequisite in make's own database: under -j the one-step build rebuilt
libdesktop.a and skipped the link, booting old Finder code (initech-ktd5j;
red-first by toggling a Finder mutant). `make cert` refuses, before any stage, a TEST_BUDGET_S, TEST_TIMEOUT_S or
TESTS other than the components' own, whether from the shell or inherited on
a make command line in any assignment form (GNU make itself reports their
origin; initech-jgo5k; tests/cert.sh).
`make cert` composes clean/test, image/smoke, repro, patch mutation sweeps,
Turbo Initech selfhost/DDC, oversized-kernel boot, status and clean git status.
Every stage runs even after a failure; the final exit is nonzero if any failed.
The mutation sweep uses private snapshots while self-host, DDC and the
import board use the certificate's original build tree in order. The board
logs stay with the certificate when the oversized-kernel check cleans the
build directory.
Mutation workers must exit successfully and produce fresh completion records;
every summary is validated against the discovered patch inventory, with zero
survivors/errors and no omitted entries. Reused cross-component patches are
declared in mutants/extra.list. A killed worker or missing log/result is red.
Logs and per-stage wall times survive clean builds in
build/cert/<UTC date/time>-<short sha>/{summary,full.log}. Every certificate requires a complete, unique imported status row for every
registered component, including at the default CERT_STRICT=0. Standalone
make status remains informational. CERT_JOBS (default 16) and
CERT_MUTANT_JOBS (default 8) bound parallel component workers.
MUTANT_JOBS (default 4) bounds the shared host grader's patch workers within
each component. Mutation summaries include
pending patches without counting them as kills. Targets are invoked even for
pending-only owners: unimplemented targets fail. Standalone active sweeps with pending work report incomplete coverage.
Certificates reject pending or missing mutation coverage receipts with
INCOMPLETE and a nonzero result at either CERT_STRICT setting.
The seed's
execution catchers use seed-guest.sh: real product DOS, separate test volume,
FPC Delphi-mode 32-bit integer reference, stdout and persisted-file comparison.

mk/dependencies.mk is the authoritative build dependency graph, displayed by
`make dependencies`. README dependency prose describes the interfaces behind
those edges. The top-level preflight audits actual make graph paths, including
generated headers, against those declarations. The kernel/resident shell and
SDK/FLAIR source-audit cycles have explicit test-order exceptions there; the
component recipes still build their required artifacts.

Dependency queries accept GNU make's ordinary statuses 0 and 1 only. The
audit requires a complete parent database with the component's own CURDIR,
all/test targets and final completion record. Recursive child databases are
kept in the raw evidence but are not attributed to the parent component.

Gate regressions run in `make test` (`gate-test` alone while iterating).
The worksheet driver checks complete independent Lotus reader records and
separate byte framing, including formula lengths and EOF consumption. Its
test writer uses Initech 123's public worksheet interface and real serializer;
four serializer patches prove wrong values and malformed output are rejected.
Bochs's final verdict rejects deadline expiry even if final serial has all
markers; the deterministic verdict fixture also preserves timely SIGTERM.
Both shared host runners refuse empty selections. Top-level test additionally
requires a positive named execution summary (both children for Turbo, explicit
composition checks for system), besides the child exit status.

Top-level smoke requires the complete component, journey and emulator sets;
Turbo's source/path selectors are checked too. `smoke-selection` checks this
without building or booting. Component-only red runs may select a nonempty
subset, which is labelled SUBSET SMOKE and lists actual emulators. Zero work,
unknown entries and duplicate entries cannot certify a full run. Gate patches
in mutants/gates are applied to disposable source trees by gate-mutants.sh;
each must fail twice for its named semantic reason. These controls need no
emulator. Full make smoke still boots both emulators.

Ready, acknowledgement and completion waits in QEMU use the caller's absolute
wall deadline, without a second 120-second cap. Expiry explicitly fails the
session. The virtual-clock/socketpair QMP test accepts completion at125s with
an180s deadline and rejects90s expiry. The default remains5000ms. Bochs also
rechecks its session deadline after frontend callbacks. DESKTOP_WAIT_MS permits
an invocation-only override of its10000ms marker wait; session and app-driver
pacing overrides likewise retain their defaults. These controls support busy
shared-machine verification without weakening the oracle or test selection.
# Concurrent smoke runs

Smokes run concurrently, without a host smoke lock, Bochs lock or QEMU slot
queue. Each DOS, program, desktop, Base and Turbo execution invocation creates
a private `build/.../run.XXXXXX` directory and prints its location. Explicit
output overrides remain available; concurrent callers must choose distinct
paths. Serial, logs, QMP endpoints, writable data and screenshots stay private.

Bochs 2.7's RFB plugin tries ports 5900 to 5949 (upstream gui/rfb.cc).
Both Bochs frontends preload the sibling host adapter bochs-rfb.so into
the emulator. It binds the plugin socket to loopback port zero, which lets
the kernel allocate and hold a free port in one operation. The adapter
publishes the actual port in the child's fresh log. Each guest gets a
private boot clone. Ready/handshake waits share the caller deadline.
Normal QEMU smoke has no TCP listener: QMP uses an inherited socketpair and
serial uses a private file. Only optional GDB's specific fixed endpoint 1234
has a resource lock; it cannot block ordinary smoke.

Whole-desktop comparison is strict by default over every RGB pixel (or every
pixel of an explicit binary reference mask). pixels-check.sh enforces 1578
opaque icon pixels recovered from hash-pinned genuine Mac OS 8.1 captures on
four composed QEMU screens, in smoke and therefore cert.
`make -C factory desktop-parity` boots the already built product and the
legacy checkout for an informational whole-screen comparison. The renderers
share ancestral code. Evidence is under `build/desktop-parity/`.
PIXEL-REFERENCES.md records exact screen-by-screen coverage and the
absent-reference reasons. The independent masks come from retained captures.

The DOS session retains both a copied file and a renamed file for mtools byte
comparison, establishes the rename source is gone via a successful directory
listing, and checks persisted MD separately from RD. DEL/RD operate on files
and directories independently created and verified before the guest starts.
An unsuccessful mtools listing is a failure, never proof of absence. FIND
has a dedicated exact-output file so TYPE cannot supply its passing evidence.
smoke-mutants.sh exercises four operation faults and a drawing-only icon
fault on isolated product images, requiring two named semantic failures each.

Shared-machine smoke limits can be overridden per invocation without changing
defaults: DOS_SMOKE_TIMEOUT_MS (QEMU 150000, Bochs 45000),
PROGRAM_SMOKE_TIMEOUT_MS (55000), DESKTOP_SMOKE_TIMEOUT_MS (each Bochs
boot 90000; the single-boot QEMU desktop session 180000), and
IBASE_SMOKE_TIMEOUT_MS (90000). The QEMU desktop default was measured, not
guessed: after 8fab6e40 lengthened the Word journey, the whole QEMU session
took 89.9-94.2 s at load 3-6 (67 s before it; initech-bgr5m,
REPORTS bisect-cert-desktop.md), so 180000 is about twice the measured
time; the progress-aware idle wait still fails a stalled guest early.
Re-measure and restate this when journeys grow. Red-control desktop capture has a 60000 ms
budget. Gate tests remain host-only; product mutation controls are tier 2.
IBASE_SMOKE_WAIT_MS (default 1000) sets Bochs's inter-command wait. The Bochs
program smoke no longer waits on a timer: it types each command after the
previous one's completion line (initech-ix9by; a KBD-RING-DROP fails it), and
PROGRAM_SMOKE_WAIT_MS (default 30000) is its idle budget per command.
DESKTOP_WAIT_MS (default 10000) bounds Bochs's frontend marker waits. Every
Bochs journey session deadline renews on meaningful guest progress by
DESKTOP_RENEW_MS (default 30000), up to three times the configured session
timeout, so a loaded host slows a session instead of failing it; without
progress it is not renewed. The driver rechecks the (renewed) deadline after
a frontend wait/capture, so late completion never passes the session.
For desktop parity, LEGACY_TREE selects the built legacy checkout
(default ~/Projects/InitechOS-legacy). LEGACY_SMOKE_TIMEOUT_MS bounds its
boot, with DESKTOP_SMOKE_TIMEOUT_MS or 15000 ms as the fallback.

QEMU's ready/ack/completion waits use the absolute wall deadline computed from
its caller's timeout_ms. There is no separate 120-second ceiling. Existing
idle budgets still detect a stalled guest; progress cannot renew the caller's
wall deadline. Missing completion returns a failed QMP session with an explicit
expiry diagnostic. No default was raised (QEMU_DEFAULT_TIMEOUT_MS remains 5000).
The deterministic qemu-deadline-test drives the actual QMP session with a
socketpair and a virtual clock: completion at 125s passes a requested 180s run,
while 90s expiry (including a marker exactly at that deadline) fails. A patch
restoring the old 120s cap is part of gate-mutants.sh.

QEMU validates every --keys/--mouse token before launch, using its QMP key
vocabulary and strict complete numeric tokens. Invalid input fails before any
prefix is delivered. Input-sized storage preserves complete scripts, including
absolute capture paths in long checkouts; allocation failure fails the run.
There is no total 4095-byte script limit. Chords, paths and waits retain their
individual protocol bounds and reject excess or trailing data. The actual QMP
regression checks 4095/4096/6001 bytes, an impossible mandatory suffix after
4100 separators, invalid suffixes with no prefix delivery, and the bracket
keys `bracket_left`/`bracket_right` (with shift, `{` `}`), added for the
DOS 3.30 INTERACT replay (initech-kvwmq). The live bisect
control is `sh factory/tests/trace-suffix.sh` against the ordinary product image.
Bochs reads the exact 80x25 text page and cursor of the stopped guest with
a trace step T<name> (InitechBase forms stage 2; QEMU's equivalent is the D
token with INITECH_TEXT_SCREEN_TOOL). It needs INITECH_TEXT_SCREEN_ELF, the
matching unstripped system.elf: only then does the child's stdin become a
pipe to the debugger build. The harness breaks the guest with SIGINT, reads
g_int21_con, the console_t prefix (80x25, cursor) and the 4000-byte page
with writemem, resumes with c and writes <out>/<name>.screen, the 4002-byte
raw record of apps/initechbase/tests/screen_file.h. emu/console_symbols.h
picks the page by size (two symbols share its name; tests/console-symbols.sh
grades it against nm -S: in tier 0 on a fixture ELF built from
tests/console-symbols-fixture/, in `make image` on the real system.elf).
Tier 0 runs before anything else is built, so no recipe in the `test`
closure may read another component's build/ output; tests/test-inputs.sh
checks that from make's database (initech-qw018). A refused or failed capture ends the run
incomplete (exit 3). On the DOS VER page it matched a fixed QEMU capture
in every cell, attribute and the cursor except the clock's seconds.
A trace step S<name> takes Bochs's own lossless snapshot (the header-bar
button; the RFB view is only 8-bit BGR233) into <out>/<name>.ppm mid-run;
Bochs then runs in the output directory, where it writes snapshot.bmp.
It needs no still screen, so it can be taken while FILE COPY runs; the frame
scene smoke (smoke-frame.sh, GOLDEN-MASTER item 3) does that. The desktop
journeys' capture() stays QEMU-only: each snapshot costs seconds.
Journeys hold a press with hold_capture NAME [MARKER]: button down, the
app's marker (or a 500 ms settle), a QEMU capture while held, button up
(initech-8l4kp; tests/trace-hold.sh grades the emitted trace).
Finder journeys open APPS by name and launch the exact full EXE name after
clearing the timed type-ahead prefix with Up. Finder reveals selected offscreen
rows; the pointer stays at its reviewed control anchor, independent of directory
insertion order. All app journeys use this helper; SDK's two test-tenant journeys
also use Finder name selection. Volume, menu and app-control clicks retain their
independent position contracts. navigation-mutants.sh shifts one real product
icon slot: the positional control fails, name-based first/offscreen launches
still work on both emulators, and the independent layout oracle rejects the
wrong product layout twice.

The complete host and smoke registries include the imported boot component.
Its host receipt is required by the aggregate, and full smoke runs its ordinary
boot/firmware/disk observations on both emulators. The boot-registration control
rejects missing host registration and a full-smoke selection omitting boot;
its external omission patch is included in the factory gate sweep.

Bochs desktop W waits use a 10-second idle allowance (DESKTOP_WAIT_MS still
supports an explicit override). Newly observed consumed input, tenant drawing,
file/dialog activity and Finder/dispatch progress renew it; clock heartbeats
and update events alone do not. Repeated W markers still need new occurrences.
Progress is judged against a session-wide cursor, separate from marker
matching: output an earlier wait already scanned never renews the session
again (review F5; desktop-wait-test's stale-history case).
The shared driver's --timeout-ms is an absolute monotonic overall deadline,
including time spent inside these waits. It never renews and rejects boundary
or late completion. The desktop smoke uses the bounded session policy below with a 90000ms hard
limit per boot and the unchanged 10000ms idle default. desktop-wait-test uses virtual serial/input
and time; desktop-wait-mutants.sh boots a truly halted desktop product fault
and requires the missing Finder assertion twice after a passing baseline.

Bochs desktop session policy: run one registered journey per ordinary boot,
except adjacent Calculator/Note Pad journeys stay together for their clipboard
work. Their internal Note Pad and Scrapbook launches are never separated.
The eight journeys currently form seven sessions with 12 normal exits plus
Paint's close-box exit. QEMU retains the entire original single-session trace.
The planner and completed execution receipts must cover the selected journeys
exactly once, in order; missing/duplicate work fails before certification.

Every Bochs boot retains the hard 90000ms limit and progress-aware 10000ms idle
wait. The default guest-deadline sum is bounded by 7*90=630 seconds, rather than
forcing all launches into one 90-second deadline. A longer/new journey gets its
own bounded boot; it is not accommodated by silently raising the global cap.
An explicit DESKTOP_SMOKE_TIMEOUT_MS override remains possible and must be a
positive bounded integer. Startup, input completion, marker counts, CPU/RFB,
reap and late-completion checks apply separately to every boot.

One working-volume state is carried through all boots. Each boot uses a fresh
private image copied from the preceding successful checkpoint, then publishes
its completed bytes to that checkpoint. This preserves all saved files and
avoids Bochs's retained .lock pathname without deleting another run's lock.
All eight original independent saved-file verifiers run on the final volume.
Journey keyboard taps release before display/serial pumping; the interval
between presses is preserved at 200ms, and ordinary Bochs callers retain their
two-step key transport. This prevents an overdue key-up from becoming a repeat.

Measured 2026-11-14: three complete default-budget Bochs runs with background
builders and concurrent emulators (initial host loads 7.52,7.52,6.44), all 21
sessions and all eight verifiers green. Maximum elapsed seconds by session:

| Journey group | Maximum seconds | Hard limit seconds |
|---|---:|---:|
| Initech 123 | 17 | 90 |
| InitechWord | 28 | 90 |
| Calculator, Note Pad, Scrapbook | 35 | 90 |
| InitechText | 39 | 90 |
| InitechPaint (four launch routes) | 16 | 90 |
| Control Panels | 20 | 90 |
| InitechCalc | 32 | 90 |

The measured worst session has 51 seconds spare and 2.3 times headroom. These
are loaded-host measurements, not a claimed quiet-machine calibration; the
chosen remedy is session splitting. Per-run plans, limits, elapsed times and
exit counts are written to bochs-times.txt, with complete per-session serial,
trace and reports under bochs-sessions/. The old monolithic default reproduced
RED at 91s with timed_out=1. The halted-guest mutant still fails at the default
idle limit, twice, after a freshly built healthy worksheet/readback baseline.

The import audit reads each product component's delimited README interface
section. Provider-published pure contracts grant exact external symbols;
record contracts grant includes only. Resident platform and manager contracts
are restricted to resident/startup roles. The audit follows real target make
edges, compiler dependency files, nm references and disassembled interrupt
instructions, and preprocessed flat assembly. Raw-disk vectors are permitted
only when every consuming artifact has an authorized utility name. UART
observability in the Turbo runtime is hardware code, not a private OS entry;
the audit does not invent a general ban on port instructions.

Fault branches (initech-e1j4j). A deliberately wrong product branch is found
by what defines it, not by its name. definable-macros.sh lists every macro a
checked-in build can define: compiler and standard-header predefines, `-D` in
the component's flags and make database, and `#define`/`%define`/`{$DEFINE}`
in the component's own files (tests included, mutants/ never) and under its
`-I` directories. The source audit fails any product `#if`/`#ifdef`/`#elif`,
NASM `%ifdef`, or Pascal `{$IFDEF}` on a name outside that list (only a patch
could switch it on) and any constant condition (`#if 0`, `#if 1`). The
`_MUT_` pattern check is unchanged. Renaming a hook does not evade the rule;
defining its macro in a checked-in build does, and that is a reviewable diff
in a Makefile or test. testlib/fault-branches.known is temporary: it holds the
branches found when the rule landed, one (component, file, macro, issue) row
each, and lets exactly those through as KNOWN. A row is deleted when its issue
closes (the audit fails a stale row that no longer matches), and the
file when it is empty. A new fault is a patch in mutants/, never a row there.

The factory shell and COM sessions boot installed C: with DATA attached.
Both emulators read back the filesystem that DOS wrote. FCBX switches to A:
for its captured FAT12 media byte and allocation geometry.
`make -C factory smoke-write-readback` checks the early-exit WRITE control.

`sh factory/parity.sh` runs the same shell session against the frozen
tracer's own A disk and the selected product pair. An independent FAT12
reader verifies the media-dependent DIR listing and CHKDSK allocation and
memory figures for each run. The remaining transcript is compared with
the working drive identified explicitly, followed by six saved-file byte
comparisons. Both original serial streams remain in the parity run directory.

`console_text` (console-text.c) reads the 80x25 InitechDOS console back
out of a QEMU screendump with the video BIOS's own 8x16 font, for the
manuals' screen captures (`manuals/screens/capture.sh <console_text>`);
tests/console-text.sh grades it on made-up fixture fonts and screens.
`make test` also runs tests/test_bochs_trace.c (the Bochs pointer and
replay-clock model on the legacy copybreak trace) and
tests/test_qemu_key_ack.c (each injected key waits for the guest's
release echo, on a scripted clock), beside tests/test_bochs_keys.c and
tests/test_qemu_key_pace.c.
