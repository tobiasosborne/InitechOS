/*
 * ibase/edit.h -- the record editors (cmd/edit.c), for other commands that
 * open them: CREATE answers Y to "Input data records now?" with APPEND under
 * its own name on the bar (real III+ struct-s14 append.screen).
 */
#ifndef INITECH_IBASE_EDIT_H
#define INITECH_IBASE_EDIT_H

#include "ibase/interp.h"

/* APPEND's full-screen form on the selected work area, the bar naming
 * `status_mode` (IBASE_STATUS_APPEND or IBASE_STATUS_CREATE, ibase/screen.h).
 * Returns INTERP_OK or a negative interp error with *ec set. Resident. */
int ibase_edit_append(xb_interp *ip, int status_mode, int *ec);

#endif
