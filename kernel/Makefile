TOP := ..
COMPONENT := kernel
include $(TOP)/mk/config.mk
TARGET_INCLUDES := -Iinclude -I. -I$(OUT) -I$(TOP)/dos/command
SOURCES := main startup startup_disks environment console console_pixels idt pic panic int21 devices mcb psp sft config_sys sysinit loader ata block_device fat12 fileio_fat kbd mouse pit rtc irq
OBJECTS := $(addprefix $(OUT)/,$(addsuffix .o,$(SOURCES))) $(OUT)/kstart$(if $(BIG_KERNEL),-big).o $(OUT)/isr.o
include $(TOP)/mk/target.mk
all: $(OUT)/INITDOS$(if $(BIG_KERNEL),-big).SYS
$(OUT)/dos_messages.h: include/dos_messages.json gen_messages.c | $(OUT)
	$(HOSTCC) $(HOST_CFLAGS) gen_messages.c -o $(OUT)/gen_messages
	$(OUT)/gen_messages < $< > $@
$(OBJECTS): $(OUT)/dos_messages.h
$(OUT)/kstart$(if $(BIG_KERNEL),-big).o: kstart.asm include/memory_map.h FORCE | $(OUT)
	$(call run-command,$(NASM) -f elf32 -DMK_KERNEL_STACK_BOT=0x005F0000 -DMK_KERNEL_STACK_TOP=0x005FFFFC $(if $(BIG_KERNEL),-DMK_BIG_KERNEL) $< -o $@)
$(OUT)/isr.o: isr.asm | $(OUT)
	$(NASM) -f elf32 $< -o $@
$(OUT)/kernel$(if $(BIG_KERNEL),-big).elf: $(OBJECTS) $(TOP)/build/dos/command-resident.o $(TOP)/build/dos/batch.o $(TOP)/build/dos/env.o kernel.ld
	$(TARGET_LD) $(TARGET_LDFLAGS) -T kernel.ld -o $@ $(OUT)/kstart$(if $(BIG_KERNEL),-big).o $(filter-out $(OUT)/kstart$(if $(BIG_KERNEL),-big).o,$(OBJECTS)) $(TOP)/build/dos/command-resident.o $(TOP)/build/dos/batch.o $(TOP)/build/dos/env.o
$(OUT)/INITDOS$(if $(BIG_KERNEL),-big).SYS: $(OUT)/kernel$(if $(BIG_KERNEL),-big).elf
	objcopy -O binary $< $@
	@echo "InitechDOS loaded bytes: $$(wc -c < $@)"
KERNEL_SMOKE_LEGS := smoke-startup smoke-shell-config smoke-redirected-input \
                     smoke-ctrl-break smoke-conpair smoke-oem smoke-alias smoke-console-grid \
                     smoke-divide smoke-critical-desktop smoke-slow-disk
KERNEL_SMOKE_LEGS += smoke-break-off
.PHONY: smoke smoke-on-image smoke-image $(KERNEL_SMOKE_LEGS)
smoke:
	+$(MAKE) -C $(TOP) smoke
smoke-on-image: $(KERNEL_SMOKE_LEGS)
# Standalone sessions build their image. The top-level gate has already
# built the shared image before invoking smoke-on-image.
ifeq ($(filter smoke-on-image,$(MAKECMDGOALS)),)
$(KERNEL_SMOKE_LEGS): | smoke-image
endif
smoke-image:
	+$(MAKE) -C $(TOP) image
smoke-startup:
	sh tests/startup-native.sh
smoke-shell-config:
	sh tests/smoke/shell-config33.sh "$(TOP)" "$(OUT)/smoke/shell-config33"
smoke-redirected-input:
	sh tests/smoke/redirected-input.sh "$(TOP)" "$(OUT)/smoke/redirected-input"
smoke-ctrl-break:
	sh tests/smoke/ctrl-break.sh "$(TOP)" "$(OUT)/smoke/ctrl-break"
