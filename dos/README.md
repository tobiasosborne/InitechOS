# InitechDOS command processor and utilities

command/ owns command.c, batch.c and env.c. Its temporary resident objects
link into INITDOS.SYS using only command/entry.h from the kernel. The real
permanent interpreter runs AUTOEXEC.BAT, prompts for date/time when absent,
and enters the startup drive prompt. COMMAND.COM on the data disk is a small flat INT21 EXEC
forwarder to the resident COMSPEC handler; it contains no kernel addresses and
is not the retired exact-address transient. It is not yet an independent
command interpreter.

To load COMMAND.COM independently: replace direct calls to int21_current_drive,
int21_io_drive, int21_select_path, int21_directory_path/exists, int21_same_file,
int21_write_fault, int21_get_psp, int21_set_break_recovery and
int21_batch_checkpoint, plus fileio_fat_volume_label, with a documented syscall
interface; move its env and break recovery state into a process; arrange a
permanent parent PSP, shell restart/termination semantics and COMSPEC child
routing. It also writes the fixed ENV_BLOCK for EXEC inheritance. Its ordinary
file/console/EXEC operations already issue INT21. Narrow entry access does not
make these internal dependencies disappear.

`make` builds all fifteen existing external utilities as normal flat .COM
programs in build/dos: MORE, FIND, SORT, CHKDSK, EDLIN, FDISK, FORMAT, SYS,
DISKCOPY, DISKCOMP, XCOPY, TREE, ATTRIB, LABEL and TPSREP. The shared pure helper
code is in common/; FORMAT/SYS/DISKCOPY/DISKCOMP share diskutil/;
XCOPY/TREE share xcopy/. Default cdecl and uniform shared -Os flags apply.
Dependencies: kernel/include (public DOS/machine contracts and generated
message catalogue); factory/include and factory/testlib (host assertions and
grading support only).
The utility entry and register bridges use cdecl where they call C. The
product smoke exercises transfer and return. FIND searches named files in
order, or stdin when the command supplies no files. `make smoke-find-args`
checks filenames, quoted strings, switches, stdout, stderr and status
against [MS-DOS 3.30 captures](find/tests/compat33/README.md). `/I` is
an InitechDOS extension for case-insensitive matching.
MORE shows the captured `-- More --` cue on the booted console.
`make smoke-more-page` checks successive screen waits, continuation, Ctrl-C
and byte-exact file and pipe output against the fixtures described in
[the MORE captures](more/tests/compat33/README.md).

Published application bindings (CLAUDE.md, "Two interfaces"):

- CHKDSK and LABEL use INT25/26 for mounted-volume sectors and INT21 for
  console/process services. ATTRIB uses INT21 attribute services; the shared
  LABEL adapter's raw-sector helpers are not an executed ATTRIB path.
- FORMAT/SYS/DISKCOPY/DISKCOMP and FDISK use INT13 physical-disk and drive-map
  services plus INT21 console/process services.
- The filters, EDLIN, XCOPY/TREE and TPSREP use INT21; entry fallbacks may use
  the standard INT20 exit. Disk programs link their own utility cores only.
- CHKDSK takes its memory figures from the kernel's OEM INT 21h AH=F9h
  arena summary and FDISK restarts through OEM AH=FAh (initech-q9p80;
  contracts in kernel/README.md and kernel/include/dos_oem.h). Neither
  utility links kernel code or touches hardware ports for these services.
- Utilities use the fixed conventional PSP/program layout, not a relocatable
  process ABI. The product keeps the old format/loader limits.
- Mutation variants are patch files, graded by host tests or product sessions.

`make test` runs the shell, batch/environment/redirection parsers, disk utilities,
CHKDSK, EDLIN, FDISK, XCOPY/TREE, ATTRIB/LABEL and directory/message checks.
Tests live in each core's tests/ directory; common integration wiring is in
tests.mk and tests/tools.mk. mk/host-test.mk builds and records each entry.
The inherited ASM-only filters/TPS Report Generator have no host core; their
behavior remains a program/session obligation, explicitly mapped in
tests/SMOKES.md. The existing product smoke runs the filters.

