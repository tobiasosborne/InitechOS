/*
 * os/initechdos/ata.c -- minimal ATA PIO LBA28 sector read (INITECHDOS).
 *
 * THE ARTIFACT (the repository contract): shipped InitechDOS kernel code. Freestanding
 * (only <stdint.h>). Implements READ SECTORS (0x20) PIO on a configurable ATA
 * channel + drive (primary master = boot disk; primary slave = FAT12 data
 * disk) via a per-device ata_ctx_t.
 *
 * FIRST EMULATOR RUN (brief Sec 2.1): until now this file only had to compile;
 * make test-fs is its first functional exercise. The PIO poll is therefore
 * armoured with fail-loud, bounded guards (the repository contract / the repository contract):
 *   - 400 ns settle delay (four altstatus reads) after the drive-select write;
 *   - a floating-bus check (STATUS == 0xFF => no drive) that returns an error
 *     IMMEDIATELY instead of spinning on BSY forever (the guaranteed hang);
 *   - a BOUNDED BSY-clear / DRQ-set poll (a large but finite spin -> timeout);
 *   - an ERR/DF check after the command.
 * No path can spin forever.
 *
 * test-ata drives a scripted port bus through the ATA_HOST_TEST seam; the
 * freestanding build uses real x86 I/O. test-fs and test-block-device-emu
 * exercise the hardware path under QEMU (bcg.12 / DEC-17).
 *
 * Ref (the repository contract): ATA/ATAPI-6, READ SECTORS (0x20) PIO protocol; primary-channel
 *   port map 0x1F0..0x1F7 + device-control 0x3F6; drive/head register bit 4
 *   (master/slave), bit 6 (LBA); the 400 ns post-select delay + the
 *   floating-bus 0xFF convention. docs/research/fs-mount-sft-ground-truth.md
 *   Sec 1.3, Sec 2.2, Sec 2.3.
 *
 * ASCII-clean (the repository contract). Reproducible (the repository contract): no timestamps / host paths.
 */

#include "ata.h"

#include <stddef.h>   /* NULL */


/* Command-block register offsets from io_base (ATA/ATAPI-6 Table 8). */
#define ATA_REG_DATA      0u /* 16-bit data register (PIO transfer)     */
#define ATA_REG_ERROR     1u /* error (read) / features (write)         */
#define ATA_REG_SECCOUNT  2u /* sector count                            */
#define ATA_REG_LBA_LO    3u /* LBA bits 0..7                           */
#define ATA_REG_LBA_MID   4u /* LBA bits 8..15                          */
#define ATA_REG_LBA_HI    5u /* LBA bits 16..23                         */
#define ATA_REG_DRIVE     6u /* drive/head + LBA bits 24..27            */
#define ATA_REG_STATUS    7u /* status (read) / command (write)         */
#define ATA_REG_COMMAND   7u

/* Status register bits. */
#define ATA_SR_BSY  0x80u /* busy        */
#define ATA_SR_DRDY 0x40u /* accepts commands */
#define ATA_SR_DRQ  0x08u /* data request*/
#define ATA_SR_DF   0x20u /* device fault*/
#define ATA_SR_ERR  0x01u /* error       */

#define ATA_CMD_READ_SECTORS  0x20u /* READ SECTORS  (PIO, LBA28)            */
#define ATA_CMD_WRITE_SECTORS 0x30u /* WRITE SECTORS (PIO, LBA28)            */
#define ATA_CMD_CACHE_FLUSH   0xE7u /* FLUSH CACHE (commit the write buffer) */

/* Floating-bus value on the status register when no drive is attached to the
 * selected slot (brief Sec 2.3). Reading 0xFF means BSY appears set forever; we
 * MUST bail rather than poll. */
#define ATA_FLOATING_BUS 0xFFu

/* Bounded poll budget. Each iteration is one IN from a port (~hundreds of ns on
 * real ISA, far less on QEMU). 1e7 is generous for a settled controller yet
 * finite -- a stuck drive yields ATA_ERR_TIMEOUT, never an infinite hang
 * (the repository contract). */
#ifndef ATA_POLL_LIMIT
#define ATA_POLL_LIMIT 10000000u
#endif

