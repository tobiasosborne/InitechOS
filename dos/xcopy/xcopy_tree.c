/* XCOPY and TREE, native flat .COM-equivalent programs (initech-zuvo).
 *
 * the repository contract: MS-DOS_3.3_Users_Guide_198707.pdf printed pp.122,127-129
 * (PDF 207,212-214): operands, /A /M /D /S /E /P /V /W, exit codes;
 * p.324 (PDF409): F/D prompt; pp.314,341: cyclic/parameter diagnostics;
 * p.54 (PDF139): DATE separators and the 1980-2079 year window.
 * IBM ZR23-6845-01 printed D-6 (PDF62): pre-DOS-4 TREE column layout,
 * continued subdirectories have a colon at column 16, Files names at 9.
 * IBM 6138519 Reference printed 7-184 (PDF289): volume heading and None.
 * ADR-0003 Appendix A + DEC-08 / DEC-04a: flat native INT21 ABI;
 * kernel/include/find_data.h: DTA layout. mcopy -s on identical images grades the
 * results; mdir -/ supplies the independent TREE inventory.
 *
 * All enumeration, wildcard matching, paths, and file transfers use the
 * SAME INT21 services as COPY/DIR. No FAT decoder or second FAT walker.
 * Only ordinary DOS path text and DTA find results enter these programs.
 * Re-start a find by ordinal after recursion: this kernel has one active
 * find context (int21.c g_find), rather than DOS's opaque DTA resume state.
 * This keeps parent searches intact without interpreting private DTA bytes.
 */
#include "xcopy_tree.h"
#include "find_data.h"
#include "dos_messages.h" /* DEC-13/App C; MS-DOS 3.3 pp.29,308,330,361. */
#include "dospath.h"     /* q45q: drive-qualified operands (DEC-18). */

#define CAP 128
#define S_RECURSE 1
#define E_EMPTY 2
#define A_ARCHIVE 4
#define M_CLEAR 8
#define P_PROMPT 16
#define V_VERIFY 32
#define W_WAIT 64
static find_data_t dta;
static char pattern[13];
static unsigned flags, copied, date_min, default_drive;
static int error, error_full;

static unsigned length(const char *s) { unsigned n=0; while (s[n]) n++; return n; }
static int equal(const char *a, const char *b)
{ while (*a && *a == *b) { a++; b++; } return *a == *b; }
static int put(char *to, const char *from)
{
    unsigned n=length(from);
    if (n >= CAP) { error=4; return 0; }
    for (unsigned i=0; i<=n; i++) to[i]=from[i];
    return 1;
}
static char upper(char c) { return c >= 'a' && c <= 'z' ? (char)(c-32) : c; }
static int call(unsigned a, unsigned b, unsigned c, uintptr_t d)
{
    du_regs r = {a,b,c,d,0};
    return du_call(&r) ? -(int)(r.a & 65535) : (int)r.a;
}
static void text(const char *s)
{
    unsigned n=length(s);
    if (call(0x4000,1,n,(uintptr_t)s) != (int)n) error=5;
}
static void line(const char *s) { text(s); text("\r\n"); }
static int typed;   /* the last key as typed, for the F/D echo */
static int key(void)
{
    /* AH=07h deliberately leaves ^C to XCOPY, so /W returns its documented
     * code 2 instead of the kernel's default INT23 abort code. IBM DOS 3.30
     * Technical Reference p.6-59; MS-DOS 3.3 Reference p.128. */
    int c = call(0x0700,0,0,0) & 255;
    typed=c;
    if (c == 3) error=2;
    return upper((char)c);
}
static int yes(void)
{
    int c;
    do { c=key(); } while (c != 'Y' && c != 'N' && !error);
    text(c == 'Y' ? "Y\r\n" : "N\r\n");
    return c == 'Y' && !error;
}
/* DOS 3.30 XCOPY.EXE: "%9d File(s) copied" (compat33-layout/XC1.TXT). */
static void number(unsigned n)
{
    char buf[12]; unsigned at=11;
    buf[at]=0;
    do { buf[--at]=(char)('0'+n%10); n/=10; } while (n);
    while (at > 2) buf[--at]=' ';
    text(buf+at);
}

