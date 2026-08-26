#ifndef MLX90640_I2C_H
#define MLX90640_I2C_H

/**
  * @file  mlx90640_i2c.h
  * @brief Low level I2C (I2C2) driver glue for the MLX90640 library.
  *
  * This module implements the function prototypes required by the official
  * Melexis MLX90640 library (see MLX90640_I2C_Driver.h) on top of the STM32
  * HAL I2C2 peripheral. It uses DMA transfers for the large frame/EEPROM reads
  * so that the CPU is not stalled by byte-by-byte polling.
  *
  * Hardware notes
  * --------------
  *  - I2C2 SCL = PH4, SDA = PH5 (alternate AF4, open-drain, pull-up) -- this is
  *    the very same port that used to drive the (now unused) WM8978 codec.
  *  - I2C2 uses PCLK1 (54 MHz).
  *  - DMA1_Stream3 (RX,  channel 7) and DMA1_Stream7 (TX, channel 7) are used.
  *
  * The I2C "speaker" is the sensor which only answers a single 16-bit address
  * phase (big-endian words). All transfers are 7-bit addressing with a 16-bit
  * register offset, which maps directly onto HAL_I2C_Mem_Read/_Write().
  */

#include <stdint.h>
#include "stm32f7xx_hal.h"

#ifdef __cplusplus
extern "C" {
#endif

/* I2C2 SCL clock. The MLX90640 datasheet / application note recommends 400 kHz
   for reliable operation (100 kHz .. 1 MHz is supported). */
#define MLX90640_I2C_FREQ_KHZ   400U

/* Timeout in ms for a single DMA based transfer. A full 768-pixel frame read at
   400 kHz takes roughly 35 ms, so 100 ms leaves plenty of margin. */
#define MLX90640_I2C_TIMEOUT_MS 100U

/**
  * @brief Initialize the I2C2 DMA synchronisation objects.
  * @note  The I2C2 peripheral itself is configured by MX_I2C2_Init() in main.c.
  */
void MLX90640_I2CInit(void);

/**
  * @brief Send an I2C general-call (soft) reset to the sensor.
  * @retval 0 on success, or a negative MLX90640 error code.
  */
int MLX90640_I2CGeneralReset(void);

/**
  * @brief Read @p nWords 16-bit words, big-endian, from a 16-bit register offset.
  * @param slaveAddr      7-bit I2C device address (e.g. 0x33).
  * @param startAddress   16-bit register offset.
  * @param nMemAddressRead Number of 16-bit words to read.
  * @param data           Destination buffer (at least nMemAddressRead words).
  * @retval 0 on success, or a negative MLX90640 error code.
  */
int MLX90640_I2CRead(uint8_t slaveAddr, uint16_t startAddress,
                     uint16_t nMemAddressRead, uint16_t *data);

/**
  * @brief Write a single 16-bit word to the sensor.
  * @param slaveAddr      7-bit I2C device address (e.g. 0x33).
  * @param writeAddress   16-bit register offset.
  * @param data           16-bit word to write.
  * @retval 0 on success, or a negative MLX90640 error code.
  */
int MLX90640_I2CWrite(uint8_t slaveAddr, uint16_t writeAddress, uint16_t data);

/**
  * @brief Specify the I2C frequency (kHz). Kept for library compatibility.
  * @note  Requested frequency is validated against the frequencies we can
  *        produce from PCLK1 = 54 MHz; unsupported values are ignored.
  */
void MLX90640_I2CFreqSet(int freq);

#ifdef __cplusplus
}
#endif

#endif /* MLX90640_I2C_H */
