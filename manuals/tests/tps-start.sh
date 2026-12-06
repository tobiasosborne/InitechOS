#!/bin/sh
# Compare the commands TPS-P-01 prints with the commands typed before the
# program in the replayed start screen (screens/firststart.keys; make smoke
# proves that screen on the shipped image).
set -eu
chapter=$1
keys=$2
printed=$(sed -n '/^\\begin{ProcSteps}/,/^\\end{ProcSteps}/s/.*\\type{\([^}]*\)}.*/\1/p' "$chapter" |
    sed 's/\\bs /\\/g')
entered=$(printf '%b' "$(cat "$keys")" | sed '/TPSREP/,$d')
if [ "$printed" != "$entered" ] || [ -z "$entered" ]; then
    printf '%s\n' 'TPS-P-01 differs from the commands of the replayed start screen.' >&2
    exit 1
fi
if sed -n '/^\\begin{ProcSteps}/,/^\\end{ProcSteps}/p' "$chapter" |
    grep -Eq 'date prompt|time prompt|Enter new (date|time)'; then
    printf '%s\n' 'TPS-P-01 asks for startup responses after leaving FLAIR.' >&2
    exit 1
fi
