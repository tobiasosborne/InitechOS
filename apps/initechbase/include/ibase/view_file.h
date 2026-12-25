#ifndef INITECH_IBASE_VIEW_FILE_H
#define INITECH_IBASE_VIEW_FILE_H

#include "ibase/interp.h"

#define IBASE_VIEW_BYTES 12288
#define IBASE_VIEW_PATH 132

typedef struct {
    const char *use, *format, *relation, *filter;
    uint8_t child;                     /* work area 1..10, or zero */
} ibase_view_area;

typedef struct {
    ibase_view_area area[WA_NAREAS];
    const char *fields;
    uint16_t field_count, selected;
} ibase_view;

typedef struct {
    ibase_view view;
    uint32_t recno[WA_NAREAS];
    int order[WA_NAREAS], fields;
    char data[IBASE_VIEW_BYTES];
} ibase_view_state;

int ibase_view_name(const char *arg, char name[IBASE_VIEW_PATH]);
int ibase_view_read(ibase_pal_t *, const char *path, ibase_view *,
                    char buffer[IBASE_VIEW_BYTES]);
int ibase_view_apply(xb_interp *, const ibase_view *);
int ibase_view_keep(xb_interp *, ibase_view_state *);
int ibase_view_restore(xb_interp *, const ibase_view_state *);
int ibase_view_save(xb_interp *, const char *path, ibase_view *,
                    char buffer[IBASE_VIEW_BYTES]);
int ibase_view_cmd(xb_interp *, const char *verb, const char *args, int *ec);

#endif
