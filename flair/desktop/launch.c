/* Extracted production launch; reference: legacy-final kmain.c. */
#include "desktop_internal.h"
#include "fat_path.h"
#include "initechmz_extended.h"

void flair_live_tenant_service(flair_live_ctx_t *ctx, const boot_info_t *bi)
{
    FlairApp *app = tbx_take_affirm();
    if (app != (FlairApp *)0 && g_ten_plist != (FlairProcessList *)0) {
        EventRecord ev0;
        FlairApp *prev = g_ten_plist->head;
        ev0.what = (uint16_t)nullEvent;
        ev0.message = 0u;
        ev0.when = 0u;
        ev0.where.h = 0;
        ev0.where.v = 0;
        ev0.modifiers = 0u;
        if (FlairProcess_activate(g_ten_plist, ctx->wm, &ev0, app))
            flair_live_finish_tenant_switch(ctx, bi, g_ten_plist, prev,
                                            g_ten_barport);
    }
    if (tbx_take_mbar_redraw() && g_ten_barport != (GrafPort *)0 &&
        g_ten_plist != (FlairProcessList *)0) {
        DrawMenuBar(g_ten_barport, shell_front_menubar(ctx->scene,
                    flair_live_tenant_bar(ctx, g_ten_plist)), -1,
                    (const region_t *)0);
        flair_desktop_present(bi, &ctx->off);
    }
    if (tbx_take_drew()) flair_desktop_present(bi, &ctx->off);
    flair_live_tenant_alert(ctx, bi);
    flair_live_tenant_scrollbar(ctx, bi);
    flair_live_tenant_sf(ctx, bi);
    flair_live_tenant_track(ctx, bi);
    flair_live_tenant_filecopy(ctx, bi);
    {
        int reaped=tbx_reap();
        if (!reaped) return;
        if(reaped<0) (void)finder_notice(ctx,bi,
            reaped==-2?FINDER_WIN_ERR_LAUNCH:FINDER_WIN_ERR_CRASH,"");
    }
    /* The Finder comes forward again: an open window lists what the program
     * saved, renamed or deleted in it, as after a DOS program below
     * (initech-msilh). A window whose folder did not change is left as is. */
    if (g_finder_shell != (finder_shell_t *)0) finder_shell_refresh_windows(g_finder_shell);
    flair_live_repaint(ctx);
    if (g_ten_barport != (GrafPort *)0)
        DrawMenuBar(g_ten_barport, shell_front_menubar(ctx->scene,
                    flair_live_tenant_bar(ctx, ctx->plist)), -1,
                    (const region_t *)0);
    flair_desktop_present(bi, &ctx->off);
}

static int finder_uses_dos_loader(const char *name83, finder_dir_id_t dir)
{
    finder_shell_t *sh = g_finder_shell;
    uint8_t header[INITECHMZ_TAG_OFF + 2u];
    uint32_t got = 0u;

    if (finder_win_has_extension(name83, "COM")) return 1;
    if (!sh || !sh->have_fs || !sh->fs.read_partial ||
        sh->fs.read_partial(sh->fs.user, name83, dir, 0u,
                            sizeof header, header, &got) != FINDER_WIN_OK ||
        got != sizeof header)
        return 0;
    /* The tag selects the execution ABI. The DOS loader checks the image. */
    return header[0] == 'M' && header[1] == 'Z' &&
        (header[INITECHMZ_TAG_OFF] | (header[INITECHMZ_TAG_OFF + 1u] << 8)) ==
        INITECHMZ_EXT_TAG;
}

/* DOS 3.30 Technical Reference, AH=0Eh and AH=3Bh. Finder supplies the
 * program's folder as its working directory (installed-pair audit, rkglu). */
static int finder_dos_directory(finder_dir_id_t dir)
{
    unsigned drive = finder_dir_drive(dir, g_finder_drive);
    uint16_t cluster = finder_dir_cluster(dir);
    char path[1u + INT21_CWD_MAX] = { '\\' };
    if (fat_directory_path(g_finder_vol, g_finder_dirbuf, g_finder_fat,
                           g_finder_fat_len, cluster, path + 1, INT21_CWD_MAX))
        return 0;

    int_frame_t f = { .eax = 0x0e00u, .edx = drive };
    int21_dispatch(&f);
    if (int21_current_drive() != drive) return 0;

    f.eax = 0x3b00u;
    f.edx = (uint32_t)(uintptr_t)path;
    int21_dispatch(&f);
    return !(f.eflags & 1u) && int21_cwd_save().start_cluster == cluster;
}

/* Legacy text-app handoff (kmain_legacy.c, App Contract O-7). The DOS
 * child's memory is disjoint from FLAIR's heap. Hand over the console and
 * the keys queued after Open, then present the preserved desktop again. */
