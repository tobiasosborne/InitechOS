set -eu
. factory/testlib/shell-checks.sh
sh kernel/tests/disk/partition.sh host build || fail "test-fat-partition: kernel/tests/disk/partition.sh failed"
ok
summary
