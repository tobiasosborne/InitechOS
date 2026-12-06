# Status

Rewritten 2026-12-06 at about 14:50 CET, at the end of the phase 5
third shift (the operator ended the day at 14:15). On Spiral (WSL2, 64
cores, home /home/tobiasosborne; `-j16` is the normal figure). Setup:
`docs/SETUP.md`. Reports and handoffs live in the private repository
cloned at `/home/tobiasosborne/Projects/InitechOS-reports/`; this
shift's are in `phase5/` (PROGRESS.md, handoff-s3-*.md, audit-s3-base.md,
s3-briefs/), and the next session's start is `phase5/BRIEFING.md`.

## Head

f5d41706. 53 product commits landed this shift from 40d8ef0a, in about
32 pushes, every one under the landing lock: 16 make a command usable,
10 fix, 1 mixed, 5 lay groundwork (captures, libraries, smoke legs)
(the operator asked for features three pushes in four).

Certificate: the strict certificate on d6f5e50a was red on its mutation
stage only, because two sweeps' unmutated baselines failed. Both are
fixed on main, and both were stale checks: the DOS session's `PROMPT $D`
expectation (9426a0e0; the four `dos/command` prompt mutants killed
twice) and InitechBase's `native-forms` probe, which paused differently
from its golden (5b42accd; genuine III+ minted on the probe itself gives
the certificate's red screen). No certificate has run on today's later
head: that is the first thing of the next session, the advisor's.
Evidence of the d6f5e50a run: ~/w/cert-evidence/2026-12-06T083652Z-d6f5e50a/.

## The golden master, item by item

| Item | Acceptance | On the head (f5d41706) | Still open |
|---|---|---|---|
| 1 It boots | `make cert` boot legs on both emulators; image hash equal across two clean builds | top `make test` and full `make smoke` green under the lock on every landing that needed it | the certificate on this head |
| 2 InitechDOS | FAT differential vs mtools; kernel host suite; scripted DOS session on the booted image | green under the lock. This shift: FDISK on the system disk shows its menu and partition data and refuses only the changing options (2bcb6808, as ruled); DIR lays out the product's C: as DOS 3.30 (eef0f146); DIR of an unreadable folder as DOS 3.30 (2e4e5aec, mek8c's DIR half); rn1zs closed (the frame scene saves twice cleanly on both emulators) | B: 8h8py (MD asks Abort/Retry/Fail three times), a445w (FDISK menu wording), 47xgu, 9xz2j (C). The full `make -C dos smoke` was not run after 2e4e5aec (5 legs green, then the day ended) |
| 3 The frame, alive | frame scene smoke; the operator looks at the live scene and the clip and says yes | the operator's rulings of this morning applied: O5 and O6 (7f400e35; the double rule is drawn under the total, where the still has it), O7 the Windows 3.1 hourglass, 15 by 27, from the real driver (8d385189), O10 MDDATA on Drive A with MICHAEL.CFG inside it (923b4b8a), O12 unchanged (Geneva 9's `m` advance equals the real font's; the gap is the authored ink, noted on 6grv). Screenshots in reports phase5/frame/after-s3-*.png | the operator's eye on the result; 14itf |
| 4 Desktop and small apps | each app's host suite and smoke; dead-command sweep | green under the lock; 2c6mm fixed (bc47c417); 1b01b closed without change | B: ut5oi (mouse motion during a DOS program can fill FLAIR's event ring) |
| 5 InitechBase | differential corpus vs real dBASE III+; round trips; Y2K program | green under the lock. Working on main this shift, each against genuine III+ 1.1 captures: DISPLAY/LIST STRUCTURE, COUNT, SUM, AVERAGE, COPY TO (FIELDS, scope, FOR/WHILE, SDF, DELIMITED), COPY STRUCTURE, JOIN, UPDATE, DIR and DISPLAY/LIST FILES; CREATE and MODIFY STRUCTURE (type conversion, .BAK/.TBK); APPEND, EDIT, CHANGE, INSERT (one record form, pages, memos by Ctrl-Home), BROWSE; MODIFY COMMAND and MODIFY FILE (find, WordStar keys, wrap, ^KB); CREATE/MODIFY LABEL; CREATE/MODIFY REPORT (REPORT FORM reads what they write). Hands-on audit at f89f308e: 3 A, 5 B, of which 2 A and 1 B were fixed by later landings | **A: h1887** (a full date field in the record form does not move on; the next key overwrites the year and it is saved). B: 5esqf, 5z6cd, 204m7, 8pntl, iisps, s08o0, nc320. Remaining scope: HELP (not started); a new record's memo (parked/s3-bedit); BROWSE panning and Set Options, EDIT scopes; the generators' F10 field menu, Ctrl-N/U/T, zoom (9sbvj); DISPLAY FILES paging (ov48r). ASSIST and the query, view and screen builders are decided once the editors are in |
| 6 Initech 123, InitechWord | .WK1 and .WP5 differentials; suites and smokes; dead-command sweep | unchanged this shift | 0c0t (fidelity); P3 710dc |
| 7 Turbo Initech | corpus vs Free Pascal; `make selfhost` and `make ddc`; finale run | unchanged this shift; the finale run (ry6ge) was not reached | utyg7, j3gr6 wait for TP 5.5 captures; f2ec0 |
| 8 Delivery | clean install-and-boot run; manuals' screen and transcript check against the release candidate | gqg4r done (202b5f14, da58e07f: 83 DOS console screens on the DOS 3.30 layouts); FLAIR Drive A figures (785b0bd9) and InitechCalc figures (e6f2a84e) recaptured | `make -C manuals smoke` was not run on the head and is expected red: the C: screens print free space, which moves with every InitechBase landing (iub4r), and NOTES.PRG, chapter 19 and the LEN entry use TRIM on a memo, now error 34 (a750v). The InitechBase books do not yet describe today's commands. ipg18, p4siz |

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

From the third shift (neither lands without top test and smoke):
- `parked/s3-bedit` e63cf82e (one commit on f5d41706): APPEND and
  INSERT, Ctrl-Home writes a new record's memo, with its genuine capture
  forms-append-memo. Needs f5d41706 (on main). Rebased by the
  orchestrator: one conflict, in tests/forms_replay.cases, resolved;
  test and smoke not run.
- `parked/s3-bcmd` 275855bd: MODIFY COMMAND, the word-wrap rule when
  typing inside a long line and ^KB on such a line, with three genuine
  captures. The screen replay test is green; test and smoke were not run.

Older: `initech-uwpo7-park` (deferred nit),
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

- Spiral restarted at 12:04 CET (network outage); every child resumed
  on its own, and `git fsck` was clean. A background job of a child
  dies with its turn: run long jobs in the foreground.
- `make test </dev/null` until initech-qoxeh is fixed (test_interp_set
  hangs on an open stdin pipe).
- A product change that moves a screen also moves the manuals: run
  `make -C manuals smoke` (or say which screens move) when changing
  COMMAND.COM, a utility, a printed layout or the size of an app.
- Emulator output paths must be short (QMP socket cap of 108
  characters); clean worktrees go under ~/w/. Watch `df -h /`.
