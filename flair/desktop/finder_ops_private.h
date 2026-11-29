/* Ref: ADR-0014 DEC-14-6.2. Enumeration callback stays resident: the
 * filesystem receives its resident address, never a raw overlay address. */
#ifndef FLAIR_FINDER_OPS_PRIVATE_H
#define FLAIR_FINDER_OPS_PRIVATE_H
#include "finder_ops.h"
typedef struct fo_entry_probe {
    const char *name;
    finder_win_meta_t meta;
    finder_dir_id_t cluster;
    int found;
} fo_entry_probe_t;
int fo_entry_cb(const finder_dirent_t *, void *);

/* A batch reserves view space, writes its entries and then updates the
 * models. Keeping those steps apart lets the caller undo earlier entries
 * after a refusal without losing icon positions or Trash origins. */
finder_win_status_t finder_ops_prepare_drop(finder_shell_t *sh, int src_slot,
    int src_idx, const finder_tgt_t *t, uint16_t count,
    finder_win_meta_t *meta, finder_move_result_t *out);
finder_win_status_t finder_ops_write_drop(finder_shell_t *sh,
    finder_move_result_t *out);
void finder_ops_finish_drop(finder_shell_t *sh, int src_slot, int src_idx,
    const finder_tgt_t *t, int16_t gx, int16_t gy,
    const finder_win_meta_t *meta, finder_move_result_t *out);
#endif
