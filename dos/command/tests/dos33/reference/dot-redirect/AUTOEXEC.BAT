@echo off
path A:\
B:
call SEP
echo DOT
echo. > DOT.OUT
echo DOTHI
echo.hi > DOTHI.OUT
echo DOTAPP
echo.more >> DOTHI.OUT
echo COMMA
echo,hi > COMMA.OUT
echo SEMI
echo;hi > SEMI.OUT
echo COLON
echo:hi > COLON.OUT
echo EQUAL
echo=hi > EQUAL.OUT
echo SLASH
echo/hi > SLASH.OUT
echo PLUS
echo+hi > PLUS.OUT
echo BRACK
echo[hi > BRACK.OUT
echo BACK
echo\hi > BACK.OUT
echo QUOTE
echo"hi > QUOTE.OUT
echo OPENQ
echo say "hi > OPENQ.OUT
echo TWOQ
echo a "b > c" d "e > TWOQ.OUT
echo DRVNUL
a: > NUL
cd
b:
echo DRVFILE
a: > DRV.OUT
cd
b:
echo DRVBAD
z: > DRVBAD.OUT
echo BAD
nope > BAD.OUT
echo CAPTURE-DONE
