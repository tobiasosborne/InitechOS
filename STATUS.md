# Status

Rewritten 2026-12-25 at about 10:05 CET, at the start of phase 7, the
last work on the master. On Spiral (WSL2, 64 cores, home
/home/tobiasosborne; `-j16` is the normal figure). Setup: `docs/SETUP.md`.
Reports and handoffs live in the private repository cloned at
`/home/tobiasosborne/Projects/InitechOS-reports/`; this phase's are in
`phase7/`, and `phase7/PROGRESS.md` there is the running account.

## Head

The last product commit before this phase is 92979a7c0; books, captures, a
source comment and this file follow it.

Certificate: running since 09:57 on b4acfada, the same product code. The
last complete run, on 9ada0415, passed clean test, image and smoke on both
emulators, reproducible build, selfhost and ddc. The run on 2037e98e passed
clean test, image, smoke and reproducible build and was cut off by a restart
of the machine. Until the present run ends, `mutants`, `selfhost-ddc`,
`status`, `bigkernel` and `tracked-files` have no result on this code.

## The golden master, item by item

| Item | Acceptance | On the head | Still open |
|---|---|---|---|
| 1 It boots | `make cert` boot legs on both emulators; image hash equal across two clean builds | both green on 9ada0415; top test and smoke green on every landing since that needed them | `mutants`, `selfhost-ddc`, `status` and `bigkernel` on this head |
| 2 InitechDOS | FAT differential vs mtools; kernel host suite; scripted DOS session on the booted image | this shift: shipped files dated 2-17-92 12:00p (3cebbb41); FDISK worded as DOS 3.30; MD on a refusing drive asks once; ECHO with a separator and drive changes, redirected (4958a896); F3 after Ctrl-C, ECHO's blank, ^C in a redirected file (1031cf1d); MKDIR aborts only after its undo (d9e8494b) | whether other writing INT 21h calls abort inside the FAT code has not been looked at; full `make -C dos smoke` not repeated on the head for FAT16, transfer, ATA and XCOPY |
| 3 The frame, alive | frame scene smoke; the operator looks at the live scene and the clip and says yes | unchanged this shift | the operator's eye; 14itf |
| 4 Desktop and small apps | each app's host suite and smoke; dead-command sweep | FLAIR keeps no events while a DOS program runs (ut5oi, 3c07103f) | duihg, P3, not reproduced |
| 5 InitechBase | differential corpus vs real dBASE III+; round trips; Y2K program | h1887 (the overwritten year) fixed. New, each against genuine III+ 1.1: HELP with its menus and our own HELP.DBS; BROWSE panning, Set Options and phrases; memos of new records; command recall, F2 to F10; the designers' field menu, editing keys and zoom; every REPORT FORM and LABEL FORM option; the structure editor's menu and checks; COPY to DIF, SYLK, WKS; STRUCTURE EXTENDED and CREATE FROM; SORT's clauses; DIR paging; SET ALTERNATE's typed lines; file-name prompts. EDIT and CHANGE take scopes, FOR and WHILE (aa52c408); PRIVATE ALL and the scope of variables are as genuine (92979a7c). | B: erhhx (TOTAL's clauses), 4894f (the offer of help takes any key), 7oj3e (SET CARRY), nxb80 (SET MENU), hohrh (status bar colours), 0bjgq (function keys in the designers), 9go8s (APPEND FROM DIF, SYLK, WKS), tdv4z (INSERT BEFORE BLANK). ASSIST (d21ai) and the screen (2nkfy), query (cua5x) and view (4ut2v) builders, in this master by the operator's ruling of 2026-12-25; none is in yet |
| 6 Initech 123, InitechWord | .WK1 and .WP5 differentials; suites and smokes; dead-command sweep | unchanged this shift | 0c0t (fidelity); B 710dc |
| 7 Turbo Initech | corpus vs Free Pascal; `make selfhost` and `make ddc`; finale run | finale green on QEMU and Bochs, 36 checks; self-host and Free Pascal bootstrap give the same 261199 bytes (721c4c5f). ry6ge, utyg7, j3gr6 closed | nothing at A or B |
| 8 Delivery | clean install-and-boot run; manuals' screen and transcript check against the release candidate | the InitechBase books cover the commands of 6 and 22 December and HELP; the C: screens' free space is compared masked, printed as captured | ipu5; p4siz |

Open counts are not remaining work: most open rows are deferred,
release 2, or check faults.

## Owners

Phase 7, one worker a line; several share `apps/initechbase/` by file.

| Line | Work |
|---|---|
| s7-scr | screen builder, SET FORMAT |
| s7-qry | query builder, then view builder, SET VIEW, SET FIELDS |
| s7-asst | ASSIST |
| s7-ed | TOTAL, SET CARRY, SET MENU, INSERT, APPEND FROM, function keys, InitechBase fixes |
| s7-apps | Initech 123 inline editing and F4, InitechWord Retrieve, p4siz |
| s7-dos | INT 21h aborts, the deferred P1 rows, duihg; `kernel/`, `dos/`, `flair/` |

The orchestrator holds `mk/`, `sdk/`, `factory/` and the top Makefile.
After these: the books on the release candidate, then the frame.

## Landing

As CLAUDE.md "Landing a change", through `~/w/land.sh` (copy in reports
`phase6/`): from your own worktree `submit`, then `wait`. First come,
first served, in one warm worktree `~/w/land`; it rebases, runs the full
`make test`, adds `make smoke` when a shared path changed, and pushes.
Stacks that wait together are tested and pushed together; if that is not
green the first is tried alone. Workers do not run `make mutants`.
forms_replay.cases merges by union on this machine
(`.git/info/attributes`).

## Parked branches (on origin)

- `parked/s6-gen` (a84689969): function keys type their text in the
  designers and the structure editor (0bjgq). Two red cases: the replay
  does not know the key F6 (struct-s57), and forms-q64 differs after F3.
- `parked/s6-help-total` (364cbe749): one genuine TOTAL capture (erhhx).

Landed and only to be deleted: `parked/s3-bedit` (as 4451c460),
`parked/s3-bcmd`.
Older: `initech-uwpo7-park` (deferred nit), `textmode-spike-park`
(Release 2, never to be merged), the day-3 branches (check with
`git cherry origin/main <branch>` before deleting).

## Direction and rulings

- InitechDOS first, then FLAIR and the small apps, then the apps,
  delivery and manuals; the frame last.
- Real DOS 3.30 captures are the oracle for every DOS behaviour.
- Bochs runs its Pentium model (no 486 in this build).
- The Initech logo is the Initech Building Blocks; the menu behind it
  is the Blocks menu (operator, 2026-12-06).
- Operator, 2026-12-06, on the frame's twelve open judgements
  (reports `phase5/frame/DIFFERENCES.md`): accepted as they are: O1
  chrome scale, O2 chart title bar, O3 glyph and clock in the menu bar,
  O4 progress bar with a track, O8 caption size, O9 Mac window
  highlighting, O11 the save stays on C:. To be fixed: O5 the total
  right-aligned and bold, O6 a drawn double rule above the total, O7
  the busy cursor ("should be the windows hourglass"), O10 a folder
  MDDATA on Drive A, O12 Geneva 9 spacing after `m`.
- Operator, 2026-12-06: FDISK on the system disk shows its menu and
  the partition data and refuses only the options that change the disk
  (initech-q0kg7; initech-136z5 stands). The Finder's whole-column
  label rule stands (initech-yoj66 closed). InitechBase gains the
  full-screen editors and everyday commands named in GOLDEN-MASTER
  item 5.
- Operator, 2026-12-06: "Please emphasise new features vs fixes at a
  ratio of 3:1, i.e., in the merge queue I want new features landing
  75% of the time". Counted in landings at the lock. A red product
  stage and a tier A fault are still fixed first.
- Earlier rulings stand as recorded in `git show 270371b3:STATUS.md`
  and in the 2026-11-29 STATUS (`git show 442ce4ee:STATUS.md`).
- Under `sh start.sh bochs` the mouse is captured with Ctrl and the
  middle button; the shipped README says so.

- Operator, 2026-12-25: ASSIST and the query, view and screen builders
  ship in this master (GOLDEN-MASTER item 5). The frame is last and is
  not approved. Workers are Opus 5.6 and GPT-6.2 Sol only.
- Operator, 2026-12-22: land continuously; watch
  this machine, which other projects share.

## Notes for this week

- Other projects (Lean proofs, numerics) share this machine: CPU-time
  budgets measured then run to nearly twice their quiet figure.
- A product change that moves a screen also moves the manuals: say which
  screens when changing COMMAND.COM, a utility, a printed layout or an
  InitechBase editor.
- Selfhost and ddc must not share one `make -j`.
- Emulator output paths must be short (QMP socket cap of 108
  characters); clean worktrees go under ~/w/. Watch `df -h /`.
