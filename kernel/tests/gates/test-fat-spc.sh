set -eu
. factory/testlib/shell-checks.sh
sh kernel/tests/disk/fat_spc.sh build/test_fat_spc || fail "test-fat-spc: kernel/tests/disk/fat_spc.sh failed"
ok
summary