`make smoke-programs` only assembles the factory probes; factory installs them
on its separate disposable data disk. Product image assembly uses only the
fifteen PROGRAMS and never copies these probes. `make smoke` invokes the
factory sessions. `make mutants` runs the host and product-session patch inventories.
The import history for other legacy tests remains in tests/IMPORT.md.

FLAIR is a built-in command that calls the optional public kernel environment
hook. It returns to the existing interpreter and current batch context when
the user leaves the desktop; it does not start another COMMAND.COM. Product
AUTOEXEC.BAT ends with FLAIR. The system link supplies the environment, while
the standalone DOS kernel reports that it is not installed.

COPY disk-full behavior follows the provisional DOS 3.30 ruling: remove the
failed output, print the captured insufficient-space message and copied-file
count, and retain ERRORLEVEL. This includes destructive overwrite and append
failures. Sources: goldens/dataloss/dos and command/tests/dos33/reference.
XCOPY streams through two 2 KiB work buffers into a uniquely acquired
XCOPYnnn.TMP in the destination directory (AH=5Bh CREATE_NEW). The old
destination stays intact through all source reads, writes, closes and /V
readback. Only a complete, source-stamped stage is published with AH=56h;
an older destination is held as XCOPYnnn.BAK until publication succeeds.
A failed rename restores the old name; if the device refuses that rollback,
XCOPY reports the recovery path and retains the backup. Foreign temporary
names are skipped. Failed owned stages are retired; an unretirable path is
reported once and left intact. /M clears the source archive bit only after
publication. This bounded-memory transaction implements the operator's
read-failure retention requirement (gze1f/q2w4b/fl0f3), including failures
during /V. It also preserves an older destination on disk full; COPY's
captured destructive disk-full behavior above is unchanged. No genuine
XCOPY read-fault or interrupted-replacement behavior is claimed.
The genuine DOS 3.30 XCOPY /V capture in xcopy/tests/compat33-large copies a
200000-byte file and the following file successfully. Host tests compare
both files through mtools, exceed the former 128 KiB capacity, and inject
read and rename failures outside product source. File size is limited by
the DOS filesystem and available destination space, not a source buffer.
Batch physical lines retain 127 characters and discard the remainder, exactly
as the synchronized OEM DOS capture does. Separate 122- and 123-space DEL
cases retain KEEP.DAT and JUNK.TMP; tests compare the captured input volume,
diagnostics and surviving bytes directly.

Mutation coverage now includes an external product-session runner under
`tests/runtime/`: target code is patched in disposable copies, built normally,
and linked into the same product composition. Tests never add scenarios to
kernel startup. `make mutants-host` runs host patches; `make mutants-sessions`
builds the product image and proves the runtime patches, each twice after a
green baseline. `make mutants` runs both, with factory-compatible counts.
The DOS smoke leg remains `sh factory/smoke.sh` from the repository root.

The current DOS inventory is 159 host patches and 56 product-session patches,
with zero pending entries. This includes the 46 formerly pending faults and
four new controls for physical-line truncation, COPY output cleanup, missing
REM sentinel dispatch and execution of a REM tail.
`make smoke-errors` checks the captured COPY ERRORLEVEL state in the booted
product as well as destination removal and source preservation.

Runtime verdicts distinguish semantic assertions (exit 42 plus a stable assertion
record and a healthy completed emulator report) from transport/setup errors
(exit 2). Only the same explicit assertion failing twice kills a patch. The
no-op, injected timeout and startup-failure controls run before the default
session sweep; unexpected exits and incomplete transport are errors. TPS invalid
input tests supply enough input for faulty programs to finish, then grade the
required diagnostic. Missing completion is never a mutation kill.

