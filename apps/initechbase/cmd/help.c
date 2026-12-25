/* HELP: dBASE III PLUS 1.1's help screens (GOLDEN-MASTER item 5).
 *
 * The layout, the menus' behaviour, the keys and the messages are read off
 * genuine DBASE.EXE 1.1 with its HELP.DBS (tests/xbase_prog_diff/screen-mint
 * forms-h01 to forms-h10); the text is InitechBase's own (help/help.txt).
 *   screen : the screen's name ends at row 1 column 78, the title is centred
 *            about column 35 on row 4 with a double rule under it, the text
 *            starts on row 8. The bar reads HELP under STATUS OFF as well;
 *            row 23 names the keys the screen takes, row 24 has the ENTER >
 *            field of 20 cells (h01, h03).
 *   menus  : one option is highlighted, or the ENTER > field. Up and Down go
 *            round them; Enter and the space bar select, and an option's
 *            digit picks it at once; letters count only in the field (h01 to
 *            h03). A number entered in the field picks that option; a name
 *            goes to its screen. Each typed word abbreviates the word in its place
 *            and the first name in the file's order wins (h05, h06); any
 *            other text stays with "Command not recognized!" (h04).
 *   moves  : PgUp goes back through the screens shown, each with the option
 *            it had, to the main menu; F10 to the last menu; PgDn to the
 *            next screen of a series. Esc leaves (h02, h03, h07).
 *   command: HELP alone or with an unknown name shows the main menu, HELP
 *            <name> its screen (h05). Without the file, "HELP text not
 *            found." waits for a key (h09). Y to "Do you want some help?"
 *            shows the screen of the command's verb (h08, h10). */
#include <stdint.h>
#include "ibase/interp.h"
#include "ibase/eval.h"
#include "ibase/rt.h"
#include "ibase/pal.h"
#include "ibase/screen.h"
#include "ibase/forms.h"
#include "ibase/workarea.h"
#include "ibase/help.h"
#include "ibase/help_format.h"

#define HP_NONE  0xFFFFu
#define HP_BACK  24u          /* screens PgUp can go back through */
#define HP_FIELD 20           /* the ENTER > field, columns 28 to 47 */
#define HP_F10   1100
#define HP_F1    1101         /* leaves the field as Enter does (h04) */
#define HP_MAXOPT 14

typedef struct { uint16_t topic; int sel; } hp_shown;
typedef struct {
    xb_interp *ip;
    ibase_pal_t *pal;
    pal_fd fd;
    uint32_t topics, names, size;
    uint8_t *index;                       /* the topic table and the names */
    uint8_t page[IBASE_HELP_PAGE];
    uint32_t len;                         /* bytes of the topic in page */
    int kind, nopt, col;                  /* options stand at column col */
    struct { uint32_t text; uint16_t topic; uint8_t row, number; } opt[HP_MAXOPT];
    hp_shown back[HP_BACK];
    uint32_t depth;                       /* back[depth-1] is on the screen */
    xb_get field;
    ibase_get_edit edit;
} hp_t;

static const char *hp_path = IBASE_HELP_FILE_NAME;
void ibase_help_file(const char *path) { hp_path = path; }

static uint32_t hp_u16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static char hp_upper(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 32) : c; }

/* ---- the file ---- */

