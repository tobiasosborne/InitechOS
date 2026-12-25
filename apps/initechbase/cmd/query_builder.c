/* CREATE/MODIFY QUERY. Conditions, nesting and preview follow Using III+
 * U5-70 through U5-72. The InitechBase console presents the conditions above
 * the controls so the selected row stays visible while making choices. */
#include "ibase/forms.h"
#include "ibase/interp.h"
#include "ibase/nav.h"
#include "ibase/ovl.h"
#include "ibase/query_file.h"
#include "ibase/rt.h"

#define QB IBASE_OVL_TEXT(query_builder)
#define QBD IBASE_OVL_DATA(query_builder)

typedef struct {
    xb_interp *ip;
    ibase_pal_t *pal;
    wa_env *env;
    const char *path;
    ibase_query_file file;
    int area, row, menu, item, modify, help;
    const char *notice;
} query_builder;

static const char *const menus[] QBD = {"Set Filter", "Nest", "Display", "Exit"};
static const char *const filter_items[] QBD = {
    "Field Name", "Operator", "Constant / Expression", "Connect", "Line Number"
};
static const char *const nest_items[] QBD = {
    "Add opening parenthesis", "Add closing parenthesis",
    "Remove opening parenthesis", "Remove closing parenthesis"
};
static const char *const display_items[] QBD = {"Show matching records"};
static const char *const exit_items[] QBD = {"Save", "Abandon"};
static const char *const connections[] QBD = {
    "No combination", ".AND.", ".OR.", ".AND. .NOT.", ".OR. .NOT."
};
static const char *const character_ops[] QBD = {
    "Matches", "Does not match", "Begins with", "Does not begin with",
    "Ends with", "Does not end with", "Contains", "Does not contain",
    "Is contained in", "Is not contained in", "Comes after",
    "Comes after or matches", "Comes before", "Comes before or matches"
};
static const char *const number_ops[] QBD = {
    "Equals", "More than", "More than or equal", "Less than",
    "Less than or equal", "Not equal to"
};
static const char *const logical_ops[] QBD = {"Is true", "Is false"};

static QB void paint(query_builder *qb, int row, int col, int attr, const char *text, int width)
{
    char cells[80];
    unsigned n = rt_strlen(text);
    if (n > (unsigned)width) n = (unsigned)width;
    rt_memset(cells, ' ', (unsigned)width);
    rt_memcpy(cells, text, n);
    qb->pal->set_attr(qb->pal, (uint8_t)attr);
    qb->pal->paint(qb->pal, (uint8_t)row, (uint8_t)col, cells, (unsigned)width);
}

static QB const char *const *items(const query_builder *qb, int *n)
{
    switch (qb->menu) {
    case 0: *n = 5; return filter_items;
    case 1: *n = 4; return nest_items;
    case 2: *n = 1; return display_items;
    default: *n = 2; return exit_items;
    }
}

static QB xb_type field_type(query_builder *qb, const char *name)
{
    xb_val value;
    int bypass = wa_bypass_fields(qb->env, 1);
    int ok = name[0] && !wa_resolve(qb->env, name, (uint16_t)rt_strlen(name), &value);
    wa_bypass_fields(qb->env, bypass);
    return ok
        ? value.t : XB_U;
}

static QB const char *const *operator_list(int type, int *n)
{
    if (type == XB_C) { *n = 14; return character_ops; }
    if (type == XB_N || type == XB_D) { *n = 6; return number_ops; }
    if (type == XB_L) { *n = 2; return logical_ops; }
    *n = 0;
    return 0;
}

static QB int filter_item_available(query_builder *qb, int item)
{
    const ibase_query_line *line = &qb->file.line[qb->row];
    if (item == 0 || item == 4) return 1;
    if (item == 1) return line->field[0] != 0;
    if (item == 2) return line->op != UINT16_MAX && line->field[0] &&
                          field_type(qb, line->field) != XB_L;
    return line->expression[0] != 0;
}