/* A drive may keep BSY set for up to 31 seconds (ATA-1, X3T9.2/791D,
 * power-on and reset). The poll budget alone is about 1.5 s on QEMU, so a
 * host slow to finish a write or a cache flush failed a save with General
 * Failure (initech-rn1zs). With a clock bound (ata_set_clock), a wait that
 * has spent its budget goes on while the clock runs, up to ATA_TIMEOUT_S.
 * A clock that does not move (interrupts off at boot, host tests) leaves
 * the budget as the only bound, as before. */
#define ATA_TIMEOUT_S 31u
static uint32_t (*g_ata_ticks)(void);
static uint32_t g_ata_hz;

void ata_set_clock(uint32_t (*ticks)(void), uint32_t hz)
{
	g_ata_ticks = ticks;
	g_ata_hz = hz;
}

typedef struct {
	uint32_t spins, start, last;
} ata_wait_t;

static void ata_wait_begin(ata_wait_t *w)
{
	w->spins = 0u;
	w->start = w->last = g_ata_ticks ? g_ata_ticks() : 0u;
}

/* One more status read is spent; 1 when the wait is over. */
static int ata_wait_over(ata_wait_t *w)
{
	uint32_t now;
	if (++w->spins < ATA_POLL_LIMIT) return 0;
	w->spins = 0u;
	if (!g_ata_ticks) return 1;
	now = g_ata_ticks();
	if (now == w->last) return 1;      /* the clock is not running */
	w->last = now;
	return now - w->start >= ATA_TIMEOUT_S * g_ata_hz;
}

/* Freestanding port I/O primitives. The artifact has no libc; these are the
 * canonical x86 inb/outb/inw wrappers. Memory clobbers order the PIO buffer
 * accesses against command/data I/O under optimization (round-2 Sec 4).
 * IN/OUT do not alter arithmetic flags; all register operands are explicit. */
#ifdef ATA_HOST_TEST
/* Factory scripted bus; the kernel always uses real x86 I/O below. */
uint8_t ata_test_inb(uint16_t port);
uint16_t ata_test_inw(uint16_t port);
void ata_test_outb(uint16_t port, uint8_t value);
void ata_test_outw(uint16_t port, uint16_t value);
#define inb ata_test_inb
#define inw ata_test_inw
#define outb ata_test_outb
#define outw ata_test_outw
#else
static inline uint8_t inb(uint16_t port)
{
	uint8_t v;
	__asm__ __volatile__("inb %1, %0" : "=a"(v) : "Nd"(port) : "memory");
	return v;
}

static inline void outb(uint16_t port, uint8_t v)
{
	__asm__ __volatile__("outb %0, %1" : : "a"(v), "Nd"(port) : "memory");
}

static inline uint16_t inw(uint16_t port)
{
	uint16_t v;
	__asm__ __volatile__("inw %1, %0" : "=a"(v) : "Nd"(port) : "memory");
	return v;
}

static inline void outw(uint16_t port, uint16_t v)
{
	__asm__ __volatile__("outw %0, %1" : : "a"(v), "Nd"(port) : "memory");
}
#endif

/* 400 ns settle delay: read the alternate-status register four times and
 * discard. Reading altstatus (the device-control port) has NO side effects
 * (unlike the primary status port, which acks a pending IRQ). On QEMU this is a
 * near no-op; on real hardware / 86Box it gives the device time to assert BSY
 * after the drive-select write (brief Sec 2.3). */
static void ata_delay_400ns(uint16_t ctrl_base)
{
	(void)inb(ctrl_base);
	(void)inb(ctrl_base);
	(void)inb(ctrl_base);
	(void)inb(ctrl_base);
}

/* T13/1321D rev3 Sec 7.4/7.13, 8.27.7; local source digest:
 * docs/research/khygiene-ground-truth.md. A prior command's ERR bit may be
 * stale; only the new command's completion determines its success. */
static int ata_wait_command(uint16_t io_base)
{
    ata_wait_t w;
    for (ata_wait_begin(&w);;) {
        uint8_t st = inb((uint16_t)(io_base + ATA_REG_STATUS));
        if (st == ATA_FLOATING_BUS || st == 0) return ATA_ERR_NO_DRIVE;
        if (!(st & (ATA_SR_BSY | ATA_SR_DRQ)) && (st & ATA_SR_DRDY)) return 0;
        if (ata_wait_over(&w)) return ATA_ERR_TIMEOUT;
    }
}

static int ata_lba28_valid(uint32_t lba, uint32_t count)
{
    if (!count || count > 256u || lba > 0x0fffffffu) return 0;
    if (count > 0x10000000u - lba) return 0;
    return 1;
}

