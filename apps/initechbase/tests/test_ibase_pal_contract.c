/*
 * tests/test_ibase_pal_contract.c -- the PAL contract oracle (S0.1).
 *
 * FACTORY host test (CLAUDE.md Law 3): libc OK. Reuses the seed test_assert.h
 * idiom (TEST_HARNESS / CHECK / TEST_SUMMARY) -- a non-zero process exit on any
 * failed check (CLAUDE.md Law 2: the oracle is the truth, never false-green).
 *
 * This is the S0.1 gate: it proves the ibase_pal vtable contract
 * (os/ibase/include/ibase/pal.h) is COMPLETE and LINKABLE. It links the
 * freestanding pal_null binding (os/ibase/pal/pal_null.c), then calls EVERY
 * vtable slot exactly once through the contract and asserts each behaves as the
 * null binding documents (fail-loud negative on the fd/int slots; no-op / zero
 * on the void slots; NULL from alloc). If a slot were missing from the struct,
 * pal_null.c would not compile against pal.h and this test would not link -- so
 * a green run certifies the whole contract surface exists and is bound.
 *
 * It also smoke-checks the enums (mode flags / whence / pal_err) so the
 * documented INT 21h mappings have stable, distinct constants the bindings can
 * key on.
 *
 * Ref (Law 1): IBASE-implementation-plan.md S0.1 + Sec 8.1 (the contract);
 *   ADR-0008 DEC-02 (the PAL is the ONLY OS surface; the terminal extension +
 *   seek=filesize idiom).
 *
 * ASCII-clean (Rule 12). No timestamps / host paths (Rule 11).
 */

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "test_assert.h"   /* seed/, on -Iseed                       */
#include "ibase/pal.h"     /* os/ibase/include/, on -Ios/ibase/include */

TEST_HARNESS();

/* The completeness proof lives in pal_null.c: a fully-bound null vtable. */
extern ibase_pal_t ibase_pal_null;

