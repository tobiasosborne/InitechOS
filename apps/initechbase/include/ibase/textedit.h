/* The program editor (cmd/editor.c) on a text in memory: the memo field's
 * editor, as in genuine III+ (screen-mint forms-edit-memo k2, k3). */
#ifndef IBASE_TEXTEDIT_H
#define IBASE_TEXTEDIT_H
#include <stdint.h>
#include "ibase/interp.h"

/* Edits buf[0..*len) under "Edit: <title>", holding at most cap bytes.
 * Returns INTERP_OK, with *ec 1 when the text was saved changed (^W,
 * Ctrl-End, Ctrl-PgUp; buf and *len then hold it) and 0 when it was
 * abandoned or unchanged; or a negative INTERP_ERR_*. Writes no file but
 * through ^KW, and leaves the screen for the caller to repaint. */
int ibase_text_edit(xb_interp *ip, const char *title, char *buf,
                    uint32_t *len, uint32_t cap, int *ec);

#endif
