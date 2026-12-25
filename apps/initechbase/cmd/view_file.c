/* III+ 1.1 .VUE. The header counts work areas, formats, relations,
 * fields and filters. Each area number in the body is zero-based.
 * Venv2 and vareas show both optional records and sparse work areas. */
#include "ibase/view_file.h"
#include "ibase/file_write.h"
#include "ibase/forms.h"
#include "ibase/nav.h"
#include "ibase/rt.h"
#include "ibase/set.h"

#define VIEW_HEADER 24
#define VIEW_VERSION 3

typedef struct {
    char *next;
    char *end;
} view_buffer;

static unsigned word(const unsigned char *p)
{
    return p[0] | (unsigned)p[1] << 8;
}

static int get_area(view_buffer *b)
{
    if (b->end - b->next < 2) return -1;
    unsigned area = word((const unsigned char *)b->next);
    b->next += 2;
    return area < WA_NAREAS ? (int)area : -1;
}

static const char *get_text(view_buffer *b, unsigned limit)
{
    char *s = b->next;
    while (b->next < b->end && *b->next) {
        if ((unsigned char)*b->next < 32 || (unsigned)(b->next - s) == limit)
            return 0;
        ++b->next;
    }
    if (b->next == b->end || b->next == s) return 0;
    ++b->next;
    return s;
}

int ibase_view_name(const char *arg, char name[IBASE_VIEW_PATH])
{
    unsigned n = 0;
    int ext = 0;
    for (; arg[n] && arg[n] != ' ' && arg[n] != '\t'; ++n) {
        if (n + sizeof ".VUE" > IBASE_VIEW_PATH) return 10;
        if (arg[n] == ':' || arg[n] == '\\' || arg[n] == '/') ext = 0;
        else if (arg[n] == '.') ext = 1;
    }
    if (!n) return 10;
    if (*arg == '?' && n == 1) return 122;
    rt_memcpy(name, arg, n);
    name[n] = 0;
    if (!ext) rt_memcpy(name + n, ".VUE", sizeof ".VUE");
    const char *end = arg + n;
    while (*end == ' ' || *end == '\t') ++end;
    return *end ? 36 : 0;
}

static int view_decode(ibase_view *view, char *bytes, unsigned size)
{
    const unsigned char *head = (const unsigned char *)bytes;
    unsigned nd, fm, rel, filter;
    view_buffer b;

    if (size <= VIEW_HEADER || head[0] != VIEW_VERSION)
        return 127;
    nd = word(head + 4);
    fm = word(head + 6);
    rel = word(head + 8);
    filter = word(head + 12);
    if (nd > WA_NAREAS || fm > WA_NAREAS || rel > WA_NAREAS || filter > WA_NAREAS)
        return 127;
    rt_memset(view, 0, sizeof *view);
    view->field_count = (uint16_t)word(head + 10);
    view->selected = (uint16_t)word(head + 14);
    if (!view->selected || view->selected > WA_NAREAS) return 127;
    b.next = bytes + VIEW_HEADER;
    b.end = bytes + size;
    for (unsigned i = 0; i < nd; ++i) {
        int a = get_area(&b);
        if (a < 0 || view->area[a].use) return 127;
        view->area[a].use = get_text(&b, 510);
        if (!view->area[a].use) return 127;
    }
    for (unsigned i = 0; i < fm; ++i) {
        int a = get_area(&b);
        if (a < 0 || view->area[a].format) return 127;
        view->area[a].format = get_text(&b, WA_FORMAT_CAP - 1);
        if (!view->area[a].format) return 127;
    }
    for (unsigned i = 0; i < rel; ++i) {
        int a = get_area(&b), child = get_area(&b);
        if (a < 0 || child < 0 || a == child || view->area[a].relation ||
            !view->area[a].use || !view->area[child].use) return 127;
        view->area[a].relation = get_text(&b, 254);
        if (!view->area[a].relation) return 127;
        view->area[a].child = (uint8_t)(child + 1);
    }
    for (unsigned a = 0; a < WA_NAREAS; ++a) {
        unsigned child = view->area[a].child;
        for (unsigned depth = 0; child; ++depth) {
            if (depth >= WA_NAREAS - 1) return 127;
            child = view->area[child - 1].child;
        }
    }
    if (view->field_count) {
        view->fields = get_text(&b, IBASE_VIEW_BYTES - 1);
        if (!view->fields) return 127;
        unsigned n = 1;
        for (const char *s = view->fields; *s; ++s) n += *s == ',';
        if (n != view->field_count) return 127;
    }
    for (unsigned i = 0; i < filter; ++i) {
        int a = get_area(&b);
        if (a < 0 || view->area[a].filter || !view->area[a].use) return 127;
        view->area[a].filter = get_text(&b, IBASE_VIEW_BYTES - 1);
        if (!view->area[a].filter) return 127;
    }
    if (b.next == b.end || *b.next++ != 26) return 127;
    while (b.next < b.end) if (*b.next++) return 127;
    return 0;
}

