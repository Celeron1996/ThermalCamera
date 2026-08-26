/**
  * @file  mlx90640_sensor.c
  * @brief High level MLX90640 driver.
  */

#include "mlx90640_sensor.h"
#include "mlx90640_i2c.h"

#include <string.h>
#include "stm32f7xx_hal.h"
#include "log.h"

/* Default settings used at startup. */
#define MLX90640_DEFAULT_EMISSIVITY    0.95f
#define MLX90640_DEFAULT_TREF          20.0f

int mlx90640_sensor_init(mlx90640_sensor_t *s)
{
    uint16_t status = 0;
    int st;

    if (s == NULL) {
        return -THERMAL_STATUS_INIT_FAILED;
    }

    memset(s, 0, sizeof(*s));
    s->emissivity = MLX90640_DEFAULT_EMISSIVITY;
    s->tref       = MLX90640_DEFAULT_TREF;
    s->status     = THERMAL_STATUS_INIT_FAILED;

    MLX90640_I2CInit();

    /* Presence check -- a NACK here means the sensor is not on the bus. */
    st = MLX90640_I2CRead(MLX90640_ADDR, MLX90640_STATUS_REG, 1, &status);
    if (st != 0) {
        LOG("MLX90640: not responding on I2C (ret=%d)\r\n", st);
        s->status = THERMAL_STATUS_NO_SENSOR;
        return -THERMAL_STATUS_NO_SENSOR;
    }

    /* Force interleaved measurement mode (the default) so the frame-reader can
       reliably assemble a full image from two alternating sub-frames. */
    (void)MLX90640_SetInterleavedMode(MLX90640_ADDR);

    st = MLX90640_SetRefreshRate(MLX90640_ADDR, MLX90640_DEFAULT_REFRESH_CODE);
    if (st != 0) {
        LOG("MLX90640: set refresh rate failed (ret=%d)\r\n", st);
        return -THERMAL_STATUS_INIT_FAILED;
    }

    /* Read the factory calibration and compute the per-pixel parameters. */
    st = MLX90640_DumpEE(MLX90640_ADDR, s->ee);
    if (st != 0) {
        LOG("MLX90640: EEPROM dump failed (ret=%d)\r\n", st);
        s->status = THERMAL_STATUS_INIT_FAILED;
        return -THERMAL_STATUS_INIT_FAILED;
    }

    st = MLX90640_ExtractParameters(s->ee, &s->params);
    if (st != 0) {
        LOG("MLX90640: extract parameters failed (ret=%d)\r\n", st);
        s->status = THERMAL_STATUS_INIT_FAILED;
        return -THERMAL_STATUS_INIT_FAILED;
    }

    s->status = THERMAL_STATUS_OK;
    LOG("MLX90640: initialized (refresh=8Hz)\r\n");
    return 0;
}

bool mlx90640_sensor_is_ok(const mlx90640_sensor_t *s)
{
    return (s != NULL) && (s->status == THERMAL_STATUS_OK);
}

int mlx90640_sensor_set_refresh(mlx90640_sensor_t *s, uint8_t code)
{
    int st;
    if (s == NULL) {
        return -THERMAL_STATUS_INIT_FAILED;
    }
    if (code >= THERMAL_REFRESH_COUNT) {
        return -THERMAL_STATUS_INIT_FAILED;
    }
    st = MLX90640_SetRefreshRate(MLX90640_ADDR, code);
    if (st != 0) {
        LOG("MLX90640: set refresh(%u) failed (ret=%d)\r\n", code, st);
        return -THERMAL_STATUS_READ_ERROR;
    }
    return 0;
}

static int sensor_wait_data_ready(uint32_t polls)
{
    uint16_t status = 0;

    for (uint32_t i = 0; i < polls; i++) {
        int st = MLX90640_I2CRead(MLX90640_ADDR, MLX90640_STATUS_REG, 1, &status);
        if (st != 0) {
            return st;   /* I2C / NACK error */
        }
        if ((status & MLX90640_READY_MASK) != 0U) {
            return 0;    /* new frame available */
        }
        HAL_Delay(2);
    }

    return -THERMAL_STATUS_READ_ERROR;   /* timeout */
}

int mlx90640_sensor_read_frame(mlx90640_sensor_t *s, float *temps_out)
{
    int st;
    uint8_t sub;

    if (!mlx90640_sensor_is_ok(s)) {
        return -THERMAL_STATUS_INIT_FAILED;
    }

    /* Bounded wait so a stalled sensor can not hang the task forever. */
    st = sensor_wait_data_ready(MLX90640_READY_POLLS);
    if (st != 0) {
        return st;
    }

    st = MLX90640_GetFrameData(MLX90640_ADDR, s->frame);
    if (st < 0) {
        return st;
    }

    sub = MLX90640_GetSubPageNumber(s->frame);
    s->subpage = sub;
    s->ta      = MLX90640_GetTa(s->frame, &s->params);

    /* CalculateTo fills only the pixels belonging to the current sub-frame,
       leaving the complementary ones from the previous call intact. */
    MLX90640_CalculateTo(s->frame, &s->params, s->emissivity, s->tref, s->merged);

    if (sub == 0U) {
        s->has0 = true;
    } else {
        s->has1 = true;
    }

    if (s->has0 && s->has1) {
        /* A complete image is now assembled. */
        s->has0 = false;
        s->has1 = false;

        MLX90640_BadPixelsCorrection(s->params.brokenPixels, s->merged, 2, &s->params);
        MLX90640_BadPixelsCorrection(s->params.outlierPixels, s->merged, 2, &s->params);

        if (temps_out != NULL) {
            memcpy(temps_out, s->merged, sizeof(float) * THERMAL_PIXELS);
        }
        return 0;
    }

    return 1;   /* partial sub-frame; keep going */
}

float mlx90640_sensor_get_ta(const mlx90640_sensor_t *s)
{
    return (s != NULL) ? s->ta : 0.0f;
}
