/*
 * ibase/format.h -- format files (cmd/format.c): the .FMT that SET FORMAT TO
 * opens in a work area and READ, EDIT, CHANGE, APPEND and INSERT show in
 * place of their own form (genuine III+ 1.1, screen-mint/forms-r01 to r16).
 */
#ifndef INITECH_IBASE_FORMAT_H
#define INITECH_IBASE_FORMAT_H

#include <stdint.h>
#include "ibase/interp.h"
#include "ibase/eval.h"

#define IBASE_FORMAT_PAGES 64

typedef struct {
    char    *text;                         /* the file, or 0: no format */
    uint32_t len;
    int      page;                         /* the page shown */
    int      shown;                        /* pages whose GETs are pending */
    int      pages;                        /* in the file: READs plus one */
    uint32_t off[IBASE_FORMAT_PAGES + 1];  /* where each page's lines begin */
    uint32_t get[IBASE_FORMAT_PAGES + 1];  /* its first pending GET */
} ibase_format;

/* Read the selected work area's format file into *f. 1 when there is one,
 * 0 when not, or a negative interp error with *ec set. */
int ibase_format_begin(xb_interp *ip, ibase_format *f, int *ec);
void ibase_format_end(xb_interp *ip, ibase_format *f);
/* The next record: no page has pending GETs any more. */
void ibase_format_restart(ibase_format *f);
/* Clear the page (all but the bar's row under `bar`) and run the @ lines of
 * page `page`. Its GETs become pending the first time; shown again they keep
 * what was typed in them. `blank`: the cells of a record not yet added. */
int ibase_format_page(xb_interp *ip, ibase_format *f, int page, int blank, int bar, int *ec);

/* Edit the memo of descriptor `field` in work area `area` with the program
 * editor (forms-edit-memo): from its stored text, or from nothing for a record
 * not yet added. *saved is 1 when it was left with a save key and changed;
 * *buf is then the text, released by the caller (0 when not saved). */
int ibase_memo_text(xb_interp *ip, int area, int field, int blank,
                    char **buf, uint32_t *len, int *ec);

#endif
