/* PRD 6.6 / ADR-0008: same PRG and independent real III+ capture on host
 * and injected QEMU. fns_mint.sh creates evidence; this gate never mints it.
 * Transcript slices exclude only driver prompts and DOS EOF, not spacing.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "test_assert.h"
#include "trace_complete.h"
#include "scratch_lock.h"
#include "ibase_install.h"
#include "ibase/interp.h"
#include "ibase/rt.h"
TEST_HARNESS();
#ifdef IBASE_W2
#include "w2_host.h"
#define CAPTURE_BEGIN "[W2-BEGIN]"
#define CAPTURE_END "[W2-END]"
#define CAPTURE_KIND "W2"
#else
#define CAPTURE_BEGIN "[FNS-BEGIN]"
#define CAPTURE_END "[FNS-END]"
#define CAPTURE_KIND "FNS"
#endif
struct pal_host_cfg { uint8_t yy,mm,dd; uint32_t heap; };
extern ibase_pal_t *pal_host_make(struct pal_host_cfg);
extern void pal_host_free(ibase_pal_t *);
static char captured[65536];
static unsigned used;
#ifndef IBASE_W2
static unsigned input_line;
#endif
/* The mints' CONFIG.DB, typed. */
static const char *driver[]={"SET TALK OFF","SET BELL OFF","SET SAFETY OFF","ON ERROR ? \"MINT-ERROR\", ERROR(), MESSAGE()","SET ALTERNATE TO GOLD.OUT","SET ALTERNATE ON","DO FNSTEST",NULL,"SET ALTERNATE TO","QUIT"};
#ifdef IBASE_W2
/* Raw LPT capture seam: bytes the program sends to the printer are appended to
 * PRINTER.OUT in the (cleaned) run directory, diffed against the real III+
 * DOSBox-X parallel1=file capture of the same name. */
static int printer_capture(ibase_pal_t *p,const char *s,uint32_t n)
{
    FILE *f=fopen("PRINTER.OUT","ab");
    (void)p;
    if(!f)return -1;
    if(fwrite(s,1,n,f)!=n){fclose(f);return -1;}
    return fclose(f)?-1:0;
}
#endif
static void output(ibase_pal_t *p,const char *s,uint32_t n)
{ (void)p; if(n<sizeof captured-used) { memcpy(captured+used,s,n); used+=n; captured[used]=0; } }
#ifndef IBASE_W2
static int32_t input(ibase_pal_t *p,char *s,uint32_t cap)
{ while(input_line<sizeof driver/sizeof driver[0]&&!driver[input_line])input_line++;
  const char *v=input_line<sizeof driver/sizeof driver[0]?driver[input_line++]:"QUIT"; (void)p;snprintf(s,cap,"%s",v);return (int32_t)strlen(s); }
#endif
static int command(const char *s)
{ int rc=system(s); if(rc)fprintf(stderr,"command failed: %s\n",s); CHECK(rc==0,CAPTURE_KIND " factory command succeeded");return rc; }
static size_t readfile(const char *path,char *buf,size_t cap)
{ FILE *f=fopen(path,"rb");size_t n=0;if(f){n=fread(buf,1,cap-1,f);fclose(f);}buf[n]=0;return n; }
static void diff_line(const char *label,const char *p,size_t n,size_t at)
{
    size_t start=at<n?at:n,end;
    if(!p){fprintf(stderr,"%s: <missing FNS-BEGIN>\n",label);return;}
    while(start&&p[start-1]!='\n')start--;
    end=start;while(end<n&&p[end]!='\r'&&p[end]!='\n')end++;
    fprintf(stderr,"%s: %.*s\n",label,(int)(end-start),p+start);
}

