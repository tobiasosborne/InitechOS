set -eu
. factory/testlib/shell-checks.sh
build/test_native || fail "test-native: build/test_native failed"
ok
summary
