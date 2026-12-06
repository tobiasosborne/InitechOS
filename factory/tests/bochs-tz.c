/* initech-3f1wk: under the Bochs child's TZ, mktime() must give the UTC
 * instant (timegm, which ignores zones and tm_isdst) for any tm_isdst. */
#define _DEFAULT_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "../emu/bochs_tz.h"
int main(void)
{
    static const int when[][5] = {   /* year, month, day, hour, minute */
        {1987, 7, 6, 23, 58}, {1987, 7, 6, 12, 34}, {1992, 1, 1, 0, 0},
        {1992, 3, 29, 1, 30}, {1992, 10, 25, 2, 30}, {1993, 6, 30, 23, 59}};
    int bad = 0;
    if (setenv("TZ", BOCHS_CHILD_TZ, 1) != 0) return 1;
    tzset();
    for (unsigned i = 0; i < sizeof when / sizeof when[0]; i++)
        for (int isdst = -1; isdst <= 1; isdst++) {
            struct tm a = {0}, b;
            a.tm_year = when[i][0] - 1900; a.tm_mon = when[i][1] - 1;
            a.tm_mday = when[i][2]; a.tm_hour = when[i][3]; a.tm_min = when[i][4];
            b = a;
            a.tm_isdst = isdst;
            time_t got = mktime(&a), want = timegm(&b);
            if (got != want) {
                fprintf(stderr, "FAIL Bochs TZ %s: %04d-%02d-%02d %02d:%02d isdst=%d is %+ld s from UTC\n",
                        BOCHS_CHILD_TZ, when[i][0], when[i][1], when[i][2], when[i][3],
                        when[i][4], isdst, (long)(got - want));
                bad = 1;
            }
        }
    if (!bad) puts("ok Bochs TZ: guest-set CMOS time converts to UTC for any tm_isdst");
    return bad;
}
