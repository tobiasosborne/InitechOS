SET STATUS OFF
SET SAFETY OFF
SET ALTERNATE TO TRACE.TXT
SET ALTERNATE ON
ON ERROR ? "ERR",ERROR(),MESSAGE()
STORE 1 TO A,B,C
? "> no args"
DO U1
? "> no PARAMETERS line"
DO U2 WITH A
? "> alias twice"
DO U3 WITH A,A
? "main",A,B,C
? "> same name"
DO U4 WITH A
? "main",A,B,C
? "> nested alias"
DO U5 WITH A,B
? "main",A,B,C
? "> unknown"
DO U6 WITH NOSUCH
DO U6 WITH A,
DO U6 WITH A B
DO U6 WITH
DO U6 JUNK
? "> field"
USE PARTS
? CODE
DO U6 WITH CODE
? CODE
? "> release"
DO U7 WITH A,B
? "main",TYPE("A"),TYPE("B"),C
STORE 1 TO A,B
? "> late"
DO U8 WITH A,B
? "main",A,B
DO U9 WITH A,B
? "main",A,B
PARAMETERS ZZ
? "after"
? "END"
CLOSE ALTERNATE
RETURN
