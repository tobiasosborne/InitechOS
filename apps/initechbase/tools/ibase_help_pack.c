/* Packs help/help.txt into HELP.DBS (include/ibase/help_format.h).
 *   ibase_help_pack help.txt HELP.DBS
 * The source shows each screen as it will look:
 *   @NAME            a topic; the name stands at the top right of the screen
 *   %main|menu|names|info|next   its kind (next: PgDn goes to the topic after it)
 *   ~Title
 *   text             a line from column 0, up to 79 columns, 14 lines at most
 *   >N NAME|text     a menu option that leads to topic NAME
 *   #N NAME          number N leads to NAME; the text shows it by itself
 *   =ALIAS : NAME    (after the topics) another name for topic NAME
 *   ;                a comment
 * Names match in file order, so the order of topics and aliases matters.
 * A line that is too long, a page that is too deep and a name that leads
 * nowhere stop the build. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ibase/help_format.h"

enum { TOPICS = 256, NAMES = 512, LINKS = 2048 };
struct topic { char name[32]; unsigned char body[IBASE_HELP_PAGE]; unsigned len; int rows, kind, titled; };
static struct topic T[TOPICS];
static struct { char name[32]; int topic; } N[NAMES];
static struct { int topic; unsigned at; char name[32]; int line; } L[LINKS];
static int nt, nn, nl, lineno;
static const char *source;

static void die(const char *what)
{
    fprintf(stderr, "%s:%d: %s\n", source, lineno, what);
    exit(1);
}
static void put(struct topic *t, int c)
{
    if (t->len >= sizeof t->body) die("topic longer than IBASE_HELP_PAGE");
    t->body[t->len++] = (unsigned char)c;
}
static void text(struct topic *t, const char *s)
{
    if (strlen(s) > 79) die("line longer than 79 columns");
    while (*s) {
        int n = 0;
        while (s[n] == ' ') n++;
        if (n > 1) { put(t, 0x80 + n); s += n; continue; }
        if (*s < 32 || *s > 126) die("only printable ASCII");
        put(t, *s++);
    }
    put(t, 0);
}
static void word16(FILE *f, unsigned v) { fputc((int)(v & 255u), f); fputc((int)(v >> 8 & 255u), f); }
static int find(const char *name)
{
    for (int i = 0; i < nt; i++) if (!strcmp(T[i].name, name)) return i;
    return -1;
}
static void copy_name(char *to, const char *from)
{
    if (!*from || strlen(from) > 31) die("bad name");
    strcpy(to, from);
}
static void link_to(struct topic *t, const char *name)
{
    if (nl == LINKS) die("too many links");
    L[nl].topic = (int)(t - T); L[nl].at = t->len; L[nl].line = lineno;
    copy_name(L[nl++].name, name);
    put(t, 0); put(t, 0);
}
int main(int argc, char **argv)
{
    static const char *const kinds[] = {"main", "menu", "names", "info", "next"};
    char line[512], *p;
    struct topic *t = NULL;
    FILE *f;
    if (argc != 3) { fprintf(stderr, "usage: ibase_help_pack help.txt HELP.DBS\n"); return 2; }
    source = argv[1];
    if (!(f = fopen(source, "r"))) { perror(source); return 1; }
    while (fgets(line, sizeof line, f)) {
        lineno++;
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] == ';') continue;
        if (line[0] == '@') {
            if (t && !t->titled) die("the topic before has no title");
            if (nt == TOPICS || nn) die("too many topics, or a topic after an alias");
            t = &T[nt++]; t->kind = -1;
            if (find(line + 1) >= 0) die("topic named twice");
            copy_name(t->name, line + 1);
            continue;
        }
        if (line[0] == '=' && line[1] != '=') {
            if (!(p = strstr(line, " : "))) die("alias without a topic");
            *p = 0;
            if (nn == NAMES) die("too many names");
            copy_name(N[nn].name, line + 1);
            if ((N[nn++].topic = find(p + 3)) < 0) die("alias of no topic");
            continue;
        }
        if (nn) { if (line[0]) die("text after the aliases"); continue; }
        if (!t) { if (line[0]) die("text before the first topic"); continue; }
        if (line[0] == '%') {
            for (int k = 0; k < 5; k++) if (!strcmp(line + 1, kinds[k])) t->kind = k;
            if (t->kind < 0 || t->len) die("bad or late kind");
            put(t, t->kind);
        } else if (line[0] == '~') {
            if (t->kind < 0 || t->titled) die("title before the kind, or twice");
            text(t, line + 1); t->titled = 1;
        } else if (!t->titled) die("text before the title");
        else if (line[0] == '>' || line[0] == '#') {
            long n = strtol(line + 1, &p, 10);
            int option = line[0] == '>';
            char *bar = option ? strchr(p, '|') : NULL;
            if (*p != ' ' || n < 0 || n > 99 || (option && !bar)) die("bad option");
            if (bar) *bar = 0;
            put(t, option ? IBASE_HELP_OPTION : IBASE_HELP_NUMBER); put(t, (int)n);
            link_to(t, p + 1);
            if (option) { text(t, bar + 1); t->rows++; }
        } else { put(t, IBASE_HELP_LINE); text(t, line); t->rows++; }
        /* Blank lines before the next topic do not count. */
        if (t->rows > IBASE_HELP_ROWS && line[0]) die("more than 14 lines");
    }
    fclose(f);
    if (!nt || !t->titled) die("no topics, or no title");
    for (int i = 0; i < nt; i++) {
        /* Drop the blank lines at the end: LINE, NUL. */
        while (T[i].len >= 2 && T[i].body[T[i].len-1] == 0 && T[i].body[T[i].len-2] == IBASE_HELP_LINE) T[i].len -= 2;
        put(&T[i], IBASE_HELP_END);
        if (T[i].kind == IBASE_HELP_NEXT && i + 1 == nt) die("the last topic has no next");
    }
    for (int i = 0; i < nl; i++) {
        int to = find(L[i].name);
        lineno = L[i].line;
        if (to < 0) die("a link to no topic");
        T[L[i].topic].body[L[i].at] = (unsigned char)to;
        T[L[i].topic].body[L[i].at + 1] = (unsigned char)(to >> 8);
    }
    if (!(f = fopen(argv[2], "wb"))) { perror(argv[2]); return 1; }
    unsigned names = 0, at;
    for (int i = 0; i < nt; i++) names += (unsigned)strlen(T[i].name) + 3u;
    for (int i = 0; i < nn; i++) names += (unsigned)strlen(N[i].name) + 3u;
    fwrite(IBASE_HELP_MAGIC, 1, 8, f);
    word16(f, (unsigned)nt); word16(f, (unsigned)(nt + nn)); word16(f, names); word16(f, 0);
    at = IBASE_HELP_HEADER + 8u * (unsigned)nt + names;
    for (int i = 0; i < nt; i++) {
        word16(f, at & 0xFFFFu); word16(f, at >> 16); word16(f, T[i].len); word16(f, 0);
        at += T[i].len;
    }
    for (int i = 0; i < nt; i++) { word16(f, (unsigned)i); fwrite(T[i].name, 1, strlen(T[i].name) + 1, f); }
    for (int i = 0; i < nn; i++) { word16(f, (unsigned)N[i].topic); fwrite(N[i].name, 1, strlen(N[i].name) + 1, f); }
    for (int i = 0; i < nt; i++) fwrite(T[i].body, 1, T[i].len, f);
    if (ferror(f) || fclose(f)) { perror(argv[2]); return 1; }
    return 0;
}
