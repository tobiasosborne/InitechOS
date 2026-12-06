/* Ref: say-get-read.md sections 1-2; real III+ fns-mint/{row,col,prow,pcol}.
 * Literal expectations exercise expressions, formatting, routing and errors. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "test_assert.h"
#include "ibase/interp.h"
#include "ibase/screen.h"
#include "screen_file.h"
TEST_HARNESS();
struct pal_host_cfg { uint8_t yy,mm,dd;uint32_t heap; };
extern ibase_pal_t *pal_host_make(struct pal_host_cfg);
extern void pal_host_free(ibase_pal_t *);
extern int set_register(xb_interp *);
extern int query_register(xb_interp *);
static char stream[1024];static unsigned used;
static void output(ibase_pal_t *p,const char *s,uint32_t n)
{ (void)p;if(used+n<sizeof stream){memcpy(stream+used,s,n);used+=n;stream[used]=0;} }
static void mirror(void *u,const char *s,uint32_t n)
{ output(u,s,n); }
static char painted[1024],printed[1024];static unsigned printed_n,paints;static uint8_t paint_row,paint_col;
static int screen(ibase_pal_t *p,uint8_t row,uint8_t col,const char *s,uint32_t n)
{
    (void)p;paint_row=row;paint_col=col;paints++;
    if(n>=sizeof painted)return -1;
    memcpy(painted,s,n);painted[n]=0;return 0;
}
static int printer(ibase_pal_t *p,const char *s,uint32_t n)
{
    (void)p;if(n+printed_n>=sizeof printed)return -1;
    memcpy(printed+printed_n,s,n);printed_n+=n;printed[printed_n]=0;return 0;
}
static void error(xb_interp *ip,const char *program,int code)
{
    unsigned before=paints;
    CHECK(ibase_do(ip,program)!=INTERP_OK && ibase_last_error(ip)==code,"SAY exact catalogue error");
    CHECK(paints==before,"rejected SAY paints nothing");
}
static void model_draw(void *u,uint8_t r,uint8_t c,uint8_t a,const char *text,uint32_t n)
{ (void)u;(void)a;(void)text;
    CHECK(r<25 && c<80 && n<=80u-c,"continuation draw fits its one-row PAL span");
}
static unsigned unexpected_errors;
static int unexpected_error(void *ip,int ec)
{ (void)ip;(void)ec;unexpected_errors++;return INTERP_OK; }
static void register_modules(xb_interp *ip)
{
    /* SET must not execute an indirect ON ERROR callback merely to register
     * or parse an option. A safe sentinel observes that fault without UB. */
    xb_interp_ctx(ip)->on_error=unexpected_error;
    CHECK(set_register(ip)==0 && query_register(ip)==0,"SAY modules register");
    CHECK(unexpected_errors==0,"module registration never invokes an unrelated ON ERROR callback");
}
static ibase_screen *continuation_model;
static void continuation_output(ibase_pal_t *p,const char *s,uint32_t n)
{ (void)p;ibase_screen_write(continuation_model,s,n); }
static int continuation_at(ibase_pal_t *p,uint8_t r,uint8_t c,const char *s,uint32_t n)
{ (void)p;ibase_screen_at(continuation_model,r,c,s,n);return 0; }
static void value(xb_interp *ip,const char *expr,double expected)
{
    xb_val v;int ec=0;
    CHECK(xb_interp_eval(ip,expr,&v,&ec)==INTERP_OK && v.t==XB_N && v.u.n==expected,expr);
}
static screen_file target_screen;
static int target_paint(ibase_pal_t *p,uint8_t r,uint8_t c,const char *s,uint32_t n)
{
    (void)p;if(r>=25 || c+n>80)return -PAL_EIO;
    for(uint32_t i=0;i<n;i++){target_screen.bytes[2*(r*80+c+i)]=(unsigned char)s[i];target_screen.bytes[2*(r*80+c+i)+1]=7;}
    return 0;
}
/* Grade actual command output against real III+ captures, before the waiting
 * key loop in each captured program. These are frozen @...TO workflows. */
