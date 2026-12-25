/* int21.h -- InitechDOS INT 21h dispatcher (the `int 0x21` syscall spine).
 *
 * beads: initech-509.5 ("INT 21h dispatcher: full controlled register").
 *        Gate ratification: initech-1f9. CONSOLE subset only (no filesystem);
 *        file-handle/SFT functions (3Dh/3Eh/3Fh, find-first/next) are deferred
 *        to initech-509.3.
 * Ref:   docs/research/internals-int21h-ground-truth.md Sec 5 (flat 32-bit
 *        calling convention: AH-dispatch, EDX flat ptr, ECX count, EBX handle,
 *        EAX return, CF in saved EFLAGS), Sec 5.4 (the register frame + the
 *        carry-flag return mechanism), Sec 6 (the console-output first
 *        functions); spec/int21h_calling_convention.json (the LOCKED ABI + the
 *        per-function table); kernel/include/int21h_register.json (the controlled scope --
 *        NO unlisted functions; ADR-0003 DEC-04 / DEC-13); spec/dos_messages.json
 *        (the controlled diagnostic catalogue). CLAUDE.md, The constitution (cite source),
 *        The constitution (oracle is truth), The constitution (artifact = C), The constitution (fail loud +
 *        controlled scope), The constitution (specs-as-data), The constitution (deterministic),
 *        The constitution (ASCII).
 *
 * ARTIFACT code: freestanding (-ffreestanding -nostdlib), <stdint.h> only. The
 * SAME translation unit (int21.c) ALSO compiles HOSTED for the factory dispatch
 * oracle (os/initechdos/test_int21.c, reuses seed/test_assert.h). So the CON output
 * and the terminate action are routed through a SINK abstraction (a function
 * pointer the host test overrides) -- never a direct console/serial call from
 * the dispatch logic. The kernel binds the real sink (console + serial) once at
 * boot via int21_set_sink().
 */
#ifndef INITECH_INT21_H
#define INITECH_INT21_H

#include <stdint.h>
#include "idt.h"      /* int_frame_t -- the trap stub builds the SAME layout */
/* Resident startup bindings for the documented OEM INT21 functions. */
void int21_set_console_page(void (*service)(int_frame_t *));
void int21_set_restart(void (*service)(void));
#include "devices.h"  /* device_header_t / devices_io_t -- the AH=3Dh OPEN-by-name
                       * character-device chain (beads initech-509.7 / 6zd9). Pure
                       * type/decl header (stdint/stddef only, freestanding-clean),
                       * so pulling it into int21.h adds no dependency weight. */

/* DOS error codes used by this subset (DOS 3.3 INT 21h error returns). */
#define INT21_ERR_INVALID_FUNCTION  0x0001u  /* unlisted/not-yet-impl AH      */
#define INT21_ERR_FILE_NOT_FOUND    0x0002u  /* OPEN: no such file            */
#define INT21_ERR_PATH_NOT_FOUND    0x0003u  /* OPEN: subdir/path (deferred)  */
#define INT21_ERR_TOO_MANY_OPEN     0x0004u  /* no free SFT/JFT slot / buffer busy */
#define INT21_ERR_ACCESS_DENIED     0x0005u  /* write to AUX/PRN/file (no backing yet) */
#define INT21_ERR_INVALID_HANDLE    0x0006u  /* out-of-range / closed handle  */
#define INT21_ERR_INSUFFICIENT_MEM  0x0008u  /* EXEC: no memory / load active (nested) */
#define INT21_ERR_INVALID_MEMORY    0x0009u  /* bad user buffer ptr: NULL / 32-bit wrap (ADR-0003 DEC-14) */
#define INT21_ERR_BAD_FORMAT        0x000Bu  /* EXEC: bad/oversized program image */
#define INT21_ERR_CURRENT_DIR       0x0010u  /* RMDIR: target is the current dir (DOS "attempt to remove current directory") */
#define INT21_ERR_NOT_SAME_DEVICE   0x0011u  /* RENAME: cross-directory pair (old_dir != new_dir); cross-dir MOVE deferred (beads initech-ycb3) */
#define INT21_ERR_NO_MORE_FILES     0x0012u  /* FINDFIRST/NEXT: no (more) match */
#define INT21_ERR_FILE_EXISTS       0x0050u  /* CREATNEW (5Bh): target already exists (DOS ERROR_FILE_EXISTS) */
#define INT21_ERR_FAIL_I24          0x0053u  /* AH=59h after an INT 24h Fail; the call itself returns 5 (kernel/tests/fixtures/critical33/probe.txt) */

/* Predefined device handles (no SFT yet -- the only handles this subset honors;
 * real JFT/SFT file handles arrive with beads initech-509.3). */
#define INT21_HANDLE_STDOUT  1u
#define INT21_HANDLE_STDERR  2u

/* ---- AH=44h AL=00h IOCTL Get-Device-Info: the device-information word (DX) ---
 * Ref: DOS 3.3 Programmer's Reference Manual, INT 21h Function 44h Subfunction
 * 00h (Get Device Information). DX is a bit-field whose meaning forks on bit 15
 * (ISDEV): a CHARACTER device (bit15=1) reports the device-class bits below; a
 * disk FILE (bit15=0) reports its drive number in bits 0-5 and a "not written"
 * flag in bit 6. spec/int21h_calling_convention.json AH=44h locks the two words
 * this milestone emits. (CLAUDE.md, The constitution: every value cited; The constitution: locked data.)
 *
 * The CHARACTER-device bit names. Ref: DOS 3.3 Programmer's Reference Manual,
 * INT 21h Fn 44h/00h, Device Information word (also RBIL INT 21/AX=4400h). The
 * canonical MS-DOS char-device layout is:
 *   bit15 ISDEV         1 = handle is a device (vs a disk file)
 *   bit14 ISCTL         device handles IOCTL control strings (AL=02/03)
 *   bit7  reserved      set on the standard devices
 *   bit6  NOTEOF        input: 1 = NOT at end-of-file (the live device)
 *   bit5  RAW           1 = raw (binary) mode; 0 = cooked (ASCII) mode
 *   bit4  SPECIAL       device uses INT 29h fast console output (special)
 *   bit3  CLOCK         1 = this is the CLOCK$ device
 *   bit2  NUL           1 = this is the NUL device
 *   bit1  STDOUT        1 = this is the standard-output (console) device
 *   bit0  STDIN         1 = this is the standard-input  (console) device
 * Genuine DOS 3.30 sets bit15 on every character device handle and clears it
 * on files; the high byte is the device header's attribute high byte (PRN
 * A0C0h). Source: tests/fixtures/ioctl33.
 * NOTE (beads initech-4nbn): the prior labels for bits 1-4 were shifted one
 * position (ISCIN=1/ISCOT=2/ISNUL=3/ISCLK=4); corrected here to the PRM/RBIL
 * layout. The macro VALUES are unchanged, so this relabel has NO behavioral
 * effect -- only STDIN(bit0), ISDEV(bit15) and the composite CON/FILE words
 * were ever referenced (verified: grep INT21_DEVINFO_* across os/ + spec/). */
#define INT21_DEVINFO_ISDEV    0x8000u  /* bit15: 1 = handle is a device         */
#define INT21_DEVINFO_ISCTL    0x4000u  /* bit14: device handles control strings */
#define INT21_DEVINFO_NOTEOF   0x0040u  /* bit6 : input 1 = NOT at end-of-file    */
#define INT21_DEVINFO_RAW      0x0020u  /* bit5 : 1 = raw (binary) mode           */
#define INT21_DEVINFO_SPECIAL  0x0010u  /* bit4 : special device (INT 29h output) */
#define INT21_DEVINFO_CLOCK    0x0008u  /* bit3 : the CLOCK$ device               */
#define INT21_DEVINFO_NUL      0x0004u  /* bit2 : the NUL device                  */
#define INT21_DEVINFO_STDOUT   0x0002u  /* bit1 : the standard-output device      */
#define INT21_DEVINFO_STDIN    0x0001u  /* bit0 : the standard-input  device      */

/* LOCKED words (spec/int21h_calling_convention.json AH=44h):
 *
 * CON, the console character device. The canonical real-DOS CON device-info word
 * is 0x80D3 = bits {15,7,6,4,1,0}: ISDEV(15) + reserved(7, set on the standard
 * devices) + NOTEOF(6, 1 == NOT at EOF, the live keyboard) + SPECIAL(4, INT 29h
 * fast console output) + STDOUT(1) + STDIN(0). Both STDIN(0) and STDOUT(1) are
 * set because our CON SFT models the single BIDIRECTIONAL console (keyboard in /
 * screen out) the way real DOS reports the CON handle, so the faithful value is
 * the PRM CON word verbatim. */
#define INT21_DEVINFO_CON       0x80D3u

/* Disk FILE handle (bit15 clear). Bits 0-5 = drive number (0 == A:, our single
 * mounted volume); bit6 = 1 ("file has NOT been written to", the PRM default);
 * bit7 = 0. Our sft_entry_t carries no per-handle dirty bit, so bit6 is FIXED to
 * the PRM not-written default (1); per-handle written-state tracking is deferred
 * with the AL=01 set-info minor (beads initech-4nbn). Drive 0 -> 0x0000 low bits,
 * | bit6 -> 0x0040. */
#define INT21_DEVINFO_FILE_BIT_NOTWRITTEN  0x0040u  /* bit6: 1 = not written (PRM default) */
#define INT21_DEVINFO_FILE_DRIVE_A         0x0000u  /* drive 0 (A:) in bits 0-5 */
#define INT21_DEVINFO_FILE       (INT21_DEVINFO_FILE_DRIVE_A | INT21_DEVINFO_FILE_BIT_NOTWRITTEN)

/* InitechDOS version (3.30; ADR-0003 DEC-12 / spec/dos_banner.txt). GETVER
 * returns AL=major, AH=minor. 3.30 -> minor 30 = 0x1E. */
#define INT21_VER_MAJOR  3u
#define INT21_VER_MINOR  30u   /* 0x1E */

