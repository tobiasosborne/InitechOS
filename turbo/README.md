# Turbo Initech

Two compilers: `seed/` is the C host bootstrap; `compiler/turbo.pas` is the
Pascal compiler. The seed emits assembly for NASM and binutils on the host.
The Pascal compiler emits native flat COM and extended InitechMZ executables,
plus optional assembly for independent factory byte comparisons. No host
assembler or linker finishes the programs compiled inside InitechOS.

`make` builds the seed, the FPC host compiler and resident `TURBO.COM`.
Despite its name, TURBO.COM is an extended InitechMZ container: a flat 32-bit
module linked at zero, relocated to 0x600000 by the content-dispatch loader.
Startup retains the loader's separate 64 KiB stack; descriptor reserve covers
BSS including alignment. Files, console output and exit use INT 21h. The bare
factory startup retains serial output. No private kernel code is included.

`make test` composes 8 seed, 44 compiler and 15 IDE host entries, plus
the factory assertion controls, including
19 FPC execution references and independent native byte comparisons (19 flat,
20 extended). The two
compiler placements are packaged with factory/mz/mzlink
and checked by the independent mzcheck against the actual extended limits:
262144 module bytes, aligned module+reserve before 0x7ef000, native heap
header, separate guard and stack. The old conventional compiler placement
gates are replaced by these real limits. Small programs retain their flat
runtime/link route. Each host component retains its 30-second suite budget.
Runtime is a checked-in NASM byte table with a tier-0 regeneration comparison;
see compiler/NATIVE.md. The compiler patches include five native
encoder/fixup/relocation/layout and five generated-execution patches.
For every source, both compiler emissions match one fresh independent
NASM/link result; their assembly and native containers also match each other.
The suite does not rebuild identical foreign-tool inputs for the second pass.
CLI comparisons reuse only this invocation's fresh, independently graded dump
outputs; ordinary-mode and DOS-saved source translations still run separately.

`make smoke` builds the product image. The execution matrix uses private
installed C: copies with A: attached. QEMU and Bochs each execute all 19
corpus programs and 21 regressions through
direct seed output, hosted Pascal native output, and resident Pascal native
compilation. Hosted and resident Pascal output also runs as flat COM:
400 executions, preserving the prior comparisons for
computed characters at the start of concatenations, including higher temporary
bases. The earlier probes cover minimum-Integer div/mod and string temporaries
in Length and record indices.
Bochs uses the shared harness's progress renewal: 300 seconds initially and
after progress, with the shared ceiling of three initial budgets. Resident
compiles omit the lexer/parser and assembly dumps. Every registered case runs.
Every registered case fits the flat arena; missing flat output
fails. Complete stdout and extracted files match FPC;
the original corpus also matches its authored goldens. mzcheck validates the
emitted containers. See tests/execution/README.md for the red-first probes and
the explicit 32-bit endpoint reference normalization.
The guest TIMER test utility brackets compilation through DOS GET TIME at its
1-second resolution. Compilation timing remains recorded per resident case.
Test material goes on disposable copies. Images/logs remain under
build/turbo/smoke. The old placement-only check is tests/smoke/placement.sh.

`make selfhost` builds K1 on the host, then performs K1(S) -> K2 and
K2(S) -> K3 on both QEMU and Bochs at 8 MiB. Each leg boots a private copy of
the same installed C: image and stages its supplied compiler and source in
`C:\PROOF`. The attached A: disk carries a different source of the same name.
mtools extracts the inputs and the complete output from the written C:
partition. K2==K3 must hold on each emulator and both results must agree.
QEMU artifacts remain under build/turbo/selfhost. Bochs artifacts,
configuration, boot-image identity and timing are under its bochs/ subdirectory.

Factory gives emulator runs independent resources. Bochs uses an explicit
3600000ms acceptance bound for each complete harness invocation, including
startup and cleanup. Calibration at 600s and 1200s expired during
native emission. A monotonic acceptance check also rejects late completion
regardless of the harness verdict, and timed_out must be zero. Override only
with TURBO_BOCHS_TIMEOUT_MS. Ordered per-phase waits are a separate factory
follow-up, initech-b8vxr; the operator authorized this bounded whole-run route
until that interface is available. No factory default or QEMU limit is changed.

Controls reject a corrupted QEMU candidate, a corrupted Bochs K2 attempted in
a real guest boot, and an impossible one-millisecond Bochs deadline. The Bochs
corruption preserves MZ/tag but changes the descriptor version, so its red is
a clean loader refusal rather than raw-COM execution or a timeout.

