#!/bin/sh
# Exercise actual coordinator; expensive product stages are controlled successes.
set -eu
root=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT HUP INT TERM
export TMPDIR=$work
mkdir -p "$work/bin"
cat > "$work/bin/make" <<'MAKE'
#!/bin/sh
case "$*" in
 '--no-print-directory -C a mutants') exec /usr/bin/make "$@";;
 '-s --no-print-directory -f - cert-origins') exec /usr/bin/make "$@";;
 '-s dependencies') printf 'a: b\nb: c\nc:\n';;
 '-s host-registry')
 case $CASE in test-only|test-only-noreceipt) printf 'a:\nb:\nc:\nd:\n';; *) printf 'a:\nb:\nc:\n';; esac;;
 '-C turbo selfhost ddc'|'-C turbo selfhost')
 if [ "$CASE" = overlap ]; then
  touch "$CERT_PEERS/selfhost"
  timeout 5 sh -c 'until [ -f "$1/mutants" ]; do sleep 0.05; done' sh "$CERT_PEERS"
 fi;;
 *test)
 case $CASE in
 subset) echo "registered 3, run 1; elapsed 0s"; echo "SUBSET GREEN (not ALL GREEN)";;
 no-receipt) echo "ALL GREEN";;
 missing-host) echo "a: 1 tests, 0 failures"; echo "b: 1 tests, 0 failures"; echo "registered 3, run 3; elapsed 0s"; echo "ALL GREEN";;
 # A component tested at the top but not built or boarded (manuals, initech-gsqgw).
 test-only) printf "a: 1 tests, 0 failures\nb: 1 tests, 0 failures\nc: 1 tests, 0 failures\nd: 1 tests, 0 failures\nregistered 4, run 4; elapsed 0s\nALL GREEN\n";;
 test-only-noreceipt) printf "a: 1 tests, 0 failures\nb: 1 tests, 0 failures\nc: 1 tests, 0 failures\nregistered 4, run 4; elapsed 0s\nALL GREEN\n";;
 *) printf "a: 1 tests, 0 failures\nb: 1 tests, 0 failures\nc: 1 tests, 0 failures\nregistered 3, run 3; elapsed 0s\nALL GREEN\n";;
 esac;;
 status)
 if [ "$CASE" = overlap ]; then touch "$CERT_PEERS/status"; fi
 case $CASE in
 red) printf 'a: imported\nb: red\nc: imported\n';;
 host-green) printf 'a: imported\nb: host-green\nc: imported\n';;
 missing) printf 'a: imported\nc: imported\n';;
 duplicate) printf 'a: imported\nb: imported\nb: imported\nc: imported\n';;
 unknown) printf 'a: imported\nb: imported\nc: imported\nd: imported\n';;
 empty) :;;
 malformed) printf 'a: imported\nb: pending\nc: imported\n';;
 *) printf 'a: imported\nb: imported\nc: imported\n';;
 esac;;
esac
MAKE
cat > "$work/bin/git" <<'GIT'
#!/bin/sh
case $1 in
 rev-parse) echo fixture;;
 status)
 case $CASE in
 git-error) echo 'fatal: injected git status error' >&2; exit 128;;
 git-dirty) echo ' M tracked.c';;
 esac;;
