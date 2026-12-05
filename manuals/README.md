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

The legacy route for that check was claimed from the attic and is not
built yet: `screens/` holds the practice-diskette files and the QEMU
capture scripts, `tests/legacy/` the screen and transcript replays and
the shipped-surface inventories, `tests/denylist.txt` and
`tests/pubs_inconsistencies.json` the vocabulary denylist and the
register of tolerated inconsistencies, and `tools/mint_invoice_dbf.c`
the INVOICE.DBF minter. They still name legacy paths and codenames
inside; porting each onto `factory/emu` and the shipped image is
initech-ipu5's work, and `make smoke` stays red until it is done.

The current startup instructions are for the default distribution checked
in the image build. Validation uses 8 MiB with ACPI disabled in QEMU and
`megs: 8` in Bochs. The staged installed C: variant was also verified, both
alone and with an attached A: data volume. Startup text and the current
InitechBase directory figure follow the default selection. The original
practice-volume and CHKDSK captures are retained for comparison.
