SET STATUS OFF
SET SAFETY OFF
SET ALTERNATE TO TRACE.TXT
SET ALTERNATE ON
C1 = ".T."
IF &C1
? "M1 ok"
ENDIF
C0 = ".F."
IF &C0
? "M0 wrong"
ELSE
? "M0 else"
ENDIF
N = 3
C3 = "N > 2"
IF &C3
? "M3 ok"
ENDIF
DO WHILE &C3
? "M5",N
N = N - 2
ENDDO
N = 0
CW = "N < 5"
DO WHILE &CW
N = N + 1
? "W",N
IF N = 2
CW = "N < 3"
ENDIF
IF N = 4
CW = ".F."
ENDIF
ENDDO
? "WEND",N
N = 7
DO CASE
CASE &C0
? "CASE wrong"
CASE &C3
? "CASE ok"
OTHERWISE
? "CASE other"
ENDCASE
ON ERROR ? "ERR",ERROR()
N = 3
DO WHILE &C3
? "M6",N
N = 0
ENDDO
ON ERROR
? "CAP-END"
SET ALTERNATE OFF
SET ALTERNATE TO
RETURN