static void target_screens(void)
{
    const char *names[]={"TA","TB","TD"};
    ibase_pal_t *p=pal_host_make((struct pal_host_cfg){86,7,24,1048576});
    xb_interp *ip=xb_interp_make(p);p->paint=target_paint;p->say_screen=target_paint;register_modules(ip);
    ibase_do(ip,"SET TALK OFF\n");   /* the capture's SETUP/CONFIG.DB has TALK=OFF */
    for(unsigned i=0;i<3;i++){
        screen_file reference;char name[256],program[8192],line[256];size_t n=0;FILE *f;
        for(unsigned j=0;j<2000;j++){target_screen.bytes[2*j]=' ';target_screen.bytes[2*j+1]=7;}
        snprintf(name,sizeof name,"tests/xbase_prog_diff/screen-mint/at-to-a/SETUP/%s.PRG",names[i]);
        f=screen_open(name,"rb");
        while(fgets(line,sizeof line,f) && strncmp(line,"DO WHILE INKEY()",16)){
            size_t k=strlen(line);if(n+k>=sizeof program)screen_die("program too long");memcpy(program+n,line,k);n+=k;
        }
        fclose(f);program[n]=0;
        CHECK(ibase_do(ip,program)==0,"target runs captured @...TO program prefix");
        target_screen.bytes[4000]=(unsigned char)xb_interp_ctx(ip)->screen_row;
        target_screen.bytes[4001]=(unsigned char)xb_interp_ctx(ip)->screen_col;
        snprintf(name,sizeof name,"build/target-%s.screen",names[i]);screen_write(name,&target_screen);
        snprintf(name,sizeof name,"tests/xbase_prog_diff/screen-mint/at-to-a/%s.screen",names[i]);screen_read(name,&reference);
        CHECK(!memcmp(reference.bytes,target_screen.bytes,4002),"target characters, attributes and cursor equal real III+");
    }
    xb_interp_free(ip);pal_host_free(p);
}
int main(void)
{
    target_screens();
    ibase_pal_t *p=pal_host_make((struct pal_host_cfg){86,7,24,1048576});
    xb_interp *ip=xb_interp_make(p);
    p->conout=output;p->say_screen=screen;p->printout=printer;register_modules(ip);
    xb_interp_ctx(ip)->mirror_output=mirror;xb_interp_ctx(ip)->mirror_user=p;
    value(ip,"ROW()",0);value(ip,"COL()",0);value(ip,"PROW()",0);value(ip,"PCOL()",0);
    CHECK(ibase_do(ip,"@ 1+1, 6/2 SAY \"X\"\n")==INTERP_OK,"SAY numeric expressions");
    value(ip,"ROW()",2);value(ip,"COL()",4);
    CHECK(paint_row==2 && paint_col==3 && !strcmp(painted,"X"),"PAL paints expression at coordinates");
    CHECK(!used,"SAY bypasses console transcript and ALTERNATE");
    CHECK(ibase_do(ip,"SET DEVICE TO PRINT\n@ 2,3 SAY \"X\"\n")==INTERP_OK,"printer SAY");
    value(ip,"PROW()",2);value(ip,"PCOL()",4);value(ip,"ROW()",2);value(ip,"COL()",4);
    CHECK(!strcmp(printed,"\r\n\r\n   X"),"PAL printer motion and value bytes");
    CHECK(ibase_do(ip,"SET DEVICE TO SCREEN\n@ 23,78 SAY \"X\"\n")==INTERP_OK,"screen edge SAY");
    value(ip,"ROW()",23);value(ip,"COL()",79);
    /* Independent real III+ at-say-edge/position: overflow is off-page. */
    CHECK(ibase_do(ip,"@ 24,75 SAY \"abcdefgh\"\n")==INTERP_OK,"bottom-edge SAY");
    value(ip,"ROW()",25);value(ip,"COL()",3);
    CHECK(ibase_do(ip,"@ 0,0 SAY \"\"\n?? \"ab\"\n? \"c\"\n")==INTERP_OK,"question cursor output");
    value(ip,"ROW()",1);value(ip,"COL()",1);
    CHECK(ibase_do(ip,"@ 2.9,3.9 SAY .T.\n")==INTERP_OK,"fractional coordinates and logical formatting");
    value(ip,"ROW()",2);value(ip,"COL()",6);
    CHECK(!strcmp(painted,".T."),"SAY shares question logical formatting");
    CHECK(ibase_do(ip,"@ 0,0 SAY 42\n")==INTERP_OK && !strcmp(painted,"42"),"SAY shares numeric formatting");
    CHECK(ibase_do(ip,"@ 0,0 SAY CTOD(\"07/24/86\")\n")==INTERP_OK && !strcmp(painted,"07/24/86"),"SAY shares date formatting");
    CHECK(ibase_do(ip,"@-0.5,-0.5 SAY \"\"\n")==INTERP_OK,"fractional coordinates truncate toward zero");
    value(ip,"ROW()",0);value(ip,"COL()",0);
    error(ip,"@ 25,0 SAY \"X\"\n",30);
    error(ip,"@ 0,80 SAY \"X\"\n",30);
    error(ip,"@ -1,0 SAY \"X\"\n",30);
    error(ip,"@ \"x\",0 SAY \"X\"\n",27);
    /* SAY PICTURE landed with forms stage 5 (forms-f11); a non-character
     * PICTURE operand is the captured #45 (forms-f15b, on GET). */
    CHECK(ibase_do(ip,"@ 0,0 SAY \"x\" PICTURE \"!\"\n")==INTERP_OK && !strcmp(painted,"X"),
          "SAY PICTURE bang uppercases");
    error(ip,"@ 0,0 SAY \"X\" PICTURE 9\n",45);
    /* Combined SAY/GET exists now (initech-p3nn0, forms-f01): a defined
     * variable declares; an undefined one is the captured #12 (f15a). */
    CHECK(ibase_do(ip,"INPUT=SPACE(4)\n@ 0,0 SAY \"X\" GET INPUT\nCLEAR GETS\n")==INTERP_OK,
          "combined SAY/GET declares");
    CHECK(ibase_do(ip,"@ 0,0 SAY \"X\" GET UNDEFINED\n")!=INTERP_OK && ibase_last_error(ip)==12,
          "combined SAY/GET undefined variable is error 12");
    error(ip,"SET DEVICE TO UNKNOWN\n",10);
    error(ip,"SET DEVICE SCREEN\n",10);
    {
        const char *functions[]={"ROW(1)","COL(1)","PROW(1)","PCOL(1)"};
        for(unsigned i=0;i<4;i++) { xb_val v;int ec=0;
            CHECK(xb_interp_eval(ip,functions[i],&v,&ec)!=INTERP_OK && ec==11,"extra cursor argument is error 11");
        }
    }
    CHECK(ibase_do(ip,"@ 2,3 SAY CHR(10)+\"X\"\n")==INTERP_OK,"SAY embedded LF");
    /* Real III+ at-say-edge-controls/controls: SAY control bytes are cells. */
    value(ip,"ROW()",2);value(ip,"COL()",5);
    CHECK(ibase_do(ip,"@ 2,3 SAY CHR(13)+\"X\"+CHR(9)+CHR(7)\n")==INTERP_OK,"SAY CR TAB BEL");
    value(ip,"ROW()",2);value(ip,"COL()",7);
    CHECK(ibase_do(ip,"@ 23,78 SAY \"XYZ\"+CHR(13)+\"Q\"+CHR(10)+\"R\"\n")==INTERP_OK,"captured SAY control cells");
    value(ip,"ROW()",24);value(ip,"COL()",5);
    {
        ibase_screen model;
        ibase_screen_init(&model,NULL,NULL);
        ibase_screen_at(&model,23,78,"XYZ\rQ\nR",7);
        /* Ref: real III+ at-say-edge-controls/controls (operator ruling). */
        CHECK(model.row==24 && model.col==5,"SAY control cells advance cursor to captured (24,5)");
        CHECK(!memcmp(model.text[23]+78,"XY",2) && !memcmp(model.text[24],"Z\rQ\nR",5),"SAY paints captured CR/LF bytes without motion");
        CHECK(model.text[22][78]==' ' && model.text[23][0]==' ',"SAY control cells do not scroll");
        /* initech-0spyf/fzsvo: same PRG as the emulated continuation probe:
         * @ 24,75 SAY "abcdefgh" then ?? REPLICATE("X",80).
         * The native PAL must fail loud if a draw exceeds its one-row span. */
        ibase_screen_init(&model,model_draw,NULL);
        continuation_model=&model;
        p->say_screen=continuation_at;p->conout=continuation_output;
        CHECK(ibase_do(ip,"@ 24,75 SAY \"abcdefgh\"\n?? REPLICATE(\"X\",80)\n")==INTERP_OK,
              "exact off-page continuation PRG succeeds");
        p->say_screen=screen;p->conout=output;
        CHECK(model.row==24 && model.col==0 && model.text[23][79]=='X',
              "off-page continuation normalizes before drawing all 80 cells");
        /* PM scope regression: Using III+ U5-16/PDF128 reserves the status
         * rows; the established writer's editing/control policy must survive
         * positioned SAY (say-get-read.md sections 1-2). */
        ibase_screen_init(&model,model_draw,NULL);
        model.active=1;
        model.row=1;model.col=0;
        ibase_screen_write(&model,"\b",1);
        CHECK(model.row==0 && model.col==79,"dot-prompt backspace still wraps to previous row");
        model.row=model.col=0;
        ibase_screen_write(&model,"\t\f\a",3);
        CHECK(model.row==0 && model.col==3 && !memcmp(model.text[0],"\t\f\a",3),"dot-prompt control-byte policy unchanged");
        ibase_screen_at(&model,2,3,"X",1);
        for(unsigned i=0;i<30;i++)ibase_screen_write(&model,"\n",1);
        CHECK(model.row==21 && model.col==0,"SAY does not disable status-row reservation");
    }
    xb_interp_free(ip);pal_host_free(p);
    return TEST_SUMMARY("test-ibase-say");
}
