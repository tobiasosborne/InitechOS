/* FDISK primary-partition editor. Ref: IBM DOS 3.30 TR pp9-6..9;
 * MS-DOS 3.3 User's Guide pp287..295 (menus, columns, confirmation/restart).
 * MS-DOS UG p353: primary-already-exists message.
 * DEC-17 PM ruling adds type06 and the loaded-volume refusal. Factory tests
 * compare this SAME core with mpartition/sfdisk on identical images. */
#include "fdisk.h"
#include "dos_messages.h"
#define CYL_SECTORS 1008u /* DEC-17 fixed 16*63, not the mounted BPB */
static uint32_t r32(const uint8_t *p)
{ return p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24); }
static void w32(uint8_t *p,uint32_t v)
{ for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(i*8)); }
static int dos(unsigned t){return t==1 || t==4 || t==6;}
static uint8_t *entry(uint8_t *m,unsigned i){return m+446+16*i;}
static void signature(uint8_t *m)
{
    m[510]=0x55;m[511]=0xaa;
}
static void chs(uint8_t *p,uint32_t lba)
{
    uint32_t c=lba/CYL_SECTORS,h=(lba/63)%16,s=lba%63+1;
    p[0]=(uint8_t)h;p[1]=(uint8_t)(s|((c>>2)&0xc0));p[2]=(uint8_t)c;
}
static unsigned cylinders(uint32_t n)
{ unsigned c=n/CYL_SECTORS;return c>1024?1024:c; }
static int gap(uint8_t *m,uint32_t n,unsigned *first,unsigned *size)
{
    unsigned total=cylinders(n),run=0,best=0,start=0;
    for(unsigned c=0;c<total;c++) {
        uint32_t lo=c?c*CYL_SECTORS:63,hi=(c+1)*CYL_SECTORS;
        int used=0;
        for(unsigned i=0;i<4;i++) {
            uint8_t *p=entry(m,i);if(!p[4])continue;
            uint32_t a=r32(p+8),z=r32(p+12);
            if(!z || a>=n || z>n-a)return -1;
            if(a<hi && a+z>lo)used=1;
        }
        if(used)run=0;
        else {
            if(!run)start=c;
            run++;
            if(run>best){best=run;*first=start;}
        }
    }
    *size=best;return best?0:-1;
}
static void mark_active(uint8_t *m,unsigned partition)
{
    for(unsigned i=0;i<4;i++)entry(m,i)[0]=0;
    entry(m,partition-1)[0]=0x80;
}
int fdisk_active(uint8_t m[512],unsigned partition)
{
    if(!partition || partition>4 || !entry(m,partition-1)[4])return -1;
    mark_active(m,partition);signature(m);return 0;
}
int fdisk_create(uint8_t m[512],uint32_t n,unsigned count,int active)
{
    unsigned slot=4,first=0,available=0;
    for(unsigned i=0;i<4;i++) {
        if(dos(entry(m,i)[4]))return -1;
        if(slot==4 && !entry(m,i)[4])slot=i;
    }
    if(slot==4 || gap(m,n,&first,&available))return -2;
    if(!count)count=available;
    if(count>available)return -3;
    uint32_t start=first?first*CYL_SECTORS:63,end=(first+count)*CYL_SECTORS;
    uint32_t length=end-start;
    uint8_t *p=entry(m,slot);for(unsigned j=0;j<16;j++)p[j]=0;
    /* mpartition's independent type-size policy (host differential): type01
     * through 4095 sectors, 04 through 65535, 06 above (PM subset decision). */
    p[4]=length<4096?1:length<65536?4:6;
    chs(p+1,start);chs(p+5,end-1);
    w32(p+8,start);w32(p+12,length);signature(m);
    if(active)mark_active(m,slot+1);
    return 0;
}
int fdisk_delete(uint8_t m[512],int confirmed)
{
    if(!confirmed)return 0;
    for(unsigned i=0;i<4;i++)if(dos(entry(m,i)[4])) {
        for(unsigned j=0;j<16;j++)entry(m,i)[j]=0;
        signature(m);return 0;
    }
    return -1;
}
static const fdisk_io *io;
static uint8_t mbr[512];
static uint8_t original[512];
static unsigned drive;
static uint32_t sectors;
static void put(const char *s){io->put(s);}
static void number(unsigned n)
{
    char b[12];unsigned i=sizeof b;b[--i]=0;
    do{b[--i]=(char)('0'+n%10);n/=10;}while(n);
    put(b+i);
}
static void heading(const char *title)
{
    put("\r\n");put(title);put("\r\n\r\nCurrent Fixed Disk Drive: ");
    number(drive-0x7f);put("\r\n\r\n");
}
static void options(void){put("Press ESC to return to FDISK Options\r\n");}
static void rownum(char *b,unsigned end,unsigned n)
{ do{b[end--]=(char)('0'+n%10);n/=10;}while(n); }
static unsigned display_cylinder(uint32_t lba)
{
    unsigned c=lba/CYL_SECTORS;
    return c<1024?c:1023;
}
static int partitions(void)
{ for(unsigned i=0;i<4;i++)if(entry(mbr,i)[4])return 1;return 0; }
static void rows(void)
{
    put("Partition Status   Type  Start  End Size\r\n");
    for(unsigned i=0;i<4;i++) {
        uint8_t *p=entry(mbr,i);if(!p[4])continue;
        /* Columns: genuine DOS 3.30 (tests/dos33-screens/CREATEXT.TXT). */
        char b[43];for(unsigned j=0;j<40;j++)b[j]=' ';
        b[40]='\r';b[41]='\n';b[42]=0;
        /* q45q / audit L028: the letter DOS actually mounts the entry as,
         * per DEC-18 (C = 80h primary 1, D = 80h primary 2), never a fixed
         * C: for every DOS row. MS-DOS UG p295 shows the letter column. */
        char l=0;
        if(io->letter)l=io->letter(drive,i+1);
        if(dos(p[4]) && l){b[1]=l;b[2]=':';}
        b[4]=(char)('1'+i);if(p[0]==0x80)b[13]='A';
        const char *type=dos(p[4])?"PRI DOS":p[4]==5?"EXT DOS":"non DOS";
        for(unsigned j=0;j<7;j++)b[17+j]=type[j];
        /* The controller and drive map use LBA with fixed geometry.
         * The MBR's stored CHS bytes may come from another geometry. */
        uint32_t start=r32(p+8),length=r32(p+12);
        if(length && start<sectors && length<=sectors-start){
            unsigned a=display_cylinder(start),z=display_cylinder(start+length-1);
            rownum(b,29,a);rownum(b,34,z);rownum(b,39,z-a+1);
        }
        put(b);
    }
    put("\r\n");
}
static void table(void)
{
    rows();put("Total disk space is ");number(display_cylinder(sectors-1)+1);put(" cylinders.\r\n\r\n");
}
/* Raw console reads, default values accepted with Return; ESC aborts any menu.
 * MS-DOS UG p287. Echo here because AH07 deliberately does not echo. */
