#!/bin/sh
# Apple Macintosh System Software User's Guide V6.0 pp. 59, 85:
# dragging a selected icon moves or copies the group. Grade the files
# with mtools after the operating system has flushed them to disk.
set -eu
export LC_ALL=C TZ=UTC INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1
out=$(mktemp -d "$PWD/build/finder-group.XXXXXX")
fail() { echo "FAIL Finder group drop: $* ($out)" >&2; exit 1; }
. factory/desktop-trace.sh
printf 'Alpha source\r\n' > "$out/ALPHA.TXT"
printf 'Beta source\r\n' > "$out/BETA.TXT"
printf 'Previous Beta\r\n' > "$out/previous"
printf 'Gamma source\r\n' > "$out/GAMMA.TXT"
# Dated sources: a copy keeps its source's date (DOS 3.30 COPY; initech-byb7b).
touch -d '1992-03-14 10:30' "$out/ALPHA.TXT" "$out/BETA.TXT"
printf 'Delta source\r\n' > "$out/DELTA.TXT"
markers=/dev/null

run() {
    export DESKTOP_SERIAL="$out/$name.serial"
    if [ "$emulator" = bochs ]; then
        driver=build/factory/desktop-bochs
        set -- --keys "${trace%,}" --rtc-time0 699440400
    else
        driver=build/factory/qemu_harness
        set -- --mouse "${trace%,}" --boot-rw
    fi
    "$driver" --disk "$boot" --disk2 "$data" "$@" --keys-after SHELL-READY \
        --timeout-ms 50000 --expect FLAIR-EXIT-TO-DOS --quit-after FLAIR-EXIT-TO-DOS \
        --name "$name" --out "$out" > "$out/$name.stdout" 2> "$out/$name.report" ||
        fail "$name boot or gesture"
    grep -F 'triple_fault=0' "$out/$name.report" >/dev/null || fail "$name CPU fault"
    if [ "$emulator" = bochs ]; then
        boot=$(sed -n 's/^\[bochs\] private_boot=//p' "$out/$name.report")
        [ -f "$boot" ] || fail "$name missing boot clone"
    fi
}
read_back() {
    mcopy -o -i "$1" "::$2" "$out/readback" || fail "$name missing $2"
    cmp "$3" "$out/readback" || fail "$name wrong bytes in $2"
}
absent() {
    if mdir -i "$1" "::$2" >/dev/null 2>&1; then fail "$name unexpected $2"; fi
}
enter_flair() {
    inject 'kf,kl,ka,ki,kr,kret'
    await_marker FLAIR-LIVE-READY
}
exit_flair() {
    inject "$exit_desktop"
    await_marker FINDER-EXIT-DOS-ALERT
    inject kret
}

