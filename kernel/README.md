# InitechDOS kernel

`make` builds build/kernel/INITDOS.SYS, a variable-length flat image at
0x500000 with a K386 loader header and linker-derived BSS bounds. The resident
stack remains [0x5f0000,0x600000); the retired transient and overlay reservations
no longer reduce the image window. No LTO, section GC, unusual ABI flags,
per-file optimizations or fixed-sector padding are used. All C uses the shared
TARGET_CC/TARGET_CFLAGS, with default cdecl. isr.asm already passes arguments
on the stack and cleans them at its call sites; its KERNEL_ASM_ABI declarations
explicitly preserve that convention. kstart.asm calls kernel_main with no
arguments; loader.c retains its existing nonlocal transfer assembly. Both
emulators exercise INT21, IRQ delivery, external program transfer and return.

main.c is the single production entry: startup, then permanent COMMAND.COM.
startup.c extracts the legacy-final BOOT_SHELL wiring: interrupt foundation,
console/banner, disk mounts, file/EXEC/absolute-disk
backends, RTC, ANSI console, vector table, CONFIG.SYS, then IRQ/input enable.
The old boot demos/selftest ISR are absent. Persistent mount/driver objects are
static because startup returns before the interpreter runs AUTOEXEC.BAT.
Reference behavior is legacy-final kernel_shell / tracer_boot.img; the hardware
and DOS references inside the original drivers remain the behavioral sources.

`startup_disks.c` implements the accepted GM8 delivery layout: discover fixed C:
independently of optional ATA A:, bind the installed C: system, then select it
through DOS. CONFIG.SYS, the loader and the permanent command processor share
that system volume. The resident `fileio_fat_system_drive()` identity survives
later DOS selections; `fileio_fat_drive_volume()` supplies its matching cache.
File I/O on C retains critical-error handling; raw absolute I/O does not prompt.
The interactive handler is installed only after the keyboard is bound
(`startup_disks_enable_prompts`). Until then, as with SYSINIT's INT 24h in
MS-DOS 4.0 `SYSINIT2.ASM`, which answers Fail, a disk error during the root
listing or CONFIG.SYS fails the read without a prompt.
C: is the only system. A C: without a cleanly read FAT12 COMMAND.COM binds
no system, whatever A: carries; startup then halts with DOS 3.30's
"Bad or missing Command Interpreter" (compat33 capture CFG3). Host tests exercise the production mount sequence with mtools
disks over file-backed ATA transport. `make smoke-startup` checks the product
C: with and without A: on both emulators, and the refusal with decoys on A:, including the executable
path reported by the Turbo Pascal runtime probe from initech-311t2.

Public machine/DOS contracts, including the existing physical-disk/INT13 host
transport declarations in block_device.h, are in include/, claimed from attic/spec and the
old kernel headers; the locked documents hardware.json, int21h_register.json,
block_device_contract.json and drive_letters.json sit beside them. dos_messages.json is compiled by gen_messages.c (host C)
into C/NASM catalogues under build/kernel. loader_validation.c is the real
validation formerly in loader_cold.c, included by loader.c as before, with no
external COLD mechanism. The console has private legacy pixel-format primitives
in console_pixels.*; the kernel has no dependency on FLAIR or apps. The mouse
IRQ driver remains kernel hardware; desktop event routing is not built.

Dependencies: dos/command/entry.h is the temporary resident interpreter entry
boundary explicitly permitted by CLAUDE.md, "Two interfaces". COMMAND.COM is
linked into INITDOS.SYS, so this private entry header and the existing shell
service calls are permitted until COMMAND.COM becomes a separately loaded
program (Release 2). Its narrow include path is set by this component; product
includes do not escape with ../. No other component private headers
are permitted. `make smoke` runs the outside factory smoke, including normal disk
programs on a separate test volume. `make test` runs the retained host gates
through tests.mk and mk/host-test.mk. tests/tools.mk registers the real C
harnesses; gate adapters preserve multi-command mtools/reference assertions in
isolated scratch directories. Shared host objects avoid compiling int21.c for
every invocation. All target-build rules remain in Makefile.

`make test-cold-host` checks the committed source in two fresh worktrees with
empty build directories, running all kernel host tests at `-j12` and `-j1`.
`COLD_HOST_REV` selects another commit for the regression; logs and worktrees
remain under build/kernel/cold-host. Generated catalogue dependencies are added
after all host-program registrations, before mk/host-test.mk creates their
object rules, so first compilation never relies on a previous image build.

Dependencies used only by host tests: factory/testlib, kernel public headers,
and the resident shell headers already documented above. Tests do not build
from attic. `PYTHON_FAT_REFERENCE` and `PYTHON_MESSAGE_REFERENCE` isolate the
inherited Python oracle dependency pending the operator's language decision.
THOROUGH=1 restores full legacy seed sweeps; the default has fixed bounded
seeds. Missing oracle tools fail. See tests/IMPORT.md for exact parity and
remaining ownership, and tests/SMOKES.md for the full emulator migration.

All inactive mutation guards were converted to patches. `make mutants` sweeps
the proved host patches with unmodified-baseline and mutated-build checks.
The original 39 pending patches are now all proved and active. No kernel
patch remains pending; this does not replace a fresh full mutation certificate.

Follow-up work:

