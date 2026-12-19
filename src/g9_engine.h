/* C11 telemetry + activity-adaptive NEON dirty-rect compositor for Odyssey G91F. */
#ifndef G9_ENGINE_H
#define G9_ENGINE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "g9_neon_abi.h"

#define G9_FRAME_W        5120
#define G9_FRAME_H        1440
#define G9_SPARK_SAMPLES  160
#define G9_LUT_BITS       10
#define G9_LUT_SIZE       (1U << G9_LUT_BITS)
#define G9_LUT_MASK       (G9_LUT_SIZE - 1U)

/* Exact top-down coordinates of the 4 animated NEON dirty rects (zero panel overlap). */
#define G9_MED_X          (2560 - 316)
#define G9_MED_Y          (575 - 316)
#define G9_MED_W          632
#define G9_MED_H          632

#define G9_WAVE_X         0
#define G9_WAVE_Y         1364
#define G9_WAVE_W         5120
#define G9_WAVE_H         76
#define G9_WAVE_COLS      (G9_WAVE_W / 2)

#define G9_CPU_SPARK_X    110
#define G9_CPU_SPARK_Y    1314
#define G9_CPU_SPARK_W    1470
#define G9_CPU_SPARK_H    42

#define G9_LAN_SPARK_X    3540
#define G9_LAN_SPARK_Y    1314
#define G9_LAN_SPARK_W    1470
#define G9_LAN_SPARK_H    42

typedef struct {
    double   cpu_pct;
    double   mem_used_gb;
    double   mem_total_gb;
    double   lan_rx_mbps;
    double   lan_tx_mbps;
    double   activity_score;
    uint32_t target_fps;
    uint32_t interval_ms;
    uint32_t frame_us;
} g9_telemetry_t;

typedef struct {
    uint32_t *med_base;     /* Static 632x632 medallion crop (1.60 MB) */
    uint32_t *wave_base;    /* Static 5120x132 wave strip crop (2.70 MB) */

    /* Q12 fixed-point sine LUT + L1-resident wave column scratch arrays */
    int16_t   sin_lut[G9_LUT_SIZE];
    int16_t   y_gold[G9_WAVE_COLS];
    int16_t   y_cyan[G9_WAVE_COLS];

    /* Kernel telemetry previous counters */
    uint64_t  prev_cpu_total;
    uint64_t  prev_cpu_idle;
    uint64_t  prev_lan_rx;
    uint64_t  prev_lan_tx;
    double    prev_sample_ts;

    /* Sparkline ring buffers (0.0 .. 100.0) */
    float     cpu_ring[G9_SPARK_SAMPLES];
    float     lan_ring[G9_SPARK_SAMPLES];
    size_t    ring_head;

    /* Animation state */
    double    wave_phase;
    double    glow_phase;
    g9_telemetry_t last;

    /* Dispatch table pointers (AArch64 NEON or C11 scalar fallback) */
    g9_status_t (*fill_bgra)(uint32_t *, uint32_t, size_t);
    g9_status_t (*add_glow_row)(uint32_t *, const uint32_t *, uint32_t, size_t);
    g9_status_t (*modulate_rgb)(uint32_t *, const uint32_t *, uint32_t, size_t);
    g9_status_t (*decay_bgra)(uint32_t *, uint32_t, size_t);
    g9_status_t (*glow_ribbon)(uint32_t *, size_t, size_t,
                               const int16_t *, size_t, uint32_t, uint32_t);
    bool        using_neon;
} g9_engine_t;

/* Pure activity-to-frame-pacing function (deterministic & unit-tested). */
uint32_t g9_adaptive_fps(double cpu_pct, double lan_mbps, bool occluded);

/* Engine lifecycle. */
int  g9_engine_init(g9_engine_t *eng);
void g9_engine_destroy(g9_engine_t *eng);

/* Load static BGRA8888 crops for medallion & wave strips (stride in pixels). */
int  g9_engine_set_med_base(g9_engine_t *eng, const uint32_t *bgra, size_t stride_px);
int  g9_engine_set_wave_base(g9_engine_t *eng, const uint32_t *bgra, size_t stride_px);

/* Sample Mach/BSD kernel CPU, RAM, and 10G LAN counters (zero subprocesses). */
void g9_engine_sample_telemetry(g9_engine_t *eng, bool occluded);

/* Advance animation phase and render directly into IOSurface-backed dirty rects. */
void g9_engine_step_phase(g9_engine_t *eng, double dt_sec);
void g9_engine_render_medallion(g9_engine_t *eng, uint32_t *dst, size_t dst_stride_px);
void g9_engine_render_wave(g9_engine_t *eng, uint32_t *dst, size_t dst_stride_px);
void g9_engine_render_sparkline(g9_engine_t *eng,
                                uint32_t *dst,
                                size_t dst_stride_px,
                                int32_t box_w,
                                int32_t box_h,
                                bool is_lan);

#endif /* G9_ENGINE_H */