`make ddc` requires that seed-path certificate for the same C: image, then uses the same
compiler source built with Free Pascal as the independent host bootstrap.
That compiler emits D1 directly; D1(S) runs in the OS on both emulators to
produce D2. Each D2 must equal its K2/K3 and the other emulator's D2.
Contamination and changed-source controls must fail. Evidence, FPC version
and bootstrap hashes remain under build/turbo/ddc, with a separate bochs/ tree.

The fixed point previously measured on the split disk layout was K2==K3==D2
on QEMU and Bochs: 241239 whole
container bytes, SHA-256
63abb2ce0325e3048f5146da294bc855ae997def5fda78bb8bff149475a57726.
The exact compiler-plus-IDE source has SHA-256
86abae7dcf44827ca9a95014960643fd6f1a6eba1a2d3f8e55ade04c0c5a1cb1.
QEMU DOS-clock compilation times are 41s/65s for K2/K3. Bochs K2/K3 take
355s/452s on the guest clock and 620.413s/1175.646s for the complete host
harness runs, each below the unchanged 3600s acceptance bound under concurrent
host load. These runs omit factory trace and assembly dumps; no container
bytes are filtered from the comparison. Corrupted-container, clean guest
loader-refusal and impossible-deadline controls are red. Runtime-encoder
authorship remains open separately as initech-cd2yi.
The separate `make ddc` invocation completed both FPC-bootstrap OS translations;
QEMU D1(S) took 39 guest seconds; Bochs took 452 guest seconds and 791.128s
for the complete host harness. Both D2 containers equal every K2/K3 byte.
Contamination and an actual change to the used SourceMax constant make the
comparison red. Source identity binds DDC to the completed selfhost run.
The checked-in NASM tables regenerate
byte-for-byte. Times use the guest clock with 1-second resolution. DDC removes sole
reliance on the C seed's translation and its bootstrap assembler pipeline.
It still trusts the compiler source (including runtime byte tables), the
independent FPC path, host tools, loader, emulator and hardware. The controls
show comparison sensitivity, not resistance to every possible shared attack.

FPC, NASM, GNU binutils and mtools are required; missing tools fail. The added
DOS intrinsics are described below. Existing corpus/protocol goldens are
unchanged; the argument fixture adds a literal stdout oracle. Emulator
work never runs in tier 0. See ROADMAP.md for remaining
GOLDEN-MASTER.md item-7 work and the final delivery session.

Seed and compiler entries emit explicit assertions under `tests/entries.sh`.
The adapter requires a positive completed summary consistent with exit status;
setup failures, harness timeouts and absent serial are errors, never kills.
Host-only controls in `tests/` include a catch-all-exit mutation. The original
strict sweeps killed all 20 seed, 17 compiler and 17 IDE patches with zero
survivors or errors; the assertion-control patch also had a semantic kill.
The current inventory has 28 compiler and 26 IDE patches, including the
save/reload and compiler/IDE batch regressions; added defects have semantic kills.
The comment-only control survives, while injected NASM/FPC failures, missing
serial and harness timeouts are errors with zero kills (initech-kkqbw).
These results replace the earlier totals from the rejected exit-1 adapter.

## Runtime for the IDE (stage B, initech-n6r9v)

Both compilers accept TP 5.5's recoverable I/O: a comment holding exactly
`$I-` or `$I+` switches I/O checking (default on); `IOResult()` returns and
clears the pending DOS error; `Close(f)` (103 when not open), `Erase(f)`
(AH=41h) and `Rename(f, name)` (AH=56h, f takes the new name). While an
error is pending, I/O does nothing; checked code calls `rtl_io_check`,
which prints the old `FILEIO-ERROR AX=n` line and exits. `ReadKey()`
returns AH=07h's character, 0 then the scan code for extended keys. The
switch is sampled after a call's closing parenthesis, so it belongs
between statements. Reference: TP 5.5 Reference Guide (IOResult, the I
directive); Free Pascal is the independent oracle: `gen_ioresult` matches
its hand-computed golden under FPC and, through all five paths, in the
image on QEMU and Bochs; `ide/tests` checks ReadKey's codes and the abort
in the image. The runtime is 1553 bytes (padded to 1568); its error word
sits in the code and is addressed position-independently, so neither
output form gains a relocation. `tests/runtime.sh` also checks that the
compiler's fixed runtime entry offsets equal the linker's.

**Capacity.** One TURBO.COM must hold the compiler and the IDE. Measured:
the compiler alone uses 904 symbol rows, 576 names and 5,679 pool
characters; with the IDE's editor 1,292, 795 and 7,216, before its compile
and run commands. Limits are now 2,048 rows, 1,536 names and 16,384 pool
characters (were 1,024, 704 and 6,144): 57,856 more bytes of BSS (ten
4-byte columns x 1,024 rows, 832 names x 8 bytes, 10,240 characters),
inside the extended module's reserve and small beside 8 MiB. The seed's
tables grew the same way on the host (1,024 globals, 512 routines, 256
global arrays). `ide/tests` `one-program` compiles the compiler's
declarations with the IDE as one program with both compilers; at the old
limits it failed with `char pool exceeds POOLMAX=6144` and the seed's
`TC_MAX_SYMBOLS exceeded`.

