#ifndef THERMAL_APP_H
#define THERMAL_APP_H

/**
  * @file  thermal_app.h
  * @brief Application controller for the thermal camera.
  *
  * Owns the MLX90640 sensor, its background sampling task, the current settings
  * and a thread-safe snapshot of the latest complete temperature frame. The LVGL
  * UI talks only to this module, so the sensor / FreeRTOS details stay hidden.
  */

#include "thermal_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
  * @brief Create the sampling task and initialise the settings defaults.
  * @retval 0 on success (task created), negative on task creation failure.
  */
int thermal_app_start(void);

/**
  * @brief Get the current settings (thread-safe copy).
  */
void thermal_app_config_get(thermal_config_t *cfg);

/**
  * @brief Update the settings. The sampling task picks up the changes.
  * @note  Changing the refresh rate is applied on the next task iteration.
  */
void thermal_app_config_set(const thermal_config_t *cfg);

/**
  * @brief Fetch the most recent complete frame if a new one is available.
  * @param out Destination frame.
  * @retval true when a new frame was copied, false when nothing new.
  */
bool thermal_app_frame_new(thermal_frame_t *out);

#ifdef __cplusplus
}
#endif

#endif /* THERMAL_APP_H */
