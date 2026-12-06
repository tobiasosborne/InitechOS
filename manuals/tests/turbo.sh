#!/bin/sh
# Replay every program, program output, compiler output and assembly listing
# the Turbo Initech books print. Run from the repository root:
#   tests/turbo.sh <built manuals dir> <out dir>
# The books register their examples in <book>/main.turboexamples.
#   program|NAME     Free Pascal (the independent reader; complete Boolean
#                    evaluation, short strings) compiles and runs NAME.pas,
#                    and its output must equal NAME.out. Turbo Initech must
#                    compile it, and the program must print NAME.out on the
#                    shipped image as well.
#   dosprogram|NAME  as program, on the shipped image only (a run-time error
#                    that Free Pascal words its own way).
#   compiler|NAME|R  the TURBO-R-BEGIN..TURBO-R-END region that
#                    `TURBO /DUMP NAME.PAS` prints equals NAME.R.txt; for
#                    R = ERR, the status lines (-OK, -ERROR, -SKIP).
#   assembly|NAME|L  TURBOOUT.S from `L:' to the next top-level label
#                    equals NAME.L.s (L = FILE: the whole file).
# Turbo Initech is the FPC build of the shipped compiler source
# (build/turbo/compiler/turbo_fpc; the turbo smoke proves the resident
# TURBO.COM writes the same executables). The programs it writes run in
# one boot of build/image with a FAT12 working disk as drive A.
set -eu
built=$1 out=$2
root=$(pwd)
tpc=$root/build/turbo/compiler/turbo_fpc
[ -x "$tpc" ] || { echo "turbo.sh: $tpc missing (make -C turbo)" >&2; exit 1; }
[ -r build/image/boot.img ] || { echo 'turbo.sh: run make image first' >&2; exit 1; }
command -v fpc > /dev/null || { echo 'turbo.sh: fpc is required' >&2; exit 1; }
rm -rf "$out"; mkdir -p "$out/dos"
out=$(cd "$out" && pwd)
bad=0 n=0 ndos=0
red() { printf 'Manuals: %s: %s\n' "$1" "$2" >&2; bad=1; }
same() { # what printed actual
    if ! cmp -s "$2" "$3"; then
        red "$1" "differs from the replay"; diff "$2" "$3" | head -12 >&2 || :
    fi
}
: > "$out/dos.list"
printf '@ECHO OFF\r\n' > "$out/dos/RUN.BAT"
for index in "$built"/turbo-initech-*/main.turboexamples; do
    book=$(basename "$(dirname "$index")")
    ex=$root/manuals/books/$book/examples
    sort -u "$index" > "$out/$book.list"
    while IFS='|' read -r kind name arg; do
        n=$((n + 1))
        w=$out/$book-$name
        src=$ex/$name.pas
        case $kind in
        program|dosprogram)
            mkdir -p "$w/fpc" "$w/tpc"
            if [ "$kind" = program ]; then
                printf '{$MODE DELPHI}{$B+}{$H-}\n' > "$w/fpc/$name.pas"
                cat "$src" >> "$w/fpc/$name.pas"
                # The output is judged, not the exit code (Halt sets one).
                if fpc -B -O- -v0 -FU"$w/fpc" -FE"$w/fpc" -o"$w/fpc/prog" "$w/fpc/$name.pas" \
                    > "$w/fpc/log" 2>&1; then
                    (cd "$w/fpc" && ./prog > out.txt) || :
                    same "$book $name (Free Pascal)" "$ex/$name.out" "$w/fpc/out.txt"
                else
                    red "$book $name" "Free Pascal did not compile it"
                fi
            fi
            cp "$src" "$w/tpc/PROG.PAS"
            if ! (cd "$w/tpc" && "$tpc" PROG.PAS > log) || [ ! -s "$w/tpc/TURBOOUT.EXE" ]; then
                red "$book $name" "Turbo Initech did not compile it"; continue
            fi
            ndos=$((ndos + 1)); dos=$(printf 'E%03d' "$ndos")
            cp "$w/tpc/TURBOOUT.EXE" "$out/dos/$dos.EXE"
            printf 'ECHO PUBS-EX-BEGIN %s\r\n%s\r\nECHO PUBS-EX-END %s\r\n' "$dos" "$dos" "$dos" >> "$out/dos/RUN.BAT"
            printf '%s|%s|%s\n' "$dos" "$book $name" "$ex/$name.out" >> "$out/dos.list" ;;
        compiler)
            mkdir -p "$w/$arg"
            cp "$src" "$w/$arg/PROG.PAS"
            (cd "$w/$arg" && "$tpc" /DUMP PROG.PAS > log 2>&1) || :
            if [ "$arg" = ERR ]; then
                grep -E '^TURBO-[A-Z]+-(OK|ERROR|SKIP)' "$w/$arg/log" > "$w/$arg/region" || :
            else
                sed -n "/^TURBO-$arg-BEGIN/,/^TURBO-$arg-END/p" "$w/$arg/log" > "$w/$arg/region"
            fi
            same "$book $name $arg" "$ex/$name.$arg.txt" "$w/$arg/region" ;;
        assembly)
            mkdir -p "$w/s"
            cp "$src" "$w/s/PROG.PAS"
            (cd "$w/s" && "$tpc" /DUMP PROG.PAS > log 2>&1) || :
            if [ "$arg" = FILE ]; then
                cp "$w/s/TURBOOUT.S" "$w/s/region"
            else
                # The label's lines, without the blank and global lines
                # that introduce the next one.
                awk -v L="$arg:" '$0 == L { p = 1 } p && /^[A-Za-z_][A-Za-z0-9_]*:$/ && $0 != L { exit }
                    p { a[++n] = $0 }
                    END { while (n > 0 && a[n] ~ /^(global .*)?$/) n--; for (i = 1; i <= n; i++) print a[i] }' \
                    "$w/s/TURBOOUT.S" > "$w/s/region"
            fi
            same "$book $name $arg" "$ex/$name.$arg.s" "$w/s/region" ;;
        output|source) ;;
        *) red "$book $name" "unknown example kind $kind" ;;
        esac
    done < "$out/$book.list"
