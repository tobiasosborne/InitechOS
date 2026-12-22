/* Independent fdisk_run invariants: the loaded drive shows its menu and
 * partition data and is never written (operator rulings initech-136z5 and
 * initech-q0kg7, 2026-12-06), and each
 * displayed DOS partition uses its supplied drive-letter mapping (MS Guide
 * pp287-295). No expected value is computed by fdisk's table renderer. */
#include <stdio.h>
#include <string.h>
#include "fdisk.h"
#include "test_assert.h"
TEST_HARNESS();
static unsigned reads,writes,at,restarts,empty;static uint32_t disk=2943;static char text[8192];static unsigned used;
static const char *keys="4\r\033\033";
static int read_disk(unsigned d,uint8_t b[512])
{
    (void)d;reads++;memset(b,0,512);b[510]=0x55;b[511]=0xaa;
    if(empty)return 0;
    if(disk!=2943) {
        /* [63,46368): cylinders 0 to 45 of 16 heads and 63 sectors, the
         * extent on the genuine CREATEXT and DELEXT screens. */
        const uint8_t only[16]={0x80,0,0,0,1,0,0,0,63,0,0,0,0xe1,0xb4,0,0};
        memcpy(b+446,only,16);return 0;
    }
    /* [63,1943) and [2016,2943) on the fixed 16-head, 63-sector
     * geometry. The stale end-CHS cylinder 45 is deliberately different. */
    const uint8_t first[16]={0x80,0,0,0,1,0,0,45,63,0,0,0,0x58,7,0,0};
    const uint8_t second[16]={0,0,0,0,1,0,0,0,0xe0,7,0,0,0x9f,3,0,0};
    memcpy(b+446,first,16);memcpy(b+462,second,16);return 0;
}
static int write_disk(unsigned d,const uint8_t b[512]){(void)d;(void)b;writes++;return 0;}
static uint32_t cap(unsigned d){return d==0x80?disk:0;}
static int get(void){return keys[at]?keys[at++]:27;}
static void put(const char *s){size_t n=strlen(s);if(used+n>=sizeof text)return;memcpy(text+used,s,n+1);used+=(unsigned)n;}
static char first_letter='D';
static char letter(unsigned d,unsigned p){(void)d;return (char)(first_letter+p-1);}
static void restart(void){restarts++;}
static void reset(const char *input,unsigned blank)
{ keys=input;empty=blank;reads=writes=at=restarts=used=0;text[0]=0; }
/* The restart lines of the genuine DOS 3.30 screen (compat33-restart), less
 * its diskette instruction: A: is ATA data, never a diskette (operator
 * ruling, initech-bctrr). */
static char restart_lines[256];
static int load_restart(const char *path)
{
    char line[128];FILE *f=fopen(path,"rb");int on=0;
    if(!f)return 0;
    while(fgets(line,sizeof line,f)) {
        size_t n=strcspn(line,"\r\n");
        while(n && line[n-1]==' ')n--;
        line[n]=0;
        if(!strcmp(line,"System will now restart"))on=1;
        if(!on || strstr(line,"diskette"))continue;
        if(strlen(restart_lines)+n+3>=sizeof restart_lines)break;
        strcat(restart_lines,line);strcat(restart_lines,"\r\n");
        if(strstr(line,"Press any key"))break;
    }
    fclose(f);
    return strstr(restart_lines,"Press any key")!=0;
}
/* Every line of a genuine DOS 3.30 screen, in order and with nothing else
 * between, from the product's last screen with the same heading. */
