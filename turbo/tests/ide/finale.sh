#!/bin/sh
# GOLDEN-MASTER item 7, using the installed compiler, demo and compiler source.
set -eu
cd "$(dirname "$0")/../../.."
. turbo/tests/checks.sh
. factory/smoke-emulators.sh
. factory/image/test-media.sh
export MTOOLS_SKIP_CHECK=1 INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 LC_ALL=C
setup mkdir -p build/turbo/finale
out=$(mktemp -d "$PWD/build/turbo/finale/run.XXXXXX")
echo "Installed Turbo finale evidence: $out"

# MINT06's missing semicolon, repaired at the reported cursor's prior line.
# Preserve the distributed file's final CRLF and add TP 5.5's DOS EOF.
sed '3s/\r$/;\r/' system/samples/DEMO.PAS > "$out/demo.saved"
printf '\032' >> "$out/demo.saved"
tr -d '\r\032' < "$out/demo.saved" > "$out/demo.pas"
setup fpc -Mtp -B -O- -v0 -FU"$out" -FE"$out" -o"$out/reference" "$out/demo.pas"
setup "$out/reference" > "$out/demo.stdout"
sha256sum build/image/boot.img > "$out/master.sha256"
cat > "$out/commands" <<'EOF'
@echo off
cd \turbo
cd
turbo.com
echo finale-ide-returned
turbo.exe TURBO.PAS
echo finale-rebuilt
EOF
sed 's/$/\r/' "$out/commands" > "$out/RUN.BAT"