static int hp_open(hp_t *h)
{
    uint8_t head[IBASE_HELP_HEADER];
    ibase_pal_t *p = h->pal;
    h->fd = p->open(p, hp_path, PAL_RD);
    if (h->fd < 0) return -1;
    if (p->read(p, h->fd, head, sizeof head) == (int32_t)sizeof head &&
        !rt_memcmp(head, IBASE_HELP_MAGIC, 8)) {
        h->topics = hp_u16(head + 8); h->names = hp_u16(head + 10);
        h->size = h->topics * 8u + hp_u16(head + 12);
        h->index = (uint8_t *)p->acquire(p, h->size);
        if (h->index && h->topics && p->read(p, h->fd, h->index, h->size) == (int32_t)h->size) return 0;
        if (h->index) p->release(p, h->index);
    }
    p->close(p, h->fd);
    return -1;
}
static void hp_close(hp_t *h)
{
    h->pal->release(h->pal, h->index);
    h->pal->close(h->pal, h->fd);
}
static int hp_load(hp_t *h, uint32_t topic)
{
    const uint8_t *e = h->index + topic * 8u;
    uint32_t at = hp_u16(e) | hp_u16(e + 2) << 16;
    h->len = hp_u16(e + 4);
    return h->len <= sizeof h->page && h->len > 2u &&
           h->pal->seek(h->pal, h->fd, (int32_t)at, PAL_SEEK_SET) == (int32_t)at &&
           h->pal->read(h->pal, h->fd, h->page, h->len) == (int32_t)h->len ? 0 : -1;
}
/* 1 when each of the n words at s abbreviates the word in its place of name. */
static int hp_names(const char *name, const char *s, uint32_t n)
{
    uint32_t i = 0;
    for (;;) {
        while (i < n && s[i] != ' ' && *name && hp_upper(s[i]) == *name) { i++; name++; }
        if (i < n && s[i] != ' ') return 0;
        while (i < n && s[i] == ' ') i++;
        if (i == n) return 1;
        while (*name && *name != ' ') name++;
        if (!*name++) return 0;
    }
}
/* The topic the n characters at s name, or HP_NONE. */
static uint32_t hp_find(const hp_t *h, const char *s, uint32_t n)
{
    const uint8_t *p = h->index + h->topics * 8u;
    uint32_t i;
    while (n && s[n-1] == ' ') n--;
    while (n && *s == ' ') { s++; n--; }
    if (!n) return HP_NONE;
    for (i = 0; i < h->names; i++) {
        if (hp_names((const char *)p + 2, s, n)) return hp_u16(p);
        p += 3u + rt_strlen((const char *)p + 2);
    }
    return HP_NONE;
}

/* ---- the screen ---- */

static void hp_put(hp_t *h, int row, int col, uint8_t attr, const char *s, uint32_t n)
{
    if (h->pal->set_attr) h->pal->set_attr(h->pal, attr);
    h->pal->paint(h->pal, (uint8_t)row, (uint8_t)col, s, n);
}
/* A text of the page into out[80], blanks expanded; its length. *at moves
 * past its NUL. */
