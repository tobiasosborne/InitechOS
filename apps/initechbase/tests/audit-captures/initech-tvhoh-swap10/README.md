dBASE III PLUS 1.1 under DOS 3.30, 6 December 2026 (initech-tvhoh, probe h10):
SET HISTORY ON while already ON. TO 0 saves the size (initially 20) unless it
is already 0; ON while ON swaps the size with the saved one; the slots stay
where they are, a shrink is as for TO, and a grow puts the write slot as many
slots after the oldest line as were written since the write slot last
restarted. A swap to a saved 0 keeps the slots. CAP.PRG run by the capture
wrapper (SET TALK OFF, DO CAP); LIST HISTORY after each step.
