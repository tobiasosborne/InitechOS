# DOS text Retrieve

Real WordPerfect 5.1 (03-09-92) on DOS 3.30 / QEMU 486, 8 MiB.
Prepare the runtime with `goldens/dataloss/runtime.sh`. Use a fresh copy
of its hard disk and WP boot disk per steps file. On a blank floppy copy
the fixture .TXT file, then pass the floppy to the `goldens/dataloss/drive.c`
driver as B:. Extract the resulting .WP5 with mtools. No InitechWord code
takes part in the capture.

HIGH.TXT assigns one CR/LF line to each byte 80h through FFh. WordPerfect
converts 80h through FEh to C0 extended characters and drops FFh. CTRL.TXT
checks embedded control bytes, DEL, NUL and DOS EOF. It preserves 01h, 02h,
07h, 08h, 0Eh and 1Bh, replaces 0Bh with a space, encodes DEL as C0 0C 05
C0, drops NUL, and stops at 1Ah. CODES.TXT records the imported tab
(C1/00) and the form feed, which expands to a hard page with D4/00.
The independent byte comparison of a save from InitechWord reads each
body's offset from its own file header.