/*
 * Wait until the selected drive is ready to hand over one sector of data:
 *   - if STATUS reads 0xFF the slot is empty (floating bus) -> ATA_ERR_NO_DRIVE
 *     IMMEDIATELY (brief Sec 2.3 -- never spin on a phantom BSY);
 *   - poll (bounded) for BSY to clear -> ATA_ERR_TIMEOUT on budget exhaustion;
 *   - once BSY clears, ERR/DF set -> ATA_ERR_DEVICE;
 *   - DRQ not set (and no error) -> ATA_ERR_DEVICE (command accepted but no
 *     data transfer -- a genuine anomaly).
 * Returns 0 only when DRQ is set with no error (fail loud, the repository contract).
 */
static int ata_wait_drq(uint16_t io_base, uint16_t ctrl_base)
{
	uint8_t st;
	ata_wait_t w;

	/* Floating-bus guard FIRST: an absent slave reads 0xFF forever. */
	st = inb((uint16_t)(io_base + ATA_REG_STATUS));
	if (st == ATA_FLOATING_BUS) {
		return ATA_ERR_NO_DRIVE;
	}

	/* Bounded BSY-clear poll. */
	for (ata_wait_begin(&w);;) {
		st = inb((uint16_t)(io_base + ATA_REG_STATUS));
		if (st == ATA_FLOATING_BUS) {
			return ATA_ERR_NO_DRIVE;
		}
		if (!(st & ATA_SR_BSY) || ata_wait_over(&w)) {
			break;
		}
	}
	if (st & ATA_SR_BSY) {
		return ATA_ERR_TIMEOUT;   /* never cleared within the budget */
	}

	if (st & (ATA_SR_ERR | ATA_SR_DF)) {
		return ATA_ERR_DEVICE;
	}
	if (!(st & ATA_SR_DRQ)) {
		return ATA_ERR_DEVICE;    /* ready but no data request: anomaly */
	}

	(void)ctrl_base;
	return 0;
}

/*
 * Wait until the drive is NOT busy (BSY clear) with NO error -- used after the
 * CACHE FLUSH command (0xE7), which transfers no data (no DRQ to wait on), and
 * after the final WRITE sector to let the write buffer drain before FLUSH. Same
 * fail-loud discipline as ata_wait_drq (floating-bus guard, bounded poll,
 * ERR/DF check), but it does NOT require DRQ. Returns 0 only when BSY is clear
 * with no error (the repository contract).
 */
static int ata_wait_ready(uint16_t io_base, uint16_t ctrl_base)
{
	uint8_t  st;
	ata_wait_t w;

	st = inb((uint16_t)(io_base + ATA_REG_STATUS));
	if (st == ATA_FLOATING_BUS) {
		return ATA_ERR_NO_DRIVE;
	}

	for (ata_wait_begin(&w);;) {
		st = inb((uint16_t)(io_base + ATA_REG_STATUS));
		if (st == ATA_FLOATING_BUS) {
			return ATA_ERR_NO_DRIVE;
		}
		if (!(st & ATA_SR_BSY) || ata_wait_over(&w)) {
			break;
		}
	}
	if (st & ATA_SR_BSY) {
		return ATA_ERR_TIMEOUT;
	}
	if (st & (ATA_SR_ERR | ATA_SR_DF)) {
		return ATA_ERR_DEVICE;
	}

	(void)ctrl_base;
	return 0;
}

/* DEC-17: ATA/ATAPI-6 IDENTIFY DEVICE (ECh), native LBA28 capacity. */
int ata_identify(ata_ctx_t *c, uint32_t *sectors)
{
    if(c==NULL || sectors==NULL)return ATA_ERR_ARG;
    *sectors=0;
    outb(c->io_base+ATA_REG_DRIVE,c->drive_select);
    ata_delay_400ns(c->ctrl_base);
    int ready = ata_wait_command(c->io_base);
    if(ready)return ready;
    outb(c->io_base+ATA_REG_SECCOUNT,0);
    outb(c->io_base+ATA_REG_LBA_LO,0);
    outb(c->io_base+ATA_REG_LBA_MID,0);
    outb(c->io_base+ATA_REG_LBA_HI,0);
    outb(c->io_base+ATA_REG_COMMAND,0xec);
    if(inb(c->io_base+ATA_REG_STATUS)==0)return ATA_ERR_NO_DRIVE;
    int rc=ata_wait_drq(c->io_base,c->ctrl_base);
    if(rc)return rc;
    uint32_t n=0;
    for(unsigned i=0;i<256;i++) {
        uint16_t w=inw(c->io_base+ATA_REG_DATA);
        if(i==60)n=w;
        if(i==61)n|=(uint32_t)w<<16;
    }
    if(n==0 || n>0x10000000u)return ATA_ERR_ARG;
    *sectors=n;return 0;
}