## IDE (GOLDEN-MASTER item 7): the frozen surface

The reference is real Turbo Pascal 5.5 under real MS-DOS 3.30:
turbopascal-decomp `goldens/minted/MINT06` (raw B800h cells, CRTC cursor,
disk read-back; distilled in its `specs/ide-journeys.md`) and MINT01/02,
pinned by `goldens/CORPORA.lock`. Geometry, attributes, cursor and
behaviour come from those captures; their wording that names the original
vendor or product does not appear on any Initech screen.

- **Program.** One `TURBO.COM`: no arguments opens the IDE, a file argument
  compiles from the command line (operator ruling on the IDE design). See
  "Packaging" below for its command-line mode.
- **Layout.** The editor is always TP 5.5's zoomed editor (MINT06
  `03_zoom`): row 0 menu bar, row 1 info line (0x17), rows 2-23 text
  (0x1E), row 24 status line (0x70, keys 0x74). The Watch window does not
  exist, so the framed two-window layout is never shown and F5 is absent.
- **Menu bar.** `File` `Edit` `Run` `Compile` at columns 4, 12, 20, 27, as
  in TP 5.5; no other titles. At start the bar is active with File selected
  and the cursor hidden (`02_editor`); Alt-E or Esc enters the editor.
  Edit is not a pulldown (Alt-E enters the editor). F10 activates the bar
  on the last used title.
- **File:** New; Load (F3); Save (F2); Write to; Quit (Alt-X). Pulldown
  geometry and item positions as TP 5.5's File menu with the absent items
  removed.
- **Run:** Run (Ctrl-F9); User screen (Alt-F5).
- **Compile:** Compile (Alt-F9); Make (F9). With one file and no units
  they do the same work. The executable always goes to disk: the box title
  is TP's "Compiling to Disk" (`13c`) form.
- **Editing:** printable characters, Enter, Backspace (joins at column 1),
  Del, Ins (Insert/Overwrite; only the info-line word changes), arrows,
  Home/End, PgUp/PgDn (21 lines, cursor keeps its screen row),
  Ctrl-Home/Ctrl-End (top/bottom of window), Ctrl-PgUp/Ctrl-PgDn
  (start/end of file), Ctrl-Y (delete line). Tabs in a file are kept and
  shown at 8-column stops; horizontal scrolling as `37`. The Tab key and
  auto-indent are absent (the Tab key's TP rule is not established by the
  captures), and so are the info line's `Indent` and `Unindent` words.
- **Info line:** `Line n` at column 6, `Col n` at 17, `Insert` at 25,
  modified star at 57, drive and name at 59, as `03_zoom`/`04_typed`.
- **Status line:** only keys that exist, in TP's format (one leading
  space, two spaces between items), the captured legend's surviving
  items: ` F9-Make  F10-Menu`;
  inside a prompt ` Esc-Abort`.
- **Errors:** the first error replaces the info line, attribute 0x4E
  across the row, TP's number and text where the error is one TP has
  (`Error 85: ";" expected`); Initech's own limits keep honest Initech
  wording. The cursor goes to the token; an off-screen error line is
  placed on screen row 13. The next key restores the info line and keeps
  the position (`07`, `08`, `34`). Undeclared identifiers show
  `Error 3: Unknown identifier` (`ide/tests/unknown`).
- **Files and prompts:** F2 on an unnamed buffer asks for a name (TP's
  "Rename" box, `05`); Write to asks for a new name and confirms an
  overwrite (`48`, `49`); New/Load/Quit on a modified buffer ask
  "NAME not saved.  Save? (Y/N)" in the Verify box, Esc cancels (`43`,
  `46`, `56`); failures show the Error box and leave the buffer modified
  (`51`, `54`). Load adds `.PAS` to a bare file name. Enter on the
  `*.PAS` mask opens the matching-file list with directory entries after
  files. Arrows move the selection, Enter selects, and F4 edits the mask
  (`ide/tests/file-list`). Saving keeps the previous version as `NAME.BAK` and writes
  lines joined by CRLF followed by one 0x1A, as TP 5.5 does
  (`disk/DEMO.PAS`, `disk/DEMO.BAK`).
- **Run and user screen:** Ctrl-F9 makes first if needed, never runs an
  old executable after an error, and returns straight to the editor;
  Alt-F5 shows the screen the program left until a key is pressed (`14`
  to `16`).
