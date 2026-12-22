TOP := ../..
COMPONENT := flair/desktop
include $(TOP)/mk/config.mk
INCLUDES := -I. -I$(TOP)/flair/include -I$(TOP)/flair/include/assets -I$(TOP)/flair/region/include -I$(TOP)/sdk/include -I$(TOP)/kernel/include -I$(TOP)/build/flair/generated
TARGET_INCLUDES := $(INCLUDES)
SOURCES := platform desktop scene input dos_input tracking finder_glue launch volumes volume_binding volume_db dialogs start finder_fs finder_actions finder_cmd finder_desktop finder_icon finder_menu finder_ops finder_windows desktop_db shell apple_menu power about_box about_format
OBJECTS := $(addprefix $(OUT)/,$(addsuffix .o,$(SOURCES))) $(OUT)/tbx_gate.o
all: $(OUT)/libdesktop.a
$(OUT)/%.o: %.c FORCE | $(OUT)
	$(call run-command,$(TARGET_CC) $(TARGET_CFLAGS) $(INCLUDES) -MMD -MP -c $< -o $@)
$(OUT)/tbx_gate.o: tbx_gate.asm | $(OUT)
	$(NASM) -f elf32 $< -o $@
$(OUT)/libdesktop.a: $(OBJECTS)
	rm -f $@
	$(AR) rcs $@ $(OBJECTS)
AR := ar
-include $(OBJECTS:.o=.d)
# Host suites retained from legacy-final; code dependencies are public Toolbox
# managers and the pure desktop modules, never the target pump/platform.
HOST_INCLUDES := $(INCLUDES) -I$(TOP)/factory/testlib -I$(TOP)/flair/tests/render -I$(TOP)/flair/tests/goldens -I$(TOP)/flair/tests
HOST_DESKTOP := desktop shell finder_cmd finder_desktop finder_icon finder_menu finder_ops finder_windows desktop_db apple_menu egg_jtc_model finder_fs volume_binding volume_db
HOST_TOOLBOX := blitter chrome control cursor dialog event flair_look heap list menu process scrap stdfile surface text textedit window
HOST_SHARED := $(addprefix $(OUT)/host-common/,$(addsuffix .o,$(HOST_DESKTOP))) $(addprefix $(OUT)/host-toolbox/,$(addsuffix .o,$(HOST_TOOLBOX))) $(OUT)/host-region.o $(OUT)/host-render.o
HOST_TESTS := $(addprefix test_,finder_cmd finder_desktop finder_windows finder_ops finder_menu finder_input finder_list_view finder_replace finder_limits finder_notices finder_restore finder_labels desk_icons apple_menu shell drag power_notice flair_heap_ram finder_commands)
HOST_TESTS += test_finder_storage
HOST_TESTS += test_frame_desktop
HOST_TESTS += test_volume_binding
HOST_TESTS += test_finder_selection
HOST_TESTS += test_power_wait
HOST_TESTS += test_finder_volumes
HOST_TESTS += test_volume_persist
HOST_TESTS += test_volume_db_disk
HOST_TESTS += test_finder_fs_volumes
HOST_TESTS += test_menubar_clock
HOST_TESTS += test_dos_input
$(foreach t,$(HOST_TESTS),$(eval $(t)_SRCS := tests/$(t).c))
$(foreach t,$(HOST_TESTS),$(eval $(t)_DEPS := $(OUT)/libdesktop-host.a))
$(foreach t,$(HOST_TESTS),$(eval $(t)_LIBS := $(OUT)/libdesktop-host.a -lpng))
test_volume_persist_SRCS += finder_actions.c
test_volume_persist_CFLAGS := -ffunction-sections -fdata-sections -Wl,--gc-sections -Wl,--wrap=desktop_db_read -Wl,--wrap=desktop_db_write -Wl,--wrap=desktop_db_recovery
test_volume_db_disk_SRCS += finder_actions.c $(TOP)/kernel/fat12.c
test_volume_db_disk_ARGS := $(OUT)/host/volume-db-disk
test_volume_db_disk_CFLAGS := -ffunction-sections -fdata-sections -Wl,--gc-sections
test_volume_db_disk_ENV := sh tests/volume-db-disk.sh
test_finder_fs_volumes_SRCS += $(TOP)/kernel/fat12.c
test_finder_fs_volumes_ARGS := $(OUT)/host/finder-fs-volumes
test_finder_fs_volumes_CFLAGS := -ffunction-sections -fdata-sections -Wl,--gc-sections
test_finder_fs_volumes_ENV := sh tests/finder-fs-volumes.sh
test_finder_storage_SRCS += $(TOP)/kernel/fat12.c
test_finder_storage_ARGS := $(OUT)/host/storage
test_finder_storage_CFLAGS := -ffunction-sections -fdata-sections -Wl,--gc-sections
test_finder_storage_ENV := sh tests/finder-storage.sh
test_frame_desktop_ARGS := data/DESKTOP.DB
test_dos_input_SRCS += dos_input.c
test_apple_menu_ARGS := $(SYSTEM7_DECOMP)
test_desk_icons_ARGS := $(SYSTEM7_DECOMP)/goldens/captures
# The menu bar clock against the Mac OS 8 capture's "12:56 am" and the
# original Chicago 12 NFNT 5478 (tests/menubar_clock_oracle.c).
test_menubar_clock_SRCS += tests/menubar_clock_oracle.c
test_menubar_clock_ARGS := $(SYSTEM7_DECOMP)/goldens/captures/s8_desktop_menubar.png $(SYSTEM7_DECOMP)/goldens/resources/NFNT_5478.bin
test_shell_ARGS := $(OUT)/host/desktop_scene.ppm
test_drag_ARGS := $(OUT)/host/drag_before.ppm $(OUT)/host/drag_after.ppm
$(OUT)/host-common/%.o: %.c $(wildcard *.h) | $(OUT)
	@mkdir -p $(@D)
	$(HOSTCC) $(HOST_CFLAGS) $(HOST_INCLUDES) -MMD -MP -c $< -o $@
