WordPerfect 5.1 03-09-92 from wordperfect51-decomp/mint/work/WP51,
running on DOS 3.30 in QEMU 486/8 MiB. Captured with goldens/dataloss/drive.c.
Type "one-two  three", Ctrl-Left twice, Ctrl-Right and Ctrl-Delete.
The positions are 1.9", 1", then 1.9". The saved WORDREF.WP5 contains
"one-two  ", with WordPerfect's typed hyphen stored as a Hyphen- code.
The host test compares the same characters via the independent reader.

On "alpha  beta  gamma" the cursor inside alpha deletes the whole word
and both following spaces. On "one  two  three" the first space after one
deletes one and its spaces. In "aaaa   bbbb cccc" the third space only
deletes itself. In "bold[BOLD]two[bold]words end" the style changes stay
inside the word, so only the plain "end" remains.