int ata_reset(void *ctx)
{
    const ata_ctx_t *c=ctx;
    if(c==NULL)return ATA_ERR_ARG;
    outb(c->ctrl_base,6); /* SRST + nIEN (polling) */
    /* ATA/ATAPI-6 requires >=5us assertion. */
    for(unsigned i=0;i<32;i++)ata_delay_400ns(c->ctrl_base);
    outb(c->ctrl_base,2);
    ata_delay_400ns(c->ctrl_base);
    outb(c->io_base+ATA_REG_DRIVE,c->drive_select);
    ata_delay_400ns(c->ctrl_base);
    return ata_wait_ready(c->io_base,c->ctrl_base);
}

/* ADR-0014 DEC-14-6.4 (ata.h): nonzero while a PIO transfer is in flight on
 * the shared primary channel; the overlay manager refuses to start its own
 * boot-volume read under it (CONTEXT). The public entry points wrap the PIO
 * bodies, so every return path drops the count. */
volatile uint8_t g_ata_busy;

static int ata_pio_read(void *ctx, uint32_t lba, uint32_t count, void *buf)
{
	const ata_ctx_t *c = (const ata_ctx_t *)ctx;
	uint8_t *out = (uint8_t *)buf;
	uint16_t io_base;
	uint16_t ctrl_base;
	uint32_t s;

	if (c == NULL || buf == NULL || count == 0u) {
		return ATA_ERR_ARG;
	}
	/* LBA28 + the 8-bit sector count register cap this transfer. */
	if (!ata_lba28_valid(lba, count)) {
		return ATA_ERR_ARG;
	}

	io_base   = c->io_base;
	ctrl_base = c->ctrl_base;

	/* Program the IDE registers for an LBA28 READ SECTORS (ATA/ATAPI-6). The
	 * drive/head register selects channel device + carries LBA bits 24..27.
	 * Write order (DRIVE, SECCOUNT, LBA..., COMMAND) is the ATA-conformant
	 * sequence Bochs/86Box enforce (brief Sec 2.2). */
	outb((uint16_t)(io_base + ATA_REG_DRIVE),
	     (uint8_t)(c->drive_select | ((lba >> 24) & 0x0Fu)));

	/* 400 ns settle so the device has time to assert BSY before we poll, and
	 * to register the drive selection (brief Sec 2.3). */
	ata_delay_400ns(ctrl_base);
	int ready = ata_wait_command(io_base);
	if (ready != 0) {
		return ready;
	}

	outb((uint16_t)(io_base + ATA_REG_SECCOUNT), (uint8_t)(count & 0xFFu));
	outb((uint16_t)(io_base + ATA_REG_LBA_LO),   (uint8_t)(lba & 0xFFu));
	outb((uint16_t)(io_base + ATA_REG_LBA_MID),  (uint8_t)((lba >> 8) & 0xFFu));
	outb((uint16_t)(io_base + ATA_REG_LBA_HI),   (uint8_t)((lba >> 16) & 0xFFu));
	outb((uint16_t)(io_base + ATA_REG_COMMAND),  ATA_CMD_READ_SECTORS);

	/* One DRQ/transfer cycle per sector (256 words = 512 bytes each). */
	for (s = 0; s < count; s++) {
		int i;
		int rc = ata_wait_drq(io_base, ctrl_base);
		if (rc != 0) {
			return rc;   /* propagate the exact fail-loud code */
		}
		for (i = 0; i < 256; i++) {
			uint16_t w = inw((uint16_t)(io_base + ATA_REG_DATA));
			*out++ = (uint8_t)(w & 0xFFu);
			*out++ = (uint8_t)((w >> 8) & 0xFFu);
		}
	}

	return 0;
}