static QB void draw_conditions(query_builder *qb, int top)
{
    paint(qb, top, 2, 0x1f, "Line   Field          Comparison            Constant / expression   Connect", 78);
    for (int i = 0; i < IBASE_QUERY_LINES; ++i) {
        ibase_query_line *line = &qb->file.line[i];
        const char *const *ops;
        char start[7] = {(char)('1' + i), ' ', ' ', ' ', ' ', ' ', 0};
        char finish[4] = "   ";
        int attr = i == qb->row ? 0x17 : 7, n, row = top + 1 + i;
        xb_type type = field_type(qb, line->field);
        ops = operator_list(type, &n);
        for (int j = 0; j < line->opens; ++j) start[3 + j] = '(';
        for (int j = 0; j < line->closes; ++j) finish[j] = ')';
        paint(qb, row, 2, attr, start, 7);
        paint(qb, row, 9, attr, line->field, 15);
        paint(qb, row, 24, attr, line->op < n ? (type == XB_L ? "Is" : ops[line->op]) : "", 21);
        paint(qb, row, 45, attr, line->expression, 20);
        paint(qb, row, 65, attr, finish, 3);
        paint(qb, row, 68, attr, line->connect ? connections[line->connect] : "", 12);
    }
}

static QB void frame(query_builder *qb)
{
    char position[] = "Line 1 of 7";
    for (int r = 0; r < 25; ++r) paint(qb, r, 0, 7, "", 80);
    paint(qb, 0, 0, 0x1f, "  INITECHBASE  /  QUERY DESIGN", 80);
    paint(qb, 2, 2, 7, qb->modify ? "Modify" : "Create", 8);
    paint(qb, 2, 10, 0x0f, qb->path, 57);
    for (int i = 0; i < 4; ++i)
        paint(qb, 4, 2 + i * 19, qb->menu == i ? 0x70 : 0x1e, menus[i], 18);
    draw_conditions(qb, 6);
    position[5] = (char)('1' + qb->row);
    paint(qb, 21, 2, 0x0b, position, 22);
    if (qb->help) {
        paint(qb, 23, 2, 0x0b, "Arrows move  Enter selects  Esc abandons  F1 hides these keys", 76);
        paint(qb, 24, 2, 0x0b, "Ctrl-N inserts a condition  Ctrl-U deletes a condition", 76);
    } else paint(qb, 23, 2, 0x0b, "F1 shows keys", 76);
    if (qb->notice) paint(qb, 22, 2, 0x0e, qb->notice, 76);
}

static QB const dbf_field_t *next_query_field(query_builder *qb, int *area, int *field,
                                             int picker)
{
    while (wa_next_field(qb->env, area, field)) {
        const dbf_field_t *d = dbf_field(wa_table(qb->env, *area), *field);
        /* III+ leaves memos off the comparison picker, but previews them. */
        if (!picker || d->type != 'M') return d;
    }
    return 0;
}

static QB const dbf_field_t *query_field(query_builder *qb, int index, int *count,
                                          int *source_area, int picker)
{
    int area = qb->area, field = -1, n = 0;
    const dbf_field_t *d;
    while ((d = next_query_field(qb, &area, &field, picker)) != 0) {
        if (n++ != index) continue;
        if (source_area) *source_area = area;
        return d;
    }
    if (count) *count = n;
    return 0;
}

static QB void qualified_field(query_builder *qb, const dbf_field_t *field, int area,
                                char name[IBASE_QUERY_NAME], int qualify)
{
    unsigned n = 0;
    if (qualify) {
        const char *alias = wa_alias(qb->env, area);
        n = rt_strlen(alias);
        rt_memcpy(name, alias, n);
        rt_memcpy(name + n, "->", 2);
        n += 2;
    }
    rt_memcpy(name + n, field->name, rt_strlen(field->name) + 1);
}

