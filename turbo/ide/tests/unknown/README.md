29 November 2026 Turbo audit. Raw VGA and CRTC from Turbo Pascal 5.5
on MS-DOS 3.30, QEMU 486 with 8 MiB, using the pinned MINT06 reference
media. TYPOS.PAS reproduces the captured buffer. Alt-F9 puts Error 3 on
the info line and the cursor on "missing" (row 4, column 10).
VARCALL.PAS and varcall.vga/.crt come from the same reference media
(Turbo review captures, 29 November 2026): a declared integer called as
value(1) gives Error 91, ":=" expected, with the cursor on the opening
parenthesis (row 5, column 7 from zero).
FORVAR.PAS (an undeclared FOR counter) and OLDTYPE.PAS (an undeclared
type name) with forvar and oldtype come from the same captures: Error 3
with the cursor on "missing".
AFTER.PAS (end. on line 3, then a blank and a comment line) compiled in
TP 5.5 with "Lines compiled: 3" in the compile box.
