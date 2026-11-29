# Common primitives; scripts emit a trace rather than controlling a second boot.
# Both frontends stop injection on missing W progress. The journey Bochs
# frontend adds serial waits over the unchanged common RFB transport.
inject() { printf '%s,' "$1"; }
expect_marker() {
    printf '%s\n' "$1" >> "$markers"
}
await_marker() {
    expect_marker "$1"
    inject "W$1"
}
capture() {
    if [ "$emulator" = qemu ]; then inject "D$out/$1.ppm"; fi
}
# Press and hold the mouse button where the pointer is, wait for the app's
# MARKER (or a 500 ms settle when none is given), capture NAME while still
# held (QEMU), then release (initech-8l4kp: a held key's pressed face).
hold_capture() {
    inject l1
    if [ -n "${2:-}" ]; then await_marker "$2"; else inject w500; fi
    capture "$1"
    inject l0
}
# Boot pointer starts at (320,240); APPS is the first folder in the working
# volume. The imported full-name layout uses 128-pixel columns; the reviewed
# ordinary APPS geometry puts its first icon's pointer anchor at (112,102).
# Finder File > Open opens the selected desktop disk (Users Guide V6.0,
# p.186). Acknowledging the single selection removes the inter-click deadline.
# Other component journeys append their own volume-open wait to open_disk.
open_disk='m100:-98,m100:-98,m80:0,l1,l0,WFINDER-ICON-SELECT name=INITECH,kctrl-o'
open_volume() {
    inject "$open_disk"
    expect_marker 'FINDER-ICON-SELECT name=INITECH'
    await_marker FINDER-OPEN-VOLUME
}
# The installed AUTOEXEC leaves COMMAND at the C: prompt.
start_flair() {
    inject 'kf,kl,ka,ki,kr,kret'
    await_marker FLAIR-LIVE-READY
}
# Open the folder by name too. The following movements only park the pointer;
# they never choose a filesystem entry or depend on the icon's rectangle.
open_apps='kup,ka,kp,kp,ks,kctrl-o,m-100:8,m-100:8,m-100:8,m-100:8,m-100:8,m-10:-2'
exit_desktop='m58:-92,l1,m0:95,l0'
move_by() {
    move_x=$1 move_y=$2
    while [ "$move_x" -ne 0 ] || [ "$move_y" -ne 0 ]; do
        step_x=$move_x step_y=$move_y
        [ "$step_x" -le 100 ] || step_x=100
        [ "$step_x" -ge -100 ] || step_x=-100
        [ "$step_y" -le 100 ] || step_y=100
        [ "$step_y" -ge -100 ] || step_y=-100
        inject "m$step_x:$step_y"
        move_x=$((move_x-step_x)) move_y=$((move_y-step_y))
    done
}
launch_app() {
    count=$(printf '%s\n' "$app_entries" | awk -F/ -v app="$1" '$NF==app {n++} END{print n+0}')
    [ "$count" -eq 1 ] || fail "APPS must contain exactly one $1"
    app_dx=0 app_dy=0
    # fw_key explicitly clears type-ahead on Up, then selects and scrolls
    # a full filename into view. Full spelling distinguishes 123.EXE/123.MNU.
    # Keyboard selection reaches offscreen rows without moving the pointer.
    # Every prefix of a real name matches, and the Finder acknowledges each
    # with FINDER-WIN-SELECT once model and context agree (flair/desktop
    # README). The name is typed at the ordinary key pace (waiting between
    # keys would let the guest's one-second type-ahead window lapse), then
    # one acknowledgement per typed key is required and the line after them
    # must name the full file before Open: a type-ahead reset under load
    # leaves acknowledgements missing and fails here, never opening whatever
    # happened to be selected (initech-nylrt). Up may or may not acknowledge;
    # with N waits for N keys the name is checked on the last key's line
    # either way.
    app_keys=$(printf '%s\n' "$1" | tr 'A-Z' 'a-z' | fold -w1 |
      while IFS= read -r key; do
       case $key in .) key=dot;; [a-z0-9]) ;; *) exit 1;; esac
       printf 'k%s,' "$key"
      done)
    expect_select=$(printf '%s\n' "$1" | fold -w1 | wc -l)
    acks= i=0
    while [ "$i" -lt "$expect_select" ]; do
     acks="${acks}WFINDER-WIN-SELECT win=,"; expect_marker 'FINDER-WIN-SELECT win='; i=$((i+1))
    done
    expect_marker "name=$1 count=1"
    inject "kup,${app_keys}${acks}Wname=$1 count=1,kctrl-o"
    # Optional second argument is the app registration name when it differs.
    await_marker "FLAIR-DISPATCH app=${2:-${1%.EXE}}"
}
restore_pointer() { move_by "$((-app_dx))" "$((-app_dy))"; }