/* The first field page allows 15 choices and a scrolled page holds 14
 * (query-behavior/wide). Page keys first reach the edge of the page. */
static QB int choose(query_builder *qb, const char *const *choices, int count,
                     int selected, int fields)
{
    int top = 0;
    if (fields) query_field(qb, -1, &count, 0, 1);
    if (!count) {
        qb->notice = "No fields to process.";
        return -1;
    }
    for (;;) {
        int bottom;
        if (selected < top) top = selected;
        if (selected >= top + (top ? 14 : 15)) top = selected - 13;
        bottom = top + (top ? 13 : 14);
        if (bottom >= count) bottom = count - 1;
        frame(qb);
        for (int r = 6; r <= 22; ++r) paint(qb, r, 0, 7, "", 80);
        paint(qb, 6, 2, 0x1f, fields ? "Choose a field" : "Choose an option", 76);
        for (int i = top; i <= bottom; ++i) {
            const char *label = fields ? query_field(qb, i, 0, 0, 1)->name : choices[i];
            paint(qb, 7 + i - top, 3, i == selected ? 0x70 : 7, label, 45);
        }
        if (fields) {
            int area;
            const dbf_field_t *d = query_field(qb, selected, 0, &area, 1);
            char name[IBASE_QUERY_NAME];
            qualified_field(qb, d, area, name, 1);
            paint(qb, 8, 51, 0x0f, name, 26);
        }
        qb->pal->paint(qb->pal, (uint8_t)(7 + selected - top), 2, "", 0);
        switch (ibase_get_read_key(qb->pal)) {
        case IBASE_KEY_UP: if (selected) --selected; break;
        case IBASE_KEY_DOWN: if (selected + 1 < count) ++selected; break;
        case IBASE_KEY_HOME: selected = 0; break;
        case IBASE_KEY_END: selected = count - 1; break;
        case IBASE_KEY_PGUP:
            selected = selected > top ? top : (top > 13 ? top - 13 : 0);
            break;
        case IBASE_KEY_PGDN:
            selected = selected < bottom ? bottom : (bottom + 14 < count ? bottom + 14 : count - 1);
            break;
        case IBASE_KEY_ENTER: return selected;
        case -1: case IBASE_KEY_ESC: case IBASE_KEY_LEFT: return -1;
        default: break;
        }
    }
}

static QB int edit_text(query_builder *qb, const char *label, char *text,
                        unsigned capacity, int pick_field)
{
    unsigned n = rt_strlen(text), pos = pick_field ? n : 0;
    for (;;) {
        int key;
        unsigned left = pos >= 72 ? pos - 71 : 0;
        frame(qb);
        paint(qb, 15, 3, 0x0f, label, 73);
        paint(qb, 17, 3, 0x70, text + left, 73);
        if (pick_field) paint(qb, 19, 3, 7, "F10 inserts a field name", 73);
        qb->pal->paint(qb->pal, 17, (uint8_t)(3 + pos - left), "", 0);
        key = ibase_get_read_key(qb->pal);
        switch (key) {
        case IBASE_KEY_ENTER: return 1;
        case IBASE_KEY_ESC: case -1: return 0;
        case IBASE_KEY_LEFT: if (pos) --pos; break;
        case IBASE_KEY_RIGHT: if (pos < n) ++pos; break;
        case IBASE_KEY_HOME: pos = 0; break;
        case IBASE_KEY_END: pos = n; break;
        case IBASE_KEY_UP: case IBASE_KEY_DOWN:
            if (!pick_field) {
                if (!n) text[0] = '1';
                else if (key == IBASE_KEY_UP && text[0] < '7') ++text[0];
                else if (key == IBASE_KEY_DOWN && text[0] > '1') --text[0];
                text[1] = 0;
                n = 1;
                pos = 0;
            }
            break;
        case IBASE_KEY_INS: case 22:
            (void)pal_insert(qb->pal, !pal_insert(qb->pal, -1));
            break;
        case IBASE_KEY_BS:
            if (!pos) break;
            --pos;
            /* fall through */
        case IBASE_KEY_DEL:
            if (pos < n) {
                for (unsigned j = pos; j < n; ++j) text[j] = text[j + 1];
                --n;
            }
            break;
        case 25: text[n = pos] = 0; break;
        case IBASE_KEY_F10:
            if (pick_field) {
                int i = choose(qb, 0, 0, 0, 1);
                if (i >= 0) {
                    int area;
                    const dbf_field_t *d = query_field(qb, i, 0, &area, 1);
                    char name[IBASE_QUERY_NAME];
                    qualified_field(qb, d, area, name, wa_fields_enabled(qb->env));
                    unsigned len = rt_strlen(name);
                    if (len < capacity - n) {
                        for (unsigned j = n + 1; j > pos; --j) text[j + len - 1] = text[j - 1];
                        rt_memcpy(text + pos, name, len);
                        n += len;
                        pos += len;
                    }
                }
            }
            break;
        default:
            if (key >= 32 && key < 127 && pos + 1 < capacity) {
                int insert = pal_insert(qb->pal, -1);
                if (insert && n + 1 < capacity) {
                    for (unsigned j = n + 1; j > pos; --j) text[j] = text[j - 1];
                    ++n;
                } else if (pos == n) text[++n] = 0;
                text[pos++] = (char)key;
            }
            break;
        }
    }
}

