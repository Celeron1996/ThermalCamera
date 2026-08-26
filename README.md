# STM32F767 Thermal Camera (MLX90640) with LVGL GUI

An embedded **infrared thermal camera** based on the **STM32F767IGTx** (Cortex-M7) on
the **ALIENTEK APOLLO** evaluation board. This project reuses the working SDRAM,
FreeRTOS, RGB LCD / LTDC, GT9147 touch and LVGL infrastructure of its audio-player
predecessor, and replaces the audio pipeline with a **Melexis MLX90640** 32×24
far-infrared thermal sensor.

## Features

- **Real-time thermal imaging** – MLX90640 32×24 IR array, colour‑mapped live
  (blue = cold, red = hot) with automatic or manual temperature scaling.
- **Image interpolation** – Bilinear upscale of the 32×24 raw matrix to a
  selectable display window (Original / Half / Full screen).
- **Two LVGL pages** – a live thermal view plus a settings menu.
- **Settings** – display window size, temperature range (auto / manual min+max),
  sensor refresh rate, emissivity and the temperature overlay toggle.
- **Save to BMP** – the current frame is written as a 24‑bit `.bmp` onto the
  SD card (FatFs) by a single button.
- **Optimised I2C2** – the MLX90640 is read over the hardware I2C2 (the former
  WM8978 port, PH4/PH5) at **400 kHz** using **DMA** (DMA1_Stream3 RX /
  DMA1_Stream7 TX), so large frame reads run in the background with minimal CPU
  load.

## Hardware Requirements

### Board

| Item | Specification |
|---|---|
| MCU | STM32F767IGTx, Cortex‑M7 @ 216 MHz, LQFP176 |
| Board | ALIENTEK (正点原子) APOLLO STM32F767, hardware revision **V1.5** |
| Thermal sensor | Melexis MLX90640, 32×24 pixels, I²C (factory default address `0x33`) |
| SDRAM | W9825G6KH (or compatible), 32 MB, FMC Bank1 |
| LCD | RGB‑parallel 480×272, 16‑bit RGB565, LTDC + DMA2D |
| Touch | GT9147 capacitive touch, I²C |
| SD Card | microSD, SDMMC1 4‑bit, DMA2 |

> Board documentation and resources (中文资料): <http://www.openedv.com/docs/old-products/Old%20information/zdyz_stm32f767_apollo.html>
### Pin Mapping

| Pin | Signal | Function |
|---|---|---|
| PA9 | USART1_TX | Debug console (1 Mbps) |
| PA10 | USART1_RX | Debug console |
| PB5 | GPIO_Output | LCD backlight (active high) |
| PC6 | GPIO_Input | SD card detect (pull‑down) |
| PC8–PC12 | SDMMC1_D0–D3/CK | SD card data bus + clock |
| PD2 | SDMMC1_CMD | SD card command |
| PE2 | SAI1_MCLK_A | Audio master clock |
| PE4 | SAI1_FS_A | Audio frame sync (L/R clock) |
| PE5 | SAI1_SCK_A | Audio bit clock |
| PE6 | SAI1_SD_A | Audio serial data |
| PH4 | I2C2_SCL | WM8978 control (I²C, AF4) |
| PH5 | I2C2_SDA | WM8978 control (I²C, AF4) |
| PH6 | CT_IIC_SCL | GT9147 touch (bit‑bang) |
| PH7 | GPIO_Input | GT9147 interrupt |
| PI3 | CT_IIC_SDA | GT9147 touch (bit‑bang) |
| PI8 | GPIO_Output | GT9147 reset |
| PF0–PF5, PF12–PF15 | FMC_A0–A8 | SDRAM address |
| PG0–PG2, PG4–PG5 | FMC_A9–A12 | SDRAM address |
| PD0–PD1, PD8–PD15, PE7–PE15 | FMC_D0–D15 | SDRAM data |
| PF11, PG15, PC0, PC2, PC3, PG8 | FMC_NRAS/NCAS/SDNWE/SDNE0/SDCKE0/SDCLK | SDRAM control |
| PE0–PE1 | FMC_NBL0/NBL1 | SDRAM byte lanes |
| PI9–PI10, PF10, PG7 | LTDC_VSYNC/HSYNC/DE/CLK | LCD timing |
| PH9–PH15, PI0–PI2, PI4–PI7, PG6, PG11 | LTDC_R[3:7]/G[2:7]/B[3:7] | LCD RGB data |

### Clock Tree