- loader.c still exposes native tenant layout helpers and carries the old
  256-byte PSP / 512 KiB BSS limits from toolbox_gate.h. They are
  DOS executable-format/layout operations, with no GUI dependency, but the
  future SDK/kernel contract should own these constants explicitly.
- loader_validation.c retains rejection of COMMAND3 and FLAIROVL content, so
  old non-program files cannot become executable merely by being renamed.
  There is no kernel overlay loading or exact-address COMMAND transient.
- Windowed FAT16 EXEC limitations, fixed native/program windows, and the
  low-memory 8 MiB requirement remain.
- The parked desktop quarry belongs to the FLAIR desktop owner and is not built.
  Diagnostic-image and remaining program/session work is mapped in tests/SMOKES.md.

Ctrl-C checking follows DOS 3.30. With BREAK OFF, the default, the console
calls and AH=40h writes to the console device take a pending Ctrl-C, so
TYPE stops at once (initech-p6gzx, `tests/fixtures/break33`,
`make smoke-break-off`). BREAK ON adds a check on entry to every other call.

The optional environment hook is kernel_graphical_environment (public
include/environment.h). Its weak DOS-only default reports FLAIR is not
installed and returns. The desktop supplies the strong implementation only
in the system/ composition. desktop_console_restore restores the original
framebuffer console and indexed palette after that implementation returns.
The kernel has no Toolbox include or link dependency.

A divide error (#DE) in a running program's own code goes to the program's
INT 0 handler when it set one with AH=25h; otherwise startup.c's
program-fault hook prints DOS 3.30's `Divide overflow` and ends the program
with code 0 through the ordinary terminate path. AH=4Dh then reports type 1,
as after Ctrl-C, but only a Ctrl-C child marks the caller's break scope, so
a batch asks Terminate batch job after a break and not after a divide
overflow (initech-gct80). A fault in resident code,
or any other exception, still halts. `make smoke-divide` checks both cases
on QEMU and Bochs against `tests/fixtures/divide33` (initech-ui9gw).

A disk error under FLAIR raises the same `Abort, Retry, Fail?` as at the
prompt: written over the desktop, answered from the keyboard, as DOS 3.30's
handler does for a program that owns the screen. FLAIR binds
`int21_set_critical_surface` while it runs; it lends DOS the keyboard for
the answer, then swallows the keys typed meanwhile and repaints. The prompt
names the drive the failed sectors belong to (`int21_set_critical_drive`),
not the last selected drive. `make smoke-critical-desktop` checks this on
QEMU with a DATA disk that refuses writes (initech-ypgcj).

The ATA driver's status polls have a fixed iteration budget (about 1.5 s on
QEMU). Once the PIT runs, startup binds it with `ata_set_clock`, and a drive
still busy past the budget is given up to 31 s, the ATA-1 allowance for BSY;
before the clock runs the budget alone bounds the wait. A host slow to finish
a write or a cache flush had failed saves with General Failure.
`make smoke-slow-disk` copies to a DATA disk throttled to two seconds a
sector (initech-rn1zs).

`make smoke-conpair` builds the product image and runs a focused extended-key
regression on QEMU and Bochs at 8 MiB; `make smoke` runs this before the
aggregate smoke. A normal disk program reads 00h, outputs a line, then reads
the Alt-Q/Alt-R scan byte. Required guest verdicts and independent mtools
readback compare with literal pairs 00h/10h and 00h/13h. The program is installed
only on disposable test disks, never in the product image. Source: MS-DOS
Encyclopedia AH=07h two-read key contract and the IBM set-1 keyboard mappings
already exercised by the keyboard driver tests (initech-drm4v).

The regression's negative control is `mutants/con-pair-flow-control.patch`,
which removes the scan-byte guard from CON flow-control interpretation. Its
registered tier-0 kill is `test-conkeys-unit`. To repeat the emulator kill,
from the repository root, build a disposable source snapshot (no shared source
is edited):

```sh
conpair_copy=$(mktemp -d)
git archive HEAD | tar -x -C "$conpair_copy"
patch --fuzz=0 -d "$conpair_copy/kernel" -p1 < kernel/mutants/con-pair-flow-control.patch
make -C "$conpair_copy/kernel" -j6 smoke-conpair
```

That patched run must fail the byte/verdict assertions; the unmodified
`make -C kernel -j6 smoke-conpair` must pass. Both retain per-emulator serial,
fault reports, disk images and independent expected/actual bytes below
`build/kernel/smoke/conpair/`. The snapshot uses committed HEAD; commit the
test/client changes before replaying it.

loader_load_tenant no longer limits complete application files to 64 KiB.
There was no fixed staging buffer: the supplied callback carves PSP + rounded
file + BSS. 32-bit addition/rounding is checked for overflow, and allocation
failure returns LOADER_ERR_NOMEM. Existing EXE validation, e_minalloc format
and 512 KiB BSS policy remain. include/ now publishes the unchanged hardware,
loader, framebuffer and input/timer contracts used by the desktop binding.

