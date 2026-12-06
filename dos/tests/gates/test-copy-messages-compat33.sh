# COPY/REN diagnostics against genuine MS-DOS 3.30 (initech-kmcjj).
# The capture typed each command at the B> prompt on a cleared screen.
set -eu
check_suite=copy-messages
. dos/tests/assertions.sh
ref=dos/command/tests/dos33/reference/copy-messages
: > build/expected
for s in "$ref"/s??.txt; do
 # The command's output: after the echoed command line, before the blank
 # line DOS writes ahead of the next prompt.
 sed 's/ *$//' "$s" | awk 'f && !length {exit} f {printf "%s\r\n",$0} /^B>/ {f=1}' >> build/expected
done
gzip -dc "$ref/before-data.img.gz" > build/copy.img
# The host volume is drive A:; the capture's current drive was B:.
sed 's/b:/a:/' "$ref/COMMANDS.TXT" > build/commands
sed -i 's/B:/A:/' build/expected
build/shell_files build/copy.img build/commands > build/actual 2> build/report || error 'shell_files failed'
check 'COPY/REN screen text matches MS-DOS 3.30' cmp build/expected build/actual
mtype -i build/copy.img ::X1.TXT > build/x1
check 'COPY X1+A X1 appends as MS-DOS 3.30' cmp build/x1 "$ref/X1.TXT"
mdir -a -b -i build/copy.img :: | LC_ALL=C sort > build/names
LC_ALL=C sort "$ref/names" > build/ref-names
check 'surviving names match MS-DOS 3.30' cmp build/names build/ref-names
complete