esac
GIT
chmod +x "$work/bin/"*
for strict in 0 1; do
 for name in green test-only overlap red host-green missing duplicate unknown empty malformed pending subset no-receipt missing-host test-only-noreceipt git-error git-dirty; do
  dir=$work/$strict-$name
  mkdir -p "$dir/factory/testlib" "$dir/a/mutants"
  cp "$root/factory/cert.sh" "$root/factory/mutants.sh" "$dir/factory/"
  cp "$root/factory/testlib/"*.awk "$root/factory/testlib/snapshot.sh" "$dir/factory/testlib/"
  : > "$dir/a/mutants/active.patch"
  printf '.PHONY: mutants\nmutants:\n\t@echo "INITECH_MUTANT_KILLED a/mutants/active.patch"\n\t@echo "a: 1 mutants, 1 killed, 0 survived, 0 errors"\n' > "$dir/a/Makefile"
  if [ "$name" = overlap ]; then
   printf '%s\n' 'mutants: wait-for-peers' 'wait-for-peers:' \
    '	@touch "$$CERT_PEERS/mutants"' \
    '	@timeout 5 sh -c '\''until [ -f "$$1/selfhost" ] && [ -f "$$1/status" ]; do sleep 0.05; done'\'' sh "$$CERT_PEERS"' >> "$dir/a/Makefile"
  fi
  if [ "$name" = pending ]; then
   mkdir -p "$dir/a/mutants/pending"; : > "$dir/a/mutants/pending/later.patch"
  fi
  rc=0
  (cd "$dir" && PATH="$work/bin:$PATH" CASE=$name CERT_PEERS="$dir" CERT_STRICT=$strict sh factory/cert.sh) > "$dir/log" 2>&1 || rc=$?
  if [ "$name" = green ] || [ "$name" = overlap ] || [ "$name" = test-only ]; then
   [ "$rc" -eq 0 ] || { cat "$dir/log"; exit 1; }
   grep -q 'status: PASS' "$dir/log"
  elif [ "$name" = git-error ] || [ "$name" = git-dirty ]; then
   [ "$rc" -ne 0 ] && grep -q 'tracked-files: FAIL' "$dir/log" && grep -q 'status: PASS' "$dir/log" && grep -q 'clean-test: PASS' "$dir/log" || { echo "FAIL cert accepted $name strict=$strict"; cat "$dir/log"; exit 1; }
  elif [ "$name" = subset ] || [ "$name" = no-receipt ] || [ "$name" = missing-host ] || [ "$name" = test-only-noreceipt ]; then
   [ "$rc" -ne 0 ] && grep -q "clean-test: FAIL" "$dir/log" && grep -q "status: PASS" "$dir/log" || { cat "$dir/log"; exit 1; }
  elif [ "$name" = pending ]; then
   [ "$rc" -ne 0 ] && grep -q "mutants: INCOMPLETE" "$dir/log" && grep -q "status: PASS" "$dir/log" || { cat "$dir/log"; exit 1; }
  else
   [ "$rc" -ne 0 ] && grep -q 'status: FAIL' "$dir/log" || { echo "FAIL cert accepted $name strict=$strict"; cat "$dir/log"; exit 1; }
  fi
  echo "ok cert $name strict=$strict"
 done
done
# Loosened budgets from the shell or the make command line are refused before
# any stage runs (review F5); the exported defaults are accepted above.
# Every assignment form GNU make accepts in MAKEFLAGS counts (initech-jgo5k).
for loose in 'TEST_BUDGET_S=600' 'TEST_TIMEOUT_S=60' 'TESTS=one' 'MAKEFLAGS= -- TEST_BUDGET_S=600' \
  'MAKEFLAGS= -- TEST_BUDGET_S:=600' 'MAKEFLAGS= -- TEST_TIMEOUT_S:=600' 'MAKEFLAGS= -- TESTS::=one' \
  'MAKEFLAGS= -- TEST_BUDGET_S+=600' 'MAKEFLAGS=j4 -- TEST_TIMEOUT_S?=600'; do
 dir=$work/loose
 rm -rf "$dir"; mkdir -p "$dir/factory"
 cp "$root/factory/cert.sh" "$dir/factory/"
 rc=0
 (cd "$dir" && env PATH="$work/bin:$PATH" CASE=green "$loose" sh factory/cert.sh) > "$dir/log" 2>&1 || rc=$?
 if [ "$rc" -ne 0 ] && grep -q '^FAIL cert: .*certify with the components' "$dir/log" && ! grep -q 'cert: clean-test' "$dir/log"; then
  echo "ok cert refuses $loose"
 else echo "FAIL cert accepted loosened $loose"; cat "$dir/log"; exit 1; fi
done
