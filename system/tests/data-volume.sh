#!/bin/sh
# Operator delivery ruling: frame data on ATA A:, DESKTOP.DB hidden like a
# Macintosh volume database. mtools is the independent FAT reader.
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
printf '%s\n' DESKTOP.DB LEDGER.TXT MICHAEL.CFG | LC_ALL=C sort > "$w/expected"
sed 's|^::/||' "$w/all" | LC_ALL=C sort > "$w/actual"
check 'data image contains exactly the three frame inputs' cmp "$w/expected" "$w/actual"
check 'normal listing omits DESKTOP.DB' test "$(awk '/DESKTOP[.]DB$/ {n++} END {print n+0}' "$w/visible")" = 0
check 'hidden listing includes exactly one DESKTOP.DB' test "$(awk '/DESKTOP[.]DB$/ {n++} END {print n+0}' "$w/all")" = 1
mattrib -i "$data" ::DESKTOP.DB > "$w/attributes"
check 'DESKTOP.DB has the hidden attribute' awk '{for(i=1;i<NF;i++)if($i=="H")found=1} END {exit !found}' "$w/attributes"
for name in DESKTOP.DB LEDGER.TXT MICHAEL.CFG; do
 check "$name is installed" mcopy -i "$data" "::$name" "$w/$name"
 case $name in
  DESKTOP.DB) source=$root/flair/desktop/data/DESKTOP.DB;;
  *) source=$root/apps/initechcalc/data/$name;;
 esac
 check "$name matches its owner source bytes" cmp "$source" "$w/$name"
done
echo "INITECH_CHECKS $checks failures=0"
