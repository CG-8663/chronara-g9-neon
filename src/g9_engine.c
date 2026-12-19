/* C11 telemetry, scalar reference oracles, and AArch64 NEON dirty-rect compositor. */
#include "g9_engine.h"

#include <ifaddrs.h>
#include <mach/mach.h>
#include <mach/mach_host.h>
#include <mach/mach_time.h>
#include <math.h>
#include <net/if.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>
#include <sys/types.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ============================================================================
 * C11 scalar reference oracles (bit-exact parity with g9_neon.S)
 * ============================================================================ */

g9_status_t g9_neon_fill_bgra_ref(uint32_t *dst,
                                  uint32_t color_bgra,
                                  size_t count) {
    if (dst == NULL) {
        return G9_ERR_NULL;
    }
    for (size_t i = 0; i < count; ++i) {
        dst[i] = color_bgra;
    }
    return G9_OK;
}

static inline uint8_t sat_add_u8(uint8_t a, uint8_t b) {
    uint32_t sum = (uint32_t)a + (uint32_t)b;
    return (sum > 255U) ? 255U : (uint8_t)sum;
}

g9_status_t g9_neon_add_glow_row_ref(uint32_t *dst,
                                     const uint32_t *bg,
                                     uint32_t color_bgra,
                                     size_t count) {
    if (dst == NULL || bg == NULL) {
        return G9_ERR_NULL;
    }
    uint32_t c = color_bgra | G9_ALPHA_MASK;
    uint8_t cb = (uint8_t)(c & 0xFFU);
    uint8_t cg = (uint8_t)((c >> 8) & 0xFFU);
    uint8_t cr = (uint8_t)((c >> 16) & 0xFFU);
    uint8_t ca = (uint8_t)((c >> 24) & 0xFFU);
    for (size_t i = 0; i < count; ++i) {
        uint32_t p = bg[i];
        uint8_t b = sat_add_u8((uint8_t)(p & 0xFFU), cb);
        uint8_t g = sat_add_u8((uint8_t)((p >> 8) & 0xFFU), cg);
        uint8_t r = sat_add_u8((uint8_t)((p >> 16) & 0xFFU), cr);
        uint8_t a = sat_add_u8((uint8_t)((p >> 24) & 0xFFU), ca);
        dst[i] = (uint32_t)b | ((uint32_t)g << 8)
               | ((uint32_t)r << 16) | ((uint32_t)a << 24);
    }
    return G9_OK;
}

static inline uint8_t scale_q8_sat(uint8_t v, uint32_t gain_q8) {
    uint32_t prod = ((uint32_t)v * gain_q8) >> 8;
    return (prod > 255U) ? 255U : (uint8_t)prod;
}

g9_status_t g9_neon_modulate_rgb_ref(uint32_t *dst,
                                     const uint32_t *src,
                                     uint32_t gain_q8,
                                     size_t count) {
    if (dst == NULL || src == NULL) {
        return G9_ERR_NULL;
    }
    if (gain_q8 > 511U) {
        return G9_ERR_PARAM;
    }
    for (size_t i = 0; i < count; ++i) {
        uint32_t p = src[i];
        uint8_t b = scale_q8_sat((uint8_t)(p & 0xFFU), gain_q8);
        uint8_t g = scale_q8_sat((uint8_t)((p >> 8) & 0xFFU), gain_q8);
        uint8_t r = scale_q8_sat((uint8_t)((p >> 16) & 0xFFU), gain_q8);
        dst[i] = (uint32_t)b | ((uint32_t)g << 8)
               | ((uint32_t)r << 16) | G9_ALPHA_MASK;
    }
    return G9_OK;
}

g9_status_t g9_neon_decay_bgra_ref(uint32_t *dst,
                                   uint32_t factor_q8,
                                   size_t count) {
    if (dst == NULL) {
        return G9_ERR_NULL;
    }
    if (factor_q8 > 255U) {
        return G9_ERR_PARAM;
    }
    for (size_t i = 0; i < count; ++i) {
        uint32_t p = dst[i];
        uint8_t b = (uint8_t)(((uint32_t)(p & 0xFFU) * factor_q8) >> 8);
        uint8_t g = (uint8_t)(((uint32_t)((p >> 8) & 0xFFU) * factor_q8) >> 8);
        uint8_t r = (uint8_t)(((uint32_t)((p >> 16) & 0xFFU) * factor_q8) >> 8);
        dst[i] = (uint32_t)b | ((uint32_t)g << 8)
               | ((uint32_t)r << 16) | G9_ALPHA_MASK;
    }
    return G9_OK;
}

