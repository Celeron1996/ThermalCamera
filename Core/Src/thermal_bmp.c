/**
  * @file  thermal_bmp.c
  * @brief 24-bit BMP encoder based on FatFs.
  */

#include "thermal_bmp.h"

#include <string.h>
#include <stdio.h>

#include "fatfs.h"
#include "log.h"
#include "FreeRTOS.h"

static uint32_t bmp_align4(uint32_t v)
{
    return (v + 3U) & ~3U;
}

/* Convert one RGB565 pixel to BGR (24-bit). */
static void pixel_to_bgr(uint16_t c, uint8_t *b, uint8_t *g, uint8_t *r)
{
    uint8_t r5 = (uint8_t)((c >> 11) & 0x1F);
    uint8_t g6 = (uint8_t)((c >> 5)  & 0x3F);
    uint8_t b5 = (uint8_t)(c & 0x1F);

    *r = (uint8_t)((r5 << 3) | (r5 >> 2));
    *g = (uint8_t)((g6 << 2) | (g6 >> 4));
    *b = (uint8_t)((b5 << 3) | (b5 >> 2));
}

int thermal_bmp_save(const char *path, const uint8_t *rgb565, int w, int h)
{
    FRESULT fres;
    FIL fil;
    UINT written;
    uint8_t header[54];
    uint32_t row_bytes, row_buf_size, data_size, file_size;
    uint8_t *row_buf;
    uint16_t *src;

    if (path == NULL || rgb565 == NULL || w <= 0 || h <= 0) {
        return -1;
    }

    if (sdcard_get_ready() == 0) {
        LOG("BMP: SD card not ready\r\n");
        return -2;
    }

    row_bytes = (uint32_t)w * 3U;
    row_buf_size = bmp_align4(row_bytes);   /* include the row padding bytes */
    data_size = row_bytes * (uint32_t)h;
    file_size = 54U + data_size;

    row_buf = pvPortMalloc(row_buf_size);
    if (row_buf == NULL) {
        LOG("BMP: row buffer malloc failed\r\n");
        return -3;
    }

    /* --- file header ------------------------------------------------------ */
    memset(header, 0, sizeof(header));
    header[0] = 'B';
    header[1] = 'M';
    header[2] = (uint8_t)(file_size & 0xFF);
    header[3] = (uint8_t)((file_size >> 8) & 0xFF);
    header[4] = (uint8_t)((file_size >> 16) & 0xFF);
    header[5] = (uint8_t)((file_size >> 24) & 0xFF);
    /* bytes 6..9 reserved = 0 */
    header[10] = 54U;   /* pixel data offset */

    /* --- info header ------------------------------------------------------ */
    header[14] = 40U;                       /* BITMAPINFOHEADER size */
    header[18] = (uint8_t)(w & 0xFF);       /* biWidth */
    header[19] = (uint8_t)((w >> 8) & 0xFF);
    header[20] = (uint8_t)((w >> 16) & 0xFF);
    header[21] = (uint8_t)((w >> 24) & 0xFF);
    header[22] = (uint8_t)(h & 0xFF);       /* biHeight (positive => bottom-up) */
    header[23] = (uint8_t)((h >> 8) & 0xFF);
    header[24] = (uint8_t)((h >> 16) & 0xFF);
    header[25] = (uint8_t)((h >> 24) & 0xFF);
    header[26] = 1U;                        /* biPlanes */
    header[28] = 24U;                       /* biBitCount */
    /* compression = 0 (BI_RGB) */
    header[34] = (uint8_t)(data_size & 0xFF);
    header[35] = (uint8_t)((data_size >> 8) & 0xFF);
    header[36] = (uint8_t)((data_size >> 16) & 0xFF);
    header[37] = (uint8_t)((data_size >> 24) & 0xFF);

    fres = f_open(&fil, path, FA_CREATE_ALWAYS | FA_WRITE);
    if (fres != FR_OK) {
        LOG("BMP: f_open failed (%d)\r\n", (int)fres);
        vPortFree(row_buf);
        return (int)fres;
    }

    fres = f_write(&fil, header, sizeof(header), &written);
    if (fres != FR_OK || written != sizeof(header)) {
        LOG("BMP: write header failed (%d)\r\n", (int)fres);
        f_close(&fil);
        vPortFree(row_buf);
        return (int)fres;
    }

    src = (uint16_t *)rgb565;

    /* Bitmap rows are stored bottom-up. */
    for (int y = h - 1; y >= 0; y--) {
        uint8_t *p = row_buf;
        for (int x = 0; x < w; x++) {
            uint8_t b, g, r;
            pixel_to_bgr(src[y * w + x], &b, &g, &r);
            *p++ = b;
            *p++ = g;
            *p++ = r;
        }
        /* Pad a row to 4-byte boundary with zeros. */
        uint32_t pad = bmp_align4(row_bytes) - row_bytes;
        for (uint32_t k = 0; k < pad; k++) {
            *p++ = 0;
        }

        fres = f_write(&fil, row_buf, row_bytes + pad, &written);
        if (fres != FR_OK || written != (row_bytes + pad)) {
            LOG("BMP: write row failed (%d)\r\n", (int)fres);
            f_close(&fil);
            vPortFree(row_buf);
            return (int)fres;
        }
    }

    fres = f_sync(&fil);
    if (fres != FR_OK) {
        LOG("BMP: f_sync failed (%d)\r\n", (int)fres);
    }
    f_close(&fil);
    vPortFree(row_buf);

    LOG("BMP: saved %s\r\n", path);
    return 0;
}

int thermal_bmp_save_auto(const uint8_t *rgb565, int w, int h,
                          char *name_out, size_t name_len)
{
    static uint32_t s_counter = 0;
    char path[64];
    int ret;

    s_counter++;
    if (s_counter > 99999U) {
        s_counter = 1U;
    }

    snprintf(path, sizeof(path), "0:/THERMAL_%05lu.bmp", (unsigned long)s_counter);

    ret = thermal_bmp_save(path, rgb565, w, h);
    if (name_out != NULL && name_len > 0) {
        (void)snprintf(name_out, name_len, "%s", path);
    }
    return ret;
}
