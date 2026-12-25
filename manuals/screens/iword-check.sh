#!/bin/sh
# Replay one InitechWord book. Run from the repository root after building
# the manuals and the image, with BOOK OUT as before.
set -eu
exec sh manuals/tests/iword-screens.sh build/manuals "$2" "$1"
