#include "ibase/lifetime.h"
#include "ibase/screen.h"
#include "ibase/rt.h"
/* Fig 5-17: mode columns 0..15, drive 17..21, database 23..44,
 * record 46..64, scoreboard cells 66..71 and 73..79; separators 16/22/45/65/72.
 * The scan locates these cell boundaries, not native framebuffer RGB. */
static void put(char *row,uint32_t col,uint32_t end,const char *text)
{
    while(*text && col<end) row[col++]=*text++;
}
static uint32_t number(char *out,uint32_t n)
{
    char reverse[10];uint32_t i=0,j;
    do { reverse[i++]=(char)('0'+n%10);n/=10; } while(n);
    for(j=0;j<i;j++) out[j]=reverse[i-1-j];
    return i;
}
void ibase_screen_init(ibase_screen *s,ibase_screen_draw draw,void *user)
{
    IBASE_RETAIN(s); IBASE_RETAIN(draw); IBASE_RETAIN(user);
    rt_memset(s,0,sizeof(*s)); rt_memset(s->text,' ',sizeof(s->text));
    s->draw=draw;s->user=user;
    s->scoreboard=1;s->attr=7;s->standard=7;s->status_attr=0x70;
}
static void clear_page(ibase_screen *s)
{
    rt_memset(s->text,' ',sizeof s->text);
    if(s->draw) for(uint8_t r=0;r<25;r++) s->draw(s->user,r,0,s->standard,s->text[r],80);
    s->row=s->col=0;
}

/* at-status, at-status-real and F28: the bar occupies row 22; dot guidance
 * is on row 24. A program changes only the mode suffix, leaving positioned
 * output over the rest of the bar until the corresponding status data changes. */
void ibase_screen_status(ibase_screen *s,int mode,char drive,const char *db,uint32_t rec,uint32_t count)
{
    char row[80],value[24];
    int repaint=mode&IBASE_STATUS_REPAINT,del=mode&IBASE_STATUS_DEL;
    mode&=~(IBASE_STATUS_REPAINT|IBASE_STATUS_DEL);
    if((mode==IBASE_STATUS_OFF)!=(s->active==IBASE_STATUS_OFF)) { clear_page(s);repaint=1; }
    s->active=(uint8_t)mode;
    if(!mode || !s->draw)return;

    rt_memset(row,' ',sizeof row);
    /* Real III+ forms-susp suspended: a suspended program's nested dot
     * prompt reads Suspended. */
    {
        static const char *const label[]={"","Command Line","Command","Suspended",
            "EDIT","CHANGE","APPEND","INSERT","BROWSE","CREATE","HELP","READ","ASSIST"};
        put(row,0,16,mode>0&&mode<(int)(sizeof label/sizeof label[0])?label[mode]:"Command");
    }
    row[16]=row[21]=row[45]=row[65]=row[72]=(char)0xba;
    row[17]='<';row[18]=drive;row[19]=':';row[20]='>';
    put(row,22,45,db);
    if(*db) {
        uint32_t n;
        put(row,46,65,"Rec: ");
        /* Past the last record the cell reads EOF (real III+ forms-edit-ends b3,
         * append-a d1: Rec: EOF/3). */
        if(rec>count) { rt_memcpy(value,"EOF",3);n=3; } else n=number(value,rec);
        value[n++]='/';n+=number(value+n,count);value[n]=0;
        /* An empty table reads None, at the dot prompt and in the editors
         * (real III+ forms-append-b p6-p8). */
        if(!count) rt_memcpy(value,"None",5);
        put(row,51,65,value);
    }
    if(s->insert) put(row,66,69,"Ins");
    if(del) put(row,69,72,"Del");
    if(repaint) s->draw(s->user,22,0,s->status_attr,row,80);
    else for(uint8_t i=0;i<80;) {
        if(s->status[i]==row[i]) { i++;continue; }
        uint8_t start=i++;
        while(i<80 && s->status[i]!=row[i])i++;
        s->draw(s->user,22,start,s->status_attr,row+start,i-start);
    }
    rt_memcpy(s->status,row,sizeof row);
}
/* SET COLOR changes the active bar and the reserved rows around it. The
 * existing output scrolls in its original colours (forms-set-bar). */
