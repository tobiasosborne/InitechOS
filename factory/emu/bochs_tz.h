/* TZ for the Bochs child. A numeric time0 is localtime()d by Bochs 2.7
 * cmos.cc, so the zone must be UTC to match qemu -rtc base=<ISO> (UTC). The
 * CMOS plugin also converts a guest-written time with mktime() on a struct
 * tm whose tm_isdst is uninitialised; under plain "UTC" glibc honours a
 * stray tm_isdst=1 and returns the instant an hour earlier, so TIME 23:58
 * read back 22:58 (initech-3f1wk). Naming a daylight zone that is also UTC
 * makes mktime() return the same instant whatever tm_isdst holds. */
#ifndef INITECH_BOCHS_TZ_H
#define INITECH_BOCHS_TZ_H
#define BOCHS_CHILD_TZ "UTC0UTD0,M3.5.0,M10.5.0"
#endif
