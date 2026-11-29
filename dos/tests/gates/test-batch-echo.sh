#!/bin/sh
set -eu
ref=dos/command/tests/dos33/reference/batch-echo
img=build/echo.img
truncate -s 368640 "$img"
mformat -i "$img" -f 360 ::
sed 's/$/\r/' "$ref/commands.txt" > build/ECHOTST.BAT
mcopy -i "$img" build/ECHOTST.BAT ::
build/batch_fat "$img" ECHOTST.BAT ' operand' > build/actual
sh dos/command/tests/batch-echo-check.sh "$ref/ECHO.OUT" build/actual build
! mdir -i "$img" ::NEVER.OUT >/dev/null 2>&1
mtype -i "$img" ::FOR.OUT > build/FOR.OUT
cmp "$ref/FOR.OUT" build/FOR.OUT
echo 'GREEN batch ECHO: printed commands match DOS 3.30'
echo 'INITECH_CHECKS 1 failures=0'