/*
 * ata_write_sectors -- ATA PIO LBA28 WRITE SECTORS (0x30) + CACHE FLUSH (0xE7).
 *
 * THE WRITE HALF of the disk path (beads initech-509.11). Mirrors
 * ata_read_sectors' register-programming order and fail-loud guards exactly,
 * but the data direction is REVERSED: after the WRITE SECTORS command the drive
 * raises DRQ when it is ready to ACCEPT a sector, and we push 256 16-bit words
 * (512 bytes) PER sector OUT to the data port. After the last sector we issue
 * CACHE FLUSH so the controller commits its write buffer to the medium (without
 * it, a power loss -- or in our case, a subsequent read -- could see stale
 * data). Scripted failures are covered by test-ata; the hardware round-trip
 * is covered by make test-fatwrite and test-block-device-emu.
 *
 * Ref (the repository contract): ATA/ATAPI-6, WRITE SECTORS (0x30) PIO protocol + FLUSH CACHE
 *   (0xE7); the DRQ-per-sector handshake (host writes data when DRQ is set);
 *   docs/research/fs-mount-sft-ground-truth.md Sec 1.3, Sec 2.2, Sec 2.3 (the
 *   same channel/drive-select + 400 ns settle + floating-bus convention as the
 *   read path). Returns 0 on success, a negative ATA_ERR_* on error (never an
 *   infinite spin -- bounded polls throughout, the repository contract).
 *
 * NOTE: a const-correct write buffer (the blockdev_t::write_sectors signature
 * takes `const void *`) -- we never modify it; we only read words OUT of it.
 */
static int ata_pio_write(void *ctx, uint32_t lba, uint32_t count, const void *buf)
{
	const ata_ctx_t *c   = (const ata_ctx_t *)ctx;
	const uint8_t   *in  = (const uint8_t *)buf;
	uint16_t io_base;
	uint16_t ctrl_base;
	uint32_t s;
	int      rc;

	if (c == NULL || buf == NULL || count == 0u) {
		return ATA_ERR_ARG;
	}
	if (!ata_lba28_valid(lba, count)) {
		return ATA_ERR_ARG;
	}

	io_base   = c->io_base;
	ctrl_base = c->ctrl_base;

	/* Same LBA28 register-programming order as the read path, but the command
	 * is WRITE SECTORS (0x30). (brief Sec 2.2 -- the ATA-conformant sequence
	 * Bochs/86Box enforce.) */
	outb((uint16_t)(io_base + ATA_REG_DRIVE),
	     (uint8_t)(c->drive_select | ((lba >> 24) & 0x0Fu)));

	ata_delay_400ns(ctrl_base);
	rc = ata_wait_command(io_base);
	if (rc != 0) return rc;

	outb((uint16_t)(io_base + ATA_REG_SECCOUNT), (uint8_t)(count & 0xFFu));
	outb((uint16_t)(io_base + ATA_REG_LBA_LO),   (uint8_t)(lba & 0xFFu));
	outb((uint16_t)(io_base + ATA_REG_LBA_MID),  (uint8_t)((lba >> 8) & 0xFFu));
	outb((uint16_t)(io_base + ATA_REG_LBA_HI),   (uint8_t)((lba >> 16) & 0xFFu));
	outb((uint16_t)(io_base + ATA_REG_COMMAND),  ATA_CMD_WRITE_SECTORS);

	/* One DRQ/transfer cycle per sector -- the host PUSHES the data this time
	 * (256 words = 512 bytes each). DRQ means "ready to accept a sector". */
	for (s = 0; s < count; s++) {
		int i;
		rc = ata_wait_drq(io_base, ctrl_base);
		if (rc != 0) {
			return rc;   /* propagate the exact fail-loud code */
		}
		for (i = 0; i < 256; i++) {
			uint16_t w = (uint16_t)((uint16_t)in[0] | ((uint16_t)in[1] << 8));
			outw((uint16_t)(io_base + ATA_REG_DATA), w);
			in += 2;
		}
		/* Per the PIO protocol, allow the drive a moment to deassert DRQ /
		 * raise BSY for the next sector or completion (the 400 ns altstatus
		 * settle covers this without side effects). */
		ata_delay_400ns(ctrl_base);
	}

	/* CACHE FLUSH so the write buffer is committed before any read sees it
	 * (the repository contract / the repository contract: a subsequent read of what we wrote must be authoritative,
	 * not a stale-cache artifact). FLUSH transfers no data -> wait BSY-clear. */
	rc = ata_wait_ready(io_base, ctrl_base);
	if (rc != 0) return rc;
	rc = ata_wait_command(io_base);
	if (rc != 0) return rc;
	outb((uint16_t)(io_base + ATA_REG_COMMAND), ATA_CMD_CACHE_FLUSH);
	rc = ata_wait_ready(io_base, ctrl_base);
	if (rc != 0) {
		return rc;
	}

	return 0;
}