#ifndef IBASE_W2
static void test_log_contract(xb_interp *ip)
{
    xb_ctx *ctx = xb_interp_ctx(ip);
    xb_val v;
    int ec, rc, before = g_fails;

    /* PM LOG review: an overflow value is a successful evaluation; only
     * the statement executor may raise its deferred error. */
    ctx->deferred_error = 0;
    rc = xb_interp_eval(ip, "LOG(0)", &v, &ec);
    CHECK(rc == INTERP_OK && ec == 0 && ctx->deferred_error == 58,
          "LOG(0) returns normally and defers error 58");
    CHECK(v.t == XB_N && v.u.n < -1e300,
          "LOG(0) returns negative infinity in its overflow result");
    ctx->deferred_error = 87;
    rc = xb_interp_eval(ip, "LOG(-1)", &v, &ec);
    CHECK(rc == INTERP_OK && ec == 0 && ctx->deferred_error == 87,
          "LOG domain failure preserves the first deferred error");
    CHECK(v.t == XB_N && v.u.n != v.u.n,
          "LOG(-1) returns NaN in its overflow result");
    ctx->deferred_error = 0;

    used = 0; captured[0] = 0;
    rc = ibase_do(ip, "? \"left\", LOG(0), \"right\", LOG(-1), \"done\"");
    CHECK(rc == INTERP_OK && ctx->deferred_error == 0,
          "statement consumes deferred LOG error and ON ERROR handles it");
    CHECK_STR_EQ(captured,
        "\r\nleft **** right ***** done\r\nMINT-ERROR         58 LOG() : Zero or negative.",
        "complete output statement precedes deferred LOG error report");
    used = 0; captured[0] = 0;
    rc = ibase_do(ip, "? LOG(0), LOG(\"X\")");
    CHECK(rc == INTERP_OK && ctx->deferred_error == 0 && ctx->error_number == 11,
          "an immediate argument error wins over a pending LOG domain error");
    CHECK_STR_EQ(captured, "\r\nMINT-ERROR         11 Invalid function argument.",
        "immediate error uses the ordinary ON ERROR report");
    ctx->deferred_error = 87;
    CHECK(ibase_do(ip, "? \"nested\"") == INTERP_OK && ctx->deferred_error == 87,
          "nested statement execution restores its caller's deferred slot");
    ctx->deferred_error = 0;
    if (g_fails == before)
        puts(">>> test-ibase-log-contract: green (deferred error ordering, first error)");
}
#endif
static int equal_text(const char *a,const char *b)
{
    const char *p=strstr(a,CAPTURE_BEGIN),*q=strstr(b,CAPTURE_BEGIN);
    const char *e=p?strstr(p,CAPTURE_END):NULL,*f=q?strstr(q,CAPTURE_END):NULL;
    size_t n=e?(size_t)(e-p)+strlen(CAPTURE_END):p?strlen(p):0,m=f?(size_t)(f-q)+strlen(CAPTURE_END):q?strlen(q):0;
    if(!e||!f||n!=m||memcmp(p,q,n)) {
        size_t j=0;if(p&&q)while(j<n&&j<m&&p[j]==q[j])j++;
        fprintf(stderr,CAPTURE_KIND " transcript differs at byte %lu (got 0x%02x, real 0x%02x; lengths %lu/%lu)\n",(unsigned long)j,
            p&&j<n?(unsigned char)p[j]:0,q&&j<m?(unsigned char)q[j]:0,(unsigned long)n,(unsigned long)m);
        diff_line("  got",p,n,j);diff_line("  real",q,m,j);return 0;
    }return 1;
}

/* Independent key expectations: Using III+ U6-40/41, Table 6-1, in
 * docs/audits/2026-10-15-look-pass6/evidence/dbase-manual.txt. The mint
 * has no keystrokes, so inject a locked FIFO at the PAL seam as well. */
