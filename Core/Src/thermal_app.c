/**
  * @file  thermal_app.c
  * @brief Application controller for the thermal camera.
  */

#include "thermal_app.h"
#include "mlx90640_sensor.h"

#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "log.h"

#define THERMAL_TASK_PRIORITY  6U
#define THERMAL_TASK_STACK     1024U   /* words (4 bytes each) */

static mlx90640_sensor_t s_sensor;
static thermal_config_t  s_config;
static thermal_frame_t   s_frame;
static volatile bool     s_new_frame = false;

static SemaphoreHandle_t s_mutex;
static TaskHandle_t      s_task;

/* -- settings helpers ------------------------------------------------------ */

static void thermal_config_defaults(thermal_config_t *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->window       = THERMAL_WIN_FULL;
    cfg->range_mode   = THERMAL_RANGE_AUTO;
    cfg->range_min    = 25.0f;
    cfg->range_max    = 40.0f;
    cfg->refresh_idx  = 4U;         /* 8 Hz  */
    cfg->emissivity   = 0.95f;
    cfg->show_overlay = true;
}

void thermal_app_config_get(thermal_config_t *cfg)
{
    if (cfg == NULL) {
        return;
    }
    if (s_mutex != NULL && xSemaphoreTake(s_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        *cfg = s_config;
        (void)xSemaphoreGive(s_mutex);
    } else {
        *cfg = s_config;
    }
}

void thermal_app_config_set(const thermal_config_t *cfg)
{
    if (cfg == NULL) {
        return;
    }
    if (s_mutex == NULL) {
        s_config = *cfg;
        return;
    }
    if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        s_config = *cfg;
        (void)xSemaphoreGive(s_mutex);
    }
}

bool thermal_app_frame_new(thermal_frame_t *out)
{
    bool have = false;
    if (out == NULL) {
        return false;
    }
    if (s_mutex == NULL) {
        return false;
    }
    if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        if (s_new_frame) {
            *out = s_frame;
            s_new_frame = false;
            have = true;
        }
        (void)xSemaphoreGive(s_mutex);
    }
    return have;
}

/* -- sampling task --------------------------------------------------------- */

static float s_temps[THERMAL_PIXELS];   /* scratch (kept off the small task stack) */

static void thermal_task(void *arg)
{
    (void)arg;
    thermal_config_t cfg;
    uint8_t applied = 0xFF;
    uint32_t err_count = 0;

    LOG("MLX90640: starting sensor task\r\n");

    if (mlx90640_sensor_init(&s_sensor) != 0) {
        /* The UI still runs; it will show a "no sensor" state until a reset
           happens so the task keeps trying to re-initialise periodically. */
        err_count = 1000;   /* force an early re-init attempt */
    } else {
        applied = MLX90640_DEFAULT_REFRESH_CODE;
    }

    for (;;) {
        thermal_app_config_get(&cfg);

        /* Apply a changed refresh rate without a full re-init. */
        if (mlx90640_sensor_is_ok(&s_sensor) && (applied != cfg.refresh_idx)) {
            int ret = mlx90640_sensor_set_refresh(&s_sensor, cfg.refresh_idx);
            if (ret == 0) {
                applied = cfg.refresh_idx;
            }
        }

        s_sensor.emissivity = cfg.emissivity;
        s_sensor.tref       = cfg.range_min;   /* rough reflection estimate */

        int st = mlx90640_sensor_read_frame(&s_sensor, s_temps);
        if (st == 0) {
            err_count = 0;

            float tmin = s_temps[0];
            float tmax = s_temps[0];
            for (int i = 1; i < THERMAL_PIXELS; i++) {
                if (s_temps[i] < tmin) tmin = s_temps[i];
                if (s_temps[i] > tmax) tmax = s_temps[i];
            }

            if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
                memcpy(s_frame.temps, s_temps, sizeof(s_temps));
                s_frame.ta     = mlx90640_sensor_get_ta(&s_sensor);
                s_frame.tmin   = tmin;
                s_frame.tmax   = tmax;
                s_frame.status = THERMAL_STATUS_OK;
                s_frame.seq    = s_frame.seq + 1U;
                s_new_frame    = true;
                (void)xSemaphoreGive(s_mutex);
            }
        } else if (st < 0) {
            err_count++;
            if ((err_count % 50) == 0) {
                LOG("MLX90640: %u consecutive read errors, re-initialising\r\n",
                    (unsigned)err_count);
                (void)mlx90640_sensor_init(&s_sensor);
                err_count = 0;
            }
            if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
                s_frame.status = THERMAL_STATUS_READ_ERROR;
                s_frame.seq    = s_frame.seq + 1U;
                s_new_frame    = true;
                (void)xSemaphoreGive(s_mutex);
            }
        }
        /* st == 1 means a partial sub-frame; just wait for the next one. */

        /* Light delay so the I2C bus is not hammered. Frame acquisition itself
           is blocking, this only paces the outer loop. */
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

/* -- public API ------------------------------------------------------------ */

int thermal_app_start(void)
{
    s_mutex = xSemaphoreCreateMutex();
    if (s_mutex == NULL) {
        LOG("MLX90640: app mutex create failed\r\n");
        return -1;
    }

    thermal_config_defaults(&s_config);
    memset(&s_frame, 0, sizeof(s_frame));
    s_frame.status = THERMAL_STATUS_INIT_FAILED;
    s_new_frame = false;

    if (s_task == NULL) {
        BaseType_t ret = xTaskCreate(thermal_task, "thermal", THERMAL_TASK_STACK,
                                     NULL, THERMAL_TASK_PRIORITY, &s_task);
        if (ret != pdPASS) {
            LOG("MLX90640: sensor task create failed\r\n");
            return -2;
        }
    }

    return 0;
}