int ata_read_sectors(void *ctx, uint32_t lba, uint32_t count, void *buf)
{
	int rc;
	g_ata_busy++;
	rc = ata_pio_read(ctx, lba, count, buf);
	g_ata_busy--;
	return rc;
}

int ata_write_sectors(void *ctx, uint32_t lba, uint32_t count, const void *buf)
{
	int rc;
	g_ata_busy++;
	rc = ata_pio_write(ctx, lba, count, buf);
	g_ata_busy--;
	return rc;
}

void ata_blockdev_init(blockdev_t *dev, ata_ctx_t *ctx)
{
	if (dev == NULL) {
		return;
	}
	dev->ctx           = ctx;            /* channel + drive descriptor       */
	dev->read_sectors  = ata_read_sectors;
	dev->write_sectors = ata_write_sectors;  /* FAT write (beads initech-509.11) */
}

void ata_ctx_init_primary_master(ata_ctx_t *ctx)
{
	if (ctx == NULL) {
		return;
	}
	ctx->io_base      = ATA_IO_BASE_PRIMARY;
	ctx->ctrl_base    = ATA_CTRL_PRIMARY;
	ctx->drive_select = ATA_DRIVE_MASTER_LBA;
}

void ata_ctx_init_primary_slave(ata_ctx_t *ctx)
{
	if (ctx == NULL) {
		return;
	}
	ctx->io_base      = ATA_IO_BASE_PRIMARY;
	ctx->ctrl_base    = ATA_CTRL_PRIMARY;
	ctx->drive_select = ATA_DRIVE_SLAVE_LBA;
}

/* ===========================================================================
 * CRITICAL-ERROR WRAPPER BLOCKDEV (beads initech-mvg, ADR-0003 DEC-10)
 * ===========================================================================
 * Period-authentic DOS: a hard sector-I/O failure is caught by the DISK DRIVER,
 * which raises INT 24h and honors the operator's Abort/Retry/Fail. We model that
 * with a blockdev_t that wraps the real backend (ata above, or the host file
 * backend in the oracle) and routes any negative inner return through the bound
 * critical-error hook (int21_run_critical_error in the kernel; a stub in the
 * oracle). fat12.c calls through this wrapper, so it -- and every fat12 read/
 * write -- inherits A/R/F handling with no change to fat12.c or its 20 device
 * call sites. NULL hook -> transparent (the inner error is returned verbatim,
 * the historical Fail). Ref: RBIL INT 24h; ADR-0003 DEC-10; blockdev.h contract
 * (0 ok / negative on error -- the repository contract). */

/* One process-wide hook (single-tenant DOS; no reentrant disk I/O -- the InDOS
 * model in int21.c). NULL until the kernel/oracle binds it. */
static crit_blockdev_hook_t g_crit_hook = NULL;

void crit_blockdev_set_hook(crit_blockdev_hook_t hook)
{
	g_crit_hook = hook;
}

static crit_blockdev_area_t g_crit_area = NULL;
static crit_blockdev_drive_t g_crit_drive_map = NULL;
static int g_crit_failing_drive = -1;

void crit_blockdev_set_drive_map(crit_blockdev_drive_t map)
{
	g_crit_drive_map = map;
}

int crit_blockdev_failing_drive(void)
{
	return g_crit_failing_drive;
}

void crit_blockdev_set_data_area(crit_blockdev_area_t area)
{
	g_crit_area = area;
}

/* Decide whether to re-issue after an inner failure: ask the bound hook (which
 * raises INT 24h + reads A/R/F, and on Abort terminates inside the call). A
 * RETRY answer returns 1 (the wrapper loops, bounded by CRIT_BLOCKDEV_MAX_
 * RETRIES); any other answer (Fail, or a returned Abort) returns 0 (propagate
 * the inner error). No hook bound -> 0 (transparent: never re-issue, return the
 * error -- the historical behavior). */
