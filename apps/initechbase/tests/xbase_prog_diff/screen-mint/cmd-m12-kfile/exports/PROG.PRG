* PROG.PRG -- quarterly TPS cover sheet check
SET TALK OFF
USPART.TXT
SECOND
E CLIENTS
	? "Tabbed line"
STORE 0 TO NCOUNT
? "This line is long enough to run past the right edge of the screen, so the editor must scroll it."
DO WHILE .NOT. EOF()
   NCOUNT = NCOUNT + 1
   SKIP
ENDDO
? NCOUNT
IF NCOUNT > 2
   ? "Three clients"
ELSE
   ? "Fewer"
ENDIF
* line 17
* line 18
* line 19
* line 20
* line 21
* line 22
* line 23
* line 24
* line 25
* line 26
* line 27
* line 28
* line 29
* line 30
* line 31
* line 32
* line 33
* line 34
* line 35
* line 36
* line 37
* line 38
CLOSE DATABASES
RETURN
