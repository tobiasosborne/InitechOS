# InitechWord

WordPerfect 5.1 document core, .WP5 codec and FLAIR editing face. Dependencies:
sdk/include for the INT81 Toolbox interface, sdk/host for host tests only, and
factory/testlib for assertions, and flair/include for the host test's public
chrome metrics. Core/fs compile with only -Iinclude. The face
has no private OS or graphics dependency. Product behavior preserves the real
WordPerfect captures and the legacy-final implementation cited in the source.

The window starts directly below the single menu bar (CLAUDE.md, Hazards that
are still true). Its host test compares the recorded window top with public
`FLAIR_CHROME_MENUBAR_H`, independently of the app's placement constant.

make builds WORD.EXE through mk/tenant.mk using plain TARGET_CFLAGS. No resource
file is required. The independent MZ reader validates relocations and BSS:
the BSS remains below the OS-side 512 KiB limit. Drawing data already uses TBX_IN_IMAGE; file buffers stay in
BSS as allowed by sdk/README.md. No OS change was needed to run this executable.

make test runs 18 programs against the real pinned
WordPerfect corpus, captured grids and independent models/readers. Execution
fits the 30-second budget. Hosted code uses -O2, keeping every property
session: 13s before versus 10s after on the integration machine (codes 8s
versus 6s); target flags and timeout/budget limits are unchanged. Set
WORDPERFECT51_DECOMP to wordperfect51-decomp; missing or unpinned inputs fail.
Required host tools: C compiler, POSIX shell, Python 3 for the existing corpus
reader, mtools, fsck.fat, md5sum and sha256sum. New factory code is C/make/shell.
Tests use the shared SDK fake. tests/face_driver.h retains app-state driving,
recording aliases and explicit scratch import/export boundaries so independent
saved-byte checks remain unchanged. Captured directory metadata is injected
locally; List Files faults use the shared fake's errors and transfer limits.

make smoke drives the actual product on QEMU and Bochs. The app-owned journey
in tests/smoke types a paragraph, toggles Bold with F6, saves WORD.WP5 using
F10 and exits with F7. Its independent wp5_ref.py verifier requires exact text,
Bold on/off around reports, and a complete trailer without errors. The factory
runs it and the Initech 123 journey in one boot per emulator, then reads files
with mtools. factory/red-desktop.sh proves that an empty Word save fails this
host verifier. Screens and serial traces are under build/smoke-desktop/.

make mutants applies component-relative zero-fuzz patches via mk/mutants.mk.
The app-owned mutants are killed twice by host tests; none is pending.
The shared save-loop short-write fault is owned by sdk/mutants/save_one_write.patch,
which kills the actual helper twice. The former setup-short patch only defined
its retired macro after SDK hook removal and was therefore a no-op. Setup's
host test still forces two-byte transfers and checks all eight settings bytes.
Product source contains no mutation hooks.

## Present depth (frozen feature inventory)

This is the GOLDEN-MASTER item 6 inventory, not a claim of full WP parity.
Editing uses a two-bank piece table, wrapping, insertion/overwrite, deletion,
three undo records, cursor/page/Home/Go To navigation, paired attributes,
Reveal Codes, stream blocks, move/copy/retrieve, sentence/paragraph/page
selection, forward/backward code-aware search, case-preserving replacement,
justification, line spacing and margins. .WP5 preserves captured prefixes and
formatting streams; save publishes through the shared replacement helper and
honors Original Document Backup (see below).
List Files supports directory navigation, retrieve, Look, delete, move/rename
and copy, including collision/error handling. Type a DOS path or wildcard
at F5 to list it for the current session. Enter on the offered path lists
the session root. Free space is unavailable on an explicitly selected
alternate drive. Setup persists preferences.
The native face is an authored 76x24 adaptation of WP's 80x25 screen.

Checked again on 2026-12-06 (GM6 sweep): every choice the face draws, on the
status line, the Format, Setup and List Files screens and the File menu, runs
its command; no gray or refused choice is drawn.

The approved GM6 split retains Name Search and omits the following **68**
formerly advertised choices. This is the frozen omission list. Historical
templates/captures remain intact as reference evidence, separately from the
shipping command projection in include/iword/commands.h and the face.
Sources: include/iword/{fkeys.json,listfiles.h,reveal_codes.h}, app/face_a.c
(function_key, prompt_key, format_key, setup_key, lf_key, block_key), frozen
legacy docs/audits/2026-10-23-iword/REPORT.md L040-L084 and TRIAGE.md, and
legacy-final triage/triage.md's apps-iword table; revised phase-2 design approval.