static QB int edit_line_number(query_builder *qb, const char *label, int initial)
{
    char text[2] = {(char)('0' + initial), 0};
    while (edit_text(qb, label, text, sizeof text, 0)) {
        int row = text[0] - '1';
        int key;
        if (row >= 0 && row < IBASE_QUERY_LINES) return row;
        paint(qb, 22, 2, 0x0e, "RANGE is 1 to 7 (press SPACE)", 76);
        do key = ibase_get_read_key(qb->pal);
        while (key >= 0 && key != ' ' && key != IBASE_KEY_ESC);
        if (key != ' ') break;
    }
    return -1;
}

static QB void select_filter_item(query_builder *qb)
{
    ibase_query_line *line = &qb->file.line[qb->row];
    int which, n;
    xb_type type = field_type(qb, line->field);
    const char *const *ops;

    switch (qb->item) {
    case 0:
        which = choose(qb, 0, 0, 0, 1);
        if (which >= 0) {
            int area;
            const dbf_field_t *field = query_field(qb, which, 0, &area, 1);
            char name[IBASE_QUERY_NAME];
            qualified_field(qb, field, area, name, wa_fields_enabled(qb->env));
            if (rt_strncmp(line->field, name, sizeof line->field)) {
                rt_memcpy(line->field, name, rt_strlen(name) + 1);
                line->op = UINT16_MAX;
                line->expression[0] = 0;
            }
            if (qb->file.count <= qb->row) qb->file.count = qb->row + 1;
            qb->item = 1;
        }
        break;
    case 1:
        ops = operator_list(type, &n);
        if (!n) { qb->notice = "Select a field first."; break; }
        which = choose(qb, ops, n, 0, 0);
        if (which >= 0) {
            line->op = (uint16_t)which;
            qb->item = 2;
            if (type == XB_L) {
                const char *value = which ? "False" : "True";
                rt_memcpy(line->expression, value, rt_strlen(value) + 1);
                qb->item = 3;
            }
        }
        break;
    case 2: {
        char text[IBASE_QUERY_EXPRESSION + 1];
        if (type == XB_U || line->op == UINT16_MAX) {
            qb->notice = "Select a field and comparison first.";
            break;
        }
        if (type == XB_L) { qb->item = 1; break; }
        rt_memcpy(text, line->expression, rt_strlen(line->expression) + 1);
        while (edit_text(qb, filter_items[2], text, sizeof text, 1)) {
            char date[] = "CTOD('        ')";
            const char *formula = text;
            xb_val value;
            if (type == XB_D && rt_strlen(text) == 8 && text[2] == '/' && text[5] == '/') {
                rt_memcpy(date + 6, text, 8);
                formula = date;
            }
            if (!xb_interp_eval_str(qb->ip, formula, rt_strlen(formula), &value, 0) && value.t == type) {
                rt_memcpy(line->expression, formula, rt_strlen(formula) + 1);
                qb->item = 3;
                break;
            }
            const char *error = type == XB_D ? "This field must contain a valid date expression." :
                                type == XB_N ? "This field must contain a valid numeric expression." :
                                               "This field must contain a valid dBASE expression.";
            paint(qb, 21, 2, 0x0e, error, 76);
            paint(qb, 22, 2, 7, "Press any key to continue.", 76);
            if (ibase_get_read_key(qb->pal) < 0) break;
        }
        break;
    }
    case 3:
        if (!line->expression[0]) { qb->notice = "Complete the condition first."; break; }
        which = choose(qb, connections, qb->row + 1 == IBASE_QUERY_LINES ? 1 : 5, 0, 0);
        if (which < 0) break;
        line->connect = (uint8_t)which;
        if (which) {
            ++qb->row;
            qb->item = 0;
        } else {
            qb->file.count = qb->row + 1;
            for (int i = qb->file.count; i < IBASE_QUERY_LINES; ++i)
                rt_memset(&qb->file.line[i], 0, sizeof *line);
            qb->item = 4;
        }
        break;
    case 4: {
        int row = edit_line_number(qb, filter_items[4], qb->row + 1);
        if (row >= 0) {
            qb->row = row;
            qb->item = 0;
        }
        break;
    }
    }
}

