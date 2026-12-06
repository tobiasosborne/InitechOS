# Divide overflow, genuine DOS 3.30

Packard Bell MS-DOS 3.30 booted from its own diskette on QEMU, with no hard
disk. DIVZ.COM (divz.asm) prints BEFORE and divides 5 by 0 with no INT 0
handler of its own. Captured 2026-12-06 by `capture.sh`, which rebuilds every
input and reproduces these files byte for byte. Printable lines; blank screen
rows inside the capture are kept.

- prompt.txt: DIVZ at the prompt. DOS writes CR LF, `Divide overflow`, CR LF
  (lines 3-4) and returns to the prompt; `echo survived` then runs.
- batch.txt: DIVZ inside a batch. No "Terminate batch job" question; the
  batch goes on with its next line.
- exec.txt: XPROBE.COM (xprobe.asm) runs DIVZ by AH=4Bh and prints AH=4Dh:
  CF clear, AX=0100, so type 1 (as for Ctrl-C) and code 0.

The session copy of the diskette has BACKUP.COM deleted to make room.
`kernel/tests/smoke/divide.sh` checks InitechDOS against prompt.txt lines 2-4
and exec.txt lines 2-6.
