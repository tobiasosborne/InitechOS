SET STATUS OFF
SET SAFETY OFF
SET ALTERNATE TO TRACE.TXT
SET ALTERNATE ON
D = "ZZ"
X = "R&D"
? X
? "R&D"
IF "R&D" = "RZZ"
? "IF expanded"
ELSE
? "IF literal"
ENDIF
DO CASE
CASE "R&D" = "RZZ"
? "CASE expanded"
OTHERWISE
? "CASE literal"
ENDCASE
N = 0
DO WHILE "R&D" = "RZZ" .AND. N < 2
N = N + 1
? "WHILE expanded", N
ENDDO
? "WEND", N
Y = "R&D"
IF Y = "R&D"
? "IF2 same"
ELSE
? "IF2 differ"
ENDIF
IF "A&Q" = "A&Q"
? "IF3 undefined ok"
ENDIF
SET ALTERNATE OFF
CLOSE ALTERNATE