/* Canonical absolute DOS text "D:\\PATH" (no links in FAT), the dospath.h
 * resolver ATTRIB also uses. Dot/dotdot resolve before the self/cyclic guard,
 * including aliases through a drive's working directory. The drive is ALWAYS
 * explicit: audit L032, a D: target written under A:'s tree, came from the
 * former drive-stripping resolver. CHDIR validates existing directories;
 * file services validate leaf names. MS-DOS 3.3 Reference pp4-11, 127. */
static int drive_cwd(unsigned drive, char out[64])
{
    du_regs r={0x4700,0,0,drive+1,(uintptr_t)out};
    out[0]=0;
    return du_call(&r) ? -1 : 0;
}
static int absolute(const char *in, char out[CAP])
{
    int rc=dospath_full(in,default_drive,drive_cwd,out,CAP);
    if (rc == DOSPATH_TOO_LONG) error=4;
    return rc == DOSPATH_OK;
}
static int join(char out[CAP], const char *dir, const char *leaf)
{
    unsigned n=length(dir), k=length(leaf);
    if (n+k+2 > CAP) { error=4; return 0; }
    if (!put(out,dir)) return 0;
    if (n && out[n-1] != '\\') out[n++]='\\';
    for (unsigned i=0; i<=k; i++) out[n+i]=leaf[i];
    return 1;
}
/* Probe by CHDIR, then restore THAT drive's directory: CHDIR d:path moves
 * only drive d's working directory (MS-DOS 3.3 Reference p.41). */
static int directory(const char *p)
{
    char back[CAP]={p[0],':',0};
    if (!absolute(back,back)) return 0;
    int ok=call(0x3b00,0,0,(uintptr_t)p) >= 0;
    if (ok && call(0x3b00,0,0,(uintptr_t)back) < 0) error=4;
    return ok;
}
static int ensure_dir(const char *p)
{
    if (directory(p)) return 1;
    char parent[CAP];
    if (!put(parent,p)) return 0;
    dospath_parent(parent);
    if (equal(parent,p) || !ensure_dir(parent)) return 0;
    if (call(0x3900,0,0,(uintptr_t)p) < 0) {
        line(MSG_DOS_0017); error=5; return 0;
    }
    return 1;
}

/* Same AH=1A/4E/4F DTA contract as dir_program.asm. Error propagation matters:
 * a disk error must never masquerade as an empty subdirectory. */
static int nth(const char *spec, unsigned attr, unsigned n, find_data_t *out)
{
    call(0x1a00,0,0,(uintptr_t)&dta);
    int rc=call(0x4e00,0,attr,(uintptr_t)spec);
    while (rc >= 0 && n--) rc=call(0x4f00,0,0,0);
    if (rc < 0) {
        if (rc != -2 && rc != -18) error=5;
        return 0;
    }
    *out=dta;
    return 1;
}
static int visible(const find_data_t *fd)
{
    return !(fd->attr & 14) && !equal(fd->fname,".") && !equal(fd->fname,"..");
}

/* /D is inclusive, with the US DOS 3.3 mm-dd-yy[yy] DATE format. FAT dates
 * already compare chronologically as packed unsigned integers (AH=57h/DTA).
 * DOS country formats belong to the kernel's country setting. */
static int parse_date(const char *s)
{
    unsigned val[3]={0,0,0}, part=0, digits=0;
    for (; *s; s++) {
        if (*s >= '0' && *s <= '9') {
            if (++digits > 4) return 0;
            val[part]=val[part]*10+(unsigned)(*s-'0');
        } else if ((*s == '-' || *s == '/') && part < 2 && digits) {
            part++; digits=0;
        } else return 0;
    }
    if (part != 2 || !digits) return 0;
    unsigned m=val[0], d=val[1], y=val[2];
    if (y < 100) y+=y < 80 ? 2000 : 1900;
    if (y < 1980 || y > 2079 || m < 1 || m > 12) return 0;
    static const unsigned char days[]={31,28,31,30,31,30,31,31,30,31,30,31};
    unsigned max=days[m-1]+(m == 2 && y%4 == 0);
    if (!d || d > max) return 0;
    date_min=((y-1980)<<9)|(m<<5)|d;
    return 1;
}
static int selected(const find_data_t *fd)
{
    if (!visible(fd) || (fd->attr & 16)) return 0;
    if ((flags & A_ARCHIVE) && !(fd->attr & 32)) return 0;
    if (fd->fdate < date_min) return 0;
    return 1;
}

