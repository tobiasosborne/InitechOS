# Memo text on every record (initech-3r928)

`MEMOLOOP.PRG` prints the memo of each STAFF record three times over, then
one memo thirty times. `MEMO.REF` is its `SET ALTERNATE` file from genuine
dBASE III PLUS 1.1 on MS-DOS 3.30 (QEMU 486, the `~/w/base-caps` rig,
2026-12-06), with `TRACE.TXT` renamed `MEMO.TXT` and a final console-only
`?` (after the file closes) that ends the CAP-END line for the Bochs wait.
`STAFF.DBF` and `STAFF.DBT` are the Sample Programs and Utilities
diskette's, minted by `manuals/tools/ibase_sample_disk.c`. The smoke
compares the product's `MEMO.TXT` with `MEMO.REF` byte for byte.
