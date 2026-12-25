# Manuals

Electronic manuals and the InitechWord keyboard reference. Run `make -j16`
here to typeset them into `../build/manuals/<book>/`. The book PDF is
`main.pdf`. Standalone cover and spine layouts belong to the physical
edition.

The build uses GNU make, a host C compiler, LuaLaTeX, latexmk, makeindex,
the TeX Live packages used by the house class, and the fonts in
`fonts.lock`. The TeX edition date is 1 March 1992. The class suppresses
PDF timestamps and trailer IDs. `make repro` builds in a second directory
and compares the PDFs byte for byte.

`make test` builds every PDF, checks its metadata and TeX read manifest,
and compares registered InitechDOS commands and TPS Report Generator
message IDs with product sources. InitechDOS messages come from the kernel
catalogue. InitechBase message and format tables come from its public
headers, with selected limits from its engine source and worked examples
from its tests. The DOS system manifest identifies the shipped utilities.
Turbo Initech supplies the lexer and grammar. FLAIR and InitechWord
illustrations use captures retained with the books. The PDF checks use
Poppler's `pdfinfo`.

The Initech 123 Reference uses the component's independently checked menu
projection and compiler token table for its directories. The Setting Up
and Tutorial forecast prints the two outcomes captured from the built
distribution. The PDF check compares the printed rows with those captures.

The design sources are indexed in the local `initech-manuals-ref/SOURCES.md`.
The legacy publications design reference is at
`legacy-final:docs/pubs/DESIGN-REFERENCE.md`. The source titles remain
drafts until the final-image captures and transcripts are checked under
initech-ipu5.

`make smoke` builds the product image and replays the console screens of
the books named in the Makefile's REPLAYED list on it
(`screens/replay.sh`: QEMU, the installed C: disk, the practice diskette
minted from `screens/disk` as drive A, the console read back exactly),
then compares each capture with the screen the book prints. The page prints
the capture as it is; the comparison (`tests/screens.sh`) leaves two kinds of
number free: the running clock of InitechBase's designer screens, and, on
screens of the installed C: disk, the space the shipped files take and leave
free, which moves with every program. Everything else is compared byte for
byte. `SCREENS_ONLY="name ..."` replays only the screens named.
A book joins the list when its replay under initech-ipu5 is done.
A screen of disk kind `samples` is taken inside InitechBase, with the Sample
Programs and Utilities diskette in drive A; `screens/replay.sh` lists the
kinds and the names of the keys. `\Screen[from=N,rows=N]` prints a part of a
screen and refuses to leave out a row that holds text.
It then runs `tests/turbo.sh` on the Turbo Initech books: every program
they print is compiled by Free Pascal (the independent reader) and by the
shipped compiler source, and the output both print must equal the book's;
every compiler listing and message is regenerated and compared; and every
compiled program is run in one boot of the image, with the User's Guide's
`TURBO HELLO.PAS` and a redirected program.
`tests/legacy/` still holds the legacy transcript replays and inventories
not yet ported.

The InitechBase books' dot-prompt examples (`books/initechbase-*/examples`:
`<stem>.dot` is typed, `<stem>.txt` is printed) are regenerated from the
repository root with `sh manuals/screens/ibase-transcripts.sh <work dir>
<book>...`: `tools/ibase_replay.c` runs the shipped dot-prompt loop over the
host PAL on a fresh copy of the Sample Programs and Utilities diskette
(`tools/ibase_sample_disk.c`, `examples/initechbase/disk`) and lays the output
out as INITBASE.EXE's console does. `make smoke` runs every session in
INITBASE.EXE on the shipped image (`screens/ibase-replay.sh`) and compares
the screen with the printed transcript (`tests/ibase-screens.sh`). Each
session is its own boot; REPLAY_JOBS of them (default 32) run at once from
one queue, about four minutes for both books;
`REPLAY_ONLY="stem ..."` runs only the sessions named. A
transcript the image does not yet reproduce is listed with its product fault
in `tests/ibase-known.txt`.

The current startup instructions are for the default distribution checked
in the image build. Validation uses 8 MiB with ACPI disabled in QEMU and
`megs: 8` in Bochs. The staged installed C: variant was also verified, both
alone and with an attached A: data volume. Startup text and the current
InitechBase directory figure follow the default selection. The original
practice-volume and CHKDSK captures are retained for comparison.

The FLAIR and Initech 123 figures are captured from the shipped desktop by
`screens/flair-replay.sh`, one boot per figure, from each book's
`screens/REPLAY` list and `.trace` files; `make smoke` replays the books in
FLAIR_REPLAYED and compares every grey listing byte for byte.


The InitechWord Reference and Workbook are replayed by `make smoke-word`,
also the fifth part of `make smoke`. The two books and their independent
sessions can run in parallel. Each chain in `tests/iword-chains.txt` has its
own work disk, ordered so that a later lesson can retrieve the files saved
in earlier lessons. `IWORD_REPLAY_JOBS` sets the number of concurrent chains.
The check compares the 24 text rows of each printed screen.
