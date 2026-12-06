#!/bin/sh
# Operator delivery ruling: frame data on ATA A:, DESKTOP.DB hidden like a
# Macintosh volume database. mtools is the independent FAT reader. The
# still's first Drive A icon is a folder, "MD Data" (goldens/frame
# transcription DRA.ICON1): a folder MDDATA, ahead of the files in the
# directory so that the Finder shows it first (operator, 2026-12-06,
# goldens/frame README O10). The still's Drive A window shows that folder
# and one document, LEDGER.TXT, and nothing else: MICHAEL.CFG is inside
# MDDATA.
set -eu
export LC_ALL=C
root=$(cd "$(dirname "$0")/../.." && pwd)
checks=0
check() {
 message=$1; shift
 checks=$((checks+1))
 if ! "$@"; then
  echo "FAIL data volume: $message" >&2
  echo "INITECH_CHECKS $checks failures=1"
  exit 1
 fi
}
w=$(mktemp -d)
trap 'rm -rf "$w"' EXIT HUP INT TERM
case ${1:-} in
 --fixture)
  installer=${2:-$root/system/install-data.sh}
  manifest=${3:-$root/system/data-volume.list}
  check 'data-volume installer exists' test -f "$installer"
  data=$w/data.img
  truncate -s 1474560 "$data"
  mformat -i "$data" -f 1440 -N 0x494e4941 -v DATA ::
  (cd "$root" && sh "$installer" "$data" "$manifest")
  ;;
 *) data=${1:-${SYSTEM_DATA_IMAGE:-$root/build/image/data.img}};;
esac
check 'DATA volume label' sh -c 'mlabel -i "$1" -s :: | grep -Eq "is DATA[[:space:]]*$"' sh "$data"
# A failed directory read is an infrastructure error, never absence evidence.
mdir -b -i "$data" ::/ > "$w/visible"
mdir -a -b -i "$data" ::/ > "$w/all"
printf '%s\n' DESKTOP.DB LEDGER.TXT MDDATA/ | LC_ALL=C sort > "$w/expected"
sed 's|^::/||' "$w/all" | LC_ALL=C sort > "$w/actual"
check 'data image root holds exactly DESKTOP.DB, the MDDATA folder and LEDGER.TXT' cmp "$w/expected" "$w/actual"
check 'MDDATA comes before the files the Finder shows' sh -c 'sed "s|^::/||" "$1" | grep -v "^DESKTOP.DB$" | head -n 1 | grep -qx "MDDATA/"' sh "$w/all"
mdir -a -b -i "$data" ::/MDDATA > "$w/folder"
check 'MDDATA holds exactly MICHAEL.CFG' test "$(sed 's|^::/||' "$w/folder")" = MDDATA/MICHAEL.CFG
check 'normal listing omits DESKTOP.DB' test "$(awk '/DESKTOP[.]DB$/ {n++} END {print n+0}' "$w/visible")" = 0
check 'hidden listing includes exactly one DESKTOP.DB' test "$(awk '/DESKTOP[.]DB$/ {n++} END {print n+0}' "$w/all")" = 1
mattrib -i "$data" ::DESKTOP.DB > "$w/attributes"
check 'DESKTOP.DB has the hidden attribute' awk '{for(i=1;i<NF;i++)if($i=="H")found=1} END {exit !found}' "$w/attributes"
for name in DESKTOP.DB LEDGER.TXT MDDATA/MICHAEL.CFG; do
 base=${name##*/}
 check "$name is installed" mcopy -i "$data" "::$name" "$w/$base"
 case $name in
  DESKTOP.DB) source=$root/flair/desktop/data/DESKTOP.DB;;
  *) source=$root/apps/initechcalc/data/$base;;
 esac
 check "$name matches its owner source bytes" cmp "$source" "$w/$base"
done
echo "INITECH_CHECKS $checks failures=0"