static QB void nesting(query_builder *qb)
{
    int row = edit_line_number(qb, nest_items[qb->item], 0);
    if (row < 0) return;
    uint8_t *count = qb->item & 1 ? &qb->file.line[row].closes : &qb->file.line[row].opens;
    if (qb->item < 2 && *count < 3) ++*count;
    else if (qb->item >= 2 && *count) --*count;
    else qb->notice = "Parenthesis limit for this line.";
    qb->row = row;
}

static QB void shift_condition(query_builder *qb, int insert)
{
    int row = qb->row, n = qb->file.count;
    ibase_query_line *lines = qb->file.line;
    if (row >= n) return;
    if (insert) {
        if (n == IBASE_QUERY_LINES) {
            paint(qb, 22, 2, 0x0e, "The query table is full. Press any key to continue.", 76);
            (void)ibase_get_read_key(qb->pal);
            return;
        }
        for (int i = n; i > row; --i) lines[i] = lines[i - 1];
        rt_memset(&lines[row], 0, sizeof *lines);
        lines[row].op = UINT16_MAX;
        lines[row].connect = 1;
        ++qb->file.count;
    } else {
        for (int i = row; i + 1 < n; ++i) lines[i] = lines[i + 1];
        rt_memset(&lines[n - 1], 0, sizeof *lines);
        if (--qb->file.count && row >= qb->file.count) {
            --qb->row;
            lines[qb->row].connect = 0;
        }
    }
    qb->item = 0;
}

#define PREVIEW_WITH_CONDITIONS 8
#define PREVIEW_RECORD_ONLY 17