/* Resolve an existing entry through public DOS services. GETCWD returns
 * the directory's on-disk spelling after CHDIR; FINDFIRST returns its 8.3
 * leaf. FAT has no hard links. Reference: dos33/reference/self-alias and
 * compat33/NAMES, IBM DOS 3.30 TR AH=3B/47/4E. Never compare user path text
 * to authorize truncation, including overlong directory components. */
static int entry_name(const char *path, char out[CAP])
{
    char parent[CAP], back[CAP], cwd[64], leaf[13];
    unsigned start=3;
    if (!put(parent,path)) return -1;
    for (unsigned i=3; path[i]; i++) if (path[i]=='\\') start=i+1;
    unsigned n=0, i=start;
    while (path[i] && path[i]!='.' && n<8) leaf[n++]=path[i++];
    while (path[i] && path[i]!='.') i++;
    if (path[i]=='.' && path[i+1]) {
        leaf[n++]='.';
        for (unsigned e=0; path[++i] && e<3; e++) leaf[n++]=path[i];
    }
    leaf[n]=0;
    dospath_parent(parent);
    back[0]=path[0]; back[1]=':'; back[2]=0;
    if (!absolute(back,back)) return -1;
    if (call(0x3b00,0,0,(uintptr_t)parent)<0) return 0;
    int ok=drive_cwd((unsigned)(path[0]-'A'),cwd)>=0;
    if (call(0x3b00,0,0,(uintptr_t)back)<0) { error=5; return -1; }
    if (!ok) return -1;
    parent[0]=path[0]; parent[1]=':'; parent[2]='\\'; parent[3]=0;
    if (!join(parent,parent,cwd) || !join(out,parent,leaf)) return -1;
    find_data_t found;
    if (!nth(out,7,0,&found)) return error ? -1 : 0;
    if (!join(out,parent,found.fname)) return -1;
    return 1;
}

/* Operator retention requirement (gze1f/fl0f3): publish only a completely
 * read, written, closed and verified source. Genuine DOS 3.30 large-file
 * capture: tests/compat33-large. AH=5B/41/56 are published DOS services;
 * mtools readback grades the transaction independently of this code. */
static int rename_file(const char *from, const char *to)
{
    du_regs r={0x5600,0,0,(uintptr_t)from,(uintptr_t)to};
    return du_call(&r) ? -(int)(r.a & 65535) : 0;
}
static void recovery(const char *path)
{
    /* Keep an unretired file and disclose its actual path, never silently
     * lose it or revisit a name after ownership has been relinquished. */
    text(path); text("\r\n"); error=5;
}
static void discard(char path[CAP])
{
    if (!path[0]) return;
    /* Only paths acquired by CREATE_NEW enter here. A staged copy may have
     * inherited read-only; clear that bit before retiring our own entry. */
    if (call(0x4301,0,0,(uintptr_t)path)<0 || call(0x4100,0,0,(uintptr_t)path)<0)
        recovery(path);
    path[0]=0;
}
static int reserve(const char *parent, const char *dst, const char *ext, char path[CAP])
{
    static const char hex[]="0123456789ABCDEF";
    char leaf[]="XCOPY000.TMP";
    path[0]=0;
    for (unsigned n=0; n<4096; n++) {
        leaf[5]=hex[n>>8]; leaf[6]=hex[(n>>4)&15]; leaf[7]=hex[n&15];
        for (unsigned j=0; j<3; j++) leaf[9+j]=ext[j];
        char candidate[CAP];
        if (!join(candidate,parent,leaf)) return -1;
        int h=call(0x5b00,0,0,(uintptr_t)candidate);
        if (h == -80) continue;  /* foreign file: never truncate or remove */
        if (h < 0) { error=5; return -1; }
        if (!put(path,candidate)) { call(0x3e00,(unsigned)h,0,0); return -1; }
        /* DOS truncates long leaf names to 8.3. Do not choose a staging
         * name that aliases an absent destination supplied by the caller. */
        char resolved[CAP], staged[CAP];
        int target=entry_name(dst,resolved), own=entry_name(path,staged);
        if (target<0 || own!=1) {
            call(0x3e00,(unsigned)h,0,0); error=5; discard(path); return -1;
        }
        if (target && equal(resolved,staged)) {
            if (call(0x3e00,(unsigned)h,0,0)<0) error=5;
            discard(path);
            if (error) return -1;
            continue;
        }
        return h;
    }
    error=5;
    return -1;
}

