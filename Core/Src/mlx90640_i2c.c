/**
  * @file  mlx90640_i2c.c
  * @brief Low level I2C (I2C2) driver glue for the MLX90640 library.
  *
  * All MLX90640 transfers are performed with the STM32 hardware I2C2 using DMA.
  * Completion is reported through the HAL callbacks which wake the calling FreeRTOS
  * task via a binary semaphore, so the CPU can do other work while the frame is
  * clocked in from the sensor.
  */

#include "mlx90640_i2c.h"
#include "log.h"

#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"

/* The I2C2 handle is created by CubeMX (MX_I2C2_Init) in main.c. */
extern I2C_HandleTypeDef hi2c2;

/* --------------------------------------------------------------------------
 * Error codes shared with MLX90640_API.h
 * ------------------------------------------------------------------------ */
#ifndef MLX90640_I2C_NACK_ERROR
#define MLX90640_I2C_NACK_ERROR    1
#endif
#ifndef MLX90640_I2C_WRITE_ERROR
#define MLX90640_I2C_WRITE_ERROR   2
#endif

/* Maximum number of bytes read in a single transaction.
   MLX90640_EEPROM_DUMP_NUM (832) words is the largest block the library reads. */
#define MLX90640_MAX_READ_WORDS    832U
#define MLX90640_MAX_READ_BYTES    (MLX90640_MAX_READ_WORDS * 2U)

static SemaphoreHandle_t   s_i2c_sem;         /* wakes the caller when transfer is done   */
static volatile HAL_StatusTypeDef s_i2c_status = HAL_OK; /* result of the last transfer  */
static uint16_t            s_i2c_last_addr;   /* last device address (for abort)          */

/* Scratch/IO buffer used for every DMA read. A single buffer is enough because
   the sensor driver is used from one task at a time. */
static uint8_t s_i2c_rx[MLX90640_MAX_READ_BYTES];

/* --------------------------------------------------------------------------
 * HAL callbacks (they override the weak defaults)
 * ------------------------------------------------------------------------ */

/* HAL_I2C_Mem_Read_DMA() / HAL_I2C_Mem_Write_DMA() complete through the
   "Mem" callbacks. Because only I2C2 is used by this project, a single shared
   semaphore and status variable are sufficient. */
void HAL_I2C_MemRxCpltCallback(I2C_HandleTypeDef *hi2c)
{
    if (hi2c->Instance == I2C2) {
        s_i2c_status = HAL_OK;
        BaseType_t woken = pdFALSE;
        if (s_i2c_sem != NULL) {
            xSemaphoreGiveFromISR(s_i2c_sem, &woken);
        }
    }
}

void HAL_I2C_MemTxCpltCallback(I2C_HandleTypeDef *hi2c)
{
    if (hi2c->Instance == I2C2) {
        s_i2c_status = HAL_OK;
        BaseType_t woken = pdFALSE;
        if (s_i2c_sem != NULL) {
            xSemaphoreGiveFromISR(s_i2c_sem, &woken);
        }
    }
}

void HAL_I2C_MasterTxCpltCallback(I2C_HandleTypeDef *hi2c)
{
    if (hi2c->Instance == I2C2) {
        s_i2c_status = HAL_OK;
        BaseType_t woken = pdFALSE;
        if (s_i2c_sem != NULL) {
            xSemaphoreGiveFromISR(s_i2c_sem, &woken);
        }
    }
}

void HAL_I2C_MasterRxCpltCallback(I2C_HandleTypeDef *hi2c)
{
    if (hi2c->Instance == I2C2) {
        s_i2c_status = HAL_OK;
        BaseType_t woken = pdFALSE;
        if (s_i2c_sem != NULL) {
            xSemaphoreGiveFromISR(s_i2c_sem, &woken);
        }
    }
}

void HAL_I2C_ErrorCallback(I2C_HandleTypeDef *hi2c)
{
    if (hi2c->Instance == I2C2) {
        s_i2c_status = hi2c->ErrorCode;
        BaseType_t woken = pdFALSE;
        if (s_i2c_sem != NULL) {
            xSemaphoreGiveFromISR(s_i2c_sem, &woken);
        }
    }
}

/* --------------------------------------------------------------------------
 * Helpers
 * ------------------------------------------------------------------------ */

void MLX90640_I2CInit(void)
{
    if (s_i2c_sem == NULL) {
        s_i2c_sem = xSemaphoreCreateBinary();
        if (s_i2c_sem == NULL) {
            LOG("MLX90640: I2C semaphore create failed\r\n");
        }
    }
}

