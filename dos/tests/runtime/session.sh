#!/bin/sh
# Drive the product image externally. Oracles: DOS manual cited in each core,
# pinned captures, supplied bytes and independent mtools on persisted files.
set -eu
root=${1:?root} boot=${2:?boot} programs=${3:?program directory} out=${4:?output}
mkdir -p "$out"
out=$(CDPATH= cd -- "$out" && pwd)
. "$root/dos/tests/runtime/verdict.sh"
short=$(mktemp -d /tmp/dos-session.XXXXXX)
scenario_out=$out
rmdir "$short"
ln -s "$out" "$short"
trap 'rc=$?; out=$scenario_out; rm -f "$short"; finish_scenario "$rc"' 0
out=$short
export LC_ALL=C TZ=UTC INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1
fail() { semantic "$*"; }
img=$out/data.img
truncate -s 1474560 "$img"
mformat -i "$img" -f 1440 -v INITECH ::
mcopy -i "$img" "$programs"/*.COM ::
nasm -f bin "$root/dos/tests/runtime/done.asm" -o "$out/DONE.COM"
mcopy -i "$img" "$out/DONE.COM" ::DONE.COM
mmd -i "$img" ::SRC ::SUB ::EMPTY
printf 'apple\r\nzebra\r\n' > "$out/words"
printf 'retained pipe file\r\n' > "$out/sentinel"
touch -t 198707061330.58 "$out/words"
mcopy -m -i "$img" "$out/words" ::SRC/ONE.TXT
mcopy -i "$img" "$out/words" ::WORDS.TXT
mcopy -i "$img" "$out/sentinel" '::PIPE1.$$$'
# The captured hexadecimal pipe namespace includes hundredths. Seed every
# candidate in the first second after the guest sets 13:30:00.
: > "$out/foreign-names"
hundredth=0
while [ "$hundredth" -lt 100 ]; do
 name=$(printf '0D1E00%02X' "$hundredth")
 printf '%s\n' "$name" >> "$out/foreign-names"
 mcopy -i "$img" "$out/sentinel" "::$name"
 hundredth=$((hundredth+1))
done
printf '@ECHO OFF\r\nSHIFT\r\nECHO %%0 >SHIFT.OUT\r\n' > "$out/child"
mcopy -i "$img" "$out/child" ::CHILD.BAT
cat > "$out/autoexec" <<'BAT'
@ECHO OFF
ECHO AUTOEXEC-RAN
COMMAND /C ECHO secondary >SEC.TXT
SET PRIVATE=parent
COMMAND /C SET PRIVATE=child
ECHO %PRIVATE% >ENV.TXT
CALL CHILD argument
IF x==x FOR %%f IN (one) DO IF y==y ECHO IF-BODY
FOR %%f IN (SRC\*.TXT) DO ECHO %%f
ECHO redirect-data >REDIR.TXT
ECHO RESTORED
TIME 13:30:00
ECHO pipe-data | MORE >PIPE.OUT
DIR SRC\*.TXT /W >DIR.OUT
COPY SRC\ONE.TXT STAMP.TXT
SORT <WORDS.TXT >SORTED.TXT
MORE <WORDS.TXT >MORE.TXT
FIND "apple" <WORDS.TXT >FIND.TXT
RD EMPTY
CD A:
Z:
EXIT
ECHO PERMANENT-SURVIVED
PROMPT $P$G$$$D
ECHO SESSION-READY
DONE
BAT
# Keys typed while AUTOEXEC runs wait in the 32-byte kernel ring and the rest
# are dropped (initech-d9hax), so a session typed at the prompt starts typing
# when the batch has printed its last line.
keys_after=SHELL-READY
if [ "${DOS_INTERACTIVE:-1}" = 1 ] ||
   { [ "${DOS_SESSION_EMULATOR:-qemu}" = bochs ] && [ "${DOS_EXIT_CONTROL:-0}" = 0 ]; }; then
 sed '$d' "$out/autoexec" > "$out/interactive-bat"
 mv "$out/interactive-bat" "$out/autoexec"
 keys_after=SESSION-READY
fi
mcopy -i "$img" "$out/autoexec" ::AUTOEXEC.BAT
printf "\n\n\ncd sub\n" | "$root/build/factory/keys" > "$out/keys"
printf "f,o,r,spc,shift-5,f,spc,i,n,spc,shift-9,o,n,e,shift-0,spc,d,o,spc,e,c,h,o,spc,shift-f,shift-o,shift-r,minus,shift-p,shift-r,shift-o,shift-m,shift-p,shift-t,ret," >> "$out/keys"
printf "cd ..\nDone\n" | "$root/build/factory/keys" >> "$out/keys"
keys=ctrl-z,$(tr '\n' ', ' < "$out/keys"); marker=TRANSPORT-DONE
if [ "${DOS_INTERACTIVE:-1}" = 0 ]; then
 keys=ctrl-z,ret,ret,ret,d,o,n,e,ret
fi
if [ "${DOS_EXIT_CONTROL:-0}" = 1 ]; then
 sed '$d' "$out/autoexec" > "$out/exit-bat"
 printf 'COMMAND /C EXIT\n' >> "$out/exit-bat"
 mcopy -o -i "$img" "$out/exit-bat" ::AUTOEXEC.BAT
 marker=SHELL-EXIT keys_after=SHELL-READY
 if [ "${DOS_SESSION_EMULATOR:-qemu}" = bochs ]; then keys=''; fi
fi
DOS_SESSION_RTC=1987-07-06T13:30:58 DOS_SESSION_KEYS_AFTER=$keys_after \
 sh "$root/dos/tests/runtime/execute.sh" \
 "$root" "$boot" "$out" "$keys" "$marker" || error 'session did not finish'
mdir -i "$img" :: > "$out/volume-after" || error 'cannot read result volume'
for s in AUTOEXEC-RAN IF-BODY 'SRC\ONE.TXT' RESTORED PERMANENT-SURVIVED 'A:\' 'Invalid drive specification'; do
 require "missing [$s]" grep -Fx "$s" "$out/text" >/dev/null;
done
if [ "${DOS_INTERACTIVE:-1}" = 1 ]; then
require 'FOR at prompt' grep -Fx FOR-PROMPT "$out/text" >/dev/null
require 'CWD/literal dollar prompt' grep -F 'A:\SUB>$' "$out/text" >/dev/null
# Genuine DOS 3.30 renders $D as the day name, a space and the date with
# its month padded by a space: "Mon  3-02-1992" (dos/command/tests/dos33/
# reference/prompt, combined.txt). The guest clock here is Monday 6 July 1987.
require 'live date prompt' grep -F 'A:\SUB>$Mon  7-06-1987' "$out/text" >/dev/null
fi
extract() {
 if mtype -i "$img" "::$1" > "$out/got" 2>/dev/null; then :;else
  rc=$?;[ "$rc" -eq 1 ] || error "mtype failed ($rc)"
  semantic "missing $1"
 fi
 require "$1 bytes" cmp "$out/got" "$2"
}
printf 'secondary \r\n' > "$out/expected"; extract SEC.TXT "$out/expected"
printf 'parent \r\n' > "$out/expected"; extract ENV.TXT "$out/expected"
printf 'argument \r\n' > "$out/expected"; extract SHIFT.OUT "$out/expected"
printf 'redirect-data \r\n' > "$out/expected"; extract REDIR.TXT "$out/expected"
printf 'pipe-data\r\n' > "$out/expected"; extract PIPE.OUT "$out/expected"
printf 'apple\r\n' > "$out/expected"; extract FIND.TXT "$out/expected"
extract MORE.TXT "$out/words"; extract SORTED.TXT "$out/words"; extract STAMP.TXT "$out/words"
extract 'PIPE1.$$$' "$out/sentinel"
while IFS= read -r name;do
 # A guest-clock candidate may differ between runs; the independent property
 # and assertion identity are the same for every preexisting member.
 require 'foreign clock namespace member survives' grep -E "^$name +" "$out/volume-after" >/dev/null
 mtype -i "$img" "::$name" > "$out/got" || error "cannot read foreign $name"
 require 'foreign clock namespace bytes' cmp "$out/got" "$out/sentinel"
done < "$out/foreign-names"
mtype -i "$img" ::DIR.OUT > "$out/dir"
require 'DIR volume identity' grep -F 'Volume in drive A is INITECH' "$out/dir" >/dev/null
require 'DIR operands' grep -F 'ONE      TXT' "$out/dir" >/dev/null
if grep -F 'WORDS    TXT' "$out/dir" >/dev/null; then fail 'DIR ignored mask'; fi
if mdir -i "$img" ::EMPTY >/dev/null 2>&1; then fail 'RD did not remove directory'; fi
require 'COPY timestamp' "$root/build/dos/host/tool_dos_parity_host" --compare "$img" STAMP.TXT "$img" SRC/ONE.TXT > "$out/stamp"
echo 'GREEN DOS session: product commands, batch control, handles, filters, timestamps and prompt'
