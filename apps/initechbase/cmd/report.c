/*
 * os/ibase/cmd/report.c -- IBASE REPORT FORM renderer (bead initech-airx, B78).
 *
 * THE ARTIFACT (CLAUDE.md CLAUDE.md, The constitution): freestanding C, <stdint.h> + ibase/ headers
 * only, all OS contact through the PAL, static storage only, ASCII (CLAUDE.md, The constitution).
 *
 *   REPORT FORM <file> [<scope>] [FOR <c>] [WHILE <c>] [PLAIN]
 *               [HEADING <expC>] [NOEJECT] [TO FILE <file>] [SUMMARY]
 *
 * Ref (CLAUDE.md, The constitution):
 *   - Using dBase III Plus.pdf U5-177/U5-178 (REPORT syntax and options);
 *     U7-8 group-expression types; U7-16 #126; U7-17 Report file invalid.
 *   - ../dbase3-decomp/specs/file-formats/frm.md Sec 2-5, 7 (the 1990-byte
 *     .frm: header tables, heap, 12-byte columns at 0x68C, footer at 0x7B6)
 *     and specs/reports-labels/report-form-generator.md Sec 3.5 (option byte).
 *   - ../dbase3-decomp/re/mint-results-004.md: real DBASE.EXE 1.1 REPORT FORM
 *     text minted under dosbox-x. Every layout and paging rule below is read
 *     off those bytes [verified: mint 004] unless tagged [inferred]:
 *       stream   : each line is CR LF + text; an eject is CR FF; the report
 *                  ends CR LF; TO FILE closes with ^Z. The console shows the
 *                  same stream without the FF (screenshots R4S1..R4S3).
 *       page hdr : lm + "Page No." + STR(page,6) [+ HEADING]; lm + date;
 *                  ';'-split title lines at lm+(U-len)/2, U = pw-lm-rm;
 *                  blank; column-heading band; blank; blank. PLAIN prints
 *                  title + band on page 1 only, no page/date lines.
 *       HEADING  : split on ';' and wrapped like a C cell to U-32 columns
 *                  [inferred: the one wrap golden allows U-32..U-27], each
 *                  piece at lm+(U-len)/2-1; an empty HEADING prints nothing.
 *       columns  : start lm, one blank between columns; C/D/L text left, N
 *                  via dec_format(width,dec); numeric headings right-aligned;
 *                  C values right-trimmed, split on ';', word-wrapped (break
 *                  after the last blank inside the width, else hard cut).
 *                  A line pads only up to each column that has text on it;
 *                  heading lines are top-aligned [inferred].
 *       groups   : lm-1 + "** " heading " " value; subgroup "* "; no blank
 *                  before the report's first group header.
 *       totals   : lm-1 + "* Subsubtotal *" / "** Subtotal **" /
 *                  "*** Total ***", then the sums under the totalled columns;
 *                  the end bands print even when no record was selected.
 *       scope    : default ALL (GO TOP); WHILE alone implies REST; NEXT n
 *                  leaves the pointer ON record n; counts are literals, as
 *                  in LIST.
 *       paging   : before each processed record eject when L >= lpp; a unit
 *                  of n lines (subtotal, total, group header) ejects when
 *                  L + n + 1 > lpp, a two-level group header counting n = 5;
 *                  a header placed after its own eject drops its blank; a
 *                  record's wrapped lines are never split. Fitted exactly on
 *                  83 lpp-sweep goldens; 111 goldens in all (mint 004).
 *       carry    : real III+ continues the SET ALTERNATE line count into a
 *                  report without an initial eject; IBASE has no ALTERNATE,
 *                  so a report starts at line 0 (the alternate-free goldens).
 *   Refused LOUD, never guessed: TO PRINT (#126, InitechOS has no printer),
 *   the ? picklist and unknown clauses (#36), .frm double-space / summary /
 *   eject flags and option bits 1-2 that no golden shows (#50), memo values
 *   (#34), N/L/M group expressions and non-numeric totals (#9).
 */

#include <stdint.h>

#include "ibase/interp.h"
#include "ibase/workarea.h"
#include "ibase/nav.h"
#include "ibase/eval.h"
#include "ibase/value.h"
#include "ibase/rt.h"
#include "ibase/pal.h"
#include "ibase/file_write.h"
#include "ibase/ovl.h"

/* query.c engine helpers (expression evaluation + value display text). */
extern void q_render_val(char *buf, uint32_t *pos, uint32_t cap,
                         const xb_val *v, const xb_ctx *ctx, int dotted);

#define RP_FRM   1990    /* frm.md Sec 1: fixed record size */
#define RP_COLS  24      /* (0x7B6 - 0x68C) / 12 */
#define RP_LINE  512
#define RP_POOL  1024    /* one record's cell text */
#define RP_TXT   256

typedef struct {
    const char *expr, *head;
    int w, dec, start, off, len, tot, num;
} rp_col;

static struct {
    xb_interp *ip;
    ibase_pal_t *pal;
    pal_fd fd;
    ibase_file_write output;
    int ncol, nlev, plain, summary, nto, err;
    int lpp, lm, U, L, page, pos, gvn[2];
    const char *title, *gx[2], *gh[2];
    rp_col col[RP_COLS];
    double acc[3][RP_COLS];
    uint8_t frm[RP_FRM];
    char line[RP_LINE], pool[RP_POOL], gv[2][RP_TXT], hd[RP_TXT], fn[RP_TXT];
} R;

static IBASE_OVL_TEXT(report) int rp_u16(int o) { return R.frm[o] | (R.frm[o + 1] << 8); }
/* Shared III+ keyword policy; length is the typed spelling, not the canon. */
static int rp_word(const char *s, const char *w)
{
    return rt_kw_match(s, w);
}

/* ---- sinks: the TO FILE handle gets every byte, the console no FF ---- */
static IBASE_OVL_TEXT(report) void rp_raw(const char *s, int n)
{
    int i;
    if (R.fd >= 0 && R.pal->write(R.pal, R.fd, s, (uint32_t)n) != n) R.err = 29;
    for (i = 0; i < n && s[i] != '\f'; i++) ;
    xb_interp_output(R.ip, s, (uint32_t)i);
    if (i + 1 < n) xb_interp_output(R.ip, s + i + 1, (uint32_t)(n - i - 1));
}
static IBASE_OVL_TEXT(report) void rp_str(const char *s, int n) { while (n-- > 0 && R.pos < RP_LINE) R.line[R.pos++] = *s++; }
static IBASE_OVL_TEXT(report) void rp_to(int c) { while (R.pos < c && R.pos < RP_LINE) R.line[R.pos++] = ' '; }
static IBASE_OVL_TEXT(report) void rp_out(void)
{
    rp_raw("\r\n", 2);
    rp_raw(R.line, R.pos);
    R.pos = 0;
    R.L++;
}

/* Next wrapped piece of s[0..n) for width w: returns its print length; *adv
 * = bytes consumed (a ';' is consumed, not printed). [verified: R4DT] */
static IBASE_OVL_TEXT(report) int rp_seg(const char *s, int n, int w, int *adv)
{
    int i = 0, k;
    while (i < n && s[i] != ';') i++;
    if (i <= w) { *adv = i + (i < n); return i; }
    for (k = w; k && s[k - 1] != ' '; k--) ;
    *adv = k ? k : w;
    return *adv;
}
static IBASE_OVL_TEXT(report) int rp_center(int len) { return R.lm + (len < R.U ? (R.U - len) / 2 : 0); }
/* i-th ';' piece of s (NULL when absent); *n its length. */
static IBASE_OVL_TEXT(report) const char *rp_piece(const char *s, int i, int *n)
{
    while (i--) { while (*s && *s != ';') s++; if (!*s) return 0; s++; }
    for (*n = 0; s[*n] && s[*n] != ';'; ++*n) ;
    return s;
}

