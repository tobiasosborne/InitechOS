/* ibase_text_edit, the program editor lent to the memo field: driven with
 * the keys of the genuine III+ capture forms-edit-memo (Ctrl-Home on FM, HELLO,
 * Ctrl-End), its screen must equal k3.screen and the saved text must equal
 * the memo III+ wrote to exports/FORM.DBT. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "test_assert.h"
#include "ibase/interp.h"
#include "ibase/pal.h"
#include "ibase/textedit.h"
#include "screen_file.h"

TEST_HARNESS();

struct pal_host_cfg { uint8_t yy,mm,dd;uint32_t heap; };
extern ibase_pal_t *pal_host_make(struct pal_host_cfg);
extern void pal_host_free(ibase_pal_t *);

#define CASE "tests/xbase_prog_diff/screen-mint/forms-edit-memo/"
static screen_file shown;
static const int *keys;
static int paint(ibase_pal_t *p,uint8_t r,uint8_t c,const char *s,uint32_t n)
{
    (void)p;
    if(r>=25||c>=80||n>80u-c)return -1;
    for(uint32_t i=0;i<n;i++){shown.bytes[(r*80+c+i)*2]=(unsigned char)s[i];shown.bytes[(r*80+c+i)*2+1]=7;}
    if(!n){shown.bytes[4000]=r;shown.bytes[4001]=c;}
    return 0;
}
static int32_t key(ibase_pal_t *p){(void)p;return *keys<0?-1:*keys++;}
static int dbt_memo(const char *path,uint32_t block,char *out,uint32_t cap)
{
    FILE *f=fopen(path,"rb");uint32_t n=0;int ch=0;
    if(!f||fseek(f,(long)block*512,SEEK_SET))return -1;
    while(n<cap&&(ch=fgetc(f))!=EOF&&ch!=0x1A)out[n++]=(char)ch;
    fclose(f);
    return ch==0x1A?(int)n:-1;
}
int main(void)
{
    static const int hello[]={'H','E','L','L','O',0,0x75,-1};
    static const int none[]={27,-1};
    ibase_pal_t *p=pal_host_make((struct pal_host_cfg){86,7,24,1048576});
    xb_interp *ip=xb_interp_make(p);
    screen_file want;
    char buf[5000],saved[64];
    uint32_t len;
    int ec=-1,n;
    p->paint=paint;p->conin_char=key;
    for(int i=0;i<2000;i++){shown.bytes[i*2]=' ';shown.bytes[i*2+1]=7;}
    /* The memo before the edit: block 1 of the capture's own FORM.DBT. */
    n=dbt_memo(CASE "SETUP/FORM.DBT",1,buf,sizeof buf);
    CHECK(n==13 && !memcmp(buf,"memo sentinel",13),"the capture's memo is read from its SETUP .DBT");
    len=n>0?(uint32_t)n:0;
    /* Stop after HELLO: the screen then is k3. */
    keys=hello;
    {
        static const int upto[]={'H','E','L','L','O',-1};
        char copy[5000];uint32_t cl=len;memcpy(copy,buf,len);keys=upto;
        CHECK(ibase_text_edit(ip,"FM",copy,&cl,sizeof copy,&ec)<0,"keys running out is an error");
        screen_read(CASE "k3.screen",&want);
        CHECK(!screen_compare(&want,&shown),"the memo editor's screen equals genuine III+ k3");
        CHECK(cl==len && !memcmp(copy,buf,len),"an edit that fails leaves the text alone");
    }
    keys=hello;
    CHECK(ibase_text_edit(ip,"FM",buf,&len,sizeof buf,&ec)==INTERP_OK && ec==1,"Ctrl-End saves a changed memo");
    n=dbt_memo(CASE "exports/FORM.DBT",3,saved,sizeof saved);
    CHECK(n>0 && len==(uint32_t)n && !memcmp(buf,saved,len),"the saved text equals the memo genuine III+ wrote");
    keys=none;
    CHECK(ibase_text_edit(ip,"FM",buf,&len,sizeof buf,&ec)==INTERP_OK && ec==0 && len==(uint32_t)n,
          "Esc on an unchanged memo returns it unchanged");
    xb_interp_free(ip);pal_host_free(p);
    return TEST_SUMMARY("test-ibase-textedit");
}
