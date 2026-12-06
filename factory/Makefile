TOP := ..
COMPONENT := factory
include $(TOP)/mk/config.mk
include bochs-rfb.mk
export LOTUS123_DECOMP WORDPERFECT51_DECOMP
all: $(OUT)/qemu_harness $(OUT)/bochs_harness $(OUT)/boot_system
$(OUT)/qemu_harness: emu/qemu.c emu/qemu_main.c emu/qemu.h emu/port_lock.h emu/run_status.h | $(OUT)
	$(HOSTCC) $(HOST_CFLAGS) emu/qemu.c emu/qemu_main.c -o $@
$(OUT)/bochs_harness: emu/bochs.c emu/bochs_main.c emu/bochs.h emu/bochs_tz.h emu/bochs_trace.h emu/rfb_port.h emu/run_status.h | $(OUT)
	$(HOSTCC) $(HOST_CFLAGS) emu/bochs.c emu/bochs_main.c -o $@
$(OUT)/bochs_harness: | $(OUT)/bochs-rfb.so
$(OUT)/boot_system: image/boot_system.c | $(OUT)
	$(HOSTCC) $(HOST_CFLAGS) $< -o $@
image: all
image: $(OUT)/console-symbols-test
	SYSTEM_IMAGE=$(TOP)/build/system/INITDOS$(if $(BIG_KERNEL),-big).SYS sh image/build.sh
	sh tests/console-symbols.sh $(TOP)/build/system/system$(if $(BIG_KERNEL),-big).elf $(OUT)/console-symbols-test
# Five independent sessions on private copies, run at once after the tools.
FIRST_START_PARTS := payload-corruption first-start dist-start speaker settle
.PHONY: smoke-first-start first-start-tools $(addprefix first-start-,$(FIRST_START_PARTS))
smoke-first-start: $(addprefix first-start-,$(FIRST_START_PARTS))
$(addprefix first-start-,$(FIRST_START_PARTS)): first-start-tools
first-start-tools:
	+$(MAKE) -C $(TOP) -f factory/desktop-tools.mk all
	+$(MAKE) -C $(TOP)/apps/notepad $(TOP)/build/apps/notepad/host/readback
first-start-payload-corruption:
	SYSTEM_IMAGE=$(TOP)/build/system/INITDOS$(if $(BIG_KERNEL),-big).SYS sh smoke-leg.sh $@ sh image/tests/payload-corruption.sh
first-start-first-start first-start-dist-start first-start-speaker first-start-settle: first-start-%:
	sh smoke-leg.sh $@ sh image/tests/$*.sh
.PHONY: desktop-parity
desktop-parity:
	sh desktop-parity.sh
smoke:
	+@set -e; \
	sh smoke.sh; $(MAKE) smoke-programs; sh smoke-desktop.sh
# Reads the 80x25 console out of a QEMU screendump for manual screen
# captures (manuals/screens/capture.sh's <console_text>).
all: $(OUT)/console_text
$(OUT)/console_text: console-text.c | $(OUT)
	$(HOSTCC) $(HOST_CFLAGS) $< -o $@
$(OUT)/console-text-fixture: tests/console-text-fixture.c | $(OUT)
	$(HOSTCC) $(HOST_CFLAGS) $< -o $@
.PHONY: console-text-test
test: console-text-test
console-text-test: $(OUT)/console_text $(OUT)/console-text-fixture
	sh tests/console-text.sh $(OUT)/console_text $(OUT)/console-text-fixture $(OUT)/console-text
all: $(OUT)/keys
$(OUT)/keys: keys.c | $(OUT)
	$(HOSTCC) $(HOST_CFLAGS) $< -o $@
all: $(OUT)/pixels-desktop
$(OUT)/pixels-desktop: pixels-desktop.c | $(OUT)
	$(HOSTCC) $(HOST_CFLAGS) $< -o $@
# PC speaker evidence from a Bochs PIT log or a QEMU speaker wav (initech-5beoa).
all: $(OUT)/speaker-events
$(OUT)/speaker-events: speaker-events.c | $(OUT)
	$(HOSTCC) $(HOST_CFLAGS) $< -o $@
test: speaker-events-test smoke-emulators-test
.PHONY: smoke-emulators-test
smoke-emulators-test:
	sh tests/smoke-emulators.sh
.PHONY: speaker-events-test
speaker-events-test: $(OUT)/speaker-events
	sh tests/speaker-events.sh $(OUT)/speaker-events
$(OUT)/trace-input-test: trace-input-test.c emu/bochs_trace.h | $(OUT)
	$(HOSTCC) $(HOST_CFLAGS) $< -o $@
test: $(OUT)/trace-input-test
	$<