done

# One boot runs every compiled program from drive A, then compiles and runs
# the supplied example as the User's Guide, Chapter 1, does.
# Programmer's Guide, Chapter 12: the output of a program can be redirected.
printf 'E001 > E001.TXT\r\n' >> "$out/dos/RUN.BAT"
printf 'C:\r\nCD \\TURBO\r\nECHO PUBS-HELLO-BEGIN\r\nTURBO HELLO.PAS\r\nTURBOOUT.COM\r\nECHO PUBS-HELLO-END\r\n' >> "$out/dos/RUN.BAT"
printf 'TURBO /DUMP HELLO.PAS > HELLO.LST\r\nECHO PUBS-LST-BEGIN\r\nTYPE HELLO.LST\r\nECHO PUBS-LST-END\r\n' >> "$out/dos/RUN.BAT"
printf 'ECHO PUBS-RUN-DONE\r\n' >> "$out/dos/RUN.BAT"
img=$out/work.img
dd if=/dev/zero of="$img" bs=512 count=2880 status=none
mformat -i "$img" -f 1440 :: < /dev/null
mcopy -i "$img" "$out"/dos/* :: < /dev/null
cp build/image/boot.img "$out/master.img"
done_marker=$(printf 'PUBS-RUN-DONE\r\n')
keys=$(printf 'A:\nRUN\n' | build/factory/keys)
INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 build/factory/qemu_harness \
    --disk "$out/master.img" --boot-rw --disk2 "$img" --keys "$keys" --keys-after SHELL-READY \
    --expect "$done_marker" --quit-after "$done_marker" --timeout-ms 300000 \
    --name dos --out "$out" > "$out/dos.driver" 2> "$out/dos.report" ||
    { red image "the program run did not complete ($out/dos.report)"; exit 1; }
tr -d '\r' < "$out/dos.serial" > "$out/dos.txt"
while IFS='|' read -r dos what want; do
    sed -n "/^PUBS-EX-BEGIN $dos\$/,/^PUBS-EX-END $dos\$/p" "$out/dos.txt" | sed '1d;$d' > "$out/$dos.out"
    same "$what (shipped image)" "$want" "$out/$dos.out"
done < "$out/dos.list"
sed -n '/^PUBS-HELLO-BEGIN$/,/^PUBS-HELLO-END$/p' "$out/dos.txt" | sed '1d;$d' > "$out/hello.out"
# Chapter 8 prints what TURBO HELLO.PAS prints; Chapter 1 quotes what the
# program writes.  The listings of /DUMP go to the standard output.
mcopy -i "$img" ::E001.TXT "$out/redir.out" < /dev/null
same "programmers guide, chapter 12, redirected output" "$out/E001.out" "$out/redir.out"
ug=manuals/books/turbo-initech-users-guide
sed -n '/^\\begin{TypeIn}$/{n;/^HELLO.PAS$/{p;n;p;};}' $ug/ch8-compiler.tex > "$out/hello.want"
sed -n 's/.*writes \\code{\([^}]*\)}.*/\1/p' $ug/ch1-getting-started.tex >> "$out/hello.want"
same "users guide, TURBO HELLO.PAS" "$out/hello.want" "$out/hello.out"
sed -n '/^PUBS-LST-BEGIN$/,/^PUBS-LST-END$/p' "$out/dos.txt" > "$out/hello.lst"
grep -q '^TURBO-GEN-OK ' "$out/hello.lst" || red "users guide, chapter 8" "TURBO /DUMP did not redirect"
[ "$bad" -eq 0 ] || exit 1
printf 'manuals turbo: %s examples replayed, %s programs run on the shipped image, all equal\n' "$n" "$ndos"
