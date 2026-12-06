/*
 * harness/proptest/test_stdfile.c -- FLAIR Standard File (SFGetFile) host
 * oracle.
 *
 *  (FLAIR Phase 4.5 -- SFGetFile first cut).
 * Ref:    stdfile.h / stdfile.c (the API under test).
 *         IM-I Standard File Package (SFGetFile / SFReply): a modal list of the
 *         current directory; Open returns on a file and descends on a folder;
 *         SFReply.good / SFReply.fName.
 *         independent checks (oracle truth -- NOT by-construction),
 *         (Red->Green->Refactor), mutation checks (mutation-proven), ASCII source (ASCII).
 *
 * ANTI-BY-CONSTRUCTION (independent checks, the central discipline):
 *   The INDEPENDENT golden is a hand-authored FIXTURE PROVIDER (the directory
 *   source the SUT navigates) PLUS an op/expected sequence whose EXPECTED values
 *   are LITERAL constants in THIS file -- never read back from the
 *   FlairStandardFile / FlairList internals. The data flows:
 *
 *      fixture provider (golden)  ->  SUT (open/navigate/select)  ->  FlairList
 *      cell  ->  read back through the SUT  ->  compared to a LITERAL.
 *
 *   So a wrong row, a missing re-enumeration, or a wrong returned entry shows up
 *   as a mismatch against an independent literal. (Same pattern as test_list.c:
 *   "Drive A" is both injected and checked, but the EXPECTED side is a literal.)
 *
 *   Independent fixture (the only directory truth in this test):
 *     "/"      -> [ "REPORT.DBF"(file), "DATA"(dir), "TPS.TXT"(file) ]
 *     "/DATA"  -> [ "Q1.WKS"(file), "Q2.WKS"(file) ]
 *
 * COORDINATE CONVENTION (from list.h; do NOT use positional initializers):
 *   Cell = flair_point_t { int16_t v; int16_t h; }; Cell.h = COLUMN,.v = ROW.
 *   Pixel point likewise: flair_point_t {.v = y,.h = x }.
 *
 * regression patches COVERAGE (mutation checks -- each mutant must COMPILE and go RED):
 *   return wrong cell patch  doOpen returns entry 0 regardless of selection ->
 *                             step 5 returns "REPORT.DBF" not "TPS.TXT" -> RED.
 *   no navigate patch        navigate does not re-enumerate -> step 3 count
 *                             stays 3 / row 0 != "Q1.WKS" -> RED.
 *   cancel good patch        doCancel sets good=1 -> step 6 good != 0 -> RED.
 *
 * Compile (host, green):
 *   cc -std=c11 -Wall -Wextra -Werror -D_POSIX_C_SOURCE=200809L \
 *      -Ispec -Ios/flair -Ios/flair/region -Iseed \
 *      -o /tmp/flair-tests/test_stdfile \
 *      harness/proptest/test_stdfile.c os/flair/stdfile.c os/flair/list.c \
 *      os/flair/heap.c os/flair/region/region.c
 *
 * Compile each mutant (each must exit non-zero = RED):
 *   cc... -return wrong cell patch -o /tmp/flair-tests/test_stdfile_mut_cell
 *   cc... -no navigate patch       -o /tmp/flair-tests/test_stdfile_mut_nav
 *   cc... -cancel good patch       -o /tmp/flair-tests/test_stdfile_mut_cancel
 *
 * Kernel type-check (compile only, no link):
 *   gcc -m32 -ffreestanding -nostdlib -std=c11 -Wall -Wextra -Werror \
 *       -Ispec -Ios/initechdos -Ios/flair -Ios/flair/region \
 *       -c os/flair/stdfile.c
 *
 * ASCII-clean. No timestamps / no nondeterminism.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "stdfile.h"      /* FlairStandardFile, FlairSF* API   (-Ios/flair)     */
#include "event_model.h"
#include "test_assert.h"  /* TEST_HARNESS / CHECK / TEST_SUMMARY (-Iseed)       */

TEST_HARNESS();

