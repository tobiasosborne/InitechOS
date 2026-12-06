/*
 * ibase/forms.h -- the GET/READ field editor as a library (cmd/query.c).
 *
 * One engine edits every full-screen cell: @...GET/READ, the record
 * editors (EDIT, CHANGE, APPEND, INSERT) and the structure form all apply
 * keys through ibase_get_key, which is READ's own per-key body. Behaviour
 * is the genuine III+ 1.1 captures named at each step in cmd/query.c.
 * The functions are resident: overlay code may call them.
 */
#ifndef INITECH_IBASE_FORMS_H
#define INITECH_IBASE_FORMS_H

#include <stdint.h>
#include "ibase/eval.h"
#include "ibase/interp.h"
#include "ibase/pal.h"

/* Keys as ibase_get_read_key returns them. Other results: a printable byte
 * (32..126), a Ctrl-letter byte (1..26 without 8, 9, 13), 0 for an
 * extended key with no name here, -1 when the input is exhausted. */
#define IBASE_KEY_ENTER    1001
#define IBASE_KEY_ESC      1002
#define IBASE_KEY_UP       1003
#define IBASE_KEY_DOWN     1004
#define IBASE_KEY_LEFT     1005
#define IBASE_KEY_RIGHT    1006
#define IBASE_KEY_HOME     1007
#define IBASE_KEY_END      1008
#define IBASE_KEY_PGUP     1009
#define IBASE_KEY_PGDN     1010
#define IBASE_KEY_INS      1011
#define IBASE_KEY_DEL      1012
#define IBASE_KEY_BS       1013
#define IBASE_KEY_CTRLEND  1014
#define IBASE_KEY_TAB      1015
#define IBASE_KEY_SHTAB    1016
#define IBASE_KEY_F1       1017
#define IBASE_KEY_CTRLHOME 1018
#define IBASE_KEY_CTRLLEFT 1019
#define IBASE_KEY_CTRLRIGHT 1020
int ibase_get_read_key(ibase_pal_t *pal);

/* Per-READ editing state the caller keeps across keys and fields. */
typedef struct {
    int pos;      /* cursor offset in the current GET's buffer */
    int insert;   /* Ins toggled on */
} ibase_get_edit;

#define IBASE_GET_DONE  0   /* the key edited or moved within the GET */
#define IBASE_GET_OTHER 1   /* not an editing key: the caller handles it */
#define IBASE_GET_FULL  2   /* the key filled the GET under CONFIRM OFF:
                               painted, not yet written; advance */
/* Apply ONE key to ONE GET as READ does: C/N/D/L and PICTURE entry,
 * Ins/^V, Del/^G, BS, ^Y, Left/^S and Right/^D within the field, Home/^A
 * and End/^F word moves inside the field, the bell on a refused key, the
 * repaint of changed cells and the edit cursor. Home at the first cell and
 * End at the end of the content return IBASE_GET_OTHER (READ moves to the
 * previous or next GET there). g->changed is set when the buffer changed.
 * Returns IBASE_GET_* or a negative interp error. */
int ibase_get_key(xb_interp *ip, xb_get *g, ibase_get_edit *st, int key);

/* An unbound GET (no field, no memory variable) of XB_C or XB_N at
 * (row,col): `text` is the buffer exactly as displayed (shorter is padded
 * with blanks), painted in the enhanced colour. A numeric GET edits as the
 * picture of its width and decimals (first entry key clears to the end,
 * real III+ forms-f22i). Release with ibase_get_free. */
int ibase_get_init(xb_interp *ip, xb_get *g, int row, int col, int type,
                   int width, int dec, const char *text);
/* The GET's buffer as a value; 0 when it does not parse (a bad date). */
int ibase_get_value(xb_interp *ip, const xb_get *g, xb_val *out);
void ibase_get_paint(xb_interp *ip, const xb_get *g);
void ibase_get_cursor(xb_interp *ip, const xb_get *g, int pos);
void ibase_get_free(xb_interp *ip, xb_get *g);

#endif