static uint32_t hp_text(const hp_t *h, uint32_t *at, char *out)
{
    uint32_t n = 0, i = *at;
    for (; i < h->len && h->page[i]; i++) {
        uint32_t k = h->page[i] >= 0x80u ? h->page[i] - 0x80u : 1u;
        char c = h->page[i] >= 0x80u ? ' ' : (char)h->page[i];
        while (k-- && n < 80u) out[n++] = c;
    }
    *at = i + 1u;
    return n;
}
static hp_shown *hp_now(hp_t *h) { return &h->back[h->depth - 1u]; }
static void hp_option(hp_t *h, int on)
{
    char s[80];
    int sel = hp_now(h)->sel;
    if (sel < h->nopt) {
        uint32_t at = h->opt[sel].text, n = hp_text(h, &at, s);
        hp_put(h, h->opt[sel].row, h->col, on ? 0x70 : 0x07, s, n);
        if (on) h->pal->paint(h->pal, h->opt[sel].row, (uint8_t)h->col, "", 0);
    } else {
        hp_put(h, 24, 28, on ? 0x70 : 0x07, h->field.buf, HP_FIELD);
        if (on) h->pal->paint(h->pal, 24, (uint8_t)(28 + h->edit.pos), "", 0);
    }
}
static void hp_empty(hp_t *h)
{
    rt_memset(h->field.buf, ' ', HP_FIELD);
    h->edit.pos = 0;
}
static int hp_show(hp_t *h)
{
    /* Row 23 by kind of screen; 18h and 19h are the arrows, 11h C4h D9h Enter. */
    static const char *const keys[] = {
        "Position selection bar - \x18\x19. Select - \x11\xC4\xD9. Exit with Esc or enter a command.",
        "Position selection bar - \x18\x19. Select - \x11\xC4\xD9. Previous menu - F10. Exit - Esc.",
        "Enter the name of a menu option. Finish with \x11\xC4\xD9. Previous menu - F10.",
        "Previous screen - PgUp. Previous menu - F10. Exit with Esc or enter a command.",
        "Next screen - PgDn. Previous screen - PgUp. Previous menu - F10.  Exit - Esc."
    };
    static const uint8_t keycol[] = {2, 2, 5, 1, 1};
    wa_env *env = xb_interp_env(h->ip);
    int area = wa_selected(env), row;
    dbf_table *t = wa_table(env, area);
    const char *name;
    char s[80];
    uint32_t at = 1, n, i;

    if (hp_load(h, hp_now(h)->topic)) return -1;
    h->kind = h->page[0] <= IBASE_HELP_NEXT ? h->page[0] : IBASE_HELP_INFO;
    h->nopt = 0;
    if (h->pal->status)
        h->pal->status(h->pal, IBASE_STATUS_HELP | IBASE_STATUS_REPAINT, t ? dbf_name(t) : "",
                       wa_recno(env, area), wa_nrec(env, area));
    rt_memset(s, ' ', sizeof s);
    for (row = 0; row < 25; row++) if (row != 22) hp_put(h, row, 0, 0x07, s, 80);
    {
        const uint8_t *p = h->index + h->topics * 8u;
        for (i = 0; i < hp_now(h)->topic; i++) p += 3u + rt_strlen((const char *)p + 2);
        name = (const char *)p + 2;
    }
    n = rt_strlen(name);
    hp_put(h, 1, 79 - (int)n, 0x07, name, n);
    n = hp_text(h, &at, s);
    h->col = (71 - (int)n) / 2;
    hp_put(h, 4, h->col, 0x07, s, n);
    rt_memset(s, 0xCD, n);
    hp_put(h, 5, h->col, 0x07, s, n);
    for (row = 8; at < h->len && h->page[at] != IBASE_HELP_END && row < 22; ) {
        int what = h->page[at++], col = 0;
        if (what == IBASE_HELP_NUMBER) { at += 3u; continue; }
        if (what == IBASE_HELP_OPTION) {
            if (h->nopt == HP_MAXOPT) break;
            h->opt[h->nopt].topic = (uint16_t)hp_u16(h->page + at + 1u);
            h->opt[h->nopt].row = (uint8_t)row;
            h->opt[h->nopt].number = h->page[at];
            at += 3u;
            h->opt[h->nopt++].text = at;
            col = h->col;
        }
        n = hp_text(h, &at, s);
        if (n) hp_put(h, row, col, 0x07, s, n > 80u - (uint32_t)col ? 80u - (uint32_t)col : n);
        row++;
    }
    hp_put(h, 23, keycol[h->kind], 0x0F, keys[h->kind], rt_strlen(keys[h->kind]));
    hp_put(h, 24, 20, 0x07, "ENTER >", 7);
    if (hp_now(h)->sel < 0 || hp_now(h)->sel > h->nopt)
        hp_now(h)->sel = h->kind == IBASE_HELP_MAIN || h->kind == IBASE_HELP_MENU ? 0 : h->nopt;
    hp_empty(h);
    hp_option(h, 1);
    return 0;
}

/* ---- the keys ---- */

