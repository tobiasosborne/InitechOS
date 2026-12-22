Genuine TPC 5.5 runs from the 29 November Turbo review, MS-DOS 3.30 on
QEMU. AFTER.PAS ends "end." on line 3, then a blank line and a comment
line; AFTER.LOG is TPC's transcript ("3 lines").
TAIL1.PAS to TAIL3.PAS are three more, of 22 December 2026 on the same media:
text that is not Pascal after "end.", "end.garbage" before an unclosed
comment, and "end..". TPC reads nothing after the closing period, so the
first two compile and run ("4 lines"); ".." is another token and gives
Error 94 on line 4.