$(OUT)/host-toolbox/%.o: $(TOP)/flair/%.c $(wildcard $(TOP)/flair/include/*.h $(TOP)/flair/*.h) | $(OUT)
	@mkdir -p $(@D)
	$(HOSTCC) $(HOST_CFLAGS) $(HOST_INCLUDES) -MMD -MP -c $< -o $@
$(OUT)/host-region.o: $(TOP)/flair/region/region.c | $(OUT)
	$(HOSTCC) $(HOST_CFLAGS) $(HOST_INCLUDES) -c $< -o $@
$(OUT)/host-render.o: $(TOP)/flair/tests/render/render.c | $(OUT)
	$(HOSTCC) $(HOST_CFLAGS) $(HOST_INCLUDES) -c $< -o $@
$(OUT)/libdesktop-host.a: $(HOST_SHARED)
	rm -f $@
	$(AR) rcs $@ $^
include $(TOP)/mk/host-test.mk
-include $(HOST_SHARED:.o=.d)
.PHONY: target toolbox smoke
target: $(OUT)/libdesktop.a
toolbox:
	+$(MAKE) -C $(TOP)/flair TESTS= all
$(OBJECTS) $(HOST_SHARED): | toolbox
smoke:
	+$(MAKE) -C $(TOP) smoke
.PHONY: smoke-storage
smoke-storage:
	+$(MAKE) -C $(TOP) image
	+$(MAKE) -C $(TOP) -f factory/desktop-tools.mk all
	cd $(TOP) && sh flair/desktop/tests/smoke-storage.sh
.PHONY: smoke-volume
smoke-volume:
	+$(MAKE) -C $(TOP) image
	+$(MAKE) -C $(TOP) -f factory/desktop-tools.mk all
	+$(MAKE) -C $(TOP)/apps/notepad $(abspath $(TOP))/build/apps/notepad/host/readback
	cd $(TOP) && sh flair/desktop/tests/smoke-volume.sh
.PHONY: smoke-root-view
smoke-root-view:
	+$(MAKE) -C $(TOP) image
	+$(MAKE) -C $(TOP) -f factory/desktop-tools.mk all
	cd $(TOP) && sh flair/desktop/tests/smoke-root-view.sh
.PHONY: smoke-data-volume
smoke-data-volume:
	+$(MAKE) -C $(TOP) image
	+$(MAKE) -C $(TOP) -f factory/desktop-tools.mk all
	cd $(TOP) && sh flair/desktop/tests/smoke-data-volume.sh
.PHONY: smoke-volume-trash
smoke-volume-trash:
	+$(MAKE) -C $(TOP) image
	+$(MAKE) -C $(TOP) -f factory/desktop-tools.mk all
	cd $(TOP) && sh flair/desktop/tests/smoke-volume-trash.sh
.PHONY: smoke-volume-copy
smoke-volume-copy:
	+$(MAKE) -C $(TOP) image
	+$(MAKE) -C $(TOP) -f factory/desktop-tools.mk all
	cd $(TOP) && sh flair/desktop/tests/smoke-volume-copy.sh
.PHONY: smoke-group-drop
smoke-group-drop:
	+$(MAKE) -C $(TOP) image
	+$(MAKE) -C $(TOP) -f factory/desktop-tools.mk all
	cd $(TOP) && sh flair/desktop/tests/smoke-group-drop.sh
.PHONY: smoke-display
smoke-display:
	+$(MAKE) -C $(TOP) image
	+$(MAKE) -C $(TOP)/boot smoke-build
	cd $(TOP) && sh flair/desktop/tests/smoke-display.sh
.PHONY: smoke-dos-launch
smoke-dos-launch:
	+$(MAKE) -C $(TOP) image
	+$(MAKE) -C $(TOP) -f factory/desktop-tools.mk all
	cd $(TOP) && sh flair/desktop/tests/smoke-dos-launch.sh
	cd $(TOP) && sh flair/desktop/tests/smoke-dos-programs.sh
.PHONY: smoke-keyboard
smoke-keyboard:
	+$(MAKE) -C $(TOP) image
	cd $(TOP) && sh flair/desktop/tests/smoke-keyboard.sh
TARGET_ARTIFACTS := $(OUT)/libdesktop.a
include $(TOP)/mk/import-check.mk
include $(TOP)/mk/mutants.mk
