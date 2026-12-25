/*
 * ibase/designer.h -- what the full-screen designers share: the menu bar, the
 * boxes, the status line, the line editor and the field list of cmd/report.c.
 * CREATE LABEL and CREATE REPORT are there, CREATE VIEW in cmd/view_design.c,
 * CREATE QUERY in cmd/query_builder.c;
 * all of it is in the overlay GENERATE.
 */
#ifndef INITECH_IBASE_DESIGNER_H
#define INITECH_IBASE_DESIGNER_H

#include <stdint.h>
#include "ibase/interp.h"
#include "ibase/pal.h"

#define LG_W 60                                 /* a label line */
enum { DS_LABEL, DS_REPORT, DS_VIEW, DS_QUERY }; /* ibase_ds.kind */

typedef struct {
    xb_interp *ip;
    ibase_pal_t *pal;
    const char *path;                           /* the design's file */
    int dim[6], size, menu, sel[5], help, modify, v07, changed, kind;
    const char *typed;                          /* what a function key has still to type */
    int zoom;                                   /* ^PgDn's line 21 in use */
    char shown[40];                             /* the entry window ^PgDn left behind (q05) */
    char rem[LG_W], line[16][LG_W + 1], name[24];
} ibase_designer;
extern ibase_designer ibase_ds;

/* Texts all designers use; lg_text[] in cmd/report.c. */
enum { T_NAV, T_INT, T_EXPR, T_BAD, T_YN, T_CON, T_SAVE, T_ABANDON, T_ASK, T_RANGE };
extern const char lg_text[][80];

#define GL_FULL 0x200       /* gen_edit: a character typed in the last cell */

int  lg_len(const char *s);
void lg_put(int r, int c, int a, const char *s, int n);
void lg_fill(int r, int c, int a, int ch, int n);
void lg_cursor(int r, int c);
void lg_center(int r, int a, const char *s);
void lg_box(int r0, int c0, int r1, int c1);
void lg_bar(void);
void lg_status(int k, int n);
int  lg_key(void);
int  lg_ask(int clear);
void lg_insert(void);        /* the Ins key */
int  gen_edit(char *b, int max, int row, int col, int win, int *pp, int *op, int mark);
int  gen_step(int k, int *sel, int *top, int n, int page);
void gen_field_box(int r, int c, int area, const dbf_field_t *f);
int  gen_fields(char *nm, int area, uint8_t *off);
int  gen_move(int k, int m, int n);
int  gen_open(const char *s, const char *ext);
void gen_begin(int kind, int modify);
int  gen_leave(int ec);

/* cmd/view_design.c */
int  vd_run(int modify, const char *args, int *ec);
void vd_menu(void);

/* cmd/query_builder.c */
int  qd_run(int modify, const char *args, int *ec);

#endif
