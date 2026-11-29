#!/bin/sh
set -eu
media=$HOME/Projects/initech-manuals-ref/sidekick/dosboot/PB_MSDOS33_Sys_and_Util.img
[ "$(sha256sum "$media" | cut -d ' ' -f1)" = 3612b044c7c1c0160768a26e18c2c7e2d68ecd67b375aae9f5ec43bb8548cc30 ]
ref=$PWD/dos/command/tests/dos33/reference/prompt-batch
d=$PWD/build/dos-prompt-batch-capture
mkdir -p "$d"
cp "$media" "$d/boot.img"
rm -f "$d/data.img"
truncate -s 368640 "$d/data.img"
mformat -i "$d/data.img" -f 360 -N 19920302 ::
sh dos/command/tests/prompt-batch-media.sh "$ref" "$d" "$d/data.img"
printf '@echo off\r\npath A:\\\r\nB:\r\nprompt P$G\r\necho AT-PROMPT\r\n' > "$d/AUTOEXEC.BAT"
mcopy -o -i "$d/boot.img" "$d/AUTOEXEC.BAT" ::AUTOEXEC.BAT
{
    echo 'wait AT-PROMPT'
    while IFS= read -r line; do
        # The capture driver types ordinary text; send shifted DOS operators
        # by their physical keys as in capture-batch-transfer.sh's driver.
        printf '%s\n' "$line" | awk '
            { start=1; for(i=1;i<=length;i++){
                c=substr($0,i,1)
                k=(c==">"?"dot":c=="|"?"backslash":c=="%"?"5":c=="("?"9":c==")"?"0":"")
                if(k=="")continue
                if(i>start)print "type " substr($0,start,i-start)
                print "key shift-" k
                start=i+1
            }
            if(start<=length)print "type " substr($0,start)
            print "key ret\nsleep 0.3" }'
    done < "$ref/commands.txt"
    printf 'shot result\nend\n'
} > "$d/steps"
cc -std=c11 -O2 -Wall -Wextra -Werror goldens/dataloss/drive.c -o "$d/drive"
"$d/drive" "$d" "$d/boot.img" "$d/data.img" - "$d/steps" > "$d/driver.log" 2>&1
sed 's/ *$//' "$d/result.txt" > "$d/screen.txt"
grep -qx prompt-batch-done "$d/screen.txt"
for name in PIPE TRACE VISIT MORE; do
    mtype -i "$d/data.img" "::$name.OUT" > "$d/$name.OUT"
done