#ifndef IBASE_W2
static int32_t inkey_pending;
static unsigned inkey_polls;
static int32_t inkey_input(ibase_pal_t *p)
{
    int32_t key = inkey_pending;
    (void)p;
    inkey_polls++;
    inkey_pending = -1;
    return key;
}
static void inkey_keys(ibase_pal_t *pal, xb_interp *ip, const char *root)
{
    static const struct { int32_t dos; int code; } special[] = {
        {0x14D,4}, {0x14B,19}, {0x148,5}, {0x150,24},
        {0x174,2}, {0x173,26}, {0x152,22}, {0x153,7},
        {0x147,1}, {0x14F,6}, {0x149,18}, {0x151,3},
        {0x177,29}, {0x175,23}, {0x184,31}, {0x176,30}
    };
    int32_t (*saved)(ibase_pal_t *) = pal->conin_poll;
    xb_ctx *ctx = xb_interp_ctx(ip);
    xb_val out, arg = xb_n(1);
    int err;
    CHECK(ctx->file_pal == pal, "INKEY interpreter is bound to its PAL");
    CHECK(saved && saved(pal) == -1 && saved(pal) == -1,
          "INKEY host PAL is a deterministic empty keyboard FIFO");
    pal->conin_poll = inkey_input;
    for (unsigned i = 0; i < sizeof special / sizeof special[0]; i++) {
        inkey_pending = special[i].dos;
        CHECK(xb_call_builtin("INKEY",5,NULL,0,ctx,&out,&err)==0 &&
              out.t==XB_N && out.u.n==special[i].code,
              "INKEY special key matches Using III+ Table 6-1");
        CHECK(xb_call_builtin("INKEY",5,NULL,0,ctx,&out,&err)==0 &&
              out.t==XB_N && out.u.n==0,
              "INKEY consumes each pending key exactly once");
    }
    for (unsigned i = 1; i < 256; i++) {
        inkey_pending = (int32_t)i;
        CHECK(xb_call_builtin("INKEY",5,NULL,0,ctx,&out,&err)==0 &&
              out.t==XB_N && out.u.n==(i==17?27:i),
              "INKEY IBM character or control-key equivalent");
    }
    inkey_pending = 'A';
    inkey_polls = 0;
    CHECK(xb_call_builtin("INKEY",5,&arg,1,ctx,&out,&err)==11 &&
          err==11 && inkey_polls==0 && inkey_pending=='A',
          "INKEY rejects a timeout without consuming a pending key");
    CHECK(xb_call_builtin("INKEY",5,NULL,0,ctx,&out,&err)==0 &&
          out.t==XB_N && out.u.n=='A', "INKEY preserves the rejected call's key");
    {
        /* Real III+ (tests/inkey-fkeys/TRACE.REF): KEY n v for F1..F10,
         * whose BIOS scan codes are 0x3B..0x44. */
        char trace[1024], path[2100], *line;
        unsigned seen = 0, n;
        int value;
        snprintf(path, sizeof path, "%s/tests/inkey-fkeys/TRACE.REF", root);
        CHECK(readfile(path, trace, sizeof trace) > 0,
              "INKEY function-key capture is readable");
        for (line = strstr(trace, "KEY"); line; line = strstr(line + 3, "KEY")) {
            if (sscanf(line, "KEY %u %d", &n, &value) != 2 || n < 1 || n > 10) continue;
            inkey_pending = 0x100 | (int32_t)(0x3A + n);
            CHECK(xb_call_builtin("INKEY",5,NULL,0,ctx,&out,&err)==0 &&
                  out.t==XB_N && out.u.n==value,
                  "INKEY function key matches real III+");
            seen++;
        }
        CHECK(seen == 10, "INKEY capture covers F1 to F10");
    }
    pal->conin_poll = saved;
}
#endif

#ifndef IBASE_W2
/* Use the language pipeline so literals and unary signs carry their real
 * display widths; xb_n() alone deliberately defaults to ten columns. */