static inline uint32_t sat_add_pixel(uint32_t p, uint32_t c) {
    uint32_t m = c | G9_ALPHA_MASK;
    uint8_t b = sat_add_u8((uint8_t)(p & 0xFFU), (uint8_t)(m & 0xFFU));
    uint8_t g = sat_add_u8((uint8_t)((p >> 8) & 0xFFU), (uint8_t)((m >> 8) & 0xFFU));
    uint8_t r = sat_add_u8((uint8_t)((p >> 16) & 0xFFU), (uint8_t)((m >> 16) & 0xFFU));
    return (uint32_t)b | ((uint32_t)g << 8) | ((uint32_t)r << 16) | G9_ALPHA_MASK;
}

g9_status_t g9_neon_glow_ribbon_ref(uint32_t *dst,
                                    size_t stride_px,
                                    size_t height,
                                    const int16_t *y_vals,
                                    size_t n_cols,
                                    uint32_t core_bgra,
                                    uint32_t halo_bgra) {
    if (dst == NULL || y_vals == NULL) {
        return G9_ERR_NULL;
    }
    if (height < 3U) {
        return G9_ERR_PARAM;
    }
    for (size_t col = 0; col < n_cols; ++col) {
        int32_t y = (int32_t)y_vals[col];
        if (y < 1 || (size_t)y >= height - 1U) {
            continue;
        }
        size_t x = col * 2U;
        uint32_t *row_m1 = &dst[(size_t)(y - 1) * stride_px + x];
        uint32_t *row_0  = &dst[(size_t)y * stride_px + x];
        uint32_t *row_p1 = &dst[(size_t)(y + 1) * stride_px + x];
        *row_m1 = sat_add_pixel(*row_m1, halo_bgra);
        *row_0  = sat_add_pixel(*row_0,  core_bgra);
        *row_p1 = sat_add_pixel(*row_p1, halo_bgra);
    }
    return G9_OK;
}

/* ============================================================================
 * Monotonic timer & activity-adaptive frame pacing
 * ============================================================================ */

static double now_monotonic_sec(void) {
    static mach_timebase_info_data_t tb = {0, 0};
    if (tb.denom == 0) {
        mach_timebase_info(&tb);
    }
    uint64_t t = mach_absolute_time();
    return ((double)t * (double)tb.numer) / ((double)tb.denom * 1e9);
}

uint32_t g9_adaptive_fps(double cpu_pct, double lan_mbps, bool occluded) {
    if (occluded) {
        return 0U;
    }
    double lan_score = lan_mbps * 2.5;
    if (lan_score > 100.0) {
        lan_score = 100.0;
    }
    double act = (cpu_pct > lan_score) ? cpu_pct : lan_score;
    if (act >= 65.0) {
        return 60U;
    }
    if (act >= 35.0) {
        return 30U;
    }
    if (act >= 12.0) {
        return 15U;
    }
    return 2U;
}

static bool probe_neon_available(void) {
#if defined(__aarch64__)
    int val = 0;
    size_t sz = sizeof(val);
    if (sysctlbyname("hw.optional.AdvSIMD", &val, &sz, NULL, 0) == 0 && val == 1) {
        return true;
    }
    return true;
#else
    return false;
#endif
}

/* ============================================================================
 * Engine lifecycle (holds only 4.3 MB static strip crops, zero full-screen RAM)
 * ============================================================================ */

