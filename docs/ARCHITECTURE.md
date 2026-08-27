# STM32F767 Thermal Camera — Software Architecture & Call-Flow Analysis

> This document describes the software architecture of the **ThermalCamera** project
> (originally a music player) after it was rebuilt around a Melexis **MLX90640** 32×24
> far-infrared thermal sensor. It covers the overall framework, module responsibilities,
> multitasking model, and the core data/call flows for maintenance and secondary development.

---

## 1. Project Overview

An embedded **infrared thermal camera** running on the **ALIENTEK APOLLO STM32F767 board**:

- Reads a 32×24 temperature matrix from a **Melexis MLX90640** far-infrared sensor;
- Colour‑maps the temperature into an RGB565 live image (blue = cold, red = hot);
- Upscales the low‑resolution matrix with **bilinear interpolation**;
- Provides a two‑page **LVGL v9** GUI: live thermal view + settings menu;
- Saves the current frame as a 24‑bit **BMP** to the **SD card** (FatFs);
- Multitasking based on **FreeRTOS**.

Core technology stack: STM32Cube HAL + FreeRTOS + LVGL + FatFs + Melexis MLX90640 library.

---

## 2. Hardware Platform & Resources

| Item | Specification |
|---|---|
| MCU | STM32F767IGTx, Cortex-M7 @ 216 MHz, LQFP176 |
| SDRAM | W9825G6KH, 32 MB, FMC Bank1, mapped at 0xC0000000 |
| LCD | RGB565 480×272, LTDC + DMA2D hardware acceleration |
| Touch | GT9147 capacitive touch, software I2C (PH6/PI3) |
| Thermal sensor | MLX90640, hardware I2C2 control (PH4/PH5) + DMA |
| SD Card | microSD, SDMMC1 4-bit, DMA2 |
| Debug UART | USART1 @ 1 Mbps (PA9/PA10) |

**Clock tree highlights**: HSE 25 MHz → PLL → SYSCLK 216 MHz; PCLK1 = 54 MHz drives
I2C2; `PLLSAI` provides the LTDC pixel clock.

**Memory layout**: the lower SDRAM region holds the LCD framebuffer and LVGL draw
buffers; the upper 30 MB is allocated to the FreeRTOS `heap_5` (also used for the
thermal render buffer and MLX90640 calibration data); DTCM (128 KB) holds stacks and
RTOS objects (**note: DTCM is not DMA-accessible** — large DMA buffers live in SDRAM).

---

## 3. Overall Software Architecture

```
┌────────────────────────────────────────────────────────────────────────┐
│                          APPLICATION LAYER                              │
│                                                                        │
│  thermal_ui.c      (LVGL pages, canvas, timer, save button)            │
│        │                                                                │
│  thermal_app.c     (config, mutex, FreeRTOS sampling task)              │
│        │                                                                │
│  thermal_processing.c  (colormap LUT + bilinear interpolation)          │
│  thermal_bmp.c         (24-bit BMP encoder -> FatFs)                     │
│  thermal_types.c       (refresh-rate helpers)                            │
└───────────────┬────────────────────────────────────────────────────────┘
                │
┌───────────────▼────────────────────────────────────────────────────────┐
│                           SENSOR LAYER                                 │
│  mlx90640_sensor.c   (init, frame assembly, bad-pixel correction)      │
│         │                                                              │
│  mlx90640_i2c.c      (I2C2 + DMA glue -> Melexis library)              │
│  example/.../MLX90640_API.c   (vendored Melexis math/calibration)      │
└───────────────┬────────────────────────────────────────────────────────┘
                │
┌───────────────▼────────────────────────────────────────────────────────┐
│                         BSP / MIDDLEWARE                               │
│  STM32Cube HAL (I2C2/DMA/LTDC/DMA2D/SDMMC/TIM/UART/FMC/SDRAM)          │
│  FreeRTOS v10.2.1 (CMSIS-RTOS V2, heap_5) + LVGL v9.6.0 + FatFs R0.12c  │
└────────────────────────────────────────────────────────────────────────┘
```

### Threading model

