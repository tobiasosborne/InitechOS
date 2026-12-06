/* Journey frontend: consume meaningful serial progress within an idle budget,
 * while the driver's absolute overall deadline always bounds every wait. */
#include <time.h>
#include "emu/bochs_trace.h"
#include "emu/marker_match.h"
static char *read_file(const char *path, size_t *len);
/* End of the last accepted W marker in the transcript (emu/marker_match.h). */
static size_t journey_marker_consumed;
/* Session-wide progress cursor, distinct from marker matching (review F5):
 * a line any wait has already scanned can never renew the session again. */
static size_t journey_progress_scanned;
static void (*journey_idle)(void *);
static void *journey_context;
/* The session deadline renews on meaningful guest progress (journey_progress)
 * by DESKTOP_RENEW_MS (default 30000), never beyond a ceiling of three times
 * the configured budget, so a loaded host slows a run instead of failing it
 * while a stalled guest still fails at its idle budget or the ceiling. */
static long long *journey_deadline_ref, *journey_input_ref;
static long long journey_ceiling, journey_renew_ms = 30000;
static void journey_bind(long long *deadline, void *transport);
static long long journey_deadline_now(void) { return journey_deadline_ref ? *journey_deadline_ref : 0; }
static void journey_renew(long long now)
{
    if (!journey_deadline_ref || !*journey_deadline_ref) return;
    long long want = now + journey_renew_ms;
    if (want > journey_ceiling) want = journey_ceiling;
    if (want <= *journey_deadline_ref) return;
    *journey_deadline_ref = want;
    if (journey_input_ref) *journey_input_ref = want;
}
static long long mono_ms(void);
static void journey_rfb_pump(void *context);
static int journey_progress(const char *line)
{
    int what;
    if (sscanf(line,"FLAIR-EVT what=%d",&what)==1 ||
        sscanf(line,"TENANT-EVT what=%d",&what)==1)
        return what>=1 && what<=5;
    /* Initial painting and file operations can outlast input delivery.
     * Clock polling and clock-only redraw events are deliberately excluded. */
    const char *prefixes[]={"TENANT-GATE ","TENANT-SF ","TENANT-EXIT ",
        "FLAIR-DISPATCH ","FINDER-"};
    for(unsigned i=0;i<sizeof prefixes/sizeof prefixes[0];i++)
        if(!strncmp(line,prefixes[i],strlen(prefixes[i])))return 1;
    return 0;
}
static int journey_parse(const char *s, size_t n, BochsTraceStep *v)
{
    static int validated;
    if (!validated) {
        int ok;
        if(n>=2 && s[0]=='W') { memset(v,0,sizeof *v);v->kind=BX_WAIT;ok=1; }
        else ok=bochs_trace_parse(s,n,v);
        if(s[n]==0)validated=1;
        return ok;
    }
    if (n < 2 || s[0] != 'W') return bochs_trace_parse(s,n,v);
    if (n >= 160) return 0;
    char marker[160];memcpy(marker,s+1,n-1);marker[n-1]=0;
    size_t after=journey_marker_consumed;
    const char *path=getenv("DESKTOP_SERIAL");
    if(!path)return 0;
    long long idle_ms=10000;
    const char *limit=getenv("DESKTOP_WAIT_MS");
    if(limit) {
        char *end;unsigned long ms=strtoul(limit,&end,10);
        if(!*limit || *end || ms<20 || ms>3600000)return 0;
        idle_ms=(long long)ms;
    }
    struct timespec pause={0,20000000};
    long long start=mono_ms(), last_progress=start;
    size_t consumed=journey_progress_scanned;
    unsigned extensions=0;
    for(;;) {
        long long now=mono_ms();
        if(journey_deadline_now() && now>=journey_deadline_now()) {
            fprintf(stderr,"desktop: hard overall deadline expired waiting for W marker '%s' after byte %zu (waited %lldms)\n",marker,after,now-start);
            return 0;
        }
        if(now-last_progress>=idle_ms) {
            fprintf(stderr,"desktop: W marker '%s' after byte %zu missing: no meaningful serial/input progress for %lldms (waited %lldms; input stopped)\n",marker,after,idle_ms,now-start);
            return 0;
        }
        if(journey_idle)journey_idle(journey_context);
        now=mono_ms();
        /* Expiry is checked before accepting even a newly arrived marker. */
        if((journey_deadline_now() && now>=journey_deadline_now()) || now-last_progress>=idle_ms)
            continue;
        size_t len=0,end=0;char *txt=read_file(path,&len);
        int progress=0,seen=0;
        if(txt) {
            size_t complete=len;
            while(complete>0 && txt[complete-1]!='\n')complete--;
            if(complete<consumed || len<journey_marker_consumed) {
                free(txt);fputs("desktop: serial transcript shrank during a wait\n",stderr);return 0;
            }
            for(size_t at=consumed;at<complete;) {
                char line[4096];size_t k=0;
                while(at<complete && txt[at]!='\n') {if(k<sizeof line-1)line[k++]=txt[at];at++;}
                line[k]=0;at++;
                if(journey_progress(line))progress=1;
            }
            consumed=complete;journey_progress_scanned=complete;
            seen=marker_token_after(txt,len,journey_marker_consumed,marker,&end);
            free(txt);
        }
        if(seen) {
            /* An on-time ordered marker is guest progress too (initech-
             * 8vw8a): a Turbo case's completion line renews the session
             * like a painting line, within the same ceiling. Expiry was
             * checked above, so a marker at or after it never renews. */
            journey_marker_consumed=end;
            journey_renew(now);
            if(extensions)fprintf(stderr,"desktop: W marker '%s' reached after %lldms; progress renewals=%u\n",marker,now-start,extensions);
            memset(v,0,sizeof *v);v->kind=BX_WAIT;return 1;
        }
        if(progress) {last_progress=now;extensions++;journey_renew(now);}
        nanosleep(&pause,0);
    }
}
/* The plain loop's --renew-ms uses the journey's own progress rule and the
 * same session-wide cursor, so heartbeats never renew and no line counts
 * twice (review F5). It runs after the trace too, while the guest finishes. */
