/* IBASE logical input lines. Ref: include/ibase/pal.h conin_line contract.
 * Transport framing (CR, LF, CRLF) is authored, no local reference to a
 * historical dBASE shell-redirection promise. Used by the target PAL and
 * byte-stream oracle; the cooked CON transport must receive a full-size read.
 */
#ifndef IBASE_LINE_INPUT_H
#define IBASE_LINE_INPUT_H
#include <stdint.h>
#include "ibase/pal.h"
#define IBASE_INPUT_CHUNK 258u
typedef struct {
    uint8_t bytes[IBASE_INPUT_CHUNK];
    uint32_t pos, len;
    int skip_lf;
} ibase_line_state;
typedef int32_t (*ibase_input_read)(void *, void *, uint32_t);
static inline int32_t ibase_line_read_limit(ibase_line_state *st, ibase_input_read read,
                                          void *user, char *buf, uint32_t cap,
                                          int overlong)
{
    uint32_t used=0;
    int overflow=0;
    if(!buf || !cap) return -PAL_EACCES;
    buf[0]='\0';
    for(;;) {
        uint8_t ch;
        if(st->pos==st->len) {
            int32_t got=read(user,st->bytes,IBASE_INPUT_CHUNK);
            st->pos=st->len=0;
            if(got<0) return got;
            if(!got) {
                if(overflow) return overlong;
                buf[used]='\0';
                return used ? (int32_t)used : -1;
            }
            if((uint32_t)got>IBASE_INPUT_CHUNK) return -PAL_EACCES;
            st->len=(uint32_t)got;
        }
        ch=st->bytes[st->pos++];
        if(st->skip_lf) {
            st->skip_lf=0;
            if(ch=='\n') continue;
        }
        if(ch=='\r' || ch=='\n') {
            st->skip_lf=ch=='\r';
            buf[used]='\0';
            return overflow ? overlong : (int32_t)used;
        }
        if(used+1u<cap) buf[used++]=(char)ch;
        else overflow=1; /* Drain this line; never return a partial command. */
    }
}
static inline int32_t ibase_line_read(ibase_line_state *st, ibase_input_read read,
                                      void *user, char *buf, uint32_t cap)
{
    return ibase_line_read_limit(st, read, user, buf, cap, -PAL_EACCES);
}
#endif
