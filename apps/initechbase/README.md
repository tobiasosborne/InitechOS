# InitechBase

InitechBase provides a dBASE III PLUS 1.1 command interpreter with DBF tables,
DBT memos, NDX indexes, ten work areas, command programs and a dot prompt.

`make` builds INITBASE.EXE, INITBASE.OVL and HELP.DBS. `make test` runs 82 independent
host suites with a budget of 60 CPU seconds, excluding compilation (about 19 s
on a quiet machine, 32 s measured on a busy one on 2026-12-22), and
validates the real target pair. `make test THOROUGH=1` adds the live genuine
III+ differential. Missing references fail. `make pending CASE=...` exposes
unfinished captures; it is outside the passing selection.

`make smoke` drives the installed C: application on QEMU and Bochs at 8 MiB.
Each run adds fixtures to a private C: disk, reads results from the written
system volume with mtools and independent readers, and reopens them with
genuine III+. The optional A: data volume is checked byte for byte.
`make native-check` runs the DOS console, file, program-return and overlay
oracles. `make audit-native` replays the phase 4 command input, ON KEY,
diagnostics and PRN cases on the installed DOS application.
`make mutants` runs 294 host patches and 21 target patches, including
three static semantic rejections. All 28 original pending faults are qualified.
Both runners print the factory's standard count line, so the sweep reports
all 315 patches it inventories. The target grader's three negative controls
(no-fault, native no-fault, compiler error) are not mutants: they live in
tests/target-controls, outside the inventory, and must receive zero kills.
Host kills require completed assertion counts and identical failure evidence
on two runs. Crashes, timeouts and missing fixtures are test errors. Recursive
source growth is measured after normal completion, without counting a crash.

Core, command and codec sources include only this component's headers. The
PAL vtable is the platform interface. pal_dos uses INT 21h and CF/error returns
for DOS services, including the public AH=FBh console-page service declared in
`kernel/include/dos_oem.h`. Its payload is 4002 bytes.
Pure libraries linked into INITBASE.EXE or INITBASE.OVL: none.
The host binding is never linked into the product. Dependencies:
kernel/include/memory_map.h and initechmz_extended.h for the DOS PAL and
packaging contract; factory/mz for mzlink/mzcheck; factory/testlib and emulator
drivers for judging. No SDK or Toolbox dependency and no build input from
attic. Python is used only for independent foreign-format readers.

## Loader and overlays

The resident image, nine overlays, BSS, PAL heap tail and fixed slot are checked
by the linker, overlay packer, independent MZ reader and 50 pair checks.
`make package-check` reports current geometry; artifact sizes are not frozen.
IBASE_LOADER_RESERVE follows the public 262144-byte module ceiling, covering
the slot, alignment, BSS and PAL tail. tools/ibase_memory_ld.c generates both
linker symbols and descriptor arguments. The old 65536-byte reserve was too
small; the kernel cannot infer this runtime tail from serialized module bytes.

A module may call resident code but cannot name another module. Resident code
cannot retain module code/data, and a live module cannot evict its return
address. The target linker and relocation call graph enforce static boundaries;
runtime guards reject escaped pointers before they outlive the slot. Modules
are stamp/CRC/geometry/relocation checked. Missing/corrupt media receive the
documented retry/abort refusal. Its text follows the real executable's string;
exact missing-OVL runtime parity with III+ is not claimed.

The DOS executable name in the process environment locates INITBASE.OVL
beside INITBASE.EXE even when DOS is logged on a different volume. RUN and !
run a secondary processor with the logged drive. They use inherited COMSPEC
or, when cleared, COMMAND.COM at the root of Base's installed drive.

## Frozen feature inventory