| Task | Priority | Role |
|---|---|---|
| `start` (defaultTask) | Normal | Created by CubeMX; delegates to `main_init_task` |
| `init` (main_init_task) | 10 | Brings up log, SD, GT9147, `thermal_app_start()`, `lvgl_start()` |
| `thermal` (sensor) | 6 | Reads MLX90640, assembles frames, publishes snapshot |
| `task_lvgl` | 7 | Runs `lv_timer_handler()` (UI + rendering) |
| `sdcard_mount` | 5 | Mounts the SD card |
| `log` | 1 | Drains the UART1 log queue |

The two I2C users (GT9147 touch inside `task_lvgl`; MLX90640 inside `thermal`) use
separate buses (software ctiic vs. hardware I2C2), so there is no shared-bus contention.

---

## 4. Module Responsibilities

| Module | Responsibility |
|---|---|
| `mlx90640_i2c.c/h` | Implements the Melexis I2C driver interface (`MLX90640_I2CRead/Write/GeneralReset/I2CInit/I2CFreqSet`) over HAL I2C2 **DMA**. Uses a binary semaphore signalled by `HAL_I2C_MemRx/TxCpltCallback`; converts big-endian 16-bit words; handles NACK/timeout. |
| `mlx90640_sensor.c/h` | High-level sensor driver: presence check, interleaved-mode + refresh-rate config, EEPROM dump + parameter extraction, frame read that combines the two alternating sub-frames and applies bad-pixel correction. |
| `thermal_types.c/h` | Shared enums (`thermal_window_t`, `thermal_range_mode_t`, `thermal_status_t`), the settings struct and frame snapshot struct, plus the refresh-rate table helpers (`thermal_refresh_hz/name`). |
| `thermal_processing.c/h` | Pure processing: builds the colormap LUT, maps a temperature to RGB565, bilinearly interpolates the 32×24 matrix to an arbitrary size, and computes the display window size. No FreeRTOS/LVGL dependency. |
| `thermal_bmp.c/h` | Encodes the RGB565 render buffer into a standard bottom-up 24-bit BMP and writes it via FatFs (`f_open/f_write/f_sync`). |
| `thermal_app.c/h` | Owns the `mlx90640_sensor_t`, the current settings and the latest frame; creates the FreeRTOS sampling task; provides thread-safe `config_get/config_set/frame_new`. |
| `thermal_ui.c/h` | LVGL pages (live + settings), the canvas widget, the refresh timer, and the Save button handler. Converts the latest frame into the on-screen RGB565 and feeds `thermal_bmp`. |
| `bsp_lvgl_os_port.c` | `lvgl_start()`: `lv_init`, display/indev ports, LVGL tick, `thermal_ui_create()`, then the `task_lvgl` loop. |
| `gt9147.c` / `ctiic.c` | Capacitive touch driver over software (bit-bang) I2C (PH6/PI3). |

---

## 5. Core Data Flow

### 5.1 Live thermal image pipeline

```
MLX90640 ──I2C2/DMA──► mlx90640_sensor.read_frame()
                          │  (status poll -> GetFrameData -> CalculateTo)
                          │  combine sub-frames (has0/has1) -> bad-pixel fix
                          ▼
                  float temps[768], ta, tmin, tmax
                          │  thermal_task publishes under mutex
                          ▼
                  thermal_frame_t snapshot  (s_new_frame flag)
                          │  LVGL timer (thermal_ui_timer_cb)
                          ▼
                  select range (auto/manual) -> colormap + bilinear
                          │
                          ▼
                  RGB565 -> canvas buffer -> D-Cache flush -> DMA2D -> LTDC
```

### 5.2 Frame assembly (interleaved mode)

The MLX90640 in interleaved mode alternates two sub-frames (`frame[833]` = 0/1).
`MLX90640_CalculateTo()` fills only the pixels that belong to the current sub-frame.
`mlx90640_sensor_read_frame()` keeps a persistent `merged[768]` array; once both
sub-frames (`has0` and `has1`) have been seen it applies bad-pixel correction and
publishes a complete image.

### 5.3 Save flow

