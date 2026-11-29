#!/bin/sh
# Compare the printed TPS-P-01 inputs with the confirmed exit-to-DOS capture.
set -eu
chapter=$1
capture=$2
printed=$(sed -n '/^\\begin{ProcSteps}/,/^\\end{ProcSteps}/s/.*\\type{\([^}]*\)}.*/\1/p' "$chapter" |
    sed 's/\\bs //g')
entered=$(sed -n 's/^[A-Z]:\\[^>]*>\(cls\|cd samples\|dir\)$/\1/p' "$capture" |
    tr '[:lower:]' '[:upper:]')
if [ "$printed" != "$entered" ] || [ -z "$entered" ]; then
    printf '%s\n' 'TPS-P-01 differs from the confirmed DOS commands.' >&2
    exit 1
fi
if sed -n '/^\\begin{ProcSteps}/,/^\\end{ProcSteps}/p' "$chapter" |
    grep -Eq 'date prompt|time prompt|Enter new (date|time)'; then
    printf '%s\n' 'TPS-P-01 asks for startup responses after leaving FLAIR.' >&2
    exit 1
fi
