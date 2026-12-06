#!/bin/sh
# Ctrl-C in a program a batch runs (initech-gct80). BRKCHILD (the mint's
# exec_child.asm, flat build) waits at AH=08h with its stdin on CON while the
# batch line's redirection is in force; Ctrl-C ends it. Genuine DOS 3.30 then
# asks Terminate batch job on CON: N goes on with the next line, Y ends the
# batch (dos/command/tests/batch_break_mint/exec-n.txt, exec-y.txt). The
# child's redirected output must begin with its READY line, so the key came
# while it waited. DOS 3.30 also writes the ^C there; InitechDOS writes it to
# CON (initech-9xz2j), so the rest is not compared yet. EXEC hands the break to
# the shell after the child's cleanup; the shell no longer infers it from
# AH=4Dh type 1, which a divide overflow reports too. Red with that hand-off
# removed: no question, and the batch ran on after Y.
set -eu
root=${1:?root} boot=${2:?boot} out=${3:?output}
cd "$root"
mkdir -p "$out"
out=$(realpath "$out")
. dos/tests/runtime/verdict.sh
export INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 TZ=UTC LC_ALL=C
mint=dos/command/tests/batch_break_mint
question=$(tr -d '\r' < "$mint/exec-n.txt" | sed -n 's/^\(Terminate batch job (Y\/N)?\) n *$/\1/p')
[ "$question" = 'Terminate batch job (Y/N)?' ] || error 'mint question line moved'
nasm -f bin "$mint/exec_child.asm" -o "$out/BRKCHILD.COM"
printf 'INPUT-SENTINEL\r\n' > "$out/INPUT.TXT"
printf '@ECHO OFF\r\nECHO EXEC-BEGIN\r\nBRKCHILD < INPUT.TXT > OUT.TXT\r\nECHO EXEC_AFTER\r\nECHO EXEC_AFTER > EXEC.OUT\r\nECHO EXEC-DONE\r\n' \
    > "$out/AUTOEXEC.BAT"
printf 'EXEC-CHILD-READY\r\n' > "$out/expected-out"
# DOS 3.30 writes 'EXEC_AFTER \r\n', keeping the space before the
# redirection; InitechDOS drops it (initech-47xgu).
printf 'EXEC_AFTER' > "$out/expected-exec"
for answer in n y; do
    dir=$out/$answer
    mkdir -p "$dir"
    cp "$boot" "$dir/boot.img"
    volume=$dir/boot.img@@32256
    mcopy -o -i "$volume" "$out/AUTOEXEC.BAT" "$out/INPUT.TXT" "$out/BRKCHILD.COM" ::
    if [ "$answer" = n ]; then quit=EXEC-DONE; else quit='C:\>'; fi
    build/factory/qemu_harness --disk "$dir/boot.img" --boot-rw \
        --keys-after EXEC-BEGIN --mouse "w1500,kctrl-c,w1500,k$answer" \
        --timeout-ms 60000 --expect "$quit" --quit-after "$quit" \
        --name run --out "$dir" > "$dir/stdout" 2> "$dir/report" || :
    rm -f "$out/transport.ok"
    transport_pass "$dir/report"
    tr -d '\r' < "$dir/run.serial" > "$dir/serial"
    require "$answer: the batch asks after the child's Ctrl-C" grep -Fq "$question" "$dir/serial"
    mcopy -o -i "$volume" ::OUT.TXT "$dir/OUT.TXT" || semantic "$answer: OUT.TXT missing"
    head -c 18 "$dir/OUT.TXT" > "$dir/OUT.head"
    require "$answer: the child was waiting for the key" cmp -s "$out/expected-out" "$dir/OUT.head"
    mcopy -o -i "$volume" ::INPUT.TXT "$dir/INPUT.TXT" || error 'cannot read INPUT.TXT'
    require "$answer: INPUT.TXT unchanged" cmp -s "$out/INPUT.TXT" "$dir/INPUT.TXT"
    if [ "$answer" = n ]; then
        mcopy -o -i "$volume" ::EXEC.OUT "$dir/EXEC.OUT" || semantic 'N did not run the next line'
        head -c 10 "$dir/EXEC.OUT" > "$dir/EXEC.head"
        require 'N runs the next line' cmp -s "$out/expected-exec" "$dir/EXEC.head"
        require 'N runs it once' test "$(grep -c '^EXEC_AFTER$' "$dir/serial")" -eq 1
    else
        forbid 'Y ran the next line' mdir -i "$volume" ::EXEC.OUT
        forbid 'Y ran the batch to its end' grep -Fq EXEC-DONE "$dir/serial"
    fi
done
echo 'PASS exec-break: Ctrl-C in a batch-run program asks; N continues, Y ends the batch'
