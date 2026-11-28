TOP := $(abspath ../..)
COMPONENT := apps/initechword
include $(TOP)/mk/config.mk
# Keep all property sessions; optimize the hosted editor and reference models.
HOST_CFLAGS += -O2

CORE := $(wildcard core/*.c) fs/wp5.c
LOCAL_INC := -Iinclude
HOST_CORE := $(addprefix $(OUT)/host-core/,$(CORE:.c=.o))
# The app interface. The face includes nothing else from outside.
FACE_INC := -I$(TOP)/sdk/include -I$(TOP)/sdk/host -I$(TOP)/flair/include
HOST_INCLUDES := $(LOCAL_INC) -I$(TOP)/factory/testlib
HOST_TESTS := test_iword_core test_iword_codes test_iword_wp5_roundtrip \
 test_iword_reveal_codes test_iword_face test_iword_face_small \
 test_iword_fkeys test_iword_search test_iword_listfiles test_iword_listfiles_ops \
 test_iword_replace test_iword_undo test_iword_setup test_iword_save test_iword_retrieve test_iword_move test_iword_commands test_iword_quit
FACE_TESTS := face face_small fkeys search listfiles listfiles_ops replace undo setup save retrieve move commands quit
test_iword_commands_SRCS := tests/test_iword_commands.c
test_iword_quit_SRCS := tests/test_iword_quit.c
$(foreach t,core codes,$(eval test_iword_$(t)_SRCS := tests/test_iword_$(t).c))
$(foreach t,wp5_roundtrip reveal_codes,$(eval test_iword_$(t)_SRCS := tests/diff/test_iword_$(t).c))
$(foreach t,face face_small,$(eval test_iword_$(t)_SRCS := tests/test_iword_face.c))
$(foreach t,fkeys search,$(eval test_iword_$(t)_SRCS := tests/test_iword_p3.c))
$(foreach t,replace undo setup,$(eval test_iword_$(t)_SRCS := tests/test_iword_p3_part2.c))
$(foreach t,listfiles listfiles_ops,$(eval test_iword_$(t)_SRCS := tests/test_iword_$(t).c))
test_iword_save_SRCS := tests/test_iword_save.c
test_iword_retrieve_SRCS := tests/test_iword_retrieve.c
test_iword_move_SRCS := tests/test_iword_move.c
$(foreach t,$(HOST_TESTS),$(eval $(t)_OBJS := $(HOST_CORE)))
$(foreach t,$(FACE_TESTS),$(eval test_iword_$(t)_CFLAGS := $(FACE_INC) -D_DEFAULT_SOURCE))
test_iword_face_small_CFLAGS += -DIWORD_SMALL_BUFFERS
EXTRA_HOST_TESTS := test_iword_search_corpus iword_fkeys_gen iword_replace_ref iword_clipboard_readback
iword_clipboard_readback_SRCS := tests/clipboard_readback.c
iword_replace_ref_SRCS := tests/diff/replace_ref.c
test_iword_search_corpus_SRCS := tests/diff/test_iword_search_corpus.c
test_iword_search_corpus_OBJS := $(HOST_CORE)
iword_fkeys_gen_SRCS := tests/tools/iword_fkeys_gen.c
$(foreach t,$(FACE_TESTS),$(eval test_iword_$(t)_DEPS := app/face_a.c tests/test_iword_face.c tests/run.sh))
test_iword_search_DEPS += $(OUT)/host/test_iword_search_corpus
test_iword_replace_DEPS += $(OUT)/host/iword_replace_ref
test_iword_fkeys_DEPS += $(OUT)/host/iword_fkeys_gen
$(foreach t,$(FACE_TESTS),$(eval test_iword_$(t)_LIBS := $(TOP)/build/sdk/host/libtbx_host.a))
$(foreach t,$(FACE_TESTS),$(eval test_iword_$(t)_DEPS += $(TOP)/build/sdk/host/libtbx_host.a))
include $(TOP)/mk/host-test.mk

# Keep isolated scratch and multi-command independent post-checks per entry.
define host_test_run
n=$$((n+1)); \
if IWORD_GOLDENS="$(TOP)/goldens" WORDPERFECT51_DECOMP="$(WORDPERFECT51_DECOMP)" sh tests/run.sh $(HOST_OUT)/$(1) > $(HOST_OUT)/$(1).log 2>&1; then \
  echo "  ok    $(1)"; \
else \
 fail=$$?; \
  echo "  FAIL  $(1)   (log: $(HOST_OUT)/$(1).log)"; \
  tail -n 15 $(HOST_OUT)/$(1).log | sed 's/^/        /'; \
fi;
endef

.PHONY: corpus
corpus:
	@sh tests/corpus.sh "$(WORDPERFECT51_DECOMP)"
test-build: corpus

$(OUT)/host-core/%.o: %.c FORCE
	$(call run-command,$(HOSTCC) $(HOST_CFLAGS) $(LOCAL_INC) -MMD -MP -c $< -o $@)
-include $(HOST_CORE:.o=.d)

TENANT := word
TENANT_SRCS := $(CORE) app/face_a.c
TENANT_EXE := WORD.EXE
TENANT_CPPFLAGS := $(LOCAL_INC)
include $(TOP)/mk/tenant.mk
TARGET_ARTIFACTS := $(OUT)/WORD.EXE

smoke:
	+$(MAKE) -C $(TOP) image
	sh $(TOP)/factory/smoke-desktop.sh

include $(TOP)/mk/mutants.mk
include $(TOP)/mk/import-check.mk

TEST_BUDGET_S := 30
CORPORA := WORDPERFECT51_DECOMP
include $(TOP)/mk/corpus.mk

.PHONY: sdk-host
sdk-host:
	+$(MAKE) -C $(TOP)/sdk host
$(TOP)/build/sdk/host/libtbx_host.a: | sdk-host

.PHONY: smoke-power
smoke-power:
	+$(MAKE) -C $(TOP) image
	+$(MAKE) -C $(TOP) -f factory/desktop-tools.mk all
	sh tests/smoke-power.sh "$(WORDPERFECT51_DECOMP)"


.PHONY: smoke-session-drive
smoke-session-drive:
	+$(MAKE) -C $(TOP) image
	+$(MAKE) -C $(TOP) -f factory/desktop-tools.mk all
	cd $(TOP) && sh apps/initechword/tests/smoke/session-drive.sh
