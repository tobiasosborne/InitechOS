/*
 * os/flair/finder_windows.c -- the R3 Finder DISK WINDOWS (THE ARTIFACT).
 *
 * beads: initech-tdnl.10 (GUI remediation R3.3 "disk windows").
 * Ref:   os/flair/finder_windows.h -- the contract, the layering rule, the
 *          binding seam, the LOCKED grid + name-ladder conventions, the serial
 *          marker list (including the FINDER-OPEN-VOLUME re-key) and every
 *          stated deviation from the design document;
 *        docs/design/GUI-remediation-R3-finder-design.md F1.1/F1.2/F1.3,
 *          F2-3/F2-4, F3.1/F3.2/F3.3, F5.2;
 *        os/apps/ref_tenant.c (the arena-carved WindowRecord + region bundles,
 *          and the contRgn INTERSECT updateRgn repaint this file mirrors);
 *        os/flair/finder_desktop.c (the trackers + the ONE icon painter).
 *
 * Artifact C per ADR-0002: freestanding, no allocation outside the tenant's
 * arenas, no libc, deterministic, ASCII-only.
 *
 * MUTANT KNOBS (contract; -D on this TU only, from the Makefile, never a real
 * build). Each perturbs the IMPLEMENTATION, never the oracle's hand-authored
 * expectations:
 *   FINDER_WIN_MUT_SINGLETON_DUP    -- the spatial-singleton lookup always
 *                                      misses, so reopening a folder builds a
 *                                      SECOND window for it (design F5.2's
 *                                      named SPATIAL_DUP mutant).
 *   FINDER_WIN_MUT_VOLLABEL_SHOWN   -- the volume-label skip is compiled out,
 *                                      so the volume name leaks into the
 *                                      listing as a document icon (F1.1).
 *   FINDER_WIN_MUT_CLEANUP_UNSORTED -- Clean Up assigns grid cells in REVERSE
 *                                      record order, so the snap is no longer
 *                                      row-major (F3.3).
 *   FINDER_WIN_MUT_TRASH_ROOT       -- the Trash window opens over the ROOT
 *                                      directory instead of \TRASH (bead
 *                                      initech-tdnl.39).
 *   FINDER_WIN_MUT_EMPTY_NO_CONFIRM -- Empty Trash purges at dispatch, with
 *                                      no confirm (bead initech-6k12).
 *   FINDER_WIN_MUT_PURGE_KEEPS_VIEWS -- Empty Trash removes folders but never
 *                                      retires their windows (the pre-L002
 *                                      purge; bead initech-uios).
 *   FINDER_WIN_MUT_VIEW_UNCHECKED   -- a write through a window view skips the
 *                                      identity re-resolve (bead initech-uios).
 */
#include "finder_windows_private.h"
/* ADR-0014 lane 2: destructive operations and alert wording are in
 * finder_windows.c. Window/event/model code and callbacks stay here. */
#include "finder_ops.h"

#include "flair_look.h"         /* flair_look_pixel_depth -- the ONE seam      */
#include "blitter.h"            /* blitter_fill_rect_clipped (the content fill)*/
#include "heap.h"               /* flair_alloc / FLAIR_CLASS_HANDLE            */
#include "finder_list_titles.h"
#include "event_model.h"        /* EventRecord, updateEvt / keyDown            */
#include "window_record.h"      /* documentKind                                */
#include "chicago12.h"          /* chicago12_advance -- the alert's word wrap  */

/* NO PANIC MACRO HERE, DELIBERATELY. Every failure this file can meet is a
 * CONDITION, not a programming error: the window table is full, the binding
 * refused, a directory would not enumerate, the name ladder is exhausted. Each
 * one returns a named finder_win_status_t and the caller (os/initechdos/kmain.c)
 * says so on serial. The one genuine invariant violation -- the tenant's
 * records arena being too small for the shell -- is reported by returning 1
 * from open(), which FlairProcess_launch turns into a launch failure and kmain
 * turns into a loud halt (contract, at the layer that owns the console).
 * ------------------------------------------------------------------------- */

/* ===========================================================================
 * Small libc-free helpers (contract).
 * ===========================================================================*/

void fw_zero(void *dst, uint32_t n)
{
    uint8_t *b = (uint8_t *)dst;
    for (uint32_t i = 0u; i < n; i++) b[i] = 0u;
}

/* Size policy: keep the shared Finder operations out of their callers. */
#pragma GCC optimize ("no-inline-functions", "no-inline-small-functions", "no-inline-functions-called-once", "no-tree-loop-distribute-patterns")

