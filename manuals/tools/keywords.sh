#!/bin/sh
# Extract the reserved-word spellings recognized by the Pascal lexer.
set -eu
words=$(sed -n "/^function KeywordKind(/,/^end;/s/^ *\(else \)\{0,1\}if Text = '\([a-z][a-z]*\)' then KeywordKind := Tk[A-Za-z][A-Za-z]*$/\2/p" "$1")
test -n "$words"
printf '\\def\\TurboKeywordList{%s}\n' "$(printf '%s\n' "$words" | paste -sd, -)"