void ibase_screen_palette(ibase_screen *s,uint8_t standard,uint8_t status)
{
    if(s->active && s->draw) {
        if(s->status_attr!=status)s->draw(s->user,22,0,status,s->status,80);
        if(s->standard!=standard)for(uint8_t r=23;r<=24;r++) {
            rt_memset(s->text[r],' ',80);
            s->draw(s->user,r,0,standard,s->text[r],80);
        }
    }
    s->standard=standard;s->status_attr=status;
}
/* Insert mode shows "Ins" on the bar at column 66, or with STATUS OFF and
 * SCOREBOARD ON on row 0 at column 40 (real III+ cmd-m23, cmd-m24). */
void ibase_screen_insert(ibase_screen *s,int on)
{
    const char *cell=on?"Ins":"   ";
    s->insert=(uint8_t)(on!=0);
    if(s->active) {
        rt_memcpy(s->status+66,cell,3);
        if(s->draw) s->draw(s->user,22,66,s->status_attr,cell,3);
    } else if(s->scoreboard) {
        rt_memcpy(s->text[0]+40,cell,3);
        if(s->draw) s->draw(s->user,0,40,s->standard,cell,3);
    }
}
static void scroll(ibase_screen *s,uint8_t bottom)
{
    /* Row 0 is the scoreboard's only while the bar is off: with STATUS ON
     * the page scrolls whole (forms-r11 i4). Under ASSIST its bar of menus
     * stands there while a command's output scrolls (forms-a03-list). */
    uint32_t r,top=s->active==IBASE_STATUS_ASSIST||(s->scoreboard&&!s->active)?1u:0u;
    for(r=top;r<bottom;r++) rt_memcpy(s->text[r],s->text[r+1],80);
    rt_memset(s->text[bottom],' ',80);
    if(s->scroll) s->scroll(s->user,(uint8_t)top,bottom);
    else if(s->draw) for(r=top;r<=bottom;r++) s->draw(s->user,(uint8_t)r,0,s->standard,s->text[r],80);
}
static void next_row(ibase_screen *s)
{
    uint8_t bottom=s->active?21:24;
    s->col=0;
    if(++s->row<=bottom) return;
    s->row=bottom;
    scroll(s,bottom);
}
/* III+ forms-scoreboard-return: SET clears immediately, even in a program
 * or when the value is unchanged. Output after SET survives the return. */
void ibase_screen_scoreboard(ibase_screen *s,int on)
{
    s->scoreboard=(uint8_t)on;
    clear_page(s);
    if(s->active && s->draw) s->draw(s->user,22,0,s->status_attr,s->status,80);
}
/* Real III+ at-dot d1..d8, at-dot-c e1/e4/e5/e7 and at-to-b TEd.
 * Enter has only returned the cursor to column zero; only this prompt scrolls.
 * CLEAR's scoreboard cleanup is deferred until here, once per CLEAR. */