int g9_engine_init(g9_engine_t *eng) {
    if (eng == NULL) {
        return G9_ERR_NULL;
    }
    memset(eng, 0, sizeof(*eng));

    size_t med_bytes = (size_t)G9_MED_W * (size_t)G9_MED_H * sizeof(uint32_t);
    size_t wave_bytes = (size_t)G9_WAVE_W * (size_t)G9_WAVE_H * sizeof(uint32_t);
    eng->med_base = (uint32_t *)aligned_alloc(64, (med_bytes + 63U) & ~63U);
    eng->wave_base = (uint32_t *)aligned_alloc(64, (wave_bytes + 63U) & ~63U);
    if (eng->med_base == NULL || eng->wave_base == NULL) {
        g9_engine_destroy(eng);
        return G9_ERR_NULL;
    }

    for (size_t i = 0; i < G9_LUT_SIZE; ++i) {
        double rad = ((double)i / (double)G9_LUT_SIZE) * (2.0 * M_PI);
        eng->sin_lut[i] = (int16_t)lrint(sin(rad) * 4096.0);
    }

    if (probe_neon_available()) {
        eng->fill_bgra = g9_neon_fill_bgra;
        eng->add_glow_row = g9_neon_add_glow_row;
        eng->modulate_rgb = g9_neon_modulate_rgb;
        eng->decay_bgra = g9_neon_decay_bgra;
        eng->glow_ribbon = g9_neon_glow_ribbon;
        eng->using_neon = true;
    } else {
        eng->fill_bgra = g9_neon_fill_bgra_ref;
        eng->add_glow_row = g9_neon_add_glow_row_ref;
        eng->modulate_rgb = g9_neon_modulate_rgb_ref;
        eng->decay_bgra = g9_neon_decay_bgra_ref;
        eng->glow_ribbon = g9_neon_glow_ribbon_ref;
        eng->using_neon = false;
    }

    eng->fill_bgra(eng->med_base, 0xFF070B14U, (size_t)G9_MED_W * (size_t)G9_MED_H);
    eng->fill_bgra(eng->wave_base, 0xFF070B14U, (size_t)G9_WAVE_W * (size_t)G9_WAVE_H);

    uint64_t mem_bytes = 0;
    size_t msz = sizeof(mem_bytes);
    if (sysctlbyname("hw.memsize", &mem_bytes, &msz, NULL, 0) == 0 && mem_bytes > 0) {
        eng->last.mem_total_gb = (double)mem_bytes / (1024.0 * 1024.0 * 1024.0);
    } else {
        eng->last.mem_total_gb = 96.0;
    }

    eng->prev_sample_ts = now_monotonic_sec();
    eng->last.target_fps = 2U;
    eng->last.interval_ms = 500U;
    return G9_OK;
}

void g9_engine_destroy(g9_engine_t *eng) {
    if (eng == NULL) {
        return;
    }
    free(eng->med_base);
    free(eng->wave_base);
    eng->med_base = NULL;
    eng->wave_base = NULL;
}

int g9_engine_set_med_base(g9_engine_t *eng, const uint32_t *bgra, size_t stride_px) {
    if (eng == NULL || bgra == NULL || eng->med_base == NULL) {
        return G9_ERR_NULL;
    }
    if (stride_px < (size_t)G9_MED_W) {
        return G9_ERR_PARAM;
    }
    for (int32_t y = 0; y < G9_MED_H; ++y) {
        memcpy(&eng->med_base[(size_t)y * (size_t)G9_MED_W],
               &bgra[(size_t)y * stride_px],
               (size_t)G9_MED_W * sizeof(uint32_t));
    }
    return G9_OK;
}

int g9_engine_set_wave_base(g9_engine_t *eng, const uint32_t *bgra, size_t stride_px) {
    if (eng == NULL || bgra == NULL || eng->wave_base == NULL) {
        return G9_ERR_NULL;
    }
    if (stride_px < (size_t)G9_WAVE_W) {
        return G9_ERR_PARAM;
    }
    for (int32_t y = 0; y < G9_WAVE_H; ++y) {
        memcpy(&eng->wave_base[(size_t)y * (size_t)G9_WAVE_W],
               &bgra[(size_t)y * stride_px],
               (size_t)G9_WAVE_W * sizeof(uint32_t));
    }
    return G9_OK;
}

/* ============================================================================
 * Direct Mach/BSD kernel telemetry (zero subprocesses)
 * ============================================================================ */