```
SAVE button (LVGL event) -> thermal_bmp_save_auto(rbuf, w, h)
        -> thermal_bmp_save(path, ...)
        -> FatFs f_open/f_write (bottom-up rows, BGR24) /f_sync -> f_close
```

---

## 6. I2C2 / DMA Configuration

| Item | Value |
|---|---|
| Peripheral | I2C2, SCL = PH4, SDA = PH5 (AF4, open-drain, pull-up) |
| Clock source | PCLK1 = 54 MHz |
| SCL rate | 400 kHz (`hi2c2.Init.Timing = 0x12102021`) |
| DMA RX | `DMA1_Stream3`, channel 7 (data transfers to SDRAM buffer) |
| DMA TX | `DMA1_Stream7`, channel 7 |
| Interrupts | `DMA1_Stream3_IRQn`, `DMA1_Stream7_IRQn`, `I2C2_EV_IRQn`, `I2C2_ER_IRQn` |

A single I2C read of the 768-pixel frame is `HAL_I2C_Mem_Read_DMA(...)`. Completion is
reported by `HAL_I2C_MemRxCpltCallback`, which gives a binary semaphore and wakes the
`thermal` task, so the CPU is free while the frame is clocked in. A NACK is mapped to
`-MLX90640_I2C_NACK_ERROR` by `HAL_I2C_ErrorCallback`.

---

## 7. Key Call Flows

### 7.1 Boot

```
main()
  HAL_Init -> SystemClock_Config -> MX_GPIO/DMA/UART/FMC/LTDC/DMA2D/SDMMC/FATFS/I2C2
  osKernelInitialize -> xTaskCreate(CMSIS default) -> osKernelStart

main_init_task
  log_task_create() -> sdcard_create_task() -> GT9147_Init()
  thermal_app_start()      // create mutex + sensor task
  lvgl_start()             // LVGL init + thermal_ui_create() + task_lvgl
  wait for SD mount -> vTaskDelete(NULL)
```

### 7.2 Sensor task loop

```
thermal_task()
  mlx90640_sensor_init()          // presence + EEPROM + params (retry handled s/w)
  loop:
    config_get -> apply refresh rate / emissivity
    mlx90640_sensor_read_frame()
      0  -> compute min/max -> publish snapshot (mutex) 
      <0 -> count error, re-init after threshold
      paused for partial sub-frame
    vTaskDelay(5 ms)
```

### 7.3 LVGL refresh timer

```
thermal_ui_timer_cb()
  ui_apply_window()               // keep canvas geometry in sync with settings
  if thermal_app_frame_new(&frame):
     if frame.status == OK -> pick range -> thermal_render_rgb565 -> cache flush
     else -> show "SENSOR ..." message
     invalidate canvas
```

---

## 8. Memory & Buffers

| Buffer | Location | Size | Owner |
|---|---|---|---|
| LCD framebuffer | SDRAM 0xC0000000 | 261 KB | LTDC |
| LVGL partial buffers | SDRAM (after framebuffer) | 2 × 261 KB | LVGL |
| Thermal render buffer | FreeRTOS heap (SDRAM) | ≤ 272×480×2 | `thermal_ui.c` |
| EEPROM / frame / merged arrays | static (SRAM) | ~8 KB | `mlx90640_sensor_t` |
| FreeRTOS heap | SDRAM 0xC1E00000 | 30 MB | heap_5 |

---

## 9. Notable Design Decisions

- **DMA-based I2C2** keeps CPU load low during the (relatively large) MLX90640 reads.
- **Single LVGL thread** performs all GUI drawing; the sensor task never touches LVGL,
  which avoids tearing and data races.
- **Decoupled settings** (`thermal_config_t`) shared via a mutex so the UI can change
  refresh rate / emissivity / range live while the sensor task keeps sampling.
- **Error resilience**: the sensor task counts consecutive read errors and re-initialises
  the sensor, and the UI reports a "SENSOR NOT FOUND/READ ERROR" state instead of hanging.

---

*Documentation is maintained alongside the source. Refer to `README.md` for build/run
instructions and `docs/Code-Wiki.md` for a per-file walk-through.*
