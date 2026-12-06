# XCOPY: genuine MS-DOS 3.30 console layout

Redirected output of genuine MS-DOS 3.30 XCOPY.EXE (11,216 bytes, SHA-256
`c4c694e1c1625e8d22bf1cfa658eb814ba1e1259400deef0fa4a9a1ee2bb8e31`, the
disk 2 utility described in `../compat33-large/README.md`), run from a copy
of MS-DOS 3.30 Disk 1 (MD5 `5c2c58602d688c636ea1c9801e6106f4`) in QEMU on
2026-12-06, against a copy of the product's C: (initech-t3e5j). Every byte
is kept. Do not regenerate these files from InitechDOS output.

| File | Command at `C:\>` | Keys |
|---|---|---|
| `XC1.TXT` | `XCOPY \SAMPLES \XS\ > \XC1.TXT` | none |
| `XC2.TXT` | `XCOPY \SAMPLES\CLIENTS.DBF \X2 > \XC2.TXT` | `f` |

C:\SAMPLES held CLIENTS.DBF, INVOICE.DBF, PARTS.DBF, TPS.DBF, TPSPARM.DAT
and Y2KACCT.PRG, in that directory order; `xcopy_tree.sh` rebuilds that
directory with mtools. Unredirected, the same question appears on screen
over the same three lines.