Failed replacement CREAT and UNLINK preserve the original directory entry,
allocation map and data after recoverable metadata I/O errors (initech-rg6d5).
The shared destructive-metadata helper snapshots the FAT, validates the complete
old chain before mutation, and restores both FAT copies and the directory entry
on failure, including an error reported after a write reached the medium.
Rollback failure reports WRITE; persistent hardware failure and power loss are
not certified recovery cases. No data sector is written by either operation.
`test-file-conservation` faults every physical metadata write, before and after
persistence, in root and subdirectory cases with fragmented originals. An
independent FAT12 reader checks allocation ownership and matching FAT copies;
mtools extracts the original bytes after reopening; failed images must equal
the input image byte for byte. Successful delete/truncate controls also run.
Source: the FAT allocation invariant, CLAUDE.md's The constitution, and the
metadata layout in the Microsoft FAT specification. These checks establish
conservation, not historical DOS error-state parity.

Resident SFT entries 0..3 are pinned for the system lifetime. Their initial
counts remain fixed across inherit, DUP, DUP2, CLOSE and process teardown;
process-owned file and by-name device entries still count every JFT reference.
This completes the existing resident-device representation without changing
boot or shadow PSP construction. `console-inherit` checks parent handles across
child redirection/exit, with and without a saved console DUP; `review-handles`
checks repeated resident DUP/CLOSE. Source: IBM DOS 3.30 Technical Reference
p.4-15 handle ownership and the invariant that a live parent JFT cannot point
to a freed SFT entry. Pinning describes this kernel, not real DOS internals.

Ordinary `make test` builds the target and runs the unchanged import audit.
The resident command entry header uses the exception and expiry above; no
duplicate declarations or audit waiver hide that dependency. Legacy numeric
rule citations have been replaced with the current CLAUDE.md section names.

All 39 originally pending mutations now have repeated semantic kills, including
the seven previously promoted ones. The remaining 32 are promoted, with refreshed
contexts preserving their original faults. tests/MUTANTS-TODO.md is retired.
The live-loader host harness executes the actual freestanding stack switch and
return with only port/IDT hardware supplied by the factory, and uses mtools
fixtures for file placement. It grades resident conservation, own-base fixups,
CWD inheritance, high ownership/reclamation and in-place loads. Startup faults
are errors; only an armed, exact runtime NULL-source copy is an explicit failed
in-place invariant. Disk/dispatch suites add independently minted allocation,
FAT16 readback, labels, directory operations, FCB records and device refusals.
The saturating numeric parser is compared directly to libc's 64-bit conversion:
its original overflow fault wraps to 0..3, which FILES now independently refuses,
so public directive checks alone no longer distinguish the two implementations.
BREAK/not-ready tests emit canonical assertion counts so failures are never
misreported as kills without complete semantic evidence.

CREATE_NEW treats only an explicit FILE_NOT_FOUND as proof of absence;
lookup/media errors refuse before the truncating backend (initech-06l23,
IBM DOS 3.30 TR p.6-215). `test-create-new-error` checks that a one-shot
existence-probe read fault preserves the original bytes and complete image.

Positioned extension and MKDIR now have a complete metadata rollback boundary,
covering late FAT-copy, payload and directory-publication errors. RMDIR shares
the destructive-metadata rollback with CREAT/UNLINK. Failed writes acknowledge
zero bytes. Newly allocated/free data sectors may have changed, but both FAT
copies and allocation ownership are restored, and old named payloads survive.
This does not make ordinary in-place payload writes transactional. The additional
`test-allocation-conservation` sweep checks empty-file growth, append, MKDIR and
RMDIR in root/subdirectories with before/after-persistence faults, an independent
FAT reader, mtools readback and successful-operation controls (initech-lelwp,
initech-rxh8o and the RMDIR follow-up to initech-rg6d5).

WRITE refuses a failed final metadata refresh rather than acknowledging bytes
with stale SFT state. An opened file's I/O failure reports general failure,
not FILE_NOT_FOUND. General failure is the chosen primary error policy; exact
INT24 Fail/AH=59h parity is not claimed without further captures. Full root
refusal returns access denied, matching the retained genuine DOS 3.30 capture
in tests/fixtures/rootfull33/ (initech-knlbk, initech-2x5l7, initech-xhtlm;
IBM DOS 3.30 TR pp.6-42, 6-137..140). Tests exercise the real FAT backend through
INT21, not a mock file backend.

CREAT's runtime timestamp now participates in its directory commit instead of
being a separate fallible write after truncation. `test-create-stamp-conservation`
binds a fixed DOS clock and faults each backend write, including the former
post-truncation timestamp write; errors preserve the original image, and success
publishes the known DOS timestamp. The lower-level fat12_create entry retains
its deterministic default timestamp. Read-only positioned writes refuse before
entering the recovery boundary, so refusal does not issue rollback writes.

Qualified character-device opens validate the selected drive and containing
 directory before binding the device; device basenames still take precedence
 over ordinary files in an existing directory. Bare device names need no media.
 `test-device-paths33` compares OPEN/IOCTL/CLOSE classifications with the genuine
 DOS 3.30 DEVICES trace, including valid SUB aliases and missing-parent/invalid-
 drive refusals (initech-905b8). The capture proves refusal, not the exact AX code.