static IBASE_OVL_TEXT(report) void rp_header(void)
{
    const char *s;
    int i, n, a, k, c;
    if (!R.plain) {
        char t[16];
        uint32_t p = 0;
        xb_val d = xb_d(xb_interp_ctx(R.ip)->ctx_today);
        rp_to(R.lm); rp_str("Page No.     ", 13);
        for (k = R.page, i = 0; k; k /= 10) t[i++] = (char)('0' + k % 10);
        R.pos -= i - 1;                       /* STR(page,6) right-aligned */
        while (i) R.line[R.pos++] = t[--i];
        for (s = R.hd, n = rt_strlen(s), i = 0; n; s += a, n -= a) {
            k = rp_seg(s, n, R.U > 33 ? R.U - 32 : 1, &a);
            if (i++) rp_out();
            rp_to(rp_center(k) - 1);
            rp_str(s, k);
        }
        rp_out();
        rp_to(R.lm);
        q_render_val(t, &p, sizeof t, &d, xb_interp_ctx(R.ip), 0);
        rp_str(t, (int)p);
        rp_out();
    }
    if (R.plain && R.page > 1) return;
    for (i = 0; (s = rp_piece(R.title, i, &n)) != 0; i++) { rp_to(rp_center(n)); rp_str(s, n); rp_out(); }
    rp_out();
    for (i = 0;; i++) {                       /* the column-heading band */
        a = 0;
        for (c = 0; c < R.ncol; c++) {
            rp_col *q = &R.col[c];
            if (!(s = rp_piece(q->head, i, &n))) continue;
            a = 1;
            rp_to(q->start + ((q->num && n < q->w) ? q->w - n : 0));
            rp_str(s, n);
        }
        if (!a) break;
        rp_out();
    }
    rp_out(); rp_out();
}

static IBASE_OVL_TEXT(report) void rp_eject(void)
{
    rp_raw("\r\f", 2);
    R.L = 0; R.page++;
    rp_header();
}
/* A unit of n lines needs n+1 lines left. [verified: 83 lpp sweeps] */
static IBASE_OVL_TEXT(report) int rp_need(int n)
{
    if (R.L + n + 1 > R.lpp) { rp_eject(); return 1; }
    return 0;
}
static IBASE_OVL_TEXT(report) void rp_label(const char *s)
{
    rp_to(R.lm - 1);
    rp_str(s, rt_strlen(s));
}
/* Subtotal / total band for level k (0 group, 1 subgroup, 2 grand). */
static IBASE_OVL_TEXT(report) void rp_total(int k)
{
    static const char *const lab[3] = { "** Subtotal **", "* Subsubtotal *", "*** Total ***" };
    int c;
    char t[RP_TXT];
    if (!R.nto) return;
    rp_need(2);
    rp_label(lab[k]); rp_out();
    for (c = 0; c < R.ncol; c++) {
        rp_col *q = &R.col[c];
        if (!q->tot) continue;
        rp_to(q->start);
        dec_format(R.acc[k][c], q->w, q->dec, t);
        rp_str(t, q->w);
        if (k < 2) R.acc[k][c] = 0.0;
    }
    rp_out();
}

/* Display text of v at dst[*p]; C right-trimmed when trim. 0 or catalog code. */
static IBASE_OVL_TEXT(report) int rp_text(const xb_val *v, char *dst, uint32_t *p, uint32_t cap, int trim)
{
    uint32_t s = *p;
    if (v->t == XB_M) return 34;
    q_render_val(dst, p, cap, v, xb_interp_ctx(R.ip), 1);
    if (*p >= cap) return 43;
    while (trim && v->t == XB_C && *p > s && dst[*p - 1] == ' ') (*p)--;
    return 0;
}

static IBASE_OVL_TEXT(report) int rp_record(int first, int *ec)
{
    char tmp[2][RP_TXT];
    uint32_t tn[2], p = 0;
    int i, c, k, more, ch[2] = { 0, 0 };
    xb_val v;
    if (R.L >= R.lpp) rp_eject();
    for (k = 0; k < R.nlev; k++) {
        tn[k] = 0;
        if (xb_interp_eval(R.ip, R.gx[k], &v, ec)) return -1;
        if (v.t != XB_C && v.t != XB_D) { *ec = 9; return -1; }   /* U7-8 */
        if ((*ec = rp_text(&v, tmp[k], &tn[k], RP_TXT, 0)) != 0) return -1;
        ch[k] = first || (k && ch[0]) || (int)tn[k] != R.gvn[k] || rt_memcmp(tmp[k], R.gv[k], tn[k]);
    }
    if (!first) {
        if (R.nlev > 1 && ch[1]) rp_total(1);
        if (R.nlev && ch[0]) rp_total(0);
    }
    for (k = 0; k < R.nlev; k++) {
        if (!ch[k]) continue;
        rt_memcpy(R.gv[k], tmp[k], tn[k]); R.gvn[k] = (int)tn[k];
        /* A subgroup header right under its group header keeps its blank. */
        if ((k && ch[0]) || !(rp_need(k || R.nlev < 2 ? 2 : 5) || first)) rp_out();
        rp_label(k ? "* " : "** ");
        rp_str(R.gh[k], rt_strlen(R.gh[k])); rp_str(" ", 1);
        rp_str(tmp[k], (int)tn[k]); rp_out();
    }
    for (c = 0; c < R.ncol; c++) {            /* evaluate every cell */
        rp_col *q = &R.col[c];
        if (xb_interp_eval(R.ip, q->expr, &v, ec)) return -1;
        q->off = (int)p;
        if (v.t == XB_N) {
            if (p + (uint32_t)q->w >= RP_POOL) { *ec = 43; return -1; }
            dec_format(v.u.n, q->w, q->dec, R.pool + p);
            p += (uint32_t)q->w;
            for (k = 0; q->tot && k < 3; k++) R.acc[k][c] += v.u.n;
        } else {
            if (q->tot) { *ec = 9; return -1; }
            if ((*ec = rp_text(&v, R.pool, &p, RP_POOL, 1)) != 0) return -1;
        }
        q->len = (int)p - q->off;
    }
    for (i = 0; !R.summary; i++) {            /* the record's row lines */
        more = 0;
        for (c = 0; c < R.ncol; c++) {
            rp_col *q = &R.col[c];
            int a, n;
            if (i && !q->len) continue;
            n = rp_seg(R.pool + q->off, q->len, q->w, &a);
            rp_to(q->start
                  );
            rp_str(R.pool + q->off, n);
            q->off += a; q->len -= a;
            more |= q->len;
        }
        rp_out();
        if (!more) break;
    }
    return 0;
}

/* name (+ ext when the last path part has none) into R.fn; 0 or 10. */
static IBASE_OVL_TEXT(report) int rp_name(const char *name, const char *ext)
{
    int n = rt_strlen(name), i, dot = 0;
    if (!n || n + 5 > RP_TXT) return 10;
    rt_memcpy(R.fn, name, (uint32_t)n + 1u);
    for (i = 0; i < n; i++) dot = name[i] == '.' ? 1 : (name[i] == '\\' || name[i] == ':') ? 0 : dot;
    if (!dot) rt_memcpy(R.fn + n, ext, 5u);
    return 0;
}

