* HELP.DBS _RUN/! and _SET DEFAULT: both run through COMMAND.COM
* with DOS's logged drive. The output follows the DOS redirect path.
SET TALK OFF
SET STATUS OFF
? "BASE-COMSPEC ["+GETENV("COMSPEC")+"]"
RUN CD>C:\APPS\RUN.OUT
! ECHO BASE-BANG>C:\APPS\BANG.OUT
? "BASE-RUN-RETURNED"
RETURN
