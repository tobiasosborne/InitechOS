# InitechOS&trade;

### Operating Environment &mdash; Version 3.30

**Initech Systems Corporation**
Part No. 1024-3300-01 &middot; Document Control: 1024-G &middot; Revision H

> *Controlled Document. Printed copies are uncontrolled. Verify revision
> before use. This product is licensed, not sold.*

---

InitechOS&trade; is a single-user, single-tasking 32-bit operating environment
for Intel&reg; 486-class and compatible business workstations. It integrates
the InitechDOS&trade; operating system, the FLAIR&trade; graphical operating
environment and the Initech family of business applications into one unified,
fully conformant computing platform suitable for the modern automated office.

The product has been engineered in accordance with Initech Corporate Engineering
Standard ES-1024 and is supplied subject to the Initech Systems Corporation
Software License Agreement (see [Form 1024-L](SOFTWARE-LICENSE-AGREEMENT.md)).

## Contents of this distribution

| File | Contents |
|---|---|
| `README.md` | This document. |
| `boot.img` | The boot disk, drive C:. InitechDOS, FLAIR, the applications, the samples and Turbo Initech. |
| `data.img` | The data disk, drive A:. The InitechCalc ledger and the desktop arrangement. |
| `start.sh` | Starts the workstation (see Appendix A). |
| `manuals/` | The manuals, one file for each book (see Documentation). |
| `SOFTWARE-LICENSE-AGREEMENT.md` | Form 1024-L, the original license agreement, reproduced for the record. |
| `LICENSE` | The terms under which this reconstruction is distributed (GNU Affero General Public License, version 3). |

## Product configuration

| Module | Location | Function |
|---|---|---|
| **InitechDOS&trade;** | `C:\` | Operating system services: FAT-compatible file management, program execution, the standard INT 21h application interface, and the `COMMAND.COM` command processor with batch files, `CONFIG.SYS` and `AUTOEXEC.BAT`. Utilities: `ATTRIB`, `CHKDSK`, `DISKCOMP`, `DISKCOPY`, `EDLIN`, `FDISK`, `FIND`, `FORMAT`, `LABEL`, `MORE`, `SORT`, `SYS`, `TREE` and `XCOPY`. |
| **FLAIR&trade;** | type `FLAIR` | Graphical operating environment: windows, pull-down menus, the standard control set, the Finder and the FILE COPY utility. |
| **InitechBase&trade;** | `C:\APPS\INITBASE.EXE` | Relational data management system. Reads and writes industry-standard `.DBF` data files and `.NDX` index files. |
| **Initech 123&trade;** | `C:\APPS\123.EXE` | Spreadsheet, with worksheet files in `.WK1` format. |
| **InitechWord&trade;** | `C:\APPS\WORD.EXE` | Word processor. |
| **InitechCalc&trade;** | `C:\APPS\CALC.EXE` | Desktop ledger with its chart. |
| **InitechText&trade;** | `C:\APPS\TEXT.EXE` | Plain-text editor for the desktop. |
| **InitechPaint&trade;** | `C:\APPS\PAINT.EXE` | Graphics workspace. Only its menus and an empty canvas survive. |
| Desk accessories | `C:\APPS` | Calculator (`CALCULAT.EXE`), Note Pad (`NOTEPAD.EXE`), Scrapbook (`SCRAPBK.EXE`) and Control Panels (`CPANELS.EXE`). |
| **Turbo Initech&reg;** | `C:\TURBO\TURBO.COM` | Integrated Pascal application development system with resident editor and compiler. |
| TPS Report Generator | `C:\TPSREP.COM` | Prepares the TPS report and its cover sheet. |

`C:\README.TXT` describes the examples in `C:\SAMPLES` and `C:\TURBO`.

## System requirements

- Intel 486-class or compatible microprocessor
- 8 MB RAM
- VGA display adapter with the VESA BIOS Extensions, and a colour monitor
- IDE (AT Attachment) fixed-disk controller with the boot disk as primary
  master and the data disk as primary slave
- PS/2-style mouse (required for FLAIR)

InitechOS checks the installed memory when it starts.

## Starting InitechOS

The distribution is supplied as a boot disk and a data disk ready for use.
InitechDOS starts from the boot disk, drive C:; the data disk is drive A:.
At the `C:\>` prompt, type `FLAIR` to start the graphical environment. The
applications are in `C:\APPS`. To return to InitechDOS, choose **Exit to
InitechDOS** from the **Special** menu.

Keep both working disks together when making a backup. To return the
workstation to its original condition, set the working pair aside and start
with a fresh copy of the distribution.

## Documentation

The manuals are in `manuals/` as PDF files. Several survive only as
pre-release drafts and are reproduced as found; their pages are marked
*Draft &ndash; Not for Release*.

| File | Title | Part No. |
|---|---|---|
| `manuals/initechdos-users-guide.pdf` | InitechDOS Version 3.30 User's Guide | 1024-3300-11 |
| `manuals/initechdos-reference.pdf` | InitechDOS Version 3.30 Reference | 1024-3300-10 |
| `manuals/tps-report-generator.pdf` | TPS Report Generator Version 2.11 Reference and Operating Procedures | 1024-3300-12 |
| `manuals/flair-getting-started.pdf` | FLAIR Getting Started | 1031-0000-11 |
| `manuals/flair-users-guide.pdf` | FLAIR User's Guide | 1031-0000-10 |
| `manuals/flair-accessories.pdf` | FLAIR Accessories Guide | 1031-0000-12 |
| `manuals/flair-quick-reference.pdf` | FLAIR Quick Reference | 1031-0000-20 |
| `manuals/initechbase-volume-one.pdf` | InitechBase Volume One | 1040-0000-10 |
| `manuals/initechbase-volume-two.pdf` | InitechBase Volume Two | 1040-0000-11 |
| `manuals/initechbase-quick-reference.pdf` | InitechBase Quick Reference Guide | 1040-0000-20 |
| `manuals/initech123-setting-up.pdf` | Initech 123 Setting Up and Tutorial | 1051-0000-11 |
| `manuals/initech123-reference.pdf` | Initech 123 Reference | 1051-0000-10 |
| `manuals/initechword-install.pdf` | InitechWord Installation | 1062-0000-50 |
| `manuals/initechword-workbook.pdf` | InitechWord Workbook | 1062-0000-11 |
| `manuals/initechword-reference.pdf` | InitechWord Reference | 1062-0000-10 |
| `manuals/initechword-template.pdf` | InitechWord Function-Key Template | 1062-0000-20 |
| `manuals/turbo-initech-users-guide.pdf` | Turbo Initech User's Guide | 1077-0000-10 |
| `manuals/turbo-initech-programmers-guide.pdf` | Turbo Initech Programmer's Guide | 1077-0000-11 |
| `manuals/turbo-initech-library-reference.pdf` | Turbo Initech Library Reference | 1077-0000-12 |
| `manuals/turbo-initech-self-compilation-guide.pdf` | Turbo Initech Self-Compilation Guide | 1077-0000-13 |
| `manuals/turbo-initech-quick-reference.pdf` | Turbo Initech Quick Reference | 1077-0000-20 |

## Conformance

InitechOS conforms to Initech Corporate Engineering Standard ES-1024. The
application interface is frozen at the Appendix A service set; deterministic,
reproducible system builds are a controlled requirement of the platform.

---

### Appendix A &mdash; Operation on contemporary host systems

The distribution runs under QEMU or Bochs. Unpack it and start the
workstation from the directory it creates:

```sh
# One-time host preparation (Debian/Ubuntu)
sudo apt install qemu-system-x86 bochs bochs-x bochsbios vgabios mtools

