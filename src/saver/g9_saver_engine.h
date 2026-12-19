/* C11 + AArch64 NEON 60 FPS ultra-wide screen saver engine (Chronara G9 Horizon). */
#ifndef G9_SAVER_ENGINE_H
#define G9_SAVER_ENGINE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "g9_neon_abi.h"

#define G9_SAVER_W        2560
#define G9_SAVER_H        720
#define G9_SAVER_COLS     (G9_SAVER_W / 2)
#define G9_SAVER_STARS    420
#define G9_SAVER_ORBITS   14
#define G9_SAVER_LUT_SIZE 1024U
#define G9_SAVER_LUT_MASK (G9_SAVER_LUT_SIZE - 1U)

typedef struct {
    float    x;
    float    y;
    float    z;
    uint32_t color;
} g9_star_t;

typedef struct {
    float    radius_x;
    float    radius_y;
    float    angle;
    float    speed;
    uint32_t core;
    uint32_t halo;
} g9_orbiter_t;

typedef struct {
    int32_t      width;
    int32_t      height;
    double       time_sec;
    uint32_t     rng_state;
    uint32_t     frame_us;
    int16_t      sin_lut[G9_SAVER_LUT_SIZE];
    int16_t      ribbon_y[3][G9_SAVER_COLS];
    g9_star_t    stars[G9_SAVER_STARS];
    g9_orbiter_t orbiters[G9_SAVER_ORBITS];

    /* Runtime dispatch pointers (AArch64 NEON or C11 scalar fallback) */
    g9_status_t (*fill_bgra)(uint32_t *, uint32_t, size_t);
    g9_status_t (*add_glow_row)(uint32_t *, const uint32_t *, uint32_t, size_t);
    g9_status_t (*decay_bgra)(uint32_t *, uint32_t, size_t);
    g9_status_t (*glow_ribbon)(uint32_t *, size_t, size_t,
                               const int16_t *, size_t, uint32_t, uint32_t);
} g9_saver_t;

void g9_saver_init(g9_saver_t *s, int32_t width, int32_t height);
void g9_saver_clear(g9_saver_t *s, uint32_t *dst, size_t stride_px);
void g9_saver_render(g9_saver_t *s,
                     uint32_t *dst,
                     size_t stride_px,
                     double dt_sec,
                     double activity_pct);

#endif /* G9_SAVER_ENGINE_H */
