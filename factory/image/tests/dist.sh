#!/bin/sh
# GM item 8: the advertised start works from an unpacked distribution with no
# source checkout, no build tree and no make. Run exactly the start commands
# the shipped README gives, with stub emulators that record the disks they
# are handed and write to them as a guest would.
set -eu
root=$(CDPATH= cd -- "$(dirname "$0")/../../.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT HUP INT TERM
fail() { echo "FAIL dist: $*" >&2; exit 1; }
mkdir "$work/masters" "$work/bin"
# Bochs needs whole cylinders of 2 heads x 32 sectors.
head -c 65536 /dev/zero | tr '\0' 'C' > "$work/masters/boot.img"
head -c 32768 /dev/zero | tr '\0' 'A' > "$work/masters/data.img"
# One stand-in manual per book; the contents check reads the real PDFs
# when `make dist` runs.
for book in "$root"/manuals/books/*/; do
 book=$(basename "$book"); mkdir -p "$work/manuals/$book"
 echo "$book" > "$work/manuals/$book/main.pdf"
 [ ! -f "$root/manuals/books/$book/strip.tex" ] || echo "$book strip" > "$work/manuals/$book/strip.pdf"
done
sh "$root/factory/image/dist.sh" "$work/masters" "$work/dist" "$work/manuals" > /dev/null
# The tar is the same bytes on a second assembly.
sh "$root/factory/image/dist.sh" "$work/masters" "$work/dist2" "$work/manuals" > /dev/null
cmp "$work/dist/InitechOS.tar" "$work/dist2/InitechOS.tar" || fail "tar is not reproducible"
# What ships, and what the shipped README says about it.
sh "$root/factory/image/tests/dist-contents.sh" "$work/dist/InitechOS.tar" nopdf > /dev/null || fail "contents"
rm -rf "$work/manuals/flair-accessories"
if sh "$root/factory/image/dist.sh" "$work/masters" "$work/dist3" "$work/manuals" > /dev/null 2>&1; then fail "a missing manual was accepted"; fi

cat > "$work/bin/make" <<'STUB'
#!/bin/sh
echo "make $*" >> "$DIST_TEST/make-called"; exit 127
STUB
# Each stub records the sha256 of the disks it was given, then writes one
# byte into each, in place, as the guest would on a save.
cat > "$work/bin/qemu-system-i386" <<'STUB'
#!/bin/sh
set -eu
prev=
for arg do
 # A guest prints its trace on COM1; with -serial stdio that is the terminal.
 [ "$prev $arg" != '-serial stdio' ] || echo 'S1 JMP2 VBE-MODE s="A1: 4242"'
 prev=$arg
 case $arg in
  file=*,format=raw,index=0) boot=${arg#file=}; boot=${boot%,format=raw,index=0};;
  file=*,format=raw,index=1) data=${arg#file=}; data=${data%,format=raw,index=1};;
  base=*,clock=vm) echo "$arg" > "$DIST_TEST/rtc";;
 esac
done
printf '%s\n%s\n' "$boot" "$data" > "$DIST_TEST/disks"
cat "$boot" "$data" | sha256sum > "$DIST_TEST/seen"
printf Q | dd of="$boot" bs=1 seek=512 conv=notrunc 2>/dev/null
printf Q | dd of="$data" bs=1 seek=512 conv=notrunc 2>/dev/null
STUB
cat > "$work/bin/bochs" <<'STUB'
#!/bin/sh
set -eu
while [ "$1" != -f ]; do shift; done
rc=$2
[ "$3" = -rc ] && [ "$(cat "$4")" = c ]
boot=$(sed -n 's/^ata0-master: .*path="\([^"]*\)".*cylinders=2,.*/\1/p' "$rc")
data=$(sed -n 's/^ata0-slave: .*path="\([^"]*\)".*cylinders=1,.*/\1/p' "$rc")
sed -n 's/^clock: .*time0=\([0-9]*\).*/\1/p' "$rc" > "$DIST_TEST/rtc"
grep -qx 'megs: 8' "$rc"
printf '%s\n%s\n' "$boot" "$data" > "$DIST_TEST/disks"
cat "$boot" "$data" | sha256sum > "$DIST_TEST/seen"
printf B | dd of="$boot" bs=1 seek=1024 conv=notrunc 2>/dev/null
printf B | dd of="$data" bs=1 seek=1024 conv=notrunc 2>/dev/null
STUB
chmod +x "$work/bin/"*
export DIST_TEST="$work" PATH="$work/bin:$PATH"

unpack() {
 rm -rf "$work/$1"; mkdir "$work/$1"
 tar -C "$work/$1" -xf "$work/dist/InitechOS.tar"
 dir=$work/$1/InitechOS
 sha256sum "$dir/boot.img" "$dir/data.img" > "$work/$1.masters"
}
# The commands are taken from the README that ships in the distribution.
unpack fresh
grep -E '^sh start\.sh( |$)' "$dir/README.md" | sed 's/[[:space:]]*#.*//' > "$work/commands"
qemu_command=$(grep -xE 'sh start\.sh' "$work/commands") || fail "README gives no QEMU start command"
bochs_command=$(grep -xE 'sh start\.sh bochs' "$work/commands") || fail "README gives no Bochs start command"
start() {
 rm -f "$work/disks" "$work/seen" "$work/rtc"
 (cd "$1" && eval "$2") > "$work/terminal" || fail "$2 in $1"
 # The launcher prints nothing of the guest's in the user's terminal.
 [ ! -s "$work/terminal" ] || fail "$2 printed: $(head -c 80 "$work/terminal")"
}
expect_pair() {
 [ "$(cat "$work/disks")" = "$(printf '%s\n%s' "$1/user-disks/boot.img" "$1/user-disks/data.img")" ] ||
  fail "$2: the emulator was not given the working pair: $(cat "$work/disks")"
}
sum_of() { cat "$1" "$2" | sha256sum; }

# First QEMU start copies the masters; the guest's writes land in the pair.
start "$dir" "$qemu_command"
expect_pair "$dir" 'first QEMU start'
[ "$(cat "$work/seen")" = "$(sum_of "$work/masters/boot.img" "$work/masters/data.img")" ] || fail 'first start did not copy the masters'
[ "$(cat "$work/rtc")" = base=1992-03-01T09:00:00,clock=vm ] || fail 'QEMU clock'
after_qemu=$(sum_of "$dir/user-disks/boot.img" "$dir/user-disks/data.img")
# A cold restart under the other emulator sees exactly the QEMU session's writes.
start "$dir" "$bochs_command"
expect_pair "$dir" 'Bochs start after QEMU'
[ "$(cat "$work/seen")" = "$after_qemu" ] || fail 'Bochs did not receive the pair QEMU wrote'
[ "$(cat "$work/rtc")" = 699440400 ] || fail 'Bochs clock'
after_bochs=$(sum_of "$dir/user-disks/boot.img" "$dir/user-disks/data.img")
start "$dir" "$qemu_command"
[ "$(cat "$work/seen")" = "$after_bochs" ] || fail 'QEMU did not receive the pair Bochs wrote'
grep -q Q "$dir/user-disks/data.img" && grep -q B "$dir/user-disks/data.img" || fail 'A: saves from both emulators'
sha256sum -c --quiet "$work/fresh.masters" || fail 'a distribution disk was written'

# An existing working pair is used byte for byte, never replaced.
unpack existing
mkdir "$dir/user-disks"
head -c 65536 /dev/zero | tr '\0' 'u' > "$dir/user-disks/boot.img"
head -c 32768 /dev/zero | tr '\0' 'v' > "$dir/user-disks/data.img"
before=$(sum_of "$dir/user-disks/boot.img" "$dir/user-disks/data.img")
start "$dir" "$bochs_command"
expect_pair "$dir" 'existing pair'
[ "$(cat "$work/seen")" = "$before" ] || fail 'an existing pair was not used as it stood'
sha256sum -c --quiet "$work/existing.masters" || fail 'a distribution disk was written'
# An incomplete pair is refused without starting an emulator.
rm "$dir/user-disks/data.img"; rm -f "$work/disks"
if (cd "$dir" && eval "$qemu_command") 2> "$work/refusal"; then fail 'an incomplete pair was accepted'; fi
[ ! -e "$work/disks" ] && grep -q 'must contain a working pair' "$work/refusal" || fail 'incomplete pair refusal'

[ ! -e "$work/make-called" ] || fail "the start needed the source tree: $(cat "$work/make-called")"
echo 'ok dist: README start commands run from an unpacked distribution; pair kept across QEMU and Bochs; masters unchanged'