/* The CON SINK: every byte the dispatcher would "display" goes here. The kernel
 * binds a sink that fans out to the LFB console + COM1 serial; the host oracle
 * binds a sink that captures into a buffer. NULL (the default) discards bytes
 * (so the dispatch logic never faults if the sink is unbound). */
typedef void (*int21_sink_fn)(char c);

/* The TERMINATE hook: AH=4Ch / AH=00h call this with the return code. The kernel
 * binds a hook that emits the exit line then cli;hlt (terminate == stop, no
 * process model yet); the host oracle binds a hook that records the code +
 * returns (so the test can observe it without halting). NULL -> the dispatcher
 * still emits the diagnostic but simply returns (host-safe default). */
typedef void (*int21_exit_fn)(uint8_t code);

/* Bind the CON sink (NULL clears it). Called once by the kernel at boot. */
void int21_set_sink(int21_sink_fn sink);

/* Bind the CON bell (NULL clears it). BEL (07h) written to CON sounds the
 * speaker instead of drawing a glyph, as the BIOS teletype does under DOS
 * 3.30 (INT 10h AH=0Eh). The kernel binds the PC speaker. */
typedef void (*int21_bell_fn)(void);
void int21_set_bell(int21_bell_fn bell);

/* Serial-only INT23 and console-control debug markers; never CON output.
 * MS-DOS 3.3 pp.158-159; Ctrl-C displays ^C, pause/printer state stays on this
 * debug seam. PRN's serial backend is not a physical printer driver. */
void int21_set_break_trace(int21_sink_fn sink);

/* Bind the terminate hook (NULL clears it). Called once by the kernel at boot. */
void int21_set_exit(int21_exit_fn fn);
int21_exit_fn int21_get_exit(void);
/* EXEC preserves the caller's DTA, child default = its own PSP:80h.
 * Ref: IBM DOS 3.30 TR pp. 6-82/103, 11-4; spec/dos_structs.h. */
uint32_t int21_swap_dta(uint32_t dta);
/* Allocate a nested native .COM's PSP/image/stack in the existing chain.
 * The block's owner is its new PSP paragraph (DOS 3.30 TR pp. 11-4/5). */
/* DEC-03a.4/.5, initech-jarzu: full-width native process sidecar. Low PSP
 * and the conventional MCB chain remain independent and representable. */
typedef struct int21_high_context {
    uint32_t psp,image_base,reserve_end;
    uint32_t model,image_end,guard_base,guard_ceil,stack_base,stack_ceil;
    void *heap_mem;
    uint32_t heap_base,heap_bytes,heap_owner;
} int21_high_context_t;
int21_high_context_t *int21_high_swap(int21_high_context_t *context);
void int21_high_init(int21_high_context_t *context,uint32_t base,uint32_t ceil);

uint16_t int21_mcb_exec_alloc(uint32_t image_len, uint32_t *psp, uint32_t *end);
/* Shrink an EXEC-owned image/BSS block, leaving its tail FREE for AH=48h.
 * Does not rebind or erase the chain (ADR-0009 DEC-04; initech-h4bk). */
uint16_t int21_mcb_exec_trim(uint32_t psp, uint32_t end);
void int21_mcb_exec_free(uint32_t psp);

/* Resident COMMAND.COM can recover a built-in without terminating its PSP.
 * The scope is owned by one PSP; an EXEC child still takes the default abort.
 * Ref: 80X0945_DOS_3.30_Technical_Reference_Apr87.pdf pp. 6-14/15 (INT 23h);
 * MS-DOS_3.3_Users_Guide_198707.pdf p. 159 (abort current command). */
typedef struct {
    struct psp *owner;
    uint8_t interrupted;
} int21_break_recovery_t;
/* interrupted is 1 after ^C and INT21_BREAK_ABORT after Abort on INT 24h.
 * DOS 3.30 ends the command after an Abort but asks no Terminate batch job
 * question and goes on with the next batch line
 * (tests/fixtures/critical33/batch-abort.txt). */
#define INT21_BREAK_ABORT 2u
int21_break_recovery_t *int21_set_break_recovery(int21_break_recovery_t *scope);
/* Resident batch boundary: detect Ctrl-C without consuming ordinary typeahead.
 * MS-DOS 3.3 Reference PAUSE p.149; uses the existing INT23 recovery scope. */
void int21_batch_checkpoint(void);

/* Bind the CURRENT process's PSP (beads initech-509.3). The handle-based
 * functions (40h WRITE, 45h DUP, 46h DUP2, and the file functions to come)
 * resolve a handle through this PSP's Job File Table into the system SFT
 * (sft.h). The kernel binds a kernel PSP at SYSINIT (so kernel-context INT 21h
 * has valid standard handles); the loader rebinds to the loaded program's PSP
 * and the kernel restores its own on return. NULL clears it -> handle functions
 * then return invalid-handle. `struct psp` is forward-declared to keep int21.h
 * free of the spec header; int21.c includes sft.h (-> psp.h) for the full type. */
struct psp;
void int21_set_psp(struct psp *psp);

/* int21_get_psp -- the CURRENTLY-bound process PSP (beads initech-bsy.9). The
 * loader calls this at EXEC time, BEFORE int21_set_psp(child), to snapshot the
 * PARENT's Job File Table for inheritance: an AH=4Bh EXEC child gets a COPY of the
 * parent's handle table (MS-DOS 3.3 PRM), so a `>`-redirected stdout is carried
 * into the child. Returns NULL when no PSP is bound. */
struct psp *int21_get_psp(void);

/* ---- CWD seam (beads initech-mzxa; ti8 Layer 2, READ side) ----------------
 * The current working directory the file/find functions resolve a RELATIVE path
 * from (AH=47h GET CURRENT DIR reports it). It is a file-static in int21.c (NOT
 * a psp_t field -- psp_t is LOCKED spec with sizeof==256). Until the CHDIR writer
 * (AH=3Bh, beads initech-u6wa) lands the CWD never leaves the root, but the
 * read-side plumbing is established now:
 *   int21_cwd_reset   : set the CWD to the root. do_terminate calls it on
 *                       exit, so a child's CWD never leaks on terminate. A
 *                       freshly loaded program starts in the drive's CURRENT
 *                       directory (bead initech-3p1a: the loader no longer
 *                       resets it -- DOS 3.30 Tech Ref pp. 6-121/6-188/4-4).
 *   int21_cwd_save / int21_cwd_restore : snapshot + restore the CWD around a
 *                       kernel-context PSP rebind (kmain restores its own PSP
 *                       after a child run; the CWD is saved/restored in lockstep
 *                       so the child's directory never leaks into kernel INT 21h).
 * The snapshot is opaque (start cluster + the root-relative path text). */
#define INT21_CWD_MAX 64u
typedef struct int21_cwd_snapshot {
    uint16_t start_cluster;        /* 0 == the fixed root                       */
    char     path[INT21_CWD_MAX];  /* root-relative, no leading '\' / drive     */
    uint8_t current_drive, io_drive;
    uint16_t starts[4];
    char paths[4][INT21_CWD_MAX];
} int21_cwd_snapshot_t;
/* DEC-18: selector changes the backend I/O volume, never the default drive.
 * A NULL selector retains the A-only mock backend contract. */
void int21_set_drive_selector(int (*select)(unsigned));
void int21_set_lastdrive(unsigned count);
unsigned int21_current_drive(void);
unsigned int21_io_drive(void);
uint16_t int21_select_path(const char **path);
void                 int21_cwd_reset(void);
int21_cwd_snapshot_t int21_cwd_save(void);
void                 int21_cwd_restore(const int21_cwd_snapshot_t *s);

/* ---- MEMORY ARENA SEAM (beads initech-509.6; AH=48h/49h/4Ah) --------------
 * The DOS memory functions (48h ALLOC / 49h FREE / 4Ah SETBLOCK) operate on an
 * MCB chain (os/initechdos/mcb.c) laid over a real program-memory region. The arena
 * itself (the buffer + its base LINEAR address, needed to convert a data
 * paragraph index to a DOS segment) lives in the KERNEL's flat memory map
 * (spec/memory_map.h: PROGRAM_BASE..PROGRAM_ALLOC_END), so the kernel binds it
 * through THIS seam -- the SAME pattern as the sink/file/exec seams -- and the
 * host oracle binds an in-memory arena. int21.c owns only the AH=48/49/4A
 * dispatch + the data-paragraph<->DOS-segment conversion at the syscall edge.
 *
 * AUTHENTIC MODEL (The constitution; spec/memory_map.h; DOS 3.3 PRM AH=48h/49h/4Ah): a
 * freshly-loaded .COM owns ONE big block -- its PSP+image+stack window, from
 * PROGRAM_BASE up to the allocation ceiling PROGRAM_ALLOC_END (the PSP's
 * alloc_end_seg). The loader rebinds the arena to one terminal block of the
 * program's whole window, owned by the program's PSP, on each load
 * (int21_mcb_reset). To get a heap a program SHRINKS its own block (4Ah
 * SETBLOCK) to what it needs, then 48h ALLOC carves from the freed tail. This
 * needs NO locked-spec change: the region is exactly [PROGRAM_BASE,
 * PROGRAM_ALLOC_END), already in spec/memory_map.h.
 *
 *   base        : pointer to the arena buffer (paragraph-aligned)
 *   total_paras : number of 16-byte paragraphs the arena spans
 *   base_linear : the arena base as a flat LINEAR address; the DOS segment a
 *                 program sees is (base_linear >> 4) + data_para.
 *
 * A NULL/zero-total arena (the unbound default) makes 48h/49h/4Ah return CF=1,
 * AX=0008h (insufficient memory) -- never a fault (The constitution). */
void int21_set_mcb_arena(void *base, uint32_t total_paras, uint32_t base_linear);

/* The bound arena's total paragraphs and its largest FREE block (the MCB
 * chain walked live; About This Computer, bead initech-tdnl.47). Returns 0
 * with both 0 when no arena is bound or the chain is corrupt. */
int int21_mcb_usage(uint32_t *total,uint32_t *free,uint32_t *largest);
int int21_mcb_stats(uint32_t *total_paras, uint32_t *largest_free_paras);

