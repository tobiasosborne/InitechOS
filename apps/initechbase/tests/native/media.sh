# The ordinary oracle uses the installed pair. Only a target mutation or
# grader control supplies replacement binaries for its private C: disk.
. "$root/factory/image/test-media.sh"
native_media_prepare() {
 media_prepare staged alone "$out" "$root/build/image" || fail 'cannot stage installed C:'
 case $# in
  0) ;;
  2)
   mcopy -o -i "$media_work" "$1" ::APPS/INITBASE.EXE || fail 'cannot install probe EXE'
   mcopy -o -i "$media_work" "$2" ::APPS/INITBASE.OVL || fail 'cannot install probe OVL' ;;
  *) fail 'expected both probe binaries' ;;
 esac
}
