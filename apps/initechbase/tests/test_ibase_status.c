/* Using III+ Fig 5-17 U5-259/PDF 371 and the genuine at-status-real page. */
#include <stdio.h>
#include <string.h>
#include "test_assert.h"
#include "screen_file.h"
#include "ibase/screen.h"
#include "ibase/interp.h"
#include "ibase/workarea.h"
TEST_HARNESS();
static char cells[25][81];static uint8_t attrs[25][80];
static void draw(void *u,uint8_t r,uint8_t col,uint8_t attr,const char *s,uint32_t n)
{
    (void)u;
    CHECK(r<25 && col+n<=80,"bounded screen paint");
    if(r<25 && col+n<=80) { memcpy(cells[r]+col,s,n);memset(attrs[r]+col,attr,n);cells[r][80]=0; }
}
static void status_check(void)
{
    /* CLAUDE.md, The constitution: the guidance names InitechBase. */
    static const char guidance[] = "Enter an InitechBase command.";
    screen_file capture;
    int equal=1;
    screen_read("tests/xbase_prog_diff/screen-mint/at-status-real/status.screen",&capture);
    for(unsigned c=24;c<80;c++)
        capture.bytes[(24*80+c)*2] = c-24<sizeof guidance-1 ? guidance[c-24] : ' ';
    for(unsigned r=22;r<25;r++) for(unsigned c=0;c<80;c++) {
        unsigned i=(r*80+c)*2;
        equal &= (uint8_t)cells[r][c]==capture.bytes[i] && attrs[r][c]==capture.bytes[i+1];
    }
    CHECK(equal,"status and guidance match III+ with InitechBase's product name");
}
struct pal_host_cfg { uint8_t yy,mm,dd;uint32_t heap; };
ibase_pal_t *pal_host_make(struct pal_host_cfg);
void pal_host_free(ibase_pal_t *);
int set_register(xb_interp *);
int query_register(xb_interp *);
static int enabled;static uint32_t position,total;static char database[256];
static void metadata(ibase_pal_t *p,int on,const char *name,uint32_t rec,uint32_t count)
{ (void)p;enabled=on;position=rec;total=count;snprintf(database,sizeof(database),"%s",name); }
static void integration(const char *corpus)
{
    ibase_pal_t *p=pal_host_make((struct pal_host_cfg){85,1,1,1048576});
    xb_interp *ip=xb_interp_make(p);char path[512];
    CHECK(ip!=NULL,"status: interpreter exists");if(!ip) return;
    p->status=metadata;set_register(ip);query_register(ip);
    ibase_status_refresh(ip);CHECK(!enabled,"status: interpreter default OFF");
    snprintf(path,sizeof(path),"%s/mint/work/TOURS.DBF",corpus);
    CHECK(wa_set_open(xb_interp_env(ip),1,path,"OTHER",NULL)==0,"status: real TOURS opened read-only");
    CHECK(ibase_do(ip,"SET STATUS ON\nGO 2\n")==INTERP_OK,"status: dispatch and navigation");
    ibase_status_refresh(ip);
    CHECK(enabled && position==2 && total==30,"status: live TOURS record 2/30");
    CHECK(strstr(database,"TOURS.DBF")!=NULL && !strstr(database,"OTHER"),"status: filename rather than alias");
    snprintf(path,sizeof(path),"%s/mint/work/CLIENTS.DBF",corpus);
    CHECK(wa_set_open(xb_interp_env(ip),2,path,"CLIENTS",NULL)==0,"status: real CLIENTS opened read-only");
    wa_select(xb_interp_env(ip),2);ibase_status_refresh(ip);
    CHECK(position==1 && total==49 && strstr(database,"CLIENTS.DBF"),"status: selected work area updates 1/49");
    wa_close(xb_interp_env(ip),2);ibase_status_refresh(ip);
    CHECK(position==0 && total==0 && !database[0],"status: close clears database and count");
    CHECK(ibase_do(ip,"SET STATUS OFF\n")==INTERP_OK,"status: dispatch OFF");
    ibase_status_refresh(ip);CHECK(!enabled,"status: OFF reaches PAL");
    xb_interp_free(ip);pal_host_free(p);
}
int main(int argc,char **argv)
{
    ibase_screen s;char saved[81];int i;
    memset(cells,' ',sizeof(cells));
    ibase_screen_init(&s,draw,NULL);
    CHECK(!s.active,"default STATUS OFF without CONFIG.DB");
    ibase_screen_status(&s,IBASE_STATUS_DOT,'C',"CLIENTS",2,3);
    ibase_screen_prompt(&s,1,0);status_check();
    memcpy(saved,cells[22],81);
    for(i=0;i<100;i++) ibase_screen_write(&s,"record output\n",14);
    CHECK(!memcmp(saved,cells[22],80),"scroll cannot overwrite reserved status");
    CHECK(s.row==21,"command viewport stops above row 22");
    ibase_screen_status(&s,IBASE_STATUS_OFF,'C',"",0,0);
    CHECK(!s.active,"SET STATUS OFF releases viewport");
    CHECK(!memcmp(cells[22],"                                                                                ",80),"OFF erases band");
    CHECK(!memcmp(cells[24],"                                                                                ",80),"OFF erases guidance");
    CHECK(attrs[22][0]==0x07,"OFF clears reverse attribute");
    if(argc!=2) return 2;
    integration(argv[1]);
    return TEST_SUMMARY("test-ibase-status");
}