static int hp_go(hp_t *h, uint32_t topic)
{
    uint32_t i;
    if (h->depth == HP_BACK) {            /* forget the oldest but the main menu */
        for (i = 2; i < HP_BACK; i++) h->back[i-1u] = h->back[i];
        h->depth--;
    }
    h->back[h->depth].topic = (uint16_t)topic;
    h->back[h->depth++].sel = -1;
    return hp_show(h);
}
/* The text of the field: an option's number or a name. */
static int hp_enter(hp_t *h)
{
    const char *s = h->field.buf;
    uint32_t n = HP_FIELD, topic = HP_NONE, i = 0, v = 0, at = 1;
    char skip[80];
    while (n && s[n-1] == ' ') n--;
    if (!n) return 0;
    while (i < n && s[i] >= '0' && s[i] <= '9' && i < 3u) v = v * 10u + (uint32_t)(s[i++] - '0');
    if (i == n) {
        (void)hp_text(h, &at, skip);
        while (at < h->len && h->page[at] != IBASE_HELP_END) {
            int what = h->page[at++];
            if (what != IBASE_HELP_LINE) {
                if (h->page[at] == v) topic = hp_u16(h->page + at + 1u);
                at += 3u;
            }
            if (what != IBASE_HELP_NUMBER) (void)hp_text(h, &at, skip);
        }
    } else topic = hp_find(h, s, n);
    if (topic != HP_NONE) return hp_go(h, topic);
    hp_put(h, 24, 55, 0x07, "Command not recognized!", 23);
    h->edit.pos = 0;
    hp_option(h, 1);
    return 0;
}
static int hp_key(ibase_pal_t *p)
{
    static const struct { uint8_t scan; int key; } ext[] = {
        {0x48, IBASE_KEY_UP}, {0x50, IBASE_KEY_DOWN}, {0x4B, IBASE_KEY_LEFT}, {0x4D, IBASE_KEY_RIGHT},
        {0x47, IBASE_KEY_HOME}, {0x4F, IBASE_KEY_END}, {0x49, IBASE_KEY_PGUP}, {0x51, IBASE_KEY_PGDN},
        {0x52, IBASE_KEY_INS}, {0x53, IBASE_KEY_DEL}, {0x44, HP_F10}, {0x3B, HP_F1}
    };
    int32_t c = p->conin_char(p);
    uint32_t i;
    if (c == 0) {
        c = p->conin_char(p);
        if (c < 0) return -1;
        for (i = 0; i < sizeof ext / sizeof ext[0]; i++) if (ext[i].scan == c) return ext[i].key;
        return 0;
    }
    switch (c) {
    case 13: return IBASE_KEY_ENTER;
    case 27: case 17: return IBASE_KEY_ESC;
    case 8: return IBASE_KEY_BS;
    case 5: return IBASE_KEY_UP;          /* the WordStar letters, h07 */
    case 24: return IBASE_KEY_DOWN;
    case 18: return IBASE_KEY_PGUP;
    case 3: return IBASE_KEY_PGDN;
    }
    return (int)c;
}
static int hp_loop(hp_t *h)
{
    for (;;) {
        hp_shown *now = hp_now(h);
        int k = hp_key(h->pal), in_field = now->sel == h->nopt, rc = 0;
        uint32_t i, n = 0;
        if (k < 0 || k == IBASE_KEY_ESC) return 0;
        for (i = 0; i < HP_FIELD; i++) if (h->field.buf[i] != ' ') n = 1;
        if (k == IBASE_KEY_PGUP) {
            if (h->depth > 1u) { h->depth--; rc = hp_show(h); }
        } else if (k == HP_F10) {
            for (i = h->depth; i > 1u; ) {
                uint32_t e;
                i--;
                if (hp_load(h, h->back[i-1u].topic)) return -1;
                e = h->page[0];
                if (e == IBASE_HELP_MAIN || e == IBASE_HELP_MENU) break;
            }
            if (i < h->depth) { h->depth = i; rc = hp_show(h); }
            else if (in_field) { hp_empty(h); hp_option(h, 1); }
        } else if (k == IBASE_KEY_PGDN) {
            if (h->kind == IBASE_HELP_NEXT && now->topic + 1u < h->topics) rc = hp_go(h, now->topic + 1u);
        } else if (k >= '0' && k <= '9' && !in_field) {
            for (i = 0; i < (uint32_t)h->nopt; i++)
                if (h->opt[i].number == k - '0') { rc = hp_go(h, h->opt[i].topic); break; }
        } else if (k == IBASE_KEY_ENTER || (k == ' ' && !in_field) || (k == HP_F1 && in_field) || ((k == IBASE_KEY_UP || k == IBASE_KEY_DOWN) && in_field && n)) {
            rc = in_field ? hp_enter(h) : hp_go(h, h->opt[now->sel].topic);
        } else if (k == IBASE_KEY_UP || k == IBASE_KEY_DOWN) {
            if (!h->nopt) continue;
            hp_option(h, 0);
            if (k == IBASE_KEY_DOWN) now->sel = in_field ? 0 : now->sel + 1;
            else now->sel = now->sel ? now->sel - 1 : h->nopt;
            hp_option(h, 1);
        } else if (in_field && k && k != HP_F1) {
            if (k < 256) k = (uint8_t)hp_upper((char)k);
            (void)ibase_get_key(h->ip, &h->field, &h->edit, k);
            if (h->edit.pos >= HP_FIELD) h->edit.pos = HP_FIELD - 1;
            hp_option(h, 1);
        }
        if (rc) return rc;
    }
}