- 23 omitted function-key entries: F3 Help; F9 End Field;
  Shift-F3 Switch, Shift-F4 reverse Indent, Shift-F5 Date/Outline, Shift-F6
  Center, Shift-F7 Print, Shift-F9 Merge Codes; Alt-F1 Thesaurus, Alt-F5 Mark
  Text, Alt-F6 Flush Right, Alt-F7 Columns/Table, Alt-F8 Style, Alt-F9 Graphics,
  Alt-F10 Macro; Ctrl-F1 Shell, Ctrl-F2 Spell, Ctrl-F3 Screen, Ctrl-F5 Text
  In/Out, Ctrl-F6 Tab Align, Ctrl-F7 Footnote, Ctrl-F9 Merge/Sort, Ctrl-F10
  Macro Define. The six modified F11/F12 slots have no WP command and are
  deliberately unmapped; they are not counted as visible commands.
- 4 List Files omissions: 4 Print, 5 Short/Long Display,
  7 Other Directory, 9 Find. The retained historical numbers are 1/2/3/6/8/N.
- 5 Setup omissions: Display, Initial Settings, Keyboard Layout,
  Location of Files, Timed Document Backup.
- 9 Format omissions: Page, Document, Other; Line's
  Hyphenation, Hyphenation Zone, Height, Numbering, Tab Set, Widow/Orphan.
- 20 Format children omitted with their groups:
  Page's Center Page (top to bottom), Force Odd/Even Page, Headers and Footers,
  Margins Top/Bottom, Page Numbering, Paper Size/Type/Labels, Suppress;
  Document's Display Pitch, Initial Codes/Font, Redline Method, Summary;
  Other's Advance, Conditional End of Page, Decimal Characters, Language,
  Overstrike, Printer Functions, Underline Spaces/Tabs, Border Options,
  End Centering/Alignment.
- 2 Font omissions: Base Font, Print Color.
- 5 block omissions: Move's Tabular Column and Rectangle; Retrieve's
  Tabular Column and Rectangle; Append in the block-operation menu.

Additional partially working affordances (not included in the 68-label count):
Status Line Display supports i/c/p/w/u, from unrounded physical coordinates;
u uses fixed-font line/column coordinates and first-text-line origin. The
default inch mark and explicitly selected i remain distinct, as in WP5.1.
Literal VGA fixtures cover fractional spacing, page transitions, 1.25-inch
margins and all seven supported size attributes. IWS1 byte 5 persists the
status choice (including the default inch mark). Entry units are read-only
Inches; a legacy byte 4 is ineffective and becomes i on the next successful
preference save. Loading alone never rewrites a record.

Name Search follows captured WP5.1 prefix/class/closest-match behavior;
Backspace updates the query, Enter/F7/Esc dismiss, arrows dismiss and move.
The directory and document bytes are unchanged. Unsupported number keys leave
their current prompt unchanged. Removed function keys have no name prompt.
Save while Block owns input is omitted from both F10 and native-menu routes.

Look scrolls text and WP5 documents and follows the List Files selection
with Previous and Next. F1 returns to the list. The document scrollbar moves
through display rows, and a click places the caret on the visible document
cell. Status and prompt rows follow the window height. Small windows fit
the Save and Retrieve fields with abbreviated labels and clip the document
columns without changing saved line breaks.

Ctrl-Left and Ctrl-Right move by words, and Ctrl-Delete removes a word
through its following spaces. Undelete can restore the removed text.

Remaining partial affordances: paragraph extension and code-search are
omitted while Block owns input. Inline Center/Flush Right codes have no
layout effect.

The corpus minting tools/fixtures are manual capture support, excluded from
all/test. Remaining legacy pixel-heavy emulator gates are listed in
 tests/SMOKES.md; their future owner is the InitechWord/factory importer.