int main(void)
{
	ibase_pal_t *p = &ibase_pal_null;
	char    buf[16];
	uint8_t yy = 0xAA, mm = 0xAA, dd = 0xAA;

	/* ---- enum sanity: the documented mode / whence / error constants ---- */
	CHECK(PAL_RD == 0 && PAL_WR == 1 && PAL_RDWR == 2,
	      "open mode access bits RD/WR/RDWR == 0/1/2 (INT 21h AH=3Dh AL)");
	CHECK(PAL_CREATE == 4 && PAL_TRUNC == 8,
	      "open mode CREATE/TRUNC are distinct OR-able flags (4/8)");
	CHECK(PAL_SEEK_SET == 0 && PAL_SEEK_CUR == 1 && PAL_SEEK_END == 2,
	      "seek whence SET/CUR/END == 0/1/2 (INT 21h AH=42h AL); END = filesize");
	CHECK(PAL_OK == 0, "PAL_OK == 0 (success)");
	CHECK(PAL_ENOENT != PAL_EACCES && PAL_EACCES != PAL_EIO &&
	      PAL_EIO != PAL_ENOSPC && PAL_ENOENT != PAL_ENOSPC,
	      "pal_err codes are distinct (symbolic compare, never magnitude)");

	/* ---- every vtable slot is bound (non-NULL function pointer) ---- */
	/* By construction over the WHOLE struct, not a hand list: ibase_pal is
	 * only function pointers (pal_null.c pins the count), so walk it as an
	 * array; the one deliberately-empty slot is status (no status line on the
	 * null binding). A slot dropped from pal_null.c's designated initializer
	 * is NULL and fails here. */
	{
		void (*slot[sizeof(ibase_pal_t) / sizeof(void (*)(void))])(void);
		size_t n = sizeof(slot) / sizeof(slot[0]), i, unbound = 0;
		size_t status_ix = offsetof(ibase_pal_t, status) / sizeof(slot[0]);
		memcpy(slot, p, sizeof(slot));
		for (i = 0; i < n; i++)
			if (i != status_ix && slot[i] == 0) {
				fprintf(stderr, "  unbound ibase_pal slot #%u\n", (unsigned)i);
				unbound++;
			}
		CHECK(sizeof(ibase_pal_t) == n * sizeof(slot[0]),
		      "ibase_pal holds only function-pointer slots");
		CHECK(unbound == 0, "every ibase_pal slot except status is bound");
	}
	CHECK(p->open && p->close && p->read && p->write && p->seek &&
	      p->remove && p->rename, "file-I/O slots are all bound");
	CHECK(p->conout && p->conin_line, "cooked-console slots are bound");
	CHECK(p->conin_char && p->gotoxy && p->set_attr,
	      "terminal-extension slots are bound (DEC-02 rev: @SAY/GET/READ)");
	CHECK(p->today, "clock slot is bound (injectable, AH=2Ah)");
    CHECK(p->iscolor && p->iscolor(p)==0,"null colour capability slot bound and false");
    CHECK(p->say_screen && p->say_screen(p,2,3,"X",1)==-PAL_EIO,
          "null positioned screen output fails loud");
    CHECK(p->paint && p->paint(p,2,3,"X",1)==-PAL_EIO,
          "paint is bound and fails loud on the null PAL");
    CHECK(p->printout && p->printout(p,"X",1)==-PAL_EIO,
          "null printer output fails loud");
	CHECK(p->alloc && p->reset, "arena slots are bound (AH=48h)");
    CHECK(p->acquire && p->release,"persistent owner slots bound");
    CHECK(p->acquire(p,16u)==NULL,"null persistent allocation fails loud");
    p->release(p,NULL);

	/* ---- call each slot once through the contract; assert null behaviour ---- */

	/* file-I/O: every slot fails loud with a negative (-pal_err). */
	CHECK(p->open(p, "X.DBF", PAL_RD) < 0,
	      "null open() fails loud (negative)");
	CHECK(p->close(p, 3) < 0,
	      "null close() fails loud (negative)");
	CHECK(p->read(p, 3, buf, (uint32_t)sizeof buf) < 0,
	      "null read() fails loud (negative)");
	CHECK(p->write(p, 3, buf, (uint32_t)sizeof buf) < 0,
	      "null write() fails loud (negative)");
	CHECK(p->seek(p, 3, 0, PAL_SEEK_END) < 0,
	      "null seek()/filesize fails loud (negative)");
	CHECK(p->remove(p, "X.DBF") < 0,
	      "null remove() fails loud (negative)");
	CHECK(p->rename(p, "A.DBF", "B.DBF") < 0,
	      "null rename() fails loud (negative)");

	/* cooked console: conout is a void no-op; conin_line signals EOF (<0). */
	p->conout(p, "hello", 5u);   /* must be callable + return cleanly */
	CHECK(p->conin_line(p, buf, (uint32_t)sizeof buf) < 0,
	      "null conin_line() returns EOF (negative)");
    CHECK(p->conin_command && p->conin_command(p,buf,sizeof buf)<0,
          "null dot-command input returns EOF (at-enter PAL extension)");
    CHECK(p->prompt!=NULL,"null dot-prompt preparation is callable");
    if(p->prompt) p->prompt(p,1,0);
    if(p->scoreboard) p->scoreboard(p,1);

	/* terminal extension: conin_char EOF (<0); gotoxy/set_attr void no-ops. */
	CHECK(p->conin_char(p) < 0,
	      "null conin_char() returns EOF (negative)");
	p->gotoxy(p, 0u, 0u);        /* callable no-op */
	p->set_attr(p, 0x07u);       /* callable no-op */

	/* clock: null binding zeroes the packed date. */
	p->today(p, &yy, &mm, &dd);
	CHECK(yy == 0 && mm == 0 && dd == 0,
	      "null today() writes a zeroed packed date");

	/* arena: alloc has nothing to give (engine fails loud on NULL); reset no-op. */
	CHECK(p->alloc(p, 64u) == NULL,
	      "null alloc() returns NULL (arena exhausted by construction)");
	p->reset(p, NULL);           /* callable no-op */

	/* command processor (RUN / !; initech-n8q8): no COMMAND.COM -> fail loud. */
	CHECK(p->exec && p->exec(p, "VER") < 0,
	      "null exec() refuses (negative): engine raises error 92");

	/* program interruption (initech-39e5): no keyboard, no drive. */
	CHECK(p->conin_escape && p->conin_escape(p) == 0,
	      "null conin_escape() reports no Esc (a program is never interrupted)");
	CHECK(p->curdrive && p->curdrive(p) < 0,
	      "null curdrive() has no drive (the trace omits it)");

	return TEST_SUMMARY("test_ibase_pal_contract");
}