/* Lay a single terminal FREE-or-owned block over the bound arena and (re)assign
 * its owner to the CURRENT PSP's DOS segment. The loader calls this on each
 * program load so every program starts owning its whole window (the authentic
 * single-big-block). With no arena bound this is a no-op. Returns 1 if an arena
 * was (re)initialized, 0 if none is bound. */
int int21_mcb_reset(void);

/* ---- PROGRAM-DISJOINT ARENA BIND (beads initech-1q4u; ADR-0009 DEC-04) -------
 * Bind the AH=48h/49h/4Ah heap arena to the half-open flat window
 * [arena_base_linear, arena_ceil_linear) as ONE terminal FREE block. This is the
 * DISJOINT free region ABOVE the loaded program image+BSS (DEC-04's "the arena's
 * FREE region"): unlike the program's own image block, the disjoint arena is NOT
 * owned by the program at load -- it is left FREE so the program's first AH=48h
 * carves its heap straight from it (the allocation is then stamped with the
 * program's PSP owner by mcb_alloc). The loader computes the window from the
 * LOADED image so the heap is PROVABLY DISJOINT from the program image+BSS (below
 * arena_base) and from the env + stack (at/above arena_ceil); see
 * spec/memory_map.h's ARENA DISJOINTNESS INVARIANT. Replaces the old whole-window
 * int21_mcb_reset() bind, which overlaid the running program (the latent
 * corruption ADR-0009 Sec 1 / DEC-04 fixes).
 *
 * FREE not OWNED (bead initech-hdlb, S8.2): an earlier revision handed the whole
 * disjoint window to the current PSP via int21_mcb_reset (the OLD overlay model's
 * "single big block" the program had to AH=4Ah SETBLOCK-shrink before 48h). That
 * left ZERO free space, so a heap-using program (INITECHBASE) whose contract is "AH=48h
 * draws straight from the disjoint arena, no SETBLOCK first" (pal_initechdos.c) got
 * 48h insufficient-memory and panicked. The disjoint arena is NOT the program's
 * image block; there is nothing to shrink, so it MUST be left FREE -- matching the
 * SYSINIT kernel-context bind (sysinit.c), which already lays a FREE block for the
 * identical reason. The S8.2 in-emulator gate (bead hdlb) forces this real 48h.
 *
 * Both arguments are flat LINEAR addresses; the DOS segment a 48h block reports
 * is (arena_base_linear >> 4) + data_para. arena_base_linear MUST be paragraph-
 * aligned (the loader rounds it up). If arena_ceil_linear <= arena_base_linear
 * (or the window is < 2 paragraphs -- no room for a header + one data paragraph)
 * the arena is left UNBOUND (fail loud, The constitution): a 48h ALLOC then returns
 * insufficient memory rather than a corrupting overlap. Returns 1 if the arena
 * was bound as a FREE block, 0 if it was left unbound. */
int int21_mcb_bind_program(uint32_t arena_base_linear, uint32_t arena_ceil_linear);

/* ---- File backend (beads initech-0qh; epic initech-6qy) --------------------
 * The file-handle functions (3Dh OPEN, 3Fh READ/40h WRITE on a FILE, 4Eh/4Fh
 * FINDFIRST/FINDNEXT) need the mounted FAT12 volume -- which lives in the
 * kernel (ata.c + fat12.c), is NOT host-testable, and must NOT be linked into
 * the int21 unit oracle. So the FAT-specific work is reached through a backend
 * vtable the kernel binds (a FAT12-backed impl in os/initechdos/fileio_fat.c) and
 * the host oracle binds to an in-memory mock. int21.c owns the SFT/JFT slot
 * management, the per-handle file offset, and the DTA/find-data write; the
 * backend owns the volume, the POSITIONED cluster-chain read/write, and dir
 * enumeration. This mirrors the sink/exit-hook seam that keeps int21.c
 * host-testable.
 *
 * POSITIONED + STATELESS (the multi-tenant redesign, beads initech-0qh):
 * the backend no longer owns a single whole-file buffer. Each SFT slot carries
 * its OWN position (sft_entry.file_offset) and dir_entry copy (start_cluster +
 * size) + the dir-entry slot AND its containing directory's start cluster for
 * write-back (sft_entry.root_slot + sft_entry.dir_start; the latter is 0 for a
 * root file and the subdir's first cluster for a subdir file -- beads
 * initech-zs24). open() merely LOCATES the file (no whole-file read);
 * read_at()/write_at() are positioned over the cluster chain via
 * fat12_read_partial / fat12_write_partial. So N
 * files open at once -- each its own SFT slot -- works for free; a >64 KiB file
 * is served slice-by-slice with no whole-file buffer. The dispatch is
 * cooperative + single-threaded (sequential INT 21h calls), so ONE shared
 * cluster scratch in the backend is safe between calls; per-call reentrancy
 * hardening is beads initech-xk2 (out of scope here).
 *
 * `struct dir_entry` is forward-declared (the full type is spec/dos_structs.h,
 * which int21.c pulls in via sft.h -> psp.h).
 *
 * SUBDIRECTORY RESOLUTION (beads initech-mzxa; ti8 Layer 2). open()/create()/
 * dir_entry()/unlink() take a `dir_start_cluster` -- the start cluster of the
 * directory the bare 8.3 `name83` (or the enumeration `index`) lives in, with
 * 0 == the fixed root directory. The dispatcher resolves a '\SUB\FILE'-style
 * path through the resolve() seam BELOW to that containing-directory cluster
 * BEFORE calling these, and passes the bare leaf name. dir_start_cluster==0
 * (the only value the root-only milestone ever produced) reproduces the prior
 * root-relative behavior BYTE-IDENTICALLY, so every existing caller/oracle stays
 * green. Ref: os/initechdos/fat12.h (fat12_resolve_path / fat12_read_dir, Layer 1);
 * brief Sec 4.1/4.5; DOS 3.3 PRM AH=3Dh/3Ch/41h/4Eh. */
struct dir_entry;