Finder Restart/Shut Down reaches Word's File > Exit through Command-Q. A
dirty document explicitly replies PENDING through the published Toolbox gate
while the user answers the Save/Exit questions. Cancel, a refused save, or an
already occupied prompt replies CANCEL; completed Exit uses the existing EXIT.
The Finder keeps servicing ordinary input until that answer. This is the
push-callback equivalent of Inside Macintosh VI pp.6-36/6-37, Listing6-8
(interactive Quit Application and userCanceledErr); Word's questions follow
WP5.1 Reference193/211. make smoke-power drives both power commands, dirty and
clean documents, Cancel, refused read-only Save, saved and unsaved Exit, safe
shutdown and actual reboot on both emulators. mtools and the independent WP5
reader check the saved text and the unchanged refused destination.

## Independent Replace expectation

`tests/diff/replace_ref.c` is a standalone WP5 stream/property reader linked
only to the host C library, with no product headers or objects. It parses the
real source stream, requires an actual trial for every eligible offset, and
checks a confirmed single-letter substitution or code-token deletion with flat
byte spans. Unrelated semantic tokens must survive; only SRt/space, Tab/Indent
geometry and hidden bookkeeping normalize. Plain length-preserving edits retain
the exact captured wrapping. The separate round-trip/layout suites retain the
formatted geometry checks. The shared edit/reflow expected model is removed.
The shared-insertion Q-to-R mutant passes the former model but fails this reader.

The codes suite retains all 1,700 fixed-seed sessions and every assertion.
Source-line profiling found repeated piece searches in `iw_doc_byte`; a cached
piece span reduces its CPU time from 13.59s to 5.30s. Init/load/insert/delete
invalidate the cache, and in-place byte changes remain visible through its
storage pointer. Every borrowed-editor restore (Undelete preview, Look painting
and Look navigation) also calls `iw_doc_invalidate`; restoring a struct alone
does not restore the cached span. Route checks preserve the live screen, code
boundaries and Save/Retrieve readability, with a `cache-restore` patch control.
No timeout, budget or optimization flag changed.

Phase 3 profiling found iw_ed_fixup (three full-document passes per key) at
62% of the codes suite. Its payload pass now runs inside the line-position
walk, line by line: the bytes it writes (format codes' old values, tab and
indent geometry, page positions) are read by neither the layout nor
fmt_take, and never change a unit's length. A line with no D4/05, or with no
tab, indent, hidden code or D0 group, skips the pass that would write
nothing. iw_unit_step answers a unit's kind and successor from one read.
Pinned single-core instruction counts for the whole suite: 57.3 G before,
45.9 G after (codes 28.8 G to 21.8 G, face_small 10.3 G to 7.3 G); every check
and session is unchanged, and `fixup-skip-hidden` is its mutation control.

## Original Document Backup and recovery

Yes rotates the exact preceding disk document to same-directory `NAME.BK!`,
replacing an older backup without another question. No and first saves do not
rotate it. The filename prompt accepts `!` so generated backups can be retrieved.
Sources: real WP5.1 03-09-92 captures in
`goldens/dataloss/wordperfect/{collision,full,readonly}` and Reference pp.41-43,746.
The older backup is removed first to reclaim its cluster, as in the full-floppy
capture. A read-only backup refuses before either existing file changes.

The document itself is published by the shared helper `tbx_file_save`
(`sdk/include/tbx_save.h`): the new stream is written to a same-directory
`.$$$` stage, closed and read back, then committed by the kernel's
FILE_REPLACE, whose reported errors preserve the destination. Word has no
private rename/restore step, so no combination of reported failures moves
the previous document away from its own name, and a failed save never blocks
the next one. This strengthens WP5.1's captured disk-full behavior, which
leaves only `.BK!`. Unowned names are never truncated; direct self-backup to
`.BK!` is refused. The helper refuses, before creating anything, a target
whose stage name would exceed 60 characters. No crash-atomicity claim is made.