This is the present subset, not a promise of complete III+ compatibility.
Sources: cmd/*_verbs.def, cmd/set_options.def, core/fn_builtins.c:fn_names,
the accepted host capture lists, and attic/triage/triage.md's Base findings.

64 dispatch spellings (including aliases and punctuation):

- Query: LIST, DISPLAY, ?, ??, LOCATE, CONTINUE, SEEK, FIND, GO, GOTO, SKIP,
  @ (SAY/GET), EJECT, CLEAR, READ.
- Files/data: TYPE, RENAME, ERASE, COPY (FILE, TO, STRUCTURE TO), RUN, !, SORT, TOTAL, INDEX,
  REINDEX, REPLACE, APPEND (BLANK/FROM), DELETE (FILE), RECALL, PACK, ZAP, COUNT,
  SUM, AVERAGE, JOIN, UPDATE.
- Variables/areas: SAVE, RESTORE, STORE, SELECT, RELEASE; USE, CLOSE.
- Programs/I/O: DO, PROCEDURE, PARAMETERS, PARAMETER, RETURN, RETRY, CANCEL,
  QUIT, PUBLIC, PRIVATE, ACCEPT, INPUT, WAIT, ON (ERROR/ESCAPE/KEY); SET,
  REPORT, LABEL.
- Record editors (cmd/edit.c): EDIT, CHANGE, APPEND (the form), INSERT,
  BROWSE.
- HELP (cmd/help.c).

LIST and DISPLAY also take STRUCTURE (audit-captures/initech-gm5-structure).
COUNT, SUM and AVERAGE follow genuine III+ (audit-captures/initech-gm5-tally):
clauses in any order, TO memory variables, TALK counts and one heading and
value row whose columns are as wide as the larger of each expression's width
and its typed text (plus three for SUM). COPY TO writes a table (memos to a
new .DBT, deleted rows kept marked), SDF or DELIMITED [WITH c | BLANK] text,
with FIELDS, scope, FOR and WHILE; COPY STRUCTURE TO (or COPY TO x STRUCTURE)
writes the empty table (audit-captures/initech-gm5-copy).
The character after DELIMITED WITH may be a quote or a bracket
(initech-5esqf).
APPEND FROM reads a table, or a text file with SDF or DELIMITED [WITH c |
WITH BLANK], with FOR; fields of other types are converted, memos copied to
the .DBT, and TALK gives the count (audit-captures/initech-204m7,
initech-204m7-text). As in genuine III+ a FOR after SDF is not applied, and a
last text line without its line end is not added. LOCATE, CONTINUE, SEEK and
FIND print III+'s messages under TALK ON (initech-5z6cd).
APPEND FROM also reads TYPE DIF, SYLK and WKS by column position, starting
with the first spreadsheet row. An invalid file reports the III+ format error,
and any completed records stay in the table (cmd-q07-sheet-values through
cmd-q12-sheet-empty). The table retains its EOF marker after such an error.
WKS numbers imported into character fields use the III+ ten-cell integer
conversion, including the leftover digits on its right (cmd-q13, cmd-q14).
JOIN WITH, TO, FOR and FIELDS (either table's names and alias->name) and
UPDATE ON, FROM, REPLACE and RANDOM follow audit-captures/initech-gm5-join;
UPDATE finds each source record's key by scanning the target in its order.

DIR [<skeleton>] and LIST/DISPLAY FILES [LIKE <skeleton>] [ON <drive>]
follow audit-captures/initech-s3-dir: tables (no skeleton, a skeleton ending
in a drive or directory, or one without a dot, which gains .DBF) list with
record count, last update and size, "not readable" or "dBASE 2.4 database"
for other files; any other skeleton lists names four to a line; then the
totals or None and the free bytes. They search through the PAL's find slot
(INT 21h AH=4Eh/4Fh). The installed C: smoke runs tests/smoke/dir against
genuine III+. DIR and DISPLAY FILES pause after each screen of files; Esc
there, or at a pause of DISPLAY STATUS, MEMORY, HISTORY or STRUCTURE, prints
`*** INTERRUPTED ***` (`forms-dir-page`, `forms-dir-esc`).

EDIT and CHANGE take a record number (or RECORD n) and FIELDS, and show
genuine III+'s full-screen form (screen-mint forms-edit-nav, -ends, -keys,
-types, -move, -del): the help box (F1), PgUp/PgDn and the arrow chains
between records, BOF/EOF exits, Ctrl-W/Ctrl-End save, Esc/Ctrl-Q abandon
the record, and Ctrl-U marks it. APPEND opens the same form on a blank new
record; what is typed is added when the form is left with a save key, and
PgUp goes back to the last record (forms-append-a, forms-append-b).
SET CARRY ON starts an APPEND form or a new BROWSE row with the preceding
record's values and memo pointers. A save key adds that row even without
typing in it. APPEND takes the last physical record under an index and
BROWSE the row above the new one (forms-carry-a through forms-carry-d).
INSERT [BLANK] [BEFORE] accepts BLANK and BEFORE in either order (forms-insert-c).
It shows the blank form for the record after the
current one (or before it), with its number on the bar; any save key
inserts it, typed or not, and Esc inserts nothing. With an index open, or
at EOF, the record goes at the end (forms-insert-a, forms-insert-b); the
records that move keep their memos (forms-insert-memo). Under CARRY the
form takes its values from the record before the new slot. INSERT BLANK
always writes an empty record. A record with
more fields than fit shows them in pages of 15 (11 with the bar), each
starting with the last field of the one before; the arrows, Enter, PgUp
and PgDn turn the pages before they leave the record, and Esc abandons
what was typed on every page (forms-edit-wide, forms-edit-wide2).
Ctrl-Home on a memo cell edits the memo in the program editor and stores
it as a new .DBT block (forms-edit-memo). On a record not yet added
(APPEND, INSERT) the block is written when the editor saves, and the
record points to it when the form is saved; Esc leaves the block unused,
as genuine III+ does (forms-append-memo). ALL, REST, NEXT, FOR and WHILE
choose the records: FOR alone goes over the whole table, PgUp goes back
before the first record of REST or NEXT, and with no record to show the
dot prompt returns without a word (forms-scope-a to -d). Ctrl-PgDn opens a
memo as Ctrl-Home does (forms-edit-memo2).
If Ctrl-U is followed by Esc in EDIT, DELETED() sees the toggled mark until
the record pointer moves. The disk record retains its original mark
(forms-edit-del).

BROWSE [FIELDS <list>] shows the records as rows under its help box and
edits the current one's cells (forms-browse-a, -b, -c): eleven rows of
records, Down and Up between records keeping the field, Home and End
between fields, PgDn and PgUp ten records, Ctrl-U, F1, Ctrl-End and Ctrl-W
to store and leave, Esc to leave without the record; Down past the last
record asks to add records and Y opens a new row. The bar shows under
STATUS OFF too. Ctrl-Right and Ctrl-Left pan by one field, and what was
typed in a field panned away is kept (forms-pan-a, -b); a field wider than
the screen is shown alone on several rows (forms-phrase-c). PgDn near the
end puts the last record on the first row (forms-pan-c). Ctrl-Home opens
the Set Options menu: Bottom, Top, Lock, Record No. and Freeze (forms-opt-*). F1 hides the help box for the record editors that follow too
(forms-menu-b). The phrases FIELDS, LOCK, FREEZE, NOFOLLOW, NOMENU, WIDTH
and NOAPPEND come in any order (forms-phrase-a to -f). With an index, a
record whose new key moves it goes to the first row; under NOFOLLOW the
page goes on from where the record was (forms-phrase-b, -d). An empty table
returns to the dot prompt without a word (forms-empty-a).

The dot prompt also handles EXIT and RESUME directly (RESUME without a
suspended program reports #101, `Not suspended.`).
At a keyboard the command line is III+'s field of 254 cells, seen through
columns 2 to 78, which slide with the cursor (`cmd-n01-recall` to
`cmd-n11-wrap`): Up and Down (^E ^X) bring back the lines of HISTORY, READ's
keys edit it (Left, Right, Home, End, Ins, Del, Backspace, ^Y) and ^T deletes
a word; Home at the start, End at the end, PgUp and PgDn keep the text and go
to its first cell, and Esc returns to the text last kept. Typing past cell
254 overwrites that cell. F1 is HELP; F2 to F10 type the commands DISPLAY
STATUS lists for them (`cmd-n12-fkeys`). A redirected line longer than 254 characters is
consumed and reports #18 before the next prompt.
ACCEPT, INPUT and the file-name prompts have III+'s simpler line
(`cmd-o01-accept` to `cmd-o11-errenter`): Backspace, Left and ^S rub out a
letter, Down, ^X and ^U the line, F1 to F10 type their commands and the other
editing keys do nothing. Esc prints `*** INTERRUPTED ***`, in a program with
the Cancel, Ignore or Suspend question (Enter is Cancel); ACCEPT then keeps
the first letter typed and INPUT leaves its variable alone. INPUT takes the
expression the line begins with, and after an empty or a bad one asks again.
A command that needs a database asks for one when none is in use, before it
looks at its operands, and takes the first word of the answer (`cmd-o12-nodb`
to `cmd-o16-bareverbs`). A number, or an expression that begins with one, is
GO. A command that needs a file name, an index expression or a list of
sort fields and has none asks for it (`Enter file name to type: ` and so on:
TYPE, RENAME, ERASE, DELETE FILE, COPY, COPY FILE, COPY STRUCTURE, INDEX, SORT,
TOTAL, APPEND FROM, RESTORE, REPORT, LABEL FORM); an empty answer or Esc cancels
it without a message (`cmd-p01-bare` to `cmd-p07-missing`). JOIN, UPDATE, SAVE,
DO, REPLACE, STORE and GO do not ask (`cmd-p11-nooperand`).
TYPE shows whole lines: a line feed ends one, 1Ah ends the file, and a last
line without its line feed is not shown (`cmd-p09-typebytes`,
`cmd-p10-typetabs`).
During a running program,
ON KEY runs its command and leaves the triggering key available to INKEY().

Assignments, macro substitution, comments, IF/ELSE/ENDIF, DO WHILE/ENDDO,
DO CASE/CASE/OTHERWISE/ENDCASE, LOOP and EXIT are structural program syntax.
DO supports disk files, procedure libraries and WITH arguments. Program and
statement storage grows within available memory; captured 8192-byte programs,
513 statements and 255-byte source lines execute. Trailing semicolons continue
logical statements. The 20-level DO cap remains; memory exhaustion can refuse
earlier. Disabling that cap is not supported.

68 registered functions:

RECSIZE ERROR MESSAGE UPPER LOWER TRIM RTRIM LTRIM SUBSTR LEN SPACE CHR ASC
STR VAL CTOD DTOC DATE DAY MONTH YEAR TYPE ABS INT MOD ROUND MAX MIN CDOW CMONTH
DOW RECNO RECCOUNT EOF BOF FOUND DELETED FIELD DBF FILE LEFT RIGHT STUFF REPLICATE
AT ISALPHA ISUPPER ISLOWER TRANSFORM EXP LOG SQRT TIME LUPDATE NDX ROW COL PROW
PCOL INKEY READKEY LASTKEY ISCOLOR FKLABEL OS VERSION GETENV DISKSPACE.

40 SET spellings (38 options, with aliases HEADING/HEADINGS and MENU/MENUS):

ALTERNATE EXACT DECIMALS FIXED DATE CENTURY ORDER INDEX DEFAULT DELETED FILTER
RELATION FIELDS VIEW
TALK SAFETY ESCAPE HEADING HEADINGS HELP MENU MENUS CARRY CONSOLE STATUS SCOREBOARD COLOR DEVICE
UNIQUE MARGIN PRINT MEMOWIDTH HISTORY DOHISTORY PROCEDURE CONFIRM BELL
INTENSITY DELIMITERS FORMAT.

ALTERNATE records the dot prompt, each typed line and an error's lines as well
as the output (`forms-alt-on`, `-off`, `-edit`). DEFAULT names the drive for
file names without one; open files keep theirs (`initech-zzobo`).
SORT leaves tied keys in genuine III+'s order, not source order
(`initech-5bpat`). It takes TO and ON in either order, a scope, FOR, WHILE,
ASCENDING and DESCENDING, and copies memo fields with the whole .DBT
(`cmd-p08-sort`).
RELATION follows one child per work area by index key or record number.

SET FIELDS TO adds fields in their database order. An empty TO drops the
current database's fields, ALL adds them all, and CLEAR FIELDS releases
the list and turns it off. OFF suspends the list and ON restores it.
The list controls field access and the default fields in LIST, DISPLAY,
EDIT, BROWSE and COPY. SET FILTER, LOCATE and INDEX can still use fields
outside the list. The forms replay's `forms-fields-record` and
`forms-fields-scope` compare the list, forms, errors, and copied tables
with genuine III+.

SET VIEW TO opens a III+ .VUE and restores its tables, indexes, relations,
field list, filters and formats. It selects the saved work area. The
forms-view-read replay starts with a view made by genuine III+ and checks
listings from both of the restored areas. The forms-view-errors replay
checks the filename and format errors and the record left in use.

CREATE VIEW FROM ENVIRONMENT saves the open work areas to a .VUE. The
selected area can be empty, as in forms-view-vacant. The environment
replay compares four exports with genuine III+, and forms-view-safety
checks the refusal to replace an existing file under SAFETY ON.

TOTAL groups consecutive records with the same key. Scope, FOR and WHILE
choose the records. FIELDS names the numeric fields to sum, and other
fields take their values from the first record in the group. The output
keeps every non-memo field. A sum too wide for its field stores asterisks
and prints a warning after the counts (cmd-q01-total through cmd-q04-total-key).
MENU and MENUS name the same option. SET MENU controls the key panels in the
record, structure and program editors and the label designer (forms-set-menu
and forms-set-menu2). F1 in the record, structure and program editors also
changes the setting.
The status bar uses the enhanced SET COLOR attribute under SET INTENSITY ON
and the standard one under OFF (forms-set-a and forms-set-bar).
TALK controls REPLACE counts. PRINT ON and LIST/DISPLAY TO PRINT echo to
the DOS PRN device and report #126 if it is unavailable.

SET FILTER TO FILE reads a III+ 1.1 .QRY into the current work area.
The loader checks the condition records and their parentheses before
replacing the active filter. The forms replay's `forms-query-file-01`
uses the original NOTPAID.QRY with its database and compares the matching
record numbers and values, the missing-file error and the malformed-file
error against genuine III+ 1.1.
The loader also accepts the DOS block padding added by COPY FILE, checked
by the `forms-query-blockcopy` replay.

Omissions and current refusals. This list is frozen: the fixture
`tests/audit-captures/initech-y29t4-omissions` runs every entry and expects
the number and catalogue text below, which genuine III+ 1.1 uses for the same
paths (`initech-y29t4-paths`; #83 is the DBASE.MSG text).

- CALL and LOAD (external binary modules), IMPORT and EXPORT (PFS files):
  each prints its command name followed by `is not a dBASE command.` This
  subset refusal uses the suffix from genuine III+ DBASE.MSG #83.
- CREATE (every form but CREATE <file> [FROM <file>], LABEL, QUERY,
  REPORT, SCREEN and VIEW), MODIFY (all but COMMAND, FILE, LABEL, QUERY,
  REPORT, SCREEN, STRUCTURE and VIEW), SUSPEND, TEXT: #16,
  `*** Unrecognized command verb.`
- SET PATH, CATALOG, DEBUG, ECHO, STEP,
  FUNCTION, TYPEAHEAD and any other unregistered SET option: #10,
  `Syntax error.` Unknown function names: #31, `Invalid function name.`
- Unhandled errors in an interactive program show the active program and
  offer Cancel, Ignore or Suspend. Mistyped dot-prompt verbs repeat the
  command under a question mark.

### ASSIST

`cmd/assist.c` is III+ 1.1's menu screen: eight pull-downs, with drive,
file, index and field lists, a scope, conditions and expressions, the
command so far on row 21, help on rows 23 and 24, F1, and Esc to the dot
prompt. The menus are overlay `IBASE_OVL_ASSIST`; they only build a command
line. The overlay returns it, and the resident `assist_hook` runs it like a
typed line, so the overlay is not live while the command's own overlay is.
It works in a program and, through F2, at the dot prompt. A redirected
session gets #16. Every screen comes from the twice-minted captures
`tests/xbase_prog_diff/screen-mint/forms-a*`, replayed by
`test-ibase-forms-replay`.

- Absent for good, with the commands they would write: Set Up's Catalog and
  Tools' Import and Export (the frozen omissions above). The menus close up
  and a box that stands under one moves with it.
- A number typed after a character value in one condition is painted at its
  own width; III+ keeps the width of the character field.
- F1's text is InitechBase's own (`help/help.txt`, topics `ASSIST <command>`).
- There is no CONFIG.DB, so COMMAND = ASSIST does not apply.

### The program editor (MODIFY COMMAND, MODIFY FILE)

`cmd/editor.c` is dBASE III PLUS 1.1's full-screen text editor, from its own
command hook (MODIFY COMMAND and MODIFY FILE only; other MODIFY forms fall
through). Every screen, key and saved byte is pinned by twice-minted real
III+ captures `tests/xbase_prog_diff/screen-mint/cmd-m*`,
replayed whole-screen by `test-ibase-forms-replay`: the key panel and F1,
cursor and word keys, PgUp/PgDn, overtype and Ins, Del, Backspace, ^T, ^Y,
^N, Enter, word wrap with a soft return (8Dh 0Ah: once a typed character
leaves the cursor at column 66 or later the line breaks after its last
space before the cursor, or at the cursor when it has none),
^W/^End/Ctrl-PgUp save,
Esc and "Abort editing? (Y/N)", ^KR and ^KW, the .BAK, the final 1Ah, the
"Enter file name:" prompt, ^KF find and ^KL refind, and the 5000-byte
buffer with "File too large, some data may be lost." above 4980 bytes,
Ctrl-Left/Ctrl-Right to the line's start and end, Tab (stops every four
columns: overtype moves, insert fills with spaces), the WordStar letters
^S ^D ^E ^X ^A ^F ^G ^R ^C, and Home/^A at column 0 going to the end of
the line above.
^KB joins the soft-wrapped lines from the cursor's line to the paragraph's
hard return and wraps them again by the typing rule; the cursor goes to
column 0 of its line. The same editor runs on a text in memory through
`ibase_text_edit` (`include/ibase/textedit.h`) for the memo field, as in
genuine III+ (`forms-edit-memo` k3 and its saved .DBT, `test-ibase-textedit`).
DO and SET PROCEDURE end a program at its first 1Ah, wherever that stands
(`cmd-m26-eofmark`). Known differences are `differs` lines in
`tests/forms_replay.cases`.

Insert mode is one state for the dot prompt, this editor, READ, the
record forms, the designers and the structure editor (forms-q61): Ins or Ctrl-V in any of them turns it on or off for all, and
"Ins" stands on the bar at column 66, or with STATUS OFF and SCOREBOARD ON
on row 0 at column 40 (`cmd-m23-insprompt` to `cmd-m25-insrow0`).

### HELP

HELP, HELP <name>, F1 at the dot prompt and Y to `Do you want some help?`
show III+'s help screens: the main menu and its submenus, the lists of
commands and SET options, a screen for each command, function group and
subject. Any other key dismisses the offer (forms-phrase-b, cmd-q06-help-answer).
HELP.DBS, beside INITBASE.EXE, holds the text; without it HELP says
`HELP text not found.` as III+ does.

What is graded: the genuine captures `forms-h01-*` ... `forms-h10-*` pin the
screens' names, titles, places and attributes, the bar, the key lines, the
menus and their highlight, the ENTER > field, its editing and its message,
how a name is matched, PgUp, PgDn, F10 and Esc, the screens a mistyped
command leads to, HELP in a program and HELP without its file.
What is ours: the words. `help/help.txt` is written for InitechBase and lists
only what InitechBase has. III+'s text is not in this repository: the mint
blanks rows 8 to 21 of its text screens (the case's `MASK` file) before a
capture is written, and the replay's `differs` lines name those rows and the
rows that carry the product's name. `test-ibase-help` requires a screen for
every verb, SET option and function in the product's own tables, so a new
command needs a page in `help/help.txt`; `tools/ibase_help_pack.c` describes
the file's format and refuses a page that does not fit.

### Query designer

`CREATE QUERY <file>` and `MODIFY QUERY <file>` run III+'s query designer
(`cmd/query_builder.c`): the Set Filter, Nest, Display and Exit menus over
the table of seven conditions. The replays `forms-qd01` to `forms-qd53`
compare it whole-screen with genuine III+ 1.1, and `forms-query-write`,
`forms-query-validation`, `forms-query-view-picker` and several of the
`forms-qd` cases compare the .QRY files byte for byte. It has III+'s habits
too: the bar goes on to the next choice after each one, a closing
parenthesis that has no opening one is passed over without a word, and
leaving a preview makes Exit open on Abandon. A date can be typed as it is
shown (`10/15/85`) and is kept so in the file.

The conditions that count end at the first one without a connection. If
lines are filled in after it, Save writes a file that III+ itself then
refuses with #143, and so does InitechBase (`forms-qd48`, `forms-qd50`).

With SET FIELDS on, the field list and the preview are the view's, related
files included, and the names in the file have their alias.

### Screen builder

`CREATE SCREEN <file>` and `MODIFY SCREEN <file>` (`cmd/screens.c`, an
overlay) run III+'s screen builder: Set Up selects or makes a database and
loads fields, Modify defines the field under the cursor, Options draws boxes
and asks for a text file image, Exit saves or abandons, and F10 goes to the
blackboard and back. Save writes the .SCR and the .FMT that SET FORMAT TO
reads, and puts that format in use; the .TXT is written on leaving. A new
field goes into the database at once and in front; every other change to the
database waits for Save, and its last form stays in the .BAK.

The replay grades every page and file against the genuine captures
`forms-s01-*` ... `forms-s29-*`. In `forms-s19-*` and `forms-s28-*` genuine
III+ opened and saved a .SCR written by InitechBase. III+ leaves RAM in parts
of the .SCR and trailing blanks after an edited line; InitechBase writes
zeros and none, and the replay clears both. Known differences: a field dropped
on another is lost in both, but III+ also leaves the longer field's cells
behind; III+ does not repaint a character typed with Insert on at column 79;
a database made here is listed by its name in capitals. F2 to F9 do not type
their text here. Two safeguards are InitechBase's own. Under SAFETY ON it asks
before Save replaces a .FMT or .TXT that did not come with the opened screen;
genuine III+ replaces both without a word. It also refuses a .SCR that is cut
short.

### View designer

`CREATE VIEW <file>` and `MODIFY VIEW <file>` (`cmd/view_design.c`) run III+'s
view designer: Set Up opens and closes databases with up to seven indexes
each, Relate sets one chain of relations, Set Fields marks the fields of each
database, Options takes a filter and a format file, Exit saves the .VUE or
abandons. It works on the open files themselves: they stay open after Save,
and Abandon opens the earlier ones again, each with its first index as the
master. The replay grades every page and saved file against the genuine
captures `forms-vd01-*` ... `forms-vd41-*`. As in III+ an index that is marked
stays marked, the filter and format belong to the first file of the chain, a
filter that file cannot take is dropped without a word at Save, and a relation
gains a blank each time the view is saved.

A view or a query that cannot be written leaves its designer with the message
of `forms-save-nodir` or, on a full disk, `forms-view-full` and
`forms-query-full`, and a query's condition stays in force. Two differences are
declared. III+ then asks `Abort, Ignore, or Delete old files?`; InitechBase
returns to the dot prompt. III+ leaves an empty file; InitechBase leaves none,
and an earlier file of that name stays whole.

### Label designer

`CREATE LABEL <file>` and `MODIFY LABEL <file>` run III+'s label designer
(Options, Contents and Exit menus, the five predefined sizes, integer and
expression entry, the abandon question, F1) and write the 1034-byte .LBL
that LABEL FORM reads. Every screen and file is graded by the forms replay
against the genuine captures `forms-l01-*` ... `forms-l09-*` and
`forms-q*`.

`LABEL FORM` takes the clauses of `REPORT FORM` that have a meaning for it
(scope, FOR, WHILE, TO FILE) and SAMPLE, which prints a block of asterisks and
asks `Do you want more samples? (Y/N)`. A blank line inside a label closes up
and the text is centred in the label's height (q56, q59). Without a file name
both commands ask for one, and for a table first when none is in use (q57);
a bad word among the clauses gets the message and marker of q60. A label's
bad contents are messages without a number, as REPORT FORM's are.

The label, report and view designers share one line editor for expressions: typing overwrites or
(Ins) inserts, Home and End go by words, Ctrl-T deletes a word, Ctrl-Y the
rest of the line, Ctrl-PgDn zooms the expression to row 21 and Ctrl-PgUp
back, and F10 shows the fields of the table in use with their type and
width; Enter puts the chosen one after the text. In the Contents menu Ctrl-N
opens an empty line and Ctrl-U takes one out. In every menu Home and End go
to the first and the last menu, PgUp and PgDn to the first and the last
item (between columns in the Columns menu), and a menu's initial letter to
that menu. Without a file name the
command asks for one, and for a table first when none is in use; with `?` it
reports `Data Catalog has not been established.`, as genuine III+ does
without a catalog (q07, q08, q09).

### Report designer

`CREATE REPORT <file>` and `MODIFY REPORT <file>` run III+'s report designer (Options, Groups,
Columns, Locate and Exit; the title and heading boxes, integer and
expression entry, the toggles, PgUp/PgDn between columns, Ctrl-N and Ctrl-U
to insert and delete a column, the Report Format
box, F1 between the help box and the Report Format box, the abandon question;
an existing file is loaded) and write the 1990-byte .FRM that REPORT FORM
reads. The forms replay grades every screen and the saved .FRM against the
genuine captures `forms-p01-*` ... `forms-p10-*` and `forms-q*`; p06, p08 and p10 also
run REPORT FORM on the saved file. Genuine III+ leaves RAM in parts of the .FRM (unused heap
offsets, the gap after the heap, each column's fifth byte, the space after
the columns); the replay clears those bytes on both sides and InitechBase
writes them blank. REPORT FORM finds the title, groups and headings through
the footer's expression numbers at 0x7AC, so a column without a heading
(0xFFFF) reads. The integer ranges are those of genuine III+'s RANGE
messages, read off its screen: the mint cannot answer the message, so that
the field stays open after it is [inferred]. A page without room for text is
refused and one too narrow for its columns gets a warning, as in genuine
III+ (q47 ... q50).

REPORT FORM prints every option the designer offers: double space, summary,
page eject before and after printing and after each group, plain page, memo
columns, date and numeric groups (q42 ... q46 against genuine output files).
Its messages for a bad group or column expression have no error number; as in
genuine III+ they print alone and `ON ERROR` does not see them. A form file
that is cut short is `End of file encountered.` (q40). In a text
field F2 to F9 type their text, as at the dot prompt (q63, q64); the menus
ignore them.

### Full-screen forms (initech-p3nn0)

GOLDEN-MASTER item 5 adds `@...SAY/GET` and `READ`. The surface below is
frozen: every behaviour is pinned by a twice-minted real III+ capture in
`tests/xbase_prog_diff/screen-mint/forms-f01-*/` … `forms-f24-*/` (design
cases C01-C18, renamed F because conformance C01-C38 own C-numbers;
whole 80x25 text/attribute pages plus cursor, RESULT transcripts and
DBF/DBT/NDX/MEM readbacks; mint with `make mint-forms`). Declaration,
the pending-GET list, CLEAR GETS/CLEAR cleanup, unformatted rendering
and the editor core have landed and are graded by `test-ibase-gets`
against those captures (values, READKEY codes, field/index write-back,
record bytes). Stage 5 has also landed for the captured subset:
PICTURE masks `A N X ! 9 #` and literals on character GETs, digit-slot
entry on numeric GETs, functions `! B C X (` (in the picture or as a
separate FUNCTION clause) on SAY and GET through the shared TRANSFORM
engine, and SET BELL/INTENSITY/DELIMITERS. The F18 probes added the
Home/End exit chains (READKEY 2 and 3), logical `L`/`Y` pictures and
date SAY pictures. A PICTURE on a date GET refuses #36. Numeric entry
with `,`/`$`/`*` pictures is limited to the captured slot cases.

