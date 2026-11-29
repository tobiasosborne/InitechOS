# Status

Rewritten 2026-11-28 at the 20:00 stop of phase 4 day 3, on Spiral
(WSL2, 64 cores, home /home/tobiasosborne; `-j16` is the normal
figure). Setup: `docs/SETUP.md`. Reports and handoffs live in the
private repository cloned at `/home/tobiasosborne/Projects/InitechOS-reports/`;
today's log is `phase4/PROGRESS.md` and the next session's start is
`phase4/BRIEFING.md`.

## InitechDOS release candidate

**a8524f8e** is the InitechDOS release candidate (GOLDEN-MASTER items 1
and 2): no tier A issue was open in the DOS scope, and the strict
certificate on that head is green on every stage (clean-test,
image-smoke, repro, selfhost-ddc, status, mutants with every patch
killed, bigkernel, tracked-files; 2,548 s). Evidence:
~/w/cert-evidence/2026-11-28T161455Z-a8524f8e/.

Known, not in this candidate:
- initech-loy1q (a timestamp write can fail after the file's bytes
  commit): queued by the operator behind the C: switch.
- initech-q9p80 (four interface crossings outside CLAUDE.md's list,
  including InitechBase's private INT 39h): the apps' turn.
- initech-d83x2 (found at 19:20 by the Turbo owner): on installed C:,
  the ninth bare (non-CALL) batch transfer in a chain prints
  "Insufficient memory"; DOS 3.30 abandons the caller. Tier A, first
  for the next session.

## Head at the stop

9578624e. After the candidate: dos tier B (CHKDSK exit status, SORT /R
ties, the primary SHELL environment size 09529d98); the shell-fidelity
cases in the top smoke (015851cf); FLAIR's C: move plan steps 11-13
(eac21cf3 Trash per volume, 8ae4c1a5 cross-volume copy, 07841fc1 and
ef4cda0a the Initech 123 and InitechWord choosers on the session drive,
9346733a the copy alert wording); plan step 17 unit 1 (9578624e, the
installed InitechBase in its smoke).

Closing certificate: strict, on 9578624e, green on every stage
(2,530 s; every mutation patch killed). Evidence:
~/w/cert-evidence/2026-11-28T181125Z-9578624e/.

## Tiers (operator, 2026-11-28)

Every finding is sorted before anyone works it.
- A, must be right: data loss, hang, crash, a missing GOLDEN-MASTER
  feature, something accepted silently, a bundled program depends on
  it, boot or DOS on staged C: broken; for the desktop also anything
  that breaks the frame (item 3).
- B, after A: an ordinary user sees wrong output on an ordinary path.
- C, a nit, not worked for this master: tracker issues carry the label
  `nit` and are deferred, not closed. Sorts: phase4/dos-triage.tsv,
  phase4/flair-triage.tsv in the reports repository.
Reviews: at most three rounds on any piece; aim for one. A child that
changes a function a mutation patch touches runs that component's
`make mutants` once before landing (two certificates were lost to
stale patches on 2026-11-28; initech-bs9mk).

## Owners

Nobody holds a directory or a shared place at the stop. The next
session names owners in this file when it starts.

## Landing

As CLAUDE.md "Landing a change", under one machine-wide lock:
`flock ~/w/landing.lock sh -c 'git fetch origin && git rebase
origin/main && make -j16 test && make smoke && git push origin
HEAD:main'`, stacks of one to four commits. Emulators may run side by
side. Top `make smoke` runs its legs in parallel (about 4 minutes); the
strict certificate runs its stages and mutation sweep in parallel
(about 42 minutes). Tier-0 budgets charge CPU time.

## Parked branches (on origin; handoffs in the reports repo phase4/)

Each holds finished, focused-green work waiting for its locked landing.
- FLAIR tier A (flair-a-day3.md), a stack in this order:
  `initech-cce5d-park` a3ca8acd, `initech-fjfcw-park` 5d7b8510,
  `initech-hwks7-park` 70252666, `initech-j2ts-park` 4e889dda,
  `initech-tbgk-park` 551abca2 (each contains its predecessors). Resume:
  `git worktree add --detach ~/w/flair-r1 origin/initech-hwks7-park`,
  then the landing line; then tbgk rebased with `git rebase --onto
  origin/main origin/initech-hwks7-park`, `make -j16 -C
  apps/initechword smoke-session-drive`, and the landing line.
- Plan step 17 (base17-day3.md): `initech-xufr0-park` 43b7c4a9 native
  probes (target mutation sweep pending); `initech-j26wc-park` af50c1ad
  InitechBase overlays and RUN on installed C: (tier A; needs the
  overlay header and verification).
- Plan step 18 (turbo18-day3.md): `initech-qmfvf-park` c70cbaef (18a
  execution), `initech-v9fpx-park` 04753674 (18b IDE and runtime),
  `initech-iegis-park` 00890a1f (18c proof media; full K2/K3/D2 and
  landing pending). 18a's ninth batch case waits on initech-d83x2.
  These three commits reached main by mistake under the 19:14 STATUS
  commit, without their locked landing, and were reverted at the stop
  (main's tree equals the certified 9578624e plus this file and the
  tracker). To land them, cherry-pick the three hashes onto main in
  that order; the branches themselves now count as merged.
- Older: `initech-iy2bi-park` (tier C), `initech-sosa-park` (tier C),
  and eight `*-day3-park` branches pushed from worktrees whose commits
  were not on main by patch identity (likely pre-rebase copies; check
  with `git cherry origin/main <branch>` before deleting).

## Manuals (2026-11-29)

The electronic manuals and publication build entered main at 1be529bc.
Top `make test` now typesets and checks them in each run's build directory.
The manuals owner takes the remaining publication capture and replay tools
and fixtures under `attic/harness/pubs/` and `attic/pubs/` for the GM8
release-candidate check tracked by initech-ipu5.

## Direction and rulings

- InitechDOS first (items 1 and 2), then FLAIR, then the apps. The C:
  switch landed at eee089a8 after steps 17 and 18. The kernel fallback
  removal (21) landed at 84b84960. Step 22 covers the distribution proof.
- Real DOS 3.30 captures are the oracle for every DOS behaviour;
  COMMAND /C returns 0 as DOS 3.30 does.
- Bochs runs its Pentium model (no 486 in this build); GOLDEN-MASTER
  item 1 says so since d4bcac8f.
- Earlier rulings stand as recorded in git show 270371b3:STATUS.md:
  FAT12 read-write, FAT16 read-only; the interface crossings and two
  temporary exceptions; agents land their own work, review after
  landing; delivery is a ready-made disk image; the frame readings;
  the FAT12/FCB legacy is the joke and is never modernised.

## Notes for this week

- OpenAI's content filter stops Codex children on kernel disk-write
  refusal and startup work, and on review prompts about buffer
  overruns or memory corruption; give those to Claude Opus.
- Emulator harness output paths must be short (QMP socket path cap of
  108 characters); clean worktrees go under ~/w/.
