Genuine dBASE III PLUS 1.1 on DOS 3.30, 6 December 2026 (base-caps/initech-lnjlg):
CAP.PRG run by the capture wrapper (SET TALK OFF, DO CAP). An & macro inside a
quoted literal is expanded too: with D = "ZZ", "R&D" reads as "RZZ" in an
assignment, in ?, and in IF, CASE and DO WHILE guards. "A&Q" with no memvar Q
stays as written. The guard expansion of 51d1b79c is therefore correct.