typedef struct int21_file_backend {
    /* OPEN: LOCATE the 8.3 file `name83` in the directory whose first data
     * cluster is `dir_start_cluster` (0 == the fixed root; fat12_find_slot over
     * fat12_read_dir) -- NO whole-file read. Returns a copy of its 32-byte
     * directory entry (with start_cluster + size) in *out_entry and its 0-based
     * dir slot index in *out_slot (for a later write-back). Returns 0 on success
     * or a DOS error (0x0002 not found). out_entry/out_slot are written only on
     * success. The dispatcher stores these in the SFT slot; the position lives in
     * the slot, so any number of files may be open concurrently. */
    uint16_t (*open)(const char *name83, uint16_t dir_start_cluster,
                     struct dir_entry *out_entry, uint32_t *out_slot);

    /* READ_AT: POSITIONED read of up to `len` bytes starting at byte `offset`
     * within the file described by dir entry `e` (a per-handle copy), via
     * fat12_read_partial -- walking ONLY the clusters it needs (no whole-file
     * buffer). Sets *out_read to the bytes copied (0 at/after EOF is a clean
     * success, not an error). Returns 0 on success or a DOS error. */
    uint16_t (*read_at)(const struct dir_entry *e, uint32_t offset,
                        uint8_t *buf, uint32_t len, uint32_t *out_read);

    /* Directory enumeration for FINDFIRST/FINDNEXT: copy the directory entry at
     * 0-based `index` WITHIN the directory whose first data cluster is
     * `dir_start_cluster` (0 == the fixed root) into `*out_entry` and set
     * `*out_found` = 1; at/after the end of the directory set `*out_found` = 0.
     * Returns 0 on success, non-zero (a DOS error) on a backend read failure.
     * Deleted/LFN slots are skipped by the backend so consecutive indices map to
     * surviving 8.3 entries. */
    uint16_t (*dir_entry)(uint32_t index, uint16_t dir_start_cluster,
                          struct dir_entry *out_entry, int *out_found);

    /* ---- WRITE path (beads initech-0qh, positioned) ----------------------- *
     * CREATE (AH=3Ch): create or TRUNCATE the 8.3 file `name83` in the directory
     * whose first data cluster is `dir_start_cluster` (0 == the fixed root) and
     * return a copy of its (zeroed-size) dir entry in *out_entry and its dir
     * slot index in *out_slot (so write_at()/close() can patch size/start_cluster
     * in place). Returns 0 on success or a DOS error (0x0004 dir full, 0x0003
     * path, 0x0005 read-only/no volume). May be NULL on a read-only backend (the
     * host read oracle binds NULL -> CREAT returns access-denied). */
    uint16_t (*create)(const char *name83, uint16_t dir_start_cluster,
                        struct dir_entry *out_entry, uint32_t *out_slot);

    /* WRITE_AT (AH=40h to a FILE): POSITIONED write of `len` bytes of `data`
     * starting at byte `offset` within the file whose dir entry is at slot `slot`
     * of the directory whose first data cluster is `dir_start` (0 == the fixed
     * root; beads initech-zs24 -- `slot` is the root-dir-region index for the
     * root, the linear cluster-chain index for a subdir), via fat12_write_partial
     * -- overwrite-in-place / extend / zero-fill-hole, with both-FAT sync and
     * allocate-then-commit disk-full rollback. Returns the UPDATED dir entry (new
     * size / start_cluster) in *out_entry so the caller refreshes its SFT copy.
     * Sets *out_written (== len on success; 0 on a disk-full rollback). Returns 0
     * on success or a DOS error (0x0005 disk full / write error). The bytes are
     * committed to disk by THIS call (no deferred flush). May be NULL on a
     * read-only backend. dir_start==0 keeps the root write-back byte-identical. */
    uint16_t (*write_at)(uint16_t dir_start, uint32_t slot, uint32_t offset,
                         const uint8_t *data, uint32_t len,
                         uint32_t *out_written, struct dir_entry *out_entry);

    /* CLOSE: finalize a handle at root-dir slot `slot`. With per-call flushing
     * in write_at() this is a no-op; the hook is kept for symmetry (and a future
     * deferred-buffering write model). Called by 3Eh CLOSE when the last
     * reference to a FILE slot drops. May be NULL. */
    void (*close)(uint32_t slot);

    /* UNLINK (AH=41h DELETE): delete the 8.3 file `name83` in the directory whose
     * first data cluster is `dir_start_cluster` (0 == the fixed root; mark
     * deleted + free its chain). Returns 0 on success or 0x0002 (not found) /
     * 0x0005 (error). */
    uint16_t (*unlink)(const char *name83, uint16_t dir_start_cluster);

    /* FREESPACE (AH=36h GET DISK FREE SPACE): report the mounted volume's
     * geometry + free-cluster count. On success returns 0 and fills:
     *   *out_spc        = sectors per cluster
     *   *out_bps        = bytes per sector
     *   *out_total_clus = total data-area clusters
     *   *out_free_clus  = free clusters (counted from the cached FAT)
     * Returns non-zero (or is NULL) when no volume is mounted -> AH=36h reports
     * AX=0xFFFF (invalid drive). May be NULL on a backend with no volume. */
    uint16_t (*freespace)(uint16_t *out_spc, uint16_t *out_bps,
                          uint16_t *out_total_clus, uint16_t *out_free_clus);

    /* RESOLVE (beads initech-mzxa; ti8 Layer 2 -- the thin path->directory seam):
     * resolve the CONTAINING directory of the '\SUB\FILE'-style `path` to its
     * first data cluster (0 == the fixed root), and point `*out_leaf` at the bare
     * final 8.3 component WITHIN `path` (the name OPEN/CREAT/UNLINK locate, or the
     * search template FINDFIRST builds). `cwd_start` is the start cluster of the
     * current working directory (0 == root) a RELATIVE path (no leading '\', no
     * 'X:' prefix) is resolved from; an ABSOLUTE or drive-prefixed path resolves
     * from the root regardless. The backend owns ALL backslash/drive parsing (it
     * already has fat12_resolve_path's parser) so int21.c never includes fat12.h.
     *
     * Returns 0 on success with *out_dir_start + *out_leaf set, or
     * INT21_ERR_PATH_NOT_FOUND (0x0003) when a non-final component is missing or
     * is not a directory (the DOS path-not-found contract -- preserved at every
     * rejection site, and mapped by AH=59h GET EXTENDED ERROR). A NULL resolve
     * member means "root-only" (the dispatcher treats any subdir/drive path as
     * 0x0003 and a bare name as dir_start_cluster 0 -- the pre-mzxa behavior). */
    uint16_t (*resolve)(const char *path, uint16_t cwd_start,
                        const char **out_leaf, uint16_t *out_dir_start);

    /* RESOLVE_DIR (beads initech-u6wa; AH=3Bh CHDIR -- the path->DIRECTORY seam):
     * resolve a FULL `path` to a DIRECTORY (not a containing parent like resolve()
     * above, which splits off a file leaf). On success returns 0 with:
     *   *out_dir_start = the TARGET directory's own first data cluster (0 == the
     *                    fixed root, after the start_cluster==0 => root normalize);
     *   out_canon      = the canonical ROOT-RELATIVE path text of that directory
     *                    (uppercase 8.3 components, single '\' joins, NO leading
     *                    '\', NO drive, root == the empty string), NUL-terminated
     *                    and bounded by canon_max (the backend derives it from the
     *                    filesystem structure via a reverse '..' walk, so a
     *                    RELATIVE / '.' / '..' path canonicalizes identically to
     *                    the equivalent absolute one).
     * `cwd_start` seeds a RELATIVE path's descent (no leading '\', no 'X:'); an
     * ABSOLUTE or drive-prefixed path descends from the root regardless. Returns
     * INT21_ERR_PATH_NOT_FOUND (0x0003) when a component is missing OR the final
     * component is not a directory (CHDIR into a file -- the DOS path-not-found
     * contract). A NULL resolve_dir member means "root-only": the dispatcher
     * treats any non-empty/non-root path as 0x0003 (the pre-u6wa behavior). */
    uint16_t (*resolve_dir)(const char *path, uint16_t cwd_start,
                            uint16_t *out_dir_start, char *out_canon,
                            uint32_t canon_max);

    /* MKDIR (beads initech-u6wa; AH=39h CREATE DIRECTORY): create the new
     * subdirectory `name83` in the directory whose first data cluster is
     * `dir_start_cluster` (0 == the fixed root; a NON-ROOT value is OUT OF SCOPE
     * this landing -> 0x0003 PATH_NOT_FOUND, mirroring create()/unlink()). On
     * success returns 0; an existing name -> 0x0005 (DOS MKDIR-exists); no write
     * backend / dir full / full volume -> 0x0005. May be NULL on a read-only
     * backend (the host read oracle binds NULL -> MKDIR returns access-denied). */
    uint16_t (*mkdir)(const char *name83, uint16_t dir_start_cluster);

    /* RMDIR (beads initech-u6wa; AH=3Ah REMOVE DIRECTORY): remove the EMPTY
     * subdirectory `name83` from the directory whose first data cluster is
     * `dir_start_cluster` (0 == the fixed root; a NON-ROOT value is OUT OF SCOPE
     * -> 0x0003). On success returns 0; a missing dir / not-a-directory ->
     * 0x0003; a NON-EMPTY directory -> 0x0005 (DOS RMDIR-non-empty). The
     * current-directory and root-reject checks are the dispatcher's (it owns the
     * CWD state); this seam only resolves + removes. May be NULL on a read-only
     * backend. */
    uint16_t (*rmdir)(const char *name83, uint16_t dir_start_cluster);

    /* SET_TIME (beads initech-qekc; AH=57h AL=01h SET FILE DATE/TIME by handle):
     * patch the packed DOS modification time/date of the directory entry at slot
     * `slot` of the directory whose first data cluster is `dir_start` (0 == the
     * fixed root) to `mtime`/`mdate` and FLUSH IMMEDIATELY -- parity with the
     * per-call write-commit model (write_at commits each call; AH=57h SET commits
     * here, NOT deferred to CLOSE). `mtime`/`mdate` are the SAME packed words
     * dir_entry_t.mtime(0x16)/.mdate(0x18) store on disk, so the dispatcher copies
     * CX->mtime, DX->mdate VERBATIM (no encode/decode). On success returns 0; a
     * read/write error -> 0x0005 (access denied). A NULL set_time member means a
     * READ-ONLY backend: AH=57h SET then returns CF=1, AX=0x0005 (The constitution fail
     * loud -- never a silent no-op). GET (AL=00) needs NO seam (it reads the SFT's
     * in-memory dir_entry copy directly). Ref: DOS 3.3 PRM AH=57h; spec/
     * dos_structs.h dir_entry_t (mtime 0x16 / mdate 0x18). */
    uint16_t (*set_time)(uint16_t dir_start, uint32_t slot,
                         uint16_t mtime, uint16_t mdate);

    /* CHMOD (beads initech-b53d; AH=43h GET/SET FILE ATTRIBUTES, path-based):
     * GET (set==0) reads the attribute byte of the 8.3 file `name83` in the
     * directory whose first data cluster is `dir_start_cluster` (0 == the fixed
     * root) into *io_attr; SET (set==1) writes *io_attr as the new attribute
     * byte and FLUSHES (immediate commit -- the per-call write model). On disk
     * the SET patches ONLY the attribute byte (0x0B); mtime(0x16)/mdate(0x18)/
     * name/cluster/size are preserved VERBATIM (The constitution: a CHMOD never disturbs
     * the timestamp bytes). Returns 0 on success, 0x0002 (not found), or 0x0005
     * (access denied: a directory/volume-label TARGET, a SET attr that itself
     * sets the Directory(0x10)/VolLabel(0x08) bit, or a SET with no write
     * backend). The dispatcher rejects an out-of-set AL and a directory/vol-label
     * CX BEFORE this seam; the backend ALSO rejects them (defense in depth -- the
     * fat12 primitive is the canonical guard). A NULL chmod member means a
     * READ-ONLY backend with NO attribute store: the dispatcher then returns
     * 0x0005 for a SET and 0x0005 for a GET (The constitution fail loud -- never a silent
     * no-op). Ref: DOS 3.3 PRM AH=43h; spec/dos_structs.h (attribute 0x0B). */
    uint16_t (*chmod)(const char *name83, uint16_t dir_start_cluster,
                      int set, uint8_t *io_attr);

    /* RENAME (beads initech-gnrc; AH=56h RENAME, SAME-directory dir-entry rename):
     * rename the 8.3 file `old83` in the directory whose first data cluster is
     * `old_dir` (0 == the fixed root) to `new83` in the directory `new_dir`. The
     * dispatcher resolves BOTH paths (EDX old, EDI new) to their containing
     * directories + bare leaves through the resolve seam and forwards the pair;
     * the cross-directory case (old_dir != new_dir) is rejected by the DISPATCHER
     * (0x0011 NOT_SAME_DEVICE) BEFORE this seam is consulted, so a backend MAY
     * assume old_dir == new_dir, but it is passed both for symmetry + a future
     * cross-dir MOVE (beads initech-ycb3). The backend scans the source in
     * `old_dir`; rejects a missing source (0x0002), a directory/volume-label
     * source (0x0005 -- our backend has no '..' fixup path yet), or a dest name
     * already present in `new_dir` (0x0005, the load-bearing reject); then
     * rewrites ONLY the matched entry's 11-byte name field (filename[0..7] +
     * extension[0..2]) in place -- start_cluster/file_size/attribute/mtime/mdate
     * and the FAT are left UNTOUCHED (rename allocates/frees nothing; The constitution).
     * Returns 0 on success or a DOS error (0x0002 not found / 0x0005 dest-exists,
     * dir/vol-label source, or write error). May be NULL on a read-only backend
     * (the host read oracle binds NULL -> RENAME returns access-denied). Ref: DOS
     * 3.3 PRM AH=56h; spec/dos_structs.h (filename 0x00 / extension 0x08). */
    uint16_t (*rename)(const char *old83, uint16_t old_dir,
                       const char *new83, uint16_t new_dir);

    /* CREATE WITH ATTRIBUTES (initech-eico5): as create, but the new or
     * truncated entry receives `attr` (read-only, hidden, system and archive
     * bits only; the dispatcher refuses the rest), and an existing hidden or
     * system entry is refused 0x0005 unless `attr` carries the same bits.
     * Ref: tests/fixtures/create-attrs33 (genuine MS-DOS 3.30). NULL keeps
     * `create`, which can store only the archive attribute. */
    uint16_t (*create_attr)(const char *name83, uint16_t dir_start_cluster,
                            uint8_t attr, struct dir_entry *out_entry,
                            uint32_t *out_slot);

    /* WRITE THROUGH THE CREATING HANDLE (initech-eico5): as write_at, but a
     * read-only attribute set by that handle's CREATE does not refuse it, as
     * in genuine MS-DOS 3.30 (tests/fixtures/create-attrs33). Other handles
     * still observe the attribute. NULL falls back to write_at. */
    uint16_t (*write_created)(uint16_t dir_start, uint32_t slot, uint32_t offset,
                              const uint8_t *data, uint32_t len,
                              uint32_t *out_written, struct dir_entry *out_entry);
} int21_file_backend_t;