/* Load + validate the .frm (frm.md Sec 7). 0 or a catalog code. */
static IBASE_OVL_TEXT(report) int rp_load(void)
{
    const char *str[54];
    int i, x, tot, nz = 0, sum = 0, nstr;
    pal_fd fd = R.pal->open(R.pal, R.fn, PAL_RD);
    if (fd < 0) return fd == -PAL_ENOENT ? 1 : 29;
    i = R.pal->read(R.pal, fd, R.frm, RP_FRM);
    if (i == RP_FRM && R.pal->read(R.pal, fd, R.fn, 1u) != 0) i = -1;   /* longer */
    if(R.pal->close(R.pal,fd))return 29;
    tot = rp_u16(2);
    if (i != RP_FRM || rp_u16(0) != 2 || rp_u16(0x7C4) != 2 || tot > 0x68C - 0xE0) return 50;
    for (i = 0; i < 55; i++) { x = rp_u16(4 + 2 * i); sum += x; nz += x != 0; }
    nstr = nz - 1;
    R.ncol = rp_u16(0x7BE);
    R.nlev = nstr / 2 - R.ncol;
    if (sum != tot || !rp_u16(4) || (nstr & 1) || R.ncol < 1 || R.ncol > RP_COLS || R.nlev < 0 || R.nlev > 2) return 50;
    for (i = 0; i <= nstr; i++) {             /* entry 0 = title at heap 0 */
        int off = i ? rp_u16(0x72 + 2 * i) : 0, len = rp_u16(4 + 2 * i);
        if (!len || off + len > tot || R.frm[0xE0 + off + len - 1]) return 50;
        str[i ? i - 1 : 0] = (const char *)R.frm + 0xE0 + off;
        if (!i) R.title = str[0];
    }
    for (i = 0; i < R.nlev; i++) { R.gx[i] = str[2 * i]; R.gh[i] = str[2 * i + 1]; }
    R.lpp = rp_u16(0x7B8); R.lm = rp_u16(0x7BA);
    R.U = rp_u16(0x7B6) - R.lm - rp_u16(0x7BC);
    /* .frm options no golden shows are refused, never guessed. */
    if (R.frm[0x7C0] != 'N' || R.frm[0x7C1] != 'N' || R.frm[0x7C2] != 'N' || (R.frm[0x7C3] & 6) || R.U < 0) return 50;
    x = R.lm;
    R.nto = 0;
    for (i = 0; i < R.ncol; i++) {
        int o = 0x68C + 12 * i, e = rp_u16(o + 8), h = rp_u16(o + 10);
        rp_col *q = &R.col[i];
        q->w = rp_u16(o); q->dec = rp_u16(o + 6);
        q->tot = R.frm[o + 5] == 'Y';
        if (e < 1 || h < 1 || e > nstr || h > nstr || q->w < 1 || q->w > 250 || q->dec > 15 || (!q->tot && R.frm[o + 5] != 'N')) return 50;
        R.nto += q->tot;
        q->expr = str[e - 1]; q->head = str[h - 1];
        q->start = x; x += q->w + 1;
        if (x >= RP_LINE) return 50;
    }
    return 0;
}

/* ---- clause parsing (U5-177 syntax) ---- */
enum { K_FOR, K_WHILE, K_HEADING, K_TO, K_NEXT, K_RECORD, K_PLAIN, K_NOEJECT, K_SUMMARY, K_ALL, K_REST, K_N };
static const char *const g_kw[K_N] = { "FOR", "WHILE", "HEADING", "TO", "NEXT", "RECORD", "PLAIN", "NOEJECT", "SUMMARY", "ALL", "REST" };

static IBASE_OVL_TEXT(report) int rp_cond(const char *c, int *ec)    /* 1 true, 0 false, -1 fault */
{
    xb_val v;
    if (!c) return 1;
    if (xb_interp_eval(R.ip, c, &v, ec)) return -1;
    if (v.t != XB_L) { *ec = 37; return -1; }
    return v.u.l != 0;
}

/* Position for the scope (default ALL; WHILE implies REST), set the column
 * types from the starting record, print the first page header, then walk. */
static IBASE_OVL_TEXT(report) int rp_walk(char *cl[K_N], int *ec)
{
    wa_env *env = xb_interp_env(R.ip);
    int area = wa_selected(env), first = 1, t, i;
    uint32_t lim = 0, seen = 0;
    const char *n = cl[K_NEXT] ? cl[K_NEXT] : cl[K_RECORD];
    xb_val v;
    if (n) {                                  /* literal count, as LIST */
        while (*n >= '0' && *n <= '9') lim = lim * 10u + (uint32_t)(*n++ - '0');
        if (*n || !lim) { *ec = 10; return -1; }
    }
    if (cl[K_RECORD]) {
        if (wa_nav_goto(env, area, lim) != NAV_OK) { *ec = 5; return -1; }
        lim = 1;
    } else if (!n && !cl[K_REST] && !cl[K_WHILE] && wa_nav_go_top(env, area) != NAV_OK) {
        *ec = wa_view_error(env); return -1;
    }
    /* Numeric columns right-align their headings. At EOF no record value
     * exists; the heading then stays left-aligned [inferred, no golden]. */
    for (i = 0; i < R.ncol; i++)
        R.col[i].num = !wa_eof(env, area) && !xb_interp_eval(R.ip, R.col[i].expr, &v, ec) && v.t == XB_N;
    *ec = 0;
    /* NOEJECT or option bit 0 suppress the initial eject [verified: FLT_INFO]. */
    if (!cl[K_NOEJECT] && !(R.frm[0x7C3] & 1)) rp_raw("\r\f", 2);
    R.L = 0; R.page = 1;
    rp_header();
    while (!wa_eof(env, area)) {
        t = cl[K_RECORD] ? 1 : wa_visible(env, area);
        if (t < 0) { *ec = wa_view_error(env); return -1; }
        if (t) {
            if (lim && seen >= lim) break;
            seen++;
            if ((t = rp_cond(cl[K_WHILE], ec)) <= 0) { if (t) return -1; break; }
            if ((t = rp_cond(cl[K_FOR], ec)) < 0) return -1;
            if (t) { if (rp_record(first, ec)) return -1; first = 0; }
            if (lim && seen >= lim) break;    /* NEXT n stays on record n */
        }
        if (wa_nav_skip(env, area, 1)) { *ec = wa_view_error(env); return -1; }
    }
    /* End bands print even for an empty selection [verified: R4HT]. */
    if (R.nlev > 1) rp_total(1);
    if (R.nlev) rp_total(0);
    rp_total(2);
    return 0;
}