static QB void show_record(query_builder *qb, int first, int page)
{
    xb_ctx *ctx = xb_interp_ctx(qb->ip);
    char number[9];
    int area = qb->area, index = -1, ordinal = 0;
    int qualified = wa_fields_enabled(qb->env);
    int name_width = qualified ? 24 : 12;
    const dbf_field_t *field;
    dec_format((double)wa_recno(qb->env, qb->area), 8, 0, number);
    number[8] = 0;
    for (int i = 0; i < 25; ++i) paint(qb, i, 0, 7, "", 80);
    paint(qb, 0, 0, 0x1f, "  QUERY DESIGN  /  MATCHING RECORDS", 80);
    paint(qb, 2, 2, 7, "Record", 7);
    paint(qb, 2, 9, 0x0f, number, 8);
    while (ordinal < first + page &&
           (field = next_query_field(qb, &area, &index, 0)) != 0) {
        int i = ordinal++;
        if (i < first) continue;
        char value[64] = "";
        char name[IBASE_QUERY_NAME];
        xb_val v;
        qualified_field(qb, field, area, name, qualified);
        if (!wa_resolve(qb->env, name, (uint16_t)rt_strlen(name), &v)) {
            if (v.t == XB_C) {
                unsigned n = v.u.c.len < sizeof value - 1 ? v.u.c.len : sizeof value - 1;
                rt_memcpy(value, v.u.c.p, n);
                value[n] = 0;
            } else if (v.t == XB_N) {
                unsigned n = field->field_len < sizeof value - 1 ? field->field_len : sizeof value - 1;
                dec_format_display(v.u.n, (int)n, field->dec_count, value);
                value[n] = 0;
            } else if (v.t == XB_D) {
                unsigned n = rt_date_format(v.u.d, ctx->set_date_fmt, ctx->set_century, value, 0);
                value[n] = 0;
            } else if (v.t == XB_L) {
                rt_memcpy(value, v.u.l ? ".T." : ".F.", 4);
            } else if (v.t == XB_M) {
                rt_memcpy(value, "memo", 5);
            }
        }
        paint(qb, 5 + i - first, 3, 0x0f, name, name_width);
        paint(qb, 5 + i - first, 4 + name_width, 7, value, 73 - name_width);
    }
    if (page == PREVIEW_WITH_CONDITIONS) draw_conditions(qb, 14);
    paint(qb, 23, 2, 0x0b, "PgUp/PgDn page records   F1 toggles conditions   Esc returns", 76);
}

static QB int preview(query_builder *qb)
{
    char filter[IBASE_QUERY_FILTER], former[IBASE_QUERY_FILTER];
    uint32_t pos[WA_NAREAS];
    int eof[WA_NAREAS], bof[WA_NAREAS], first = 0, ec = 0, more, exit_key = 0;
    int page = PREVIEW_WITH_CONDITIONS;
    wa_env *env = qb->env;
    int area = qb->area;
    int fields;
    query_field(qb, -1, &fields, 0, 0);

    rt_memcpy(former, wa_filter_text(env, area), rt_strlen(wa_filter_text(env, area)) + 1);
    if (ibase_query_filter(qb->ip, &qb->file, filter) ||
        wa_set_filter(qb->ip, area, filter, &ec)) {
        qb->notice = "Cannot display using an invalid filter.";
        return 0;
    }
    for (int a = 1; a <= WA_NAREAS; ++a) {
        pos[a - 1] = wa_recno(env, a);
        eof[a - 1] = wa_eof(env, a);
        bof[a - 1] = wa_bof(env, a);
    }
    more = wa_nav_go_top(env, area) == 0 && !wa_eof(env, area);
    if (!more) qb->notice = wa_nrec(env, area) ? "No matching records." : "Empty database file.";
    while (more) {
        int step = 0, key;
        uint32_t previous = wa_recno(env, area);
        show_record(qb, first, page);
        key = ibase_get_read_key(qb->pal);
        if (key == IBASE_KEY_PGDN) {
            if (first + page < fields) first += page;
            else step = 1;
        } else if (key == IBASE_KEY_PGUP) {
            if (first) first -= page;
            else step = -1;
        } else if (key == IBASE_KEY_F1) {
            page = page == PREVIEW_WITH_CONDITIONS ? PREVIEW_RECORD_ONLY : PREVIEW_WITH_CONDITIONS;
            first = 0;
        } else if (key == IBASE_KEY_LEFT || key == IBASE_KEY_RIGHT) {
            exit_key = key;
            break;
        } else if (key == IBASE_KEY_ESC || key < 0) break;
        if (step) {
            if (wa_nav_skip(env, area, step) || wa_eof(env, area) || wa_bof(env, area))
                (void)wa_nav_goto(env, area, previous);
            else if (step > 0) first = 0;
            else first = fields ? (fields - 1) / page * page : 0;
        }
    }
    wa_restore_filter(env, area, former);
    /* Restore parents before their descendants so a relation does not
     * replace a child cursor just restored. The relation graph is acyclic. */
    for (int pass = 0; pass < WA_NAREAS; ++pass) {
        for (int a = 1; a <= WA_NAREAS; ++a) {
            if (!pos[a - 1]) continue;
            uint32_t rec = pos[a - 1];
            if (rec <= wa_nrec(env, a) && wa_recno(env, a) != rec)
                (void)wa_nav_goto(env, a, rec);
        }
    }
    for (int a = 1; a <= WA_NAREAS; ++a) {
        wa_nav_set_eof(env, a, eof[a - 1]);
        wa_nav_set_bof(env, a, bof[a - 1]);
    }
    return exit_key;
}

