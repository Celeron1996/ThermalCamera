/**
  * @file  thermal_types.c
  * @brief Implementation of small shared helpers declared in thermal_types.h.
  */

#include "thermal_types.h"

/* MLX90640 refresh-rate register codes 0..6 map to these Hz values. */
static const uint8_t s_refresh_hz[THERMAL_REFRESH_COUNT] = {
    0,   /* 0.5 Hz (sub-Hz, shown as text) */
    1,
    2,
    4,
    8,
    16,
    32
};

static const char *const s_refresh_name[THERMAL_REFRESH_COUNT] = {
    "0.5 Hz",
    "1 Hz",
    "2 Hz",
    "4 Hz",
    "8 Hz",
    "16 Hz",
    "32 Hz"
};

uint8_t thermal_refresh_hz(uint8_t idx)
{
    if (idx >= THERMAL_REFRESH_COUNT) return 0;
    return s_refresh_hz[idx];
}

const char *thermal_refresh_name(uint8_t idx)
{
    if (idx >= THERMAL_REFRESH_COUNT) return "?";
    return s_refresh_name[idx];
}
