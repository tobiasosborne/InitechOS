/* Authored safety policy: README.md's operator failed-save ruling;
 * GM3/GM4; CREATE_NEW ownership: sdk/include/toolbox_gate.h Sec 10b.
 * Run the real tenant over sdk/host. The shell independently compares the
 * exported disk files with its pre-save snapshot, never Calc serialization.
 * FILE COPY completion is a fixture of its owner's stage/commit contract;
 * this suite checks Calc's routing, ownership, handles and error handling. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tbx_host.h"
#include "host_windows.h"

static const char *open_fault;
static int copy_rejected;
static unsigned reserve_calls, copy_calls;
static int32_t fault_open(const char *path, uint32_t mode)
{
    if(open_fault && !strcmp(path,open_fault)) {
        open_fault=0;
        return TBX_ERR_DOS(5);
    }
    return tbx_file_open(path,mode);
}
static int32_t count_reserve(const char *path)
{
    reserve_calls++;
    return tbx_file_create_new(path);
}
static int32_t fault_copy(const char *caption, const char *src, const char *dst)
{
    copy_calls++;
    if(copy_rejected) return TBX_ERR_BUSY;
    return tbx_file_copy(caption,src,dst);
}
/* Windows report the content rect of the bounds they were opened with
 * (FLAIR's insets, tests/host_windows.h), so an undisturbed save
 * writes the positions it read. */
static int32_t fake_origin(int32_t w)
{
    if(w<1||w>tbx_host.nwindows) return TBX_ERR_BADARG;
    return (int32_t)(((uint32_t)(uint16_t)(tbx_host.windows[w-1].t+22)<<16)|(uint16_t)(tbx_host.windows[w-1].l+6));
}
static int32_t fake_size(int32_t w)
{
    if(w<1||w>tbx_host.nwindows) return TBX_ERR_BADARG;
    return (int32_t)(((uint32_t)(uint16_t)(tbx_host.windows[w-1].b-tbx_host.windows[w-1].t-host_inset_h(w))<<16)|(uint16_t)(tbx_host.windows[w-1].r-tbx_host.windows[w-1].l-host_inset_w(w)));
}
#define tbx_file_open fault_open
#define tbx_file_create_new count_reserve
#define tbx_file_copy fault_copy
#define tbx_content_origin fake_origin
#define tbx_content_size fake_size
#include "../calc.c"
#undef tbx_file_open
#undef tbx_file_create_new
#undef tbx_file_copy
#undef tbx_content_origin
#undef tbx_content_size

static unsigned checks, failures;
#define CHECK(c,s) do { checks++; if(!(c)) { failures++; fprintf(stderr,"FAIL save safety: %s\n",s); } } while(0)
static void event(int32_t what, int32_t message)
{
    tbx_event_t e={what,message,0,0,0,0};
    if(!tbx_host_push_event(&e))exit(2);
    (void)tbx_host_dispatch(tbx_app_event);
}
static unsigned handles(void)
{
    unsigned n=0;
    for(unsigned i=0;i<TBX_HOST_HANDLES;i++) n+=!!tbx_host.handles[i].used;
    return n;
}
static unsigned calls(const char *name)
{
    unsigned n=0;
    for(unsigned i=0;i<tbx_host.nops;i++) n+=!strcmp(tbx_host.ops[i].name,name);
    return n;
}
static void complete(int32_t result)
{
    if(result>=0) {
        const tbx_host_file_t *f=tbx_host_file(tbx_host.copy_src);
        CHECK(f!=0,"FILE COPY has a readable source");
        if(f) CHECK(tbx_host_put_file(tbx_host.copy_dst,f->data,f->size),"FILE COPY success fixture");
    }
    event(TBX_EVT_FILECOPY,result);
}
/* A stage FILE COPY used whose cleanup DELETE DOS refuses (initech-zev40,
 * initech-40kpb). Once the Save is over the file is no longer provably
 * Calc's: the user may move, delete or replace it through the Finder, and a
 * later session cannot know it at all. So Calc must name it to the user,
 * never delete it later, and later saves must still find a stage.
 *   cleanup-replaced: a cancelled copy leaves APPS\TABLES.TMP; the user puts
 *     an unrelated file of that name; the next Save must leave it alone.
 *   cleanup-refused: Quit > Save lands but its stage stays (one session of a
 *     sequence run by save-safety.sh over the same disk).
 *   after-leftovers: a later session, no fault, types 74 and saves. */