static IBASE_OVL_TEXT(report) int rp_run(const char *args, int *ec)
{
    char a[RP_TXT], *cl[K_N], *s, *e, *last = 0;
    int k = -1, q = 0, depth = 0, rc = 0, i;
    wa_env *env = xb_interp_env(R.ip);
    xb_val v;
    R.pal = xb_interp_pal(R.ip);
    R.fd = -1; R.err = 0; R.pos = 0;
    i = rt_strlen(args);
    if (i >= RP_TXT) { *ec = 18; return -1; }
    rt_memcpy(a, args, (uint32_t)i + 1u);
    for (s = a; *s == ' '; s++) ;
    if (!rp_word(s, "FORM")) { *ec = 36; return -1; }
    for (s += 4; *s == ' '; s++) ;
    for (e = s; *e && *e != ' '; e++) ;
    if (*e) *e++ = 0;
    if (*s == '?' || (rc = rp_name(s, ".FRM")) != 0) { *ec = rc ? rc : 36; return -1; }
    for (i = 0; i < K_N; i++) cl[i] = 0;
    /* Split the rest at top-level clause keywords. */
    for (s = e;; e++) {
        int kw = -1;
        if (!q && !depth && (e == s || e[-1] == ' '))
            for (i = 0; i < K_N && kw < 0; i++) if (rp_word(e, g_kw[i])) kw = i;
        if (kw >= 0 || !*e) {
            int kwlen = kw >= 0 ? rp_word(e, g_kw[kw]) : 0;
            char *t = last ? last : s, *z = e;
            while (*t == ' ') t++;
            while (z > t && z[-1] == ' ') z--;
            if (k < 0 ? (z > t) : (k >= K_PLAIN && z > t)) { *ec = 36; return -1; }
            if (!*e) { if (k >= 0) { *z = 0; cl[k] = t; } break; }
            if (k >= 0) { *z = 0; cl[k] = t; }
            k = kw; e += kwlen; last = e; e--;
            continue;
        }
        if (q) { if (*e == q) q = 0; }
        else if (*e == '"' || *e == '\'') q = *e;
        else if (*e == '[') q = ']';
        else if (*e == '(') depth++;
        else if (*e == ')' && depth) depth--;
    }
    if ((s = cl[K_TO]) != 0) {
        int print_len = rp_word(s, "PRINT");
        if (print_len && !s[print_len]) { *ec = 126; return -1; }   /* U7-16 */
        if (!rp_word(s, "FILE")) { *ec = 36; return -1; }
        for (s += 4; *s == ' '; s++) ;
        cl[K_TO] = s;
    }
    if (!wa_is_open(env, wa_selected(env))) { *ec = 52; return -1; }
    if ((rc = rp_load()) != 0) { *ec = rc; return -1; }
    R.plain = cl[K_PLAIN] != 0;
    R.summary = cl[K_SUMMARY] != 0;
    R.hd[0] = 0;
    if (cl[K_HEADING] && !R.plain) {          /* U5-177: PLAIN takes precedence */
        uint32_t p = 0;
        if (xb_interp_eval(R.ip, cl[K_HEADING], &v, ec)) return -1;
        if (v.t != XB_C) { *ec = 9; return -1; }
        if ((*ec = rp_text(&v, R.hd, &p, RP_TXT - 1u, 1)) != 0) return -1;
        R.hd[p] = 0;
    }
    rt_memset(R.acc, 0, sizeof R.acc);
    if (cl[K_TO]) {
        if ((rc = rp_name(cl[K_TO], ".TXT")) != 0) { *ec = rc; return -1; }   /* U5-178 */
        if(wa_output_is_open(env,R.fn)){*ec=3;return -1;}
        if(ibase_file_begin(&R.output,R.pal,R.fn)){*ec=29;return -1;}
        R.fd=R.output.fd;
    }
    i = wa_include_deleted(env, cl[K_RECORD] || cl[K_NEXT]);
    rc = rp_walk(cl, ec);
    wa_include_deleted(env, i);
    if (!rc) rp_raw("\r\n", 2);
    if (R.fd >= 0) {
        if(!rc && !R.err && R.pal->write(R.pal,R.fd,"\x1a",1u)!=1)R.err=29;
        if(rc || R.err)ibase_file_abort(&R.output);
        else if(ibase_file_commit(&R.output,0))R.err=29;
        R.fd = -1;
    }
    if (!rc && R.err) { *ec = R.err; rc = -1; }
    return rc;
}

/* LABEL FORM: Using III+ U5-143; DML-15 ADDRESS.LBL and EXTRA-01..05
 * independently pin comma trimming, across columns and CR band terminators. */
static IBASE_OVL_TEXT(report) int lbl_run(const char *args,int *ec)
{
    char a[256],*p,*s,*e,expr[61],band[16][512];int len[16];
    int h,w,lm,gap,across,spacing,area,col=0,rc=0;
    wa_env *env=xb_interp_env(R.ip);pal_fd form;
    R.pal=xb_interp_pal(R.ip);R.fd=-1;R.err=0;
    if(rt_strlen(args)>=sizeof a){*ec=18;return -1;}
    rt_memcpy(a,args,rt_strlen(args)+1);p=a;
    while(*p==' ')p++;
    if(!rp_word(p,"FORM")){*ec=36;return -1;}
    for(p+=4;*p==' ';p++);
    for(e=p;*e && *e!=' ';e++);
    if(*e)*e++=0;
    if((*ec=rp_name(p,".LBL")))return -1;
    form=R.pal->open(R.pal,R.fn,PAL_RD);if(form<0){*ec=form==-PAL_ENOENT?1:29;return -1;}
    int n=R.pal->read(R.pal,form,R.frm,sizeof R.frm);
    if(R.pal->close(R.pal,form)){*ec=29;return -1;}
    if(n!=1034 || R.frm[0]!=2 || R.frm[1033]!=2){*ec=54;return -1;}
    h=rp_u16(61);w=rp_u16(63);lm=rp_u16(65);spacing=rp_u16(67);gap=rp_u16(69);across=rp_u16(71);
    if(h<1 || h>16 || !w || across<1 || across>16 || lm+(w+gap)*across>512 || spacing>100){*ec=54;return -1;}
    for(p=e;*p==' ';p++);
    if(*p) {
        if(!rp_word(p,"TO")){*ec=36;return -1;}
        for(p+=2;*p==' ';p++);
        if(!rp_word(p,"FILE")){*ec=36;return -1;}
        for(p+=4;*p==' ';p++);
        if((*ec=rp_name(p,".TXT")))return -1;
        if(wa_output_is_open(env,R.fn)){*ec=3;return -1;}
        if(ibase_file_begin(&R.output,R.pal,R.fn)){*ec=29;return -1;}
        R.fd=R.output.fd;
    }
    area=wa_selected(env);
    if(!wa_is_open(env,area)){*ec=52;rc=-1;goto done;}
    rt_memset(band,' ',sizeof band);rt_memset(len,0,sizeof len);
    if(wa_nav_index_top(env,area)!=NAV_OK){*ec=29;rc=-1;goto done;}
    while(!wa_eof(env,area)) {
        for(int line=0;line<h;line++) {
            unsigned pos=0;int first=1;char cell[512];
            rt_memcpy(expr,R.frm+73+line*60,60);expr[60]=0;
            for(p=expr;*p;) {
                int q=0,depth=0;xb_val v;
                for(e=p;*e;e++) {
                    if(q){if(*e==q)q=0;}
                    else if(*e=='"' || *e=='\'' || *e=='[')q=*e=='['?']':*e;
                    else if(*e=='(')depth++;
                    else if(*e==')')depth--;
                    else if(*e==',' && !depth)break;
                }
                s=*e?e+1:e;if(*e)*e=0;
                while(*p==' ')p++;
                if(*p) {
                    if(xb_interp_eval(R.ip,p,&v,ec)){rc=-1;goto done;}
                    if(v.t!=XB_C){*ec=9;rc=-1;goto done;}
                    unsigned z=v.u.c.len;
                    while(z && v.u.c.p[z-1]==' ')z--;
                    if(z) {
                        if(!first && pos<sizeof cell)cell[pos++]=' ';
                        first=0;
                        for(unsigned j=0;j<z && pos<sizeof cell;j++)cell[pos++]=v.u.c.p[j];
                    }
                }
                p=s;
            }
            unsigned start=(unsigned)(lm+col*(w+gap)),take=pos>(unsigned)w?(unsigned)w:pos;
            rt_memcpy(band[line]+start,cell,take);
            if(take)len[line]=(int)(start+take);
        }
        col++;
        if(wa_nav_skip(env,area,1)!=NAV_OK){*ec=29;rc=-1;goto done;}
        if(col==across || wa_eof(env,area)) {
            for(int i=0;i<h;i++){rp_raw("\r\n",2);rp_raw(band[i],len[i]);}
            for(int i=0;i<spacing;i++)rp_raw("\r\n",2);
            rp_raw("\r",1);col=0;
            rt_memset(band,' ',sizeof band);rt_memset(len,0,sizeof len);
        }
    }
 done:
    if(R.fd>=0) {
        if(!rc && !R.err && R.pal->write(R.pal,R.fd,"\x1a",1)!=1)R.err=29;
        if(rc || R.err)ibase_file_abort(&R.output);
        else if(ibase_file_commit(&R.output,0))R.err=29;
        R.fd=-1;
    }
    if(!rc && R.err){*ec=R.err;rc=-1;}
    return rc;
}