`tests/mutation-verdicts.tsv` records the corrected phase-2 re-sweep of the
46 formerly pending patches: eight host and 38 runtime faults, each failing
twice. Runtime entries name the actual completed-run semantic assertion.
The prior timeout-based totals are superseded by that explicit re-sweep.
The post-compatibility repeat used product base `db0cc4bd92a3e8f2ca8c60bc9e537eb1a8e4ca52`:
all 46 faults failed twice, with 76 healthy completed runtime assertions and
16 host semantic failures. The AUTOEXEC fault initially failed to build after
its removed call became the helper's only use; the refreshed patch retains an
unused helper reference while still skipping execution. That build error was
recorded as an error, then replaced by two explicit missing-AUTOEXEC assertions.

The DOS 3.30 compatibility study is retained in command/tests/compat33/.
The default host gate verifies its evidence hashes, not the intentionally
pending comparisons of old product observations. Each repaired behavior is
promoted separately to a product regression against the genuine capture.

Captured DOS 3.30 regressions also cover invalid DEL/REN switches, FOR
separators and wildcard continuation, IF EXIST wildcards, batch invocation
names, CD.., and COPY destination 8.3 spelling. `make smoke-batch-return`
checks nested COMMAND continuation; `make smoke-unknown-redirect` checks
unknown-command output and file preservation. `make smoke-dir-wide` compares
complete single-member and multirow DIR /W transcripts to the synchronized
OEM capture, including tabs and CRLF. The default wide-row host gate enumerates
the captured input volume independently with mtools.
`make smoke-pipe-names` compares DOS 3.30's two clock-named temporary buffers,
rotation, reuse and cleanup against fresh pinned captures. Product sessions
also seed the clock namespace with foreign files and verify every byte survives.
The fraction-time capture is retained separately for initech-ubpjy; the pipe
regression uses a separately captured seconds-only TIME input. TIME now
accepts the captured hundredths suffix and '.' field separators
(reference/datetime{,2,3}); the parsed hundredths are passed to AH=2Dh in DL,
which the current kernel RTC seam discards at one-second resolution.
`make smoke-control-syntax` checks the captured IF/FOR diagnostic decisions and
keeps error output on CON. The pure IF result also carries its diagnostic kind;
false conditions, silent nonnumeric ERRORLEVEL and missing command bodies have
separately captured outcomes. The numeric FOR variable is a valid control.
`make smoke-utility-errors` checks the recovered CHKDSK, SYS, DISKCOPY,
DISKCOMP and ATTRIB invalid-switch cases. Raw DISKCOPY/DISKCOMP refusals retain
their blank line and BEL. CHKDSK reports the invalid switch and continues its
report; empty hidden categories are omitted as in the genuine label captures.
ATTRIB sends its captured blank line and Syntax error to CON. Utility exit
codes beyond the existing adapter contracts still need separate AH=4Dh captures.

GM2 (operator, 2026-11-14): FAT16 volumes are import media. FORMAT refuses
both an existing FAT16 filesystem (including larger cluster sizes) and a
proposed FAT16 layout. SYS, LABEL changes, CHKDSK /F, and DISKCOPY/DISKCOMP
FAT16 targets are refused with catalogue MSG-DOS-0008 before writes. Plain
CHKDSK remains a reader. FDISK preserves every mapped FAT16 partition entry,
including its active flag, before writing the MBR. Blank media and FAT12
maintenance retain their existing behavior. File-based utilities use INT 21h;
the kernel refuses their FAT16 mutations with Access denied.
FDISK uses the physical disk from the INT 13h AH=60h running-volume map.
On that disk it shows its menu and partition data, as DOS 3.30 does, and
refuses Create, Change Active and Delete under their headings with "Cannot
use FDISK on the system disk" (operator, 2026-12-06: initech-136z5,
initech-q0kg7); nothing is ever written to it. It exits with status 1,
touching no disk, if the map supplies no reliable running identity. The `fdisk-running-disk` host test drives
the real adapter and core with independent A: and C: map records while
the other DOS drive is selected.
After the kernel boots from C:, replay with
`sh dos/fdisk/tests/running-native.sh <qemu|bochs> <alone|with-data> <out>`
from the built product root. Use a fresh, short output path. The test
feeds FDISK its keys from a file, checks the menu, the partition row
against sfdisk's reading of the same MBR and the three refusals, and
compares the entire writable disk copies.
FDISK's restart screen is captured from genuine DOS 3.30 in
`fdisk/tests/compat33-restart/`. Real FDISK then asks for a DOS diskette
in A:; A: here is ATA data, so FDISK omits that line and keeps the
captured restart and key lines (operator ruling, initech-bctrr).
`fdisk-session` checks both restart paths against the capture.
`test-fat16-utilities` uses mtools-created images, writable adapters, write-call
counters and whole-image identity; existing fsck/mtools FAT12 controls remain.
`make smoke-fat16` runs the DOS import/refusal session on QEMU and Bochs,
including mtools readback of Bochs's actual private writable boot image.
For the identity-oracle negative control, set DOS_POLICY_WRITE_CONTROL=1;
a legitimate FAT12 write to C: must produce the explicit whole-image failure.