Installed C: smoke replays F23 on QEMU and Bochs at 8 MiB. It compares
seven complete text pages with attributes and cursor, the exported values
and READKEY codes, the DBF records and the memo bytes against genuine
III+. Genuine III+ also reopens both written tables and verifies that
entering `01/31/00` stored the year 1900. F24 pins signed low-word
narrowing for positioned SAY before the row and column bounds check.

`test-ibase-forms-replay` replays every pinned case on the host: the
captured program and keys run through the dot prompt, and every dump is
compared whole (text, attributes, cursor) with the capture, every export
byte for byte (DBF header date, reserved bytes and field RAM addresses
normalised). Each known disagreement is a `differs` line with its cause in
`tests/forms_replay.cases`; the replay fails when a recorded one starts to
agree. The F20 cases (initech-h6a5v, o9f9i, hyczn, 1ffs3) settle what READ
writes: only a GET a key actually changed is stored (F20a, F20l), an edited
date is read in the SET DATE order with a four-digit year under CENTURY ON
and 1900+yy otherwise (F20b), READ at end of file is `End of file
encountered.` (F20c, F20g), and a field GET is re-resolved at READ by work
area and field position against the table and record current then (F20d,
F20h-F20n): it takes the type and width of the field at that position,
starts from the current record's value, and repaints only the cells a key
changes (F20n shows ZBCD while ZXYZ is stored). A numeric field edits as the
picture its structure implies and is shown formatted when stored (F20d); a
logical GET shows and a logical field stores the typed letter (F20m). READ
leaves the cursor at row 23, column 0 (F02); a READ with
no pending GET takes exactly one key (F01); a command line typed at the dot
prompt leaves READKEY() at 271 (F01-F03). Home/Ctrl-A and End/Ctrl-F move
by words (F21a), Up/Down and Ctrl-E/Ctrl-X keep the cursor's offset (F21b),
Ctrl-R and Ctrl-C exit as PgUp and PgDn, PgDn cannot leave an invalid date,
and a READ with no pending GET leaves READKEY 15 (F21c).
A numeric GET, variable or field, edits as the picture of its own width
and decimals: a digit replaces the cell under the cursor and leaves the
others (F22a `12       0`), Enter drops the cells from the cursor on (F22i
`512.34` stores 5.00 and `1934` typed mid-field stores 19), and every other
key that leaves stores the number as it reads, up to the first blank
(forms-fill-num2: 9 typed over 1234.50, then End, is 91234.50;
forms-fill-num, -num3, -exit, -exit2). Ins, Del and Backspace shift within
the whole or the decimal part (forms-fill-del). Ctrl-T closes up a word
or a run of blanks within the same part (forms-keys-a to -e). Left, Right and Backspace
pass the point and a date's separators and go on to the GET before or
after; READ leaves with READKEY 0 or 1 at its ends, the record form and
BROWSE go to the next record (forms-fill-arrows, forms-arrow-*). The point
right-justifies and repaints the integer part
(F22i); past the last slot a key overwrites it (F22a); under CONFIRM OFF
a full GET of any type goes on to the next: numbers (F22a), dates, logicals
and pictured text (forms-fill-read, forms-fill-pic), in the record editors
too (forms-fill-append, -edit, -browse); an invalid date stays
under `Invalid date. (press SPACE)`, on row 24 with the bar or on row 0
with SCOREBOARD ON (forms-fill-baddate, forms-baddate-*). PgUp, Ctrl-R, Ctrl-W,
Ctrl-End and End on an invalid date stay in READ as PgDn does (F22c,
F22e, F22g). A known, deliberate difference: pressing Up, or Home a
second time at the start of the field, on an invalid date. Real III+
stays in READ and then stops accepting any key (F22f, never pinned
because the capture stalls). InitechBase rings the bell, keeps the
invalid date field active and goes on accepting keys, so the user can
correct the date, as after Enter. Typed dates follow each SET DATE
order (F22b). Esc inside READ never runs ON ESCAPE and leaves READKEY 12,
under SET ESCAPE ON or OFF (F22d). INKEY() is -1 for F2 (the F22c/e/g
barriers); other function keys are uncaptured and stay 0. DBF() is the
drive, the name as USE typed it and `.dbf` when USE supplied the
extension (F22h: `C:form.dbf`, `C:FORM.DBF`, `C:\SUB\FORM.dbf`).

