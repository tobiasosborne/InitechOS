#!/bin/sh
# Two FAT12 volumes minted by mtools with \SUB first on each, so both SUB
# directories occupy the same physical cluster; disjoint payloads. After
# the binding runs with A: identities, mtools must find every A: change on
# A: and C: must differ from its original only by the one system-root NEWC.
set -eu
export SOURCE_DATE_EPOCH=699350400 TZ=UTC
bin=$1 w=$2
mkdir -p "$w"
for v in c a; do
 image=$w/$v.img
 if [ "$v" = c ]; then sectors=16384 spc=8 P=C; else sectors=2880 spc=1 P=A; fi
 truncate -s 0 "$image"; truncate -s $((sectors*512)) "$image"
 mformat -i "$image" -T "$sectors" -h 16 -s 63 -c "$spc" -N 0x19910330 ::
 mmd -i "$image" ::SUB
 printf '%s payload\r\n' "$P" > "$w/$v-file.txt"
 printf '%s gone\r\n' "$P" > "$w/$v-gone.txt"
 printf '%s only\r\n' "$P" > "$w/$v-only.txt"
 mcopy -i "$image" "$w/$v-file.txt" ::SUB/FILE.TXT
 mcopy -i "$image" "$w/$v-gone.txt" ::SUB/GONE.TXT
 # Each copy source carries its own date; DOS 3.30 COPY keeps it
 # (initech-byb7b).
 if [ "$v" = c ]; then stamp='1991-07-04 15:42'; out=OUTC; else stamp='1990-11-20 08:15'; out=OUTA; fi
 cp "$w/$v-file.txt" "$w/$v-dated.txt"
 touch -d "$stamp" "$w/$v-dated.txt"
 mcopy -i "$image" "$w/$v-file.txt" ::SUB/OUTA.TXT
 mcopy -i "$image" "$w/$v-file.txt" ::SUB/OUTC.TXT
 mcopy -o -m -i "$image" "$w/$v-dated.txt" "::SUB/$out.TXT"
 if [ "$v" = c ]; then
  truncate -s 1474560 "$w/big.dat"
  mcopy -i "$image" "$w/big.dat" ::SUB/BIG.DAT
 else
  mcopy -i "$image" "$w/$v-file.txt" ::SUB/BIG.DAT
 fi
 mcopy -i "$image" "$w/$v-only.txt" "::${P}ONLY.TXT"
 mmd -i "$image" ::TRASH
 origin=SUB
 if [ "$v" = c ]; then
  printf 'C source\n' > "$w/c-same"
 else
  mmd -i "$image" ::DATAIN
  printf 'A source payload\n' > "$w/a-same"
  origin=DATAIN
 fi
 mcopy -i "$image" "$w/$v-same" "::$origin/SAME.TXT"
 # Independent IDB1 header and 15 kind-5 records. The old Trash files
 # came from each root, and both roots use the same staged names.
 {
  printf 'IDB1\001\000\017\000'
  i=1; while [ "$i" -le 15 ]; do
   printf '\005\000\000\000OLD%02d.TXT\000\000\000\000\000\000\000\000\000\000\000' "$i"
   i=$((i+1))
  done
 } > "$w/$v-trash.db"
 i=1; while [ "$i" -le 15 ]; do
  old=$(printf 'OLD%02d.TXT' "$i")
  mcopy -i "$image" "$w/$v-same" "::TRASH/$old"
  i=$((i+1))
 done
 if [ "$v" = a ]; then mattrib -i "$image" +r ::TRASH/OLD01.TXT; fi
 mcopy -i "$image" "$w/$v-trash.db" ::DESKTOP.DB
 cp "$image" "$w/$v.before"
