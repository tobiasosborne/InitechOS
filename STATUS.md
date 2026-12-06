# Status

Rewritten 2026-11-29 at the stop of phase 4 day 4 (brought forward by
the operator to the afternoon), on Spiral (WSL2, 64 cores, home
/home/tobiasosborne; `-j16` is the normal figure). Setup:
`docs/SETUP.md`. Reports and handoffs live in the private repository
cloned at `/home/tobiasosborne/Projects/InitechOS-reports/`; today's
logs are `phase4/PROGRESS-system.md` and `phase4/status-apps.md`, and
the next session's start is `phase4/BRIEFING.md`.

## Head at the stop

e7ef8a8e. 117 commits landed today from 1fbe523e, every one by its own
agent under the landing lock.

**The installed C: + DATA A: pair is the product image since eee089a8**
(c-activation plan step 20): `make image` mints boot.img = installed C:
and data.img = DATA A:, two clean builds give the same bytes, and both
emulators run C alone and C+A through FLAIR, an app save, exit to DOS,
restart and readback. **The A: system fallback expired in 84b84960**
(step 21): a C: without COMMAND.COM halts with "Bad or missing Command
Interpreter" and startup files on A: never run. Step 22 (prove the
ready-made start from outside the checkout) remains; initech-tlhqy.

Closing certificate: strict, on e7ef8a8e, 2,678 s: **red on two
stages, both faults in the checks, no product failure observed**.
image-smoke, repro, selfhost-ddc, status, bigkernel and tracked-files
green. clean-test ran all 21 suites green, then failed "host execution
did not cover the complete registry" (initech-gsqgw; likely the new
manuals/ component). mutants: no survivor anywhere, but dos had 6
errors (the TPS session baselines, initech-p5c42) and turbo/seed 16
errors (initech-zbygh). Evidence:
~/w/cert-evidence/2026-11-29T152310Z-e7ef8a8e/. (A strict run started
14:26 on 84b84960 was terminated after five minutes by an outside
signal and proves nothing.)

## InitechDOS release candidate

a8524f8e remains the last certified candidate (GOLDEN-MASTER items 1
and 2). Today's DOS work: bare batch transfers no longer nest
(c489ad0a, d83x2) and work through pipes, redirection and FOR
(5bd647c9); wildcard COPY finishes and lists each file (9bfb958b,
9b24e0b3); batch echo and CRLF in redirected DIR (31731287); the
critical-error prompt offers Ignore and Abort returns to the prompt
(a8a858e4); audible BEL (e55e2199); loy1q (aa7c5058); 19-line text
rows on 640x480 (51ab2942). No product tier A is open in the DOS
scope. e7ef8a8e becomes the next candidate once gsqgw, p5c42 and
zbygh are fixed and a strict certificate is green.

## Open work, tier A first

System (DOS, kernel, desktop, factory):
- A: initech-9vq4r Finder group move can lose or duplicate a file after
  a late disk error. Kernel half landed b06adca4; Finder half parked
  `initech-9vq4r-park` 62405de3 (resume in phase4/desktop-day4c.md).
