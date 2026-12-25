TOP := ..
OUT ?= $(TOP)/build/manuals
BUILD := $(abspath $(OUT))
GEN := $(BUILD)/generated
TOOLS := $(BUILD)/tools
LATEXMK ?= latexmk
LUALATEX ?= lualatex
JOBS ?= 8
CFLAGS ?= -O2 -Wall -Wextra
export LC_ALL := C
export LATEXMK LUALATEX

DOCS := $(wildcard books/*/main.tex books/*/strip.tex)
PDFS := $(patsubst books/%.tex,$(BUILD)/%.pdf,$(DOCS))
DOS_MESSAGES := $(TOP)/kernel/include/dos_messages.json
TPS_RITUAL := $(TOP)/dos/tpsrep/tests/reference/ritual.json
IBASE := $(TOP)/apps/initechbase
I123 := $(TOP)/apps/initech123
I123_MENU := $(I123)/tests/oracles/menu
I123_MENU_INPUTS := $(addprefix $(I123_MENU)/,omissions.tsv descriptions.tsv menu_tree.golden)
LEXER := $(TOP)/turbo/compiler/turbo.pas
GRAMMAR := $(TOP)/turbo/compiler/tests/reference/turbo.ebnf
LEXICAL := books/turbo-initech-programmers-guide/grammar/lexical.ebnf
ENTRIES := $(wildcard books/*/entries/*/.)
SCREENS := $(wildcard books/flair-*/screens/*.grey books/initech123-*/screens/*.grey)
SCREEN_PNGS := $(patsubst books/%,$(GEN)/flair/%,$(subst /screens/,/,$(SCREENS:.grey=.png)))
ENTRY_INDEXES := $(foreach d,$(ENTRIES),$(GEN)/entries-$(word 2,$(subst /, ,$(d)))-$(word 4,$(subst /, ,$(d))).tex)
GENERATED := $(addprefix $(GEN)/,dos_messages.tex dos_messages_device.tex dos_messages_other.tex \
	tps_messages.tex ibase_limits.tex ibase_formats.tex ibase_messages.tex ibase_coercion.tex \
	turbo_keywords.tex railroad.stamp i123_menus.tex i123_functions.tex) $(ENTRY_INDEXES) $(SCREEN_PNGS)
BOOK_SOURCES := $(shell find books examples class common)
SHIFT_REFERENCE := $(wildcard $(TOP)/dos/command/tests/dos33/reference/shift-window/*.txt)
COMMON_INPUTS := $(IBASE)/tests/examples/salary.prg $(IBASE)/tests/examples/salary.txt \
	$(TOP)/kernel/include/dos_banner.txt \
	$(TOP)/dos/tpsrep/tests/reference/tpsparm.dat \
	$(TOP)/dos/tpsrep/tests/reference/tpsrept_expected.txt

.PHONY: all test repro clean smoke mutants
all: $(BUILD)/built $(PDFS)

$(BUILD)/built $(PDFS) &: $(GENERATED) $(BOOK_SOURCES) $(COMMON_INPUTS) $(SHIFT_REFERENCE) Makefile build.sh latexmkrc fonts.lock
	rm -f "$(BUILD)/built"
	sha256sum --quiet -c fonts.lock
	sh build.sh "$(BUILD)" "$(GEN)" "$(JOBS)"
	touch "$(BUILD)/built"

$(TOOLS)/%: tools/%.c Makefile
	@mkdir -p "$(@D)"
	$(CC) $(CPPFLAGS) $(CFLAGS) -o "$@" "$<"

$(TOOLS)/ibase_tables: tools/ibase_tables.c $(wildcard $(IBASE)/include/ibase/*.h) $(GEN)/ibase_limits.h Makefile
	@mkdir -p "$(@D)"
	$(CC) $(CPPFLAGS) $(CFLAGS) -I$(IBASE)/include -I$(GEN) -o "$@" "$<"

$(GEN)/ibase_limits.h: $(IBASE)/cmd/flow.c $(IBASE)/cmd/proc.c $(IBASE)/cmd/report.c Makefile
	@mkdir -p "$(@D)"
	@awk '$$1 == "#define" && $$2 ~ /^(FLOW_MAX_MEMVARS|FLOW_MAX_NAME|FLOW_MAX_LINELEN|FLOW_MAX_SCOPE|P_MAX_ARGS|RP_COLS)$$/ { print $$1, $$2, $$3 }' \
		$(filter %.c,$^) > "$@.tmp" && mv "$@.tmp" "$@"

$(GEN)/dos_messages.tex $(GEN)/dos_messages_device.tex $(GEN)/dos_messages_other.tex &: $(TOOLS)/pubs_msgtable $(DOS_MESSAGES)
	@mkdir -p "$(GEN)"
	@set -eu; for group in all device other; do \
		case $$group in all) name=dos_messages;; *) name=dos_messages_$$group;; esac; \
		"$<" "$(DOS_MESSAGES)" "$$group" > "$(GEN)/$$name.tex.tmp"; \
		mv "$(GEN)/$$name.tex.tmp" "$(GEN)/$$name.tex"; \
	done

$(GEN)/tps_messages.tex: $(TOOLS)/tps_inventory $(TPS_RITUAL)
	@mkdir -p "$(@D)"
	@"$<" tex "$(TPS_RITUAL)" > "$@.tmp" && mv "$@.tmp" "$@"

$(GEN)/ibase_%.tex: $(TOOLS)/ibase_tables $(IBASE)/spec/ibase/xbase_coercion.json
	@mkdir -p "$(@D)"
	@"$<" "$*" $(if $(filter coercion,$*),"$(word 2,$^)") > "$@.tmp" && mv "$@.tmp" "$@"

# The Initech 123 suite checks this projection against the actual 123.MNU.
$(GEN)/i123_menus.tex: $(I123_MENU)/project.awk $(I123_MENU_INPUTS) tools/i123-menus.awk
	@mkdir -p "$(@D)"
	@awk -f "$<" $(I123_MENU_INPUTS) > "$@.menu"
	@awk -f tools/i123-menus.awk "$@.menu" > "$@.tmp" && mv "$@.tmp" "$@"

$(GEN)/i123_functions.tex: tools/i123-functions.awk $(I123)/include/i123/wk1_formula.h
	@mkdir -p "$(@D)"
	@awk -f "$<" "$(word 2,$^)" > "$@.names"
	@test -s "$@.names"
	@sort "$@.names" | awk '{ print "\\noindent\\texttt{" $$1 "}\\hfill " $$2 "\\par" }' \
		> "$@.tmp" && mv "$@.tmp" "$@"

$(GEN)/turbo_keywords.tex: $(LEXER) tools/keywords.sh
	@mkdir -p "$(@D)"
	@sh tools/keywords.sh "$<" > "$@.tmp" && mv "$@.tmp" "$@"

$(GEN)/railroad.stamp: $(TOOLS)/railroad $(GRAMMAR) $(LEXICAL)
	@mkdir -p "$(@D)"
	"$<" tikz "$(GRAMMAR)" "$(GEN)"
	"$<" tikz-lexical "$(LEXICAL)" "$(GEN)"
	@touch "$@"

define entry_index
$(GEN)/entries-$(word 2,$(subst /, ,$(1)))-$(word 4,$(subst /, ,$(1))).tex: entry-index.sh $(1) $(wildcard $(1)/*.tex)
	@mkdir -p "$$(@D)"
	@sh entry-index.sh "$(1)" > "$$@.tmp" && mv "$$@.tmp" "$$@"
endef
$(foreach dir,$(ENTRIES),$(eval $(call entry_index,$(dir))))

define screen_png
$(patsubst books/%,$(GEN)/flair/%,$(subst /screens/,/,$(1:.grey=.png))): $(1) $(TOOLS)/flair_grey
	@mkdir -p "$$(@D)"
	@"$(TOOLS)/flair_grey" png "$$<" "$$@"
endef
$(foreach screen,$(SCREENS),$(eval $(call screen_png,$(screen))))

# The FLAIR books whose Finder menus are checked against the product.
FINDER_MENU_BOOKS := flair-quick-reference flair-users-guide

test: all
	sh tests/check.sh "$(BUILD)" $(patsubst books/%.tex,%,$(DOCS))
	sh tests/finder-menus.sh "$(BUILD)" $(FINDER_MENU_BOOKS)

repro: all
	@set -eu; \
	other=$$(mktemp -d "$(BUILD)/repro.XXXXXX"); \
	trap 'rm -rf "$$other"' EXIT HUP INT TERM; \
	$(MAKE) OUT="$$other" JOBS="$(JOBS)" all; \
	for pdf in $(patsubst books/%.tex,%.pdf,$(DOCS)); do \
		cmp "$(BUILD)/$$pdf" "$$other/$$pdf"; \
	done; \
	printf '%s\n' 'Manual PDF reproduction passed'

# Books whose screens have been replayed on the release candidate
# (initech-ipu5); the others are added as each is replayed.
REPLAYED := initechdos-users-guide initechdos-reference tps-report-generator \
	initechbase-volume-one flair-users-guide
# Figures captured from the shipped desktop.
FLAIR_REPLAYED := flair-getting-started flair-users-guide flair-accessories initech123-reference
# Books whose dot-prompt transcripts are replayed in INITBASE.EXE.
IBASE_REPLAYED := initechbase-volume-one initechbase-volume-two
IWORD_REPLAYED := initechword-reference initechword-workbook

# The Turbo Initech books' programs, listings and messages are replayed
# through the shipped compiler source and run on the shipped image.
smoke: all
	+$(MAKE) -C $(TOP) image
	+$(MAKE) -C $(TOP)/turbo/compiler all
	cd $(TOP) && sh manuals/tests/screens.sh "$(BUILD)/smoke" $(REPLAYED)
	cd $(TOP) && sh manuals/tests/turbo.sh "$(BUILD)" "$(BUILD)/smoke/turbo"
	cd $(TOP) && sh manuals/tests/flair-screens.sh "$(BUILD)/smoke-flair" $(FLAIR_REPLAYED)
	cd $(TOP) && sh manuals/tests/ibase-screens.sh "$(BUILD)/smoke-ibase" $(IBASE_REPLAYED)
	cd $(TOP) && sh manuals/tests/iword-screens.sh "$(BUILD)" "$(BUILD)/smoke-word" $(IWORD_REPLAYED)

.PHONY: smoke-word
smoke-word: all
	+$(MAKE) -C $(TOP) image
	cd $(TOP) && sh manuals/tests/iword-screens.sh "$(BUILD)" "$(BUILD)/smoke-word" $(IWORD_REPLAYED)

mutants:
	@printf '%s\n' 'The manuals mutation sweep is not implemented.' >&2
	@false

clean:
	rm -rf "$(BUILD)"
