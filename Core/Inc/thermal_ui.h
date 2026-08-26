#ifndef THERMAL_UI_H
#define THERMAL_UI_H

/**
  * @file  thermal_ui.h
  * @brief LVGL user interface for the thermal camera (two pages).
  *
  * Page 1 - live view : a colourised thermal image, temperature overlay and
  *                      Save / Settings buttons.
  * Page 2 - settings  : window size, temperature range, refresh rate,
  *                      emissivity and overlay toggles.
  *
  * Must be called once from the LVGL thread (see bsp_lvgl_os_port.c).
  */

#ifdef __cplusplus
extern "C" {
#endif

/**
  * @brief Create the thermal camera UI and start its refresh timer.
  */
void thermal_ui_create(void);

#ifdef __cplusplus
}
#endif

#endif /* THERMAL_UI_H */