.PHONY: smoke-programs
smoke-programs:
	$(MAKE) -C $(TOP)/dos smoke-programs
	sh smoke-programs.sh
	sh tests/bochs-trace-late.sh
.PHONY: smoke-write-readback
smoke-write-readback:
	$(MAKE) -C $(TOP)/dos smoke-programs
	sh tests/write-readback.sh
.PHONY: testlib-test
test: testlib-test image-order-test image-dist-test desktop-tools-test dataloss-test host-paths-test
.PHONY: host-paths-test
host-paths-test:
	sh tests/host-paths.sh
	sh tests/test-inputs.sh
	sh tests/trace-hold.sh
	sh tests/trace-volume.sh
.PHONY: dataloss-test
dataloss-test:
	+$(MAKE) -C $(TOP) -f goldens/preflight.mk verify CORPORA='LOTUS123_DECOMP WORDPERFECT51_DECOMP'
	sh $(TOP)/goldens/dataloss/verify.sh
.PHONY: desktop-tools-test
desktop-tools-test:
	+$(MAKE) -C $(TOP) -f factory/desktop-tools.mk test
.PHONY: image-dist-test
image-dist-test:
	sh image/tests/dist.sh
.PHONY: image-order-test
image-order-test:
	sh image/tests/order.sh
testlib-test:
	sh testlib/tests/audit.sh
	sh testlib/tests/mutants.sh
	sh testlib/tests/assertions.sh
	sh testlib/tests/host-mutants.sh
	sh testlib/tests/infra-mutants.sh
	sh tests/run-command-race.sh

.PHONY: mutants
mutants:
	+@failed=0; \
	for runner in red-desktop.sh gate-mutants.sh smoke-mutants.sh \
	              navigation-mutants.sh testlib/tests/host-mutants.sh desktop-wait-mutants.sh; do \
		printf '\nFactory mutation runner %s\n' "$$runner"; \
		sh "$$runner" || { printf 'FAIL factory runner %s (exit %s)\n' "$$runner" "$$?" >&2; failed=1; }; \
	done; \
	exit "$$failed"

.PHONY: gate-test
$(OUT)/bochs-verdict-test: tests/bochs-verdict.c emu/bochs.c emu/bochs.h emu/bochs_trace.h emu/rfb_port.h | $(OUT)
	$(HOSTCC) $(HOST_CFLAGS) $< -o $@
test: gate-test
gate-test: $(OUT)/bochs-verdict-test $(OUT)/qemu-deadline-test $(OUT)/port-lock-test $(OUT)/rfb-port-test $(OUT)/bochs-tz-test
	$(OUT)/bochs-verdict-test
	sh tests/worksheet.sh
	+sh tests/registration.sh
	+sh tests/selection.sh
	+sh tests/boot-registration.sh
	+sh tests/cert.sh
	+sh tests/dependencies.sh
	+sh tests/dependency-query.sh
	+sh tests/snapshots.sh
	+sh tests/desktop-sessions.sh
	$(OUT)/qemu-deadline-test
	$(OUT)/port-lock-test
	$(OUT)/rfb-port-test
	$(OUT)/bochs-tz-test
	rm -f $(OUT)/emu-exit.infra
	$(OUT)/emu-exit-test $(OUT)/emu-exit.infra
gate-test: $(OUT)/emu-exit-test emu-cli-check console-symbols-check
.PHONY: console-symbols-check
# Tier 0 reads a fixture ELF with the system's two g_console_page symbols;
# the real build/system/system.elf is checked by `make image`, after it is
# built (initech-qw018: tier 0 must not read another component's build).
console-symbols-check: $(OUT)/console-symbols-test $(OUT)/console-symbols-fixture.elf
	sh tests/console-symbols.sh $(OUT)/console-symbols-fixture.elf $<
$(OUT)/console-symbols-fixture.elf: tests/console-symbols-fixture/page.c tests/console-symbols-fixture/pointer.c | $(OUT)
	$(TARGET_CC) $(TARGET_CFLAGS) -c tests/console-symbols-fixture/page.c -o $(OUT)/console-symbols-page.o
	$(TARGET_CC) $(TARGET_CFLAGS) -c tests/console-symbols-fixture/pointer.c -o $(OUT)/console-symbols-pointer.o
	$(TARGET_LD) $(TARGET_LDFLAGS) -e fixture_page -Ttext=0x10000 $(OUT)/console-symbols-page.o $(OUT)/console-symbols-pointer.o -o $@
$(OUT)/console-symbols-test: tests/console-symbols.c emu/console_symbols.h | $(OUT)
	$(HOSTCC) $(HOST_CFLAGS) $< -o $@
