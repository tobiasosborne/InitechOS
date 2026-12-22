# Genuine DOS 3.30 FDISK screens

MS-DOS 3.30 disk 1 (MD5 5c2c58602d688c636ea1c9801e6106f4) on a QEMU 486
with 8 MiB, from the utility audit of November 2026. The files are the
80x25 text screen with outer blank rows and right padding trimmed.

| File | Keys | Fixed disk |
|---|---|---|
| CREATE.TXT | 1 | 10 MiB, blank |
| ACTIVE.TXT | 2 | the same |
| DELETE.TXT | 3 | the same |
| DISPLAY.TXT | 4 | the same |
| CREATEXT.TXT | 1, 2 | one active primary DOS partition, cylinders 0 to 45 |
| DELEXT.TXT | 3, 2 | the same |

The main menu is `../compat33-restart/MENU.TXT`. `../session.c` compares
the product's lines with these in order; blank rows are not compared,
because the product scrolls where DOS clears the screen. The choices of
the Delete DOS Partition menu have no capture here and follow the MS-DOS
3.3 User's Guide, pp. 292-294.
