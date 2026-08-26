#ifndef THERMAL_BMP_H
#define THERMAL_BMP_H

/**
  * @file  thermal_bmp.h
  * @brief Save an RGB565 image as a 24-bit BMP onto the SD card (FatFs).
  *
  * The SD card is mounted by the application (see FATFS/App/fatfs.c); this
  * module only performs the file I/O. It requires the SD card to be ready.
  */

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
  * @brief Write @p w x @p h RGB565 pixels as a 24-bit BMP file.
  * @param path     Full FatFs path including the drive (e.g. "0:/IMG.bmp").
  * @param rgb565   Source image, row-major, (w * h * 2) bytes.
  * @param w        Image width in pixels.
  * @param h        Image height in pixels.
  * @retval 0 on success; non-zero FatFs / argument error code otherwise.
  */
int thermal_bmp_save(const char *path, const uint8_t *rgb565, int w, int h);

/**
  * @brief Generate a unique name (THERMAL_%05lu.bmp) and save the image.
  * @param rgb565   Source image, row-major, (w * h * 2) bytes.
  * @param w        Image width in pixels.
  * @param h        Image height in pixels.
  * @param name_out Optional buffer to receive the path used.
  * @param name_len Size of @p name_out.
  * @retval 0 on success; non-zero error code otherwise.
  */
int thermal_bmp_save_auto(const uint8_t *rgb565, int w, int h,
                          char *name_out, size_t name_len);

#ifdef __cplusplus
}
#endif

#endif /* THERMAL_BMP_H */