int ibase_view_read(ibase_pal_t *pal, const char *path, ibase_view *view,
                    char buffer[IBASE_VIEW_BYTES])
{
    pal_fd fd = pal->open(pal, path, PAL_RD);
    if (fd < 0) return fd == -PAL_ENOENT ? 1 : 29;
    int n = 0, got = 0;
    while (got < IBASE_VIEW_BYTES &&
           (n = pal->read(pal, fd, buffer + got, IBASE_VIEW_BYTES - got)) > 0)
        got += n;
    char extra;
    int more = got == IBASE_VIEW_BYTES ? pal->read(pal, fd, &extra, 1) : 0;
    int rc = pal->close(pal, fd);
    if (n < 0 || more < 0 || rc) return 29;
    return more ? 127 : view_decode(view, buffer, (unsigned)got);
}

static int put_bytes(view_buffer *b, const void *s, unsigned n)
{
    if (n > (unsigned)(b->end - b->next)) return 43;
    rt_memcpy(b->next, s, n);
    b->next += n;
    return 0;
}

static int put_text(view_buffer *b, const char *s)
{
    return put_bytes(b, s, rt_strlen(s) + 1);
}

typedef struct {
    ibase_file_write file;
    unsigned left;
    int error;
    xb_interp *ip;
} view_output;

static void write_bytes(view_output *out, const void *bytes, unsigned n)
{
    if (out->error) return;
    if (n > out->left) out->error = 43;
    else {
        int32_t got = out->file.pal->write(out->file.pal, out->file.fd, bytes, n);
        if (got != (int32_t)n) out->error = ibase_write_fault(out->ip, out->file.name, got);
        else out->left -= n;
    }
}

static void write_text(view_output *out, const char *s)
{
    write_bytes(out, s, rt_strlen(s) + 1);
}

static void write_area(view_output *out, int area, const char *s)
{
    const uint8_t a[] = {(uint8_t)area, 0};
    write_bytes(out, a, sizeof a);
    write_text(out, s);
}

static int view_write(xb_interp *ip, const char *path, const ibase_view *view)
{
    uint8_t head[VIEW_HEADER] = {0};
    view_output out;
    ibase_pal_t *pal = xb_interp_pal(ip);

    if (wa_output_is_open(xb_interp_env(ip), path)) return 3;
    if (ibase_file_begin(&out.file, pal, path)) return 29;      /* forms-view-nodir */
    out.ip = ip;
    out.left = IBASE_VIEW_BYTES;
    out.error = 0;
    head[0] = VIEW_VERSION;
    head[10] = (uint8_t)view->field_count;
    head[11] = (uint8_t)(view->field_count >> 8);
    head[14] = (uint8_t)view->selected;
    for (int i = 0; i < WA_NAREAS; ++i) {
        head[4] += view->area[i].use != 0;
        head[6] += view->area[i].format != 0;
        head[8] += view->area[i].relation != 0;
        head[12] += view->area[i].filter != 0;
    }
    write_bytes(&out, head, sizeof head);
    for (int i = 0; i < WA_NAREAS; ++i)
        if (view->area[i].use) write_area(&out, i, view->area[i].use);
    for (int i = 0; i < WA_NAREAS; ++i)
        if (view->area[i].format) write_area(&out, i, view->area[i].format);
    for (int i = 0; i < WA_NAREAS; ++i) {
        if (!view->area[i].relation) continue;
        const uint8_t parent[] = {(uint8_t)i, 0};
        write_bytes(&out, parent, sizeof parent);
        write_area(&out, view->area[i].child - 1, view->area[i].relation);
    }
    if (view->fields) write_text(&out, view->fields);
    for (int i = 0; i < WA_NAREAS; ++i)
        if (view->area[i].filter) write_area(&out, i, view->area[i].filter);
    write_bytes(&out, "\032", 1);
    if (out.error) {
        ibase_file_abort(&out.file);
        return out.error;
    }
    return ibase_file_commit(&out.file, 0) ? 29 : 0;
}

static int put_part(view_buffer *b, const char *s, unsigned n, int uppercase)
{
    char *start = b->next;
    if (put_bytes(b, s, n)) return 43;
    if (uppercase)
        for (; start < b->next; ++start)
            if (*start >= 'a' && *start <= 'z') *start = (char)(*start - 'a' + 'A');
    return 0;
}

