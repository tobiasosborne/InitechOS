/* HELP.DBS names everything InitechBase has: each verb of cmd/<x>_verbs.def and
 * the interpreter's own, each SET option and each function has a screen under
 * its exact name, so a feature added without its help is noticed. The names
 * are read from the product's sources, the file with a reader of its own
 * (include/ibase/help_format.h describes it). Every
 * menu option must also lead to a screen. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "test_assert.h"
TEST_HARNESS();

static unsigned char file[1 << 17];
static size_t size;
static unsigned topics, names;
static unsigned u16(size_t at) { return at + 2 <= size ? file[at] | (unsigned)file[at+1] << 8 : 0xFFFFu; }

static int topic_of(const char *name)
{
    size_t at = 16 + 8u * topics;
    for (unsigned i = 0; i < names; i++) {
        if (!strcmp((char *)file + at + 2, name)) return (int)u16(at);
        at += 3 + strlen((char *)file + at + 2);
    }
    return -1;
}
static void has(const char *before, const char *name, const char *after)
{
    char full[80];
    snprintf(full, sizeof full, "%s%s%s", before, name, after);
    if (topic_of(full) < 0) fprintf(stderr, "RED no help screen for %s\n", full);
    CHECK(topic_of(full) >= 0, "every verb, option and function has a help screen");
}
/* The first quoted word of every row that starts with `row`. */
static int rows(const char *path, const char *row, const char *before)
{
    char line[512], word[64];
    int n = 0;
    FILE *f = fopen(path, "r");
    CHECK(f != NULL, "verb table opens");
    while (f && fgets(line, sizeof line, f))
        if (!strncmp(line, row, strlen(row)) && sscanf(line + strlen(row), "(\"%63[^\"]\"", word) == 1) { has(before, word, ""); n++; }
    if (f) fclose(f);
    return n;
}
/* The words of fn_names[] in core/fn_builtins.c. */
static int functions(void)
{
    char line[512];
    int in = 0, n = 0;
    FILE *f = fopen(SOURCES "/core/fn_builtins.c", "r");
    CHECK(f != NULL, "function table opens");
    while (f && fgets(line, sizeof line, f)) {
        char *p, *e;
        if (strstr(line, "fn_names[] =")) { in = 1; continue; }
        if (!in) continue;
        for (p = strchr(line, '"') ? strchr(line, '"') + 1 : line; (e = strstr(p, "\\0")); p = e + 2) {
            *e = 0;
            /* III+ has no LASTKEY(); InitechBase knows the word only to refuse it. */
            if (strcmp(p, "LASTKEY")) { has("", p, "()"); n++; }
        }
        if (strchr(p, ';')) break;
    }
    if (f) fclose(f);
    return n;
}
static unsigned char seen[1024];
static void visit(unsigned t)
{
    size_t at, end;
    unsigned kind;
    if (t >= topics || seen[t]) return;
    seen[t] = 1;
    at = u16(16 + 8*t) | (size_t)u16(18 + 8*t) << 16;
    end = at + u16(20 + 8*t);
    CHECK(end <= size && end > at + 2, "each screen lies in the file");
    kind = file[at++];
    at += strlen((char *)file + at) + 1;
    while (at < end && file[at]) {
        unsigned what = file[at++];
        if (what != 1) { CHECK(u16(at + 1) < topics, "each option leads to a screen"); visit(u16(at + 1)); at += 3; }
        if (what != 3) at += strlen((char *)file + at) + 1;
    }
    CHECK(at + 1 == end, "each screen ends where the table says");
    if (kind == 4) visit(t + 1);
}
int main(void)
{
    static const char *const own[] = { "USE", "CLOSE", "SET", "REPORT", "LABEL", "EDIT", "CHANGE", "APPEND",
        "INSERT", "BROWSE", "CREATE", "MODIFY STRUCTURE", "MODIFY COMMAND", "MODIFY FILE", "MODIFY LABEL",
        "MODIFY REPORT", "CREATE LABEL", "CREATE REPORT", "CREATE VIEW", "MODIFY VIEW", "CREATE SCREEN", "MODIFY SCREEN", "RESUME", "HELP", "IF", "ELSE", "ENDIF", "DO WHILE",
        "ENDDO", "DO CASE", "CASE", "OTHERWISE", "ENDCASE", "LOOP", "EXIT", "*", "&&", "&", "NOTE/*", "IIF()" };
    FILE *f = fopen(HELP_DBS, "rb");
    CHECK(f != NULL, "HELP.DBS opens");
    if (!f) return TEST_SUMMARY("test-ibase-help");
    size = fread(file, 1, sizeof file - 1, f);
    fclose(f);
    CHECK(size > 16 && size < sizeof file - 1 && !memcmp(file, "IBHELP1\x1a", 8), "HELP.DBS is InitechBase's");
    topics = u16(8); names = u16(10);
    CHECK(rows(SOURCES "/cmd/query_verbs.def", "QUERY_VERB", "") > 10, "query verbs read");
    CHECK(rows(SOURCES "/cmd/mutate_verbs.def", "MUTATE_VERB", "") > 10, "file verbs read");
    CHECK(rows(SOURCES "/cmd/flow_verbs.def", "FLOW_VERB", "") > 3, "variable verbs read");
    CHECK(rows(SOURCES "/cmd/proc_verbs.def", "PROC_VERB", "") > 10, "program verbs read");
    CHECK(rows(SOURCES "/cmd/set_options.def", "SET_OPT", "SET ") > 20, "SET options read");
    CHECK(functions() > 60, "functions read");
    for (unsigned i = 0; i < sizeof own / sizeof own[0]; i++) has("", own[i], "");
    for (unsigned t = 0; t < topics; t++) visit(t);
    return TEST_SUMMARY("test-ibase-help");
}