static void read_cpu_counters(uint64_t *out_total, uint64_t *out_idle) {
    natural_t num_cpus = 0;
    processor_info_array_t info = NULL;
    mach_msg_type_number_t info_cnt = 0;
    *out_total = 0;
    *out_idle = 0;
    kern_return_t kr = host_processor_info(
        mach_host_self(), PROCESSOR_CPU_LOAD_INFO, &num_cpus, &info, &info_cnt);
    if (kr != KERN_SUCCESS || info == NULL) {
        return;
    }
    uint64_t total = 0;
    uint64_t idle = 0;
    for (natural_t i = 0; i < num_cpus; ++i) {
        uint64_t base = (uint64_t)i * CPU_STATE_MAX;
        uint64_t u = (uint64_t)info[base + CPU_STATE_USER];
        uint64_t s = (uint64_t)info[base + CPU_STATE_SYSTEM];
        uint64_t n = (uint64_t)info[base + CPU_STATE_NICE];
        uint64_t id = (uint64_t)info[base + CPU_STATE_IDLE];
        total += u + s + n + id;
        idle += id;
    }
    vm_deallocate(mach_task_self(), (vm_address_t)info,
                  (vm_size_t)info_cnt * sizeof(integer_t));
    *out_total = total;
    *out_idle = idle;
}

static double read_mem_used_gb(void) {
    vm_statistics64_data_t vm;
    mach_msg_type_number_t cnt = HOST_VM_INFO64_COUNT;
    if (host_statistics64(mach_host_self(), HOST_VM_INFO64,
                          (host_info64_t)&vm, &cnt) != KERN_SUCCESS) {
        return 0.0;
    }
    vm_size_t page_sz = 16384;
    host_page_size(mach_host_self(), &page_sz);
    uint64_t used = (uint64_t)vm.active_count + (uint64_t)vm.wire_count
                  + (uint64_t)vm.compressor_page_count;
    return ((double)used * (double)page_sz) / (1024.0 * 1024.0 * 1024.0);
}

static void read_lan_bytes(uint64_t *out_rx, uint64_t *out_tx) {
    struct ifaddrs *ifap = NULL;
    *out_rx = 0;
    *out_tx = 0;
    if (getifaddrs(&ifap) != 0 || ifap == NULL) {
        return;
    }
    for (struct ifaddrs *ifa = ifap; ifa != NULL; ifa = ifa->ifa_next) {
        if (ifa->ifa_name == NULL || ifa->ifa_data == NULL || ifa->ifa_addr == NULL) {
            continue;
        }
        if (ifa->ifa_addr->sa_family != AF_LINK) {
            continue;
        }
        if (strncmp(ifa->ifa_name, "en", 2) != 0) {
            continue;
        }
        const struct if_data *ifd = (const struct if_data *)ifa->ifa_data;
        *out_rx += (uint64_t)ifd->ifi_ibytes;
        *out_tx += (uint64_t)ifd->ifi_obytes;
    }
    freeifaddrs(ifap);
}