/* ---- CREATE LABEL / MODIFY LABEL: the label designer (GOLDEN-MASTER item 5).
 * Every screen, text, attribute, key and file byte below is read off genuine
 * dBASE III PLUS 1.1 captures minted by `make mint-forms` on DOS 3.30
 * (tests/xbase_prog_diff/screen-mint/forms-l*), unless tagged [inferred]:
 *   l01 entry screen, help box, status bar, menu bar and clock; Save with
 *       nothing changed writes no file;
 *   l02 the Options items, their row-24 help, wrap-around, Esc's question;
 *   l03 the five predefined sizes, cycled by Enter;
 *   l04 integer entry (overwrite from the left, Up/Down step the value) and a
 *       saved 1034-byte .LBL; the Contents box grows with the height;
 *   l05 expression entry, the invalid-expression message, Esc in a field;
 *   l06 the Exit menu, Abandon and its Y/N question, F1 hiding the help box;
 *   l08 with no database in use: #1, File does not exist.;
 *   l09 MODIFY LABEL loads the file; editing a line starts after its text;
 *   l10 a size resets the left margin; the remarks are written blank.
 * The ranges come from genuine RANGE messages (one per field): width 1-120,
 * height 1-16, margin 0-120, lines 0-16, spaces 0-120, across 1-5. Genuine
 * III+ waits for SPACE after that message; the mint cannot release it, so the
 * field staying open afterwards is [inferred]. ---- */
#define LG_W 60
enum { LG_OPT, LG_CON, LG_EXIT };
static IBASE_OVL_DATA(report) const char lg_size[5][32] = {
    "3 1/2 x 15/16 by 1", "3 1/2 x 15/16 by 2", "3 1/2 x 15/16 by 3",
    "4 x 1 7/16 by 1", "3 2/10 x 11/12 by 3 (Cheshire)" };
/* width, height, margin, lines, spaces, across per size (l03). */
static IBASE_OVL_DATA(report) const uint8_t lg_sdim[5][6] = {
    {35,5,0,1,0,1}, {35,5,0,1,2,2}, {35,5,0,1,2,3}, {40,8,0,1,0,1}, {32,5,0,1,2,3} };
static IBASE_OVL_DATA(report) const uint8_t lg_range[6][2] = { {1,120},{1,16},{0,120},{0,16},{0,120},{1,5} };
static IBASE_OVL_DATA(report) const char lg_item[7][24] = {
    "Predefined size:", "Label width:", "Label height:", "Left margin:",
    "Lines between labels:", "Spaces between labels:", "Labels across page:" };
static IBASE_OVL_DATA(report) const char lg_ohelp[7][66] = {
    "Select a standard label size: (Width x Height by Number across).",
    "Enter the number of characters in the label width.",
    "Enter the number of lines in the label height.",
    "Enter the number of spaces for the left margin.",
    "Enter the number of blank lines between labels.",
    "Enter the number of blank spaces between labels.",
    "Enter the number of labels across the page." };
static IBASE_OVL_DATA(report) const char lg_text[][80] = {
    "Position selection bar - \x18\x19.  Select - \x11\xC4\xD9.  Leave menu - \x1B\x1A.",
    "Enter an integer.  \x18\x19 to increase or decrease current value.  Finish with \x11\xC4\xD9.",
    "Enter an expression.  F10 for a field menu.  Finish with \x11\xC4\xD9.",
    "This must be a valid dBASE expression.  Press any key to continue.",
    "Enter 'Y' or 'N'.",
    "Enter a field/expression list to be displayed on the indicated label line.",
    "Exit and save changes.",
    "Exit and do not save changes.",
    "\xBA Are you sure you want to abandon operation? [Y/N]     \xBA",
    " RANGE is " };
enum { T_NAV, T_INT, T_EXPR, T_BAD, T_YN, T_CON, T_SAVE, T_ABANDON, T_ASK, T_RANGE };
static IBASE_OVL_DATA(report) const char lg_help[3][80] = {
    "\xBA" "CURSOR:   <-- --> \xBA Delete char: Del \xBA Insert row:      ^N \xBA Insert:    Ins  \xBA",
    "\xBA  Char:     \x1B  \x1A  \xBA Delete word:  ^T \xBA Toggle menu:     F1 \xBA Zoom in:  ^PgDn \xBA",
    "\xBA  Word:  Home End \xBA Delete row:   ^U \xBA Abandon:        Esc \xBA Zoom out: ^PgUp \xBA" };

static struct {
    int dim[6], size, menu, sel[3], help, modify, v07, changed;
    char rem[LG_W], line[16][LG_W + 1], name[16];
} G;

