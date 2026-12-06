# InitechOS&trade;

### Operating Environment &mdash; Version 3.30

**Initech Systems Corporation**
Part No. 1024-3300-01 &middot; Document Control: 1024-G &middot; Revision G

> *Controlled Document. Printed copies are uncontrolled. Verify revision
> before use. This product is licensed, not sold.*

---

InitechOS&trade; is a single-user, single-tasking 32-bit operating environment
for Intel&reg; 486-class and compatible business workstations. It integrates
the InitechDOS&trade; operating system, the FLAIR&trade; graphical operating
environment, and the InitechBase&trade; data management system into one unified,
fully conformant computing platform suitable for the modern automated office.

The product has been engineered in accordance with Initech Corporate Engineering
Standard ES-1024 and is supplied subject to the Initech Systems Corporation
Software License Agreement (see [Form 1024-L](SOFTWARE-LICENSE-AGREEMENT.md)).

## Product configuration

| Module | Function |
|---|---|
| **InitechDOS&trade;** | Operating system services: FAT-compatible file management, program execution, the standard INT 21h application interface, and the `COMMAND.COM` command processor. |
| **FLAIR&trade;** | Graphical operating environment: window, menu, control, event, and dialog management with the standard desktop presentation. |
| **InitechBase&trade;** | Relational data management system. Reads and writes industry-standard `.DBF` data files and `.NDX` index files. |
| **Turbo Initech&reg;** | Integrated Pascal application development system with resident editor and compiler. |
| Bundled applications | InitechCalc&trade; spreadsheet, File Manager, InitechPaint&trade;, and the FILE COPY utility. |

## System requirements

- Intel 486-class or higher microprocessor (386 support desirable, non-blocking)
- At least 8 MB RAM (7 MB of extended memory above 1 MB; ADR-0009 DEC-03a.6)
- Fixed-disk controller and one fixed disk
- One 5.25-inch or 3.5-inch diskette drive
- VGA-compatible display adapter and monitor
- Serial pointing device (recommended)

CPU and memory requirements follow [`kernel/include/hardware.json`](kernel/include/hardware.json)
(`cpu`, `memory.minimum_ram_mib`, `memory.extended_application`) and
[ADR-0001 DEC-02](docs/adr/ADR-0001-Hardware-Target-386-Origin-486-Floor.md).
The kernel checks the extended-memory minimum at boot.

## Features

- FAT-compatible file system with hierarchical directory organization.
- Full complement of standard operating-system services per the Initech
  Application Binary Interface Specification, Appendix A.
- The `COMMAND.COM` command processor with batch-file and environment support.
- The FLAIR graphical operating environment with overlapping windows, pull-down
  menus, and the standard control set.
- Cooperative application scheduling for responsive multi-application operation.
- InitechBase relational data management with full-screen and command-line
  operation.
- The Turbo Initech integrated development system for in-house application
  development.
- Configurable system startup via `CONFIG.SYS` and `AUTOEXEC.BAT`.
- Installable character-device drivers and the standard resident devices
  (`CON`, `AUX`, `PRN`, `CLOCK$`, `NUL`).

## Starting InitechOS

The distribution is supplied as a boot disk and a data disk ready for use.
Start the workstation with the boot disk as the primary IDE master and,
if it is used, the data disk as the primary IDE slave. InitechDOS starts
from the boot disk, drive C:; the data disk is drive A:. At the `C:\>`
prompt, type `FLAIR` to start the graphical environment. The applications
are in `C:\APPS`.

Keep both working disks together when making a backup. To return the
workstation to its original condition, set the working pair aside and start
with a fresh copy of the distribution.

## Conformance

InitechOS conforms to Initech Corporate Engineering Standard ES-1024 and to
the ratified Architecture Decision Records governing the platform (see
[`docs/adr/`](docs/adr/)). The application interface is frozen at the Appendix A
service set; deterministic, reproducible system builds are a controlled
requirement of the platform.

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

To build the distribution from source:

```sh
sudo apt install build-essential gcc-multilib nasm mtools fdisk dosfstools \
  libpng-dev qemu-system-x86 bochs bochs-x bochsbios vgabios

make dist         # build the distribution in build/dist/
make run          # start the system under QEMU from the source tree
make run-bochs    # start the system under Bochs from the source tree
```

From the source tree, the first start builds the disks and keeps the working
pair in `user-disks/` at the top of the tree, through `make image` and
`make clean`. If an earlier version left your working files in
`build/image/`, move its `boot.img` and `data.img` together into
`user-disks/` before building or starting this version.

The build is freestanding (`gcc -m32 -ffreestanding -nostdlib` + `nasm` + `ld`
on the interim toolchain; `i686-elf` cross-compilation on the target toolchain).
See [`CLAUDE.md`](CLAUDE.md) and [`InitechOS-PRD.md`](InitechOS-PRD.md) for the
engineering standard and the product requirements.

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
InitechOS, InitechDOS, FLAIR, InitechBase, InitechCalc, InitechPaint, and the
Initech logo are trademarks of Initech Systems Corporation. Turbo Initech is a
registered trademark of Initech Systems Corporation. Intel and 80386 are
trademarks of Intel Corporation. All other trademarks are the property of their
respective holders. Technical Support: extension 2504.</sub>