- **Absent, not refused:** Help/F1, Pick, Directory, Change dir, OS shell,
  Options and Debug menus, Break/watch, Watch window, Zoom/Switch, trace,
  step, breakpoints, Program reset, Go to cursor, Build, Destination,
  Find error, Primary file, Get info, search, blocks, clipboard, undo,
  multiple windows, mouse, syntax colour, 43/50-line modes, the splash
  box. No greyed placeholder or "not available" message exists for them.

The editor, chrome and paged buffer are in `ide/` (its README): tier 0
compares 54 screens with MINT06 and the Load-list captures, and five
unnamed-save screens with repeated
MINT08, plus the saved bytes with TP 5.5's; `make
smoke` repeats both journeys with the Turbo-compiled IDE in the booted
installed C: image on QEMU and Bochs. The single-program native journey also reads the
actual DOS screen page through a separately compiled C reader: an authored
full-page pattern and cursor, three MINT06 compile/error screens, and six
MINT07 Run/User screens. A keyboard journey drives the real no-argument
TURBO.COM and reads its saved source and backup from C: independently, with
a different source of the same name present on A:.

`make finale` drives the installed C: distribution on QEMU and Bochs.
In the shipped IDE it repairs and saves DEMO.PAS, runs it against Free
Pascal's output, and compiles the installed TURBO.PAS. The new compiler
compiles the same source after the IDE quits, in the same boot.
Independent FAT read-back checks the saved demo, its backup, the
unchanged installed source and compiler, and the two whole output
containers. Evidence remains in `build/turbo/finale`.
The installed finale, separate self-host and independent Free Pascal
bootstrap runs on both emulators matched at 255411 bytes with SHA-256
c3e5263eabd78b7b6f189ee103f433902d0f073756a16fd9766b1563cbef42ea.
The compiler source SHA-256 is
70c022b53551533519e5c44550bf42377cc8be66577af8feeeb94b3c51ff262d.

### Packaging

The compiler and IDE are one single-file Pascal program. No arguments opens
the editor; a source filename compiles to TURBOOUT.EXE and, when it fits,
TURBOOUT.COM. A successful command-line compile reports the source name,
line count, module size and global storage. `/DUMP filename` enables the
lexer/parser protocol, native emitter records and assembly listing.
The semantic precheck still supplies canonical type errors in ordinary mode.
Input aliases of the compiler's output names are refused before any write.
The saved
CRLF plus DOS EOF form of the compiler source also fits the input limit and
produces the identical whole container.

The kernel's published nested-flat EXEC placement now lets the resident
extended compiler run its flat output at the required base. The IDE publishes
fresh outputs under the selected source's name and prefers its COM for Run.
An extended child is still refused while an extended parent is live; its real
load error is displayed. MINT07, captured twice under real TP 5.5/MS-DOS 3.30,
specifies return to the editor after both Halt(0) and Halt(7), without an exit
code dialog, and Alt-F5 until any key. `tests/ide/probe/README.md` retains the
original placement evidence and its successful repeat.

Both compilers implement ParamCount/ParamStr from the DOS PSP, GetDir through
AH=19h/47h, Execute through AH=4Bh/4Dh, Halt through AH=4Ch and ScreenPage
through the published AH=FBh packet. ScreenPage marshals Pascal character
array slots to the packed DOS page. The raw-PSP runtime probe reads the DOS
executable-name trailer that supplies ParamStr(0) (initech-311t2). Paths,
tail arguments, quoting, current directory, child exit status and load
errors match the captured or published DOS values on the installed volume.
FindFile(mask, var entry: string[255]) returns file attributes or a
negative DOS error. It starts a search on a nonempty mask and continues
on an empty mask using the same entry variable. It stores the DOS search
state in that variable and restores the caller's DTA after AH=4Eh/4Fh.

<!-- interface-declarations -->
These interface declarations for CLAUDE.md "Two interfaces". Pure contracts operate
on caller-owned data; resident bindings are unavailable to disk applications.
Records grant type/layout access only. The audit checks the target make graph,
compiled includes, external symbols and interrupt vectors against these lines.
Interface role: dos
Interface product-elf: build/turbo/compiler/extended/zero.elf
The package recipe links this ELF into shipped TURBO.COM; Multiboot startup
objects in all are judging fixtures, not DOS application inputs.
<!-- end-interface-declarations -->

The current save fixes add FileAttributes(file), a narrow integer intrinsic
for published DOS AH=43h: an attribute mask or negative DOS error. This lets
the write-aside save retain TP 5.5 MINT06's read-only refusal without a new
kernel service. Its appended runtime bytes and entry offset are independently
checked against NASM/ld. The current self-host source includes these save fixes
and the integrated compiler/IDE commands.