.PHONY: emu-cli-check
emu-cli-check: $(OUT)/emu-cli-qemu $(OUT)/emu-cli-bochs
	sh tests/emu-cli.sh $(OUT)/emu-cli-qemu $(OUT)/emu-cli-bochs
$(OUT)/emu-cli-qemu: emu/qemu_main.c tests/emu-cli-stub.c emu/qemu.h emu/run_status.h | $(OUT)
	$(HOSTCC) $(HOST_CFLAGS) -Iemu emu/qemu_main.c tests/emu-cli-stub.c -o $@
$(OUT)/emu-cli-bochs: emu/bochs_main.c tests/emu-cli-stub.c emu/bochs.h emu/run_status.h | $(OUT)
	$(HOSTCC) $(HOST_CFLAGS) -Iemu -DEMU_CLI_BOCHS emu/bochs_main.c tests/emu-cli-stub.c -o $@
$(OUT)/emu-exit-test: tests/emu-exit.c emu/run_status.h | $(OUT)
	$(HOSTCC) $(HOST_CFLAGS) $< -o $@
$(OUT)/rfb-port-test: tests/rfb-port.c emu/rfb_port.h | $(OUT)
	$(HOSTCC) $(HOST_CFLAGS) $< -o $@
$(OUT)/bochs-tz-test: tests/bochs-tz.c emu/bochs_tz.h | $(OUT)
	$(HOSTCC) $(HOST_CFLAGS) $< -o $@
$(OUT)/port-lock-test: tests/port-lock.c emu/port_lock.h | $(OUT)
	$(HOSTCC) $(HOST_CFLAGS) $< -o $@
$(OUT)/qemu-deadline-test: tests/qemu-deadline.c emu/qemu.c emu/qemu.h emu/port_lock.h | $(OUT)
	$(HOSTCC) $(HOST_CFLAGS) $< -o $@
$(OUT)/desktop-reference: desktop-reference.c | $(OUT)
	$(HOSTCC) $(HOST_CFLAGS) $< -lpng -o $@
all: $(OUT)/desktop-reference
.PHONY: pixels-test
test: pixels-test
pixels-test: $(OUT)/pixels-desktop
	sh tests/pixels.sh

$(OUT)/qemu-trace-test: tests/qemu-trace.c emu/qemu.c emu/qemu.h emu/port_lock.h | $(OUT)
	$(HOSTCC) $(HOST_CFLAGS) $< -o $@
gate-test: qemu-trace-check
.PHONY: qemu-trace-check
qemu-trace-check: $(OUT)/qemu-trace-test
	$(OUT)/qemu-trace-test

.PHONY: interface-test
interface-test:
	sh tests/interfaces.sh
test: interface-test

.PHONY: utility-vectors-test
utility-vectors-test:
	sh tests/utility-vectors.sh "$(TARGET_CC)" $(TARGET_CFLAGS)
test: utility-vectors-test

# Imported from the attic (initech-8ijmu): the RFB KeyEvent wire bytes the
# Bochs driver sends (RFC 6143 Sec 7.5.4), and QEMU key pacing against real
# sleeping and spinning processes.
$(OUT)/bochs-keys-test: tests/test_bochs_keys.c emu/bochs.c emu/bochs.h | $(OUT)
	$(HOSTCC) $(HOST_CFLAGS) -Iemu $< -o $@
$(OUT)/qemu-key-pace-test: tests/test_qemu_key_pace.c emu/qemu.c emu/qemu.h | $(OUT)
	$(HOSTCC) $(HOST_CFLAGS) -Iemu $< -o $@
# Claimed under initech-1azxs: the Bochs pointer and replay-clock model
# against Bochs's rfb.cc and keyboard.cc, and the QEMU key acknowledgement
# (each key waits for the guest's release echo) on a scripted clock.
$(OUT)/bochs-trace-test: tests/test_bochs_trace.c emu/bochs_trace.h | $(OUT)
	$(HOSTCC) $(HOST_CFLAGS) -Iemu $< -o $@
$(OUT)/qemu-key-ack-test: tests/test_qemu_key_ack.c emu/qemu.c emu/qemu.h | $(OUT)
	$(HOSTCC) $(HOST_CFLAGS) -Iemu $< -o $@
gate-test: emu-keys-check
.PHONY: emu-keys-check
emu-keys-check: $(OUT)/bochs-keys-test $(OUT)/qemu-key-pace-test $(OUT)/bochs-trace-test $(OUT)/qemu-key-ack-test
	$(OUT)/bochs-keys-test
	$(OUT)/qemu-key-pace-test
	$(OUT)/bochs-trace-test
	$(OUT)/qemu-key-ack-test $(OUT)/qemu-key-ack-XXXXXX
