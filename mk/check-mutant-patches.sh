#!/bin/sh
# Usage: check-mutant-patches.sh TOP COMPONENT OUT MAKE PATCH...
# Every patch must apply exactly (fuzz 0). A patch graded by the shared
# runner (factory/testlib/run-mutants.sh) must also still build: the
# runner reports "BUILD FAILED (not a kill)" and the certificate goes red
# (initech-bs9mk). Building all of them is far over the tier 0 budget, so
# only patches that the change in this tree could have broken are built:
# the patch file itself, or a file it patches, differs from the merge base
# with origin/main (committed, uncommitted or untracked). They are built
# the runner's way (component copy, patch, test-build with the patch's
# '# test:' selection) in up to MUTANT_BUILD_JOBS (8) parallel chains.
set -eu
top=$1 component=$2 out=$3 make_cmd=$4
shift 4
failed=0
built=
for patch_file do
    case $component/$patch_file in
        # factory/testlib/tests/host-mutants.sh copies this into its generated
        # component. The runner's baseline make test checks it there.
        factory/mutants/host/assertion.patch) continue ;;
        # The factory gate and emulator runners apply to a whole-tree copy.
        factory/*) patch_root=$top ;;
        # Component runners apply to component copies. Use the current
        # directory so the same check works in an isolated baseline.
        *) patch_root=. ;;
    esac
    if ! result=$(patch --dry-run --batch --forward --fuzz=0 -p1 -d "$patch_root" < "$patch_file" 2>&1); then
        printf 'FAIL stale mutant patch: %s/%s\n%s\n' "$component" "$patch_file" "$result" >&2
        failed=1
        continue
    fi
    # The shared runner grades mutants/*.patch (DOS: <command>/mutants/*.patch).
    # factory, boot and system grade theirs with their own runners.
    case $component/$patch_file in
        factory/*|boot/*|system/*) ;;
        dos/*/mutants/*/*|*/mutants/*/*) ;;
        *) built="$built $patch_file" ;;
    esac
done
[ "$failed" -eq 0 ] || exit 1
[ -n "$built" ] || exit 0

# Only in the checked-out tree: not in a mutation runner's copy, and not
# when git cannot name what changed.
[ -z "${INITECH_MUTANT_BUILD:-}" ] || exit 0
[ "$(pwd -P)" = "$(cd "$top/$component" 2>/dev/null && pwd -P)" ] || exit 0
[ "$(git -C "$top" rev-parse --show-toplevel 2>/dev/null)" = "$(cd "$top" && pwd -P)" ] || exit 0
base=$(git -C "$top" merge-base HEAD origin/main 2>/dev/null) ||
    base=$(git -C "$top" rev-parse HEAD 2>/dev/null) || exit 0
changed=$out/mutant-builds.changed
mkdir -p "$out"
{ git -C "$top" diff --name-only "$base" -- "$component"
  git -C "$top" ls-files --others --exclude-standard -- "$component"; } | sort -u > "$changed"
[ -s "$changed" ] || exit 0

# Files a patch touches, as repository paths (patch -p1 from this directory).
targets() {
    sed -n 's/^\(---\|+++\) \([^	 ]*\).*/\2/p' "$1" | grep -v '^/dev/null$' |
        sed "s|^[^/]*/|$component/|" | sort -u
}
selected=
for patch_file in $built; do
    if grep -qxF "$component/${patch_file#./}" "$changed" ||
        targets "$patch_file" | grep -qxF -f - "$changed"; then
        selected="$selected $patch_file"
    fi
done
[ -n "$selected" ] || exit 0

scratch=$out/mutant-builds
rm -rf "$scratch"
jobs=${MUTANT_BUILD_JOBS:-8}
case $jobs in ''|*[!0-9]*|0) echo 'FAIL: MUTANT_BUILD_JOBS must be a positive integer' >&2; exit 1 ;; esac
# One patch after another in each chain: a copy of the component that keeps
# its objects (source times preserved) and is restored after each patch.
chain() {
    copy=$scratch/chain-$1
    mkdir -p "$copy/component"
    cp -pR . "$copy/component/"
    : > "$copy/failed"
    while read -r patch_file; do
        log=$copy/$(basename "$patch_file" .patch).log
        selection=$(sed -n 's/^# test: //p' "$patch_file")
        if ! patch --batch --fuzz=0 -p1 -d "$copy/component" < "$patch_file" > "$log" 2>&1; then
            printf 'FAIL mutant patch does not apply to a copy: %s/%s (%s)\n' "$component" "$patch_file" "$log" >&2
            echo "$patch_file" >> "$copy/failed"
        elif ! INITECH_MUTANT_BUILD=1 INITECH_MUTANT_SELECTION="$selection" \
            "$make_cmd" --no-print-directory -C "$copy/component" \
            TOP="$top" OUT="$copy/build" test-build >> "$log" 2>&1; then
            printf 'FAIL mutant patch applies but no longer builds: %s/%s (%s)\n' "$component" "$patch_file" "$log" >&2
            grep -E 'error:|Error:|Fatal:' "$log" | head -n 8 >&2 || tail -n 8 "$log" >&2
            echo "$patch_file" >> "$copy/failed"
        fi
        # Each patched file back from the tree, newer than every object
        # built from the patched text, so the next build recompiles it.
        targets "$patch_file" | sed "s|^$component/||" | while read -r f; do
            rm -f "$copy/component/$f" "$copy/component/$f.orig" "$copy/component/$f.rej"
            [ ! -e "$f" ] || { cp "$f" "$copy/component/$f"; touch "$copy/component/$f"; }
        done
    done
}
start=$(date +%s)
n=0
mkdir -p "$scratch"
for patch_file in $selected; do
    echo "$patch_file" >> "$scratch/list-$((n % jobs))"
    n=$((n+1))
done
for list in "$scratch"/list-*; do
    chain "${list##*-}" < "$list" &
done
wait
cat "$scratch"/chain-*/failed > "$scratch/failed"
echo "$component: $n changed mutant patches built in $(($(date +%s)-start))s"
[ -s "$scratch/failed" ] || { rm -rf "$scratch"; exit 0; }
exit 1
