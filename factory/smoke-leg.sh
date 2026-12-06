#!/bin/sh
# Run one top smoke leg and report its wall time: smoke-leg.sh NAME CMD...
name=$1; shift
start=$(date +%s)
rc=0
"$@" || rc=$?
echo "SMOKE-LEG $name $(($(date +%s)-start))s exit $rc"
exit "$rc"