smoke-conpair: $(OUT)/smoke/CONPAIR10.COM $(OUT)/smoke/CONPAIR13.COM
	@out=$$(mktemp -d "$(OUT)/smoke/conpair.XXXXXX") && \
	echo "CONPAIR smoke evidence: $$out" && sh tests/smoke/conpair.sh "$(TOP)" "$$out"
$(OUT)/smoke/CONPAIR10.COM: tests/programs/conpair_program.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -DSCAN=0x10 $< -o $@
$(OUT)/smoke/CONPAIR13.COM: tests/programs/conpair_program.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -DSCAN=0x13 $< -o $@
all: $(OUT)/dos_messages.inc
$(OUT)/dos_messages.inc: $(OUT)/dos_messages.h
	sed -n 's/^#define \(MSG_DOS_[0-9]*\) "\(.*\)"$$/%define \1 `\2`/p' $< > $@
# A direct component build also refreshes the temporary resident shell objects.
.PHONY: resident-command
resident-command: $(OUT)/dos_messages.h
	$(MAKE) -C $(TOP)/dos TESTS= resident
$(OUT)/kernel$(if $(BIG_KERNEL),-big).elf: $(wildcard $(TOP)/dos/command/*.[ch]) | resident-command
$(TOP)/build/dos/command-resident.o $(TOP)/build/dos/batch.o $(TOP)/build/dos/env.o: | resident-command
	@test -f $@

# Host test wiring (separate from target build rules).
include tests.mk

.PHONY: test-cold-host
test-cold-host:
	sh tests/cold-host.sh $(or $(COLD_HOST_REV),HEAD)

# The product composition also consumes these standalone kernel objects.
.PHONY: objects
objects: $(OBJECTS)

TARGET_ARTIFACTS := $(OUT)/INITDOS$(if $(BIG_KERNEL),-big).SYS
include $(TOP)/mk/import-check.mk
.PHONY: object-list
object-list:
	@echo $(OBJECTS)

smoke-oem:
	sh tests/smoke/oem.sh "$(TOP)" "$(OUT)/smoke/oem"

smoke-alias: $(OUT)/host/tool_test_commit_outcome
	sh tests/smoke/alias.sh "$(TOP)" "$(OUT)/smoke/alias"

smoke-console-grid: $(OUT)/smoke/console-grid/GRID.COM $(OUT)/smoke/console-grid/check
	sh tests/smoke/console-grid.sh "$(TOP)" "$(OUT)/smoke/console-grid"
$(OUT)/smoke/console-grid/GRID.COM: tests/programs/console-grid.asm
	@mkdir -p $(@D)
	$(NASM) -f bin $< -o $@
$(OUT)/smoke/console-grid/check: tests/console-grid-ppm.c
	@mkdir -p $(@D)
	$(HOSTCC) $(HOST_CFLAGS) $< -o $@

smoke-slow-disk:
	sh tests/smoke/slow-disk.sh "$(TOP)" "$(OUT)/smoke/slow-disk"
smoke-critical-desktop:
	sh tests/smoke/critical-desktop.sh "$(TOP)" "$(OUT)/smoke/critical-desktop"
smoke-break-off:
	sh tests/smoke/break-off.sh "$(TOP)" "$(OUT)/smoke/break-off"
smoke-divide: $(OUT)/smoke/divide/DIVZ.COM $(OUT)/smoke/divide/HOOK.COM \
              $(OUT)/smoke/divide/DIVP.COM $(OUT)/smoke/divide/XPROBE.COM
	sh tests/smoke/divide.sh "$(TOP)" "$(OUT)/smoke/divide"
$(OUT)/smoke/divide/DIVZ.COM: tests/programs/divide_program.asm
	@mkdir -p $(@D)
	$(NASM) -f bin $< -o $@
$(OUT)/smoke/divide/HOOK.COM: tests/programs/divide_program.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -DHOOK $< -o $@
$(OUT)/smoke/divide/DIVP.COM: tests/programs/divide_program.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -DPIC $< -o $@
$(OUT)/smoke/divide/XPROBE.COM: tests/programs/divide_program.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -DXPROBE $< -o $@
