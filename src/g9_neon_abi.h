/* Shared C11 + AArch64 GAS ABI contract for Odyssey G91F live NEON renderer. */
#ifndef G9_NEON_ABI_H
#define G9_NEON_ABI_H

#define G9_OK          0
#define G9_ERR_NULL    1
#define G9_ERR_PARAM   2

#define G9_NEON_LANES  4
#define G9_ALPHA_MASK  0xFF000000U

#if defined(__APPLE__)
#define G9_SYM(name) _##name
#else
#define G9_SYM(name) name
#endif

#ifndef __ASSEMBLER__

#include <stddef.h>
#include <stdint.h>

typedef int32_t g9_status_t;

/*
 * All kernels operate on little-endian BGRA8888 pixels (uint32_t: B=0..7,
 * G=8..15, R=16..23, A=24..31). Unaligned pointers and arbitrary counts
 * (including 0 and odd tails) are supported without reading past count.
 */

/* dst[i] = uqadd8(bg[i], color_bgra) | 0xFF000000 (in-place dst == bg supported). */
g9_status_t g9_neon_add_glow_row(uint32_t *dst,
                                 const uint32_t *bg,
                                 uint32_t color_bgra,
                                 size_t count);

/* dst[i] = scale_rgb_q8(src[i], gain_q8) | 0xFF000000 (gain_q8 in 0..511, 8px unrolled). */
g9_status_t g9_neon_modulate_rgb(uint32_t *dst,
                                 const uint32_t *src,
                                 uint32_t gain_q8,
                                 size_t count);

/* dst[i] = color_bgra (16-pixel/64-byte unrolled NEON row fill). */
g9_status_t g9_neon_fill_bgra(uint32_t *dst,
                              uint32_t color_bgra,
                              size_t count);

/* dst[i] = ((dst[i] * factor_q8) >> 8) | 0xFF000000 (factor_q8 in 0..255, 8px phosphor decay). */
g9_status_t g9_neon_decay_bgra(uint32_t *dst,
                               uint32_t factor_q8,
                               size_t count);

/* Batch 3-tap glowing ribbon across columns x = 0, 2, 4, ..., 2*(n_cols-1). */
g9_status_t g9_neon_glow_ribbon(uint32_t *dst,
                                size_t stride_px,
                                size_t height,
                                const int16_t *y_vals,
                                size_t n_cols,
                                uint32_t core_bgra,
                                uint32_t halo_bgra);

/* Conforming C11 scalar reference oracles for differential testing & fallback. */
g9_status_t g9_neon_add_glow_row_ref(uint32_t *dst,
                                     const uint32_t *bg,
                                     uint32_t color_bgra,
                                     size_t count);

g9_status_t g9_neon_modulate_rgb_ref(uint32_t *dst,
                                     const uint32_t *src,
                                     uint32_t gain_q8,
                                     size_t count);

g9_status_t g9_neon_fill_bgra_ref(uint32_t *dst,
                                  uint32_t color_bgra,
                                  size_t count);

g9_status_t g9_neon_decay_bgra_ref(uint32_t *dst,
                                   uint32_t factor_q8,
                                   size_t count);

g9_status_t g9_neon_glow_ribbon_ref(uint32_t *dst,
                                    size_t stride_px,
                                    size_t height,
                                    const int16_t *y_vals,
                                    size_t n_cols,
                                    uint32_t core_bgra,
                                    uint32_t halo_bgra);

#endif /* !__ASSEMBLER__ */
#endif /* G9_NEON_ABI_H */
