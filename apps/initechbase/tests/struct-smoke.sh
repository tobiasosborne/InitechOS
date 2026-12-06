# Sourced by tests/smoke/run.sh after tests/forms-smoke.sh. The structure
# editor in the booted product: the keys of the real III+ capture
# struct-s01-create are typed at the dot prompt the forms journey leaves,
# every page is compared with that capture, the table and memo file are
# compared with what real III+ wrote, and tests/write-safety/reopen.sh hands
# both to genuine III+ (GOLDEN-MASTER item 5: genuine III+ reopens it).
struct_case=$src/tests/xbase_prog_diff/screen-mint/struct-s01-create

struct_trace() {
 LC_ALL=C awk -v emulator="$emulator" -v dir="$dir" '
  function emit(token) { printf "%s%s", separator, token; separator = "," }
  BEGIN { key["ENTER"] = "ret"; key["CTRL-END"] = "ctrl-end" }
  $0 == "TEXT QUIT" { exit }
  # Bochs settles each T dump on its own (empty keyboard ring, stable
  # page); its waits stay short to fit the journey in the session timeout.
  $1 == "WAIT" && NF == 2 { emit("w" (NR == 1 ? 1000 : emulator == "bochs" ? 100 : 55 * $2)); next }
  $1 == "DUMP" && NF == 2 {
   if (emulator == "qemu") emit("D" dir "/struct-" $2 ".ppm")
   else emit("Tstruct-" $2)
   next
  }
  $1 == "KEY" && NF == 2 && $2 in key { emit("k" key[$2]); next }
  /^TEXT / {
   for (i = 6; i <= length($0); i++) {
    c = substr($0, i, 1)
    if (c ~ /^[A-Z]$/) emit("kshift-" tolower(c))
    else if (c ~ /^[0-9]$/) emit("k" c)
    else if (c == " ") emit("kspc")
    else exit 2
   }
   next
  }
  { exit 2 }
  END { printf "\n" }
 ' "$struct_case/KEYS"
}

struct_readback() {
 for name in NEWT.DBF NEWT.DBT; do
  mcopy -o -i "$media_volume" "::APPS/$name" "$dir/$name" || fail "$emulator CREATE did not write $name"
 done
 python3 "$src/tests/conformance/read_dbf.py" "$dir/NEWT.DBF" > "$dir/newt.txt"
 python3 "$src/tests/conformance/read_dbf.py" "$struct_case/exports/NEWT.DBF" > "$dir/newt.want"
 diff -u "$dir/newt.want" "$dir/newt.txt" || fail "$emulator CREATE wrote a different table"
 # Block 0 after its next-block word is real III+ buffer residue
 # (tests/test_ibase_forms_replay.c normalise); the rest must be equal.
 cmp -n 4 "$struct_case/exports/NEWT.DBT" "$dir/NEWT.DBT" &&
  cmp -i 512 "$struct_case/exports/NEWT.DBT" "$dir/NEWT.DBT" || fail "$emulator CREATE wrote a different memo file"
 checks=$((checks+2))
 suffix=.encoded
 if [ "$emulator" = qemu ]; then suffix=.ppm.screen; fi
 while IFS= read -r name; do
  if [ "$emulator" = bochs ]; then
   "$forms_bins/screen_tool" encode "$dir/struct-$name.screen" "$dir/struct-$name.encoded"
  fi
  "$forms_bins/screen_tool" compare "$struct_case/$name.screen" "$dir/struct-$name$suffix" ||
   fail "$emulator CREATE screen $name"
  checks=$((checks+1))
 done < "$struct_case/DUMPS"
 echo "ok $emulator: CREATE's pages, table and memo file match real III+"
}