Supported: `@ r,c GET lvalue` and combined `@ r,c SAY expr GET lvalue`
for C/N/D/L memory variables and fields (unqualified name binds the
field when a table is open, `M->` the variable, `alias->` another work
area; the edit lands on the record current when READ runs and open
indexes stay current); `READ`; `CLEAR GETS` (plain CLEAR also empties
the pending list); PICTURE mask characters `A N X ! 9 # L Y . , $ *`
with literal positions on SAY and GET; whole-value functions `! B C X (`
in PICTURE `"@..."` form and as a separate `FUNCTION` clause (both
together: #36, F15c); SET CONFIRM, BELL, INTENSITY and DELIMITERS
ON/OFF and DELIMITERS TO; READKEY's captured exit codes (Enter 15,
Up-exit 4, Down-exit 5, PgUp 6, PgDn 7, Esc/Ctrl-Q 12, Ctrl-End/Ctrl-W
14, +256 when a saved edit changed a buffer). READ waits through the
existing INT 21h raw input path; no new event pump.

Frozen omissions, each refused, never accepted silently. Texts are
verbatim from `spec/ibase/dbase_msg_codes.tsv`; a refusal marked
*subset* is an authored refusal where real III+ accepts the feature,
with the real behaviour pinned in the case named:

- `READ SAVE`: #36, `Unrecognized phrase/keyword in command.` (*subset*; real III+ retains the GET list, F15c.)
- `VALID`, `WHEN` and other later-dialect GET clauses: real III+ itself reports #36 (F15a).
- GET of an undefined name: #12, `Variable not found.`; GET of an expression: #10, `Syntax error.`; non-numeric @ coordinate: #27, `Not a numeric expression.`; non-character PICTURE: #45, `Not a Character expression.`; duplicate GET clause: #36. (All real III+ at the dot prompt, F15a/F15b.)
- No installed or bundled program uses GET/READ today (working-volume and the Y2K/SALAMI accounting programs checked), so no shipping program needs a feature beyond this floor.