/* --------------------------------------------------------------------------
 * The INDEPENDENT fixture provider (the golden directory source).
 *
 * This stands in for fat12_read_root_dir + fat12_format_83 on the real system.
 * It is the ONLY directory truth the SUT sees; the SUT must faithfully move its
 * entries into the FlairList and navigate between its two directories.
 * -------------------------------------------------------------------------- */
static void fx_set(FlairSFEntry *e, const char *name, uint8_t is_dir,
                   uint32_t size)
{
    /* host-side helper: libc string.h is fine in the harness (freestanding product C excludes it
     * only in the ARTIFACT, stdfile.c). */
    memset(e->name, 0, sizeof(e->name));
    strncpy(e->name, name, sizeof(e->name) - 1);
    e->is_dir = is_dir;
    e->size   = size;
}

static int fixture_provider(const char *path, FlairSFEntry *out, int16_t max,
                            void *user)
{
    if (user != NULL && strcmp(path, "/DATA") == 0) return -1;
    if (strcmp(path, "/") == 0) {
        if (max < 3) return -1;
        fx_set(&out[0], "REPORT.DBF", 0, 2048);
        fx_set(&out[1], "DATA",       1, 0);
        fx_set(&out[2], "TPS.TXT",    0, 512);
        return 3;
    }
    if (strcmp(path, "/DATA") == 0) {
        if (max < 2) return -1;
        fx_set(&out[0], "Q1.WKS", 0, 100);
        fx_set(&out[1], "Q2.WKS", 0, 200);
        return 2;
    }
    return -1;   /* unknown path -> provider error */
}

/* row_equals: read FlairList row `row` (column 0) back THROUGH the SUT's list
 * and compare its bytes to the LITERAL `want` (independent golden). */
static int row_equals(const FlairStandardFile *sf, int16_t row,
                      const char *want)
{
    uint8_t buf[FLAIR_SF_NAME_MAX + 8];
    int16_t n;
    int16_t wlen = (int16_t)strlen(want);
    Cell    c;
    c.h = 0;
    c.v = row;

    memset(buf, 0, sizeof(buf));
    n = FlairLGetCell(&sf->list, buf, (int16_t)sizeof(buf), c);
    if (n != wlen) {
        return 0;
    }
    return memcmp(buf, want, (size_t)wlen) == 0;
}

static int large_directory(const char *path, FlairSFEntry *out, int16_t max,
                           void *user)
{
    int entries = strcmp(path, "/FULL") == 0 ? 513 : *(const int *)user;
    for (int i = 0; i < entries && i < max; i++) {
        char name[13];
        snprintf(name, sizeof name, "F%03u.TXT", (unsigned)i);
        fx_set(&out[i], name, 0, 0);
    }
    if (strcmp(path, "/") == 0) fx_set(&out[0], "FULL", 1, 0);
    return entries;
}

static void test_large_directory(FlairStandardFile *sf, Cell cs, rgn_rect_t rv)
{
    int entries = 33;
    FlairSFReply reply;

    CHECK(FlairSF_open(sf, large_directory, &entries, cs, rv) == FLAIR_SF_OK,
          "33 entries open a usable root list");
    CHECK(FlairSF_count(sf) == 33, "all 33 supplied entries are available");
    /* alphabetized: F001.TXT .. F032.TXT, then the folder FULL */
    CHECK(strcmp(sf->entries[32].name, "FULL") == 0, "the folder FULL sorts after F032.TXT");
    FlairSF_select(sf, 31);
    FlairSF_doOpen(sf, &reply);
    CHECK(reply.good && strcmp(reply.fName, "F032.TXT") == 0,
          "Open returns the last filename");

    entries = 512;
    CHECK(FlairSF_open(sf, large_directory, &entries, cs, rv) == FLAIR_SF_OK,
          "an installed disk's full root fits");
    FlairSF_select(sf, 511);
    CHECK(FlairSF_click(sf, (flair_point_t){.h = 21, .v = 41}) == 480,
          "a click on the last list page selects its directory index");
    FlairSF_select(sf, 510);
    FlairSF_doOpen(sf, &reply);
    CHECK(reply.good && strcmp(reply.fName, "F511.TXT") == 0,
          "Open returns the last filename in a full root");

    /* The provider wrote a prefix before signalling overflow, as FAT does. */
    entries = 3;
    CHECK(FlairSF_open(sf, large_directory, &entries, cs, rv) == FLAIR_SF_OK,
          "start at the parent of an overflowing directory");
    FlairSF_select(sf, 1);
    CHECK(FlairSF_navigate(sf, 2) == FLAIR_SF_ERR_OVERFLOW,
          "513-entry child reports overflow");
    CHECK(strcmp(sf->path, "/") == 0 && FlairSF_count(sf) == 3 &&
          sf->entries[2].is_dir && strcmp(sf->entries[2].name, "FULL") == 0,
          "overflow leaves the parent path, count and entries together");
    FlairSF_doOpen(sf, &reply);
    CHECK(reply.good && strcmp(reply.fName, "F002.TXT") == 0,
          "overflow also preserves the parent's selection");
}

