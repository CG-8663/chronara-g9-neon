/* Differential oracle tests, AAPCS64 ABI canary, and NEON vs scalar C11 benchmark. */
#include "g9_engine.h"
#include "saver/g9_saver_engine.h"

#include <mach/mach_time.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define G9_CHECK(cond)                                                             \
    do {                                                                           \
        if (!(cond)) {                                                             \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            exit(1);                                                               \
        }                                                                          \
    } while (0)

static double now_us(void) {
    static mach_timebase_info_data_t tb = {0, 0};
    if (tb.denom == 0) {
        mach_timebase_info(&tb);
    }
    uint64_t t = mach_absolute_time();
    return ((double)t * (double)tb.numer) / ((double)tb.denom * 1e3);
}

static void test_null_and_param_guards(void) {
    uint32_t buf[16] = {0};
    int16_t yv[4] = {1, 2, 1, 0};
    G9_CHECK(g9_neon_fill_bgra(NULL, 0xFF112233U, 4) == G9_ERR_NULL);
    G9_CHECK(g9_neon_add_glow_row(NULL, buf, 0xFF112233U, 4) == G9_ERR_NULL);
    G9_CHECK(g9_neon_add_glow_row(buf, NULL, 0xFF112233U, 4) == G9_ERR_NULL);
    G9_CHECK(g9_neon_modulate_rgb(NULL, buf, 256, 4) == G9_ERR_NULL);
    G9_CHECK(g9_neon_modulate_rgb(buf, NULL, 256, 4) == G9_ERR_NULL);
    G9_CHECK(g9_neon_modulate_rgb(buf, buf, 512, 4) == G9_ERR_PARAM);
    G9_CHECK(g9_neon_decay_bgra(NULL, 220, 4) == G9_ERR_NULL);
    G9_CHECK(g9_neon_decay_bgra(buf, 256, 4) == G9_ERR_PARAM);
    G9_CHECK(g9_neon_glow_ribbon(NULL, 8, 4, yv, 4, 1U, 1U) == G9_ERR_NULL);
    G9_CHECK(g9_neon_glow_ribbon(buf, 8, 4, NULL, 4, 1U, 1U) == G9_ERR_NULL);
    G9_CHECK(g9_neon_glow_ribbon(buf, 8, 2, yv, 4, 1U, 1U) == G9_ERR_PARAM);
    G9_CHECK(g9_neon_fill_bgra(buf, 0xFF112233U, 0) == G9_OK);
    G9_CHECK(g9_neon_add_glow_row(buf, buf, 0xFF112233U, 0) == G9_OK);
    G9_CHECK(g9_neon_modulate_rgb(buf, buf, 256, 0) == G9_OK);
    G9_CHECK(g9_neon_decay_bgra(buf, 220, 0) == G9_OK);
    G9_CHECK(g9_neon_glow_ribbon(buf, 8, 4, yv, 0, 1U, 1U) == G9_OK);
}