The host replay checks F14's screens. Installed smoke replays the keys on
QEMU and Bochs and compares the written values and READKEY codes with the
same genuine capture. It also checks the InitechBase BEL through INT 21h
output. Genuine III+ was silent in this replay. A separate direct PIT
control sounded 896 Hz in the same Bochs capture setup.

### Format files (SET FORMAT TO)

`cmd/format.c` runs a .FMT file in place of the form of READ, EDIT, CHANGE,
APPEND and INSERT. The format belongs to the selected work area, which need
not have a table; `CLOSE FORMAT`, `SET FORMAT TO`, a name without a file and
closing the table drop it, and DISPLAY STATUS names it. Only the file's @
lines and its READs count: a READ starts a new page. With a format the
editors take the whole page, F1 and FIELDS do nothing, Ctrl-Home or
Ctrl-PgDn opens a memo, and Esc gives up what was typed on every page. An
error shows the format's own line. A GET takes `RANGE [<low>],[<high>]`,
checked only for a value that was typed. Pinned in
`screen-mint/forms-r01` to `forms-r16`.

### Data captures (base-owner-4)

`tests/xbase_prog_diff/screen-mint/data-*` are real III+ probes minted twice
with `make mint-forms`, replayed by `test-ibase-forms-replay` like the forms
cases (RESULT.TXT plus every DBF/NDX they write):

