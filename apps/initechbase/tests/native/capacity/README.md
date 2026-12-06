# Capacity capture (initech-2cebk, initech-1jt1y, initech-in703)

CAP.PRG appends to the 49-record TRAVEL sample and REPLACEs the new record,
opens C150 (a 150-record CLIENTS copy, 16,158 bytes), PACKs C100, SORTs
CLIENTS to BYNAME, PACKs TRAVEL with three open indexes and appends 600
records to a PARTS copy. The input tables were written by genuine III+.

CAP.REF and BYNAME.REF are the files genuine dBASE III PLUS 1.1 wrote when
`DO CAP` was typed at its dot prompt on MS-DOS 3.30 (QEMU 486, 8 MiB), on
2026-12-06, the rig of the second-shift InitechBase audit. `make smoke`
runs the same program on the installed C: (tests/native/files.sh capacity)
and compares the transcript byte for byte and BYNAME's records through the
independent reader tests/dbf_ref.py.

BYNAME is compared by its LASTNAME order and its set of rows. Genuine III+
put the two tied Keegan rows in the opposite order to CLIENTS; that tie
order is tracked on its own and not graded here.