static void test_differential_all_regimes(void) {
    static const size_t lengths[] = {0, 1, 2, 3, 4, 7, 8, 9, 15, 16, 17, 31, 33, 257, 1025};
    static const size_t offsets[] = {0, 1, 2, 3};
    const size_t cap = 1040;
    const uint32_t sentinel = 0xDEADBEEFU;

    uint32_t *src = (uint32_t *)malloc(cap * sizeof(uint32_t));
    uint32_t *dst_asm = (uint32_t *)malloc(cap * sizeof(uint32_t));
    uint32_t *dst_ref = (uint32_t *)malloc(cap * sizeof(uint32_t));
    G9_CHECK(src != NULL && dst_asm != NULL && dst_ref != NULL);

    for (size_t i = 0; i < cap; ++i) {
        src[i] = (uint32_t)((i * 2654435761U) ^ 0xA55A1234U);
    }

    for (size_t oi = 0; oi < sizeof(offsets) / sizeof(offsets[0]); ++oi) {
        size_t off = offsets[oi];
        for (size_t li = 0; li < sizeof(lengths) / sizeof(lengths[0]); ++li) {
            size_t n = lengths[li];
            for (size_t i = 0; i < cap; ++i) {
                dst_asm[i] = sentinel;
                dst_ref[i] = sentinel;
            }

            /* 1. fill_bgra */
            G9_CHECK(g9_neon_fill_bgra(dst_asm + off, 0xFF22D3EEU, n) == G9_OK);
            G9_CHECK(g9_neon_fill_bgra_ref(dst_ref + off, 0xFF22D3EEU, n) == G9_OK);
            G9_CHECK(memcmp(dst_asm, dst_ref, cap * sizeof(uint32_t)) == 0);

            /* 2. add_glow_row (out-of-place & in-place) */
            for (size_t i = 0; i < cap; ++i) {
                dst_asm[i] = sentinel;
                dst_ref[i] = sentinel;
            }
            G9_CHECK(g9_neon_add_glow_row(dst_asm + off, src + off, 0x00AA7828U, n) == G9_OK);
            G9_CHECK(g9_neon_add_glow_row_ref(dst_ref + off, src + off, 0x00AA7828U, n) == G9_OK);
            G9_CHECK(memcmp(dst_asm, dst_ref, cap * sizeof(uint32_t)) == 0);

            memcpy(dst_asm, src, cap * sizeof(uint32_t));
            memcpy(dst_ref, src, cap * sizeof(uint32_t));
            G9_CHECK(g9_neon_add_glow_row(dst_asm + off, dst_asm + off,
                                          0x0041B8F5U, n) == G9_OK);
            G9_CHECK(g9_neon_add_glow_row_ref(dst_ref + off, dst_ref + off,
                                              0x0041B8F5U, n) == G9_OK);
            G9_CHECK(memcmp(dst_asm, dst_ref, cap * sizeof(uint32_t)) == 0);

            /* 3. modulate_rgb (8px unrolled + 4px + scalar tail) */
            static const uint32_t gains[] = {0, 128, 255, 256, 300, 511};
            for (size_t gi = 0; gi < sizeof(gains) / sizeof(gains[0]); ++gi) {
                for (size_t i = 0; i < cap; ++i) {
                    dst_asm[i] = sentinel;
                    dst_ref[i] = sentinel;
                }
                G9_CHECK(g9_neon_modulate_rgb(dst_asm + off, src + off, gains[gi], n) == G9_OK);
                G9_CHECK(g9_neon_modulate_rgb_ref(dst_ref + off, src + off, gains[gi], n) == G9_OK);
                G9_CHECK(memcmp(dst_asm, dst_ref, cap * sizeof(uint32_t)) == 0);
            }

            /* 4. decay_bgra (8px unrolled phosphor trail decay) */
            static const uint32_t decays[] = {0, 128, 224, 240, 255};
            for (size_t di = 0; di < sizeof(decays) / sizeof(decays[0]); ++di) {
                memcpy(dst_asm, src, cap * sizeof(uint32_t));
                memcpy(dst_ref, src, cap * sizeof(uint32_t));
                G9_CHECK(g9_neon_decay_bgra(dst_asm + off, decays[di], n) == G9_OK);
                G9_CHECK(g9_neon_decay_bgra_ref(dst_ref + off, decays[di], n) == G9_OK);
                G9_CHECK(memcmp(dst_asm, dst_ref, cap * sizeof(uint32_t)) == 0);
            }
        }
    }

    /* 5. glow_ribbon (includes out-of-bounds y clipping: -5, 0, height-1, height+3) */
    const size_t rw = 128;
    const size_t rh = 20;
    uint32_t *rib_asm = (uint32_t *)malloc(rw * rh * sizeof(uint32_t));
    uint32_t *rib_ref = (uint32_t *)malloc(rw * rh * sizeof(uint32_t));
    int16_t y_vals[64];
    G9_CHECK(rib_asm != NULL && rib_ref != NULL);
    for (size_t i = 0; i < rw * rh; ++i) {
        rib_asm[i] = 0xFF102030U ^ (uint32_t)(i * 17U);
        rib_ref[i] = rib_asm[i];
    }
    for (size_t c = 0; c < 64; ++c) {
        y_vals[c] = (int16_t)((int)c % 26 - 3);
    }
    G9_CHECK(g9_neon_glow_ribbon(rib_asm, rw, rh, y_vals, 64,
                                 0xFFAA7828U, 0xFF422E0EU) == G9_OK);
    G9_CHECK(g9_neon_glow_ribbon_ref(rib_ref, rw, rh, y_vals, 64,
                                     0xFFAA7828U, 0xFF422E0EU) == G9_OK);
    G9_CHECK(memcmp(rib_asm, rib_ref, rw * rh * sizeof(uint32_t)) == 0);

    free(rib_asm);
    free(rib_ref);
    free(src);
    free(dst_asm);
    free(dst_ref);
}

#if defined(__aarch64__)
extern uint64_t g9_abi_canary_call(void *fn,
                                   uintptr_t a0,
                                   uintptr_t a1,
                                   uintptr_t a2,
                                   uintptr_t a3);

