#include <string.h>

#include "stdfile.h"
#include "toolbox_gate.h"
#include "test_assert.h"
TEST_HARNESS();

/* Host binding to the chooser implementation in desktop/dialogs.c. */
extern FlairStandardFile g_sf;
int sf_dos_path(const char *name, char *out);
int sf_name_ok(const char *name);

int main(void)
{
    char reply[TBX_SF_REPLY_BYTES];
    char previous[sizeof reply];
    const char path[] =
        "/AAAAAAAA.DIR/BBBBBBBB.DIR/CCCCCCCC.DIR/DDDDDDDD.DIR"
        "/EEEEEEEE.DIR/FFFFFFFF.DIR/GGGGGGGG.DIR/HHHHHHHH.DIR/IIIIIIII.DIR";
    const char exact[] =
        "AAAAAAAA.DIR\\BBBBBBBB.DIR\\CCCCCCCC.DIR\\DDDDDDDD.DIR\\"
        "EEEEEEEE.DIR\\FFFFFFFF.DIR\\GGGGGGGG.DIR\\HHHHHHHH.DIR\\IIIIIIII.DIR\\123456.TXT";

    /* Toolbox Gate §13 requires the whole chosen file's DOS path, including
     * its terminator. Both names are valid 8.3 names in the same folder. */
    _Static_assert(sizeof exact == TBX_SF_REPLY_BYTES, "exact-fit fixture");
    memset(reply, 0xA5, sizeof reply);
    memcpy(g_sf.path, path, sizeof path);
    CHECK(sf_dos_path("123456.txt", reply) == FLAIR_SF_OK, "exact fit is accepted");
    CHECK(memcmp(reply, exact, sizeof exact) == 0, "reply preserves the full path at exact fit");

    memcpy(previous, reply, sizeof reply);
    CHECK(sf_dos_path("1234567.txt", reply) == FLAIR_SF_ERR_PATH, "overlong path is refused");
    CHECK(memcmp(reply, previous, sizeof reply) == 0, "overlong path leaves reply untouched");

    /* Toolbox Gate §13: Save returns one 8.3 name in the displayed folder. */
    CHECK(!sf_name_ok("APPS\\X.TXT"), "a Save name cannot descend into a DOS directory");
    CHECK(!sf_name_ok("APPS/X.TXT"), "a Save name cannot contain a slash");
    CHECK(!sf_name_ok("A:X.TXT"), "a Save name cannot specify a drive");
    CHECK(sf_name_ok("DRAFT-1.TXT"), "a plain 8.3 Save name is accepted");
    return TEST_SUMMARY("test-sf-reply");
}
