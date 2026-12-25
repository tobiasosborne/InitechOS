/* IBASE text screen, Using III+ U5-16/PDF 128, Fig 5-17 U5-259/PDF 371.
 * Normal/reverse attributes are PAL values; terminal transport belongs to PAL.
 */
#ifndef IBASE_SCREEN_H
#define IBASE_SCREEN_H
#include <stdint.h>
typedef void (*ibase_screen_draw)(void *,uint8_t,uint8_t,uint8_t,const char *,uint32_t);
/* The full-screen editors name themselves on the bar (real III+ forms-edit-nav,
 * forms-edit-types f2, forms-append-a, forms-insert-a; struct-s14 CREATE). */
enum { IBASE_STATUS_OFF, IBASE_STATUS_DOT, IBASE_STATUS_PROGRAM, IBASE_STATUS_SUSPENDED,
       IBASE_STATUS_EDIT, IBASE_STATUS_CHANGE, IBASE_STATUS_APPEND, IBASE_STATUS_INSERT,
       IBASE_STATUS_BROWSE, IBASE_STATUS_CREATE, IBASE_STATUS_HELP, IBASE_STATUS_READ, IBASE_STATUS_ASSIST,
       /* Or'ed in: the record shown is marked deleted (forms-edit-move m5). */
       IBASE_STATUS_DEL = 0x40,
       IBASE_STATUS_REPAINT = 0x80 };
typedef struct {
    /* at-dot/at-dot-c: STATUS OFF uses all 25 rows; SCOREBOARD ON
     * preserves row 0. Positioned output always addresses the whole page. */
    char text[25][80];
    char status[80];
    uint8_t row,col,active,scoreboard,attr,insert;
    uint8_t standard,status_attr;
    /* The viewport cursor while a message holds row 23 (message_on). */
    uint8_t message_on,message_row,message_col;
    ibase_screen_draw draw;
    void (*scroll)(void *,uint8_t,uint8_t);
    void *user;
} ibase_screen;
void ibase_screen_init(ibase_screen *,ibase_screen_draw,void *);
void ibase_screen_status(ibase_screen *,int,char,const char *,uint32_t,uint32_t);
void ibase_screen_palette(ibase_screen *,uint8_t,uint8_t);
void ibase_screen_at(ibase_screen *,uint8_t,uint8_t,const char *,uint32_t);
void ibase_screen_write(ibase_screen *,const char *,uint32_t);
void ibase_screen_prompt(ibase_screen *,int,int);
void ibase_screen_scoreboard(ibase_screen *,int);
void ibase_screen_insert(ibase_screen *,int);
void ibase_screen_message(ibase_screen *,uint8_t,uint8_t,const char *,uint32_t,uint8_t);
#endif
