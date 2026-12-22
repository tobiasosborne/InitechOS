/* W2 factory adapter: DOSBox C:/D: fixture mounts, explicit free bytes and
 * batch startup. Ref: PRD 6.6; pal.h file/curdrive/diskspace contracts;
 * mint_capture.sh autoexec. This never implements SET DEFAULT or SET PATH.
 *
 * Include the existing session wiring to reuse its private registration and
 * disk loader without changing the shipped API (same factory pattern as
 * harness/pubs/ibase_inventory.c). W2 links this TU in place of ibase_main.c;
 * FNS still links the original TU and original pal_host without adapters. */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "w2_host.h"
#include "../ibase_main.c"

static struct w2_host_env *active;
static char upper(char c) { return c>='a'&&c<='z'?(char)(c-'a'+'A'):c; }
static int same_name(const char *a,const char *b)
{
    while(*a&&*b&&upper(*a)==upper(*b)){a++;b++;}
    return !*a&&!*b;
}
static int drive_index(char c) { c=upper(c);return c=='C'?0:c=='D'?1:-1; }
/* Resolve DOS separators and case within the selected fixture mount. New
 * filenames retain their requested spelling; later opens are case-insensitive. */
static int host_path(const char *name,char *out,size_t cap)
{
    const char *s=name;
    int drive=drive_index(active->logged_drive);
    size_t used;
    if(!name||!*name)return -PAL_ENOENT;
    if(name[1]==':'){drive=drive_index(name[0]);s+=2;}
    if(drive<0)return -PAL_ENOENT;
    used=strlen(active->roots[drive]);
    if(used>=cap)return -PAL_EACCES;
    memcpy(out,active->roots[drive],used+1);
    while(*s){
        char part[256];size_t n=0;DIR *dir;struct dirent *entry;
        while(*s=='/'||*s=='\\')s++;
        if(!*s)break;
        while(*s&&*s!='/'&&*s!='\\'){
            if(*s==':'||n+1>=sizeof part)return -PAL_EACCES;
            part[n++]=*s++;
        }
        part[n]=0;
        if(!strcmp(part,"."))continue;
        if(!strcmp(part,".."))return -PAL_EACCES; /* fixtures cannot escape mounts */
        dir=opendir(out);
        if(dir){
            while((entry=readdir(dir))!=NULL)if(same_name(part,entry->d_name)){
                n=strlen(entry->d_name);
                if(n>=sizeof part){closedir(dir);return -PAL_EACCES;}
                memcpy(part,entry->d_name,n+1);break;
            }
            closedir(dir);
        }
        if(used+1+n>=cap)return -PAL_EACCES;
        out[used++]='/';memcpy(out+used,part,n+1);used+=n;
    }
    return PAL_OK;
}

/* Directory order, as FAT keeps it: an entry stays in the slot it was
 * created in, a rename keeps the slot, and a new file takes the first slot
 * a deletion freed in its directory, else a new one at the end. The fixture
 * reaches the disk in name order, as the capture's mcopy of a sorted glob
 * writes it. Paths compare without case, as DOS names do. */