done
absent() { if mdir -i "$1" "::$2" >/dev/null 2>&1; then echo "FAIL $2 present on $1" >&2; exit 1; fi; }
# Replace must stage the predecessor even when DATA has never used Trash.
cp "$w/c.img" "$w/c-cold.img"
cp "$w/a.img" "$w/a-cold.img"
mdeltree -i "$w/a-cold.img" ::TRASH
mdel -i "$w/a-cold.img" ::DESKTOP.DB
mcopy -i "$w/a-cold.img" "$w/a-file.txt" ::SUB/SAME.TXT
"$bin" "$w/c-cold.img" "$w/a-cold.img" --cold-replace
cmp "$w/c.before" "$w/c-cold.img"
mtype -i "$w/a-cold.img" ::SUB/SAME.TXT | cmp "$w/a-same" -
mtype -i "$w/a-cold.img" ::TRASH/SAME.TXT | cmp "$w/a-file.txt" -
absent "$w/a-cold.img" DATAIN/SAME.TXT
# initech-9vq4r: the source deletion lands but reports an error and the
# readback fails. The file must be in exactly one place, intact.
cp "$w/c.img" "$w/c-late.img"
cp "$w/a.img" "$w/a-late.img"
"$bin" "$w/c-late.img" "$w/a-late.img" --late-write
cmp "$w/c.before" "$w/c-late.img"
mtype -i "$w/a-late.img" ::SUB/SAME.TXT | cmp "$w/a-same" -
absent "$w/a-late.img" DATAIN/SAME.TXT
fsck.fat -n "$w/a-late.img" >/dev/null
# initech-0oohc: Put Away's source deletion in \TRASH lands, reports an
# error and the readback fails. The file is back in the root only, intact.
cp "$w/c.img" "$w/c-away.img"
cp "$w/a.img" "$w/a-away.img"
"$bin" "$w/c-away.img" "$w/a-away.img" --late-put-away
cmp "$w/c.before" "$w/c-away.img"
mtype -i "$w/a-away.img" ::OLD02.TXT | cmp "$w/a-same" -
absent "$w/a-away.img" TRASH/OLD02.TXT
fsck.fat -n "$w/a-away.img" >/dev/null
"$bin" "$w/c.img" "$w/a.img"
# A: received every A: operation.
mdir -i "$w/a.img" ::NEWA >/dev/null
# New Folder carries the bound clock's 1 March 1992 9:00, as DOS MD would;
# not the zero stamp DIR lists as 0-00-80 12:00a (initech-peo39).
for e in "$(mdir -i "$w/a.img" :: | grep '^NEWA ')" \
         "$(mdir -i "$w/a.img" ::NEWA | grep '^\. ')"; do
 case $e in *'<DIR>'*' 1992-03-01   9:00'*) ;;
 *) echo "FAIL New Folder stamp: $e" >&2; exit 1;; esac
done
mtype -i "$w/a.img" ::SUB/NEW.TXT > "$w/a.new"
printf 'written on A\r\n' | cmp - "$w/a.new"
mtype -i "$w/a.img" ::SUB/AONLY.TXT | cmp "$w/a-only.txt" -
absent "$w/a.img" AONLY.TXT
absent "$w/a.img" SUB/GONE.TXT
mtype -i "$w/a.img" ::SUB/FILE.TXT | cmp "$w/a-file.txt" -
absent "$w/a.img" NEWC
# C: holds only its own NEWC; every C: payload is intact.
mdir -i "$w/c.img" ::NEWC >/dev/null
for f in NEWA SUB/AONLY.TXT SUB/NEW.TXT; do absent "$w/c.img" "$f"; done
mtype -i "$w/c.img" ::CONLY.TXT | cmp "$w/c-only.txt" -
mtype -i "$w/c.img" ::SUB/FILE.TXT | cmp "$w/c-file.txt" -
mtype -i "$w/c.img" ::SUB/GONE.TXT | cmp "$w/c-gone.txt" -
mtype -i "$w/c.img" ::SUB/SAME.TXT | cmp "$w/c-same" -
mtype -i "$w/a.img" ::DATAIN/SAME.TXT | cmp "$w/a-same" -
absent "$w/c.img" TRASH/OLD01.TXT
absent "$w/a.img" TRASH/OLD02.TXT
mtype -i "$w/a.img" ::TRASH/OLD01.TXT | cmp "$w/a-same" -
for v in c a; do
 mtype -i "$w/$v.img" ::SUB/OUTA.TXT | cmp "$w/a-file.txt" -
 mtype -i "$w/$v.img" ::SUB/OUTC.TXT | cmp "$w/c-file.txt" -
 if mdir -b -a -i "$w/$v.img" ::SUB | grep -F 'FLCOPY.'; then
  echo "FAIL stage left on $v" >&2
  exit 1
 fi
 fsck.fat -n "$w/$v.img" >/dev/null
done
# A copy keeps its source's date and time (initech-byb7b).
for e in "a OUTC 1991-07-04 15:42" "c OUTA 1990-11-20 8:15"; do
 set -- $e
 case $(mdir -i "$w/$1.img" ::SUB | grep "^$2 ") in *" $3 "*" $4"*) ;;
 *) echo "FAIL $2.TXT on $1 is not dated $3 $4: $(mdir -i "$w/$1.img" ::SUB | grep "^$2 ")" >&2; exit 1;; esac
done
mtype -i "$w/a.img" ::SUB/BIG.DAT | cmp "$w/a-file.txt" -
mtype -i "$w/c.img" ::SUB/BIG.DAT | cmp "$w/big.dat" -
echo "ok Finder binding: named operations, per-volume Trash and copies in both directions"
