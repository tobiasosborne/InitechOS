/* no_view_design.c -- for the suites that link the label and report designers
 * without the command loop, which the view designer needs: it answers there as
 * a verb that does not exist. */
#include "ibase/designer.h"

int vd_run(int modify, const char *args, int *ec)
{
    (void)modify; (void)args;
    *ec = 16;
    return -1;
}
void vd_menu(void) {}
