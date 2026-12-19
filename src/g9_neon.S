/*
 * Apple Silicon AArch64 NEON pixel kernels for Chronara Odyssey G91F live desktop
 * and ChronaraG9.saver screen saver.
 *
 * ISA / ABI : AArch64 AAPCS64 (Darwin Mach-O / Linux ELF via G9_SYM)
 * Registers : Uses ONLY caller-saved GPRs (x0-x15) and caller-saved NEON regs
 *             (v0-v7, v16-v23). Never touches x18 (Darwin reserved), x19-x28,
 *             d8-d15, or sp (all leaf procedures, zero stack traffic).
 */

#include "g9_neon_abi.h"

.text

/* ============================================================================
 * g9_status_t g9_neon_fill_bgra(uint32_t *dst, uint32_t color_bgra, size_t count)
 *
 * Inputs   : x0 = dst, w1 = color_bgra, x2 = count (pixels)
 * Output   : w0 = G9_OK (0) or G9_ERR_NULL (1)
 * Clobbers : x0, x2, v0-v3
 * Preserves: x18-x30, sp, d8-d15
 * Stack    : 0 bytes (leaf)
 * ============================================================================ */
.globl G9_SYM(g9_neon_fill_bgra)
.p2align 4
G9_SYM(g9_neon_fill_bgra):
    .cfi_startproc
    cbz     x0, .Lfill_null
    cbz     x2, .Lfill_done

    dup     v0.4s, w1
    mov     v1.16b, v0.16b
    mov     v2.16b, v0.16b
    mov     v3.16b, v0.16b

    cmp     x2, #16
    b.lo    .Lfill_vec4_check

.p2align 4
.Lfill_vec16_loop:
    st1     {v0.4s, v1.4s, v2.4s, v3.4s}, [x0], #64
    sub     x2, x2, #16
    cmp     x2, #16
    b.hs    .Lfill_vec16_loop

.Lfill_vec4_check:
    cmp     x2, #4
    b.lo    .Lfill_scalar_check

.p2align 4
.Lfill_vec4_loop:
    st1     {v0.4s}, [x0], #16
    sub     x2, x2, #4
    cmp     x2, #4
    b.hs    .Lfill_vec4_loop

.Lfill_scalar_check:
    cbz     x2, .Lfill_done

.Lfill_scalar_loop:
    str     w1, [x0], #4
    subs    x2, x2, #1
    b.ne    .Lfill_scalar_loop

.Lfill_done:
    mov     w0, #G9_OK
    ret

.Lfill_null:
    mov     w0, #G9_ERR_NULL
    ret
    .cfi_endproc
#if defined(__ELF__)
.type g9_neon_fill_bgra, %function
.size g9_neon_fill_bgra, . - g9_neon_fill_bgra
#endif

/* ============================================================================
 * g9_status_t g9_neon_add_glow_row(uint32_t *dst, const uint32_t *bg,
 *                                  uint32_t color_bgra, size_t count)
 *
 * Inputs   : x0 = dst, x1 = bg, w2 = color_bgra, x3 = count (pixels)
 * Output   : w0 = G9_OK (0) or G9_ERR_NULL (1)
 * Clobbers : x0, x1, w2, x3, v0-v2
 * Preserves: x18-x30, sp, d8-d15
 * Stack    : 0 bytes (leaf)
 * ============================================================================ */
.globl G9_SYM(g9_neon_add_glow_row)
.p2align 4
G9_SYM(g9_neon_add_glow_row):
    .cfi_startproc
    cbz     x0, .Lglow_null
    cbz     x1, .Lglow_null
    cbz     x3, .Lglow_done

    orr     w2, w2, #G9_ALPHA_MASK
    dup     v2.4s, w2

    cmp     x3, #8
    b.lo    .Lglow_vec4_check

.p2align 4
.Lglow_vec8_loop:
    ld1     {v0.16b, v1.16b}, [x1], #32
    uqadd   v0.16b, v0.16b, v2.16b
    uqadd   v1.16b, v1.16b, v2.16b
    st1     {v0.16b, v1.16b}, [x0], #32
    sub     x3, x3, #8
    cmp     x3, #8
    b.hs    .Lglow_vec8_loop

.Lglow_vec4_check:
    cmp     x3, #4
    b.lo    .Lglow_scalar_check

.Lglow_vec4_loop:
    ld1     {v0.16b}, [x1], #16
    uqadd   v0.16b, v0.16b, v2.16b
    st1     {v0.16b}, [x0], #16
    sub     x3, x3, #4
    cmp     x3, #4
    b.hs    .Lglow_vec4_loop

.Lglow_scalar_check:
    cbz     x3, .Lglow_done

.Lglow_scalar_loop:
    ldr     s0, [x1], #4
    uqadd   v0.8b, v0.8b, v2.8b
    str     s0, [x0], #4
    subs    x3, x3, #1
    b.ne    .Lglow_scalar_loop

.Lglow_done:
    mov     w0, #G9_OK
    ret

.Lglow_null:
    mov     w0, #G9_ERR_NULL
    ret
    .cfi_endproc
