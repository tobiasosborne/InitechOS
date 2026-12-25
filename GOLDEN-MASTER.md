# The golden master

This is the closed list of what ships in the first master. If it is not
here it is not being built. Only the operator moves an item between this
list and the Release 2 list below. Ratified by the operator 2026-11-13.

The master is one reproducible disk image set plus its manuals. Each
item below is done when its acceptance check is green on the release
candidate. Item 3 also needs the operator's eye, and says so.

Where an item says "that exist today" or "present depth", it means the
feature inventory frozen in that component's `README.md` when it was
imported from `legacy-final`. The inventory is the scope; reading the
legacy tree to find more is not.

## 1. It boots

- Boots from the image to the InitechDOS prompt, then to the desktop, on
  QEMU and on Bochs, each with 8 MiB. QEMU runs its 486. This Bochs build
  has no 486 model, so it runs its nearest, a Pentium (decided 2026-11-28
  under the operator's delegation, following the 2026-11-15 ruling; the
  product is still compiled for the 386 instruction set).
- The same source builds the same image bytes twice in a row.
- *Accept:* `make cert` boot legs green on both emulators; image hash
  equal across two clean builds.

## 2. InitechDOS

- FAT12 read-write and FAT16 read-only (operator, 2026-11-14): a FAT16
  volume mounts, lists and reads, and every write to it is refused
  before the first sector changes.
- The INT 21h services the bundled software uses, the program loader,
  `COMMAND.COM` with batch files, `CONFIG.SYS` and `AUTOEXEC.BAT`, and
  the external utilities already written (CHKDSK,
  FORMAT, SYS, FDISK, EDLIN, XCOPY, TREE, ATTRIB, LABEL, FIND, SORT,
  MORE, DISKCOPY, DISKCOMP).
- Nothing accepted silently: a directive or switch either works or is
  refused with a period error message.
- *Accept:* the FAT differential against mtools; the kernel host suite;
  a scripted DOS session on the booted image.

## 3. The frame, alive

- The "Saving tables to disk..." frame as a live arrangement: the
  InitechCalc ledger and pie chart, the Finder's Drive A window, the
  FILE COPY dialog with the hourglass. One menu bar, not the frame's
  two (operator, 2026-11-13); InitechPaint's menus are the Photoshop
  ones and show when it is in front.
- The ledger shows real recovered or agreed content. No `TODO_FRAME`.
- Windows drag, menus pull down, the copy really copies, and a failed
  or cancelled copy never destroys the destination.
- The canon bugs are present: 116%, the hourglass, `570-`.
- *Accept:* the frame scene smoke; the operator looks at the live scene
  and the clip and says yes.

## 4. The desktop and the small apps

- Finder: volumes, folders, icons, launching, the file operations that
  exist today, Trash, the menu bar.
- Calculator, Note Pad, Scrapbook, Control Panels, InitechText,
  InitechPaint (the menu-bar carrier the frame needs; a blank canvas).
- Every visible command either works or is absent. No dead menu items.
  One stated exception (operator, 2026-11-15): InitechPaint's seven
  Photoshop menu titles, which the frame makes the specification, are
  titles only; they highlight and open nothing.
- No Initech program destroys a user's file on a failure it reports: a
  failed or cancelled save or FILE COPY leaves the previous file intact
  under its own name. One stated exception (operator, 2026-11-15), for
  fidelity: the InitechDOS `COPY` command follows DOS 3.30, which
  removes an incomplete target after a full disk.
- *Accept:* each app's host suite and smoke; a dead-command sweep.

## 5. InitechBase

- `.dbf`, `.dbt` and `.ndx` read and written so that real dBASE III+
  opens them; the dot prompt; programs (`DO`), with the commands,
  functions and `SET` options that exist today plus `@...SAY/GET` and
  `READ`.