run_emulator() {
 emulator=$1
 dir=$out/$emulator
 setup mkdir -p "$dir"
 setup media_prepare alone "$dir"
 disk=$media_work
 setup mcopy -i "$disk" ::TURBO/TURBO.COM "$dir/installed.COM"
 setup mcopy -i "$disk" ::TURBO/TURBO.PAS "$dir/installed.PAS"
 setup mdir -b -i "$disk" ::TURBO/ > "$dir/before"
 assert "$emulator:installed seed compiler" cmp build/turbo/compiler/TURBO.COM "$dir/installed.COM"
 assert "$emulator:installed compiler source" cmp turbo/compiler/turbo.pas "$dir/installed.PAS"
 assert_not "$emulator:no pre-existing compilation outputs" grep -Ei '/(TURBO|TURBOOUT|DEMO)\.EXE$' "$dir/before"
 setup mcopy -i "$disk" "$out/RUN.BAT" ::

 # F3 DEMO, Make, clear the error, move up to the missing semicolon, Save,
 # Run. F3 TURBO then Make. Queue just Space and Alt-X while it compiles.
 # They dismiss the success box and quit when the editor next reads input.
 trace='kr,ku,kn,kret,w3000,kf3,kd,ke,km,ko,kret,w1500,kf9,w3000,kesc,kup,kend,ksemicolon,kf2,w1500,kctrl-f9,w3000'
 trace="$trace,kf3,kt,ku,kr,kb,ko,kret,w2000,kf9,w1000,kspc,kalt-x"
 case $emulator in
 qemu) limit=180000; set -- --mouse "$trace";;
 bochs)
  limit=${TURBO_BOCHS_TIMEOUT_MS:-3600000}
  trace=$(printf '%s\n' "$trace" | sed 's/\(k[^,]*\),/\1,w150,/g')
  set -- --vga-ext vbe --rtc-time0 699440400 --keys "$trace";;
 *) echo "Unknown finale emulator: $emulator" >&2; exit 2;;
 esac
 printf '%s\n' "$trace" > "$dir/trace"
 if ! media_run "$emulator" "build/factory/${emulator}_harness" "$@" \
       --keys-after SHELL-READY --expect finale-rebuilt --quit-after finale-rebuilt \
       --timeout-ms "$limit" --name run --out "$dir" > "$dir/stdout" 2> "$dir/report"; then
  cat "$dir/report" >&2
  exit 2
 fi
 setup tr -d '\r' < "$dir/run.serial" > "$dir/serial.txt"
 assert "$emulator:DOS working directory" grep -Fx 'C:\TURBO' "$dir/serial.txt"
 assert "$emulator:editor returned" grep -Fx finale-ide-returned "$dir/serial.txt"
 assert "$emulator:K2 compiled the source to K3" grep -Fx TURBO.PAS "$dir/serial.txt"
 assert "$emulator:DOS resumed after the rebuild" grep -Fx finale-rebuilt "$dir/serial.txt"
 assert_not "$emulator:no guest or compiler faults" grep -E 'PANIC|KBD-RING-DROP|Bad command|File not found|TURBO-(NATIVE-OK|.*ERROR)' "$dir/serial.txt"
 case $emulator in
 qemu) assert "$emulator:clean boot" grep -F 'triple_fault=0 cpu_reset=2 guest_errors=0' "$dir/report";;
 bochs) assert "$emulator:clean boot" grep -Fx '[bochs] triple_fault=0' "$dir/report";;
 esac
 sed -n '/^a$/,/^b$/p' "$dir/serial.txt" > "$dir/demo.stdout"
 assert "$emulator:Run output matches Free Pascal" cmp "$out/demo.stdout" "$dir/demo.stdout"

 setup media_readback "$emulator" "$dir/report"
 disk=$media_volume
 setup mkdir -p "$dir/readback"
 setup mcopy -i "$disk" ::TURBO/DEMO.PAS ::TURBO/DEMO.BAK ::TURBO/TURBO.PAS ::TURBO/TURBO.COM "$dir/readback/"
 assert "$emulator:Save fixed the installed example" cmp "$out/demo.saved" "$dir/readback/DEMO.PAS"
 assert "$emulator:backup retains original example" cmp system/samples/DEMO.PAS "$dir/readback/DEMO.BAK"
 assert "$emulator:compiler source conserved" cmp "$dir/installed.PAS" "$dir/readback/TURBO.PAS"
 assert "$emulator:original compiler conserved" cmp "$dir/installed.COM" "$dir/readback/TURBO.COM"
 setup mdir -b -i "$disk" ::TURBO/ > "$dir/after"
 assert_not "$emulator:no assembly or private IDE build files" grep -Ei '/(TURBOOUT\.S|TURBO[0-9]{3}[.]|COMPI[0-9]{3}[.])' "$dir/after"
 setup mcopy -i "$disk" ::TURBO/TURBO.EXE "$dir/K2.COM"
 setup mcopy -i "$disk" ::TURBO/TURBOOUT.EXE "$dir/K3.COM"
 setup build/factory/mz/mzcheck "$dir/K2.COM" > "$dir/K2.mzcheck"
 setup build/factory/mz/mzcheck "$dir/K3.COM" > "$dir/K3.mzcheck"
 assert "$emulator:whole K2 and K3 containers agree" build/turbo/smoke/compare "$dir/K2.COM" "$dir/K3.COM"
 sha256sum "$dir/K2.COM" "$dir/K3.COM" > "$dir/fixedpoint.sha256"
 setup cp "$dir/K3.COM" "$dir/corrupt.COM"
 printf '\000' | dd of="$dir/corrupt.COM" bs=1 count=1 conv=notrunc status=none
 assert_not "$emulator:changed container is refused" build/turbo/smoke/compare "$dir/K2.COM" "$dir/corrupt.COM"
}

smoke_emulators ${TURBO_FINALE_EMULATORS:-qemu bochs}
if [ -f "$out/qemu/K2.COM" ] && [ -f "$out/bochs/K2.COM" ]; then
 assert 'QEMU and Bochs whole containers agree' cmp "$out/qemu/K2.COM" "$out/bochs/K2.COM"
fi
assert 'distribution master conserved' sha256sum -c "$out/master.sha256"
finish
