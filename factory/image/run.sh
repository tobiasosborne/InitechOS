#!/bin/sh
# GM item 8. `make run` and `make run-bochs` from a source checkout: build
# the masters on the first start, then hand over to the same launcher the
# distribution ships (factory/image/start.sh), with the working pair kept
# in user-disks/ at the top of the checkout.
set -eu

# The recursive make recipe is entered even in these GNU make modes.
case ${MAKEFLAGS%% *} in *[nqt]*) exit 0 ;; esac
make_cmd=$1
launcher=$2

# Hold the checkout lock across the first image build; start.sh takes the
# same lock again before it copies or attaches the pair.
exec 9<.
flock -n 9 || { echo 'InitechOS: a session is already running in this directory.' >&2; exit 1; }
if [ ! -e user-disks ] && [ ! -L user-disks ]; then
    "$make_cmd" image
fi
export INITECH_MASTERS="$PWD/build/image" INITECH_HOME="$PWD"
# From the source files, the guest's serial trace goes to the terminal.
export INITECH_SERIAL="${INITECH_SERIAL:-stdio}"
case "$launcher" in
    run)
        mkdir -p build
        exec sh factory/image/start.sh qemu -d int,guest_errors,cpu_reset -D build/qemu.log
        ;;
    run-bochs)
        exec sh factory/image/start.sh bochs
        ;;
esac
echo "run.sh: unknown launcher $launcher" >&2
exit 2
