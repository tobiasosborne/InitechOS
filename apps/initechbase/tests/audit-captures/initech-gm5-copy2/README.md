dBASE III PLUS 1.1 under DOS 3.30, 6 December 2026: COPY takes its clauses before
TO as well as after it (COPY NEXT 2 TO K1, COPY FOR ... TO K2 FIELDS ..., COPY
FIELDS AGENT TO K5, COPY SDF TO K6, COPY NEXT 1 STRUCTURE TO K8); a word that
is no clause is #36. K2, K4 and K5 .DBF.REF are the genuine tables; the memo
copies K1 and K8 are graded through LIST, since genuine leaves uninitialised
bytes in their .DBT headers and in TRAVEL's field names. CAP.PRG run by the
capture wrapper (SET TALK OFF, DO CAP).
