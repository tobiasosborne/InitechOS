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
#define IBASE_KEY_F2       1021  /* to F10, 1029: they type text at the dot prompt */
#define IBASE_KEY_F10      1029
#define IBASE_KEY_CTRLPGDN 1030
int ibase_get_read_key(ibase_pal_t *pal);
/* What F2 to F10 type, each ended by a NUL; the semicolon is Enter. */
extern const char ibase_function_keys[];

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
void ibase_get_cursor(xb_interp *ip, xb_get *g, int pos);
/* SET DELIMITERS ON: the marks beside the GET's cells; else nothing. */
void ibase_get_delims(xb_interp *ip, const xb_get *g);
void ibase_get_free(xb_interp *ip, xb_get *g);

/* @ with everything after it: SAY, GET, boxes and clearing (cmd/query.c). */
int ibase_at_command(xb_interp *ip, const char *args, int *ec);
/* A pending GET on field `name` of the selected work area at (row,col),
 * painted and appended to the list READ edits (as @ row,col GET name). */
int ibase_get_field(xb_interp *ip, int row, int col, const char *name, int *ec);

/* READ's key loop as a form: the pending GETs stay pending afterwards
 * (release them with ibase_gets_clear) and READKEY() is untouched. */
typedef struct {
    uint32_t cur;     /* in: GET to start on; out: the GET it left on */
    int pos, insert;  /* in/out: cursor offset, Ins state */
    int any_change;   /* in/out: some GET was changed */
    int code;         /* out: READ's exit code (2 3 4 5 6 7 12 14 15), or
                         0 when `key` ended it */
    int key;          /* out: IBASE_KEY_F1, IBASE_KEY_CTRLHOME or Ctrl-U (21) */
    int saved;        /* out: the current GET was written (all but Esc) */
    int defer;        /* in: field GETs are checked but not stored; the
                         caller stores them with ibase_gets_write */
    int enter_ends;   /* in: Enter at the first cell of the first GET with
                         nothing typed ends the form (code 15) */
    uint32_t lo, hi;  /* in: with hi set, a page of the form: the keys move
                         among GETs lo..hi-1 and leave at its ends as at
                         the list's (codes 2-7, 15) */
    int browse;       /* in: BROWSE's keys: Up and Down leave from any GET
                         (codes 4, 5), Home and End go to the GET before
                         or after, Ctrl-Left and Ctrl-Right end it (`key`) */
    int page;         /* in: a format's page: GETs lo..hi-1, and none when
                         they are equal (one key then leaves it) */
    const uint8_t *map; /* in: the pending GET behind each of cur, lo..hi-1
                         (BROWSE's columns), or 0: the GETs in their order */
} ibase_read_form;
int ibase_read_form_run(xb_interp *ip, ibase_read_form *rf, int *ec);
/* While quiet, a GET is declared without painting it: BROWSE paints it where
 * its column is, if it is on the screen. */
void ibase_gets_quiet(int quiet);
/* Release the pending GETs from n on, keeping the first n. */
void ibase_gets_trim(xb_interp *ip, uint32_t n);
/* A record form's cell for field `name` of a record not yet added
 * (APPEND, INSERT): the field's GET with its cells empty. ibase_gets_write
 * stores it into the record current then. */
int ibase_get_blank(xb_interp *ip, int row, int col, const char *name, int *ec);
/* Empty a GET's cells as a blank record shows them and repaint it. */
void ibase_get_empty(xb_interp *ip, xb_get *g);
/* Store every changed pending field GET (a record form's save). */
int ibase_gets_write(xb_interp *ip, int *ec);
/* A record form's memo cell at (row,col) for descriptor `field` of the
 * selected work area: the word memo in the field colour, a pending GET the
 * cursor stops on that takes no typing (real III+ forms-edit-types f1, forms-edit-memo
 * k1). */
int ibase_get_memo(xb_interp *ip, int row, int col, int field, int *ec);

#endif
