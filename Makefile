# InitechOS -- top level. This file only composes components. Each
# component builds and tests itself; see CLAUDE.md.
override TOP := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
# Preserve an optional subset while registering the complete list.
ifneq ($(origin COMPONENTS),undefined)
override SELECTED_COMPONENTS := $(COMPONENTS)
endif
# Components in the new tree, in dependency order, one per line so that
# parallel imports merge without conflicts.
override COMPONENTS :=
override COMPONENTS += boot
override COMPONENTS += kernel
override COMPONENTS += dos
override COMPONENTS += flair/region
override COMPONENTS += flair
override COMPONENTS += flair/desktop
override COMPONENTS += sdk
override COMPONENTS += apps/initech123
override COMPONENTS += apps/initechword
override COMPONENTS += apps/initechbase
override COMPONENTS += apps/calculator
override COMPONENTS += apps/notepad
override COMPONENTS += apps/initechtext
override COMPONENTS += apps/controlpanels
override COMPONENTS += apps/initechcalc
override COMPONENTS += apps/initechpaint
override COMPONENTS += apps/fonts
override COMPONENTS += apps/ctenant
override COMPONENTS += turbo
override COMPONENTS += system
override REGISTERED_COMPONENTS := $(COMPONENTS)
override REGISTERED_TEST_COMPONENTS := $(REGISTERED_COMPONENTS) manuals
override TEST_COMPONENTS := $(REGISTERED_TEST_COMPONENTS)
ifneq ($(origin SELECTED_COMPONENTS),undefined)
override COMPONENTS := $(SELECTED_COMPONENTS)
override TEST_COMPONENTS := $(SELECTED_COMPONENTS)
endif
.DEFAULT_GOAL := help
CERT_STRICT ?= 0
.PHONY: help all test smoke image cert clean status corpus test-start $(addprefix test-,$(TEST_COMPONENTS))
help:
	@echo 'make [-j] test | image | dist | smoke | repro | status | cert'
	@echo 'registered components: $(REGISTERED_COMPONENTS)'
cert:
	+@CERT_STRICT=$(CERT_STRICT) sh factory/cert.sh
all:
	@for c in $(COMPONENTS); do $(MAKE) --no-print-directory -C $$c all || exit 1; done
# Per-invocation scratch, removed after summary; never a global green stamp.
ifneq ($(filter test%,$(MAKECMDGOALS)),)
override TEST_RUN := $(shell mkdir -p $(TOP)/build/test && mktemp -d $(TOP)/build/test/run.XXXXXX)
endif
corpus:
	@$(MAKE) --no-print-directory -f goldens/preflight.mk verify
test-start:
	@date +%s > $(TEST_RUN)/start
	@$(MAKE) --no-print-directory -f goldens/preflight.mk verify
# The same declaration drives ordering, the graph display and boundary audit.
include mk/dependencies.mk
$(foreach c,$(TEST_COMPONENTS),$(eval test-$(c): $(addprefix test-,$(filter $(TEST_COMPONENTS),$(if $(filter undefined,$(origin TEST_DEPENDS_$(c))),$(DEPENDS_$(c)),$(TEST_DEPENDS_$(c)))))))
.PHONY: dependencies dependency-check
dependencies:
	@$(foreach c,$(REGISTERED_COMPONENTS),echo '$(c): $(DEPENDS_$(c))';)
# Every component `make test` registers, including test-only ones (manuals).
.PHONY: host-registry
host-registry:
	@$(foreach c,$(REGISTERED_TEST_COMPONENTS),echo '$(c):';)
dependency-check:
	@mkdir -p build/dependencies
	@$(foreach c,$(REGISTERED_COMPONENTS),sh factory/testlib/dependency-query.sh '$(TOP)' '$(c)' '$(MAKE)' build/dependencies/$(subst /,_,$(c)).make || exit 1; awk -v root=$(TOP) -v component=$(c) -v components='$(REGISTERED_COMPONENTS) boot factory factory/mz turbo/seed turbo/compiler' -v declared='$(DEPENDS_$(c))' -f factory/testlib/build-deps.awk build/dependencies/$(subst /,_,$(c)).make.parent || exit 1;)