if [ "$#" -eq 0 ]; then set -- trash copy folder conflict locked copy-conflict copy-folder; fi
for emulator in ${FINDER_GROUP_EMULATORS:-qemu bochs}; do
 for mode in "$@"; do
  name=$emulator-$mode
  boot=$out/$name-boot.img
  data=$out/$name-data.img
  cp build/image/boot.img "$boot"
  truncate -s 1474560 "$data"
  mformat -i "$data" -f 1440 -v GROUP ::
  for file in ALPHA.TXT BETA.TXT; do mcopy -m -i "$data" "$out/$file" ::; done
  case $mode in
    folder|conflict) mmd -i "$data" ::TARGET ;;
  esac
  case $mode in
    conflict) mcopy -i "$data" "$out/previous" ::TARGET/BETA.TXT ;;
    copy-conflict) mcopy -i "$boot@@32256" "$out/previous" ::BETA.TXT ;;
    locked) mattrib -i "$data" +r ::BETA.TXT ;;
    copy-folder)
      # A folder in the group copies whole, subfolder included
      # (initech-fwbru).
      mmd -i "$data" ::DOCS ::DOCS/SUB
      mcopy -i "$data" "$out/GAMMA.TXT" ::DOCS/
      mcopy -i "$data" "$out/DELTA.TXT" ::DOCS/SUB/
      ;;
  esac
  trace=$(
    enter_flair
    move_by 280 -132
    inject 'l1,l0,kctrl-o'; await_marker 'drive=A'
    case $mode in
      folder|conflict)
        inject ka; await_marker 'name=ALPHA.TXT count=1'
        inject kshift-right; await_marker 'name=BETA.TXT count=2'
        ;;
      copy-folder) inject kctrl-a; await_marker 'FINDER-SELECT-ALL win=0 n=3' ;;
      *) inject kctrl-a; await_marker 'FINDER-SELECT-ALL win=0 n=2' ;;
    esac
    # Drive A's first sprite is centered near (90,82).
    move_by -510 -26
    inject l1
    case $mode in
      trash|locked) move_by 510 338; inject l0 ;;
      copy|copy-conflict|copy-folder) move_by 510 -38; inject l0 ;;
      folder|conflict) move_by 0 52; inject l0 ;;
    esac
    case $mode in
      trash) await_marker 'FINDER-TRASH name=ALPHA.TXT'; move_by -488 -318 ;;
      copy) await_marker 'FINDER-COPY name=ALPHA.TXT'; move_by -488 58 ;;
      copy-folder)
        await_marker 'FINDER-COPY-FOLDER name=SUB'
        await_marker 'FINDER-COPY name=DOCS'; move_by -488 58 ;;
      folder) await_marker 'FINDER-MOVE name=ALPHA.TXT'; move_by 22 -32 ;;
      conflict) await_marker 'FINDER-ALERT reason=group-drop'; inject kret; move_by 22 -32 ;;
      locked) await_marker 'FINDER-ALERT reason=group-drop'; inject kret; move_by -488 -318 ;;
      copy-conflict) await_marker 'FINDER-ALERT reason=group-drop'; inject kret; move_by -488 58 ;;
    esac
    exit_flair
  )
  run
  for file in ALPHA.TXT BETA.TXT; do
    case $mode in
      trash) read_back "$data" "TRASH/$file" "$out/$file"; absent "$data" "$file" ;;
      copy|copy-folder) read_back "$boot@@32256" "$file" "$out/$file"; read_back "$data" "$file" "$out/$file" ;;
      folder) read_back "$data" "TARGET/$file" "$out/$file"; absent "$data" "$file" ;;
      conflict|locked|copy-conflict) read_back "$data" "$file" "$out/$file" ;;
    esac
  done
  if [ "$mode" = conflict ]; then
    absent "$data" TARGET/ALPHA.TXT
    read_back "$data" TARGET/BETA.TXT "$out/previous"
  fi
  if [ "$mode" = copy ]; then
    for file in ALPHA BETA; do
      case $(mdir -i "$boot@@32256" "::$file.TXT" | grep "^$file ") in
        *' 1992-03-14 '*' 10:30'*) ;;
        *) fail "$name $file.TXT copy is not dated 1992-03-14 10:30" ;;
      esac
    done
  fi
  if [ "$mode" = copy-folder ]; then
    read_back "$boot@@32256" DOCS/GAMMA.TXT "$out/GAMMA.TXT"
    read_back "$boot@@32256" DOCS/SUB/DELTA.TXT "$out/DELTA.TXT"
    read_back "$data" DOCS/SUB/DELTA.TXT "$out/DELTA.TXT"
  fi
  if [ "$mode" = copy-conflict ]; then
    absent "$boot@@32256" ALPHA.TXT
    read_back "$boot@@32256" BETA.TXT "$out/previous"
  fi
  if [ "$mode" = locked ] && mdir -i "$data" ::TRASH >/dev/null 2>&1; then
    absent "$data" TRASH/ALPHA.TXT
    absent "$data" TRASH/BETA.TXT
  fi
  if [ "$mode" = trash ]; then
    name=$name-restore
    cp "$boot" "$out/$name-boot.img"
    cp "$data" "$out/$name-data.img"
    boot=$out/$name-boot.img
    data=$out/$name-data.img
    trace=$(
        enter_flair
        move_by 280 180
        inject 'l1,l0,kctrl-o'; await_marker 'FINDER-OPEN-TRASH win=0'
        inject kctrl-a; await_marker 'FINDER-SELECT-ALL win=0 n=2'
        inject kctrl-y; await_marker 'FINDER-PUT-AWAY n=2'
        move_by -488 -318
        exit_flair
    )
    run
    for file in ALPHA.TXT BETA.TXT; do
        read_back "$data" "$file" "$out/$file"
        absent "$data" "TRASH/$file"
    done
  fi
  echo "ok Finder group drop $name ($out)"
 done
done