static int put_dos_name(view_buffer *b, const char *name, int drive)
{
    if (name[0] == drive && name[1] == ':' && name[2] != '\\') name += 2;
    return put_part(b, name, rt_strlen(name), 1);
}

static const char *view_basename(const char *name)
{
    const char *base = name;
    for (; *name; ++name)
        if (*name == ':' || *name == '\\' || *name == '/') base = name + 1;
    return base;
}

static int name_prefix_same(const char *s, const char *upper, unsigned len)
{
    for (unsigned i = 0; i < len; ++i) {
        char c = s[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if (c != upper[i]) return 0;
    }
    return 1;
}

static int view_capture(xb_interp *ip, ibase_view *view, char buffer[IBASE_VIEW_BYTES],
                        int include_inactive_fields)
{
    wa_env *env = xb_interp_env(ip);
    ibase_pal_t *pal = xb_interp_pal(ip);
    int drive = pal->curdrive(pal);
    view_buffer b = {buffer, buffer + IBASE_VIEW_BYTES};

    rt_memset(view, 0, sizeof *view);
    view->selected = (uint16_t)wa_selected(env);
    for (int a = 1; a <= WA_NAREAS; ++a) {
        ibase_view_area *entry = &view->area[a - 1];
        dbf_table *table = wa_table(env, a);
        const char *format = wa_format(env, a, 0);
        if (*format) {
            entry->format = b.next;
            if (put_dos_name(&b, format, drive) || put_bytes(&b, "", 1)) return 43;
        }
        if (!table) continue;
        const char *name = dbf_name(table), *alias = wa_alias(env, a);
        const char *base = view_basename(name);
        unsigned len = 0;
        int nidx = wa_index_count(env, a);
        entry->use = b.next;
        if (put_dos_name(&b, name, drive)) return 43;
        if (nidx && put_bytes(&b, " INDEX ", 7)) return 43;
        for (int i = 0; i < nidx; ++i) {
            if (i && put_bytes(&b, ",", 1)) return 43;
            if (put_dos_name(&b, ndx_name(wa_index(env, a, i)), drive)) return 43;
        }
        while (base[len] && base[len] != '.') ++len;
        if (len != rt_strlen(alias) || !name_prefix_same(base, alias, len)) {
            if (put_bytes(&b, " ALIAS ", 7) || put_part(&b, alias, rt_strlen(alias), 1)) return 43;
        }
        if (put_bytes(&b, "", 1)) return 43;
        unsigned expr_len;
        entry->child = (uint8_t)wa_relation_target(env, a, &expr_len);
        if (entry->child) {
            entry->relation = b.next;
            if (put_bytes(&b, wa_relation_text(env, a), expr_len) || put_bytes(&b, "", 1)) return 43;
        }
        const char *filter = wa_filter_text(env, a);
        if (*filter) {
            entry->filter = b.next;
            if (put_text(&b, filter)) return 43;
        }
    }
    if (include_inactive_fields || wa_fields_enabled(env)) {
        const char *start = b.next;
        for (int a = 1; a <= WA_NAREAS; ++a) {
            dbf_table *table = wa_table(env, a);
            const char *alias = wa_alias(env, a);
            for (int f = 0; table && f < dbf_nfields(table); ++f) {
                if (!wa_field_in_list(env, a, f)) continue;
                if (view->field_count && put_bytes(&b, ", ", 2)) return 43;
                const char *name = dbf_field(table, f)->name;
                if (put_part(&b, alias, rt_strlen(alias), 1) || put_bytes(&b, "->", 2) ||
                    put_part(&b, name, rt_strlen(name), 1)) return 43;
                ++view->field_count;
            }
        }
        if (view->field_count) {
            view->fields = start;
            if (put_bytes(&b, "", 1)) return 43;
        }
    }
    return 0;
}

static int view_use(xb_interp *ip, const char *args, int *ec)
{
    char ordered[512];
    const char *index = 0, *alias = 0, *s;
    for (s = args; *s && *s != ' '; ++s) { }
    const char *tail = s;
    while (*s) {
        while (*s == ' ') ++s;
        if (rt_kw_word(s, "INDEX\0", 0) == 0) index = s;
        if (rt_kw_word(s, "ALIAS\0", 0) == 0) alias = s;
        while (*s && *s != ' ') ++s;
    }
    if (index && alias && alias > index) {
        unsigned n = (unsigned)(tail - args);
        unsigned len = rt_strlen(alias);
        unsigned idxlen = (unsigned)(alias - index);
        if (n + len + idxlen + 3 > sizeof ordered) { *ec = 127; return -1; }
        rt_memcpy(ordered, args, n);
        ordered[n++] = ' ';
        rt_memcpy(ordered + n, alias, len);
        n += len;
        ordered[n++] = ' ';
        rt_memcpy(ordered + n, index, idxlen);
        ordered[n + idxlen] = 0;
        args = ordered;
    }
    return ibase_use_args(ip, args, ec);
}

static int check_formats(ibase_pal_t *pal, const ibase_view *view)
{
    for (int a = 0; a < WA_NAREAS; ++a) {
        const char *path = view->area[a].format;
        if (!path) continue;
        pal_fd fd = pal->open(pal, path, PAL_RD);
        if (fd < 0) return fd == -PAL_ENOENT ? 1 : 29;
        if (pal->close(pal, fd)) return 29;
    }
    return 0;
}

static int view_install(xb_interp *ip, const ibase_view *view)
{
    wa_env *env = xb_interp_env(ip);
    int ec = 0;
    wa_close_all(env);
    wa_clear_fields(env);
    for (int a = 1; a <= WA_NAREAS; ++a) {
        const ibase_view_area *entry = &view->area[a - 1];
        wa_nav_reset(a);
        wa_select(env, a);
        wa_set_format(env, a, "", 0);
        if (entry->use && view_use(ip, entry->use, &ec)) return ec ? ec : 127;
        if (entry->format) wa_set_format(env, a, entry->format, 0);
    }
    for (int a = 1; a <= WA_NAREAS; ++a) {
        const ibase_view_area *entry = &view->area[a - 1];
        if (entry->relation) {
            const char *alias = wa_alias(env, entry->child);
            char text[255];
            unsigned n = rt_strlen(entry->relation);
            if (n + rt_strlen(alias) + 7 >= sizeof text) return 127;
            rt_memcpy(text, entry->relation, n);
            rt_memcpy(text + n, " INTO ", 6);
            rt_memcpy(text + n + 6, alias, rt_strlen(alias) + 1);
            /* The blank before INTO belongs to the text: III+ stores it with
             * each load and save (forms-vd08). */
            if (wa_set_relation(env, a, text, n + 1, alias, &ec)) return ec ? ec : 127;
        }
    }
    for (int a = 1; a <= WA_NAREAS; ++a) {
        const ibase_view_area *entry = &view->area[a - 1];
        wa_select(env, a);
        if (entry->filter && wa_set_filter(ip, a, entry->filter, &ec)) return ec ? ec : 127;
    }
    wa_select(env, view->selected);
    if (view->fields) {
        /* All genuine view field lists qualify each name. Pick an open
         * table for the list parser even when the view selected an empty area. */
        for (int a = 1; !wa_is_open(env, wa_selected(env)) && a <= WA_NAREAS; ++a)
            if (wa_is_open(env, a)) wa_select(env, a);
        ec = wa_set_fields(env, view->fields);
        wa_select(env, view->selected);
        if (ec) return ec;
    }
    return 0;
}

/* The open files as they are now, to be put back by ibase_view_restore. */
int ibase_view_keep(xb_interp *ip, ibase_view_state *old)
{
    wa_env *env = xb_interp_env(ip);
    old->fields = wa_fields_enabled(env);
    for (int a = 1; a <= WA_NAREAS; ++a) {
        old->recno[a - 1] = wa_recno(env, a);
        old->order[a - 1] = wa_master_order(env, a);
    }
    return view_capture(ip, &old->view, old->data, 1);
}

int ibase_view_restore(xb_interp *ip, const ibase_view_state *old)
{
    wa_env *env = xb_interp_env(ip);
    int rc = view_install(ip, &old->view);
    if (rc) return rc;
    for (int a = 1; a <= WA_NAREAS; ++a)
        if (wa_is_open(env, a))
            (void)wa_set_order(env, a, old->order[a - 1]);
    for (int a = 1; a <= WA_NAREAS; ++a)
        if (wa_is_open(env, a) && old->recno[a - 1] <= wa_nrec(env, a))
            (void)wa_nav_goto(env, a, old->recno[a - 1]);
    wa_fields_on(env, old->fields);
    return 0;
}

int ibase_view_apply(xb_interp *ip, const ibase_view *view)
{
    ibase_view_state old;
    int rc = check_formats(xb_interp_pal(ip), view);
    if (!rc) rc = ibase_view_keep(ip, &old);
    if (rc) return rc;
    rc = view_install(ip, view);
    if (rc) (void)ibase_view_restore(ip, &old);
    return rc;
}

/* The open files into the view file. */
int ibase_view_save(xb_interp *ip, const char *path, ibase_view *view,
                    char data[IBASE_VIEW_BYTES])
{
    int rc = view_capture(ip, view, data, 0);
    return rc ? rc : view_write(ip, path, view);
}

static int set_view(xb_interp *ip, const char *arg, int *ec)
{
    char name[IBASE_VIEW_PATH], data[IBASE_VIEW_BYTES];
    ibase_view view;
    if (rt_kw_word(arg, "TO\0", 0) != 0) { *ec = 10; return -INTERP_ERR_SYNTAX; }
    arg += 2;
    while (*arg == ' ' || *arg == '\t') ++arg;
    *ec = ibase_view_name(arg, name);
    if (!*ec) *ec = ibase_view_read(xb_interp_pal(ip), name, &view, data);
    if (!*ec) *ec = ibase_view_apply(ip, &view);
    return *ec ? -INTERP_ERR_EVAL : CMD_OK;
}

static int view_confirm_create(xb_interp *ip, const char *path, const char *operand, int *ec)
{
    static const char ask[] = " already exists, overwrite it? (Y/N) ";
    ibase_pal_t *pal = xb_interp_pal(ip);
    if (!set_get_safety(ip)) return 1;
    pal_fd fd = pal->open(pal, path, PAL_RD);
    if (fd == -PAL_ENOENT) return 1;
    if (fd < 0 || pal->close(pal, fd)) {
        *ec = 29;
        return -INTERP_ERR_EVAL;
    }

    /* forms-view-safety: preserve the predecessor if the operator declines. */
    unsigned n = 0;
    while (operand[n] && operand[n] != ' ' && operand[n] != '\t') ++n;
    xb_interp_output(ip, "\r\n", 2);
    xb_interp_output(ip, path, n);
    if (path[n]) xb_interp_output(ip, ".vue", 4);
    xb_interp_output(ip, ask, sizeof ask - 1);
    int key;
    if (pal_console_attached(pal) && pal->conin_char)
        key = ibase_get_read_key(pal);
    else {
        char reply[16];
        key = xb_interp_read_line(ip, reply, sizeof reply) == 1 ? reply[0] : 0;
    }
    if (key == 'Y' || key == 'y') {
        xb_interp_output(ip, "Yes", 3);
        return 1;
    }
    xb_interp_output(ip, "No", 2);
    return 0;
}

static int view_from_environment(xb_interp *ip, const char *arg, unsigned len, int *ec)
{
    char name[IBASE_VIEW_PATH], bare[IBASE_VIEW_PATH], data[IBASE_VIEW_BYTES];
    ibase_view view;
    if (len >= sizeof bare) { *ec = 10; return -INTERP_ERR_SYNTAX; }
    rt_memcpy(bare, arg, len);
    bare[len] = 0;
    *ec = ibase_view_name(bare, name);
    if (*ec) return -INTERP_ERR_EVAL;
    /* A view can select an empty area while saving tables in other areas. */
    wa_env *env = xb_interp_env(ip);
    int any_open = 0;
    for (int a = 1; a <= WA_NAREAS; ++a) any_open |= wa_is_open(env, a);
    if (!any_open) {
        int ready = xb_interp_ensure_table(ip, ec);
        if (ready <= 0) return ready;
    }
    int ready = view_confirm_create(ip, name, bare, ec);
    if (ready <= 0) return ready;
    *ec = ibase_view_save(ip, name, &view, data);
    return *ec ? -INTERP_ERR_EVAL : CMD_OK;
}

int ibase_view_cmd(xb_interp *ip, const char *verb, const char *arg, int *ec)
{
    int k = rt_kw_index(verb, "SET\0CREATE\0"), n;
    if (k < 0 || rt_kw_word(arg, "VIEW\0", &n) != 0) return CMD_UNKNOWN;
    arg += n;
    while (*arg == ' ' || *arg == '\t') ++arg;
    if (k == 0) return set_view(ip, arg, ec);
    const char *tail = arg;
    while (*tail && *tail != ' ' && *tail != '\t') ++tail;
    unsigned len = (unsigned)(tail - arg);
    while (*tail == ' ' || *tail == '\t') ++tail;
    if (k == 1 && rt_kw_word(tail, "FROM\0", 0) == 0) {
        tail += 4;
        while (*tail == ' ' || *tail == '\t') ++tail;
        if (rt_kw_index(tail, "ENVIRONMENT\0") != 0) {
            *ec = 36;
            return -INTERP_ERR_SYNTAX;
        }
        return view_from_environment(ip, arg, len, ec);
    }
    return CMD_UNKNOWN;
}
