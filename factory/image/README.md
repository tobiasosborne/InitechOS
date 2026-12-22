# Product disk set

- `build/image/boot.img` is the installed INITECH C: disk on the IDE primary
  master. Its 20 cylinders have 16 heads and 63 sectors per track. An active
  FAT12 partition begins at LBA 63 and spans 16,384 sectors with eight sectors
  per cluster. The first two root entries are IO.SYS and INITDOS.SYS, with
  hidden, system and read-only attributes. The rest of the volume follows
  `system/working-volume.list`. At the C: prompt, type FLAIR.
- `build/image/data.img` is the optional DATA A: disk on the IDE primary slave.
  It is an unpartitioned 1.44 MB FAT12 volume built from
  `system/data-volume.list`.
- Every file, folder and volume label is stamped 2-17-92 12:00p, the release
  stamp (`stamp.sh` gives the reasons). Volume serials are fixed, and copy-tree.sh
  inserts directories and files in lexical order. The order test compares
  literal FAT entries and complete disk bytes for opposite insertion orders.

The image build independently checks the partition table and BPB, both
filesystems, at least 2 MiB free on C:, the installed manifest and DATA's
manifest, attributes and recorded window at (46,115). The independent layout
reader verifies the hidden boot files' order, attributes and payloads. See
MS-DOS 3.3 User's Guide p. 119 for the boot-file order.

After `make image`, `make -C factory smoke-first-start` rejects an installed
payload corruption and exercises a cold start with and without DATA in QEMU
and Bochs. It types FLAIR, saves in Note Pad, returns to DOS and reopens the
saved page after another cold boot. The DATA run writes and reads an explicitly
addressed A: sentinel.
It then unpacks `make dist`'s tar outside the tree and starts it with the
shipped `start.sh` under QEMU, Bochs and QEMU again. A C: AUTOEXEC.BAT line
added between starts makes every cold boot append to C:\STARTS.TXT and
A:\STARTS.TXT; both must hold one line per later boot and the distribution
disks must be unchanged.
Last, `image/tests/speaker.sh` boots a C: whose AUTOEXEC.BAT echoes a BEL
under both emulators: `qemu_harness --speaker-wav` and `bochs_harness
--speaker-log` record the PC speaker, `build/factory/speaker-events` reads
them, and one 896 Hz bell (AT BIOS divisor 0533h) must sound, and none
without the BEL.
`image/tests/settle.sh` grades `INITECH_TEXT_SCREEN_SETTLE_MS=N`: a QEMU
`D` or Bochs `T` text dump is taken again every 100 ms until two pages are
byte-identical (Bochs also waits for the console's keyboard ring to empty),
and fails after N ms. It suits a program that redraws a little and waits
for keys; long output can pause for more than 100 ms and look settled.

A driver running from the source root can source `factory/image/test-media.sh`
and call `media_prepare with-data "$run"` or `media_prepare alone "$run"`.
Prepare fixtures via `media_work`, then call `media_run "$emulator" "$driver"`
with ordinary harness options. After completion, `media_readback "$emulator"
"$report"` gives the raw C: filesystem in `media_volume` and its whole master
in `media_written`. `media_data` holds the optional slave copy.

## Working disks

`make run` and `make run-bochs` share `user-disks/boot.img` and
`user-disks/data.img`. The first start copies the product pair after a fresh
`make image`. The launchers share a checkout lock and refuse an incomplete
pair. Bochs attaches the working boot disk in place. Both emulators start their
guest clock on 1 March 1992 at 09:00 UTC, as in the native smoke fixtures.

`make repro` checks both launch targets in an isolated source copy.
Stub emulators record the attached disks. The oracle writes both drives
with mtools and reads the saved markers across restarts, an image rebuild
and a clean. The transcript is in `build/repro/launch.log`.