void g9_engine_sample_telemetry(g9_engine_t *eng, bool occluded) {
    if (eng == NULL) {
        return;
    }
    double now = now_monotonic_sec();
    double dt = now - eng->prev_sample_ts;
    if (dt < 0.05) {
        dt = 0.05;
    }

    uint64_t cpu_total = 0;
    uint64_t cpu_idle = 0;
    read_cpu_counters(&cpu_total, &cpu_idle);
    if (eng->prev_cpu_total > 0 && cpu_total > eng->prev_cpu_total) {
        uint64_t d_tot = cpu_total - eng->prev_cpu_total;
        uint64_t d_idle = (cpu_idle >= eng->prev_cpu_idle)
                        ? (cpu_idle - eng->prev_cpu_idle) : 0;
        double busy = (d_tot > d_idle)
                    ? (double)(d_tot - d_idle) / (double)d_tot * 100.0 : 0.0;
        eng->last.cpu_pct = busy;
    }
    eng->prev_cpu_total = cpu_total;
    eng->prev_cpu_idle = cpu_idle;

    eng->last.mem_used_gb = read_mem_used_gb();

    uint64_t rx = 0;
    uint64_t tx = 0;
    read_lan_bytes(&rx, &tx);
    if (eng->prev_lan_rx > 0 && rx >= eng->prev_lan_rx && tx >= eng->prev_lan_tx) {
        eng->last.lan_rx_mbps = (double)(rx - eng->prev_lan_rx) / (dt * 1e6);
        eng->last.lan_tx_mbps = (double)(tx - eng->prev_lan_tx) / (dt * 1e6);
    }
    eng->prev_lan_rx = rx;
    eng->prev_lan_tx = tx;
    eng->prev_sample_ts = now;

    double lan_total = eng->last.lan_rx_mbps + eng->last.lan_tx_mbps;
    double lan_score = lan_total * 2.5;
    if (lan_score > 100.0) {
        lan_score = 100.0;
    }
    eng->last.activity_score = (eng->last.cpu_pct > lan_score)
                             ? eng->last.cpu_pct : lan_score;
    eng->last.target_fps = g9_adaptive_fps(eng->last.cpu_pct, lan_total, occluded);
    eng->last.interval_ms = (eng->last.target_fps > 0U)
                          ? (1000U / eng->last.target_fps) : 0U;

    eng->cpu_ring[eng->ring_head] = (float)eng->last.cpu_pct;
    eng->lan_ring[eng->ring_head] = (float)lan_score;
    eng->ring_head = (eng->ring_head + 1U) % G9_SPARK_SAMPLES;
}

/* ============================================================================
 * Direct-to-IOSurface NEON Dirty-Rect Renderers (Zero libm in hot loops)
 * ============================================================================ */

void g9_engine_step_phase(g9_engine_t *eng, double dt_sec) {
    if (eng == NULL) {
        return;
    }
    double speed = 1.4 + (eng->last.activity_score / 100.0) * 5.0;
    eng->wave_phase += dt_sec * speed;
    eng->glow_phase += dt_sec * (1.2 + (eng->last.activity_score / 100.0) * 2.4);
}

void g9_engine_render_medallion(g9_engine_t *eng, uint32_t *dst, size_t dst_stride_px) {
    if (eng == NULL || dst == NULL || eng->med_base == NULL) {
        return;
    }
    double act = eng->last.activity_score / 100.0;
    double pulse = sin(eng->glow_phase) * (10.0 + act * 22.0);
    uint32_t gain_q8 = (uint32_t)(256.0 + pulse);
    if (gain_q8 < 224U) {
        gain_q8 = 224U;
    }
    if (gain_q8 > 312U) {
        gain_q8 = 312U;
    }
    for (int32_t y = 0; y < G9_MED_H; ++y) {
        eng->modulate_rgb(&dst[(size_t)y * dst_stride_px],
                          &eng->med_base[(size_t)y * (size_t)G9_MED_W],
                          gain_q8,
                          (size_t)G9_MED_W);
    }
}

