#!/bin/sh
# initech-5beoa, forms stage 2b: INITECH_TEXT_SCREEN_SETTLE_MS makes a text
# dump wait until two consecutive captures of the page are identical.
# QEMU: the text page comes from INITECH_TEXT_SCREEN_TOOL. A stand-in tool
# here returns a page that changes for its first three captures and then
# holds; the dump must keep the held page, and a page that never holds must
# fail the run. Bochs: the harness reads the real console page itself, and the
# console's keyboard ring. After VER, a dump taken at once must equal one
# taken four seconds later. The barrier is for a program that redraws a
# little and waits for keys, as a form does: long output (DIR, TYPE) pauses
# for longer than the 100 ms between captures and can look settled.
set -eu
cd "$(dirname "$0")/../../.."
images=${1:-build/image}
export INITECH_TEXT_SCREEN_SETTLE_MS=5000 INITECH_TEST_RAM_MB=8
make -s -C factory "$PWD/build/factory/qemu_harness" "$PWD/build/factory/bochs_harness" "$PWD/build/factory/keys"
mkdir -p build/first-start
out=$(mktemp -d "$PWD/build/first-start/settle.XXXXXX")
echo "Settle evidence: $out"
fail() { echo "FAIL settle: $* ($out)" >&2; exit 1; }

cat > "$out/tool" <<'TOOL'
#!/bin/sh
# --fd N ELF OUTPUT: count the calls; page N for the first three, then held.
n=$(($(cat "$SETTLE_COUNT" 2>/dev/null || echo 0) + 1)); echo $n > "$SETTLE_COUNT"
if [ "$SETTLE_MODE" = never ] || [ $n -le 3 ]; then echo "page $n" > "$4"; else echo held > "$4"; fi
TOOL
chmod +x "$out/tool"
done_b=$(printf 'echo settle-done\n' | build/factory/keys)
done_q=$(printf '%s' "$done_b" | sed 's/^/k/; s/,/,k/g')
for mode in holds never; do
 run=$out/qemu-$mode
 mkdir "$run"
 cp "$images/boot.img" "$run/boot.img"
 rc=0
 SETTLE_MODE=$mode SETTLE_COUNT=$run/count INITECH_TEXT_SCREEN_TOOL=$out/tool INITECH_TEXT_SCREEN_ELF=$out/tool \
  build/factory/qemu_harness --disk "$run/boot.img" --mouse "kret,D$run/page.ppm,$done_q" --keys-after SHELL-READY \
  --expect settle-done --quit-after settle-done --timeout-ms 60000 --name run --out "$run" > "$run/report" 2>&1 || rc=$?
 case $mode in
  holds)
   [ "$rc" -eq 0 ] || { cat "$run/report"; fail 'qemu: a page that holds did not settle'; }
   [ "$(cat "$run/page.ppm.screen")" = held ] && [ "$(cat "$run/count")" = 5 ] ||
    fail "qemu: kept [$(cat "$run/page.ppm.screen")] after $(cat "$run/count") captures, want [held] after 5";;
  never)
   [ "$rc" -ne 0 ] && grep -q 'page still changing after 5000 ms' "$run/report" ||
    { cat "$run/report"; fail 'qemu: a page that never holds was accepted'; };;
 esac
 echo "ok settle qemu $mode"
done

# Bochs: the real page. The console symbols come from the kernel ELF that
# matches the installed INITDOS.SYS.
run=$out/bochs
mkdir "$run"
objcopy -O binary build/system/system.elf "$run/system.bin"
MTOOLS_SKIP_CHECK=1 mcopy -i "$images/boot.img@@32256" ::INITDOS.SYS "$run/INITDOS.SYS"
cmp "$run/system.bin" "$run/INITDOS.SYS" || fail 'build/system/system.elf is not the installed kernel'
keys=$(printf 'ver\n' | build/factory/keys)
INITECH_TEXT_SCREEN_ELF=$PWD/build/system/system.elf build/factory/bochs_harness --disk "$images/boot.img" \
 --rtc-time0 699440400 --keys "ret,w1000,$keys,Tearly,w4000,Tlate,$done_b" \
 --keys-after SHELL-READY --expect settle-done --quit-after settle-done --timeout-ms 120000 --name run --out "$run" \
 > "$run/report" 2>&1 || { cat "$run/report"; fail 'bochs session'; }
cmp "$run/early.screen" "$run/late.screen" || fail 'bochs: the page dumped at once is not the settled page'
echo 'ok settle bochs: the dump after VER equals the page four seconds later'