`test_iword_save` injects errors and zero transfers at every nominal boundary
(the helper's writes, closes, verification reads and the replace), with backup
on/off and first/replacing saves, and then every ordered pair of failed
boundaries for replacing saves. It also checks persistent errors by operation,
write exhaustion, short transfers, read-only backup, third-save rotation,
unowned-name collisions, backup retrieval, retry and fresh-name saves after a
failure, and a 53-character path. Each reported failure of the pair sweep
writes out the document left under `NAME.WP5`; `tests/run.sh` hashes every one
against the pinned capture, and the external WP5 reader decodes every exported
primary and backup. No product codec computes the expected prior file. The
`save-delete-first` patch (drop the previous file before publishing) is the
mutation control.

Retrieve repairs the captured incomplete trailing Bold-on code (`C3 0C`) by
restoring its missing mirror. The W06 real WP5.1 edit/save/reopen capture in
`tests/conformance/captures/` retains Bold on text appended after recovery.
The registered Retrieve test checks that exact formatting through an independent
WP5 reader, source-byte preservation, short reads and a fresh-tenant reopen.
The codec remains strict; unsupported damaged codes, including a complete wrong
mirror, are refused without changing the existing document.

Document banks hold 68 KiB (69,632 file bytes), including the opaque WP prefix.
This admits the captured 65,537-byte W11 document and its saved/editable versions.
The W11 save/reopen reference preserves all 65,210 source characters and an
appended Z. The independent reader checks every character after save; host
tests reopen the result and check the full-capacity and one-byte-over boundaries.
Files beyond the finite capacity and edits beyond available room refuse visibly
while preserving existing text and source bytes. The tenant BSS limit remains
512 KiB; the target artifact check enforces it.

Word uses the registered Toolbox drive in List Files and in the path
displayed after Save or Retrieve. WP5.1 accepts DOS filenames with an
optional extension (Reference p. 564). Explicit drives in Save, Retrieve
and List Files destinations select the named disk. Saving again offers
the retrieved document's path, including a different drive when used.

## Retrieve DOS text

Ordinary DOS text is converted using the real WP 5.1 captures in
`tests/fixtures/dos-text`. Bytes 80h through FEh map to WordPerfect C0
extended characters and FFh is ignored. The text editor displays the mapped
characters in CP437 and moves across each as one character. Retrieve stops
at Ctrl-Z, ignores NUL and preserves the captured literal control bytes.
Tabs retain the imported [TAB] code (C1/00); typing Tab still inserts
[Tab] (C1/02). The Retrieve test compares the saved body directly with
the genuine WordPerfect files and reopens each result in a fresh tenant.

## List Files Move/Rename recovery

Move uses rename for an unused name and FILE_REPLACE for same-directory
replacement. Across directories it uses the shared verified copy-save helper,
then removes the source, as DOS Move did. The destination replacement is the
commit point (operator clarification, 2026-11-15). Every earlier reported
failure leaves the source and any previous destination under their original
names. Once committed, a failed source deletion leaves both complete copies
and displays "File moved; source remains:" with the exact source path across
two rows. A failed directory refresh reports that the file moved but the list
is unavailable; acknowledgement returns to editing so the user can reopen it.
Neither case rolls back committed data or blocks later saves. No new kernel
operation or application-wide recovery state is needed.

Normal prompts and selection follow the real WP5.1 List Files captures in
`tests/fixtures/iword-listfiles-ops/` (`13_move_replace`, `17_move_success`,
`33_rename_selection`); the disk-full retry wording is capture `29_full_copy`.
The original-file guarantee is the stronger phase-2 ruling, rather than a claim
that arbitrary injected DOS failures were captured in real WordPerfect.
`test_iword_move` injects every nominal file/FIND boundary for new/replacing,
same/cross-directory moves and paired cleanup faults. Literal captured source
and destination bytes are checked again by an independent shell reader from
exported disk states; the external WP5 reader checks every complete stream.
The long-source notice and a subsequent document save are checked too. The old
requirement to roll back replacement, source deletion and refresh after two
I/O failures was impossible with DOS copy/delete and the single-directory
replacement primitive; it encouraged a destructive second rollback attempt.
The commit point now makes the reported outcome agree with the saved bytes.

<!-- interface-declarations -->
These interface declarations for CLAUDE.md "Two interfaces". Pure contracts operate
on caller-owned data; resident bindings are unavailable to disk applications.
Records grant type/layout access only. The audit checks the target make graph,
compiled includes, external symbols and interrupt vectors against these lines.
Interface role: desktop
Interface use-gate: sdk/include/tbx.h
<!-- end-interface-declarations -->

The omission sweep also enters32 prompt/input contexts and sends all23 removed
function slots through the native event dispatcher. Removed slots preserve the
current prompt, document, block and cursor; retained F1/F7 keep their contextual
cancel/return meanings. The expanded route test was red239/2063 before the
cross-mode input guard; its removal is a semantic mutation control.
