# Source after changing to the project root. The caller provides run_emulator,
# its evidence directory (out) and, optionally, a running assertion count.
# Keep standalone and mutation probes in their original fail-fast order.
smoke_emulators() {
    if [ "${INITECH_FULL_SMOKE:-0}" != 1 ]; then
        for emulator do run_emulator "$emulator"; done
        return
    fi
    smoke_pids=
    for emulator do
        (
            checks=0
            run_emulator "$emulator"
            echo "$checks" > "$out/$emulator.checks"
        ) > "$out/$emulator.smoke-log" 2>&1 &
        smoke_pids="$smoke_pids $!:$emulator"
    done
    smoke_rc=0
    for smoke_job in $smoke_pids; do
        emulator=${smoke_job#*:}
        rc=0
        wait "${smoke_job%:*}" || rc=$?
        # An unreadable log fails this emulator, never the collector: the
        # remaining statuses must still be reported and waited for.
        if ! cat "$out/$emulator.smoke-log"; then
            echo "FAIL smoke: $0 $emulator log unreadable" >&2
            [ "$rc" -ne 0 ] || rc=1
        fi
        if [ "$rc" -ne 0 ]; then
            echo "FAIL smoke: $0 $emulator (exit $rc)" >&2
            if [ "$rc" -gt "$smoke_rc" ]; then smoke_rc=$rc; fi
        else
            smoke_count=$(cat "$out/$emulator.checks")
            checks=$((${checks:-0} + smoke_count))
        fi
    done
    # A caller that grades the finished emulators first sets
    # SMOKE_EMULATORS_DEFER=1 and exits with $smoke_rc itself.
    [ "${SMOKE_EMULATORS_DEFER:-0}" = 1 ] || return "$smoke_rc"
}
