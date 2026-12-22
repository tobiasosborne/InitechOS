#include "environment.h"
/* command.c -- InitechDOS COMMAND.COM-alike interactive shell (the A:\> REPL).
 *
 * beads: initech-7pc. M2 capstone (PRD Sec 6.1). See command.h for the full
 *        citation block + the host-testability seam rationale.
 * Ref:   ADR-0003 DEC-11/DEC-12 + Appendix D; DOS 3.3 COMMAND.COM behaviour;
 *        kernel/include/dos_messages.json (MSG-DOS-0002/0003); kernel/include/find_data.h (the
 *        43-byte DTA find-record); kernel/tests/data/int21h_calling_convention.json (DEC-04a
 *        flat ABI: AH=func, EBX=handle, ECX=count, EDX=flat ptr, EAX=ret, CF).
 *        the repository contract, the repository contract (fail loud), the repository contract, the repository contract.
 *
 * ARTIFACT code: freestanding (-ffreestanding -nostdlib), <stdint.h> only. The
 * pure logic (cmd_*) carries NO asm + NO I/O so the SAME TU compiles HOSTED for
 * os/initechdos/test_command.c. The REPL + its `int $0x21` wrappers are kernel-only,
 * guarded by COMMAND_KERNEL_REPL so the host build never sees inline asm.
 */

#include "command.h"
#include "dos_structs.h"   /* DIR_ATTR_DIRECTORY -- the DIR formatter's attr bit */
#include "dos_messages.h"  /* MSG_DOS_* controlled diagnostics (DEC-13; -Ibuild) */
#include "env.h"           /* env_store_t, env_init/set/get/unset/count/entry    */

/* ---- PURE shell logic (host-testable; the test_command.c oracle drives these) */

char cmd_upcase_char(char c)
{
    if (c >= 'a' && c <= 'z') {
        return (char)(c - 'a' + 'A');
    }
    return c;
}

void cmd_upcase_str(char *s)
{
    if (s == 0) {
        return;
    }
    for (; *s; s++) {
        *s = cmd_upcase_char(*s);
    }
}

static int is_space(char c)
{
    return c == ' ' || c == '\t';
}

cmd_kind_t cmd_classify(const char *upper_command)
{
    if (upper_command == 0 || upper_command[0] == '\0') {
        return CMD_EMPTY;
    }
    /* Reference pp.46-47. COMMAND and COMMAND.COM name the native secondary
     * entry; a foreign 16-bit interpreter is never executed (DEC-08). */
    const char *s=upper_command;
    if (s[0]=='C' && s[1]=='O' && s[2]=='M' && s[3]=='M' &&
        s[4]=='A' && s[5]=='N' && s[6]=='D' &&
        (!s[7] || (s[7]=='.' && s[8]=='C' && s[9]=='O' && s[10]=='M' && !s[11])))
        return CMD_COMMAND;
    /* A tiny hand-rolled strcmp keeps this freestanding (no libc). */
    struct { const char *name; cmd_kind_t kind; } table[] = {
        { "COMMAND", CMD_COMMAND }, /* Reference pp.46-47; the early check above
                                      * also admits COMMAND.COM -- the row keeps
                                      * the shipped-command inventory honest. */
        { "DIR",   CMD_DIR  },
        { "PATH",  CMD_PATH }, /* MS-DOS 3.3 Reference p.97 / PDF182. */
        { "VOL",   CMD_VOL  }, /* MS-DOS 3.3 User's Guide p.126 / PDF211 */
        { "TYPE",  CMD_TYPE },
        { "CD",    CMD_CD   },
        { "CHDIR", CMD_CD   },   /* CHDIR is the long form of CD (DOS) */
        /* MD/RD + their long forms map to the directory built-ins (beads
         * initech-ut6d). The CMD_MUTATE_NO_MDRD mutant DROPS these four rows so
         * "MD"/"RD" fall through to CMD_EXTERNAL -> the classify oracle goes RED
         * (the repository contract). NEVER dropped in a real build. */
        { "MD",    CMD_MD   },
        { "MKDIR", CMD_MD   },   /* MKDIR is the long form of MD (DOS) */
        { "RD",    CMD_RD   },
        { "RMDIR", CMD_RD   },   /* RMDIR is the long form of RD (DOS) */
        { "CLS",   CMD_CLS  },
        { "VER",   CMD_VER  },
        { "FLAIR", CMD_FLAIR },
        { "ECHO",  CMD_ECHO },
        { "CTTY",  CMD_CTTY },
        { "BREAK", CMD_BREAK },  /* BREAK [ON|OFF] -- CTRL-BREAK state (AH=33h; DEC-16) */
        { "VERIFY", CMD_VERIFY },
        { "EXIT",  CMD_EXIT },
        /* SET [NAME[=VALUE]] -- list/assign/clear/query env vars (beads
         * initech-1i0x Tranche E inc 2). The CMD_MUTATE_NO_SET mutant DROPS
         * this row so "SET" falls through to CMD_EXTERNAL -> the classify
         * oracle goes RED (the repository contract). NEVER dropped in a real build. */
        { "SET",    CMD_SET    },
        /* PROMPT [template] -- set/reset the $P$G prompt string (beads
         * initech-dibc; ADR-0003 DEC-12). The CMD_MUTATE_NO_PROMPT mutant
         * DROPS this row so "PROMPT" falls through to CMD_EXTERNAL -> the
         * classify oracle goes RED (the repository contract). NEVER dropped in a real build. */
        { "PROMPT", CMD_PROMPT },
        /* COPY <src> <dst> -- single-file copy via 3Dh/3Ch/3Fh/40h/3Eh (beads
         * initech-hpls, Tranche F). The CMD_MUTATE_NO_COPY mutant DROPS this row
         * so "COPY" falls through to CMD_EXTERNAL -> the classify oracle goes RED
         * (the repository contract). NEVER dropped in a real build. */
        { "COPY",  CMD_COPY },
        /* DEL/ERASE <name> -- delete file(s) via 41h (wildcard: 4Eh/4Fh loop)
         * (beads initech-hpls, Tranche F). The CMD_MUTATE_NO_DEL mutant DROPS
         * BOTH rows so "DEL"/"ERASE" fall through to CMD_EXTERNAL -> the classify
         * oracle goes RED (the repository contract). NEVER dropped in a real build. */
        { "DEL",   CMD_DEL  },
        { "ERASE", CMD_DEL  },   /* ERASE is the long form of DEL (DOS) */
        /* REN/RENAME <old> <new> -- same-dir dir-entry rename via 56h (beads
         * initech-fyox, Tranche F). The CMD_MUTATE_NO_REN mutant DROPS BOTH rows
         * so "REN"/"RENAME" fall through to CMD_EXTERNAL -> the classify oracle
         * goes RED (the repository contract). NEVER dropped in a real build. */
        { "REN",    CMD_REN },
        { "RENAME", CMD_REN },   /* RENAME is the long form of REN (DOS) */
        /* DATE [MM-DD-YY[YY]] -- show/set the system date via 2Ah/2Bh (beads
         * initech-uy4l, Tranche F). The CMD_MUTATE_NO_DATE mutant DROPS this row
         * so "DATE" falls through to CMD_EXTERNAL -> the classify oracle goes RED
         * (the repository contract). NEVER dropped in a real build. */
        { "DATE",  CMD_DATE },
        /* TIME [HH:MM[:SS]] -- show/set the system time via 2Ch/2Dh (beads
         * initech-uy4l, Tranche F). The CMD_MUTATE_NO_TIME mutant DROPS this row
         * so "TIME" falls through to CMD_EXTERNAL -> the classify oracle goes RED
         * (the repository contract). NEVER dropped in a real build. */
        { "TIME",  CMD_TIME },
    };
    for (unsigned i = 0; i < sizeof(table) / sizeof(table[0]); i++) {
        const char *a = upper_command;
        const char *b = table[i].name;
        while (*a && *b && *a == *b) {
            a++; b++;
        }
        if (*a == '\0' && *b == '\0') {
            return table[i].kind;
        }
    }
    return CMD_EXTERNAL;
}

void cmd_parse(const char *line, cmd_line_t *out)
{
    int i;

    /* Defensive init (the repository contract): never leave the output uninitialized. */
    out->command[0] = '\0';
    out->arg[0]     = '\0';
    out->tail[0]    = '\0';
    out->kind       = CMD_EMPTY;

    if (line == 0) {
        return;
    }

    const char *p = line;
    while (is_space(*p)) {           /* skip leading whitespace */
        p++;
    }

    /* Copy the command word (up to the first space), upper-casing as we go.
     * Clamp to CMD_TOKEN_MAX-1 so an absurdly long word cannot overflow. */
    i = 0;
    while (*p && !is_space(*p) && i < CMD_TOKEN_MAX - 1) {
        /* MS-DOS 3.3 Reference p.57 (DIR[/P][/W]), p.97 (PATH;),
         * Guide p.48 (PATH=...). Preserve the adjacent delimiter as the
         * operand; executable path names retain the ordinary tokenizer. */
        if ((*p == '.' && i == 2 && out->command[0] == 'C' &&
             out->command[1] == 'D') ||
            (*p == '/' && i == 3 && out->command[0] == 'D' &&
             out->command[1] == 'I' && out->command[2] == 'R') ||
            ((*p == ';' || *p == '=') && i == 4 && out->command[0] == 'P' &&
             out->command[1] == 'A' && out->command[2] == 'T' && out->command[3] == 'H'))
            break;
        out->command[i++] = cmd_upcase_char(*p);
        p++;
    }
    out->command[i] = '\0';
    /* If the word was longer than the clamp, swallow the rest of it so it does
     * not bleed into arg (it is already a non-recognized command anyway). */
    if (i == CMD_TOKEN_MAX - 1)
        while (*p && !is_space(*p)) p++;

    /* DOS command tail (initech-456): capture the verbatim remainder -- INCLUDING
     * the leading separator space(s) -- BEFORE arg's leading-space trim below.
     * This is exactly what real DOS copies to the child PSP:80h. `arg` stays the
     * trimmed form the builtins want; `tail` is what an EXEC'd child reads. */
    {
        int t = 0;
        const char *q = p;
        while (*q && t < CMD_LINE_MAX - 1) {
            out->tail[t++] = *q++;
        }
        out->tail[t] = '\0';
    }

    while (is_space(*p)) {           /* skip the spaces after the command */
        p++;
    }

    /* Copy the rest verbatim (case preserved -- ECHO needs it). */
    i = 0;
    while (*p && i < CMD_LINE_MAX - 1) {
        out->arg[i++] = *p++;
    }
    out->arg[i] = '\0';

    out->kind = cmd_classify(out->command);
}

int cmd_first_token(const char *arg, char *out)
{
    int i = 0;
    const char *p = arg;

    out[0] = '\0';
    if (arg == 0) {
        return 0;
    }
    while (is_space(*p)) {            /* skip any leading spaces */
        p++;
    }
    while (*p && !is_space(*p) && i < CMD_TOKEN_MAX - 1) {
        out[i++] = *p++;
    }
    out[i] = '\0';
    return i;
}

/* Captured DOS 3.30 (dos33/reference/datetime*): BREAK takes no operand
 * (query) or exactly one ON/OFF token; anything else is invalid and the
 * flag is left unchanged. Returns 0 query, 1 ON, 2 OFF, -1 invalid. */
int cmd_break_parse(const char *arg)
{
    char token[CMD_TOKEN_MAX];
    const char *p = arg;
    int n, i = 0;
    if (arg == 0) return 0;
    n = cmd_first_token(arg, token);
    if (n == 0) return 0;
    while (is_space(*p)) p++;
    while (*p && !is_space(*p)) p++;
    while (is_space(*p)) p++;
    if (*p != '\0') return -1;          /* a second operand is invalid */
    while (token[i]) { token[i] = cmd_upcase_char(token[i]); i++; }
    if (token[0] == 'O' && token[1] == 'N' && token[2] == '\0') return 1;
    if (token[0] == 'O' && token[1] == 'F' && token[2] == 'F' && token[3] == '\0') return 2;
    return -1;
}

int cmd_append_com(const char *name, char *out)
{
    int n = 0;
    int has_dot = 0;
    const char *p;

    if (name == 0) {
        out[0] = '\0';
        return 0;
    }
    for (p = name; *p; p++) {
        if (*p == '.') {
            has_dot = 1;
        }
    }

    /* Copy the name. */
    for (p = name; *p && n < CMD_TOKEN_MAX - 1; p++) {
        out[n++] = *p;
    }
    if (*p != '\0') {
        /* The name itself did not fit -- never truncate into a wrong file. */
        out[0] = '\0';
        return 0;
    }

    if (!has_dot) {
        /* Append ".COM" only if it fits (n + 4 chars + NUL). */
        const char *ext = ".COM";
        if (n + 4 >= CMD_TOKEN_MAX) {
            out[0] = '\0';
            return 0;
        }
        for (const char *e = ext; *e; e++) {
            out[n++] = *e;
        }
    }
    out[n] = '\0';
    return 1;
}

/* Append an unsigned decimal to out[*pos], right-justified in `width` columns
 * (space-padded). Pure formatting helper for the DIR line. */
static void put_u_field(char *out, int *pos, uint32_t v, int width)
{
    char tmp[10];
    int n = 0;
    int pad;

    if (v == 0) {
        tmp[n++] = '0';
    } else {
        while (v > 0 && n < (int)sizeof(tmp)) {
            tmp[n++] = (char)('0' + (v % 10u));
            v /= 10u;
        }
    }
    for (pad = width - n; pad > 0; pad--) {
        out[(*pos)++] = ' ';
    }
    while (n > 0) {
        out[(*pos)++] = tmp[--n];
    }
}

static void put_text(char *out, int *pos, const char *s)
{
    while (*s) out[(*pos)++] = *s++;
}

static void put_two(char *out, int *pos, unsigned n)
{
    out[(*pos)++] = (char)('0' + n/10u);
    out[(*pos)++] = (char)('0' + n%10u);
}

/* Manual p.28 / PDF 41, measured zero-based columns documented in the
 * independent dos33_dir.golden. Tech Ref pp.5-12..13 / PDF 119..120
 * defines packed words; the displayed noon example is 12:00p. */
int cmd_format_dir_line(const char *fname, uint32_t fsize, uint8_t attr,
                        uint16_t fdate, uint16_t ftime, char *out)
{
    int pos = 0;
    int i = 0;
    const char *ext = 0;
    /* '.' and '..' are names in their own right, never extensions. */
    if (fname[0] != '.') {
        for (const char *p=fname; *p; p++) if (*p=='.') { ext=p+1; break; }
    }
    while (fname[i] && i<8 && (!ext || fname+i<ext-1)) { out[pos++]=fname[i++]; }
    while (pos<9) out[pos++]=' ';
    i=0;
    if (ext) while (ext[i] && i<3) out[pos++]=ext[i++];
    while (pos<13) out[pos++]=' ';
    /* Genuine DOS 3.30 on this product's own C: (tests/dos33/reference/
     * dir-product-disk): <DIR> at column 13, and a zero time word leaves the
     * time off, the row ending after the date. */
    if (attr & DIR_ATTR_DIRECTORY) {
        put_text(out,&pos,MSG_DOS_0026 "   ");
    } else {
        put_u_field(out, &pos, fsize, 8);
    }
    put_text(out,&pos,"  ");
    put_u_field(out,&pos,(fdate>>5)&15u,2);
    out[pos++]='-'; put_two(out,&pos,fdate&31u);
    out[pos++]='-'; put_two(out,&pos,(1980u+(fdate>>9))%100u);
    if (ftime) {
        put_text(out,&pos,"  ");
        unsigned hour=(ftime>>11)&31u;
        put_u_field(out,&pos,hour%12u ? hour%12u : 12u,2);
        out[pos++]=':'; put_two(out,&pos,(ftime>>5)&63u);
        out[pos++]=hour>=12u ? 'p' : 'a';
    }
    out[pos++] = '\r';
    out[pos++] = '\n';
    out[pos]   = '\0';
    return pos;
}

int cmd_format_dir_wide(const char *name,uint8_t attr,unsigned column,char *cell)
{
    /* OEM DOS 3.30 reference/wide: independent 8/3 fields, no directory
     * brackets, and a literal TAB after every non-fifth cell. */
    (void)attr;
    for (int i=0; i<12; ++i) cell[i]=' ';
    unsigned i=0;
    while (name[i] && (name[0]=='.' || name[i]!='.') && i<8) {
        cell[i]=name[i];++i;
    }
    const char *ext=name;
    while (*ext && *ext!='.') ++ext;
    if (*ext && name[0]!='.') {
        ++ext;
        for (unsigned j=0; j<3 && ext[j]; ++j) cell[9+j]=ext[j];
    }
    int pos=12;
    if (column!=4) cell[pos++]='\t';
    cell[pos]=0;
    return pos;
}

int cmd_format_dir_footer(uint32_t files, uint32_t free_bytes, char *out)
{
    int pos=0;
    put_u_field(out,&pos,files,9);
    put_text(out,&pos,MSG_DOS_0024);
    /* p.29 / PDF 42: count ends at 8, File(s) starts at 10, free-byte
     * number ends at 26 (the scanned illustration is the layout source). */
    put_u_field(out,&pos,free_bytes,9);
    put_text(out,&pos,MSG_DOS_0025);
    out[pos++]='\r';
    out[pos++]='\n'; out[pos]=0;
    return pos;
}

/* cmd_set_parse: PURE SET argument parser (beads initech-1i0x Tranche E inc 2).
 * Ref: DOS 3.3 COMMAND.COM SET behaviour (DEC-11 / Appendix D).
 *   ""          -> SET_OP_LIST  (print all NAME=VALUE pairs from the env).
 *   "NAME=VAL"  -> SET_OP_ASSIGN name="NAME" value="VAL" (value verbatim, may
 *                  contain further '=' characters; only the first '=' splits).
 *   "NAME="     -> SET_OP_CLEAR name="NAME" value="" (empty value -> unset).
 *   "NAME"      -> SET_OP_QUERY name="NAME" value="" (no '=' -> query current).
 * The name is copied verbatim (NOT upcased here; env_set handles upcasing).
 * Clamps: name to CMD_TOKEN_MAX-1 bytes; value to CMD_LINE_MAX-1 bytes. */
void cmd_set_parse(const char *arg, set_cmd_t *out)
{
    int ni;
    int vi;
    const char *p;

    /* Defensive init (the repository contract). */
    out->op       = SET_OP_LIST;
    out->name[0]  = '\0';
    out->value[0] = '\0';

    if (arg == 0) {
        return;
    }

    /* Skip leading whitespace (DOS SET strips leading spaces from the arg). */
    p = arg;
    while (*p == ' ' || *p == '\t') {
        p++;
    }

    /* Empty or all-whitespace arg -> LIST. */
    if (*p == '\0') {
        out->op = SET_OP_LIST;
        return;
    }

    /* Scan for '=' to determine the op.  Copy the name portion as we go.
     * Stop at '=' (delimiter), NUL (end of input), or CMD_TOKEN_MAX-1 bytes. */
    ni = 0;
    while (*p != '\0' && *p != '=' && ni < CMD_TOKEN_MAX - 1) {
        out->name[ni++] = *p++;
    }
    out->name[ni] = '\0';

    /* If we hit NUL before '=', there is no '=' at all -> QUERY. */
    if (*p == '\0') {
        out->op = SET_OP_QUERY;
        return;
    }

    /* *p == '='. Advance past it to the value. */
    p++;   /* skip the '=' */

    /* Copy the value verbatim (may contain further '=', spaces, etc.).
     * An empty string here means SET_OP_CLEAR. */
    vi = 0;
    while (*p != '\0' && vi < CMD_LINE_MAX - 1) {
        out->value[vi++] = *p++;
    }
    out->value[vi] = '\0';

    if (vi == 0) {
        out->op = SET_OP_CLEAR;
    } else {
        out->op = SET_OP_ASSIGN;
    }
}

/* ---- Tranche-F PURE parsing/formatting (host-testable) --------------------
 * Ref: DOS 3.3 COMMAND.COM (DEC-11 / Appendix D); kernel/include/int21h_register.json.
 * These carry NO asm + NO I/O so test_command.c links them directly; the REPL
 * (below, COMMAND_KERNEL_REPL) wires them to the matching int $0x21 calls. */

/* MS-DOS 3.3 Reference pp.50-52: + joins sources; /A,/B apply to the
 * preceding operand and persist; /V is global. Parse fully before any I/O.
 * Offsets into one command-sized arena avoid a source-count filesystem cap. */
int cmd_copy_parse(const char *arg, cmd_copy_t *p)
{
    unsigned used=0, mode=0; int need=1, last=-1;
    p->count=0; p->dest[0]=0; p->dest_mode=0; p->verify=0; p->joined=0;
    while (*arg) {
        while (is_space(*arg)) arg++;
        if (!*arg) break;
        if (*arg=='/') {
            char c=cmd_upcase_char(*++arg);
            if (!c) return 0;
            arg++;
            if (*arg && !is_space(*arg) && *arg!='/' && *arg!='+') return 0;
            if (c=='V') { p->verify=1; continue; }
            if (c!='A' && c!='B') return 0;
            mode=c=='A' ? 1u:2u;
            if(last>=0) p->mode[last]=(uint8_t)mode;
            else if(last==-2) p->dest_mode=(uint8_t)mode;
            continue;
        }
        if (*arg=='+') {
            if (need || p->dest[0]) return 0;
            need=1; p->joined=1; arg++; continue;
        }
        char token[CMD_TOKEN_MAX]; unsigned n=0;
        while(*arg && !is_space(*arg) && *arg!='+' && *arg!='/') {
            if(n+1>=sizeof token)return 0;
            token[n++]=cmd_upcase_char(*arg++);
        }
        token[n]=0;
        if(!n)return 0;
        if(need) {
            if(p->count>=CMD_COPY_MAX || used+n+1>sizeof p->names)return 0;
            last=(int)p->count;
            p->offset[p->count]=(uint8_t)used;
            p->mode[p->count++]=(uint8_t)mode;
            for(unsigned i=0;i<=n;i++)p->names[used++]=token[i];
            need=0;
        } else {
            if(p->dest[0])return 0;
            for(unsigned i=0;i<=n;i++)p->dest[i]=token[i];
            p->dest_mode=(uint8_t)mode; last=-2;
        }
    }
    return p->count && !need;
}

/* Reference p.104: wildcard output positions retain the source character.
 * Operate on independent 8/3 padded fields, then strip trailing pad spaces. */
int cmd_name_map(const char *source,const char *pattern,char out[13])
{
    char src[11],dst[11]; unsigned field=0,pos=0;
    for(unsigned i=0;i<11;i++)src[i]=dst[i]=' ';
    for(const char *s=source;*s;s++) {
        if(*s=='.'){field=8;pos=0;continue;}
        if(pos>=(field?3u:8u))return 0;
        src[field+pos++]=cmd_upcase_char(*s);
    }
    field=0;pos=0;
    for(const char *s=pattern;*s;s++) {
        if(*s=='.'){field=8;pos=0;continue;}
        unsigned cap=field?3u:8u;
        if(*s=='*') {
            while(pos<cap){dst[field+pos]=src[field+pos];pos++;}
            while(s[1] && s[1]!='.')s++;
            continue;
        }
        if(pos>=cap)return 0;
        dst[field+pos]=*s=='?' ? src[field+pos]:cmd_upcase_char(*s);
        pos++;
    }
    unsigned n=0,end=8;
    while(end && dst[end-1]==' ')end--;
    if(!end)return 0;
    for(unsigned i=0;i<end;i++)out[n++]=dst[i];
    end=11;while(end>8 && dst[end-1]==' ')end--;
    if(end>8){out[n++]='.';for(unsigned i=8;i<end;i++)out[n++]=dst[i];}
    out[n]=0;return 1;
}

/* cmd_pair_parse: split `arg` into its first two whitespace-delimited tokens,
 * each UPPER-CASED (DOS upcases 8.3 names). `ok` is 1 iff BOTH are non-empty.
 * Used by COPY <src> <dst> (initech-hpls) and REN <old> <new> (initech-fyox). */
void cmd_pair_parse(const char *arg, cmd_pair_t *out)
{
    const char *p;
    int i;

    /* Defensive init (the repository contract). */
    out->first[0]  = '\0';
    out->second[0] = '\0';
    out->ok        = 0;

    if (arg == 0) {
        return;
    }

    p = arg;
    while (is_space(*p)) {            /* skip leading spaces */
        p++;
    }
    i = 0;
    while (*p && !is_space(*p) && i < CMD_TOKEN_MAX - 1) {
        out->first[i++] = cmd_upcase_char(*p);
        p++;
    }
    out->first[i] = '\0';
    while (*p && !is_space(*p)) {     /* swallow an overlong first token's tail */
        p++;
    }

    while (is_space(*p)) {            /* skip the separator before token two */
        p++;
    }
    i = 0;
    while (*p && !is_space(*p) && i < CMD_TOKEN_MAX - 1) {
        out->second[i++] = cmd_upcase_char(*p);
        p++;
    }
    out->second[i] = '\0';

    /* Both operands required (a missing src or dst is a parameter-missing error). */
    out->ok = (out->first[0] != '\0' && out->second[0] != '\0') ? 1 : 0;
}

/* cmd_has_wildcard: 1 if `name` carries a DOS wildcard ('*' or '?'). DEL/ERASE
 * routes a plain name to a single UNLINK and a pattern to a FINDFIRST/NEXT loop. */
int cmd_has_wildcard(const char *name)
{
    if (name == 0) {
        return 0;
    }
    for (const char *p = name; *p; p++) {
        if (*p == '*' || *p == '?') {
            return 1;
        }
    }
    return 0;
}

/* Legacy pure text predicate (kept for the existing test-command oracle).
 * COPY's data-preservation guard uses int21_same_file on OPEN handles instead;
 * this incomplete text predicate must NEVER authorize a destructive create.
 * cmd_same_file: 1 iff operands `a` and `b` PROVABLY name the SAME file, judged
 * from the operand TEXT alone. This drives COPY's real-DOS-3.3 "File cannot be
 * copied onto itself" guard (bead initech-ojxn): a false POSITIVE would refuse a
 * legitimate copy, so the predicate NEVER reports "same" unless it can prove it;
 * a false NEGATIVE on an exotic path form is a documented residual (follow-up
 * bead), NOT a wrong refusal. InitechDOS is single-drive (A:) and exposes no
 * AH=60h TRUENAME to the shell (only AH=47h GET-CWD + a CHDIR-scoped directory
 * canon exist), so canonicalization here is text-level:
 *   - strip a leading drive prefix "X:"; the default (no prefix) drive is 'A';
 *     if the two drives DIFFER the operands are on different volumes -> 0;
 *   - strip a leading ".\\" current-directory prefix;
 *   - if NEITHER remainder has a path separator '\\' (both are bare CWD leaves),
 *     fold each to its 11-byte 8.3 key (NAME padded to 8 + EXT padded to 3, the
 *     on-disk FAT form) and compare -> catches case, FOO vs FOO., A:FOO vs FOO,
 *     FOO vs .\\FOO;
 *   - else compare the remainders VERBATIM (case already folded by the caller) ->
 *     catches identical subdir paths (SUB\\A.TXT vs SUB\\A.TXT), but NOT
 *     relative-vs-absolute (\\FOO vs FOO) -- the residual (follow-up bead).
 * Ref: bead initech-ojxn; DOS 3.3 COMMAND.COM COPY same-name check. PURE. */
/* Skip a leading drive prefix "X:"; write the (upcased) drive letter to *drive
 * ('A' when none is present -- the single InitechDOS volume) and return the
 * pointer past the prefix. */
static const char *cmd_skip_drive(const char *s, char *drive)
{
    if (s[0] != '\0' && s[1] == ':') {
        *drive = cmd_upcase_char(s[0]);
        return s + 2;
    }
    *drive = 'A';
    return s;
}

/* Skip a single leading ".\\" current-directory prefix (DOS path sep is '\\'). */
static const char *cmd_skip_dotslash(const char *s)
{
    if (s[0] == '.' && s[1] == '\\') {
        return s + 2;
    }
    return s;
}

/* 1 if `s` contains a path separator '\\' (so it is NOT a bare CWD leaf). */
static int cmd_has_sep(const char *s)
{
    for (; *s; s++) {
        if (*s == '\\') {
            return 1;
        }
    }
    return 0;
}

/* Fold a bare 8.3 leaf into its 11-byte on-disk key: NAME (<=8, space-padded) +
 * EXT (<=3, space-padded), split on the FIRST '.', UPCASED (DOS is case-blind).
 * Overlong NAME/EXT are truncated exactly as the FAT resolver stores them, so
 * FOO, FOO. and FOO.<junk> fold identically only where the 8.3 volume would
 * agree. `key` holds 11 bytes. */
