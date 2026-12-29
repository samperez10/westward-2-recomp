/* All SIMD helpers are static inline in ww2_simd.h (with ARM64 NEON fast paths).
 * Keep a non-empty translation unit so CMake/ar archives stay clean across toolchains.
 */
#include "ww2_simd.h"

int ww2_simd_neon_enabled(void) {
    return WW2_HAVE_NEON;
}