/* ---- the command ---- */

static void hp_leave(xb_interp *ip)
{
    ibase_pal_t *p = xb_interp_pal(ip);
    xb_ctx *x = xb_interp_ctx(ip);
    char blank[80];
    int r;
    if (p->set_attr) p->set_attr(p, 0x07);
    rt_memset(blank, ' ', sizeof blank);
    for (r = 0; r < 25; r++) p->paint(p, (uint8_t)r, 0, blank, 80);
    x->screen_row = 0; x->screen_col = 0; x->screen_cleared = 1;
    p->paint(p, 0, 0, "", 0);
    ibase_status_repaint(ip);
}
void ibase_help(xb_interp *ip, const char *name)
{
    ibase_pal_t *p = xb_interp_pal(ip);
    hp_t *h = p->acquire ? (hp_t *)p->acquire(p, sizeof *h) : (hp_t *)0;
    uint32_t topic;
    int ok = 0;
    if (h) {
        rt_memset(h, 0, sizeof *h);
        h->ip = ip; h->pal = p;
        if (!hp_open(h)) {
            if (!ibase_get_init(ip, &h->field, 24, 28, XB_C, HP_FIELD, 0, "")) {
                h->back[0].topic = 0; h->back[0].sel = -1; h->depth = 1;
                topic = hp_find(h, name, rt_strlen(name));
                ok = !(topic == HP_NONE || topic == 0 ? hp_show(h) : hp_go(h, topic)) && !hp_loop(h);
                ibase_get_free(ip, &h->field);
            }
            hp_close(h);
        }
        p->release(p, h);
    }
    if (!ok) {
        static const char none[] = "\r\nHELP text not found.  Press any key to continue.";
        p->conout(p, none, sizeof none - 1u);
        if (p->conin_char(p) == 0) (void)p->conin_char(p);
    }
    hp_leave(ip);
}
char *ibase_help_page(xb_interp *ip, const char *name, uint32_t *len)
{
    ibase_pal_t *p = xb_interp_pal(ip);
    hp_t *h = p->acquire ? (hp_t *)p->acquire(p, sizeof *h) : (hp_t *)0;
    char *out = 0;
    uint32_t at = 1, n = 0, topic;
    if (!h) return 0;
    rt_memset(h, 0, sizeof *h);
    h->ip = ip; h->pal = p;
    if (!hp_open(h)) {
        topic = hp_find(h, name, rt_strlen(name));
        if (topic != HP_NONE && !hp_load(h, topic) &&
            (out = (char *)p->acquire(p, (IBASE_HELP_ROWS + 1u) * 81u)) != 0) {
            n = hp_text(h, &at, out);
            out[n++] = 0;
            while (at < h->len && h->page[at] == IBASE_HELP_LINE && n + 81u <= (IBASE_HELP_ROWS + 1u) * 81u) {
                at++;
                n += hp_text(h, &at, out + n);
                out[n++] = 0;
            }
        }
        hp_close(h);
    }
    p->release(p, h);
    *len = n;
    return out;
}
void ibase_help_command(xb_interp *ip, const char *line)
{
    char verb[32];
    uint32_t n = 0;
    while (*line == ' ') line++;
    while (line[n] && line[n] != ' ' && n + 1u < sizeof verb) { verb[n] = line[n]; n++; }
    verb[n] = 0;
    while (line[n] == ' ') n++;
    /* An assignment is helped as STORE (h10). */
    ibase_help(ip, line[n] == '=' ? "STORE" : verb);
}
static int help_hook(void *user, xb_interp *ip, const char *verb, const char *args, int *ec)
{
    ibase_pal_t *p = xb_interp_pal(ip);
    (void)user;
    if (!rt_kw_match(verb, "HELP")) return CMD_UNKNOWN;
    /* The screens need the console; a redirected session is refused (#16). */
    if (!p->paint || !p->conin_char || !p->acquire || !pal_console_attached(p)) return CMD_UNKNOWN;
    *ec = 0;
    ibase_help(ip, args);
    return CMD_OK;
}
int help_register(xb_interp *ip)
{
    return xb_interp_add_cmd_hook(ip, help_hook, (void *)0);
}