static void cmd_fold_83(const char *s, char key[11])
{
    int i = 0;
    int k;

    for (k = 0; k < 11; k++) {
        key[k] = ' ';
    }
    /* NAME: up to 8 chars until '.' or end. */
    while (s[i] != '\0' && s[i] != '.' && i < 8) {
        key[i] = cmd_upcase_char(s[i]);
        i++;
    }
    /* Swallow the tail of an overlong NAME up to the '.'. */
    while (s[i] != '\0' && s[i] != '.') {
        i++;
    }
    if (s[i] == '.') {
        int e = 0;
        i++;                        /* past the '.' */
        while (s[i] != '\0' && s[i] != '.' && e < 3) {
            key[8 + e] = cmd_upcase_char(s[i]);
            i++;
            e++;
        }
    }
}

int cmd_same_file(const char *a, const char *b)
{
    char da;
    char db;
    const char *pa;
    const char *pb;
    int k;

    if (a == 0 || b == 0) {
        return 0;
    }
    pa = cmd_skip_drive(a, &da);
    pb = cmd_skip_drive(b, &db);
    if (da != db) {
        return 0;                   /* different volumes -> different files */
    }
    pa = cmd_skip_dotslash(pa);
    pb = cmd_skip_dotslash(pb);

    if (!cmd_has_sep(pa) && !cmd_has_sep(pb)) {
        char ka[11];
        char kb[11];
        cmd_fold_83(pa, ka);
        cmd_fold_83(pb, kb);
        for (k = 0; k < 11; k++) {
            if (ka[k] != kb[k]) {
                return 0;
            }
        }
        return 1;
    }
    /* A separator remains: compare the remainders case-insensitively (DOS paths
     * are case-blind). This catches identical subdir paths but does NOT resolve
     * relative-vs-absolute -- the documented residual (follow-up bead). */
    for (k = 0;; k++) {
        if (cmd_upcase_char(pa[k]) != cmd_upcase_char(pb[k])) {
            return 0;
        }
        if (pa[k] == '\0') {
            return 1;
        }
    }
}

/* Append `v` to out[*pos] as exactly `width` zero-padded decimal digits (DOS
 * date/time fields are fixed-width: MM, DD, HH, etc.). Truncates the high digits
 * if v exceeds the field width (callers range-validate first; defensive). */
static void put_u_pad0(char *out, int *pos, uint32_t v, int width)
{
    char tmp[10];
    int n = 0;
    int k;

    if (width > (int)sizeof(tmp)) {
        width = (int)sizeof(tmp);
    }
    for (k = 0; k < width; k++) {
        tmp[k] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    /* tmp holds the digits least-significant-first; emit reversed. */
    for (n = width - 1; n >= 0; n--) {
        out[(*pos)++] = tmp[n];
    }
}

int cmd_format_date(uint8_t dow, uint16_t year, uint8_t mon, uint8_t day,
                    char *out)
{
    /* DOS day-of-week abbreviations (0=Sun..6=Sat), as DATE prints them. */
    static const char *const days[7] = {
        "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"
    };
    const char *prefix = "Current date is ";
    const char *dname  = (dow <= 6u) ? days[dow] : "Sun";
    int pos = 0;
    int i;

    for (i = 0; prefix[i] != '\0'; i++) {
        out[pos++] = prefix[i];
    }
    for (i = 0; dname[i] != '\0'; i++) {
        out[pos++] = dname[i];
    }
    out[pos++] = ' ';
    /* Captured DOS 3.30 (datetime-entry): the month is space-padded to
     * width 2 ("Mon  3-02-1992"), not unpadded or zero-padded. */
    if (mon < 10u) out[pos++] = ' ';
    put_u_pad0(out, &pos, (uint32_t)mon, mon >= 10u ? 2 : 1);
    out[pos++] = '-';
    put_u_pad0(out, &pos, (uint32_t)day, 2);     /* DD */
    out[pos++] = '-';
    put_u_pad0(out, &pos, (uint32_t)year, 4);    /* YYYY */
    out[pos]   = '\0';
    return pos;
}

int cmd_format_time(uint8_t hh, uint8_t mi, uint8_t ss, uint8_t cs, char *out)
{
    const char *prefix = "Current time is ";
    int pos = 0;
    int i;

    for (i = 0; prefix[i] != '\0'; i++) {
        out[pos++] = prefix[i];
    }
    if (hh < 10u) out[pos++] = ' ';   /* captured space-padded hour */
    put_u_pad0(out, &pos, (uint32_t)hh, hh >= 10u ? 2 : 1);
    out[pos++] = ':';
    put_u_pad0(out, &pos, (uint32_t)mi, 2);       /* MM */
    out[pos++] = ':';
    put_u_pad0(out, &pos, (uint32_t)ss, 2);       /* SS */
    out[pos++] = '.';
    put_u_pad0(out, &pos, (uint32_t)cs, 2);       /* cc (centiseconds) */
    out[pos]   = '\0';
    return pos;
}

/* Parse an unsigned decimal field of 1..`maxdig` digits starting at *pp; advance
 * *pp past it. Returns 1 on at least one digit consumed (value in *out), else 0. */
static int parse_u_field(const char **pp, uint32_t *out, int maxdig)
{
    const char *p = *pp;
    uint32_t v = 0;
    int n = 0;

    while (*p >= '0' && *p <= '9' && n < maxdig) {
        v = v * 10u + (uint32_t)(*p - '0');
        p++;
        n++;
    }
    if (n == 0) {
        return 0;
    }
    *out = v;
    *pp  = p;
    return 1;
}

/* Days-in-month with a Gregorian leap-year check (the SET DATE validation also
 * runs in the kernel's rtc_encode, but DOS COMMAND.COM rejects a bad date BEFORE
 * issuing 2Bh, so we validate here too -- the repository contract: match DOS reprompt behaviour). */
static int days_in_month(uint16_t year, uint8_t mon)
{
    static const uint8_t dim[12] = {
        31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31
    };
    if (mon < 1u || mon > 12u) {
        return 0;
    }
    if (mon == 2u) {
        int leap = ((year % 4u) == 0u && (year % 100u) != 0u) ||
                   ((year % 400u) == 0u);
        return leap ? 29 : 28;
    }
    return (int)dim[mon - 1];
}

int cmd_parse_date(const char *arg, uint16_t *year, uint8_t *mon, uint8_t *day)
{
    const char *p;
    uint32_t mm = 0, dd = 0, yy = 0;

    if (arg == 0) {
        return 0;
    }
    p = arg;
    while (*p == ' ' || *p == '\t') {     /* skip leading whitespace */
        p++;
    }

    if (!parse_u_field(&p, &mm, 2)) {
        return 0;
    }
    /* Captured DOS 3.30 (datetime3): '-', '/' and '.' each separate,
     * and the two positions may differ. ':' is not a separator. */
    if (*p != '-' && *p != '/' && *p != '.') {
        return 0;
    }
    p++;
    if (!parse_u_field(&p, &dd, 2)) {
        return 0;
    }
    if (*p != '-' && *p != '/' && *p != '.') {
        return 0;
    }
    p++;
    if (!parse_u_field(&p, &yy, 4)) {
        return 0;
    }
    /* Trailing whitespace OK; anything else is a malformed date. */
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    if (*p != '\0') {
        return 0;
    }

    /* DOS two-digit-year windowing: 80..99 -> 19xx, 00..79 -> 20xx. */
    if (yy < 100u) {
        yy = (yy >= 80u) ? (1900u + yy) : (2000u + yy);
    }
    /* DOS DATE accepts years 1980..2099. */
    if (yy < 1980u || yy > 2099u) {
        return 0;
    }
    if (mm < 1u || mm > 12u) {
        return 0;
    }
    if (dd < 1u || (int)dd > days_in_month((uint16_t)yy, (uint8_t)mm)) {
        return 0;
    }

    *year = (uint16_t)yy;
    *mon  = (uint8_t)mm;
    *day  = (uint8_t)dd;
    return 1;
}

/* Genuine DOS 3.30 grammar (dos33/reference/datetime{,2,3}, initech-ubpjy):
 * HH[sep MM[sep SS[.CC]]] where sep is ':' or '.' and the hundredths
 * separator is '.' only. Each field is 1-2 digits; a bare hour is valid. */
int cmd_parse_time(const char *arg, uint8_t *hh, uint8_t *mi, uint8_t *ss,
                   uint8_t *cs)
{
    const char *p;
    uint32_t h = 0, m = 0, s = 0, c = 0;

    if (arg == 0) {
        return 0;
    }
    p = arg;
    while (*p == ' ' || *p == '\t') {
        p++;
    }

    if (!parse_u_field(&p, &h, 2)) {
        return 0;
    }
    if (*p == ':' || *p == '.') {
        p++;
        if (!parse_u_field(&p, &m, 2)) {
            return 0;
        }
        if (*p == ':' || *p == '.') {
            p++;
            if (!parse_u_field(&p, &s, 2)) {
                return 0;
            }
            if (*p == '.') {              /* hundredths need '.', never ':' */
                p++;
                if (!parse_u_field(&p, &c, 2)) {
                    return 0;
                }
            }
        }
    }
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    if (*p != '\0') {
        return 0;
    }

    if (h > 23u || m > 59u || s > 59u || c > 99u) {
        return 0;
    }
    *hh = (uint8_t)h;
    *mi = (uint8_t)m;
    *ss = (uint8_t)s;
    *cs = (uint8_t)c;
    return 1;
}

void cmd_startup_paths(unsigned drive, char comspec[15], char autoexec[16])
{
    const char *c="A:\\COMMAND.COM", *a="A:\\AUTOEXEC.BAT";
    for (unsigned i=0; i<15; i++) comspec[i]=c[i];
    for (unsigned i=0; i<16; i++) autoexec[i]=a[i];
    comspec[0]=autoexec[0]=(char)('A'+drive);
}

/* cmd_render_prompt: PURE $-metacharacter renderer (beads initech-dibc).
 * Ref: ADR-0003 DEC-12 (the $P$G prompt + version 3.30); DOS 3.3 COMMAND.COM
 *      PROMPT command + $-metacharacter set (Appendix D / DEC-11).
 *
 * Expands each "$X" sequence in `templ` according to `ctx`, writing into `out`
 * with a hard cap at `cap`-1 characters (always NUL-terminates).  Unknown "$X"
 * codes emit X literally -- this matches real DOS 3.3 COMMAND.COM behaviour
 * (undocumented metacharacters pass the character through rather than being
 * silently dropped, so custom prompt strings like "$Pmy$G" still render their
 * literal chars).  PURE: no asm, no I/O; safe for the host test oracle. */
int cmd_render_prompt(const char *templ, const prompt_ctx_t *ctx,
                      char *out, int cap)
{
    int pos = 0;
    const char *p;

    /* Defensive: if cap is nonsensical, write nothing. */
    if (out == 0 || cap <= 0) {
        return 0;
    }
    out[0] = '\0';

    if (templ == 0 || ctx == 0) {
        return 0;
    }

/* Helper: append one character, stopping when `pos` reaches cap-1. */
#define PROMPT_PUTC(c) do { \
    if (pos < cap - 1) { out[pos++] = (char)(c); } \
} while (0)

    for (p = templ; *p != '\0'; p++) {
        if (*p != '$') {
            PROMPT_PUTC(*p);
            continue;
        }

        /* '$' found: look at the next character. */
        p++;
        if (*p == '\0') {
            /* Trailing '$' with no following char: emit nothing and stop. */
            break;
        }

        switch (*p) {
            case 'P': case 'p':
                /* $P -> drive + ":" + "\" + cwd (DOS root-relative).
                 * ctx->cwd is the AH=47h root-relative string ("" for root or
                 * "SUB" for a subdir).  We emit: drive ':' '\' [cwd].
                 * Ref: ADR-0003 DEC-12 -- "A:\" at root, "A:\SUB" in subdir. */
                PROMPT_PUTC(ctx->drive);
                PROMPT_PUTC(':');
                PROMPT_PUTC('\\');
                if (ctx->cwd != 0) {
                    const char *q = ctx->cwd;
                    while (*q != '\0') {
                        PROMPT_PUTC(*q);
                        q++;
                    }
                }
                break;

            case 'G': case 'g':
                /* $G -> ">" (greater-than; the DOS prompt arrow). */
                PROMPT_PUTC('>');
                break;

            case 'L': case 'l':
                /* $L -> "<" (less-than). */
                PROMPT_PUTC('<');
                break;

            case 'B': case 'b':
                /* $B -> "|" (pipe). */
                PROMPT_PUTC('|');
                break;

            case '$':
                /* $$ -> "$" (literal dollar sign). */
                PROMPT_PUTC('$');
                break;

            case 'Q': case 'q':
                /* $Q -> "=" (equals sign). */
                PROMPT_PUTC('=');
                break;

            case 'N': case 'n':
                /* $N -> the single drive letter (e.g. "A"). */
                PROMPT_PUTC(ctx->drive);
                break;

            case 'T': case 't': case 'D': case 'd': {
                /* $T is " 9:30:00.40" (space-padded hour) and $D is
                 * "Mon  3-02-1992" (day name, space-padded month): the
                 * TIME and DATE wording without "Current ... is "
                 * (captured DOS 3.30, dos33/reference/prompt combined.txt
                 * and shell-framing s7). */
                char tmp[40];
                int n = (*p == 'T' || *p == 't')
                    ? cmd_format_time((uint8_t)ctx->hour, (uint8_t)ctx->minute,
                                      (uint8_t)ctx->second, (uint8_t)ctx->centisec, tmp)
                    : cmd_format_date((uint8_t)ctx->dow, (uint16_t)ctx->year,
                                      (uint8_t)ctx->month, (uint8_t)ctx->day, tmp);
                for (int i = 16; i < n; i++) {   /* past "Current time is " */
                    PROMPT_PUTC(tmp[i]);
                }
                break;
            }

            case 'V': case 'v': {
                /* $V -> the version banner VER prints, from the AH=30h
                 * numbers in ctx (captured DOS 3.30 prompt reference;
                 * the minor is a two-digit fraction, 30 -> ".30"). */
                static const char banner[] = "InitechDOS Version ";
                char tmp[8];
                int n = 0;
                for (int i = 0; banner[i] != '\0'; i++) {
                    PROMPT_PUTC(banner[i]);
                }
                if (ctx->ver_major >= 10) {
                    tmp[n++] = (char)('0' + ((ctx->ver_major / 10) % 10));
                }
                tmp[n++] = (char)('0' + (ctx->ver_major % 10));
                tmp[n++] = '.';
                tmp[n++] = (char)('0' + ((ctx->ver_minor / 10) % 10));
                tmp[n++] = (char)('0' + (ctx->ver_minor % 10));
                for (int i = 0; i < n; i++) {
                    PROMPT_PUTC(tmp[i]);
                }
                break;
            }

            case '_':
                /* $_ -> CRLF (carriage-return + line-feed). */
                PROMPT_PUTC('\r');
                PROMPT_PUTC('\n');
                break;

            case 'E': case 'e':
                /* $E -> ESC (0x1B; ANSI escape sequence introducer). */
                PROMPT_PUTC(0x1B);
                break;

            case 'H': case 'h':
                /* $H -> backspace (0x08). */
                PROMPT_PUTC(0x08);
                break;

            default:
                /* Unknown "$X": emit X literally (DOS 3.3 behaviour -- unknown
                 * metacharacters pass the character through, not dropped). */
                PROMPT_PUTC(*p);
                break;
        }
    }

#undef PROMPT_PUTC

    out[pos] = '\0';
    return pos;
}

/* ===========================================================================
 * PATH-directory search planner (PURE, host-testable).
 * cmd_path_candidates: compute the ordered candidate list for an external
 * command word, following the DOS 3.3 PATH search order.
 * Ref: ADR-0003 DEC-11 / Appendix D; DOS 3.3 COMMAND.COM PATH search.
 * the repository contract (cite source), the repository contract (oracle is truth), the repository contract (fail loud),
 * the repository contract (deterministic), the repository contract (ASCII).
 * ===========================================================================*/

/* Determine if `word` is an explicit path (contains a ':' drive prefix or a
 * '\\' directory separator).  An explicit path is used verbatim (with .COM
 * appended if no '.' is present).  Returns 1 if explicit, 0 if simple. */
static int is_explicit_path(const char *word)
{
    const char *p;
    if (word == 0) {
        return 0;
    }
    for (p = word; *p != '\0'; p++) {
        if (*p == '\\' || *p == ':') {
            return 1;
        }
    }
    return 0;
}

/* Return 1 if `word` already has an extension (a '.' after the last '\\'),
 * 0 otherwise.  Applies to both simple names ("FOO.COM") and explicit paths
 * ("A:\\X\\FOO.COM"). */
static int has_extension(const char *word)
{
    const char *last_dot = 0;
    const char *p;
    if (word == 0) {
        return 0;
    }
    for (p = word; *p != '\0'; p++) {
        if (*p == '.') {
            last_dot = p;
        } else if (*p == '\\') {
            last_dot = 0;   /* a dot before a backslash is NOT an extension dot */
        }
    }
    return (last_dot != 0) ? 1 : 0;
}

/* Append `suffix` to `dst` (already holding some prefix text of length `n`),
 * writing into dst[CMD_PATH_MAX_LEN].  Returns the new length on success, or
 * -1 if the result would not fit (never overflows -- the repository contract / fail loud). */
static int path_cat(char *dst, int n, const char *suffix)
{
    const char *p = suffix;
    while (*p != '\0') {
        if (n >= CMD_PATH_MAX_LEN - 1) {
            return -1;   /* would overflow; caller skips this entry */
        }
        dst[n++] = *p++;
    }
    dst[n] = '\0';
    return n;
}

/* Split `path_value` on ';' into dirs[].  Each dir is stored as an ASCIIZ
 * string.  Returns the number of dirs extracted (bounded to CMD_PATH_MAX_DIRS;
 * extras silently discarded -- the repository contract: never overflow the array). */
static int split_path(const char *path_value,
                      char dirs[CMD_PATH_MAX_DIRS][CMD_PATH_MAX_LEN])
{
    int nd = 0;
    int di = 0;
    const char *p;

    if (path_value == 0 || path_value[0] == '\0') {
        return 0;
    }

    p = path_value;
    while (*p != '\0' && nd < CMD_PATH_MAX_DIRS) {
        if (*p == ';') {
            /* Emit the current token if non-empty. */
            if (di > 0) {
                dirs[nd][di] = '\0';
                nd++;
                di = 0;
            }
            p++;
        } else {
            if (di < CMD_PATH_MAX_LEN - 1) {
                dirs[nd][di++] = *p;
            }
            /* else: dir name too long -- silently drop characters (the repository contract:
             * never overflow; the resulting truncated dir will not be found). */
            p++;
        }
    }
    /* Flush the last token. */
    if (di > 0 && nd < CMD_PATH_MAX_DIRS) {
        dirs[nd][di] = '\0';
        nd++;
    }
    return nd;
}

/* Build one candidate "dir + '\\' + word + ext" into out->entries[out->count].
 * `dir`  may be NULL/empty for the CWD bare-root case (we treat empty dir as
 *        already containing the backslash entry: caller passes cwd).
 * `word` is the command word (not yet appended with ext).
 * `ext`  is ".COM", ".EXE", ".BAT", or "" (if word already has extension).
 * Returns 1 on success (entry stored), 0 on overflow (skipped -- the repository contract). */
static int emit_candidate(cmd_path_iter_t *out,
                          const char *dir, const char *word, const char *ext)
{
    char *dst;
    int   n = 0;

    if (out->count >= CMD_PATH_MAX_DIRS + 1) {
        return 0;   /* array full -- skip silently (the repository contract) */
    }

    dst = out->entries[out->count];
    dst[0] = '\0';

    /* Append dir (if present and non-empty). */
    if (dir != 0 && dir[0] != '\0') {
        n = path_cat(dst, n, dir);
        if (n < 0) { return 0; }
        /* Ensure a trailing backslash between dir and word. */
        if (n > 0 && dst[n - 1] != '\\') {
            if (n >= CMD_PATH_MAX_LEN - 1) { return 0; }
            dst[n++] = '\\';
            dst[n]   = '\0';
        }
    }

    /* Append the command word. */
    n = path_cat(dst, n, word);
    if (n < 0) { return 0; }

    /* Append the extension (may be "" if word already has one). */
    if (ext != 0 && ext[0] != '\0') {
        n = path_cat(dst, n, ext);
        if (n < 0) { return 0; }
    }

    out->count++;
    return 1;
}

int cmd_path_candidates(const char *word, const char *path_value,
                        const char *cwd, cmd_path_iter_t *out)
{
    /* Defensive init (the repository contract). */
    out->count = 0;

    if (word == 0 || word[0] == '\0') {
        return 0;
    }

    if (is_explicit_path(word)) {
        /* DOS 3.30 exec-lookup capture: a qualified name searches its
         * own directory for every suffix without consulting PATH. */
        if (has_extension(word)) {
            emit_candidate(out, 0, word, "");
        } else {
            emit_candidate(out, 0, word, ".COM");
            emit_candidate(out, 0, word, ".EXE");
            emit_candidate(out, 0, word, ".BAT");
        }
        return out->count;
    }

    /* Simple name (no '\\' or ':'): generate extension rounds.
     * Order: .COM round (CWD then PATH dirs), .EXE round, .BAT round.
     * Ref: DOS 3.3 PATH search -- .COM is tried before .EXE before .BAT in
     * each dir, then the next dir (ADR-0003 DEC-11). */
    {
        /* Determine the effective extension suffix for the word. */
        const char *ext_com = ".COM";
        const char *ext_exe = ".EXE";
        const char *ext_bat = ".BAT";

        /* Split PATH into individual directory strings. */
        char path_dirs[CMD_PATH_MAX_DIRS][CMD_PATH_MAX_LEN];
        int  nd = split_path(path_value, path_dirs);


        if (has_extension(word)) {
            /* Word already has extension: emit CWD + each PATH dir, no ext. */
            emit_candidate(out, cwd, word, "");
            /* PATH-dir candidates (mutant: -DCMD_MUTATE_NO_PATH drops this
             * block so only the CWD candidate is emitted -> PATH tests go RED;
             * NEVER dropped in a real build -- the repository contract). */
            {
                int di;
                for (di = 0; di < nd; di++) {
                    emit_candidate(out, path_dirs[di], word, "");
                }
            }
            return out->count;
        }

        /* .COM round: CWD first, then PATH dirs. */
        emit_candidate(out, cwd, word, ext_com);
        {
            int di;
            for (di = 0; di < nd; di++) {
                emit_candidate(out, path_dirs[di], word, ext_com);
            }
        }

        /* .EXE round: CWD first, then PATH dirs. */
        emit_candidate(out, cwd, word, ext_exe);
        {
            int di;
            for (di = 0; di < nd; di++) {
                emit_candidate(out, path_dirs[di], word, ext_exe);
            }
        }

        /* .BAT round: CWD first, then PATH dirs.
         * NOTE: .BAT execution is deferred (beads xw1); these candidates are
         * planned and returned so the caller can report "Bad command or file
         * name" after exhausting all three extension types rather than stopping
         * at .EXE.  The REPL's run_external ignores .BAT entries for now. */
        emit_candidate(out, cwd, word, ext_bat);
        {
            int di;
            for (di = 0; di < nd; di++) {
                emit_candidate(out, path_dirs[di], word, ext_bat);
            }
        }
    }

    return out->count;
}

/* ---- OUTPUT redirection parser (PURE, host-testable) ----------------------
 * cmd_redir_parse: see command.h for the full citation + semantics block.
 *
 * Ref: PRD Sec 6.1 (COMMAND.COM personality); MS-DOS 3.3 Tech Ref Ch.6 (the
 *   shell strips `> file` / `>> file` and DUP2's the file onto handle 1).
 *   beads initech-hsct (OUTPUT increment: `>` create/truncate, `>>` append).
 *
 * Implementation: a single left-to-right scan that records the position of the
 * output operator (and whether it was `>>`) plus the bounds of the target
 * token that follows it.  `clean_out` is the line without them, every other
 * character kept.  Pure: no asm, no I/O.
 *
 * MUTATION hooks (the repository contract; the test_redir_parse oracle proves they
 * bite):
 *   CMD_MUTATE_REDIR_NO_APPEND -- treat `>>` as a single `>` (truncate), so the
 *                                 append flag is never set -> the `>>`-append
 *                                 assertion goes RED.  NEVER in a real build.
 *   CMD_MUTATE_REDIR_KEEP_TARGET -- leave the target token IN clean_out, so the
 *                                   redirected command would mis-parse its args
 *                                   -> the clean-command assertion goes RED.
 *                                   NEVER in a real build. */
static int redir_is_space(char c)
{
    return c == ' ' || c == '\t';
}

/* Strip ONE redirection operator (`opch` == '>' or '<') off `line`.  This is the
 * generic engine cmd_redir_parse runs twice -- once for OUTPUT '>' (allow_append
 * = 1, so `>>` sets *append_out), once for INPUT '<' (allow_append = 0; there is
 * no `<<`).  It reproduces the original hsct single-`>` split byte-for-byte when
 * called with opch='>' -- the OUTPUT parse oracle is unchanged.
 *
 *   - Counts operators outside double quotes and rejects repeated output.
 *   - The TARGET token is the next whitespace-delimited run after the operator,
 *     stopping at EITHER redirect char ('>' or '<') so a combined `cmd<in>out`
 *     splits cleanly regardless of order.
 *   - `clean_out` = prefix [0,op_at) + suffix after the target.
 *   - Returns 1 iff `opch` was present, 0 if absent, and -1 for repeated output.
 *
 * the repository contract: every write is bounded by its cap; NUL-terminated within the buffer,
 * never past the end.  The mutation hooks below are the SAME ones the hsct oracle
 * proves bite (they act on whichever pass is running; the parse-mutant tests use
 * `>` lines). */
static int redir_strip_one(const char *line, char opch, int allow_append,
                           char *clean_out, uint32_t clean_cap,
                           char *target_out, uint32_t target_cap,
                           int *append_out)
{
    if (append_out != 0) {
        *append_out = 0;
    }
    if (target_out != 0 && target_cap > 0u) {
        target_out[0] = '\0';
    }

    if (line == 0) {
        if (clean_out != 0 && clean_cap > 0u) {
            clean_out[0] = '\0';
        }
        return 0;
    }

    /* Locate the operator and consume both bytes of an append operator. */
    int op_at = -1;
    int op_len = 0;
    {
        uint32_t i = 0;
        int quoted = 0;
        while (line[i] != '\0') {
            /* A quote that is never closed protects nothing: `echo say "hi > F`
             * makes F (tests/dos33/reference/dot-redirect). */
            if (line[i] == '"') {
                quoted = !quoted;
                for (uint32_t q = i + 1u; quoted && line[q] != '"'; q++)
                    if (line[q] == '\0') quoted = 0;
            }
            if (!quoted && line[i] == opch) {
                if (allow_append && op_at >= 0) return -1;
                op_at = (int)i;
                if (allow_append && line[i + 1u] == opch) {
                    op_len = 2;
                    i += 2u;
                } else {
                    op_len = 1;
                    i += 1u;
                }
            } else {
                i += 1u;
            }
        }
    }

    if (op_at < 0) {
        /* Operator absent: clean_out is a clamped copy of line; target empty. */
        uint32_t j = 0;
        if (clean_out != 0 && clean_cap > 0u) {
            while (line[j] != '\0' && j + 1u < clean_cap) {
                clean_out[j] = line[j];
                j++;
            }
            clean_out[j] = '\0';
        }
        return 0;
    }


    if (append_out != 0) {
        *append_out = (op_len == 2) ? 1 : 0;
    }

    /* Locate the target token: skip whitespace after the operator, then take a
     * run of non-whitespace, stopping at EITHER redirect char. */
    uint32_t after = (uint32_t)op_at + (uint32_t)op_len;
    while (line[after] != '\0' && redir_is_space(line[after])) {
        after++;
    }
    uint32_t tgt_start = after;
    uint32_t tgt_end = tgt_start;
    while (line[tgt_end] != '\0' && !redir_is_space(line[tgt_end]) &&
           line[tgt_end] != '>' && line[tgt_end] != '<') {
        tgt_end++;
    }

    /* Copy the target token (clamped, NUL-terminated). */
    if (target_out != 0 && target_cap > 0u) {
        uint32_t k = 0;
        uint32_t s = tgt_start;
        while (s < tgt_end && k + 1u < target_cap) {
            target_out[k] = line[s];
            k++;
            s++;
        }
        target_out[k] = '\0';
    }

    /* Take the operator and its target out and leave every other character,
     * spaces included: DOS 3.30's `ECHO sp > F` writes "sp " and
     * `ECHO a > F b` writes "a  b" (reference/redirect-spaces). Only blanks
     * that would begin the command go. */
    if (clean_out != 0 && clean_cap > 0u) {
        uint32_t w = 0;
        for (uint32_t p = 0; line[p] != '\0' && w + 1u < clean_cap; p++) {
            if (p == (uint32_t)op_at) p = tgt_end;
            if (line[p] == '\0') break;
            if (w > 0u || !redir_is_space(line[p])) clean_out[w++] = line[p];
        }
        clean_out[w] = '\0';
    }

    return 1;
}