static int journey_serial_progress(const char *path, off_t *unused)
{
    size_t len=0;char *txt=read_file(path,&len);int progress=0;
    (void)unused;
    if(!txt)return 0;
    size_t complete=len;
    while(complete>0 && txt[complete-1]!='\n')complete--;
    for(size_t at=journey_progress_scanned;at<complete;) {
        char line[4096];size_t k=0;
        while(at<complete && txt[at]!='\n') {if(k<sizeof line-1)line[k++]=txt[at];at++;}
        line[k]=0;at++;
        if(journey_progress(line))progress=1;
    }
    if(complete>journey_progress_scanned)journey_progress_scanned=complete;
    free(txt);
    return progress;
}
/* initech-dcc1s: under load the Bochs desktop replay lost pointer packets
 * that were queued behind one another (captured twice: the corner-sync walk
 * 639,479 -> 539,379 -> 439,340 -> 420,340 never applied its second
 * (-100,-100)), and every later click landed off by the lost motion. Once the
 * model is synchronised, each packet now waits until FLAIR's latest
 * FLAIR-CURSOR line (flair/desktop/input.c) names the model's position, so
 * one packet is in flight at a time and a click is sent only at a position
 * the guest has reported. A guest still working through queued keys reports
 * late, and the wait renews on its progress like a W wait. */
static int journey_cursor_last(const char *txt, size_t complete, int *x, int *y)
{
    static const char tag[]="FLAIR-CURSOR x=";
    size_t n=sizeof tag-1;
    for(size_t at=complete;at>0;) {
        size_t start=at-1;
        while(start>0 && txt[start-1]!='\n')start--;
        if(at-start>n && !memcmp(txt+start,tag,n)) {
            char line[64];size_t k=at-start<sizeof line-1?at-start:sizeof line-1;
            memcpy(line,txt+start,k);line[k]=0;
            return sscanf(line,"FLAIR-CURSOR x=%d y=%d",x,y)==2;
        }
        at=start;
    }
    return 0;
}
static int journey_pointer_settle(void *transport, BochsTracePointer *p);
#define BOCHS_TRACE_POINTER_SETTLE(transport, pointer) journey_pointer_settle((transport), (pointer))
#define BOCHS_SERIAL_PROGRESS(path, seen) journey_serial_progress((path), (seen))
#define BOCHS_TRACE_TAP_KEYS 1
#define bochs_trace_parse journey_parse
#define BOCHS_TRACE_BIND_IDLE(transport) journey_bind(&deadline, (transport))
#include "emu/bochs.c"
#include "emu/bochs_main.c"
static void journey_rfb_pump(void *context) { rfb_pump(context); }
static int journey_pointer_settle(void *transport, BochsTracePointer *p)
{
    RfbShadow *r=transport;
    const char *path=getenv("DESKTOP_SERIAL");
    if(!path) {fputs("desktop: pointer replay needs DESKTOP_SERIAL\n",stderr);return 0;}
    long long idle_ms=10000;
    const char *limit=getenv("DESKTOP_WAIT_MS");
    if(limit) {
        char *end;unsigned long ms=strtoul(limit,&end,10);
        if(*limit && !*end && ms>=20 && ms<=3600000)idle_ms=(long long)ms;
    }
    struct timespec pause={0,2000000};
    long long start=mono_ms(), last_progress=start;
    int gx=-1, gy=-1;
    for(;;) {
        long long now=mono_ms();
        if((journey_deadline_now() && now>=journey_deadline_now()) || now-last_progress>=idle_ms) {
            fprintf(stderr,"desktop: guest cursor at (%d,%d), replay wants (%d,%d): no progress for %lldms (waited %lldms; input stopped)\n",gx,gy,p->x,p->y,now-last_progress,now-start);
            return 0;
        }
        rfb_pump(r);
        if(r->err[0])return 0;
        size_t len=0;char *txt=read_file(path,&len);
        if(txt) {
            size_t complete=len;
            while(complete>0 && txt[complete-1]!='\n')complete--;
            int x,y;
            if(journey_cursor_last(txt,complete,&x,&y) && (x!=gx || y!=gy)) {
                gx=x;gy=y;last_progress=now;
            }
            free(txt);
        }
        if(journey_serial_progress(path,0)) {last_progress=now;journey_renew(now);}
        if(gx==p->x && gy==p->y)return 1;
        nanosleep(&pause,0);
    }
}

static void journey_bind(long long *deadline, void *transport)
{
    RfbShadow *r = transport;
    journey_idle = journey_rfb_pump; journey_context = transport;
    if (journey_deadline_ref != deadline) {
        long long budget = *deadline - mono_ms();
        const char *renew = getenv("DESKTOP_RENEW_MS");
        journey_deadline_ref = deadline;
        journey_ceiling = *deadline + 2 * (budget > 0 ? budget : 0);
        if (renew && *renew) {
            char *end; unsigned long ms = strtoul(renew, &end, 10);
            if (!*end && ms <= 3600000) journey_renew_ms = (long long)ms;
        }
    }
    journey_input_ref = r ? &r->input_deadline : 0;
}
