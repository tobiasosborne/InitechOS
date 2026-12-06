set -eu
. factory/testlib/shell-checks.sh
build/test_partition --spec kernel/tests/data/mbr_partition_contract.json || fail "test-partition-spec: build/test_partition failed"
ok
summary
