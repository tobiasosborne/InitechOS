/* How much InitechCalc asks of the Toolbox to paint, and that painting less
 * draws the same thing (initech-kzras). Every FILLRECT and TEXTDRAW is an
 * INT 81h gate call: on the booted product each one is clipped against the
 * window's visible region and traced to serial, and since ee66540c the pie
 * and the ledger cost about 10,000 of them per smoke session, which took
 * the Bochs desktop journey from 51 s to 159 s against its 90 s limit.
 *
 * The bounds below are a budget, not a measurement of the code. The Bochs
 * journey must finish well inside its 90 s session limit on this machine at
 * its usual load: 10,021 traced gate calls took 159 s, the 1,673 before the
 * pie took 51 s (investigate-bochs-calc). The journey has six updates, and
 * each repaints both windows (FLAIR's flair_route_updates puts a WindowPtr
 * in the updateEvt, not the window's token, until initech-3zcsf's gate half
 * lands; Calc repaints only the named window once it does), and three
 * keystrokes. One update at most UPDATE_BUDGET calls
 * and one keystroke at most KEY_BUDGET keep the session near 4,400 calls.
 * Seen red on the code before this budget: 1,472 per update, 380 per key.
 * The budget was 600 until the slices took the still's two blues, face and
 * side (initech-h60sc): a face and the side below it, parted by the black
 * edge, are now two colours and cannot share a rectangle, so an update went
 * from 523 calls to 635. The Bochs Calc session took 25 s of its 90 s at
 * 523; about 13 ms a call (the figures above) adds some 9 s.
 *
 * The property: after any keystroke, what the windows show (the replayed
 * calls, tests/replay.h) equals what a fresh full repaint shows. A partial
 * repaint that forgets a pixel (an overflowing label, the cell pointer's
 * old place) fails here. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tbx_host.h"
#include "host_windows.h"
static int32_t frame_origin(int32_t w)
{
    if(w<1||w>tbx_host.nwindows) return TBX_ERR_BADARG;
    const int l=tbx_host.windows[w-1].l+6,t=tbx_host.windows[w-1].t+22;
    return (int32_t)(((uint32_t)(uint16_t)t<<16)|(uint16_t)l);
}
static int32_t frame_size(int32_t w)
{
    if(w<1||w>tbx_host.nwindows) return TBX_ERR_BADARG;
    const int cw=tbx_host.windows[w-1].r-tbx_host.windows[w-1].l-host_inset_w(w);
    const int ch=tbx_host.windows[w-1].b-tbx_host.windows[w-1].t-host_inset_h(w);
    return (int32_t)(((uint32_t)(uint16_t)ch<<16)|(uint16_t)cw);
}
#define tbx_content_origin frame_origin
#define tbx_content_size frame_size
#include "../calc.c"
#undef tbx_content_origin
#undef tbx_content_size
#include "replay.h"

#define UPDATE_BUDGET 700u
#define KEY_BUDGET 80u
static int checks, failures;
static void check(int ok,const char *what,unsigned v)
{
    checks++;
    if(!ok) { failures++; printf("FAIL %s (%u)\n",what,v); }
}
static replay_screen_t shown[2], fresh[2];
static unsigned deliver(tbx_event_t e)
{
    unsigned from=tbx_host.nops;
    if(!tbx_host_push_event(&e)) { puts("event queue full"); exit(2); }
    (void)tbx_host_dispatch(tbx_app_event);
    if(tbx_host.dropped_ops) { puts("DROPPED ops"); exit(2); }
    unsigned n=0;
    for(int w=1;w<=2;w++) n=replay(&shown[w-1],w,from);
    tbx_host.nops=from;
    return n;
}
/* The windows as a full repaint shows them now. */
static int same_as_full_repaint(void)
{
    unsigned from=tbx_host.nops; tbx_event_t e={updateEvt,0,0,0,0,0};
    memset(fresh,0,sizeof fresh);
    if(!tbx_host_push_event(&e)) exit(2);
    (void)tbx_host_dispatch(tbx_app_event);
    for(int w=1;w<=2;w++) (void)replay(&fresh[w-1],w,from);
    tbx_host.nops=from;
    return !memcmp(fresh,shown,sizeof fresh);
}
static unsigned key(unsigned ch,unsigned vk) { return deliver((tbx_event_t){keyDown,(int32_t)(ch|vk<<8),0,0,0,0}); }
static void type(const char *s,const char *what)
{
    for(;*s;s++) {
        unsigned n=key((unsigned char)*s,0);
        check(n<=KEY_BUDGET,what,n);
        check(same_as_full_repaint(),what,0);
    }
}
static void press(unsigned ch,unsigned vk,const char *what)
{
    unsigned n=key(ch,vk);
    check(n<=KEY_BUDGET,what,n);
    check(same_as_full_repaint(),what,0);
}

