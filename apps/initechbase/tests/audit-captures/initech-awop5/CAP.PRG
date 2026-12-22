SET STATUS OFF
SET SAFETY OFF
SET ALTERNATE TO TRACE.TXT
SET ALTERNATE ON
ON ERROR ? "ERR",ERROR(),MESSAGE()
STORE 1 TO A,B,C
DO S1
? "main",A,B,C,TYPE("D"),TYPE("E")
DISPLAY MEMORY
? "> level 2 callee assigns a name the caller declared"
DO S3
? "main",A,B,C,TYPE("D"),TYPE("E")
? "> release"
DO S5
? "main",A,B,C
DO S6
? "main",A,B,C
PRIVATE A
? A
A=5
? A
PRIVATE ALL
? A,B,C
DISPLAY MEMORY
? "END"
CLOSE ALTERNATE
RETURN
