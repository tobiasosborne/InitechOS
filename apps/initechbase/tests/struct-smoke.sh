# Sourced by tests/smoke/run.sh after tests/forms-smoke.sh. The structure
# editor in the booted product: the keys of the real III+ captures
# struct-s01-create (CREATE NEWT) and struct-s09-copyall (MODIFY STRUCTURE
# of CLIENTS, CITY renamed TOWN, every field copied) are typed at the dot
# prompt the forms journey leaves, every page is compared with the capture,
# the files are compared with what real III+ wrote, and
# tests/write-safety/reopen.sh hands the tables to genuine III+
# (GOLDEN-MASTER item 5: real dBASE III+ opens them). Last come the keys and
# pages of forms-h01-menus: HELP's main menu from the installed HELP.DBS, then
# forms-s13-format-edit: CREATE SCREEN and an EDIT through the format it saves.
# They run on QEMU only: with them the Bochs journey passes its time limit. So does
# forms-a03-list, which works ASSIST's menus and lists and runs its LIST; the
# clock's row is left out, as the capture's clock stands still. Then CREATE VIEW saves
# the one open file (forms-vd42-one-file), and CREATE QUERY makes, shows and
# saves a condition on it (forms-qd54-smoke).
struct_case=$src/tests/xbase_prog_diff/screen-mint/struct-s01-create
struct_modify=$src/tests/xbase_prog_diff/screen-mint/struct-s09-copyall
help_case=$src/tests/xbase_prog_diff/screen-mint/forms-h01-menus
builder_case=$src/tests/xbase_prog_diff/screen-mint/forms-s13-format-edit
assist_case=$src/tests/xbase_prog_diff/screen-mint/forms-a03-list
view_case=$src/tests/xbase_prog_diff/screen-mint/forms-vd42-one-file
query_case=$src/tests/xbase_prog_diff/screen-mint/forms-qd54-smoke

struct_prepare() {
 mcopy -o -i "$media_work" "$struct_modify/SETUP/CLIENTS.DBF" "$assist_case/SETUP/FORM.DBF" \
  "$assist_case/SETUP/FORM.DBT" ::APPS/
}

# struct_keys CASE PREFIX [full]: the capture's keys up to its QUIT, dumps
# named PREFIX-<dump>; with full, Bochs waits as long as QEMU.
struct_keys() {
 LC_ALL=C awk -v emulator="$emulator" -v dir="$dir" -v prefix="$2" -v full="${3-}" '
  function emit(token) { printf "%s%s", separator, token; separator = "," }
  BEGIN { key["ENTER"] = "ret"; key["CTRL-END"] = "ctrl-end"; key["DOWN"] = "down"; key["CTRL-Y"] = "ctrl-y"
   key["UP"] = "up"; key["LEFT"] = "left"; key["RIGHT"] = "right"; key["ESC"] = "esc"; key["SPACE"] = "spc"; key["F10"] = "f10" }
  /^#/ { next }
  $0 == "TEXT QUIT" { exit }
  # Bochs settles each T dump on its own (empty keyboard ring, stable
  # page); its waits stay short to fit the journey in the session timeout,
  # except where a command reads the disk before the page is dumped.
  # Those are host time: on a busy machine the single tick time ended between
  # the last record listed and the prompt, and that page held still.
  $1 == "WAIT" && NF == 2 { emit("w" (NR == 1 ? 1000 : emulator != "bochs" ? 55 * $2 : full == "" ? 100 : 110 * $2)); next }
  $1 == "DUMP" && NF == 2 {
   if (emulator == "qemu") emit("D" dir "/" prefix "-" $2 ".ppm")
   else {
    # Two equal pages 100 ms apart are no proof under load: the machine may
    # be between the last row of LIST and the prompt.
    if (full != "") emit("w1000")
    emit("T" prefix "-" $2)
   }
   next
  }
  $1 == "KEY" && NF == 2 && $2 in key { emit("k" key[$2]); next }
  /^TEXT / {
   for (i = 6; i <= length($0); i++) {
    c = substr($0, i, 1)
    if (c ~ /^[A-Z]$/) emit("kshift-" tolower(c))
    else if (c ~ /^[0-9a-z]$/) emit("k" c)
    else if (c == " ") emit("kspc")
    else exit 2
   }
   next
  }
  { exit 2 }
  END { printf "\n" }
 ' "$1/KEYS"
}

struct_trace() {
 struct_create=$(struct_keys "$struct_case" struct) &&
  struct_alter=$(struct_keys "$struct_modify" modify full) || return 1
 printf '%s,%s' "$struct_create" "$struct_alter"
 if [ "$emulator" = qemu ]; then
  # The capture has no database open; close CLIENTS first.
  help_menus=$(struct_keys "$help_case" help) || return 1
  builder=$(struct_keys "$builder_case" builder) || return 1
  printf ',ku,ks,ke,kret,%s,%s' "$help_menus" "$builder"
  assist_menus=$(struct_keys "$assist_case" assist) || return 1
  # SET SCOR OFF, USE FORM
  printf ',ks,ke,kt,kspc,ks,kc,ko,kr,kspc,ko,kf,kf,kret,ku,ks,ke,kspc,kf,ko,kr,km,kret,%s' "$assist_menus"
  # GO TOP, after ASSIST's LIST
  view=$(struct_keys "$view_case" view) || return 1
  printf ',kg,ko,kspc,kt,ko,kp,kret,%s' "$view"
  query=$(struct_keys "$query_case" query) || return 1
  printf ',%s' "$query"
 fi
 printf '\n'
}

