# Critical error on a data read, genuine DOS 3.30

Packard Bell MS-DOS 3.30 booted from its own diskette on QEMU 486, 8 MiB,
with an installed InitechOS C: whose file AUDIT.TXT (1,235 bytes, cluster
378, LBA 3116) fails every read with EIO (blkdebug `read_aio`, errno 5).
`TYPE C:\AUDIT.TXT`, then the key shown, then `ECHO SURVIVED`. Captured by
the phase 4 DOS audit (2026-11-29, product 778311a7); printable lines.

abort.txt, ignore.txt and fail.txt are the screens for A, I and F. TYPE
also printed non-text bytes after I; they are omitted.

## Second set, capture.sh

The same DOS 3.30 diskette with a 10 MB FAT12 C: built by mtools; the
first sector of AUDIT.TXT (cluster 2, LBA 112) fails every read. Captured
2026-12-06 by `capture.sh`, which rebuilds every input and reproduces these
files byte for byte. Printable lines; blank screen rows are dropped.

- fail-fail-abort.txt: TYPE, then F, F, A. Each F reads again and asks
  again; TYPE first writes five stale buffer bytes (`PSQRW`, the read's
  AX=5 taken as a count). A returns to the prompt.
- probe.txt: PROBE.COM (probe.asm) reads the file and answers F. The read
  returns CF=1, AX=0005; AH=59h then returns AX=0053, BH=0Dh class,
  BL=04h action, CH=01h locus.
- batch-abort.txt: TYPE inside a batch, A. No "Terminate batch job"
  question; the batch goes on with its next line.
- copy-ignore.txt: COPY to C:, I. One question; 1 File(s) copied.
- copy-fail.txt: COPY to C:, F. One question; 0 File(s) copied, and no
  OUT.TXT is left on C:.
- write-fail.txt: a second C: that adds a 600-byte GOOD.TXT, where LBA 112
  fails every write instead. COPY GOOD.TXT over AUDIT.TXT, F. "General
  Failure error writing drive C", the full question with Ignore, then
  0 File(s) copied; DIR shows AUDIT.TXT deleted.
- write-ignore.txt: the same COPY, I. 1 File(s) copied; AUDIT.TXT is 600
  bytes.
- concat-fail.txt: the second C: with reads failing again. COPY
  GOOD.TXT+AUDIT.TXT OUT.TXT, F on AUDIT.TXT. 1 File(s) copied; OUT.TXT is
  601 bytes, GOOD.TXT and a Ctrl-Z (read back with mtools).