static int transfer(const char *src, const char *dst, const find_data_t *fd)
{
    unsigned char buf[2048], verify[2048];
    char source_entry[CAP], target_entry[CAP];
    int source_found=entry_name(src,source_entry);
    int target_found=entry_name(dst,target_entry);
    if (source_found<0 || target_found<0) { error=5; return 0; }
    if (source_found && target_found && equal(source_entry,target_entry)) {
        line(MSG_DOS_0020); error=4; return 0;
    }
    if (flags & P_PROMPT) {
        text(src+2); text(" (Y/N?)");
        if (!yes()) return 0;
    }
    if (target_found) {
        du_regs r={0x4300,0,0,(uintptr_t)dst,0};
        if (du_call(&r) || (r.c & 1)) { error=5; return 0; }
    }
    char parent[CAP], stage[CAP]={0}, backup[CAP]={0};
    if (!put(parent,dst)) return 0;
    dospath_parent(parent);
    if (!ensure_dir(parent)) return 0;
    int in=call(0x3d00,0,0,(uintptr_t)src);
    if (in < 0) { error=5; return 0; }
    int out=reserve(parent,dst,"TMP",stage);
    if (out < 0) { call(0x3e00,(unsigned)in,0,0); return 0; }
    for (;;) {
        int n=call(0x3f00,(unsigned)in,sizeof(buf),(uintptr_t)buf);
        if (n < 0) { error=5; break; }
        if (!n) break;
        int w=call(0x4000,(unsigned)out,(unsigned)n,(uintptr_t)buf);
        if (w != n) { if (w >= 0) error_full=1; error=5; break; }
    }
    /* Ref: MS-DOS 3.3 Reference p.50; IBM DOS 3.30 TR p.6-208,
     * AH=57h CX=time, DX=date; mcopy -m independently supplies the words. */
    if (!error) {
        du_regs r={0x5701,(unsigned)out,fd->ftime,fd->fdate,0};
        if (du_call(&r)) error=5;
    }
    if (call(0x3e00,(unsigned)out,0,0) < 0) error=5;
    if (call(0x3e00,(unsigned)in,0,0) < 0) error=5;
    if (error) { discard(stage); return 0; }
    if (flags & V_VERIFY) {
        in=call(0x3d00,0,0,(uintptr_t)src);
        out=call(0x3d00,0,0,(uintptr_t)stage);
        if (in < 0 || out < 0) error=5;
        while (!error) {
            int n=call(0x3f00,(unsigned)in,sizeof(buf),(uintptr_t)buf);
            int k=call(0x3f00,(unsigned)out,sizeof(verify),(uintptr_t)verify);
            if (n < 0 || k != n) { error=5; break; }
            for (int i=0; i<n; i++) if (buf[i] != verify[i]) { error=5; break; }
            if (!n) break;
        }
        if (in >= 0 && call(0x3e00,(unsigned)in,0,0)<0) error=5;
        if (out >= 0 && call(0x3e00,(unsigned)out,0,0)<0) error=5;
    }
    if (error) { discard(stage); return 0; }
    /* mcopy oracle: archive is set and the source read-only bit survives. */
    if (call(0x4301,0,(fd->attr & 1)|32,(uintptr_t)stage)<0) {
        error=5; discard(stage); return 0;
    }
    /* No more source reads can fail. Keep the old entry under a uniquely
     * acquired backup name until the completed stage has its final name. */
    if (target_found) {
        int h=reserve(parent,dst,"BAK",backup);
        if (h<0) { discard(stage); return 0; }
        if (call(0x3e00,(unsigned)h,0,0)<0) { error=5; discard(backup); discard(stage); return 0; }
        if (call(0x4100,0,0,(uintptr_t)backup)<0) {
            recovery(backup); discard(stage); return 0;
        }
        if (rename_file(dst,backup)<0) { error=5; backup[0]=0; discard(stage); return 0; }
    }
    if (rename_file(stage,dst)<0) {
        error=5;
        if (backup[0] && rename_file(backup,dst)<0) recovery(backup);
        backup[0]=0;  /* either restored, or disclosed and left untouched */
        discard(stage);
        return 0;
    }
    stage[0]=0;  /* ownership followed the rename; this name is now free */
    discard(backup);
    if (error) return 0;
    if (flags & M_CLEAR) {
        if (call(0x4301,0,fd->attr & ~32u,(uintptr_t)src) < 0) { error=5; return 0; }
    }
    copied++;
    if (!(flags & P_PROMPT)) line(src+2);
    return 1;
}