/* Staged replacement for the existing resident file binding. Both files must
 * be closed, on the same mounted drive and in the same directory. Returns a
 * DOS error only BEFORE commit (old named bytes preserved on recoverable I/O
 * error). Zero means committed: dest owns the staged bytes. Optional
 * cleanup_error reports commit-acknowledgment or postcommit maintenance trouble; it MUST NOT be
 * presented as a failed save or followed by unlink(staged). CHKDSK can repair
 * residual staging aliases/orphan allocation. No new INT21 function is added. */
void int21_set_file_replace_backend(uint16_t (*replace)(const char *, const char *,
                                    uint16_t, uint16_t *));
uint16_t int21_file_replace(const char *staged, const char *dest,
                            uint16_t *cleanup_error);

/* Bind the file backend (NULL clears it -> the file functions return
 * file-not-found / no-more-files as if the volume were empty). The kernel binds
 * the FAT12 backend after a successful mount; the host oracle binds a mock. */
void int21_set_file_backend(const int21_file_backend_t *backend);
/* AH=2Eh hands the VERIFY flag (0 or 1) to this sink, and binding passes the
 * current flag at once. fileio_fat binds fat12_set_verify. */
void int21_set_verify_sink(void (*sink)(int on));

/* AH=1Bh/1Ch ALLOCATION TABLE INFORMATION (beads initech-509.9): the mounted
 * volume's BPB media descriptor byte (F0h = 1.44 MB diskette, F8h = fixed
 * disk), which 1Bh/1Ch return a pointer to (IBM DOS 3.30 Technical Reference
 * pp. 6-83/6-84). The FAT binder sets it at mount; 0 (unset) -> AL=FFh. */
void int21_set_media(uint8_t media);

/* AH=1Fh / AH=32h GET DRIVE PARAMETER BLOCK (WL-0167, bead initech-dpb1): the
 * mounted geometry of the CURRENTLY SELECTED volume (the same selection
 * freespace() reads), which int21.c publishes as the 32-byte DOS 3.x DPB of
 * ADR-0003 Appendix B.4 (spec/dos_structs.h dpb_t). Sector numbers are
 * volume-relative. The source returns 0 on success, non-zero when the
 * selected drive has no mounted volume. NULL (unbound) -> AL=FFh. int21.c
 * never includes fat12.h; the FAT binder supplies this. Ref:
 * docs/research/dpb-ground-truth.md Sec 3/4 ($SETDPB arithmetic). */
typedef struct int21_dpb_geometry {
    uint16_t bytes_per_sector;
    uint8_t  sectors_per_cluster;
    uint16_t reserved_sectors;    /* = first FAT sector */
    uint8_t  fat_count;
    uint16_t root_entries;
    uint16_t sectors_per_fat;
    uint32_t root_dir_sector;
    uint32_t first_data_sector;
    uint32_t total_clusters;      /* data clusters; DPB 0Dh = this + 1 */
    uint8_t  media;
} int21_dpb_geometry_t;
void int21_set_dpb_source(int (*geometry)(int21_dpb_geometry_t *out));

/* Kernel adapters that expose DATA files must reserve the same device names
 * OPEN resolves first (including drive/path/extension normalization).
 * Ref: int21.c dev_open_lookup; MS-DOS 3.3 Technical Reference Ch. 4.
 * Caller must supply a validated, bounded ASCIZ path. initech-tdnl.91. */
int int21_path_is_device(const char *path);

/* Kernel-resident COMMAND.COM COPY guard: compare two OPEN handles' resolved
 * identities on the mounted volume (parent directory + physical entry slot).
 * No path-text heuristics; invalid handles and distinct devices are different.
 * Ref: MS-DOS 3.3 User's Reference p. 50; audit K01 / initech-vj28. */
int int21_same_file(uint16_t first, uint16_t second);
/* Kernel-resident COMMAND.COM redirect guard: 1 iff a FILE write through
 * `handle`'s SFT slot came up short or failed (a full disk; IBM DOS 3.30 TR
 * pp.6-139/6-140). Lets the shell report a redirected write it could not see
 * through AH=09h. Ref: initech-66oc; audit 2026-10-23-dos L002/L003. */
int int21_write_fault(uint16_t handle);
/* Read-only full-directory resolution for COPY destination operands, including
 * root, CWD, dot/parent and trailing separator spellings. Never changes CWD.
 * Ref: MS-DOS 3.3 User's Reference p. 51; audit K02 / initech-wdzq. */
int int21_directory_exists(const char *path);

/* ---- EXEC backend (beads initech-saw + initech-509.5 AH=4Bh) --------------
 * AH=4Bh EXEC (load-and-execute a child program by name) needs the FAT-sourced
 * loader (os/initechdos/loader.c load_program_from_fat), which lives in the kernel
 * (it pulls fat12.c + the volume + the asm control transfer) and is NOT
 * host-testable. So the dispatcher reaches the actual load+run through THIS seam
 * -- a function pointer the kernel binds to the saw path and the host oracle
 * binds to a mock -- exactly mirroring the file-backend / sink / conin seams so
 * int21.c stays free of loader.c and compiles HOSTED.
 *
 * The callback loads the flat .COM `name83` (the BARE 8.3 leaf) from the
 * directory whose first data cluster is `dir_start` (0 == the fixed root) and
 * RUNS it to completion (the child terminates via 4Ch / INT 20h and the loader
 * regains control). On a clean run it returns 0 and writes the child's exit code
 * to *out_rc; on a failure it returns a DOS error code (0x0002 file not found,
 * 0x0008 insufficient memory / load already active -- nested EXEC, 0x000B bad
 * format / too large) and leaves *out_rc unchanged.
 *
 * SUBDIR EXEC (beads initech-zs24, Landing 2): do_exec resolves the EDX path to
 * a (containing-directory `dir_start`, bare leaf `name83`) pair through the SAME
 * resolve seam OPEN/CREAT/UNLINK use (resolve_dir_path -> the file backend's
 * resolve()), so EXEC honors absolute, CWD-relative, and '\SUB\FILE' paths
 * identically to OPEN -- no second path grammar. The backend then locates the
 * leaf in `dir_start` (the loader's fat12_find_slot_in; dir_start==0 keeps the
 * historical root find byte-identical) and feeds the located entry's own cluster
 * chain to load_program. `name83` is already the validated bare leaf (no '\'/':').
 *
 * `cmd_tail`/`cmd_tail_len` carry the command-tail TEXT (no count byte, no CR)
 * the loader writes to the child PSP:80h (beads initech-456); cmd_tail may be
 * NULL with cmd_tail_len 0 for a no-argument launch. `env_block` (beads
 * initech-1i0x Tranche E inc 3 -- EXEC env inheritance) is the FLAT linear address
 * of the env block the child inherits (the exec_param_block_t.env_block contract:
 * a flat ptr; 0 = inherit-empty). do_exec extracts it from the EBX param block and
 * threads it here; the backend hands it to load_program_from_fat unchanged. The
 * signature matches loader.c load_program_from_fat so the kernel can bind it
 * through one adapter. */
typedef uint16_t (*int21_exec_fn)(const char *name83, uint16_t dir_start,
                                  const char *cmd_tail, uint32_t cmd_tail_len,
                                  uint32_t env_block, uint8_t *out_rc);

/* Bind the EXEC backend (NULL clears it -> AH=4Bh returns file-not-found, as if
 * no program could be loaded). The kernel binds the saw-path loader; the host
 * oracle binds a mock. */
void int21_set_exec_backend(int21_exec_fn fn);

/* ---- AH=4Bh AL=03h LOAD OVERLAY (ADR-0003 Amendment DEC-19) ---------------
 * IBM DOS 3.30 TR p. 6-196: "Load, do not create the program segment prefix,
 * and do not begin execution"; p. 11-5: no PSP, no memory allocation. do_exec
 * resolves the EDX path exactly as AL=00h does, reads the EBX block
 * (exec_overlay_block_t, spec/dos_structs.h) and hands the bare leaf, its
 * containing-directory cluster, the load address and the relocation factor to
 * this backend. The backend returns 0 or a DOS error code (0002h absent,
 * 0009h destination not caller-owned, 000Bh malformed InitechMZ); an untagged
 * 16-bit MZ panics inside the loader (DEC-08a.5), exactly as AL=00h. The
 * kernel binds the FAT-sourced loader (kmain.c loader_overlay_by_name); the
 * host oracle binds a mock. NULL -> AL=03h returns 0002h, never a silent
 * success. */
typedef uint16_t (*int21_overlay_fn)(const char *name83, uint16_t dir_start,
                                     uint32_t load_addr, uint32_t reloc_factor);
void int21_set_overlay_backend(int21_overlay_fn fn);

