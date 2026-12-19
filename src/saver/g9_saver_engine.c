/* C11 + AArch64 NEON 60 FPS deep-space 432Hz orbital horizon screen saver engine. */
#include "g9_saver_engine.h"

#include <mach/mach_time.h>
#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static double saver_now_us(void) {
    static mach_timebase_info_data_t tb = {0, 0};
    if (tb.denom == 0) {
        mach_timebase_info(&tb);
    }
    uint64_t t = mach_absolute_time();
    return ((double)t * (double)tb.numer) / ((double)tb.denom * 1e3);
}

static uint32_t xorshift32(uint32_t *state) {
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static float rand_unit(uint32_t *state) {
    return (float)(xorshift32(state) & 0x00FFFFFFU) / 16777216.0f;
}

static void respawn_star(g9_saver_t *s, g9_star_t *st, bool random_z) {
    static const uint32_t palette[4] = {
        0xFFE8C882U, /* Warm Chronara gold (BGRA: B=82,G=C8,R=E8) */
        0xFF22D3EEU, /* Electric cyan      (BGRA: B=EE,G=D3,R=22) */
        0xFFF8E8C8U, /* Starlight white-gold */
        0xFF38A5E0U  /* Deep orbital sky */
    };
    st->x = (rand_unit(&s->rng_state) * 2.0f - 1.0f) * 3.4f;
    st->y = (rand_unit(&s->rng_state) * 2.0f - 1.0f) * 1.15f;
    st->z = random_z ? (0.15f + rand_unit(&s->rng_state) * 2.85f) : 3.0f;
    st->color = palette[xorshift32(&s->rng_state) & 3U];
}

void g9_saver_init(g9_saver_t *s, int32_t width, int32_t height) {
    if (s == NULL) {
        return;
    }
    memset(s, 0, sizeof(*s));
    s->width = (width > 0 && width <= G9_SAVER_W) ? width : G9_SAVER_W;
    s->height = (height > 0 && height <= G9_SAVER_H) ? height : G9_SAVER_H;
    s->rng_state = 0x43208663U;

    for (size_t i = 0; i < G9_SAVER_LUT_SIZE; ++i) {
        double rad = ((double)i / (double)G9_SAVER_LUT_SIZE) * (2.0 * M_PI);
        s->sin_lut[i] = (int16_t)lrint(sin(rad) * 4096.0);
    }

#if defined(__aarch64__)
    s->fill_bgra = g9_neon_fill_bgra;
    s->add_glow_row = g9_neon_add_glow_row;
    s->decay_bgra = g9_neon_decay_bgra;
    s->glow_ribbon = g9_neon_glow_ribbon;
#else
    s->fill_bgra = g9_neon_fill_bgra_ref;
    s->add_glow_row = g9_neon_add_glow_row_ref;
    s->decay_bgra = g9_neon_decay_bgra_ref;
    s->glow_ribbon = g9_neon_glow_ribbon_ref;
#endif

    for (size_t i = 0; i < G9_SAVER_STARS; ++i) {
        respawn_star(s, &s->stars[i], true);
    }

    for (size_t i = 0; i < G9_SAVER_ORBITS; ++i) {
        float frac = (float)i / (float)G9_SAVER_ORBITS;
        s->orbiters[i].radius_x = 190.0f + frac * 620.0f;
        s->orbiters[i].radius_y = 85.0f + frac * 225.0f;
        s->orbiters[i].angle = frac * (float)(2.0 * M_PI);
        s->orbiters[i].speed = ((i & 1U) ? 1.0f : -1.0f) * (0.32f + (1.0f - frac) * 0.68f);
        if ((i % 3U) == 0U) {
            s->orbiters[i].core = 0xFF28D8F0U;
            s->orbiters[i].halo = 0xFF0A4858U;
        } else if ((i % 3U) == 1U) {
            s->orbiters[i].core = 0xFFF2BE48U;
            s->orbiters[i].halo = 0xFF523810U;
        } else {
            s->orbiters[i].core = 0xFF9078F8U;
            s->orbiters[i].halo = 0xFF281E52U;
        }
    }
}

void g9_saver_clear(g9_saver_t *s, uint32_t *dst, size_t stride_px) {
    if (s == NULL || dst == NULL) {
        return;
    }
    for (int32_t y = 0; y < s->height; ++y) {
        s->fill_bgra(&dst[(size_t)y * stride_px], 0xFF050408U, (size_t)s->width);
    }
}

static inline void plot_glow_disc(g9_saver_t *s,
                                  uint32_t *dst,
                                  size_t stride_px,
                                  int32_t cx,
                                  int32_t cy,
                                  int32_t radius,
                                  uint32_t core,
                                  uint32_t halo) {
    if (cx < radius + 1 || cx >= s->width - radius - 1
        || cy < radius + 1 || cy >= s->height - radius - 1) {
        return;
    }
    for (int32_t dy = -radius; dy <= radius; ++dy) {
        int32_t span = radius - (dy < 0 ? -dy : dy);
        if (span < 0) {
            continue;
        }
        uint32_t *row = &dst[(size_t)(cy + dy) * stride_px + (size_t)(cx - span)];
        s->add_glow_row(row, row, (dy == 0) ? core : halo, (size_t)(span * 2 + 1));
    }
}

static void render_starfield(g9_saver_t *s,
                             uint32_t *dst,
                             size_t stride_px,
                             double dt_sec,
                             double warp_speed) {
    float cx = (float)s->width * 0.5f + (float)sin(s->time_sec * 0.19) * 140.0f;
    float cy = (float)s->height * 0.5f + (float)cos(s->time_sec * 0.13) * 38.0f;
    float fov = (float)s->height * 0.85f;

    for (size_t i = 0; i < G9_SAVER_STARS; ++i) {
        g9_star_t *st = &s->stars[i];
        st->z -= (float)(dt_sec * warp_speed);
        if (st->z <= 0.12f) {
            respawn_star(s, st, false);
        }
        float inv_z = fov / st->z;
        int32_t sx = (int32_t)(cx + st->x * inv_z);
        int32_t sy = (int32_t)(cy + st->y * inv_z);
        if (sx < 2 || sx >= s->width - 3 || sy < 2 || sy >= s->height - 3) {
            respawn_star(s, st, false);
            continue;
        }
        int32_t rad = (st->z < 0.75f) ? 2 : 1;
        uint32_t dim = (st->color >> 2) & 0x003F3F3FU;
        plot_glow_disc(s, dst, stride_px, sx, sy, rad, st->color, dim | G9_ALPHA_MASK);
    }
}

static void render_orbiters(g9_saver_t *s,
                            uint32_t *dst,
                            size_t stride_px,
                            double dt_sec,
                            double act_scale) {
    float cx = (float)s->width * 0.5f + (float)sin(s->time_sec * 0.17) * 90.0f;
    float cy = (float)s->height * 0.5f + (float)cos(s->time_sec * 0.11) * 26.0f;
    float tilt = (float)sin(s->time_sec * 0.23) * 0.22f;
    float ct = cosf(tilt);
    float st = sinf(tilt);

    for (size_t i = 0; i < G9_SAVER_ORBITS; ++i) {
        g9_orbiter_t *ob = &s->orbiters[i];
        ob->angle += (float)(dt_sec * (double)ob->speed * (1.0 + act_scale * 0.9));
        float ox = cosf(ob->angle) * ob->radius_x;
        float oy = sinf(ob->angle) * ob->radius_y;
        int32_t px = (int32_t)(cx + ox * ct - oy * st);
        int32_t py = (int32_t)(cy + ox * st + oy * ct);
        plot_glow_disc(s, dst, stride_px, px, py, 3, ob->core, ob->halo);
    }
}

static void render_harmonic_ribbons(g9_saver_t *s,
                                    uint32_t *dst,
                                    size_t stride_px,
                                    double act_scale) {
    const size_t n_cols = (size_t)(s->width / 2);
    const double lut_scale = (double)G9_SAVER_LUT_SIZE / (2.0 * M_PI);
    const double t = s->time_sec;

    const uint32_t p0 = (uint32_t)((int64_t)(t * 1.15 * lut_scale * 65536.0));
    const uint32_t p1 = (uint32_t)((int64_t)(-t * 1.65 * lut_scale * 65536.0));
    const uint32_t p2 = (uint32_t)((int64_t)(t * 0.85 * lut_scale * 65536.0));
    const uint32_t step = (uint32_t)((4.32 * (double)G9_SAVER_LUT_SIZE
                                      / (double)n_cols) * 65536.0);

    int32_t mid_y = s->height / 2;
    int32_t amp0 = (int32_t)(72.0 + act_scale * 55.0);
    int32_t amp1 = (int32_t)(52.0 + act_scale * 42.0);
    int32_t amp2 = (int32_t)(38.0 + act_scale * 34.0);

    uint32_t a0 = p0;
    uint32_t a1 = p1;
    uint32_t a2 = p2;
    const int16_t *lut = s->sin_lut;
    for (size_t c = 0; c < n_cols; ++c) {
        int32_t s0 = lut[(a0 >> 16) & G9_SAVER_LUT_MASK];
        int32_t s1 = lut[(a1 >> 16) & G9_SAVER_LUT_MASK];
        int32_t s2 = lut[(a2 >> 16) & G9_SAVER_LUT_MASK];
        s->ribbon_y[0][c] = (int16_t)(mid_y + ((s0 * amp0 + s1 * (amp0 / 3)) >> 12));
        s->ribbon_y[1][c] = (int16_t)(mid_y + ((s1 * amp1 - s2 * (amp1 / 2)) >> 12));
        s->ribbon_y[2][c] = (int16_t)(mid_y + ((s2 * amp2 + s0 * (amp2 / 2)) >> 12));
        a0 += step;
        a1 += (step * 3U) / 2U;
        a2 += step * 2U;
    }

    /* Three batched AArch64 NEON ribbon passes: Chronara Gold, Electric Cyan, Nebula Violet */
    s->glow_ribbon(dst, stride_px, (size_t)s->height,
                   s->ribbon_y[0], n_cols, 0xFF9A6E1CU, 0xFF342208U);
    s->glow_ribbon(dst, stride_px, (size_t)s->height,
                   s->ribbon_y[1], n_cols, 0xFF10849CU, 0xFF062C36U);
    s->glow_ribbon(dst, stride_px, (size_t)s->height,
                   s->ribbon_y[2], n_cols, 0xFF563288U, 0xFF1C1030U);
}

void g9_saver_render(g9_saver_t *s,
                     uint32_t *dst,
                     size_t stride_px,
                     double dt_sec,
                     double activity_pct) {
    if (s == NULL || dst == NULL) {
        return;
    }
    double t0 = saver_now_us();
    s->time_sec += dt_sec;

    double act = activity_pct / 100.0;
    if (act < 0.0) act = 0.0;
    if (act > 1.0) act = 1.0;

    /* 1. Full-frame AArch64 NEON 8px phosphor trail decay (factor_q8 = 232 -> 90.6%) */
    for (int32_t y = 0; y < s->height; ++y) {
        s->decay_bgra(&dst[(size_t)y * stride_px], 232U, (size_t)s->width);
    }

    /* 2. 3D Warp Starfield + Orbital Telemetry Satellites + 432Hz Harmonic Ribbons */
    render_starfield(s, dst, stride_px, dt_sec, 0.55 + act * 0.95);
    render_orbiters(s, dst, stride_px, dt_sec, act);
    render_harmonic_ribbons(s, dst, stride_px, act);

    s->frame_us = (uint32_t)(saver_now_us() - t0);
}
