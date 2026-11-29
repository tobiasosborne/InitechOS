# Render the menu order from the independent release projection.
BEGIN { FS = "\t" }
$1 != menu {
    if (NR > 1) print "\\par"
    menu = $1
    print "\\SideHead{" (menu == "/" ? "Main menu" : menu) "}"
}
{
    printf "%s\\texttt{%s}", $1 == previous ? "\\quad " : "", $2
    previous = $1
}
END { print "\\par" }
