/* The III+ 1.1 .QRY record framing is pinned by the sample NOTPAID.QRY
 * and by the files written by CREATE/MODIFY QUERY in the capture suite. */
#include "ibase/query_file.h"
#include "ibase/rt.h"
#include "ibase/interp.h"

#define QRY_VERSION 3
#define QRY_MAX_BYTES (2 + IBASE_QUERY_LINES * (6 + IBASE_QUERY_NAME + IBASE_QUERY_EXPRESSION))

int ibase_query_name(const char *arg, char name[IBASE_QUERY_NAME])
{
    unsigned n = 0;
    int dot = 0;
    char quote = (*arg == '\'' || *arg == '"') ? *arg++ : 0;

    while (*arg && (quote ? *arg != quote : *arg != ' ' && *arg != '\t')) {
        char c = *arg++;
        if (n == IBASE_QUERY_NAME - 1) return 10;
        name[n++] = c;
        if (c == ':' || c == '\\' || c == '/') dot = 0;
        else if (c == '.') dot = 1;
    }
    if (!n || (quote && *arg++ != quote)) return 10;
    while (*arg == ' ' || *arg == '\t') ++arg;
    if (*arg) return 36;
    name[n] = 0;
    if (name[0] == '?' && n == 1) return 122;
    if (!dot) {
        if (n + sizeof ".QRY" > IBASE_QUERY_NAME) return 10;
        rt_memcpy(name + n, ".QRY", sizeof ".QRY");
    }
    return 0;
}

static const uint8_t *query_string(const uint8_t *p, const uint8_t *end,
                                   char *out, unsigned cap)
{
    const uint8_t *s = p;
    while (p < end && *p) ++p;
    if (p == end || p == s || (unsigned)(p - s) >= cap) return 0;
    rt_memcpy(out, s, (unsigned)(p - s) + 1);
    return p + 1;
}

int ibase_query_read(ibase_pal_t *pal, const char *name, ibase_query_file *query)
{
    uint8_t bytes[QRY_MAX_BYTES];
    const uint8_t *p, *end;
    int n, closed;
    pal_fd fd = pal->open(pal, name, PAL_RD);
    if (fd < 0) return fd == -PAL_ENOENT ? 1 : 29;
    n = pal->read(pal, fd, bytes, sizeof bytes);
    closed = pal->close(pal, fd);
    if (n < 0 || closed) return 29;
    if (n < 10 || n >= (int)sizeof bytes || bytes[0] != QRY_VERSION) return 134;
    p = bytes + 1;
    end = bytes + n - 1;
    if ((*p & 0xf0) != 0x30 || (*p & 15) > IBASE_QUERY_LINES) return 134;
    rt_memset(query, 0, sizeof *query);
    while (p < end) {
        ibase_query_line *line;
        const uint8_t *next;
        unsigned length;
        if (end - p < 9 || query->count == IBASE_QUERY_LINES) return 134;
        length = p[1] | (unsigned)p[2] << 8;
        if (length < 9 || length > (unsigned)(end - p)) return 134;
        next = p + length;
        line = &query->line[query->count++];
        p = query_string(p + 3, next, line->field, sizeof line->field);
        if (!p || next - p < 4) return 134;
        line->op = (uint16_t)(p[0] | (unsigned)p[1] << 8);
        p = query_string(p + 2, next, line->expression, sizeof line->expression);
        if (p != next) return 134;
        /* Genuine nested saves put the opening and closing parentheses
         * in the high nibble of the byte after the clause. Its low nibble
         * links this condition to the next. The very first flag counts rows. */
        line->opens = *next >> 6;
        line->closes = (*next >> 4) & 3;
        line->connect = *next & 15;
        if (next == end ? line->connect != 0 :
            (line->connect == 0 || line->connect > 4)) return 134;
    }
    return query->count == (bytes[1] & 15) ? 0 : 134;
}

typedef struct {
    char *text;
    unsigned left;
} query_expression;

static int query_put(query_expression *out, const char *part)
{
    unsigned n = rt_strlen(part);
    if (n >= out->left) return 143;
    rt_memcpy(out->text, part, n + 1);
    out->text += n;
    out->left -= n;
    return 0;
}

static int query_operand(query_expression *out, const char *prefix,
                         const char *operand, const char *suffix)
{
    return query_put(out, prefix) || query_put(out, operand) || query_put(out, suffix);
}

static int query_condition(query_expression *out, const ibase_query_line *line, int type)
{
    static const char *const numeric[] = { "=", ">", ">=", "<", "<=", "<>" };
    static const char *const lexical[] = { "=", "<>", ">", ">=", "<", "<=" };
    unsigned op = line->op;
    const char *field = line->field, *expr = line->expression, *cmp;

    if (type == XB_L) {
        if (rt_kw_index(expr, "TRUE\0FALSE\0") < 0 || op > 1) return 143;
        /* The two logical menu choices are True and False. The file's
         * operator ordinal is authoritative, as on genuine NOTPAID.QRY. */
        return query_operand(out, op == 0 ? "" : ".NOT. ", field, "") ? 143 : 0;
    }
    if (type == XB_C) {
        if (op > 13) return 143;
        if (op >= 2 && op <= 5) {
            const char *end = op < 4 ? "LEFT(" : "RIGHT(";
            cmp = (op & 1) ? "<>" : "=";
            return query_operand(out, end, "RTRIM(", "") ||
                   query_operand(out, "", field, "),LEN(") ||
                   query_operand(out, "", expr, "))") ||
                   query_operand(out, cmp, expr, "") ? 143 : 0;
        }
        if (op >= 6 && op <= 9) {
            const char *left = op < 8 ? expr : field;
            const char *right = op < 8 ? field : expr;
            return query_operand(out, (op & 1) ? ".NOT.(" : "(", left, "$") ||
                   query_operand(out, "", right, ")") ? 143 : 0;
        }
        cmp = lexical[op < 2 ? op : op - 8];
    } else {
        if ((type != XB_N && type != XB_D) || op > 5) return 143;
        cmp = numeric[op];
    }
    return query_operand(out, "", field, cmp) || query_put(out, expr) ? 143 : 0;
}

int ibase_query_filter(xb_interp *ip, const ibase_query_file *query,
                       char text[IBASE_QUERY_FILTER])
{
    static const char *const links[] = { "", " .AND. ", " .OR. ",
        " .AND. .NOT. ", " .OR. .NOT. " };
    wa_env *env = xb_interp_env(ip);
    query_expression out = {text, IBASE_QUERY_FILTER};
    int depth = 0;

    text[0] = 0;
    if (query->count < 1 || query->count > IBASE_QUERY_LINES) return 134;
    for (int i = 0; i < query->count; ++i) {
        const ibase_query_line *line = &query->line[i];
        xb_val field, expr;
        unsigned len = rt_strlen(line->field);
        if (!len || !line->expression[0] ||
            wa_resolve(env, line->field, (uint16_t)len, &field)) return 143;
        if (field.t != XB_L &&
            (xb_interp_eval_str(ip, line->expression, rt_strlen(line->expression),
                                &expr, 0) || expr.t != field.t)) return 143;
        depth += line->opens;
        for (int j = 0; j < line->opens; ++j)
            if (query_put(&out, "(")) return 143;
        if (query_condition(&out, line, field.t)) return 143;
        depth -= line->closes;
        if (depth < 0 || line->connect > 4 || !!line->connect != (i < query->count - 1)) return 143;
        for (int j = 0; j < line->closes; ++j)
            if (query_put(&out, ")")) return 143;
        if (query_put(&out, links[line->connect])) return 143;
    }
    return depth ? 143 : 0;
}