/* DEC-19.4 destination ownership: 1 iff [linear, linear+len) lies wholly in
 * memory the CURRENT process owns -- its own image/BSS window [PSP+100h,
 * first arena header) when that window sits below the bound arena, or the data
 * area of ONE arena block whose MCB owner is the current PSP (an AH=48h block,
 * the DOS way, TR p. 11-5). NULL / 32-bit wrap fail first (DEC-14). Never the
 * PSP itself, an MCB header, another owner's block, the kernel, or anything
 * outside the caller. 0 -> AL=03h refuses with 0009h before any destination
 * byte is written (the loader first reads the header into kernel scratch).
 * The loader calls it through loader_overlay_core's `owns` callback. */
int int21_overlay_dest_ok(uint32_t linear, uint32_t len);

/* ---- CON INPUT SOURCE (beads initech-n62) ---------------------------------
 * The CON-input functions (AH=01h/06h/07h/08h/0Ah/0Bh/0Ch) read keystrokes
 * through an INPUT SOURCE abstraction that mirrors the sink/exit/file-backend
 * seams: the kernel binds it to the live PS/2 keyboard (kbd.c), and the host
 * oracle binds it to a queued mock string -- so int21.c stays free of any I/O,
 * hlt, or hardware dependency and compiles HOSTED in the unit oracle.
 *
 * Two callbacks (both report a char as 0..255):
 *   get  -- BLOCKING: return the next character; it MUST NOT return -1 (the
 *           kernel impl loops on `hlt` until a key arrives; the host mock
 *           dequeues from the test string and aborts the test on underflow so a
 *           test can never hang). Used by 01h/07h/08h and 0Ah's read loop.
 *   poll -- NON-blocking: return the next character (0..255) WITHOUT removing it
 *           from the producer's notion of "blocking" -- i.e. it consumes one
 *           char if present, else returns -1 (no char). Used by 06h (DL=FF),
 *           0Bh status, and 0Ch's flush drain.
 *
 * A NULL source (the unbound default) makes every input function return
 * gracefully: blocking get yields 0 (treated as no input / EOF, never a hang),
 * poll yields -1 (no char). Ref: DOS 3.3 Programmer's Reference Manual
 * AH=01h/06h/07h/08h/0Ah/0Bh/0Ch. */
typedef int (*int21_conin_fn)(void);      /* BLOCKING: next char 0..255         */
typedef int (*int21_coninpoll_fn)(void);  /* NON-blocking: char 0..255, or -1   */

/* Bind the CON input source (either may be NULL to clear). The kernel binds
 * keyboard-backed callbacks near the sti; the host oracle binds a queued mock. */
void int21_set_conin(int21_conin_fn get, int21_coninpoll_fn poll);

/* Task-context input handoff (DAS L002): forget the previous surface's
 * lookahead, including half-read CON extended keys. The keyboard producer
 * changes ownership and clears its ring separately. Does not change BREAK. */
void int21_conin_handoff(void);

/* Discard pending CON input up to AND including the first byte == c, keeping
 * what follows it. "Pending" spans the single-slot lookahead (filled by AH=0Bh
 * and by the ^C/^S/^P check every CON output byte makes) and the bound poll. */
void int21_conin_discard_through(int c);

/* ---- ANSI.SYS CONSOLE OPS (beads initech-p96i; consumes the x3mh FSM) ------
 * When CONFIG.SYS loaded DEVICE=ANSI.SYS (sysinit_ansi_enabled()), every CON
 * output byte is fed through the ANSI escape-sequence FSM (os/initechdos/ansi.c)
 * instead of going straight to the sink. The FSM emits abstract actions
 * (put-char, move-cursor, erase, set-attr); this seam is how int21.c applies
 * them to the LIVE console WITHOUT linking console.c (the SAME decoupling as the
 * sink/conin/clock seams -- int21.c stays HOSTED-clean and console.h-free).
 *
 * The kernel binds these to console.c functions over its live console (kmain.c);
 * the host oracle binds them to a mock grid. If NO ops are bound (the unbound
 * default), the ANSI path degrades to "emit the PUT_CHAR byte through the sink"
 * (so plain text still renders) and silently drops cursor/erase/attr actions --
 * never a fault (The constitution).
 *
 *   put_char     : draw `ch` at the cursor with the CURRENT attribute, then
 *                  advance (wrap + scroll) -- i.e. console_putc semantics. This
 *                  is the ONLY op that also mirrors to serial (the kernel's
 *                  put_char binding does console_putc + serial_putc), so plain
 *                  text stays byte-identical on BOTH the LFB and the COM1 tap.
 *   set_cursor   : absolute 0-based (row,col), clamped to the grid.
 *   cursor_rel   : signed (drow,dcol) relative move, clamped.
 *   erase_display: ESC[<n>J mode 0/1/2 (fills with the current paper).
 *   erase_line   : ESC[<n>K mode 0/1/2.
 *   set_attr     : set the current attribute from a CGA attribute byte.
 *   get_cursor   : read the live (row,col) -- used for ESC[s save + ESC[6n DSR.
 *
 * `ctx` is forwarded unchanged to every callback (the kernel passes its
 * console_t*; the host oracle passes its mock). A partly-NULL table is allowed:
 * a NULL individual callback makes that one action a no-op. */
typedef struct int21_ansi_console {
    void (*put_char)(void *ctx, uint8_t ch, uint8_t cga_attr);
    void (*set_cursor)(void *ctx, int row, int col);
    void (*cursor_rel)(void *ctx, int drow, int dcol);
    void (*erase_display)(void *ctx, int mode);
    void (*erase_line)(void *ctx, int mode);
    void (*set_wrap)(void *ctx, int on);   /* ESC[=7h/l; NULL = ignored */
    void (*set_attr)(void *ctx, uint8_t cga_attr);
    void (*get_cursor)(void *ctx, int *row, int *col);
    void  *ctx;
} int21_ansi_console_t;

/* Bind (a COPY of) the ANSI console-ops table (NULL clears it). Called once by
 * the kernel at boot AFTER the console is up; the host oracle binds a mock. */
void int21_set_ansi_console(const int21_ansi_console_t *ops);

/* The ANSI ENABLE gate (beads initech-p96i). con_putc feeds the FSM only when
 * this returns non-zero. The kernel binds it to sysinit_ansi_enabled() (set by
 * CONFIG.SYS DEVICE=ANSI.SYS); the host oracle binds a flag it can flip. int21.c
 * reaches the gate through this seam -- NOT a direct sysinit_ansi_enabled() call
 * -- so int21.c does NOT link sysinit.c and stays HOSTED-clean (The constitution). When
 * UNBOUND (the default), the gate reads as DISABLED (0): the CON output path is
 * byte-for-byte identical to before this bead (raw sink, no FSM). */
typedef int (*int21_ansi_gate_fn)(void);
void int21_set_ansi_gate(int21_ansi_gate_fn gate);

/* ---- CLOCK SOURCE (beads initech-yv9) -------------------------------------
 * GET/SET DATE+TIME (AH=2Ah/2Bh/2Ch/2Dh) read and write the wall clock through
 * a CLOCK seam -- the same pattern as the sink/conin/file seams -- so int21.c
 * never touches CMOS ports (0x70/0x71) directly and compiles HOSTED. The kernel
 * binds the live MC146818 RTC (os/initechdos/rtc.c rtc_now/rtc_set); the host oracle
 * binds a fixed mock. The seam exchanges a flat 7-field date/time so int21.c
 * does not need rtc.h's struct layout.
 *
 *   get : write the current y/mo/d/h/mi/s + dow (0=Sun) into the OUT params;
 *         return 1 on success, 0 if no clock is bound / read failed.
 *   set : set the clock from the IN params (full 4-digit year). `which` is a
 *         bitmask: bit0 = set date, bit1 = set time (so SET DATE does not clobber
 *         the time and vice versa). Return 1 on success, 0 on invalid/no clock.
 * A NULL clock (unbound default) makes AH=2Ah/2Ch return a fixed epoch sentinel
 * (1980-01-01 00:00:00, the DOS file-time epoch) and AH=2Bh/2Dh report failure. */
typedef int (*int21_clock_get_fn)(uint16_t *year, uint8_t *month, uint8_t *day,
                                  uint8_t *hour, uint8_t *minute, uint8_t *second,
                                  uint8_t *dow);
typedef int (*int21_clock_set_fn)(uint16_t year, uint8_t month, uint8_t day,
                                  uint8_t hour, uint8_t minute, uint8_t second,
                                  uint8_t which);
#define INT21_CLOCK_SET_DATE 0x01u
#define INT21_CLOCK_SET_TIME 0x02u

/* Bind the clock source (either may be NULL to clear). The kernel binds RTC-
 * backed callbacks at boot; the host oracle binds a fixed mock. */
void int21_set_clock(int21_clock_get_fn get, int21_clock_set_fn set);

/* Same clock, packed for FAT. IBM DOS 3.30 Tech Ref pp.5-12/13. Returns 0
 * without changing the outputs when no clock is bound or its read fails. */
int int21_file_stamp(uint16_t *mtime, uint16_t *mdate);

/* Canonical root-relative directory spelling without changing CWD.
 * DIR [drive:][pathname], MS-DOS 3.3 Reference p.57. */
int int21_directory_path(const char *path, char *canon, uint32_t capacity);

/* ---- INTERRUPT-VECTOR TABLE SEAM (beads initech-509.8) --------------------
 * AH=25h SETVECT / AH=35h GETVECT read and write the live interrupt vector for
 * a given vector number. On this 32-bit protected-flat kernel that means the
 * IDT gate offset (idt_set_gate / idt_get_gate, idt.c). int21.c reaches the IDT
 * through a seam -- the SAME pattern as the sink/conin/clock seams -- so it does
 * NOT link idt.c and stays HOSTED-clean (The constitution): the host oracle binds a mock
 * vector table; the kernel binds idt-backed callbacks at SYSINIT.
 *   set : install `handler` (a flat linear address) as the vector for `vec`,
 *         keeping the kernel code selector + 0x8F TRAP type (real DOS rewrites
 *         the whole IVT entry; here we rewrite the gate offset).
 *   get : return the current flat handler offset for `vec` (0 if none/unbound).
 * A NULL table (unbound default) makes SETVECT a graceful no-op and GETVECT
 * return 0 -- never a fault (The constitution). Ref: kernel/include/int21h_register.json (25h/35h
 * SETVECT/GETVECT, Core class); spec/int21h_calling_convention.json (flat ABI:
 * pointer args are flat 32-bit linear addresses). */
