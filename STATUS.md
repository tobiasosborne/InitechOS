# Status

Rewritten 2026-12-06 at the 06:00 checkpoint of the phase 5 night
shift, on Spiral (WSL2, 64 cores, home /home/tobiasosborne; `-j16` is
the normal figure). Setup: `docs/SETUP.md`. Reports and handoffs live
in the private repository cloned at
`/home/tobiasosborne/Projects/InitechOS-reports/`; tonight's are in
`phase5/` (PROGRESS.md, one handoff per line, review-1..12b, five
hands-on audits, frame/), and the next session's start is
`phase5/BRIEFING.md`.

## Head at the checkpoint

1505432a. 128 commits landed overnight from 3d17f16c, every one by its
own agent under the landing lock; 116 tracker rows closed. Top
`make smoke` now runs its independent boots at once: 277 s before,
about 118 s after (d6363688).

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

## The golden master, item by item

| Item | Acceptance | Tonight on the head | Still open |
|---|---|---|---|
| 1 It boots | `make cert` boot legs on both emulators; image hash equal across two clean builds | top `make test` and full `make smoke` green under the lock on 1505432a; boot legs and the reproducible-image hash wait for the strict certificate | nothing at tier A or B |
| 2 InitechDOS | FAT differential vs mtools; kernel host suite; scripted DOS session on the booted image | top `make test` and full `make smoke` green under the lock on 1505432a; kernel and dos host suites, DOS session smokes and both emulators green | nothing at A or B. A program's divide fault no longer halts the OS (8886f731). Critical-error prompts follow DOS 3.30 for reads, writes, TYPE and COPY (24e87dce, 3d679561, d99d4fda, 6e8fb19b, 38e6705a, 2de58022) |
| 3 The frame, alive | frame scene smoke; the operator looks at the live scene and the clip and says yes | live scene reached by ordinary input on QEMU and Bochs; the four plainly-wrong differences fixed (jzwqq, agzye, 6i5ri, 6i60d) | the operator's eye: 12 "operator's eye" rows in reports phase5/frame/DIFFERENCES.md with screenshots; initech-14itf; no smoke drives the full arrangement yet |
| 4 Desktop and small apps | each app's host suite and smoke; dead-command sweep | top `make test` and full `make smoke` green under the lock on 1505432a (FILE COPY now a top smoke leg); dead-command sweep complete (e1bma closed) | B: fwbru (group drag with a folder to the other disk refused), byb7b (cross-disk copy dates), ttywe (Standard File double-click). yoj66 waits on the operator (`bd human`) |
| 5 InitechBase | differential corpus vs real dBASE III+; round trips; Y2K program | top `make test` and full `make smoke` green under the lock on 1505432a; InitechBase host suite, forms replay and smoke green | all seven data-loss rows of 2026-11-29 closed, plus three found by review tonight (8s0ku, fj0fi, and nm2a4's neighbours). B: qdkwh (TALK echo of an assignment). GM5 acceptance roll-up y29t4 and u78k remain |
| 6 Initech 123, InitechWord | .WK1 and .WP5 differentials; suites and smokes; dead-command sweep | top `make test` and full `make smoke` green under the lock on 1505432a; .WK1 save now matches real R2.2 byte for byte on the audit's sessions | nothing at A or B. mt3s9 (typed Q1 hit a range named Q1) found and fixed tonight |
| 7 Turbo Initech | corpus vs Free Pascal; `make selfhost` and `make ddc`; finale run | K2 == K3 and DDC green on fe53391a (261,083 bytes) | utyg7 and j3gr6 wait for TP 5.5 captures; oxzok, 0vbvq (manual text) |
| 8 Delivery | clean install-and-boot run; manuals' screen and transcript check against the release candidate | `make dist` ships the tar with start.sh, the 21 manuals and a straight-faced README; the unpacked tar starts on QEMU and Bochs (dist smoke) | the release-candidate replay of the manuals, initech-ipu5, not started (it needs the screens to stop changing) |

Open counts are not remaining work: most open rows are deferred,
release 2, or check faults.

## Open rows per component (P1-P2), and what was not audited

- InitechDOS (kernel/, dos/): no open A or B. Not hands-on audited tonight (reviews only).
- FLAIR / Finder: B fwbru, byb7b, ttywe; yoj66 (operator); apu6u; 14itf the frame. Small-apps and Finder hands-on audited tonight.
- InitechBase: B qdkwh; roll-ups y29t4, u78k; fidelity tvhoh, ipu5.8.1, 1x6x2.15; gfifm (forms bell). Not hands-on audited tonight (reviews only).
- Initech 123: 0c0t (fidelity). InitechWord: none. Both hands-on audited tonight.
- Turbo Initech: ry6ge (IDE epic); utyg7, j3gr6 need TP 5.5 captures. Hands-on audited tonight.
- Manuals: 0vbvq (A, a Programmer's Guide example cites ADR-0007), oxzok (B), ipu5 (release-candidate replay).
- Delivery: hands-on audited tonight; all its A and B closed.
- Check faults: 88eg2, yzjj7, tuhuw, fo85t, qk2ip, z21sw, 8vw8a, u5jow, fornr, litz8.

## Owners

Nobody holds a directory or a shared place at the checkpoint.

## Landing

As CLAUDE.md "Landing a change", under one machine-wide lock:
`flock ~/w/landing.lock sh -c 'git fetch origin && git rebase
origin/main && make -j16 test && make smoke && git push origin
HEAD:main'`, stacks of one to four commits; join warm; app-only,
turbo/, manuals/ and one-dos-utility stacks run their own smoke before
the lock and leave top smoke out.

## Attic

Tonight 367 files were deleted and the claimed files moved to their
owners (manuals, accessory apps, flair, flair/desktop, Initech 123,
kernel, InitechWord, InitechBase, factory). Four files remain in
attic/: harness/diff/fat_diff/dir_abi.c (future owner InitechDOS; its
check was retired in e41d60ed, so it is likely a delete),
spec/chimera_element_map.json (future owner the frame,
initech-14itf), and attic/README.md and attic/spec/README.md, deleted
with the attic.

## Parked branches (on origin)

None from tonight. Older: `initech-uwpo7-park` (deferred nit),
`textmode-spike-park` (Release 2, never to be merged), the day-3
branches (check with `git cherry origin/main <branch>` before deleting).

## Direction and rulings

- InitechDOS first, then FLAIR and the small apps, then the apps,
  delivery and manuals; the frame last.
- Real DOS 3.30 captures are the oracle for every DOS behaviour.
- Bochs runs its Pentium model (no 486 in this build).
- Earlier rulings stand as recorded in `git show 270371b3:STATUS.md`
  and in the 2026-11-29 STATUS (`git show 442ce4ee:STATUS.md`).
- Under `sh start.sh bochs` the mouse is captured with Ctrl and the
  middle button; the shipped README says so (the Debian Bochs build's
  debugger releases capture on continue).

## Notes for this week

- Review after landing found real faults in nearly every batch tonight:
  four tier A (30fcy, 8s0ku, fj0fi, mt3s9), each fixed and confirmed in
  a second round. Hands-on audits on the booted image found the rest
  (ui9gw, the four delivery A rows).
- Muse turns end while a long lock wait runs; give Muse reviews, not
  landings.
- Emulator output paths must be short (QMP socket cap of 108
  characters); clean worktrees go under ~/w/. Watch `df -h /`.
