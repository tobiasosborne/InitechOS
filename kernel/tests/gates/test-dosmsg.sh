set -eu
. factory/testlib/shell-checks.sh
"${PYTHON_MESSAGE_REFERENCE}" -c "import json,re; \
d=json.load(open('kernel/include/dos_messages.json')); \
m=d['messages'] if isinstance(d,dict) and 'messages' in d else d; \
hdr=open('${SOURCE_ROOT}/build/kernel/dos_messages.h').read(); \
esc=lambda s: s.replace(chr(92),chr(92)*2).replace(chr(34),chr(92)+chr(34)).replace(chr(13),chr(92)+'r').replace(chr(10),chr(92)+'n'); \
miss=[]; \
[ miss.append('MSG-DOS-%04d'%i) for i in range(1,71) if ('#define MSG_DOS_%04d \"%s\"'%(i,esc(m['MSG-DOS-%04d'%i]))) not in hdr ]; \
assert not miss, 'header does NOT encode spec verbatim for: %r'%miss; \
print('    ${SOURCE_ROOT}/build/kernel/dos_messages.h has all 70 #define MSG_DOS_NNNN verbatim from spec')" \
	|| fail "test-dosmsg: ${SOURCE_ROOT}/build/kernel/dos_messages.h diverges from kernel/include/dos_messages.json (regen + recheck)"
ok

for source in kernel/*.c dos/command/*.c; do
 build/dosmsg_scan --image "${SOURCE_ROOT}/build/kernel/dos_messages.h" "$source" "${SOURCE_ROOT}/build/kernel/INITDOS.SYS" \
  || fail "test-dosmsg: $source has a message missing from INITDOS.SYS"
 ok
done
build/dosmsg_scan --known "${SOURCE_ROOT}/build/kernel/dos_messages.h" kernel/*.c dos/command/*.c \
 || fail "test-dosmsg: a message is not in the catalogue"
ok

# Genuine DOS 3.30 VGA transcriptions supply the wording, independently of
# both the catalogue and its generator (initech-pnjw6).
for pair in 0064:SWITCH 0065:BATCH 0066:FULL; do
 id=${pair%:*}
 capture=${pair#*:}
 wording=$(sed -n '3{s/[[:space:]]*$//;p;}' "dos/command/tests/compat33/expected/$capture/result.txt")
 test -n "$wording" || fail "test-dosmsg: no captured wording for MSG_DOS_$id"
 grep -Fx "#define MSG_DOS_$id \"$wording\"" "${SOURCE_ROOT}/build/kernel/dos_messages.h" \
  || fail "test-dosmsg: captured DOS 3.30 message MSG_DOS_$id is absent or changed"
 ok
done

# INT 24h wording from the genuine DOS 3.30 critical-error capture
# (initech-apit0), again independently of the catalogue.
capture=kernel/tests/fixtures/critical33/ignore.txt
reading=$(sed -n '1{s/\r$//;s/C$/%c/;p;}' "$capture")
prompt=$(sed -n '2{s/\r$//;s/ i$//;p;}' "$capture")
grep -Fx "#define MSG_DOS_0070 \"$reading\"" "${SOURCE_ROOT}/build/kernel/dos_messages.h" >/dev/null &&
grep -Fx "#define MSG_DOS_0069 \"$prompt\"" "${SOURCE_ROOT}/build/kernel/dos_messages.h" >/dev/null \
 || fail "test-dosmsg: captured DOS 3.30 INT 24h wording is absent or changed"
ok
# The failed-write cause line, from the write capture (initech-q61nl).
writing=$(sed -n '2{s/\r$//;s/C$/%c/;p;}' kernel/tests/fixtures/critical33/write-fail.txt)
grep -Fx "#define MSG_DOS_0071 \"$writing\"" "${SOURCE_ROOT}/build/kernel/dos_messages.h" >/dev/null \
 || fail "test-dosmsg: captured DOS 3.30 write cause wording is absent or changed"
ok
# The default INT 0 handler's wording, from the divide capture (initech-ui9gw).
divide=$(sed -n '4{s/\r$//;p;}' kernel/tests/fixtures/divide33/prompt.txt)
grep -Fx "#define MSG_DOS_0072 \"$divide\"" "${SOURCE_ROOT}/build/kernel/dos_messages.h" >/dev/null \
 || fail "test-dosmsg: captured DOS 3.30 divide overflow wording is absent or changed"
ok
summary