/* Empty directories are created eagerly ONLY for /S /E. Otherwise directories
 * appear lazily when an accepted file needs them, pruning whole empty trees
 * and directories whose files fail the wildcard/archive/date filters. */
static void copy_dir(const char *src, const char *dst, const char *target_file, unsigned depth)
{
    if (depth > 32) { error=4; return; }
    char spec[CAP], from[CAP], to[CAP]; find_data_t fd;
    if (!join(spec,src,pattern)) return;
    for (unsigned n=0; !error && nth(spec,0,n,&fd); n++) {
        if (!selected(&fd)) continue;
        if (!join(from,src,fd.fname)) return;
        if (target_file) { if (!put(to,target_file)) return; }
        else if (!join(to,dst,fd.fname)) return;
        transfer(from,to,&fd);
    }
    if (!(flags & S_RECURSE) || error) return;
    if (!join(spec,src,"*.*")) return;
    for (unsigned n=0; !error && nth(spec,16,n,&fd); n++) {
        if (!visible(&fd) || !(fd.attr & 16)) continue;
        if (!join(from,src,fd.fname) || !join(to,dst,fd.fname)) return;
        if ((flags & E_EMPTY) && !ensure_dir(to)) return;
        copy_dir(from,to,0,depth+1);
    }
}

/* TREE's layout is genuine DOS 3.30 TREE.COM, byte for byte, captured in
 * xcopy/tests/compat33-tree (initech-t3e5j). Names are blank-padded 8.3
 * columns, a directory's missing extension leaving the dot blank; a line
 * list continues in column 19; the root gets no Path: block; a lone LF
 * follows each block, as in the original. */
