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
 *     off those bytes [verified: mint 004]:
 *       stream   : each line is CR LF + text; an eject is CR FF; the report
 *                  ends CR LF; TO FILE closes with ^Z. The console shows the
 *                  same stream, without the FF unless there is a TO FILE
 *                  (screenshots R4S1..R4S3; forms-q44, q45).
 *       page hdr : lm + "Page No." + STR(page,6) [+ HEADING]; lm + date;
 *                  ';'-split title lines at lm+(U-len)/2, U = pw-lm-rm;
 *                  blank; column-heading band; blank; blank. PLAIN prints
 *                  title + band on page 1 only, no page/date lines.
 *       HEADING  : split on ';' and wrapped like a C cell to U-32 columns
 *                  (forms-q55), each
 *                  piece at lm+(U-len)/2-1; an empty HEADING prints nothing.
 *       columns  : start lm, one blank between columns; C/D/L text left, N
 *                  via dec_format(width,dec); numeric headings right-aligned;
 *                  C values right-trimmed, split on ';', word-wrapped (break
 *                  after the last blank inside the width, else hard cut).
 *                  A line pads only up to each column that has text on it;
 *                  heading lines are top-aligned (forms-q44 TYP).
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
 *   and, there being no catalog, the ? picklist (#122).
 *   The rest is read off forms-q40 and forms-q42..q46 (tests/xbase_prog_diff/
 *   screen-mint): double space puts a blank line after each record, summary
 *   leaves the records out, page eject after group replaces the blank line
 *   before the next first-level group, eject after printing ends the report
 *   CR FF, plain page is PLAIN; a memo column wraps and pads as LIST does; a
 *   numeric group is allowed, a logical or memo one is not; a total asked of
 *   a column that is not numeric is dropped; a column may have no width.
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
#include "ibase/forms.h"
#include "ibase/designer.h"
#include "ibase/dbf_format.h"

/* query.c engine helpers (expression evaluation + value display text). */
extern void q_render_val(char *buf, uint32_t *pos, uint32_t cap,
                         const xb_val *v, const xb_ctx *ctx, int dotted);
extern void q_listing_memo_line(char *buf, uint32_t *pos, uint32_t cap,
                                const char *t, uint32_t len, uint32_t *off, uint32_t w);

#define RP_FRM   1990    /* frm.md Sec 1: fixed record size */
#define RP_COLS  24      /* (0x7B6 - 0x68C) / 12 */
#define RP_LINE  512
#define RP_POOL  1024    /* one record's cell text */
#define RP_TXT   256

typedef struct {
    const char *expr, *head;
    int w, dec, start, off, len, tot, num;
    const char *memo;    /* a memo cell's text (NULL: q->off, q->len in the pool) */
    uint32_t mlen, moff;
} rp_col;

static struct {
    xb_interp *ip;
    ibase_pal_t *pal;
    pal_fd fd;
    ibase_file_write output;
    int ncol, nlev, plain, summary, nto, err, dbl, ejg, after;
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

static IBASE_OVL_TEXT(report) int rp_fault(int n, int *ec)
{
    xb_interp_ctx(R.ip)->report_fault = (uint8_t)n;
    *ec = n < 3 || n == 6 ? 9 : 10;
    return -1;
}

/* ---- sinks: the TO FILE handle gets every byte; the console shows an FF
 * only while there is such a file (q44 against q45). ---- */
static IBASE_OVL_TEXT(report) void rp_raw(const char *s, int n)
{
    int i;
    if (R.fd >= 0 && R.pal->write(R.pal, R.fd, s, (uint32_t)n) != n) R.err = 29;
    for (i = 0; i < n && (s[i] != '\f' || R.fd >= 0); i++) ;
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
    if (s[w] == ' ') { *adv = w + 1; return w; }      /* q46: the blank after a full line goes */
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
        if (v.t != XB_C && v.t != XB_D && v.t != XB_N) { *ec = 9; return -1; }   /* q44 */
        if ((*ec = rp_text(&v, tmp[k], &tn[k], RP_TXT, 0)) != 0) return -1;
        ch[k] = first || (k && ch[0]) || (int)tn[k] != R.gvn[k] || rt_memcmp(tmp[k], R.gv[k], tn[k]);
    }
    if (!first) {
        if (R.nlev > 1 && ch[1]) rp_total(1);
        if (R.nlev && ch[0]) rp_total(0);
        if (R.nlev && ch[0] && R.ejg) { rp_eject(); first = 1; }   /* q43 */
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
        q->off = (int)p; q->memo = 0;
        if (v.t == XB_M) {
            if (q->tot) { *ec = 9; return -1; }
            q->memo = v.u.c.p ? v.u.c.p : ""; q->mlen = v.u.c.len; q->moff = 0;
            q->len = 1;                       /* an empty memo prints one blank line (q46) */
            continue;
        }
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
            rp_to(q->start);
            if (q->memo) {                    /* wrapped and padded as LIST does (q44) */
                uint32_t at = (uint32_t)R.pos;
                q_listing_memo_line(R.line, &at, RP_LINE, q->memo, q->mlen, &q->moff, (uint32_t)q->w);
                R.pos = (int)at;
                more |= q->len = q->moff <= q->mlen;
                continue;
            }
            n = rp_seg(R.pool + q->off, q->len, q->w, &a);
            rp_str(R.pool + q->off, n);
            q->off += a; q->len -= a;
            more |= q->len;
        }
        rp_out();
        if (!more) break;
    }
    if (R.dbl && !R.summary) rp_out();        /* a blank line after each record (q43) */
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

/* String k of the .frm: expression k's length at 0x04 + 2k and heap offset
 * at 0x72 + 2k; 0xFFFF is none (""). 0 or 50. */
static IBASE_OVL_TEXT(report) int rp_at(int k, const char **out, int tot)
{
    int len, off;
    *out = "";
    if (k == 0xFFFF) return 0;
    if (k >= 55) return 50;
    len = rp_u16(4 + 2 * k); off = rp_u16(0x72 + 2 * k);
    if (!len || off + len > tot || R.frm[0xE0 + off + len - 1]) return 50;
    *out = (const char *)R.frm + 0xE0 + off;
    return 0;
}
/* Load + validate the .frm (frm.md Sec 2-5, 7). The footer names the
 * title, group, subgroup, group heading and subgroup heading by expression
 * number at 0x7AC..0x7B5 (0xFFFF none), as the Sample_Programs .FRMs and
 * genuine CREATE REPORT's files (p03, p06, p07) show. 0 or a catalog code. */
static IBASE_OVL_TEXT(report) int rp_load(void)
{
    int i, tot, sum = 0;
    pal_fd fd = R.pal->open(R.pal, R.fn, PAL_RD);
    if (fd < 0) return fd == -PAL_ENOENT ? 1 : 29;
    i = R.pal->read(R.pal, fd, R.frm, RP_FRM);
    if (i == RP_FRM && R.pal->read(R.pal, fd, R.fn, 1u) != 0) i = -1;   /* longer */
    if(R.pal->close(R.pal,fd))return 29;
    tot = rp_u16(2);
    if (i >= 0 && i < RP_FRM) return 4;                 /* q40 */
    if (i != RP_FRM || rp_u16(0) != 2 || rp_u16(0x7C4) != 2 || tot > 0x68C - 0xE0) return 50;
    for (i = 0; i < 55; i++) sum += rp_u16(4 + 2 * i);
    R.ncol = rp_u16(0x7BE);
    if (sum != tot || R.ncol < 1 || R.ncol > RP_COLS || rp_at(rp_u16(0x7AC), &R.title, tot)) return 50;
    for (R.nlev = 0; R.nlev < 2 && rp_u16(0x7AE + 2 * R.nlev) != 0xFFFF; R.nlev++)
        if (rp_at(rp_u16(0x7AE + 2 * R.nlev), &R.gx[R.nlev], tot) || rp_at(rp_u16(0x7B2 + 2 * R.nlev), &R.gh[R.nlev], tot)) return 50;
    R.lpp = rp_u16(0x7B8); R.lm = rp_u16(0x7BA);
    R.U = rp_u16(0x7B6) - R.lm - rp_u16(0x7BC);
    for (i = 0; i < 3; i++) if (R.frm[0x7C0 + i] != 'N' && R.frm[0x7C0 + i] != 'Y') return 50;
    if (R.U < 0) return 50;
    /* The designer's options, as genuine III+ prints them (q43, q44). */
    R.dbl = R.frm[0x7C0] == 'Y'; R.ejg = R.frm[0x7C2] == 'Y';
    R.after = R.frm[0x7C3] & 2;
    R.nto = 0;
    {
        int c, x = R.lm;
        for (c = 0; c < R.ncol; c++) {
            int o = 0x68C + 12 * c;
            rp_col *q = &R.col[c];
            q->w = rp_u16(o); q->dec = rp_u16(o + 6);
            q->tot = R.frm[o + 5] == 'Y';
            if (rp_u16(o + 8) == 0xFFFF || rp_at(rp_u16(o + 8), &q->expr, tot) || rp_at(rp_u16(o + 10), &q->head, tot)
                || q->w > 250 || q->dec > 15 || (!q->tot && R.frm[o + 5] != 'N')) return 50;
            R.nto += q->tot;
            q->start = x; x += q->w + 1;
            if (x >= RP_LINE) return 50;
        }
    }
    return 0;
}

/* ---- clause parsing (U5-177 syntax) ---- */
enum { K_FOR, K_WHILE, K_HEADING, K_TO, K_NEXT, K_RECORD, K_PLAIN, K_NOEJECT, K_SUMMARY, K_ALL, K_REST, K_SAMPLE, K_N };
static const char *const g_kw[K_N] = { "FOR", "WHILE", "HEADING", "TO", "NEXT", "RECORD", "PLAIN", "NOEJECT", "SUMMARY", "ALL", "REST", "SAMPLE" };

static IBASE_OVL_TEXT(report) int rp_cond(const char *c, int *ec)    /* 1 true, 0 false, -1 fault */
{
    xb_val v;
    if (!c) return 1;
    if (xb_interp_eval(R.ip, c, &v, ec)) return -1;
    if (v.t != XB_L) { *ec = 37; return -1; }
    return v.u.l != 0;
}

/* Position for the scope: default ALL, WHILE implies REST. *lim is the
 * record count, 0 none. */
static IBASE_OVL_TEXT(report) int rp_scope(char *cl[K_N], uint32_t *lim, int *ec)
{
    wa_env *env = xb_interp_env(R.ip);
    int area = wa_selected(env);
    const char *n = cl[K_NEXT] ? cl[K_NEXT] : cl[K_RECORD];
    *lim = 0;
    if (n) {                                  /* literal count, as LIST */
        while (*n >= '0' && *n <= '9') *lim = *lim * 10u + (uint32_t)(*n++ - '0');
        if (*n || !*lim) { *ec = 10; return -1; }
    }
    if (cl[K_RECORD]) {
        if (wa_nav_goto(env, area, *lim) != NAV_OK) { *ec = 5; return -1; }
        *lim = 1;
    } else if (!n && !cl[K_REST] && !cl[K_WHILE] && wa_nav_go_top(env, area) != NAV_OK) {
        *ec = wa_view_error(env); return -1;
    }
    return 0;
}
static IBASE_OVL_TEXT(report) int lbl_record(int *ec);
/* The scope's records, one by one, to the report or the labels. */
static IBASE_OVL_TEXT(report) int rp_rows(char *cl[K_N], uint32_t lim, int label, int *ec)
{
    wa_env *env = xb_interp_env(R.ip);
    int area = wa_selected(env), first = 1, t;
    uint32_t seen = 0;
    while (!wa_eof(env, area)) {
        t = cl[K_RECORD] ? 1 : wa_visible(env, area);
        if (t < 0) { *ec = wa_view_error(env); return -1; }
        if (t) {
            if (lim && seen >= lim) break;
            seen++;
            if ((t = rp_cond(cl[K_WHILE], ec)) <= 0) { if (t) return -1; break; }
            if ((t = rp_cond(cl[K_FOR], ec)) < 0) return -1;
            if (t) { if (label ? lbl_record(ec) : rp_record(first, ec)) return -1; first = 0; }
            if (lim && seen >= lim) break;    /* NEXT n stays on record n */
        }
        if (wa_nav_skip(env, area, 1)) { *ec = wa_view_error(env); return -1; }
    }
    return 0;
}

/* Set the column types from the starting record, print the first page
 * header, the records and the end bands. */
static IBASE_OVL_TEXT(report) int rp_walk(char *cl[K_N], int *ec)
{
    int i;
    uint32_t lim;
    xb_val v;
    if (rp_scope(cl, &lim, ec)) return -1;
    /* The first record gives the types, the blank one at EOF as well (q55): a
     * bad expression ends the command before a line is printed, numeric
     * columns right-align their headings, and a total asked of another type
     * is dropped (q45). */
    for (i = 0; i < R.nlev; i++) {
        if (xb_interp_eval(R.ip, R.gx[i], &v, ec)) return rp_fault(3 + i, ec);
        if (v.t == XB_L || v.t == XB_M) return rp_fault(1 + i, ec);
    }
    for (i = 0; i < R.ncol; i++) {
        if (xb_interp_eval(R.ip, R.col[i].expr, &v, ec)) return rp_fault(5, ec);
        R.col[i].num = v.t == XB_N;
        if (R.col[i].tot && v.t != XB_N) { R.col[i].tot = 0; R.nto--; }
    }
    /* NOEJECT or option bit 0 suppress the initial eject [verified: FLT_INFO]. */
    if (!cl[K_NOEJECT] && !(R.frm[0x7C3] & 1)) rp_raw("\r\f", 2);
    R.L = 0; R.page = 1;
    rp_header();
    if (rp_rows(cl, lim, 0, ec)) return -1;
    /* End bands print even for an empty selection [verified: R4HT]. */
    if (R.nlev > 1) rp_total(1);
    if (R.nlev) rp_total(0);
    rp_total(2);
    return 0;
}

/* "FORM <file> [clauses]" of either command: the file's name goes to R.fn,
 * the clauses into cl as pieces of a. A word that belongs to no clause is
 * #36 for REPORT and #10 for LABEL, marked at the word (q57, q60). */
static IBASE_OVL_TEXT(report) int rp_clauses(char *a, const char *args, char *cl[K_N], int label, int *ec)
{
    char *s, *e, *last = 0;
    int k = -1, q = 0, depth = 0, rc = 0, i, len = rt_strlen(args);
    if (len >= RP_TXT) { *ec = 18; return -1; }
    rt_memcpy(a, args, (uint32_t)len + 1u);
    for (s = a; *s == ' '; s++) ;
    if (!rp_word(s, "FORM")) { *ec = 36; return -1; }
    if (*(e = s + 4) == ' ') { while (*e == ' ') e++; if (*e == '?') {        /* no catalog (q60) */
        xb_interp_ctx(R.ip)->error_tail = (uint16_t)rt_strlen(s); *ec = 122; return -1; } }
    for (s += 4; *s == ' '; s++) ;
    for (e = s; *e && *e != ' '; e++) ;
    if (*e) *e++ = 0;
    if ((rc = rp_name(s, label ? ".LBL" : ".FRM")) != 0) { *ec = rc; return -1; }
    for (i = 0; i < K_N; i++) cl[i] = 0;
    /* Split the rest at top-level clause keywords. */
    for (s = e;; e++) {
        int kw = -1;
        if (!q && !depth && (e == s || e[-1] == ' '))
            for (i = 0; i < K_N && kw < 0; i++)
                if (rp_word(e, g_kw[i]) && (label ? i != K_HEADING && (i < K_PLAIN || i > K_SUMMARY) : i != K_SAMPLE)) kw = i;
        if (kw >= 0 || !*e) {
            int kwlen = kw >= 0 ? rp_word(e, g_kw[kw]) : 0;
            char *t = last ? last : s, *z = e;
            while (*t == ' ') t++;
            while (z > t && z[-1] == ' ') z--;
            if (k < 0 ? (z > t) : (k >= K_PLAIN && z > t)) {
                xb_interp_ctx(R.ip)->error_tail = (uint16_t)(len - (int)(t - a));
                *ec = label ? 10 : 36;
                return -1;
            }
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
    return 0;
}
/* The TO FILE file, when there is one. */
static IBASE_OVL_TEXT(report) int rp_begin(char *cl[K_N], int *ec)
{
    int rc;
    if (!cl[K_TO]) return 0;
    if ((rc = rp_name(cl[K_TO], ".TXT")) != 0) { *ec = rc; return -1; }   /* U5-178 */
    if (wa_output_is_open(xb_interp_env(R.ip), R.fn)) { *ec = 3; return -1; }
    if (ibase_file_begin(&R.output, R.pal, R.fn)) { *ec = 29; return -1; }
    R.fd = R.output.fd;
    return 0;
}
static IBASE_OVL_TEXT(report) int rp_end(int rc, int *ec)
{
    if (R.fd >= 0) {
        if (!rc && !R.err && R.pal->write(R.pal, R.fd, "\x1a", 1u) != 1) R.err = 29;
        if (rc || R.err) ibase_file_abort(&R.output);
        else if (ibase_file_commit(&R.output, 0)) R.err = 29;
        R.fd = -1;
    }
    if (!rc && R.err) { *ec = R.err; rc = -1; }
    return rc;
}

static IBASE_OVL_TEXT(report) int rp_run(const char *args, int *ec)
{
    char a[RP_TXT], *cl[K_N];
    int rc, i;
    wa_env *env = xb_interp_env(R.ip);
    xb_val v;
    R.pal = xb_interp_pal(R.ip);
    R.fd = -1; R.err = 0; R.pos = 0;
    if (rp_clauses(a, args, cl, 0, ec)) return -1;
    if (!wa_is_open(env, wa_selected(env))) { *ec = 52; return -1; }
    if ((rc = rp_load()) != 0) { *ec = rc; return -1; }
    R.plain = cl[K_PLAIN] || (R.frm[0x7C3] & 4);
    R.summary = cl[K_SUMMARY] || R.frm[0x7C1] == 'Y';
    R.hd[0] = 0;
    if (cl[K_HEADING] && !R.plain) {          /* U5-177: PLAIN takes precedence */
        uint32_t p = 0;
        if (xb_interp_eval(R.ip, cl[K_HEADING], &v, ec)) return -1;
        if (v.t != XB_C) { *ec = 9; return -1; }
        if ((*ec = rp_text(&v, R.hd, &p, RP_TXT - 1u, 1)) != 0) return -1;
        R.hd[p] = 0;
    }
    rt_memset(R.acc, 0, sizeof R.acc);
    if (rp_begin(cl, ec)) return -1;
    i = wa_include_deleted(env, cl[K_RECORD] || cl[K_NEXT]);
    rc = rp_walk(cl, ec);
    wa_include_deleted(env, i);
    if (!rc) rp_raw(R.after ? "\r\f" : "\r\n", 2);
    return rp_end(rc, ec);
}

/* ---- LABEL FORM: Using III+ U5-143; DML-15 ADDRESS.LBL and EXTRA-01..05 pin
 * comma trimming, labels across and the CR after a band. Read off genuine
 * III+ 1.1 output (tests/xbase_prog_diff/screen-mint/forms-q56 ... q60): the
 * scope and SAMPLE clauses, the types, the messages and the blank lines. ---- */
#define LBL_LINE 512
static struct { int h, w, lm, gap, across, spacing, col, len[16]; char (*band)[LBL_LINE]; } L;

/* Line n of the current record's label into cell: its length, or -1. */
static IBASE_OVL_TEXT(report) int lbl_line(int n, char *cell, int *ec)
{
    char expr[61], *p, *s, *e;
    uint32_t pos = 0, z;
    rt_memcpy(expr, R.frm + 73 + n * 60, 60); expr[60] = 0;
    for (p = expr; *p; p = s) {
        int q = 0, depth = 0;
        xb_val v;
        for (e = p; *e; e++) {
            if (q) { if (*e == q) q = 0; }
            else if (*e == '"' || *e == '\'' || *e == '[') q = *e == '[' ? ']' : *e;
            else if (*e == '(') depth++;
            else if (*e == ')') depth--;
            else if (*e == ',' && !depth) break;
        }
        s = *e ? e + 1 : e; *e = 0;
        while (*p == ' ') p++;
        if (!*p) continue;
        if (xb_interp_eval(R.ip, p, &v, ec)) return rp_fault(7, ec);
        if (v.t == XB_L || v.t == XB_M) return rp_fault(6, ec);
        z = pos;                              /* a blank between, none for a blank piece */
        if (pos && pos < LBL_LINE) cell[pos++] = ' ';
        q = (int)pos;
        q_render_val(cell, &pos, LBL_LINE, &v, xb_interp_ctx(R.ip), 0);
        while (pos > (uint32_t)q && cell[pos - 1] == ' ') pos--;
        if (pos == (uint32_t)q) pos = z;
    }
    return (int)pos;
}
static IBASE_OVL_TEXT(report) void lbl_flush(void)
{
    int i;
    if (!L.col) return;
    for (i = 0; i < L.h; i++) { rp_raw("\r\n", 2); rp_raw(L.band[i], L.len[i]); }
    for (i = 0; i < L.spacing; i++) rp_raw("\r\n", 2);
    rp_raw("\r", 1);
    rt_memset(L.band, ' ', (uint32_t)L.h * LBL_LINE); rt_memset(L.len, 0, sizeof L.len);
    L.col = 0;
}
/* One label. Its blank lines close up, and what is left stands in the middle
 * of the label's height, the odd line below (q59). */
static IBASE_OVL_TEXT(report) int lbl_record(int *ec)
{
    char cell[LBL_LINE];
    int i, n, used = 0, at = L.lm + L.col * (L.w + L.gap), take[16];
    for (i = 0; i < L.h; i++) {
        if ((n = lbl_line(i, cell, ec)) < 0) return -1;
        if (!n) continue;
        take[used] = n > L.w ? L.w : n;
        rt_memcpy(L.band[used] + at, cell, (uint32_t)take[used]);
        used++;
    }
    n = (L.h - used) / 2;
    for (i = used - 1; i >= 0; i--) {
        if (n) {
            rt_memcpy(L.band[i + n] + at, L.band[i] + at, (uint32_t)L.w);
            rt_memset(L.band[i] + at, ' ', (uint32_t)L.w);
        }
        L.len[i + n] = at + take[i];
    }
    if (++L.col == L.across) lbl_flush();
    return 0;
}
/* SAMPLE: a band of asterisks as often as the user wants one (q58, q60). */
static IBASE_OVL_TEXT(report) void lbl_sample(void)
{
    int i, k;
    do {
        for (L.col = 0; L.col < L.across; L.col++)
            for (i = 0; i < L.h; i++) {
                int at = L.lm + L.col * (L.w + L.gap);
                rt_memset(L.band[i] + at, '*', (uint32_t)L.w);
                L.len[i] = at + L.w;
            }
        lbl_flush();
        R.pal->conout(R.pal, "\r\nDo you want more samples? (Y/N) ", 34);
        do k = ibase_get_read_key(R.pal); while (k >= 0 && k != 'Y' && k != 'y' && k != 'N' && k != 'n');
        k = k == 'Y' || k == 'y';
        R.pal->conout(R.pal, k ? "Yes" : "No", k ? 3 : 2);
    } while (k);
}
static IBASE_OVL_TEXT(report) int lbl_run(const char *args, int *ec)
{
    char a[RP_TXT], *cl[K_N], band[16][LBL_LINE], cell[LBL_LINE];
    int n, i, rc;
    uint32_t lim;
    pal_fd form;
    wa_env *env = xb_interp_env(R.ip);
    R.pal = xb_interp_pal(R.ip); R.fd = -1; R.err = 0;
    if (rp_clauses(a, args, cl, 1, ec)) return -1;
    form = R.pal->open(R.pal, R.fn, PAL_RD);
    if (form < 0) { *ec = form == -PAL_ENOENT ? 1 : 29; return -1; }
    n = R.pal->read(R.pal, form, R.frm, sizeof R.frm);
    if (R.pal->close(R.pal, form)) { *ec = 29; return -1; }
    if (n >= 0 && n < 1034) { *ec = 4; return -1; }                           /* q40 */
    if (n != 1034 || R.frm[0] != 2 || R.frm[1033] != 2) { *ec = 54; return -1; }
    L.h = rp_u16(61); L.w = rp_u16(63); L.lm = rp_u16(65); L.spacing = rp_u16(67); L.gap = rp_u16(69); L.across = rp_u16(71);
    if (L.h < 1 || L.h > 16 || !L.w || L.across < 1 || L.across > 16 || L.lm + (L.w + L.gap) * L.across > LBL_LINE || L.spacing > 100) { *ec = 54; return -1; }
    if (!wa_is_open(env, wa_selected(env))) { *ec = 52; return -1; }
    if (rp_begin(cl, ec)) return -1;
    L.band = band; L.col = 0;
    rt_memset(band, ' ', sizeof band); rt_memset(L.len, 0, sizeof L.len);
    i = wa_include_deleted(env, cl[K_RECORD] || cl[K_NEXT]);
    rc = rp_scope(cl, &lim, ec);
    for (n = 0; !rc && n < L.h; n++) rc = lbl_line(n, cell, ec) < 0 ? -1 : 0;   /* before a line is printed (q57) */
    if (!rc && cl[K_SAMPLE]) lbl_sample();
    if (!rc) rc = rp_rows(cl, lim, 1, ec);
    if (!rc) lbl_flush();
    wa_include_deleted(env, i);
    L.band = 0;
    return rp_end(rc, ec);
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
 *   l08 MODIFY LABEL, and CREATE LABEL again;
 *   l09 MODIFY LABEL loads the file; editing a line starts after its text;
 *   l10 a size resets the left margin; the remarks are written blank.
 * The ranges come from genuine RANGE messages (one per field): width 1-120,
 * height 1-16, margin 0-120, lines 0-16, spaces 0-120, across 1-5. Genuine
 * III+ waits for SPACE after that message; the mint cannot release it, so the
 * field staying open afterwards is [inferred]. ---- */
static IBASE_OVL_TEXT(generate) int gen_u16(int o) { return R.frm[o] | (R.frm[o + 1] << 8); }
static IBASE_OVL_TEXT(generate) int gen_name(const char *name, const char *ext)
{
    int n = rt_strlen(name), i, dot = 0;
    if (!n || n + 5 > RP_TXT) return 10;
    rt_memcpy(R.fn, name, (uint32_t)n + 1u);
    for (i = 0; i < n; i++) dot = name[i] == '.' ? 1 : (name[i] == '\\' || name[i] == ':') ? 0 : dot;
    if (!dot) rt_memcpy(R.fn + n, ext, 5u);
    return 0;
}
#define RG_X 254     /* the longest report expression */
enum { LG_OPT, LG_CON, LG_EXIT };
static IBASE_OVL_DATA(generate) const char lg_size[5][32] = {
    "3 1/2 x 15/16 by 1", "3 1/2 x 15/16 by 2", "3 1/2 x 15/16 by 3",
    "4 x 1 7/16 by 1", "3 2/10 x 11/12 by 3 (Cheshire)" };
/* width, height, margin, lines, spaces, across per size (l03). */
static IBASE_OVL_DATA(generate) const uint8_t lg_sdim[5][6] = {
    {35,5,0,1,0,1}, {35,5,0,1,2,2}, {35,5,0,1,2,3}, {40,8,0,1,0,1}, {32,5,0,1,2,3} };
static IBASE_OVL_DATA(generate) const uint8_t lg_range[6][2] = { {1,120},{1,16},{0,120},{0,16},{0,120},{1,5} };
static IBASE_OVL_DATA(generate) const char lg_item[7][24] = {
    "Predefined size:", "Label width:", "Label height:", "Left margin:",
    "Lines between labels:", "Spaces between labels:", "Labels across page:" };
static IBASE_OVL_DATA(generate) const char lg_ohelp[7][66] = {
    "Select a standard label size: (Width x Height by Number across).",
    "Enter the number of characters in the label width.",
    "Enter the number of lines in the label height.",
    "Enter the number of spaces for the left margin.",
    "Enter the number of blank lines between labels.",
    "Enter the number of blank spaces between labels.",
    "Enter the number of labels across the page." };
IBASE_OVL_DATA(generate) const char lg_text[][80] = {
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
static IBASE_OVL_DATA(generate) const char lg_help[3][80] = {
    "\xBA" "CURSOR:   <-- --> \xBA Delete char: Del \xBA Insert row:      ^N \xBA Insert:    Ins  \xBA",
    "\xBA  Char:     \x1B  \x1A  \xBA Delete word:  ^T \xBA Toggle menu:     F1 \xBA Zoom in:  ^PgDn \xBA",
    "\xBA  Word:  Home End \xBA Delete row:   ^U \xBA Abandon:        Esc \xBA Zoom out: ^PgUp \xBA" };

static IBASE_OVL_DATA(generate) const char rg_text[][80] = {
    "Position selection bar - \x18\x19.  Change - \x11\xC4\xD9.  Leave menu - \x1B\x1A.",
    "Position selection bar - \x18\x19.  Select - \x11\xC4\xD9.  Prev/Next column - PgUp/PgDn.",
    "Enter report title.  Exit - Ctrl-End.",
    "Enter column heading.  Exit - Ctrl-End.",
    "Step to any column immediately by selecting the column expression.",
    "No columns defined.",
    "Enter new value.  Finish with \x11\xC4\xD9.",
    "Page width too small or margins too large.  Press any key to continue.",
    "Report is too narrow for defined columns.  Press any key to continue.",
    "Exceeded report print width.  Press any key to continue." };
enum { R_CHANGE, R_CNAV, R_TITLE, R_HEAD, R_LOC, R_NOCOL, R_TEXT, R_ROOM, R_NARROW, R_WIDE };
enum { RG_OPT, RG_GRP, RG_COL, RG_LOC, RG_EXIT };
static void lg_menu(void);
static void rg_menu(void);

/* The report designer's help box (p01). */
static IBASE_OVL_DATA(generate) const char rg_help[3][80] = {
    "\xBA CURSOR   <-- --> \xBA Delete char:   Del \xBA Insert column: ^N \xBA Insert:   Ins   \xBA",
    "\xBA  Char:     \x1B  \x1A  \xBA Delete word:    ^T \xBA Report format: F1 \xBA Zoom in:  ^PgDn \xBA",
    "\xBA  Word:  Home End \xBA Delete column:  ^U \xBA Abandon:      Esc \xBA Zoom out: ^PgUp \xBA" };

ibase_designer ibase_ds;
#define G ibase_ds

IBASE_OVL_TEXT(generate) int lg_len(const char *s) { int n = 0; while (s[n]) n++; return n; }
IBASE_OVL_TEXT(generate) void lg_put(int r, int c, int a, const char *s, int n)
{
    R.pal->set_attr(R.pal, (uint8_t)a);
    R.pal->paint(R.pal, (uint8_t)r, (uint8_t)c, s, (uint32_t)n);
}
IBASE_OVL_TEXT(generate) void lg_fill(int r, int c, int a, int ch, int n)
{
    char b[80];
    rt_memset(b, ch, (uint32_t)n);
    lg_put(r, c, a, b, n);
}
IBASE_OVL_TEXT(generate) void lg_cursor(int r, int c) { R.pal->paint(R.pal, (uint8_t)r, (uint8_t)c, "", 0); }
/* A centred line on row 23 or 24: text in a, the rest of the row 07. */
IBASE_OVL_TEXT(generate) void lg_center(int r, int a, const char *s)
{
    int n = lg_len(s), c = (80 - n) / 2;
    lg_fill(r, 0, 7, ' ', 80);
    lg_put(r, c, a, s, n);
}
/* A double-line box (borders 07); inner rows blank in 0F. */
IBASE_OVL_TEXT(generate) void lg_box(int r0, int c0, int r1, int c1)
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
/* v right-aligned in w cells. */
static IBASE_OVL_TEXT(generate) void gen_num(char *b, int v, int w)
{
    int i;
    for (i = w - 1; i >= 0; i--) { b[i] = i == w - 1 || v ? (char)('0' + v % 10) : ' '; v /= 10; }
}
/* Menu bar: titles at 0-8, 30-39, 61-66, the clock at 68-78 (l01). */
IBASE_OVL_TEXT(generate) void lg_bar(void)
{
    /* The label designer's three titles, the report designer's five (p01):
     * Options 0-8, Groups 16-23, Columns 31-39, Locate 47-54, Exit 61-66,
     * the view designer's five (vd01) and the query designer's four (qd01). */
    static IBASE_OVL_DATA(generate) const uint8_t at[17] = { 0, 30, 61, 0, 16, 31, 47, 61, 0, 14, 28, 46, 61, 0, 24, 41, 61 };
    static IBASE_OVL_DATA(generate) const char nm[17][13] = {
        " Options ", " Contents ", " Exit ", " Options ", " Groups ", " Columns ", " Locate ", " Exit ",
        " Set Up ", " Relate ", " Set Fields ", " Options ", " Exit ",
        " Set Filter ", " Nest ", " Display ", " Exit " };
    static IBASE_OVL_DATA(generate) const uint8_t from[5] = { 0, 3, 8, 13, 17 };
    char t[12];
    uint8_t h = 0, m = 0, s = 0;
    int i, b = from[G.kind], e = from[G.kind + 1];
    lg_fill(0, 0, 0x0F, ' ', 68);
    for (i = b; i < e; i++) lg_put(0, at[i], i - b == G.menu ? 0x70 : 0x0F, nm[i], lg_len(nm[i]));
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
static IBASE_OVL_TEXT(generate) void lg_helpbox(void)
{
    int i;
    int m = G.kind ? 40 : 38;     /* p01: the report box's middle bar */
    if (!G.help) { for (i = 16; i <= 20; i++) lg_fill(i, 0, 7, ' ', 80); return; }
    lg_box(16, 0, 20, 78);
    for (i = 0; i < 3; i++) lg_put(17 + i, 0, 7, G.kind ? rg_help[i] : lg_help[i], 79);
    lg_put(16, 19, 7, "\xCB", 1); lg_put(16, m, 7, "\xCB", 1); lg_put(16, 60, 7, "\xCB", 1);
    lg_put(20, 19, 7, "\xCA", 1); lg_put(20, m, 7, "\xCA", 1); lg_put(20, 60, 7, "\xCA", 1);
}
/* Status bar row 22 in 70 (l01, p01): "Opt: k/n", or "Column: -k" when k < 0. */
IBASE_OVL_TEXT(generate) void lg_status(int k, int n)
{
    char b[80];
    int p;
    rt_memset(b, ' ', 80);
    rt_memcpy(b, G.modify ? "MODIFY " : "CREATE ", 7);
    rt_memcpy(b + 7, "LABEL REPORTVIEW  QUERY " + 6 * G.kind, 6);
    b[16] = (char)0xBA; b[17] = '<'; b[18] = (char)R.pal->curdrive(R.pal); b[19] = ':'; b[20] = '>'; b[21] = (char)0xBA;
    rt_memcpy(b + 22, G.name, (uint32_t)lg_len(G.name));
    b[45] = (char)0xBA;
    if (k < 0) {
        k = -k;
        rt_memcpy(b + 46, "Column: ", 8);
        if (k >= 10) b[54] = (char)('0' + k / 10);
        b[k >= 10 ? 55 : 54] = (char)('0' + k % 10);
        b[65] = (char)0xBA; b[72] = (char)0xBA;
        if (pal_insert(R.pal, -1)) rt_memcpy(b + 66, "Ins", 3);
        lg_put(22, 0, 0x70, b, 80);
        return;
    }
    rt_memcpy(b + 46, "Opt: ", 5);
    p = 51;
    if (k >= 10) b[p++] = (char)('0' + k / 10);
    b[p++] = (char)('0' + k % 10); b[p++] = '/';
    if (n >= 10) b[p++] = (char)('0' + n / 10);
    b[p] = (char)('0' + n % 10);
    b[65] = (char)0xBA; b[72] = (char)0xBA;
    if (pal_insert(R.pal, -1)) rt_memcpy(b + 66, "Ins", 3);                 /* q11, q27: it stays on */
    lg_put(22, 0, 0x70, b, 80);
}
static IBASE_OVL_TEXT(generate) void lg_optrow(int i, int a)
{
    char b[60];
    int n;
    rt_memset(b, ' ', 55);
    n = lg_len(lg_item[i]);
    rt_memcpy(b + 1, lg_item[i], (uint32_t)n);
    if (!i) rt_memcpy(b + 24, lg_size[G.size], (uint32_t)lg_len(lg_size[G.size]));
    else gen_num(b + 24, G.dim[i - 1], 3);
    /* l03/l09: a chosen size repaints the values (cols 25-55) in 07; the
     * bar repaints a whole row when it passes. */
    lg_put(i ? i + 3 : 2, 1, a, b, 24);
    lg_put(i ? i + 3 : 2, 25, G.v07 >> i & 1 ? 7 : a, b + 24, 31);
}
/* Contents row i: label, then the expression's first 28 bytes from col 51. */
static IBASE_OVL_TEXT(generate) void lg_conrow(int i, int a)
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
static IBASE_OVL_TEXT(generate) void lg_menu(void)
{
    int i, h = G.dim[1];
    for (i = 1; i < 16; i++) lg_fill(i, 0, 7, ' ', 80);
    lg_helpbox();
    static IBASE_OVL_DATA(generate) const uint8_t cnt[3] = { 7, 0, 2 };
    lg_bar();
    lg_status(G.sel[G.menu] + 1, G.menu == LG_CON ? h : cnt[G.menu]);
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
IBASE_OVL_TEXT(generate) int lg_key(void)
{
    int32_t c = R.pal->conin_char(R.pal);
    if (c == 0) { c = R.pal->conin_char(R.pal); return c < 0 ? -1 : 0x100 | (int)c; }
    return (int)c;
}
/* The abandon question (l02, l06, p01): 1 = yes. Esc first clears rows
 * 1..clear-1 of the menu (l06; p01 keeps the Report Format box). */
IBASE_OVL_TEXT(generate) int lg_ask(int clear)
{
    char b[57];
    int k, i;
    for (i = 1; i < clear; i++) lg_fill(i, 0, 7, ' ', 80);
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
        /* vd, qd18: Esc is a yes, and any other key a no. */
        if (G.kind >= DS_VIEW) return k == 27;
        /* Home dismisses the question, leaving Enter for the menu
         * selection (forms-q64-fkey-report). */
        if (k == 'N' || k == 'n' || k >= 0x100) return 0;
    }
}
/* Integer entry: the marker at col, w digits after it (l04, p05, p07).
 * Typed digits overwrite the field from the left; the value is what was
 * typed. The new value, or -1 on Esc. */
static IBASE_OVL_TEXT(generate) int gen_int(int row, int col, int w, int v, int lo, int hi, const char *help)
{
    char b[4];
    int typed = 0, pos = 0, k, t = 0, was = v;
    lg_center(23, 0x0F, lg_text[T_INT]);
    for (;;) {
        if (!typed) gen_num(b, v, w);
        lg_put(row, col, 0x70, "\x10", 1);
        lg_put(row, col + 1, 0x70, b, w);
        lg_cursor(row, col + 1 + pos);
        k = lg_key();
        if (k < 0 || k == 27) return -1;                    /* q30: Esc keeps the value */
        if (k >= '0' && k <= '9' && pos < w) {
            if (!typed) { typed = 1; t = 0; }
            b[pos++] = (char)k; t = t * 10 + k - '0';
        } else if ((k == 0x148 || k == 0x150) && !typed) {
            v += k == 0x148 ? 1 : -1;
            if (v < lo) v = hi;                             /* q39: past an end to the other */
            if (v > hi) v = lo;
        } else if (k == 13) {
            if (typed && (t < lo || t > hi)) {
                char m[40];
                int n = lg_len(lg_text[T_RANGE]);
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
                lg_center(24, 7, help);
                typed = 0; pos = 0;
                continue;
            }
            if (typed) v = t;
            if (v != was) G.changed = 1;                    /* q39: Enter alone changes nothing */
            return v;
        }
    }
}
/* Options item i (1-6) of the label designer, l04. */
static IBASE_OVL_TEXT(generate) void lg_int(int i)
{
    int v = gen_int(i + 3, 24, 3, G.dim[i - 1], lg_range[i - 1][0], lg_range[i - 1][1], lg_ohelp[i]);
    if (v < 0) return;
    G.dim[i - 1] = v;
    if (i == 2 && G.sel[1] >= v) G.sel[1] = v - 1;
}
/* Each top-level comma piece must evaluate (l05). */
static IBASE_OVL_TEXT(generate) int lg_valid(const char *s)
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
/* The designers' line editor, off genuine III+ 1.1 (forms-q*):
 *   q04, q11, q13, q14 the keys below in an expression;
 *   q12, q18 the same keys in a line of the title and heading boxes;
 *   q05, q19 zoom: ^PgDn moves an expression to row 21, ^PgUp back.
 * b holds a line of at most max cells; it is edited padded with blanks and
 * trimmed again. *pp is the cursor's cell and *op the first cell shown, both
 * kept for the caller. Typing overwrites, or inserts after Ins; Home and End
 * go by words, End from the last word to the end of the text and then to the
 * last cell; ^T deletes to the next word, ^Y to the end. The key that ended
 * it comes back: any key the line does not use, the ones that would leave it
 * at either end, and GL_FULL for a character typed in the last cell. */
/* A key for a text field: F2 to F9 type their text there, Enter for its
 * semicolon (q63, q64); the menus and the questions ignore them. */
static IBASE_OVL_TEXT(generate) int gen_typed(void)
{
    int k;
    while (!G.typed || !*G.typed) {
        k = lg_key();
        if (k < 0x13C || k > 0x143) return k;
        for (G.typed = ibase_function_keys; k > 0x13C; k--) G.typed += lg_len(G.typed) + 1;
    }
    k = *G.typed++;
    return k == ';' ? 13 : k;
}
static IBASE_OVL_TEXT(generate) void gen_trim(char *b, int n)
{
    while (n && b[n - 1] == ' ') n--;
    b[n] = 0;
}
IBASE_OVL_TEXT(generate) void lg_insert(void)
{
    (void)pal_insert(R.pal, !pal_insert(R.pal, -1));
    lg_put(22, 66, 0x70, pal_insert(R.pal, -1) ? "Ins" : "   ", 3);
    lg_put(0, 40, 0x0F, G.kind == DS_QUERY ? "  D" : "   ", 3);     /* no scoreboard on this page (q11) */
}
IBASE_OVL_TEXT(generate) int gen_edit(char *b, int max, int row, int col, int win, int *pp, int *op, int mark)
{
    int pos = *pp, off = *op, k, j, e, last = max - 1, w;
    for (j = lg_len(b); j < max; j++) b[j] = ' ';
    if (pos > last) pos = last;
    for (;;) {
        w = G.zoom ? (max < 80 ? max : 80) : win;
        if (off > max - w) off = max - w;
        if (pos < off) off = pos;
        if (pos > off + w - 1) off = pos - w + 1;
        if (!G.zoom) {
            if (mark) { lg_put(row, col - 1, 0x70, "\x10", 1); rt_memcpy(G.shown, b + off, (uint32_t)w); }
            lg_put(row, col, 0x70, b + off, w);
        } else lg_put(21, 0, 0x70, b + off, w);
        lg_cursor(G.zoom ? 21 : row, (G.zoom ? 0 : col) + pos - off);
        k = gen_typed();
        for (e = max; e && b[e - 1] == ' '; e--) ;          /* the end of the text */
        if (k >= 32 && k < 127) {
            if (pal_insert(R.pal, -1)) for (j = last; j > pos; j--) b[j] = b[j - 1];
            b[pos] = (char)k;
            if (pos == last) { k = GL_FULL; break; }
            pos++;
        } else if ((k == 0x14B || k == 19) && pos) pos--;
        else if ((k == 0x14D || k == 4) && pos < last) pos++;
        else if (k == 0x152 || k == 22) {
            lg_insert();
        } else if (k == 0x153 || k == 7 || (k == 8 && pos)) {
            if (k == 8) pos--;
            for (j = pos; j < last; j++) b[j] = b[j + 1];
            b[last] = ' ';
        } else if (k == 8) continue;
        else if (k == 25) for (j = pos; j < max; j++) b[j] = ' ';
        else if ((k == 0x147 || k == 1) && pos) {
            for (pos--; pos && b[pos] == ' '; pos--) ;
            while (pos && b[pos - 1] != ' ') pos--;
        } else if (k == 20 || ((k == 0x14F || k == 6) && pos < last)) {
            for (j = pos; j < max && b[j] != ' '; j++) ;
            while (j < max && b[j] == ' ') j++;
            if (k != 20) { pos = j < max ? j : pos < e && e < max ? e : last; continue; }
            for (w = pos; w < max; w++) b[w] = j < max ? b[j++] : ' ';
        } else if (mark == 1 && k == 0x176) { if (!G.zoom) { G.zoom = 1; off = 0; } }
        else if (mark == 1 && k == 0x184) { if (G.zoom) { G.zoom = 0; off = 0; lg_fill(21, 0, 7, ' ', 80); } }
        else break;
    }
    gen_trim(b, max);
    *pp = pos; *op = off;
    return k;
}
/* A list's keys: Up and Down go round, PgDn and PgUp to the page's last and
 * first line, then on by a page. *top is the page's first line. 0: not one
 * of them (k = 0 only sets the page). */
IBASE_OVL_TEXT(generate) int gen_step(int k, int *sel, int *top, int n, int page)
{
    int i = *sel, t = *top, m = n < page ? n : page;
    if (k == 0x148) i = i ? i - 1 : n - 1;
    else if (k == 0x150) i = i < n - 1 ? i + 1 : 0;
    else if (k == 0x149) i = i > t ? t : i > page ? i - page : 0;
    else if (k == 0x151) i = i < t + m - 1 ? t + m - 1 : i + page < n ? i + page : n - 1;
    else if (k) return 0;
    if (i < t || i >= t + page) { t = i / page * page; if (t > n - m) t = n - m; }
    *sel = i; *top = t;
    return 1;
}
/* What a field is, in a box of five rows at r and c (q01). */
IBASE_OVL_TEXT(generate) void gen_field_box(int r, int c, int area, const dbf_field_t *f)
{
    static IBASE_OVL_DATA(generate) const char type[5][10] = { "Character", "Numeric", "Date", "Logical", "Memo" };
    static IBASE_OVL_DATA(generate) const char head[51] = "\xB3 Field Name           Type       Width  Decimal \xB3";
    const char *a = wa_alias(xb_interp_env(R.ip), area);
    char b[50];
    int i, k;
    for (i = 0; i < 5; i += 2) {
        rt_memset(b, 0xC4, 50);
        b[0] = "\xDA\xC3\xC0"[i / 2]; b[49] = "\xBF\xB4\xD9"[i / 2];
        lg_put(r + i, c, 7, b, 50);
    }
    lg_put(r + 1, c, 7, head, 50);
    rt_memset(b, ' ', 50);
    b[0] = b[49] = (char)0xB3;
    i = lg_len(a);
    rt_memcpy(b + 2, a, (uint32_t)i); rt_memcpy(b + 2 + i, "->", 2);
    rt_memcpy(b + 4 + i, f->name, (uint32_t)lg_len(f->name));
    for (k = 0; k < 4 && type[k][0] != f->type; k++) ;
    rt_memcpy(b + 23, type[k], (uint32_t)lg_len(type[k]));
    gen_num(b + 35, f->field_len, 3);
    if (f->type == 'N') gen_num(b + 43, f->dec_count, 2);
    lg_put(r + 3, c, 7, b, 50);
}
/* F10 in an expression (q01, q02, q03, q26, q27): the area's fields, a page
 * of twelve at a time (seventeen in a view), and what the chosen one is. Its
 * name in nm (1), or 0 when the menu was left without a choice. With off, a
 * view's Set Fields: Enter marks a field or takes the mark away (a bit in
 * off), and Esc gives the marks back as they were. */
IBASE_OVL_TEXT(generate) int gen_fields(char *nm, int area, uint8_t *off)
{
    wa_env *env = xb_interp_env(R.ip);
    int n, sel = 0, top = 0, k, i, m, r = G.kind == DS_VIEW ? 15 : G.kind ? 9 : 16, page = G.kind == DS_VIEW ? 17 : 12;
    uint8_t was[DBF_MAX_FIELDS / 8];
    dbf_table *t = wa_table(env, area);
    n = t ? dbf_nfields(t) : 0;
    if (n < 1) return 0;
    if (off) rt_memcpy(was, off, sizeof was);
    m = n < page ? n : page;
    lg_box(2, 1, 3 + m, 15);
    lg_center(23, 0x0F, lg_text[T_NAV]);
    for (;;) {
        const dbf_field_t *f;
        char b[13];
        for (i = 0; i < m; i++) {
            if (!(f = dbf_field(t, top + i))) return 0;
            rt_memset(b, ' ', 13);
            if (off && !(off[(top + i) / 8] >> (top + i) % 8 & 1)) b[0] = 0x10;
            rt_memcpy(b + 1, f->name, (uint32_t)lg_len(f->name));
            lg_put(3 + i, 2, top + i == sel ? 0x78 : 0x0F, b, 13);
        }
        f = dbf_field(t, sel);
        gen_field_box(r, 30, area, f);
        if (G.kind != DS_REPORT || G.menu == RG_GRP) lg_status(sel + 1, n);   /* q02 keeps "Column: 1" */
        lg_cursor(3 + sel - top, 2);
        k = lg_key();
        if (gen_step(k, &sel, &top, n, page)) continue;
        if (k == 13 && off) off[sel / 8] ^= (uint8_t)(1u << sel % 8);
        else if (k == 13) { rt_memcpy(nm, f->name, (uint32_t)lg_len(f->name) + 1u); break; }
        else if (k < 0 || k == 27 || k == 0x14B || k == 0x14D) break;
    }
    if (off && k == 27) rt_memcpy(off, was, sizeof was);
    /* The designer's own screen comes back; the bar keeps the field's number (q01). */
    for (i = r; i < r + 5; i++) lg_fill(i, 0, 7, ' ', 80);
    if (G.kind == DS_VIEW) vd_menu(); else if (G.kind) rg_menu(); else lg_menu();
    if (G.kind != DS_REPORT || G.menu == RG_GRP) lg_status(sel + 1, n);
    return k == 13;
}
/* One expression into dst (at most max): the marker at col, a win-cell
 * window after it, the cursor after the text. kind GX_LIST checks each piece
 * of a label line, GX_EXPR one expression, GX_TEXT nothing. Enter and ^End
 * check it, filling the last cell takes it unchecked (q13), Esc keeps the old
 * one; every other key that leaves the line comes back to its end (q16). The
 * name chosen from the field menu goes after the text (q13). 1 when taken. */
enum { GX_LIST, GX_EXPR, GX_TEXT };
static IBASE_OVL_TEXT(generate) int gen_expr(char *dst, int max, int row, int col, int win, int kind)
{
    char b[RG_X + 1], nm[12];
    int k, pos, off = 0, ec, got = 0;
    xb_val v;
    const char *msg = kind == GX_TEXT ? rg_text[R_TEXT] : lg_text[T_EXPR];
    rt_memcpy(b, dst, (uint32_t)lg_len(dst) + 1u);
    pos = lg_len(b);
    lg_center(23, 0x0F, msg);
    for (;;) {
        k = gen_edit(b, max, row, col + 1, win, &pos, &off, 1);
        if (k < 0 || k == 27) break;
        if (k == 13 || k == 23 || k == 0x175 || k == GL_FULL) {
            got = 1;
            if (k == GL_FULL || kind == GX_TEXT || !b[0] ||
                (kind == GX_LIST ? lg_valid(b) : !xb_interp_eval(R.ip, b, &v, &ec))) break;
            got = 0;
            lg_center(23, 0x0F, lg_text[T_BAD]);
            lg_cursor(23, 73);
            if (lg_key() < 0) break;
            lg_center(23, 0x0F, msg);
        } else if (k == 0x144 && kind != GX_TEXT) {
            pos = lg_len(b);
            if (gen_fields(nm, wa_selected(xb_interp_env(R.ip)), 0))
                for (ec = 0; nm[ec] && pos < max; ec++) { b[pos++] = nm[ec]; b[pos] = 0; }
            lg_put(row, col, 0x70, "\x10", 1);
            if (G.zoom) lg_put(row, col + 1, 0x70, G.shown, win);
            lg_center(23, 0x0F, msg);
            continue;
        }
        pos = lg_len(b); off = 0;
    }
    if (G.zoom) { G.zoom = 0; lg_fill(21, 0, 7, ' ', 80); }
    if (!got) return 0;
    rt_memcpy(dst, b, (uint32_t)lg_len(b) + 1u);
    G.changed = 1;
    return 1;
}
/* The fixed 1034-byte .LBL (lbl.md Sec 2, Sec 6; l04/l05/l10 exports). */
static IBASE_OVL_TEXT(generate) int lg_save(void)
{
    uint8_t *f = R.frm;
    int i;
    rt_memset(f, ' ', 1034);
    f[0] = 2; f[1033] = 2;
    rt_memcpy(f + 1, G.rem, LG_W);
    for (i = 0; i < 6; i++) {
        static IBASE_OVL_DATA(generate) const uint8_t order[6] = { 1, 0, 2, 3, 4, 5 };
        f[61 + 2 * i] = (uint8_t)G.dim[order[i]]; f[62 + 2 * i] = 0;
    }
    for (i = 0; i < G.dim[1]; i++) rt_memcpy(f + 73 + 60 * i, G.line[i], (uint32_t)lg_len(G.line[i]));
    if (ibase_file_begin(&R.output, R.pal, R.fn)) return 29;
    if (R.pal->write(R.pal, R.output.fd, f, 1034) != 1034) { ibase_file_abort(&R.output); return 29; }
    return ibase_file_commit(&R.output, 0) ? 29 : 0;
}
/* MODIFY LABEL, or CREATE LABEL of an existing file: 1 loaded, 0 absent,
 * -code on a bad file (l08, l09). */
static IBASE_OVL_TEXT(generate) int lg_load(void)
{
    int i, j, n;
    pal_fd fd = R.pal->open(R.pal, R.fn, PAL_RD);
    if (fd < 0) return fd == -PAL_ENOENT ? 0 : -29;
    n = R.pal->read(R.pal, fd, R.frm, sizeof R.frm);
    if (R.pal->close(R.pal, fd)) return -29;
    if (n >= 0 && n < 1034) return -4;                  /* q40 */
    if (n != 1034 || R.frm[0] != 2 || R.frm[1033] != 2) return -54;
    rt_memcpy(G.rem, R.frm + 1, LG_W);
    G.dim[1] = gen_u16(61); G.dim[0] = gen_u16(63);
    for (i = 2; i < 6; i++) G.dim[i] = gen_u16(61 + 2 * i);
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
/* The file name for either designer: R.fn and G.name set, 0 or a code. */
IBASE_OVL_TEXT(generate) int gen_open(const char *s, const char *ext)
{
    const char *b;
    int i, n, rc;
    R.pal = xb_interp_pal(R.ip);
    G.ip = R.ip; G.pal = R.pal; G.path = R.fn;
    while (*s == ' ') s++;
    for (n = 0; s[n] && s[n] != ' '; n++) ;
    if (s[n]) return 36;
    if (!R.pal->paint || !R.pal->set_attr || !R.pal->conin_char) return 29;
    if ((rc = gen_name(s, ext)) != 0) return rc;
    for (b = R.fn, i = 0; R.fn[i]; i++) if (R.fn[i] == '\\' || R.fn[i] == ':') b = R.fn + i + 1;
    for (i = 0; b[i] && i < 12; i++) G.name[i] = (char)(b[i] >= 'a' && b[i] <= 'z' ? b[i] - 32 : b[i]);
    G.name[i] = 0;
    return 0;
}
/* l05/l06: the designer leaves a cleared page; the dot prompt follows. */
IBASE_OVL_TEXT(generate) int gen_leave(int ec)
{
    xb_ctx *x = xb_interp_ctx(R.ip);
    int i;
    for (i = 0; i < 25; i++) lg_fill(i, 0, 7, ' ', 80);
    x->screen_row = 0; x->screen_col = 0; x->screen_cleared = 1;
    lg_cursor(0, 0);
    ibase_status_repaint(R.ip);             /* under STATUS ON (q61) */
    return ec ? -1 : 0;
}
IBASE_OVL_TEXT(generate) void gen_begin(int kind, int modify)
{
    int i;
    G.kind = kind; G.modify = modify;
    G.menu = 0; for (i = 0; i < 5; i++) G.sel[i] = 0;
    G.help = kind || !xb_interp_ctx(R.ip)->menu_off;
    G.v07 = 0; G.changed = 0; G.zoom = 0; G.typed = 0;
    lg_fill(0, 0, 7, ' ', 80);
    lg_fill(21, 0, 7, ' ', 80);             /* the prompt's row under STATUS ON (q61) */
}
/* The keys both designers' menus share. 2: another of the m menus (Left,
 * Right, Home the first, End the last, or its initial letter; q13, q14, q30),
 * 1: another of the menu's n rows (Up, Down, PgUp the first, PgDn the last),
 * 0: not a menu key. */
IBASE_OVL_TEXT(generate) int gen_move(int k, int m, int n)
{
    int *s = &G.sel[G.menu], i, to = -1;
    if (k == 0x14B) to = (G.menu + m - 1) % m;
    else if (k == 0x14D) to = (G.menu + 1) % m;
    else if (k == 0x147) to = 0;
    else if (k == 0x14F) to = m - 1;
    else if (k == 0x148) *s = (*s + n - 1) % n;
    else if (k == 0x150) *s = (*s + 1) % n;
    else if (k == 0x149) *s = 0;
    else if (k == 0x151) *s = n - 1;
    else {
        if (k >= 'a' && k <= 'z') k -= 32;
        /* Two of a view's menus have the same letter: the next one (vd). */
        for (i = m; i; i--) {
            int j = (G.menu + i) % m;
            if ((G.kind == DS_VIEW ? "SRSOE" : m == 5 ? "OGCLE" : "OCE")[j] == k) to = j;
        }
        if (to < 0) return 0;
    }
    if (to < 0) return 1;
    G.menu = to; G.sel[to] = 0;
    return 2;
}
static IBASE_OVL_TEXT(generate) int lg_run(int modify, const char *args, int *ec)
{
    int i, k, n, rc;
    if ((rc = gen_open(args, ".LBL")) != 0) { *ec = rc; return -1; }
    rt_memset(G.rem, ' ', LG_W);
    rt_memset(G.line, 0, sizeof G.line);
    G.size = 0;
    for (i = 0; i < 6; i++) G.dim[i] = lg_sdim[0][i];
    if ((rc = lg_load()) < 0) { *ec = -rc; return -1; }
    gen_begin(0, modify);
    for (;;) {
        lg_menu();
        k = lg_key();
        if (k < 0) break;
        if (k == 0x13B) { G.help = !G.help; continue; }
        n = G.menu == LG_OPT ? 7 : G.menu == LG_CON ? G.dim[1] : 2;
        i = G.sel[0];
        if ((rc = gen_move(k, 3, n)) != 0) {
            if (rc == 2) G.v07 = 0;
            else if (G.menu == LG_OPT) G.v07 &= ~(1 << i | 1 << G.sel[0]);
            continue;
        }
        if (G.menu == LG_CON && (k == 14 || k == 21)) {
            /* q04: ^N opens an empty line at the bar, ^U takes the line out. */
            i = G.sel[1];
            if (k == 14) for (n = 15; n > i; n--) rt_memcpy(G.line[n], G.line[n - 1], sizeof G.line[0]);
            else for (n = i; n < 15; n++) rt_memcpy(G.line[n], G.line[n + 1], sizeof G.line[0]);
            G.line[k == 14 ? i : 15][0] = 0;
            G.sel[1] = 0;
            G.changed = 1;
            continue;
        }
        if (k == 27) { if (lg_ask(16)) break; G.v07 = 0; continue; }
        if (k != 13) continue;
        if (G.menu == LG_OPT) {
            if (!G.sel[0]) {
                G.size = (G.size + 1) % 5;
                G.v07 = 0x7E; G.changed = 1;
                for (i = 0; i < 6; i++) G.dim[i] = lg_sdim[G.size][i];
                if (G.sel[1] >= G.dim[1]) G.sel[1] = G.dim[1] - 1;
            } else { lg_int(G.sel[0]); G.v07 &= ~(1 << G.sel[0]); }
        } else if (G.menu == LG_CON) {
            lg_conrow(G.sel[1], 0x78);
            gen_expr(G.line[G.sel[1]], LG_W, G.sel[1] + 2, 50, 28, GX_LIST);
        }
        else if (G.sel[2]) { if (lg_ask(0)) break; G.v07 = 0; }
        else {
            /* l01: Save with nothing changed writes no file. */
            if (G.changed && (rc = lg_save()) != 0) { *ec = rc; break; }
            break;
        }
    }
    return gen_leave(*ec);
}

/* ---- CREATE REPORT and MODIFY REPORT, the report designer (GOLDEN-MASTER item 5) ----
 * Captured from genuine III+ 1.1 under the screen mint, CLIENTS.DBF in use:
 *   p01 the five menus, the Report Format box that replaces the help box
 *       once Columns is visited, Esc and its question;
 *   p02 the Options bar and its nine help lines;
 *   p03 the title box, a column's contents and heading, the saved .FRM;
 *   p04 the Groups menu: three rows until a group expression is set, six
 *       after; the summary toggle;
 *   p05 a numeric column (width, decimals and total from the field), the
 *       width entry, PgDn to a new column;
 *   p06 two columns, PgUp/PgDn, Locate, the saved .FRM and REPORT FORM;
 *   p07 integer entry, the four toggles and the option byte they save;
 *   p08 MODIFY REPORT loads p03's file; a C column's picture keeps the
 *       value's width; the saved file and REPORT FORM;
 *   p09 CREATE REPORT of an existing file loads it; F1 swaps the help box
 *       and the Report Format box;
 *   p10 a group and a sub-group, the "Enter new value." heading entry, the
 *       heap order (each level's heading before its expression) and the
 *       grouped REPORT FORM;
 *   q02 to q38 the field menu, the keys of an expression and of the boxes,
 *       ^N and ^U on a column, widths, pictures, margins and scrolling of
 *       the Report Format box, and the numbers of the strings in the file.
 * The .FRM is frm.md's 1990-byte record with the expression numbers the
 * footer holds at 0x7AC (title, group, subgroup, group heading, subgroup
 * heading; 0xFFFF none), as the three Sample_Programs .FRMs and p03/p06/p07
 * show; a column's heading is 0xFFFF when it has none. The genuine file
 * carries RAM leftovers between the heap and the column table, after the
 * columns and in each column's fifth byte; they are written blank here. */
#define RG_COLS 24
#define RG_HL   60      /* a title or heading line (q18), in a box 36 cells wide (p03) */
#define RG_HT   (4 * (RG_HL + 1))
#define RG_BW   36
static IBASE_OVL_DATA(generate) const char rg_oitem[9][28] = {
    "Page title", "Page width (positions)", "Left margin", "Right margin", "Lines per page",
    "Double space report", "Page eject before printing", "Page eject after printing", "Plain page" };
static IBASE_OVL_DATA(generate) const char rg_ohelp[9][80] = {
    "Enter up to four lines of text to be displayed at the top of each report page.",
    "Enter the number of characters in the report width.",
    "Enter the number of spaces for the left margin.",
    "Enter the number of spaces for the right margin.",
    "Enter the number of lines to display on each page.",
    "Choose whether or not to double space the report.",
    "Choose whether or not the printer will form-feed before the report is printed.",
    "Choose whether or not the printer will form-feed after the report is printed.",
    "Choose whether or not the report will contain page numbers and system date." };
static IBASE_OVL_DATA(generate) const char rg_gitem[6][24] = {
    "Group on expression", "Group heading", "Summary report only", "Page eject after group",
    "Sub-group on expression", "Sub-group heading" };
/* p04 shows the first three, p10 the fifth, q35 the fourth and sixth. */
static IBASE_OVL_DATA(generate) const char rg_ghelp[6][81] = {
    "Enter a field or expression on which to break for the first level of subtotals.",
    "Enter text to display at the beginning of each group.",
    "Choose whether or not to omit detail lines.",
    "Choose whether or not the printer will form-feed after each group.",
    "Enter a field or expression on which to break for the second level of subtotals.",
    "Enter text to be displayed at the beginning of each sub-group." };
static IBASE_OVL_DATA(generate) const char rg_citem[5][20] = {
    "Contents", "Heading", "Width", "Decimal places", "Total this column" };
static IBASE_OVL_DATA(generate) const char rg_chelp[5][72] = {
    "Enter a field or expression to display in the indicated report column.",
    "Enter up to four lines of text to display above the indicated column.",
    "Enter the number of characters for the column width.",
    "Enter the number of decimal places to display for this column.",
    "Choose whether or not to total this column." };
typedef struct {
    char x[RG_X + 1], h[4][RG_HL + 1];
    int w, dec, tot, num, vw, vd, pic;           /* pic: the picture's X, D, L or M */
    uint8_t n[2];                               /* contents' and heading's numbers, rg_keep */
} rg_col;
typedef struct {
    int opt[4], tog[4], sum, eject, fmt, ncol, cur, nord, scroll, follow;
    uint8_t num[5], ord[55];                    /* title, then g[]; see rg_keep */
    char title[4][RG_HL + 1], g[4][RG_X + 1];   /* group, heading, subgroup, heading */
    rg_col col[RG_COLS + 1];
} rg_state;
static rg_state *rg_p;          /* acquired for one CREATE or MODIFY REPORT */
#define P (*rg_p)
/* A string of the report has a number (0 here none, else one more than the
 * file's): the lowest free one when it is first entered, given back when it
 * is emptied or its column goes. The file's heap holds the strings in the
 * order they were last entered (q06, q38). */
static IBASE_OVL_TEXT(generate) void rg_keep(uint8_t *n, int on)
{
    int i, k;
    if (!on == !*n) return;
    if (!on) {
        for (i = 0; P.ord[i] != *n; i++) ;
        for (P.nord--; i < P.nord; i++) P.ord[i] = P.ord[i + 1];
        *n = 0;
        return;
    }
    for (k = 1;; k++) {
        for (i = 0; i < P.nord && P.ord[i] != k; i++) ;
        if (i == P.nord) break;
    }
    P.ord[P.nord++] = *n = (uint8_t)k;
}
static IBASE_OVL_TEXT(generate) int rg_any(char t[4][RG_HL + 1]) { return t[0][0] || t[1][0] || t[2][0] || t[3][0]; }
/* Every entry in the Groups menu gives back all four strings and numbers
 * them again: heading, group, sub-group heading, sub-group, the empty ones
 * left out but for the sub-group heading, which a group always has (q02,
 * q34 to q37, p10). */
static IBASE_OVL_TEXT(generate) void rg_groups(void)
{
    static IBASE_OVL_DATA(generate) const uint8_t order[4] = { 1, 0, 3, 2 };
    int i;
    for (i = 1; i < 5; i++) rg_keep(&P.num[i], 0);
    for (i = 0; i < 4; i++) rg_keep(&P.num[1 + order[i]], P.g[order[i]][0] || (i == 2 && P.g[0][0]));
}
/* Lines joined with ';', trailing empty lines dropped (frm.md Sec 3). */
static IBASE_OVL_TEXT(generate) void rg_join(char *d, char t[4][RG_HL + 1])
{
    int i, n = 0, last = -1;
    for (i = 0; i < 4; i++) if (t[i][0]) last = i;
    for (i = 0; i <= last; i++) {
        if (i) d[n++] = ';';
        rt_memcpy(d + n, t[i], (uint32_t)lg_len(t[i])); n += lg_len(t[i]);
    }
    d[n] = 0;
}
/* The first n cells of the joined lines (p03, q02, q18). */
static IBASE_OVL_TEXT(generate) void rg_lines(char *d, char t[4][RG_HL + 1], int n)
{
    char j[RG_HT];
    int l;
    rg_join(j, t);
    l = lg_len(j);
    rt_memcpy(d, j, (uint32_t)(l < n ? l : n));
}

static IBASE_OVL_TEXT(generate) int rg_items(void)
{
    if (G.menu == RG_OPT) return 9;
    if (G.menu == RG_GRP) return P.g[0][0] ? 6 : 3;
    if (G.menu == RG_COL) return P.col[P.cur].num ? 5 : 3;
    if (G.menu == RG_LOC) return P.ncol ? P.ncol : 1;
    return 2;
}
static IBASE_OVL_TEXT(generate) void rg_optrow(int i, int a)
{
    char b[36];
    rt_memset(b, ' ', 36);
    rt_memcpy(b + 1, rg_oitem[i], (uint32_t)lg_len(rg_oitem[i]));
    if (!i) rg_lines(b + 28, P.title, 8);
    else if (i < 5) gen_num(b + 28, P.opt[i - 1], 3);
    else rt_memcpy(b + 28, P.tog[i - 5] ? "Yes" : "No ", 3);
    lg_put(i + 2, 1, a, b, 36);
}
static IBASE_OVL_TEXT(generate) void rg_grprow(int i, int a)
{
    char b[51];
    int on = i < 3 || P.g[0][0], l;
    rt_memset(b, ' ', 51);
    rt_memcpy(b + 1, rg_gitem[i], (uint32_t)lg_len(rg_gitem[i]));
    if (i == 2 || (i == 3 && on)) rt_memcpy(b + 26, (i == 2 ? P.sum : P.eject) ? "Yes" : "No ", 3);
    else if (i != 3) {
        const char *s = P.g[i < 2 ? i : i - 2];
        l = lg_len(s);
        rt_memcpy(b + 26, s, (uint32_t)(l < 25 ? l : 25));
    }
    /* p01/p04: a row not yet open shows only its first cell in 0F. */
    lg_put(i + 2, 17, a, b, on ? 51 : 1);
    if (!on) lg_put(i + 2, 18, 7, b + 1, 50);
}
static IBASE_OVL_TEXT(generate) void rg_colrow(int i, int a)
{
    char b[58];
    rg_col *c = &P.col[P.cur];
    int on = i < 3 || c->num, l;
    rt_memset(b, ' ', 58);
    rt_memcpy(b + 1, rg_citem[i], (uint32_t)lg_len(rg_citem[i]));
    if (!i) { l = lg_len(c->x); rt_memcpy(b + 22, c->x, (uint32_t)(l < 36 ? l : 36)); }
    else if (i == 1) rg_lines(b + 22, c->h, 36);
    else if (i == 2) gen_num(b + 22, c->w, 3);
    else if (on) { if (i == 3) gen_num(b + 22, c->dec, 3); else rt_memcpy(b + 22, c->tot ? "Yes" : "No ", 3); }
    lg_put(i + 2, 21, a, b, on ? 58 : 1);
    if (!on) lg_put(i + 2, 22, 7, b + 1, 57);
}
/* Row r of a heading in the box: a line longer than the column goes on in
 * the next row (q50, q51). Its cells left, *s them. */
static IBASE_OVL_TEXT(generate) int rg_hrow(const rg_col *q, int r, const char **s)
{
    int i, l, last = 0;
    for (i = 0; i < 4; i++) if (q->h[i][0]) last = i;
    for (i = 0; i <= last; i++) {
        *s = q->h[i];
        for (l = lg_len(*s); ; l -= q->w, *s += q->w, r--) {
            if (!r) return l;
            if (!q->w || l <= q->w) break;
        }
        r--;
    }
    return 0;
}
/* The Report Format box, rows 13-20 (p01, p03, p05, p06): '>' for the left
 * margin, each column's heading cells and a blank, '-' to the right margin
 * and '<' for that (q33);
 * under the rule each column's picture. A column without a width shows '?'
 * (q06, q28). The box shows 78 cells of the page: the column being edited
 * starts at cell 45 at the latest (q15, q17). The page moves when another
 * column is chosen or this one is edited, not when an option changes (q48, q49). */
static IBASE_OVL_TEXT(generate) void rg_format(void)
{
    char b[80];
    int r, j, c, k, s = P.opt[1], edge = P.opt[0] - P.opt[2];
    for (j = 0; j < P.cur; j++) s += P.col[j].w + 1;
    if (s > edge) s = edge;
    k = s > 45 ? s - 45 : 0;
    if (P.follow) { P.scroll = k; P.follow = 0; }
    s = P.scroll - 1;                           /* the page's cell under column 0 of the box */
    rt_memset(b, 0xC4, 80);
    b[0] = (char)0xDA; b[79] = (char)0xBF; rt_memcpy(b + 4, "Report Format", 13);
    lg_put(13, 0, 7, b, 80);
#define RG_CELL(p, ch) do { int q_ = (p) - s; if (q_ > 0 && q_ < 79) b[q_] = (char)(ch); } while (0)
    for (r = 0; r < 5; r++) {
        if (r == 4) {
            rt_memset(b, 0xC4, 80); b[0] = (char)0xC3; b[79] = (char)0xB4;
            lg_put(18, 0, 7, b, 80);
        }
        rt_memset(b, ' ', 80);
        b[0] = b[79] = (char)0xB3;
        if (!r) for (c = 0; c < P.opt[0]; c++) RG_CELL(c, c < P.opt[1] ? '>' : c < edge ? '-' : '<');
        c = P.opt[1];
        for (j = 0; j < P.ncol; j++) {
            rg_col *q = &P.col[j];
            const char *h = 0;
            int l = r < 4 ? rg_hrow(q, r, &h) : q->w;
            if (!r) for (k = 0; k <= q->w; k++) RG_CELL(c + k, ' ');
            if (!r && !q->w && c < edge) RG_CELL(c, '?');
            for (k = 0; k < l && k < q->w; k++) {
                int p = k - (q->w - q->vw), ch;
                /* p05: a numeric column shows its value's picture right-aligned,
                 * in '#' while it is totalled and in '9' when it is not; p08,
                 * q15: any other shows its value's own width. */
                if (r < 4) ch = h[k];
                else if (q->num) ch = p < 0 ? ' ' : q->dec && p == q->vw - q->dec - 1 ? '.' : q->tot ? '#' : '9';
                else ch = k >= q->vw ? ' ' : q->pic == 'D' ? "mm/dd/yy"[k] : q->pic == 'L' ? ".L."[k] : q->pic;
                RG_CELL(c + k, ch);
            }
            /* q51: the point of a picture cut on the left stays. */
            if (r == 4 && q->num && q->dec && q->w <= q->dec) RG_CELL(c + q->w - q->dec - 1, '.');
            c += q->w + 1;
        }
        lg_put(r < 4 ? 14 + r : 19, 0, 7, b, 80);
    }
#undef RG_CELL
    rt_memset(b, 0xC4, 80); b[0] = (char)0xC0; b[79] = (char)0xD9;
    lg_put(20, 0, 7, b, 80);
}
static IBASE_OVL_TEXT(generate) void rg_menu(void)
{
    int i, s = G.sel[G.menu], n = rg_items();
    for (i = 1; i < (P.fmt ? 13 : 21); i++) lg_fill(i, 0, 7, ' ', 80);     /* p09 */
    if (P.fmt) rg_format(); else lg_helpbox();
    lg_bar();
    lg_status(G.menu == RG_COL ? -(P.cur + 1) : s + 1, n);
    if (G.menu == RG_OPT) {
        lg_box(1, 0, 11, 37);
        for (i = 0; i < 9; i++) rg_optrow(i, i == s ? 0x78 : 0x0F);
        lg_center(23, 0x0F, s >= 5 ? rg_text[R_CHANGE] : lg_text[T_NAV]);
        lg_center(24, 7, rg_ohelp[s]);
        lg_cursor(s + 2, 1);
    } else if (G.menu == RG_GRP) {
        lg_box(1, 16, 8, 68);
        for (i = 0; i < 6; i++) rg_grprow(i, i == s ? 0x78 : 0x0F);
        lg_center(23, 0x0F, s == 2 || s == 3 ? rg_text[R_CHANGE] : lg_text[T_NAV]);
        lg_center(24, 7, rg_ghelp[s]);
        lg_cursor(s + 2, 17);
    } else if (G.menu == RG_COL) {
        lg_box(1, 20, 7, 79);
        for (i = 0; i < 5; i++) rg_colrow(i, i == s ? 0x78 : 0x0F);
        lg_center(23, 0x0F, s == 4 ? rg_text[R_CHANGE] : rg_text[R_CNAV]);
        lg_center(24, 7, rg_chelp[s]);
        lg_cursor(s + 2, 21);
    } else if (G.menu == RG_LOC) {
        lg_box(1, 47, n + 2, 78);
        if (!P.ncol) lg_put(2, 48, 0x78, " No columns defined.          ", 30);
        for (i = 0; i < P.ncol; i++) {
            char b[30];
            int l = lg_len(P.col[i].x);
            rt_memset(b, ' ', 30);
            rt_memcpy(b + 1, P.col[i].x, (uint32_t)(l < 28 ? l : 28));
            lg_put(i + 2, 48, i == s ? 0x78 : 0x0F, b, 30);
        }
        lg_center(23, 0x0F, lg_text[T_NAV]);
        lg_center(24, 7, rg_text[R_LOC]);
        lg_cursor(s + 2, 48);
    } else {
        lg_box(1, 61, 4, 72);
        lg_put(2, 62, s ? 0x0F : 0x78, " Save     ", 10);
        lg_put(3, 62, s ? 0x78 : 0x0F, " Abandon  ", 10);
        lg_center(23, 0x0F, lg_text[T_NAV]);
        lg_center(24, 7, lg_text[s ? T_ABANDON : T_SAVE]);
        lg_cursor(s + 2, 62);
    }
}
/* Four lines of text in the 36-cell box at rows r0..r0+5, cols 39-78 (p03;
 * q12, q18, q19). Enter and a full line go on to the next line, from the
 * fourth back to the menu; Up and Down keep the cell; Home and Left at a
 * line's start go to the last cell shown of the line above. ^End, or leaving
 * the box at either end or by a key it does not use, keeps the text; Esc
 * does not. */
static IBASE_OVL_TEXT(generate) void rg_memo(char t[4][RG_HL + 1], int r0, const char *prompt)
{
    char b[4][RG_HL + 1], w[RG_BW];
    int ln = 0, pos = 0, k, i, off[4] = { 0, 0, 0, 0 };
    rt_memcpy(b, t, sizeof b);
    lg_box(r0, 39, r0 + 5, 78);
    lg_center(23, 0x0F, prompt);
    for (i = 0; i < 4; i++) {
        int l = lg_len(b[i]);
        rt_memset(w, ' ', RG_BW);
        rt_memcpy(w, b[i], (uint32_t)(l < RG_BW ? l : RG_BW));
        lg_put(r0 + 1 + i, 40, 7, " ", 1);
        lg_put(r0 + 1 + i, 41, 0x70, w, RG_BW);
        lg_put(r0 + 1 + i, 77, 7, " ", 1);
    }
    while (ln >= 0 && ln < 4) {
        k = gen_edit(b[ln], RG_HL, r0 + 1 + ln, 41, RG_BW, &pos, &off[ln], 0);
        if (k < 0 || k == 27) return;
        if (k == 14 || k == 21) continue;               /* q12: ^N and ^U do nothing here */
        if (k == 13 || k == GL_FULL || k == 0x150 || k == 0x14D || k == 0x14F || k == 6 || k == 4) {
            ln++;
            if (k != 0x150) pos = 0;
        } else if (k == 0x148) ln--;
        else if (k == 0x147 || k == 0x14B || k == 1 || k == 19) {
            if (--ln >= 0) pos = off[ln] + RG_BW - 1;
        } else break;
    }
    rt_memcpy(t, b, sizeof b);
    G.changed = 1;
}
/* A column's picture follows its value (p03, p05, q15). 1 when it has none. */
static IBASE_OVL_TEXT(generate) int rg_value(rg_col *c)
{
    xb_val v;
    int ec;
    c->num = 0; c->vd = 0; c->vw = c->w; c->pic = 'X';
    if (!c->x[0]) return 1;
    if (xb_interp_eval(R.ip, c->x, &v, &ec)) { c->vw = 30; return 0; }     /* q29: taken unchecked */
    c->num = v.t == XB_N;
    if (v.t == XB_N) { c->vw = v.num_width; c->vd = v.num_dec; }
    else if (v.t == XB_C) c->vw = v.u.c.len;
    else if (v.t == XB_D) { c->vw = 8; c->pic = 'D'; }
    else if (v.t == XB_L) { c->vw = 3; c->pic = 'L'; }
    else { c->vw = 30; c->pic = 'M'; }
    return 0;
}
/* A column is at least as wide as its heading (q06, q28). */
static IBASE_OVL_TEXT(generate) void rg_widen(rg_col *c)
{
    int i, n;
    for (i = 0; i < 4; i++) if ((n = lg_len(c->h[i])) > c->w) c->w = n;
}
/* The cells the other columns leave for this one. */
static IBASE_OVL_TEXT(generate) int rg_left(void)
{
    int i, room = P.opt[0] - P.opt[2] - P.opt[1] - 1;
    for (i = 0; i < P.ncol; i++) if (i != P.cur) room -= P.col[i].w + 1;
    return room > 0 ? room : 0;
}
/* A typed width or a heading that needs more gets a message and what is
 * left (q50, q51). */
static IBASE_OVL_TEXT(generate) void rg_cap(rg_col *c)
{
    int left = rg_left();
    if (c->w <= left) return;
    lg_center(23, 0x0F, rg_text[R_WIDE]); lg_cursor(23, 68);
    (void)lg_key();
    c->w = left;
}
/* ^N opens an empty column before this one, ^U takes it out (q06, q28). */
static IBASE_OVL_TEXT(generate) void rg_shift(int in)
{
    int i;
    if (P.cur >= P.ncol || (in && P.ncol >= RG_COLS)) return;
    if (in) for (i = P.ncol++; i > P.cur; i--) P.col[i] = P.col[i - 1];
    else for (rg_keep(&P.col[P.cur].n[0], 0), rg_keep(&P.col[P.cur].n[1], 0), P.ncol--, i = P.cur; i < P.ncol; i++) P.col[i] = P.col[i + 1];
    if (in || P.cur == P.ncol) rt_memset(&P.col[P.cur], 0, sizeof P.col[0]);
    if (G.sel[RG_COL] >= rg_items()) G.sel[RG_COL] = 0;
    G.changed = 1;
}
static IBASE_OVL_TEXT(generate) void rg_enter(void)
{
    int s = G.sel[G.menu], v;
    rg_col *c = &P.col[P.cur];
    if (G.menu == RG_OPT) {
        /* The ranges in genuine III+'s RANGE messages: page width 1-500, left
         * margin 0-499, right margin 0-500, lines 1-500; a column's width
         * 1-500, its decimal places 0-16. */
        static IBASE_OVL_DATA(generate) const uint8_t lo[4] = { 1, 0, 0, 1 };
        if (!s) { rg_optrow(0, 0x78); lg_put(2, 28, 0x70, "\x10", 1);
                  rg_memo(P.title, 3, rg_text[R_TITLE]); rg_keep(&P.num[0], 0); rg_keep(&P.num[0], rg_any(P.title)); }
        else if (s < 5) {
            int was = P.opt[s - 1];
            char shown[4];
            /* A page without room for text is refused, and the field opens
             * again (q39, q47, q48). One too narrow for the columns gets the
             * second message alone and is kept (q49). Each waits for a key. */
            while ((v = gen_int(s + 2, 28, 3, P.opt[s - 1], lo[s - 1], s == 2 ? 499 : 500, rg_ohelp[s])) >= 0) {
                int i, room, used = 0;              /* each column and its blank (q50) */
                P.opt[s - 1] = v;
                room = P.opt[0] - P.opt[1] - P.opt[2];
                for (i = 0; i < P.ncol; i++) used += P.col[i].w + 1;
                if (room >= 1 && used <= room) break;
                gen_num(shown, v, 3); lg_put(s + 2, 29, 0x70, shown, 3);
                if (room < 1) {
                    lg_center(23, 0x0F, rg_text[R_ROOM]); lg_cursor(23, 75);
                    if (lg_key() < 0) break;
                }
                lg_center(23, 0x0F, rg_text[R_NARROW]); lg_cursor(23, 74);
                if (lg_key() < 0 || room >= 1) break;
            }
            if (v < 0) P.opt[s - 1] = was;
        } else { P.tog[s - 5] = !P.tog[s - 5]; G.changed = 1; }
    } else if (G.menu == RG_GRP) {
        if (s == 2) { P.sum = !P.sum; G.changed = 1; }
        else if (s == 3) { P.eject = !P.eject; G.changed = 1; }
        else { rg_grprow(s, 0x78); 
            v = s < 2 ? s : s - 2;
            gen_expr(P.g[v], RG_X, s + 2, 42, 25, s & 1 ? GX_TEXT : GX_EXPR);
            rg_groups();
        }
    } else if (G.menu == RG_COL) {
        if (!s) {
            rg_colrow(0, 0x78);
            if (gen_expr(c->x, RG_X, 2, 42, 36, GX_EXPR)) {
                if (rg_value(c)) c->w = c->dec = c->tot = c->vw = 0;       /* q37: emptied */
                else {
                    /* q15, q31, q33: text takes at most 30 cells, and any
                     * column no more than the page has left. */
                    int room = rg_left();
                    c->w = c->num || c->vw < 30 ? c->vw : 30;
                    if (c->w > room) c->w = room;
                    c->dec = c->vd; c->tot = c->num;
                }
                rg_widen(c);
                if (P.cur == P.ncol && c->x[0]) P.ncol++;
            }
        } else if (s == 1) {
            char was[4][RG_HL + 1], now[4][RG_HL + 1];
            rt_memcpy(was, c->h, sizeof was); v = c->w;
            rg_colrow(1, 0x78); lg_put(3, 42, 0x70, "\x10", 1);
            rg_memo(c->h, 8, rg_text[R_HEAD]);
            rg_widen(c);
            if (c->w > rg_left()) {           /* q50: the message is over the box as it was */
                int w = c->w;
                rt_memcpy(now, c->h, sizeof now); rt_memcpy(c->h, was, sizeof was); c->w = v;
                for (v = 8; v < 13; v++) lg_fill(v, 0, 7, ' ', 80);
                P.follow = 1; rg_format();
                rt_memcpy(c->h, now, sizeof now); c->w = w;
                rg_cap(c);
            }
        } else if (s == 2) { if ((v = gen_int(4, 42, 3, c->w, 1, 500, rg_chelp[2])) >= 0) {
            char shown[4];
            gen_num(shown, v, 3); lg_put(4, 43, 0x70, shown, 3);
            c->w = v; rg_cap(c); } }
        else if (s == 3) { if ((v = gen_int(5, 42, 3, c->dec, 0, 16, rg_chelp[3])) >= 0) c->dec = v; }
        else { c->tot = !c->tot; G.changed = 1; }
        P.follow = 1;
        /* Any edit stores the column's strings again, the heading after the
         * contents (q38, q51 ... q54); the heading's own only itself (q06). */
        if (s != 1) rg_keep(&c->n[0], 0);
        rg_keep(&c->n[1], 0);
        if (s != 1) rg_keep(&c->n[0], c->x[0]);
        rg_keep(&c->n[1], rg_any(c->h));
    } else if (G.menu == RG_LOC) {
        if (P.ncol) { P.follow = 1; P.cur = s; G.menu = RG_COL; G.sel[RG_COL] = 0; }
    }
}
static IBASE_OVL_TEXT(generate) void rg_put16(int o, int v) { R.frm[o] = (uint8_t)v; R.frm[o + 1] = (uint8_t)(v >> 8); }
static IBASE_OVL_TEXT(generate) int rg_save(void)
{
    uint8_t *f = R.frm;
    char t[RG_HT];
    int heap = 0, i, j, k, c;
    rt_memset(f, 0, RP_FRM);
    f[0] = 2;
    for (i = 0; i < P.nord; i++) {
        const char *q = t;
        int l;
        k = P.ord[i];
        for (j = 0; j < 5 && P.num[j] != k; j++) ;
        if (!j) rg_join(t, P.title);
        else if (j < 5) q = P.g[j - 1];
        else {
            for (c = 0; P.col[c].n[0] != k && P.col[c].n[1] != k; c++) ;
            if (P.col[c].n[0] == k) q = P.col[c].x; else rg_join(t, P.col[c].h);
        }
        l = lg_len(q) + 1;
        if (heap + l > 0x68C - 0xE0) return 50;
        rt_memcpy(f + 0xE0 + heap, q, (uint32_t)l);
        rg_put16(2 + 2 * k, l); rg_put16(0x70 + 2 * k, heap);
        heap += l;
    }
    /* A number not given is 0xFFFF: P.num is title, group, group heading,
     * subgroup, subgroup heading; the footer has both headings last. */
    for (i = 0; i < 5; i++) rg_put16(0x7AC + 2 * i, P.num[i == 2 ? 3 : i == 3 ? 2 : i] - 1);
    rt_memset(f + 0x68C, ' ', 0x7AC - 0x68C);
    for (i = 0; i < P.ncol; i++) {
        int o = 0x68C + 12 * i;
        rg_put16(o, P.col[i].w); rg_put16(o + 2, 1);
        f[o + 5] = P.col[i].tot ? 'Y' : 'N';
        rg_put16(o + 6, P.col[i].dec); rg_put16(o + 8, P.col[i].n[0] - 1); rg_put16(o + 10, P.col[i].n[1] - 1);
    }
    rg_put16(2, heap);
    rg_put16(0x7B6, P.opt[0]); rg_put16(0x7B8, P.opt[3]); rg_put16(0x7BA, P.opt[1]); rg_put16(0x7BC, P.opt[2]);
    rg_put16(0x7BE, P.ncol);
    f[0x7C0] = P.tog[0] ? 'Y' : 'N'; f[0x7C1] = P.sum ? 'Y' : 'N'; f[0x7C2] = P.eject ? 'Y' : 'N';
    f[0x7C3] = (uint8_t)((P.tog[1] ? 0 : 1) | P.tog[2] << 1 | P.tog[3] << 2);      /* p07 */
    rg_put16(0x7C4, 2);
    if (ibase_file_begin(&R.output, R.pal, R.fn)) return 29;
    if (R.pal->write(R.pal, R.output.fd, f, RP_FRM) != RP_FRM) { ibase_file_abort(&R.output); return 29; }
    return ibase_file_commit(&R.output, 0) ? 29 : 0;
}
/* String k of a loaded .FRM into d (split on ';' when lines). */
static IBASE_OVL_TEXT(generate) int rg_get(int k, char *d, int max, char t[4][RG_HL + 1])
{
    int len, off, i, j = 0, ln = 0;
    const char *s;
    if (d) d[0] = 0;
    if (t) rt_memset(t, 0, 4 * (RG_HL + 1));
    if (k == 0xFFFF) return 0;
    if (k >= 55) return 1;
    len = gen_u16(4 + 2 * k); off = gen_u16(0x72 + 2 * k);
    if (!len || off + len > gen_u16(2) || R.frm[0xE0 + off + len - 1]) return 1;
    s = (const char *)R.frm + 0xE0 + off;
    for (i = 0; s[i]; i++) {
        if (d) { if (i < max) d[i] = s[i], d[i + 1] = 0; continue; }
        if (s[i] == ';') { if (++ln == 4) break; j = 0; }
        else if (j < RG_HL) t[ln][j++] = s[i];
    }
    return 0;
}
/* CREATE REPORT of an existing file: 1 loaded, 0 absent, -code bad.
 * (p08, p09). */
static IBASE_OVL_TEXT(generate) int rg_load(void)
{
    int i, n;
    pal_fd fd = R.pal->open(R.pal, R.fn, PAL_RD);
    if (fd < 0) return fd == -PAL_ENOENT ? 0 : -29;
    n = R.pal->read(R.pal, fd, R.frm, RP_FRM);
    if (R.pal->close(R.pal, fd)) return -29;
    if (n >= 0 && n < RP_FRM) return -4;                /* q40 */
    P.ncol = gen_u16(0x7BE);
    if (n != RP_FRM || gen_u16(0) != 2 || gen_u16(0x7C4) != 2 || P.ncol > RG_COLS) return -50;
    if (rg_get(gen_u16(0x7AC), 0, 0, P.title)) return -50;
    for (i = 0; i < 4; i++) if (rg_get(gen_u16(0x7AE + 2 * (i == 1 ? 2 : i == 2 ? 1 : i)), P.g[i], RG_X, 0)) return -50;
    for (i = 0; i < P.ncol; i++) {
        int o = 0x68C + 12 * i;
        rg_col *c = &P.col[i];
        if (rg_get(gen_u16(o + 8), c->x, RG_X, 0) || rg_get(gen_u16(o + 10), 0, 0, c->h)) return -50;
        c->w = gen_u16(o); c->dec = gen_u16(o + 6); c->tot = R.frm[o + 5] == 'Y';
        (void)rg_value(c);
    }
    for (i = 0; i < 5; i++) P.num[i] = (uint8_t)(gen_u16(0x7AC + 2 * (i == 2 ? 3 : i == 3 ? 2 : i)) + 1);
    for (i = 0; i < P.ncol; i++) for (n = 0; n < 2; n++) P.col[i].n[n] = (uint8_t)(gen_u16(0x694 + 12 * i + 2 * n) + 1);
    /* The strings in use, in heap order. A number used twice is refused. */
    for (i = 0; i < 5 + 2 * P.ncol; i++) {
        int k = i < 5 ? P.num[i] : P.col[(i - 5) / 2].n[(i - 5) & 1], j;
        if (!k) continue;
        for (j = 0; j < P.nord; j++) if (P.ord[j] == k) return -50;
        for (j = P.nord++; j && gen_u16(0x70 + 2 * P.ord[j - 1]) > gen_u16(0x70 + 2 * k); j--) P.ord[j] = P.ord[j - 1];
        P.ord[j] = (uint8_t)k;
    }
    P.opt[0] = gen_u16(0x7B6); P.opt[3] = gen_u16(0x7B8); P.opt[1] = gen_u16(0x7BA); P.opt[2] = gen_u16(0x7BC);
    P.tog[0] = R.frm[0x7C0] == 'Y'; P.sum = R.frm[0x7C1] == 'Y'; P.eject = R.frm[0x7C2] == 'Y';
    P.tog[1] = !(R.frm[0x7C3] & 1); P.tog[2] = R.frm[0x7C3] >> 1 & 1; P.tog[3] = R.frm[0x7C3] >> 2 & 1;
    return 1;
}
static IBASE_OVL_TEXT(generate) int rg_run(int modify, const char *args, int *ec)
{
    int k, n, rc;
    ibase_pal_t *p = xb_interp_pal(R.ip);
    if ((rc = gen_open(args, ".FRM")) != 0) { *ec = rc; return -1; }
    if (!(rg_p = (rg_state *)p->acquire(p, sizeof P))) { *ec = 43; return -1; }
    rt_memset(&P, 0, sizeof P);
    P.opt[0] = 80; P.opt[1] = 8; P.opt[3] = 58; P.tog[1] = 1;
    if ((rc = rg_load()) < 0) { p->release(p, rg_p); rg_p = 0; *ec = -rc; return -1; }
    gen_begin(1, modify);
    for (;;) {
        rg_menu();
        k = lg_key();
        if (k < 0) break;
        if (k == 0x13B) { P.fmt = !P.fmt; continue; }              /* p09 */
        n = rg_items();
        if (G.menu == RG_COL && (k == 0x149 || k == 0x151)) {       /* p05, p06 */
            P.follow = 1;
            if (k == 0x149 && P.cur) P.cur--;
            if (k == 0x151 && P.cur < P.ncol && P.cur < RG_COLS - 1) P.cur++;
            if (P.cur == P.ncol) rt_memset(&P.col[P.cur], 0, sizeof P.col[0]);
            G.sel[RG_COL] = 0;                                      /* q51 */
            continue;
        }
        if (gen_move(k, 5, n)) { if (G.menu == RG_COL) P.fmt = 1; continue; }      /* p01, q30 */
        if (G.menu == RG_COL && (k == 14 || k == 21)) { rg_shift(k == 14); continue; }
        if (k == 27) { if (lg_ask(P.fmt ? 13 : 16)) break; continue; }
        if (k != 13) continue;
        if (G.menu != RG_EXIT) { rg_enter(); continue; }
        if (G.sel[RG_EXIT]) { if (lg_ask(0)) break; continue; }
        if (G.changed && (rc = rg_save()) != 0) *ec = rc;
        break;
    }
    G.kind = DS_LABEL;
    p->release(p, rg_p); rg_p = 0;
    return gen_leave(*ec);
}

/* Overlay GENERATE: k = 2 CREATE LABEL, 3 MODIFY LABEL, 4 CREATE REPORT,
 * 5 MODIFY REPORT, 6 CREATE VIEW, 7 MODIFY VIEW, 8 CREATE QUERY,
 * 9 MODIFY QUERY. */
static IBASE_OVL_TEXT(generate) int generate_ovl_entry(int k, xb_interp *ip, const char *args, int *ec)
{
    (void)ip;
    if (k >= 8) return qd_run(k == 9, args, ec) ? -INTERP_ERR_EVAL : CMD_OK;
    if (k >= 6) return vd_run(k == 7, args, ec) ? -INTERP_ERR_EVAL : CMD_OK;
    if (k >= 4) return rg_run(k == 5, args, ec) ? -INTERP_ERR_EVAL : CMD_OK;
    return lg_run(k == 3, args, ec) ? -INTERP_ERR_EVAL : CMD_OK;
}
IBASE_OVL_HEADER(generate, IBASE_OVL_GENERATE, generate_ovl_entry);

/* Overlay REPORT (initech-5etom.1; docs/design/ibase-overlays.md Sec 3):
 * k = 0 REPORT FORM, 1 LABEL FORM; the result is exactly what
 * report_cmd_hook returned for that verb before the split. */
static IBASE_OVL_TEXT(report) int report_ovl_entry(int k, xb_interp *ip, const char *args, int *ec)
{
    (void)ip;
    if (k) return lbl_run(args, ec) ? -INTERP_ERR_EVAL : CMD_OK;
    return rp_run(args, ec) ? -INTERP_ERR_EVAL : CMD_OK;
}
IBASE_OVL_HEADER(report, IBASE_OVL_REPORT, report_ovl_entry);

/* The page the designers leave: blank, the next line on row 1 (q07, q08). */
static void gen_clear(xb_interp *ip)
{
    ibase_pal_t *p = xb_interp_pal(ip);
    xb_ctx *x = xb_interp_ctx(ip);
    char b[80];
    int i;
    if (!p->paint || !p->set_attr) return;
    rt_memset(b, ' ', 80);
    p->set_attr(p, 7);
    /* Under STATUS ON the bar and the line below it stay (q62). */
    for (i = 0; i < (x->set_status ? 22 : 25); i++) (void)p->paint(p, (uint8_t)i, 0, b, 80);
    (void)p->paint(p, 0, 0, "", 0);
    x->screen_row = 0; x->screen_col = 0; x->screen_cleared = 1;
    ibase_status_repaint(ip);
}
/* A form file's name typed at the console: its first word (q09), the key that
 * ended it. */
static int gen_read_name(ibase_pal_t *p, int kind, char *buf, int cap)
{
    const char *q = kind == DS_QUERY ? "Query" : kind == DS_VIEW ? "view" : kind ? "report" : "label";
    int i, n = 0, k;
    p->conout(p, "\r\nEnter ", 8);
    p->conout(p, q, rt_strlen(q));
    p->conout(p, " file name: ", kind == DS_QUERY ? 11 : 12);
    for (;;) {
        k = ibase_get_read_key(p);
        if (k < 0 || k == IBASE_KEY_ESC || k == IBASE_KEY_ENTER) break;
        if (k == IBASE_KEY_BS) { if (n) { n--; p->conout(p, "\b \b", 3); } }
        else if (k >= 32 && k < 127 && n < cap - 1) { buf[n++] = (char)k; p->conout(p, buf + n - 1, 1); }
    }
    buf[n] = 0;
    for (i = 0; buf[i] == ' '; i++) ;
    for (n = 0; buf[i] && buf[i] != ' '; ) buf[n++] = buf[i++];
    buf[n] = 0;
    return k;
}
/* What CREATE and MODIFY LABEL and REPORT ask before the designer opens, as
 * genuine III+ (q07, q08, q09): a database when none is in use, then the
 * file's name when the command gives none. Enter alone or Esc ends the
 * command. A ? needs a catalog, and there is none: error 122. 1 to go on
 * with the name in buf, 0 done, -1 with *ec. */
static int gen_ask(xb_interp *ip, int kind, const char *args, char *buf, int cap, int *ec)
{
    ibase_pal_t *p = xb_interp_pal(ip);
    int rc, k;
    if (kind < DS_VIEW && (rc = xb_interp_ensure_table(ip, ec)) <= 0) { gen_clear(ip); return rc; }
    if (*args == '?') { gen_clear(ip); xb_interp_ctx(ip)->error_tail = (uint16_t)rt_strlen(args); *ec = 122; return -1; }
    if (*args) return 2;
    if (!p->paint || !p->conin_char) { *ec = 16; return -1; }
    k = gen_read_name(p, kind, buf, cap);
    if (k == IBASE_KEY_ENTER && buf[0]) return 1;
    gen_clear(ip);
    if (k == IBASE_KEY_ESC && kind != DS_VIEW) p->conout(p, "\r\n*** INTERRUPTED ***", 21);
    return 0;
}
static int report_cmd_hook(void *user, xb_interp *ip, const char *verb,
                           const char *args, int *err_code)
{
    int k;
    (void)user;
    /* CREATE/MODIFY LABEL and REPORT; owner C's CREATE/MODIFY STRUCTURE hook passes these. */
    while (*args == ' ') args++;
    if ((rp_word(verb, "CREATE") || rp_word(verb, "MODIFY")) && rp_word(args, "LABEL"))
        k = rp_word(verb, "MODIFY") ? 3 : 2;
    else if ((rp_word(verb, "CREATE") || rp_word(verb, "MODIFY")) && rp_word(args, "REPORT"))
        k = rp_word(verb, "MODIFY") ? 5 : 4;
    else if ((rp_word(verb, "CREATE") || rp_word(verb, "MODIFY")) && rp_word(args, "VIEW"))
        k = rp_word(verb, "MODIFY") ? 7 : 6;                  /* FROM ENVIRONMENT is cmd/view_file.c's */
    else if ((rp_word(verb, "CREATE") || rp_word(verb, "MODIFY")) && rp_word(args, "QUERY"))
        k = rp_word(verb, "MODIFY") ? 9 : 8;
    else if (rp_word(verb, "LABEL")) k = 1;
    else if (rp_word(verb, "REPORT")) k = 0;
    else return CMD_UNKNOWN;
    R.ip = ip;
    *err_code = 0;
    if (k >= 2) {
        char name[65];
        int rc;
        while (*args && *args != ' ') args++;                 /* LABEL or REPORT, perhaps cut to four letters */
        while (*args == ' ') args++;
        if (k >= 8) {                                         /* one name and no more (qd30) */
            const char *t = args;
            while (*t && *t != ' ') t++;
            while (*t == ' ') t++;
            if (*t) { gen_clear(ip); xb_interp_ctx(ip)->error_tail = (uint16_t)rt_strlen(t); *err_code = 10; return -INTERP_ERR_EVAL; }
        }
        rc = gen_ask(ip, (k - 2) / 2, args, name, sizeof name, err_code);
        if (rc <= 0) return rc == INTERP_RC_CANCEL || rc == INTERP_RC_QUIT ? rc : rc ? -INTERP_ERR_EVAL : CMD_OK;
        if (rc == 1) args = name;
        /* A query asks for its own name first, then for the database (qd29). */
        if (k >= 8 && (rc = xb_interp_ensure_table(ip, err_code)) <= 0) { gen_clear(ip); return rc; }
        rc = IBASE_OVL_CALL(IBASE_OVL_GENERATE, generate_ovl_entry, k, ip, args, err_code);
        if (rc < 0 && (k >= 6 || *err_code == 4 || *err_code == 50 || *err_code == 54)) gen_clear(ip);   /* q40 */
        return rc;
    }
    /* LABEL FORM and REPORT FORM without a name ask for one (q57, q60). */
    char form[72] = "FORM ";
    const char *t = args + rp_word(args, "FORM");
    ibase_pal_t *p = xb_interp_pal(ip);
    while (*t == ' ') t++;
    if (k && !*args) { *err_code = 1; return -INTERP_ERR_EVAL; }   /* REPORT alone asks, LABEL alone does not (cmd-p04-bare2) */
    if ((t != args || !*args) && !*t && p->paint && p->conin_char) {
        if (gen_read_name(p, !k, form + 5, 65) != IBASE_KEY_ENTER || !form[5]) return CMD_OK;
        args = form;
    }
    return IBASE_OVL_CALL(IBASE_OVL_REPORT, report_ovl_entry, k, ip, args, err_code);
}

int report_register(xb_interp *ip);
int report_register(xb_interp *ip)
{
    return xb_interp_add_cmd_hook(ip, report_cmd_hook, (void *)0);
}