- d01, d09 (initech-1x6x2.13): an index with the UNIQUE flag never takes a
  second entry for a key it holds, whatever SET UNIQUE says at the time;
  re-keying the holder removes that key; re-keying a record the index
  omitted is #20 `Record is not in index.` and the record keeps its value.
  An index built without the flag keeps duplicates, new ones after old.
- d02, d06 (initech-qvpw): a character key's width comes from the
  expression, not the current record (empty table, EOF, TRIM all give the
  field width; SUBSTR/LEFT/RIGHT/STR/SPACE their literal length, plain STR
  1, REPLICATE/TRANSFORM 10, CHR 1, DTOC 8; + adds). Over 100 is #23
  `Index is too big (100 char maximum).` before any file exists. A shorter
  value is stored NUL-terminated. The header keeps the expression as typed
  up to TO, blank included, and DISPLAY STATUS prints it verbatim.
- d08: a REPLACE that moves the current record's key continues from its new
  place in index order.
- d04 (initech-nbpj): DATE() reads the system date on every call with its
  century (the PAL year is years since 1900); RUN DATE takes effect at once.
  Blank and invalid dates print `  /  /  `.
- d05, d07 (initech-gmt0): a physically empty table has BOF() and EOF() .T.
  and RECNO() 1; SKIP forward at EOF is #4, back at BOF #38, in any order;
  GO takes an expression; GO past the end is #5 and leaves EOF() .T.