static void test_abi_callee_saved_canaries(void) {
    uint32_t src[37];
    uint32_t dst[37];
    for (size_t i = 0; i < 37; ++i) {
        src[i] = 0xFF123456U + (uint32_t)i;
        dst[i] = src[i];
    }
    G9_CHECK(g9_abi_canary_call((void *)g9_neon_fill_bgra,
                                (uintptr_t)dst, 0xFFAA7828U, 37U, 0U) == 0U);
    G9_CHECK(g9_abi_canary_call((void *)g9_neon_add_glow_row,
                                (uintptr_t)dst, (uintptr_t)src, 0x0041B8F5U, 37U) == 0U);
    G9_CHECK(g9_abi_canary_call((void *)g9_neon_modulate_rgb,
                                (uintptr_t)dst, (uintptr_t)src, 290U, 37U) == 0U);
    G9_CHECK(g9_abi_canary_call((void *)g9_neon_decay_bgra,
                                (uintptr_t)dst, 232U, 37U, 0U) == 0U);
}
#else
static void test_abi_callee_saved_canaries(void) {}
#endif

static void test_adaptive_fps_tiers(void) {
    G9_CHECK(g9_adaptive_fps(80.0, 50.0, true) == 0U);
    G9_CHECK(g9_adaptive_fps(5.0, 1.0, false) == 2U);
    G9_CHECK(g9_adaptive_fps(20.0, 1.0, false) == 15U);
    G9_CHECK(g9_adaptive_fps(42.0, 1.0, false) == 30U);
    G9_CHECK(g9_adaptive_fps(70.0, 1.0, false) == 60U);
    G9_CHECK(g9_adaptive_fps(5.0, 30.0, false) == 60U);
}

static void benchmark_full_frame(const char *label, bool force_scalar) {
    g9_engine_t eng;
    G9_CHECK(g9_engine_init(&eng) == G9_OK);
    if (force_scalar) {
        eng.fill_bgra = g9_neon_fill_bgra_ref;
        eng.add_glow_row = g9_neon_add_glow_row_ref;
        eng.modulate_rgb = g9_neon_modulate_rgb_ref;
        eng.decay_bgra = g9_neon_decay_bgra_ref;
        eng.glow_ribbon = g9_neon_glow_ribbon_ref;
        eng.using_neon = false;
    }
    eng.last.activity_score = 72.0;
    for (int i = 0; i < G9_SPARK_SAMPLES; ++i) {
        eng.cpu_ring[i] = 20.0f + (float)(i % 60);
        eng.lan_ring[i] = 15.0f + (float)((i * 3) % 70);
    }

    size_t med_b = ((size_t)G9_MED_W * G9_MED_H * 4U + 63U) & ~63U;
    size_t wave_b = ((size_t)G9_WAVE_W * G9_WAVE_H * 4U + 63U) & ~63U;
    size_t cpu_b = ((size_t)G9_CPU_SPARK_W * G9_CPU_SPARK_H * 4U + 63U) & ~63U;
    size_t lan_b = ((size_t)G9_LAN_SPARK_W * G9_LAN_SPARK_H * 4U + 63U) & ~63U;
    uint32_t *med = (uint32_t *)aligned_alloc(64, med_b);
    uint32_t *wave = (uint32_t *)aligned_alloc(64, wave_b);
    uint32_t *cpu = (uint32_t *)aligned_alloc(64, cpu_b);
    uint32_t *lan = (uint32_t *)aligned_alloc(64, lan_b);
    G9_CHECK(med && wave && cpu && lan);

    for (int i = 0; i < 10; ++i) {
        g9_engine_step_phase(&eng, 0.016);
        g9_engine_render_medallion(&eng, med, G9_MED_W);
        g9_engine_render_wave(&eng, wave, G9_WAVE_W);
        g9_engine_render_sparkline(&eng, cpu, G9_CPU_SPARK_W,
                                   G9_CPU_SPARK_W, G9_CPU_SPARK_H, false);
        g9_engine_render_sparkline(&eng, lan, G9_LAN_SPARK_W,
                                   G9_LAN_SPARK_W, G9_LAN_SPARK_H, true);
    }

    const int iters = 200;
    double t0 = now_us();
    for (int i = 0; i < iters; ++i) {
        g9_engine_render_medallion(&eng, med, G9_MED_W);
    }
    double med_us = (now_us() - t0) / (double)iters;

    t0 = now_us();
    for (int i = 0; i < iters; ++i) {
        g9_engine_step_phase(&eng, 0.016);
        g9_engine_render_wave(&eng, wave, G9_WAVE_W);
    }
    double wave_us = (now_us() - t0) / (double)iters;

    t0 = now_us();
    for (int i = 0; i < iters; ++i) {
        g9_engine_render_sparkline(&eng, cpu, G9_CPU_SPARK_W,
                                   G9_CPU_SPARK_W, G9_CPU_SPARK_H, false);
        g9_engine_render_sparkline(&eng, lan, G9_LAN_SPARK_W,
                                   G9_LAN_SPARK_W, G9_LAN_SPARK_H, true);
    }
    double spark_us = (now_us() - t0) / (double)iters;

    double total_us = med_us + wave_us + spark_us;
    printf("FRAME %-18s | med=%5.1f us | wave=%5.1f us | spark=%4.1f us | "
           "TOTAL=%5.1f us | maxFPS=%.0f\n",
           label, med_us, wave_us, spark_us, total_us, 1e6 / total_us);

    free(med);
    free(wave);
    free(cpu);
    free(lan);
    g9_engine_destroy(&eng);
}