struct w2_slot { char *path; unsigned seq; int dead; };
static struct w2_slot *slots;
static unsigned nslots,slot_cap,next_seq;
static size_t dir_len(const char *path) { const char *e=strrchr(path,'/');return e?(size_t)(e-path):0; }
static struct w2_slot *slot_of(const char *path)
{
    for(unsigned i=0;i<nslots;i++)if(!slots[i].dead&&same_name(slots[i].path,path))return &slots[i];
    return NULL;
}
static void slot_add(const char *path)
{
    struct w2_slot *s=slot_of(path),*reuse=NULL;
    size_t n=dir_len(path);
    if(s)return;
    for(unsigned i=0;i<nslots;i++)
        if(slots[i].dead&&dir_len(slots[i].path)==n&&!strncmp(slots[i].path,path,n)&&
           (!reuse||slots[i].seq<reuse->seq))reuse=&slots[i];
    if(reuse){free(reuse->path);reuse->path=strdup(path);reuse->dead=!reuse->path;return;}
    if(nslots==slot_cap){
        struct w2_slot *grown=realloc(slots,(slot_cap?slot_cap*2:64)*sizeof *slots);
        if(!grown)return;
        slots=grown;slot_cap=slot_cap?slot_cap*2:64;
    }
    slots[nslots].path=strdup(path);if(!slots[nslots].path)return;
    slots[nslots].seq=next_seq++;slots[nslots].dead=0;nslots++;
}
static int by_name(const void *a,const void *b) { return strcmp(*(char *const *)a,*(char *const *)b); }
static void slot_scan(const char *dir)
{
    DIR *d=opendir(dir);struct dirent *e;char **names=NULL;size_t n=0,cap=0;
    if(!d)return;
    while((e=readdir(d))!=NULL){
        if(!strcmp(e->d_name,".")||!strcmp(e->d_name,".."))continue;
        if(n==cap){char **g=realloc(names,(cap=cap?cap*2:64)*sizeof *names);if(!g)break;names=g;}
        names[n]=strdup(e->d_name);if(names[n])n++;
    }
    closedir(d);
    qsort(names,n,sizeof *names,by_name);
    for(size_t i=0;i<n;i++){
        char path[W2_HOST_PATH_CAP];struct stat st;
        if(snprintf(path,sizeof path,"%s/%s",dir,names[i])<(int)sizeof path){
            slot_add(path);
            if(!stat(path,&st)&&S_ISDIR(st.st_mode))slot_scan(path);
        }
        free(names[i]);
    }
    free(names);
}
static void slots_free(void)
{
    for(unsigned i=0;i<nslots;i++)free(slots[i].path);
    free(slots);slots=NULL;nslots=slot_cap=next_seq=0;
}
/* A DOS name in the 11-byte FCB form, '*' filling its field with '?'
 * (IBM DOS 3.30 TR, AH=4Eh: the pattern is matched as an FCB name). */