static void finder_run_dos(flair_live_ctx_t *ctx, const boot_info_t *bi,
                           const char *name83, finder_dir_id_t dir)
{
    if (tbx_resident_name()) {
        (void)finder_notice(ctx, bi, FINDER_WIN_ERR_APPBUSY, name83);
        return;
    }

    int21_cwd_snapshot_t caller = int21_cwd_save();
    if (!finder_dos_directory(dir)) {
        int21_cwd_restore(&caller);
        (void)finder_notice(ctx, bi, FINDER_WIN_ERR_LAUNCH, name83);
        return;
    }

    int cursor_visible = g_flair_cursor_visible;
    if (cursor_visible) flair_cursor_hide();
    desktop_console_restore();

    unsigned long flags;
    __asm__ __volatile__("pushf; pop %0; cli" : "=r"(flags) : : "memory");
    kbd_state_t replay = g_flair_consumed_keys;
    kbd_set_input_owner(KBD_OWNER_DOS);
    int21_conin_handoff();
    uint32_t end = g_flair_kbd_ring.head;
    for (uint32_t i = g_flair_kbd_ring.tail; i != end; i++) {
        const flair_raw_event_t *raw = &g_flair_kbd_ring.slots[i & FLAIR_RAW_RING_MASK];
        if (raw->kind == FLAIR_RAW_KEYBOARD)
            kbd_console_replay(&replay, (uint8_t)raw->payload);
    }
    __asm__ __volatile__("push %0; popf" : : "r"(flags) : "memory", "cc");

    serial_puts("FLAIR-TEXT name=");
    serial_puts(name83);
    serial_putc('\n');
    /* The resident EXEC backend uses this same public loader and caller
     * environment. The selected I/O drive and directory also qualify the
     * executable path in that environment for sibling overlay lookup. */
    uint8_t rc = 0u;
    loader_bind_fat_volume(g_finder_vol, g_finder_fat, g_finder_fat_len);
    loader_status_t st = load_program_from_fat(name83, finder_dir_cluster(dir),
                                              0, 0u, 0u, &rc);
    int21_cwd_restore(&caller);
    loader_bind_fat_volume(g_finder_vol, g_finder_fat, g_finder_fat_len);

    __asm__ __volatile__("pushf; pop %0; cli" : "=r"(flags) : : "memory");
    /* Cook physical releases while suppressing delivery to the Finder. */
    EventRecord ignored;
    while (g_flair_kbd_ring.tail != g_flair_kbd_ring.head)
        (void)GetNextEvent(&g_flair_kbd_ring, 0u, &ignored);
    kbd_set_input_owner(KBD_OWNER_GUI);
    int21_conin_handoff();
    __asm__ __volatile__("push %0; popf" : : "r"(flags) : "memory", "cc");

    if (st == LOADER_OK) {
        finder_shell_refresh_windows(g_finder_shell);
        flair_live_repaint_present(ctx, bi);
    } else {
        flair_desktop_present(bi, &ctx->off);
    }
    if (cursor_visible) flair_cursor_show(g_flair_cursor_x, g_flair_cursor_y);
    if (st == LOADER_OK) {
        serial_puts("FLAIR-TEXT-EXIT rc=");
        serial_putu(rc);
    } else {
        serial_puts("FLAIR-TEXT-FAIL rc=");
        serial_putu(st);
    }
    serial_puts("\nFLAIR-RESUME\n");
    if (st != LOADER_OK) (void)finder_notice(ctx, bi, FINDER_WIN_ERR_LAUNCH, name83);
}

void flair_live_launch_app(flair_live_ctx_t *ctx, const boot_info_t *bi,
                                  const char *name83, finder_dir_id_t dir_start)
{
    int rc;
    /* The loader is bound to the system volume (volumes.c). A program on
     * another mounted volume is refused loudly rather than loaded from the
     * same-numbered directory of the system disk. */
    if (finder_dir_drive(dir_start, g_finder_drive) != g_finder_drive) {
        serial_puts("FLAIR-LAUNCH-REFUSED name=");
        serial_puts(name83);
        serial_puts(" other-volume\n");
        (void)finder_notice(ctx,bi,FINDER_WIN_ERR_LAUNCH,name83);
        return;
    }
    if (finder_uses_dos_loader(name83, dir_start)) {
        finder_run_dos(ctx, bi, name83, dir_start);
        return;
    }
    rc=tbx_launch(name83, finder_dir_cluster(dir_start));
    flair_live_tenant_service(ctx, bi);
    if (rc < 0)
        (void)finder_notice(ctx, bi, rc == TBX_ERR_BUSY ?
                           FINDER_WIN_ERR_APPBUSY : FINDER_WIN_ERR_LAUNCH, name83);
}

void flair_live_tenant_heard(flair_live_ctx_t *ctx, const boot_info_t *bi)
{
    flair_live_tenant_service(ctx, bi);
    flair_desktop_present(bi, &ctx->off);
}

__attribute__((unused))
void flair_live_tenant_menu_result(flair_live_ctx_t *ctx,
                                          const boot_info_t *bi,
                                          const MenuBar *bar, uint32_t sel,
                                          const EventRecord *ev)
{
    if (tbx_menu_choice(bar, sel, ev, "mouse"))
        flair_live_tenant_heard(ctx, bi);
}

int flair_live_tenant_key(flair_live_ctx_t *ctx, const boot_info_t *bi,
                                 const EventRecord *ev)
{
    if (!tbx_menu_key(ev)) return 0;
    flair_live_tenant_heard(ctx, bi);
    return 1;
}

const fat12_volume_t *g_finder_vol;
unsigned g_finder_drive;

void *g_finder_fat;

uint32_t g_finder_fat_len;

void *g_finder_secbuf;

char g_finder_vol_label[12];

uint8_t g_finder_db_buf[FINDER_DB_MAX_BYTES];

uint8_t g_finder_dirbuf[FINDER_FS_MAX_SPC * BLOCKDEV_SECTOR_SIZE];

uint8_t g_finder_clusbuf[FINDER_FS_MAX_SPC * BLOCKDEV_SECTOR_SIZE];
