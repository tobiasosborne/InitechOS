# Ctrl-C with BREAK OFF, genuine DOS 3.30

Packard Bell MS-DOS 3.30 booted from its own diskette on QEMU, with a copy
of the product's C: as the hard disk. Captured 2026-12-06 in the hands-on
DOS audit (reports phase5/audit-s2-dos.md, run r-r9) by a QEMU key driver
following `steps`: `BREAK`, then `TYPE \TURBO\TURBO.PAS` and Ctrl-C one
second in. BREAK was OFF, the default.

- type.txt: the screen two seconds after the key. TYPE stopped mid-file:
  the output ends with `b^C`, then the prompt. TURBO.PAS ends its lines
  with LF only, hence the staircase.

The same run's FIND step had already ended before its key, so it says
nothing about FIND. `kernel/tests/smoke/break-off.sh` checks that
InitechDOS stops TYPE the same way.
