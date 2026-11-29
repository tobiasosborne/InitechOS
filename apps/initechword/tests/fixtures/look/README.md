# List Files Look

WordPerfect 5.1 03-09-92 on DOS 3.30, QEMU 486/8 MiB, RTC 1992-03-02.
The raw VGA snapshots were captured with goldens/dataloss/drive.c using
WP.EXE from wordperfect51-decomp/mint/work/WP51. The disk held MINT02
as FIRST.WP5, MINT06 as LAST.WP5, and 80 CRLF lines (LINE001 to LINE080)
in LONG.TXT. The host test uses the same names and text and two WP5
documents from the pinned List Files fixture.

Starting with unsaved "Keep active.", open List Files for \\LOOK\\*.*,
select FIRST.WP5 and press 6. Previous at the first file returns to the
list with FIRST selected. Open FIRST again and press Next twice to view
LAST and then LONG. LONG opens on lines 001–020. Down advances to 002–021.
One Up leaves those lines visible, and Page Up restores 001–020. F1 returns
to the list with LONG selected. Reopen LONG, then Previous views LAST.
Next views LONG from the start again, and Next at the end returns to the list
with LONG selected. F7 returns to the unchanged editing document.
