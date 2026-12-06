set -eu
. factory/testlib/shell-checks.sh
build/test_ansi_bridge || fail "test-ansi-bridge: build/test_ansi_bridge failed"
ok
printf ">>> test-ansi-bridge: green\n"
summary
