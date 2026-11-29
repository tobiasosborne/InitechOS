/* List Files specifications, WordPerfect 5.1 Reference pp. 346-352 and
 * the phase 4 APPS captures. Included after lf_open in the editing face. */

static uint32_t lf_parent_len(const char *dir, uint32_t n)
{
    uint32_t root = n >= 3u && dir[1] == ':' ? 3u : 0u;
    if (n > root) {
        n--;
        while (n > root && dir[n - 1u] != '\\') n--;
    }
    return n;
}

static int lf_separator(char c) { return c == '\\' || c == '/'; }

/* Canonical DOS 8.3 components, with wildcards allowed in the leaf.
 * Canonical directory paths also feed Move's same-file checks. */
static int lf_parse_query(char *path)
{
    const char *p = g_name;
    uint32_t n = 0;
    if (p[0] && p[1] == ':') {
        char drive = upper(p[0]);
        if (drive < 'A' || drive > 'Z') return 0;
        if (drive != g_session_drive) {
            path[0] = drive; path[1] = ':'; path[2] = '\\'; n = 3;
        }
        p += 2;
    }
    while (lf_separator(*p)) p++;
    while (*p) {
        const char *end = p;
        uint32_t base = 0, ext = 0;
        int dot = 0;
        while (*end && !lf_separator(*end)) end++;
        if (p[0] == '.' && end == p + 2 && p[1] == '.') {
            n = lf_parent_len(path, n);
        } else if (!(p[0] == '.' && end == p + 1)) {
            for (; p < end; p++) {
                char c = upper(*p);
                if (c == '.' && !dot) dot = 1;
                else {
                    /* WP5.1 DOS filenames (p. 154), including BUDGET$1.TXT. */
                    if (!name_character(c) && c != '$' && !(!*end && (c == '*' || c == '?'))) return 0;
                    if (dot) ext++; else base++;
                }
                if (n + 1u >= TBX_FILE_PATH_MAX) return 0;
                path[n++] = c;
            }
            if (!base || base > 8u || ext > 3u) return 0;
            if (*end) {
                if (dot && !ext) n--;   /* DOS aliases NAME. to NAME */
                if (n + 1u >= TBX_FILE_PATH_MAX) return 0;
                path[n++] = '\\';
            }
        }
        p = end;
        while (lf_separator(*p)) p++;
    }
    path[n] = 0;
    return 1;
}

/* An existing directory implies *.*. A file mask with no extension uses
 * any extension, unless the user typed a terminating dot. */
static void lf_open_query(void)
{
    static char path[TBX_FILE_PATH_MAX];
    static uint8_t rec[TBX_FIND_REC_BYTES];
    char dir[TBX_FILE_PATH_MAX], mask[13];
    if (!lf_parse_query(path)) goto invalid;
    uint32_t n = slen(path);
    if (!n || path[n - 1u] == '\\') {
        scopy(dir, path);
        scopy(mask, IW_LF_ALL);
    } else {
        uint32_t start = n;
        int wildcard = 0, extension = 0;
        while (start && path[start - 1u] != '\\') start--;
        for (uint32_t i = start; i < n; i++) {
            if (path[i] == '*' || path[i] == '?') wildcard = 1;
            if (path[i] == '.') extension = 1;
        }
        int32_t hit = wildcard ? 0 : tbx_file_find(path, IW_LF_FIND_ATTR, rec, 1u);
        if (hit < 0) goto invalid;
        if (hit && (rec[TBX_FIND_REC_ATTR_OFF] & IW_LF_ATTR_DIR)) {
            if (path[n - 1u] == '.') path[n - 1u] = 0;
            if (!lf_cat(dir, path, "\\")) goto invalid;
            scopy(mask, IW_LF_ALL);
        } else {
            scopy(mask, path + start);
            if (!extension) scopy(mask + n - start, ".*");
            path[start] = 0;
            scopy(dir, path);
        }
    }
    int32_t rc = lf_open(dir, mask, 0u);
    if (rc != TBX_ERR_DOS(3) && rc != TBX_ERR_DOS(15)) return;
invalid:
    /* WP5.1 review retrybad: the next key edits the document. This is
     * a status notice, so the error cannot consume that key. */
    g_mode = M_EDIT;
    g_status_notice = "ERROR: Invalid drive/path specification";
}