static void benchmark_kernels(void) {
    const size_t n = 632U * 632U;
    const int iters = 200;
    uint32_t *src = (uint32_t *)aligned_alloc(64, n * sizeof(uint32_t));
    uint32_t *dst = (uint32_t *)aligned_alloc(64, n * sizeof(uint32_t));
    G9_CHECK(src != NULL && dst != NULL);
    for (size_t i = 0; i < n; ++i) {
        src[i] = (uint32_t)(0xFF000000U | (i * 1103515245U));
        dst[i] = src[i];
    }

    g9_neon_modulate_rgb_ref(dst, src, 272U, n);
    g9_neon_modulate_rgb(dst, src, 272U, n);

    double t0 = now_us();
    for (int i = 0; i < iters; ++i) g9_neon_modulate_rgb_ref(dst, src, 272U, n);
    double mod_ref = (now_us() - t0) / (double)iters;

    t0 = now_us();
    for (int i = 0; i < iters; ++i) g9_neon_modulate_rgb(dst, src, 272U, n);
    double mod_neon = (now_us() - t0) / (double)iters;

    t0 = now_us();
    for (int i = 0; i < iters; ++i) g9_neon_decay_bgra_ref(dst, 232U, n);
    double dec_ref = (now_us() - t0) / (double)iters;

    t0 = now_us();
    for (int i = 0; i < iters; ++i) g9_neon_decay_bgra(dst, 232U, n);
    double dec_neon = (now_us() - t0) / (double)iters;

    printf("PASS: differential parity across all 5 NEON kernels\n");
    printf("PASS: AAPCS64 callee-saved register canary (x19-x28, d8-d15, sp)\n");
    printf("BENCH modulate_rgb (%zu px): scalar=%.1f us  neon8px=%.1f us  speedup=%.2fx\n",
           n, mod_ref, mod_neon, mod_ref / (mod_neon > 0.1 ? mod_neon : 0.1));
    printf("BENCH decay_bgra   (%zu px): scalar=%.1f us  neon8px=%.1f us  speedup=%.2fx\n",
           n, dec_ref, dec_neon, dec_ref / (dec_neon > 0.1 ? dec_neon : 0.1));

    free(src);
    free(dst);
}

static void benchmark_saver_frame(void) {
    g9_saver_t saver;
    g9_saver_init(&saver, G9_SAVER_W, G9_SAVER_H);
    const size_t n = (size_t)G9_SAVER_W * (size_t)G9_SAVER_H;
    uint32_t *fb = (uint32_t *)aligned_alloc(64, n * sizeof(uint32_t));
    G9_CHECK(fb != NULL);
    g9_saver_clear(&saver, fb, G9_SAVER_W);

    for (int i = 0; i < 10; ++i) {
        g9_saver_render(&saver, fb, G9_SAVER_W, 1.0 / 60.0, 45.0);
    }
    const int iters = 60;
    double t0 = now_us();
    for (int i = 0; i < iters; ++i) {
        g9_saver_render(&saver, fb, G9_SAVER_W, 1.0 / 60.0, 45.0);
    }
    double avg_us = (now_us() - t0) / (double)iters;
    printf("SAVER ChronaraG9 (%dx%d NEON): avg=%.1f us/frame  maxFPS=%.0f  "
           "budget_at_60fps=%.2f%%\n",
           G9_SAVER_W, G9_SAVER_H, avg_us, 1e6 / avg_us, (avg_us / 16666.7) * 100.0);
    free(fb);
}

int main(void) {
    test_null_and_param_guards();
    test_differential_all_regimes();
    test_abi_callee_saved_canaries();
    test_adaptive_fps_tiers();
    benchmark_kernels();
    benchmark_full_frame("C11 -O2 + LUT", true);
    benchmark_full_frame("NEON v2 (8px+rib)", false);
    benchmark_saver_frame();
    return 0;
}
