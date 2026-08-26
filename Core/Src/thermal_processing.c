/**
  * @file  thermal_processing.c
  * @brief Temperature -> image conversion and interpolation.
  */

#include "thermal_processing.h"

#include <string.h>
#include <stdint.h>

/* -------------------------------------------------------------------------
 * Colormap
 * ----------------------------------------------------------------------- */

/* 256-entry lookup: normalized temperature (0=range_min, 1=range_max) -> RGB565. */
static uint16_t s_colormap[256];
static uint8_t  s_initialized = 0;

/* Palette control points. Each entry is a normalized position and an RGB colour.
   It produces the classic "thermal" look: cold = blue, hot = red. */
typedef struct { float pos; uint8_t r, g, b; } palette_stop_t;

static const palette_stop_t s_stops[] = {
    { 0.00f,   0,   0,  60 },
    { 0.20f,   0,   0, 255 },
    { 0.40f,   0, 255, 255 },
    { 0.60f,   0, 255,   0 },
    { 0.80f, 255, 255,   0 },
    { 1.00f, 255,   0,   0 }
};

#define PALETTE_STOP_COUNT  (sizeof(s_stops)/sizeof(s_stops[0]))

/* Interpolate the palette at normalized position p in [0,1]. */
static void palette_sample(float p, uint8_t *r, uint8_t *g, uint8_t *b)
{
    if (p <= s_stops[0].pos) {
        *r = s_stops[0].r; *g = s_stops[0].g; *b = s_stops[0].b;
        return;
    }
    for (size_t i = 0; i + 1 < PALETTE_STOP_COUNT; i++) {
        if (p <= s_stops[i + 1].pos) {
            float t0 = s_stops[i].pos;
            float t1 = s_stops[i + 1].pos;
            float t  = (t1 > t0) ? (p - t0) / (t1 - t0) : 0.0f;
            if (t < 0.0f) t = 0.0f;
            if (t > 1.0f) t = 1.0f;
            *r = (uint8_t)(s_stops[i].r + t * (int)(s_stops[i + 1].r - s_stops[i].r));
            *g = (uint8_t)(s_stops[i].g + t * (int)(s_stops[i + 1].g - s_stops[i].g));
            *b = (uint8_t)(s_stops[i].b + t * (int)(s_stops[i + 1].b - s_stops[i].b));
            return;
        }
    }
    *r = s_stops[PALETTE_STOP_COUNT - 1].r;
    *g = s_stops[PALETTE_STOP_COUNT - 1].g;
    *b = s_stops[PALETTE_STOP_COUNT - 1].b;
}

static uint16_t rgb_to_rgb565(uint8_t r, uint8_t g, uint8_t b)
{
    uint16_t out = (uint16_t)((r >> 3) << 11) | (uint16_t)((g >> 2) << 5) | (uint16_t)(b >> 3);
    return out;
}

void thermal_processing_init(void)
{
    for (int i = 0; i < 256; i++) {
        uint8_t r, g, b;
        palette_sample((float)i / 255.0f, &r, &g, &b);
        s_colormap[i] = rgb_to_rgb565(r, g, b);
    }
    s_initialized = 1;
}

uint16_t thermal_temp_to_color(float t, float tmin, float tmax)
{
    if (!s_initialized) {
        thermal_processing_init();
    }

    float span = tmax - tmin;
    float v;
    if (span <= 0.0001f) {
        v = 0.5f;                 /* degenerate range: middle colour */
    } else {
        v = (t - tmin) / span;
    }

    if (v < 0.0f) v = 0.0f;
    if (v > 1.0f) v = 1.0f;

    int idx = (int)(v * 255.0f + 0.5f);
    if (idx < 0) idx = 0;
    if (idx > 255) idx = 255;

    return s_colormap[idx];
}

/* -------------------------------------------------------------------------
 * Bilinear interpolation
 * ----------------------------------------------------------------------- */

void thermal_render_rgb565(const float *temps, float range_min, float range_max,
                           uint8_t *out_rgb, int out_w, int out_h)
{
    if (temps == NULL || out_rgb == NULL || out_w <= 0 || out_h <= 0) {
        return;
    }

    float fx_scale = (out_w <= 1) ? 0.0f : (float)(THERMAL_COLS - 1) / (float)(out_w - 1);
    float fy_scale = (out_h <= 1) ? 0.0f : (float)(THERMAL_ROWS - 1) / (float)(out_h - 1);

    uint16_t *dst = (uint16_t *)out_rgb;

    for (int y = 0; y < out_h; y++) {
        float fy = fy_scale * (float)y;
        int y0 = (int)fy;
        int y1 = (int)(fy + 1.0f);
        if (y1 > THERMAL_ROWS - 1) y1 = THERMAL_ROWS - 1;
        float dy = fy - (float)y0;

        for (int x = 0; x < out_w; x++) {
            float fx = fx_scale * (float)x;
            int x0 = (int)fx;
            int x1 = (int)(fx + 1.0f);
            if (x1 > THERMAL_COLS - 1) x1 = THERMAL_COLS - 1;
            float dx = fx - (float)x0;

            const float *t00 = &temps[y0 * THERMAL_COLS + x0];
            const float *t01 = &temps[y0 * THERMAL_COLS + x1];
            const float *t10 = &temps[y1 * THERMAL_COLS + x0];
            const float *t11 = &temps[y1 * THERMAL_COLS + x1];

            float top    = *t00 + dx * (*t01 - *t00);
            float bottom = *t10 + dx * (*t11 - *t10);
            float t      = top + dy * (bottom - top);

            dst[y * out_w + x] = thermal_temp_to_color(t, range_min, range_max);
        }
    }
}

/* -------------------------------------------------------------------------
 * Window sizing
 * ----------------------------------------------------------------------- */

void thermal_window_size(thermal_window_t win, int screen_w, int screen_h,
                         int *out_w, int *out_h)
{
    int w = THERMAL_COLS;
    int h = THERMAL_ROWS;

    if (win == THERMAL_WIN_FULL) {
        int avail_w = screen_w - 20;
        int avail_h = screen_h - 20;
        if (avail_w < 32) avail_w = 32;
        if (avail_h < 24) avail_h = 24;

        /* Clamp to the native 4:3 aspect ratio. */
        w = avail_w;
        int h_from_w = (int)((uint32_t)w * THERMAL_ROWS / THERMAL_COLS);
        if (h_from_w <= avail_h) {
            h = h_from_w;
        } else {
            h = avail_h;
            w = (int)((uint32_t)h * THERMAL_COLS / THERMAL_ROWS);
        }
    } else if (win == THERMAL_WIN_HALF) {
        int fw, fh;
        thermal_window_size(THERMAL_WIN_FULL, screen_w, screen_h, &fw, &fh);
        w = fw / 2;
        h = fh / 2;
        if (w < 32) w = 32;
        if (h < 24) h = 24;
    }
    /* THERMAL_WIN_ORIGINAL keeps the native 32x24 size. */

    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
}