#if defined(__ELF__)
.type g9_neon_add_glow_row, %function
.size g9_neon_add_glow_row, . - g9_neon_add_glow_row
#endif

/* ============================================================================
 * g9_status_t g9_neon_modulate_rgb(uint32_t *dst, const uint32_t *src,
 *                                  uint32_t gain_q8, size_t count)
 *
 * Dual-pipe 8-pixel/iter (32 B) branchless Q8 RGB saturation scaler.
 * Splits gain_q8 = 256 * gain_hi + gain_lo so v * gain_lo <= 65025 (no wrap).
 *
 * Inputs   : x0 = dst, x1 = src, w2 = gain_q8 (0..511), x3 = count (pixels)
 * Output   : w0 = G9_OK (0), G9_ERR_NULL (1), or G9_ERR_PARAM (2)
 * Clobbers : x0, x1, x3, x9-x11, v0-v7, v16-v19
 * Preserves: x18-x30, sp, d8-d15
 * Stack    : 0 bytes (leaf)
 * ============================================================================ */
.globl G9_SYM(g9_neon_modulate_rgb)
.p2align 4
G9_SYM(g9_neon_modulate_rgb):
    .cfi_startproc
    cbz     x0, .Lmod_null
    cbz     x1, .Lmod_null
    cmp     w2, #511
    b.hi    .Lmod_param
    cbz     x3, .Lmod_done

    and     w11, w2, #0xFF
    dup     v4.16b, w11
    ubfx    w10, w2, #8, #1
    neg     w10, w10
    dup     v6.4s, w10
    mov     w9, #G9_ALPHA_MASK
    dup     v5.4s, w9

    cmp     x3, #8
    b.lo    .Lmod_scalar_check

.p2align 4
.Lmod_vec8_loop:
    ld1     {v0.16b, v1.16b}, [x1], #32
    umull   v2.8h,  v0.8b,  v4.8b
    umull2  v3.8h,  v0.16b, v4.16b
    umull   v16.8h, v1.8b,  v4.8b
    umull2  v17.8h, v1.16b, v4.16b
    shrn    v7.8b,  v2.8h,  #8
    shrn2   v7.16b, v3.8h,  #8
    shrn    v18.8b, v16.8h, #8
    shrn2   v18.16b, v17.8h, #8
    and     v2.16b, v0.16b, v6.16b
    and     v19.16b, v1.16b, v6.16b
    uqadd   v0.16b, v7.16b, v2.16b
    uqadd   v1.16b, v18.16b, v19.16b
    orr     v0.16b, v0.16b, v5.16b
    orr     v1.16b, v1.16b, v5.16b
    st1     {v0.16b, v1.16b}, [x0], #32
    sub     x3, x3, #8
    cmp     x3, #8
    b.hs    .Lmod_vec8_loop

.Lmod_scalar_check:
    cbz     x3, .Lmod_done

.Lmod_scalar_loop:
    ldr     s0, [x1], #4
    umull   v2.8h, v0.8b, v4.8b
    shrn    v7.8b, v2.8h, #8
    and     v2.8b, v0.8b, v6.8b
    uqadd   v0.8b, v7.8b, v2.8b
    orr     v0.8b, v0.8b, v5.8b
    str     s0, [x0], #4
    subs    x3, x3, #1
    b.ne    .Lmod_scalar_loop

.Lmod_done:
    mov     w0, #G9_OK
    ret

.Lmod_null:
    mov     w0, #G9_ERR_NULL
    ret

.Lmod_param:
    mov     w0, #G9_ERR_PARAM
    ret
    .cfi_endproc
#if defined(__ELF__)
.type g9_neon_modulate_rgb, %function
.size g9_neon_modulate_rgb, . - g9_neon_modulate_rgb
#endif

/* ============================================================================
 * g9_status_t g9_neon_decay_bgra(uint32_t *dst, uint32_t factor_q8, size_t count)
 *
 * Dual-pipe 8-pixel/iter (32 B) in-place phosphor persistence decay.
 * Computes dst[i] = ((dst[i] * factor_q8) >> 8) | 0xFF000000.
 *
 * Inputs   : x0 = dst, w1 = factor_q8 (0..255), x2 = count (pixels)
 * Output   : w0 = G9_OK (0), G9_ERR_NULL (1), or G9_ERR_PARAM (2)
 * Clobbers : x0, x2, x9, v0-v5, v16-v17
 * Preserves: x18-x30, sp, d8-d15
 * Stack    : 0 bytes (leaf)
 * ============================================================================ */
.globl G9_SYM(g9_neon_decay_bgra)
.p2align 4
G9_SYM(g9_neon_decay_bgra):
    .cfi_startproc
    cbz     x0, .Ldec_null
    cmp     w1, #255
    b.hi    .Ldec_param
    cbz     x2, .Ldec_done

    dup     v4.16b, w1
    mov     w9, #G9_ALPHA_MASK
    dup     v5.4s, w9

    cmp     x2, #8
    b.lo    .Ldec_vec4_check

