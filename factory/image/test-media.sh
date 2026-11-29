# Source from the repository root in a test driver using set -e.
# media_prepare ATTACHMENT OUT [IMAGE_DIR [BOOT_OVERRIDE]] copies the product.
media_prepare() {
 media_dir=$(mktemp -d "$2/media.XXXXXX") || return 2
 media_boot=$media_dir/master.img
 media_work=$media_boot@@32256
 media_data=
 cp "${4:-${3:-build/image}/boot.img}" "$media_boot" || return 2
 case $1 in
  with-data) media_data=$media_dir/slave.img
   cp "${3:-build/image}/data.img" "$media_data" || return 2;;
  alone) ;;
  *) echo "Unknown ATA attachment: $1" >&2; return 2;;
 esac
}

# media_run EMULATOR DRIVER [driver options]; caller owns stdout/stderr.
media_run() (
 emulator=$1 driver=$2; shift 2
 [ -z "$media_data" ] || set -- --disk2 "$media_data" "$@"
 case $emulator in
  qemu) set -- --boot-rw "$@";;
  bochs) ;;
  *) echo "Unknown emulator: $emulator" >&2; exit 2;;
 esac
 exec "$driver" --disk "$media_boot" "$@"
)

# media_readback EMULATOR REPORT. Bochs publishes its written master path.
media_readback() {
 case $1 in
  qemu) media_written=$media_boot;;
  bochs) media_written=$(sed -n 's/^\[bochs\] private_boot=//p' "$2");;
  *) echo "Unknown emulator: $1" >&2; return 2;;
 esac
 media_volume=$media_dir/system.fat
 media_extract "$media_written" "$media_volume"
}

# A raw FAT partition works with both mtools and fsck.fat.
media_extract() {
 [ -f "$1" ] || { echo 'Missing written master' >&2; return 2; }
 dd if="$1" of="$2" bs=512 skip=63 count=16384 status=none || return 2
 [ "$(wc -c < "$2")" -eq 8388608 ] || { echo 'Short system partition' >&2; return 2; }
}