int cmd_redir_parse(const char *line,
                    char *clean_out, uint32_t clean_cap,
                    char *target_out, uint32_t target_cap,
                    int *append_out,
                    char *in_target_out, uint32_t in_target_cap)
{
    /* Two independent passes (beads initech-bsy.7).  PASS 1 strips the OUTPUT
     * `>`/`>>` operator+target into `target_out` and produces an intermediate
     * clean line in `tmp`.  PASS 2 strips the INPUT `<` operator+target from that
     * intermediate into `in_target_out`, producing the final `clean_out`.  Doing
     * OUTPUT first means `cmd < in > out` and `cmd > out < in` BOTH resolve: the
     * '>' target scan stops at the '<' (and vice-versa), so neither pass swallows
     * the other's operator.  The intermediate is bounded by CMD_LINE_MAX -- the
     * shell's hard line cap (command.h); a real command line never exceeds it. */
    char tmp[CMD_LINE_MAX];

    /* Defensive default so an early/absent-input return leaves in_target well
     * formed (the repository contract). */
    if (in_target_out != 0 && in_target_cap > 0u) {
        in_target_out[0] = '\0';
    }

    int out_has = redir_strip_one(line, '>', 1 /*allow_append*/,
                                  tmp, (uint32_t)sizeof(tmp),
                                  target_out, target_cap, append_out);
    if (out_has < 0) return CMD_REDIR_INVALID_OUT;

    int in_has = redir_strip_one(tmp, '<', 0 /*no `<<`*/,
                                 clean_out, clean_cap,
                                 in_target_out, in_target_cap, 0 /*no append*/);

    return (out_has ? CMD_REDIR_OUT : 0) | (in_has ? CMD_REDIR_IN : 0);
}

/* cmd_pipe_split: split `line` on the `|` PIPE operator into ordered stages.
 * See command.h for the full citation + semantics block (beads initech-bsy.8).
 *
 * Ref: PRD Sec 6.1; MS-DOS 3.3 Tech Ref Ch.6 (`a | b` is a TEMP-FILE pipe.
 *   Unquoted `|` separates stages and `a | b | c` composes
 *   left-to-right).  Pure: no asm, no I/O -- host-testable in test_redir_parse.c.
 *
 * Implementation: one left-to-right scan.  We emit a stage each time we hit a
 * `|` (copying the span since the last cut, whitespace-trimmed) until either the
 * line ends or we reach CMD_PIPE_MAX_STAGES-1 stages; the FINAL stage swallows
 * the entire remaining tail verbatim (embedded `|` preserved -- bounded + no
 * lost byte, the repository contract).  Each copy is clamped to CMD_LINE_MAX and NUL-terminated. */
int cmd_pipe_split(const char *line, cmd_pipeline_t *out)
{
    if (out == 0) {
        return 0;
    }

    out->nstages = 0;

    if (line == 0) {
        out->stage[0][0] = '\0';
        out->nstages = 1;
        return 1;
    }

    uint32_t seg_start = 0;   /* index of the first char of the current stage span */
    uint32_t i = 0;
    int quoted = 0;
    for (;;) {
        int at_end = (line[i] == '\0');

        if (line[i] == '"') quoted = !quoted;
        int is_sep = !quoted && line[i] == '|';

        /* Cut a stage at a `|` OR at end-of-line -- UNLESS this is the last slot
         * we may fill, in which case we keep scanning so the remainder (any
         * embedded `|` included) folds into the final stage span. */
        int last_slot = (out->nstages == CMD_PIPE_MAX_STAGES - 1);

        if (at_end || (is_sep && !last_slot)) {
            /* Trim leading whitespace of [seg_start, i). */
            uint32_t s = seg_start;
            uint32_t e = i;
            while (s < e && redir_is_space(line[s])) {
                s++;
            }
            /* Trim trailing whitespace. */
            while (e > s && redir_is_space(line[e - 1u])) {
                e--;
            }
            /* Copy [s, e) into the current stage, clamped + NUL-terminated. */
            char *dst = out->stage[out->nstages];
            uint32_t k = 0;
            while (s < e && k + 1u < (uint32_t)CMD_LINE_MAX) {
                dst[k] = line[s];
                k++;
                s++;
            }
            dst[k] = '\0';
            out->nstages++;

            if (at_end) {
                break;
            }
            seg_start = i + 1u;   /* next stage starts after the `|` */
        }

        i++;
    }

    /* A line that is all whitespace / empty still yields exactly one ("") stage. */
    if (out->nstages == 0) {
        out->stage[0][0] = '\0';
        out->nstages = 1;
    }

    return out->nstages;
}

/* ===========================================================================
 * The REPL (kernel-only). Everything below dogfoods the INT 21h API via real
 * `int $0x21` calls -- the authentic COMMAND.COM design + proof the OS API is a
 * usable surface (the brief's central design point). Compiled out of the host
 * build (test_command.c never defines COMMAND_KERNEL_REPL) so the pure logic
 * above stays asm-free + host-testable (the repository contract).
 * ===========================================================================*/
#if defined(COMMAND_KERNEL_REPL) || defined(COMMAND_FILE_HOST) || defined(COMMAND_BATCH_HOST)

#include "find_data.h"   /* find_data_t (43-byte DTA record; offsets DIR reads) */
#include "int21.h"       /* INT21_CWD_MAX -- the AH=47h root-relative CWD bound */
#include "memory_map.h"  /* ENV_BLOCK / ENV_BLOCK_CAP -- EXEC env inheritance (inc 3) */
#include "batch.h"       /* the .BAT parser/expander + IF/FOR decision helpers   */
#include "fileio_fat.h"  /* mounted volume identity for DIR (M017) */
static void dos_error(const char *message);
#ifndef COMMAND_FILE_HOST
/* A FOR body can echo while stdout is redirected for the command itself. */
static int g_batch_echo_stdout = 1;
/* The command line whose stdout is a fresh > file. DOS 3.30 reopens a FOR
 * line's redirection on every pass (reference/shell-framing FORR.TXT). */
static const char *g_for_reopen_line;
/* Batch frames started so far. A prompt line that ran one has already
 * framed its last prompt (reference/shell-framing s2). */
static unsigned g_batch_runs;
#endif

/* DEC-04a flat ABI (kernel/tests/data/int21h_calling_convention.json): AH=function in EAX,
 * EBX=handle, ECX=count, EDX=flat ptr, EAX=return, CF=error in EFLAGS. The
 * wrappers below issue a literal `int $0x21` honoring exactly that contract --
 * the SAME path a real DOS COMMAND.COM uses (it is itself a .COM that calls the
 * INT 21h services). We capture CF with `sbb` (carry -> 0xFFFFFFFF/0). */

#if !defined(COMMAND_FILE_HOST) && !defined(COMMAND_BATCH_HOST)
/* AH=09h DISPLAY STRING: EDX -> '$'-terminated string -> CON. */
static void dos_print(const char *dollar_terminated)
{
    __asm__ __volatile__(
        "int $0x21"
        :
        : "a"(0x0900u), "d"((uint32_t)(uintptr_t)dollar_terminated)
        : "cc", "memory");
}

/* Print an ASCIIZ string by writing it to stdout (handle 1) via AH=40h. Used
 * for output that is not naturally '$'-terminated (it may contain '$'). */
static void dos_write(const char *s, uint32_t len)
{
    __asm__ __volatile__(
        "int $0x21"
        :
        : "a"(0x4000u), "b"(1u), "c"(len), "d"((uint32_t)(uintptr_t)s)
        : "cc", "memory");
}