| CONFIG.SYS directive | Accepted values and observable effect |
|---|---|
| FILES | Decimal 5–20 sets the system file table capacity. A separate CON input/output pair takes one extra SFT slot. Native DOS FILES=5 through 8 open 2 through 5 additional handles. Values 21–255 receive the period unrecognized-command message. |
| BUFFERS | Decimal 1–99 is recognized as DOS syntax. A BUFFERS setting receives the unrecognized-command message for the fixed cache. |
| LASTDRIVE | The first letter A–Z sets the logical drive count returned by AH=0Eh. The count includes at least the two floppy letters and any higher mounted drive. |
| BREAK | Prefix ON or OFF sets the state returned by AH=33h and used by Ctrl-Break checks. |
| DEVICE | Bare ANSI.SYS enables the console escape interpreter when the file is on the CONFIG volume. Arguments receive the unrecognized-command message. An absent ANSI.SYS or another name token up to 15 bytes receives the captured bad-or-missing driver message. |
| INSTALL | A name token up to 15 bytes, with optional arguments, receives the unrecognized-command message. |
| SHELL | The resident COMMAND.COM requires /P. Its primary environment starts at 160 bytes or the /E size rounded up to a paragraph and grows when needed. The fixed EXEC storage limits /E to 3840 bytes. An empty, overlong, or unsupported final SHELL displays the captured bad-or-missing command interpreter message and stops before AUTOEXEC. |

Keywords and the implemented names and switches are case-insensitive. A
valid decimal token may have a whitespace-delimited suffix. LASTDRIVE and
BREAK use the prefix behavior captured from DOS 3.30. Invalid values, unknown
keywords, and DEVICE or INSTALL entries above eight per type receive the
unrecognized-command message. A bare unknown keyword consumes the next
nonblank line as its value. LF advances to the next line, CR ends a
directive within the current line, and Ctrl-Z ends CONFIG input.

`test-shell-config33` checks the real SYSINIT/FAT refusal and supported control;
`test-shell-startup` checks the actual production entry never invokes COMMAND
after refusal. `make smoke-shell-config` grades both emulators on the ordinary
image, with mtools image conservation on refusal and an AUTOEXEC write control.

`test-config-diagnostics33` mounts captured inputs with the real SYSINIT,
INT21, and FAT stack. It compares console messages with genuine VGA
transcripts and checks the BREAK state, logical drive count, ANSI selection,
and native DOS file capacity. It also compares the disk before and after
reading CONFIG. With no directives, the resident shell starts with BREAK
off, five logical drives, eight SFT entries in DOS accounting, and ANSI
disabled. The shipped CONFIG explicitly requests 20 files. The captured
65533-byte file is applied. Longer files receive the unrecognized-command
message and use the defaults.

The PS/2 Ctrl-Pause make sequence E0/46/E0/C6 produces one DOS break byte and
uses the existing batch cancellation path. Source: IBM PS/2 Common Interfaces,
Keyboards September1991 p32/Figure14(part3), and genuine DOS3.30 BREAK captures.
`test-kbd-unit` checks left/right Ctrl, releases and plain Pause/Scroll Lock
controls. `make smoke-ctrl-break` sends the actual QEMU physical chord during
PAUSE, matches the native termination question, answersY and verifies an
unchanged disk/no continuation file. A plain-key control continues the batch
and independently reads the expected output with mtools. No input scenario is
compiled into the kernel.

DOS path components are shortened to8.3 at the INT21 FAT backend boundary;
fat12.c retains strict field validation. Genuine raw DOS3.30 AH3Ch/3Dh and
namespace-operation captures in tests/fixtures/raw-name33 establish the boundary,
including long parent names, extension widths, space termination, wildcard
positions and invalid punctuation. `test-raw-names33` checks captured carries,
errors, counts and bytes, independent mtools names/payloads, unchanged refused
images, cluster conservation and CREATE_NEW alias preservation.

Runtime MKDIR timestamps for the parent entry, dot and dot-dot are published
inside its allocation rollback boundary (initech-9s4d2). No timestamp write
follows a successful commit. The deterministic fat12_mkdir wrapper retains its
fixed timestamp for lower-level format tests. `test-mkdir-stamp-conservation`
drives actual INT21/FAT with a fixed DOS clock, faults every physical write
before/after persistence in root and subdirectories, checks old named bytes
and failed-entry absence with mtools, allocation with the independent FAT
reader, and successful timestamps with a separate format reader.

`int21_file_replace(staged, dest, &cleanup_error)` is the staged replacement
entry for the existing resident file binding, not an INT21 service. Call with
both files closed, in the same directory on the same mounted drive. The binding
uses the same path/CWD/drive resolution as other file operations and restores
the previous selected I/O drive. It refuses devices, directories, labels,
read-only files, identical names and invalid/intersecting chains. FAT16 remains
read-only. Its destination-sector write publishes the staged chain, length and
last-write time while retaining the destination name and attributes. A reported
commit-sector error is reconciled against the actual directory entry. If the
new entry persisted, replacement is committed and never restores the old entry;
if publication did not happen, the error preserves the old named bytes.

Zero means the replacement committed. Any postcommit cleanup error is returned
separately through `cleanup_error`; callers must treat the save as committed
and must never unlink the staging name after that result. Cleanup removes the
staging alias before freeing the old allocation, and retries transient writes
once. Persistent media trouble can leave a staging alias or orphan allocation
for CHKDSK; power loss and persistent unreadable media are outside the safe
reported-error guarantee. The `test-replace` gate faults every physical write
before/after persistence in root, same-sector, separate-sector/subdirectory and
empty-file cases. mtools verifies named contents, fsck.fat verifies the image,
and the independent FAT reader proves allocation ownership and matching FATs.
Source: phase-2 safe-save ruling, initech-7mb66, and Microsoft FAT layout.