static int sqrt_eval(const char *source, xb_ctx *ctx, xb_val *value, int *error)
{
    xb_token tokens[16];
    xb_node nodes[16];
    int count = xb_lex(source, (uint32_t)strlen(source), tokens, 16, error);
    int root;
    if (count < 0) return count;
    root = xb_parse(tokens, (uint32_t)count, nodes, 16, error);
    if (root < 0) return root;
    return xb_eval(nodes, root, ctx, value, error);
}
static void sqrt_mirror(void *user, const char *s, uint32_t n)
{ (void)s; *(unsigned *)user += n; }
static void sqrt_deferred_check(void)
{
    xb_ctx ctx = {0};
    ibase_pal_t pal = {0};
    xb_val arg = xb_u(), value = xb_u();
    int error = 0, rc;
    used = 0;
    pal.conout = output;
    ctx.file_pal = &pal;
    ctx.set_console = 1;
    ctx.set_decimals = 2;
    ctx.mirror_output = sqrt_mirror;
    ctx.mirror_user = &used;
    CHECK(sqrt_eval("-1", &ctx, &arg, &error) == 0 && arg.num_width == 2,
          "parsed -1 carries its two-column display width");
    rc = xb_call_builtin("SQRT", 4, &arg, 1, &ctx, &value, &error);
    CHECK(rc == 0 && error == 0 && ctx.deferred_error == 61,
          "SQRT(-1) returns normally and defers error 61");
    CHECK(used == 0, "SQRT evaluation emits no console or alternate bytes");
    CHECK(value.t == XB_N, "SQRT domain error returns a Numeric value");
    ctx.deferred_error = 87;
    rc = xb_call_builtin("SQRT", 4, &arg, 1, &ctx, &value, &error);
    CHECK(rc == 0 && ctx.deferred_error == 87, "first deferred error wins");
}
#endif
int main(int argc,char **argv)
{
    const char *name=argc>1?argv[1]:"unknown",*mode=argc>2?argv[2]:"host";
    const char *com=argc>3?argv[3]:"build/INITBASE.EXE";
    char gold[1024],dir[1024],cmd[16384],path[2048];
    static char expected[65536],minted[8192],current[8192];size_t mn,cn;
    int emu=!strcmp(mode,"emu");FILE *f;
    int index_drive=!strcmp(name,"ndx") || !strcmp(name,"ndxdisplay");
#ifdef IBASE_W2
    const char *case_name;
    int kind_len;
    if(!strncmp(name,"set-",4)){case_name=name+4;kind_len=3;}
    else if(!strncmp(name,"verb-",5)){case_name=name+5;kind_len=4;}
    else return 2;
    if(!*case_name||strspn(case_name,"abcdefghijklmnopqrstuvwxyz")!=strlen(case_name)||strcmp(mode,"host"))return 2;
    snprintf(gold,sizeof gold,"tests/xbase_prog_diff/%.*s-mint/%s",kind_len,name,case_name);
#else
    if(strspn(name,"abcdefghijklmnopqrstuvwxyz")!=strlen(name)||(!emu&&strcmp(mode,"host")))return 2;
    snprintf(gold,sizeof gold,"build/ibasefns/golden/%s",name);
#endif
    /* F2: normal and multiple NDX mutant legs share this case's fixtures. */
    { char lock[1200];snprintf(lock,sizeof lock,"build/.lock-ibasefns-%s-%s",mode,name);scratch_lock(lock); }
    snprintf(path,sizeof path,"%s/GOLD.OUT",gold);
    if(!readfile(path,expected,sizeof expected)){fprintf(stderr,"RED: MINT required: %s/GOLD.OUT\n",gold);return 2;}
    snprintf(path,sizeof path,"%s/FNSTEST.PRG",gold);mn=readfile(path,minted,sizeof minted);
#ifdef IBASE_W2
    snprintf(path,sizeof path,"tests/xbase_prog_diff/corpus/w2/%.*s/%s.prg",kind_len,name,case_name);cn=readfile(path,current,sizeof current);
#else
    snprintf(path,sizeof path,"tests/xbase_prog_diff/corpus/fns/%s.prg",name);cn=readfile(path,current,sizeof current);
#endif
    if(!mn||mn!=cn||memcmp(minted,current,mn)){fprintf(stderr,"RED: MINT required: stale %s corpus\n",name);return 2;}
#ifdef IBASE_W2
    snprintf(dir,sizeof dir,"build/ibasew2/%s-%s",mode,name);
    snprintf(cmd,sizeof cmd,"rm -rf %s && mkdir -p %s && cp -rf %s/INPUT/. %s/ && cp -f %s/FNSTEST.PRG %s/MINT.PRG %s/CONFIG.DB %s/",dir,dir,gold,dir,gold,gold,gold,dir);command(cmd);
#else
    /* Preserve a mint wrapper's explicit end marker after an early RETURN.
     * Ref: real returnarg/MINT.PRG; never synthesize one for other captures. */
    snprintf(path,sizeof path,"%s/MINT.PRG",gold);readfile(path,current,sizeof current);
    driver[7]=strstr(current,"\n? \"[FNS-END]\"")?"? \"[FNS-END]\"":NULL;
    snprintf(cmd,sizeof cmd,"for source_prg in tests/xbase_prog_diff/corpus/fns/%s/*.PRG; do [ -f \"$source_prg\" ] || continue; cmp -s \"$source_prg\" %s/\"${source_prg##*/}\" || exit 1; done",name,gold);
    if(command(cmd))return 2;
    snprintf(dir,sizeof dir,"build/ibasefns/%s-%s",mode,name);
    snprintf(cmd,sizeof cmd,"rm -rf %s && mkdir -p %s/DATA && cp -f build/CLIENTS.DBF %s/BASE.DBF && cp -f %s/*.PRG %s/ && cp -f %s/DATA/* %s/DATA/",dir,dir,dir,gold,dir,gold,dir);command(cmd);
#endif
    if(!strcmp(name,"default")||!strcmp(name,"path")){snprintf(cmd,sizeof cmd,"rm -f %s/BASE.DBF",dir);command(cmd);}
    if(!strcmp(name,"alias")||!strcmp(name,"relation")){snprintf(cmd,sizeof cmd,"cp -f build/CLIENTS.DBF %s/OTHER.DBF",dir);command(cmd);}
    if(emu){
        snprintf(path,sizeof path,"%s/data.img",dir);f=fopen(path,"wb");if(!f)return 2;fseek(f,1474560-1,SEEK_SET);fputc(0,f);fclose(f);
        snprintf(path,sizeof path,"%s/FNS.IN",dir);f=fopen(path,"wb");if(!f)return 2;
        for(unsigned i=0;i<sizeof driver/sizeof driver[0];i++)if(driver[i])fprintf(f,"%s\r\n",driver[i]);
        fclose(f);
        snprintf(path,sizeof path,"%s/FNS.BAT",dir);f=fopen(path,"wb");if(!f)return 2;
        fputs("@echo off\r\n",f);
        /* The independent GETENV mint pins COMSPEC to the DOSBox system
         * drive. Supply that environment input; the PAL returns it verbatim. */
        if(!strcmp(name,"getenv"))fputs("set COMSPEC=Z:\\COMMAND.COM\r\n",f);
        if(index_drive)fputs("c:\r\n",f);
        fputs("ibase < fns.in > result.txt\r\n",f);
        if(index_drive)fputs("a:\r\n",f);
        fclose(f);
        {char img[1100],ins[3400];snprintf(img,sizeof img,"%s/data.img",dir);CHECK(ibase_install_cmd(ins,sizeof ins,img,com)==0,"INITBASE.EXE + INITBASE.OVL named");
        snprintf(cmd,sizeof cmd,"mformat -i %s/data.img -f 1440 :: && %s && mcopy -o -i %s/data.img %s/*.PRG %s/*.IN %s/*.BAT :: && mmd -i %s/data.img ::DATA && mcopy -o -i %s/data.img %s/DATA/* ::DATA/",dir,ins,dir,dir,dir,dir,dir,dir,dir);}command(cmd);
        if(strcmp(name,"default")&&strcmp(name,"path")){snprintf(cmd,sizeof cmd,"mcopy -o -i %s/data.img %s/BASE.DBF ::",dir,dir);command(cmd);}
        if(!strcmp(name,"alias")||!strcmp(name,"relation")){snprintf(cmd,sizeof cmd,"mcopy -o -i %s/data.img %s/OTHER.DBF ::",dir,dir);command(cmd);}
        snprintf(cmd,sizeof cmd,"fsck.fat -n %s/data.img > %s/fsck-before.log",dir,dir);command(cmd);
        /* NDX's real mint runs on C:. Keep that drive real, install both
         * files into its private boot volume, and retain the locked A: trace. */
        snprintf(cmd,sizeof cmd,"cp -f build/tracer_secondary.img %s/boot.img",dir);command(cmd);
        if(index_drive) {
            char img[1100],ins[3400];
            snprintf(img,sizeof img,"%s/boot.img@@32256",dir);
            CHECK(ibase_install_cmd(ins,sizeof ins,img,com)==0,"C: INITBASE.EXE + INITBASE.OVL named");
            snprintf(cmd,sizeof cmd,"%s && mcopy -o -i %s %s/*.PRG %s/*.IN %s/*.BAT %s/BASE.DBF :: && mmd -i %s ::DATA && mcopy -o -i %s %s/DATA/* ::DATA/",ins,img,dir,dir,dir,dir,img,img,dir);command(cmd);
            snprintf(cmd,sizeof cmd,"dd if=%s/boot.img of=%s/c-volume.img bs=512 skip=63 count=2880 status=none && fsck.fat -n %s/c-volume.img > %s/fsck-c-before.log",dir,dir,dir,dir);command(cmd);
        }

        snprintf(cmd,sizeof cmd,"INITECH_QMP_STDIO=1 build/qemu_harness --disk %s/boot.img --boot-rw --disk2 %s/data.img --name fns_%s --out build --timeout-ms 60000 --keys 'f,n,s,ret,e,x,i,t,ret' --keys-after SHELL-READY --quit-after SHELL-DONE > %s/qemu.out 2> %s/qemu.report",dir,dir,name,dir,dir);command(cmd);
        snprintf(path,sizeof path,"build/fns_%s.serial",name);
        { char rp[2048];snprintf(rp,sizeof rp,"%s/qemu.report",dir);
          if(!emu_trace_complete(rp,path,9))return 2; }
        snprintf(path,sizeof path,"%s/qemu.report",dir);readfile(path,captured,sizeof captured);
        CHECK(strstr(captured,"triple_fault=0")&&strstr(captured,"quit_after_found=1")&&strstr(captured,"keys_sent=9"),"FNS entire locked QEMU trace returned without fault");
        snprintf(cmd,sizeof cmd,"mcopy -o -i %s%s ::GOLD.OUT %s/GOLD.OUT",dir,index_drive?"/boot.img@@32256":"/data.img",dir);command(cmd);
        snprintf(cmd,sizeof cmd,"fsck.fat -n %s/data.img > %s/fsck-after.log",dir,dir);command(cmd);
        if(index_drive) {
            snprintf(cmd,sizeof cmd,"dd if=%s/boot.img of=%s/c-volume.img bs=512 skip=63 count=2880 status=none && fsck.fat -n %s/c-volume.img > %s/fsck-c-after.log",dir,dir,dir,dir);command(cmd);
        }
    }else{
        char cwd[2048];ibase_pal_t *pal;xb_interp *ip;
        if(!getcwd(cwd,sizeof cwd)||chdir(dir))return 2;
        pal=pal_host_make((struct pal_host_cfg){86,7,24,2*1024*1024});if(!pal)return 2;
        pal->conout=output;
#ifdef IBASE_W2
        pal->printout=printer_capture;
        struct w2_host_env env;
        char c_root[2048],d_root[4096];
        if(!getcwd(c_root,sizeof c_root))return 2;
        snprintf(d_root,sizeof d_root,"%s/DRIVE",c_root);
        /* Same explicit inputs as mint_capture.sh: C:/D:, 64 MiB each. */
        const struct w2_host_config cfg={c_root,d_root,67108864u,67108864u,'C'};
        int attached=w2_host_bind(&env,pal,&cfg);
        CHECK(attached==PAL_OK,"W2 explicit DOS drive/free-space inputs attached");
        if(attached!=PAL_OK){pal_host_free(pal);return 2;}
        ip=xb_interp_make(pal);
        CHECK(ip&&w2_host_startup(pal,ip,"MINT.PRG")==0,"W2 MINT.PRG batch startup returned");
        CHECK(env.input_calls==0,"W2 batch startup consumed no REPL setup commands");
        if(ip)xb_interp_free(ip);
        w2_host_unbind(&env);
#else
        pal->conin_line=input;ip=xb_interp_make(pal);
        if (ip && !strcmp(name,"inkey")) inkey_keys(pal,ip,cwd);
        CHECK(ip&&ibase_repl(pal,ip)==0,CAPTURE_KIND " full disk program returned");
        if(ip && !strcmp(name,"log"))test_log_contract(ip);
        if(ip)xb_interp_free(ip);
#endif
        pal_host_free(pal);if(chdir(cwd))return 2;
    }
    snprintf(path,sizeof path,"%s/GOLD.OUT",dir);readfile(path,captured,sizeof captured);
    snprintf(path,sizeof path,"%s/captured.out",dir);f=fopen(path,"wb");if(f){fwrite(captured,1,strlen(captured),f);fclose(f);}
    CHECK(equal_text(captured,expected),CAPTURE_KIND " transcript byte-identical to real III+");
#ifdef IBASE_W2
    /* Printer-only effects (notably MARGIN) have independent raw LPT goldens.
     * A future host printer PAL must route its bytes to this capture seam.
     * Missing printer output remains RED while the feature is PENDING. */
    snprintf(path,sizeof path,"%s/PRINTER.OUT",gold);
    size_t printer_expected=readfile(path,expected,sizeof expected);
    if(printer_expected){
        snprintf(path,sizeof path,"%s/PRINTER.OUT",dir);
        size_t printer_got=readfile(path,captured,sizeof captured);
        CHECK(printer_got==printer_expected && !memcmp(captured,expected,printer_expected),
              "W2 raw printer transcript byte-identical to real III+");
    }
    return TEST_SUMMARY("test-ibase-w2");
#else
    if (!strcmp(name,"sqrt"))sqrt_deferred_check();
    return TEST_SUMMARY("test-ibase-fns");
#endif
}