static void test_filename(void)
{
    FlairSFName field;
    const FlairTE *edit = &field.edit;
    FlairSFName_init(&field, "untitled");
    CHECK(strcmp(edit->text, "UNTITLED") == 0 &&
          edit->selStart == 0 && edit->selEnd == 8,
          "the whole suggested name is selected");
    CHECK(FlairSFName_key(&field, 'w', 0) && strcmp(edit->text, "W") == 0,
          "typing replaces the suggestion");
    FlairSFName_init(&field, "ABCD.TXT");
    FlairSFName_click(&field, -5, 0);
    CHECK(edit->selStart == 0 && edit->selEnd == 0, "click positions the caret");
    FlairSFName_key(&field, 0x4D00u, FLAIR_EVT_MOD_SHIFT_KEY);
    FlairSFName_key(&field, 'z', 0);
    CHECK(strcmp(edit->text, "ZBCD.TXT") == 0, "typing replaces the shifted range");
    FlairSFName_key(&field, 0x5300u, 0);
    CHECK(strcmp(edit->text, "ZCD.TXT") == 0, "Delete removes the next character");
    FlairSFName_key(&field, 'a', FLAIR_EVT_MOD_CONTROL_KEY);
    CHECK(edit->selStart == 0 && edit->selEnd == 7 &&
          strcmp(edit->text, "ZCD.TXT") == 0, "Ctrl-A selects the current name");
    FlairSFName_key(&field, 0x08u, 0);
    CHECK(edit->teLength == 0 && edit->text[0] == '\0',
          "Backspace deletes the selection and terminates the DOS name");
}