static char fw_upper(char c)
{
    return (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
}

/* ONE case-insensitive 8.3 ordering for Arrange and list views.
 * Ref: design F1.1 (FAT names), tdnl.67 Arrange's stable name ordering. */
static int fw_name_compare(const char *a, const char *b)
{
    if (a == (const char *)0) a = "";
    if (b == (const char *)0) b = "";
    while (*a != '\0' && fw_upper(*a) == fw_upper(*b)) { a++; b++; }
    return ((unsigned char)fw_upper(*a) > (unsigned char)fw_upper(*b)) -
           ((unsigned char)fw_upper(*a) < (unsigned char)fw_upper(*b));
}

/* Arrange and list ordering share the SAME stable rank rule (tdnl.67). */
static int fw_rank_before(int comparison, int candidate, int index)
{
    return comparison < 0 || (comparison == 0 && candidate < index);
}

static uint32_t fw_len(const char *s)
{
    uint32_t n = 0u;
    if (s == (const char *)0) return 0u;
    while (s[n] != '\0') n++;
    return n;
}

/* Case-insensitive 8.3 compare (FAT names are case-insensitive). */
int fw_ieq(const char *a, const char *b)
{
    if (a == (const char *)0 || b == (const char *)0) return 0;
    while (*a != '\0' && fw_upper(*a) == fw_upper(*b)) { a++; b++; }
    return fw_upper(*a) == fw_upper(*b);
}

int finder_win_is_service(finder_dir_id_t dir_start, const char *name83)
{
    return finder_dir_is_root(dir_start) &&
           (fw_ieq(name83, FINDER_SVC_TRASH_NAME) ||
            fw_ieq(name83, FINDER_SVC_DB_NAME));
}

void fw_copy83(char *dst, const char *src)
{
    uint32_t i = 0u;
    if (src != (const char *)0) {
        while (i < (uint32_t)(FINDER_DESK_NAME_MAX - 1) && src[i] != '\0') {
            dst[i] = src[i];
            i++;
        }
    }
    while (i < (uint32_t)FINDER_DESK_NAME_MAX) dst[i++] = '\0';
}

int fw_slot_ok(const finder_shell_t *sh, int slot)
{
    return sh != (const finder_shell_t *)0 &&
           slot >= 0 && slot < sh->window_cap && sh->windows[slot].open;
}

int finder_shell_storage_init(finder_shell_t *sh, flair_heap_t *records,
                               flair_heap_t *icons)
{
    uint32_t n;
    if (!sh || !records || !icons) return -1;
    n = flair_heap_avail(records) / (uint32_t)sizeof(finder_window_t);
    if (n > FINDER_WIN_MAX) n = FINDER_WIN_MAX;
    while (n) {
        sh->windows = flair_alloc(records, FLAIR_CLASS_HANDLE,
                                  n * (uint32_t)sizeof(finder_window_t));
        if (sh->windows) break;
        n--;
    }
    if (!n) return -1;
    sh->window_cap = (uint16_t)n;
    sh->icon_heap = icons;
    fw_zero(sh->windows, n * (uint32_t)sizeof(finder_window_t));
    return 0;
}

/* Attach one region bundle to its caller-supplied backing (the ref_tenant
 * rgn_attach idiom; the engine never mallocs). */
static void fw_rgn_attach(finder_win_rgn_t *s)
{
    s->r.rows       = s->rows;
    s->r.cap_rows   = FINDER_WIN_RGN_ROWS;
    s->r.x_pool     = s->pool;
    s->r.x_pool_cap = FINDER_WIN_RGN_POOL;
    region_set_empty(&s->r);
}

/* ===========================================================================
 * 9. PURE HELPERS
 * ===========================================================================*/

int finder_win_has_extension(const char *name83, const char *ext)
{
    uint32_t n = fw_len(name83);
    return n >= 4u && name83[n - 4u] == '.' && fw_ieq(name83 + n - 3u, ext);
}

finder_icon_kind_t finder_win_kind_of(const char *name83, uint8_t attribute)
{
    if ((attribute & (uint8_t)FINDER_ATTR_DIRECTORY) != 0u)
        return FINDER_ICON_FOLDER;

    /* DOS 3.30 uses COM and EXE for programs. Turbo Initech ships as an
     * extended InitechMZ image with a .COM name (installed-pair audit). */
    if (finder_win_has_extension(name83, "EXE") ||
        finder_win_has_extension(name83, "COM"))
        return FINDER_ICON_APP;

    return FINDER_ICON_FILE;
}

int finder_win_skip_entry(uint8_t attribute)
{
    /* The FAT layer deliberately passes volume-label entries through
     * (fat12.h :: fat12_read_root_dir); skipping them is the FINDER's job. A
     * VFAT long-name slot (attr == 0x0F) is already filtered by that layer, and
     * it would test TRUE here anyway -- both are correct outcomes. */
    return ((attribute & (uint8_t)FINDER_ATTR_VOLLABEL) != 0u) ? 1 : 0;
}

/* tdnl.44 pure preparation; finder_windows.h documents the source boundary.
 * Captured pixels: mint-results-008 Sec6 (Name and Size lists).
 * Keep design F1.3's bit0=list, and reuse its existing kind=4 codec. */
uint16_t finder_win_view_choose(uint16_t bits, uint16_t menu_item)
{
    uint16_t mode;
    switch (menu_item) {
    case 1: mode = FINDER_VIEW_ICONS; break;
    case 2: mode = FINDER_VIEW_SMALL; break;
    case 3: mode = FINDER_VIEW_NAME; break;
    case 4: mode = FINDER_VIEW_SIZE; break;
    case 5: mode = FINDER_VIEW_KIND; break;
    case 7: mode = FINDER_VIEW_DATE; break;
    default: return bits;
    }
    return (uint16_t)((bits & (uint16_t)~FINDER_VIEW_MASK) | mode);
}

int finder_win_list_compare(const finder_list_key_t *a,
                             const finder_list_key_t *b, uint16_t bits)
{
    uint32_t x = 0u, y = 0u;
    if (a == (const finder_list_key_t *)0 || b == (const finder_list_key_t *)0)
        return 0;
    switch (bits & FINDER_VIEW_MASK) {
    case FINDER_VIEW_SIZE:
        if ((a->attribute ^ b->attribute) & FINDER_ATTR_DIRECTORY)
            return (a->attribute & FINDER_ATTR_DIRECTORY) ? 1 : -1;
        x = a->size; y = b->size;
        if (x != y) return x > y ? -1 : 1;
        break;
    case FINDER_VIEW_KIND:
        x = (uint32_t)finder_win_kind_of(a->name83, a->attribute);
        y = (uint32_t)finder_win_kind_of(b->name83, b->attribute);
        break;
    case FINDER_VIEW_DATE:
        /* FAT's packed year/month/day/hour/minute/2-second fields are
         * monotonically ordered as unsigned words. Ref: fat12.h time API. */
        x = ((uint32_t)a->date << 16) | a->time;
        y = ((uint32_t)b->date << 16) | b->time;
        break;
    default: break;
    }
    if (x != y) return x < y ? -1 : 1;
    return fw_name_compare(a->name83, b->name83);
}

int finder_win_list_rank(const finder_list_key_t *keys, int n, int index,
                          uint16_t bits)
{
    int rank = 0;
    if (keys == (const finder_list_key_t *)0 || index < 0 || index >= n)
        return -1;
    /* Same rank-by-comparison mechanism as Arrange. Do not shuffle the icon
     * array: selection and drag trackers retain indices into that array. */
    for (int j = 0; j < n; j++) {
        int c = finder_win_list_compare(&keys[j], &keys[index], bits);
        if (fw_rank_before(c, j, index)) rank++;
    }
    return rank;
}

int finder_win_list_column(rgn_rect_t header, const int16_t widths[4],
                            int16_t scroll_x, int column, rgn_rect_t *out)
{
    int32_t left, right;
    if (widths == (const int16_t *)0 || out == (rgn_rect_t *)0 ||
        column < 0 || column >= FINDER_VIEW_COLUMNS || scroll_x < 0 ||
        header.left >= header.right || header.top >= header.bottom) return 0;
    for (int i = 0; i < FINDER_VIEW_COLUMNS; i++)
        if (widths[i] <= 0) return 0;
    left = (int32_t)header.left - scroll_x;
    for (int i = 0; i < column; i++) left += widths[i];
    right = left + widths[column];
    if (left < header.left) left = header.left;
    if (right > header.right) right = header.right;
    if (left >= right) return 0;
    *out = header;
    out->left = (int16_t)left;
    out->right = (int16_t)right;
    return 1;
}

uint16_t finder_win_list_header(uint16_t bits, rgn_rect_t header,
                                 const int16_t widths[4], int16_t scroll_x,
                                 int16_t x, int16_t y)
{
    if ((bits & 1u) == 0u) return bits; /* design F1.3 bit0 = list */
    for (int col = 0; col < FINDER_VIEW_COLUMNS; col++) {
        rgn_rect_t r;
        if (finder_win_list_column(header, widths, scroll_x, col, &r) &&
            x >= r.left && x < r.right && y >= r.top && y < r.bottom)
            return finder_win_view_choose(bits,
                    (uint16_t)(col == 0 ? 3 : col == 1 ? 7 : col == 2 ? 4 : 5));
    }
    return bits;
}

/* Captured Mac OS8.1 geometry, mint-results-008 Sec6. Reuse the Finder's
 * enumeration indices, rank sorter, selection and the two WindowScroll bars.
 * Physical column order is Name, Date Modified, Size, Kind. */
static const int16_t fw_list_widths[4] = {234,178,70,123};
static __attribute__((noinline)) int fw_sync_list(finder_window_t *w, rgn_rect_t c);
static __attribute__((noinline)) void fw_paint_list(finder_window_t *w, const bitmap_t *dst,
                            const region_t *clip);
static __attribute__((noinline)) int fw_sync_list(finder_window_t *w, rgn_rect_t c)
{
    int small = (w->view_bits & FINDER_VIEW_MASK) == FINDER_VIEW_SMALL;
    int ret = 0;
    int width = small ? 234 : 605;
    if (w->scroll.owner == &w->rec) {
        w->scroll.axis[WSCROLL_V].line=19;
        int vm=w->scroll.axis[WSCROLL_V].max, hm=w->scroll.axis[WSCROLL_H].max;
        wscroll_set_extent(&w->scroll.axis[WSCROLL_V], (int)w->view.n*19,
                            c.bottom-c.top-(small?0:20));
        wscroll_set_extent(&w->scroll.axis[WSCROLL_H],width,c.right-c.left);
        if (vm!=w->scroll.axis[WSCROLL_V].max || hm!=w->scroll.axis[WSCROLL_H].max ||
            w->applied_sx!=w->scroll.axis[WSCROLL_H].value ||
            w->applied_sy!=w->scroll.axis[WSCROLL_V].value)
            ret |= FINDER_SYNC_SCROLL;
        w->applied_sx=w->scroll.axis[WSCROLL_H].value;
        w->applied_sy=w->scroll.axis[WSCROLL_V].value;
    }
    finder_list_key_t *keys=w->keys;
    if(!keys) { w->view.bounds=c; return ret; }
    for(int i=0;i<(int)w->view.n;i++) {
        keys[i].name83=w->icons[i].name; keys[i].size=w->meta[i].size;
        keys[i].date=w->meta[i].date; keys[i].time=w->meta[i].time;
        keys[i].attribute=w->meta[i].attribute;
    }
    for (int i=0;i<(int)w->view.n;i++) {
        int x=c.left+28-w->applied_sx;
        int y=c.top+(small?0:20)+finder_win_list_rank(keys,w->view.n,i,w->view_bits)*19+1-w->applied_sy;
        if (w->icons[i].x!=x || w->icons[i].y!=y) ret|=FINDER_SYNC_ICONS;
        w->icons[i].x=(int16_t)x; w->icons[i].y=(int16_t)y;
    }
    w->view.bounds=c;
    return ret;
}

int finder_win_set_view(finder_window_t *w,uint16_t bits)
{
    if(!w || !w->open) return 0;
    int changed = w->view_bits != bits;
    w->view_bits=bits;
    if (changed) {
        w->scroll.axis[WSCROLL_H].value=w->scroll.axis[WSCROLL_V].value=0;
        w->applied_sx=w->applied_sy=0;
        if ((bits & FINDER_VIEW_MASK)==FINDER_VIEW_ICONS)
            (void)finder_win_layout_icons(&w->view,w->view.bounds);
    }
    (void)finder_win_sync_geometry(w);
    return changed;
}
int finder_win_header_click(finder_window_t *w,int16_t x,int16_t y)
{
    if(!w || !w->open) return 0;
    rgn_rect_t h=w->view.bounds; h.bottom=h.top+20;
    if(!(w->view_bits & 1u) || x<h.left || x>=h.right || y<h.top || y>=h.bottom)return 0;
    uint16_t bits=finder_win_list_header(w->view_bits,h,fw_list_widths,w->applied_sx,x,y);
    (void)finder_win_set_view(w,bits);
    return 1; /* a click on the current header is consumed too */
}
int finder_win_content_hit(finder_window_t *w,int16_t x,int16_t y)
{
    if(!w || !w->open) return -1;
    (void)finder_win_sync_geometry(w);
    if((w->view_bits & FINDER_VIEW_MASK)==0) return finder_desk_hit(&w->view,x,y);
    rgn_rect_t c=w->view.bounds;
    if(x<c.left || x>=c.right || y<c.top+((w->view_bits&1)?20:0) || y>=c.bottom) return -1;
    for(int i=0;i<(int)w->view.n;i++)
        if(y>=w->icons[i].y-1 && y<w->icons[i].y+18) return i;
    return -1;
}

/* A clipped fill names semantic roles only. */
static void fw_box(const bitmap_t *dst,const region_t *clip,int x,int y,int w,int h,int part)
{
    rgn_rect_t r={(int16_t)y,(int16_t)x,(int16_t)(y+h),(int16_t)(x+w)};
    blitter_fill_rect_clipped(dst,r,flair_look_pixel_depth(dst->bpp,part),clip);
}
static char *fw_num(char *p,uint32_t v)
{
    char b[10];int n=0;
    do {b[n++]=(char)('0'+v%10);v/=10;}while(v);
    while(n)*p++=b[--n];
    *p=0; return p;
}
/* Mac OS 8.1 mac-list-names.png and Apple HIG (1992) p.221: Name columns
 * abbreviate in the middle, preserving both ends. Never used by icon view. */
void finder_win_list_name(const char *name, int width, char *out)
{
    int n=0, left, right;
    while (name && name[n] && n<FINDER_ICON_NAME_MAX-1) { out[n]=name[n]; n++; }
    out[n]=0;
    if(finder_desk_text_width(out)<=width) return;
    if(width<finder_desk_text_width("...")) {out[0]=0;return;}
    left=(n+1)/2; right=left;
    do {
        int k=0;
        if(left>n-right) left--; else right++;
        for(int j=0;j<left;j++) out[k++]=name[j];
        out[k++]='.';out[k++]='.';out[k++]='.';
        for(int j=right;j<n;j++) out[k++]=name[j];
        out[k]=0;
    } while(finder_desk_text_width(out)>width);
}

static __attribute__((noinline)) void fw_cell_text(const bitmap_t *dst,const region_t *clip,rgn_rect_t col,
                            int x,int y,const char *s,int part)
{
    /* Keep each string inside its column and the fixed header. The shared
     * label painter owns glyph clipping; advance clipping is done here. */
    char b[48]; int n=0, pen=x;
    while(*s && n<47) {
        char one[2]={*s,0};int adv=finder_desk_text_width(one);
        if(pen>=col.left && pen+adv<col.right) b[n++]=*s;
        else if(pen>=col.right)break;
        else x+=adv;
        pen+=adv;s++;
    }
    b[n]=0;
    if(y+9>=col.top && y<col.bottom)
        finder_desk_text(dst,x,y,b,flair_look_pixel_depth(dst->bpp,part),clip);
}
static __attribute__((noinline)) void fw_paint_list(finder_window_t *w,const bitmap_t *dst,const region_t *clip)
{
    rgn_rect_t c=w->view.bounds, body=c;
    int small=(w->view_bits & FINDER_VIEW_MASK)==FINDER_VIEW_SMALL;
    int origin=c.left-w->applied_sx;
    int sort=(w->view_bits & FINDER_VIEW_MASK);
    int scol=sort==FINDER_VIEW_DATE?1:sort==FINDER_VIEW_SIZE?2:sort==FINDER_VIEW_KIND?3:0;
    body.top+=(small?0:20);
    fw_box(dst,clip,c.left,body.top,c.right-c.left,c.bottom-body.top,FLAIR_PART_PLAT_TROUGH);
    if(!small) {
        rgn_rect_t r;
        if(finder_win_list_column(c,fw_list_widths,w->applied_sx,scol,&r))
            fw_box(dst,clip,r.left,body.top,r.right-r.left,c.bottom-body.top,FLAIR_PART_PLAT_FACE);
    }
    for(int i=0;i<(int)w->view.n;i++) {
        int row=w->icons[i].y-1;
        if(row+19<=body.top || row>=body.bottom)continue;
        if(row+18>=body.top && row+18<body.bottom)
            fw_box(dst,clip,c.left,row+18,c.right-c.left,1,FLAIR_PART_CONTENT);
        if(w->icons[i].selected)
            fw_box(dst,clip,c.left,row,c.right-c.left,18,FLAIR_PART_FRAME);
        int ink=w->icons[i].selected?FLAIR_PART_CONTENT:FLAIR_PART_FRAME;
        /* Native16 app/doc/folder cells: paired-background mask recovery,
         * independent PNG gate; same icon blitter and colour policy seam. */
        int icon_x=w->icons[i].x;
        finder_desk_small_icon(dst,(int16_t)icon_x,w->icons[i].y,w->icons[i].kind,clip);
        char size[16],date[32];
        if(w->icons[i].kind==FINDER_ICON_FOLDER){size[0]='-';size[1]='-';size[2]=0;}
        else {char *p=fw_num(size,w->meta[i].size/1024u+(w->meta[i].size%1024u!=0));*p++='K';*p=0;}
        char *p=fw_num(date,1980u+(w->meta[i].date>>9));*p++='-';
        p=fw_num(p,(w->meta[i].date>>5)&15);*p++='-';p=fw_num(p,w->meta[i].date&31);*p++=' ';
        p=fw_num(p,w->meta[i].time>>11);*p++=':';unsigned min=(w->meta[i].time>>5)&63;
        *p++=(char)('0'+min/10);*p++=(char)('0'+min%10);*p=0;
        int left=origin;
        for(int col=0;col<(small?1:4);col++) {
            rgn_rect_t cell=body;cell.left=(int16_t)(left<c.left?c.left:left);
            cell.right=(int16_t)(left+fw_list_widths[col]>c.right?c.right:left+fw_list_widths[col]);
            const char *t=col==0?w->icons[i].name:col==1?date:col==2?size:
                w->icons[i].kind==FINDER_ICON_FOLDER?"folder":w->icons[i].kind==FINDER_ICON_APP?"application program":"Application document";
            char name[FINDER_ICON_NAME_MAX+3];
            if(col==0) {
                finder_win_list_name(t,fw_list_widths[0]-50,name);
                t=name;
            }
            int x=col==0?origin+49:col==2?left+58-finder_desk_text_width(t):left+12;
            fw_cell_text(dst,clip,cell,x,row+4,t,ink);
            left+=fw_list_widths[col];
        }
    }
    if(!small) {
        int left=origin;
        for(int col=0;col<4;col++) {
            int width=fw_list_widths[col], pressed=col==scol;
            int face=pressed?FLAIR_PART_PLAT_WIDGET_EDGE:FLAIR_PART_PLAT_FRAME_FACE;
            rgn_rect_t r;
            if(finder_win_list_column(c,fw_list_widths,w->applied_sx,col,&r)) {
                /* Exact capture bevel as20 rectangular runs instead of a
                 * pixel classifier. Rows: top, face17, inset, bottom;
                 * columns: left, highlight, face, shadow, right. */
                static const uint8_t bevel[2][4][5] = {
                    {
                        {FLAIR_PART_PLAT_INACTIVE_TEXT,FLAIR_PART_CONTENT,FLAIR_PART_CONTENT,FLAIR_PART_PLAT_FRAME_FACE,FLAIR_PART_LIST_EDGE},
                        {FLAIR_PART_PLAT_INACTIVE_TEXT,FLAIR_PART_CONTENT,FLAIR_PART_PLAT_FRAME_FACE,FLAIR_PART_HILITE_TEXT,FLAIR_PART_LIST_EDGE},
                        {FLAIR_PART_PLAT_INACTIVE_TEXT,FLAIR_PART_PLAT_FRAME_FACE,FLAIR_PART_HILITE_TEXT,FLAIR_PART_HILITE_TEXT,FLAIR_PART_LIST_EDGE},
                        {FLAIR_PART_HILITE_FRAME,FLAIR_PART_LIST_EDGE,FLAIR_PART_LIST_EDGE,FLAIR_PART_LIST_EDGE,FLAIR_PART_LIST_EDGE}
                    },{
                        {FLAIR_PART_LIST_PRESSED_EDGE,FLAIR_PART_HILITE_FRAME,FLAIR_PART_HILITE_FRAME,FLAIR_PART_PLAT_STRIPE_DARK,FLAIR_PART_LIST_PRESSED_BOTTOM},
                        {FLAIR_PART_LIST_PRESSED_EDGE,FLAIR_PART_HILITE_FRAME,FLAIR_PART_PLAT_WIDGET_EDGE,FLAIR_PART_PLAT_WELL,FLAIR_PART_LIST_PRESSED_BOTTOM},
                        {FLAIR_PART_LIST_PRESSED_EDGE,FLAIR_PART_PLAT_STRIPE_DARK,FLAIR_PART_PLAT_WELL,FLAIR_PART_PLAT_WELL,FLAIR_PART_LIST_PRESSED_BOTTOM},
                        {FLAIR_PART_PLAT_DARK_RING,FLAIR_PART_LIST_PRESSED_BOTTOM,FLAIR_PART_LIST_PRESSED_BOTTOM,FLAIR_PART_LIST_PRESSED_BOTTOM,FLAIR_PART_LIST_PRESSED_BOTTOM}
                    }
                };
                int y=c.top;
                for(int yy=0;yy<4;yy++) {
                    int h=yy==1?17:1, x=left;
                    for(int xx=0;xx<5;xx++) {
                        int w=xx==2?width-4:1, part=bevel[pressed][yy][xx];
                        if(pressed && yy==1 && xx==2)part=face;
                        if(!pressed && col==3 && xx==3 && yy<2)
                            part=yy?FLAIR_PART_PLAT_FRAME_FACE:FLAIR_PART_CONTENT;
                        int l=x<c.left?c.left:x, right=x+w>c.right?c.right:x+w;
                        if(l<right)fw_box(dst,clip,l,y,right-l,h,part);
                        x+=w;
                    }
                    y+=h;
                }
                int tx=left+(col==0?50:col==2?38:12);
                for(int yy=0;yy<8;yy++)for(int xx=0;xx<finder_list_title_width[col];xx++)
                    if((finder_list_title_art[col][yy][xx/8] & (0x80u>>(xx%8))) && tx+xx>=c.left && tx+xx<c.right)
                        fw_box(dst,clip,tx+xx,c.top+5+yy,1,1,FLAIR_PART_FRAME);
            }
            left+=width;
        }
    }

}

rgn_rect_t finder_win_default_frame(int slot)
{
    rgn_rect_t r;
    int i = (slot < 0) ? 0 : (slot % 8); /* restart the on-screen cascade */

    r.left   = (int16_t)(FINDER_WIN_DEFAULT_L + i * FINDER_WIN_CASCADE_DX);
    r.top    = (int16_t)(FINDER_WIN_DEFAULT_T + i * FINDER_WIN_CASCADE_DY);
    r.right  = (int16_t)(r.left + FINDER_WIN_DEFAULT_W);
    r.bottom = (int16_t)(r.top + FINDER_WIN_DEFAULT_H);
    return r;
}

int finder_win_grid_cols(rgn_rect_t c)
{
    int usable = (int)c.right - (int)c.left;
    int cols;
    if (usable < FINDER_GRID_PITCH_X) return 1;   /* always at least one column */
    cols = usable / FINDER_GRID_PITCH_X;
    return (cols < 1) ? 1 : cols;
}

void finder_win_grid_origin(rgn_rect_t c, int i, int16_t *out_x, int16_t *out_y)
{
    int cols = finder_win_grid_cols(c);
    int col, row;

    if (i < 0) i = 0;
    col = i % cols;
    row = i / cols;

    if (out_x != (int16_t *)0)
        *out_x = (int16_t)((int)c.left + FINDER_GRID_INSET_X +
                           col * FINDER_GRID_PITCH_X);
    if (out_y != (int16_t *)0)
        *out_y = (int16_t)((int)c.top + FINDER_GRID_INSET_Y +
                           row * FINDER_GRID_PITCH_Y);
}

typedef struct fw_grid_cursor { int col, row; } fw_grid_cursor_t;

/* Native Finder ordinary columns are 128 pixels apart (mint-008). The fresh
 * mac-long-names capture reserves a whole row for its wide name. Allocate
 * enough columns for each full label, then wrap before the next item. */
static int fw_grid_place(finder_desk_icon_t *icon, rgn_rect_t doc,
                         fw_grid_cursor_t *cursor)
{
    int width=finder_desk_text_width(icon->name)+2*FINDER_LABEL_PAD_X;
    int span=(width+2+FINDER_GRID_PITCH_X-1)/FINDER_GRID_PITCH_X;
    int cols=finder_win_grid_cols(doc);
    int16_t x,y;
    if(span<1) span=1;
    if(cursor->col && cursor->col+span>cols) {cursor->col=0;cursor->row++;}
    x=(int16_t)(doc.left+cursor->col*FINDER_GRID_PITCH_X+
                  span*FINDER_GRID_PITCH_X/2-FINDER_ICON_DIM/2);
    y=(int16_t)(doc.top+FINDER_GRID_INSET_Y+cursor->row*FINDER_GRID_PITCH_Y);
    cursor->col+=span;
    if(cursor->col>=cols) {cursor->col=0;cursor->row++;}
    int moved=icon->x!=x || icon->y!=y;
    icon->x=x;icon->y=y;
    return moved;
}

int finder_win_layout_icons(finder_desk_t *view, rgn_rect_t document)
{
    fw_grid_cursor_t cursor={0,0};
    int moved=0;
    for(int i=0;i<(int)view->n;i++)
        moved+=fw_grid_place(&view->icons[i],document,&cursor);
    return moved;
}

/* ---------------------------------------------------------------------------
 * The New Folder name ladder (finder_windows.h Sec 4 -- the LOCKED convention).
 *
 * `taken` is a 100-bit set: bit 0 == the un-suffixed FINDER_NEWFOLDER_BASE is
 * in use, bit k (2 <= k <= 99) == FINDER_NEWFOLDER_STEM + two digits of k is in
 * use. Lowest free wins; the ladder starts at the un-suffixed name and then
 * counts from 02, so a directory with no NEWFOL* entries always gets
 * "NEWFOLD" -- the same name, every time, on every machine (contract).
 * ------------------------------------------------------------------------- */
typedef struct fw_taken {
    uint8_t bits[FINDER_NEWFOLDER_MAX_N + 1];   /* index 0 and 2..99 are live  */
} fw_taken_t;

static void fw_taken_note(fw_taken_t *t, const char *name)
{
    uint32_t stem = fw_len(FINDER_NEWFOLDER_STEM);
    uint32_t i;
    int n;

    if (name == (const char *)0 || name[0] == '\0') return;

    if (fw_ieq(name, FINDER_NEWFOLDER_BASE)) { t->bits[0] = 1u; return; }

    for (i = 0u; i < stem; i++)
        if (fw_upper(name[i]) != fw_upper(FINDER_NEWFOLDER_STEM[i])) return;
    if (name[stem] < '0' || name[stem] > '9') return;
    if (name[stem + 1u] < '0' || name[stem + 1u] > '9') return;
    if (name[stem + 2u] != '\0') return;         /* an extension is a MISS      */

    n = (name[stem] - '0') * 10 + (name[stem + 1u] - '0');
    if (n >= 2 && n <= FINDER_NEWFOLDER_MAX_N) t->bits[n] = 1u;
}

static finder_win_status_t fw_taken_next(const fw_taken_t *t, char *out)
{
    uint32_t stem = fw_len(FINDER_NEWFOLDER_STEM);
    int n;

    if (out == (char *)0) return FINDER_WIN_ERR_NULL;

    if (!t->bits[0]) { fw_copy83(out, FINDER_NEWFOLDER_BASE); return FINDER_WIN_OK; }

    for (n = 2; n <= FINDER_NEWFOLDER_MAX_N; n++) {
        if (t->bits[n]) continue;
        fw_copy83(out, FINDER_NEWFOLDER_STEM);
        out[stem]      = (char)('0' + (n / 10));
        out[stem + 1u] = (char)('0' + (n % 10));
        out[stem + 2u] = '\0';
        return FINDER_WIN_OK;
    }
    return FINDER_WIN_ERR_NAMES;                 /* fail loud (contract)          */
}

finder_win_status_t finder_win_next_folder_name(
        const char (*existing)[FINDER_DESK_NAME_MAX], int n, char *out)
{
    fw_taken_t t;
    fw_zero(&t, (uint32_t)sizeof t);
    if (existing != (const char (*)[FINDER_DESK_NAME_MAX])0)
        for (int i = 0; i < n; i++) fw_taken_note(&t, existing[i]);
    return fw_taken_next(&t, out);
}

/* ===========================================================================
 * 10. WINDOW OPERATIONS
 * ===========================================================================*/

int finder_win_find(const finder_shell_t *sh, finder_dir_id_t dir_start)
{
    if (sh == (const finder_shell_t *)0) return -1;
    for (int i = 0; i < sh->window_cap; i++)
        if (sh->windows[i].open && sh->windows[i].dir_start == dir_start)
            return i;
    return -1;
}

int finder_win_slot_of(const finder_shell_t *sh, const WindowRecord *w)
{
    if (sh == (const finder_shell_t *)0 || w == (const WindowRecord *)0)
        return -1;
    for (int i = 0; i < sh->window_cap; i++)
        if (sh->windows[i].open && &sh->windows[i].rec == w) return i;
    return -1;
}

int finder_win_front_slot(const finder_shell_t *sh)
{
    if (sh == (const finder_shell_t *)0 || sh->wm == (WindowMgr *)0) return -1;
    /* The z-order runs front-to-back, so the FIRST owned match is the front. */
    for (WindowPtr w = sh->wm->front; w != (WindowPtr)0; w = w->nextWindow) {
        int slot;
        if (!w->visible) continue;
        slot = finder_win_slot_of(sh, w);
        if (slot >= 0) return slot;
    }
    return -1;
}

/* Re-point the tenant's window-group head at the frontmost owned window (or
 * NULL when none remain). process.h uses app->windows for the activateEvt
 * message and for FlairProcess_launch's SelectWindow; the ROUTING demux is
 * refCon-based, so this is bookkeeping, not dispatch -- but a stale head after
 * a close is exactly the 8fhu class of bug, so it is maintained explicitly. */
void fw_refresh_group_head(finder_shell_t *sh)
{
    int slot;
    if (sh == (finder_shell_t *)0 || sh->app == (FlairApp *)0) return;
    slot = finder_win_front_slot(sh);
    sh->app->windows = (slot >= 0) ? &sh->windows[slot].rec : (WindowPtr)0;
}

/* ---- enumeration -> icon records ---------------------------------------- */

typedef struct fw_enum_ctx {
    finder_window_t *w;
    uint16_t         dropped;
    uint32_t         count;
    uint8_t          count_only;
    uint8_t          compare;
    uint8_t          changed;
    finder_dir_id_t  container;
} fw_enum_ctx_t;

/* THE CALLBACK. Everything it needs is copied out HERE, during the call: the
 * formatted name (finder_desk_add copies it), the kind (derived from the
 * attribute byte and the name, both read now), and the entry's own first
 * cluster. Nothing from `e` is retained (finder_windows.h banner). */
static int fw_enum_cb(const finder_dirent_t *e, void *user)
{
    fw_enum_ctx_t *ec = (fw_enum_ctx_t *)user;
    finder_icon_kind_t kind;
    int idx;

    if (e == (const finder_dirent_t *)0 || ec == (fw_enum_ctx_t *)0) return 0;
    if (finder_win_skip_entry(e->attribute)) return 0;
    /* A SUBDIRECTORY's "." and ".." entries are FAT bookkeeping, not items: the
     * Finder never shows them (a period Finder window lists a folder's
     * CONTENTS). Found by bead initech-tdnl.14 on the real guest: the first
     * icon of the APPS window was ".", and double-clicking it "opened" APPS
     * again -- R3.3's host mock carried no dot entries, so it never bit. The
     * root directory has none, so every root listing is unchanged. */
    if (e->name83 != (const char *)0 && e->name83[0] == '.' &&
        (e->name83[1] == '\0' ||
         (e->name83[1] == '.' && e->name83[2] == '\0')))
        return 0;

    /* The Finder's own \TRASH and \DESKTOP.DB are never items (beads
     * initech-tdnl.56/.73/.75; finder_windows.h "THE FINDER'S OWN
     * BOOKKEEPING"). Skipped HERE, before the cap and the grid, so nothing
     * downstream can count, select, arrange or target them. */
    if (finder_win_is_service(ec->w->dir_start, e->name83)) return 0;

    uint32_t row = ec->count++;
    if (ec->compare && !ec->changed) {
        if (row >= ec->w->view.n) {
            ec->changed = 1u;
        } else {
            const finder_desk_icon_t *icon = &ec->w->view.icons[row];
            const finder_win_meta_t *meta = &ec->w->meta[row];
            ec->changed = !fw_ieq(icon->name, e->name83) ||
                meta->size != e->size || meta->date != e->date ||
                meta->time != e->time || meta->attribute != e->attribute ||
                meta->container != ec->container ||
                ((e->attribute & FINDER_ATTR_DIRECTORY) &&
                 icon->dir_start != e->start_cluster);
        }
    }
    if (ec->count_only) return 0;
    if (ec->w->view.n >= ec->w->view.cap) {
        /* The cap bit. Keep counting so the caller can report HOW MANY entries
         * the window is not showing -- a silent truncation is the bug (contract). */
        ec->dropped = (uint16_t)(ec->dropped + 1u);
        return 0;
    }

    kind = finder_win_kind_of(e->name83, e->attribute);
    idx  = finder_desk_add(&ec->w->view, kind, e->name83, 0, 0, 1u);
    if (idx < 0) { ec->dropped = (uint16_t)(ec->dropped + 1u); return 0; }

    ec->w->meta[idx].size = e->size;
    ec->w->meta[idx].date = e->date;
    ec->w->meta[idx].time = e->time;
    ec->w->meta[idx].attribute = e->attribute;
    ec->w->meta[idx].container = ec->container;

    /* A FOLDER's own cluster is the key its window (and its kind=4 view record)
     * live under; everything else keeps 0 (design F3.3). */
    if (kind == FINDER_ICON_FOLDER)
        finder_desk_set_cluster(&ec->w->view, idx, e->start_cluster);
    return 0;
}

/* ===========================================================================
 * 10b. THE GEOMETRY RE-BASE (bead initech-tdnl.34; finder_windows.h Sec 10b)
 * ===========================================================================*/

int finder_win_sync_geometry(finder_window_t *w)
{
    if (w == (finder_window_t *)0 || !w->open ||
        w->rec.contRgn == (region_t *)0)
        return 0;
    rgn_rect_t c;
    int old_ox, old_oy, new_ox, new_oy, dx, dy, ret = 0;
    WindowScroll *ws = (w->scroll.owner == &w->rec) ? &w->scroll
                                                     : (WindowScroll *)0;

    /* Collapsed (windowshade): no content rect exists. Keep the last real one
     * so the expand re-bases against it (finder_windows.h Sec 10b). */
    if (region_is_empty(w->rec.contRgn)) return 0;

    c = region_get_bbox(w->rec.contRgn);

    if ((w->view_bits & FINDER_VIEW_MASK) != FINDER_VIEW_ICONS)
        return fw_sync_list(w, c);

    /* The DOCUMENT origin the icons are laid out under right now (Sec 10c). */
    old_ox = (int)w->view.bounds.left - (int)w->applied_sx;
    old_oy = (int)w->view.bounds.top  - (int)w->applied_sy;

    if (ws != (WindowScroll *)0) {
        /* The ranges, from the icons in DOCUMENT coordinates. */
        int ext_x = 0, ext_y = 0;
        int16_t v0 = ws->axis[WSCROLL_V].value, m0 = ws->axis[WSCROLL_V].max;
        int16_t h0 = ws->axis[WSCROLL_H].value, n0 = ws->axis[WSCROLL_H].max;
        for (int i = 0; i < (int)w->view.n; i++) {
            int r = (int)w->view.icons[i].x - old_ox + FINDER_ICON_DIM +
                    FINDER_GRID_INSET_X;
            int label_right=finder_desk_label_rect(&w->view,i).right-old_ox+8;
            if(label_right>r) r=label_right;
            int b = (int)w->view.icons[i].y - old_oy + FINDER_CELL_H +
                    FINDER_GRID_INSET_Y;
            if (r > ext_x) ext_x = r;
            if (b > ext_y) ext_y = b;
        }
        (void)wscroll_set_extent(&ws->axis[WSCROLL_V], ext_y,
                                 (int)c.bottom - (int)c.top);
        (void)wscroll_set_extent(&ws->axis[WSCROLL_H], ext_x,
                                 (int)c.right - (int)c.left);
        if (ws->axis[WSCROLL_V].value != v0 || ws->axis[WSCROLL_V].max != m0 ||
            ws->axis[WSCROLL_H].value != h0 || ws->axis[WSCROLL_H].max != n0 ||
            ws->axis[WSCROLL_V].value != w->applied_sy ||
            ws->axis[WSCROLL_H].value != w->applied_sx)
            ret |= FINDER_SYNC_SCROLL;
    }

    new_ox = (int)c.left - (ws != (WindowScroll *)0 ? ws->axis[WSCROLL_H].value : 0);
    new_oy = (int)c.top  - (ws != (WindowScroll *)0 ? ws->axis[WSCROLL_V].value : 0);
    dx = new_ox - old_ox;
    dy = new_oy - old_oy;
    if (dx != 0 || dy != 0) {
        for (int i = 0; i < (int)w->view.n; i++) {
            w->view.icons[i].x = (int16_t)((int)w->view.icons[i].x + dx);
            w->view.icons[i].y = (int16_t)((int)w->view.icons[i].y + dy);
        }
        ret |= FINDER_SYNC_ICONS;
    }
    if (c.left != w->view.bounds.left || c.top != w->view.bounds.top ||
        c.right != w->view.bounds.right || c.bottom != w->view.bounds.bottom)
        ret |= FINDER_SYNC_ICONS;
    w->view.bounds = c;
    w->applied_sx = (int16_t)((int)c.left - new_ox);
    w->applied_sy = (int16_t)((int)c.top  - new_oy);
    return ret;
}

rgn_rect_t finder_win_doc_rect(const finder_window_t *w)
{
    rgn_rect_t d = w->view.bounds;
    d.left   = (int16_t)(d.left   - w->applied_sx);
    d.right  = (int16_t)(d.right  - w->applied_sx);
    d.top    = (int16_t)(d.top    - w->applied_sy);
    d.bottom = (int16_t)(d.bottom - w->applied_sy);
    return d;
}

finder_desk_t *finder_win_view(finder_shell_t *sh, int slot)
{
    if (!fw_slot_ok(sh, slot)) return (finder_desk_t *)0;
    (void)finder_win_sync_geometry(&sh->windows[slot]);
    return &sh->windows[slot].view;
}

finder_win_status_t finder_win_reserve_icons(finder_shell_t *sh, int slot,
                                             uint16_t count)
{
    finder_window_t *w;
    finder_desk_icon_t *p;
    uint16_t cap=count?count:1u;
    if(!fw_slot_ok(sh,slot) || !sh->icon_heap) return FINDER_WIN_ERR_NULL;
    w=&sh->windows[slot];
    {
        rgn_rect_t doc=finder_win_doc_rect(w);
        int top=doc.top>0?doc.top:0;
        uint32_t rows=(uint32_t)((32767-top-FINDER_CELL_H)/FINDER_GRID_PITCH_Y+1);
        if(count>rows*(uint32_t)finder_win_grid_cols(doc)) return FINDER_WIN_ERR_MEMORY;
    }
    if(w->icons && cap<=w->view.cap) return FINDER_WIN_OK;
    {
        /* ONE block: icons | meta | list-key scratch (tdnl.61 + tdnl.44). */
        uint32_t mo=((uint32_t)cap*sizeof(finder_desk_icon_t)+3u)&~3u;
        uint32_t ko=mo+(((uint32_t)cap*sizeof(finder_win_meta_t)+3u)&~3u);
        uint8_t *b=flair_alloc(sh->icon_heap,FLAIR_CLASS_GENERAL,
                               ko+(uint32_t)cap*sizeof(finder_list_key_t));
        if(!b) return FINDER_WIN_ERR_MEMORY;
        p=(finder_desk_icon_t *)b;
        finder_win_meta_t *m=(finder_win_meta_t *)(b+mo);
        for(uint16_t i=0;i<w->view.n;i++) { p[i]=w->icons[i]; m[i]=w->meta[i]; }
        if(w->icons) flair_free(sh->icon_heap,FLAIR_CLASS_GENERAL,w->icons);
        w->icons=p; w->view.icons=p; w->view.cap=cap;
        w->meta=m; w->keys=(finder_list_key_t *)(b+ko);
    }
    return FINDER_WIN_OK;
}

int finder_shell_trash_dir(const finder_shell_t *sh, finder_dir_id_t dir)
{
    if (!sh || !sh->have_fs || !sh->fs.trash_dir) return -1;
    return sh->fs.trash_dir(sh->fs.user, finder_dir_drive(dir, sh->volume_drive));
}

int finder_shell_trash_origin(const finder_shell_t *sh, finder_dir_id_t dir,
                              const char *name83)
{
    unsigned drive = finder_dir_drive(dir, sh->volume_drive);
    for (uint16_t i = 0; i < sh->n_origins; i++)
        if (finder_dir_drive(sh->origins[i].dir_start, sh->volume_drive) == drive &&
            fw_ieq(sh->origins[i].name83, name83))
            return (int)i;
    return -1;
}

finder_dir_id_t finder_win_item_dir(const finder_window_t *w, int idx)
{
    return w->is_trash ? w->meta[idx].container : w->dir_start;
}

/* A single Trash window lists each represented volume's physical Trash. */
static unsigned fw_trash_dirs(const finder_shell_t *sh,
                              finder_dir_id_t dirs[FINDER_VOLUME_SLOTS])
{
    unsigned n = 0;
    int dir = finder_shell_trash_dir(sh, 0u);
    if (dir >= 0) dirs[n++] = (finder_dir_id_t)dir;
    for (unsigned i = 0; i < sh->desk.n && n < FINDER_VOLUME_SLOTS; i++) {
        const finder_desk_icon_t *ic = &sh->desk.icons[i];
        if (ic->kind != FINDER_ICON_VOLUME ||
            finder_dir_drive(ic->dir_start, sh->volume_drive) == sh->volume_drive)
            continue;
        dir = finder_shell_trash_dir(sh, ic->dir_start);
        if (dir >= 0) dirs[n++] = (finder_dir_id_t)dir;
    }
    return n;
}

static int fw_enumerate_view(finder_shell_t *sh, fw_enum_ctx_t *ec)
{
    finder_dir_id_t dirs[FINDER_VOLUME_SLOTS];
    unsigned n = 1;
    dirs[0] = ec->w->dir_start;
    if (ec->w->is_trash) n = fw_trash_dirs(sh, dirs);
    for (unsigned i = 0; i < n; i++) {
        ec->container = dirs[i];
        int rc = sh->fs.enumerate(sh->fs.user, dirs[i], fw_enum_cb, ec);
        if (rc < 0) return rc;
    }
    return 0;
}

static finder_win_status_t fw_populate(finder_shell_t *sh, int slot, int refresh)
{
    fw_enum_ctx_t ec;
    finder_window_t *w;
    int rc;

    if (!fw_slot_ok(sh, slot) || !sh->have_fs ||
        sh->fs.enumerate == (int (*)(void *, finder_dir_id_t, finder_enum_cb, void *))0)
        return FINDER_WIN_ERR_NULL;

    w = &sh->windows[slot];
    /* tdnl.61: count first, reserve the full listing, then commit it. An
     * allocation refusal preserves the old view; no unreachable tail. */
    fw_zero(&ec, sizeof ec);
    ec.w = w; ec.count_only = 1u;
    ec.compare = (uint8_t)refresh;
    rc = fw_enumerate_view(sh, &ec);
    if (rc < 0) return FINDER_WIN_ERR_ENUM;
    if (refresh && !ec.changed && ec.count == w->view.n) return FINDER_WIN_OK;
    if (ec.count > 65535u) return FINDER_WIN_ERR_MEMORY;
    {
        finder_win_status_t reserve=finder_win_reserve_icons(sh,slot,(uint16_t)ec.count);
        if(reserve!=FINDER_WIN_OK) return reserve;
    }
    /* Lay the grid over where the content IS now, not where it was at open
     * (bead initech-tdnl.34: a New Folder in a moved window). */
    (void)finder_win_sync_geometry(w);
    w->view.n  = 0u;             /* rebuild from scratch; the array is reused  */
    w->key_focus = 0u;
    w->dropped = 0u;

    ec.compare = 0u;
    ec.dropped = 0u;
    ec.count = 0u; ec.count_only = 0u;
    rc = fw_enumerate_view(sh, &ec);
    if (rc < 0) return FINDER_WIN_ERR_ENUM;

    w->dropped = ec.dropped;
    if (ec.dropped) return FINDER_WIN_ERR_MEMORY;

    /* A freshly populated window is already CLEAN: row-major from the top-left
     * (design F3.3). Clean Up later restores exactly this arrangement. */
    (void)finder_win_layout_icons(&w->view,finder_win_doc_rect(w));
    (void)finder_win_sync_geometry(w);   /* the ranges cover the new layout */
    /* tdnl.82: re-list can change max while value remains zero. A later sync
     * cannot rediscover that transition; damage the two bars at the source. */
    if (sh->wm != (WindowMgr *)0) {
        rgn_rect_t f = WindowFrameRect(&w->rec);
        WindowMgr_invalidate(sh->wm, &w->rec, wscroll_bar_rect(f, WSCROLL_V));
        WindowMgr_invalidate(sh->wm, &w->rec, wscroll_bar_rect(f, WSCROLL_H));
    }
    if (refresh) {
        finder_click_reset(&w->click);
        finder_win_invalidate_all(sh, slot);
    }
    return FINDER_WIN_OK;
}

finder_win_status_t finder_win_populate(finder_shell_t *sh, int slot)
{
    return fw_populate(sh, slot, 0);
}

void finder_shell_refresh_windows(finder_shell_t *sh)
{
    for (int i = 0; i < sh->window_cap; i++) {
        if (finder_win_check_live(sh, i) != FINDER_WIN_OK) continue;
        sh->windows[i].key_prefix[0] = '\0';
        (void)fw_populate(sh, i, 1);
    }
    finder_shell_sync_ctx(sh);
}

static finder_win_status_t fw_open(finder_shell_t *sh, finder_dir_id_t parent,
                                   finder_dir_id_t dir_start, const char *name83,
                                   uint8_t is_root, uint8_t is_trash,
                                   int *out_slot, int *out_singleton)
{
    finder_window_t *w;
    rgn_rect_t frame, content;
    const finder_view_rec_t *vr;
    finder_win_status_t st;
    int slot;

    if (out_singleton != (int *)0) *out_singleton = 0;
    if (out_slot != (int *)0) *out_slot = -1;
    if (sh == (finder_shell_t *)0 || sh->wm == (WindowMgr *)0)
        return FINDER_WIN_ERR_NULL;

    /* SPATIAL SINGLETON (design F3.3): an already-open folder is BROUGHT
     * FORWARD, never duplicated, and is NOT re-enumerated -- the user's
     * arrangement inside it is the whole point of a spatial Finder. */
    slot = finder_win_find(sh, dir_start);
    if (slot >= 0) {
        SelectWindow(sh->wm, &sh->windows[slot].rec);
        sh->desktop_selection = 0u;
        fw_refresh_group_head(sh);
        if (out_slot != (int *)0) *out_slot = slot;
        if (out_singleton != (int *)0) *out_singleton = 1;
        return FINDER_WIN_OK;
    }

    for (slot = 0; slot < sh->window_cap; slot++)
        if (!sh->windows[slot].open) break;
    if (slot >= sh->window_cap) return FINDER_WIN_ERR_FULL;

    w = &sh->windows[slot];

    /* The frame: the saved kind=4 origin when there is one, else the cascaded
     * default; the saved kind=7 size when there is one within the grow limits,
     * else the default size (finder_desktop.h Sec 9). */
    frame = finder_win_default_frame(slot);
    vr = finder_shell_find_view(sh, dir_start);
    if (vr != (const finder_view_rec_t *)0) {
        int16_t dx = (int16_t)((int)vr->x - (int)frame.left);
        int16_t dy = (int16_t)((int)vr->y - (int)frame.top);
        frame.left   = (int16_t)(frame.left + dx);
        frame.right  = (int16_t)(frame.right + dx);
        frame.top    = (int16_t)(frame.top + dy);
        frame.bottom = (int16_t)(frame.bottom + dy);
        if (vr->w >= FLAIR_CHROME_WINDOW_MIN_W && vr->w <= FLAIR_CHROME_WINDOW_MAX_W &&
            vr->h >= FLAIR_CHROME_WINDOW_MIN_H && vr->h <= FLAIR_CHROME_WINDOW_MAX_H) {
            frame.right  = (int16_t)(frame.left + (int16_t)vr->w);
            frame.bottom = (int16_t)(frame.top + (int16_t)vr->h);
        }
        w->view_bits = vr->view_bits;
    } else {
        w->view_bits = 0u;
    }
    content = CalcDocContentRect(frame);

    /* The WindowRecord is REUSED storage (carved once at launch), so zero it and
     * re-attach the regions before every build -- a stale region pointer or a
     * stale hilite byte from the previous tenant of this slot would be exactly
     * the kind of quietly-wrong state contract exists to prevent. */
    fw_zero(&w->rec, (uint32_t)sizeof w->rec);
    fw_rgn_attach(&w->rs);
    fw_rgn_attach(&w->rc);
    fw_rgn_attach(&w->ru);
    fw_rgn_attach(&w->rk);
    w->rec.strucRgn   = &w->rs.r;
    w->rec.contRgn    = &w->rc.r;
    w->rec.updateRgn  = &w->ru.r;
    w->rec.nextWindow = (WindowRecord *)0;

    w->open      = 1u;
    w->is_root   = is_root ? 1u : 0u;
    w->is_trash  = is_trash;
    w->dir_start = dir_start;
    w->parent    = is_root ? 0u : parent;     /* the identity (Sec 10d)     */
    fw_copy83(w->name83, is_root ? "" : name83);
    finder_click_reset(&w->click);
    w->view.bounds = content; w->view.n = 0u;
    w->key_prefix[0] = '\0'; w->key_when = 0u; w->key_focus = 0u;
    w->applied_sx = 0;
    w->applied_sy = 0;

    NewDocumentWindow(sh->wm, &w->rec, frame, (int16_t)documentKind,
                      1 /* goAway -- design F3.3 "documentProc, goAway" */);
    /* The icon view scrolls (Sec 10c): attach the window's two bars. Detached
     * by DisposeWindow on close (window.c), so the slot can be reused. */
    WindowScrollAttach(sh->wm, &w->scroll, &w->rec);
    char root_title[]=FINDER_WIN_ROOT_TITLE;
    root_title[6]=(char)('A'+finder_dir_drive(dir_start,sh->volume_drive));
    SetWTitle(sh->wm, &w->rec, is_root ? root_title : w->name83);

    /* The binding / demux rule (ADR-0013 Sec 3.1): FindWindow -> refCon ->
     * FlairApp*. This is what makes the window FINDER-OWNED, which is in turn
     * what makes its go-away box a DisposeWindow and not a tenant terminate
     * (design F2-3). */
    if (sh->app != (FlairApp *)0)
        w->rec.refCon = (int32_t)(uintptr_t)sh->app;
    fw_refresh_group_head(sh);

    st = finder_win_populate(sh, slot);
    if (st != FINDER_WIN_OK) {
        /* Enumeration failed: tear the window straight back down rather than
         * leaving an empty one claiming to show a directory (contract). */
        DisposeWindow(sh->wm, &w->rec);
        if (w->icons) flair_free(sh->icon_heap, FLAIR_CLASS_GENERAL, w->icons);
        w->icons = 0; w->view.icons = 0; w->view.cap = 0u;
        w->meta = 0; w->keys = 0;
        w->open = 0u;
        fw_refresh_group_head(sh);
        return st;
    }

    sh->desktop_selection = 0u;
    if (out_slot != (int *)0) *out_slot = slot;
    return FINDER_WIN_OK;
}

finder_win_status_t finder_win_open(finder_shell_t *sh, finder_dir_id_t parent,
                                    finder_dir_id_t dir_start,
                                    const char *name83, uint8_t is_root,
                                    int *out_slot, int *out_singleton)
{
    return fw_open(sh, parent, dir_start, name83, is_root, 0u, out_slot, out_singleton);
}

/* THE TRASH WINDOW (bead initech-tdnl.39; finder_windows.h Sec 10). */
finder_win_status_t finder_win_open_trash(finder_shell_t *sh, int *out_slot,
                                          int *out_singleton)
{
    finder_win_status_t st;
    finder_dir_id_t dirs[FINDER_VOLUME_SLOTS];
    int td, slot = -1, single = 0;

    if (out_slot != (int *)0) *out_slot = -1;
    if (out_singleton != (int *)0) *out_singleton = 0;
    if (sh == (finder_shell_t *)0 || !sh->have_fs ||
        !sh->fs.trash_dir)
        return FINDER_WIN_ERR_NULL;
    td = finder_shell_trash_dir(sh, 0u);
    if (td < 0 && fw_trash_dirs(sh, dirs) == 0) return FINDER_WIN_ERR_NOTRASH;
    /* Use the system Trash's existing view record when it is available. */
    finder_dir_id_t key = td >= 0 ? (finder_dir_id_t)td : FINDER_DIR_TRASH;
    for (int i = 0; i < sh->window_cap; i++)
        if (sh->windows[i].open && sh->windows[i].is_trash) {
            key = sh->windows[i].dir_start;
            break;
        }
    st = fw_open(sh, 0u, key, FINDER_SVC_TRASH_NAME, 0u, 1u, &slot, &single);
    if (st != FINDER_WIN_OK) return st;
    if (!single || !sh->windows[slot].is_trash) {
        /* Title the union by the icon it opened from. */
        sh->windows[slot].is_trash = 1u;
        SetWTitle(sh->wm, &sh->windows[slot].rec, FINDER_WIN_TRASH_TITLE);
    }
    if (out_slot != (int *)0) *out_slot = slot;
    if (out_singleton != (int *)0) *out_singleton = single;
    return FINDER_WIN_OK;
}

finder_win_status_t finder_win_close(finder_shell_t *sh, int slot)
{
    finder_window_t *w;

    if (!fw_slot_ok(sh, slot)) return FINDER_WIN_ERR_NULL;
    w = &sh->windows[slot];

    /* View state first -- the window's frame is still live to read (F3.3
     * "Closing a folder window disposes the WindowRecord ... and saves view
     * state"). */
    (void)finder_shell_save_view(sh, slot);

    /* Design F2-3: a FINDER-owned window closes with DisposeWindow ONLY. The
     * D1-5 terminate path is for a GUEST tenant's last window; the Finder is
     * always resident and must survive its own window closing. */
    DisposeWindow(sh->wm, &w->rec);
    if (w->icons) flair_free(sh->icon_heap, FLAIR_CLASS_GENERAL, w->icons);
    w->icons = 0; w->view.icons = 0; w->view.cap = 0u;
    w->meta = 0; w->keys = 0;
    w->open   = 0u;
    w->view.n = 0u;
    fw_refresh_group_head(sh);
    return FINDER_WIN_OK;
}

/* Sec 10d (bead initech-uios, audit L002): re-resolve a view's identity on
 * the volume before anything is written through it. */
finder_win_status_t finder_win_check_live(finder_shell_t *sh, int slot)
{
    const finder_window_t *w;

    if (!fw_slot_ok(sh, slot)) return FINDER_WIN_ERR_NULL;
    w = &sh->windows[slot];
    if (w->is_root || w->dir_start == 0u) return FINDER_WIN_OK;
    if (w->is_trash && w->dir_start == FINDER_DIR_TRASH) return FINDER_WIN_OK;
    if (!sh->have_fs ||
        sh->fs.dir_ident == (int (*)(void *, finder_dir_id_t, finder_dir_id_t, const char *))0)
        return FINDER_WIN_ERR_NULL;
    return (sh->fs.dir_ident(sh->fs.user, w->dir_start, w->parent,
                             w->name83) == (int)FINDER_WIN_OK)
         ? FINDER_WIN_OK : FINDER_WIN_ERR_STALE;
}

finder_win_status_t finder_win_new_folder(finder_shell_t *sh, int slot,
                                          char *out_name83,
                                          finder_dir_id_t *out_parent)
{
    finder_window_t *w;
    fw_taken_t t;
    char name[FINDER_DESK_NAME_MAX];
    finder_win_status_t st;
    int rc;

    if (!fw_slot_ok(sh, slot) || !sh->have_fs ||
        sh->fs.mkdir == (int (*)(void *, const char *, finder_dir_id_t))0)
        return FINDER_WIN_ERR_NULL;

    w = &sh->windows[slot];
    if (out_parent != 0) *out_parent = w->dir_start;

    /* The view must still BE its folder (Sec 10d): a window over a purged or
     * recycled directory authorises no mkdir (audit L002). */
    st = finder_win_check_live(sh, slot);
    if (st != FINDER_WIN_OK) return st;

    /* The taken-set comes from the window's CURRENT listing, which is exactly
     * the directory's contents (populate ran on open and after every mkdir).
     * Reading it here rather than re-enumerating keeps New Folder a single
     * directory write, and the backend's own duplicate check
     * (fat12_mkdir -> FAT12_ERR_EXISTS) is the belt to this braces. */
    fw_zero(&t, (uint32_t)sizeof t);
    for (int i = 0; i < (int)w->view.n; i++) fw_taken_note(&t, w->view.icons[i].name);

    st = fw_taken_next(&t, name);
    if (st != FINDER_WIN_OK) return st;

    if(w->view.n==65535u) return FINDER_WIN_ERR_MEMORY;
    st=finder_win_reserve_icons(sh,slot,(uint16_t)(w->view.n+1u));
    if(st!=FINDER_WIN_OK) return st;

    rc = sh->fs.mkdir(sh->fs.user, name, w->dir_start);
    if(rc==FINDER_WIN_ERR_WRITEPROTECT) return FINDER_WIN_ERR_WRITEPROTECT;
    if(rc==FINDER_WIN_ERR_DISKFULL) return FINDER_WIN_ERR_DISKFULL;
    if (rc != (int)FINDER_WIN_OK)
        return (rc == (int)FINDER_WIN_ERR_DIRFULL) ? FINDER_WIN_ERR_DIRFULL
                                                   : FINDER_WIN_ERR_MKDIR;

    if (out_name83 != (char *)0) fw_copy83(out_name83, name);

    /* A folder made in the Trash window fills the Trash (bead initech-6k12). */
    (void)finder_shell_recount_trash(sh);
    /* Show it. The re-populate is a full re-enumeration, so the new folder
     * lands wherever the directory order puts it -- which is the truth of the
     * volume, not a guess (design F3-3). */
    return finder_win_populate(sh, slot);
}

int finder_win_cleanup(finder_shell_t *sh, int slot)
{
    finder_window_t *w;
    int moved = 0;

    if (!fw_slot_ok(sh, slot)) return 0;
    w = &sh->windows[slot];
    (void)finder_win_sync_geometry(w);   /* snap onto the CURRENT grid (tdnl.34) */

    /* Row-major from the top-left, in RECORD order, selected-items-first
     * deliberately NOT applied (design F3.3: "selected-items-first is NOT
     * period -- plain row-major"). */
    moved=finder_win_layout_icons(&w->view,finder_win_doc_rect(w));
    return moved;
}

/* ===========================================================================
 * DAMAGE + PAINT  (the ordinary owned-window update path -- NOT the underlay)
 * ===========================================================================*/

/* The bars show the model's range: after anything that may have moved an
 * icon, re-sync and, when a range or value changed, damage both bars so the
 * chrome phase redraws their thumbs (Sec 10c). */
static void fw_sync_bars(finder_shell_t *sh, int slot)
{
    finder_window_t *w = &sh->windows[slot];
    if (finder_win_sync_geometry(w) & FINDER_SYNC_SCROLL) {
        rgn_rect_t f = WindowFrameRect(&w->rec);
        WindowMgr_invalidate(sh->wm, &w->rec, wscroll_bar_rect(f, WSCROLL_V));
        WindowMgr_invalidate(sh->wm, &w->rec, wscroll_bar_rect(f, WSCROLL_H));
    }
}

void finder_win_invalidate_all(finder_shell_t *sh, int slot)
{
    if (!fw_slot_ok(sh, slot) || sh->wm == (WindowMgr *)0) return;
    fw_sync_bars(sh, slot);
    WindowMgr_invalidate(sh->wm, &sh->windows[slot].rec,
                         region_get_bbox(sh->windows[slot].rec.contRgn));
}

void finder_win_invalidate(finder_shell_t *sh, int slot,
                           rgn_rect_t old_rect, rgn_rect_t new_rect)
{
    WindowPtr wp;
    if (!fw_slot_ok(sh, slot) || sh->wm == (WindowMgr *)0) return;
    fw_sync_bars(sh, slot);
    wp = &sh->windows[slot].rec;
    WindowMgr_invalidate(sh->wm, wp, old_rect);
    if (new_rect.left != old_rect.left || new_rect.top != old_rect.top ||
        new_rect.right != old_rect.right || new_rect.bottom != old_rect.bottom)
        WindowMgr_invalidate(sh->wm, wp, new_rect);
}

void finder_win_paint(finder_window_t *w, const bitmap_t *dst,
                      const region_t *clip)
{
    rgn_rect_t content;

    if (w == (finder_window_t *)0 || !w->open) return;
    if (dst == (const bitmap_t *)0 || dst->base == (volatile uint8_t *)0) return;

    /* The icons follow the window (bead initech-tdnl.34, audit F01): re-base
     * the model onto the content rect being filled below, so the fill and the
     * icons are always the SAME rectangle. */
    (void)finder_win_sync_geometry(w);

    /* The content body. C-8: the tone is a semantic ROLE resolved at the ONE
     * policy seam; this TU owns no color literal. FLAIR_PART_CONTENT is the
     * window/content body the whole Toolbox already paints windows with. */
    content = region_get_bbox(w->rec.contRgn);
    blitter_fill_rect_clipped(dst, content,
                              flair_look_pixel_depth(dst->bpp,
                                                     (int)FLAIR_PART_CONTENT),
                              clip);

    if ((w->view_bits & FINDER_VIEW_MASK) != FINDER_VIEW_ICONS) {
        fw_paint_list(w, dst, clip);
        return;
    }

    /* The icons, through the ONE painter (finder_desktop.c). The window's view
     * is an ordinary finder_desk_t whose bounds are this content rect, so the
     * painter needs no window concept at all. */
    finder_desk_paint(&w->view, dst, clip);
}

/* ===========================================================================
 * 11. THE kind=4 VIEW RECORDS
 * ===========================================================================*/

const finder_view_rec_t *finder_shell_find_view(const finder_shell_t *sh,
                                                finder_dir_id_t dir_start)
{
    if (sh == (const finder_shell_t *)0) return (const finder_view_rec_t *)0;
    for (uint16_t i = 0u; i < sh->n_views; i++)
        if (sh->views[i].dir_start == dir_start) return &sh->views[i];
    return (const finder_view_rec_t *)0;
}

int finder_shell_note_view(finder_shell_t *sh, finder_dir_id_t dir_start,
                           const char *name83, uint16_t x, uint16_t y,
                           uint16_t view_bits)
{
    finder_view_rec_t *rec = (finder_view_rec_t *)0;
    const char *nm = (name83 != (const char *)0) ? name83 : "";
    int is_new = 0;

    if (sh == (finder_shell_t *)0) return 0;

    for (uint16_t i = 0u; i < sh->n_views; i++)
        if (sh->views[i].dir_start == dir_start) { rec = &sh->views[i]; break; }

    if (rec == (finder_view_rec_t *)0) {
        /* The view set is fixed-capacity like everything else here. A full set
         * simply does not remember the new folder's position -- the window
         * still opens, at its cascaded default. Losing a REMEMBERED POSITION is
         * a cache miss, not an invariant violation (design F1.3: icon positions
         * are "disposable caches of user preference"), so this is a quiet 0
         * rather than a panic. */
        unsigned volume_views=0;
        unsigned drive=finder_dir_drive(dir_start,sh->volume_drive);
        for(unsigned i=0;i<sh->n_views;i++)
            volume_views+=finder_dir_drive(sh->views[i].dir_start,sh->volume_drive)==drive;
        if (volume_views>=FINDER_DB_MAX_VIEWS || sh->n_views>=FINDER_ALL_VIEWS) return 0;
        rec = &sh->views[sh->n_views];
        sh->n_views = (uint16_t)(sh->n_views + 1u);
        rec->w = 0u; rec->h = 0u;          /* the default size until noted   */
        is_new = 1;
    } else if (rec->x == x && rec->y == y && rec->view_bits == view_bits &&
               fw_ieq(rec->name83, nm)) {
        return 0;                          /* already exactly this              */
    }

    rec->dir_start = dir_start;
    fw_copy83(rec->name83, nm);
    rec->x         = x;
    rec->y         = y;
    rec->view_bits = view_bits;
    (void)is_new;
    return 1;
}

uint16_t finder_shell_load_views(finder_shell_t *sh, const uint8_t *buf,
                                 uint32_t len)
{
    finder_view_rec_t rec;
    uint32_t n_rec;
    uint16_t took = 0u;

    if (sh == (finder_shell_t *)0) return 0u;
    sh->n_views = 0u;
    if (buf == (const uint8_t *)0 || len < FINDER_DB_HEADER_SIZE) return 0u;

    /* A corrupt image contributes NO view records and every window then opens
     * at its cascaded default -- design F1.3's regenerate-default posture, and
     * the reason this returns a count rather than a status: the caller's loud
     * report about the DB itself already happened at mount. The DECODE goes
     * through finder_desk_db_find_view so there is exactly ONE place that knows
     * the record's field offsets, and its validation gate short-circuits the
     * whole walk on the first call if the image is bad. */
    n_rec = (uint32_t)buf[6] | ((uint32_t)buf[7] << 8);
    for (uint32_t i = 0u; i < n_rec; i++) {
        uint32_t off = FINDER_DB_HEADER_SIZE + i * FINDER_DB_RECORD_SIZE;
        uint16_t key;

        if (off + FINDER_DB_RECORD_SIZE > len) break;
        if (buf[off] != (uint8_t)FINDER_DB_KIND_VIEW) continue;
        key = (uint16_t)((uint16_t)buf[off + 2] | ((uint16_t)buf[off + 3] << 8));

        if (finder_desk_db_find_view(buf, len, key, &rec) != 1) return took;
        if (finder_shell_find_view(sh, key) != (const finder_view_rec_t *)0)
            continue;                       /* first record for a key wins      */
        if ((uint32_t)sh->n_views >= FINDER_DB_MAX_VIEWS) break;
        sh->views[sh->n_views] = rec;
        sh->n_views = (uint16_t)(sh->n_views + 1u);
        took = (uint16_t)(took + 1u);
    }
    return took;
}

int finder_shell_save_view(finder_shell_t *sh, int slot)
{
    finder_window_t *w;
    rgn_rect_t frame;

    if (!fw_slot_ok(sh, slot)) return 0;
    w = &sh->windows[slot];
    if (w->dir_start == FINDER_DIR_TRASH) return 0;
    frame = WindowFrameRect(&w->rec);
    {
        /* The size, kept only when it is not the default (kind 7). */
        int fw = frame.right - frame.left, fh = frame.bottom - frame.top;
        uint16_t sw = 0u, shh = 0u;
        int noted;
        finder_view_rec_t *rec = (finder_view_rec_t *)0;
        if (fw != FINDER_WIN_DEFAULT_W || fh != FINDER_WIN_DEFAULT_H) {
            sw = (uint16_t)fw; shh = (uint16_t)fh;
        }
        if (frame.left < 0) frame.left = 0;
        if (frame.top < 0) frame.top = 0;
        noted = finder_shell_note_view(sh, w->dir_start, w->name83,
                                       (uint16_t)frame.left, (uint16_t)frame.top,
                                       w->view_bits);
        for (uint16_t i = 0u; i < sh->n_views; i++)
            if (sh->views[i].dir_start == w->dir_start) { rec = &sh->views[i]; break; }
        if (rec != (finder_view_rec_t *)0 && (rec->w != sw || rec->h != shh)) {
            rec->w = sw; rec->h = shh;
            noted = 1;
        }
        return noted;
    }
}

/* ===========================================================================
 * 12. EMPTY TRASH  (bead initech-6k12; finder_windows.h Sec 12)
 * ===========================================================================*/

/* The n-th ITEM (0-based) of directory `dir`: dot entries and volume labels
 * are not items. Copied out DURING the callback (the lifetime rule). */

static int fw_item_cb(const finder_dirent_t *e, void *u)
{
    fw_item_t *it = (fw_item_t *)u;
    if (e->name83 == (const char *)0 || finder_win_skip_entry(e->attribute) ||
        e->name83[0] == '.')
        return 0;
    if (it->seen++ != it->want) return 0;
    fw_copy83(it->name, e->name83);
    it->attr = e->attribute;
    it->size = e->size;
    it->cl   = e->start_cluster;
    return 1;                                     /* stop: found            */
}

/* 1 found, 0 no such item, -1 the backend failed. */
int fw_item(finder_shell_t *sh, finder_dir_id_t dir, int n, fw_item_t *it)
{
    int rc;
    it->want = n;
    it->seen = 0;
    rc = sh->fs.enumerate(sh->fs.user, dir, fw_item_cb, it);
    return (rc < 0) ? -1 : (rc != 0 ? 1 : 0);
}

int fw_trash_ok(const finder_shell_t *sh)
{
    return sh != (const finder_shell_t *)0 && sh->have_fs &&
           sh->fs.enumerate != (int (*)(void *, finder_dir_id_t, finder_enum_cb, void *))0 &&
           sh->fs.trash_dir != 0;
}

int finder_shell_recount_trash(finder_shell_t *sh)
{
    struct { finder_dir_id_t dir; uint16_t next; } st[FINDER_TRASH_DEPTH];
    uint16_t items = 0u;
    uint32_t bytes = 0u;
    uint8_t  was, now;
    finder_dir_id_t dirs[FINDER_VOLUME_SLOTS];
    fw_item_t it;

    if (sh == (finder_shell_t *)0) return 0;
    unsigned n = fw_trash_ok(sh) ? fw_trash_dirs(sh, dirs) : 0u;
    for (unsigned i = 0; i < n; i++) {
        int d = 0;
        st[0].dir  = dirs[i];
        st[0].next = 0u;
        while (d >= 0) {
            int rc = fw_item(sh, st[d].dir, (int)st[d].next, &it);
            if (rc <= 0) {
                if (rc < 0) bytes = FINDER_TRASH_BYTES_UNKNOWN;
                d--;
                continue;
            }
            st[d].next = (uint16_t)(st[d].next + 1u);
            items = (uint16_t)(items + 1u);
            if (bytes != FINDER_TRASH_BYTES_UNKNOWN) {
                uint32_t allocation = sh->fs.allocated_bytes
                    ? sh->fs.allocated_bytes(sh->fs.user, it.cl, it.size, it.attr)
                    : FINDER_TRASH_BYTES_UNKNOWN;
                bytes = allocation >= FINDER_TRASH_BYTES_UNKNOWN - bytes
                    ? FINDER_TRASH_BYTES_UNKNOWN : bytes + allocation;
            }
            if ((it.attr & (uint8_t)FINDER_ATTR_DIRECTORY) != 0u) {
                if (d + 1 == FINDER_TRASH_DEPTH) {
                    bytes = FINDER_TRASH_BYTES_UNKNOWN;
                } else {
                    d++;
                    st[d].dir  = it.cl;
                    st[d].next = 0u;
                }
            }
        }
    }
    was = sh->desk.trash_full;
    now = (items != 0u) ? 1u : 0u;
    sh->trash_items    = items;
    sh->trash_bytes    = bytes;
    sh->desk.trash_full = now;
    if (now == was) return 0;
    sh->trash_icon_dirty = 1u;
    return 1;
}

static void fw_outcome(finder_shell_t *sh, finder_cmd_id id,
                       finder_win_status_t st, int slot)
{
    fw_zero(&sh->last, (uint32_t)sizeof sh->last);
    sh->last.valid  = 1u;
    sh->last.id     = id;
    sh->last.status = st;
    sh->last.slot   = (int16_t)slot;
}

/* ---------------------------------------------------------------------------
 * THE EXECUTION TABLE (bead initech-tdnl.36). One row per command the shell
 * really implements; fw_exec dispatches through it and finder_shell_implements
 * answers from it, so "has a handler" has ONE definition that the handler
 * guard (harness/proptest/test_menu_handlers.c) can hold the menus to. A
 * command with no row returns 0 from the hook and finder_dispatch reports
 * FINDER-NYI -- never the old silent default arm.
 * ------------------------------------------------------------------------- */
typedef void (*fw_cmd_fn)(finder_shell_t *sh, finder_cmd_id id, int slot);

static void fw_do_new_folder(finder_shell_t *sh, finder_cmd_id id, int slot)
{
    char     name[FINDER_DESK_NAME_MAX];
    finder_dir_id_t parent = 0u;
    finder_win_status_t st;

    if (slot < 0) { fw_outcome(sh, id, FINDER_WIN_ERR_NULL, -1); return; }
    st = finder_win_new_folder(sh, slot, name, &parent);
    fw_outcome(sh, id, st, slot);
    sh->last.parent = parent;
    if (st == FINDER_WIN_OK) fw_copy83(sh->last.name83, name);
}

static void fw_do_cleanup(finder_shell_t *sh, finder_cmd_id id, int slot)
{
    int moved;
    if (slot < 0) { fw_outcome(sh, id, FINDER_WIN_ERR_NULL, -1); return; }
    moved = finder_win_cleanup(sh, slot);
    fw_outcome(sh, id, FINDER_WIN_OK, slot);
    sh->last.moved = (int16_t)moved;
}

static void fw_do_close(finder_shell_t *sh, finder_cmd_id id, int slot)
{
    finder_win_status_t st;
    if (slot < 0) { fw_outcome(sh, id, FINDER_WIN_ERR_NULL, -1); return; }
    st = finder_win_close(sh, slot);
    fw_outcome(sh, id, st, slot);
}

/* Open the SELECTION of the front window: every selected FOLDER opens a
 * window (bead initech-tdnl.38), and a selected APPLICATION is NAMED for
 * launch in the outcome (bead initech-fbo4, audit 2026-10-23 desktop L004) --
 * kmain hands it to the ONE launch verb a double-click uses, so File > Open,
 * Cmd-O and the double-click are one operation (Users Guide V6.0 PDF p. 38 /
 * p. 45: "either by double-clicking it or by selecting it and choosing Open
 * from the File menu"). The SELECTION_OPENABLE predicate has already passed,
 * so one of the two is there; a selected document still enables nothing.
 * Folders first (their windows open in the Finder, behind the application
 * the launch brings forward); the launch names the FIRST selected
 * application in listing order, from THIS window's directory. */
static void fw_do_open(finder_shell_t *sh, finder_cmd_id id, int slot)
{
    int opened = 0;
    const finder_desk_icon_t *app = (const finder_desk_icon_t *)0;
    int apps = 0;
    finder_dir_id_t app_dir = 0;
    if (slot < 0 || sh->desktop_selection) {
        /* Open acts on the current desktop selection
         * (bead initech-xrnwk; Users Guide V6.0 printed p.186 / PDF p.206,
         * "select the hard disk icon and choose Open from the File menu").
         * Name the disk and/or Trash; the glue runs the double-click verbs. */
        uint8_t vol = 0u, trash = 0u;
        for (int i = 0; i < (int)sh->desk.n; i++) {
            const finder_desk_icon_t *ic = &sh->desk.icons[i];
            if (!ic->selected) continue;
            if (ic->kind == (uint8_t)FINDER_ICON_VOLUME) vol = 1u;
            else if (ic->kind == (uint8_t)FINDER_ICON_TRASH) trash = 1u;
        }
        if (!vol && !trash) { fw_outcome(sh, id, FINDER_WIN_ERR_NULL, -1); return; }
        fw_outcome(sh, id, FINDER_WIN_OK, -1);
        sh->last.open_volume = vol;
        sh->last.open_trash  = trash;
        return;
    }
    for (int i = 0; i < (int)sh->windows[slot].view.n; i++) {
        const finder_desk_icon_t *ic = &sh->windows[slot].view.icons[i];
        if (!ic->selected) continue;
        if (ic->kind == (uint8_t)FINDER_ICON_FOLDER) {
        int nslot = -1, singleton = 0;
        finder_win_status_t st = finder_win_open(sh, finder_win_item_dir(&sh->windows[slot], i),
                                                 ic->dir_start, ic->name,
                                                 0u, &nslot, &singleton);
        fw_outcome(sh, id, st, nslot);
        sh->last.singleton = (uint8_t)(singleton ? 1 : 0);
        fw_copy83(sh->last.name83, ic->name);
        opened++;
        sh->last.moved = (int16_t)opened;
        if (st != FINDER_WIN_OK) return;
        }
        /* MUTANT FINDER_MUT_OPEN_NO_APP (contract): Open is lit for the
         * application but names no launch -- the L004 defect, half-fixed. */
        else if (ic->kind == (uint8_t)FINDER_ICON_APP) {
            if (!app) {
                app = ic;
                app_dir = finder_win_item_dir(&sh->windows[slot], i);
            }
            apps++;
        }
    }
    if (!opened && !apps) { fw_outcome(sh, id, FINDER_WIN_ERR_NULL, slot); return; }
    if (!opened) fw_outcome(sh, id, FINDER_WIN_OK, slot);
    if (app != (const finder_desk_icon_t *)0) {
        sh->last.launch     = (uint16_t)apps;
        sh->last.launch_dir = app_dir;
        fw_copy83(sh->last.launch83, app->name);
    }
}

/* Macintosh System Software User's Guide V6.0, pp. 59, 119: a selection
 * occupies one surface. Damage the desktop cells losing it. */
static void fw_select_in_window(finder_shell_t *sh)
{
    for (int i = 0; i < sh->desk.n; i++) {
        if (!sh->desk.icons[i].selected) continue;
        rgn_rect_t cell = finder_desk_cell_rect(&sh->desk, i);
        sh->desk.icons[i].selected = 0u;
        finder_desk_invalidate(sh->wm, cell, cell);
    }
    sh->desktop_selection = 0u;
}

/* Edit > Select All applies to the front disk window, or to the
 * desktop when no disk window is front (bead initech-tdnl.36). */
static void fw_do_select_all(finder_shell_t *sh, finder_cmd_id id, int slot)
{
    finder_desk_t *fd = (slot >= 0) ? finder_win_view(sh, slot) : &sh->desk;
    if (slot >= 0) {
        sh->windows[slot].key_focus = 0u;
        fw_select_in_window(sh);
    } else {
        sh->desktop_selection = 1u;
    }
    for (int i = 0; i < (int)fd->n; i++) fd->icons[i].selected = 1u;
    fw_outcome(sh, id, FINDER_WIN_OK, slot);
    sh->last.moved = (int16_t)fd->n;
}

/* View > Arrange (by Name) (bead initech-tdnl.67, audit G10): the icons are
 * re-laid on the row-major grid in NAME order -- case-insensitive, the way
 * FAT 8.3 names compare (fw_upper), ties by listing order so the result is a
 * pure function of the listing (contract). The icon ARRAY is not reordered
 * (stored indices -- the click tracker, a lit drop target -- stay valid);
 * each icon is snapped to the cell of its RANK. */
int finder_win_arrange_by_name(finder_shell_t *sh, int slot)
{
    finder_window_t *w;
    int moved = 0, n;

    if (!fw_slot_ok(sh, slot)) return 0;
    w = &sh->windows[slot];
    (void)finder_win_sync_geometry(w);
    n = (int)w->view.n;
    fw_grid_cursor_t cursor={0,0};
    int previous=-1;
    for (int rank = 0; rank < n; rank++) {
        int best=-1;
        for (int i = 0; i < n; i++) {
            if(previous>=0 && !fw_rank_before(fw_name_compare(w->icons[previous].name,
                                               w->icons[i].name),previous,i)) continue;
            if(best<0 || fw_rank_before(fw_name_compare(w->icons[i].name,
                                            w->icons[best].name),i,best)) best=i;
        }
        moved+=fw_grid_place(&w->icons[best],finder_win_doc_rect(w),&cursor);
        previous=best;
    }
    return moved;
}

static void fw_do_arrange(finder_shell_t *sh, finder_cmd_id id, int slot)
{
    int moved;
    if (slot < 0) { fw_outcome(sh, id, FINDER_WIN_ERR_NULL, -1); return; }
    moved = finder_win_arrange_by_name(sh, slot);
    fw_outcome(sh, id, FINDER_WIN_OK, slot);
    sh->last.moved = (int16_t)moved;
}

/* tdnl.44 uses the same command spine and outcome as every other view action. */
static void fw_do_view_icons(finder_shell_t *sh, finder_cmd_id id, int slot)
{
    uint16_t item = id == FCMD_VIEW_ICONS ? 1 : id == FCMD_VIEW_SMALL ? 2 :
        id == FCMD_VIEW_NAME ? 3 : id == FCMD_VIEW_SIZE ? 4 :
        id == FCMD_VIEW_KIND ? 5 : 7;
    if (slot < 0) { fw_outcome(sh, id, FINDER_WIN_ERR_NULL, -1); return; }
    (void)finder_win_set_view(&sh->windows[slot],
        finder_win_view_choose(sh->windows[slot].view_bits, item));
    fw_outcome(sh, id, FINDER_WIN_OK, slot);
}

/* Special > Empty Trash (bead initech-6k12): COUNT and report -- the kernel
 * puts up the confirm alert and calls finder_shell_empty_trash only on OK
 * (finder_windows.h Sec 12, "THE CONFIRM IS NOT OPTIONAL"). `moved` carries
 * the item count the alert states. */
static void fw_do_empty_trash(finder_shell_t *sh, finder_cmd_id id, int slot)
{
    (void)slot;
    (void)finder_shell_recount_trash(sh);
    fw_outcome(sh, id, (sh->trash_items != 0u) ? FINDER_WIN_OK
                                                : FINDER_WIN_ERR_NULL, -1);
    sh->last.moved = (int16_t)sh->trash_items;
}

/* Special > Restart / Shut Down (bead initech-tdnl.78): PUT EVERYTHING AWAY.
 * Every open folder window's view state is noted NOW, exactly as a close
 * would note it (finder_shell_save_view, F3.3), so the DESKTOP.DB commit the
 * kernel runs next carries it; the windows stay open -- what happens after
 * (the reset, or the shut-down screen) is the kernel's, which is the only
 * layer that may write the disk and touch the reset line (finder_windows.h
 * Sec 8 "THE COMMAND OUTCOME"). `moved` carries the count of views noted.
 * Ref: Apple_Macintosh_System_Software_Users_Guide_V6.0.pdf PDF p. 222 (book
 * p. 202) "put everything away safely and update directory information";
 * PDF p. 141 (book p. 121) "first saving any necessary information". The
 * System 6 Finder also emptied the Trash here (same page); System 7 does NOT
 * ("The Trash is not emptied until you choose Empty Trash from the Special
 * menu", Apple_Whats_New_In_System_7_Z030-3935-A.pdf PDF p. 23), and neither
 * do we.
 * MUTANT FINDER_WIN_MUT_POWER_NO_SAVE (contract; test-finder-ops O15): nothing
 * is noted. NEVER in a real build. */
static void fw_do_power(finder_shell_t *sh, finder_cmd_id id, int slot)
{
    int noted = 0;

    (void)slot;
    for (int i = 0; i < sh->window_cap; i++)
        if (sh->windows[i].open) noted += finder_shell_save_view(sh, i);
    fw_outcome(sh, id, FINDER_WIN_OK, -1);
    sh->last.moved = (int16_t)noted;
}

static void fw_do_put_away(finder_shell_t *sh,finder_cmd_id id,int slot)
{
    int moved=0;
    finder_win_status_t st=FINDER_WIN_ERR_MOVE;
    if(slot>=0) for(int i=sh->windows[slot].view.n-1;i>=0;i--) {
        if(!sh->windows[slot].view.icons[i].selected) continue;
        st=finder_ops_put_away(sh,slot,i);
        if(st!=FINDER_WIN_OK) break;
        moved++;
    }
    fw_outcome(sh,id,st,slot);sh->last.moved=(int16_t)moved;
}

static void fw_do_info(finder_shell_t *sh, finder_cmd_id id, int slot)
{
    sh->last.valid=0;
    if (finder_file_info(sh,&sh->info)) fw_outcome(sh,id,FINDER_WIN_OK,slot);
}
static void fw_do_clipboard(finder_shell_t *sh, finder_cmd_id id, int slot)
{
    fw_outcome(sh,id,FINDER_WIN_OK,slot); /* snapshot belongs to the modal UI */
}
static const struct { finder_cmd_id id; fw_cmd_fn fn; } FW_EXEC_TABLE[] = {
    { FCMD_GET_INFO,        fw_do_info },
    { FCMD_SHOW_CLIPBOARD,  fw_do_clipboard },
    { FCMD_PUT_AWAY, fw_do_put_away },
    { FCMD_NEW_FOLDER,      fw_do_new_folder },
    { FCMD_CLEANUP,         fw_do_cleanup    },
    { FCMD_CLOSE_WINDOW,    fw_do_close      },
    { FCMD_OPEN,            fw_do_open       },
    { FCMD_SELECT_ALL,      fw_do_select_all },
    { FCMD_ARRANGE_BY_NAME, fw_do_arrange    },
    { FCMD_VIEW_ICONS,      fw_do_view_icons },
    { FCMD_VIEW_SMALL,      fw_do_view_icons },
    { FCMD_VIEW_NAME,       fw_do_view_icons },
    { FCMD_VIEW_SIZE,       fw_do_view_icons },
    { FCMD_VIEW_KIND,       fw_do_view_icons },
    { FCMD_VIEW_DATE,       fw_do_view_icons },
    { FCMD_EMPTY_TRASH,     fw_do_empty_trash },
    { FCMD_RESTART,         fw_do_power      },
    { FCMD_SHUTDOWN,        fw_do_power      },
    /* bead initech-3p1a: Exit to InitechDOS puts everything away exactly like
     * Restart / Shut Down; the kernel then confirms, commits DESKTOP.DB and
     * hands the console to COMMAND.COM.
     * MUTANT FINDER_WIN_MUT_EXIT_DOS_UNWIRED (contract; test-menu-handlers H5):
     * the row stays lit but this table loses it. NEVER in a real build. */
    { FCMD_EXIT_DOS,        fw_do_power      }
};
#define FW_EXEC_N ((int)(sizeof FW_EXEC_TABLE / sizeof FW_EXEC_TABLE[0]))

int finder_shell_implements(finder_cmd_id id)
{
    for (int i = 0; i < FW_EXEC_N; i++)
        if (FW_EXEC_TABLE[i].id == id) return 1;
    return 0;
}

static int fw_exec(void *shell, finder_cmd_id id)
{
    finder_shell_t *sh = (finder_shell_t *)shell;

    if (sh == (finder_shell_t *)0) return 0;
    for (int i = 0; i < FW_EXEC_N; i++) {
        if (FW_EXEC_TABLE[i].id != id) continue;
        FW_EXEC_TABLE[i].fn(sh, id, finder_win_front_slot(sh));
        return 1;
    }
    /* No implementation: finder_dispatch falls back to the table's FINDER-NYI
     * stub (bead initech-tdnl.36) -- the menus never enable such a command,
     * so this is reachable only through a future wiring mistake, and then it
     * is loud. */
    return 0;
}

const finder_cmd_outcome_t *finder_shell_take_outcome(finder_shell_t *sh)
{
    if (sh == (finder_shell_t *)0 || !sh->last.valid)
        return (const finder_cmd_outcome_t *)0;
    sh->last.valid = 0u;
    return &sh->last;
}

void finder_shell_sync_ctx(finder_shell_t *sh)
{
    int slot;
    if (sh == (finder_shell_t *)0 || sh->ctx == (FinderCtx *)0) return;

    slot = finder_win_front_slot(sh);
    sh->ctx->view_bits = slot >= 0 ? sh->windows[slot].view_bits : 0;
    sh->ctx->front_is_diskwin = (uint8_t)((slot >= 0) ? 1 : 0);
    /* NEW_FOLDER_HERE (bead initech-vnl4, audit L008). */
    sh->ctx->front_is_trash =
        (uint8_t)((slot >= 0 && sh->windows[slot].is_trash) ? 1 : 0);
    sh->ctx->selection_count  =
        (slot >= 0) ? finder_desk_selection_count(&sh->windows[slot].view)
                    : finder_desk_selection_count(&sh->desk);
    /* SELECTION_OPENABLE (bead initech-tdnl.38): Open acts on a selected
     * FOLDER of the front disk window, or (bead initech-fbo4, audit L004) a
     * selected APPLICATION -- the two things fw_do_open opens. */
    /* TRASH_NONEMPTY (bead initech-6k12): the cached count, kept current by
     * every path that changes \TRASH (drops, New Folder, the purge). */
    sh->ctx->trash_nonempty = (uint8_t)((sh->trash_items != 0u) ? 1 : 0);
    sh->ctx->selection_openable = 0u;
    sh->ctx->selection_putaway = 0u;
    sh->ctx->selection_infoable = (uint8_t)finder_file_info(sh, &sh->info);
    if (slot >= 0 && !sh->desktop_selection) {
        const finder_desk_t *v = &sh->windows[slot].view;
        for (int i = 0; i < (int)v->n; i++)
            if (v->icons[i].selected &&
                (v->icons[i].kind == (uint8_t)FINDER_ICON_FOLDER
                 /* MUTANT FINDER_MUT_OPEN_APP_DARK (contract): the L004 defect
                  * itself -- an application never lights File > Open. */
                 || v->icons[i].kind == (uint8_t)FINDER_ICON_APP
                ))
                sh->ctx->selection_openable = 1u;
    } else {
        /* The desktop's own selection (bead initech-xrnwk): a selected disk
         * or Trash is opened by File > Open exactly as by a double-click. */
        for (int i = 0; i < (int)sh->desk.n; i++)
            if (sh->desk.icons[i].selected &&
                (sh->desk.icons[i].kind == (uint8_t)FINDER_ICON_VOLUME ||
                 sh->desk.icons[i].kind == (uint8_t)FINDER_ICON_TRASH))
                sh->ctx->selection_openable = 1u;
    }
    if (slot >= 0 && sh->windows[slot].is_trash) {
        const finder_desk_t *v = &sh->windows[slot].view;
        for (int i = 0; i < v->n; i++)
            if (v->icons[i].selected &&
                finder_shell_trash_origin(sh, finder_win_item_dir(&sh->windows[slot], i),
                                          v->icons[i].name) >= 0)
                sh->ctx->selection_putaway = 1u;
    }
}

void finder_shell_bind_ctx(finder_shell_t *sh, FinderCtx *ctx)
{
    if (sh == (finder_shell_t *)0 || ctx == (FinderCtx *)0) return;
    sh->ctx     = ctx;
    ctx->exec   = fw_exec;
    ctx->shell  = (void *)sh;
    finder_shell_sync_ctx(sh);
}

void finder_shell_bind_fs(finder_shell_t *sh, const finder_fs_t *fs)
{
    if (sh == (finder_shell_t *)0 || fs == (const finder_fs_t *)0) return;
    sh->fs      = *fs;
    sh->have_fs = 1u;
}

/* ===========================================================================
 * 8. THE TENANT
 * ===========================================================================*/

static int finder_shell_open(FlairApp *self, const FlairLaunchParams *lp)
{
    finder_shell_t *sh;

    if (self == (FlairApp *)0 || lp == (const FlairLaunchParams *)0) return 1;

    /* AC-2: shell and window records stay in RECORDS; icons use DATA. A
     * records budget too small for even one window is a launch failure. */
    sh = (finder_shell_t *)flair_alloc(&self->records_arena, FLAIR_CLASS_HANDLE,
                                       (uint32_t)sizeof(finder_shell_t));
    if (sh == (finder_shell_t *)0) return 1;
    fw_zero(sh, (uint32_t)sizeof *sh);

    sh->wm      = lp->wm;
    sh->surface = lp->surface;
    sh->app     = self;
    if (finder_shell_storage_init(sh, &self->records_arena,
                                   &self->arena) != 0) return 1;

    /* The R3.2 desktop model -- the SAME two calls in the SAME order R3.2's
     * open() made, so the seeded icons (and therefore the boot frame) are
     * unchanged by the tenant having moved here. */
    if (finder_desk_tenant_build(&sh->desk, sh->desk_icons,
                                 (uint16_t)FINDER_DESK_MAX_ICONS, lp) != 0)
        return 1;
    for (int i = 0; i < sh->window_cap; i++)
        finder_click_reset(&sh->windows[i].click);

    self->userData = (void *)sh;
    /* No window at launch: a disk window opens only on a double-click.
     * self->windows stays NULL; the Finder owns the sole top menu bar. */
    return 0;
}

/* Audit L003: scroll the whole selected cell into view when it fits. In
 * a narrower view prioritize the sprite, leaving the label to its clip. */
static void fw_reveal_axis(WindowScrollAxis *axis, int low, int high,
                           int near, int far)
{
    if (low < near || high - low > far - near)
        wscroll_set_value(axis, axis->value + low - near);
    else if (high > far)
        wscroll_set_value(axis, axis->value + high - far);
}

static void fw_reveal_key_selection(finder_window_t *w, int chosen)
{
    rgn_rect_t c = w->view.bounds;
    unsigned mode = w->view_bits & FINDER_VIEW_MASK;
    if (mode == FINDER_VIEW_ICONS) {
        rgn_rect_t cell = finder_desk_cell_rect(&w->view, chosen);
        rgn_rect_t sprite = finder_desk_sprite_rect(&w->view, chosen);
        if (cell.right - cell.left > c.right - c.left) {
            cell.left = sprite.left;
            cell.right = sprite.right;
        }
        if (cell.bottom - cell.top > c.bottom - c.top)
            cell.bottom = sprite.bottom;
        fw_reveal_axis(&w->scroll.axis[WSCROLL_H],cell.left,cell.right,c.left,c.right);
        fw_reveal_axis(&w->scroll.axis[WSCROLL_V],cell.top,cell.bottom,c.top,c.bottom);
    } else {
        int y = w->view.icons[chosen].y;
        if (mode & 1u) c.top += 20;  /* list column headings stay above the rows */
        fw_reveal_axis(&w->scroll.axis[WSCROLL_V],y-1,y+18,c.top,c.bottom);
    }
}

/* tdnl.64: Finder keyboard focus is the front window. Arrows follow the
 * icon geometry; a timed name prefix selects the first matching item. Ref:
 * issue G07 and MTE Event Manager keyDown/autoKey. The one-second prefix
 * interval is 100 ticks on this port (os/initechdos/pit.h PIT_TICK_HZ); the
 * original Macintosh Event Manager's tick unit was 1/60 second. */
static void fw_key(finder_shell_t *sh, const EventRecord *ev)
{
    int slot = finder_win_front_slot(sh), old = -1, chosen = -1;
    int vk = (int)((ev->message >> 8) & 255u);
    char ch = (char)(ev->message & 255u);
    finder_window_t *w;
    finder_desk_t *v;
    if (slot < 0 || (ev->modifiers & (FLAIR_EVT_MOD_CMD_KEY | FLAIR_EVT_MOD_CONTROL_KEY))) return;
    w = &sh->windows[slot]; v = finder_win_view(sh, slot);
    if (!v->n) return;
    /* Shift adds to the selection, so its last array member need not be
     * the item the previous key reached (for example, Shift-Up). */
    if (w->key_focus > 0u && w->key_focus <= v->n &&
        v->icons[w->key_focus - 1u].selected) {
        old = (int)w->key_focus - 1;
    } else {
        for (int i=0; i<v->n; i++) if (v->icons[i].selected) old=i;
    }
    if (vk==0x48 || vk==0x50 || vk==0x4b || vk==0x4d) {
        uint32_t best = 0xffffffffu;
        w->key_prefix[0]='\0';
        if (old < 0) chosen=0;
        else for (int i=0; i<v->n; i++) {
            int dx=v->icons[i].x-v->icons[old].x;
            int dy=v->icons[i].y-v->icons[old].y;
            int along=(vk==0x48)?-dy:(vk==0x50)?dy:(vk==0x4b)?-dx:dx;
            int cross=(vk==0x48 || vk==0x50)?dx:dy;
            uint32_t score;
            if (along<=0) continue;
            if (cross<0) cross=-cross;
            score=(uint32_t)cross*4096u+(uint32_t)along;
            if (score<best) {best=score; chosen=i;}
        }
    } else if (ch>=32 && ch<127) {
        uint32_t n=fw_len(w->key_prefix);
        if (ev->when-w->key_when > 100u || n>=FINDER_DESK_NAME_MAX-1u) n=0u;
        w->key_prefix[n++]=fw_upper(ch); w->key_prefix[n]='\0';
        w->key_when=ev->when;
        for(int i=0;i<v->n;i++) {
            uint32_t k=0;
            while(k<n && fw_upper(v->icons[i].name[k])==w->key_prefix[k]) k++;
            if(k==n) {chosen=i;break;}
        }
    }
    if (chosen<0) return;
    fw_select_in_window(sh);
    if (!(ev->modifiers & FLAIR_EVT_MOD_SHIFT_KEY)) finder_desk_deselect_all(v);
    v->icons[chosen].selected=1u;
    w->key_focus = (uint16_t)(chosen + 1);
    fw_reveal_key_selection(w, chosen);
    finder_win_invalidate_all(sh,slot);
    finder_shell_sync_ctx(sh);
    /* Acknowledge selection after the model/context agree. The driver waits
     * for the actual name, so a prefix reset under load cannot launch a
     * previously selected application (initech-nylrt). */
    if (sh->ctx && sh->ctx->trace) {
        char line[128], *p=line;
        const char *s="FINDER-WIN-SELECT win=";
        while (*s) *p++=*s++;
        p=fw_num(p,(uint32_t)slot);
        s=" name=";while (*s) *p++=*s++;
        s=v->icons[chosen].name;while (*s) *p++=*s++;
        s=" count=";while (*s) *p++=*s++;
        (void)fw_num(p,finder_desk_selection_count(v));
        sh->ctx->trace(sh->ctx->trace_user,line);
    }
}

static void finder_shell_event(FlairApp *self, const EventRecord *ev)
{
    finder_shell_t *sh;

    if (self == (FlairApp *)0 || ev == (const EventRecord *)0) return;
    sh = (finder_shell_t *)self->userData;
    if (sh == (finder_shell_t *)0) return;

    switch (ev->what) {
    case updateEvt: {
        /* The exposure-survival repaint, the ref_tenant.c discipline verbatim:
         * reconstruct the content clipped to contRgn INTERSECT updateRgn -- the
         * newly-exposed damage only, never the whole window. */
        WindowRecord *w = (WindowRecord *)(uintptr_t)ev->message;
        int slot = finder_win_slot_of(sh, w);
        if (slot < 0) return;
        region_op(&sh->windows[slot].rk.r,
                  sh->windows[slot].rec.contRgn,
                  sh->windows[slot].rec.updateRgn, RGN_OP_INTERSECT);
        finder_win_paint(&sh->windows[slot], sh->surface,
                         &sh->windows[slot].rk.r);
        return;
    }

    case keyDown:
    case autoKey:
        fw_key(sh, ev);
        return;

    case mouseDown:
        /* DELIBERATELY IGNORED. A content click may start a marquee or an icon
         * drag, both of which must be tracked to mouseUp through WaitNextEvent
         * -- a live-pump concern that lives in kmain beside flair_live_do_drag,
         * exactly like every other tracked gesture. Acting here as well would
         * double-handle the click. */
        return;

    default:
        return;
    }
}

const FlairAppProcs finder_shell_procs = {
    finder_shell_open,
    finder_shell_event,
    (void (*)(FlairApp *))0,        /* idle  -- nothing to do                  */
    (void (*)(FlairApp *))0         /* close -- always resident (design F2-1)  */
};

finder_shell_t *finder_shell_of(FlairApp *app)
{
    if (app == (FlairApp *)0) return (finder_shell_t *)0;
    if (app->magic != (uint32_t)FLAIR_APP_MAGIC) return (finder_shell_t *)0;
    return (finder_shell_t *)app->userData;
}

finder_desk_t *finder_shell_desk(finder_shell_t *sh)
{
    if (sh == (finder_shell_t *)0) return (finder_desk_t *)0;
    return &sh->desk;
}

/* Ref: ADR-0014 DEC-14-8/-10; finder_windows.h section 12; PRD 6.5.
 * Destructive operations and their alert text, desktop component. Window painting,
 * event handling, enumeration callbacks and state remain resident. */
#include "finder_windows_private.h"
#include "chicago12.h"
/* Keep an origin if the item exists or the directory could not be read. */
static int fw_has_item(finder_shell_t *sh, finder_dir_id_t dir, const char *name83)
{
    fw_item_t it;
    int rc;
    for (int n = 0; (rc = fw_item(sh, dir, n, &it)) > 0; n++)
        if (fw_ieq(it.name, name83)) return 1;
    return rc != 0;
}

/* RETIRE every view of directory `dir`, which the purge has just REMOVED
 * (Sec 12; bead initech-uios, audit L002): DisposeWindow through the Window
 * Manager (no view state saved -- the folder is gone), the icon model and its
 * selection cleared, the slot flagged in purge_closed; and the kind=4 view
 * record keyed by the dead cluster dropped, so a folder later allocated into
 * that cluster inherits nothing. Returns 1 when a view record was dropped. */
/* The open window slots over directory `dir`, as a bit set. */
static unsigned fw_slots_of(const finder_shell_t *sh, finder_dir_id_t dir)
{
    unsigned m = 0u;
    for (int i = 0; i < sh->window_cap; i++)
        if (sh->windows[i].open && sh->windows[i].dir_start == dir)
            m |= 1u << i;
    return m;
}

static int fw_retire_dir(finder_shell_t *sh, finder_dir_id_t dir)
{
    uint16_t kept = 0u;
    int dropped;

    for (int i = 0; i < sh->window_cap; i++) {
        finder_window_t *w = &sh->windows[i];
        if (!w->open || w->is_root || w->dir_start != dir) continue;
        DisposeWindow(sh->wm, &w->rec);
        w->open   = 0u;
        w->view.n = 0u;
        finder_click_reset(&w->click);
        sh->purge_closed |= 1u << i;
    }
    for (uint16_t i = 0u; i < sh->n_views; i++)
        if (sh->views[i].dir_start != dir) sh->views[kept++] = sh->views[i];
    dropped = (kept != sh->n_views);
    sh->n_views = kept;
    return dropped;
}

/* THE DEPTH-FIRST PURGE of everything UNDER directory `root` (Sec 12). Shared
 * verbatim by Empty Trash (root = \TRASH) and by Delete Now (root = the folder
 * being deleted; bead initech-vnl4), so the two destructive paths cannot drift:
 * the same locked-descendant refusal, the same depth limit, the same retirement
 * of every view of a removed folder. `root` itself is never removed here. */
typedef struct fw_purge {
    uint16_t purged, refused;
    int      write_protected;
    int      locked, views_dropped;
    unsigned touched;               /* surviving views whose listing changed */
} fw_purge_t;

static void fw_purge_tree(finder_shell_t *sh, finder_dir_id_t root, fw_purge_t *p)
{
    struct {
        finder_dir_id_t dir; uint16_t skip;
        char     name[FINDER_DESK_NAME_MAX];   /* this folder's name in its parent */
    } st[FINDER_TRASH_DEPTH];
    int d = 0, rc;
    fw_item_t it;

    /* DEPTH-FIRST. Each level remembers how many leading items it had to
     * REFUSE (`skip`), so the walk always takes the first item it has not
     * given up on: delete it, or descend into it; an emptied level is
     * removed from its parent on the way back up. Every step deletes an
     * entry, refuses one (skip grows), descends or ascends, so it ends. */
    st[0].dir  = root;
    st[0].skip = 0u;
    for (;;) {
        rc = fw_item(sh, st[d].dir, (int)st[d].skip, &it);
        if (rc <= 0) {
            if (d == 0) break;
            /* The level is as empty as it will get: remove the folder. */
            rc = sh->fs.rmdir(sh->fs.user, st[d].name, st[d - 1].dir);
            if (rc == FINDER_WIN_ERR_WRITEPROTECT) {
                p->write_protected = 1; p->refused++; return;
            }
            d--;
            if (rc == (int)FINDER_WIN_OK) {
                p->purged = (uint16_t)(p->purged + 1u);
                p->touched |= fw_slots_of(sh, st[d].dir);
                /* The folder is GONE: so is every view of it (audit L002). */
                p->views_dropped |= fw_retire_dir(sh, st[d + 1].dir);
            } else {
                p->refused = (uint16_t)(p->refused + 1u);
                st[d].skip = (uint16_t)(st[d].skip + 1u);
            }
            continue;
        }
        /* Recheck each live entry, including descendants locked after staging.
         * Apple_Macintosh_System_Software_Users_Guide_V6.0.pdf pp. 88, 112.
         * L118: protection has its own result, retained origins and feedback. */
        if ((it.attr & FINDER_ATTR_READONLY) != 0u) {
            p->locked = 1;
            p->refused = (uint16_t)(p->refused + 1u);
            st[d].skip = (uint16_t)(st[d].skip + 1u);
            continue;
        }
        if ((it.attr & (uint8_t)FINDER_ATTR_DIRECTORY) != 0u) {
            if (d + 1 >= FINDER_TRASH_DEPTH) {          /* too deep: refuse loud */
                p->refused = (uint16_t)(p->refused + 1u);
                st[d].skip = (uint16_t)(st[d].skip + 1u);
                continue;
            }
            d++;
            st[d].dir  = it.cl;
            st[d].skip = 0u;
            fw_copy83(st[d].name, it.name);
            continue;
        }
        rc = sh->fs.unlink(sh->fs.user, it.name, st[d].dir);
        if (rc == FINDER_WIN_ERR_WRITEPROTECT) {
            p->write_protected = 1; p->refused++; return;
        }
        if (rc == (int)FINDER_WIN_OK) {
            p->purged = (uint16_t)(p->purged + 1u);
            p->touched |= fw_slots_of(sh, st[d].dir);
        } else {
            p->refused = (uint16_t)(p->refused + 1u);
            st[d].skip = (uint16_t)(st[d].skip + 1u);
        }
    }

}

finder_win_status_t finder_shell_empty_trash(finder_shell_t *sh,
                                             uint16_t *out_purged,
                                             uint16_t *out_refused,
                                             uint8_t *out_db_dirty)
{
    uint16_t kept = 0u;
    finder_dir_id_t dirs[FINDER_VOLUME_SLOTS];
    fw_purge_t p;

    if (out_purged != 0)   *out_purged = 0u;
    if (out_refused != 0)  *out_refused = 0u;
    if (out_db_dirty != (uint8_t *)0)  *out_db_dirty = 0u;
    if (sh != (finder_shell_t *)0) sh->purge_closed = 0u;
    if (!fw_trash_ok(sh) ||
        sh->fs.unlink == (int (*)(void *, const char *, finder_dir_id_t))0 ||
        sh->fs.rmdir == (int (*)(void *, const char *, finder_dir_id_t))0)
        return FINDER_WIN_ERR_NULL;
    unsigned n = fw_trash_dirs(sh, dirs);
    if (n == 0) return FINDER_WIN_ERR_NOTRASH;

    fw_zero(&p, (uint32_t)sizeof p);
    for (unsigned i = 0; i < n; i++) fw_purge_tree(sh, dirs[i], &p);

    /* Remove an origin only when its own Trash was scanned and the item
     * is gone. Another volume may still have a file with the same name. */
    for (uint16_t i = 0u; i < sh->n_origins; i++) {
        finder_origin_rec_t *origin = &sh->origins[i];
        unsigned drive = finder_dir_drive(origin->dir_start, sh->volume_drive);
        unsigned k = 0;
        while (k < n && finder_dir_drive(dirs[k], sh->volume_drive) != drive) k++;
        if (k == n || fw_has_item(sh, dirs[k], origin->name83))
            sh->origins[kept++] = *origin;
    }
    if ((kept != sh->n_origins || p.views_dropped) && out_db_dirty != (uint8_t *)0)
        *out_db_dirty = 1u;
    sh->n_origins = kept;

    /* An open Trash window shows what is left -- and so does every SURVIVING
     * folder window the walk deleted something out of (a partial purge: the
     * folder stayed for a locked descendant, its removed children must not
     * stay on as icons naming freed clusters). A retired slot is closed and
     * no longer matches. */
    for (int i = 0; i < sh->window_cap; i++)
        if (sh->windows[i].open && sh->windows[i].is_trash)
            p.touched |= 1u << i;
    for (unsigned i = 0; i < n; i++) p.touched |= fw_slots_of(sh, dirs[i]);
    for (int i = 0; i < sh->window_cap; i++)
        if ((p.touched & (1u << i)) != 0u && sh->windows[i].open &&
            finder_win_populate(sh, i) == FINDER_WIN_OK)
            finder_win_invalidate_all(sh, i);
    (void)finder_shell_recount_trash(sh);
    if (sh->purge_closed != 0u) {
        /* No selection, open-predicate or group head may still name a
         * retired slot (the command context is recomputed from the live
         * windows only). */
        fw_refresh_group_head(sh);
        finder_shell_sync_ctx(sh);
    }
    if (out_purged != 0)  *out_purged = p.purged;
    if (out_refused != 0) *out_refused = p.refused;
    if (p.write_protected) return FINDER_WIN_ERR_WRITEPROTECT;
    return p.locked ? FINDER_WIN_ERR_LOCKED : FINDER_WIN_OK;
}

/* DELETE NOW (bead initech-vnl4; audit docs/audits/2026-10-23-desktop
 * REPORT.md L001, P1): a volume that is FULL and has no \TRASH cannot stage
 * anything -- staging needs the Trash directory, and making it needs a free
 * cluster -- so without this verb the Finder offers no way at all to free
 * space. The period guidance for a full disk is "You can remove items from
 * the disk to free up more space" (Apple_Macintosh_System_Software_Users_
 * Guide_V6.0.pdf printed p. 262); the kernel asks first (the CAUTION alert,
 * "remove ... permanently", the Empty Trash confirm's own words, Sec 12) and
 * calls this ONLY on OK. Removes item `idx` of window `slot` IN PLACE: a
 * document by unlink, a folder by the SAME depth-first walk Empty Trash uses
 * (fw_purge_tree) and then rmdir. A locked item, or a locked descendant,
 * refuses FINDER_WIN_ERR_LOCKED and the folder stays (pp. 88, 112: unlock
 * before discarding). The window, and any view the walk touched, is
 * re-listed; every view of a removed folder is retired (audit L002). */
finder_win_status_t finder_shell_delete_item(finder_shell_t *sh, int slot,
                                             int idx, uint16_t *out_purged,
                                             uint8_t *out_db_dirty)
{
    finder_window_t *w;
    fw_item_t it;
    fw_purge_t p;
    finder_win_status_t st;
    char name[FINDER_DESK_NAME_MAX];
    finder_dir_id_t dir;
    int n, rc, found = 0;

    if (out_purged != 0)   *out_purged = 0u;
    if (out_db_dirty != (uint8_t *)0)  *out_db_dirty = 0u;
    if (!fw_slot_ok(sh, slot) || !sh->have_fs ||
        sh->fs.enumerate == (int (*)(void *, finder_dir_id_t, finder_enum_cb, void *))0 ||
        sh->fs.unlink == (int (*)(void *, const char *, finder_dir_id_t))0 ||
        sh->fs.rmdir == (int (*)(void *, const char *, finder_dir_id_t))0)
        return FINDER_WIN_ERR_NULL;
    w = &sh->windows[slot];
    if (idx < 0 || idx >= (int)w->view.n) return FINDER_WIN_ERR_NULL;
    sh->purge_closed = 0u;
    /* The view must still BE its folder (Sec 10d). */
    st = finder_win_check_live(sh, slot);
    if (st != FINDER_WIN_OK) return st;
    dir = finder_win_item_dir(w, idx);
    fw_copy83(name, w->view.icons[idx].name);
    if (finder_win_is_service(dir, name)) return FINDER_WIN_ERR_SERVICE;
    /* The DISK says what the item is, not the icon (it may predate a lock). */
    for (n = 0; (rc = fw_item(sh, dir, n, &it)) > 0; n++)
        if (fw_ieq(it.name, name)) { found = 1; break; }
    if (rc < 0) return FINDER_WIN_ERR_ENUM;
    if (!found) return FINDER_WIN_ERR_MOVE;
    if ((it.attr & FINDER_ATTR_READONLY) != 0u) return FINDER_WIN_ERR_LOCKED;

    fw_zero(&p, (uint32_t)sizeof p);
    if ((it.attr & (uint8_t)FINDER_ATTR_DIRECTORY) != 0u) {
        /* contract, test-finder-ops O18: skipping the walk cannot delete a tree. */
        fw_purge_tree(sh, it.cl, &p);
        if (!p.locked && p.refused == 0u) {
            rc = sh->fs.rmdir(sh->fs.user, name, dir);
            if (rc == FINDER_WIN_ERR_WRITEPROTECT) return FINDER_WIN_ERR_WRITEPROTECT;
            if (rc == (int)FINDER_WIN_OK) {
                p.purged = (uint16_t)(p.purged + 1u);
                /* O18 also grades this root retirement, outside the walk. */
                p.views_dropped |= fw_retire_dir(sh, it.cl);
            } else {
                p.refused = (uint16_t)(p.refused + 1u);
            }
        }
    } else if ((rc = sh->fs.unlink(sh->fs.user, name, dir)) == (int)FINDER_WIN_OK) {
        p.purged = (uint16_t)(p.purged + 1u);
    } else {
        if (rc == FINDER_WIN_ERR_WRITEPROTECT) return FINDER_WIN_ERR_WRITEPROTECT;
        p.refused = (uint16_t)(p.refused + 1u);
    }

    p.touched |= fw_slots_of(sh, dir);
    for (int i = 0; i < sh->window_cap; i++)
        if ((p.touched & (1u << i)) != 0u && sh->windows[i].open &&
            finder_win_populate(sh, i) == FINDER_WIN_OK)
            finder_win_invalidate_all(sh, i);
    if (sh->purge_closed != 0u) {
        fw_refresh_group_head(sh);
        finder_shell_sync_ctx(sh);
    }
    if (out_purged != 0)  *out_purged = p.purged;
    if (out_db_dirty != (uint8_t *)0) *out_db_dirty = (uint8_t)(p.views_dropped ? 1u : 0u);
    if (p.locked) return FINDER_WIN_ERR_LOCKED;
    if (p.write_protected) return FINDER_WIN_ERR_WRITEPROTECT;
    return (p.refused != 0u) ? FINDER_WIN_ERR_MOVE : FINDER_WIN_OK;
}

/* libc-free decimal (contract); returns the digit count written. */
static int fw_utoa(char *dst, uint32_t v)
{
    char tmp[10];
    int n = 0, k = 0;
    do { tmp[n++] = (char)('0' + (v % 10u)); v /= 10u; } while (v != 0u);
    while (n > 0) dst[k++] = tmp[--n];
    return k;
}

static int fw_cat(char *dst, int at, const char *s)
{
    while (*s != '\0' && at < 200) dst[at++] = *s++;
    return at;
}

static int fw_alert_wrap(const char *msg,
                         char out[FINDER_ALERT_LINES][FINDER_ALERT_LINE_MAX]);

int finder_trash_alert_text(uint16_t items, uint32_t bytes,
                            char out[FINDER_ALERT_LINES][FINDER_ALERT_LINE_MAX])
{
    char msg[208];
    int  n = 0;
    int  one = (items == 1u);

    /* The corpus wording (Sec 12), "Trash" for "Wastebasket"; the SINGULAR
     * agreement ("1 item, which uses ... this item") is authored, no local
     * reference shows it. */
    n = fw_cat(msg, n, "The Trash contains ");
    n += fw_utoa(msg + n, items);
    n = fw_cat(msg, n, one ? " item" : " items");
    if (bytes != FINDER_TRASH_BYTES_UNKNOWN) {
        n = fw_cat(msg, n, one ? ", which uses " : ", which use ");
        n += fw_utoa(msg + n, bytes / 1024u + (bytes % 1024u != 0u));
        n = fw_cat(msg, n, "K of disk space");
    }
    n = fw_cat(msg, n, one ? ". Are you sure you want to remove this item permanently?"
                           : ". Are you sure you want to remove these items permanently?");
    msg[n] = '\0';
    return fw_alert_wrap(msg, out);
}

/* Special > Exit to InitechDOS (bead initech-3p1a): the operator's wording
 * (2026-10-16), the SAME wrap. */
int finder_exit_dos_alert_text(char out[FINDER_ALERT_LINES][FINDER_ALERT_LINE_MAX])
{
    return fw_alert_wrap("Are you sure you want to exit to InitechDOS?", out);
}

/* Delete Now (bead initech-vnl4, audit 2026-10-23 desktop L001): the confirm
 * a full volume with no \TRASH puts up instead of a dead-end refusal. The
 * question is the Empty Trash confirm's own ("Are you sure you want to remove
 * ... permanently?", Sec 12); the first sentence, naming why the Trash cannot
 * take the item, is authored -- no local Finder string exists for it. */
int finder_delete_now_alert_text(const char *name,
                                 char out[FINDER_ALERT_LINES][FINDER_ALERT_LINE_MAX])
{
    char msg[208];
    int  n = 0;

    n = fw_cat(msg, n, "There is no room on the disk for the Trash. Are you sure you want to remove ");
    n = fw_cat(msg, n, name != (const char *)0 ? name : "");
    n = fw_cat(msg, n, " permanently?");
    msg[n] = '\0';
    return fw_alert_wrap(msg, out);
}

/* tdnl.61/.63/.62/.66/.72/.57. Wording is the bead/operator wording,
 * NOT claimed as extracted native strings: no corresponding alert text is
 * captured locally. Chrome reuses the independently graded Dialog Manager. */
int finder_error_alert_text(finder_win_status_t st, const char *name,
                            char out[FINDER_ALERT_LINES][FINDER_ALERT_LINE_MAX])
{
    const char *msg;
    char replace[208];
    switch(st) {
    case FINDER_WIN_ERR_WRITEPROTECT:
        /* MSG-DOS-0008, kernel/include/dos_messages.json; IBM DOS 3.30
         * User's Guide Appendix F p.365 (PDF450). Finder alert form. */
        msg="Write protect error."; break;
    case FINDER_WIN_ERR_DISKFULL:
        msg="The disk is full."; break;
    case FINDER_WIN_ERR_FULL:
        msg="The folder could not be opened because there is not enough memory to open another window."; break;
    case FINDER_WIN_ERR_MEMORY:
        msg="The folder could not be opened because there is not enough memory to display its contents."; break;
    case FINDER_WIN_ERR_ENUM:
        msg="The folder could not be opened because its contents could not be read."; break;
    case FINDER_WIN_ERR_STORAGE:
        msg="The disk could not be updated."; break;
    case FINDER_WIN_ERR_MOVE_UNCERTAIN:
        msg="The disk could not be updated. The item may have been moved."; break;
    case FINDER_WIN_ERR_APPBUSY:
        msg="Close the running application before opening another."; break;
    case FINDER_WIN_ERR_LAUNCH:
    case FINDER_WIN_ERR_CRASH:
        msg=st==FINDER_WIN_ERR_CRASH ? "The application has unexpectedly quit." :
            "The application could not be opened."; break;
    case FINDER_WIN_ERR_EXISTS:
    case FINDER_WIN_ERR_COPY_EXISTS: {
        int n=fw_cat(replace,0,"An item named ");
        n=fw_cat(replace,n,name?name:"");
        n=fw_cat(replace,n," already exists in this location. Do you want to replace it with the one you're ");
        n=fw_cat(replace,n,st==FINDER_WIN_ERR_COPY_EXISTS?"copying?":"moving?");
        replace[n]='\0'; msg=replace; break;
    }
    case FINDER_WIN_ERR_CYCLE:
        msg="A folder cannot be moved inside itself."; break;
    case FINDER_WIN_ERR_SERVICE:
        msg="This item is used by the Finder and cannot be moved."; break;
    case FINDER_WIN_ERR_SAMEDIR:
        msg="The item is already in this folder."; break;
    case FINDER_WIN_ERR_NOTRASH:
        /* bead initech-vnl4 (audit 2026-10-23 desktop L007): opening the
         * Trash on a volume with no \TRASH (it could not be made: the disk
         * is full) names the operation that failed, never the generic "could
         * not be moved" -- no move was asked for. Wording authored (no local
         * Finder string for it); the System 6 guide's own advice for a full
         * disk is "remove items from the disk to free up more space"
         * (Apple_Macintosh_System_Software_Users_Guide_V6.0.pdf printed
         * p. 262), which the Delete Now route (finder_shell_delete_item)
         * makes possible.
         * MUTANT FINDER_MUT_NOTRASH_GENERIC (contract): the pre-fix fall-through
         * to the move wording. NEVER in a real build. */
        msg="The Trash could not be opened because there is no room for it on the disk."; break;
    default: msg="The item could not be moved. The disk may be full or the folder may no longer be available."; break;
    }
    return fw_alert_wrap(msg,out);
}

/* GREEDY WORD WRAP of an alert message into FINDER_ALERT_TEXT_W columns
 * (shared by every Finder alert). */
static int fw_alert_wrap(const char *msg,
                         char out[FINDER_ALERT_LINES][FINDER_ALERT_LINE_MAX])
{
    int line = 0, i = 0;

    for (int l = 0; l < FINDER_ALERT_LINES; l++) out[l][0] = '\0';
    /* GREEDY WORD WRAP on Chicago 12 advances: a word joins the line when
     * the line plus a space plus the word still fits FINDER_ALERT_TEXT_W. */
    while (msg[i] != '\0' && line < FINDER_ALERT_LINES) {
        int j = i, ww = 0, len = 0, lw = 0;
        char *o = out[line];
        while (o[len] != '\0') { lw += chicago12_advance((unsigned char)o[len]); len++; }
        while (msg[j] != '\0' && msg[j] != ' ') ww += chicago12_advance((unsigned char)msg[j++]);
        if (len != 0 && lw + chicago12_advance(' ') + ww > FINDER_ALERT_TEXT_W) {
            line++;                               /* the word opens a new line */
            continue;
        }
        if (len != 0) o[len++] = ' ';
        while (i < j && len < FINDER_ALERT_LINE_MAX - 1) o[len++] = msg[i++];
        o[len] = '\0';
        i = j;
        while (msg[i] == ' ') i++;
    }
    return (line < FINDER_ALERT_LINES) ? line + 1 : FINDER_ALERT_LINES;
}

/* ===========================================================================
 * THE COMMAND EXECUTION HOOK  (finder_cmd.h FinderCtx.exec)
 * ===========================================================================*/

/* Mac Guide V6 pp.87-90; approved reduced Info is regular-file-only. Scan
 * again at invocation so neither a stale view nor a late I/O failure opens a
 * misleading Info dialog. Enumeration is read-only and must finish cleanly. */
typedef struct { const char *name; finder_file_info_t info; unsigned matches; } fw_info_scan_t;
static int fw_info_entry(const finder_dirent_t *e,void *user)
{
    fw_info_scan_t *s=user;
    if(fw_ieq(e->name83,s->name) && !(e->attribute&(FINDER_ATTR_DIRECTORY|FINDER_ATTR_VOLLABEL))){
        unsigned n=0;while(n<12&&e->name83[n]){s->info.name83[n]=e->name83[n];n++;}
        if(e->name83[n])return 0;
        s->info.name83[n]=0;s->info.size=e->size;
        s->info.date=e->date;s->info.locked=!!(e->attribute&FINDER_ATTR_READONLY);s->matches++;
    }
    return 0;
}
int finder_file_info(finder_shell_t *sh,finder_file_info_t *out)
{
    if(!sh||!out||!sh->have_fs||!sh->fs.enumerate)return 0;
    int slot=finder_win_front_slot(sh),selected=-1;
    if(slot<0)return 0;
    finder_window_t *w=&sh->windows[slot];
    for(int i=0;i<w->view.n;i++)if(w->view.icons[i].selected){if(selected>=0)return 0;selected=i;}
    if(selected<0)return 0;
    finder_desk_icon_t *ic=&w->view.icons[selected];
    if(ic->kind!=FINDER_ICON_FILE&&ic->kind!=FINDER_ICON_APP)return 0;
    if(finder_win_check_live(sh,slot)!=FINDER_WIN_OK)return 0;
    fw_info_scan_t scan;fw_zero(&scan,sizeof scan);scan.name=ic->name;
    if(sh->fs.enumerate(sh->fs.user,finder_win_item_dir(w, selected),fw_info_entry,&scan)!=0||scan.matches!=1)return 0;
    *out=scan.info;return 1;
}
static char *fw_info_number(char *dst,uint32_t n)
{
    char digits[10];unsigned k=0;
    do{digits[k++]=(char)('0'+n%10);n/=10;}while(n);
    while(k)*dst++=digits[--k];
    *dst=0;return dst;
}
void finder_file_info_lines(const finder_file_info_t *i,char lines[4][64])
{
    fw_copy83(lines[0],"Name: ");unsigned n=6;
    for(unsigned k=0;i->name83[k];k++)lines[0][n++]=i->name83[k];
    lines[0][n]=0;
    fw_copy83(lines[1],"Size: ");char *end=fw_info_number(lines[1]+6,i->size);
    const char *bytes=" bytes";while(*bytes)*end++=*bytes++;*end=0;
    const char *label="Modified: ";n=0;while(label[n]){lines[2][n]=label[n];n++;}
    if(!i->date){const char *unknown="Not recorded";while(*unknown)lines[2][n++]=*unknown++;lines[2][n]=0;}
    else {
        unsigned m=(i->date>>5)&15,d=i->date&31,y=1980+(i->date>>9);
        lines[2][n++]=(char)('0'+m/10);lines[2][n++]=(char)('0'+m%10);lines[2][n++]='/';
        lines[2][n++]=(char)('0'+d/10);lines[2][n++]=(char)('0'+d%10);lines[2][n++]='/';
        (void)fw_info_number(lines[2]+n,y);
    }
    const char *lock=i->locked?"Locked: Yes":"Locked: No";
    for(n=0;lock[n];n++)lines[3][n]=lock[n];
    lines[3][n]=0;
}
/* The existing alert's 285-pixel text area, three rows below its title.
 * Wrap by the public Chicago advances. CR/LF are line breaks. Other control
 * and non-ASCII bytes are visible hexadecimal escapes, never silently lost. */
static void fw_clip_page(finder_clipboard_t *v,uint32_t start)
{
    uint32_t p=start;fw_zero(v->lines,sizeof v->lines);v->start=start;
    for(unsigned r=0;r<3&&p<v->length;r++){
        unsigned col=0,width=0;
        while(p<v->length){
            unsigned char c=v->bytes[p];
            if(c=='\r'||c=='\n'){p++;if(c=='\r'&&p<v->length&&v->bytes[p]=='\n')p++;break;}
            char token[5];unsigned k,len=1,tw=0;
            token[0]=(char)c;token[1]=0;
            if(c<32||c>126){static const char hex[]="0123456789ABCDEF";token[0]='\\';token[1]='x';token[2]=hex[c>>4];token[3]=hex[c&15];token[4]=0;len=4;}
            for(k=0;k<len;k++)tw+=(unsigned)chicago12_advance((unsigned char)token[k]);
            if(width+tw>FINDER_ALERT_TEXT_W||col+len>=sizeof v->lines[0])break;
            for(k=0;k<len;k++)v->lines[r][col++]=token[k];
            width+=tw;p++;
        }
    }
    v->next=p;
}
int finder_clipboard_snapshot(finder_clipboard_t *v,const FlairScrap *scrap)
{
    if(!v||!scrap)return -1;
    uint32_t len=0;int32_t n=FlairGetScrap(scrap,FLAIR_SCRAP_TYPE_TEXT,v->bytes,sizeof v->bytes,&len);
    if(n==-1)len=0;
    else if(n<0||(uint32_t)n!=len||len>sizeof v->bytes)return -1;
    v->length=len;fw_clip_page(v,0);return 0;
}
void finder_clipboard_next(finder_clipboard_t *v)
{if(v&&v->next<v->length)fw_clip_page(v,v->next);}
void finder_clipboard_previous(finder_clipboard_t *v)
{
    if(!v||!v->start)return;
    uint32_t target=v->start;fw_clip_page(v,0);
    while(v->next<target&&v->next>v->start){uint32_t next=v->next;fw_clip_page(v,next);}
}

int finder_clipboard_show(finder_clipboard_t *v,const FlairScrap *scrap,
    finder_clipboard_dialog_fn dialog,void *user)
{
    if(!dialog||finder_clipboard_snapshot(v,scrap)<0)return -1;
    const char *text[4]={"Clipboard",v->lines[0],v->lines[1],v->lines[2]};
    for(;;){
        const char *buttons[3]={"Close",0,0};unsigned n=1,next=0,prev=0;
        if(v->next<v->length){next=++n;buttons[n-1]="Next";}
        if(v->start){prev=++n;buttons[n-1]="Previous";}
        uint16_t hit=dialog(user,text,buttons,n);
        if(next&&hit==next)finder_clipboard_next(v);
        else if(prev&&hit==prev)finder_clipboard_previous(v);
        else return 0;
    }
}
