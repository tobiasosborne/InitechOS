dBASE III PLUS 1.1 under DOS 3.30, 22 December 2026, SET TALK ON: SEEK and FIND
without a match print "No find."; LOCATE and CONTINUE print "Record = n" or
"End of LOCATE scope". A failed LOCATE stays on the last record of its scope
(NEXT n) or where its WHILE failed, and is at end of file only when it ran off
the table; WHILE without a scope is REST; CONTINUE stays inside NEXT n and
needs a FOR (#42). FIND reads a number on a numeric key and takes off quotes;
SEEK of another type is #9. CAP.PRG run by the capture wrapper.