<!-- interface-declarations -->
These interface declarations for CLAUDE.md "Two interfaces". Pure contracts operate
on caller-owned data; resident bindings are unavailable to disk applications.
Records grant type/layout access only. The audit checks the target make graph,
compiled includes, external symbols and interrupt vectors against these lines.
Interface role: dos
CHKDSK's memory figures come from the OEM INT 21h AH=F9h summary and FDISK
restarts through OEM AH=FAh (initech-q9p80).
The resident command processor's existing kernel calls are the separate
CLAUDE.md exception, ending at separately loaded COMMAND.COM (Release 2).
Interface temporary: resident-command initech-1frx2
Interface use-binding: kernel/include/blockdev.h
Interface use-binding: kernel/include/conedit.h
Interface use-binding: kernel/include/devices.h
Interface use-binding: kernel/include/diskutil.h
Interface use-binding: kernel/include/dos_structs.h
Interface use-binding: kernel/include/environment.h
Interface use-binding: kernel/include/fat12.h
Interface use-binding: kernel/include/fileio_fat.h
Interface use-binding: kernel/include/find_data.h
Interface use-binding: kernel/include/idt.h
Interface use-binding: kernel/include/int21.h
Interface use-binding: kernel/include/io.h
Interface use-binding: kernel/include/memory_map.h
Interface use-records: kernel/include/drive_letters.h
Interface use-records: build/kernel/dos_messages.h
Interface shell-services: fileio_fat_volume_label int21_batch_checkpoint int21_current_drive int21_directory_exists int21_directory_path int21_get_psp int21_io_drive int21_same_file int21_select_path int21_set_break_recovery int21_write_fault kernel_graphical_environment
<!-- end-interface-declarations -->

SORT resource safety is checked by `make smoke-sort-limits`: 64 KiB input
and 7680 line records fit below ENV_BLOCK; additional bytes/records refuse
before sorted output. The mutation session sends output to NUL and checks
that 7680 lines succeed and 7681 return a nonzero status. This lets a mutant
that sorts the excess line finish without thousands of FAT writes. The
file-backed smoke also checks the output and refusal diagnostics.
The MS-DOS 3.3 User's Guide pp.116-117 and p.357 documents SORT and its
memory diagnostic. The genuine size-based refusal in
[the DOS 3.30 utility capture](command/tests/compat33/UTILITY-MEDIA.md)
returned status 1. The numeric bounds come from InitechDOS's scratch layout.
The recovered SORT/FIND binaries are private reference inputs and ship
nowhere. initech-0e5gu still tracks the
complete exact-boundary, read-error and diagnostic/ERRORLEVEL captures.
The provisional I/O refusals use "Insufficient memory" or "Error reading
file" with status 1.

FIND streams 4 KiB chunks and retains the current line. The genuine capture
checks a 72,007-byte late match with and without /C or /N. The local 64 KiB
line buffer still refuses an oversized line before matching or printing it.
`make smoke-find-limits` checks the exact retained-line boundary and refusal
with /C. The genuine long-line and I/O edge behavior remains in initech-pd6s8.

`make smoke-filter-full` checks the write side (initech-8ao8f): on a full
disk, SORT, FIND and FIND /C redirected to a file end with nonzero
ERRORLEVEL (a diagnostic reaches CON through the shell) and mtools proves
the output really is a truncated prefix. A reported write failure never
exits 0. The in-filter diagnostic "Insufficient disk space" (MSG-DOS-0005)
and status 1 are stated safety assumptions pending genuine utility captures
(SORT initech-0e5gu, FIND initech-pd6s8).

