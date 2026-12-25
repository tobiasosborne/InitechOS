#ifndef INITECH_IBASE_QUERY_FILE_H
#define INITECH_IBASE_QUERY_FILE_H

#include <stdint.h>
#include "ibase/pal.h"

#define IBASE_QUERY_LINES 7
#define IBASE_QUERY_NAME 65
#define IBASE_QUERY_EXPRESSION 254
#define IBASE_QUERY_FILTER 2048

typedef struct {
    char field[IBASE_QUERY_NAME];
    char expression[IBASE_QUERY_EXPRESSION + 1];
    uint16_t op;
    uint8_t opens, closes;
    uint8_t connect;                  /* 0 none, 1 AND, 2 OR, 3 AND NOT, 4 OR NOT */
} ibase_query_line;

typedef struct {
    ibase_query_line line[IBASE_QUERY_LINES];
    int count;
} ibase_query_file;

/* DOS names use .QRY by default. Returns a dBASE error number or zero. */
int ibase_query_name(const char *arg, char name[IBASE_QUERY_NAME]);
int ibase_query_read(ibase_pal_t *, const char *name, ibase_query_file *);
struct xb_interp;
int ibase_query_write(struct xb_interp *, const char *name, const ibase_query_file *);
int ibase_query_filter(struct xb_interp *, const ibase_query_file *,
                       char text[IBASE_QUERY_FILTER]);
int ibase_query_builder(struct xb_interp *, const char *args, int modify, int *ec);
int query_builder_register(struct xb_interp *);

#endif
