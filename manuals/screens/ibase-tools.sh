#!/bin/sh
# ibase-tools.sh -- build the InitechBase replay tools and mint the Sample
# Programs and Utilities diskette.
# Usage, from the repository root: ibase-tools.sh <work dir>
# Writes <work dir>/ibase_replay (tools/ibase_replay.c over the shipped
# dot-prompt loop and the host PAL of apps/initechbase),
# <work dir>/ibase_sample_disk (tools/ibase_sample_disk.c) and the diskette's
# files in <work dir>/disk (examples/initechbase/disk/MANIFEST).
set -eu
work=$1
b=apps/initechbase
cc=${CC:-cc}
mkdir -p "$work"
$cc -O1 -D_POSIX_C_SOURCE=200809L -DFLOW_MAX_REGISTRY=1 -DFLOW_MEMVAR_ARENA=6000 \
    -I$b/include -o "$work/ibase_replay" manuals/tools/ibase_replay.c $b/ibase_main.c \
    $b/cmd/workarea.c $b/cmd/nav.c $b/cmd/flow.c $b/cmd/query.c $b/cmd/mutate.c \
    $b/cmd/set.c $b/cmd/proc.c $b/cmd/report.c $b/fs/dbf.c $b/fs/dbt.c $b/fs/ndx.c \
    $b/core/eval.c $b/core/parse.c $b/core/lex.c $b/core/value.c $b/core/rt.c \
    $b/core/fn_builtins.c $b/pal/pal_host.c
$cc -O1 -D_POSIX_C_SOURCE=200809L -I$b/include -o "$work/ibase_sample_disk" \
    manuals/tools/ibase_sample_disk.c $b/fs/dbf.c $b/fs/dbt.c $b/fs/ndx.c \
    $b/core/value.c $b/core/rt.c $b/pal/pal_host.c
rm -rf "$work/disk"
mkdir -p "$work/disk"
"$work/ibase_sample_disk" manuals/examples/initechbase/disk "$work/disk" > /dev/null
