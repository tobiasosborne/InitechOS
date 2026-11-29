#!/bin/sh
set -eu
capture=$1 actual=$2 out=$3
transcript() {
    tr -d '\r' < "$1" |
        sed -n '/^ECHO-BEGIN$/,/^ECHO-END$/{ /^$/d; s/^[A-Z]:\\>/X:\\>/; p; }'
}
transcript "$capture" > "$out/echo.expected"
transcript "$actual" > "$out/echo.actual"
grep -qx ECHO-END "$out/echo.expected"
diff -u "$out/echo.expected" "$out/echo.actual"
