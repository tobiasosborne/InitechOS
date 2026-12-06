# A pure insertion (a hunk with added lines and no removed ones) is located
# only by its context. One generic line a side ('{', 'return 1;') matches
# the next function of the same shape after drift, and patch --fuzz=0 then
# applies the mutant there (initech-fornr). Require three context lines on
# each side, the standard of the regenerated patches, except where the
# hunk meets the start or end of its file. Prints one line per short hunk.
function lines(path,   n, l) {
    if (path in count) return count[path]
    n = 0
    while ((getline l < path) > 0) n++
    close(path)
    return count[path] = n
}
function flush() {
    if (inh && added && !removed &&
        (lead < 3 && ostart > lead + 1 ||
         trail < 3 && ostart + olen - 1 != lines(target)))
        print hfile ": insertion at line " ostart " has " lead " context line(s) before and " trail " after; need 3"
    inh = 0
}
FNR == 1 { flush() }
/^--- / { flush(); target = $2; sub(/^a\//, "", target); next }
/^\+\+\+ / { flush(); next }
/^@@ / {
    flush(); inh = 1; hfile = FILENAME
    removed = added = lead = trail = 0
    n = split(substr($2, 2), o, ",")
    ostart = o[1] + 0; olen = n > 1 ? o[2] + 0 : 1
    next
}
inh && /^-/ { removed = 1; next }
inh && /^\+/ { added = 1; trail = 0; next }
inh && /^ / { if (added) trail++; else lead++; next }
END { flush() }
