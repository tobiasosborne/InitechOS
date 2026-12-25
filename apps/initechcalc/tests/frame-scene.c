/* The frame scene's own questions about booted screens (GOLDEN-MASTER item 3),
 * asked by factory/smoke-frame.sh; frame-pixels.c grades the still's places.
 * Every screen is a 640 x 480 P6. Boxes are half-open. Nothing here knows
 * FLAIR's or InitechCalc's drawing code: a question compares one screen with
 * another, or one part of a screen with another part.
 *
 *   same a b l t r b [dx dy]  box of a is, pixel for pixel, box + (dx,dy) of b
 *   panel a b l t r b         a and b differ only inside the box, and there by
 *                             at least a quarter of its area
 *   ink  a x y w h X Y        the dark ink of two boxes is one shape, not empty
 *   minus a l t r b           the box's dark ink is one bar: one row, 2 to 4 wide
 *   rules a l t r b gap       exactly two rows of the box are black across it,
 *                             gap apart (one row either way)
 *   corner a x y              a window's top left: the column x and the row y
 *                             are one colour for 60 pixels, unlike x-1 and y-1
 *                             (but for 4: another window's edge may meet it)
 *   blank a l t r b           no dark ink in the box
 *   labels a l t r b cx cy s1 s2 ...
 *                             the box's separate white labels, clockwise from 12
 *                             o'clock about (cx,cy), read s1% s2% ...: as many
 *                             labels as strings, one percent sign in all, and
 *                             two digits have one shape exactly when they are
 *                             the same digit. No strike is consulted
 * The menu-bar clock (x >= 520, y < 20) is left out of same and panel. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
enum { W=640, H=480 };
static unsigned char a[H][W][3], b[H][W][3];
static int n[8];
static int load(const char *path, unsigned char (*to)[W][3])
{
    unsigned w,h,m; char magic[3]; FILE *f=fopen(path,"rb");
    int ok=f&&fscanf(f,"%2s %u %u %u",magic,&w,&h,&m)==4&&!strcmp(magic,"P6")&&w==W&&h==H&&m==255&&fgetc(f)!=EOF&&fread(to,1,sizeof a,f)==sizeof a;
    if(f) fclose(f);
    if(!ok) { fprintf(stderr,"frame-scene: not a 640x480 P6: %s\n",path); exit(2); }
    return 1;
}
static int in(int x,int y) { return x>=0&&x<W&&y>=0&&y<H; }
static int clock_at(int x,int y) { return x>=520&&y<20; }
static int dark(int x,int y) { return in(x,y)&&a[y][x][0]<20&&a[y][x][1]<20&&a[y][x][2]<20; }
static int white(int x,int y) { return in(x,y)&&a[y][x][0]>250&&a[y][x][1]>250&&a[y][x][2]>250; }
static int like(int x,int y,int X,int Y) { return in(x,y)&&in(X,Y)&&!memcmp(a[y][x],a[Y][X],3); }
static int verdict(int ok,char **v,const char *why,int got)
{
    if(!ok) printf("FAIL frame scene: %s: %s (%d) at %s\n",v[1],why,got,v[2]);
    return !ok;
}
/* A label is the white ink within 6 pixels of ink already found: o is its
 * left, top, right and bottom, the last two inclusive. */
static unsigned char seen[H][W];
static void label(int x,int y,int *o)
{
    if(!white(x,y)||seen[y][x]||x<n[0]||x>=n[2]||y<n[1]||y>=n[3]) return;
    seen[y][x]=1;
    if(x<o[0]) o[0]=x;
    if(y<o[1]) o[1]=y;
    if(x>o[2]) o[2]=x;
    if(y>o[3]) o[3]=y;
    for(int dy=-6;dy<=6;dy++) for(int dx=-6;dx<=6;dx++) label(x+dx,y+dy,o);
}
/* The chart's face is set 8 pixels a digit; the percent sign is 7 wide and
 * ends the label. Cell 0 is the percent sign, cell k the k-th digit from the
 * right; all stand on the label's last row, 9 high. */