typedef void     (*int21_setvect_fn)(uint8_t vec, uint32_t handler);
typedef uint32_t (*int21_getvect_fn)(uint8_t vec);
void int21_set_vectortable(int21_setvect_fn set, int21_getvect_fn get);

/* ---- CHARACTER-DEVICE CHAIN SEAM (beads initech-6zd9; ADR-0003 DEC-09) -------
 * Wire the resident character-device chain (os/initechdos/devices.c, beads
 * initech-509.7) into the INT 21h OPEN-by-name path (AH=3Dh) and the device
 * READ/WRITE routing (AH=3Fh/40h). The seam follows the SAME bound-pointer
 * pattern as the sink/conin/clock seams so int21.c stays host-testable and the
 * kernel binds the real chain at SYSINIT.
 *
 *   chain : the head of the device chain (devices_head() after devices_init()).
 *           NULL leaves OPEN-by-name disabled -- an OPEN of a device NAME then
 *           falls through to the FAT file path (the pre-6zd9 behavior), and a
 *           device-bound SFT slot (which only an OPEN-by-name can create) never
 *           exists, so the READ/WRITE chain routing is inert. The predefined
 *           CON/AUX/PRN slots 0..3 keep their legacy do_write/do_read legs
 *           UNCHANGED regardless of this seam (the CON output path is preserved
 *           byte-for-byte).
 *   io    : the I/O callback bundle devices_request() drives (con_write ->
 *           console sink, con_read/peek -> the keyboard, prn_write/aux_* -> the
 *           port sinks, clk_read/write -> the RTC). COPIED so the caller need not
 *           keep it alive. A NULL `io` clears the bundle (every device callback
 *           then reads as "not present" -> the handler sets the device error
 *           bit, mapped to CF=1 -- never a fault, The constitution).
 *
 * Ref (The constitution): Ralf Brown's Interrupt List INT 21/AH=3Dh (DOS OPEN walks the
 * device chain by name BEFORE the directory); MS-DOS 3.3 Technical Reference
 * Ch. 4 (device names CON/NUL/PRN/AUX/CLOCK$); ADR-0003 DEC-09 (the device
 * chain); os/initechdos/devices.h (the chain API + the io bundle). */
void int21_set_devices(device_header_t *chain, const devices_io_t *io);

/* ---- DOS termination / control-break / critical-error handlers (DEC-10) ----
 * beads initech-509.8. The asm trap stubs (int22_entry / int23_entry /
 * int24_entry, isr.asm) call these with a pointer to the on-stack int_frame_t,
 * exactly like int21_dispatch / int20_dispatch.
 *
 *   int22_dispatch : INT 22h = the DOS program-TERMINATE return address (DOS
 *     PRM). In the single-level process model the default handler terminates the
 *     current program through the bound exit hook with code 0 (the SAME path as
 *     INT 20h / 4Ch AL=0). Normally non-returning.
 *   int23_dispatch : INT 23h = the control-BREAK handler. The DOS default action
 *     ABORTS the program, so this routes to the SAME terminate path as 22h (the
 *     break-abort). (No keyboard ^C wiring yet -- beads initech-4tw.)
 *   int24_dispatch : INT 24h = the CRITICAL-ERROR handler. Presents MSG-DOS-0001
 *     ("Abort, Retry, Fail?") to CON, reads ONE operator key, decides the action
 *     via crit_error_action (below), writes the action into AL, clears CF, and
 *     RETURNS to the failed caller (DOS contract -- 24h does NOT terminate).
 * Ref: docs/adr/ADR-0003 Sec 5.10 (DEC-10); App C (MSG-DOS-0001). */
void KERNEL_ASM_ABI int22_dispatch(int_frame_t *frame);
void KERNEL_ASM_ABI int23_dispatch(int_frame_t *frame);
void KERNEL_ASM_ABI int24_dispatch(int_frame_t *frame);

/* PURE, host-testable INT 24h Abort/Retry/Fail decision. Maps an operator key to
 * the DOS AL action code: 'R'->0 (Retry), 'A'->1 (Abort), 'F'->2 (Fail), case-
 * insensitive. Any other key -> -1 ("re-prompt": int24_dispatch loops, re-reads,
 * and re-presents MSG-DOS-0001 until a valid A/R/F key arrives). Ignore=3 is the
 * fourth DOS action and is DEFERRED (no Ignore prompt this milestone). No asm/IO
 * -- a SEAM the host oracle drives directly. Ref: DOS 3.3 PRM INT 24h (AL return
 * 0=Ignore/1=Retry/2=Abort historically varies by DOS revision; we use the
 * documented modern A/R/F mapping pinned here). */
int crit_error_action(int ch);

/* ---- CRITICAL-ERROR CHOKE POINT (beads initech-mvg) ------------------------
 * The single kernel entry the disk layer (ata.c's critical-error wrapper
 * blockdev, set up by crit_blockdev_init) calls on a HARD sector-I/O failure.
 * It RAISES INT 24h (presents MSG-DOS-0001, reads the operator A/R/F key via the
 * conin seam, maps it through crit_error_action) and returns the disk layer's
 * decision -- so a real floating-bus / BSY-or-DRQ timeout / status-error /
 * write-protect failure (ata.c), and any fat12.c read/write that originates from
 * one, actually presents the operator prompt and honors the answer:
 *   INT21_CRIT_RETRY : Retry -- the wrapper RE-ISSUES the failed sector op.
 *   INT21_CRIT_FAIL  : Fail  -- the wrapper propagates the error (CF=1) up the
 *                      INT 21h syscall (the prior, no-prompt behavior).
 *   (Abort is handled INSIDE this call: it routes through the REAL do_terminate
 *    path with the DOS "terminated by INT 24h" code 0x23, then returns
 *    INT21_CRIT_FAIL if the exit hook returns -- the host-oracle default.)
 * `op_is_write` (0 read / 1 write) tags the failing direction (DOS INT 24h AH
 * bit0); it does not change the A/R/F contract. Returns one of INT21_CRIT_*.
 * Ref: DOS 3.3 INT 24h (RBIL INT 24h); ADR-0003 DEC-10; spec/dos_messages.json
 * MSG-DOS-0001. */
#define INT21_CRIT_FAIL   0   /* propagate the error up the syscall (Fail)     */
#define INT21_CRIT_RETRY  1   /* re-issue the failed sector operation (Retry)  */
/* device_error is the original ATA_ERR_* (ata.h); NO_DRIVE on a read
 * prints MSG-DOS-0006 before A/R/F. Other failures keep their old handling. */
#define INT21_CRIT_IGNORE 2   /* report the read as done (Ignore)              */
/* ignore_allowed: a data-area read, where DOS 3.30 offers Ignore. */
int int21_run_critical_error(int op_is_write, int device_error, int ignore_allowed);
/* The FAT backend's writers stand between these two. An Abort answered in
 * between makes the write fail, asks nothing more, and ends the program at
 * the outermost release, after undo and shared-handle bookkeeping. */
void int21_abort_hold(void);
void int21_abort_release(void);
/* Nonzero while a drive is only put back, not opened for a file call. */
int int21_restoring_drive(void);
/* A graphical environment that owns the screen and keyboard binds this while
 * it runs (NULL unbinds). The prompt calls it with 1 before its message and
 * with 0 once the answer is read, before an Abort ends the program: lend the
 * keyboard to the console, then take it back and restore the screen. Genuine
 * DOS 3.30 writes the prompt over whatever the screen shows and reads the
 * answer from the keyboard (initech-ypgcj). */
void int21_set_critical_surface(void (*surface)(int prompting));
/* The drive (0 = A:) of the transfer that failed, or -1 to name the selected
 * I/O drive; the kernel binds the disk wrapper's (initech-ypgcj). */
void int21_set_critical_drive(int (*failing_drive)(void));

/* Record the most recent DOS error code so AH=59h GET EXTENDED ERROR can report
 * it (beads initech-yv9). The error-returning functions (OPEN/UNLINK/etc.) call
 * this with the DOS error they return; AH=59h derives the class/action/locus.
 * Exposed (non-static) only so the host oracle can seed/inspect it. */
void int21_note_error(uint16_t code);

/* ---- AH=33h GET/SET CTRL-BREAK state seam (beads initech-er3h; ADR-0003
 * Amendment DEC-16, OEA-ADR-0003-A4, RATIFIED 2026-06-15) -------------------
 * The system-wide BREAK flag governs how often DOS polls for Ctrl-Break (the
 * 4tw ^C check-point reads it; this bead provides the flag + the seam, NOT the
 * ^C detection). One source of truth (g_break_flag in int21.c), written by:
 *   - AH=33h AL=01h SET (the dispatcher; normalized g_break_flag = (DL != 0)),
 *   - CONFIG.SYS BREAK=ON|OFF at SYSINIT (sysinit_apply_config),
 *   - the BREAK ON|OFF shell built-in (command.c),
 * and read by AH=33h AL=00h GET. Boot default ON (DEC-16 Sec 3.3, per the DOS
 * 3.3 PRM; C-7 86Box-confirmation obligation). int21_set_break_flag NORMALIZES
 * its argument (any non-zero -> 1) so a GET always returns exactly 0 or 1.
 * Ref (The constitution): DEC-16 Sec 3.2 (register contract) + Sec 3.3 (state/default). */
void    int21_set_break_flag(uint8_t on);   /* SET (normalizes non-zero -> 1)  */
uint8_t int21_get_break_flag(void);         /* GET current flag (0 or 1)       */

