set -eu
. factory/testlib/shell-checks.sh
sh kernel/tests/disk/truncate.sh host build/truncate || fail "test-fat-truncate-host: kernel/tests/disk/truncate.sh failed"
ok
summary