static QB int confirm(query_builder *qb, const char *question)
{
    int key;
    paint(qb, 22, 2, 0x70, question, 76);
    do key = ibase_get_read_key(qb->pal);
    while (key >= 0 && key != IBASE_KEY_ESC && key != 'y' && key != 'Y' &&
           key != 'n' && key != 'N' && key != IBASE_KEY_ENTER);
    return key == 'y' || key == 'Y';
}

static QB int save_query(query_builder *qb, int *ec)
{
    char filter[IBASE_QUERY_FILTER], former[IBASE_QUERY_FILTER];
    const char *active = wa_filter_text(qb->env, qb->area);
    if (ibase_query_filter(qb->ip, &qb->file, filter)) {
        qb->notice = "Cannot save an invalid filter.";
        return 0;
    }
    rt_memcpy(former, active, rt_strlen(active) + 1);
    if (wa_set_filter(qb->ip, qb->area, filter, ec)) {
        if (*ec == 43) return -1;
        *ec = 0;
        qb->notice = "Cannot save an invalid filter.";
        return 0;
    }
    *ec = ibase_query_write(qb->ip, qb->path, &qb->file);
    if (*ec) {
        (void)wa_restore_filter(qb->env, qb->area, former);
        return -1;
    }
    return 1;
}

static QB int build_query(int modify, xb_interp *ip, const char *path, int *ec)
{
    query_builder qb;
    int rc = 0;
    xb_ctx *ctx = xb_interp_ctx(ip);

    rt_memset(&qb, 0, sizeof qb);
    qb.ip = ip;
    qb.pal = xb_interp_pal(ip);
    qb.env = xb_interp_env(ip);
    qb.path = path;
    qb.area = wa_selected(qb.env);
    qb.modify = modify;
    qb.help = !ctx->menu_off;
    /* Genuine III+ opens an existing query under either verb, even under
     * SAFETY ON. A missing file starts with an empty condition table. */
    *ec = ibase_query_read(qb.pal, path, &qb.file);
    if (*ec && *ec != 1) return -INTERP_ERR_EVAL;
    *ec = 0;
    for (;;) {
        int n, key;
        const char *const *labels = items(&qb, &n);
        frame(&qb);
        for (int i = 0; i < n; ++i) {
            int attr = i == qb.item ? 0x70 : 7;
            if (qb.menu == 0 && !filter_item_available(&qb, i)) attr = 8;
            paint(&qb, 15 + i, 3, attr, labels[i], 45);
        }
        qb.pal->paint(qb.pal, (uint8_t)(15 + qb.item), 2, "", 0);
        key = ibase_get_read_key(qb.pal);
        qb.notice = 0;
        if (key < 0) break;
        if (key == IBASE_KEY_LEFT || key == IBASE_KEY_RIGHT) {
            qb.menu = (qb.menu + (key == IBASE_KEY_LEFT ? 3 : 1)) % 4;
            qb.item = 0;
        } else if (key == IBASE_KEY_UP || key == IBASE_KEY_DOWN) {
            int step = key == IBASE_KEY_UP ? n - 1 : 1;
            do qb.item = (qb.item + step) % n;
            while (qb.menu == 0 && !filter_item_available(&qb, qb.item));
        } else if (key == IBASE_KEY_HOME || key == IBASE_KEY_END ||
                   key == IBASE_KEY_PGUP || key == IBASE_KEY_PGDN) {
            qb.item = key == IBASE_KEY_HOME || key == IBASE_KEY_PGUP ? 0 : n - 1;
        } else if (key == IBASE_KEY_F1) {
            qb.help = !qb.help;
            ctx->menu_off = !qb.help;
        }
        else if (key == IBASE_KEY_ESC) {
            if (confirm(&qb, "Abandon changes to this query? [Y/N]")) break;
        } else if (key == 14 || key == 21) {
            shift_condition(&qb, key == 14);
        } else if (key == IBASE_KEY_ENTER) {
            if (qb.menu == 0) select_filter_item(&qb);
            else if (qb.menu == 1) nesting(&qb);
            else if (qb.menu == 2) {
                int leave = preview(&qb);
                if (leave) {
                    qb.menu = leave == IBASE_KEY_LEFT ? 1 : 3;
                    qb.item = 0;
                }
            }
            else if (qb.item == 1) break;
            else if ((rc = save_query(&qb, ec)) != 0) break;
        }
    }

    for (int row = 0; row < 25; ++row) paint(&qb, row, 0, 7, "", 80);
    qb.pal->paint(qb.pal, 0, 0, "", 0);
    ctx->screen_row = ctx->screen_col = 0;
    ctx->screen_cleared = 1;
    ibase_status_repaint(ip);
    return rc < 0 ? -INTERP_ERR_EVAL : CMD_OK;
}
IBASE_OVL_HEADER(query_builder, IBASE_OVL_QUERY_BUILDER, build_query);