static int crit_decide(const crit_blockdev_t *cb, int op_is_write,
                       int device_error, uint32_t lba, uint32_t count)
{
	if (g_crit_hook == NULL) {
		return CRIT_BLOCKDEV_FAIL; /* transparent: propagate the inner error */
	}
	/* DOS 3.30 offers Ignore for a failed data-area write as for a read
	 * (tests/fixtures/critical33/write-fail.txt, write-ignore.txt). */
	int ignore = g_crit_area && g_crit_area(&cb->dev, lba, count);
	g_crit_failing_drive = g_crit_drive_map ?
	    g_crit_drive_map(&cb->dev, lba, count) : -1;
	int decision = g_crit_hook(op_is_write, device_error, ignore);
	g_crit_failing_drive = -1;
	if (decision == CRIT_BLOCKDEV_IGNORE && !ignore) decision = CRIT_BLOCKDEV_FAIL;
	return decision;
}

/* Wrapped READ: call the inner read; on a negative return raise the critical-
 * error path and, on a Retry decision, re-issue -- bounded so a permanently-dead
 * drive cannot spin forever (the repository contract). Returns 0 on a (possibly retried) success
 * or the LAST inner error code on Fail/Abort/budget-exhaustion. */
static int crit_blockdev_read(void *ctx, uint32_t lba, uint32_t count, void *buf)
{
	crit_blockdev_t *cb = (crit_blockdev_t *)ctx;
	uint32_t         attempt;
	int              rc;

	if (cb == NULL || cb->inner == NULL || cb->inner->read_sectors == NULL) {
		return ATA_ERR_ARG;        /* fail loud: a misconfigured wrapper */
	}

	for (attempt = 0u; ; attempt++) {
		rc = cb->inner->read_sectors(cb->inner->ctx, lba, count, buf);
		if (rc == 0) {
			return 0;              /* success (first try or after a Retry) */
		}
		/* Hard error: raise INT 24h. Stop re-issuing once the bound budget is
		 * spent even if the operator keeps choosing Retry on a dead drive. */
		if (attempt >= CRIT_BLOCKDEV_MAX_RETRIES) return rc;
		int decision = crit_decide(cb, 0 /* read */, rc, lba, count);
		if (decision == CRIT_BLOCKDEV_IGNORE) {
			return 0;              /* DOS 3.30 Ignore: the read counts as done */
		}
		if (decision != CRIT_BLOCKDEV_RETRY) {
			return rc;             /* Fail / Abort-returned -> error */
		}
		/* else: Retry -> loop and re-issue the SAME read. */
	}
}

/* Wrapped WRITE: the write twin of crit_blockdev_read. A NULL inner write_sectors
 * (a read-only backend == write-protect) is itself a hard error: raise INT 24h
 * (the operator's choice still applies, though a Retry cannot succeed against a
 * read-only device, so it is bounded the same way) and propagate the error. */
static int crit_blockdev_write(void *ctx, uint32_t lba, uint32_t count,
                               const void *buf)
{
	crit_blockdev_t *cb = (crit_blockdev_t *)ctx;
	uint32_t         attempt;
	int              rc;

	if (cb == NULL || cb->inner == NULL) {
		return ATA_ERR_ARG;
	}

	for (attempt = 0u; ; attempt++) {
		if (cb->inner->write_sectors == NULL) {
			rc = ATA_ERR_ARG;      /* write-protect: no write backend (the repository contract) */
		} else {
			rc = cb->inner->write_sectors(cb->inner->ctx, lba, count, buf);
		}
		if (rc == 0) {
			return 0;
		}
		if (attempt >= CRIT_BLOCKDEV_MAX_RETRIES) return rc;
		int decision = crit_decide(cb, 1 /* write */, rc, lba, count);
		if (decision == CRIT_BLOCKDEV_IGNORE) {
			return 0;              /* DOS 3.30 Ignore: the write counts as done */
		}
		if (decision != CRIT_BLOCKDEV_RETRY) {
			return rc;
		}
	}
}

void crit_blockdev_init(crit_blockdev_t *cb, const blockdev_t *inner)
{
	if (cb == NULL) {
		return;
	}
	cb->inner          = inner;
	cb->dev.ctx        = cb;
	cb->dev.read_sectors  = crit_blockdev_read;
	/* Mirror the inner device's write capability: a read-only inner stays read-
	 * only through the wrapper (so an absdisk/write-protect probe still sees a
	 * NULL write member, the contract the int21 absolute-disk seam relies on). */
	cb->dev.write_sectors =
	    (inner != NULL && inner->write_sectors != NULL) ? crit_blockdev_write
	                                                     : NULL;
}
