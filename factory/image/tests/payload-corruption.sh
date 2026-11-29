#!/bin/sh
# A plausible C: inventory still fails if a shipped file differs from its source.
set -eu
cd "$(dirname "$0")/../../.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT HUP INT TERM
cp build/image/boot.img build/image/data.img "$work/"
printf 'incorrect payload\r\n' > "$work/wrong"
mcopy -o -i "$work/boot.img@@32256" "$work/wrong" ::HELLO.TXT
rc=0
sh factory/image/c-disk-check.sh "$work" > "$work/verdict" || rc=$?
[ "$rc" -eq 1 ] && grep -Fq 'FAIL c-disk: C:HELLO.TXT differs from build/system/installed/HELLO.TXT' "$work/verdict" ||
 { cat "$work/verdict"; echo 'Expected manifest payload rejection' >&2; exit 1; }
echo 'ok C: independent manifest rejects corrupt installed payload'