The commit outcome also governs AH=56h RENAME (initech-i7zfp). A rename whose
new entry persisted succeeds even if its write acknowledged an error, so a
first-save helper cannot report failure after publishing a previously absent
destination. Replacement records that write error in its separate cleanup
warning. In both cases readback retries two transient read failures. Persistent
unreadable media and power loss remain outside the recoverable-error guarantee.
`test-commit-outcome` covers root/subdirectories, failure before/after physical
publication, transient read failures and failed/persistently refused maintenance;
mtools checks the named destination after the caller's real failure cleanup.
The independent Toolbox test at 8a188549 reproduces the adopted-chain double
failure through both SDK save and FILE COPY (initech-8qgdz).

Overlay fixups are graded against the genuine DOS3.30 equal/unequal-factor
captures in tests/fixtures/dos33_overlay (initech-i1swl). The load destination
receives the module; the factor determines both the fixup address base and the
addend. Existing flat InitechMZ dword offsets/addends adapt the 16-bit probe;
foreign MZ refusal remains. Captured addresses and final words grade actual
product memory; this is no longer a detached reference self-check. Every actual
factor-based fixup range must be owned, with overflow refused before any write.

Flat programs without relocation records are linked for `0x40100`. Nested EXEC
refuses them with DOS error 0Bh if their allocated image address differs, before
transferring control (initech-0nuel). This follows the native fixed-base format;
IBM DOS 3.30 Technical Reference p. 6-200 supplies the Invalid format error.
`turbo/tests/ide/probe/README.md` records the formerly silent wrong-address run.
Native position-independent producers can explicitly declare PIC with this
16-byte executable preamble: `EB 0E`, ASCII `INITECHP`, then bytes
`01 10 01 00 00 00` (version, length, PIC flag, three reserved zeroes). The
short jump enters code immediately after the record. Only that complete record
permits another address; a missing, truncated or changed record grants nothing.
This declaration is the producer's promise that its code, data and stack use
no fixed image address. It does not relocate code. Existing KEEP refusals remain.
The real 32-bit transfer test covers fixed-base refusal, valid PIC execution,
every damaged record byte, parent PSP/high-memory preservation, arena reclamation
and unchanged disk bytes; ordinary top-level flat programs still execute.

An extended InitechMZ program owns a separate terminal MCB at `0x8eef0`, PSP
`0x8ef00` and 4096-byte environment `0x8f000..0x90000`. This is reserved former
load-buffer RAM: no product code uses that staging buffer now; boot/io_sys.asm
verifies RAM coverage through90000 and kstart.asm abandons its bootstrap stack
before C runs. The native flat contract remains intact: turbo/compiler/NATIVE.md
allows BSS through6f000 and seed/rt/start_dos.asm resets ESP to7fffc. Controls
inside that BSS window could be overwritten by an otherwise valid flat child.

Without a conventional caller/resident, one MCB paragraph at `0x3fff0` lets
the free DOS arena give a nested child PSP40000, image40100 and an initial stack
inside its own low allocation. Existing conventional callers/retained ranges
keep their chain; an occupied fixed image base still refuses with0Bh. The child
initially owns the largest free block and must shrink it before allocating
another conventional heap block (IBM DOS3.30 TR pp.11-4/5). No new INT21 service
is needed. This placement implements initech-fc4c3 / GOLDEN-MASTER item7.
Memory Arena Summary describes the bound DOS allocation chain; the native high
heap and reserved control block have separate ownership outside that chain.
The existing single extended-owner guard protects both reserved windows;
successful or failed preparation/return releases and clears both. The real
transfer property preserves all parent controls and high image/reserve/heap,
including a child writing the old BSS and stack boundaries, verifies the
separate published MCB owner/layout and proves reclamation with unchanged disk
bytes. Refused second owners conserve both windows byte for byte.

Host gate setup creates the complete helper alias set with one C adapter call,
retaining each gate's private directory. It no longer forks `ln` once for every
helper in every gate. Replacement metadata checks batch the independent reader
per scenario while still inspecting every committed image; distinct fixed
source/destination dates make the timestamp check observable. No test seeds,
fault positions, image outcomes, assertions or time budget are removed or raised.
On idle core 0 the same 105 gates measured 16.68 s before and 9.53 s after; the added
adapter filesystem regression separately checks complete alias creation.

AH=3Ch and AH=5Bh store CL OR 20h as the new entry's attribute and ignore
CH. They refuse 10h, 40h and 80h, and an existing hidden or system file
unless CX carries the same bits. The creating handle (and its duplicates) is
read/write and may write past the read-only bit its own CREATE set. Every
other handle still observes a read-only attribute when it writes.
Source: tests/fixtures/create-attrs33, a genuine MS-DOS 3.30 capture. CX=08h
(a volume label in DOS) is refused with 5 (initech-78dat).

AH=4Eh/4Fh keep a search entirely in the DTA's first 17 bytes, as genuine
MS-DOS 3.30 does: drive (A=1), template, attribute mask, the matched entry's
index and the directory's start cluster. Searches in different DTAs, or a
copied DTA, continue independently. AX is 0 on success. Source:
tests/fixtures/find-dta33. Bytes 17-20 are DOS-internal and left zero.

