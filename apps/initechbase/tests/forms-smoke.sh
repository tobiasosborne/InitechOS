# Included by tests/smoke/run.sh. Replay the same input as the genuine III+
# F23 capture and the host differential, with the installed product's PAL.
forms_case=$src/tests/xbase_prog_diff/screen-mint/forms-f23-installed
forms_bins=$root/build/apps/initechbase/host

forms_prepare() {
 for name in FORMTEST.PRG FIELDS.DBF FIELDS.DBT; do
  mcopy -o -i "$media_work" "$forms_case/SETUP/$name" ::APPS/
 done
 export INITECH_TEXT_SCREEN_TOOL=$forms_bins/screen_capture
 export INITECH_TEXT_SCREEN_ELF=$dir/system.elf
 cp build/system/system.elf "$INITECH_TEXT_SCREEN_ELF"
 objcopy -O binary "$INITECH_TEXT_SCREEN_ELF" "$dir/system.bin"
 mcopy -i "$media_work" ::INITDOS.SYS "$dir/INITDOS.SYS"
 cmp "$dir/system.bin" "$dir/INITDOS.SYS" || fail "$emulator forms observer ELF differs from installed kernel"
}

forms_trace() {
 # DOS raw input returns the same 08h for Ctrl-H and Backspace. The shared
 # trace parser for Bochs accepts the chord. QUIT comes from the smoke session.
 LC_ALL=C awk -v emulator="$emulator" -v dir="$dir" '
  function emit(token) { printf "%s%s", separator, token; separator = "," }
  BEGIN {
   key["ENTER"] = "ret"; key["RIGHT"] = "right"
   key["BACKSPACE"] = (emulator == "qemu") ? "backspace" : "ctrl-h"
   key["PGDN"] = "pgdn"; key["CTRL-W"] = "ctrl-w"; key["ESC"] = "esc"
  }
  $0 == "TEXT QUIT" { exit }
  $1 == "WAIT" && NF == 2 {
   delay = 55 * $2
   if (NR == 1) delay = 1000
   else if (!dumps && emulator == "bochs") delay = 5000
   emit("w" delay)
   next
  }
  $1 == "DUMP" && NF == 2 {
   if (emulator == "qemu") emit("D" dir "/" $2 ".ppm")
   else emit("T" $2)
   dumps++
   next
  }
  $1 == "KEY" && NF == 2 && $2 in key { emit("k" key[$2]); next }
  /^TEXT / {
   for (i = 6; i <= length($0); i++) {
    c = substr($0, i, 1)
    if (c ~ /^[A-Z]$/) emit("kshift-" tolower(c))
    else if (c ~ /^[a-z0-9]$/) emit("k" c)
    else if (c == " ") emit("kspc")
    else if (c == ".") emit("kdot")
    else exit 2
   }
   next
  }
  { exit 2 }
  END { printf "\n" }
 ' "$forms_case/KEYS"
}

forms_readback() {
 for name in FORMS.TXT FIELDS.DBF FIELDS.DBT; do
  mcopy -o -i "$media_volume" "::APPS/$name" "$dir/$name" || fail "$emulator forms did not write $name"
 done
 cmp "$forms_case/exports/FORMS.TXT" "$dir/FORMS.TXT" || fail "$emulator forms values or READKEY"
 cmp "$forms_case/exports/FIELDS.DBT" "$dir/FIELDS.DBT" || fail "$emulator forms changed memo data"
 python3 "$src/tests/conformance/read_dbf.py" "$dir/FIELDS.DBF" > "$dir/fields.txt"
 python3 "$src/tests/conformance/read_dbf.py" "$forms_case/exports/FIELDS.DBF" > "$dir/fields.want"
 diff -u "$dir/fields.want" "$dir/fields.txt" || fail "$emulator forms wrote different DBF records"
 checks=$((checks+3))
 suffix=.encoded
 if [ "$emulator" = qemu ]; then suffix=.ppm.screen; fi
 while IFS= read -r name; do
  if [ "$emulator" = bochs ]; then
   "$forms_bins/screen_tool" encode "$dir/$name.screen" "$dir/$name.encoded"
  fi
  "$forms_bins/screen_tool" compare "$forms_case/$name.screen" "$dir/$name$suffix" ||
   fail "$emulator forms screen $name"
  checks=$((checks+1))
 done < "$forms_case/DUMPS"
 echo "ok $emulator: forms values, DBF/DBT and text pages match real III+"
}
