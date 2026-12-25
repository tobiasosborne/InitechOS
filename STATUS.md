# Status

Rewritten 2026-12-25 at about 15:15 CET, at the end of phase 7, the last
work on the master: every feature, the books and the frame scene are in. On Spiral (WSL2, 64 cores, home
/home/tobiasosborne; `-j16` is the normal figure). Setup: `docs/SETUP.md`.
Reports and handoffs live in the private repository cloned at
`/home/tobiasosborne/Projects/InitechOS-reports/`; this phase's are in
`phase7/`, and `phase7/PROGRESS.md` there is the running account.

## Head

Every feature GOLDEN-MASTER names is on `origin/main` since f658b548, the
books since 81b93c7c, the frame scene smoke since 6d5f7a71. What remains:
the closing certificate with the manuals smoke, and the operator's yes to
the frame, which nobody else can give.

Certificate on b4acfada, 2026-12-25 (evidence
`~/w/cert-evidence/2026-12-25T085746Z-b4acfada7/`): clean test, image and
smoke on both emulators, reproducible build, selfhost and ddc, status,
bigkernel and tracked files passed; manuals smoke green in all parts. Red:
`mutants`, in four components, each run again alone. kernel (337) and sdk
(15) were load and are all killed. One Turbo patch had outlived its test
since 693d231a (test mended, 7ddf6a57). In InitechBase one target patch no
longer linked, which had kept the other 295 from being judged; it and one
patch that had slipped to another line are re-anchored, and all are killed.
The closing certificate on the final head is still to come.

## The golden master, item by item

| Item | Acceptance | On the head | Still open |
|---|---|---|---|
| 1 It boots | `make cert` boot legs on both emulators; image hash equal across two clean builds | both green on 9ada0415; top test and smoke green on every landing since that needed them | the closing certificate |
| 2 InitechDOS | FAT differential vs mtools; kernel host suite; scripted DOS session on the booted image | this shift: shipped files dated 2-17-92 12:00p (3cebbb41); FDISK worded as DOS 3.30; MD on a refusing drive asks once; ECHO with a separator and drive changes, redirected (4958a896); F3 after Ctrl-C, ECHO's blank, ^C in a redirected file (1031cf1d); MKDIR aborts only after its undo (d9e8494b) | writing calls are undone before Abort takes effect (db723404, f3c359f8); every InitechDOS leg of `make -C dos smoke` (FAT16, transfer, ATA, XCOPY) green on f658b548, both emulators |
| 3 The frame, alive | frame scene smoke; the operator looks at the live scene and the clip and says yes | `factory/smoke-frame.sh` drives the scene on both emulators (6d5f7a71); Geneva 9's `m` redrawn (O12, 386aa374); the other rulings seen in fresh pictures. Script, clip and pictures: reports `phase7/frame/LOOK.md` | the operator's eye; not accepted; 14itf |
| 4 Desktop and small apps | each app's host suite and smoke; dead-command sweep | FLAIR keeps no events while a DOS program runs (ut5oi, 3c07103f) | nothing (duihg closed, not reproduced) |
| 5 InitechBase | differential corpus vs real dBASE III+; round trips; Y2K program | h1887 (the overwritten year) fixed. New, each against genuine III+ 1.1: HELP with its menus and our own HELP.DBS; BROWSE panning, Set Options and phrases; memos of new records; command recall, F2 to F10; the designers' field menu, editing keys and zoom; every REPORT FORM and LABEL FORM option; the structure editor's menu and checks; COPY to DIF, SYLK, WKS; STRUCTURE EXTENDED and CREATE FROM; SORT's clauses; DIR paging; SET ALTERNATE's typed lines; file-name prompts. EDIT and CHANGE take scopes, FOR and WHILE (aa52c408); PRIVATE ALL and the scope of variables are as genuine (92979a7c). Since 25 December: TOTAL's clauses, SET FORMAT, FILTER TO FILE, FIELDS and VIEW, SET CARRY, SET MENU, INSERT BEFORE BLANK, APPEND FROM DIF, SYLK and WKS, function keys in the designers, status bar colours; the screen (daa024c4), view (61aa1757) and query (f658b548) designers and ASSIST (83ef3a11), each screen against genuine III+. The review's data-loss fixes are in (0b53412a to 10bc9efc); smoke green on 10bc9efc, both emulators | nothing at A or B |
| 6 Initech 123, InitechWord | .WK1 and .WP5 differentials; suites and smokes; dead-command sweep | inline editing and F4 in 123 (c2a2dca8); Retrieve of DOS text (3653c941) | nothing at A or B |
| 7 Turbo Initech | corpus vs Free Pascal; `make selfhost` and `make ddc`; finale run | finale green on QEMU and Bochs, 36 checks; self-host and Free Pascal bootstrap give the same 261199 bytes (721c4c5f). ry6ge, utyg7, j3gr6 closed | nothing at A or B |
| 8 Delivery | clean install-and-boot run; manuals' screen and transcript check against the release candidate | the InitechBase books cover all of phase 7 (81b93c7c): ASSIST, the screen, view and query builders, the new commands; every screen and transcript equal on 10bc9efc | ipu5: the replay on the final head |

Open counts are not remaining work: most open rows are deferred,
release 2, or check faults.

## Owners

No line is open. The orchestrator holds `mk/`, `sdk/`, `factory/` and the
top Makefile until the closing certificate is in.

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