void ibase_screen_prompt(ibase_screen *s,int scoreboard,int cleared)
{
    uint8_t bottom=s->active?21:24;
    s->scoreboard=(uint8_t)scoreboard;
    if(cleared && scoreboard) {
        rt_memset(s->text[0]+39,' ',41);
        if(s->draw) s->draw(s->user,0,39,s->standard,s->text[0]+39,41);
    }
    if(s->insert && !s->active) ibase_screen_insert(s,1);
    if(s->active && s->draw) {
        char guidance[56];
        rt_memset(guidance,' ',sizeof guidance);
        put(guidance,0,sizeof guidance,"Enter a dBASE III PLUS command.");
        s->draw(s->user,24,24,s->standard,guidance,sizeof guidance);
    }
    if(s->row>=bottom) { s->row=bottom;next_row(s); }
    else {
        rt_memset(s->text[bottom],' ',79);
        if(s->draw) s->draw(s->user,bottom,0,s->standard,s->text[bottom],79);
    }
    s->row=bottom;s->col=0;
}
void ibase_screen_write(ibase_screen *s,const char *text,uint32_t len)
{
    uint32_t i=0;
    while(i<len) {
        char c=text[i];
        if(c=='\n') { next_row(s);i++; }
        else if(c=='\r') { s->col=0;i++; }
        else if(c=='\b') {
            if(s->col) s->col--; else if(s->row) { s->row--;s->col=79; }
            i++;
        } else {
            uint32_t start=i,col=s->col;
            if(s->row>24) next_row(s);
            /* next_row also resets col: bound the native draw AFTER it. */
            col=s->col;
            while(i<len && s->col<80 && text[i]!='\n' && text[i]!='\r' && text[i]!='\b')
                s->text[s->row][s->col++]=text[i++];
            s->draw(s->user,s->row,(uint8_t)col,s->attr,text+start,i-start);
            if(s->col==80) next_row(s);
        }
    }
}

/* SAY paints through the PAL without terminal wrap.
 * Ref: ../dbase3-decomp/specs/full-screen/say-get-read.md sections 1, 2.2:
 * @SAY addresses all 25 rows and leaves the cursor after its value. The
 * row-23 golden and test_ibase_say require cells beyond the 22-row viewport.
 * With STATUS ON, F28 positions the visible cursor within the command
 * viewport after painting its cells on the status row. */
static void say_next_row(ibase_screen *s)
{
    s->col=0;
    /* Real III+ at-say-edge/edge: bottom overflow advances the BIOS
     * cursor to (25,3), but neither paints hidden bytes nor scrolls. */
    if(s->row<25) s->row++;
}
void ibase_screen_at(ibase_screen *s,uint8_t row,uint8_t col,const char *text,uint32_t n)
{
    uint32_t i;
    s->row=row;s->col=col;
    /* Real III+ at-say-edge-controls/controls: CR/LF are literal cells,
     * just like printable bytes. Positioned output never scrolls the page. */
    for(i=0;i<n;i++) {
        {
            uint32_t start=i,col=s->col;
            while(i<n && s->col<80) {
                if(s->row<25) s->text[s->row][s->col]=text[i];
                s->col++;i++;
            }
            if(s->draw && s->row<25) s->draw(s->user,s->row,(uint8_t)col,s->attr,text+start,i-start);
            i--;
            if(s->col==80)say_next_row(s);
        }
    }
    if(s->active && s->row>21)s->row=21;
}

/* Real III+ forms-susp error and base-caps/kfe45-status-on: with STATUS ON
 * the recovery prompt is painted on row 23 (col 19, attribute 0F) with the
 * cursor parked at (23,cursor); after the key row 23 is blank and the
 * cursor is back in the viewport. n == 0 clears and restores. */
void ibase_screen_message(ibase_screen *s,uint8_t col,uint8_t attr,const char *text,uint32_t n,uint8_t cursor)
{
    if(n) {
        if(col>=80 || n>80u-col) return;
        if(!s->message_on) { s->message_row=s->row;s->message_col=s->col; }
        s->message_on=1;
        rt_memcpy(s->text[23]+col,text,n);
        if(s->draw) s->draw(s->user,23,col,attr,text,n);
        s->row=23;s->col=cursor<80?cursor:79;
        return;
    }
    rt_memset(s->text[23],' ',80);
    if(s->draw) s->draw(s->user,23,0,s->standard,s->text[23],80);
    if(s->message_on) { s->row=s->message_row;s->col=s->message_col; }
    s->message_on=0;
}