SORT /+n compares from the documented one-based column (MS-DOS 3.3 User's
Guide p.116), including short/empty suffixes and /R. `make smoke-sort-columns`
checks literal manual-derived column order. Unknown/malformed switches refuse
with the period catalogue's "Invalid parameter", status 1, under GM2's
explicit-refusal requirement. That exact SORT diagnostic/status is a stated
assumption pending the authentic utility capture in initech-0e5gu.

Host verdict adapters name the actual failed property. Setup/tool failures carry
no synthetic FAIL or completed-failure count. `test-verdict-controls` injects
failed mformat setup into all seven previously trapped drivers and checks cmp
I/O errors stay errors; its exit-trap patch fails those controls twice. ATTRIB,
LABEL, DEL refusal and interrupted TYPE have distinct repeated kill signatures.
The source for stamp-copy checks is now owned in command/tests/copy_stamp.sh,
so this component grades individual mtools byte/stamp comparisons directly.

Primary startup anchors COMSPEC and AUTOEXEC.BAT to the initial DOS drive
(initech-gl8tj, GM8 installed C: layout). Paths stay absolute when the user
subsequently selects data A:. Existing single-working-volume A: sessions
retain their captured paths. Delivery must still validate real C-only/C+A
boots after kernel/system/factory switch the installed volume; host path
properties alone do not establish that integration.

`make smoke-xcopy-buffer` executes the shipped XCOPY on both emulators with
a 200000-byte source over a different pre-existing destination. Independent
mtools bytes and fsck grade the staged replacement, including /V.
Raw two-second stamp words have their own mutation control; captured command
failures retain the exact assertion and status rather than disappearing into
a redirected host log. Fixture verbs are validated before builtin dispatch.

The FDISK verdict helper is covered by the same diagnostic controls: separate
CHS-byte and sfdisk-dump failures retain their actual names, and a comparison
I/O error remains an error. Its literal-message mutation must fail the control.

`make smoke-interact` types the genuine DOS 3.30 INTERACT commands through
the real REPL, preserving letter case and bracket/FOR keys. Independent
INT.TXT readback grades defined/unset percent literals, doubled percent and
FOR substitution; an interactive batch-expansion fault must fail twice.
This is a payload comparison, with trailing blanks removed from both sides.
Exact raw readbacks are retained: the replay exposed a distinct ECHO/redirection
trailing-blank mismatch (initech-mf37n), which remains open. The capture is
never rewritten to match the product.

The operator's ATA A: layout uses volume wording in FORMAT and the disk
copy/compare utilities, including retries and errors. This is an authored
Initech substitution for the genuine DOS 3.30 diskette wording; historical
captures remain untouched. Legacy geometry switches and the published
removable flag are unchanged. The host A: FORMAT/copy/compare journeys use
the shipped core and independent mtools/dosfstools readback with C: selected
as the running volume. Until delivery activates native system C:, FORMAT A:
correctly refuses the running A: volume; that guard is retained.

Healthy host graders print a positive completed-check summary. C invariant
programs use the factory assertion API; shell differentials report their
completed aggregate property after all independent comparisons pass. Named
failure summaries identify the actual false check. `test-summary-controls`
runs real C and captured-input shell producers through the independent
factory summary parser, and checks missing-reference and producer setup errors.
A reference or setup failure keeps exit 2 and supplies no semantic-failure
receipt. The summary-suppression mutant must fail that control twice.

The tier 0 budget is 60 CPU seconds (`TEST_BUDGET_S` in `tests.mk`). The
61 gates use about 20 s of CPU on a quiet machine, but beside other
projects' jobs and emulators the same suite, every gate passing, was
measured at 33 s to 37 s on 2026-12-22, and the default 30 s turned six
landings and a certificate red. The kernel's budget is 90 s for the same
reason. A suite that needs 60 s has become slow: speed it up.
