#!/bin/sh
# speaker-events against a real Bochs PIT log (ECHO ^G on the product
# image, initech-5beoa) and against square waves written here by hand.
set -eu
cd "$(dirname "$0")/.."
tool=$1
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT HUP INT TERM
fail() { echo "FAIL speaker-events: $*" >&2; exit 1; }
# AT BIOS divisor 0533h (1331): 1193182 / 1331 = 896 Hz.
[ "$("$tool" bochs tests/fixtures/speaker/bochs-bel.log)" = "$(printf 'beep 896 Hz\nbeeps 1')" ] || fail 'captured BEL'
# The channel 0 programming before it must not count; a gate without the
# data bit, or the data bit without the gate, is silent.
printf '%s\n' '1d[PIT   ] write to port 0x0061, value = 0x21' '2d[PIT   ] write to port 0x0061, value = 0x22' > "$work/silent.log"
[ "$("$tool" bochs "$work/silent.log")" = 'beeps 0' ] || fail 'half-open gate counted'
# Two beeps at different counts, one written low byte only.
cat tests/fixtures/speaker/bochs-bel.log > "$work/two.log"
printf '%s\n' '3d[PIT   ] write to port 0x0043, value = 0x96' '4d[PIT   ] write to port 0x0042, value = 0xc8' \
 '5d[PIT   ] write to port 0x0061, value = 0x03' > "$work/two.add"
cat "$work/two.add" >> "$work/two.log"
[ "$("$tool" bochs "$work/two.log")" = "$(printf 'beep 896 Hz\nbeep 5966 Hz\nbeeps 2')" ] || fail 'second beep'

# A 16-bit stereo PCM file of N periods of 49 frames (24 high, 25 low) at
# 44100 Hz: 900 Hz.
square() {
 periods=$1 out=$2
 : > "$out.data"
 i=0
 while [ $i -lt 24 ]; do printf '\000\100\000\100' >> "$out.period"; i=$((i+1)); done
 i=0; while [ $i -lt 25 ]; do printf '\000\300\000\300' >> "$out.period"; i=$((i+1)); done
 i=0; while [ $i -lt "$periods" ]; do cat "$out.period" >> "$out.data"; i=$((i+1)); done
 bytes=$(wc -c < "$out.data")
 le32() { printf "\\$(printf %03o $(($1 & 255)))\\$(printf %03o $(($1 >> 8 & 255)))\\$(printf %03o $(($1 >> 16 & 255)))\\$(printf %03o $(($1 >> 24 & 255)))"; }
 { printf RIFF; le32 $((bytes + 36)); printf 'WAVEfmt '; le32 16
   printf '\001\000\002\000'; le32 44100; le32 176400; printf '\004\000\020\000'
   printf data; le32 "$bytes"; cat "$out.data"; } > "$out"
}
square 450 "$work/beep.wav"
# Zero crossings count one edge fewer than the periods give: 899 or 900.
case $("$tool" wav "$work/beep.wav") in 'sound 500 ms 899 Hz'|'sound 500 ms 900 Hz') ;; *) fail "square wave: $("$tool" wav "$work/beep.wav")";; esac
# A bell cut short when the harness quits: 31 periods, about 34 ms. Pitch
# from the first to the last crossing, not over the whole capture (which
# reads 885 Hz here, 2026-12-06: the QEMU bell read 890 Hz over 70 ms).
square 31 "$work/short.wav"
[ "$("$tool" wav "$work/short.wav")" = 'sound 34 ms 900 Hz' ] || fail "short square wave: $("$tool" wav "$work/short.wav")"
: > "$work/empty.wav"
[ "$("$tool" wav "$work/empty.wav")" = 'sound 0 ms 0 Hz' ] || fail 'silent run'
if printf 'RIFX' > "$work/bad.wav" && "$tool" wav "$work/bad.wav" 2>/dev/null; then fail 'non-WAVE accepted'; fi
echo 'ok speaker-events: captured BEL, gate halves, two counts, square wave, short wave, silence'
