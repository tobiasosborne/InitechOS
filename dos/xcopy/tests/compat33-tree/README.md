# TREE: genuine MS-DOS 3.30 output

Redirected output of genuine MS-DOS 3.30 TREE.COM (3,540 bytes, SHA-256
`bc0bdcd13d0dd85ef752d4552b2b3a7e7bea3fd044933b0487ebd26167145cfd`), from
MS-DOS 3.30 Disk 1 (image MD5 `5c2c58602d688c636ea1c9801e6106f4`), booted
in QEMU on 2026-12-06 with the 2026-12-06 audit's drive harness
(initech-t3e5j). Every byte is kept, including the lone LFs TREE writes.
Do not regenerate these files from InitechDOS output.

| File | Command | Disk |
|---|---|---|
| `TREEF.TXT` | `TREE B: /F > \T4.TXT` | FIXTURE |
| `TREE.TXT` | `TREE B: > \T5.TXT` | FIXTURE |
| `NOSUB.TXT` | `TREE A: > \T7.TXT` | the MS330APP01 boot disk (no directories) |

FIXTURE is a 1.44 MB disk made with mtools: `mformat -f 1440 -v FIXTURE`,
then ROOT1.TXT, `mmd D1 D1/S1 D1/S2 D2`, D1/S1/F.TXT, D2/G.TXT and
D2/H.TXT, each holding `x` CR LF. `xcopy_tree.sh` rebuilds the same disk.
With no subdirectories, DOS writes `No sub-directories exist` to the
screen past the redirection, and the file ends after the label.