static uint32_t str_len(const char *s)
{
    uint32_t n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

static void dos_puts_raw(const char *s)
{
    dos_write(s, str_len(s));
}

/* AH=0Ah BUFFERED INPUT: EDX -> the buffered-input block (byte0=max incl CR,
 * byte1=count written, bytes2..=chars+CR). Blocks until Enter (the keyboard
 * IRQ wakes the kernel's blocking conin; --keys injection drives it in the
 * oracle). */
static void dos_getline(uint8_t *buf)
{
    __asm__ __volatile__(
        "int $0x21"
        :
        : "a"(0x0A00u), "d"((uint32_t)(uintptr_t)buf)
        : "cc", "memory");
}

/* AH=1Ah SET DTA: EDX -> the new Disk Transfer Area (where FINDFIRST/NEXT write
 * the 43-byte find-record). */
static void dos_setdta(void *dta)
{
    __asm__ __volatile__(
        "int $0x21"
        :
        : "a"(0x1A00u), "d"((uint32_t)(uintptr_t)dta)
        : "cc", "memory");
}

/* AH=4Eh FINDFIRST: return 0 on a hit, otherwise the DOS error code. DEL needs
 * to distinguish exhaustion from a failed search; legacy callers use the bool
 * wrapper below. */
static uint16_t dos_findfirst_result(const char *spec, uint16_t attr)
{
    uint32_t ax = 0x4E00u;
    uint32_t carry = 0;
    __asm__ __volatile__(
        "int $0x21\n\t"
        "sbb %1, %1"
        : "+a"(ax), "=r"(carry)
        : "c"((uint32_t)attr), "d"((uint32_t)(uintptr_t)spec)
        : "cc", "memory");
    return carry == 0u ? 0u : (uint16_t)ax;
}

static int dos_findfirst(const char *spec, uint16_t attr)
{
    return dos_findfirst_result(spec, attr) == 0u;
}

/* AH=4Fh FINDNEXT: continue the active search. Returns 1 on a hit, 0 when done. */
static int dos_findnext(void)
{
    uint32_t ax = 0x4F00u;
    uint32_t carry;
    /* INT 21h returns AX as well as CF. Reload AH for every call in a loop. */
    __asm__ __volatile__(
        "int $0x21\n\t"
        "sbb %1, %1"
        : "+a"(ax), "=r"(carry)
        :
        : "cc", "memory");
    return carry == 0u;
}

/* AH=3Dh OPEN: EDX -> ASCIIZ path, AL = mode (0 = read). Returns the handle
 * (>=0) on success, or -(error) on failure (CF set). */
static int dos_open(const char *path)
{
    uint32_t ax = 0x3D00u;   /* AH=3Dh, AL=00 (read) */
    uint32_t carry = 0;
    __asm__ __volatile__(
        "int $0x21\n\t"
        "sbb %1, %1"
        : "+a"(ax), "=r"(carry)
        : "d"((uint32_t)(uintptr_t)path)
        : "cc", "memory");
    if (carry != 0u) {
        return -(int)(ax & 0xFFFFu);
    }
    return (int)(ax & 0xFFFFu);
}

/* Sentinel returned by dos_read on a CF=1 (error) completion of AH=3Fh. Every
 * caller in this file passes a `count` bounded well under this value (512-byte
 * TYPE and 128-byte COPY chunks, the BATCH_FILE_MAX script cap), so a genuine byte
 * count from AH=3Fh can never collide with it -- it is unambiguously "the read
 * failed", distinct from the legitimate got==0 EOF case. */
#define DOS_READ_ERROR 0xFFFFFFFFu

/* AH=3Fh READ: EBX=handle, ECX=count, EDX=buffer. Returns bytes read (0=EOF),
 * or DOS_READ_ERROR on a CF=1 completion (bad handle / device fault / corrupt
 * chain -- int21.c do_read's set_ax(f, err); cf_set(f) legs). Ref: bead
 * initech-winh (P1) -- the sibling wrappers immediately below/above
 * (dos_open ~1565, dos_creat ~1608, dos_write_h ~1628, dos_open_mode ~1648)
 * all capture CF with `sbb` and refuse to hand the caller a raw AX-on-error;
 * this one used a bare `int $0x21` with NO carry capture, so on a read error
 * (CF=1, AX=DOS error code, e.g. 0x0005 ACCESS_DENIED for a PRN read) the
 * error code came back looking like a byte count. Every caller here treats
 * ANY nonzero return as "more real data, keep reading" (only `got == 0u`
 * meant EOF) -- so a CF=1/AX=5 completion read as "5 bytes" and the caller
 * flushed 5 bytes of whatever was sitting in its on-stack chunk buffer
 * (uninitialized on the very first read) to the destination, then looped
 * back for another read, which failed the SAME way -- an infinite loop
 * spewing garbage, never reaching EOF. Confirmed via `TYPE PRN` under the
 * QEMU harness (PRN's read handler -- os/initechdos/devices.c dev_prn_handler,
 * DEVCMD_READ -- always sets DEVST_ERROR, "PRN is a write-only device; a
 * read from it is an error", Eggebrecht "Writing MS-DOS Device Drivers"
 * Ch.4): the unfixed build never printed SHELL-EXIT and its serial log filled
 * with a repeating 5-byte garbage unit. */
static uint32_t dos_read(int handle, uint8_t *buf, uint32_t count)
{
    uint32_t ax = 0x3F00u;
    uint32_t carry = 0;
    __asm__ __volatile__(
        "int $0x21\n\t"
        "sbb %1, %1"
        : "+a"(ax), "=r"(carry)
        : "b"((uint32_t)handle), "c"(count), "d"((uint32_t)(uintptr_t)buf)
        : "cc", "memory");
    if (carry != 0u) {
        return DOS_READ_ERROR;   /* CF set -- do NOT hand back AX as a count */
    }
    return ax;   /* EAX = bytes read (0 = EOF) */
}

/* AH=59h GET EXTENDED ERROR: AX = the last error's extended code (53h after
 * an INT 24h Fail, kernel/tests/fixtures/critical33/probe.txt). BX and CX
 * carry class, action and locus, which no caller here reads. */
static uint16_t dos_ext_error(void)
{
    uint32_t ax = 0x5900u, bx = 0u, cx = 0u;
    __asm__ __volatile__("int $0x21"
                         : "+a"(ax), "+b"(bx), "+c"(cx) : : "cc", "memory");
    return (uint16_t)ax;
}

/* AH=3Eh CLOSE: EBX=handle. */
static void dos_close(int handle)
{
    __asm__ __volatile__(
        "int $0x21"
        :
        : "a"(0x3E00u), "b"((uint32_t)handle)
        : "cc", "memory");
}

/* IBM DOS 3.30 Technical Reference p.6-208 (PDF331), ADR-0003 Appendix A:
 * AH=57h AL=0 gets / AL=1 sets CX=packed time, DX=packed date by handle.
 * Keep both registers as outputs: GET returns them through the interrupt. */
static int dos_filetime(int handle, unsigned set, uint16_t *time, uint16_t *date)
{
    uint32_t ax = 0x5700u | set, cx = *time, dx = *date, carry;
    __asm__ __volatile__(
        "int $0x21\n\t"
        "sbb %1, %1"
        : "+a"(ax), "=r"(carry), "+c"(cx), "+d"(dx)
        : "b"((uint32_t)handle)
        : "cc", "memory");
    if (carry) return -(int)(ax & 0xFFFFu);
    *time = (uint16_t)cx; *date = (uint16_t)dx;
    return 0;
}

/* AH=3Ch CREAT (CREATE/TRUNCATE FILE): EDX -> ASCIIZ 8.3 path, CX = attribute
 * (0 = normal). Returns the write handle (>=0) on success (CF clear), or
 * -(error) on failure (CF set; e.g. 0x0005 access denied / 0x0003 path). The
 * dispatcher's do_creat owns the FAT12 create + SFT/JFT slots (beads
 * initech-0qh); COPY's destination side calls it. */
static int dos_creat(const char *path)
{
    uint32_t ax = 0x3C00u;   /* AH=3Ch, AL=00 */
    uint32_t carry = 0;
    __asm__ __volatile__(
        "int $0x21\n\t"
        "sbb %1, %1"
        : "+a"(ax), "=r"(carry)
        : "c"(0u), "d"((uint32_t)(uintptr_t)path)
        : "cc", "memory");
    if (carry != 0u) {
        return -(int)(ax & 0xFFFFu);
    }
    return (int)(ax & 0xFFFFu);
}

/* AH=5Bh CREATE NEW FILE: CREAT that refuses an existing name (CF set, AX=50h
 * file exists) instead of truncating it. Same return shape as dos_creat.
 * Ref: IBM DOS 3.30 Technical Reference p.6-215; the pipe temporaries
 * (initech-66oc, audit L001) must never clobber a user file. */
static int dos_creatnew(const char *path)
{
    uint32_t ax = 0x5B00u;
    uint32_t carry = 0;
    __asm__ __volatile__(
        "int $0x21\n\t"
        "sbb %1, %1"
        : "+a"(ax), "=r"(carry)
        : "c"(0u), "d"((uint32_t)(uintptr_t)path)
        : "cc", "memory");
    if (carry != 0u) {
        return -(int)(ax & 0xFFFFu);
    }
    return (int)(ax & 0xFFFFu);
}

/* AH=40h WRITE TO FILE/DEVICE: EBX=handle, ECX=count, EDX=flat ptr. Returns the
 * bytes written (EAX) on success, or DOS_WRITE_ERROR on a CF error. A count
 * below the request with CF clear is the full-disk answer (IBM DOS 3.30 TR
 * pp.6-139/6-140); COPY reports the two differently (initech-66oc). This is the
 * FILE-handle counterpart of the console dos_write above (which pins handle 1). */
#define DOS_WRITE_ERROR 0xFFFFFFFFu
static uint32_t dos_write_h(int handle, const uint8_t *buf, uint32_t count)
{
    uint32_t ax = 0x4000u;
    uint32_t carry = 0;
    __asm__ __volatile__(
        "int $0x21\n\t"
        "sbb %1, %1"
        : "+a"(ax), "=r"(carry)
        : "b"((uint32_t)handle), "c"(count), "d"((uint32_t)(uintptr_t)buf)
        : "cc", "memory");
    if (carry != 0u) {
        return DOS_WRITE_ERROR;   /* CF set -- not a byte count */
    }
    return ax;           /* EAX = bytes written */
}

/* IBM DOS 3.30 TR p.6-140: zero-count AH=40h truncates at the current
 * position. Capture CF separately: zero bytes is also the success result. */
static int dos_seteof(int handle)
{
    uint32_t ax=0x4000u,carry;
    __asm__ __volatile__("int $0x21\n\t" "sbb %1, %1"
        : "+a"(ax), "=r"(carry)
        : "b"((uint32_t)handle), "c"(0u), "d"(0u)
        : "cc", "memory");
    return carry ? -1:0;
}

/* AH=3Dh OPEN with an explicit AL access mode. dos_open above pins AL=00 (read);
 * `>>` append needs the file opened RDWR (AL=02) so LSEEK-to-end + WRITE land in
 * the existing file. Returns the handle (>=0) on success, or -(error) on CF.
 * Ref: DOS 3.3 PRM AH=3Dh; beads initech-hsct (`>>` open-existing path). */
static int dos_open_mode(const char *path, uint8_t mode)
{
    uint32_t ax = 0x3D00u | (uint32_t)mode;   /* AH=3Dh, AL=mode */
    uint32_t carry = 0;
    __asm__ __volatile__(
        "int $0x21\n\t"
        "sbb %1, %1"
        : "+a"(ax), "=r"(carry)
        : "d"((uint32_t)(uintptr_t)path)
        : "cc", "memory");
    if (carry != 0u) {
        return -(int)(ax & 0xFFFFu);
    }
    return (int)(ax & 0xFFFFu);
}

/* AH=45h DUP: duplicate handle EBX into the lowest free JFT slot. Returns the
 * NEW handle (>=0, AL) on success (CF clear), or -1 on failure (CF set). Used by
 * the redirect driver to SAVE the current stdout (handle 1) before repointing
 * it at the target file, so it can be restored afterward.
 * Ref: DOS 3.3 PRM AH=45h; int21.c do_dup; beads initech-hsct. */
static int dos_dup(int handle)
{
    uint32_t ax = 0x4500u;
    uint32_t carry = 0;
    __asm__ __volatile__(
        "int $0x21\n\t"
        "sbb %1, %1"
        : "+a"(ax), "=r"(carry)
        : "b"((uint32_t)handle)
        : "cc", "memory");
    if (carry != 0u) {
        return -1;
    }
    return (int)(ax & 0xFFu);   /* AL = new handle */
}

/* AH=46h DUP2 (FORCEDUP): force handle `dst` to alias handle `src`. This is THE
 * I/O-redirection primitive: dos_dup2(file_h, 1) repoints stdout at the file so
 * every AH=09h/02h/06h/40h-handle-1 write (k36g) lands in the file. Returns 0 on
 * success (CF clear), or -1 on failure (CF set; bad src/dst).
 * Ref: DOS 3.3 PRM AH=46h; int21.c do_dup2; beads initech-hsct. */
static int dos_dup2(int src, int dst)
{
    uint32_t ax = 0x4600u;
    uint32_t carry = 0;
    __asm__ __volatile__(
        "int $0x21\n\t"
        "sbb %1, %1"
        : "+a"(ax), "=r"(carry)
        : "b"((uint32_t)src), "c"((uint32_t)dst)
        : "cc", "memory");
    if (carry != 0u) {
        return -1;
    }
    return 0;
}

/* AH=42h AL=02h LSEEK-FROM-END: move handle `handle`'s file pointer to EOF so a
 * subsequent WRITE appends. ECX:EDX offset = 0 (seek exactly to end). Returns 0
 * on success (CF clear), or -1 on failure (CF set). Used by the `>>` append path
 * after opening the existing file RDWR.
 * Ref: DOS 3.3 PRM AH=42h; int21.c do_lseek (whence 2 = from end); initech-hsct. */
static int dos_lseek_end(int handle)
{
    uint32_t ax = 0x4202u;   /* AH=42h, AL=02 (from end) */
    uint32_t carry = 0;
    __asm__ __volatile__(
        "int $0x21\n\t"
        "sbb %1, %1"
        : "+a"(ax), "=r"(carry)
        : "b"((uint32_t)handle), "c"(0u), "d"(0u)
        : "cc", "memory");
    if (carry != 0u) {
        return -1;
    }
    return 0;
}

/* AH=42h absolute seek, ADR-0003 App A; COPY /V and p.52 append EOF. */
static int dos_seek_absolute(int handle, uint32_t offset)
{
    uint32_t ax=0x4200u,carry;
    __asm__ __volatile__("int $0x21\n\t" "sbb %1, %1"
        : "+a"(ax), "=r"(carry)
        : "b"((uint32_t)handle), "c"(offset>>16), "d"(offset&65535u)
        : "cc", "memory");
    return carry ? -1:0;
}

/* AH=41h UNLINK (DELETE FILE): EDX -> ASCIIZ path. Returns 0 on success (CF
 * clear), or the DOS error code (CF set; 0x0002 not found / 0x0005 error). */
static uint16_t dos_unlink(const char *path)
{
    uint32_t ax = 0x4100u;
    uint32_t carry = 0;
    __asm__ __volatile__(
        "int $0x21\n\t"
        "sbb %1, %1"
        : "+a"(ax), "=r"(carry)
        : "d"((uint32_t)(uintptr_t)path)
        : "cc", "memory");
    if (carry != 0u) {
        return (uint16_t)(ax & 0xFFFFu);
    }
    return 0u;
}

/* AH=56h RENAME (SAME-directory dir-entry rename): EDX -> OLD ASCIIZ path,
 * EDI -> NEW ASCIIZ path (the flat-ABI second pointer, beads initech-gnrc).
 * Returns 0 on success (CF clear), or the DOS error code (CF set; 0x0002 not
 * found / 0x0005 dest exists / 0x0011 cross-dir). */
static uint16_t dos_rename(const char *old_path, const char *new_path)
{
    uint32_t ax = 0x5600u;
    uint32_t carry = 0;
    __asm__ __volatile__(
        "int $0x21\n\t"
        "sbb %1, %1"
        : "+a"(ax), "=r"(carry)
        : "d"((uint32_t)(uintptr_t)old_path), "D"((uint32_t)(uintptr_t)new_path)
        : "cc", "memory");
    if (carry != 0u) {
        return (uint16_t)(ax & 0xFFFFu);
    }
    return 0u;
}

/* AH=2Ah GET DATE: CX=year(full), DH=month, DL=day, AL=day-of-week (0=Sun).
 * No error path (DOS 2Ah always succeeds). */
static void dos_getdate(uint16_t *year, uint8_t *mon, uint8_t *day, uint8_t *dow)
{
    uint32_t ax = 0x2A00u;
    uint32_t cx = 0, dx = 0;
    __asm__ __volatile__(
        "int $0x21"
        : "+a"(ax), "=c"(cx), "=d"(dx)
        :
        : "cc", "memory");
    *year = (uint16_t)(cx & 0xFFFFu);
    *mon  = (uint8_t)((dx >> 8) & 0xFFu);   /* DH */
    *day  = (uint8_t)(dx & 0xFFu);          /* DL */
    *dow  = (uint8_t)(ax & 0xFFu);          /* AL */
}

/* AH=2Bh SET DATE: CX=year(full), DH=month, DL=day. Returns 1 if AL=0 (success),
 * 0 if AL=0xFF (invalid date rejected by the clock seam). */
static int dos_setdate(uint16_t year, uint8_t mon, uint8_t day)
{
    uint32_t ax = 0x2B00u;
    uint32_t dx = ((uint32_t)mon << 8) | (uint32_t)day;   /* DH=mon, DL=day */
    __asm__ __volatile__(
        "int $0x21"
        : "+a"(ax)
        : "c"((uint32_t)year), "d"(dx)
        : "cc", "memory");
    return ((ax & 0xFFu) == 0u) ? 1 : 0;    /* AL: 0 success / 0xFF invalid */
}

/* AH=2Ch GET TIME: CH=hour, CL=min, DH=sec, DL=centiseconds. No error path. */
static void dos_gettime(uint8_t *hh, uint8_t *mi, uint8_t *ss, uint8_t *cs)
{
    uint32_t ax = 0x2C00u;
    uint32_t cx = 0, dx = 0;
    __asm__ __volatile__(
        "int $0x21"
        : "+a"(ax), "=c"(cx), "=d"(dx)
        :
        : "cc", "memory");
    *hh = (uint8_t)((cx >> 8) & 0xFFu);     /* CH */
    *mi = (uint8_t)(cx & 0xFFu);            /* CL */
    *ss = (uint8_t)((dx >> 8) & 0xFFu);     /* DH */
    *cs = (uint8_t)(dx & 0xFFu);            /* DL (centiseconds; RTC reports 0) */
}

/* AH=2Dh SET TIME: CH=hour, CL=min, DH=sec, DL=centiseconds. Returns 1
 * if AL=0 (success), 0 if AL=0xFF (invalid time rejected). */
static int dos_settime(uint8_t hh, uint8_t mi, uint8_t ss, uint8_t cs)
{
    uint32_t ax = 0x2D00u;
    uint32_t cx = ((uint32_t)hh << 8) | (uint32_t)mi;     /* CH=hh, CL=mi */
    uint32_t dx = ((uint32_t)ss << 8) | (uint32_t)cs;     /* DH=ss, DL=cs  */
    __asm__ __volatile__(
        "int $0x21"
        : "+a"(ax)
        : "c"(cx), "d"(dx)
        : "cc", "memory");
    return ((ax & 0xFFu) == 0u) ? 1 : 0;
}

/* The master environment store for COMMAND.COM (beads initech-1i0x Tranche E
 * inc 2/3). File scope so builtin_set, command_repl, AND the EXEC path (dos_exec)
 * can all reach it. Seeded once at REPL entry with the canonical startup variables
 * (COMSPEC, PROMPT, PATH). On EXEC (inc 3) dos_exec serializes it into the child's
 * env block (ENV_BLOCK) so the child PSP env_seg points at the inherited copy.
 * Declared HERE (before dos_exec) so the EXEC wrapper can serialize it; builtin_set
 * + command_repl (below) reach it as the same file-scope object. */
static env_store_t g_master_env;

/* AH=4Bh EXEC (AL=00 load+execute): EDX -> ASCIIZ program path, EBX -> the EXEC
 * parameter block (exec_param_block_t). `tail` is the verbatim DOS command tail
 * (leading separator + args, or "" / NULL for none); we frame it as the DOS
 * {count, text, CR} block the child reads at PSP:80h (initech-456). Returns 0 on
 * a clean run (CF clear), or the DOS error code (CF set; e.g. 0x0002 not found).
 *
 * ENV INHERITANCE (beads initech-1i0x Tranche E inc 3): BEFORE the syscall we
 * serialize the master environment into the dedicated ENV_BLOCK region (the DOS
 * env-block format: "NAME=VALUE\0" entries + a final extra NUL) and set
 * blk.env_block = ENV_BLOCK (the FLAT-linear contract of exec_param_block_t.env_
 * block; psp.c stores it as env_seg via flat_to_fake_paragraph). The loader then
 * does NOT overwrite that block and the child PSP env_seg points at the inherited
 * copy -- a per-process COPY by construction (a separate physical region from the
 * shell's g_master_env). The env is serialized into THE SAME ENV_BLOCK the loader
 * would otherwise stub empty; the loader's inc-3 conditional respects whichever we
 * pass. If the env is somehow too large for ENV_BLOCK_CAP (impossible with the
 * 513-byte env.h ceiling vs the 4096-byte region, but checked for fail-loud
 * discipline), we DO NOT write a truncated/garbage block: print a diagnostic and
 * forward env_block=0 (inherit-empty) -- the cleanest fail-loud choice (the child
 * still runs, with an empty env, never a corrupt one). the repository contract. */
static uint16_t dos_exec(const char *path, const char *tail)
{
    /* DOS-format command tail: byte0 = count, bytes1..count = text, then CR.
     * Clamp the text to the PSP cmd_tail capacity (psp_build clamps again). */
    uint8_t tailblk[1u + CMD_LINE_MAX + 1u];
    uint32_t n = 0;
    if (tail != 0) {
        while (tail[n] != '\0' && n < CMD_LINE_MAX) {
            tailblk[1u + n] = (uint8_t)tail[n];
            n++;
        }
    }
    tailblk[0]      = (uint8_t)n;     /* count of text chars (n <= 128)           */
    tailblk[1u + n] = 0x0Du;          /* CR terminator (real-DOS PSP:80h)         */

    /* Serialize the master env into the ENV_BLOCK region (inc 3). On overflow
     * (env_serialize returns 0) fail loud: do NOT point the child at a half-written
     * block -- forward env_block=0 so the loader synthesizes a clean empty env. */
    uint32_t env_block = (uint32_t)ENV_BLOCK;
    {
        int wrote = env_serialize(&g_master_env, (uint8_t *)(uintptr_t)ENV_BLOCK,
                                  (int)ENV_BLOCK_CAP);
        if (wrote == 0) {
            dos_print(MSG_DOS_0031 "\r\n$");
            env_block = 0u;           /* inherit-empty (clean), never a garbage env */
        }
    }

    exec_param_block_t blk;
    blk.env_block = env_block;        /* ENV_BLOCK (populated) or 0 (inherit-empty) */
    blk.cmd_tail  = (uint32_t)(uintptr_t)tailblk;
    blk.fcb1      = 0u;
    blk.fcb2      = 0u;

    uint32_t ax = 0x4B00u;
    uint32_t carry = 0;
    __asm__ __volatile__(
        "int $0x21\n\t"
        "sbb %1, %1"
        : "+a"(ax), "=r"(carry)
        : "d"((uint32_t)(uintptr_t)path), "b"((uint32_t)(uintptr_t)&blk)
        : "cc", "memory");
    if (carry != 0u) {
        return (uint16_t)(ax & 0xFFFFu);
    }
    return 0u;
}

/* AH=4Dh GET RETURN CODE (of the last AH=4Bh EXEC child): AL = the child's exit
 * code, AH = the termination type (1 = Ctrl-C). DOS consumes both bytes on
 * read, so retain the type along with ERRORLEVEL immediately after EXEC.
 * Ref: DOS 3.3 PRM AH=4Dh; int21.c do_get_return_code (AL=g_last_child_rc). */
static uint16_t dos_get_child_status(void)
{
    uint32_t ax = 0x4D00u;     /* AH=4Dh, AL=00 */
    __asm__ __volatile__(
        "int $0x21"
        : "+a"(ax)
        :
        : "cc", "memory");
    return (uint16_t)(ax & 0xFFFFu);
}

/* AH=08h CHARACTER INPUT, NO ECHO: block for one keystroke, AL=char.  Used by
 * the batch PAUSE directive (DOS PAUSE waits for a key without echoing it).
 * Ref: DOS 3.3 PRM AH=08h; int21.c do_conin_noecho. */
static uint8_t dos_conin(void)
{
    uint32_t ax = 0x0800u;
    __asm__ __volatile__(
        "int $0x21"
        : "+a"(ax)
        :
        : "cc", "memory");
    return (uint8_t)(ax & 0xFFu);     /* AL = the char read */
}

/* The batch ERRORLEVEL: the exit code of the most recently EXEC'd external
 * program, latched from AH=4Dh after each dos_exec.  `IF ERRORLEVEL n` tests
 * `g_errorlevel >= n` (DOS semantics).  Internal built-ins do NOT change it
 * (DOS only sets ERRORLEVEL from a child process's exit code).  File scope so
 * run_external (the latch site) and run_batch (the IF-eval site) share it. */
static uint8_t g_errorlevel = 0u;

/* Set to 1 when a nonpermanent processor accepts EXIT, from the prompt or a
 * batch. The permanent primary ignores it. The batch interpreter
 * checks this after each dispatched line and unwinds (CALL nests included), and
 * command_repl's main loop returns on it.  File scope so dispatch_line (the
 * setter) and command_repl / run_batch (the checkers) share one flag. */
static int g_shell_exit = 0;
static int g_shell_permanent = 1;
static int21_break_recovery_t g_shell_break;

/* AH=30h GET VERSION: AL=major, AH=minor. */
static void dos_getver(uint8_t *major, uint8_t *minor)
{
    uint32_t ax = 0x3000u;
    __asm__ __volatile__(
        "int $0x21"
        : "+a"(ax)
        :
        : "cc", "memory");
    *major = (uint8_t)(ax & 0xFFu);
    *minor = (uint8_t)((ax >> 8) & 0xFFu);
}

/* AH=33h AL=00h GET CTRL-BREAK STATE (beads initech-er3h; ADR-0003 Amendment
 * DEC-16). Returns the current BREAK flag in DL (0=OFF, 1=ON). The shell BREAK
 * built-in dogfoots the OS API (a real `int $0x21`) exactly as VER dogfoots
 * AH=30h, so a flag change anywhere (CONFIG.SYS, AH=33h SET) is reflected. */
static uint8_t dos_get_break(void)
{
    uint32_t ax = 0x3300u;     /* AH=33h, AL=00h GET */
    uint32_t dx = 0;
    __asm__ __volatile__(
        "int $0x21"
        : "+a"(ax), "=d"(dx)
        : "d"(0u)
        : "cc", "memory");
    return (uint8_t)(dx & 0xFFu);
}

/* AH=33h AL=01h SET CTRL-BREAK STATE (beads initech-er3h; DEC-16). DL = the new
 * flag (the dispatcher NORMALIZES non-zero -> ON). Writes the SAME g_break_flag
 * AH=33h GET / CONFIG.SYS BREAK= read. */
static void dos_set_break(uint8_t on)
{
    uint32_t ax = 0x3301u;     /* AH=33h, AL=01h SET */
    __asm__ __volatile__(
        "int $0x21"
        : "+a"(ax)
        : "d"((uint32_t)on)
        : "cc", "memory");
}

/* AH=39h MKDIR (CREATE DIRECTORY): EDX -> ASCIIZ path. Returns 0 on success, or
 * the DOS error code (CF set) -- e.g. 0x0005 ACCESS_DENIED (name exists /
 * non-root parent / no write backend), 0x0003 PATH_NOT_FOUND. The dispatcher's
 * do_mkdir owns the FAT12 write path (beads initech-u6wa); we only call it. */
static uint16_t dos_mkdir(const char *path)
{
    uint32_t ax = 0x3900u;
    uint32_t carry = 0;
    __asm__ __volatile__(
        "int $0x21\n\t"
        "sbb %1, %1"
        : "+a"(ax), "=r"(carry)
        : "d"((uint32_t)(uintptr_t)path)
        : "cc", "memory");
    if (carry != 0u) {
        return (uint16_t)(ax & 0xFFFFu);
    }
    return 0u;
}

/* AH=3Ah RMDIR (REMOVE DIRECTORY): EDX -> ASCIIZ path. Returns 0 on success, or
 * the DOS error code (CF set) -- 0x0003 PATH_NOT_FOUND (missing / not a dir),
 * 0x0005 ACCESS_DENIED (non-empty), 0x0010 CURRENT_DIR (root / the CWD). The
 * dispatcher's do_rmdir owns the checks (beads initech-u6wa); we only call it. */
static uint16_t dos_rmdir(const char *path)
{
    uint32_t ax = 0x3A00u;
    uint32_t carry = 0;
    __asm__ __volatile__(
        "int $0x21\n\t"
        "sbb %1, %1"
        : "+a"(ax), "=r"(carry)
        : "d"((uint32_t)(uintptr_t)path)
        : "cc", "memory");
    if (carry != 0u) {
        return (uint16_t)(ax & 0xFFFFu);
    }
    return 0u;
}

/* AH=3Bh CHDIR (CHANGE CURRENT DIRECTORY): EDX -> ASCIIZ path. Returns 0 on
 * success, or the DOS error code (CF set) -- 0x0003 PATH_NOT_FOUND (missing dir
 * / CHDIR into a file). The dispatcher's do_chdir resolves "" / "\\" / "." to a
 * no-op-at-root success and walks ".."/relative/absolute (beads initech-u6wa). */
static uint16_t dos_chdir(const char *path)
{
    uint32_t ax = 0x3B00u;
    uint32_t carry = 0;
    __asm__ __volatile__(
        "int $0x21\n\t"
        "sbb %1, %1"
        : "+a"(ax), "=r"(carry)
        : "d"((uint32_t)(uintptr_t)path)
        : "cc", "memory");
    if (carry != 0u) {
        return (uint16_t)(ax & 0xFFFFu);
    }
    return 0u;
}

/* AH=47h GET CURRENT DIRECTORY: DL=drive (0=default, 1=A:), ESI -> a 64-byte
 * buffer the dispatcher fills with the canonical ROOT-RELATIVE CWD path (NO
 * leading '\', NO drive; the root is the empty string). `buf` must hold >=
 * INT21_CWD_MAX (64) bytes. The buffer is left a valid ASCIIZ string on entry so
 * a failing call (invalid drive) leaves it empty rather than uninitialized. */
static uint32_t dos_getcwd(uint8_t drive, char *buf)
{
    uint32_t ax = 0x4700u, carry;
    buf[0] = '\0';
    __asm__ __volatile__(
        "int $0x21\n\t"
        "sbb %1, %1"
        : "+a"(ax), "=r"(carry)
        : "d"((uint32_t)drive), "S"((uint32_t)(uintptr_t)buf)
        : "cc", "memory");
    return carry;   /* nonzero: invalid drive (AX=000Fh) */
}

/* The shell's DTA: a dedicated 43-byte find-record buffer FINDFIRST/NEXT write
 * into (bound via AH=1Ah). File scope so it outlives each DIR invocation. */
static find_data_t g_shell_dta;

/* A scratch line buffer for output formatting (DIR lines, etc.). */
static char g_out[64];

/* ---- the controlled diagnostics (kernel/include/dos_messages.json, ADR-0003 App C) ----
 * The controlled vocabulary (DEC-13) has a SINGLE source of truth: the generated
 * build/dos_messages.h catalogue (MSG_DOS_*). No inline literal text lives here;
 * the use-sites reference the catalogue macros directly. */

/* ---- the built-in command handlers ---------------------------------------- */

/* SET [NAME[=VALUE]] (beads initech-1i0x Tranche E inc 2).
 * Ref: DOS 3.3 COMMAND.COM SET (DEC-11 / Appendix D).
 *   LIST   -> print every "NAME=VALUE\r\n" from the master env.
 *   ASSIGN -> env_set(name, value); on overflow print env-full message.
 *   CLEAR  -> env_unset(name); silent on success (DOS SET NAME= is silent).
 *   QUERY  -> env_get(name); print "NAME=value\r\n" if found, else error.
 * SET-specific diagnostics also use the controlled catalogue (initech-bcg.13). */
static void builtin_set(const char *arg)
{
    set_cmd_t sc;

    cmd_set_parse(arg, &sc);

    switch (sc.op) {

        case SET_OP_LIST: {
            /* Print every entry as "NAME=VALUE\r\n" via AH=40h (raw write).
             * env_entry returns the full "NAME=VALUE" ASCIIZ string. */
            int count = env_count(&g_master_env);
            int i;
            for (i = 0; i < count; i++) {
                const char *entry = env_entry(&g_master_env, i);
                if (entry != 0) {
                    dos_puts_raw(entry);
                    dos_print("\r\n$");
                }
            }
            break;
        }

        case SET_OP_ASSIGN: {
            /* UPSERT; env_set upcases the name (DOS semantics). */
            if (!env_set(&g_master_env, sc.name, sc.value)) {
                /* Overflow: the new entry would not fit in the 512-byte arena. */
                dos_print(MSG_DOS_0031 "\r\n$");
            }
            break;
        }

        case SET_OP_CLEAR: {
            /* Remove the variable (silent on success; silent if already absent,
             * matching DOS SET NAME= behaviour -- it does not error on missing). */
            env_unset(&g_master_env, sc.name);
            break;
        }

        case SET_OP_QUERY: {
            /* Show the current value if defined, else print an error. */
            const char *val = env_get(&g_master_env, sc.name);
            if (val != 0) {
                /* Print "NAME=value\r\n". sc.name is verbatim from the arg
                 * (not upcased), but DOS SET QUERY mirrors the stored name.
                 * Use env_get's result to walk back to the full stored entry. */
                int count = env_count(&g_master_env);
                int i;
                for (i = 0; i < count; i++) {
                    const char *entry = env_entry(&g_master_env, i);
                    if (entry != 0) {
                        /* Find the stored name portion and check it matches. */
                        const char *eq = entry;
                        while (*eq != '\0' && *eq != '=') {
                            eq++;
                        }
                        if (*eq == '=' && (eq + 1) == val) {
                            dos_puts_raw(entry);
                            dos_print("\r\n$");
                            break;
                        }
                    }
                }
            } else {
                /* Not defined: mirror the DOS "Variable not defined" phrasing. */
                dos_print(MSG_DOS_0032 "\r\n$");
            }
            break;
        }
    }
}

/* PROMPT [template] (beads initech-dibc; ADR-0003 DEC-12).
 *   PROMPT <template> -> env_set(&g_master_env, "PROMPT", template).
 *   PROMPT (no arg)   -> env_set(&g_master_env, "PROMPT", "$P$G")  (reset to
 *                        the DOS 3.3 default prompt; DEC-12 establishes "$P$G"
 *                        as the InitechDOS default, matching DOS 3.3 on a
 *                        single-floppy system).
 * Silent on success (DOS PROMPT prints nothing). On env overflow: "Out of
 * environment space" (matching the SET built-in's phrasing; SET-specific, not
 * in the MSG-DOS-NNNN catalogue). The REPL reads back env_get("PROMPT") at
 * every prompt print, so the new string takes effect immediately next loop. */
static void builtin_prompt(const char *arg)
{
    const char *templ;
    const char *p;

    /* Skip leading whitespace to determine if the arg is empty. */
    p = arg;
    while (*p == ' ' || *p == '\t') {
        p++;
    }

    /* Empty (or all-whitespace) arg -> reset to "$P$G" (the DOS 3.3 default).
     * Ref: ADR-0003 DEC-12: the InitechDOS prompt default is "$P$G". */
    templ = (*p == '\0') ? "$P$G" : p;

    if (!env_set(&g_master_env, "PROMPT", templ)) {
        dos_print(MSG_DOS_0031 "\r\n$");
    }
    /* Success is SILENT (DOS PROMPT prints nothing on success). */
}

/* sy5f: PATH and SET PATH share the master environment used by EXEC/BAT
 * resolution. Ref: ADR-0003 DEC-11; MS-DOS 3.3 Reference p.97 / PDF182,
 * p.348 / PDF433 (empty-path diagnostic; task's DOS spelling "No Path"). */
static void builtin_path(const char *arg)
{
    char value[CMD_LINE_MAX];
    while (is_space(*arg) || *arg == '=') arg++;
    if (!*arg) {
        const char *path = env_get(&g_master_env, "PATH");
        if (path && *path) {
            dos_puts_raw("PATH="); dos_puts_raw(path); dos_print("\r\n$");
        } else dos_print("No Path\r\n$");
        return;
    }
    int n = 0;
    while (*arg && n < CMD_LINE_MAX - 1) value[n++] = cmd_upcase_char(*arg++);
    while (n && is_space(value[n-1])) n--;
    value[n] = 0;
    if (n == 1 && value[0] == ';') env_unset(&g_master_env, "PATH");
    else if (!env_set(&g_master_env, "PATH", value))
        dos_print(MSG_DOS_0031 "\r\n$");
}

/* DIR: existing FINDFIRST/FINDNEXT operand behavior, DOS 3.3 display.
 * Ref: User Guide pp.28-29 / PDF 41-42; controlled fragments from the
 * deliberate LOOK the repository contract amendment to kernel/include/dos_messages.json. DTA supplies
 * the packed timestamp, AH=36h the FAT free count, mounted root the label. */
static void cwd_display(char *out);
/* VOL reuses DIR's root-label reader and controlled text. Only the mounted
 * drive A exists (INT21 GETCWD/GETSPACE contract). MS 3.3 p.126 / PDF211. */
/* UG p26 / Reference pp57-58: explicit paths do not change the default.
 * The approved catalogue fixes spacing; substitute only the selected letter. */
static void print_volume_identity(char drive, const char *label)
{
    const char *source = label[0] ? MSG_DOS_0021 : MSG_DOS_0022;
    char text[64]; unsigned i=0;
    do { text[i]=source[i]; } while(source[i++]);
    text[17]=drive;
    dos_puts_raw(text);
    if(label[0]) dos_puts_raw(label);
}

static void builtin_vol(const char *arg)
{
    while (is_space(*arg)) arg++;
    if (*arg && arg[1]!=':') { dos_print(MSG_DOS_0004 "\r\n$"); return; }
    const char *selected=arg;
    if (int21_select_path(&selected)) { dos_print(MSG_DOS_0004 "\r\n$"); return; }
    while (is_space(*selected)) selected++;
    if (*selected) { dos_print(MSG_DOS_0010 "\r\n$"); return; }
    char drive=(char)('A'+int21_io_drive());
    char label[12];
    if (fileio_fat_volume_label(label)<0) {
        dos_print(MSG_DOS_0009 "\r\n$");
        return;
    }
    dos_print("\r\n$");
    print_volume_identity(drive, label);
    dos_print("\r\n$");
}
/* e47v: MS-DOS 3.3 Reference pp.57-58 / PDF142-143: one qualified
 * operand, filename.* / *.ext shorthand, /P and five-column /W. Directory
 * canonicalization uses the backend without CHDIR, so DIR never changes CWD. */
static void builtin_dir(const char *arg)
{
    int n;
    uint32_t files = 0;
    char label[12], disp[3 + INT21_CWD_MAX + 4];
    uint32_t ax=0x3600u, bx, cx, dx=0u;
    char spec[CMD_LINE_MAX], parent[CMD_LINE_MAX];
    /* DIR /P pauses after 23 entries, the header scrolled away (genuine
     * DOS 3.30, tests/dos33/reference/dir-product-disk PAUSE.TXT). */
    int wide = 0, page = 0, len = 0, rows = 0, column = 0;
    while (*arg) {
        if (is_space(*arg)) { arg++; continue; }
        if (*arg == '/') {
            char option = cmd_upcase_char(*++arg);
            if (option == 'W') wide = 1;
            else if (option == 'P') page = 1;
            else { dos_error(MSG_DOS_0064 "\r\n$"); return; }
            arg++;
            continue;
        }
        if (len) { dos_print(MSG_DOS_0010 "\r\n$"); return; }
        while (*arg && !is_space(*arg) && *arg != '/') {
            if (len >= CMD_LINE_MAX - 5) {
                dos_print(MSG_DOS_0010 "\r\n$"); return;
            }
            spec[len++] = cmd_upcase_char(*arg++);
        }
    }
    spec[len] = 0;
    const char *selected = spec;
    if (int21_select_path(&selected)) {
        dos_print(MSG_DOS_0004 "\r\n$"); return;
    }
    disp[0] = (char)('A'+int21_io_drive()); disp[1] = ':'; disp[2] = '\\';
    if (int21_directory_path(spec, disp+3, INT21_CWD_MAX)) {
        if (len && spec[len-1] != '\\' && spec[len-1] != ':') spec[len++] = '\\';
        spec[len++] = '*'; spec[len++] = '.'; spec[len++] = '*'; spec[len] = 0;
    } else {
        int leaf = 0;
        for (int i=0; i<len; i++) if (spec[i] == '\\' || spec[i] == ':') leaf = i+1;
        for (int i=0; i<leaf; i++) parent[i] = spec[i];
        parent[leaf] = 0;
        if (!int21_directory_path(parent, disp+3, INT21_CWD_MAX)) {
            dos_print(MSG_DOS_0003 "\r\n$"); return;
        }
        if (spec[leaf] == '.') {
            for (int i=len; i>=leaf; i--) spec[i+1] = spec[i];
            spec[leaf] = '*'; len++;
        }
        int dot = 0;
        for (int i=leaf; i<len; i++) if (spec[i] == '.') dot = 1;
        if (!dot) { spec[len++] = '.'; spec[len++] = '*'; spec[len] = 0; }
    }

    dx=(uint32_t)(disp[0]-'A'+1);
    /* AH=36h counts live FAT free clusters; never infer space from file sizes.
     * Technical Reference AH=36h; the host gate compares this backend to mdir. */
    __asm__ __volatile__("int $0x21" : "+a"(ax), "=b"(bx), "=c"(cx), "+d"(dx) : : "cc", "memory");
    if ((ax&0xFFFFu)==0xFFFFu) {
        dos_print(MSG_DOS_0004 "\r\n$");
        return;
    }
    if (fileio_fat_volume_label(label)<0) {
        int pos=0;
        for (const char *p=MSG_DOS_0007; *p; p++) {
            if (*p=='%' && p[1]=='c') { g_out[pos++]='A'; p++; }
            else g_out[pos++]=*p;
        }
        g_out[pos]=0;
        dos_puts_raw(g_out);
        dos_print("\r\n$");
        return;
    }
    uint32_t free_bytes=(ax&0xFFFFu)*(bx&0xFFFFu)*(cx&0xFFFFu);

    /* Genuine DOS 3.30 (tests/dos33/reference/dir-product-disk DIRS.TXT,
     * dir-redirection LIST.DOC): a blank line, the volume line with the
     * label padded to its 11 characters, "Directory of" and two spaces,
     * a blank line; /W and the plain listing alike. */
    dos_setdta(&g_shell_dta);
    dos_print("\r\n$");
    if (label[0]) {
        unsigned n = 0;
        while (label[n]) n++;
        while (n < 11u) label[n++] = ' ';
        label[11] = 0;
    }
    print_volume_identity(disp[0], label);
    dos_print("\r\n$");
    dos_puts_raw(MSG_DOS_0023);
    dos_write(" ",1u);
    dos_puts_raw(disp);
    dos_print("\r\n\r\n$");

    /* Search attribute 0x10 (DIRECTORY) so subdir entries are listed too; the
     * dispatcher already includes plain files. */
    /* Abort at a failed read of the directory returns to the prompt with
     * nothing more; Fail says File not found (genuine DOS 3.30, a bad sector
     * in C:\SAMPLES's cluster: reports phase5/s3-frame-mek8c, initech-mek8c). */
    if (!dos_findfirst(spec, DIR_ATTR_DIRECTORY)) {
        if (g_shell_break.interrupted) return;
        dos_print(MSG_DOS_0003 "\r\n$");
        return;
    }
    do {
        if (page && rows >= 23) {
            dos_print("Strike a key when ready . . .$");
            (void)dos_conin();
            /* User's Guide p.159 / PDF244: ^C aborts the current command,
             * rather than satisfying DIR /P's request for the next page. */
            if (g_shell_break.interrupted) return;
            dos_print("\r\n$"); rows = 0;
        }
        if (wide) {
            char cell[17];
            int pos=cmd_format_dir_wide(g_shell_dta.fname,g_shell_dta.attr,(unsigned)column,cell);
            dos_write(cell, (uint32_t)pos);
            if (++column == 5) { dos_print("\r\n$"); column = 0; rows++; }
        } else {
        n = cmd_format_dir_line(g_shell_dta.fname, g_shell_dta.fsize,
                                g_shell_dta.attr, g_shell_dta.fdate,
                                g_shell_dta.ftime, g_out);
        dos_write(g_out, (uint32_t)n);
        rows++;
        }
        files++;
    } while (dos_findnext());

    if (wide && column) dos_print("\r\n$");

    n=cmd_format_dir_footer(files,free_bytes,g_out);
    dos_write(g_out,(uint32_t)n);
}

/* Compose the displayable CWD ("A:\" + the root-relative path AH=47h reports)
 * into `out`. The root is the empty root-relative string -> "A:\"; a subdir
 * "SUB" -> "A:\SUB". `out` must hold >= 3 (drive+root '\') + INT21_CWD_MAX-1 + 1
 * (NUL) bytes. The result is ASCIIZ; no trailing CRLF (callers add framing). Used
 * by BOTH the $P$G prompt and CD-with-no-arg so the two never drift. */
static void cwd_display(char *out)
{
    char rel[INT21_CWD_MAX];   /* root-relative CWD text (no drive, no leading \) */
    int n = 0;
    int i = 0;

    dos_getcwd(0u, rel);              /* DL=0 -> the default drive (A:) */

    out[n++] = (char)('A'+int21_current_drive());
    out[n++] = ':';
    out[n++] = '\\';                  /* the drive + root separator -> "A:\" */
    while (rel[i] != '\0' && i < (int)(INT21_CWD_MAX - 1)) {
        out[n++] = rel[i++];          /* append the root-relative subpath */
    }
    out[n] = '\0';
}

static char prompt_drive(void)
{
    return (char)('A'+int21_current_drive());
}

/* CD/CHDIR: no arg => print the current directory ("A:\" or "A:\SUB"). A path arg
 * => AH=3Bh CHDIR; on success DOS is SILENT (the change shows at the next prompt),
 * on failure print the controlled "Invalid directory" (MSG-DOS-0018). The
 * dispatcher's do_chdir resolves ""/"\\"/"." to a no-op-at-root success and walks
 * ".."/relative/absolute subpaths (beads initech-u6wa / initech-ut6d). */
static void builtin_cd(const char *arg)
{
    for (const char *p=arg; *p; ++p) if (*p=='/') {
        dos_error(MSG_DOS_0064 "\r\n$");return;
    }
    char tok[CMD_TOKEN_MAX];
    int len = cmd_first_token(arg, tok);

    /* Genuine reference/diagnostics: the root has no parent directory.
     * Both CD .. and the adjacent CD.. retain root and report on CON. */
    if (tok[0]=='.' && tok[1]=='.' && !tok[2]) {
        char cwd[INT21_CWD_MAX];
        if (dos_getcwd(0u,cwd)==0u && !cwd[0]) {
            dos_error(MSG_DOS_0018 "\r\n$");return;
        }
    }

    if (len == 0) {
        /* No arg -> print the current directory (DOS 'CD' alone reports it).
         * Worst-case index math: cwd_display writes "A:\" (3) + up to
         * (INT21_CWD_MAX-1) relative-path bytes + NUL = 3 + INT21_CWD_MAX bytes,
         * so a bare [3 + INT21_CWD_MAX] buffer is exactly full. The +4 slack
         * leaves headroom (defensive, the repository contract; behavior unchanged). */
        char disp[3 + INT21_CWD_MAX + 4];
        cwd_display(disp);
        dos_puts_raw(disp);
        dos_print("\r\n$");
        return;
    }
    cmd_upcase_str(tok);              /* DOS upcases 8.3 path components */
    if (len == 2 && tok[1] == ':') {
        /* "CHDIR b: ... MS-DOS displays b:\user\pete" -- drive d's own
         * directory; the default drive is unchanged (MS-DOS 3.3 Reference
         * p.42 / PDF127; audit 2026-10-23-dos L011). AH=47h DL=1 is A:. */
        char disp[3 + INT21_CWD_MAX + 4];
        uint8_t d = (uint8_t)(tok[0] - 'A');
        if (d > 25u || dos_getcwd((uint8_t)(d + 1u), disp + 3) != 0u) {
            dos_print(MSG_DOS_0004 "\r\n$");
            return;
        }
        disp[0] = tok[0]; disp[1] = ':'; disp[2] = '\\';
        dos_puts_raw(disp);
        dos_print("\r\n$");
        return;
    }
    uint16_t err = dos_chdir(tok);
    if (err != 0u) dos_print(err == 15u ? MSG_DOS_0004 "\r\n$" : MSG_DOS_0018 "\r\n$");
    /* Success is SILENT -- the new path shows at the next prompt (real DOS 3.3). */
}

static int single_path_operand(const char *arg, char path[CMD_LINE_MAX]);

/* MD/MKDIR <path>: AH=39h CREATE DIRECTORY. No arg => "Required parameter
 * missing" (MSG-DOS-0011). On success DOS prints NOTHING; any failure (name
 * exists / no write backend / disk full / bad parent) => the single controlled
 * "Unable to create directory" (MSG-DOS-0017) -- real DOS uses ONE message per
 * command, not per error code (DEC-13). */
static void builtin_md(const char *arg)
{
    char path[CMD_LINE_MAX];
    if (!single_path_operand(arg, path)) {
        return;
    }
    cmd_upcase_str(path);            /* DOS upcases 8.3 path components */
    /* Abort returns to the prompt with nothing more said (genuine DOS 3.30,
     * tests/dos33/reference/md-write-refused/A.TXT). */
    if (dos_mkdir(path) != 0u && !g_shell_break.interrupted) {
        dos_print(MSG_DOS_0017 "\r\n$");   /* "Unable to create directory" */
    }
    /* Success is SILENT (DOS MD prints nothing on success). */
}

/* RD/RMDIR <path>: AH=3Ah REMOVE DIRECTORY. No arg => "Required parameter
 * missing" (MSG-DOS-0011). On success DOS prints NOTHING; any failure (missing /
 * not a directory / not empty / the root or current dir) => the single controlled
 * "Invalid path, not directory, or directory not empty" (MSG-DOS-0019). */
static void builtin_rd(const char *arg)
{
    char path[CMD_LINE_MAX];
    if (!single_path_operand(arg, path)) return;
    cmd_upcase_str(path);
    if (dos_rmdir(path) != 0u && !g_shell_break.interrupted) {
        dos_print(MSG_DOS_0019 "\r\n$");   /* "Invalid path, ... not empty" */
    }
    /* Success is SILENT (DOS RD prints nothing on success). */
}

/* CLS: CON's form-feed operation clears and homes without an ANSI driver.
 * Ref: DOS 3.3 User's Guide p.45 / PDF 130, Technical Reference p.3-13 /
 * PDF 82. Scrolling 25 newlines would leave the prompt on the last row. */
static void builtin_cls(void)
{
    /* Ref: DOS 3.3 User's Guide p.45 / PDF 130; Technical Reference
     * p.3-13 / PDF 82 (erase display homes). The CON console handles this
     * control byte directly, including when ANSI.SYS is not loaded. */
    dos_print("\f$");
}

/* VER: print the InitechDOS version line. Source the numbers from AH=30h
 * GETVER (3.30; ADR-0003 DEC-12) rather than hard-coding, so a GETVER change
 * is reflected. */
static void builtin_ver(void)
{
    uint8_t major = 0, minor = 0;
    int pos = 0;

    dos_getver(&major, &minor);
    dos_print("\r\nInitechDOS Version $");
    put_u_field(g_out, &pos, (uint32_t)major, 0);
    g_out[pos++] = '.';
    /* minor is the two-digit fractional part (30 -> ".30"); pad to 2 digits. */
    if (minor < 10u) {
        g_out[pos++] = '0';
    }
    put_u_field(g_out, &pos, (uint32_t)minor, 0);
    g_out[pos] = '\0';
    dos_puts_raw(g_out);
    dos_print("\r\n$");
}

/* ECHO <text> prints the text. dispatch_control handles ECHO state. */
static void builtin_echo(const char *arg)
{
    dos_puts_raw(arg);
    dos_print("\r\n$");
}

/* BREAK [ON|OFF]: bare reports the state on stdout; ON/OFF set silently;
 * any other operand is refused on CON with no state change (genuine
 * DOS 3.30 captures, dos33/reference/datetime*). INT 21h AH=33h. */
static void dos_error(const char *message);
static void builtin_break(const char *arg)
{
    int k = cmd_break_parse(arg);
    if (k == 1) { dos_set_break(1u); return; }
    if (k == 2) { dos_set_break(0u); return; }
    if (k < 0) {
        /* Captured: no state change, no report, diagnostic on CON. */
        dos_error("Must specify ON or OFF\r\n$");
        return;
    }
    if (dos_get_break() != 0u) {
        dos_print(MSG_DOS_0029 "\r\n$");
    } else {
        dos_print(MSG_DOS_0030 "\r\n$");
    }
}

/* DOS 3.30 VERIFY capture. Keep the flag in the DOS write service so
 * programs and COMMAND observe the same state through INT 21h AH=54h. */
static void builtin_verify(const char *arg)
{
    int mode = cmd_break_parse(arg);
    if (mode < 0) {
        dos_error("Must specify ON or OFF\r\n$");
        return;
    }

    uint32_t ax = mode == 0 ? 0x5400u : 0x2e00u | (unsigned)(mode == 1);
    uint32_t carry;
    __asm__ __volatile__("clc\n\tint $0x21\n\tsbb %1, %1"
                         : "+a"(ax), "=r"(carry) : "d"(0u) : "cc", "memory");
    if (carry) {
        dos_error("Invalid function\r\n$");
        return;
    }
    if (mode == 0) dos_print((ax & 1u) ? "VERIFY is on\r\n$" : "VERIFY is off\r\n$");
}

static int dos_handle_is_device(int handle)
{
    uint32_t ax = 0x4400u, info, carry;
    __asm__ __volatile__("int $0x21\n\tsbb %2, %2"
                         : "+a"(ax), "=d"(info), "=r"(carry)
                         : "b"((uint32_t)handle) : "cc", "memory");
    return !carry && (info & INT21_DEVINFO_ISDEV);
}

/* DOS 3.30 CTTY capture switches to a character device, discards output
 * through NUL, and restores it on CON. Preserve the current handles if
 * the requested device cannot be installed. */
static void builtin_ctty(const char *arg)
{
    char name[CMD_TOKEN_MAX];
    cmd_first_token(arg, name);
    cmd_upcase_str(name);
    int device = dos_open_mode(name, 2u);
    if (device < 0 || !dos_handle_is_device(device)) {
        if (device >= 0) dos_close(device);
        dos_error("Invalid device\r\n$");
        return;
    }

    int previous[3];
    int saved = 0, changed = 0;
    while (saved < 3) {
        previous[saved] = dos_dup(saved);
        if (previous[saved] < 0) break;
        ++saved;
    }
    if (saved == 3) {
        while (changed < 3 && dos_dup2(device, changed) >= 0) ++changed;
    }
    if (changed != 3) {
        for (int handle = 0; handle < changed; ++handle)
            (void)dos_dup2(previous[handle], handle);
    }
    while (saved > 0) dos_close(previous[--saved]);
    dos_close(device);
    if (changed != 3) dos_error("Invalid device\r\n$");
}

#elif defined(COMMAND_FILE_HOST)
/* Factory adapter issues the same calls to the actual INT21/FAT backend.
 * PRD 6.1: mtools on identical images is the independent oracle. */
#include "shell_files_host.h"
#elif defined(COMMAND_BATCH_FAT_HOST)
/* Same batch dispatcher with the real hosted INT21/FAT implementation. */
#include "batch_fat_host.h"
#else
/* Factory I/O seam; the batch execution driver below is shared verbatim. */
#include "batch_break_host.h"
#endif

/* Captured DOS 3.30 diagnostics go to CON even inside redirected batches.
 * Keep the saved stdout and its file position untouched. */
static void dos_error(const char *message)
{
    int h=dos_open_mode("CON",2u);
    if (h<0) { dos_print(message);return; }
    unsigned n=0;
    while (message[n] && message[n]!='$') ++n;
    dos_write_h(h,(const uint8_t *)message,n);
    dos_close(h);
}

#ifndef COMMAND_BATCH_HOST
/* DOS 3.30 directory review: validate the whole operand list before a
 * filesystem operation. A single path can fill the command tail. */
static int single_path_operand(const char *arg, char path[CMD_LINE_MAX])
{
    while (is_space(*arg)) ++arg;
    const char *end = arg;
    while (*end && !is_space(*end)) ++end;
    const char *rest = end;
    while (is_space(*rest)) ++rest;
    if (*rest || end - arg >= CMD_LINE_MAX) {
        dos_error(MSG_DOS_0038 "\r\n$");
        return 0;
    }
    if (end == arg) {
        dos_print(MSG_DOS_0011 "\r\n$");
        return 0;
    }
    int len = (int)(end - arg);
    for (int i = 0; i < len; ++i) path[i] = arg[i];
    path[len] = '\0';
    return 1;
}

/* TYPE <file>: write text to stdout (handle 1). The captured DOS 3.30
 * type-eof case stops at Ctrl-Z for both CON and redirected output.
 * Whole-sector reads: a failing sector is read, and asked about, once per
 * TYPE, as in DOS 3.30 (kernel/tests/fixtures/critical33/ignore.txt).
 * After Fail, DOS 3.30 reads again and asks again until A, R or I
 * (critical33/fail-fail-abort.txt). Its TYPE also writes AX=5 bytes of
 * stale buffer before each new prompt; this one writes nothing the read
 * did not fill (initech-winh). */
static void builtin_type(const char *arg)
{
    char name[CMD_TOKEN_MAX];
    int handle;
    static uint8_t chunk[512];
    uint32_t got;

    if (cmd_first_token(arg, name) == 0) {
        /* Genuine compat33/REDIR: TYPE is not an stdin filter. */
        dos_error(MSG_DOS_0038 "\r\n$");
        return;
    }
    cmd_upcase_str(name);   /* DOS upcases 8.3 names */

    handle = dos_open(name);
    if (handle < 0) {
        dos_error(handle == -15 ? MSG_DOS_0004 "\r\n$" : MSG_DOS_0003 "\r\n$");
        return;
    }
    for (;;) {
        got = dos_read(handle, chunk, sizeof(chunk));
        /* INT 23h resident recovery returns before the service completes:
         * EAX can still be the 3F00h request, not a byte count. Unwind through
         * CLOSE and the redirect epilogue without emitting any buffer bytes.
         * Ref: User's Guide p.159 / PDF244; ADR-0003 DEC-16 Fork A. */
        if (g_shell_break.interrupted) break;
        if (got == DOS_READ_ERROR && dos_ext_error() == INT21_ERR_FAIL_I24)
            continue;       /* Fail: read the same sector again, ask again */
        if (got == DOS_READ_ERROR || got > sizeof(chunk)) {
            /* initech-winh: a read failure is NOT a byte count -- abort
             * rather than flush `chunk` (possibly never written this call)
             * to stdout as if it were real file content. */
            dos_close(handle);
            dos_print(MSG_DOS_0002 "\r\n$");   /* catch-all diagnostic */
            return;
        }
        if (got == 0u) {
            break;          /* EOF */
        }
        uint32_t text = 0;
        while (text < got && chunk[text] != 0x1au) text++;
        if (text) dos_write((const char *)chunk, text);
        if (text < got || g_shell_break.interrupted) break;
    }
    dos_close(handle);
    /* TYPE writes the file bytes and nothing else, to a device or a file;
     * the blank line DOS shows after it is the one before the next prompt
     * (reference/shell-framing s5). */
}

static uint32_t copy_verify_offset;
static void copy_count(unsigned done)
{
    int n=0;put_u_field(g_out,&n,done,9);dos_write(g_out,(uint32_t)n);
    dos_puts_raw(MSG_DOS_0061);dos_print("\r\n$");
}
/* DOS 3.30 prints a COPY operand in upper case, whatever was typed
 * (dos33/reference/copywild2-plus TRACE.TXT, copy-messages s11.txt). */
static void copy_echo(const char *name)
{
    char up[CMD_LINE_MAX];unsigned n=0;
    while(name[n] && n<sizeof up-1){up[n]=cmd_upcase_char(name[n]);n++;}
    up[n]=0;dos_puts_raw(up);dos_print("\r\n$");
}
/* A source that names no file. DOS 3.30 prints the operand in upper case,
 * each * widened to the ? it stands for, the current drive before a leading
 * \, then File not found and the count (dos33/reference/copy-messages
 * s01-s07: NOTHERE.TXT, SUB\????????.XYZ, B:\SUB\????????.XYZ). */
static void copy_missing(const char *spec)
{
    char out[CMD_LINE_MAX+16];unsigned n=0,leaf=0,width=8,used=0;
    for(unsigned i=0;spec[i];i++)if(spec[i]=='\\' || spec[i]==':')leaf=i+1;
    if(spec[0]=='\\'){out[n++]=(char)('A'+int21_current_drive());out[n++]=':';}
    for(unsigned i=0;spec[i] && n<CMD_LINE_MAX;i++) {
        char c=spec[i];
        if(i>=leaf && c=='.'){width=3;used=0;out[n++]=c;continue;}
        if(i>=leaf && c=='*'){while(used<width){out[n++]='?';used++;}continue;}
        out[n++]=cmd_upcase_char(c);
        if(i>=leaf)used++;
    }
    out[n]=0;dos_puts_raw(out);
    dos_print(" " MSG_DOS_0003 "\r\n$");
    copy_count(0);
}
/* Real DOS 3.30 captures: dos33/reference and goldens/dataloss/dos.
 * Disk-full removes the output, even when it replaced an existing file or
 * was the first operand of an omitted-target concatenation. */
static int copy_full(const char *dest)
{
    (void)dos_unlink(dest);
    dos_print(MSG_DOS_0005 "\r\n$");
    return -1;
}
/* COPY execution. the repository contract: MS-DOS 3.3 Reference pp.50-52; ADR-0003 App A.
 * Resolve identity before CREAT; enumerate by ordinal and restart after file
 * calls (one kernel find context). No roster limit on wildcard source files. */
static int copy_path(char out[CMD_LINE_MAX],const char *spec,const char *leaf)
{
    unsigned prefix=0,n=0;
    for(unsigned i=0;spec[i];i++)if(spec[i]=='\\' || spec[i]==':')prefix=i+1;
    while(leaf[n])n++;
    if(prefix+n>=CMD_LINE_MAX)return 0;
    for(unsigned i=0;i<prefix;i++)out[i]=spec[i];
    for(unsigned i=0;i<=n;i++)out[prefix+i]=leaf[i];
    return 1;
}
static int copy_nth(const char *spec,unsigned n,char leaf[13])
{
    dos_setdta(&g_shell_dta);
    if(!dos_findfirst(spec,0))return 0;
    while(n--)if(!dos_findnext())return 0;
    for(unsigned i=0;i<13;i++)leaf[i]=g_shell_dta.fname[i];
    return 1;
}
/* Whole-sector reads: a failing sector is read, and asked about, once per
 * COPY, as in DOS 3.30 (kernel/tests/fixtures/critical33/copy-ignore.txt).
 * After Fail DOS 3.30 says only "0 File(s) copied" and leaves no target
 * (critical33/copy-fail.txt). */
static int copy_transfer(const char *source,const char *dest,int ascii,int append,
                         int verify,int preserve)
{
    static uint8_t chunk[512],check[512];
    int src=dos_open(source),dst=-1;
    if(src<0){dos_print(src == -15 ? MSG_DOS_0004 "\r\n$" : MSG_DOS_0003 "\r\n$");return 0;}
    int probe=dos_open(dest);
    if(probe == -15) { dos_close(src); dos_print(MSG_DOS_0004 "\r\n$"); return 0; }
    int same=probe>=0 && int21_same_file((uint16_t)src,(uint16_t)probe);
    if(probe>=0)dos_close(probe);
    if(probe<0 && probe!=-(int)INT21_ERR_FILE_NOT_FOUND && probe!=-(int)INT21_ERR_PATH_NOT_FOUND)goto denied;
    if(same) {
        dos_close(src);
        dos_print(MSG_DOS_0020 "\r\n$");
        int n=0;put_u_field(g_out,&n,0,9);dos_write(g_out,(uint32_t)n);
        dos_puts_raw(MSG_DOS_0061);dos_print("\r\n$");
        return 0;
    }
    dst=append ? dos_open_mode(dest,2):dos_creat(dest);
    /* DOS 3.30 dos33/reference/copy-messages: a target that cannot be
     * created (read-only, s08; a refused write answered F, audit r-r8)
     * is a File creation error and is counted; a missing directory is
     * Invalid directory with no count (s09). */
    if(dst<0 && !append) {
        dos_close(src);
        if(dst==-(int)INT21_ERR_PATH_NOT_FOUND){dos_print(MSG_DOS_0018 "\r\n$");return 0;}
        dos_print(MSG_DOS_0046 "\r\n$");return -1;
    }
    if(dst<0)goto denied;
    if(append && dos_lseek_end(dst)<0)goto denied;
    for(;;) {
        uint32_t got=dos_read(src,chunk,sizeof chunk);
        if(got==DOS_READ_ERROR && dos_ext_error()==INT21_ERR_FAIL_I24)goto refused;
        if(got==DOS_READ_ERROR)goto failed;
        if(!got)break;
        uint32_t take=got;
        if(ascii)for(uint32_t i=0;i<got;i++)if(chunk[i]==26){take=i;break;}
        /* A short count is the full-disk answer (TR pp.6-139/6-140): say so
         * with the [MS-DOS] message, Guide App. F p.337 (initech-66oc, L004). */
        uint32_t put=dos_write_h(dst,chunk,take);
        /* A write answered F: DOS 3.30 deletes the destination and prints
         * the count (critical33/write-fail.txt, initech-lzism). */
        if(put==DOS_WRITE_ERROR && dos_ext_error()==INT21_ERR_FAIL_I24)goto refused;
        if(put==DOS_WRITE_ERROR)goto failed;
        if(put!=take)goto full;
        if(verify && take) {
            /* READ back the just-written extent through a separate read
             * handle. /V checks recorded data, Reference pp.50-51. */
            int v=dos_open(dest);
            if(v<0)goto failed;
            uint32_t skip=0,offset=copy_verify_offset;
            while(skip<offset) {
                uint32_t n=offset-skip;
                if(n>sizeof check)n=sizeof check;
                if(dos_read(v,check,n)!=n){dos_close(v);goto failed;}
                skip+=n;
            }
            uint32_t n=dos_read(v,check,take);
            dos_close(v);
            if(n!=take)goto failed;
            for(uint32_t i=0;i<take;i++)if(check[i]!=chunk[i])goto failed;
        }
        copy_verify_offset+=take;
        if(take<got)break;
        if(g_shell_break.interrupted)goto failed;
    }
    if(preserve) {
        uint16_t time=0,date=0;
        int stamp=dos_filetime(src,0,&time,&date);
        if(stamp==0) {
            stamp=dos_filetime(dst,1,&time,&date);
        }
        if(stamp && stamp!=-(int)INT21_ERR_INVALID_FUNCTION)goto failed;
    }
    dos_close(src);dos_close(dst);return !g_shell_break.interrupted;
denied:
    dos_print(MSG_DOS_0009 "\r\n$");
    dos_close(src);if(dst>=0)dos_close(dst);return 0;
full:
    dos_close(src);dos_close(dst);
    return copy_full(dest);
refused:
    dos_close(src);dos_close(dst);
    if(!append)(void)dos_unlink(dest);
    return -2;   /* answered F: the caller counts, as after a full disk */
failed:
    dos_close(src);if(dst>=0)dos_close(dst);
    if(!g_shell_break.interrupted)dos_print(MSG_DOS_0002 "\r\n$");
    return 0;
}

/* OEM DOS 3.30 compat33/NAMES: an explicit COPY destination leaf keeps
 * the first eight name and three extension characters. Path validation and
 * the raw INT21 namespace remain the filesystem's responsibility. */
static void copy_short_leaf(char *path)
{
    char *leaf=path, *dot=0;
    for (char *p=path; *p; ++p) if (*p=='\\' || *p==':') leaf=p+1;
    if (!*leaf || *leaf=='.') return;
    for (char *p=leaf; *p; ++p) if (*p=='.') {
        if (dot) return; /* leave invalid multiple-dot names to INT21 */
        dot=p;
    }
    char shortname[13]; unsigned n=0;
    for (char *p=leaf; *p && *p!='.' && n<8; ++p) shortname[n++]=*p;
    if (dot && dot[1]) {
        shortname[n++]='.';
        for (unsigned i=1; dot[i] && i<=3; ++i) shortname[n++]=dot[i];
    }
    shortname[n]=0;
    for (unsigned i=0; i<=n; ++i) leaf[i]=shortname[i];
}

static void builtin_copy(const char *arg)
{
    cmd_copy_t plan;
    if(!cmd_copy_parse(arg,&plan)) {
        for (const char *p=arg; *p; ++p) if (*p=='/') {
            char option=cmd_upcase_char(p[1]);
            if (option!='A' && option!='B' && option!='V') {
                dos_error(MSG_DOS_0064 "\r\n$");return;
            }
        }
        const char *p=arg;while(is_space(*p))p++;
        dos_print(*p ? MSG_DOS_0010 "\r\n$":MSG_DOS_0011 "\r\n$");return;
    }
    char dest[CMD_LINE_MAX],base[13],source[CMD_LINE_MAX],mapped[13];
    int omitted=!plan.dest[0];
    if(omitted && plan.joined) {
        const char *first=plan.names+plan.offset[0];
        if(cmd_has_wildcard(first)){dos_print(MSG_DOS_0002 "\r\n$");return;}
        for(unsigned i=0;(dest[i]=first[i])!=0;i++){}
        /* DOS 3.30 omitted-target capture: the final source mode also
         * governs the implied destination, including its EOF byte. */
        plan.dest_mode = plan.mode[plan.count - 1];
    } else if(omitted) { dest[0]='.';dest[1]=0; }
    else for(unsigned i=0;(dest[i]=plan.dest[i])!=0;i++){}
    int directory=int21_directory_exists(dest);
    if (!omitted && !directory && !cmd_has_wildcard(dest)) copy_short_leaf(dest);
    int per_file=directory || cmd_has_wildcard(dest);
    int combined=plan.joined || (!per_file && cmd_has_wildcard(plan.names));
    unsigned done=0;
    int append=omitted && plan.joined;
    /* DOS 3.30 dos33/reference/copy-messages s11: COPY X1+A X1 appends to
     * X1 as if the destination were omitted. */
    if(!omitted && plan.joined && !per_file && !cmd_has_wildcard(plan.names+plan.offset[0])) {
        int f=dos_open(plan.names+plan.offset[0]),t=dos_open(dest);
        append=f>=0 && t>=0 && int21_same_file((uint16_t)f,(uint16_t)t);
        if(f>=0)dos_close(f);
        if(t>=0)dos_close(t);
    }
    /* Genuine DOS 3.30 copywild captures: in a combined copy the
     * destination may itself be an enumerated source (see below). */
    int dest_existed=0, any_copied=0;
    uint8_t missing[CMD_COPY_MAX] = {0};
    /* The warning on Reference p.51 applies to every source, including a
     * later + operand. Probe explicit identities BEFORE the first CREAT. */
    if(!per_file) {
        int target=dos_open(dest);
        dest_existed=target>=0;
        for(unsigned s=0;s<plan.count;s++) {
            const char *name=plan.names+plan.offset[s];
            if(cmd_has_wildcard(name))continue;
            int h=dos_open(name);
            int same=h>=0 && target>=0 && int21_same_file((uint16_t)h,(uint16_t)target);
            if(h>=0)dos_close(h);
            /* DOS 3.30 COPY audit: a missing explicit source is skipped
             * in a concatenation with a separate output filename. */
            if (plan.joined && !omitted && h == -(int)INT21_ERR_FILE_NOT_FOUND) {
                missing[s] = 1;
                continue;
            }
            if(h == -(int)INT21_ERR_FILE_NOT_FOUND || h == -(int)INT21_ERR_PATH_NOT_FOUND) {
                if(target>=0)dos_close(target);
                copy_missing(name);
                return;
            }
            if(h<0 || (same && !(append && s==0))) {
                if(target>=0)dos_close(target);
                dos_print(same ? MSG_DOS_0020 "\r\n$":MSG_DOS_0003 "\r\n$");
                if(same) {
                    int n=0;put_u_field(g_out,&n,0,9);dos_write(g_out,(uint32_t)n);
                    dos_puts_raw(MSG_DOS_0061);dos_print("\r\n$");
                }
                return;
            }
        }
        if(target>=0)dos_close(target);
    }
    int head=plan.joined && append;   /* the first source is the retained base */
    copy_verify_offset=0;
    /* Omitted-target concatenation retains the first source, then appends.
     * With /A, replace its first EOF by the following sources (p.52). */
    if(append) {
        copy_echo(plan.names+plan.offset[0]);
        int h=dos_open(dest);uint8_t c;
        if(h<0){dos_print(MSG_DOS_0003 "\r\n$");return;}
        uint32_t got;
        while((got=dos_read(h,&c,1))==1 && (plan.mode[0]==2 || c!=26))copy_verify_offset++;
        dos_close(h);
        if(got==DOS_READ_ERROR){dos_print(MSG_DOS_0009 "\r\n$");return;}
        /* Existing EOF removal needs a positioned truncate before append. */
        h=dos_open_mode(dest,2);
        if(h<0 || dos_seek_absolute(h,copy_verify_offset)<0 || dos_seteof(h)<0) {
            if(h>=0)dos_close(h);
            dos_print(MSG_DOS_0009 "\r\n$");return;
        }
        dos_close(h);
    }
    unsigned outer=0;
    do {
        if(per_file) {
            const char *first=plan.names+plan.offset[0];
            if(!copy_nth(first,outer++,base)) {
                if(outer==1){copy_missing(first);return;}
                break;
            }
        }
        char target[CMD_LINE_MAX];
        if(per_file) {
            if(directory) {
                unsigned n=str_len(dest),k=str_len(base);
                if(n+k+2>sizeof target)return;
                for(unsigned i=0;i<n;i++)target[i]=dest[i];
                if(n && dest[n-1]!='\\' && dest[n-1]!=':')target[n++]='\\';
                for(unsigned i=0;i<=k;i++)target[n+i]=base[i];
            } else {
                const char *leaf=dest;
                for(const char *p=dest;*p;p++)if(*p=='\\' || *p==':')leaf=p+1;
                if(!cmd_name_map(base,leaf,mapped) || !copy_path(target,dest,mapped))return;
            }
            append=0;copy_verify_offset=0;
        } else for(unsigned i=0;(target[i]=dest[i])!=0;i++){}
        for(unsigned s=head?1u:0u;s<plan.count;s++) {
            if (missing[s]) continue;
            const char *spec=plan.names+plan.offset[s];
            unsigned ordinal=0;
            char prev_leaf[13]="";int have_prev=0;
            do {
                if(per_file) {
                    if(s==0) { if(!copy_path(source,spec,base))return; }
                    else if(cmd_has_wildcard(spec)) {
                        const char *leaf=spec;
                        for(const char *p=spec;*p;p++)if(*p=='\\' || *p==':')leaf=p+1;
                        if(!cmd_name_map(base,leaf,mapped) || !copy_path(source,spec,mapped))return;
                    } else for(unsigned i=0;(source[i]=spec[i])!=0;i++){}
                } else if(cmd_has_wildcard(spec)) {
                    if(!copy_nth(spec,ordinal++,base))break;
                    /* Creating the destination can insert it before the
                     * enumeration cursor and yield the previous leaf
                     * again; genuine DOS copies each source once. */
                    if(have_prev) {
                        int same_leaf=1;
                        for(unsigned i=0;i<13;i++) {
                            if(base[i]!=prev_leaf[i]) { same_leaf=0; break; }
                            if(!base[i])break; /* DTA bytes after NUL are unspecified */
                        }
                        if(same_leaf)continue;
                    }
                    if(!copy_path(source,spec,base))return;
                } else for(unsigned i=0;(source[i]=spec[i])!=0;i++){}
                int ascii=plan.mode[s]==1 || (!plan.mode[s] && combined);
                /* DOS 3.30 reference/copywild-per-file displays each wildcard match. */
                if(combined || cmd_has_wildcard(spec)) copy_echo(source);
                if(combined && !per_file && cmd_has_wildcard(spec)) {
                    /* Captured DOS 3.30 (copywild-*): the destination in
                     * its own source set is neither refused nor recopied.
                     * First, with pre-existing content, it is the retained
                     * base; reached after copies began, DOS reports the
                     * lost destination (twice) and skips it. */
                    int sh=dos_open(source),th=dos_open(target);
                    int self=sh>=0 && th>=0 && int21_same_file((uint16_t)sh,(uint16_t)th);
                    if(sh>=0)dos_close(sh);
                    if(th>=0)dos_close(th);
                    if(self) {
                        for(unsigned i=0;i<13;i++)prev_leaf[i]=base[i];
                        have_prev=1;
                        if(!any_copied && dest_existed) { append=1; continue; }
                        dos_print("Content of destination lost before copy\r\n$");
                        dos_print("Content of destination lost before copy\r\n$");
                        continue;
                    }
                }
                int result=copy_transfer(source,target,ascii,append,(int)plan.verify,!combined);
                /* A later source of a + concatenation answered F ends that
                 * source; DOS 3.30 keeps the joined destination, ends it
                 * with Ctrl-Z and counts it (critical33/concat-fail.txt,
                 * initech-ww602). */
                if(result==-2 && plan.joined && any_copied)break;
                if(result<=0){if(result<0)copy_count(done);return;}
                append=1;any_copied=1;
                if(!per_file && cmd_has_wildcard(spec)) {
                    for(unsigned i=0;i<13;i++)prev_leaf[i]=base[i];
                    have_prev=1;
                }
                if(per_file || !cmd_has_wildcard(spec))break;
            } while(!g_shell_break.interrupted);
        }
        if(!append) {copy_missing(plan.names+plan.offset[0]);return;}
        /* Captured copywild2: only explicit + concatenation appends the
         * final Ctrl-Z; wildcard concatenation does not. */
        int textmode=plan.dest_mode==1 || (!plan.dest_mode && plan.joined);
        if(textmode) {
            uint8_t eof=26;int h=dos_open_mode(target,2);
            if(h<0 || dos_lseek_end(h)<0) {
                if(h>=0)dos_close(h);
                dos_print(MSG_DOS_0009 "\r\n$");return;
            }
            uint32_t put=dos_write_h(h,&eof,1);
            dos_close(h);
            if(put!=1) {
                if(put==DOS_WRITE_ERROR)dos_print(MSG_DOS_0009 "\r\n$");
                else {copy_full(target);copy_count(done);}
                return;
            }
            if(!combined) {
                int s=dos_open(source); h=dos_open_mode(target,2);
                uint16_t time=0,date=0;
                if(s>=0 && h>=0 && !dos_filetime(s,0,&time,&date)) {
                    (void)dos_filetime(h,1,&time,&date);
                }
                if(s>=0)dos_close(s);
                if(h>=0)dos_close(h);
            }
        }
        done++;
    } while(per_file && !g_shell_break.interrupted);
    {
        copy_count(done);
    }
}

/* Preserve the operand's parent (including drive/CWD/dots) when substituting
 * the DTA's matched leaf. DEL accepts a 127-byte operand, and DOS 3.30 deletes
 * through a 127-character wildcard path (dos33/reference/long-del), so the
 * result holds that parent plus a 12-byte 8.3 leaf and its NUL.
 * Ref: MS-DOS 3.3 User's Reference pp. 13, 56; audit K03 / initech-8uad. */
#define DEL_PATH_MAX (CMD_LINE_MAX + 12)

/* A "." directory component names the directory it is in. DOS 3.30 deletes
 * through a 127-character A\.\...\*.TXT (dos33/reference/long-del); drop those
 * components so each substituted path fits the 128-byte INT 21h path. ".."
 * and a final "." are kept. */
static void del_drop_dot_dirs(char *name)
{
    unsigned r = 0, w = 0;
    while (name[r]) {
        int start = w == 0 || name[w - 1] == '\\' || name[w - 1] == ':';
        if (start && name[r] == '.' && name[r + 1] == '\\') { r += 2; continue; }
        name[w++] = name[r++];
    }
    name[w] = '\0';
}

static void del_path(char out[DEL_PATH_MAX], const char *spec, int prefix,
                     const char *leaf)
{
    int i;
    for (i = 0; i < prefix; i++) out[i] = spec[i];
    for (i = 0; i < 12 && leaf[i]; i++) out[prefix + i] = leaf[i];
    out[prefix + i] = '\0';
}

/* Failed/unchanged deletion: enumerate the remaining names WITHOUT mutation.
 * The failure and every remaining target are visible; never retry forever.
 * Ref: the repository contract; MS-DOS 3.3 User's Reference p. 56 (specified files). */
static void del_remaining(const char *spec, int prefix)
{
    char path[DEL_PATH_MAX];
    dos_print(MSG_DOS_0009 "\r\n$");
    if (dos_findfirst(spec, 0u)) {
        do {
            del_path(path, spec, prefix, g_shell_dta.fname);
            dos_puts_raw(path);
            dos_print("\r\n$");
        } while (dos_findnext());
    } else {
        dos_puts_raw(spec);
        dos_print("\r\n$");
    }
}

/* DEL / ERASE: restart FINDFIRST after each successful UNLINK. No roster cap
 * and no surviving-entry index held across mutation (fileio_fat enumerates
 * live entries, so FINDNEXT after unlink could skip the next survivor).
 * Ref: MS-DOS 3.3 User's Reference pp. 13, 56; K03/K04, 8uad/p4h7. */
static void builtin_del(const char *arg)
{
    char name[CMD_LINE_MAX];

    /* OEM DOS 3.30, compat33/expected/SWITCH: DEL file /Z refuses the
     * entire command, preserving the file. Validate before any mutation. */
    for (const char *p = arg; *p; ++p) {
        if (*p == '/') {
            dos_error(MSG_DOS_0064 "\r\n$");
            return;
        }
    }

    if (!single_path_operand(arg, name)) return;
    cmd_upcase_str(name);

    /* Reference DEL, printed p.56 / PDF141: a directory operand means its
     * immediate files. Resolve BEFORE appending the mask, preserving the
     * original drive, CWD and dots. UNLINK must still reject directories. */
    if (!cmd_has_wildcard(name) && int21_directory_exists(name)) {
        unsigned n = str_len(name);
        if (n + 4u >= sizeof(name)) {
            dos_print(MSG_DOS_0009 "\r\n$"); return;
        }
        if (n && name[n-1] != '\\' && name[n-1] != ':') name[n++] = '\\';
        name[n++] = '*'; name[n++] = '.'; name[n++] = '*'; name[n] = 0;
    }
    int prefix = 0;
    for (int i = 0; name[i]; i++)
        if (name[i] == '\\' || name[i] == ':') prefix = i + 1;
    const char *pattern = name + prefix;
    if (pattern[0] == '*' && pattern[1] == '.' &&
        pattern[2] == '*' && pattern[3] == '\0') {
        /* Ref: MS-DOS 3.3 User's Reference pp. 13, 56 (qualified *.* + exact
         * prompt); IBM DOS 3.10 Reference p. 7-78 (y/n then Enter).
         * Audit K15 / initech-jzhh: ask BEFORE enumeration or any mutation.
         * Only a single Y (case-insensitive) grants deletion; everything else
         * returns without touching the disk. MSG-DOS-0012 is already locked. */
        uint8_t answer[CMD_LINE_MAX + 2];
        answer[0] = CMD_LINE_MAX;
        answer[1] = 0u;
        dos_print(MSG_DOS_0012 " $");
        dos_getline(answer);
        int yes = answer[1] == 1u && cmd_upcase_char((char)answer[2]) == 'Y';
        if (!yes) return;
    }


    if (!cmd_has_wildcard(name)) {
        /* Plain name: a single UNLINK. Not-found -> "File not found". */
        uint16_t error = dos_unlink(name);
        if (error != 0u) {
            /* MS-DOS_3.3_Users_Guide_198707.pdf, Reference p. 308. */
            dos_print(error == INT21_ERR_ACCESS_DENIED
                      ? MSG_DOS_0009 "\r\n$" : MSG_DOS_0003 "\r\n$");
        }
        return;
    }

    /* One matched leaf at a time. Repeated first leaf detects a backend that
     * reports success without removing anything, rather than looping forever. */
    del_drop_dot_dirs(name);
    prefix = 0;
    for (int i = 0; name[i]; i++)
        if (name[i] == '\\' || name[i] == ':') prefix = i + 1;
    {
        char previous[13];
        char path[DEL_PATH_MAX];
        int deleted = 0;

        dos_setdta(&g_shell_dta);
        for (;;) {
            uint16_t result = dos_findfirst_result(name, 0u);
            int protected = 0;
            /* The backend's enumeration index counts surviving entries.
             * Skip protected matches without mutation, then RESTART after
             * each successful unlink (otherwise the next entry is skipped).
             * MS-DOS_3.3_Users_Guide_198707.pdf, Reference pp. 33, 56.
             * Once only protected entries remain, report them once. */
            while (result == 0u && (g_shell_dta.attr &
                    (DIR_ATTR_READONLY | DIR_ATTR_HIDDEN | DIR_ATTR_SYSTEM)) != 0u) {
                protected = 1;
                result = dos_findnext() ? 0u : INT21_ERR_NO_MORE_FILES;
            }
            if (result != 0u) {
                if (protected) {
                    del_remaining(name, prefix);
                } else if (result == INT21_ERR_FILE_NOT_FOUND || result == INT21_ERR_NO_MORE_FILES) {
                    if (!deleted) dos_print(MSG_DOS_0003 "\r\n$");
                } else {
                    del_remaining(name, prefix);
                }
                return;
            }
            if (deleted && cmd_same_file(previous, g_shell_dta.fname)) {
                del_remaining(name, prefix);
                return;
            }
            int i;
            for (i = 0; i < 12 && g_shell_dta.fname[i]; i++)
                previous[i] = g_shell_dta.fname[i];
            previous[i] = '\0';
            del_path(path, name, prefix, previous);
            uint16_t error = dos_unlink(path);
            if (error != 0u) {
                del_remaining(name, prefix);
                return;
            }
            deleted++;
        }
    }
}

/* REN / RENAME <old> <new> (beads initech-fyox, Tranche F). AH=56h same-dir
 * dir-entry rename. DOS prints NOTHING on success; a missing operand ->
 * "Required parameter missing" (MSG-DOS-0011); otherwise
 * "Duplicate file name or File not found" for a collision or a missing source
 * (dos33/reference/copy-messages s12-s13). The p.104 wildcard
 * substitution retains matching character positions. REN stays in place. */
static void builtin_ren(const char *arg)
{
    /* OEM DOS 3.30 compat33/SWITCH rejects REN old new /Z without
     * changing either name. Do not discard a trailing switch. */
    for (const char *p = arg; *p; ++p) {
        if (*p == '/') {
            dos_error(MSG_DOS_0064 "\r\n$");
            return;
        }
    }
    cmd_pair_t pair;cmd_pair_parse(arg,&pair);
    if(!pair.ok){dos_print(MSG_DOS_0011 "\r\n$");return;}
    /* p.104: destination has no path; its optional drive is ignored. */
    const char *pattern=pair.second;
    if(pattern[0] && pattern[1]==':')pattern+=2;
    for(const char *p=pattern;*p;p++)if(*p=='\\') {
        dos_print(MSG_DOS_0002 "\r\n$");return;
    }
    /* Rename changes no directory slots. Restart by the enumeration ordinal,
     * accounting for whether the renamed entry still matches; a retained
     * pattern match must never be processed again. */
    unsigned ordinal=0;int found=0;
    char leaf[13],mapped[13],old[CMD_LINE_MAX],newname[CMD_LINE_MAX];
    while(copy_nth(pair.first,ordinal,leaf)) {
        found=1;
        if(!cmd_name_map(leaf,pattern,mapped) || !copy_path(old,pair.first,leaf) ||
           !copy_path(newname,pair.first,mapped))break;
        int from=dos_open(old), to=dos_open(newname);
        int same=from>=0 && to>=0 && int21_same_file((uint16_t)from,(uint16_t)to);
        if(from>=0)dos_close(from);
        if(to>=0)dos_close(to);
        if(same){ordinal++;continue;}
        if(dos_rename(old,newname)) {
            dos_print(MSG_DOS_0062 " or " MSG_DOS_0003 "\r\n$");ordinal++;continue;
        }
        /* Re-enumerate until the current leaf. If the new spelling remains
         * selected, it occupies this ordinal; otherwise the next moves here.
         * The pure DOS matcher is the INT21 service, not a second shell glob. */
        char current[13];
        if(copy_nth(pair.first,ordinal,current) && cmd_same_file(current,mapped))ordinal++;
    }
    if(!found)dos_print(MSG_DOS_0062 " or " MSG_DOS_0003 "\r\n$");
}

#endif /* !COMMAND_BATCH_HOST */
#if !defined(COMMAND_FILE_HOST) && !defined(COMMAND_BATCH_HOST)
static void read_line(char *out);
/* DATE/TIME entry, genuine DOS 3.30 (dos33/reference/datetime-entry and
 * datetime): one flow for startup and the bare commands. A valid argument
 * sets the clock and prints nothing; an invalid one prints the Invalid
 * line and prompts; no argument prints Current and prompts. A blank
 * answer keeps the clock; an invalid answer re-prompts without Current.
 * The whole argument must parse, so an extra operand is invalid. */
static void show_current_date(void)
{
    uint16_t year; uint8_t mon, day, dow; int len;
    dos_getdate(&year, &mon, &day, &dow);
    len = cmd_format_date(dow, year, mon, day, g_out);
    dos_write(g_out, (uint32_t)len);
    dos_print("\r\n$");
}
static void show_current_time(void)
{
    uint8_t hh, mi, ss, cs; int len;
    dos_gettime(&hh, &mi, &ss, &cs);
    len = cmd_format_time(hh, mi, ss, cs, g_out);
    dos_write(g_out, (uint32_t)len);
    dos_print("\r\n$");
}
static void date_entry_loop(void)
{
    char answer[CMD_LINE_MAX];
    uint16_t year; uint8_t mon, day;
    for (;;) {
        dos_print("Enter new date (mm-dd-yy): $");
        read_line(answer);
        if (!answer[0]) return;
        if (cmd_parse_date(answer, &year, &mon, &day) && dos_setdate(year, mon, day)) return;
        dos_print(MSG_DOS_0033 "\r\n$");
    }
}
static void time_entry_loop(void)
{
    char answer[CMD_LINE_MAX];
    uint8_t hh, mi, ss, cs;
    for (;;) {
        dos_print("Enter new time: $");
        read_line(answer);
        if (!answer[0]) return;
        if (cmd_parse_time(answer, &hh, &mi, &ss, &cs) && dos_settime(hh, mi, ss, cs)) return;
        dos_print(MSG_DOS_0034 " \r\n$");
    }
}
static int arg_present(const char *arg)
{
    while (arg && (*arg == ' ' || *arg == '\t')) arg++;
    return arg && *arg != '\0';
}
/* DATE [date]: AH=2Ah/2Bh. Ref: captures above; DOS 3.3 DATE. */
static void builtin_date(const char *arg)
{
    if (arg_present(arg)) {
        uint16_t syear; uint8_t smon, sday;
        if (cmd_parse_date(arg, &syear, &smon, &sday) && dos_setdate(syear, smon, sday)) return;
        dos_print("\r\n" MSG_DOS_0033 "\r\n$");
        date_entry_loop();
        return;
    }
    show_current_date();
    date_entry_loop();
}
/* TIME [time]: AH=2Ch/2Dh. The captured Invalid line ends in a space. */
static void builtin_time(const char *arg)
{
    if (arg_present(arg)) {
        uint8_t shh, smi, sss, scs;
        if (cmd_parse_time(arg, &shh, &smi, &sss, &scs) && dos_settime(shh, smi, sss, scs)) return;
        dos_print("\r\n" MSG_DOS_0034 " \r\n$");
        time_entry_loop();
        return;
    }
    show_current_time();
    time_entry_loop();
}

#endif /* kernel-only DATE/TIME */
#ifndef COMMAND_FILE_HOST
/* Forward declarations for the .BAT interpreter below. */
static void run_batch_invoke(const char *path, const char *tail);
static void run_batch(const char *path, const char *tail, const char *name);
static void run_batch_external(const char *path, const char *tail, const char *name);
static int batch_transfer_pending(void);

/* Return 1 if `name` ends in the upper-cased extension ".BAT", else 0.  The
 * candidate paths cmd_path_candidates emits are upper-cased by run_external
 * before this test (DOS is case-insensitive; the FAT layer stores upper case),
 * so a plain suffix compare suffices.  PURE helper (no I/O). */
static int bat_ends_with_bat(const char *name)
{
    int n = 0;
    while (name[n] != '\0') {
        n++;
    }
    if (n < 4) {
        return 0;
    }
    return (name[n - 4] == '.' && name[n - 3] == 'B' &&
            name[n - 2] == 'A' && name[n - 1] == 'T') ? 1 : 0;
}

/* External command: search PATH directories for `command` (.COM, .EXE, .BAT
 * order), AH=4Bh EXEC the first .COM/.EXE match, or run the first .BAT match
 * through the batch interpreter (beads initech-xw1).  On exhausting all
 * candidates => "Bad command or file name" (MSG-DOS-0002).
 * Ref: ADR-0003 DEC-11 / Appendix D; DOS 3.3 COMMAND.COM PATH search.
 * Ref: cmd_path_candidates (above) for the candidate planning logic. */
static int external_exists(const char *command)
{
    cmd_path_iter_t cands;
    char cwd[3+INT21_CWD_MAX];
    cwd_display(cwd);
    cmd_path_candidates(command,env_get(&g_master_env,"PATH"),cwd,&cands);
    for (int i=0; i<cands.count; ++i) {
        int h=dos_open(cands.entries[i]);
        if (h>=0) { dos_close(h);return 1; }
    }
    return 0;
}

/* The drive a line such as `C:` changes to, 0 for A:, or -1. */
static int drive_change(const char *line)
{
    while (is_space(*line)) line++;
    unsigned drive=(unsigned char)cmd_upcase_char(line[0])-'A';
    if (drive>=26u || line[1]!=':') return -1;
    for (line+=2; is_space(*line); line++) {}
    return *line ? -1 : (int)drive;
}

static void run_external(const char *command, const char *tail)
{
    cmd_path_iter_t cands;
    char cwd[3 + INT21_CWD_MAX]; /* "A:\" + root-relative + NUL */
    const char *path_val;
    int i;

    /* Build the absolute CWD string ("A:\" at root, "A:\SUB" in a subdir)
     * for use by cmd_path_candidates.  cwd_display assembles this from the
     * AH=47h root-relative path -- the same helper the $P$G renderer uses. */
    cwd_display(cwd);

    /* Read PATH from the master environment.  env_get returns NULL when the
     * variable is absent; treat that identically to an empty string (no PATH
     * dirs, CWD-only search -- the fail-safe DOS behaviour). */
    path_val = env_get(&g_master_env, "PATH");

    /* Plan the ordered candidates.  `command` is already upper-cased by
     * cmd_parse, and cmd_path_candidates upcases the word in the candidate
     * strings it builds (they inherit `command`'s case as-is). */
    cmd_path_candidates(command, path_val, cwd, &cands);

    /* Try each candidate in order; stop at the first successful EXEC / .BAT. */
    for (i = 0; i < cands.count; i++) {
        char *prog = cands.entries[i];
        uint16_t err;

        /* Upcase the full candidate path (DOS is case-insensitive; the kernel
         * FAT layer stores names in upper case). */
        cmd_upcase_str(prog);

        if (bat_ends_with_bat(prog)) {
            /* A .BAT candidate (beads initech-xw1): if the file exists, run it
             * through the batch interpreter rather than AH=4Bh EXEC (a .BAT is
             * not a loadable image).  Probe with AH=3Dh OPEN; on a hit, build
             * argv (argv[0] = the batch path, argv[1..9] = the params from the
             * tail) and interpret.  A .BAT never feeds back into ERRORLEVEL of
             * the OUTER context here (DOS sets ERRORLEVEL only on EXIT/child
             * exit); run_batch latches it internally per EXEC'd line. */
            int fh = dos_open(prog);
            if (fh >= 0) {
                dos_close(fh);
                run_batch_external(prog, tail, command);
                return;
            }
            /* .BAT not present at this candidate path -> try the next. */
            continue;
        }

        /* `tail` is the verbatim DOS command tail -> the child's PSP:80h
         * (initech-456). */
        err = dos_exec(prog, tail);
        if (err == 0u) {
            /* Clean run: control is back.  Latch the child's exit code into the
             * batch ERRORLEVEL (AH=4Dh) so a subsequent IF ERRORLEVEL sees it
             * (DOS sets ERRORLEVEL from the child's exit code). */
            uint16_t status = dos_get_child_status();
            g_errorlevel = (uint8_t)status;
            /* Real DOS 3.30 exec-y/exec-n mint: the child dies first, then
             * COMMAND.COM asks. EXEC marks g_shell_break after its loader
             * cleanup when the child ended on Ctrl-C; type 1 alone is not a
             * break, since a divide overflow reports it too and asks nothing
             * (divide33/exec.txt, batch.txt; initech-gct80). run_batch
             * decides at its next boundary after redirection too.
             * Interactive EXEC shares cleanup but only run_batch asks. */
            return;
        }
        /* h4bk: a found image whose required address is occupied must fail
         * loud with its name. DEC-13 controls message bytes: reuse the exact
         * MSG-DOS-0035 instead of inventing a resident/format diagnostic. */
        if (err == 8u) {
            dos_puts_raw(prog);
            dos_print(": " MSG_DOS_0035 "\r\n$");
            return;
        }
        /* Non-zero: file not found / bad format / load error -> try next. */
    }

    /* All candidates exhausted (or list empty) -> the canonical diagnostic. */
    dos_error(MSG_DOS_0002 "\r\n$");
}

#endif /* !COMMAND_FILE_HOST */
#if !defined(COMMAND_FILE_HOST) && !defined(COMMAND_BATCH_HOST)
/* Read one line from the keyboard via AH=0Ah into `out` (ASCIIZ, CR stripped).
 * The AH=0Ah block: byte0 = max incl CR (we preset it), byte1 = count written,
 * bytes2.. = chars + CR. We copy the `count` chars out and NUL-terminate. */
static void read_line(char *out)
{
    /* +2 for the AH=0Ah header (max + count) byte slots. */
    static uint8_t blk[CMD_LINE_MAX + 2];
    uint8_t count;
    uint8_t i;

    blk[0] = (uint8_t)CMD_LINE_MAX;   /* max length including the CR */
    /* Ref: MS-DOS 3.3 User's Guide pp.154-155: retain count AND text for
     * AH=0Ah's F3 template; Return replaces them with the submitted line. */
    dos_getline(blk);

    count = blk[1];
    for (i = 0; i < count && i < (uint8_t)(CMD_LINE_MAX - 1); i++) {
        out[i] = (char)blk[2 + i];
    }
    out[i] = '\0';
}

/* qskz: the primary processor without AUTOEXEC asks for DATE, then TIME.
 * Empty answers accept the clock; invalid answers reprompt, successful ones
 * use AH=2Bh/2Dh. Ref: MS-DOS 3.3 Guide pp.19-20 / PDF32-33;
 * Reference pp.54-55,120-121,135 / PDF139-140,205-206,220;
 * ADR-0003 Appendix A (0Ah,2Ah-2Dh). Secondary processors do not boot DOS. */
static void startup_datetime(void)
{
    show_current_date();
    date_entry_loop();
    show_current_time();
    time_entry_loop();
}

/* Parse one command `line` and dispatch it to the matching built-in or to
 * run_external.  This is the SHARED dispatch the interactive REPL AND the .BAT
 * interpreter (run_batch's BL_COMMAND path) both call, so internal built-ins
 * and external programs behave identically whether typed or scripted (beads
 * initech-xw1; the refactor split out of command_repl's old inline switch).
 *
 * Returns 1 when a nonpermanent processor accepts EXIT, else 0. The REPL
 * returns on 1; run_batch unwinds the secondary's batches. A permanent
 * processor returns 0 for EXIT and continues without a diagnostic. */
static int dispatch_control(const char *line);
static void builtin_command(const char *arg);

static int dispatch_line(const char *line)
{
    cmd_line_t parsed;

    if (dispatch_control(line)) return g_shell_exit;

    cmd_parse(line, &parsed);
    /* The DOS 3.30 switch sweep refuses these options before the command
     * can change a directory, clear the screen, or terminate a secondary. */
    switch (parsed.kind) {
        case CMD_VOL:
        case CMD_TYPE:
        case CMD_MD:
        case CMD_RD:
        case CMD_CLS:
        case CMD_VER:
        case CMD_BREAK:
        case CMD_VERIFY:
        case CMD_EXIT:
            for (const char *arg = parsed.arg; *arg; ++arg) {
                if (*arg == '/') {
                    dos_error(MSG_DOS_0064 "\r\n$");
                    return 0;
                }
            }
            break;
        default:
            break;
    }
    int drive=drive_change(line);
    if (drive>=0) {
        /* Real SELDISK/GETDISK, IBM DOS 3.30 TR AH=0Eh/19h. */
        uint32_t ax=0x0e00u, dx=(unsigned)drive;
        __asm__ __volatile__("int $0x21" : "+a"(ax) : "d"(dx) : "cc","memory");
        ax=0x1900u;
        __asm__ __volatile__("int $0x21" : "+a"(ax) : : "cc","memory");
        if ((ax&255u)!=(unsigned)drive) {
            dos_error(MSG_DOS_0004 "\r\n$");
        }
        return 0;
    }

    switch (parsed.kind) {
        case CMD_EMPTY:
            break;                       /* blank line -> nothing to do */
        case CMD_DIR:
            builtin_dir(parsed.arg);
            break;
        case CMD_PATH:
            builtin_path(parsed.arg);
            break;
        case CMD_VOL:
            builtin_vol(parsed.arg);
            break;
        case CMD_TYPE:
            builtin_type(parsed.arg);
            break;
        case CMD_CTTY:
            builtin_ctty(parsed.arg);
            break;
        case CMD_CD:
            builtin_cd(parsed.arg);
            break;
        case CMD_MD:
            builtin_md(parsed.arg);
            break;
        case CMD_RD:
            builtin_rd(parsed.arg);
            break;
        case CMD_CLS:
            builtin_cls();
            break;
        case CMD_FLAIR:
            kernel_graphical_environment();
            break;
        case CMD_VER:
            builtin_ver();
            break;
        case CMD_ECHO:
            /* Only the blank after ECHO goes (reference/dot-redirect). */
            builtin_echo(parsed.tail + (parsed.tail[0] != '\0'));
            break;
        case CMD_BREAK:
            builtin_break(parsed.arg);
            break;
        case CMD_VERIFY:
            builtin_verify(parsed.arg);
            break;
        case CMD_SET:
            builtin_set(parsed.arg);
            break;
        case CMD_PROMPT:
            builtin_prompt(parsed.arg);
            break;
        case CMD_COPY:
            builtin_copy(parsed.arg);
            break;
        case CMD_COMMAND:
            builtin_command(parsed.arg);
            break;
        case CMD_DEL:
            builtin_del(parsed.arg);
            break;
        case CMD_REN:
            builtin_ren(parsed.arg);
            break;
        case CMD_DATE:
            builtin_date(parsed.arg);
            break;
        case CMD_TIME:
            builtin_time(parsed.arg);
            break;
        case CMD_EXIT:
            /* MS-DOS_3.3_Users_Guide_198707.pdf, Reference pp. 46, 66;
             * IBM 6138519_DOS_3.10_Reference_Feb85.pdf pp. 7-53/7-54.
             * No previous processor exists for the permanent primary.
             * The shared dispatcher also covers AUTOEXEC, IF, FOR and pipes.
             * L035 / initech-pbru. Ignoring EXIT emits no diagnostic. */
            if (g_shell_permanent) break;
            /* Grep-able clean-exit marker. Plain '\n' (no CR) so the serial
             * line is exactly "SHELL-EXIT" -- the oracle's ^SHELL-EXIT$
             * anchored match would miss a trailing CR (the same serial-clean
             * discipline kmain uses for its markers). */
            dos_print("SHELL-EXIT\n$");
            g_shell_exit = 1;            /* tear-down flag (batch + REPL check it) */
            return 1;                    /* signal: the shell should exit */
        case CMD_EXTERNAL:
        default:
            run_external(parsed.command, parsed.tail);
            break;
    }
    return 0;
}

#endif /* kernel-only command dispatch */
#if !defined(COMMAND_FILE_HOST) && (!defined(COMMAND_BATCH_HOST) || defined(COMMAND_BATCH_FAT_HOST))
/* ---- OUTPUT redirect + dispatch (beads initech-hsct) ---------------------
 * run_output_and_dispatch owns the `>`/`>>` half: it opens the OUTPUT target,
 * DUP2's it onto stdout (handle 1), dispatches the CLEAN line, then RESTORES
 * handle 1 to CON on EVERY path.  When out_has==0 (an INPUT-only line, e.g.
 * `SORT < IN`) it just dispatches `clean` with stdout untouched.  Factored out of
 * run_with_redirect so the INPUT (`<`) wrapper can bracket it without disturbing
 * this proven OUTPUT logic (the test-hsct-redir + test-bsy9-redir gates).
 *
 * `raw_line` is the ORIGINAL command line, dispatched verbatim ONLY under the
 * CMD_MUTATE_REDIR_BYPASS mutant (which runs the command unredirected).  `clean`
 * is the fully-stripped command dispatched in a real build.
 *
 * BUILTINS emit via AH=09h/02h/06h -> stdout_emit -> the redirectable handle 1
 * (k36g); an EXTERNAL .COM EXEC child inherits the parent JFT (beads bsy.9) so
 * ITS handle 1 also lands in the file -- proven by test-bsy9-redir.
 *
 * Ref: PRD Sec 6.1; MS-DOS 3.3 Tech Ref Ch.6 (the shell DUP2's stdout around the
 *   command); kernel/tests/data/int21h_calling_convention.json (AH=3Ch/3Dh/3Eh/42h/45h/46h).
 *
 * MUTATION hooks (the repository contract):
 *   CMD_MUTATE_REDIR_NO_RESTORE -- skip the restore, leaving handle 1 on the file.
 *   CMD_MUTATE_REDIR_BYPASS     -- restore CON *before* dispatching + dispatch the
 *     RAW line, so `ECHO X > FILE` runs UNREDIRECTED (test-hsct-redir goes RED).
 * Both NEVER in a real build. */
/* 1 iff a write through the redirect/pipe file handle `h` (shared with the
 * command's handle 1, builtin or EXEC child) came up short or failed.
 * MUTATION hook (the repository contract): CMD_MUTATE_REDIR_IGNORE_FULL never sees a fault, so a
 * full-disk redirect or pipe is silent again (test-redir-full-emu RED). */
static int redir_write_failed(int h)
{
    return int21_write_fault((uint16_t)h);
}

static int run_output_and_dispatch(const char *raw_line, const char *clean,
                                   const char *target, int append, int out_has)
{
    (void)raw_line;   /* only the BYPASS mutant dispatches the RAW line */
    if (!out_has) {
        /* INPUT-only line: stdout stays on CON; just run the clean command. */
        return dispatch_line(clean);
    }

    /* A redirect with no target (e.g. "echo hi >") is a syntax error in DOS.
     * Fail loud: print the diagnostic and abort the line (do not dispatch). */
    if (target[0] == '\0') {
        dos_print(MSG_DOS_0011 "\r\n$");   /* "Required parameter missing" */
        return 0;
    }

    /* Open the target.  `>` create/truncate via AH=3Ch; `>>` open-existing-RDWR
     * + LSEEK-to-end, else create if absent (DOS `>>` semantics). */
    int file_h;
    if (append) {
        file_h = dos_open_mode(target, 0x02u);   /* AL=02 RDWR */
        if (file_h < 0) {
            /* Not found (or unopenable) -> create it fresh (append-to-empty). */
            file_h = dos_creat(target);
        } else {
            if (dos_lseek_end(file_h) < 0) {
                dos_close(file_h);
                dos_print(MSG_DOS_0002 "\r\n$");   /* "Bad command or file name" */
                return 0;
            }
        }
    } else {
        file_h = dos_creat(target);              /* create / truncate */
    }

    if (file_h < 0) {
        /* Could not open/create the redirection target.  Authentic DOS prints an
         * error and does NOT run the command.  The [MS-DOS] message for this is
         * "File creation error": the name is a read-only file, a directory, or
         * there is no room for it (MS-DOS 3.3 User's Guide App. F, printed
         * p.330; initech-66oc, audit L027). */
        dos_print(MSG_DOS_0046 "\r\n$");           /* "File creation error" */
        return 0;
    }

    /* Save the current stdout (handle 1) so we can restore CON afterward, then
     * force handle 1 onto the file.  If either step fails, fail loud and do NOT
     * run the command unredirected (the repository contract). */
    int saved = dos_dup(1);
    if (saved < 0) {
        dos_close(file_h);
        dos_print(MSG_DOS_0002 "\r\n$");
        return 0;
    }
    if (dos_dup2(file_h, 1) < 0) {
        dos_close(saved);
        dos_close(file_h);
        dos_print(MSG_DOS_0002 "\r\n$");
        return 0;
    }

    /* Dispatch the cleaned command.  Builtins emit via stdout_emit -> handle 1
     * -> the file (k36g).  An external EXEC child inherits the parent JFT (bsy.9)
     * so its handle 1 also lands in the file.  rc==1 means EXIT was issued (we
     * still restore). */
    int echo_stdout = g_batch_echo_stdout;
    if (echo_stdout == 1) g_batch_echo_stdout = saved;
    g_for_reopen_line = append ? 0 : clean;
    int rc = dispatch_line(clean);
    g_for_reopen_line = 0;
    g_batch_echo_stdout = echo_stdout;

    /* Restore handle 1 to CON on EVERY path (including EXIT / child EXEC return).
     * The EXEC child cannot clobber the parent's `saved` slot: `saved` lives in
     * the PARENT's JFT (a free slot DUP'd from handle 1), the child gets a fresh
     * per-process JFT framed by the loader, and on the child's return g_cur_psp
     * is restored to the parent whose JFT is intact -- so dos_dup2(saved,1)
     * repoints handle 1 back at CON's SFT entry. */
    dos_dup2(saved, 1);
    dos_close(saved);
    /* A redirected write that the full disk refused (AH=40h short count, IBM
     * DOS 3.30 TR pp.6-139/6-140) must not pass as an empty success: report
     * it on CON, now that handle 1 is CON again.  "Insufficient disk space"
     * is the [MS-DOS] full-disk message (User's Guide App. F, printed p.337;
     * initech-66oc, audit L002). */
    if (redir_write_failed(file_h)) {
        dos_print(MSG_DOS_0005 "\r\n$");           /* "Insufficient disk space" */
    }
    dos_close(file_h);

    return rc;
}

/* ---- I/O redirection driver (beads initech-hsct `>`/`>>` + initech-bsy.7 `<`)
 * run_with_redirect wraps dispatch_line with BOTH stdin and stdout redirection:
 * it parses `>`/`>>`/`<` off the line, sets up the INPUT redirect (open the
 * source READ-only via AH=3Dh, save handle 0 via AH=45h DUP, force handle 0 onto
 * the file via AH=46h DUP2), runs the OUTPUT+dispatch layer on the CLEAN line,
 * then RESTORES handle 0 to CON on EVERY path (and closes the source).
 *
 * The nesting is symmetric: handle 0 is set up FIRST (outer) and torn down LAST;
 * handle 1 is set up + torn down INSIDE run_output_and_dispatch (inner).  So on
 * every exit -- syntax error, open failure, dispatch, EXIT, EXEC-child return --
 * both handles return to CON and both file handles are closed (no JFT/SFT leak).
 *
 * WHO READS handle 0:  an EXTERNAL .COM EXEC child inherits the parent JFT (beads
 * bsy.9), so a child that reads stdin via AH=3Fh handle 0 (e.g. GOBBLE.COM, the
 * SORT/MORE/FIND filters once initech-m0dc lands) reads the FILE -- proven by the
 * test-bsy7-redir emu gate.  The REPL's own line reader uses AH=0Ah, which in
 * this kernel reads the keyboard device directly (NOT via the JFT handle 0), so a
 * transient `<` redirect never disturbs the interactive prompt; the handle-0
 * restore is nonetheless done for correctness (no leaked file/SFT handle).
 *
 * Ref: PRD Sec 6.1; MS-DOS 3.3 Tech Ref Ch.6 (the shell opens the `<` file and
 *   DUP2's it onto handle 0; a failed open -> "File not found", command NOT run);
 *   kernel/tests/data/int21h_calling_convention.json (AH=3Dh/3Eh/45h/46h).  Prereq: bsy.9
 *   (child inherits parent JFT) makes the EXEC-child `<` redirect actually flow.
 *
 * Returns run_output_and_dispatch's return code (1 = EXIT).  On an input-open
 * failure: prints the DOS "File not found" diagnostic and does NOT run the
 * command (the repository contract fail-loud -- never silently run with the wrong stdin).
 *
 * MUTATION hook (the repository contract): CMD_MUTATE_REDIR_NO_LT (in cmd_redir_parse) drops the
 * `<` parse so the child reads the keyboard, not the file -- the test-bsy7-redir
 * emu gate + the host `<` parse oracle both go RED.  NEVER in a real build. */
static int run_with_redirect(const char *line)
{
    char clean[CMD_LINE_MAX];
    char target[CMD_LINE_MAX];
    char in_target[CMD_LINE_MAX];
    int  append = 0;

    int has = cmd_redir_parse(line, clean, (uint32_t)sizeof(clean),
                              target, (uint32_t)sizeof(target), &append,
                              in_target, (uint32_t)sizeof(in_target));
    /* DOS 3.30 COMMAND audit X1: refuse multiple outputs before opening
     * either one, even if the final target already exists. */
    if (has == CMD_REDIR_INVALID_OUT) {
        dos_error(MSG_DOS_0046 "\r\n$");
        return 0;
    }
    if (!has) {
        return dispatch_line(line);     /* no redirect -> unchanged behaviour */
    }

    int out_has = (has & CMD_REDIR_OUT) != 0;
    int in_has  = (has & CMD_REDIR_IN) != 0;

    /* `C: > F` changes the drive and makes no F (reference/dot-redirect). */
    if (target[0] && drive_change(clean)>=0) out_has=0;

    /* OEM DOS 3.30 compat33/REDIR: BADNAME>BAD.OUT reports on CON and
     * never creates BAD.OUT. Resolve an external command before opening its
     * output; built-ins and existing executables keep their redirect scopes. */
    if (out_has && target[0]) {
        cmd_line_t parsed;
        cmd_parse(clean,&parsed);
        /* Batch control lines (CALL, IF, FOR, ...) parse as CMD_EXTERNAL
         * here but dispatch_control owns them; genuine DOS 3.30 opens the
         * redirect target before resolving a CALL (reference/callredir),
         * so only a plain external command gets the pre-resolve refusal. */
        batch_parsed_t bparsed;
        const char *cline = clean;
        while (*cline==' ' || *cline=='\t' || *cline=='@') cline++;
        if (parsed.kind==CMD_EXTERNAL && batch_classify(cline,&bparsed)==BL_COMMAND && !external_exists(parsed.command)) {
            dos_error(MSG_DOS_0002 "\r\n$");
            return 0;
        }
    }

    /* ---- INPUT (`<`) setup: open READ, save handle 0, DUP2 the file onto 0 ---- */
    int in_fh = -1;
    int in_saved = -1;
    if (in_has) {
        /* `cmd <` with no source is a DOS syntax error (Required parameter). */
        if (in_target[0] == '\0') {
            dos_print(MSG_DOS_0011 "\r\n$");        /* "Required parameter missing" */
            return 0;
        }
        /* AH=3Dh AL=00 OPEN-for-READ.  A nonexistent source is the DOS 3.3
         * behaviour: print "File not found" and do NOT run the command. */
        in_fh = dos_open(in_target);
        if (in_fh < 0) {
            dos_print(MSG_DOS_0003 "\r\n$");        /* "File not found" */
            return 0;
        }
        /* Save the current stdin (handle 0) so we can restore CON afterward. */
        in_saved = dos_dup(0);
        if (in_saved < 0) {
            dos_close(in_fh);
            dos_print(MSG_DOS_0002 "\r\n$");        /* "Bad command or file name" */
            return 0;
        }
        /* Force handle 0 onto the source file.  On failure, tear down cleanly and
         * do NOT run the command with the wrong stdin (the repository contract). */
        if (dos_dup2(in_fh, 0) < 0) {
            dos_close(in_saved);
            dos_close(in_fh);
            dos_print(MSG_DOS_0002 "\r\n$");        /* "Bad command or file name" */
            return 0;
        }
    }

    /* ---- OUTPUT (`>`/`>>`) + dispatch of the CLEAN line (inner layer) ---- */
    int rc = run_output_and_dispatch(line, clean, target, append, out_has);

    /* ---- INPUT restore on EVERY path (including EXIT / EXEC-child return) ---- */
    if (in_has) {
        /* The EXEC child cannot clobber the parent's `in_saved`: it lives in the
         * PARENT's JFT and the child runs under its own per-process JFT (bsy.9),
         * restored to the parent on return -- dos_dup2(in_saved,0) repoints
         * handle 0 back at CON's SFT entry. */
        dos_dup2(in_saved, 0);
        dos_close(in_saved);
        dos_close(in_fh);
    }

    return rc;
}

/* ---- TEMP-FILE pipes --------------------------------------------------
 * OEM DOS 3.30 reference/pipe captures two extensionless 8-hex-digit names,
 * derived from hours/minutes/seconds/hundredths. Two buffers are allocated
 * before execution and rotate across producers, including successive pipes.
 * Redirection scopes remain nested around each stage. Only CREATE NEW grants
 * ownership; only owned names are truncated and removed during cleanup.
 * Failed writes stop the consumer after restoring handles (reference/FULL).
 */
static int pipe_temp_create(int idx, char *buf)
{
    uint8_t hour=0,minute=0,second=0,hundredth=0;
    (void)idx;
    dos_gettime(&hour,&minute,&second,&hundredth);
    uint32_t stamp=((uint32_t)hour<<24)|((uint32_t)minute<<16)|
                   ((uint32_t)second<<8)|hundredth;
    /* CREATE NEW grants ownership in this directory. Keep its absolute
     * identity when a stage changes either drive or working directory.
     * Genuine DOS 3.30 reference/pipe-cwd retains/cleans the original files. */
    cwd_display(buf);
    unsigned prefix=str_len(buf);
    if(prefix && buf[prefix-1]!='\\')buf[prefix++]='\\';
    const char hex[]="0123456789ABCDEF";
    for (unsigned k=0; k<=999; ++k) {
        uint32_t value=stamp+k;
        for (int p=7; p>=0; --p) { buf[prefix+(unsigned)p]=hex[value&15u];value>>=4; }
        buf[prefix+8]=0;
        int h=dos_creatnew(buf);
        if (h!=-(int)INT21_ERR_FILE_EXISTS) return h;
    }
    return -(int)INT21_ERR_FILE_EXISTS;
}

/* Execute a multi-stage pipeline.  Returns 1 iff a stage issued EXIT (tear the
 * REPL down), else 0.  Deletes every temp on EVERY path (the repository contract). */
static int run_pipeline(cmd_pipeline_t *pl)
{
    static unsigned write_next=1u;
    char tname[2][CMD_LINE_MAX];
    int created[2]={0,0};
    int previous=-1;
    int  rc = 0;
    int  i;

    for (i=0; i<2; ++i) {
        int h=pipe_temp_create(i,tname[i]);
        if (h<0) { dos_error(MSG_DOS_0066 "\r\n$");goto cleanup; }
        created[i]=1;
        dos_close(h);
    }

    for (i = 0; i < pl->nstages; i++) {
        int is_first = (i == 0);
        int is_last  = (i == pl->nstages - 1);

        int out_h = -1, out_saved = -1;   /* OUTER stdout -> temp[i]            */
        int in_h  = -1, in_saved  = -1;   /* OUTER stdin  <- temp[i-1]          */
        int current=-1, input_failed=0;

        /* ---- OUTER stdout: an interior/producer stage writes to temp[i] ---- */
        if (!is_last) {
            current=previous<0 ? (int)write_next : previous^1;
            write_next=(unsigned)current^1u;
            /* Both names are already ours. Reuse truncates the next buffer
             * so a shorter producer never exposes an earlier stage's tail. */
            out_h = dos_creat(tname[current]);
            if (out_h < 0) {
                /* Disk full / cannot create the intermediate -> fail loud. */
                dos_error(MSG_DOS_0066 "\r\n$");
                goto cleanup;
            }
            out_saved = dos_dup(1);
            if (out_saved < 0) {
                dos_close(out_h);
                dos_print(MSG_DOS_0002 "\r\n$");    /* "Bad command or file name" */
                goto cleanup;
            }
            if (dos_dup2(out_h, 1) < 0) {
                dos_close(out_saved);
                dos_close(out_h);
                dos_print(MSG_DOS_0002 "\r\n$");
                goto cleanup;
            }
        }

        /* ---- OUTER stdin: a consumer stage reads from temp[i-1] ---- */
        if (!is_first) {
            in_h = dos_open(tname[previous]);
            if (in_h >= 0) {
                in_saved = dos_dup(0);
                if (in_saved >= 0) {
                    if (dos_dup2(in_h, 0) < 0) {
                        dos_close(in_saved);
                        in_saved = -1;
                        dos_close(in_h);
                        in_h = -1;
                    }
                } else {
                    dos_close(in_h);
                    in_h = -1;
                }
            }
        }

        if (!is_first && in_saved<0) {
            /* Never run a consumer on inherited CON after a failed OPEN/DUP. */
            dos_error(MSG_DOS_0066 "\r\n$");
            input_failed=1;
            goto stage_cleanup;
        }

        /* ---- run the stage; its OWN `<`/`>`/`>>` are peeled INSIDE (nested) ---- */
        int echo_stdout = g_batch_echo_stdout;
        if (out_saved >= 0 && echo_stdout == 1) g_batch_echo_stdout = out_saved;
        rc = run_with_redirect(pl->stage[i]);
        g_batch_echo_stdout = echo_stdout;
        previous=current;

stage_cleanup:
        /* ---- tear down the OUTER handles (stdin first, then stdout) ---- */
        if (in_saved >= 0) {
            dos_dup2(in_saved, 0);
            dos_close(in_saved);
        }
        if (in_h >= 0) {
            dos_close(in_h);
        }
        if (out_saved >= 0) {
            dos_dup2(out_saved, 1);
            dos_close(out_saved);
        }
        int lost = out_h >= 0 && redir_write_failed(out_h);
        if (out_h >= 0) {
            dos_close(out_h);
        }

        if (input_failed || rc == 1 || g_shell_break.interrupted ||
            batch_transfer_pending()) {
            /* EXIT, ^C or a batch transfer ends the line after handle restoration. */
            break;
        }
        if (lost) {
            /* The intermediate is short: report it on CON and stop, never
             * feed the consumer a truncated pipe (audit L003). */
            dos_error(MSG_DOS_0066 "\r\n$");
            break;
        }
    }

cleanup:
    /* Delete every intermediate on EVERY path (incl. disk-full abort + EXIT).
     * Authentic DOS removes the pipe temp(s) when the pipeline finishes. */
    for (i = 0; i < 2; i++) {
        if (created[i]) {
            (void)dos_unlink(tname[i]);
        }
    }
    return rc;
}

/* Top-level command-line entry: split on `|`, run the pipeline if there is one,
 * else fall through to the proven single-command redirect driver UNCHANGED (the
 * no-pipe path is byte-identical to before -- run_with_redirect on the RAW line).
 * All the shell's user-command call sites (the REPL + every .BAT dispatch leg)
 * route through here so pipes work everywhere redirects do. */
static int run_pipeline_or_redirect(const char *line)
{
    cmd_pipeline_t pl;

    int n = cmd_pipe_split(line, &pl);
    if (n <= 1) {
        return run_with_redirect(line);   /* no `|` -> unchanged behaviour */
    }
    /* DOS 3.30 command review S3: refuse a producer's output redirect
     * before either stage runs or allocates a file. */
    for (int i = 0; i < n; ++i) {
        int redirects = cmd_redir_parse(pl.stage[i], 0, 0, 0, 0, 0, 0, 0);
        if (redirects == CMD_REDIR_INVALID_OUT ||
            (i < n - 1 && (redirects & CMD_REDIR_OUT))) {
            dos_error(MSG_DOS_0046 "\r\n$");
            return 0;
        }
    }
    return run_pipeline(&pl);
}

#endif /* command I/O */
#ifndef COMMAND_FILE_HOST
/* ---- the .BAT interpreter (beads initech-xw1) ----------------------------
 * run_batch reads a whole .BAT file into a buffer, splits it on CR/LF, and
 * interprets each line per DOS 3.3 batch semantics (MS-DOS 3.3 Tech Ref Ch.3):
 * ECHO state, @-suppression, parameter/%VAR% expansion, GOTO/:label, IF, FOR,
 * SHIFT, CALL, PAUSE, and plain commands (fed back through dispatch_line).
 * I/O lives HERE (the file read, the CON writes); the pure decision helpers
 * (batch_classify / batch_expand / batch_eval_if / batch_for_*) live in batch.c
 * and are host-tested by test_batch_exec.c (the repository contract/the repository contract seam). */

/* The maximum bytes of a .BAT file we read into memory at once.  4 KiB covers
 * AUTOEXEC.BAT and ordinary scripts; a larger file is truncated at this bound
 * (fail-safe: we interpret what we read, never overrun).  Was cut to 2 KiB
 * during the kernel-window crunch (env+mz+batch+mvg+device-chain); restored
 * to 4 KiB by bead initech-o0td (whole-map +0x8000 shift gives 32 KiB of
 * kernel headroom -- the extra 2 KiB .bss here is well within that budget). */
/* The DOS 3.30 COMMAND audit runs the complete 4,816-byte child batch. */
#define BATCH_FILE_MAX  8192

/* The CALL nesting cap (the repository contract: bound recursion so a self-CALL'ing .BAT cannot
 * blow the stack).  8 levels is far beyond any real DOS batch nest. */
#define BATCH_NEST_MAX  8

/* Per-shell batch nesting depth (incremented on entry to run_batch, decremented
 * on exit).  A CALL past BATCH_NEST_MAX is refused fail-loud. */
static int g_batch_depth = 0;

/* ONE shared file buffer (BSS, not the stack -- a 4 KiB buffer is far too large
 * to live on the kernel stack, the repository contract).  A CALL'd .BAT shares this single buffer
 * with its caller: the child overwrites it while it runs, and on return the
 * parent RE-READS its own file (run_batch reloads after each CALL).  This is how
 * real COMMAND.COM behaves -- it re-reads batch files from disk rather than
 * holding every nesting level resident -- and it keeps the batch footprint to a
 * single BATCH_FILE_MAX buffer instead of BATCH_NEST_MAX copies, which would
 * otherwise overrun the kernel window into PROGRAM_BASE (the kernel-end guard).
 * The per-level resume state (pos/len/argv view) lives on each run_batch frame's
 * C stack, so it survives the nested CALL untouched. */
static char g_batch_buf[BATCH_FILE_MAX];

/* OEM DOS 3.30 compat33/BATCH: IF EXIST *.TXT finds files; bare SUB does
 * not count as a file. OPEN handles plain names/devices; FINDFIRST expands
 * wildcard file masks. `ctx` is unused (the file system is global). */
static int batch_exist_probe(const char *spec, void *ctx)
{
    int fh;
    (void)ctx;
    if (spec == 0 || spec[0] == '\0') {
        return 0;
    }
    if (cmd_has_wildcard(spec)) {
        dos_setdta(&g_shell_dta);
        return dos_findfirst(spec, 0u);
    }
    fh = dos_open(spec);
    if (fh >= 0) {
        dos_close(fh);
        return 1;
    }
    return 0;
}

/* env_get adapter matching batch_env_lookup_fn: forward %VAR% lookups to the
 * shell's master environment.  `ctx` is the env_store_t*. */
static const char *batch_env_cb(const char *name, void *ctx)
{
    return env_get((const env_store_t *)ctx, name);
}

/* PROMPT $D uses the same AH=2Ah clock seam as DATE, for both echoed
 * batch lines and interactive prompts. MS-DOS 3.3 Reference p.101;
 * ADR-0003 Appendix A (2Ah-2Dh). */
static void prompt_date(prompt_ctx_t *ctx)
{
    uint16_t year=0;
    uint8_t mon=0, day=0, dow=0;
    dos_getdate(&year,&mon,&day,&dow);
    ctx->year=year; ctx->month=mon; ctx->day=day; ctx->dow=dow;
    { uint8_t major=0, minor=0; dos_getver(&major,&minor);
      ctx->ver_major=major; ctx->ver_minor=minor; }
}

/* DOS 3.30 reference/batch-echo: the command echo goes to the batch's
 * inherited stdout, including FOR body echoes on a redirected line. */
static void batch_echo_line(const char *text)
{
    const char *templ = env_get(&g_master_env, "PROMPT");
    char cwd_rel[INT21_CWD_MAX];
    prompt_ctx_t pctx;
    char rendered[INT21_CWD_MAX + 32];
    int rlen;

    if (templ == 0 || templ[0] == '\0') {
        templ = "$P$G";
    }
    dos_getcwd(0u, cwd_rel);
    pctx.drive = prompt_drive();
    pctx.cwd   = cwd_rel;
    {
        uint8_t hh = 0, mi = 0, ss = 0, cs = 0;
        dos_gettime(&hh, &mi, &ss, &cs);
        pctx.hour = (int)hh; pctx.minute = (int)mi;
        pctx.second = (int)ss; pctx.centisec = (int)cs;
    }
    prompt_date(&pctx);

    rlen = cmd_render_prompt(templ, &pctx, rendered, (int)(sizeof(rendered) - 1));
    /* DOS 3.30 writes a blank line before every prompt it displays
     * (reference/batch-echo ECHO.OUT, shell-framing). */
    dos_write_h(g_batch_echo_stdout, (const uint8_t *)"\r\n", 2u);
    dos_write_h(g_batch_echo_stdout, (const uint8_t *)rendered, (uint32_t)rlen);
    dos_write_h(g_batch_echo_stdout, (const uint8_t *)text, str_len(text));
    dos_write_h(g_batch_echo_stdout, (const uint8_t *)"\r\n", 2u);
}


/* Find the start offset of the first line whose label matches `target`,
 * scanning `buf` (length `len`) from the top.  Returns that line's byte offset
 * (the position to resume interpretation from), or -1 if no matching :label is
 * found.  Used for GOTO (DOS rescans the whole file from the top). */
static int batch_find_label(const char *buf, int len, const char *target)
{
    int pos = 0;
    char line[BATCH_LINE_MAX];
    while (pos < len) {
        int line_start = pos;
        if (!batch_next_line(buf, len, &pos, line)) {
            break;
        }
        if (batch_label_matches(line, target)) {
            return line_start;
        }
    }
    return -1;
}

/* Read the whole .BAT at `path` into `buf` (capacity BATCH_FILE_MAX), returning
 * the byte count, or -1 on failure. GOLDEN-MASTER item 2 / initech-r7gf:
 * refuse an oversized script visibly before interpreting any of its prefix.
 * run_batch calls this once on entry AND again after every CALL -- the nested
 * CALL shares g_batch_buf, so the parent must reload its own contents before
 * resuming (its pos/len survive on the stack; only the shared bytes were lost). */
static int batch_load_file(const char *path, char *buf)
{
    int fh = dos_open(path);
    uint32_t total = 0;
    if (fh < 0) {
        return -1;
    }
    for (;;) {
        uint32_t got;
        if (total >= (uint32_t)BATCH_FILE_MAX) {
            uint8_t extra;
            got = dos_read(fh, &extra, 1u);
            dos_close(fh);
            if (got == 0u) return (int)total; /* exact capacity, proved EOF */
            if (got != DOS_READ_ERROR) dos_print(MSG_DOS_0037 "\r\n$");
            return -1;
        }
        got = dos_read(fh, (uint8_t *)(buf + total),
                       (uint32_t)BATCH_FILE_MAX - total);
        if (got == DOS_READ_ERROR) {
            /* initech-winh: a read failure is NOT a byte count -- abort the
             * WHOLE load (like the can't-open case above) rather than advance
             * `total` by the error code and hand run_batch a truncated buffer
             * with a corrupt tail to interpret as script text. The `len < 0`
             * fail-safe at both call sites (run_batch / the CALL reload) then
             * takes the SAME path as "could not open". */
            dos_close(fh);
            return -1;
        }
        if (got == 0u) {
            break;   /* EOF */
        }
        total += got;
    }
    dos_close(fh);
    return (int)total;
}

/* Resolve a CALL'd batch name (`word`, e.g. "SETUP" or "SETUP.BAT") to a
 * concrete EXISTING .BAT file path, written into `out` (capacity
 * CMD_PATH_MAX_LEN).  Plans the CWD/PATH candidates (the same planner the
 * external-command search uses), probes each .BAT candidate with AH=3Dh OPEN,
 * and returns 1 with the first hit in `out`, or 0 if none exists.  `word` is
 * assumed upper-cased.  Ref: DOS 3.3 CALL resolves like an external command. */
static int resolve_bat_path(const char *word, char *out)
{
    cmd_path_iter_t cands;
    char cwd[3 + INT21_CWD_MAX];
    const char *path_val;
    int i;

    cwd_display(cwd);
    path_val = env_get(&g_master_env, "PATH");
    cmd_path_candidates(word, path_val, cwd, &cands);

    for (i = 0; i < cands.count; i++) {
        char *prog = cands.entries[i];
        cmd_upcase_str(prog);
        if (!bat_ends_with_bat(prog)) {
            continue;   /* CALL targets are batch files */
        }
        {
            int fh = dos_open(prog);
            if (fh >= 0) {
                int n = 0;
                dos_close(fh);
                while (prog[n] != '\0' && n < CMD_PATH_MAX_LEN - 1) {
                    out[n] = prog[n];
                    n++;
                }
                out[n] = '\0';
                return 1;
            }
        }
    }
    return 0;
}

/* A batch frame owns control flow, positional parameters and ECHO state.
 * IF/FOR bodies enter the same dispatcher as physical lines and prompt input.
 * Ref: MS-DOS 3.3 Reference pp.141-149,152; ADR-0003 Appendix A. */
typedef struct batch_frame {
    char path[CMD_PATH_MAX_LEN];
    char invocation[CMD_TOKEN_MAX];
    char operands[CMD_LINE_MAX];
    /* A one-character operand and its separator take two tail bytes. */
    const char *argv[1 + CMD_LINE_MAX / 2];
    const char *const *view;
    int count, pos, len, echo_on, cancelled, transfer_pending;
    unsigned branch;
    struct batch_frame *previous;
} batch_frame_t;
static batch_frame_t *g_batch_frame;
static batch_frame_t *g_prompt_batch;
static int g_prompt_echo_on = 1;
static batch_frame_t *g_batch_buffer_owner;

static int batch_transfer_pending(void)
{
    batch_frame_t *frame = g_batch_frame ? g_batch_frame : g_prompt_batch;
    return frame && frame->transfer_pending;
}

static unsigned g_body_depth;
/* Snapshot names before executing bodies: DIR, nested FOR and CALL all use
 * FINDFIRST/NEXT too. One bounded arena, reclaimed on FOR return, avoids
 * overwriting a live enumeration or putting file lists on the kernel stack. */
static char g_for_names[4096];
static unsigned g_for_used;

static void control_body(const char *line)
{
    if (g_body_depth >= BATCH_NEST_MAX) {
        dos_print(MSG_DOS_0037 "\r\n$");
        return;
    }
    g_body_depth++;
    (void)run_pipeline_or_redirect(line);
    g_body_depth--;
}

static int for_store(const char *name)
{
    unsigned n = str_len(name) + 1u;
    if (n > sizeof(g_for_names) - g_for_used) {
        dos_print(MSG_DOS_0035 "\r\n$");
        return 0;
    }
    for (unsigned i = 0; i < n; i++) g_for_names[g_for_used++] = name[i];
    return 1;
}

static void control_for(const char *args, int reopen)
{
    char var[BATCH_LABEL_MAX], set[BATCH_LINE_MAX], tmpl[BATCH_LINE_MAX];
    char tok[BATCH_LINE_MAX];
    int cur = 0;
    unsigned mark = g_for_used;
    batch_frame_t *frame = g_batch_frame;
    unsigned branch = frame ? frame->branch : 0u;
    if (!batch_for_parse(args, var, set, tmpl) || !tmpl[0]) {
        dos_error(MSG_DOS_0065 "\r\n$");return;
    }
    /* Physical batch lines have already collapsed %% to %. Interactive FOR
     * uses % directly (Reference pp.144-145). */
    if (var[0] != '%' || !var[1] || var[2]) {
        dos_error(MSG_DOS_0065 "\r\n$");return;
    }
    while (batch_for_next_token(set, &cur, tok, sizeof(tok))) {
        if (cmd_has_wildcard(tok)) {
            char name[BATCH_LINE_MAX + 13];
            unsigned prefix = 0;
            for (unsigned i=0; tok[i]; i++)
                if (tok[i]=='\\' || tok[i]=='/' || tok[i]==':') prefix=i+1;
            dos_setdta(&g_shell_dta);
            if (dos_findfirst(tok, 0u)) do {
                /* AH=4Eh attr=0 selects files. Keep any supplied path prefix
                 * when substituting the matched 8.3 name. */
                del_path(name, tok, (int)prefix, g_shell_dta.fname);
                if (!for_store(name)) goto done;
            } while (dos_findnext());
            /* OEM DOS 3.30 compat33/BATCH: (*.TXT literal) executes
             * the literal after all matches, including after no matches. */
            continue;
        }
        if (!for_store(tok)) goto done;
    }
    {
        unsigned end = g_for_used;
        for (unsigned p=mark; p<end && !g_shell_exit && !g_shell_break.interrupted;
             p += str_len(g_for_names+p)+1u) {
            char cmd[BATCH_LINE_MAX];
            /* A > on the FOR line is reopened for each pass, so the file
             * keeps only the last pass (reference/shell-framing FORR.TXT);
             * >> keeps them all. */
#if !defined(COMMAND_FILE_HOST) && !defined(COMMAND_BATCH_HOST)
            if (reopen && p != mark && (dos_seek_absolute(1, 0) < 0 || dos_seteof(1) < 0)) break;
#else
            (void)reopen;   /* the host seams have no stdout file to reopen */
#endif
            if (batch_for_subst(tmpl,var,g_for_names+p,cmd,sizeof(cmd)) >= 0) {
                if (frame && frame->echo_on) batch_echo_line(cmd);
                control_body(cmd);
            }
            if (batch_transfer_pending() || (frame && frame->branch != branch)) break;
        }
        /* A FOR line in a batch ends with one more blank line when ECHO
         * is on (reference/batch-echo ECHO.OUT, shell-framing s3-s4). */
        if (frame && frame->echo_on)
            dos_write_h(g_batch_echo_stdout, (const uint8_t *)"\r\n", 2u);
    }
done:
    g_for_used = mark;
}

/* Return 1 for control commands, 0 for ordinary built-ins/executables. */
static int dispatch_control(const char *line)
{
    batch_parsed_t bp;
    batch_frame_t *frame = g_batch_frame;
    const char *args = line;
    int *echo_on = frame ? &frame->echo_on : &g_prompt_echo_on;
    int reopen = line == g_for_reopen_line;
    g_for_reopen_line = 0;
    while (*args==' ' || *args=='\t' || *args=='@') args++;
    batch_classify(args,&bp);
    const char *word = args;
    while (*args && *args!=' ' && *args!='\t') args++;
    while (*args==' ' || *args=='\t') args++;
    switch (bp.kind) {
    case BL_BLANK: case BL_REM: case BL_LABEL: return 1;
    case BL_ECHO_ON: case BL_ECHO_OFF:
        *echo_on = bp.kind == BL_ECHO_ON;
        return 1;
    case BL_ECHO_LITERAL:
        /* ECHO. prints an empty line and ECHO.text prints text; neither
         * reports nor changes the ECHO state (reference/shell-framing s1-s2). */
        dos_puts_raw(word+5);
        dos_print("\r\n$");
        return 1;
    case BL_ECHO_TEXT:
        if (!bp.echo_text[0]) {
            dos_print(*echo_on ? MSG_DOS_0027 "\r\n$" : MSG_DOS_0028 "\r\n$");
            return 1;
        }
        if (is_space(word[4])) return 0;
        dos_puts_raw(word+5);            /* ECHO,text (reference/dot-redirect) */
        dos_print("\r\n$");
        return 1;
    case BL_IF: {
        const char *body = 0;
        batch_if_diagnostic_t diagnostic;
        int take=batch_eval_if_checked(args,g_errorlevel,batch_exist_probe,0,&body,&diagnostic);
        if (diagnostic==BATCH_IF_SYNTAX) dos_error(MSG_DOS_0065 "\r\n$");
        else if (diagnostic==BATCH_IF_BAD_COMMAND) dos_error(MSG_DOS_0002 "\r\n$");
        else if (take && body && *body)
            control_body(body);
        return 1;
    }
    case BL_FOR:
        control_for(args, reopen);
        return 1;
    case BL_GOTO:
        if (frame) {
            int target=batch_find_label(g_batch_buf,frame->len,bp.goto_target);
            if (target<0) dos_error(MSG_DOS_0036 "\r\n$");
            frame->pos = target<0 ? frame->len : target;
            frame->branch++;
        }
        return 1;
    case BL_SHIFT:
        /* Reference p.151: SHIFT also discards the original %0. */
        if (frame && frame->count>0) {
            frame->view++;
            frame->count--;
        }
        return 1;
    case BL_CALL: {
        char callee[CMD_TOKEN_MAX], resolved[CMD_PATH_MAX_LEN];
        int n=0;
        while (*args && *args!=' ' && *args!='\t') {
            if (n<CMD_TOKEN_MAX-1) callee[n++]=*args;
            args++;
        }
        callee[n]=0;
        cmd_upcase_str(callee);
        if (resolve_bat_path(callee,resolved)) {
            run_batch(resolved,args,callee);
            if (frame) { frame->len=batch_load_file(frame->path,g_batch_buf); g_batch_buffer_owner=frame; }
        } else dos_error(MSG_DOS_0002 "\r\n$");
        return 1;
    }
    case BL_PAUSE:
        /* The manual's batch PAUSE wording differs from DIR /P's message. */
        dos_print("Strike a key when ready . . .\r\n$");
        (void)dos_conin();
        return 1;
    default: return 0;
    }
}

/* Reference PAUSE p.149 / PDF234, MSG-DOS-0063; real DOS 3.30 capture in
 * dos/command/tests/batch_break_mint: invalid keys ask again; Y cancels
 * ALL active CALL frames; N resumes after the interrupted physical line.
 * Called only after command/pipe cleanup. A surrounding CALL can still have
 * redirected handles: ask on an explicit CON handle, never redirected stdout.
 * Keep the recovery latch set through OPEN/WRITE/CLOSE (DEC-16 cleanup rule). */
static int batch_terminate_question(void)
{
    /* Device-name bytes and framing are protocol data, not UI diagnostics.
     * The question itself comes exclusively from the DEC-13 catalogue. */
    const char con_name[] = {'C','O','N',0};
    const uint8_t newline[] = {'\r','\n'};
    int con = dos_open_mode(con_name, 2u);
    if (con < 0) { dos_print(MSG_DOS_0009 "\r\n$"); return 1; }
    int yes;
    for (;;) {
        const char *question = MSG_DOS_0063;
        dos_write_h(con, (const uint8_t *)question, str_len(question));
        uint8_t space = ' ';
        dos_write_h(con, &space, 1u);
        uint8_t answer = dos_conin();
        if (answer) dos_write_h(con, &answer, 1u);
        dos_write_h(con, newline, sizeof(newline));
        answer = (uint8_t)cmd_upcase_char((char)answer);
        if (answer == 'Y' || answer == 'N') { yes = answer == 'Y'; break; }
    }
    dos_close(con);
    return yes;
}

/* OEM DOS 3.30 splits batch operands on these characters (CALL and SHIFT
 * captures). Double quotes are ordinary operand characters here. */
static int batch_operand_separator(char c)
{
    return is_space(c) || c == ',' || c == ';' || c == '=';
}

/* The resolved path opens the file. The invocation spelling supplies %0.
 * Store every operand that fits, including those later exposed by SHIFT
 * (DOS 3.30 reference/shift-window). */
static void batch_set_invocation(batch_frame_t *frame, const char *path,
                                 const char *tail, const char *name)
{
    unsigned n = 0;
    while (path[n] && n + 1 < sizeof(frame->path)) {
        frame->path[n] = path[n];
        n++;
    }
    frame->path[n] = '\0';

    n = 0;
    while (name && name[n] && n + 1 < sizeof(frame->invocation)) {
        frame->invocation[n] = name[n];
        n++;
    }
    frame->invocation[n] = '\0';
    frame->argv[0] = frame->invocation;
    frame->view = frame->argv;
    frame->count = 1;

    unsigned used = 0;
    const char *p = tail;
    while (p && *p && used < sizeof(frame->operands) &&
           frame->count <= CMD_LINE_MAX / 2) {
        while (batch_operand_separator(*p)) p++;
        if (!*p) break;
        frame->argv[frame->count++] = frame->operands + used;
        while (*p && !batch_operand_separator(*p)) {
            if (used + 1 < sizeof(frame->operands)) frame->operands[used++] = *p;
            p++;
        }
        frame->operands[used++] = '\0';
    }
}

/* DOS 3.30 reference/batch-transfer and reference/prompt-batch: a bare
 * batch starts after the current line's FOR, pipe and redirection scopes
 * unwind. Within an active batch it replaces the frame's invocation. */
static void run_batch_external(const char *path, const char *tail, const char *name)
{
    batch_frame_t *frame = g_batch_frame ? g_batch_frame : g_prompt_batch;
    if (!frame) {
        run_batch(path, tail, name);
        return;
    }
    batch_set_invocation(frame, path, tail, name);
    frame->transfer_pending = 1;
    frame->branch++;
}

static void run_batch_frame(batch_frame_t *frame)
{
    if (g_batch_depth >= BATCH_NEST_MAX) {
        dos_print(MSG_DOS_0037 "\r\n$"); return;
    }
    int echo_stdout = g_batch_echo_stdout;
    g_batch_echo_stdout = 1;
    frame->branch=0; frame->cancelled=0; frame->transfer_pending=1;
    frame->previous=g_batch_frame;
    frame->echo_on=frame->previous ? frame->previous->echo_on : g_prompt_echo_on;
    g_batch_frame=frame;
    g_batch_depth++;
    g_batch_runs++;
    int eof = 0;
    while (!g_shell_exit && !frame->cancelled) {
        if (frame->transfer_pending) {
            frame->transfer_pending = 0;
            frame->pos = 0;
            frame->len = batch_load_file(frame->path, g_batch_buf);
            g_batch_buffer_owner = frame;
        }
        /* ECHO/GOTO need a checkpoint even with BREAK OFF; neither buffered
         * GOTO nor redirected ECHO necessarily reads the keyboard. Poll only
         * at a safe command boundary and preserve ordinary typeahead. */
        int21_batch_checkpoint();
        if (g_shell_break.interrupted == INT21_BREAK_ABORT) {
            /* Abort on INT 24h ended the command only: DOS 3.30 asks no
             * question and runs the next line (critical33/batch-abort.txt). */
            g_shell_break.interrupted = 0u;
        } else if (g_shell_break.interrupted) {
            if (batch_terminate_question()) {
                for (batch_frame_t *f=frame; f; f=f->previous) {
                    f->cancelled=1; f->branch++;
                }
                /* Keep cleanup protected until the outermost CALL/redirect
                 * unwinds to the REPL. A queued second ^C must not abort its
                 * saved-handle restoration (DEC-16; resident B01 contract). */
            } else g_shell_break.interrupted=0u;
        }
        /* A frame's saved byte offset is meaningful only in its own file.
         * A missing reload must never dispatch fragments of another file. */
        if (g_batch_buffer_owner!=frame) break;
        if (frame->cancelled) break;
        if (frame->pos>=frame->len) { eof = 1; break; }
        char line[BATCH_LINE_MAX], expanded[BATCH_LINE_MAX];
        batch_parsed_t bp;
        if (!batch_next_line(g_batch_buf,frame->len,&frame->pos,line)) { eof = 1; break; }
        batch_classify(line,&bp);
        if (bp.kind==BL_BLANK || bp.kind==BL_LABEL) continue;
        const char *raw=line;
        while (*raw==' ' || *raw=='\t') raw++;
        if (*raw=='@') raw++;
        /* Genuine DOS 3.30 executes an overexpanded command truncated at
         * its 127-character buffer limit (compat33 PARAMS: first ECHO cut
         * mid-parameter, then SHIFT and the next ECHO run). batch_expand
         * leaves that truncated prefix in `expanded` when it returns -1;
         * an empty result has nothing to execute. */
        if (batch_expand(raw,frame->view,frame->count,batch_env_cb,&g_master_env,
                         expanded,sizeof(expanded))<0 && !expanded[0]) continue;
        if (frame->echo_on && !bp.at_suppressed)
            batch_echo_line(expanded);
        if (bp.kind!=BL_REM) (void)run_pipeline_or_redirect(expanded);
    }
    /* At its end a batch with ECHO ON echoes one empty prompt
     * (reference/shell-framing s2-s4). */
    if (eof && frame->echo_on) batch_echo_line("");
    g_batch_depth--;
    g_batch_frame=frame->previous;
    g_batch_buffer_owner=0;
    g_batch_echo_stdout = echo_stdout;
}

static void run_batch(const char *path, const char *tail, const char *name)
{
    batch_frame_t frame;
    batch_set_invocation(&frame, path, tail, name);
    run_batch_frame(&frame);
}

/* Startup supplies an explicit script path rather than a command word. */
static void run_batch_invoke(const char *path, const char *tail)
{
    run_batch(path, tail, path);
}

#ifndef COMMAND_BATCH_HOST
static void command_startup(const char *autoexec);
static void command_prompt_loop(void);
#endif

#if !defined(COMMAND_BATCH_HOST) || defined(COMMAND_BATCH_FAT_HOST)
/* The prompt and each secondary command tail own their deferred batch. */
static int run_prompt_line(const char *line, int (*dispatch)(const char *))
{
    batch_frame_t frame;
    frame.transfer_pending = 0;
    frame.branch = 0;
    batch_frame_t *previous = g_prompt_batch;
    g_prompt_batch = &frame;
    int rc = dispatch(line);
    g_prompt_batch = previous;
    if (frame.transfer_pending) run_batch_frame(&frame);
    return rc;
}

/* MS-DOS 3.3 Reference p.47: COMMAND /E:nnnnn ranges from 160 to 32768. */
#define COMMAND_ENV_OPTION_MAX 32768
#define COMMAND_DEPTH_MAX 8u

/* Each active secondary keeps its parent's environment here, innermost
 * last, rather than a whole store on the caller's stack. Each parent holds
 * at most ENV_STORE_MAX bytes. */
_Static_assert(ENV_STORE_MAX + 1 + 2 + CMD_LINE_MAX <= ENV_BLOCK_CAP,
               "a full store, its terminator, count word and path fit EXEC");
static uint8_t g_env_parents[COMMAND_DEPTH_MAX * ENV_STORE_MAX];
static int g_env_parents_used;
typedef struct { int at, len, capacity, growth_limit; } env_parent_t;

static env_parent_t env_save_parent(void)
{
    env_parent_t p = {
        g_env_parents_used, g_master_env.len, g_master_env.capacity, g_master_env.growth_limit
    };
    for (int i = 0; i < p.len; i++) g_env_parents[p.at + i] = g_master_env.buf[i];
    g_env_parents_used += p.len;
    return p;
}

static void env_restore_parent(env_parent_t p)
{
    for (int i = 0; i < p.len; i++) g_master_env.buf[i] = g_env_parents[p.at + i];
    for (int i = p.len; i < g_master_env.len; i++) g_master_env.buf[i] = 0;
    g_master_env.len = p.len;
    g_master_env.capacity = p.capacity;
    g_master_env.growth_limit = p.growth_limit;
    g_env_parents_used = p.at;
}

/* Reference pp.46-47: /C creates a private environment, executes one command
 * and returns automatically. Existing redirect/pipe scopes save and restore
 * the parent's handles; EXIT and batch control are isolated as well. */
static void builtin_command(const char *arg)
{
    static unsigned depth;
    const char *tail = 0;
    int permanent = 0;
    int env_bytes = -1;
    while (is_space(*arg)) ++arg;
    while (*arg) {
        if (*arg != '/') goto invalid;
        char option = cmd_upcase_char(arg[1]);
        if (option == 'C') {
            tail = arg + 2;
            while (is_space(*tail)) ++tail;
            break;
        }
        if (option == 'P' && !permanent) {
            permanent = 1;
            arg += 2;
        } else if (option == 'E' && arg[2] == ':' && env_bytes < 0) {
            arg += 3;
            if (*arg < '0' || *arg > '9') goto invalid;
            env_bytes = 0;
            while (*arg >= '0' && *arg <= '9') {
                if (env_bytes <= COMMAND_ENV_OPTION_MAX)
                    env_bytes = env_bytes * 10 + (*arg - '0');
                ++arg;
            }
        } else {
            goto invalid;
        }
        if (*arg && !is_space(*arg)) goto invalid;
        while (is_space(*arg)) ++arg;
    }
    if (permanent && tail) goto invalid;
#ifdef COMMAND_BATCH_HOST
    if (!tail) goto invalid;
#endif
    if (env_bytes >= 0 &&
        (env_bytes <= g_master_env.len || env_bytes > COMMAND_ENV_OPTION_MAX)) {
        dos_error(MSG_DOS_0031 "\r\n$");
        return;
    }
    if(depth>=COMMAND_DEPTH_MAX){dos_print(MSG_DOS_0035 "\r\n$");return;}
    env_parent_t env=env_save_parent();
    /* DOS 3.30 secondary-options capture: /E limits the child's SETs, and a
     * 1024-byte child holds six 93-byte SETs. The shell gives at most
     * ENV_STORE_MAX bytes. */
    if (env_bytes >= 0) {
        g_master_env.capacity = (env_bytes > ENV_STORE_MAX ? ENV_STORE_MAX + 1 : env_bytes) - 1;
        g_master_env.growth_limit = 0;
    }
    int exit=g_shell_exit,saved_permanent=g_shell_permanent;
    int echo_on=g_prompt_echo_on;
    batch_frame_t *frame=g_batch_frame;
    g_shell_exit=0;g_shell_permanent=permanent;g_batch_frame=0;
    /* DOS 3.30 prompt-echo capture: a secondary starts with ECHO ON. */
    g_prompt_echo_on=1;
    /* DOS 3.30 secondary-status capture: the new processor starts with
     * ERRORLEVEL 0 and returns 0 even if its command ran a nonzero child. */
    g_errorlevel=0u;
    depth++;
    if (tail) run_prompt_line(tail, run_with_redirect);
#ifndef COMMAND_BATCH_HOST
    else {
        /* DOS 3.30 secondary-processor capture: /P reruns AUTOEXEC
         * and EXIT does not leave the resulting permanent prompt. */
        if (permanent) {
            char comspec[15], autoexec[16];
            /* The DOS 3.30 permanent-drive capture selects B: before /P.
             * The new processor runs B:\\AUTOEXEC.BAT. */
            cmd_startup_paths(int21_current_drive(), comspec, autoexec);
            command_startup(autoexec);
        } else {
            builtin_ver();
        }
        if (!g_shell_exit) command_prompt_loop();
    }
#endif
    depth--;
    env_restore_parent(env);
    g_shell_exit=exit;g_shell_permanent=saved_permanent;
    g_prompt_echo_on=echo_on;
    g_errorlevel=0u;g_batch_frame=frame;
    /* OEM DOS 3.30 compat33/BATCH: COMMAND /C returns to the physical
     * parent line after its child overwrites the shared batch buffer. */
    if (frame) { frame->len=batch_load_file(frame->path,g_batch_buf); g_batch_buffer_owner=frame; }
    return;

invalid:
    dos_print(MSG_DOS_0038 "\r\n$");
}
#endif

#ifndef COMMAND_BATCH_HOST
/* EXEC of COMSPEC by a resident program (initech-n8q8). The interpreter is
 * resident in this kernel (ADR-0003 DEC-03/DEC-11), so the "second copy" of
 * COMMAND.COM a dBASE RUN asks for is a secondary processor of the same code:
 * the PSP:80h tail (no NUL; it ends at its length or the CR) is run as
 * `COMMAND <tail>`, with /C's private environment, EXIT/batch isolation and
 * redirect scopes saved and restored around it (Reference pp. 46-47). */
void command_exec_secondary(const char *tail, uint32_t len)
{
    char line[CMD_LINE_MAX];
    uint32_t i;
    for (i = 0u; tail && i < len && i < CMD_LINE_MAX - 1u && tail[i] != '\r'; i++)
        line[i] = tail[i];
    line[i] = '\0';
    /* The secondary runs under its caller's PSP. In DOS 3.30, Ctrl-C at the
     * prompt of a COMMAND started by EXEC only reprompts, and EXIT returns
     * to the caller with the caller's environment unchanged (capture in
     * dos33/reference/exec-secondary). Recover INT 23h for that PSP while
     * the secondary runs, as command_repl does for the primary, so the
     * caller is not terminated and builtin_command restores its state. */
    int21_break_recovery_t saved = g_shell_break;
    g_shell_break.owner = int21_get_psp();
    g_shell_break.interrupted = 0u;
    int21_break_recovery_t *previous = int21_set_break_recovery(&g_shell_break);
    builtin_command(line);
    int21_set_break_recovery(previous);
    g_shell_break = saved;
}

void command_repl(int permanent, uint16_t env_bytes)
{
    g_shell_permanent = permanent != 0;
    g_shell_exit = 0;
    g_prompt_echo_on = 1;
    /* COMMAND.COM is resident in the kernel PSP. An INT 23h during a built-in
     * must unwind the command's normal CLOSE/DUP2 epilogues, then reprompt;
     * terminating this PSP would destroy saved redirection handles and halt.
     * Ref: 80X0945_DOS_3.30_Technical_Reference_Apr87.pdf pp. 6-14/15;
     * MS-DOS_3.3_Users_Guide_198707.pdf p. 159. A child EXEC uses its own PSP. */
    g_shell_break.owner = int21_get_psp();
    g_shell_break.interrupted = 0u;
    int21_break_recovery_t *previous_break = int21_set_break_recovery(&g_shell_break);

    /* Seed the primary environment before AUTOEXEC. The DOS 3.30 CONFIG.SYS
     * audit records the initial block size and continued SET past that size. */
    char comspec[15], autoexec[16];
    cmd_startup_paths(int21_current_drive(),comspec,autoexec);
    env_init_primary(&g_master_env, env_bytes);
    env_set(&g_master_env, "COMSPEC", comspec);
    env_set(&g_master_env, "PROMPT",  "$P$G");
    env_set(&g_master_env, "PATH",    "");

    command_startup(autoexec);
    if (!g_shell_exit) command_prompt_loop();
    int21_set_break_recovery(previous_break);
}

static void command_startup(const char *autoexec)
{
    /* AUTOEXEC.BAT (beads initech-xw1): on startup, real COMMAND.COM runs
     * AUTOEXEC.BAT on the startup system drive once before the first prompt.  Probe for it
     * with AH=3Dh OPEN; if present, interpret it through run_batch (argv[0] =
     * the path, no positional params).  A typical AUTOEXEC begins "@ECHO OFF"
     * and sets PATH/PROMPT, so its side effects (env, prompt) persist into the
     * REPL because run_batch dispatches SET/PROMPT against g_master_env.  If
     * AUTOEXEC.BAT runs an EXIT, only a nonpermanent processor unwinds; the
     * primary continues the batch. Recheck before entering the loop.
     * Ref: MS-DOS 3.3 Tech Ref Ch.3; spec/dos_autoexec_bat_baseline.txt. */
    int fh = dos_open(autoexec);
    if (fh >= 0) {
        dos_close(fh);
        run_batch_invoke(autoexec, "");
    } else if (g_shell_permanent) {
        startup_datetime();
    }
}

static void command_prompt_loop(void)
{
    char line[CMD_LINE_MAX];
    int gap = 0;
    for (;;) {
        g_shell_break.interrupted = 0u;
        /* $P$G prompt: read the PROMPT env var, build a prompt_ctx_t from the
         * live CWD (AH=47h) + clock (AH=2Ch), expand via cmd_render_prompt, then
         * print via AH=09h.  This replaces the old cwd_display+'>'+$' approach;
         * the default "$P$G" produces byte-identical "A:\>" / "A:\SUB>" output
         * so the test-shell prompt-band assertions continue to pass (DEC-12).
         * Ref: ADR-0003 DEC-12; beads initech-dibc. */
        if (g_prompt_echo_on) {
            /* DOS 3.30 writes a blank line before the prompt, except after
             * an empty line or a batch file (reference/shell-framing). */
            if (gap) dos_print("\r\n$");
            /* Retrieve the PROMPT template from the master environment.
             * Fall back to "$P$G" if the variable is absent/empty (a defensive
             * guard: command_repl seeds it to "$P$G" above, but a PROMPT CLEAR
             * via `SET PROMPT=` would leave env_get returning ""; in that case
             * DOS 3.3 also falls back to the bare drive letter, but "$P$G" is
             * more useful and matches the seeded default -- the repository contract). */
            const char *templ = env_get(&g_master_env, "PROMPT");
            if (templ == 0 || templ[0] == '\0') {
                templ = "$P$G";
            }

            /* Build the prompt_ctx_t: CWD from AH=47h, time from AH=2Ch.
             * Date fields are populated for $D but are not needed for $P$G.
             * cwd_rel is the AH=47h root-relative path (no drive, no leading \):
             * "" at root, "SUB" for A:\SUB. */
            char cwd_rel[INT21_CWD_MAX];
            dos_getcwd(0u, cwd_rel);    /* DL=0 -> default drive (A:) */

            prompt_ctx_t pctx;
            pctx.drive    = prompt_drive();
            pctx.cwd      = cwd_rel;   /* root-relative, passed to $P expander */
            /* Time and date come from the live INT21 clock seam. */
            {
                uint8_t hh = 0, mi = 0, ss = 0, cs = 0;
                dos_gettime(&hh, &mi, &ss, &cs);
                pctx.hour     = (int)hh;
                pctx.minute   = (int)mi;
                pctx.second   = (int)ss;
                pctx.centisec = (int)cs;
            }
            prompt_date(&pctx);

            /* Render into a bounded scratch buffer, then write the exact
             * byte count so an embedded dollar cannot terminate output. */
            char rendered[INT21_CWD_MAX + 32];  /* generous; no overflow possible */
            int rlen = cmd_render_prompt(templ, &pctx,
                                         rendered, (int)(sizeof(rendered) - 1));
            /* Reference p.101: $$ is a literal dollar. AH=40h writes
             * exactly the rendered bytes, including every embedded '$'. */
            dos_write(rendered, (uint32_t)rlen);
        }

        read_line(line);
        gap = 0;
        if (g_shell_break.interrupted) continue; /* ^C at prompt discards line */
        for (const char *c = line; *c; c++) if (!is_space(*c)) gap = 1;
        unsigned runs = g_batch_runs;

        /* Dispatch through the SHARED path the .BAT interpreter also uses
         * (beads initech-xw1), via the PIPE + I/O-redirection driver: pipes
         * (`a | b`, initech-bsy.8) split into temp-file stages, and each stage's
         * `>`/`>>`/`<` (initech-hsct + bsy.7) repoint its stdout/stdin.  A plain
         * line with neither passes straight through to dispatch_line.  A return
         * value of 1 means EXIT was issued (print already emitted); tear the REPL
         * down. */
        if (run_prompt_line(line, run_pipeline_or_redirect)) return;
        if (g_batch_runs != runs) gap = 0;
    }
}

#endif /* !COMMAND_BATCH_HOST */
#endif /* !COMMAND_FILE_HOST */
#endif /* COMMAND_KERNEL_REPL || factory I/O seam */