test-start: dependency-check
.PHONY: factory-test
factory-test:
	+$(MAKE) --no-print-directory -C factory test
test-start: factory-test
$(addprefix test-,$(TEST_COMPONENTS)): private export INITECH_CORPUS_VERIFIED := 1
ifneq ($(filter manuals,$(TEST_COMPONENTS)),)
# LuaTeX writes auxiliaries and a font cache. Use this test invocation's directory.
test-manuals: private export OUT := $(TEST_RUN)/manuals
endif
$(addprefix test-,$(TEST_COMPONENTS)): test-%: | test-start
	+@rc=0; log=$(TEST_RUN)/$(subst /,_,$*).log; \
	  $(MAKE) --no-print-directory -C $* test > $$log 2>&1 || rc=1; cat $$log; \
	  awk -v component=$* -f factory/testlib/component-result.awk $$log || rc=1; \
	  echo $$rc > $(TEST_RUN)/$(subst /,_,$*).result
test: test-start $(addprefix test-,$(TEST_COMPONENTS))
	@fail=0; run=0; for f in $(TEST_RUN)/*.result; do \
	  [ -f "$$f" ] || continue; run=$$((run+1)); fail=$$((fail+$$(cat "$$f"))); done; \
	echo "registered $(words $(REGISTERED_TEST_COMPONENTS)), run $$run; elapsed $$(($$(date +%s)-$$(cat $(TEST_RUN)/start)))s"; \
	rm -rf $(TEST_RUN); \
	if [ $$fail -ne 0 ]; then echo "$$fail component(s) RED"; exit 1; \
	elif [ $$run -ne $(words $(REGISTERED_TEST_COMPONENTS)) ] || [ "$(sort $(TEST_COMPONENTS))" != "$(sort $(REGISTERED_TEST_COMPONENTS))" ] || [ "$(origin TESTS)" != undefined ]; then echo 'SUBSET GREEN (not ALL GREEN)'; \
	else echo 'ALL GREEN'; fi
status: export INITECH_CORPUS_VERIFIED := 1
status: corpus
	@sh factory/testlib/status.sh $(COMPONENTS)
clean:
	rm -rf -- "$(TOP)/build"

.PHONY: boot-build catalog dos-build kernel-build factory-build run run-bochs repro dist
boot-build: catalog
	$(MAKE) -C boot
catalog:
	$(MAKE) -C kernel $(TOP)/build/kernel/dos_messages.h $(TOP)/build/kernel/dos_messages.inc
dos-build: catalog
	$(MAKE) -C dos
kernel-build: dos-build
	$(MAKE) -C kernel
factory-build:
	$(MAKE) -C factory
# system/Makefile rebuilds its archives in an order-only step; under -j the
# link in that same invocation can miss them, so the components are made
# first and the image refuses a system older than any input (initech-ktd5j).
image: boot-build system-build factory-build
	BIG_KERNEL="$(BIG_KERNEL)" sh factory/image/system-fresh.sh
	$(MAKE) -C factory image
# Components with their own emulator session on the product image
# (`make -C <component> smoke`), one per line.
override REGISTERED_SMOKE_COMPONENTS := boot kernel turbo apps/initechbase
SMOKE_COMPONENTS ?= $(REGISTERED_SMOKE_COMPONENTS)
.PHONY: smoke-selection
smoke-selection:
	@INITECH_FULL_SMOKE=1 sh factory/smoke-selection.sh components '$(SMOKE_COMPONENTS)' '$(REGISTERED_SMOKE_COMPONENTS)'
	@INITECH_FULL_SMOKE=1 sh factory/smoke-selection.sh InitechBase-emulators "$${IBASE_SMOKE_CPUS-qemu bochs}" 'qemu bochs'
	@INITECH_FULL_SMOKE=1 sh factory/smoke-selection.sh desktop-journeys "$$(sed '/^[[:space:]]*\#/d; /^[[:space:]]*$$/d' $${DESKTOP_JOURNEYS:-factory/desktop-journeys.list})" "$$(sed '/^[[:space:]]*\#/d; /^[[:space:]]*$$/d' factory/desktop-journeys.list)"
	@INITECH_FULL_SMOKE=1 sh factory/smoke-selection.sh Turbo-emulators "$${TURBO_EXEC_EMULATORS-qemu bochs}" 'qemu bochs'
	@INITECH_FULL_SMOKE=1 sh factory/smoke-selection.sh Turbo-paths "$${TURBO_EXEC_PATHS-seed hosted hosted-flat resident resident-flat}" 'seed hosted hosted-flat resident resident-flat'
	@INITECH_FULL_SMOKE=1 sh factory/smoke-selection.sh Turbo-sources "$${TURBO_EXEC_SOURCES-$$(echo turbo/compiler/fixtures/gen*.pas turbo/tests/execution/*.pas)}" "$$(echo turbo/compiler/fixtures/gen*.pas turbo/tests/execution/*.pas)"
SMOKE_LEG = sh factory/smoke-leg.sh
smoke: export INITECH_FULL_SMOKE := 1
smoke: smoke-selection image
	+$(MAKE) $(if $(filter -j%,$(MAKEFLAGS)),,-j48) -k --output-sync=target smoke-legs
	@echo 'FULL SMOKE GREEN: factory DOS/shell-fidelity/programs/desktop/frame/first-start, FILE COPY + $(REGISTERED_SMOKE_COMPONENTS); QEMU + Bochs'

# The image is complete before these independent readers take their disk copies.
# Each leg is split into its independent boots so that the slowest single
# boot, not a chain of them, sets the wall time; -j48 leaves room for all
# of them (about 35 jobs) on this 64-core machine.
FILECOPY_CASES_ALL := $(shell sed -n "s/^case_list=[^']*'\([^']*\)'}\$$/\1/p" flair/tests/smoke-filecopy.sh)
TURBO_SMOKE_LEGS := $(shell sed -n 's/^smoke-on-image: *//p' turbo/Makefile)
TURBO_SOURCES := $(wildcard turbo/compiler/fixtures/gen*.pas turbo/tests/execution/*.pas)
TURBO_SHARDS := 1 2 3 4 5
.PHONY: smoke-legs smoke-dos smoke-shell-fidelity smoke-programs smoke-desktop smoke-frame smoke-first-start smoke-filecopy smoke-frontend $(addprefix smoke-,$(SMOKE_COMPONENTS)) $(addprefix smoke-filecopy-,$(FILECOPY_CASES_ALL)) smoke-turbo-build smoke-turbo-legs $(addprefix smoke-turbo-execution-,$(TURBO_SHARDS))
smoke-legs: smoke-dos smoke-shell-fidelity smoke-programs smoke-desktop smoke-frame smoke-first-start smoke-filecopy $(addprefix smoke-,$(SMOKE_COMPONENTS))
smoke-dos:
	$(SMOKE_LEG) dos sh factory/smoke.sh
smoke-shell-fidelity:
	$(SMOKE_LEG) shell-fidelity sh factory/smoke-shell-fidelity.sh
smoke-programs smoke-desktop smoke-frame smoke-kernel: | smoke-frontend
smoke-frontend:
	+$(MAKE) -s -f factory/desktop-tools.mk desktop-bochs
smoke-programs:
	+$(SMOKE_LEG) programs $(MAKE) -C factory smoke-programs
smoke-first-start: | smoke-frontend
	+$(SMOKE_LEG) first-start $(MAKE) -C factory smoke-first-start
smoke-desktop:
	$(SMOKE_LEG) desktop sh factory/smoke-desktop.sh
# GOLDEN-MASTER item 3: the frame scene, one boot on each emulator.
smoke-frame:
	$(SMOKE_LEG) frame sh factory/smoke-frame.sh
# FLAIR's FILE COPY session (what `make -C flair smoke` runs after the image),
# one boot per case, all at once; the cases are the script's own default list.
smoke-filecopy: $(addprefix smoke-filecopy-,$(FILECOPY_CASES_ALL))
	@test -n '$(FILECOPY_CASES_ALL)' || { echo 'FAIL smoke: no FILE COPY cases in flair/tests/smoke-filecopy.sh' >&2; exit 1; }
# Static pattern rules: make never searches implicit rules for a .PHONY
# target, so a plain pattern rule here would "pass" with no recipe.
$(addprefix smoke-filecopy-,$(FILECOPY_CASES_ALL)): smoke-filecopy-%:
	FILECOPY_CASES=$* FILECOPY_SMOKE_OUT=build/flair/smoke-filecopy/$* $(SMOKE_LEG) filecopy-$* sh flair/tests/smoke-filecopy.sh
$(addprefix smoke-,$(filter-out turbo,$(SMOKE_COMPONENTS))): smoke-%:
	+$(SMOKE_LEG) $* $(MAKE) -C $* smoke-on-image
# Turbo's smoke-on-image legs: execution runs its 200-program matrix per
# emulator in five round-robin shards of its sources (every source in exactly
# one shard), the other legs as turbo defines them.
smoke-turbo: smoke-turbo-legs $(addprefix smoke-turbo-execution-,$(TURBO_SHARDS))
	@case ' $(TURBO_SMOKE_LEGS) ' in *' smoke-execution '*) ;; *) echo 'FAIL smoke: turbo smoke-on-image has no smoke-execution' >&2; exit 1;; esac
	@test $(words $(TURBO_SOURCES)) -gt 0
smoke-turbo-legs $(addprefix smoke-turbo-execution-,$(TURBO_SHARDS)): | smoke-turbo-build
smoke-turbo-build:
	+$(MAKE) -C turbo all $(TOP)/build/turbo/smoke/TIMER.COM
smoke-turbo-legs:
	+$(SMOKE_LEG) turbo $(MAKE) -C turbo $(filter-out smoke-execution,$(TURBO_SMOKE_LEGS))
$(addprefix smoke-turbo-execution-,$(TURBO_SHARDS)): smoke-turbo-execution-%:
	mkdir -p build/turbo/smoke/execution
	TURBO_EXEC_SOURCES="$$(i=0; for s in $(TURBO_SOURCES); do i=$$((i+1)); [ $$(((i-1)%$(words $(TURBO_SHARDS))+1)) -ne $* ] || printf '%s ' "$$s"; done)" \
	TURBO_EXEC_OUT=$$(mktemp -d build/turbo/smoke/execution/shard$*.XXXXXX) \
	$(SMOKE_LEG) turbo-execution-$* sh turbo/tests/execution/run.sh
# The ready-made distribution: build/dist/InitechOS.tar (GM item 8), with
# the manuals, read back from the tar once it is made.
dist: image
	+$(MAKE) -C manuals
	sh factory/image/dist.sh
	sh factory/image/tests/dist-contents.sh build/dist/InitechOS.tar
run run-bochs:
	+sh factory/image/run.sh "$(MAKE)" "$@"
repro:
	sh factory/repro.sh
.PHONY: system-build
system-build: kernel-build
	$(MAKE) -C system components
	$(MAKE) -C system
.PHONY: desktop-apps
desktop-apps:
	$(MAKE) -C apps/initechbase
	+sh factory/desktop-build.sh
system-build: desktop-apps
# The working volume installs TURBO.COM (system/working-volume.list).
.PHONY: turbo-build
turbo-build:
	$(MAKE) -C turbo/compiler $(TOP)/build/turbo/compiler/TURBO.COM
system-build: turbo-build