static void tree_name(const char *fname)
{
    char out[13]; unsigned i=0, j=0;
    for (; i<12; i++) out[i]=' ';
    out[12]=0;
    while (fname[j] && fname[j] != '.' && j < 8) { out[j]=fname[j]; j++; }
    while (fname[j] && fname[j] != '.') j++;
    if (fname[j] == '.') {
        out[8]='.'; j++;
        for (i=9; fname[j] && i<12; ) out[i++]=fname[j++];
    }
    text(out);
}
static unsigned tree_list(const char *spec, int dirs)
{
    find_data_t fd; unsigned count=0;
    for (unsigned n=0; !error && nth(spec,dirs ? 16 : 0,n,&fd); n++) {
        if (!visible(&fd) || !(fd.attr & 16) != !dirs) continue;
        text(count++ ? "\r\n                  " : "");
        tree_name(fd.fname);
    }
    return count;
}
static void tree_dir(const char *path, int files, unsigned depth)
{
    if (depth > 32) { error=4; return; }
    char spec[CAP], child[CAP]; find_data_t fd;
    if (!join(spec,path,"*.*")) return;
    if (depth) {
        text("Path: "); text(path+2);
        text("\r\n\nSub-directories:  ");
        if (!tree_list(spec,1)) text("None");
        text("\r\n");
        if (files) {
            text("\r\nFiles:            ");
            if (!tree_list(spec,0)) text("None");
            text("\r\n");
        }
        text("\r\n\n\n");
    }
    for (unsigned n=0; !error && nth(spec,16,n,&fd); n++) {
        if (!visible(&fd) || !(fd.attr & 16)) continue;
        if (!join(child,path,fd.fname)) return;
        tree_dir(child,files,depth+1);
    }
}
static void tree_root(const char *root, int files)
{
    find_data_t fd; char spec[CAP]; unsigned subdirs=0;
    if (!join(spec,root,"*.*")) return;
    text("\r\nDIRECTORY PATH LISTING FOR VOLUME ");
    for (unsigned n=0; nth(spec,8,n,&fd); n++) {
        if (fd.attr & 8) {   /* the walked drive's label (L014), 11 columns */
            char label[12]; unsigned i=0, j=0;
            for (; fd.fname[j] && i<11; j++) if (j != 8 || fd.fname[j] != '.') label[i++]=fd.fname[j];
            while (i<11) label[i++]=' ';
            label[11]=0; text(label);
            break;
        }
    }
    if (files) {
        unsigned n=0;
        for (; !error && nth(spec,0,n,&fd); n++) if (visible(&fd) && !(fd.attr & 16)) break;
        if (nth(spec,0,n,&fd)) {
            text("\r\n\nFiles:            "); tree_list(spec,0); text("\r\n");
        }
    }
    for (unsigned n=0; !error && nth(spec,16,n,&fd); n++)
        if (visible(&fd) && (fd.attr & 16)) subdirs++;
    if (!subdirs) {
        /* Written to the console, past any redirection (r-u2 screen). */
        const char none[]="No sub-directories exist\r\n";
        call(0x4000,2,sizeof none-1,(uintptr_t)none);
        return;
    }
    text("\r\n\n");
    tree_dir(root,files,0);
}

