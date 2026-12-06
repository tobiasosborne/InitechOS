# FORMAT's report: genuine MS-DOS 3.30

Genuine MS-DOS 3.30 FORMAT.COM from Disk 1 (image MD5
`5c2c58602d688c636ea1c9801e6106f4`), run in QEMU on 2026-12-06 against a
blank 1.44 MB B: (initech-t3e5j). Do not regenerate from InitechDOS output.

- `PLAIN.TXT`: the screen after `FORMAT B:`, Enter, `n`, from the
  2026-12-06 audit (r-r6/s3), from "Format complete" on, trailing blanks
  removed. This is the 1.44 MB figure.
- `REPORT.TXT`, `SYSTEM.TXT`, `LABEL.TXT`: the redirected bytes of
  `FORMAT B:`, `FORMAT B: /S` and `FORMAT B: /V` (label BUDGET) from the
  last Head/Cylinder line on. That disk came out at 1,213,952 bytes; the
  bytes show the layout: `%l10d` numbers (the format strings in FORMAT.COM),
  "Format complete" padded to blank out the progress line, a blank line
  after it or after "System transferred", the label question followed by
  two blank lines, and a blank line before "Format another (Y/N)?".

`formatsys.sh` compares a plain FORMAT A: with `PLAIN.TXT` as the screen
shows it, and checks /S /V against the same layout, with the figures taken
from mtools.
