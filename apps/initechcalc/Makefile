TOP := $(abspath ../..)
COMPONENT := apps/initechcalc
include $(TOP)/mk/config.mk
# Host-only worksheet sources; target code links the owner's public archive.
CORE := $(TOP)/apps/initech123/core/sheet.c $(TOP)/apps/initech123/core/fmt.c $(TOP)/apps/initech123/fs/wk1.c $(TOP)/apps/initech123/core/formula.c $(TOP)/apps/initech123/core/range.c $(TOP)/apps/initech123/core/eval.c $(TOP)/apps/initech123/core/recalc.c
CORE_INC := -I$(TOP)/apps/initech123/include
TENANT_SRCS := calc.c
HOST_INCLUDES := -Iinclude $(CORE_INC) -I$(TOP)/sdk/include -I$(TOP)/sdk/host -I$(TOP)/flair/include
HOST_TESTS := test_calc_tenant test_calc_file_copy test_calc_save_safety test_calc_frame test_calc_paint test_calc_picture
$(foreach t,$(HOST_TESTS),$(eval $(t)_SRCS := tests/$(t).c $(CORE)))
$(foreach t,$(HOST_TESTS),$(eval $(t)_LIBS := $(TOP)/build/sdk/host/libtbx_host.a))
$(foreach t,$(HOST_TESTS),$(eval $(t)_DEPS := $(TOP)/build/sdk/host/libtbx_host.a))
test_calc_tenant_COUNT_PATTERN := ^test_calc_tenant: ([0-9]+) checks.*$$
test_calc_file_copy_COUNT_PATTERN := ^test_calc_file_copy: ([0-9]+) checks.*$$
test_calc_save_safety_COUNT_PATTERN := ^test_calc_save_safety: ([0-9]+) checks.*$$
test_calc_save_safety_ENV := sh tests/save-safety.sh
test_calc_frame_COUNT_PATTERN := ^test_calc_frame: ([0-9]+) checks.*$$
test_calc_frame_ENV := FRAME_TSV=$(TOP)/goldens/frame/transcription.tsv sh tests/frame-content.sh
test_calc_frame_LIBS += -lm
test_calc_paint_COUNT_PATTERN := ^test_calc_paint: ([0-9]+) checks.*$$
# The full repaint against a picture built from goldens/frame (initech-dbdp3).
test_calc_picture_COUNT_PATTERN := ^test_calc_picture: ([0-9]+) checks.*$$
test_calc_picture_ENV := FRAME_TSV=$(TOP)/goldens/frame/transcription.tsv FRAME_GEOM=$(TOP)/goldens/frame/geometry.tsv
test_calc_picture_LIBS += -lm
# The booted chart against goldens/frame, run by tests/smoke/verify.sh.
EXTRA_HOST_TESTS := frame_pixels frame_compare
frame_pixels_SRCS := tests/frame-pixels.c
frame_pixels_LIBS := -lm
# The still beside the booted screen, for the operator (not graded).
frame_compare_SRCS := tests/frame-compare.c
include $(TOP)/mk/host-test.mk
TENANT := calc
TENANT_EXE := CALC.EXE
TENANT_CPPFLAGS := -Iinclude $(CORE_INC) -I$(TOP)/flair/include
include $(TOP)/mk/tenant.mk
TENANT_OBJ += $(TOP)/build/apps/initech123/libi123.a
$(OUT)/$(TENANT).base.elf $(OUT)/$(TENANT).probe.elf: $(TOP)/build/apps/initech123/libi123.a
.PHONY: worksheet-library
worksheet-library:
	+$(MAKE) -C $(TOP)/apps/initech123 OUT=$(TOP)/build/apps/initech123 TESTS= MAKEOVERRIDES= all
$(TOP)/build/apps/initech123/libi123.a: | worksheet-library
TARGET_ARTIFACTS := $(TENANT_IMAGE)
include $(TOP)/mk/import-check.mk
include $(TOP)/mk/mutants.mk
smoke: all $(HOST_OUT)/frame_pixels $(HOST_OUT)/frame_compare
	+$(MAKE) -C $(TOP) image
	sh $(TOP)/factory/smoke-desktop.sh
all: $(OUT)/LEDGER.TXT $(OUT)/MICHAEL.CFG
$(OUT)/LEDGER.TXT: data/LEDGER.TXT | $(OUT)
	cp $< $@
$(OUT)/MICHAEL.CFG: data/MICHAEL.CFG | $(OUT)
	cp $< $@
$(HOST_OUT)/ledgergen: tests/calc_ledger_gen.c FORCE
	$(call run-command,$(HOSTCC) $(HOST_CFLAGS) $< -o $@)
.PHONY: ledger-data
ledger-data: $(HOST_OUT)/ledgergen
	@$< include/calc_ledger.json > $(OUT)/ledger.generated.h
	@cmp include/calc_ledger.h $(OUT)/ledger.generated.h
test-build: ledger-data
$(TOP)/build/sdk/host/libtbx_host.a:
	+$(MAKE) -C $(TOP)/sdk OUT=$(TOP)/build/sdk TESTS= MAKEOVERRIDES= host
