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
static unsigned reads,writes,at,restarts,empty;static char text[8192];static unsigned used;
static const char *keys="4\r\033\033";
static int read_disk(unsigned d,uint8_t b[512])
{
    (void)d;reads++;memset(b,0,512);b[510]=0x55;b[511]=0xaa;
    if(empty)return 0;
    /* [63,1943) and [2016,2943) on the fixed 16-head, 63-sector
     * geometry. The stale end-CHS cylinder 45 is deliberately different. */
    const uint8_t first[16]={0x80,0,0,0,1,0,0,45,63,0,0,0,0x58,7,0,0};
    const uint8_t second[16]={0,0,0,0,1,0,0,0,0xe0,7,0,0,0x9f,3,0,0};
    memcpy(b+446,first,16);memcpy(b+462,second,16);return 0;
}
static int write_disk(unsigned d,const uint8_t b[512]){(void)d;(void)b;writes++;return 0;}
static uint32_t cap(unsigned d){return d==0x80?2943:0;}
static int get(void){return keys[at]?keys[at++]:27;}
static void put(const char *s){size_t n=strlen(s);if(used+n>=sizeof text)return;memcpy(text+used,s,n+1);used+=(unsigned)n;}
static char letter(unsigned d,unsigned p){(void)d;return p==1?'D':'E';}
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
int main(int argc,char **argv)
{
    if(argc!=2 || !load_restart(argv[1])){puts("ERROR fdisk-session: no DOS 3.30 restart capture");return 2;}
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
