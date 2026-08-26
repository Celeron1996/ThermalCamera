#ifndef MLX90640_SENSOR_H
#define MLX90640_SENSOR_H

/**
  * @file  mlx90640_sensor.h
  * @brief High level driver for the MLX90640 far-infrared thermal sensor.
  *
  * Built on top of the official Melexis MLX90640 library. It:
  *  - initializes the sensor and extracts its calibration parameters,
  *  - reads frames and returns a complete 32 x 24 temperature matrix (degC),
  *  - combines the two alternating sub-frames (interleaved mode) into one image,
  *  - corrects bad pixels.
  *
  * The module is designed to be driven by a single RTOS task.
  */

#include <stdint.h>
#include <stdbool.h>
#include <MLX90640_API.h>
#include "thermal_types.h"

/* Default sensor refresh code when the app starts (index into the refresh table). */
#define MLX90640_DEFAULT_REFRESH_CODE  4U   /* 8 Hz */

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    paramsMLX90640 params;
    uint16_t       ee[832];
    uint16_t       frame[834];
    float          merged[THERMAL_PIXELS];
    float          emissivity;
    float          tref;      /* reflected temperature (degC) */
    float          ta;        /* most recent PTAT (sensor) temperature, degC */
    uint8_t        subpage;   /* sub-frame flag from the last frame */
    bool           has0;      /* a sub-frame of type 0 has been received */
    bool           has1;      /* a sub-frame of type 1 has been received */
    thermal_status_t status;
} mlx90640_sensor_t;

/* Limits the number of data-ready polls before declaring a timeout. */
#define MLX90640_READY_POLLS   50U
#define MLX90640_READY_MASK    0x0008U

/**
  * @brief Detect and initialize the MLX90640.
  * @param s Sensor context.
  * @retval 0 on success; negative thermal_status_t on failure.
  */
int mlx90640_sensor_init(mlx90640_sensor_t *s);

/**
  * @brief Check whether the sensor is present and initialized.
  * @param s Sensor context.
  */
bool mlx90640_sensor_is_ok(const mlx90640_sensor_t *s);

/**
  * @brief Set the sensor refresh rate (register code 0..6 -> 0.5..32 Hz).
  * @param s    Sensor context.
  * @param code Refresh-rate code.
  * @retval 0 on success; negative error code.
  */
int mlx90640_sensor_set_refresh(mlx90640_sensor_t *s, uint8_t code);

/**
  * @brief Read and assemble a full temperature frame.
  * @param s         Sensor context.
  * @param temps_out Destination for 768 temperatures (may be NULL).
  * @retval  0 when a complete new frame is available in @p temps_out,
  * @retval  1 when only a partial sub-frame was received,
  * @retval <0 on error (negative thermal_status_t).
  */
int mlx90640_sensor_read_frame(mlx90640_sensor_t *s, float *temps_out);

/**
  * @brief Get the most recent sensor (ambient) temperature.
  */
float mlx90640_sensor_get_ta(const mlx90640_sensor_t *s);

#ifdef __cplusplus
}
#endif

#endif /* MLX90640_SENSOR_H */
