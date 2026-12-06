#!/bin/sh
# Compare the Finder menu commands a FLAIR book registers (main.cmds,
# FINDER>menu>item>key>state) with the Finder's menus in the product
# source, flair/desktop/finder_menu.c: the same menu, item and key, no
# more and no fewer.
# Usage: tests/finder-menus.sh <build dir> <book> ...
set -eu
build=$1
shift
top=$(dirname "$0")/../..
src=$top/flair/desktop/finder_menu.c
want=$(mktemp) got=$(mktemp)
trap 'rm -f "$want" "$got"' EXIT
awk '
    /finder_file_items\[\]/ { m = "File" } /finder_edit_items\[\]/ { m = "Edit" }
    /finder_view_items\[\]/ { m = "View" } /finder_special_items\[\]/ { m = "Special" }
    /finder_apple_items\[\]/ { m = "" }
    m != "" {
        s = $0
        while (match(s, /ITEM\("[^"]*",[^,)]*/)) {
            t = substr(s, RSTART + 6, RLENGTH - 6); s = substr(s, RSTART + RLENGTH)
            i = index(t, "\","); name = substr(t, 1, i - 1); k = substr(t, i + 2)
            if (k ~ /^\047.\047$/) k = substr(k, 2, 1); else k = "-"
            print m ">" name ">" k
        }
    }
    /^};/ { m = "" }' "$src" | sort -u > "$want"
[ -s "$want" ] || { echo "finder-menus: no items read from $src" >&2; exit 1; }
bad=0
for book do
    grep '^FINDER>' "$build/$book/main.cmds" | cut -d'|' -f1 | cut -d'>' -f2-4 | sort -u > "$got"
    if ! cmp -s "$want" "$got"; then
        printf 'Manuals: %s Finder menus differ from flair/desktop/finder_menu.c (< product, > book)\n' "$book" >&2
        diff "$want" "$got" >&2 || :
        bad=1
    fi
done
[ "$bad" -eq 0 ] || exit 1
printf 'manuals: Finder menus of %s agree with the product\n' "$*"