static IBASE_OVL_TEXT(report) int lg_len(const char *s) { int n = 0; while (s[n]) n++; return n; }
static IBASE_OVL_TEXT(report) void lg_put(int r, int c, int a, const char *s, int n)
{
    R.pal->set_attr(R.pal, (uint8_t)a);
    R.pal->paint(R.pal, (uint8_t)r, (uint8_t)c, s, (uint32_t)n);
}
static IBASE_OVL_TEXT(report) void lg_fill(int r, int c, int a, int ch, int n)
{
    char b[80];
    rt_memset(b, ch, (uint32_t)n);
    lg_put(r, c, a, b, n);
}
static IBASE_OVL_TEXT(report) void lg_cursor(int r, int c) { R.pal->paint(R.pal, (uint8_t)r, (uint8_t)c, "", 0); }
/* A centred line on row 23 or 24: text in a, the rest of the row 07. */
static IBASE_OVL_TEXT(report) void lg_center(int r, int a, const char *s)
{
    int n = lg_len(s), c = (80 - n) / 2;
    lg_fill(r, 0, 7, ' ', 80);
    lg_put(r, c, a, s, n);
}
/* A double-line box (borders 07); inner rows blank in 0F. */
static IBASE_OVL_TEXT(report) void lg_box(int r0, int c0, int r1, int c1)
{
    char b[80];
    int w = c1 - c0 + 1, r;
    rt_memset(b, 0xCD, (uint32_t)w);
    b[0] = (char)0xC9; b[w - 1] = (char)0xBB; lg_put(r0, c0, 7, b, w);
    b[0] = (char)0xC8; b[w - 1] = (char)0xBC; lg_put(r1, c0, 7, b, w);
    for (r = r0 + 1; r < r1; r++) {
        lg_put(r, c0, 7, "\xBA", 1); lg_fill(r, c0 + 1, 0x0F, ' ', w - 2); lg_put(r, c1, 7, "\xBA", 1);
    }
}
static IBASE_OVL_TEXT(report) void lg_num(char *b, int v)
{
    b[0] = v >= 100 ? (char)('0' + v / 100) : ' ';
    b[1] = v >= 10 ? (char)('0' + v / 10 % 10) : ' ';
    b[2] = (char)('0' + v % 10);
}
/* Menu bar: titles at 0-8, 30-39, 61-66, the clock at 68-78 (l01). */
static IBASE_OVL_TEXT(report) void lg_bar(void)
{
    static IBASE_OVL_DATA(report) const uint8_t at[3][2] = { {0,9}, {30,10}, {61,6} };
    char t[12];
    uint8_t h = 0, m = 0, s = 0;
    int i;
    lg_fill(0, 0, 0x0F, ' ', 68);
    lg_put(0, 1, 0x0F, "Options", 7); lg_put(0, 31, 0x0F, "Contents", 8); lg_put(0, 62, 0x0F, "Exit", 4);
    i = G.menu;
    lg_put(0, at[i][0], 0x70, i == 0 ? " Options " : i == 1 ? " Contents " : " Exit ", at[i][1]);
    if (R.pal->time) R.pal->time(R.pal, &h, &m, &s);
    /* l08: the clock is painted when the time changes; a second designer in
     * the same second (the mint's DOS clock is frozen) shows none. */
    if (xb_interp_ctx(R.ip)->gen_clock == (uint32_t)(0x1000000 | h << 16 | m << 8 | s)) return;
    xb_interp_ctx(R.ip)->gen_clock = (uint32_t)(0x1000000 | h << 16 | m << 8 | s);
    i = h % 12 ? h % 12 : 12;
    t[0] = (char)('0' + i / 10); t[1] = (char)('0' + i % 10); t[2] = ':';
    t[3] = (char)('0' + m / 10); t[4] = (char)('0' + m % 10); t[5] = ':';
    t[6] = (char)('0' + s / 10); t[7] = (char)('0' + s % 10); t[8] = ' ';
    t[9] = h < 12 ? 'a' : 'p'; t[10] = 'm';
    lg_put(0, 68, 0x70, t, 11);
}
static IBASE_OVL_TEXT(report) void lg_helpbox(void)
{
    int i;
    if (!G.help) { for (i = 16; i <= 20; i++) lg_fill(i, 0, 7, ' ', 80); return; }
    lg_box(16, 0, 20, 78);
    for (i = 0; i < 3; i++) lg_put(17 + i, 0, 7, lg_help[i], 79);
    lg_put(16, 19, 7, "\xCB", 1); lg_put(16, 38, 7, "\xCB", 1); lg_put(16, 60, 7, "\xCB", 1);
    lg_put(20, 19, 7, "\xCA", 1); lg_put(20, 38, 7, "\xCA", 1); lg_put(20, 60, 7, "\xCA", 1);
}
/* Status bar row 22 in 70 (l01). */
static IBASE_OVL_TEXT(report) void lg_status(void)
{
    static IBASE_OVL_DATA(report) const uint8_t cnt[3] = { 7, 0, 2 };
    char b[80];
    int n = G.menu == LG_CON ? G.dim[1] : cnt[G.menu], k = G.sel[G.menu] + 1, p;
    rt_memset(b, ' ', 80);
    rt_memcpy(b, G.modify ? "MODIFY LABEL" : "CREATE LABEL", 12);
    b[16] = (char)0xBA; b[17] = '<'; b[18] = (char)R.pal->curdrive(R.pal); b[19] = ':'; b[20] = '>'; b[21] = (char)0xBA;
    rt_memcpy(b + 22, G.name, (uint32_t)lg_len(G.name));
    b[45] = (char)0xBA;
    rt_memcpy(b + 46, "Opt: ", 5);
    p = 51;
    if (k >= 10) b[p++] = (char)('0' + k / 10);
    b[p++] = (char)('0' + k % 10); b[p++] = '/';
    if (n >= 10) b[p++] = (char)('0' + n / 10);
    b[p] = (char)('0' + n % 10);
    b[65] = (char)0xBA; b[72] = (char)0xBA;
    lg_put(22, 0, 0x70, b, 80);
}
static IBASE_OVL_TEXT(report) void lg_optrow(int i, int a)
{
    char b[60];
    int n;
    rt_memset(b, ' ', 55);
    n = lg_len(lg_item[i]);
    rt_memcpy(b + 1, lg_item[i], (uint32_t)n);
    if (!i) rt_memcpy(b + 24, lg_size[G.size], (uint32_t)lg_len(lg_size[G.size]));
    else lg_num(b + 24, G.dim[i - 1]);
    /* l03/l09: a chosen size repaints the values (cols 25-55) in 07; the
     * bar repaints a whole row when it passes. */
    lg_put(i ? i + 3 : 2, 1, a, b, 24);
    lg_put(i ? i + 3 : 2, 25, G.v07 >> i & 1 ? 7 : a, b + 24, 31);
}
/* Contents row i: label, then the expression's first 28 bytes from col 51. */
static IBASE_OVL_TEXT(report) void lg_conrow(int i, int a)
{
    char b[48];
    int n = lg_len(G.line[i]);
    rt_memset(b, ' ', 48);
    if (!i) rt_memcpy(b + 1, "Label contents", 14);
    if (i >= 9) b[15] = (char)('0' + (i + 1) / 10);
    b[16] = (char)('0' + (i + 1) % 10); b[17] = ':';
    rt_memcpy(b + 20, G.line[i], (uint32_t)(n < 28 ? n : 28));
    lg_put(i + 2, 31, a, b, 48);
}
static IBASE_OVL_TEXT(report) void lg_menu(void)
{
    int i, h = G.dim[1];
    for (i = 1; i < 16; i++) lg_fill(i, 0, 7, ' ', 80);
    lg_helpbox();
    lg_bar();
    lg_status();
    lg_center(23, 0x0F, lg_text[T_NAV]);
    if (G.menu == LG_OPT) {
        lg_box(1, 0, 10, 56);
        lg_fill(3, 1, 7, 0xC4, 55);
        for (i = 0; i < 7; i++) lg_optrow(i, i == G.sel[0] ? 0x78 : 0x0F);
        lg_center(24, 7, lg_ohelp[G.sel[0]]);
        lg_cursor(G.sel[0] ? G.sel[0] + 3 : 2, 1);
    } else if (G.menu == LG_CON) {
        lg_box(1, 30, h + 2, 79);
        for (i = 0; i < h; i++) lg_conrow(i, i == G.sel[1] ? 0x78 : 0x0F);
        lg_center(24, 7, lg_text[T_CON]);
        lg_cursor(G.sel[1] + 2, 31);
    } else {
        lg_box(1, 61, 4, 72);
        lg_put(2, 62, G.sel[2] ? 0x0F : 0x78, " Save     ", 10);
        lg_put(3, 62, G.sel[2] ? 0x78 : 0x0F, " Abandon  ", 10);
        lg_center(24, 7, lg_text[G.sel[2] ? T_ABANDON : T_SAVE]);
        lg_cursor(G.sel[2] + 2, 62);
    }
}
static IBASE_OVL_TEXT(report) int lg_key(void)
{
    int32_t c = R.pal->conin_char(R.pal);
    if (c == 0) { c = R.pal->conin_char(R.pal); return c < 0 ? -1 : 0x100 | (int)c; }
    return (int)c;
}
/* The abandon question (l02, l06): 1 = yes. Esc first clears the menu (l06). */
static IBASE_OVL_TEXT(report) int lg_ask(int clear)
{
    char b[57];
    int k, i;
    if (clear) for (i = 1; i < 16; i++) lg_fill(i, 0, 7, ' ', 80);
    rt_memset(b, 0xCD, 57);
    b[0] = (char)0xC9; b[56] = (char)0xBB; lg_put(7, 9, 7, b, 57);
    lg_put(8, 9, 7, lg_text[T_ASK], 57);
    b[0] = (char)0xC8; b[56] = (char)0xBC; lg_put(9, 9, 7, b, 57);
    lg_fill(8, 61, 0x70, ' ', 3);
    lg_center(23, 0x0F, lg_text[T_YN]);
    lg_cursor(8, 61);
    for (;;) {
        k = lg_key();
        if (k < 0 || k == 'Y' || k == 'y') return 1;
        if (k == 'N' || k == 'n') return 0;
    }
}
/* Integer entry for Options item i (1-6), l04. Typed digits overwrite the
 * field from the left; the value is what was typed. */
