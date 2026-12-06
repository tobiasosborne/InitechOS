set -eu
. factory/testlib/shell-checks.sh
printf ">>> test-config-fuzz: CONFIG.SYS parser generative fuzzer over seeds %s..%s (no overflow / no crash / clamp / lenient)\n" "1" "${CONFIG_SEEDS}"
build/test_config_sys_fuzz --sweep 1 "${CONFIG_SEEDS}" --ops 24 \
	|| fail "test-config-fuzz: a seed broke an invariant (replay above) -- root-cause it"
ok
printf ">>> test-config-fuzz: green\n"
summary