| Clock | Source | Path | Frequency |
|---|---|---|---|
| HSE | External 25 MHz crystal | – | 25 MHz |
| PLLCLK (SYSCLK) | HSE → PLLM(÷25) × PLLN(×432) ÷ PLLP(÷2) | **216 MHz** |
| HCLK (AHB) | SYSCLK ÷ 1 | 216 MHz |
| PCLK1 (APB1) | SYSCLK ÷ 4 | 54 MHz (timers: 108 MHz) |
| PCLK2 (APB2) | SYSCLK ÷ 2 | 108 MHz (timers: 216 MHz) |
| PLLQ | HSE ÷ 25 × 432 ÷ 9 | 48 MHz (USB OTG / SDMMC) |
| PLLSAIR | HSE ÷ 25 × 288 ÷ 3 ÷ 8 | 12 MHz (LTDC pixel clock) |
| PLLI2SR | HSE ÷ 25 × 200 ÷ 10 | 20 MHz (SAI1 audio clock) |

- Flash: 7 wait‑states, ART Accelerator enabled, Prefetch enabled
- OverDrive: enabled (PWR_SCALE1)
- I‑Cache + D‑Cache: enabled

## Software Dependencies

| Component | Version | Notes |
|---|---|---|
| **STM32Cube FW_F7** | V1.17.4 | HAL library |
| **ARM CMSIS** | 5.6.0 | Core headers, DSP lib |
| **FreeRTOS** | 10.2.1 | CMSIS‑RTOS V2 wrapper, heap_5 |
| **LVGL** | 9.6.0‑dev | RGB565, DMA2D, FreeRTOS port |
| **FatFs** | R0.12c | LFN, re‑entrant, 1 volume |
| **Keil MDK** | 5.32 | ARM Compiler 6 (or 5) |
| **STM32CubeMX** | 6.15.0 | IOC configuration |

## Build Instructions

This project uses **Keil MDK‑ARM** as the primary build system.

1. Install **Keil MDK‑ARM v5.32** (or later).
2. Install **STM32Cube FW_F7 V1.17.4** for the device support pack.
3. Open `MDK-ARM/music.uvprojx` in Keil µVision.
4. Select the target configuration (Debug / Release).
5. Build the project (F7) or download to target (F8).

> A **J‑Link** debugger (or compatible) is expected. Debug settings are pre‑configured in `MDK-ARM/`.

> **⚠ Important:** Regenerating the project with STM32CubeMX overwrites some hand-written code — notably the **FreeRTOS heap memory management** and **LTDC interface** code — which will cause build failures. Review and restore those sections manually after regeneration.

## Memory Map

| Region | Address | Size | Purpose |
|---|---|---|---|
| SDRAM | 0xC0000000–0xC1FFFFFF | 32 MB | External SDRAM (W9825G6KH) |
| LCD framebuffer | 0xC0000000 | ~261 KB | 480 × 272 × 2 (RGB565) |
| LVGL draw buffer | 0xC0000000 + framebuffer | configurable | DMA2D‑accelerated rendering |
| FreeRTOS heap | 0xC1E00000 | 30 MB | heap_5 region |
| ITCM RAM | 0x00000000 | 16 KB | Critical code / ISR |
| DTCM RAM | 0x20000000 | 128 KB | Stack, RTOS objects |
| SRAM1 | 0x20020000 | 368 KB | General purpose |
| SRAM2 | 0x2007C000 | 16 KB | DMA buffers |

## Project Structure

