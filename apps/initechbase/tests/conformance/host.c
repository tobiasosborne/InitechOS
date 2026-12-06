/* Observe unmodified product through the existing DOS-aware host adapter.
 * Uses its normal 2 MiB test heap, not a target-memory or scheduling proof. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "w2_host.h"
struct pal_host_cfg { uint8_t yy,mm,dd; uint32_t heap; };
extern ibase_pal_t *pal_host_make(struct pal_host_cfg);
extern void pal_host_free(ibase_pal_t *);
static FILE *printer;
static int print_bytes(ibase_pal_t *p,const char *s,uint32_t n) {
    (void)p;return fwrite(s,1,n,printer)==n ? 0 : -PAL_EIO;
}
static void output(ibase_pal_t *p,const char *s,uint32_t n) {
    (void)p;if(fwrite(s,1,n,stdout)!=n)_exit(2);
}
/* "console": the typed keys come from an interactive console, so a program
 * error offers Cancel, Ignore or Suspend and a prompt reads a typed line.
 * No key is ever pending between statements; every answer comes from stdin. */
static int console_key(ibase_pal_t *p,int mode) {
    (void)p;return mode==PAL_KEY_QUERY ? PAL_KEY_CONSOLE : PAL_KEY_NONE;
}
int main(int argc,char **argv) {
    char root[4096];int rc;struct w2_host_env env;
    if((argc!=2 && (argc!=3 || (strcmp(argv[2],"printer") && strcmp(argv[2],"no-printer") &&
                                strcmp(argv[2],"console")))) ||
       chdir(argv[1]) || !getcwd(root,sizeof root))return 2;
    ibase_pal_t *pal=pal_host_make((struct pal_host_cfg){92,3,2,2*1024*1024});
    if(!pal)return 2;
    /* A fixture's DISKFREE file holds the free bytes genuine DOS reported. */
    const char *free_text=getenv("IBASE_FREE_BYTES");
    uint32_t free_bytes=free_text?(uint32_t)strtoul(free_text,0,10):16u*1024u*1024u;
    struct w2_host_config cfg={root,root,free_bytes,free_bytes,'C'};
    if(w2_host_bind(&env,pal,&cfg))return 2;
    if(argc==3 && !strcmp(argv[2],"console")) {
        pal->program_key=console_key;
        pal->conin_line=env.conin_line;pal->conin_line_noecho=env.conin_line_noecho;
    } else if(argc==3) {
        if (!strcmp(argv[2],"printer")) {
            printer=fopen("PRINTER.OUT","wb");
            if(!printer)return 2;
            pal->printout=print_bytes;
        } else {
            pal->printout=0;
        }
    }
    pal->conout=output;xb_interp *ip=xb_interp_make(pal);if(!ip)return 2;
    rc=w2_host_startup(pal,ip,"MINT.PRG");
    fprintf(stderr,"startup_rc=%d\n",rc);
    xb_interp_free(ip);w2_host_unbind(&env);pal_host_free(pal);
    if(printer && fclose(printer))return 2;
    return rc?1:0;
}
