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

Strict certificate on 1505432a (05:14 to 06:02 CET, 2,910 s, run while
the second shift's fleet loaded the machine): **red on three stages**.
clean-test, selfhost-ddc (K2 == K3 and DDC on both emulators), status,
bigkernel and tracked-files green.
- repro: `factory/image/tests/launch.sh` reports "run-bochs did not set
  the period RTC". Not yet explained: either `make run-bochs` no longer
  starts at 1992-03-01 09:00 since 2ef784cb, or the test's expectation
  is stale. Treated as a product failure until shown otherwise; with
  the factory line first.
- image-smoke: one leg, `FAIL bochs forms screen field-active` in the
  InitechBase smoke on Bochs (initech-fo85t, seen before only under
  load; green alone). The other legs passed.
- mutants: no survivor anywhere; two errors, both in the checks:
  dos/more/mutants/runtime/more-cue-in-pipe.patch (missing receipt) and
  factory/mutants/desktop-wait/stall.patch (wrong failure reason).
Evidence: ~/w/cert-evidence/2026-12-06T041342Z-1505432a/. (A first run
started 05:09 was terminated at 05:12 when the orchestrator's turn
ended and proves nothing; a certificate must be started from a session
that outlives it.)

Since then: the launch test's expectation was stale (the launcher was
right; 7b919b0f, with e3ab517d for initech-06r20) and it is green alone
on e0d16132; fo85t ff81a4f1; more-cue-in-pipe 247e30af; desktop-wait
stall 554137ce. A new strict run on the head follows.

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
