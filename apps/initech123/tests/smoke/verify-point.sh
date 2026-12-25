#!/bin/sh
# The independent Lotus corpus reader is also the Initech 123 host oracle.
set -eu
disk=$1
out=$2
reader=${LOTUS123_DECOMP:-${INITECH_CORPUS:-$HOME/Projects}/lotus123-decomp}/tools/wk1_ref.py
# Grade the POINT formula from the worksheet saved by the booted journey.
mcopy -o -i "$disk" ::POINT.WK1 "$out.point.WK1"
python3 "$reader" "$out.point.WK1" > "$out.point.readback"
grep -F 'c0 r1 cached=-123.0 len=7 rpn: VAR(Ca0,Rr-1) NEG RETURN' "$out.point.readback"
