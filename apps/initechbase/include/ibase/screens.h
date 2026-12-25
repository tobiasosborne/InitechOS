/*
 * ibase/screens.h -- what the screen builder (cmd/screens.c) hands to the
 * structure engine (cmd/struct.c) when a saved screen changes its database.
 */
#ifndef INITECH_IBASE_SCREENS_H
#define INITECH_IBASE_SCREENS_H

#include <stdint.h>
#include "ibase/interp.h"

typedef struct {
    char    name[11];
    char    type;               /* C N D L M */
    uint8_t width, dec;
} ibase_field_def;

/* Give the selected work area's table these n fields, as MODIFY STRUCTURE
 * does: the old files stay as .BAK and .TBK, values are carried by field
 * name. With `path`, write a new empty table there and open it instead
 * (`defaulted`: its .DBF was supplied). 0, or -1 with *ec. */
int ibase_struct_rewrite(xb_interp *ip, const ibase_field_def *f, int n,
                         const char *path, int defaulted, int *ec);

#endif