static const char replacement[]="Unrelated user file\000\377\r\n";
static int cleanup_scenario(const char *scenario,const char *disk)
{
    int replaced=!strcmp(scenario,"cleanup-replaced"), later=!strcmp(scenario,"after-leftovers");
    tbx_host_reset();
    CHECK(tbx_host_import(disk),"import independent on-disk fixture");
    CHECK(tbx_app_main()==0&&tbx_host.alerts==0,"Calc launches on the saved tables");
    event(keyDown,'7'); event(keyDown,later?'4':'3'); event(keyDown,'\r');
    if(replaced) event(TBX_EVT_MENU,TBX_MENU_WORD(129,1));
    else { event(TBX_EVT_MENU,TBX_MENU_WORD(129,2)); event(TBX_EVT_ALERT,TBX_ALERT_DEFAULT); }
    CHECK(g_ask==ASK_REPLACE,"existing destination asks before replacement");
    event(TBX_EVT_ALERT,TBX_ALERT_DEFAULT);
    CHECK(copy_calls==1&&g_copying,"the stage goes through FILE COPY");
    if(later) {
        complete(0);
        CHECK(!g_dirty&&tbx_host.exit_calls==1,"a later session saves and quits although earlier stages remain");
    } else {
        static char stage_name[TBX_FILE_PATH_MAX]; int a=tbx_host.alerts;
        snprintf(stage_name,sizeof stage_name,"%s",tbx_host.copy_src);
        tbx_host.file_error[TBX_FILE_DELETE]=5;
        complete(replaced?TBX_ERR_CANCELLED:0);
        tbx_host.file_error[TBX_FILE_DELETE]=0;
        CHECK(tbx_host.alerts==a+1&&strstr(tbx_host.alert_text,"Temporary file remains")&&strstr(tbx_host.alert_text,stage_name),
              "a stage Calc cannot remove is named to the user");
        CHECK(!strstr(tbx_host.alert_text,"could not be saved"),
              "the cleanup notice reports the remaining temporary file");
        CHECK(tbx_host.exit_calls==0,"the session waits for the notice");
        event(TBX_EVT_ALERT,TBX_ALERT_DEFAULT);
        if(replaced) {
            CHECK(g_dirty&&tbx_host.exit_calls==0,"a cancelled copy keeps the work");
            /* The user, in the Finder, replaces the leftover with another file. */
            CHECK(tbx_host_put_file(stage_name,replacement,sizeof replacement-1),"the user's file takes the leftover's name");
            event(TBX_EVT_MENU,TBX_MENU_WORD(129,1));
            event(TBX_EVT_ALERT,TBX_ALERT_DEFAULT);
            CHECK(copy_calls==2&&g_copying&&strcmp(tbx_host.copy_src,stage_name),"the next Save stages under another name");
            complete(0);
            CHECK(!g_dirty&&tbx_host.alerts==a+2&&strstr(tbx_host.alert_text,"replace"),"the next Save lands without complaint (its one alert is the replace question)");
        } else CHECK(!g_dirty&&tbx_host.exit_calls==1,"the landed Save quits once the notice is dismissed");
    }
    CHECK(handles()==0&&!g_staged&&!g_copying,"no handle, stage or copy left");
    CHECK(tbx_host_export(disk),"export disk for independent shell readback");
    printf("test_calc_save_safety: %u checks, %u failures (%s)\n",checks,failures,scenario);
    return failures?1:0;
}
int main(int argc, char **argv)
{
    (void)count_reserve; /* Also compile against the pre-CREATE_NEW tenant. */
    if(argc!=3) return 2;
    const char *scenario=argv[1];
    if(!strncmp(scenario,"cleanup-",8)||!strcmp(scenario,"after-leftovers")) return cleanup_scenario(scenario,argv[2]);
    int probe=!strcmp(scenario,"destination-open-error") || !strcmp(scenario,"destination-close-error");
    int cancel=!strcmp(scenario,"replace-no");
    int copy_cancel=!strcmp(scenario,"copy-cancel");
    int copy_busy=!strcmp(scenario,"copy-busy");
    int copy_error=!strcmp(scenario,"copy-error") || copy_cancel || copy_busy;
    int success=!strcmp(scenario,"stage-open-error") || !strcmp(scenario,"collision") || !strcmp(scenario,"all-collisions");
    tbx_host_reset();
    CHECK(tbx_host_import(argv[2]),"import independent on-disk fixture");
    CHECK(tbx_app_main()==0&&tbx_host.alerts==0,"Calc launches on the saved tables");
    event(keyDown,'7'); event(keyDown,'3'); event(keyDown,'\r');
    /* Enter through Quit > Save so failures also prove that unsaved work
     * remains open instead of fulfilling a stale deferred Quit. */
    event(TBX_EVT_MENU,TBX_MENU_WORD(129,2));
    if(!strcmp(scenario,"destination-open-error")) open_fault="APPS\\TABLES.TXT";
    if(!strcmp(scenario,"destination-close-error")) tbx_host.fail_close=1;
    event(TBX_EVT_ALERT,TBX_ALERT_DEFAULT);
    if(probe) {
        CHECK(copy_calls==0,"destination probe failure never starts FILE COPY");
        CHECK(g_ask==ASK_NOTICE && !g_quit_after_save,"destination probe error is reported and cancels deferred Quit");
    } else {
        CHECK(g_ask==ASK_REPLACE && copy_calls==0,"existing destination asks before replacement");
        if(!strcmp(scenario,"stage-open-error")) open_fault="APPS\\TABLES.TMP";
        if(!strcmp(scenario,"create-error")) tbx_host.file_error[TBX_FILE_CREATE_NEW]=5;
        if(!strcmp(scenario,"write-error")) tbx_host.file_error[TBX_FILE_WRITE]=5;
        if(!strcmp(scenario,"write-zero")) tbx_host.write_budget=0;
        if(!strcmp(scenario,"write-short")) tbx_host.write_budget=11;
        if(!strcmp(scenario,"stage-close-error")) tbx_host.fail_close=1;
        if(!strcmp(scenario,"copy-rejected")) copy_rejected=1;
        event(TBX_EVT_ALERT,cancel?TBX_ALERT_CANCEL:TBX_ALERT_DEFAULT);
        CHECK(handles()==0,"every acquired handle is closed, including failed writes");
        if(success || copy_error) {
            CHECK(copy_calls==1 && g_copying,"completed stage goes through FILE COPY");
            CHECK(!strcmp(tbx_host.copy_caption,"Saving tables to disk..."),"canon FILE COPY caption");
            CHECK(!strcmp(tbx_host.copy_src,!success?"APPS\\TABLES.TMP":!strcmp(scenario,"all-collisions")?"APPS\\TABL~10.TMP":"APPS\\TABLE~1.TMP"),
                  "copy uses exclusively owned stage, the next name in DOS order");
            int alerts=tbx_host.alerts;
            int32_t result=copy_cancel?TBX_ERR_CANCELLED:copy_busy?TBX_ERR_BUSY:
                           copy_error?TBX_ERR_DOS(39):0;
            complete(result);
            if(copy_cancel) CHECK(tbx_host.alerts==alerts && g_ask==ASK_NONE,
                                  "Cancel quietly returns to the edited worksheet");
            else if(copy_error) CHECK(tbx_host.alerts==alerts+1 && g_ask==ASK_NOTICE,
                                      "a failed or busy transfer reports a save failure");
        } else if(cancel) {
            CHECK(copy_calls==0 && reserve_calls==0,"declining replace creates nothing");
        } else {
            CHECK(g_ask==ASK_NOTICE && !g_quit_after_save,"save failure is reported and cancels deferred Quit");
            CHECK(copy_calls==(!strcmp(scenario,"copy-rejected")?1u:0u),"failed stage never reaches FILE COPY");
        }
        if(!strcmp(scenario,"create-error")) CHECK(reserve_calls==1,"only file-exists advances to another candidate");
        if(!strcmp(scenario,"all-collisions")) {
            CHECK(reserve_calls==11,"ten occupied names passed over, the eleventh reserved");
            /* Every name in the reserve is a DOS 8.3 name in APPS. */
            unsigned bad=0;
            for(unsigned i=0;i<STAGES;i++) {
                stage_name(i);
                const char *n=copy_stage+5, *dot=strchr(n,'.');
                if(strncmp(copy_stage,"APPS\\",5)||!dot||dot-n<1||dot-n>8||strcmp(dot,".TMP")||strchr(n,'\\')) bad++;
            }
            CHECK(bad==0&&STAGES>65536u,"the reserve is 8.3 names, more than a FAT directory holds");
        }
    }
    CHECK(handles()==0,"no open handles after completion/error");
    CHECK(!g_staged && !g_copying,"no stage ownership or copy left after terminal result");
    CHECK(calls("tbx_file_create")==0,"no truncating CREATE in Calc");
    if(success) {
        CHECK(tbx_host.exit_calls==1 && !g_dirty,"only successful FILE COPY completes deferred Quit");
    } else {
        CHECK(tbx_host.exit_calls==0 && g_dirty,"failure/cancel retains unsaved work and session");
        /* Clear fixture faults, dismiss the notice, and retry. Reaching a
         * new copy proves the failed save did not wedge the live app. */
        open_fault=0; copy_rejected=0; tbx_host.fail_close=0;
        memset(tbx_host.file_error,0,sizeof tbx_host.file_error);
        tbx_host.write_budget=-1;
    }
    CHECK(tbx_host_export(argv[2]),"export disk for independent shell readback");
    if(!success) {
        if(g_ask==ASK_NOTICE) event(TBX_EVT_ALERT,TBX_ALERT_DEFAULT);
        unsigned before=copy_calls;
        event(TBX_EVT_MENU,TBX_MENU_WORD(129,1));
        event(TBX_EVT_ALERT,TBX_ALERT_DEFAULT);
        CHECK(copy_calls==before+1 && g_copying,"retry can start another FILE COPY");
        complete(0);
        CHECK(!g_dirty && tbx_host.exit_calls==0,"retry succeeds without stale deferred Quit");
        CHECK(handles()==0,"retry closes all handles");
    }
    printf("test_calc_save_safety: %u checks, %u failures (%s)\n",checks,failures,scenario);
    return failures?1:0;
}