int main(void)
{
    static FlairStandardFile sf;
    FlairSFReply reply;
    Cell         cs;
    rgn_rect_t   rv;
    int          r;
    int16_t      n;

    /* List geometry -- LITERALS (NOT derived from any SUT state).
     *   cellSize: h=200 px wide, v=16 px high.
     *   rView:    top=40, left=20, bottom=40+3*16=88, right=20+200=220. */
    cs.h = 200;
    cs.v = 16;
    rv.top    = 40;
    rv.left   = 20;
    rv.bottom = 88;
    rv.right  = 220;

    /* -----------------------------------------------------------------------
     * STEP 1: FlairSF_open at "/" -> count==3; 3 list rows, alphabetized
     *         although the provider gives disk order REPORT.DBF, DATA, TPS.TXT:
     *         "the alphabetized list of the directory's contents" (Macintosh
     *         System Software User's Guide 6.0, p. 97; initech-ctv2r).
     * ----------------------------------------------------------------------- */
    r = FlairSF_open(&sf, fixture_provider, NULL, cs, rv);
    CHECK(r == FLAIR_SF_OK, "step-1: FlairSF_open(\"/\") returns FLAIR_SF_OK");

    n = FlairSF_count(&sf);
    CHECK(n == 3, "step-1: count == 3 at root (literal)");

    /* The FlairList must have 3 rows (dataBounds.bottom is the row count). */
    CHECK(sf.list.dataBounds.bottom == 3,
          "step-1: FlairList has 3 rows (dataBounds.bottom == 3, literal)");
    CHECK(sf.list.dataBounds.right == 1,
          "step-1: FlairList is single-column (dataBounds.right == 1, literal)");

    /* Row cells equal the independent literals (read back through the list). */
    CHECK(row_equals(&sf, 0, "DATA"),
          "step-1: list row 0 cell == \"DATA\" (alphabetized)");
    CHECK(row_equals(&sf, 1, "REPORT.DBF"),
          "step-1: list row 1 cell == \"REPORT.DBF\" (alphabetized)");
    CHECK(row_equals(&sf, 2, "TPS.TXT"),
          "step-1: list row 2 cell == \"TPS.TXT\" (literal bytes)");

    /* -----------------------------------------------------------------------
     * STEP 2: select(1); doOpen -> good==1, fName=="REPORT.DBF" (literal),
     *         is_dir==0.
     * ----------------------------------------------------------------------- */
    FlairSF_select(&sf, 1);
    memset(&reply, 0xCC, sizeof(reply));
    FlairSF_doOpen(&sf, &reply);

    CHECK(reply.good == 1, "step-2: doOpen on a file -> reply.good == 1");
    CHECK_STR_EQ(reply.fName, "REPORT.DBF",
                 "step-2: reply.fName == \"REPORT.DBF\" (literal)");
    CHECK(reply.is_dir == 0, "step-2: reply.is_dir == 0 (a file)");

    /* -----------------------------------------------------------------------
     * STEP 3: navigate(0) into the "DATA" folder -> count==2; row 0 == "Q1.WKS";
     *         select(0); doOpen -> fName=="Q1.WKS".
     *   FAILS under no navigate patch (count stays 3 / row 0 == "REPORT.DBF").
     * ----------------------------------------------------------------------- */
    r = FlairSF_navigate(&sf, 0);
    CHECK(r == FLAIR_SF_OK, "step-3: FlairSF_navigate(0) [DATA] returns OK");

    n = FlairSF_count(&sf);
    CHECK(n == 2,
          "step-3: count == 2 inside DATA (literal) -- FAILS SF_MUT_NO_NAVIGATE");
    CHECK(row_equals(&sf, 0, "Q1.WKS"),
          "step-3: list row 0 == \"Q1.WKS\" -- FAILS SF_MUT_NO_NAVIGATE");
    CHECK(row_equals(&sf, 1, "Q2.WKS"),
          "step-3: list row 1 == \"Q2.WKS\" (literal)");

    FlairSF_select(&sf, 0);
    memset(&reply, 0xCC, sizeof(reply));
    FlairSF_doOpen(&sf, &reply);
    CHECK(reply.good == 1, "step-3: doOpen on Q1.WKS -> good == 1");
    CHECK_STR_EQ(reply.fName, "Q1.WKS",
                 "step-3: reply.fName == \"Q1.WKS\" (literal)");

    /* -----------------------------------------------------------------------
     * STEP 4: up -> back at "/", count==3 again; row 1 == "REPORT.DBF".
     * ----------------------------------------------------------------------- */
    r = FlairSF_up(&sf);
    CHECK(r == FLAIR_SF_OK, "step-4: FlairSF_up() returns OK");

    n = FlairSF_count(&sf);
    CHECK(n == 3, "step-4: count == 3 back at root (literal)");
    CHECK(row_equals(&sf, 1, "REPORT.DBF"),
          "step-4: list row 1 == \"REPORT.DBF\" again (literal)");

    /* -----------------------------------------------------------------------
     * STEP 5: click a local point hitting ROW 2 -> selects "TPS.TXT";
     *         doOpen -> fName=="TPS.TXT".
     *   Local point (LITERAL arithmetic, NOT from SUT state):
     *     v = rView.top(40) + 2*cellSize.v(16) + 4 = 76  (in [72,88) -> row 2)
     *     h = rView.left(20) + 10               = 30  (in [20,220) -> col 0)
     *     row_off = (76-40)/16 = 2; col_off = (30-20)/200 = 0 -> cell (h=0,v=2).
     *   FAILS under return wrong cell patch (returns entry 0 "REPORT.DBF").
     * ----------------------------------------------------------------------- */
    {
        flair_point_t pt;
        pt.v = 76;   /* y -> row 2 */
        pt.h = 30;   /* x -> col 0 */

        r = FlairSF_click(&sf, pt);
        CHECK(r == 2, "step-5: FlairSF_click(row 2) returns hit row 2 (literal)");

        memset(&reply, 0xCC, sizeof(reply));
        FlairSF_doOpen(&sf, &reply);
        CHECK(reply.good == 1, "step-5: doOpen on TPS.TXT -> good == 1");
        CHECK_STR_EQ(reply.fName, "TPS.TXT",
                     "step-5: reply.fName == \"TPS.TXT\" "
                     "-- FAILS SF_MUT_RETURN_WRONG_CELL");
        CHECK(reply.is_dir == 0, "step-5: reply.is_dir == 0 (a file)");
    }

    /* -----------------------------------------------------------------------
     * STEP 6: doCancel -> reply.good == 0.
     *   FAILS under cancel good patch (good == 1).
     * ----------------------------------------------------------------------- */
    memset(&reply, 0xCC, sizeof(reply));
    FlairSF_doCancel(&sf, &reply);
    CHECK(reply.good == 0,
          "step-6: doCancel -> reply.good == 0 -- FAILS SF_MUT_CANCEL_GOOD");

    /* -----------------------------------------------------------------------
     * STEP 7: doOpen with a FOLDER selected -> the documented IM folder rule:
     *         NAVIGATE into the folder, leave reply.good == 0 (not-confirmed).
     *   We are at root (3 entries). Select row 0 ("DATA", a folder), doOpen:
     *     reply.good == 0 (not confirmed) AND count becomes 2 (descended into
     *     DATA) AND row 0 == "Q1.WKS".
     *   ALSO FAILS under no navigate patch (doOpen's navigate is the no-op,
     *   count stays 3) -- a second independent witness for that mutant.
     * ----------------------------------------------------------------------- */
    FlairSF_select(&sf, 0);            /* "DATA" -- the folder */
    memset(&reply, 0xCC, sizeof(reply));
    FlairSF_doOpen(&sf, &reply);

    CHECK(reply.good == 0,
          "step-7: doOpen on a FOLDER -> good == 0 (navigate, not confirm; IM)");
    CHECK(reply.is_dir == 1, "step-7: reply.is_dir == 1 (the folder)");
    CHECK_STR_EQ(reply.fName, "DATA",
                 "step-7: reply.fName == \"DATA\" (the navigated folder)");

    n = FlairSF_count(&sf);
    CHECK(n == 2,
          "step-7: doOpen-on-folder DESCENDED -> count == 2 (inside DATA)");
    CHECK(row_equals(&sf, 0, "Q1.WKS"),
          "step-7: after folder-Open, row 0 == \"Q1.WKS\" (descended into DATA)");

    /* a rejected folder navigation cannot describe a successful descent. */
    CHECK(FlairSF_open(&sf, fixture_provider, &sf, cs, rv) == FLAIR_SF_OK,
          "q9cr provider setup");
    FlairSF_select(&sf, 0);
    memset(&reply, 0xcc, sizeof reply);
    FlairSF_doOpen(&sf, &reply);
    CHECK(reply.good == 0 && reply.is_dir == 0 && reply.fName[0] == 0,
          "q9cr failed navigation returns no selection");
    CHECK(FlairSF_count(&sf) == 3 && row_equals(&sf, 1, "REPORT.DBF"),
          "q9cr rejected descent preserves parent list");
    test_large_directory(&sf, cs, rv);
    test_filename();
    return TEST_SUMMARY("test-stdfile");
}