tar -xf InitechOS.tar
cd InitechOS
sh start.sh          # start the system under QEMU
sh start.sh bochs    # start the system under Bochs
```

Under Bochs the mouse stays with the host until you give it to the
workstation: point into the Bochs window, hold CTRL and click the middle
mouse button (or click the mouse symbol on the Bochs toolbar). Do the same
to give it back to the host.

To stop the workstation, return to the `C:\>` prompt and close the
emulator's window.

The first start copies the distribution disks `boot.img` and `data.img` to
the working pair `user-disks/boot.img` and `user-disks/data.img`. Every later
start, under either emulator, uses that pair; the distribution disks are
never written. Files saved on drive C: are in `user-disks/boot.img`, files
saved on drive A: in `user-disks/data.img`.

To start with a fresh pair, stop the workstation and rename `user-disks/` to
an unused name, such as `user-disks-backup/`. The next start prepares a new
pair. Copy your own files out of the old pair with the workstation stopped,
for example:

```sh
mcopy -i user-disks-backup/data.img ::REPORT.TXT .          # from drive A:
mcopy -i user-disks-backup/boot.img@@32256 ::REPORT.TXT .   # from drive C:
```

and copy them into the new pair the same way, in the other direction. Never
change a working disk while the workstation is running.

<!-- source tree -->
### Appendix B &mdash; Building the distribution

The reconstruction's source files build the distribution described above:

```sh
sudo apt install build-essential gcc-multilib nasm mtools fdisk dosfstools \
  libpng-dev qemu-system-x86 bochs bochs-x bochsbios vgabios \
  texlive-luatex latexmk poppler-utils

make dist         # build build/dist/InitechOS.tar, manuals included
make run          # start the system under QEMU from the source files
make run-bochs    # start the system under Bochs from the source files
```

From the source files, the first start builds the disks and keeps the
working pair in `user-disks/` at the top of the tree, through `make image`
and `make clean`. If an earlier version left your working files in
`build/image/`, move its `boot.img` and `data.img` together into
`user-disks/` before building or starting this version.
<!-- end source tree -->

---

### Preservation note

Initech Systems Corporation ceased operations after its premises were
destroyed by fire. Most of its records, and all of its source materials,
were lost. This product is no longer sold or supported.

What is preserved here is reconstructed from what survived: an incomplete
set of distribution diskettes, some of the printed documentation, and a
small number of photographs of the software in use. Where the surviving
material is incomplete, the reconstruction says so rather than guess.

The original license agreement is reproduced for the record as
[Form 1024-L](SOFTWARE-LICENSE-AGREEMENT.md).

---

<sub>&copy; 1992, 1993 Initech Systems Corporation. All Rights Reserved.
InitechOS, InitechDOS, FLAIR, InitechBase, Initech 123, InitechWord,
InitechCalc, InitechText, InitechPaint, and the Initech logo are trademarks of
Initech Systems Corporation. Turbo Initech is a registered trademark of Initech
Systems Corporation. Intel and 80386 are trademarks of Intel Corporation. All
other trademarks are the property of their respective holders. Technical
Support: extension 2504.</sub>