static IBASE_OVL_TEXT(report) void lg_int(int i)
{
    char b[4];
    int row = i + 3, v = G.dim[i - 1], typed = 0, pos = 0, k, t = 0;
    lg_center(23, 0x0F, lg_text[T_INT]);
    for (;;) {
        if (!typed) lg_num(b, v);
        b[3] = 0;
        lg_put(row, 24, 0x70, "\x10", 1);
        lg_put(row, 25, 0x70, b, 3);
        lg_cursor(row, 25 + pos);
        k = lg_key();
        if (k < 0 || k == 27) return;                       /* [inferred] Esc keeps the value */
        if (k >= '0' && k <= '9' && pos < 3) {
            if (!typed) { typed = 1; t = 0; }
            b[pos++] = (char)k; t = t * 10 + k - '0';
        } else if ((k == 0x148 || k == 0x150) && !typed) {
            v += k == 0x148 ? 1 : -1;
            if (v < lg_range[i - 1][0]) v = lg_range[i - 1][0];   /* [inferred] clamp */
            if (v > lg_range[i - 1][1]) v = lg_range[i - 1][1];
        } else if (k == 13) {
            if (typed) {
                if (t < lg_range[i - 1][0] || t > lg_range[i - 1][1]) {
                    char m[40];
                    int n = lg_len(lg_text[T_RANGE]), lo = lg_range[i - 1][0], hi = lg_range[i - 1][1];
                    rt_memcpy(m, lg_text[T_RANGE], (uint32_t)n);
                    if (lo >= 10) m[n++] = (char)('0' + lo / 10);
                    m[n++] = (char)('0' + lo % 10);
                    rt_memcpy(m + n, " to ", 4); n += 4;
                    if (hi >= 100) m[n++] = (char)('0' + hi / 100);
                    if (hi >= 10) m[n++] = (char)('0' + hi / 10 % 10);
                    m[n++] = (char)('0' + hi % 10);
                    rt_memcpy(m + n, " (press SPACE)", 15);
                    lg_center(24, 7, m);
                    while ((k = lg_key()) >= 0 && k != ' ') ;
                    lg_center(24, 7, lg_ohelp[i]);
                    typed = 0; pos = 0;
                    continue;
                }
                v = t;
            }
            G.dim[i - 1] = v;
            G.changed = 1;                                  /* [inferred] any Enter */
            if (i == 2 && G.sel[1] >= v) G.sel[1] = v - 1;
            return;
        }
    }
}
/* Each top-level comma piece must evaluate (l05). */
static IBASE_OVL_TEXT(report) int lg_valid(const char *s)
{
    char e[LG_W + 1];
    int i = 0, q = 0, d = 0, n = 0, ec;
    xb_val v;
    for (;; i++) {
        char c = s[i];
        if (!c || (c == ',' && !q && !d)) {
            int a = 0;
            e[n] = 0;
            while (e[a] == ' ') a++;
            if (e[a] && xb_interp_eval(R.ip, e + a, &v, &ec)) return 0;
            if (!c) return 1;
            n = 0;
            continue;
        }
        if (q) { if (c == q) q = 0; }
        else if (c == '"' || c == '\'') q = c;
        else if (c == '[') q = ']';
        else if (c == '(') d++;
        else if (c == ')' && d) d--;
        e[n++] = c;
    }
}
static IBASE_OVL_TEXT(report) void lg_expr(int i)
{
    char b[LG_W + 1];
    int n = lg_len(G.line[i]), pos = n, k, off, j;   /* l09: the cursor starts after the text */
    rt_memcpy(b, G.line[i], (uint32_t)n + 1u);
    lg_center(23, 0x0F, lg_text[T_EXPR]);
    lg_put(i + 2, 31, 0x78, "", 0);
    for (;;) {
        char w[28];
        off = pos > 27 ? pos - 27 : 0;                      /* [inferred] scrolling */
        rt_memset(w, ' ', 28);
        for (j = 0; j < 28 && off + j < n; j++) w[j] = b[off + j];
        lg_conrow(i, 0x78);
        lg_put(i + 2, 50, 0x70, "\x10", 1);
        lg_put(i + 2, 51, 0x70, w, 28);
        lg_cursor(i + 2, 51 + pos - off);
        k = lg_key();
        if (k < 0 || k == 27) return;                       /* l05: Esc keeps the old line */
        if (k == 13) {
            b[n] = 0;
            if (lg_valid(b)) { rt_memcpy(G.line[i], b, (uint32_t)n + 1u); G.changed = 1; return; }
            lg_center(23, 0x0F, lg_text[T_BAD]);
            lg_cursor(23, 73);
            if (lg_key() < 0) return;
            lg_center(23, 0x0F, lg_text[T_EXPR]);
            pos = n;
        } else if (k >= 32 && k < 127 && pos < LG_W) {
            b[pos++] = (char)k;
            if (pos > n) n = pos;
        } else if (k == 0x14B && pos) pos--;
        else if (k == 0x14D && pos < n) pos++;
        else if (k == 8 && pos) {
            for (j = pos - 1; j < n; j++) b[j] = b[j + 1];
            pos--; n--;
        } else if (k == 0x153 && pos < n) {
            for (j = pos; j < n; j++) b[j] = b[j + 1];
            n--;
        } else if (k == 0x147) pos = 0;
        else if (k == 0x14F) pos = n;
    }
}
/* The fixed 1034-byte .LBL (lbl.md Sec 2, Sec 6; l04/l05/l10 exports). */
static IBASE_OVL_TEXT(report) int lg_save(void)
{
    uint8_t *f = R.frm;
    int i;
    rt_memset(f, ' ', 1034);
    f[0] = 2; f[1033] = 2;
    rt_memcpy(f + 1, G.rem, LG_W);
    for (i = 0; i < 6; i++) {
        static IBASE_OVL_DATA(report) const uint8_t order[6] = { 1, 0, 2, 3, 4, 5 };
        f[61 + 2 * i] = (uint8_t)G.dim[order[i]]; f[62 + 2 * i] = 0;
    }
    for (i = 0; i < G.dim[1]; i++) rt_memcpy(f + 73 + 60 * i, G.line[i], (uint32_t)lg_len(G.line[i]));
    if (ibase_file_begin(&R.output, R.pal, R.fn)) return 29;
    if (R.pal->write(R.pal, R.output.fd, f, 1034) != 1034) { ibase_file_abort(&R.output); return 29; }
    return ibase_file_commit(&R.output, 0) ? 29 : 0;
}
/* MODIFY LABEL, or CREATE LABEL of an existing file: 1 loaded, 0 absent,
 * -code on a bad file. [inferred: no capture of either load yet] */
