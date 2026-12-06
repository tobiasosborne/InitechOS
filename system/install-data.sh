#!/bin/sh
# Factory input installer, run from the source root on a fresh FAT data image.
# The factory owns volume creation and final deterministic FAT timestamps.
set -eu
image=${1:?formatted data-volume image required}
manifest=${2:-system/data-volume.list}
# A line is a built file and its attributes (A, or H for hidden), or "-",
# a folder name and D: a folder in the root, made where it stands in the
# list. A file may go into a folder listed above it (FOLDER/NAME).
awk '
 /^#/ || NF==0 {next}
 NF!=3 || $2 ~ /(^\/|\.\.|\\|\/$)/ || $3 !~ /^[AHD]$/ {bad=1}
 ($3=="D") != ($1=="-") || ($1!="-" && $1 !~ /^build\//) {bad=1}
 n=split(toupper($2),part,"/") {if (n>2 || (n==2 && ($3=="D" || !(part[1] in dirs)))) bad=1}
 $3=="D" {dirs[toupper($2)]=1}
 seen[toupper($2)]++ {bad=1}
 END {exit bad}' "$manifest" || { echo 'Invalid data-volume manifest' >&2; exit 2; }
while read -r source destination attributes; do
 case $source in ''|\#*) continue;; esac
 if [ "$attributes" = D ]; then mmd -i "$image" "::$destination"; continue; fi
 test -f "$source"
 mcopy -o -i "$image" "$source" "::$destination"
 mattrib -i "$image" +a -h -s -r "::$destination"
 case $attributes in H) mattrib -i "$image" +h "::$destination";; esac
done < "$manifest"