int du_main(int tree, char *tail)
{
    char source[CAP]="", target[CAP]="", src[CAP], dst[CAP];
    unsigned operands=0; int files=0;
    flags=0; copied=0; date_min=0; error=0; error_full=0;
    du_regs r={0x1900,0,0,0,0};   /* AH=19h: the default drive (0=A:) */
    du_call(&r);
    default_drive=r.a & 255;
    /* Tokenize operands and adjacent switches (/S/E is valid period syntax).
     * Date slashes, if used, are consumed inside /D's token. */
    char *p=tail;
    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (*p == '/') {
            p++; char opt=upper(*p++);
            if (tree) {
                if (opt != 'F') goto invalid;
                files=1;
            } else if (opt == 'D' && *p == ':') {
                char date[24]; unsigned n=0; p++;
                while (*p && *p != ' ' && *p != '\t') {
                    if (*p == '/' && (p[1] < '0' || p[1] > '9')) break;
                    if (n+1 >= sizeof(date)) goto invalid;
                    date[n++]=*p++;
                }
                date[n]=0;
                if (!parse_date(date)) goto invalid;
            } else {
                switch (opt) {
                    case 'S': flags|=S_RECURSE; break;
                    case 'E': flags|=E_EMPTY; break;
                    case 'A': flags|=A_ARCHIVE; flags&=~M_CLEAR; break;
                    case 'M': flags|=A_ARCHIVE|M_CLEAR; break;
                    case 'P': flags|=P_PROMPT; break;
                    case 'V': flags|=V_VERIFY; break;
                    case 'W': flags|=W_WAIT; break;
                    default: goto invalid;
                }
            }
            if (*p && *p != '/' && *p != ' ' && *p != '\t') goto invalid;
        } else {
            char *out=operands == 0 ? source : target; unsigned n=0;
            if (++operands > (tree ? 1u : 2u)) goto parameters;
            while (*p && *p != '/' && *p != ' ' && *p != '\t') {
                if (n+1 >= CAP) goto invalid;
                out[n++]=*p++;
            }
            out[n]=0;
        }
    }
    if (tree) {
        /* TREE [d:] lists the whole drive (MS-DOS 3.3 Reference p.122):
         * an empty operand or a bare "d:" names that drive's root. */
        char root[4]={'\\',0,0,0};
        if (*source) {
            /* DOS 3.30 TREEPATH/TREEF refuse a pathname, even with /F. */
            if (source[1] != ':' || source[2]) { line(MSG_DOS_0064); return 0; }
            root[0]=source[0]; root[1]=':'; root[2]='\\';
        }
        if (!absolute(root,src) || !directory(src)) goto path_error;
        tree_root(src,files);
        return error;
    }
    if (!operands) goto parameters;
    if ((flags & E_EMPTY) && !(flags & S_RECURSE)) goto invalid;
    if (flags & W_WAIT) {
        line("Press any key when ready to start"); line("copying files");
        key(); if (error) return error;
    }
    if (!absolute(source,src) || !absolute(*target ? target : ".",dst)) goto invalid;
    if (directory(src)) {
        pattern[0]='*'; pattern[1]='.'; pattern[2]='*'; pattern[3]=0;
    } else {
        unsigned n=length(src), split=n;
        while (split && src[split-1] != '\\') split--;
        if (n-split >= sizeof(pattern)) goto invalid;
        for (unsigned i=0; i<=n-split; i++) pattern[i]=src[split+i];
        dospath_parent(src);
        if (!directory(src)) goto path_error;
    }
    char spec[CAP], target_file[CAP]; find_data_t fd;
    if (!join(spec,src,pattern)) goto invalid;
    if (!nth(spec,0,0,&fd)) {
        if (error) return error;
        if (!(flags & S_RECURSE)) { number(0); line(MSG_DOS_0024 "copied"); return 1; }
    }
    int isdir=directory(dst);
    unsigned tlen=length(target);
    int trailing=tlen && (target[tlen-1] == '\\' || target[tlen-1] == ':');
    int exists=call(0x4300,0,0,(uintptr_t)dst) >= 0;
    if (!isdir && !exists && !trailing) {
        /* DOS 3.30 names the last component, in capitals, over three
         * lines, and echoes the key as typed (compat33-layout/XC2.TXT). */
        unsigned leaf=tlen;
        while (leaf && target[leaf-1] != '\\' && target[leaf-1] != ':') leaf--;
        char name[CAP]; unsigned k=0;
        while (target[leaf+k] && k+1 < CAP) { name[k]=upper(target[leaf+k]); k++; }
        name[k]=0;
        text("\r\nDoes "); text(name); text(" specify a file name\r\n");
        text("or directory name on the target\r\n(F = file, D = directory)? ");
        int c;
        do { c=key(); } while (!error && c != 'F' && c != 'D');
        if (error) { text("\r\n"); return error; }
        char echo[4]={(char)typed,'\r','\n',0};
        text(echo);
        isdir=c == 'D';
    } else if (trailing) isdir=1;
    if ((flags & S_RECURSE) && isdir) {
        unsigned n=length(src);
        if (equal(src,dst) || n == 3 ||   /* the "D:\\" root */
            (length(dst)>n && dst[n] == '\\')) {
            int prefix=1;
            for (unsigned i=0; i<n && dst[i]; i++) if (dst[i] != src[i]) prefix=0;
            if (prefix) {
                line(MSG_DOS_0050); return 4;
            }
        }
    }
    if (!isdir && (flags & S_RECURSE)) goto invalid;
    if (isdir && (flags & E_EMPTY) && !ensure_dir(dst)) return error;
    if (!isdir) {
        if (!put(target_file,dst)) return error;
        /* Multiple sources cannot be collapsed onto one file. */
        if (nth(spec,0,1,&fd)) goto invalid;
    }
    text("\r\nReading source file(s)...\r\n");
    copy_dir(src,dst,isdir ? 0 : target_file,0);
    /* Appendix F (p.337) assigns Insufficient disk space to Xcopy. */
    if (error == 5) line(error_full ? MSG_DOS_0005 : MSG_DOS_0009);
    number(copied); line(MSG_DOS_0024 "copied");
    return error ? error : copied ? 0 : 1;
invalid:
    line(MSG_DOS_0051); return 4;
parameters:
    line(MSG_DOS_0038); return 4;
path_error:
    line(MSG_DOS_0039); return 4;
}
