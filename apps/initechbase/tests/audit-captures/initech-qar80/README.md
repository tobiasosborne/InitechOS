Genuine dBASE III PLUS 1.1 on DOS 3.30, 6 December 2026 (base-caps/initech-qar80):
CAP.PRG run by the capture wrapper (SET TALK OFF, DO CAP). RELEASE ALL in a
program releases the private variables of that routine only: PUBLIC PV and
PW survive, and INNER's RELEASE ALL leaves its caller's X. RELEASE ALL
LIKE P* likewise leaves the PUBLICs PV and PW and the unmatched X.
