#!/bin/sh
# Replay every console screen of the named books on the shipped image
# (screens/replay.sh) and compare each with the screen the book prints.
# Usage, from the repository root: tests/screens.sh <out dir> <book> ...
# SCREENS_ONLY="name ..." replays only the screens of those names.
# The page prints every screen as it was captured. Two kinds of number are
# free in the comparison, and only there (initech-iub4r):
# - the running clock of a designer screen: the seconds depend on how fast the
#   machine under the emulator is;
# - on a screen of the installed disk (disk c or boot), DIR's bytes free, and
#   CHKDSK's bytes in hidden files, in user files and available: they move
#   whenever a shipped program changes size. A number must still stand there.
#   The practice and sample diskettes hold fixed files, so theirs are compared.
set -eu
out=$1
shift
bad=0 n=0
# same_text FILE DISK: the text to compare
same_text() {
    case $2 in
    c|c\|*|boot|boot\|*)
        sed -e 's/^\( *[0-9][0-9]* File(s) \) *[0-9][0-9]* bytes free$/\1 # bytes free/' \
            -e 's/^ *[0-9][0-9]* \(bytes in [0-9]* hidden files\)$/ # \1/' \
            -e 's/^ *[0-9][0-9]* \(bytes in [0-9]* user files\)$/ # \1/' \
            -e 's/^ *[0-9][0-9]* \(bytes available on disk\)$/ # \1/' "$1" ;;
    *)  sed '1s/  [01][0-9]:[0-5][0-9]:[0-5][0-9] [ap]m$/  hh:mm:ss/' "$1" ;;
    esac
}
for book do
    dir=manuals/books/$book/screens
    sh manuals/screens/replay.sh "$dir" "$out/$book" ${SCREENS_ONLY:-} || bad=1
    while IFS='|' read -r name marker disk; do
        case $name in ''|'#'*) continue ;; esac
        case " ${SCREENS_ONLY:-$name} " in *" $name "*) ;; *) continue ;; esac
        n=$((n + 1))
        same_text "$dir/$name.txt" "$disk" > "$out/$book/$name.book"
        same_text "$out/$book/$name.txt" "$disk" > "$out/$book/$name.image"
        if ! cmp -s "$out/$book/$name.book" "$out/$book/$name.image"; then
            printf 'Manuals: %s screen %s differs from the shipped image\n' "$book" "$name" >&2
            diff "$out/$book/$name.book" "$out/$book/$name.image" >&2 || :
            bad=1
        fi
    done < "$dir/SCREENS"
done
[ "$bad" -eq 0 ] || exit 1
printf 'manuals smoke: %s screens replayed on the shipped image, all equal\n' "$n"