- The full-screen editors and the everyday dot-prompt commands beside
  them (operator, 2026-12-06: "i don't want to ship unfinished
  product"): `CREATE` and `MODIFY STRUCTURE`, `APPEND`, `EDIT` and
  `CHANGE`, `BROWSE`, `INSERT`; `DISPLAY`/`LIST STRUCTURE` and `FILES`,
  `DIR`, `COUNT`, `SUM`, `AVERAGE`, `COPY TO` and `COPY STRUCTURE`,
  `JOIN`, `UPDATE`; the program editor `MODIFY COMMAND` and the report
  and label generators (`CREATE`/`MODIFY REPORT` and `LABEL`); then
  `HELP`. Each is captured from real dBASE III+ before it is written.
- `ASSIST` and the query, view and screen builders (operator,
  2026-12-25): `ASSIST`; `CREATE` and `MODIFY QUERY`, `VIEW` and
  `SCREEN`; and what those need to be usable, such as `SET FORMAT`,
  `SET VIEW`, `SET FILTER TO FILE` and `SET FIELDS`. `SET CATALOG` only
  if a builder cannot work without it. Each is captured from real
  dBASE III+ before it is written.
- A frozen omission list: what real dBASE III+ has that InitechBase
  still refuses, each refused with the period error message.
- *Accept:* the differential corpus against real dBASE III+; round-trip
  in both directions; the Y2K accounting program runs with its canon bug.

## 6. Initech 123 and InitechWord

- At their present depth: the worksheet, formulas, recalculation and
  `.WK1` files; the document, editing, Reveal Codes and `.WP5` files.
- Every menu leaf either works or is removed. Saves are safe.
- *Accept:* the `.WK1` and `.WP5` differentials against real files;
  each app's host suite and smoke; a dead-command sweep.

## 7. Turbo Initech (the finale)

- The Pascal compiler runs inside InitechOS and compiles real programs,
  with no host assembler or linker in the loop.
- A minimal blue IDE: edit, save, compile, see the error, run.
- It compiles itself inside the OS and reproduces itself bit for bit:
  `K2 == K3`. A second, independent bootstrap path agrees (DDC): the
  same compiler source built by Free Pascal instead of the seed.
- *Accept:* the corpus differential against Free Pascal; `make selfhost`
  and `make ddc`; the finale run from boot to a self-reproduced compiler.

## 8. Delivery

- A working way to install or start the system that matches what the
  README tells the user to do.
- The manuals for what ships, regenerated once from the final image so
  that every screen and message in them is real.
- *Accept:* a clean install-and-boot run; the manuals' screen and
  transcript check against the release candidate.

---

## Release 2 (not being built now)

- The rest of dBASE III+ parity in InitechBase: what its frozen omission
  list still names.
- Full Lotus 1-2-3 R2.2 and WordPerfect 5.1 parity; the second "face" of
  each.
- A real paint program.
- SideKick.
- 86Box and real hardware.
- The physical edition: diskettes, box, printed manuals.
- DOS 5-era utilities and memory managers.
- The DOS 3.30 utilities left out of item 2 (operator, 2026-11-21): COMP,
  REPLACE, SUBST, ASSIGN, JOIN and APPEND; and MODE, PRINT, GRAPHICS,
  GRAFTABL, KEYB and NLSFUNC once the machine has the ports, printer or
  code pages they drive. Not planned: BACKUP and RESTORE (files are copied
  to disk by hand) and the 16-bit programmer's tools (DEBUG, LINK,
  EXE2BIN). RECOVER belongs with the first group. Also not planned
  (decided 2026-11-28 under the operator's delegation): SHARE and FASTOPEN,
  which serve networks and large disks this machine does not have; SELECT,
  because the system is delivered as a ready-made disk; and a BASIC
  interpreter, because Turbo Initech is the language product.
- Writing to FAT16 volumes.
- The InitechDOS prompt in real VGA text mode (operator, 2026-11-29). In
  this master the prompt is drawn on the 640x480 graphics display, 25
  rows of 19 scanlines. A trial on 2026-11-29 showed the switch to text
  mode and back works on QEMU and Bochs; it is parked on the branch
  `textmode-spike-park`.
- `COMMAND.COM` as a separately loaded program; in this master the
  command processor is resident in `INITDOS.SYS`.
- Routing the Finder's file operations through DOS; in this master the
  resident Finder uses the published FAT interface directly.
- The wider app-platform bar: Print Manager, CopyBits modes, GWorlds,
  several disk apps resident at once.
- Games and further easter eggs.
- A lost-media documentary about the recovery, in the manner of the
  video essays on vanished software: the fire, what survived, the
  reconstruction, footage of the machine running (operator's idea,
  2026-11-13).