/* Wait for a started DMA transfer to complete. Returns 0 on success. */
static int mlx90640_i2c_wait(void)
{
    if (s_i2c_sem == NULL) {
        return -MLX90640_I2C_WRITE_ERROR;
    }

    if (xSemaphoreTake(s_i2c_sem, pdMS_TO_TICKS(MLX90640_I2C_TIMEOUT_MS)) != pdTRUE) {
        /* Timed out: a not-responding sensor must not hang the system forever. */
        LOG("MLX90640: I2C transfer timeout\r\n");
        (void)HAL_I2C_Master_Abort_IT(&hi2c2, s_i2c_last_addr);
        return -MLX90640_I2C_WRITE_ERROR;
    }

    if (s_i2c_status != HAL_OK) {
        if (s_i2c_status == HAL_I2C_ERROR_AF) {
            return -MLX90640_I2C_NACK_ERROR;
        }
        return -MLX90640_I2C_WRITE_ERROR;
    }

    return 0;
}

/* --------------------------------------------------------------------------
 * Public driver functions (required by the Melexis library)
 * ------------------------------------------------------------------------ */

int MLX90640_I2CGeneralReset(void)
{
    /* General call "soft reset" word used by MLX90640_TriggerMeasurement(). */
    uint8_t cmd = 0x06U;
    HAL_StatusTypeDef st;

    s_i2c_status = HAL_OK;
    st = HAL_I2C_Master_Transmit(&hi2c2, 0x00U, &cmd, 1U, MLX90640_I2C_TIMEOUT_MS);
    if (st != HAL_OK) {
        return (st == HAL_I2C_ERROR_AF) ? -MLX90640_I2C_NACK_ERROR : -MLX90640_I2C_WRITE_ERROR;
    }
    return 0;
}

int MLX90640_I2CRead(uint8_t slaveAddr, uint16_t startAddress,
                     uint16_t nMemAddressRead, uint16_t *data)
{
    HAL_StatusTypeDef st;
    uint16_t byte_count;
    uint16_t i;

    if ((data == NULL) || (nMemAddressRead == 0U)) {
        return -MLX90640_I2C_WRITE_ERROR;
    }

    byte_count = (uint16_t)(nMemAddressRead * 2U);
    if (byte_count > MLX90640_MAX_READ_BYTES) {
        LOG("MLX90640: read too large (%u words)\r\n", nMemAddressRead);
        return -MLX90640_I2C_WRITE_ERROR;
    }

    if (s_i2c_sem == NULL) {
        MLX90640_I2CInit();
    }

    s_i2c_status = HAL_OK;
    s_i2c_last_addr = (uint16_t)(slaveAddr << 1);

    /* DevAddress must be given as the 8-bit address (7-bit addr shifted left). */
    st = HAL_I2C_Mem_Read_DMA(&hi2c2, (uint16_t)(slaveAddr << 1), startAddress,
                              I2C_MEMADD_SIZE_16BIT, s_i2c_rx, byte_count);
    if (st != HAL_OK) {
        return (st == HAL_I2C_ERROR_AF) ? -MLX90640_I2C_NACK_ERROR : -MLX90640_I2C_WRITE_ERROR;
    }

    int ret = mlx90640_i2c_wait();
    if (ret != 0) {
        return ret;
    }

    /* MLX90640 transmits every 16-bit word most-significant-byte first. */
    for (i = 0U; i < nMemAddressRead; i++) {
        data[i] = (uint16_t)((s_i2c_rx[2U * i] << 8) | s_i2c_rx[2U * i + 1U]);
    }

    return 0;
}

int MLX90640_I2CWrite(uint8_t slaveAddr, uint16_t writeAddress, uint16_t data)
{
    HAL_StatusTypeDef st;
    uint8_t buf[2U];

    buf[0] = (uint8_t)(data >> 8U);
    buf[1] = (uint8_t)(data & 0xFFU);

    if (s_i2c_sem == NULL) {
        MLX90640_I2CInit();
    }

    s_i2c_status = HAL_OK;
    s_i2c_last_addr = (uint16_t)(slaveAddr << 1);
    st = HAL_I2C_Mem_Write_DMA(&hi2c2, (uint16_t)(slaveAddr << 1), writeAddress,
                               I2C_MEMADD_SIZE_16BIT, buf, 2U);
    if (st != HAL_OK) {
        return (st == HAL_I2C_ERROR_AF) ? -MLX90640_I2C_NACK_ERROR : -MLX90640_I2C_WRITE_ERROR;
    }

    int ret = mlx90640_i2c_wait();
    if (ret != 0) {
        return ret;
    }

    return 0;
}

void MLX90640_I2CFreqSet(int freq)
{
    /* The bus is configured by MX_I2C2_Init() at compile time (400 kHz).
       Runtime frequency switching is not required by the MLX90640 library; the
       request is validated and logged for transparency. */
    if (freq > 0 && freq != MLX90640_I2C_FREQ_KHZ) {
        LOG("MLX90640: I2C freq request (%d kHz) ignored, fixed at %d kHz\r\n",
            freq, (int)MLX90640_I2C_FREQ_KHZ);
    }
}