- APPEND BLANK writes a blank logical as a space (d01), not dbf.md's `?`.
- d03, d10 (initech-byc5): 1/0 and MOD(n,0) are never trapped. The result
  prints as asterisks across its display width, carries through arithmetic,
  and every relational with it is .F., `<>` and `#` included; MAX(X,1) is X
  and MIN(X,1) is 1. ABS keeps its argument's width and decimals, MAX/MIN
  take the wider of each. REPLACE of a value too wide for its N field stores
  asterisks and prints `Numeric overflow (data was lost).` as a line, not
  through ON ERROR. Two single points stay recorded disagreements: the width
  of ROUND() (initech-wmna0) and 10^400 comparing like negative infinity
  (initech-stjgk).

The replay compares a DBF up to its EOF mark after the declared records and
treats an NDX node's bytes 2-3, each entry's padding and a short key's bytes
after its NUL as real III+ buffer residue (the two mints agree on them only
because QEMU is deterministic). The live-date half of d04 is replayed with
the mint's DOS clock modelled in the test PAL (`RUN DATE mm-dd-yyyy` sets
it); pal_dos's INT 21h AH=2Ah year transport is graded only on the product
image (factory stage 2).

STR's width, precision, and scientific fallback are checked against the
numfmt, numfmtwide, numround, and phase 4 limits captures.
Known parity limits include exponent pictures, HISTORY growth and
recording/paging, precise token
locations for some dot-prompt errors, ROUND() widths and 10^400 ordering.
Bounded LOCATE misses still need independent capture qualification.
The smoke's LIST and INDEX/
SEEK lines match real III+; its Y2K report uses the authored canon golden:
CTOD('01/31/00') is 1900, A1001 ages -36477 days, and overdue total is 0.00.
The period rollover bug is enforced.

### Structure editor (CREATE, MODIFY STRUCTURE)

`cmd/struct.c` is the full-screen structure editor of III+ 1.1, resident,
with each cell edited by READ's field editor (`include/ibase/forms.h`).
Every screen, key, message and file is pinned by a twice-minted real III+
capture in `tests/xbase_prog_diff/screen-mint/struct-s01-*/` …
`struct-s57-*/` and replayed by `test-ibase-forms-replay`:

- The page (s01): Bytes remaining, the menu box (F1 hides and shows it,
  s13), two columns of field rows (8 rows each under the box, 15 without),
  the status bar on row 22 under STATUS OFF as well, the cell's two help
  lines on rows 23 and 24. More fields than fit scroll the window by whole
  columns. Ctrl-Right and Ctrl-Left pan by one column, PgDn and PgUp by two
  (s12, s36, s44, s46, s49); past the last column they open a new field.
- Ctrl-Home opens the menu Bottom, Top, Field #, Save, Abandon (s18, s19,
  s23, s53), picked with Enter or its letter; Field # asks for a number (s24,
  s39, s40), and Abandon leaves without a question (s25). After its RANGE
  message genuine III+ waits for SPACE, which the mint cannot type, so that
  the box then stays open is [inferred].
- Keys (s03, s04, s08, s11): names are upper-cased letters, digits and
  underscores, a letter first; Space cycles the type C N D L M and a letter
  picks it; D, L and M take their fixed widths; Ctrl-N inserts a row,
  Ctrl-U deletes one; Up, Home and PgUp from a blank row drop it (s43, s45);
  Enter on a blank name in the last row saves (s51); Right and Left run on
  across cells and rows. Home and End go by cells (s33, s37), Ctrl-T deletes
  a word, and Ins shows on the bar (s20). F2 to F10 type their text into a
  cell (s56, s57). A row is not left while its name,
  width or decimals are wrong (s26, s38, s42).
  "Bytes remaining" is recounted only when the cursor changes row (s06).
