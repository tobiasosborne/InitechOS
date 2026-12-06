# Prompt defaults, address-like names, Quit after Erase

Real Lotus 1-2-3 Release 2.2 (`123.EXE` SHA256
`6c870af82bda3bf7962ec28dd89230aff3effb5dab617434a5e1f2231dd86f8b`) under
DOSBox-X 2024.03.01, driven by xdotool from `input.steps` during the hands-on
audit of 2026-12-06 (InitechOS-reports phase5/audit-123.md, rows 1-3). Each
`shot` line in a steps file names the PNG taken at that point; `sleep` lines
are pacing only. The PNGs are unmodified frames.

T1 types 5 in A1, then accepts each numeric prompt's default with Enter:
Worksheet Column Set-Width (`t_wcs`: `Enter column width (1..240): 9`, POINT),
Worksheet Global Column-Width (`t_wgc`: `Enter global column width (1..240): 9`,
POINT), Worksheet Global Format Currency (`t_wgfc`: `Enter number of decimal
places (0..15): 2`, EDIT), Range Format Fixed and Scientific (`t_rff`: the same
decimal prompt, EDIT; each then accepts A1..A1), Data Fill B1..B3 with its
defaults, Worksheet Global Recalculation Iteration (`t_iter`: `Enter iteration
count (1..50): 1`, EDIT), and Range Name Create `Q1` for A1..A1 (`t_rnc`,
`t_q1_range`, then READY in `t_q1`). It saves `T1.WK1` and quits. `T1.WK1.txt`
is the lotus123-decomp `tools/wk1_ref.py` decode: Currency2 global format,
COLW1 column A width 9, CALCCOUNT 1, A1 Sci2, the name Q1 = A1..A1.

T2 types 5 in A1, saves `T2`, erases the worksheet (`t2_erased`) and types
`/qy`. `driver.log` records that DOSBox-X exited on that key: R2.2 ends at
once, with no unsaved-changes question.

T3 (initech-n85cx, same rig, taken 2026-12-06) types 5 in A1, then at
Worksheet Column Set-Width presses Right three times (`t3_wcs_right`: `Enter
column width (1..240): 12`, POINT, column A already drawn 12 wide) and Enter;
moves to B1, Set-Width, Left twice (`t3_wcs_left`: `7`, B drawn 7 wide) and
Enter; then Worksheet Global Column-Width, Right once (`t3_wgc_right`: `Enter
global column width (1..240): 10`, C onward drawn 10 wide, A and B keep 12 and
7) and Enter. It saves `T3.WK1` and quits. `T3.WK1.txt` is its decode: global
width 10, COLW1 A=12, B=7.

R11Q (initech-mt3s9; review 11's probe, same rig) types 7 in A1, 100 in Q1,
names Q1 = A1..A2 with Range Name Create, puts `@SUM(Q1)` then `+Q1` in C1,
goes to Q1 with F5 (`r11_goto`) and erases `Q1` with Range Erase
(`r11_erase_prompt`, `r11_after_erase`). It saves `R11Q.WK1` and quits. The
file shows a typed Q1 is the cell, not the name: A1 keeps 7, Q1 is empty, C1
is `+Q1` with 0 cached, and the name Q1 = A1..A2 ends in trailer byte 01.