With standard input redirected to a file, AH=01h, 07h and 08h take each
byte verbatim (NUL and ^Z included) and wait for ever at end of file, and
AH=01h echoes the raw byte to standard output. Source:
tests/fixtures/stdin33 (genuine MS-DOS 3.30). AH=0Ah edits the file's
line and echoes to standard output; AH=0Bh returns FFh while bytes remain
and 00h at end of file; AH=0Ch chains to these without moving the file
position. A 03h byte in the file is delivered rather than treated as a
break; that case is not captured. AH=06h still reads the console.

AH=2Eh stores AL AND 1 as the VERIFY flag and leaves it in AL; AH=54h
returns it; the boot value is off (tests/fixtures/verify33). While it is
on, every FAT12 sector write, INT 26h included, is read back and a
mismatch fails the write.

GM2 mounts FAT16 for listing and reading only. DOS file mutations return access
denied; INT26 refuses with write protection. INT13 AH=03h refuses the entire
request with BIOS status03h before calling the backend when any requested sector
intersects a mounted FAT16 partition (A, C or D), including either boundary and
partition tail sectors. Startup also protects a mapped extent until its volume
probe succeeds. When the C: and D: table entries intersect, startup mounts
neither and protects both extents, because a FAT12 write through C: would
otherwise reach D:'s sectors (FDISK and mtools refuse to create such a table;
mtools reports `Partition would overlap with partition 1`). Mount policy is
keyed by physical disk and does not
follow the selected DOS drive. The shared FAT sector writer also refuses FAT16,
so resident FAT consumers cannot bypass the file layer. FAT12 stays writable.
Source: GOLDEN-MASTER item2 (operator amendment, 2026-11-14), Microsoft FAT BPB /
partition layout, IBM BIOS Interface Technical Reference AH=03h. Callers render
MSG-DOS-0008 `Write protect error writing drive %c:` for disk operations and
MSG-DOS-0009 `Access denied` for file operations; catalogue provenance is
include/dos_messages.json (ADR-0003 Appendix C).
`test-fat16-policy` mounts mtools-built FAT12/FAT16 partitions, lists/reads literal
bytes, exercises file/INT26/shared-sector/INT13 refusals and compares complete
refused disk images byte for byte, then independently extracts the old file.
The startup gate fails the first mount read on independently formatted FAT16
D: and A: fixtures and checks whole-request BIOS refusal and disk-image identity.

