#ifndef THERMAL_TYPES_H
#define THERMAL_TYPES_H

/**
  * @file  thermal_types.h
  * @brief Common types shared by the MLX90640 thermal-camera application.
  *
  * This header keeps the low level sensor/processing code decoupled from the
  * UI: the UI only ever reads a snapshot of a complete temperature frame and
  * writes/reads a settings structure.
  */

#include <stdint.h>
#include <stdbool.h>

/* -------------------------------------------------------------------------
 * Sensor geometry
 * ----------------------------------------------------------------------- */
#define THERMAL_COLS          32U   /* MLX90640 resolution: 32 x 24 */
#define THERMAL_ROWS          24U
#define THERMAL_PIXELS        (THERMAL_COLS * THERMAL_ROWS)   /* 768   */
#define MLX90640_ADDR         (0x33) /* 7-bit I2C address of the sensor   */

/* -------------------------------------------------------------------------
 * Settings
 * ----------------------------------------------------------------------- */
typedef enum {
    THERMAL_WIN_ORIGINAL = 0,   /* native 32x24, no interpolation        */
    THERMAL_WIN_HALF     = 1,   /* half of the full sized window         */
    THERMAL_WIN_FULL     = 2,   /* fit as large as possible on the screen */
    THERMAL_WIN_COUNT
} thermal_window_t;

typedef enum {
    THERMAL_RANGE_AUTO   = 0,   /* scale from min..max of the live frame  */
    THERMAL_RANGE_MANUAL = 1    /* fixed scale set by the user            */
} thermal_range_mode_t;

typedef enum {
    THERMAL_STATUS_OK           = 0,
    THERMAL_STATUS_INIT_FAILED  = 1,
    THERMAL_STATUS_READ_ERROR   = 2,
    THERMAL_STATUS_NO_SENSOR    = 3
} thermal_status_t;

typedef struct {
    thermal_window_t     window;       /* display window size              */
    thermal_range_mode_t range_mode;   /* auto / manual temperature scale  */
    float                range_min;    /* manual: lower bound in degC      */
    float                range_max;    /* manual: upper bound in degC      */
    uint8_t              refresh_idx;  /* index into the refresh table     */
    float                emissivity;   /* sensor emissivity 0.0 .. 1.0     */
    bool                 show_overlay; /* show min/max/center temperature  */
} thermal_config_t;

/* -------------------------------------------------------------------------
 * A complete (32x24) temperature snapshot
 * ----------------------------------------------------------------------- */
typedef struct {
    float temps[THERMAL_PIXELS];      /* row-major temperature matrix, degC */
    float ta;                         /* sensor (PTAT) temperature, degC    */
    float tmin;                       /* min of the current frame           */
    float tmax;                       /* max of the current frame           */
    uint32_t seq;                     /* monotonically increasing frame id  */
    thermal_status_t status;
} thermal_frame_t;

/* MLX90640 refresh-rate register codes, in order. Each code corresponds to a
   refresh rate; applying refresh_idx changes the sensor rate on the fly. */
#define THERMAL_REFRESH_COUNT  7U

uint8_t  thermal_refresh_hz(uint8_t idx);   /* e.g. idx=4 -> 8 (Hz)          */
const char *thermal_refresh_name(uint8_t idx);

#endif /* THERMAL_TYPES_H */