# struct_screens CASE PREFIX WHAT
struct_screens() {
 suffix=.encoded
 if [ "$emulator" = qemu ]; then suffix=.ppm.screen; fi
 while IFS= read -r name; do
  if [ "$emulator" = bochs ]; then
   "$forms_bins/screen_tool" encode "$dir/$2-$name.screen" "$dir/$2-$name.encoded"
  fi
  "$forms_bins/screen_tool" compare "$1/$name.screen" "$dir/$2-$name$suffix" ||
   fail "$emulator $3 screen $name"
  checks=$((checks+1))
 done < "$1/DUMPS"
}

# struct_clocked CASE PREFIX WHAT: the pages without the clock's row.
struct_clocked() {
 while IFS= read -r name; do
  sed '3d;29d' "$1/$name.screen" > "$dir/$2-want.txt"
  sed '3d;29d' "$dir/$2-$name.ppm.screen" | diff "$dir/$2-want.txt" - > "$dir/$2-$name.diff" ||
   fail "$emulator $3 screen $name"
  checks=$((checks+1))
 done < "$1/DUMPS"
}

# struct_table NAME CASE WHAT: the file through the independent reader.
struct_table() {
 mcopy -o -i "$media_volume" "::APPS/$1" "$dir/$1" || fail "$emulator $3 did not write $1"
 python3 "$src/tests/conformance/read_dbf.py" "$dir/$1" > "$dir/$1.txt"
 python3 "$src/tests/conformance/read_dbf.py" "$2/exports/$1" > "$dir/$1.want"
 diff -u "$dir/$1.want" "$dir/$1.txt" || fail "$emulator $3 wrote a different $1"
 checks=$((checks+1))
}

struct_readback() {
 struct_table NEWT.DBF "$struct_case" CREATE
 mcopy -o -i "$media_volume" ::APPS/NEWT.DBT "$dir/NEWT.DBT" || fail "$emulator CREATE did not write NEWT.DBT"
 # Block 0 after its next-block word is real III+ buffer residue
 # (tests/test_ibase_forms_replay.c normalise); the rest must be equal.
 cmp -n 4 "$struct_case/exports/NEWT.DBT" "$dir/NEWT.DBT" &&
  cmp -i 512 "$struct_case/exports/NEWT.DBT" "$dir/NEWT.DBT" || fail "$emulator CREATE wrote a different memo file"
 checks=$((checks+1))
 struct_screens "$struct_case" struct CREATE
 struct_table CLIENTS.DBF "$struct_modify" 'MODIFY STRUCTURE'
 struct_table CLIENTS.BAK "$struct_modify" 'MODIFY STRUCTURE'
 struct_screens "$struct_modify" modify 'MODIFY STRUCTURE'
 echo "ok $emulator: CREATE's and MODIFY STRUCTURE's pages and files match real III+"
 [ "$emulator" = qemu ] || return 0
 struct_screens "$help_case" help HELP
 echo "ok $emulator: HELP's menus match real III+"
 # The builder's own pages carry the clock; the page after Save and EDIT's do not.
 for name in c d; do
  "$forms_bins/screen_tool" compare "$builder_case/$name.screen" "$dir/builder-$name.ppm.screen" ||
   fail "$emulator CREATE SCREEN screen $name"
 done
 mcopy -o -i "$media_volume" ::APPS/N1.FMT ::APPS/N1.SCR "$dir/" || fail "$emulator CREATE SCREEN did not write its files"
 cmp "$builder_case/exports/N1.FMT" "$dir/N1.FMT" || fail "$emulator CREATE SCREEN wrote a different N1.FMT"
 checks=$((checks+3))
 echo "ok $emulator: CREATE SCREEN's format file and the EDIT through it match real III+"
 struct_clocked "$assist_case" assist ASSIST
 echo "ok $emulator: ASSIST's menus, lists and LIST match real III+"
 struct_clocked "$view_case" view 'CREATE VIEW'
 mcopy -o -i "$media_volume" ::APPS/V1.VUE "$dir/" || fail "$emulator CREATE VIEW did not write V1.VUE"
 cmp "$view_case/exports/V1.VUE" "$dir/V1.VUE" || fail "$emulator CREATE VIEW wrote a different V1.VUE"
 checks=$((checks+1))
 echo "ok $emulator: CREATE VIEW's pages and file match real III+"
 struct_clocked "$query_case" query 'CREATE QUERY'
 mcopy -o -i "$media_volume" ::APPS/Q1.QRY "$dir/" || fail "$emulator CREATE QUERY did not write Q1.QRY"
 cmp "$query_case/exports/Q1.QRY" "$dir/Q1.QRY" || fail "$emulator CREATE QUERY wrote a different Q1.QRY"
 checks=$((checks+1))
 echo "ok $emulator: CREATE QUERY's pages and file match real III+"
}