static IBASE_OVL_TEXT(report) int lg_load(void)
{
    int i, j, n;
    pal_fd fd = R.pal->open(R.pal, R.fn, PAL_RD);
    if (fd < 0) return fd == -PAL_ENOENT ? 0 : -29;
    n = R.pal->read(R.pal, fd, R.frm, sizeof R.frm);
    if (R.pal->close(R.pal, fd)) return -29;
    if (n != 1034 || R.frm[0] != 2 || R.frm[1033] != 2) return -54;
    rt_memcpy(G.rem, R.frm + 1, LG_W);
    G.dim[1] = rp_u16(61); G.dim[0] = rp_u16(63);
    for (i = 2; i < 6; i++) G.dim[i] = rp_u16(61 + 2 * i);
    for (i = 0; i < 6; i++) if (G.dim[i] < lg_range[i][0] || G.dim[i] > lg_range[i][1]) return -54;
    for (i = 0; i < 16; i++) {
        for (j = LG_W; j && R.frm[73 + 60 * i + j - 1] == ' '; j--) ;
        rt_memcpy(G.line[i], R.frm + 73 + 60 * i, (uint32_t)j);
        G.line[i][j] = 0;
    }
    G.size = 0;
    for (i = 0; i < 5; i++) {
        for (j = 0; j < 6 && lg_sdim[i][j] == G.dim[j]; j++) ;
        if (j == 6) { G.size = i; break; }
    }
    return 1;
}
static IBASE_OVL_TEXT(report) int lg_run(int modify, const char *args, int *ec)
{
    const char *s = args, *b;
    int i, k, n, rc;
    wa_env *env = xb_interp_env(R.ip);
    xb_ctx *x = xb_interp_ctx(R.ip);
    R.pal = xb_interp_pal(R.ip);
    while (*s == ' ') s++;
    s += rp_word(s, "LABEL");
    while (*s == ' ') s++;
    for (n = 0; s[n] && s[n] != ' '; n++) ;
    if (s[n]) { *ec = 36; return -1; }
    if (!n || *s == '?') { *ec = 16; return -1; }           /* [inferred] not yet captured */
    if (!wa_is_open(env, wa_selected(env))) { *ec = 1; return -1; }    /* l08: File does not exist. */
    if (!R.pal->paint || !R.pal->set_attr || !R.pal->conin_char) { *ec = 29; return -1; }
    if ((rc = rp_name(s, ".LBL")) != 0) { *ec = rc; return -1; }
    for (b = R.fn, i = 0; R.fn[i]; i++) if (R.fn[i] == '\\' || R.fn[i] == ':') b = R.fn + i + 1;
    for (i = 0; b[i] && i < 12; i++) G.name[i] = (char)(b[i] >= 'a' && b[i] <= 'z' ? b[i] - 32 : b[i]);
    G.name[i] = 0;
    rt_memset(G.rem, ' ', LG_W);
    rt_memset(G.line, 0, sizeof G.line);
    G.size = 0;
    for (i = 0; i < 6; i++) G.dim[i] = lg_sdim[0][i];
    if ((rc = lg_load()) < 0) { *ec = -rc; return -1; }
    G.modify = modify;
    G.menu = LG_OPT; G.sel[0] = G.sel[1] = G.sel[2] = 0; G.help = 1; G.v07 = 0; G.changed = 0;
    lg_fill(0, 0, 7, ' ', 80);
    for (;;) {
        lg_menu();
        k = lg_key();
        if (k < 0) break;
        if (k == 0x13B) { G.help = !G.help; continue; }
        if (k == 0x14B || k == 0x14D) { G.menu = (G.menu + (k == 0x14D ? 1 : 2)) % 3; G.v07 = 0; continue; }
        if (k == 0x148 || k == 0x150) {
            n = G.menu == LG_OPT ? 7 : G.menu == LG_CON ? G.dim[1] : 2;
            if (G.menu == LG_OPT) G.v07 &= ~(1 << G.sel[0]);
            G.sel[G.menu] = (G.sel[G.menu] + (k == 0x150 ? 1 : n - 1)) % n;
            if (G.menu == LG_OPT) G.v07 &= ~(1 << G.sel[0]);
            continue;
        }
        if (k == 27) { if (lg_ask(1)) break; G.v07 = 0; continue; }
        if (k != 13) continue;
        if (G.menu == LG_OPT) {
            if (!G.sel[0]) {
                G.size = (G.size + 1) % 5;
                G.v07 = 0x7E; G.changed = 1;
                for (i = 0; i < 6; i++) G.dim[i] = lg_sdim[G.size][i];
                if (G.sel[1] >= G.dim[1]) G.sel[1] = G.dim[1] - 1;
            } else { lg_int(G.sel[0]); G.v07 &= ~(1 << G.sel[0]); }
        } else if (G.menu == LG_CON) lg_expr(G.sel[1]);
        else if (G.sel[2]) { if (lg_ask(0)) break; G.v07 = 0; }
        else {
            /* l01: Save with nothing changed writes no file. */
            if (G.changed && (rc = lg_save()) != 0) { *ec = rc; break; }
            break;
        }
    }
    /* l05/l06: the designer leaves a cleared page; the dot prompt follows. */
    for (i = 0; i < 25; i++) lg_fill(i, 0, 7, ' ', 80);
    x->screen_row = 0; x->screen_col = 0; x->screen_cleared = 1;
    lg_cursor(0, 0);
    return *ec ? -1 : 0;
}

/* Overlay REPORT (initech-5etom.1; docs/design/ibase-overlays.md Sec 3):
 * k = 0 REPORT FORM, 1 LABEL FORM; the result is exactly what
 * report_cmd_hook returned for that verb before the split. */
static IBASE_OVL_TEXT(report) int report_ovl_entry(int k, xb_interp *ip, const char *args, int *ec)
{
    (void)ip;
    if (k >= 2) return lg_run(k == 3, args, ec) ? -INTERP_ERR_EVAL : CMD_OK;
    if (k) return lbl_run(args, ec) ? -INTERP_ERR_EVAL : CMD_OK;
    return rp_run(args, ec) ? -INTERP_ERR_EVAL : CMD_OK;
}
IBASE_OVL_HEADER(report, IBASE_OVL_REPORT, report_ovl_entry);

static int report_cmd_hook(void *user, xb_interp *ip, const char *verb,
                           const char *args, int *err_code)
{
    int k;
    (void)user;
    /* CREATE/MODIFY LABEL; owner C's CREATE/MODIFY STRUCTURE hook passes these. */
    while (*args == ' ') args++;
    if ((rp_word(verb, "CREATE") || rp_word(verb, "MODIFY")) && rp_word(args, "LABEL"))
        k = rp_word(verb, "MODIFY") ? 3 : 2;
    else if (rp_word(verb, "LABEL")) k = 1;
    else if (rp_word(verb, "REPORT")) k = 0;
    else return CMD_UNKNOWN;
    R.ip = ip;
    *err_code = 0;
    return IBASE_OVL_CALL(IBASE_OVL_REPORT, report_ovl_entry, k, ip, args, err_code);
}

int report_register(xb_interp *ip);
int report_register(xb_interp *ip)
{
    return xb_interp_add_cmd_hook(ip, report_cmd_hook, (void *)0);
}
