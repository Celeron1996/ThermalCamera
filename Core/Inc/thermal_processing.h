#ifndef THERMAL_PROCESSING_H
#define THERMAL_PROCESSING_H

/**
  * @file  thermal_processing.h
  * @brief Converts a temperature matrix into a display-ready RGB565 image.
  *
  * Responsibilities:
  *  - Map a temperature onto a fixed colormap (blue = cold, red = hot).
  *  - Bilinearly interpolate the low resolution 32x24 matrix up to an
  *    arbitrary output size so the picture fills the requested window.
  *  - Compute the display window pixels for each window-size setting.
  *
  * The module is fully deterministic and has no dependency on LVGL or FreeRTOS,
  * which keeps it easy to test and reuse.
  */

#include "thermal_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
  * @brief Build the colormap lookup table. Call once before rendering.
  */
void thermal_processing_init(void);

/**
  * @brief Map a single temperature to an RGB565 colour using the current range.
  * @param t     temperature in degC
  * @param tmin  lower bound of the colour scale
  * @param tmax  upper bound of the colour scale
  * @return RGB565 colour
  */
uint16_t thermal_temp_to_color(float t, float tmin, float tmax);

/**
  * @brief Render the temperature matrix into an RGB565 buffer with bilinear
  *        interpolation, scaled to @p out_w x @p out_h.
  * @param temps     row-major 32x24 temperatures (degC)
  * @param range_min lower bound of the colour scale (degC)
  * @param range_max upper bound of the colour scale (degC)
  * @param out_rgb   output buffer, at least (out_w*out_h*2) bytes
  * @param out_w     target width in pixels
  * @param out_h     target height in pixels
  */
void thermal_render_rgb565(const float *temps, float range_min, float range_max,
                           uint8_t *out_rgb, int out_w, int out_h);

/**
  * @brief Compute the pixel size of a given display window setting.
  * @param win       window setting
  * @param screen_w  horizontal resolution of the LVGL screen (px)
  * @param screen_h  vertical resolution of the LVGL screen (px)
  * @param out_w     resulting image width (px)
  * @param out_h     resulting image height (px)
  * @note  The image keeps the native 4:3 aspect ratio of the sensor.
  */
void thermal_window_size(thermal_window_t win, int screen_w, int screen_h,
                         int *out_w, int *out_h);

#ifdef __cplusplus
}
#endif

#endif /* THERMAL_PROCESSING_H */