static int cells_differ(const int *p,int k,const int *q,int m)
{
    int bad=0, px=p[2]-6-8*k, qx=q[2]-6-8*m;
    for(int dy=0;dy<9;dy++) for(int dx=0;dx<7;dx++) bad+=white(px+dx,p[3]-dy)!=white(qx+dx,q[3]-dy);
    return bad;
}
int main(int c,char **v)
{
    if(c<4) return 2;
    int two=!strcmp(v[1],"same")||!strcmp(v[1],"panel"), first=two?4:3, bad=0;
    load(v[2],a); if(two) load(v[3],b);
    for(int i=0;i<8&&first+i<c;i++) n[i]=atoi(v[first+i]);
    int args=c-first;
    if(!strcmp(v[1],"same")&&(args==4||args==6)) {
        for(int y=n[1];y<n[3];y++) for(int x=n[0];x<n[2];x++) {
            int X=x+n[4], Y=y+n[5];
            if(clock_at(x,y)||clock_at(X,Y)) continue;
            bad+=!in(x,y)||!in(X,Y)||memcmp(a[y][x],b[Y][X],3);
        }
        return verdict(!bad,v,"pixels differ",bad);
    }
    if(!strcmp(v[1],"panel")&&args==4) {
        int inside=0;
        for(int y=0;y<H;y++) for(int x=0;x<W;x++) if(!clock_at(x,y)&&memcmp(a[y][x],b[y][x],3)) {
            if(x>=n[0]&&x<n[2]&&y>=n[1]&&y<n[3]) inside++; else bad++;
        }
        return verdict(!bad,v,"pixels differ outside the box",bad)|
               verdict(4*inside>=(n[2]-n[0])*(n[3]-n[1]),v,"too little changed inside the box",inside);
    }
    if(!strcmp(v[1],"ink")&&args==6) {
        int ink=0;
        for(int y=0;y<n[3];y++) for(int x=0;x<n[2];x++) {
            int p=dark(n[0]+x,n[1]+y); ink+=p; bad+=p!=dark(n[4]+x,n[5]+y);
        }
        return verdict(ink>0,v,"no ink",ink)|verdict(!bad,v,"the two shapes differ",bad);
    }
    if(!strcmp(v[1],"minus")&&args==4) {
        int l=W,r=-1,t=H,d=-1,ink=0;
        for(int y=n[1];y<n[3];y++) for(int x=n[0];x<n[2];x++) if(dark(x,y)) {
            ink++; if(x<l) l=x;
            if(x>r) r=x;
            if(y<t) t=y;
            if(y>d) d=y;
        }
        return verdict(ink>=2&&ink<=4&&t==d&&r-l+1==ink,v,"not one minus sign, ink",ink);
    }
    if(!strcmp(v[1],"rules")&&args==5) {
        int row[H], rows=0;
        for(int y=n[1];y<n[3];y++) { int x=n[0]; while(x<n[2]&&dark(x,y)) x++; if(x==n[2]) row[rows++]=y; }
        return verdict(rows==2,v,"want two full rules, found",rows)||
               verdict(abs(row[1]-row[0]-n[4])<=1,v,"the rules' distance",row[1]-row[0]);
    }
    if(!strcmp(v[1],"corner")&&args==2) {
        int x=n[0], y=n[1];
        for(int k=0;k<60;k++) bad+=!like(x,y+k,x,y)+!like(x+k,y,x,y)+like(x-1,y+k,x,y)+like(x+k,y-1,x,y);
        return verdict(bad<=4,v,"no window corner",bad);   /* another window's rule may touch it */
    }
    if(!strcmp(v[1],"blank")&&args==4) {
        for(int y=n[1];y<n[3];y++) for(int x=n[0];x<n[2];x++) bad+=dark(x,y);
        return verdict(!bad,v,"dark pixels",bad);
    }
    if(!strcmp(v[1],"labels")&&args>6) {
        int o[8][4], count=0, want=args-6; char **say=v+first+6; double turn[8];
        for(int y=n[1];y<n[3];y++) for(int x=n[0];x<n[2];x++) if(white(x,y)&&!seen[y][x]) {
            int one[4]={W,H,-1,-1}; label(x,y,one);
            if(count==8) return verdict(0,v,"too many labels",count);
            double t=atan2((one[0]+one[2])/2.0-n[4],n[5]-(one[1]+one[3])/2.0); if(t<0) t+=8*atan(1);
            int k=count++;
            for(;k>0&&turn[k-1]>t;k--) { turn[k]=turn[k-1]; memcpy(o[k],o[k-1],sizeof *o); }
            turn[k]=t; memcpy(o[k],one,sizeof *o);
        }
        if(verdict(count==want,v,"labels found",count)) return 1;
        for(int i=0;i<count;i++) {
            int li=(int)strlen(say[i]);
            bad+=cells_differ(o[i],0,o[0],0)>0;
            bad+=abs(o[i][2]-o[i][0]+1-(7+8*li))>4;   /* as many digits as it should have */
            for(int j=0;j<=i;j++) for(int k=1;k<=li;k++) for(int m=1;m<=(int)strlen(say[j]);m++)
                bad+=(say[i][li-k]==say[j][strlen(say[j])-(size_t)m])!=!cells_differ(o[i],k,o[j],m);
        }
        return verdict(!bad,v,"the labels do not read as given, faults",bad);
    }
    fprintf(stderr,"frame-scene: unknown question %s\n",v[1]); return 2;
}