InitechDOS provides three OEM INT21 functions. Microsoft reserved AH=F8h..FFh
for OEM extensions in its [MS-DOS2 system-call documentation](https://github.com/microsoft/MS-DOS/blob/main/v2.0/source/SYSCALL.txt).
F8h is left unused; public constants are in include/dos_oem.h. These are Initech
extensions, with the existing flat register convention, not standard DOS calls.

| Function | Request and result |
|---|---|
| AH=F9h, Memory Arena Summary | AL=0. CF=0: full EAX=total data bytes (excluding MCB headers), EBX=free data bytes, ECX=largest free data block bytes. Includes every owner, counts each header once. CF=1/AX=7 for absent or corrupt arena; EBX/ECX=0. Other AL: CF=1/AX=1. |
| AH=FAh, Restart Computer | AL=0. Never returns, including unavailable or failed reset hardware. Requests the PC/AT 8042 reset pulse; if reset returns, interrupts are disabled and the CPU halts until external reset. No Ctrl-C cancellation can return to stale DOS partition state. Other AL refuses with CF=1/AX=1 and requests no reset. |
| AH=FBh, Console Page | AL=0 saves, AL=1 restores/redraws, AL=2 updates changed cells. EDX points to 4002 bytes: 2000 character/attribute pairs, then cursor row/column. CF=0 succeeds. Invalid AL/unbound console: CF=1/AX=1; null/wrapped buffer: CF=1/AX=9. |

The memory summary follows the validated MCB layout in include/mcb.h and the
existing CHKDSK data-byte convention; a corrupt chain produces no partial totals.
Restart uses the PC/AT 8042 / CLI / HLT sources already cited in include/power.h.
The console payload is include/tsr_contract.h's existing B800h-equivalent page.
The vector 39h alias of this service is retired (initech-9mora): InitechBase
uses FBh, and `smoke-oem` checks that INT 39h no longer fills a buffer.
Only resident startup binds the page and restart implementations. Disk callers
use INT21; the setters are implementation bindings, not application services.

`oem-services` tests literal fragmented/corrupt MCB layouts, complete page bytes,
cursor/canary behavior and nonreturning restart behavior including an absent or
returning backend. `make smoke-oem` runs an ordinary disk client on both
emulators, independently reads its 4002-byte page file with mtools and compares
literal bytes, then proves an actual restart reaches the prompt a second time.
A retained staging alias shares the destination's allocation head. The common
allocation guard refuses CREATE/truncate, positioned and whole-file writes,
size changes, UNLINK, moves and replacement using either shared entry before
changing a sector. Moving an alias to another parent cannot evade the guard.
Reads remain available. This is the operator's adopted-allocation invariant
(initech-oaouv); file refusals return DOS error 5, Access denied, from the
existing catalogue. Recovery may leave the alias/allocation for CHKDSK.
`test-commit-outcome` checks root/subdirectory refusals with zero writes, exact
whole-image preimages and independent mtools destination bytes. The permitted
pre-existing cleanup leak is not passed off as a clean filesystem; the strict
conservation reader remains unchanged. `make smoke-alias` runs an ordinary disk
client on both emulators and proves the complete working image stays identical.

<!-- interface-declarations -->
These interface declarations for CLAUDE.md "Two interfaces". Pure contracts operate
on caller-owned data; resident bindings are unavailable to disk applications.
Records grant type/layout access only. The audit checks the target make graph,
compiled includes, external symbols and interrupt vectors against these lines.
Interface role: startup
Interface export-binding: kernel/include/blockdev.h
Interface export-binding: kernel/include/boot_info.h
Interface export-binding: kernel/include/conedit.h
Interface export-binding: kernel/include/console.h console_clear console_cursor_wait console_draw_glyph console_erase_display console_erase_line console_get_cursor console_init console_pack_rgb console_putc console_puts console_restore_page console_save_page console_scroll console_set_attr console_set_cursor console_update_page console_write
Interface export-binding: kernel/include/devices.h devices_find devices_head devices_init devices_request
Interface export-binding: kernel/include/diskutil.h
Interface export-binding: kernel/include/dos_structs.h
Interface export-records: kernel/include/drive_letters.h
Interface export-binding: kernel/include/environment.h desktop_console_restore kernel_graphical_environment
Interface export-binding: kernel/include/fat12.h fat12_create fat12_create_timed fat12_dir_identity fat12_fat_window_init fat12_find fat12_find_slot fat12_find_slot_in fat12_flush_fats fat12_format_83 fat12_get_attr fat12_hide_dir fat12_mkdir fat12_mkdir_timed fat12_mount fat12_mount_primary fat12_move_dirent fat12_next_cluster fat12_read_dir fat12_read_dir_entry fat12_read_dir_entry_in fat12_read_fat fat12_read_fat_sector fat12_read_file fat12_read_partial fat12_read_root_dir fat12_read_sectors fat12_rename fat12_replace fat12_resolve_path fat12_resolve_path_from fat12_rmdir fat12_set_attr fat12_set_dirent_time fat12_set_entry fat12_set_size fat12_trash_suffix_name fat12_unlink fat12_validate_file_chain fat12_walk_chain fat12_write_file fat12_write_partial fat12_write_sectors fat16_next_cluster
Interface export-binding: kernel/include/fat_path.h fat_directory_path
Interface export-binding: kernel/include/fileio_fat.h fileio_fat_absdisk_written fileio_fat_add_drive fileio_fat_bind fileio_fat_bind_drive fileio_fat_current_volume fileio_fat_drive_volume fileio_fat_drop_drive fileio_fat_fat_buffer fileio_fat_raw_written fileio_fat_system_drive fileio_fat_volume_label
Interface export-binding: kernel/include/find_data.h
Interface export-binding: kernel/include/idt.h idt_get_gate idt_init idt_install_irq idt_install_trap idt_set_gate isr_dispatch_c panic_set_fault_hook
Interface export-records: kernel/include/initechmz_extended.h
Interface export-binding: kernel/include/int21.h crit_error_action dos_in_dos int20_dispatch int21_batch_checkpoint int21_conin_discard_through int21_conin_handoff int21_current_drive int21_cwd_reset int21_cwd_restore int21_cwd_save int21_directory_exists int21_directory_path int21_dispatch int21_file_replace int21_file_stamp int21_get_break_flag int21_get_exit int21_get_psp int21_high_init int21_high_swap int21_indos_ptr int21_io_drive int21_mcb_bind_above_residents int21_mcb_bind_program int21_mcb_exec_alloc int21_mcb_exec_free int21_mcb_exec_trim int21_mcb_reset int21_mcb_stats int21_mcb_usage int21_note_error int21_overlay_dest_ok int21_path_is_device int21_run_critical_error int21_same_file int21_select_path int21_set_absdisk_drive int21_set_ansi_console int21_set_ansi_gate int21_set_blockdev int21_set_break_flag int21_set_break_recovery int21_set_break_trace int21_set_clock int21_set_conin int21_set_critical_drive int21_set_critical_surface int21_set_devices int21_set_dpb_source int21_set_drive_selector int21_set_exec_backend int21_set_exit int21_set_file_backend int21_set_file_replace_backend int21_set_lastdrive int21_set_mcb_arena int21_set_media int21_set_overlay_backend int21_set_psp int21_set_sink int21_set_vectortable int21_swap_dta int21_tsr_count int21_tsr_top int21_vector_gate int21_write_fault int22_dispatch int23_dispatch int24_dispatch int25_dispatch int25_entry int26_dispatch int26_entry int27_dispatch
Interface export-binding: kernel/include/io.h
Interface export-binding: kernel/include/kbd.h kbd_bios_flags kbd_console_replay kbd_getchar kbd_haschar kbd_init kbd_input_claim kbd_input_init kbd_input_owner kbd_input_put kbd_irq_handler kbd_ring_empty kbd_ring_get kbd_ring_init kbd_ring_put kbd_scancode_put kbd_set_input_owner kbd_set_scancode_hook kbd_state_init kbd_translate
Interface export-binding: kernel/include/loader.h load_program load_program_from_fat load_program_in_place loader_bind_fat_volume loader_decide_env loader_image_is_transient loader_load_overlay loader_load_tenant loader_nest_enter loader_nest_leave loader_overlay_core loader_prepare loader_prepare_in_place loader_prepare_mz loader_prepare_mz_at loader_prepare_tenant
Interface export-records: kernel/include/memory_map.h
Interface export-records: kernel/include/dos_oem.h
Interface export-binding: kernel/include/memory_map.h
Interface export-binding: kernel/include/mouse.h mouse_init mouse_irq_handler mouse_set_event_hook
Interface export-binding: kernel/include/mouse_pack.h
Interface export-binding: kernel/include/panic.h panic_show_reason
Interface export-binding: kernel/include/panic_screen.h
Interface export-binding: kernel/include/pic.h pic_remap_and_mask pic_unmask_irq0_irq1 pic_unmask_irq12
Interface export-binding: kernel/include/pit.h pit_divisor_for_hz pit_init pit_irq_handler pit_set_tick_hook pit_ticks
Interface export-binding: kernel/include/power.h kernel_reset kernel_halt
Interface export-binding: kernel/include/psp.h psp_build psp_load_vectors psp_save_vectors
Interface export-binding: kernel/include/rtc.h rtc_day_of_week rtc_decode rtc_encode rtc_now rtc_set
Interface export-binding: kernel/include/sft.h jft_alloc sft_alloc sft_close_process sft_dup sft_dup2 sft_from_handle sft_inherit sft_init sft_set_files_limit
Interface export-pure: kernel/include/mcb.h mcb_chain_intact
Interface export-source: kernel/mcb.c
Interface temporary: resident-command initech-1frx2
The private dos/command/entry.h include and resident shell calls expire when
COMMAND.COM becomes a separately loaded program (Release 2).
Interface export-records: build/kernel/dos_messages.h
Interface export-binding: kernel/startup.c serial_putc serial_puts serial_putu serial_puthex32 serial_puti
Interface export-binding: kernel/isr.asm irq12_entry
The earlier private-header import-blocker notes predate c7398425. The current
test/import gate checks this exact resident entry exception mechanically.
<!-- end-interface-declarations -->

`test-mkdir-rollback` uses mtools to fill a one-cluster parent, and for the
NO_SPACE case allocates all but one cluster to a real named file. Failed
MKDIR must restore the pre-call live and persisted FAT and parent bytes;
mtools, fsck.fat and the independent FAT reader then verify named bytes and
allocation ownership. The old flush-fail/no-space patches only removed inner
cleanup and survived because the later rxh8o wrapper restored the same state.
Their replacements disable recovery at both layers for the selected error,
retaining the original observable fault rather than grading redundant code.
Source: Microsoft FAT specification allocation invariants, not a DOS error-state
parity claim (initech-xn1ev).

Kernel host assertions report `FAIL` and completed `INITECH_CHECKS` counters
at the comparison that fails. Shell assertions distinguish mismatch (exit1)
from tool/I/O failure (other status); producer statuses remain intact. The
`test-verdict-controls` gate checks healthy and mismatched properties, missing
tools, explicit exit2 and missing cmp inputs against the shared verdict reader.
Its mutation turns tool failure into an assertion and must be rejected.
SFT/TSR/SEEK tests finish after a proven bad prerequisite, before using the
invalid state. The invalid-buffer test arms recovery only around its deliberate
NULL/wrapping accesses; unrelated faults remain errors. The Retry test grades
queue exhaustion only in its armed finite-input bound case. These are test
transport changes, with no kernel fault hooks (initech-vocfm).

`test-dos-stamp-host` retains the existing DOS fixture/INT21 producer and
independently grades all five timestamp pairs with the foreign FAT reader
against mtools-created reference files. It requires the real producer's
completed-operations marker before grading; if the properties pass but the
producer failed, that remains an error. Its controls enter the real helper,
then inject an exit after completed operations and prove that passing disk
comparisons cannot hide it. The two additional mutations remove the completion
guard or ignore producer status. This repairs the three remaining stamp-gate
runner errors without modifying the DOS component (initech-vocfm).

The conservation gates extract each failed image's original files/directories
with one recursive mtools traversal into a fresh per-image directory. Every
payload/empty-file/directory check and whole-image comparison remains; explicit
assertions now report byte mismatches as semantic failures. A positioned-write
error that damages the old payload is a separate mutation, so allocation-only
checks cannot stand in for the named-byte guarantee. No fault position is
removed to reduce the number of mtools processes.
AH=3Eh CLOSE releases any valid process JFT slot, including 0..4. Resident
SFT entries stay pinned. Closing a file opened or duplicated into a standard
slot releases its counted reference. Closing an invalid slot returns DOS
error 6. See the genuine DOS 3.30 CLOSE3 capture and period references in
`tests/fixtures/close3-dos33` (initech-kyrcw).
`test-close-standard` checks slot reuse, parent handles, pinned devices,
repeated CLOSE and file references for all five standard slots. `smoke-oem`
runs the flat CLOSE3 adaptation on both emulators.

The tier 0 budget is 90 CPU seconds (`TEST_BUDGET_S` in `tests.mk`). The
126 gates use about 55 s of CPU on a quiet machine, but under a top-level
`make -j16 test` beside other agents' emulators the same suite was
measured at 61 s and 75 s of CPU on 2026-11-28, so a 60 s budget turned
landings red at random. Bring it back down when the suite is sped up.
