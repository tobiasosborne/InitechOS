#!/bin/sh
# Ground truth from genuine III+ 1.1 on DOS 3.30, phase 4 audit, and the
# README's frozen omission list (initech-y29t4-omissions, see its README).
set -eu
bins=$1
work=$bins/work/audit-captures
mkdir -p "$work"
count=0
fail=0
for directory in tests/audit-captures/initech-*/; do
    fixture=${directory%/}
    id=${fixture##*/}
    case_dir=$work/$id
    (cd "$fixture" && sha256sum --quiet -c SHA256SUMS)
    mkdir -p "$case_dir"
    rm -rf "$case_dir"/*
    # A fixture may hold a subdirectory the program names (initech-benum).
    cp -R "$fixture"/* "$case_dir/"
    set -- "$case_dir"
    if [ -f "$fixture/PRINTER.REF" ]; then set -- "$@" printer; fi
    if [ "$id" = initech-60hn-unavailable ]; then set -- "$@" no-printer; fi
    keys=/dev/null
    if [ -f "$fixture/KEYS.BIN" ]; then keys=$fixture/KEYS.BIN; fi
    # KEYS.CON: the keys were typed at the console, which offers recovery.
    if [ -f "$fixture/KEYS.CON" ]; then keys=$fixture/KEYS.CON; set -- "$@" console; fi
    # DISKFREE: the free bytes genuine DOS reported on the capture disk.
    free=16777216
    if [ -f "$fixture/DISKFREE" ]; then free=$(cat "$fixture/DISKFREE"); fi
    IBASE_FREE_BYTES=$free "$bins/conformance_host" "$@" < "$keys" > "$case_dir/console.txt" 2>&1
    count=$((count + 1))
    # NAME.DBF.REF is the genuine table after the run. Both sides go through
    # the independent reader, which ignores the header date and reserved bytes.
    tables=0
    for table in "$fixture"/*.DBF.REF; do
        [ -f "$table" ] || continue
        name=${table##*/}
        name=${name%.REF}
        # DOS names ignore case; the host mount keeps a rewritten file's
        # typed spelling (tests/w2_host.c), so find the table either way.
        out=$case_dir/$name
        for candidate in "$case_dir"/*; do
            [ ! -f "$out" ] || break
            base=${candidate##*/}
            [ ${#base} -eq ${#name} ] || continue
            if [ "$(printf '%s' "$base" | tr a-z A-Z)" = "$name" ]; then
                out=$candidate
            fi
        done
        # Equal bytes need no reader.
        if cmp -s "$table" "$out"; then
            :
        elif python3 -I tests/conformance/read_dbf.py "$table" > "$case_dir/$name.ref.json" &&
            python3 -I tests/conformance/read_dbf.py "$out" > "$case_dir/$name.json" &&
            cmp "$case_dir/$name.ref.json" "$case_dir/$name.json"; then
            :
        else
            tables=$((tables + 1))
        fi
    done
    # REF/NAME is a file the run writes, compared byte for byte.
    for file in "$fixture"/REF/*; do
        [ ! -f "$file" ] || cmp "$file" "$case_dir/${file##*/}" || tables=$((tables + 1))
    done
    if [ "$tables" -eq 0 ] &&
        { [ ! -f "$fixture/TRACE.REF" ] || cmp "$fixture/TRACE.REF" "$case_dir/TRACE.TXT"; } &&
        { [ -f "$fixture/TRACE.REF" ] || ls "$fixture"/*.DBF.REF > /dev/null 2>&1; } &&
        { [ ! -f "$fixture/PRINTER.REF" ] || cmp "$fixture/PRINTER.REF" "$case_dir/PRINTER.OUT"; }; then
        printf 'GREEN %s reference transcript\n' "$id"
    else
        printf 'FAIL %s reference transcript\n' "$id"
        fail=$((fail + 1))
    fi
done
printf 'INITECH_CHECKS %s failures=%s\n' "$count" "$fail"
test "$count" -gt 0 && test "$fail" -eq 0