/* Grade the text runs after the Toolbox clips them to the real viewport.
 * The amount and note come from the accepted transcription and question 9
 * in goldens/frame/README.md. Use the font strike to check the whole run.
 * A run wider than the view (the bold total, 71 pixels, in the 69 of the
 * narrowest ledger: FLAIR_CHROME_WINDOW_MIN_W less the insets) is graded
 * by its end, where a number's units are: it must end in the view and
 * fill it. */
static int visible_run(const tbx_host_op_t *op)
{
    int width=0, bold=(((unsigned)op->a[3]>>TBX_TEXT_FACE_SHIFT)&1u)!=0, x=op->a[1];
    for(const char *p=op->text;*p;p++) width+=(int)geneva9_advance_w(*p)+bold;
    int across=width>tbx_host.cw?x+width<=tbx_host.cw&&x+width>=tbx_host.cw-1:x>=0&&x+width<=tbx_host.cw;
    return across&&op->a[2]>=0&&op->a[2]+GENEVA9_CELL_H<=tbx_host.ch;
}
static void ledger_resize(int w,int h)
{
    tbx_host.windows[0].r=tbx_host.windows[0].l+w;
    tbx_host.windows[0].b=tbx_host.windows[0].t+h;
    tbx_host.cw=w-host_inset_w(1);
    tbx_host.ch=h-host_inset_h(1);
}
static void check_ledger_foot(int wrap)
{
    static const char expected[]="Blank entries were not recovered from the surviving material.";
    int total_y=-1, note_parts=0, note_follows=1;
    size_t read=0;
    for(unsigned i=0;i<tbx_host.nops;i++) {
        const tbx_host_op_t *op=&tbx_host.ops[i];
        if(strcmp(op->name,"tbx_draw_text")||op->a[0]!=1||!visible_run(op)) continue;
        if(!strcmp(op->text,"$112,276.87")) total_y=op->a[2];
        size_t n=strlen(op->text);
        if(op->a[1]==4&&n&&read+n<sizeof expected&&!strncmp(op->text,expected+read,n)) {
            note_follows &= total_y>=0&&op->a[2]>=total_y+GENEVA9_CELL_H;
            read+=n;
            note_parts++;
        }
    }
    check(total_y>=0,"the total is fully visible at the foot",0);
    check(read==sizeof expected-1&&note_follows&&(!wrap||note_parts>1),
          "the recovery note is fully readable below the total",note_parts);
    tbx_host.nops=0;
}
static void scroll_to_foot(int wrap)
{
    /* Drag the vertical thumb to its lower limit, then deliver the update
     * FLAIR sends. Use the extent the tenant actually gave the scrollbar. */
    int extent=tbx_host.windows[0].scroll_len;
    int value=tbx_set_scroll(1,extent,extent);
    check(value>0,"the shrunken ledger can scroll to its foot",value);
    tbx_host.nops=0;
    tbx_app_event(&(tbx_event_t){updateEvt,1,0,0,0,0});
    check_ledger_foot(wrap);
}
int main(void)
{
    static char buf[65536]; FILE *f=fopen("data/LEDGER.TXT","rb"); size_t n;
    if(!f) { perror("data/LEDGER.TXT"); return 2; }
    n=fread(buf,1,sizeof buf,f); fclose(f);
    tbx_host_reset();
    if(!tbx_host_put_file("APPS\\LEDGER.TXT",buf,n)||tbx_app_main()!=0) { puts("LAUNCH failed"); return 1; }
    tbx_host.nops=0;
    unsigned u=deliver((tbx_event_t){updateEvt,0,0,0,0,0});
    printf("update: %u calls\n",u);
    check(u<=UPDATE_BUDGET,"one update within its budget",u);
    check(same_as_full_repaint(),"an update is a full repaint",0);
    /* An updateEvt names the damaged window by its NEWWINDOW token (sdk tbx.h,
     * cd590563; IM I-59): only that window is repainted, and what it shows
     * is a full repaint's. A message that is no token of Calc's (the shell's
     * resident WindowPtr until initech-3zcsf's gate half lands) repaints
     * both. */
    {   static const struct { int32_t msg; int led, cht; const char *what; } named[]={
            {2,0,1,"an update naming the chart repaints only the chart"},
            {1,1,0,"an update naming the ledger repaints only the ledger"},
            {0x0011F000,1,1,"an update naming no window of Calc's repaints both"}};
        for(unsigned k=0;k<sizeof named/sizeof named[0];k++) {
            unsigned from=tbx_host.nops, per[3]={0,0,0};
            tbx_event_t e={updateEvt,named[k].msg,0,0,0,0};
            if(!tbx_host_push_event(&e)) exit(2);
            (void)tbx_host_dispatch(tbx_app_event);
            if(tbx_host.dropped_ops) { puts("DROPPED ops"); exit(2); }
            for(unsigned i=from;i<tbx_host.nops;i++) {
                const tbx_host_op_t *o=&tbx_host.ops[i];
                if((o->a[0]==1||o->a[0]==2)&&(!strcmp(o->name,"tbx_fill_rect")||!strcmp(o->name,"tbx_draw_text"))) per[o->a[0]]++;
            }
            for(int w=1;w<=2;w++) (void)replay(&shown[w-1],w,from);
            tbx_host.nops=from;
            check((per[1]>0)==named[k].led&&(per[2]>0)==named[k].cht,named[k].what,per[1]*1000+per[2]);
            check(same_as_full_repaint(),named[k].what,0);
        }
    }
    /* The smoke's keys: 7, 3, Return into the first cell. */
    type("73","typing into the first cell");
    press('\n',0x1C,"Return");
    press(0,0x4D,"Right"); press(0,0x50,"Down"); press(0,0x4B,"Left"); press(0,0x48,"Up");
    /* A label that runs over its empty neighbours, then is cleared. */
    type("'A label that runs over the empty cells to its right","a long label");
    press('\r',0,"Return on the long label");
    press(8,0x0E,"Backspace with nothing typed");
    press(0,0x53,"Del clears the long label");
    /* The last, narrow column: a number runs past the grid's edge. */
    for(int i=0;i<9;i++) press('\t',0x0F,"Tab");
    type("123456789","a number in the narrow column");
    press(27,0x01,"Escape abandons it");
    type("987654321","again");
    press(0,0x50,"Down commits and moves");
    press(0,0x48,"Up");
    press(0,0x53,"Del");
    /* Down into the recovered rows, to the total and its rule, and back. */
    for(int i=0;i<25;i++) press(0,0x50,"Down");
    for(int i=0;i<25;i++) press(0,0x48,"Up");

    tbx_host_reset();
    if(!tbx_host_put_file("APPS\\LEDGER.TXT",buf,n)||tbx_app_main()!=0) return 2;
    ledger_resize(506,220);
    (void)deliver((tbx_event_t){updateEvt,1,0,0,0,0});
    scroll_to_foot(0);
    ledger_resize(96,220);
    (void)deliver((tbx_event_t){updateEvt,1,0,0,0,0});
    for(int i=0;i<7;i++) (void)key(0,0x4D);
    for(int i=0;i<24;i++) (void)key(0,0x50);
    scroll_to_foot(1);
    ledger_resize(506,370);
    /* Growing clamps the extant scroll value, as WindowMgr does. */
    (void)tbx_set_scroll(1,tbx_host.windows[0].scroll_len,tbx_host.windows[0].scroll_val);
    tbx_host.nops=0;
    tbx_app_event(&(tbx_event_t){updateEvt,1,0,0,0,0});
    check_ledger_foot(0);
    printf("test_calc_paint: %d checks, %d failures\n",checks,failures);
    return failures!=0;
}