```
music/
├── Core/                          # Application code
│   ├── Inc/                       # Header files
│   │   ├── main.h                 # Common defines, LCD_BL pin
│   │   ├── stm32f7xx_hal_conf.h   # HAL module configuration
│   │   ├── stm32f7xx_it.h         # Interrupt handler declarations
│   │   ├── FreeRTOSConfig.h       # FreeRTOS kernel configuration
│   │   ├── wm8978.h               # WM8978 register map and driver API
│   │   ├── gt9147.h               # GT9147 touch controller driver
│   │   ├── myiic.h                # (Legacy) software I2C on PH4/PH5
│   │   ├── ctiic.h                # Software I2C on PH6/PI3 (touch)
│   │   ├── lcd.h                  # LCD framebuffer buffer definitions
│   │   ├── sdram.h                # SDRAM memory map constants
│   │   ├── log.h                  # UART1 log with FreeRTOS queue
│   │   ├── bsp_lvgl_os_port.h     # LVGL OS port (lvgl_start)
│   │   ├── audio_test.h           # Audio test entry point
│   │   └── test_audio_1s.h        # 1 kHz sine wave PCM data
│   └── Src/                       # Source files
│       ├── main.c                 # Entry point, MX init, task creation
│       ├── freertos.c             # FreeRTOS CMSIS‑RTOS V2 glue
│       ├── stm32f7xx_it.c         # Interrupt handlers
│       ├── stm32f7xx_hal_msp.c    # HAL MSP init/deinit (GPIO, DMA, NVIC)
│       ├── stm32f7xx_hal_timebase_tim.c  # HAL timebase with TIM14
│       ├── system_stm32f7xx.c     # CMSIS system clock setup
│       ├── wm8978.c               # WM8978 driver (I2C2 via HAL)
│       ├── gt9147.c               # GT9147 touch driver
│       ├── myiic.c                # (Legacy) software I2C
│       ├── ctiic.c                # Software I2C for GT9147
│       ├── lcd.c                  # LCD screen saver / fill
│       ├── log.c                  # UART1 log task
│       ├── audio_test.c           # Audio test: 1 kHz sine loop
│       └── bsp_lvgl_os_port.c     # LVGL FreeRTOS task
├── Drivers/                       # CMSIS + STM32F7 HAL
│   ├── CMSIS/
│   └── STM32F7xx_HAL_Driver/
├── FATFS/                         # FatFs file system
│   ├── App/
│   └── Target/
├── Middlewares/
│   └── Third_Party/
│       ├── FreeRTOS/              # FreeRTOS kernel v10.2.1
│       └── FatFs/                 # FatFs R0.12c
├── lvgl/                          # LVGL v9.6.0-dev library
├── MDK-ARM/                       # Keil MDK project files
│   ├── music.uvprojx              # Project file (open with µVision)
│   ├── music.uvoptx               # Option settings
│   └── startup_stm32f767xx.s      # CMSIS startup script
├── lv_conf.h                      # LVGL configuration
├── music.ioc                      # STM32CubeMX project
└── .mxproject                     # CubeMX metadata
```

## Usage

### Quick Start

1. Connect the board via USB‑UART to a terminal (115200 bps or 1 Mbps) to see debug logs.
2. Insert a FAT32‑formatted microSD card (used for saving BMP frames).
3. Power on or press reset.
4. The system will:
   - Initialize clocks, SDRAM, and all peripherals.
   - Mount the SD card (via log).
   - Start the MLX90640 sampling task and the LVGL GUI on the LCD.
   - Show the live thermal image; the **SETTINGS** button opens the options page and
     the **SAVE** button writes the current frame as `0:/THERMAL_<n>.bmp`.

The MLX90640 must be wired to I2C2 (PH4 = SCL, PH5 = SDA) — the same pins that used
to drive the WM8978 codec.

## Key Design Decisions

- **Hardware I2C2 + DMA for the MLX90640** – The original code drove the (now unused)
  WM8978 on I2C2 at ~80 kHz by byte‑polling. The MLX90640 instead runs on the same
  I2C2 at **400 kHz** (timing `0x12102021` from PCLK1 = 54 MHz) and uses **DMA**
  (`DMA1_Stream3`/`DMA1_Stream7`, channel 7) so an entire 768‑pixel frame is clocked
  in with almost no CPU involvement, boosting the effective frame rate.
- **FreeRTOS sampling task** – A dedicated task reads the sensor (blocking on DMA
  completion), combines the two interleaved sub‑frames into a full 32×24 temperature
  matrix, applies bad‑pixel correction and publishes it to a mutex‑protected snapshot.
- **LVGL‑thread rendering** – All LVGL drawing (colour mapping + bilinear upscale) is
  done by an LVGL timer in the single LVGL task, which avoids tearing and keeps the
  sensor I/O completely decoupled from the UI.
- **SDRAM buffers** – The rendered frame buffer and the MLX90640 parameter tables live
  in the external SDRAM (via the FreeRTOS heap_5), leaving the tighter internal RAM
  for the RTOS and LVGL objects.

## License

Distributed under the terms of the **STM32Cube HAL license** and **MIT license** (FreeRTOS, LVGL, FatFs). See respective source headers for details.

## Acknowledgements

- [STMicroelectronics](https://www.st.com) – STM32Cube HAL, CubeMX
- [LVGL](https://lvgl.io) – Embedded GUI library
- [FreeRTOS](https://www.freertos.org) – Real‑time operating system
- [FatFs](http://elm-chan.org/fsw/ff/) – FAT file system module
- [正点原子 (ALIENTEK)](https://www.alientek.com) – APOLLO development board