void g9_engine_render_wave(g9_engine_t *eng, uint32_t *dst, size_t dst_stride_px) {
    if (eng == NULL || dst == NULL) {
        return;
    }
    /* Clean obsidian-navy base via NEON fill (no frozen static wave ghosting). */
    for (int32_t y = 0; y < G9_WAVE_H; ++y) {
        eng->fill_bgra(&dst[(size_t)y * dst_stride_px], 0xFF070B14U, (size_t)G9_WAVE_W);
    }

    /* Fixed-point Q16 phase increments across 1024-entry Q12 sine LUT (zero sin/cos). */
    const double lut_scale = (double)G9_LUT_SIZE / (2.0 * M_PI);
    const uint32_t p1_base = (uint32_t)((int64_t)(eng->wave_phase * lut_scale * 65536.0));
    const uint32_t p2_base = (uint32_t)((int64_t)(-eng->wave_phase * 1.4 * lut_scale * 65536.0));
    const uint32_t p3_base = (uint32_t)((int64_t)((-eng->wave_phase * 1.25 + M_PI * 0.5)
                                                  * lut_scale * 65536.0));
    const uint32_t step1 = (uint32_t)((4.32 * (double)G9_LUT_SIZE
                                       / (double)G9_WAVE_COLS) * 65536.0);
    const uint32_t step2 = step1 * 2U;
    const uint32_t step3 = (step1 * 3U) / 2U;

    double act = eng->last.activity_score / 100.0;
    int32_t amp_g = (int32_t)(12.0 + act * 18.0);
    int32_t amp_g2 = (int32_t)((12.0 + act * 18.0) * 0.30);
    int32_t amp_c = (int32_t)(10.0 + act * 14.0);

    uint32_t a1 = p1_base;
    uint32_t a2 = p2_base;
    uint32_t a3 = p3_base;
    const int16_t *lut = eng->sin_lut;
    for (size_t col = 0; col < G9_WAVE_COLS; ++col) {
        int32_t s1 = lut[(a1 >> 16) & G9_LUT_MASK];
        int32_t s2 = lut[(a2 >> 16) & G9_LUT_MASK];
        int32_t s3 = lut[(a3 >> 16) & G9_LUT_MASK];
        eng->y_gold[col] = (int16_t)(34 + ((s1 * amp_g + s2 * amp_g2) >> 12));
        eng->y_cyan[col] = (int16_t)(42 + ((s3 * amp_c) >> 12));
        a1 += step1;
        a2 += step2;
        a3 += step3;
    }

    /* Two batched AArch64 NEON ribbon passes instead of 17,920 per-pixel calls. */
    eng->glow_ribbon(dst, dst_stride_px, G9_WAVE_H,
                     eng->y_gold, G9_WAVE_COLS, 0xFFD4982AU, 0xFF4A320EU);
    eng->glow_ribbon(dst, dst_stride_px, G9_WAVE_H,
                     eng->y_cyan, G9_WAVE_COLS, 0xFF1AA4BEU, 0xFF0A3A48U);
}

void g9_engine_render_sparkline(g9_engine_t *eng,
                                uint32_t *dst,
                                size_t dst_stride_px,
                                int32_t box_w,
                                int32_t box_h,
                                bool is_lan) {
    if (eng == NULL || dst == NULL || box_w <= 0 || box_h <= 6) {
        return;
    }
    const float *ring = is_lan ? eng->lan_ring : eng->cpu_ring;
    /* BGRA8888: deep obsidian-navy card matching static panels (R=11,G=17,B=30). */
    uint32_t bg_bgra = 0xFF0B111EU;
    uint32_t border_bgra = 0xFF243450U;
    /* BGRA8888: Chronara Gold for 10G LAN, Chronara Cyan for CPU %. */
    uint32_t bar_glow = is_lan ? 0xFFC89028U : 0xFF1898B8U;

    eng->fill_bgra(&dst[0], border_bgra, (size_t)box_w);
    for (int32_t y = 1; y < box_h - 1; ++y) {
        uint32_t *row = &dst[(size_t)y * dst_stride_px];
        eng->fill_bgra(row, bg_bgra, (size_t)box_w);
        row[0] = border_bgra;
        row[box_w - 1] = border_bgra;
    }
    eng->fill_bgra(&dst[(size_t)(box_h - 1) * dst_stride_px], border_bgra, (size_t)box_w);

    int32_t col_step = (box_w - 8) / G9_SPARK_SAMPLES;
    if (col_step < 2) {
        col_step = 2;
    }
    for (size_t s = 0; s < G9_SPARK_SAMPLES; ++s) {
        size_t idx = (eng->ring_head + s) % G9_SPARK_SAMPLES;
        float v = ring[idx];
        if (v < 3.0f) {
            v = 3.0f;
        }
        if (v > 100.0f) {
            v = 100.0f;
        }
        int32_t bar_h = (int32_t)((v / 100.0f) * (float)(box_h - 8));
        int32_t sx = 4 + (int32_t)s * col_step;
        if (sx + col_step > box_w - 4) {
            break;
        }
        int32_t y_start = box_h - 4 - bar_h;
        for (int32_t y = y_start; y < box_h - 4; ++y) {
            uint32_t *row = &dst[(size_t)y * dst_stride_px + (size_t)sx];
            eng->add_glow_row(row, row, bar_glow, (size_t)(col_step - 1));
        }
    }
}