static int fcb_form(const char *name,char out[11])
{
    unsigned i=0,field=8,base=0;
    memset(out,' ',11);
    for(;*name;name++){
        char c=upper(*name);
        if(c=='.'){if(base)return -1;base=8;i=0;field=3;continue;}
        if(c=='*'){while(i<field)out[base+i++]='?';continue;}
        if(i>=field)return -1;
        out[base+i++]=c;
    }
    return 0;
}
static int fcb_match(const char pattern[11],const char name[11])
{
    for(int i=0;i<11;i++)if(pattern[i]!='?'&&pattern[i]!=name[i])return 0;
    return 1;
}
struct w2_hit { char name[13]; uint32_t size; unsigned seq; };
static struct w2_hit *hits;
static unsigned nhits;
static int hit_by_name(const void *a,const void *b) { return strcmp(((const struct w2_hit *)a)->name,((const struct w2_hit *)b)->name); }
static int hit_by_seq(const void *a,const void *b)
{
    unsigned x=((const struct w2_hit *)a)->seq,y=((const struct w2_hit *)b)->seq;
    return x<y?-1:x>y;
}
static int hit_out(pal_find *f,unsigned index)
{
    if(index>=nhits)return -PAL_ENOENT;
    memcpy(f->state,&index,sizeof index);
    memcpy(f->name,hits[index].name,13);f->size=hits[index].size;
    return PAL_OK;
}
static int mounted_find(ibase_pal_t *pal,const char *pattern,pal_find *f)
{
    char dir[W2_HOST_PATH_CAP],prefix[256],want[11];
    const char *leaf=pattern;DIR *d;struct dirent *e;unsigned cap=0;
    (void)pal;
    if(!pattern){unsigned index;memcpy(&index,f->state,sizeof index);return hit_out(f,index+1);}
    for(const char *p=pattern;*p;p++)if(*p=='\\'||*p=='/'||*p==':')leaf=p+1;
    if((size_t)(leaf-pattern)>=sizeof prefix)return -PAL_ENOPATH;
    memcpy(prefix,pattern,(size_t)(leaf-pattern));prefix[leaf-pattern]=0;
    if(host_path(*prefix?prefix:".",dir,sizeof dir))return -PAL_ENOPATH;
    if(fcb_form(leaf,want))return -PAL_ENOENT;
    d=opendir(dir);if(!d)return -PAL_ENOPATH;
    nhits=0;
    while((e=readdir(d))!=NULL){
        char path[W2_HOST_PATH_CAP],form[11];struct stat st;size_t n=strlen(e->d_name);
        const char *dot=strchr(e->d_name,'.');
        if(n>12||(dot?(dot==e->d_name||dot-e->d_name>8||strchr(dot+1,'.')||strlen(dot+1)>3):n>8))continue;
        if(fcb_form(e->d_name,form)||!fcb_match(want,form))continue;
        if(snprintf(path,sizeof path,"%s/%s",dir,e->d_name)>=(int)sizeof path)continue;
        if(stat(path,&st)||!S_ISREG(st.st_mode))continue;
        if(nhits==cap){struct w2_hit *g=realloc(hits,(cap=cap?cap*2:64)*sizeof *hits);if(!g)break;hits=g;}
        for(size_t i=0;i<=n;i++)hits[nhits].name[i]=upper(e->d_name[i]);
        hits[nhits].size=(uint32_t)st.st_size;nhits++;
    }
    closedir(d);
    /* Files the model has not seen take new slots in name order. */
    qsort(hits,nhits,sizeof *hits,hit_by_name);
    for(unsigned i=0;i<nhits;i++){
        char path[W2_HOST_PATH_CAP];struct w2_slot *s;
        if(snprintf(path,sizeof path,"%s/%s",dir,hits[i].name)>=(int)sizeof path){hits[i].seq=~0u;continue;}
        slot_add(path);s=slot_of(path);hits[i].seq=s?s->seq:~0u;
    }
    qsort(hits,nhits,sizeof *hits,hit_by_seq);
    return hit_out(f,0);
}
static int mounted_drivespace(ibase_pal_t *pal,int drive,uint32_t *bytes)
{
    int index=drive_index(drive?(char)drive:active->logged_drive);(void)pal;
    if(index<0||!bytes)return -PAL_EIO;
    *bytes=active->free_bytes[index];return PAL_OK;
}
static pal_fd mounted_open(ibase_pal_t *pal,const char *name,int mode)
{
    char path[W2_HOST_PATH_CAP];int rc=host_path(name,path,sizeof path),existed;pal_fd fd;
    if(rc)return rc;
    existed=access(path,F_OK)==0;fd=active->open(pal,path,mode);
    if(fd>=0&&!existed)slot_add(path);
    return fd;
}
static int mounted_remove(ibase_pal_t *pal,const char *name)
{
    char path[W2_HOST_PATH_CAP];int rc=host_path(name,path,sizeof path);
    struct w2_slot *s;
    if(rc)return rc;
    rc=active->remove(pal,path);
    if(!rc&&(s=slot_of(path))!=NULL)s->dead=1;
    return rc;
}
static int mounted_rename(ibase_pal_t *pal,const char *from,const char *to)
{
    char a[W2_HOST_PATH_CAP],b[W2_HOST_PATH_CAP];
    int rc=host_path(from,a,sizeof a);if(rc)return rc;
    rc=host_path(to,b,sizeof b);if(rc)return rc;
    rc=active->rename(pal,a,b);
    if(!rc){struct w2_slot *s=slot_of(a);char *p=strdup(b);if(s&&p){free(s->path);s->path=p;}else free(p);}
    return rc;
}
static int mounted_drive(ibase_pal_t *pal) { (void)pal;return active->logged_drive; }
/* The capture machine's drives are A: to E: (LASTDRIVE's default). */
static void mounted_setdrive(ibase_pal_t *pal,int letter)
{ (void)pal;active->logged_drive=letter>='A'&&letter<='E'?(char)letter:active->start_drive; }
static int mounted_space(ibase_pal_t *pal,uint32_t *bytes)
{
    int drive=drive_index(active->logged_drive);(void)pal;
    if(drive<0||!bytes)return -PAL_ENOENT;
    *bytes=active->free_bytes[drive];return PAL_OK;
}
static int32_t no_typed_commands(ibase_pal_t *pal,char *buf,uint32_t cap)
{
    (void)pal;if(cap)buf[0]=0;active->input_calls++;return -1;
}
int w2_host_bind(struct w2_host_env *env,ibase_pal_t *pal,const struct w2_host_config *cfg)
{
    struct stat st;
    if(active||!env||!pal||!cfg||!cfg->c_root||!cfg->d_root||
       cfg->c_root[0]!='/'||cfg->d_root[0]!='/'||drive_index(cfg->logged_drive)<0||
       strlen(cfg->c_root)>=sizeof env->roots[0]||strlen(cfg->d_root)>=sizeof env->roots[1]||
       stat(cfg->c_root,&st)||!S_ISDIR(st.st_mode)||stat(cfg->d_root,&st)||!S_ISDIR(st.st_mode))return -PAL_EACCES;
    memset(env,0,sizeof *env);env->pal=pal;
    strcpy(env->roots[0],cfg->c_root);strcpy(env->roots[1],cfg->d_root);
    env->free_bytes[0]=cfg->c_free_bytes;env->free_bytes[1]=cfg->d_free_bytes;
    env->logged_drive=env->start_drive=upper(cfg->logged_drive);
    env->open=pal->open;env->remove=pal->remove;env->rename=pal->rename;
    env->curdrive=pal->curdrive;env->diskspace=pal->diskspace;
    env->find=pal->find;env->drivespace=pal->drivespace;
    env->conin_line=pal->conin_line;env->conin_line_noecho=pal->conin_line_noecho;
    active=env;pal->open=mounted_open;pal->remove=mounted_remove;pal->rename=mounted_rename;
    pal->curdrive=mounted_drive;pal->setdrive=mounted_setdrive;pal->diskspace=mounted_space;
    pal->find=mounted_find;pal->drivespace=mounted_drivespace;
    slot_scan(env->roots[0]);if(strcmp(env->roots[0],env->roots[1]))slot_scan(env->roots[1]);
    pal->conin_line=no_typed_commands;pal->conin_line_noecho=no_typed_commands;
    return PAL_OK;
}
void w2_host_unbind(struct w2_host_env *env)
{
    if(active!=env)return;
    env->pal->open=env->open;env->pal->remove=env->remove;env->pal->rename=env->rename;
    env->pal->curdrive=env->curdrive;env->pal->setdrive=NULL;env->pal->diskspace=env->diskspace;
    env->pal->find=env->find;env->pal->drivespace=env->drivespace;
    slots_free();free(hits);hits=NULL;nhits=0;
    env->pal->conin_line=env->conin_line;env->pal->conin_line_noecho=env->conin_line_noecho;
    active=NULL;
}
int w2_host_startup(ibase_pal_t *pal,xb_interp *ip,const char *file)
{
    uint32_t len=0;int ec=0,rc;char *source;
    if(!pal||!ip||active==NULL||active->pal!=pal)return -INTERP_ERR_NOMEM;
    rc=repl_register_modules(ip);if(rc)return rc;
    /* The one CONFIG.DB line a capture depends on; the product reads none. */
    { char line[64];FILE *f=fopen("CONFIG.DB","r");
      while(f && fgets(line,sizeof line,f))
          if(!strncmp(line,"BELL=OFF",8) && ibase_do(ip,"SET BELL OFF"))rc=-INTERP_ERR_NOMEM;
      if(f)fclose(f);
      if(rc)return rc; }
    xb_interp_ctx(ip)->message=ibase_message;
    xb_interp_ctx(ip)->dot_command=0;
    proc_set_suspend(ip,repl_suspend);
    source=proc_load_program(ip,file,&len,&ec);
    if(!source)return ec?-ec:-INTERP_ERR_NOMEM;
    rc=proc_run_program(ip,source,"MINT");
    pal->release(pal,source);
    xb_interp_ctx(ip)->set_status=0;
    set_close_alternate(ip);ibase_status_refresh(ip);wa_close_all(xb_interp_env(ip));
    return rc==INTERP_RC_QUIT?INTERP_OK:rc;
}
