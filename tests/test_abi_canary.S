/*
 * AAPCS64 callee-saved register canary trampoline for test_g9_neon.
 *
 * Signature:
 *   uint64_t g9_abi_canary_call(void *fn, uintptr_t a0, uintptr_t a1,
 *                               uintptr_t a2, uintptr_t a3);
 *
 * Verifies x19-x28, d8-d15, and sp survive a call to fn(a0, a1, a2, a3).
 */

#include "g9_neon_abi.h"

.text

/* Helper: verify x19-x28 match their seeded magic values; returns XOR diff in x10. */
.p2align 4
.Lcheck_gpr_canaries:
    .cfi_startproc
    mov     x10, #0
    mov     x12, #0x1901
    eor     x11, x19, x12
    orr     x10, x10, x11
    mov     x12, #0x2002
    eor     x11, x20, x12
    orr     x10, x10, x11
    mov     x12, #0x2103
    eor     x11, x21, x12
    orr     x10, x10, x11
    mov     x12, #0x2204
    eor     x11, x22, x12
    orr     x10, x10, x11
    mov     x12, #0x2305
    eor     x11, x23, x12
    orr     x10, x10, x11
    mov     x12, #0x2406
    eor     x11, x24, x12
    orr     x10, x10, x11
    mov     x12, #0x2507
    eor     x11, x25, x12
    orr     x10, x10, x11
    mov     x12, #0x2608
    eor     x11, x26, x12
    orr     x10, x10, x11
    mov     x12, #0x2709
    eor     x11, x27, x12
    orr     x10, x10, x11
    mov     x12, #0x280A
    eor     x11, x28, x12
    orr     x10, x10, x11
    ret
    .cfi_endproc

/* Helper: verify d8-d15 match x19-x26; ORs XOR diffs into x10. */
.p2align 4
.Lcheck_simd_canaries:
    .cfi_startproc
    fmov    x13, d8
    eor     x11, x13, x19
    orr     x10, x10, x11
    fmov    x13, d9
    eor     x11, x13, x20
    orr     x10, x10, x11
    fmov    x13, d10
    eor     x11, x13, x21
    orr     x10, x10, x11
    fmov    x13, d11
    eor     x11, x13, x22
    orr     x10, x10, x11
    fmov    x13, d12
    eor     x11, x13, x23
    orr     x10, x10, x11
    fmov    x13, d13
    eor     x11, x13, x24
    orr     x10, x10, x11
    fmov    x13, d14
    eor     x11, x13, x25
    orr     x10, x10, x11
    fmov    x13, d15
    eor     x11, x13, x26
    orr     x10, x10, x11
    ret
    .cfi_endproc

.globl G9_SYM(g9_abi_canary_call)
.p2align 4
G9_SYM(g9_abi_canary_call):
    .cfi_startproc
    sub     sp, sp, #160
    .cfi_def_cfa_offset 160
    stp     x29, x30, [sp, #0]
    .cfi_offset x29, -160
    .cfi_offset x30, -152
    mov     x29, sp
    .cfi_def_cfa_register x29
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
    stp     x23, x24, [sp, #48]
    stp     x25, x26, [sp, #64]
    stp     x27, x28, [sp, #80]
    stp     d8,  d9,  [sp, #96]
    stp     d10, d11, [sp, #112]
    stp     d12, d13, [sp, #128]
    stp     d14, d15, [sp, #144]

    mov     x9, x0
    mov     x0, x1
    mov     x1, x2
    mov     x2, x3
    mov     x3, x4

    mov     x19, #0x1901
    mov     x20, #0x2002
    mov     x21, #0x2103
    mov     x22, #0x2204
    mov     x23, #0x2305
    mov     x24, #0x2406
    mov     x25, #0x2507
    mov     x26, #0x2608
    mov     x27, #0x2709
    mov     x28, #0x280A
    fmov    d8,  x19
    fmov    d9,  x20
    fmov    d10, x21
    fmov    d11, x22
    fmov    d12, x23
    fmov    d13, x24
    fmov    d14, x25
    fmov    d15, x26

    blr     x9

    mov     x14, sp
    eor     x14, x14, x29
    bl      .Lcheck_gpr_canaries
    bl      .Lcheck_simd_canaries
    orr     x0, x10, x14

    mov     sp, x29
    ldp     d14, d15, [sp, #144]
    ldp     d12, d13, [sp, #128]
    ldp     d10, d11, [sp, #112]
    ldp     d8,  d9,  [sp, #96]
    ldp     x27, x28, [sp, #80]
    ldp     x25, x26, [sp, #64]
    ldp     x23, x24, [sp, #48]
    ldp     x21, x22, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp, #0]
    add     sp, sp, #160
    ret
    .cfi_endproc
#if defined(__ELF__)
.type g9_abi_canary_call, %function
.size g9_abi_canary_call, . - g9_abi_canary_call
.section .note.GNU-stack,"",@progbits
#endif