/* The InDOS depth predicate (beads initech-xk2). Returns 1 while one or more
 * INT 21h calls are in flight (g_indos != 0), else 0. This is the period-
 * authentic DOS InDOS-flag contract: a future ISR/TSR/driver MUST poll
 * dos_in_dos() before issuing its OWN INT 21h call and DEFER while it is set,
 * because DOS INT 21h is not reentrant. (Distinct from the stricter in-IRQ guard
 * in irq.h, which FAILS LOUD if an ISR enters the dispatcher at all.) Nothing
 * checks this yet -- it is the documented hook + the counter. Ref: irq.h; DOS
 * 3.3 internals (InDOS flag). */
int dos_in_dos(void);

/* The C dispatch routine the asm trap stub (int21_entry, isr.asm) invokes with a
 * pointer to the on-stack int_frame_t. Reads AH = (frame->eax >> 8) & 0xFF and
 * switches per kernel/include/int21h_register.json. Writes the return value into
 * frame->eax and sets/clears CF (bit 0 of frame->eflags) before returning; the
 * stub's iretd then restores the modified EFLAGS so the caller sees CF. An AH
 * not in the locked register emits a diagnostic and returns CF=1/AX=0x0001 --
 * NEVER a silent no-op (The constitution / DEC-13). */
void KERNEL_ASM_ABI int21_dispatch(int_frame_t *frame);

/* The INT 20h legacy-terminate handler the asm trap stub (int20_entry, isr.asm)
 * invokes. Routes to the SAME terminate path as INT 21h AH=4Ch with exit code 0
 * (DOS legacy termination; ADR-0003 DEC-10, beads initech-509.5). Ref:
 * docs/research/psp-loader-ground-truth.md Sec 2.1 / Sec 4.4. */
void KERNEL_ASM_ABI int20_dispatch(int_frame_t *frame);

/* The default INT 0 handler (initech-ui9gw): print DOS 3.30's "Divide
 * overflow" and end the running program with code 0 through the ordinary
 * terminate path. Called by the loader's fault hook only for a divide fault
 * raised by a running program's own code; does not return. */
void int21_divide_overflow(void);

/* ==== TERMINATE-AND-STAY-RESIDENT (bead initech-6fdt; spec/tsr_contract.h) ====
 * AH=31h KEEP keeps [PSP, PSP + max(DX, TSR_KEEP_MIN_PARAS)*16) resident and,
 * per IBM DOS 3.30 TR pp. 6-105/106, closes no files and frees no other block
 * of the process (they become MCB_OWNER_SYSTEM). The resident registry records
 * the end of the highest resident; the loader places every later top-level
 * EXEC above it. INT 27h (TR p. 6-26) is the old-style alias: EDX = resident
 * BYTES from the PSP, exit code 0. */
uint32_t int21_tsr_top(void);    /* flat end of the highest resident; 0 = none */
uint32_t int21_tsr_count(void);  /* KEEPs performed since boot                 */
/* Re-bind the heap arena as ONE free block [roundup16(int21_tsr_top()), ceil)
 * so a top-level EXEC lands above every resident. Returns 1 when bound, 0 when
 * there is no room (the arena is then unbound; 48h/EXEC fail loud). */
int int21_mcb_bind_above_residents(uint32_t ceil_linear);
void KERNEL_ASM_ABI int27_dispatch(int_frame_t *frame);
/* The InDOS byte AH=34h hands out (the low byte of the little-endian InDOS
 * depth; the depth stays far below 256 by LOADER_EXEC_DEPTH). */
const volatile uint8_t *int21_indos_ptr(void);
/* The IDT gate type AH=25h installs for `vec`: 0x8E (interrupt gate) for the
 * hardware IRQ band 0x28..0x37 (ADR-0003 DEC-04a.1), else 0x8F (trap gate). */
uint8_t int21_vector_gate(uint8_t vec);

/* ==== INT 25h / 26h ABSOLUTE DISK READ/WRITE VECTORS (ADR-0003 DEC-15) =======
 * beads initech-4mq7. Two NEW separate software-interrupt vectors (NOT INT 21h
 * AH functions; AH=25h is SETVECT, AH=35h is GETVECT -- entirely distinct and
 * already implemented above). INT 25h (vector 0x25) = Absolute Disk Read; INT
 * 26h (vector 0x26) = Absolute Disk Write. Sector-level services beneath the
 * file abstraction, for the FORMAT/SYS/CHKDSK/DISKCOPY utility layer (epic
 * initech-8479). Ratified by ADR-0003 Amendment DEC-15 (OEA-ADR-0003-A3);
 * locked contract in spec/absdisk_int2526.json. The asm entry stubs
 * (int25_entry/int26_entry, isr.asm) call int25_dispatch/int26_dispatch with a
 * pointer to the on-stack int_frame_t, exactly like int24_dispatch -- the
 * RETURN template (a result + CF to the caller, NOT a terminate).
 *
 * INPUT (DEC-15.2, the DELIBERATE register-role SWAP vs the DEC-04a INT 21h
 * default): AL=drive (0=A:, zero-based explicit), CX=ECX sector count (0=no-op
 * success; 0xFFFF=DOS4+ packet sentinel, REJECTED), DX=EDX starting absolute
 * logical sector (boot=LBA 0), EBX=flat transfer buffer (DOS DS:BX; the buffer
 * is in EBX, NOT the DEC-04a handle register; the start sector is in DX/EDX,
 * NOT the DEC-04a EDX-pointer role).
 * RETURN: success CF=0; failure CF=1, AX = error (see the SEPARATE AL/AH error
 * space below). Preserves EBX/ECX/EDX/ESI/EDI/EBP (DEC-04a benign superset);
 * writes only EAX-low (AX) + CF. */
void KERNEL_ASM_ABI int25_dispatch(int_frame_t *frame);   /* INT 25h Absolute Disk READ  */
void KERNEL_ASM_ABI int26_dispatch(int_frame_t *frame);   /* INT 26h Absolute Disk WRITE */

/* The asm entry stubs (extern; defined in isr.asm), exposed for the sysinit
 * idt_install_trap site (the SAME way int2{0,1,2,3,4}_entry are declared in
 * sysinit.c). */
extern void int25_entry(void);
extern void int26_entry(void);

/* ---- ABSOLUTE-DISK HARDWARE ERROR CODES (DEC-15.2; spec/absdisk_int2526.json)
 * A SEPARATE code space from the INT21_ERR_* extended-error enum above (those
 * are 0x01..0x59 INT 21h DOS extended errors). On a failed INT 25h/26h the AX
 * return is (AH=error class << 8 | AL=DOS hardware-error low byte). These MUST
 * NOT be conflated with INT21_ERR_*; the two spaces are kept in clearly-named,
 * separate blocks per DEC-15.4. CF/AL are the load-bearing, ratified values;
 * the AH class bytes (0x0A/0x0B/0x0C) are provisional pending an 86Box golden
 * of the real DOS 3.3 AH class per condition (spec error_codes._comment) --
 * editorial-erratum correctable, not a re-amendment. The honest single-code-
 * per-condition table (the blockdev seam returns only success/negative). */
#define ABSDISK_AL_WRITE_PROTECT     0x00u  /* INT 26h, write_sectors==NULL */
#define ABSDISK_AH_WRITE_PROTECT     0x0Au  /* ties to MSG-DOS-0008         */
#define ABSDISK_AL_INVALID_DRIVE     0x0Fu  /* AL != mounted volume         */
#define ABSDISK_AH_INVALID_DRIVE     0x0Cu
#define ABSDISK_AL_SECTOR_NOT_FOUND  0x08u  /* DX>=total / DX+CX>total / wrap */
#define ABSDISK_AH_SECTOR_NOT_FOUND  0x0Bu
#define ABSDISK_AL_GENERAL_FAILURE   0x0Cu  /* seam returns negative        */
#define ABSDISK_AH_GENERAL_FAILURE   0x0Bu

/* The DOS4+ >32 MB packet form sentinel: CX=0xFFFF is REJECTED (CF=1 + a serial
 * diagnostic), NEVER read as a literal 65535-sector count (DEC-15.5). */
#define ABSDISK_PACKET_SENTINEL      0xFFFFu

/* ---- ABSOLUTE-DISK BLOCK-DEVICE SEAM (DEC-15 Consequence C-4) --------------
 * INT 25h/26h reach the disk ONLY through this bound seam -- a function-pointer
 * vtable the kernel binds in kmain.c from the mounted FAT12 volume's blockdev
 * (vol->dev->read_sectors / write_sectors), at the fileio_fat_bind site, only
 * on the mounted==1 path. int21.c does NOT include fat12.h/blockdev.h or
 * reference the volume (The constitution -- preserves hosted testability; the host oracle
 * binds a mock file-backed blockdev). With NO seam bound the handlers fail loud
 * (CF=1), never fault (The constitution). A NULL write member = a READ-ONLY backend ->
 * INT 26h returns CF=1, AL=0x00 write-protect.
 *
 * read/write take (lba, count, buf) and return 0 on success, negative on any
 * failure -- the EXACT blockdev_t.read_sectors/write_sectors contract
 * (os/initechdos/blockdev.h), so the kernel can bind them through one thin adapter.
 * `count` is in 512-byte sectors; `lba` is the absolute volume-relative sector
 * (boot=LBA 0). */
typedef struct int21_absdisk_backend {
    int (*read)(uint32_t lba, uint32_t count, void *buf);
    int (*write)(uint32_t lba, uint32_t count, const void *buf);
    uint32_t total_sectors;   /* the mounted volume's total logical sectors,
                               * for the bounds check (DX>=total / DX+CX>total);
                               * 0 == no volume -> every absolute I/O fails loud */
} int21_absdisk_backend_t;

/* Bind the absolute-disk block-device seam (NULL clears it -> every INT 25h/26h
 * fails loud with CF=1). The kernel binds it after a successful FAT12 mount; the
 * host oracle binds a mock file-backed blockdev. The struct is COPIED, so the
 * caller need not keep it alive. */
void int21_set_blockdev(const int21_absdisk_backend_t *backend);
/* The same seam for a DEC-18 letter (0=A: == int21_set_blockdev, 2=C:, 3=D:):
 * the kernel binds C/D only when they mounted (initech-q45q). */
void int21_set_absdisk_drive(unsigned drive, const int21_absdisk_backend_t *backend);

#endif /* INITECH_INT21_H */