- Errors, each with "Press any key to continue..." (s03, s06, s08, s13):
  `Illegal data length`, `Illegal Numeric data length`, `Illegal Decimal
  length`, `Field name is already in use.`, `Field type must be C, N, D, L
  or M.`, `Illegal field name`, `Empty structure will not be saved.`
- Leaving: Ctrl-End asks "Press ENTER to confirm.", Esc asks "Are you sure
  you want to abandon operation?" (s02, s11). CREATE without a name asks
  for one; under SAFETY ON an existing file asks before it is overwritten
  (s14). CREATE leaves the new table open and asks "Input data records
  now?" (s01).
- MODIFY STRUCTURE (s05, s07, s09, s10, s15): the table becomes `.BAK` and
  its memo file `.TBK`, both byte for byte; the new table takes the records
  from the backup by field name (a shorter C field is cut), or by position
  when a field was renamed and the answer to "Should data be COPIED from
  backup for all fields?" is Y. Memos are copied into the new `.DBT`. A
  field whose type changes is converted (s16): C to N by VAL, C to D by
  CTOD (rolling over), N to C by STR at the old width and decimals, D to C
  by DTOC, L to C and C to L byte for byte; N to D, D to N and any change
  to or from a memo leave it blank (s10).
- After MODIFY STRUCTURE the table is open again without its indexes,
  whose files stay as they were, and on its last record (s17).

Y to "Input data records now?" opens the APPEND form. In the booted
image `tests/struct-smoke.sh` types s01 (CREATE) and s09 (MODIFY
STRUCTURE) on QEMU and Bochs, grades their pages and files, and genuine
III+ reopens both tables (`tests/write-safety/reopen.sh`).

## Write preservation

The operator's guarantee governs reported failures; this is not crash atomicity.
DBF flush stages the complete image, including +2-to-+1 header normalization.
Incremental NDX changes and DBT append/flush also stage complete images.
COPY FILE, SAVE TO, REPORT, LABEL, ALTERNATE and index builds retain predecessors
through their last fallible validation. Open-table/memo/index output aliases are
refused. A failed SORT, TOTAL, INDEX or COPY FILE into a new name leaves
neither that name nor a stage behind, so the retry under SAFETY ON needs no
ERASE (initech-o9l9; test_ibase_dbsafe retry mode, every fault boundary). ALTERNATE publishes on close and reports write/close failures. Real
III+ full-disk COPY/SAVE captures are destructive; that behavior is not copied.
Sources and detailed fault coverage are in tests/write-safety/README.md.

REPLACE, APPEND BLANK and each APPEND FROM row retain the DBF and every index
predecessor until that record is complete. Earlier completed source rows remain
if a later import fails. PACK holds the table and all indexes through rebuilding
and final navigation. Key extraction reads physical rows without consulting the
obsolete old sequence. REINDEX likewise discards stale navigation only after
validation. The genuine C21 repair compares both rows, both seeks and recnos.

Refused DELETE, RECALL, ZAP and PACK discard rejected arena edits, restoring
record count/cursor and invalidating navigation. Recovery can grow PACK's arena
back to its pre-compaction size. An unreadable predecessor latches further
flushes until a reload succeeds. Fault tests check the next unrelated write,
not just the file snapshot at the reported error.

DOS 3.30 offers no atomic replace through INT 21h. If installation and restoration
both fail, the operator's explicit review ruling applies: InitechBase prints
`Previous file retained as: <exact pathname>` and deletes nothing. The old BAK,
new stage and installed replacement remain available; the original name can be
absent. Kernel initech-7mb66's primitive is not an INT 21h service and is not
called. This metadata double-failure residual remains explicit.

## Independent checks and remaining work

Tier 0 compares real period captures, literal original file bytes and independent
format/property checks. DBF comparisons normalize only volatile header date and
reserved bytes. dbsafe's exhaustive write/short-write/seek/close/rename/open/read/
allocation matrices cover restored handles, retries, multiple indexes and
completed import prefixes. Case selection is tests/conformance/accepted.cases.
Thirty-five conformance captures pass. C33's disk-DO file-budget repair remains
blocked by kernel initech-kyrcw (CLOSE of standard JFT slot 3 falsely succeeds);
its genuine PSP/JFT capture and app checkpoint are recorded in the phase report.
Its expected limit is not changed to fit the kernel defect.

The genuine-III+ leg of smoke reopens target DBF/NDX, C21's repaired pair,
the edited forms table, a host-written memo pair and the +2 table
preserved by an injected flush failure.
It checks exact values, counts and seeks. W4 editor/file comparators remain
self-tests for the Release 2 editors.

Native console checks compare all 4002 character/attribute/cursor bytes against
real supported TE/Enter screens and grade literal redirected SAY cells. The
QMP observer first proves its copied ELF matches the booted system binary.
The native color checks use the documented CGA attributes and HELP.DBS
properties. The dot prompt and BROWSE status bar are compared against
genuine III+ by the host replay. File checks grade exported C21 data; stream checks retain
every internal CR/LF from the complete genuine depth-with transcript. The DOS
return marker must be an executed ECHO, not its input echo. The stack fault emits
the correct full transcript but fails normal return with UD6/HALTED.

Mutation faults live only in patches. Host kills compile and fail the same
independent runtime suite twice. Target static faults must compile every object
and receive the specific linker/call-graph rejection twice. Native faults require
the same independently observed rejection twice. Corrupt/missing media and
retained pointers have explicit format/lifetime oracles. Generic compiler errors,
incomplete guests and timeouts alone earn no kill. No-fault, compiler-error and
native no-fault controls must receive zero kills. Seventy-two active faults were
refreshed contextually after source refactoring and the complete sweep reproved.
See tests/native and mutants/target for the exact target contracts.

Unclaimed legacy emulator journeys remain with the InitechBase owner in
tests/SMOKES.md. The imported helpers build only here; nothing builds from attic.

<!-- interface-declarations -->
These interface declarations for CLAUDE.md "Two interfaces". Pure contracts operate
on caller-owned data; resident bindings are unavailable to disk applications.
Records grant type/layout access only. The audit checks the target make graph,
compiled includes, external symbols and interrupt vectors against these lines.
Interface role: dos
Pure libraries: none.
Interface use-records: kernel/include/dos_oem.h
Interface use-records: kernel/include/initechmz_extended.h
Interface use-records: kernel/include/memory_map.h
Interface compiler-runtime: __divdi3
<!-- end-interface-declarations -->
