# Critical error on a data read, genuine DOS 3.30

Packard Bell MS-DOS 3.30 booted from its own diskette on QEMU 486, 8 MiB,
with an installed InitechOS C: whose file AUDIT.TXT (1,235 bytes, cluster
378, LBA 3116) fails every read with EIO (blkdebug `read_aio`, errno 5).
`TYPE C:\AUDIT.TXT`, then the key shown, then `ECHO SURVIVED`. Captured by
the phase 4 DOS audit (2026-11-29, product 778311a7); printable lines.

abort.txt, ignore.txt and fail.txt are the screens for A, I and F. TYPE
also printed non-text bytes after I; they are omitted.