- A (check, turns the certificate's mutation stage red if hit):
  initech-p5c42 TPS session mutations miss AUTOEXEC after the C: cutover.
- B: initech-6qwaz (Ignore asked per TYPE chunk), initech-9mora
  (retire the INT 39h console entry now InitechBase uses FBh),
  initech-wgc95 (QEMU launcher exposes the host year; parked
  `initech-wgc95-park` 2a7c45f6 with gtl3o), initech-gtl3o
  (interactive build prompts on its own readback files),
  initech-5beoa (forms native replay stage 2; BEL hook ready).
- Open check faults, fix beside the work: d9hax, 37qja, vbcz5,
  uclub, p98u3.
- The frame (GOLDEN-MASTER item 3): initech-14itf, operator acceptance.

Apps (from status-apps.md):
- InitechBase A, data: 2ohke, 2ve0x, eeotl, ht5l2, jjpvg, nm2a4, xtope
  (review-base-ab-day4.md). First thing next session.
- InitechBase B: s23sl, prhaw, gozkm, hc3ox, pvl38, 5ezd4, eczzk,
  6gh4l, 8hs9z, wsv2i, kfe45, m8g1z, kyzz0; older 1x6x2.14, tvhoh,
  f77be, a6hr9.
- Turbo Initech B: 30vik, ddp8b, k316p, p7gma, vo773, xu41a. Owed:
  rerun `make -C turbo selfhost && make -C turbo ddc` on the activated
  image after 8a8cb8d3 (turbo-r2-day4.md).
- Initech 123, InitechWord: no open A or B. e1bma (dead commands):
  desktop and small apps verified clean; the rest is theirs.
- Manuals: release-candidate replay (ipu5); document 02f4cc8a's
  CALL/LOAD/IMPORT/EXPORT refusals (1x6x2.10); InitechWord Reference
  refresh (i82gs, rek0a).

## Tiers (operator, 2026-11-28)

A: data loss, hang, crash, a missing GOLDEN-MASTER feature, something
accepted silently, a bundled program depends on it; for the desktop
also anything that breaks the frame. B: an ordinary user sees wrong
output on an ordinary path. C: a nit, label `nit`, deferred. Reviews:
at most three rounds on any piece. A child that changes a function a
mutation patch touches runs that component's `make mutants` once
before landing.

## Owners

Nobody holds a directory or a shared place at the stop.

## Landing

As CLAUDE.md "Landing a change", under one machine-wide lock:
`flock ~/w/landing.lock sh -c 'git fetch origin && git rebase
origin/main && make -j16 test && make smoke && git push origin
HEAD:main'`, stacks of one to four commits. From 2026-11-29: join the
queue warm (rebased and `make -j16 test` already run in the worktree
that lands); stacks that touch only one app, `turbo/`, `manuals/` or
one dos utility run their component's smoke before queueing and leave
`make smoke` out under the lock; kernel, boot, flair, sdk, system,
dos/command, factory, mk and the top Makefile keep full smoke. The
lock was the day's limit (about eight minutes a landing, up to nine
waiting): check waiters before queueing.

## Parked branches (on origin)

- `initech-9vq4r-park` 62405de3: Finder half of 9vq4r; needs its
  Finder integration checks (phase4/desktop-day4c.md).
- `initech-wgc95-park` 2a7c45f6: launcher period clock and the
  readback-prompt fix (phase4/step20.md).
- `initech-uwpo7-park` 36e0e761: harness reporting only; uwpo7 was
  deferred as a nit (31-key queue already exceeds DOS 3.30's 15).
- `textmode-spike-park` 24b5e856: real VGA text mode spike, answered
  yes; the operator put text mode on the Release 2 list (59a28a18).
  Never to be merged for this master.
- Older day-3 branches (`*-day3-park`, `initech-iy2bi-park`,
  `initech-sosa-park` and others): check with `git cherry origin/main
  <branch>` before deleting.

## Direction and rulings

- InitechDOS first, then FLAIR and the small apps, then the apps,
  delivery and manuals; the frame last.
- Real DOS 3.30 captures are the oracle for every DOS behaviour.
- Bochs runs its Pentium model (no 486 in this build); GOLDEN-MASTER
  item 1 says so.
- Earlier rulings stand as recorded in git show 270371b3:STATUS.md:
  FAT12 read-write, FAT16 read-only; the interface crossings and two
  temporary exceptions; agents land their own work, review after
  landing; delivery is a ready-made disk image; the frame readings;
  the FAT12/FCB legacy is the joke and is never modernised.
- 2026-11-29: the 640x480 console draws 19-line text rows (operator's
  remedy for vjg2r); real VGA text mode is Release 2.

## Notes for this week

- OpenAI's content filter stops Codex children on kernel disk-write
  and startup work and on review prompts about buffer overruns; give
  those to Claude Opus.
- Emulator harness output paths must be short (QMP socket path cap of
  108 characters); clean worktrees go under ~/w/. Watch `df -h /`:
  worktrees reached 90% of the disk at 14:30; remove finished ones.
- BEL's 0.48 s duration (e55e2199) is not yet checked against the BIOS
  listing.
- The kernel's attic claims are in (census rows 16, 33, 47, 57, 78 and
  106). Left behind for whoever deletes the attic:
  `attic/harness/diff/fat_diff/dir_abi.c` (census row 32) is now a
  delete, because the check that ran it was retired with initech-u9sj8.
  `attic/harness/console_text.c` (row 9) stays with the factory owner;
  no dos check runs it any more.
