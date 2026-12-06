/* Independent virtual-clock serial producer exercises the real journey wait. */
static long long clock_ms;
#define clock_gettime wait_clock_gettime
#define nanosleep wait_nanosleep
#define main desktop_driver_main
#include "desktop-bochs.c"
#undef main
#undef nanosleep
#undef clock_gettime
int wait_clock_gettime(clockid_t id,struct timespec *ts)
{
    (void)id;ts->tv_sec=clock_ms/1000;ts->tv_nsec=clock_ms%1000*1000000;return 0;
}
int wait_nanosleep(const struct timespec *ts,struct timespec *rest)
{
    (void)rest;clock_ms+=ts->tv_sec*1000+ts->tv_nsec/1000000;return 0;
}
static FILE *serial;
static long long next_progress, marker_at;
static const char *marker, *activity;
static int published;
static void produce(void *unused)
{
    (void)unused;
    while(activity && clock_ms>=next_progress) {
        fputs(activity,serial);next_progress+=1000;
    }
    if(!published && clock_ms>=marker_at) {fprintf(serial,"%s\n",marker);published=1;}
    fflush(serial);
}
static int run(const char *name,const char *progress,long long at,long long hard,int want,long long elapsed)
{
    clock_ms=0;next_progress=1000;marker_at=at;marker=name;activity=progress;published=0;
    if(ftruncate(fileno(serial),0)||fseek(serial,0,SEEK_SET))return 1;
    journey_marker_consumed=0; /* each scenario is a fresh session transcript */
    journey_progress_scanned=0;
    long long deadline=hard;
    journey_deadline_ref=0; /* a new session: its ceiling comes from this deadline */
    BOCHS_TRACE_BIND_IDLE(NULL); /* Same binding as bochs_run, virtual transport. */
    journey_idle=produce;journey_context=NULL;
    char token[160];snprintf(token,sizeof token,"W%s",name);
    BochsTraceStep step;
    int ok=journey_parse(token,strlen(token),&step);
    if(ok!=want || clock_ms!=elapsed) {
        fprintf(stderr,"FAIL desktop wait: %s result=%d elapsed=%lld expected=%d/%lld\n",name,ok,clock_ms,want,elapsed);
        return 1;
    }
    printf("ok desktop wait: %s result=%d elapsed=%lld\n",name,ok,clock_ms);return 0;
}
int main(void)
{
    unsetenv("DESKTOP_WAIT_MS");
    BochsTraceStep step;
    if(!journey_parse("kret",4,&step))return 2; /* complete preflight */
    char path[]="/tmp/initech-desktop-wait.XXXXXX";
    int fd=mkstemp(path);if(fd<0)return 2;
    serial=fdopen(fd,"w+");if(!serial)return 2;
    setenv("DESKTOP_SERIAL",path,1);
    const char *input="FLAIR-EVT what=3 where=112,102 msg=00001e61\n";
    int bad=0;
    {
        /* Review F5: a wait renews the session only on output no earlier
         * wait has scanned. The first wait accepts its dispatch marker at
         * 1 s; the guest then hangs and the next wait starts at 9 s with no
         * fresh output, so the deadline the on-time marker set (1 s + 30 s,
         * initech-8vw8a) stands. Without the session cursor it rescanned the
         * consumed dispatch line and renewed to the 36 s ceiling. */
        setenv("DESKTOP_WAIT_MS","60000",1);
        clock_ms=0;next_progress=1000;marker_at=1000;marker="FLAIR-DISPATCH app=WORD";
        activity=NULL;published=0;journey_marker_consumed=0;journey_deadline_ref=0;
        long long deadline=12000;
        BOCHS_TRACE_BIND_IDLE(NULL);
        journey_idle=produce;journey_context=NULL;
        int first=journey_parse("WFLAIR-DISPATCH app=WORD",24,&step);
        clock_ms=9000;journey_idle=NULL;
        int second=journey_parse("Wmissing",8,&step);
        if(!first || second || deadline!=31000 || clock_ms!=31000) {
            fprintf(stderr,"FAIL desktop wait: stale-history first=%d second=%d deadline=%lld elapsed=%lld expected=1/0/31000/31000\n",
                    first,second,deadline,clock_ms);
            bad=1;
        } else printf("ok desktop wait: stale-history deadline=%lld\n",deadline);
        unsetenv("DESKTOP_WAIT_MS");
    }
    {
        /* The plain loop's --renew-ms rule after the trace (bochs.c
         * BOCHS_SERIAL_PROGRESS): heartbeats never count, a painting line
         * counts once, and the cursor is the session's own. */
        if(ftruncate(fileno(serial),0)||fseek(serial,0,SEEK_SET))return 2;
        journey_progress_scanned=0;
        fputs("FLAIR-CLOCK-POLL\nFLAIR-CLOCK 9:00 am\nFLAIR-EVT what=6\n",serial);fflush(serial);
        int clock=journey_serial_progress(path,0);
        fputs("TENANT-GATE ax=0x0031 win=1 l=0 t=0 r=10 b=10 c=0 -> 0\nTENANT-GA",serial);fflush(serial);
        int paint=journey_serial_progress(path,0);
        int again=journey_serial_progress(path,0);
        if(clock||!paint||again) {
            fprintf(stderr,"FAIL desktop wait: plain-loop progress clock=%d paint=%d again=%d expected 0/1/0\n",clock,paint,again);
            bad=1;
        } else puts("ok desktop wait: plain-loop progress ignores heartbeats, counts a line once");
        if(ftruncate(fileno(serial),0)||fseek(serial,0,SEEK_SET))return 2;
        journey_progress_scanned=0;
    }
    {
        /* initech-8vw8a: an ordered W marker that arrives on time is guest
         * progress, so it renews the session like a painting line. With no
         * other output the 12 s session's first marker arrives at 5 s
         * (deadline to 35 s) and the next at 20 s is still in time. A
         * marker that arrives at the expiry instant is still rejected. */
        setenv("DESKTOP_WAIT_MS","60000",1);
        if(ftruncate(fileno(serial),0)||fseek(serial,0,SEEK_SET))return 2;
        clock_ms=0;marker_at=5000;marker="P001";activity=NULL;published=0;
        journey_marker_consumed=0;journey_progress_scanned=0;journey_deadline_ref=0;
        long long deadline=12000;
        BOCHS_TRACE_BIND_IDLE(NULL);
        journey_idle=produce;journey_context=NULL;
        int first=journey_parse("WP001",5,&step);
        long long renewed=deadline;
        marker_at=20000;marker="P002";published=0;
        int second=journey_parse("WP002",5,&step);
        if(!first || renewed!=35000 || !second || clock_ms!=20000) {
            fprintf(stderr,"FAIL desktop wait: marker renewal first=%d deadline=%lld second=%d elapsed=%lld expected 1/35000/1/20000\n",
                    first,renewed,second,clock_ms);
            bad=1;
        } else printf("ok desktop wait: marker renewal deadline=%lld\n",renewed);
        bad|=run("at-expiry",NULL,12000,12000,0,12000);
        unsetenv("DESKTOP_WAIT_MS");
    }
    bad|=run("slow-input",input,15000,60000,1,15000);
    bad|=run("missing",NULL,999999,60000,0,10000);
    bad|=run("clock-only","FLAIR-CLOCK-POLL\nFLAIR-CLOCK 9:00 am\nFLAIR-EVT what=6\n",999999,60000,0,10000);
    /* Progress renews the 12 s session deadline by 30 s, up to 3 x 12 s. */
    bad|=run("boundary",input,12000,12000,1,12000);
    bad|=run("late",input,14000,12000,1,14000);
    bad|=run("ceiling",input,50000,12000,0,36000);
    /* Without progress the session deadline is not renewed. */
    setenv("DESKTOP_WAIT_MS","60000",1);
    bad|=run("silent",NULL,50000,12000,0,12000);
    unsetenv("DESKTOP_WAIT_MS");
    bad|=run("painting","TENANT-GATE ax=0x0031 win=1 l=0 t=0 r=100 b=100\n",18000,60000,1,18000);
    bad|=run("repeated",input,0,60000,1,0);
    /* Do not clear the transcript: occurrence2 must wait for fresh evidence. */
    marker_at=12000;published=0;activity=input;next_progress=1000;
    int ok=journey_parse("Wrepeated",9,&step);
    if(!ok || clock_ms!=12000) {puts("FAIL desktop wait: repeated occurrence reused/stopped early");bad=1;}
    fclose(serial);unlink(path);
    return bad;
}
