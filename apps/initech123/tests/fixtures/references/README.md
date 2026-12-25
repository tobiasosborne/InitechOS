# ABS and the long entry line

Real Lotus 1-2-3 R2.2 under DOS 3.30 on a QEMU 486 with 8 MiB.
Prepare the runtime with `goldens/dataloss/runtime.sh`. Compile
`goldens/dataloss/drive.c` and give each steps file its own copy of the
runtime disk and a fresh output directory. The captures retain the first
two VGA rows with right padding dropped. `F4KEYS.WK1` is the save from
`edit-point.steps`, extracted with mtools from its stopped runtime.

F4 cycles A1, $A$1, A$1, $A1 and back. In EDIT it operates on the
reference at the cursor or the preceding reference, including both
endpoints of a range. Endpoints that started with different forms cycle
independently. The insertion probes show how the cursor tracks the change
in length. In POINT the form persists as the pointer moves and applies
to both ends of a range. Enter accepts the reference and stores the
formula at its original cell. The first Esc cancels the pointed
reference and returns to the preceding formula text.

Long entries use the second line of the control panel as a viewport.
Typing or End brings the insertion point into view. Left and Shift-Tab
keep the current viewport while the cursor is still inside it. Home
returns to the beginning. The native window varies in width and reserves
space for its visible caret. Editing keys and the earlier short-label
reference are under `../edit`.
