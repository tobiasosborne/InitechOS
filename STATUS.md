# Status

Rewritten 2026-12-06 at about 09:45 CET, at the end of the phase 5
second shift (the operator ended it early: land everything, clean up,
then a strict certificate). On Spiral (WSL2, 64 cores, home
/home/tobiasosborne; `-j16` is the normal figure). Setup:
`docs/SETUP.md`. Reports and handoffs live in the private repository
cloned at `/home/tobiasosborne/Projects/InitechOS-reports/`; this
shift's are in `phase5/` (PROGRESS.md, handoff-s2-*.md, audit-s2-*.md,
review-13..16, proofread-*.md), and the next session's start is
`phase5/BRIEFING.md`.

## Head

e0d16132. 84 product commits landed this shift from 24fe8164, every
one by its own agent under the landing lock; 65 tracker rows closed.
Nothing parked, no shift worktree left.

Strict certificate on d6f5e50a (STATUS over product head e0d16132;
09:37 to 10:19 CET, 2,518 s, on a quiet machine): **red on one stage**.
clean-test (187 s), image-smoke (157 s, every leg on QEMU and Bochs),
repro (identical across two clean builds; launch test green),
selfhost-ddc (K2 == K3 and DDC on both emulators), status, bigkernel
and tracked-files green.
- mutants: no survivor anywhere. Two sweeps stopped because their
  unmutated baseline failed, so their mutants were never judged:
  - dos: four `dos/command` prompt patches (cmd-mutate-for-prompt,
    no-cwd-prompt, prompt-date, prompt-dollar). The baseline session
    (`dos/tests/runtime/session.sh`, "live date prompt") still greps
    for `07-06-1987`; 207fbdce changed `PROMPT $D` to the DOS 3.30
    form. Read from the source, not rerun: a stale expectation.
  - apps/initechbase: the target sweep's `native-forms` baseline was
    red three times ("first difference row=23 col=0 golden=0xB3
    actual=0xC0"), so 21 of 315 patches ran. Not explained: a stale
    forms golden, a capture taken early under the sweep's own load, or
    a product fault. Treated as a product failure until shown
    otherwise; first item of the next session.
Evidence: ~/w/cert-evidence/2026-12-06T083652Z-d6f5e50a/ (the two
failed baselines under baseline-failures/). The three red stages of the
05:14 run on 1505432a (launch test, fo85t, two mutation errors) are all
green in this one.

## The golden master, item by item

| Item | Acceptance | On the head (e0d16132) | Still open |
|---|---|---|---|
| 1 It boots | `make cert` boot legs on both emulators; image hash equal across two clean builds | top `make test` and full `make smoke` green under the lock on every landing; launch test green alone; the strict certificate follows | nothing at A or B |
| 2 InitechDOS | FAT differential vs mtools; kernel host suite; scripted DOS session on the booted image | green under the lock; hands-on audit on C: against real DOS 3.30 this shift: 2 A, 16 B. Fixed: Ctrl-C with BREAK OFF (d697c78c), Abort/Retry/Fail hanging FLAIR (4a3fd117), COPY/REN messages (9abc23bf), prompt spacing, ECHO., $T $D, FOR redirection (207fbdce), CHKDSK/ATTRIB/TREE/XCOPY/FORMAT layouts, divide-overflow exit type, FIND /C | A: rn1zs (cause found and fixed in 9b541dfe, a 31 s busy-drive wait; open until the frame scene saves twice cleanly). B: qypj7 (DIR layout; DOS 3.30's screen is on the row), mek8c, 47xgu, 9xz2j, 1b01b. q0kg7 (FDISK on the system disk) waits on the operator |
| 3 The frame, alive | frame scene smoke; the operator looks at the live scene and the clip and says yes | unchanged this shift | the operator's eye: 12 rows in reports phase5/frame/DIFFERENCES.md; initech-14itf |
| 4 Desktop and small apps | each app's host suite and smoke; dead-command sweep | green under the lock. Fixed: group drag with a folder to the other disk (b50e5a11), Standard File lists new files (63d2a450), Finder window shows a newly saved file (5c73fdf2), InitechText saves CR LF (8c02b2ce). ttywe and byb7b not reproducible on main; now covered by checks | B: 2c6mm (Shift stuck after InitechBase QUIT; kernel or FLAIR). yoj66 waits on the operator |
| 5 InitechBase | differential corpus vs real dBASE III+; round trips; Y2K program | green under the lock; hands-on audit against GM5 this shift: 4 A, 9 B. All 4 A fixed and confirmed in a second round (memory for APPEND/PACK/SORT and 16 KB tables, e962fe66; & macros in IF/DO WHILE, 51d1b79c). Omission list frozen by a test (73a68dbc); disk DO workflow checked against genuine (61e493ae); TALK echo, WAIT, RELEASE ALL, DO WITH by reference, DISPLAY paging, numeric compare and INT, memo printing fixed | B: lx2zs (TRIM/LEFT/LEN accept a memo; genuine gives #34; a manual example relies on it), tvhoh, gfifm. P3 5bpat, zzobo |
| 6 Initech 123, InitechWord | .WK1 and .WP5 differentials; suites and smokes; dead-command sweep | green under the lock; InitechWord retrieves plain DOS text (c86419b9) | 0c0t (fidelity); P3 710dc (accented and control bytes in retrieved text) |
| 7 Turbo Initech | corpus vs Free Pascal; `make selfhost` and `make ddc`; finale run | K2 == K3 on QEMU and Bochs after the .PAS default (19f40610, 2ef9c37c) | utyg7, j3gr6 wait for TP 5.5 captures; f2ec0 (a program may redeclare GetDir) |
| 8 Delivery | clean install-and-boot run; manuals' screen and transcript check against the release candidate | all 20 books replayed on the image this shift (initech-ipu5; one comment per book), proofread against the source, corrected; the replay is mechanical in `make -C manuals smoke` (85 console screens, FLAIR figures, 215 Turbo examples, 292 InitechBase transcripts, about 9 minutes). "Apple menu" is now the Blocks menu, under the Initech Building Blocks; `make -C manuals test` refuses the word | **manuals smoke red on the head**: the DOS console screens predate the prompt spacing (207fbdce) and the utility layouts; initech-gqg4r lists every screen. ipg18 (shipped files dated 1-01-80; held so the transcripts did not move), p4siz |

Open counts are not remaining work: most open rows are deferred,
release 2, or check faults.

## Owners

Nobody holds a directory or a shared place.

## Landing

As CLAUDE.md "Landing a change", under one machine-wide lock:
`flock ~/w/landing.lock sh -c 'git fetch origin && git rebase
origin/main && make -j16 test && make smoke && git push origin
HEAD:main'`, stacks of one to four commits; join warm; app-only,
turbo/, manuals/ and one-dos-utility stacks run their own smoke before
the lock and leave top smoke out. `make test` now also builds every
mutation patch whose target changed (f1a708bb).

## Attic

Gone (b7227b8e). chimera_element_map.json moved to goldens/frame/; two
FLAIR headers still cite its old path.

## Parked branches (on origin)

None from this shift. Older: `initech-uwpo7-park` (deferred nit),
`textmode-spike-park` (Release 2, never to be merged), the day-3
branches (check with `git cherry origin/main <branch>` before deleting).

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

## Notes for this week

- Hands-on audits on the booted image found the most this shift (8 A and
  about 30 B across InitechBase, InitechDOS and a working day); reviews after
  landing found one B, which turned out to be genuine III+ behaviour.
- A product change that moves a screen also moves the manuals: run
  `make -C manuals smoke` (or say which screens move) when changing
  COMMAND.COM, a utility or a printed layout.
- Emulator output paths must be short (QMP socket cap of 108
  characters); clean worktrees go under ~/w/. Watch `df -h /`.