int ibase_query_builder(xb_interp *ip, const char *args, int modify, int *ec)
{
    char path[IBASE_QUERY_NAME], name[IBASE_QUERY_NAME];
    ibase_pal_t *pal = xb_interp_pal(ip);
    int rc = xb_interp_ensure_table(ip, ec);
    if (rc <= 0) return rc;
    if (!pal->paint || !pal->set_attr || !pal->conin_char) {
        *ec = 16;
        return -INTERP_ERR_EVAL;
    }
    if (!*args) {
        const char *prompt = "\r\nEnter Query file name: ";
        xb_interp_output(ip, prompt, rt_strlen(prompt));
        if (xb_interp_read_line(ip, name, sizeof name) <= 0) return CMD_OK;
        args = name;
    }
    *ec = ibase_query_name(args, path);
    if (*ec) return -INTERP_ERR_EVAL;
    return IBASE_OVL_CALL(IBASE_OVL_QUERY_BUILDER, build_query, modify, ip, path, ec);
}

static int query_builder_hook(void *user, xb_interp *ip, const char *verb,
                              const char *args, int *ec)
{
    int k = rt_kw_index(verb, "CREATE\0MODIFY\0");
    int n = 0;
    (void)user;
    if (k < 0 || rt_kw_word(args, "QUERY\0", &n) != 0) return CMD_UNKNOWN;
    args += n;
    while (*args == ' ' || *args == '\t') ++args;
    return ibase_query_builder(ip, args, k, ec);
}

int query_builder_register(xb_interp *ip)
{
    return xb_interp_add_cmd_hook(ip, query_builder_hook, 0);
}