static int screen(const char *dir,const char *name)
{
    char path[512],want[128];snprintf(path,sizeof path,"%s/%s",dir,name);
    FILE *f=fopen(path,"rb");if(!f){printf("ERROR fdisk-session: no %s\n",path);return 0;}
    const char *p=0;int lines=0;
    while(fgets(want,sizeof want,f)) {
        size_t n=strcspn(want,"\r\n");while(n && want[n-1]==' ')n--;
        want[n]=0;
        /* The version and copyright lines above the menu are Microsoft's. */
        if(!n || strstr(want,"Setup Program") || strstr(want,"(C)Copyright"))continue;
        /* The heading stands alone on its line; a menu choice of the same
         * words does not. */
        if(!p){for(const char *q=text;(q=strstr(q,want));q++)if(q>text && q[-1]=='\n' && q[n]=='\r')p=q;if(!p)goto bad;}
        while(*p=='\r' || *p=='\n')p++;
        if(strncmp(p,want,n) || p[n]!='\r')goto bad;
        p+=n;lines++;
    }
    fclose(f);return lines>3;
bad:
    printf("DOS 3.30 %s has [%s], the product [%.*s]\n",name,want,p?(int)strcspn(p,"\r\n"):0,p?p:"");
    fclose(f);return 0;
}
int main(int argc,char **argv)
{
    char path[512];
    if(argc==2)snprintf(path,sizeof path,"%s/compat33-restart/RESTART.TXT",argv[1]);
    if(argc!=2 || !load_restart(path)){puts("ERROR fdisk-session: no DOS 3.30 restart capture");return 2;}
    fdisk_io io={read_disk,write_disk,cap,get,put,0x80,0,letter,0};
    /* The system disk: Display, then each changing option, then ESC. */
    keys="4\r\033" "1\r\033" "2\r\033" "3\r\033" "\033";
    int rc=fdisk_run(&io);
    unsigned refusals=0;
    for(const char *p=text;(p=strstr(p,"Cannot use FDISK on the system disk\r\n"));p++)refusals++;
    CHECK(rc==0 && !writes,"the system disk is never written");
    CHECK(strstr(text,"Choose one of the following:") && strstr(text,"Display Partition Information") &&
          strstr(text,"D:") && strstr(text,"Total disk space is 3 cylinders."),
          "the system disk shows its menu and partition data");
    CHECK(screen(argv[1],"compat33-restart/MENU.TXT"),"the menu reads as DOS 3.30's");
    CHECK(refusals==3 && strstr(text,"Create DOS Partition\r\n") &&
          strstr(text,"Change Active Partition\r\n") && strstr(text,"Delete DOS Partition\r\n"),
          "each option that changes the system disk is refused under its heading");
    if(g_fails)return TEST_SUMMARY("fdisk-session");
    reset("4\r\033\033",0);
    io.loaded_drive=0x81;
    rc=fdisk_run(&io);
    CHECK(!rc && !writes && strstr(text,"D:") && strstr(text,"E:"),
          "partition letters follow the supplied independent mapping");
    const char *row=strstr(text,"D:");
    unsigned first,last,count;
    CHECK(row && sscanf(row+24,"%u %u %u",&first,&last,&count)==3 &&
          first==0 && last==1 && count==2,"partition cylinders follow its LBA extent");
    CHECK(strstr(text,"Total disk space is 3 cylinders."),
          "physical cylinder count includes the final partial cylinder");
    keys="1\r2\r\033\033";at=used=0;
    rc=fdisk_run(&io);
    CHECK(!rc && !writes && strstr(text,"No space to create a DOS partition."),
          "DOS 3.30 FDISKEXT explains a full disk");
    keys="3\r2\r\033\033";at=used=0;
    rc=fdisk_run(&io);
    CHECK(!rc && !writes && strstr(text,"No Extended DOS partition to delete."),
          "DOS 3.30 FDISKDEL explains an absent extended partition");
    /* Second DOS review, primary-only MBR. DOS refuses 3 and stays in
     * Delete DOS Partition, so both Escape keys are needed. */
    keys="3\r3\r\033\033";at=used=0;
    rc=fdisk_run(&io);
    CHECK(!rc && !writes && !strstr(text,"Delete Logical DOS Drive(s)") &&
          strstr(text,"3 is not a choice. Please enter 1-2.\r\n") &&
          at==strlen(keys), "DOS 3.30 primary-only Delete menu has choices 1 and 2");
    /* The six genuine screens behind the menu: four on a blank disk, two on
     * a disk one primary partition fills. */
    static const struct{const char *keys,*name;unsigned blank;} screens[]={
        {"1\r\033\033","CREATE.TXT",1},{"2\r\033\033","ACTIVE.TXT",1},
        {"3\r\033\033","DELETE.TXT",1},{"4\r\033\033","DISPLAY.TXT",1},
        {"1\r2\r\033\033","CREATEXT.TXT",0},{"3\r2\r\033\033","DELEXT.TXT",0}};
    for(unsigned i=0;i<sizeof screens/sizeof *screens;i++) {
        char name[64];snprintf(name,sizeof name,"dos33-screens/%s",screens[i].name);
        reset(screens[i].keys,screens[i].blank);disk=screens[i].blank?2943:46368;first_letter='C';
        rc=fdisk_run(&io);
        CHECK(!rc && !writes && at==strlen(keys) && screen(argv[1],name),name);
    }
    disk=2943;first_letter='D';
    if(g_fails)return TEST_SUMMARY("fdisk-session");
    io.restart=restart;
    reset("2\r2\r\033\033x",0);
    rc=fdisk_run(&io);
    CHECK(!rc && writes==1 && restarts==1,"a changed partition restarts on exit");
    CHECK(strstr(text,restart_lines) && !strstr(text,"diskette"),
          "changed-partition restart keeps the captured lines without a diskette");
    reset("1\r1\ry\rx",1);
    rc=fdisk_run(&io);
    CHECK(!rc && writes==1 && restarts==1,"a maximum primary partition restarts at once");
    CHECK(strstr(text,restart_lines) && !strstr(text,"diskette"),
          "new-primary restart keeps the captured lines without a diskette");
    if(g_fails)return TEST_SUMMARY("fdisk-session");
    puts("GREEN FDISK session: loaded drive untouched, independent D/E partition mapping, both restart paths");return TEST_SUMMARY("fdisk-session");
}