static int line(char out[9])
{
    unsigned n=0;
    for(;;) {
        int c=io->get();if(c<0 || c==27)return -1;
        if(c=='\r' || c=='\n'){out[n]=0;put("\r\n");return (int)n;}
        if(c==8 && n){n--;put("\b \b");}
        else if(c>=32 && c<127 && n<8) {
            out[n++]=(char)c;char s[2]={(char)c,0};put(s);
        }
    }
}
static int choice(unsigned def)
{
    char b[9];int n=line(b);if(n<0)return -1;
    if(!n)return (int)def;
    unsigned v=0;for(int i=0;i<n;i++){if(b[i]<'0'||b[i]>'9')return 0;v=v*10+(unsigned)(b[i]-'0');}
    return (int)v;
}
static int yes(int def)
{ char b[9];int n=line(b);return n<0?-1:!n?def:b[0]=='y'||b[0]=='Y'; }
static void waitesc(void){while(io->get()!=27){} }
static void system_disk(void){put("Cannot use FDISK on the system disk\r\n");}
static int save(void){
    /* The operator's refusal: nothing is written to the system disk. */
    if(drive==io->loaded_drive){system_disk();return -1;}
    /* GM2: a mounted FAT16 extent cannot be removed, reassigned, or have
     * its partition metadata altered. Preserve the complete MBR on refusal. */
    for(unsigned i=0;i<4;i++) {
        char l=io->protected_letter?io->protected_letter(drive,i+1):0;
        if(!l)continue;
        for(unsigned j=0;j<16;j++)if(entry(mbr,i)[j]!=entry(original,i)[j]) {
            const char *p=MSG_DOS_0008;
            while(*p){char b[2]={*p++,0};if(b[0]=='%'&&*p=='c'){p++;b[0]=l;}put(b);}
            put("\r\n");return -1;
        }
    }
    return io->write(drive,mbr);
}
int fdisk_run(const fdisk_io *ops)
{
    io=ops;drive=0x80;int changed=0;
    for(;;) {
        sectors=io->capacity(drive);
        if(!sectors || io->read(drive,mbr))return 1;
        for(unsigned i=0;i<512;i++)original[i]=mbr[i];
        /* Wording of the menus: tests/compat33-restart/MENU.TXT and
         * tests/dos33-screens, genuine DOS 3.30. */
        heading("FDISK Options");
        put("Choose one of the following:\r\n\r\n"
            "    1. Create DOS partition\r\n"
            "    2. Change Active Partition\r\n"
            "    3. Delete DOS partition\r\n"
            "    4. Display Partition Information\r\n");
        int second=io->capacity(0x81)!=0;
        if(second)put("    5. Select Next Fixed Disk Drive\r\n");
        put("\r\nEnter choice: [1]\r\n\r\nPress ESC to return to DOS\r\n");
        int c=choice(1);
        if(c<0) {
            if(changed) {
                /* Genuine DOS 3.30 restart lines (tests/compat33-restart)
                 * less its floppy instruction: A: is ATA data here. */
                put("\r\nSystem will now restart\r\n\r\nPress any key when ready . . .\r\n");
                io->get();
                if(io->restart)io->restart();
            }
            return 0;
        }
        if(c==5 && second){drive=drive==0x80?0x81:0x80;continue;}
        if(c==4) {
            heading("Display Partition Information");
            if(partitions())table();else put("No partitions defined\r\n\r\n");
            options();waitesc();continue;
        }
        /* The operator's refusal protects the system disk (initech-136z5):
         * its menu and partition data show, as DOS 3.30's do, and the
         * options that would change it stop at their heading
         * (initech-q0kg7, operator 2026-12-06). */
        if(drive==io->loaded_drive && c>=1 && c<=3) {
            heading(c==1?"Create DOS Partition":c==2?"Change Active Partition":"Delete DOS Partition");
            system_disk();options();waitesc();continue;
        }
        if(c==2) {
            heading("Change Active Partition");
            if(!partitions()){put("No partitions to make active.\r\n");options();waitesc();continue;}
            table();
            put("Enter the number of the partition you\r\nwant to make active..................: [1]\r\n");options();
            int n=choice(1);if(n<0)continue;
            if(!fdisk_active(mbr,(unsigned)n)){if(save())return 1;changed=1;}
            options();waitesc();continue;
        }
        if(c==3) {
            heading("Delete DOS Partition");
            if(!partitions()){put("No partitions to delete.\r\n");options();waitesc();continue;}
            int extended=0;
            for(unsigned i=0;i<4;i++)if(entry(mbr,i)[4]==5)extended=1;
            int maximum=extended ? 3 : 2;
            put("    1. Delete Primary DOS Partition\r\n    2. Delete Extended DOS Partition\r\n");
            if(extended)put("    3. Delete Logical DOS Drive(s) in\r\n       the Extended DOS Partition\r\n");
            put("\r\nEnter choice: [ ]\r\n");options();
            /* DOS 3.30 primary-only Delete capture: an invalid choice
             * leaves the submenu active so the next key can choose again. */
            int partition;
            for (;;) {
                partition=choice(0);
                if(partition<0 || (partition>=1 && partition<=maximum))break;
                number((unsigned)partition);
                put(" is not a choice. Please enter 1-");
                number((unsigned)maximum);
                put(".\r\nEnter choice: [ ]\r\n");
            }
            if(partition==2){
                heading("Delete Extended DOS Partition");
                if(extended)table();else rows();
                put(extended?"Extended DOS partitions are not supported.\r\n":
                             "No Extended DOS partition to delete.\r\n");
                options();waitesc();continue;
            }
            if(partition==3){
                put("Extended DOS partitions are not supported.\r\n");
                options();waitesc();continue;
            }
            if(partition!=1)continue;
            heading("Delete Primary DOS Partition");table();
            put("Warning! Data in Primary DOS\r\npartition will be lost. Do you wish\r\nto continue.........................?  [N]\r\n\r\n");options();
            int y=yes(0);if(y<0)continue;
            uint8_t before[64];for(unsigned i=0;i<64;i++)before[i]=mbr[446+i];
            /* Pass No to the mutation-proven edit primitive as well. */
            if(!fdisk_delete(mbr,y)) {
                int altered=0;
                for(unsigned i=0;i<64;i++)if(before[i]!=mbr[446+i])altered=1;
                if(altered){if(save())return 1;changed=1;}
            }
            options();waitesc();continue;
        }
        if(c==1) {
            heading("Create DOS Partition");
            put("    1. Create Primary DOS partition\r\n    2. Create Extended DOS partition\r\n\r\nEnter choice: [1]\r\n");options();
            int partition=choice(1);
            if(partition==2){
                heading("Create Extended DOS Partition");
                unsigned first=0,available=0;
                if(gap(mbr,sectors,&first,&available)) {
                    rows();put("No space to create a DOS partition.\r\n");
                } else {
                    table();put("Extended DOS partitions are not supported.\r\n");
                }
                options();waitesc();continue;
            }
            if(partition!=1)continue;
            heading("Create Primary DOS Partition");
            int exists=0;for(unsigned i=0;i<4;i++)if(dos(entry(mbr,i)[4]))exists=1;
            if(exists){put("Primary DOS partition already exists\r\n");options();waitesc();continue;}
            put("Do you wish to use the maximum size\r\nfor a DOS partition and make the DOS\r\npartition active (Y/N).........? [Y]\r\n\r\n");options();
            int y=yes(1);if(y<0)continue;
            unsigned n=0;
            if(!y) {
                unsigned first=0,available=0;
                if(gap(mbr,sectors,&first,&available))continue;
                heading("Create Primary DOS Partition");table();
                put("Maximum space available for partition\r\nis ");number(available);put(" cylinders.\r\n\r\nEnter partition size............ [ ");number(available);put("]\r\n");options();
                int size=choice(available);if(size<=0)continue;n=(unsigned)size;
            }
            if(!fdisk_create(mbr,sectors,n,y)) {
                if(save())return 1;
                changed=1;
                if(y) {
                    put("\r\nSystem will now restart\r\n\r\nPress any key when ready . . .\r\n");
                    io->get();if(io->restart)io->restart();return 0;
                }
            }
            options();waitesc();
        }
    }
}
