/* test_flair_headers.c -- compile-contract oracle for the FLAIR locked-spec
 * headers (spec/grafport.h, spec/imaging.h) + the frozen canon assets
 * (spec/assets/cursors.h, spec/assets/menu_canon.h).
 *
 *  (GrafPort/imaging spec) +  (canon assets).
 * Ref:   independent checks (oracle is truth), film canon (canon is enforced -- the
 *        hourglass cursor is canon, the wristwatch is THE BUG), mutation checks
 *        (mutation-prove), ASCII source. clipped Toolbox drawing/D-2 (GrafPort
 *        imaging), D-3/D-7/AM-4 (canon as frozen locked-data).
 *
 * WHY THIS GATE: until a Manager consumer exists, NOTHING in the build includes
 * grafport.h / imaging.h, so their 47 _Static_asserts (the compile-time
 * contract) never fire and a breaking edit would go unnoticed. This gate FORCES
 * those headers to compile (firing every static_assert) and asserts the frozen
 * canon (the hourglass cursor bytes + the Photoshop menu string) at runtime.
 *
 * MUTATION PROOF: built a second time with -dflair headers mutant patch, the
 * runtime canon check is perturbed so the comparison MUST fail (RED) -- proving
 * the canon checks bite. The full mutation-proven canon oracle (pie==116,
 * 570- trailing minus, PC LOAD LETTER, etc.) is the separate.
 *
 * Single TU, hosted (libc) -- the static_asserts are platform-independent.
 */
#include "grafport.h"
#include "imaging.h"
#include "cursors.h"
#include "menu_canon.h"
#include "event_model.h"     /* -- EventRecord + what codes (D-4) */
#include "window_record.h"   /* -- WindowRecord + FindWindow part-codes */
#include "ssim_params.h"     /* -- SSIM guide params (guide, NOT a gate) */

#include <string.h>
#include <stdio.h>

int main(void)
{
    int checks = 0, fails = 0;

    /* Instantiate every locked type. Merely compiling this TU fires all of the
     * grafport.h + imaging.h _Static_asserts (sizes, offsets, transfer-mode
     * values, field ordering) -- the compile-time half of the contract. */
    GrafPort      port; (void)port;
    FLAIR_BitMap  bm;   (void)bm;
    Pattern       pat;  (void)pat;
    RGBColor      rgb;  (void)rgb;
    flair_point_t pt;   (void)pt;
    EventRecord   ev;   (void)ev;   /* fires event_model.h static_asserts */
    WindowRecord  win;  (void)win;  /* fires window_record.h static_asserts */

    /* event/window model constants (verbatim Inside Macintosh values) */
    checks++; if ((int)nullEvent != 0)  { fails++; printf("FAIL nullEvent!=0\n"); }
    checks++; if ((int)mouseDown != 1)  { fails++; printf("FAIL mouseDown!=1\n"); }
    checks++; if ((int)inContent != 3)  { fails++; printf("FAIL inContent!=3\n"); }
    checks++; if ((int)inGoAway != 6)   { fails++; printf("FAIL inGoAway!=6\n"); }

    /* The transfer-mode contract is reachable as constants. */
    checks++; if ((int)srcCopy != 0)     { fails++; printf("FAIL srcCopy!=0\n"); }
    checks++; if ((int)notPatBic != 15)  { fails++; printf("FAIL notPatBic!=15\n"); }
    checks++; if (sizeof(Pattern) != 8u) { fails++; printf("FAIL sizeof(Pattern)!=8\n"); }

    /* --- CANON: the HOURGLASS busy cursor (the Windows 3.1 hourglass since
     * 2026-12-06, NOT the real System-7 wristwatch -- the wristwatch is THE
     * BUG, film canon). Solid 15-wide end caps (0xFFFE) at rows 0 and 26, a
     * 5-cell neck outlined in black (0x06C0) at rows 12..14. --- */
    {
        uint16_t r0  = FLAIR_CURSOR_BUSY.data[0];
        uint16_t r12 = FLAIR_CURSOR_BUSY.data[12];
        uint16_t r13 = FLAIR_CURSOR_BUSY.data[13];
        uint16_t r26 = FLAIR_CURSOR_BUSY.data[26];
#ifdef FLAIR_HEADERS_MUTANT
        /* Perturb the compared value so the canon assert below MUST fire (RED).
         * We mutate the LOCAL copy, never the locked header data. */
        r13 ^= 0x0001u;
#endif
        checks++; if (r0  != 0xFFFEu) { fails++; printf("FAIL hourglass row0 (top cap)\n"); }
        checks++; if (r12 != 0x06C0u) { fails++; printf("FAIL hourglass row12 (neck)\n"); }
        checks++; if (r13 != 0x06C0u) { fails++; printf("FAIL hourglass row13 (neck)\n"); }
        checks++; if (r26 != 0xFFFEu) { fails++; printf("FAIL hourglass row26 (bottom cap)\n"); }
        /* the caps are solid: ink and mask alike. */
        checks++; if (FLAIR_CURSOR_BUSY.mask[0] != FLAIR_CURSOR_BUSY.data[0]) {
            fails++; printf("FAIL hourglass cap mask!=data\n");
        }
    }

    /* --- CANON: the frozen Photoshop menu bar (clipped Toolbox drawing/AM-4). The exact
     * string is locked; "Layer" (Photoshop 3.0, 1994) and "View" never coexisted
     * in any real Photoshop version -- that impossibility IS the canon. --- */
    checks++;
    if (strcmp(FLAIR_CANON_PHOTOSHOP_MENUBAR,
               "File Edit Image Layer Select View Window Help") != 0) {
        fails++; printf("FAIL Photoshop menu string\n");
    }
    checks++;
    if (strcmp(FLAIR_CANON_PHOTOSHOP_MENU_ITEMS[3], "Layer") != 0 ||
        strcmp(FLAIR_CANON_PHOTOSHOP_MENU_ITEMS[5], "View")  != 0) {
        fails++; printf("FAIL Photoshop chimera invariant (Layer@3, View@5)\n");
    }

    printf("test_flair_headers: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