.p2align 4
.Ldec_vec8_loop:
    ld1     {v0.16b, v1.16b}, [x0]
    umull   v2.8h,  v0.8b,  v4.8b
    umull2  v3.8h,  v0.16b, v4.16b
    umull   v16.8h, v1.8b,  v4.8b
    umull2  v17.8h, v1.16b, v4.16b
    shrn    v0.8b,  v2.8h,  #8
    shrn2   v0.16b, v3.8h,  #8
    shrn    v1.8b,  v16.8h, #8
    shrn2   v1.16b, v17.8h, #8
    orr     v0.16b, v0.16b, v5.16b
    orr     v1.16b, v1.16b, v5.16b
    st1     {v0.16b, v1.16b}, [x0], #32
    sub     x2, x2, #8
    cmp     x2, #8
    b.hs    .Ldec_vec8_loop

.Ldec_vec4_check:
    cmp     x2, #4
    b.lo    .Ldec_scalar_check

    ld1     {v0.16b}, [x0]
    umull   v2.8h,  v0.8b,  v4.8b
    umull2  v3.8h,  v0.16b, v4.16b
    shrn    v0.8b,  v2.8h,  #8
    shrn2   v0.16b, v3.8h,  #8
    orr     v0.16b, v0.16b, v5.16b
    st1     {v0.16b}, [x0], #16
    sub     x2, x2, #4

.Ldec_scalar_check:
    cbz     x2, .Ldec_done

.Ldec_scalar_loop:
    ldr     s0, [x0]
    umull   v2.8h, v0.8b, v4.8b
    shrn    v0.8b, v2.8h, #8
    orr     v0.8b, v0.8b, v5.8b
    str     s0, [x0], #4
    subs    x2, x2, #1
    b.ne    .Ldec_scalar_loop

.Ldec_done:
    mov     w0, #G9_OK
    ret

.Ldec_null:
    mov     w0, #G9_ERR_NULL
    ret

.Ldec_param:
    mov     w0, #G9_ERR_PARAM
    ret
    .cfi_endproc
#if defined(__ELF__)
.type g9_neon_decay_bgra, %function
.size g9_neon_decay_bgra, . - g9_neon_decay_bgra
#endif

/* ============================================================================
 * g9_status_t g9_neon_glow_ribbon(uint32_t *dst, size_t stride_px, size_t height,
 *                                 const int16_t *y_vals, size_t n_cols,
 *                                 uint32_t core_bgra, uint32_t halo_bgra)
 *
 * Batched 3-tap saturating additive glow ribbon across x = 0, 2, 4, ...
 * Eliminates thousands of per-pixel indirect calls in wave/oscilloscope strips.
 *
 * Inputs   : x0=dst, x1=stride_px, x2=height, x3=y_vals, x4=n_cols,
 *            w5=core_bgra, w6=halo_bgra
 * Output   : w0 = G9_OK (0), G9_ERR_NULL (1), or G9_ERR_PARAM (2)
 * Clobbers : x0-x7, x9-x13, v0-v3
 * Preserves: x18-x30, sp, d8-d15
 * Stack    : 0 bytes (leaf)
 * ============================================================================ */
.globl G9_SYM(g9_neon_glow_ribbon)
.p2align 4
G9_SYM(g9_neon_glow_ribbon):
    .cfi_startproc
    cbz     x0, .Lrib_null
    cbz     x3, .Lrib_null
    cmp     x2, #3
    b.lo    .Lrib_param
    cbz     x4, .Lrib_done

    orr     w5, w5, #G9_ALPHA_MASK
    orr     w6, w6, #G9_ALPHA_MASK
    fmov    s2, w5
    fmov    s3, w6
    lsl     x1, x1, #2
    sub     x2, x2, #1
    mov     x7, #0

.p2align 4
.Lrib_loop:
    ldrsh   x9, [x3], #2
    cmp     x9, #1
    b.lt    .Lrib_next
    cmp     x9, x2
    b.ge    .Lrib_next

    madd    x10, x9, x1, x0
    add     x10, x10, x7
    sub     x11, x10, x1
    add     x12, x10, x1

    ldr     s0, [x11]
    uqadd   v0.8b, v0.8b, v3.8b
    str     s0, [x11]

    ldr     s1, [x10]
    uqadd   v1.8b, v1.8b, v2.8b
    str     s1, [x10]

    ldr     s0, [x12]
    uqadd   v0.8b, v0.8b, v3.8b
    str     s0, [x12]

.Lrib_next:
    add     x7, x7, #8
    subs    x4, x4, #1
    b.ne    .Lrib_loop

.Lrib_done:
    mov     w0, #G9_OK
    ret

.Lrib_null:
    mov     w0, #G9_ERR_NULL
    ret

.Lrib_param:
    mov     w0, #G9_ERR_PARAM
    ret
    .cfi_endproc
#if defined(__ELF__)
.type g9_neon_glow_ribbon, %function
.size g9_neon_glow_ribbon, . - g9_neon_glow_ribbon
#endif

#if defined(__ELF__)
.section .note.GNU-stack,"",@progbits
#endif
