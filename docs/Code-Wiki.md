# Code Wiki — STM32F767 音乐播放器

> 本 Wiki 基于 `music-pro/mdk5/music` 工程源码整理，面向后续维护与二次开发。内容覆盖整体架构、模块职责、关键类与函数、依赖关系以及运行方式。

## 项目一句话简介

一个运行在 **ALIENTEK 正点原子 APOLLO STM32F767 开发板** 上的嵌入式音乐播放器：从 **SD 卡（FatFs）** 读取 **WAV / MP3** 文件，经 **WM8978 音频编解码芯片 + SAI1** 输出立体声音频，在 **480×272 RGB565 液晶屏** 上用 **LVGL v9** 提供触摸式图形界面，底层由 **FreeRTOS** 提供多任务调度。

## 核心速览

| 维度 | 说明 |
|---|---|
| MCU | STM32F767IGTx，Cortex-M7 @ 216 MHz |
| RTOS | FreeRTOS v10.2.1（CMSIS-RTOS V2），heap_5 使用外部 SDRAM |
| GUI | LVGL v9.6.0，RGB565，DMA2D 硬件加速 |
| 音频格式 | WAV（PCM/IEEE float）、MP3（Helix 解码器） |
| 音频输出 | WM8978 立体声 DAC，SAI1（I2S Philips）+ DMA2 双缓冲 |
| 存储 | microSD，SDMMC1 4-bit，FatFs R0.12c |
| 触摸 | GT9147 电容触摸，软件 I2C |
| 调试 | USART1 @ 1 Mbps |

## 目录

1. [整体架构](#1-整体架构)
   - 分层架构、线程模型、数据流、核心调用流程、时钟、内存
2. [模块职责与目录结构](#2-模块职责与目录结构)
   - 目录结构、各模块职责、模块间关系
3. [核心类与函数详解](#3-核心类与函数详解)
   - 播放器、解码器框架、WAV/MP3 解码、音频流、播放列表
4. [驱动与应用函数详解](#4-驱动与应用函数详解)
   - WM8978、GT9147、LVGL GUI、FatFs、日志、启动流程
5. [依赖关系](#5-依赖关系)
   - 软件栈、模块间依赖、硬件依赖、时钟与内存依赖
6. [运行方式](#6-运行方式)
   - 构建、烧录、使用、调试与设计决策

## 关键源文件快速索引

| 主题 | 源文件 |
|---|---|
| 播放核心 | `Core/Src/player.c` + `Core/Inc/player.h` |
| 解码器抽象 | `Core/Src/codec_manager.c` + `Core/Inc/codec.h` |
| WAV 解码 | `Core/Src/codec_wav.c` |
| MP3 解码 | `Core/Src/codec_mp3.c` |
| 音频流（SAI/DMA） | `Core/Src/audio_stream.c` + `Core/Inc/audio_stream.h` |
| 文件列表 | `Core/Src/playlist.c` + `Core/Inc/playlist.h` |
| GUI | `Core/Src/player_gui.c` |
| LVGL 任务 | `Core/Src/bsp_lvgl_os_port.c` |
| WM8978 驱动 | `Core/Src/wm8978.c` + `Core/Inc/wm8978.h` |
| 触摸驱动 | `Core/Src/gt9147.c` + `Core/Inc/gt9147.h` |
| SD 挂载 | `FATFS/App/fatfs.c` |
| 启动入口 | `Core/Src/main.c` |

---

# 1. 整体架构

## 1.1 分层架构

整个系统采用「应用层 / 播放核心层 / 音频流与文件系统层 / 硬件抽象层」的四层结构：

```
┌──────────────────────────────────────────────────────────────┐
│  应用层（Application）                                        │
│  main.c（启动 + 建任务）  player_gui.c（LVGL 界面）  playlist.c（文件列表）│
└───────────────▲──────────────────────────▲────────────────────┘
                │ player_xxx() API          │ playlist_xxx() API
┌───────────────┴──────────────────────────┴────────────────────┐
│  播放核心层（Player Core）                                    │
│  player.c（状态机 + 消息循环 + DMA 事件处理）                  │
│  codec_manager.c / codec_wav.c / codec_mp3.c（解码器抽象）     │
└───────────────▲──────────────────────────▲────────────────────┘
                │ codec_ops 接口            │ stream_xxx() API
┌───────────────┴──────────────┬───────────┴────────────────────┐
│  音频流层  audio_stream.c     │  文件系统 FatFs（ff.c）         │
│  SAI1 + DMA2 双缓冲 + PLLI2S  │  SDMMC1 4-bit DMA              │
└───────────────▲──────────────┴───────────▲────────────────────┘
                │ HAL 层                     │ SD 驱动
┌───────────────┴───────────────────────────┴────────────────────┐
│  硬件抽象层（HAL）+ WM8978/GT9147 驱动 + FreeRTOS/LVGL          │
└───────────────────────────────────────────────────────────────┘
```

各层职责：

| 层 | 职责 | 关键约束 |
|---|---|---|
| 应用层 | UI 交互、文件浏览，只调用 player/playlist 的公开 API | 绝不直接触碰底层硬件 |
| 播放核心层 | 通过 `codec_ops` 接口封装解码器，维护播放状态机 | 系统「中枢」，所有播放控制都汇流于此 |
| 音频流层 | 封装 SAI/DMA 硬件细节，仅向上暴露 `stream_open/close/active` | 中断上下文只写全局变量，不调用 `LOG()` |
| 硬件抽象层 | STM32 HAL、WM8978、GT9147、LTDC 等外设驱动 | — |

## 1.2 线程模型

系统启动后共创建以下任务（线程）：

| 任务 | 入口函数 | 优先级 | 栈（word） | 职责 | 生命周期 |
|---|---|---|---|---|---|
| `defaultTask` | `StartDefaultTask` | `osPriorityNormal` | 256×4 | 空任务（CubeMX 生成） | 常驻 |
| `init` | `main_init_task` | 10 | 1024 | 顺序初始化 日志/SD/LVGL/播放器 | 完成即自杀 |
| `sdcard_mount` | `sdcard_mount` | 5 | 1024 | 挂载 SD 卡（必要时格式化） | 挂载后自杀 |
| `task_lvgl` | `task_lvgl` | 7 | 4096 | 调用 `lv_timer_handler` 刷新 GUI | 常驻 |
| `player` | `player_task` | 8 | 4096 | 播放器消息循环 | 常驻 |

> 说明：`log.c` 中定义了 `log_task`，但 `log_task_create()` 只创建了队列与互斥量，**并未真正启动该任务**；`LOG(...)` 直接通过 `vprintf` 轮询写入 USART1，用互斥量保护并发（见第 4.8 节）。

### 任务间通信

- **应用/GUI → 播放器**：调用 `player_xxx()` API，内部经 `post_msg()` 向播放器队列 `s_q` 投递消息。
- **DMA 中断 → 播放器**：`player_dma_evt`（ISR 上下文）→ `xQueueSendFromISR` 投递 `MSG_DMA_M0/M1/ERR`。
- **SD 挂载完成 → 初始化任务**：`sdcard_get_ready()` 轮询标志位，`main_init_task` 等待挂载完成后才初始化播放器。

## 1.3 核心数据流

```
SD 卡（microSD，SDMMC1 4-bit DMA）
   │  f_read
   ▼
FatFs（ff.c）
   │  codec_read_frames → ops->read
   ▼
解码器（WAV 解析 / Helix MP3 解码）
   │  输出交错 int16 立体声 PCM（左,右,左,右...）
   ▼
s_buf[0] / s_buf[1]   （各 512 立体声帧，heap_5 分配，DMA 可访问）
   │  DMA2 Stream1（MEM→PERIPH，循环双缓冲）
   ▼
SAI1_A DR（I2S Philips，16-bit，DMAEN）
   │  MCLK / SCK / FS / SD
   ▼
WM8978 DAC ──► 耳机 / 喇叭
```

## 1.4 核心调用流程

### 1.4.1 系统启动

```
main()
 └─ HAL_Init / SystemClock_Config
 └─ MX_GPIO/DMA/USART1/FMC/LTDC/DMA2D/SDMMC1/FATFS/SAI1/I2C2_Init
 └─ osKernelInitialize → 创建 defaultTask → 创建 main_init_task
 └─ osKernelStart
      └─ main_init_task（最高优先级，最先运行）
           ├─ log_task_create()               # 日志队列/互斥量
           ├─ sdcard_create_task()            # 创建 sdcard_mount 任务
           ├─ GT9147_Init()                   # 触摸初始化
           ├─ lvgl_start()                    # LVGL + 显示/输入移植 + task_lvgl
           ├─ 等待 sdcard_get_ready()==1      # 轮询 SD 挂载完成
           ├─ player_init()                   # 注册解码器/分配缓冲/初始化 WM8978/创建 player_task
           ├─ player_gui_init()               # 创建两个界面 + 刷新定时器
           └─ vTaskDelete(NULL)               # init 任务自毁
```

### 1.4.2 播放（点击列表中的音频文件）

```
GUI 点击 → list_item_click_cb → player_play_index(idx)
  → post_msg(MSG_CMD_PLAY_IDX, idx)           # 投递到播放器队列
  → player_task → play_index(n)
       ├─ 若正在播放：stream_close + close_codec
       ├─ playlist_get(n) → open_codec_path(path)
       │     └─ codec_open_file → codec_find(ext) → f_open → ops->open
       │          （WAV 解析 RIFF；MP3 跳过 ID3/估算时长）
       └─ start_stream()
             ├─ fill_buffer(0) / fill_buffer(1)   # 各解码 512 帧
             │     └─ codec_read_frames → ops->read
             ├─ stream_open(fs, buf0, buf1, 512)  # 配置 PLLI2S/SAI/DMA 并启动
             ├─ s_session++                       # 新会话号
             └─ s_state = PLAYING
```

### 1.4.3 播放主循环（DMA 缓冲回填，最实时关键路径）

```
DMA 播放完 buf[0]
  → DMA2_Stream1_IRQHandler → HAL_DMA_IRQHandler
  → XferCpltCallback = stream_dma_m0_cplt
  → player_dma_evt(STREAM_EVT_M0)              # ISR 上下文
  → xQueueSendFromISR(MSG_DMA_M0, s_session)
  → player_task → process_msg(MSG_DMA_M0)
       ├─ 检查 s_state==PLAYING 且 msg->arg==s_session
       ├─ s_played += 512
       ├─ 若 s_played >= s_written → on_track_end() → play_index(next)
       └─ 否则 fill_buffer(s_write_idx)         # 解码进刚播完的那半缓冲
             └─ s_write_idx ^= 1                # 翻转写指针
```

M1 完成同理（`stream_dma_m1_cplt` → `MSG_DMA_M1`）。

### 1.4.4 暂停 / 恢复

```
player_toggle() → post_msg(MSG_CMD_TOGGLE) → toggle_play()
  PLAYING → PAUSED：stream_close()               # 停止 DMA/SAI
  PAUSED  → PLAYING：start_stream()              # 预填并重启
```

### 1.4.5 切歌（上一首 / 下一首）

```
player_next() → post_msg(MSG_CMD_NEXT) → play_next_internal() → play_index(s_cur_idx + 1)
```

自然播完也走 `on_track_end() → play_index(s_cur_idx + 1)`。上一首 `play_prev_internal()` 向前找最近的可播放音频项。

### 1.4.6 停止

```
player_stop() → post_msg(MSG_CMD_STOP) → stop_play()
  → stream_close + close_codec → s_state=STOPPED, s_cur_idx=-1, s_fs=0
```

### 1.4.7 拖动进度条（Seek）

```
滑块 RELEASED → progress_slider_cb → player_seek_ms(ms)
  → post_msg(MSG_CMD_SEEK_MS, ms)
  → player_task → seek_ms(ms)
       ├─ frame = ms * s_fs / 1000（限制在 total_frames 内）
       ├─ stream_close()                         # 先停输出，避免 DMA 继续播旧缓冲
       ├─ ops->seek(&s_codec, frame)
       │     WAV：f_lseek(data_start + frame*block_align)       # O(1)
       │     MP3：f_lseek(data_start + frame*fsize/total_frames) # O(1)
       ├─ s_base_frames = frame
       └─ start_stream()                         # 重新预填并重启 DMA
```

### 1.4.8 音量

```
音量滑块 → vol_slider_cb → player_set_volume(v)
  → post_msg(MSG_CMD_VOLUME, v) → process_msg
  → WM8978_HPvol_Set(v,v) + WM8978_SPKvol_Set(v)
```

## 1.5 时钟树与动态 PLLI2S

| 时钟 | 来源 | 路径 | 频率 |
|---|---|---|---|
| HSE | 外部 25 MHz 晶振 | — | 25 MHz |
| PLLCLK (SYSCLK) | HSE → PLLM(÷25) × PLLN(×432) ÷ PLLP(÷2) | **216 MHz** |
| HCLK (AHB) | SYSCLK ÷ 1 | 216 MHz |
| PCLK1 (APB1) | SYSCLK ÷ 4 | 54 MHz（定时器 108 MHz） |
| PCLK2 (APB2) | SYSCLK ÷ 2 | 108 MHz（定时器 216 MHz） |
| PLLQ | HSE ÷ 25 × 432 ÷ 9 | 48 MHz（USB OTG / SDMMC） |
| PLLSAIR | HSE ÷ 25 × 288 ÷ 3 ÷ 8 | 12 MHz（LTDC 像素时钟） |
| PLLI2SR | 动态（见下） | 音频时钟 |

- Flash：7 等待周期，ART 加速器使能，预取使能。
- OverDrive：使能（PWR_SCALE1）。
- I-Cache + D-Cache：使能。

**动态 PLLI2S 配置**：不同采样率（44.1k / 48k / 32k …）需要不同的 PLLI2S 分频组合。

- `stream_find_clock`（`audio_stream.c`）在约束 `N ∈ [50,432]`、`Q ∈ [2,15]`、`DivQ ∈ [1,32]`、`MCKDIV ∈ [1,15]` 内穷举，最小化实际采样率误差。
- 结果写入全局变量 `audio_sai_plli2s_n/q/divq`，由 `HAL_SAI_MspInit`（`stm32f7xx_hal_msp.c`）读取，调用 `HAL_RCCEx_PeriphCLKConfig` 重配 PLLI2S。

## 1.6 内存布局

| 区域 | 地址 | 用途 |
|---|---|---|
| SDRAM | `0xC0000000` | LCD 帧缓冲 + LVGL 绘制缓冲 |
| SDRAM | `0xC1E00000`（30 MB） | FreeRTOS heap_5 |
| ITCM | `0x00000000` | 关键代码 / ISR |
| DTCM | `0x20000000`（128 KB） | 栈、RTOS 对象（**不可被 DMA 访问**） |
| SRAM1 | `0x20020000`（368 KB） | 通用 |
| SRAM2 | `0x2007C000`（16 KB） | DMA 缓冲 |

> 播放双缓冲 `s_buf[0/1]` 与解码器上下文均由 `pvPortMalloc`（heap_5）分配，保证 DMA 可访问（避开 DTCM）。见 `Core/Inc/sdram.h` 与 `player.c`。

## 1.7 关键设计决策摘要

1. **DMA 双缓冲（DBM + CIRC）**：`AUDIO_STREAM_HALF_FRAMES = 512`，M0/M1 各触发一次中断，「播一半、填另一半」无缝衔接；HT（半传输）中断被禁用。
2. **会话号防陈旧流**：用 `s_session` 过滤 stop/seek 遗留的 DMA 事件，避免误切歌/停止。
3. **MP3 爆音根因**：早期缓冲欠载导致 `memmove` 覆盖帧头，破坏码流；通过「解码前保证缓冲充足」修复。
4. **DCache 一致性**：LTDC 刷新需「定向 clean」而非全量 clean，否则 HardFault。
5. **FEIF 伪错误**：直接模式（FIFOMode=DISABLE）下 FEIF 不是真实故障，屏蔽 FE 中断，仅 TE/DME 代表真错误。
6. **SDMMC DMA 对齐**：目标缓冲需 4/8 字节对齐，否则错位 1 字节造成爆音（WAV `io_buf` 对齐到 32 字节）。
7. **MP3 seek**：需先跳过 ID3v2 标签（否则封面 JPEG 的 `0xFF 0xE0` 被误判为同步字），并采用 O(1) 字节偏移定位。
8. **stream_close 顺序**：先停 DMA 再禁 SAI，避免 DMA 传输错误中断误报。
9. **ISR 安全**：`LOG()` 使用互斥量，不能在中断里调用；DMA 错误信息只在 ISR 写全局变量，由 player 任务统一打印。

---

# 2. 模块职责与目录结构

## 2.1 目录结构

```
music/
├── Core/                        # 应用层代码
│   ├── Inc/                     # 头文件
│   │   ├── player.h             # 播放器公开 API + 状态机定义
│   │   ├── codec.h              # 解码器抽象接口
│   │   ├── codec_wav.h          # WAV 解码器注册接口
│   │   ├── codec_mp3.h          # MP3 解码器注册接口
│   │   ├── audio_stream.h       # 音频流（DMA/SAI）接口
│   │   ├── playlist.h           # 文件列表接口
│   │   ├── player_gui.h         # LVGL 播放器界面
│   │   ├── wm8978.h             # WM8978 寄存器 + 驱动 API
│   │   ├── gt9147.h             # GT9147 触摸驱动
│   │   ├── ctiic.h              # 触摸软件 I2C（PH6/PI3）
│   │   ├── myiic.h              #（遗留）软件 I2C（PH4/PH5）
│   │   ├── lcd.h                # LCD 帧缓冲/背光定义
│   │   ├── sdram.h              # SDRAM 内存布局常量
│   │   ├── log.h                # UART1 日志
│   │   ├── bsp_lvgl_os_port.h   # LVGL 任务封装（lvgl_start）
│   │   ├── audio_test.h         # 音频测试入口
│   │   ├── tone_1k.h / tone_4k.h        # 1k/4k 正弦波 PCM
│   │   ├── test_audio_1s.h / test_audio_1s_4k.h # 测试音频 PCM
│   │   ├── main.h / stm32f7xx_hal_conf.h / stm32f7xx_it.h
│   │   └── FreeRTOSConfig.h     # FreeRTOS 内核配置
│   └── Src/
│       ├── main.c               # 入口 + 外设初始化 + 建任务
│       ├── freertos.c           # FreeRTOS CMSIS-RTOS V2 胶水
│       ├── player.c             # 播放核心（状态机/消息循环）
│       ├── codec_manager.c      # 解码器注册/查找
│       ├── codec_wav.c          # WAV 解码器
│       ├── codec_mp3.c          # MP3 解码器（Helix）
│       ├── audio_stream.c       # SAI1 + DMA2 双缓冲音频流
│       ├── playlist.c           # SD 卡目录扫描
│       ├── player_gui.c         # LVGL 播放器 UI
│       ├── bsp_lvgl_os_port.c   # LVGL 显示/输入移植 + task_lvgl
│       ├── wm8978.c             # WM8978 驱动
│       ├── gt9147.c             # GT9147 触摸驱动
│       ├── ctiic.c              # 触摸软件 I2C
│       ├── myiic.c              #（遗留）软件 I2C
│       ├── lcd.c                # LCD 屏保/填充
│       ├── log.c                # UART1 日志
│       ├── audio_test.c         # 音频测试（1k 正弦循环）
│       ├── stm32f7xx_hal_msp.c  # HAL MSP（GPIO/DMA/NVIC/PLLI2S）
│       ├── stm32f7xx_it.c       # 中断处理
│       └── system_stm32f7xx.c   # CMSIS 系统时钟
├── Drivers/                     # CMSIS + STM32F7 HAL
├── FATFS/
│   ├── App/fatfs.c              # FatFs 应用（挂载/格式化/就绪标志）
│   └── Target/                  # 底层驱动（sd_diskio / bsp_driver_sd 等）
├── Middlewares/
│   ├── Third_Party/FreeRTOS/    # FreeRTOS v10.2.1
│   ├── Third_Party/FatFs/       # FatFs R0.12c
│   └── helix_mp3/               # Helix MP3 解码器
├── lvgl/                        # LVGL v9.6 库
├── MDK-ARM/                     # Keil 工程（music.uvprojx 等）
├── lv_conf.h                    # LVGL 配置
└── music.ioc                    # CubeMX 工程
```

## 2.2 模块职责一览

| 模块 | 源文件 | 职责 |
|---|---|---|
| 启动入口 | `Core/Src/main.c` | 时钟/外设初始化、创建 `init` 与 `defaultTask`、串起整个初始化序列 |
| 播放核心 | `Core/Src/player.c` | 播放状态机、消息队列循环、DMA 事件分发、缓冲管理 |
| 解码器框架 | `Core/Inc/codec.h` + `Core/Src/codec_manager.c` | 定义 `codec_ops_t` 抽象，注册/按扩展名查找/打开文件 |
| WAV 解码 | `Core/Src/codec_wav.c` | RIFF 头解析、8/16/24/32-bit 与 float 转 int16 立体声、Seek |
| MP3 解码 | `Core/Src/codec_mp3.c` | 封装 Helix，ID3 标签处理、容错帧解码、O(1) Seek |
| 音频流 | `Core/Src/audio_stream.c` | SAI1 + DMA2 双缓冲、动态 PLLI2S、DMA 错误诊断 |
| 文件列表 | `Core/Src/playlist.c` | 当前目录管理、目录扫描排序、进出目录 |
| GUI | `Core/Src/player_gui.c` | LVGL 双界面（文件列表页 / 播放器页）、进度与音量交互 |
| LVGL 移植 | `Core/Src/bsp_lvgl_os_port.c` | `lv_init` + 显示/输入移植 + `task_lvgl` 任务 |
| WM8978 驱动 | `Core/Src/wm8978.c` | 编解码芯片寄存器读写与通道/音量/EQ/I2S 配置 |
| 触摸驱动 | `Core/Src/gt9147.c` + `ctiic.c` | 电容触摸扫描，软件 I2C 通信 |
| SD 挂载 | `FATFS/App/fatfs.c` | SD 卡挂载、无文件系统时格式化、就绪标志 |
| 日志 | `Core/Src/log.c` | `LOG(...)` 通过 `vprintf` 写 USART1 |
| HAL MSP | `Core/Src/stm32f7xx_hal_msp.c` | GPIO/DMA/NVIC/PLLI2S 等底层引脚与时钟配置 |

## 2.3 模块间关系（依赖方向）

```
            player_gui.c (LVGL)        playlist.c
                     │  │                  │
                     │  └─ player_xxx()    └─ FatFs
                     ▼
                 player.c  ◄────────── playlist.c（取文件项/open 路径）
                  │    │
     codec_ops    │    │ stream_xxx()
       (调用)     ▼    ▼
      codec_wav.c/   audio_stream.c ──► SAI1/DMA2/PLII2S (HAL)
      codec_mp3.c        │
          │              └─► player_dma_evt()（ISR 回调）
          └─ codec_manager.c ── codec.h 抽象
                 │
                 └─ FatFs (f_open/f_read/f_lseek) ── SDMMC1 (HAL)
```

依赖要点：

- `player.c` 是「中枢」：向上对 GUI 暴露控制 API，向下通过 `codec_ops` 驱动解码器、通过 `stream_xxx` 驱动音频流。
- `codec_wav.c` / `codec_mp3.c` 都只实现 `codec_ops_t` 接口，对 `player.c` 完全透明，新增格式只需 `codec_register()`。
- `audio_stream.c` 不依赖 `player.c`，仅通过 `stream_set_evt_cb()` 注册的回调（`player_dma_evt`）在 ISR 里向播放器投递事件。
- `playlist.c` 直接依赖 FatFs，与 player 之间通过 `playlist_get/count/cwd` 交换数据。

## 2.4 各模块详细说明

### 2.4.1 播放核心 `player.c`

维护 `player_state_t` 状态机（`IDLE → PLAYING / PAUSED / STOPPED`），核心变量：

```c
static volatile player_state_t s_state;   // 播放状态
static volatile uint32_t s_session;       // 会话号，用于丢弃陈旧 DMA 事件
static codec_t s_codec;                   // 当前解码器实例
static int16_t *s_buf[2];                 // 双缓冲（每半 512 立体声帧）
static volatile uint32_t s_written;       // 已写入 DMA 的帧数
static volatile uint32_t s_played;        // 已由 DMA 播出的帧数
static uint32_t s_base_frames;            // seek 偏移帧数
```

`player_task` 阻塞在 `xQueueReceive` 上，由 `process_msg` 分派，涵盖播放/暂停/切歌/停止/seek/音量以及 DMA M0/M1/错误三类事件。

### 2.4.2 音频流 `audio_stream.c`

对外公开 `stream_init / stream_set_evt_cb / stream_open / stream_close / stream_active`。核心职责是「按目标采样率重配 PLLI2S + SAI，并启动 DMA2 双缓冲循环传输」。

### 2.4.3 解码器框架 + WAV/MP3

`codec_ops_t` 定义解码器的统一行为（`open/read/seek/close`），所有解码器统一输出**交错 int16 立体声 PCM**。WAV 支持 PCM 与 IEEE float；MP3 使用 Helix 解码器，处理 ID3v2 标签与容错。

### 2.4.4 文件列表 `playlist.c`

维护当前目录 `s_cwd` 与 `playlist_item_t[]`（上限 `PLAY_MAX_ITEMS=200`），目录优先、按名称字典序排序，识别 `.wav/.mp3` 为音频。

### 2.4.5 GUI `player_gui.c`

两个界面：文件列表页（`Up / Refresh / Player` 按钮 + 可滚动列表）与播放器页（标题、状态、进度条、控制按钮、音量条、返回）。500 ms 定时器刷新进度与状态。

### 2.4.6 WM8978 / GT9147 / FatFs / 日志

分别负责音频编解码芯片控制、电容触摸扫描、SD 卡挂载、串口日志输出，详见第 4 章。

---

# 3. 核心类与函数详解

本章覆盖：播放器、解码器框架、WAV/MP3 解码器、音频流、播放列表。所有函数签名均来自对应头文件。

## 3.1 播放器 `player.h` / `player.c`

源文件：`Core/Inc/player.h`、`Core/Src/player.c`

### 3.1.1 状态机

```c
typedef enum {
    PLAYER_STATE_IDLE = 0,
    PLAYER_STATE_PLAYING,
    PLAYER_STATE_PAUSED,
    PLAYER_STATE_STOPPED
} player_state_t;
```

### 3.1.2 状态结构体

```c
typedef struct {
    player_state_t state;
    int      cur_idx;        /* 当前播放的音频索引（playlist 下标） */
    uint32_t pos_ms;         /* 当前播放位置 */
    uint32_t duration_ms;    /* 当前曲目总时长 */
    uint32_t sample_rate;
    char     title[128];
} player_status_t;
```

### 3.1.3 公开 API

| 函数 | 说明 |
|---|---|
| `int player_init(void)` | 初始化：注册解码器、分配双缓冲、初始化 WM8978、创建播放线程 |
| `int player_play_index(int idx)` | 播放播放列表中第 `idx` 项（须为音频） |
| `int player_play_path(const char *path)` | 按路径播放 |
| `int player_toggle(void)` | 播放 / 暂停切换 |
| `int player_next(void)` | 下一首 |
| `int player_prev(void)` | 上一首 |
| `int player_stop(void)` | 停止 |
| `int player_seek_ms(uint32_t ms)` | 跳转到 `ms` 毫秒处 |
| `int player_set_volume(uint8_t vol)` | 设置音量 `0~63` |
| `int player_get_status(player_status_t *st)` | 读取播放状态 |

> 除 `player_get_status` 外，其余控制接口都是**异步**的：它们仅通过 `post_msg()` 向播放器队列投递消息（`player.c` 内部 `player_msg_t` 的 `type + arg`），真正的动作在 `player_task` 里执行。因此可在任意任务 / 回调中安全调用。

### 3.1.4 内部消息类型

```c
typedef enum {
    MSG_DMA_M0 = 0,   MSG_DMA_M1,   MSG_DMA_ERR,       // DMA 事件（ISR 投递）
    MSG_CMD_PLAY_IDX, MSG_CMD_PLAY_PATH,
    MSG_CMD_TOGGLE,   MSG_CMD_NEXT, MSG_CMD_PREV,
    MSG_CMD_STOP,     MSG_CMD_SEEK_MS, MSG_CMD_VOLUME
} player_msg_type_t;
```

### 3.1.5 内部静态函数

| 函数 | 职责 |
|---|---|
| `codec_read_frames` | 封装 `s_codec.ops->read` |
| `fill_buffer(idx)` | 解码一满半缓冲（512 帧），EOF 后补零，记录回填耗时诊断 |
| `close_codec` | 调用 `ops->close` 并清空 `s_codec` |
| `start_stream` | 预填两个半缓冲 → `stream_open` → `s_session++` → 置 `PLAYING` |
| `open_codec_path(path)` | `codec_open_file` 并填充 `s_info/s_fs/s_dur_ms/s_title` |
| `play_index(n)` | 播放第 `n` 个音频项（跳过目录/非音频） |
| `play_path(path)` | 按路径播放 |
| `play_next_internal` / `play_prev_internal` | 切歌内部实现 |
| `on_track_end` | 自然播完 → 播放下一首 |
| `toggle_play` / `stop_play` / `seek_ms` | 暂停恢复 / 停止 / 拖动 seek |
| `player_dma_evt` | ISR 上下文回调：把 M0/M1/ERR 转为消息 `xQueueSendFromISR` |
| `process_msg` | 消息分发核心 |
| `player_task` | 播放器线程主循环（含 2 s 诊断日志） |
| `post_msg` | 对外 API 的公共投递封装 |

### 3.1.6 会话号机制（关键）

`player.c` 中 `s_session` 在每次 `start_stream()` 时自增。ISR 里 `player_dma_evt` 把「当前会话号」塞进消息 `m.arg`；`process_msg` 处理 `MSG_DMA_M0/M1/ERR` 时若 `msg->arg != s_session` 则丢弃。这样 stop/seek 关闭旧流时残留的 DMA 中断不会误触发切歌或停止。

## 3.2 解码器框架 `codec.h` / `codec_manager.c`

源文件：`Core/Inc/codec.h`、`Core/Src/codec_manager.c`

### 3.2.1 返回状态

```c
typedef enum {
    CODEC_OK = 0,              // 成功
    CODEC_ERR,                 // 通用错误
    CODEC_END,                 // 数据流播放到末尾（正常结束）
    CODEC_ERR_UNSUPPORTED,     // 不支持的格式/参数
    CODEC_ERR_IO,              // 文件读写错误
    CODEC_ERR_PARAM            // 非法参数
} codec_status_t;
```

### 3.2.2 音频格式信息

```c
typedef struct {
    uint32_t sample_rate;      // 采样率 Hz
    uint16_t channels;         // 1=单声道 2=立体声
    uint16_t bits_per_sample;  // 原始位深 8/16/24/32
    uint32_t total_frames;     // 总帧数（未知填 0）
    uint32_t duration_ms;      // 总时长 ms
    uint32_t bit_rate;         // 平均码率 bps（未知填 0）
} codec_info_t;
```

### 3.2.3 解码器接口 `codec_ops_t`

```c
typedef struct codec_ops {
    const char *name;          // 解码器名称，如 "wav"
    const char **ext;          // 支持的扩展名（小写，不带点，NULL 结尾）
    codec_status_t (*open)(codec_t *c, FIL *fp, codec_info_t *info);
    codec_status_t (*read)(codec_t *c, int16_t *pcm, uint32_t frames, uint32_t *got);
    codec_status_t (*seek)(codec_t *c, uint32_t frame);
    void (*close)(codec_t *c);
} codec_ops_t;
```

> 约定：所有解码器统一输出**交错 int16 立体声 PCM**（左,右,左,右…）；单声道源内部复制到双声道；位深 ≠ 16 时内部转换。

### 3.2.4 解码器实例

```c
typedef struct codec {
    const codec_ops_t *ops;    // 所属解码器
    void *priv;                // 解码器私有数据
    FIL  fp;                   // 内嵌文件句柄
} codec_t;
```

### 3.2.5 框架函数

| 函数 | 说明 |
|---|---|
| `codec_register(const codec_ops_t *ops)` | 注册解码器（去重，上限 8） |
| `codec_find(const char *ext)` | 按扩展名查找，未找到返回 `NULL` |
| `codec_open_file(codec_t*, const char *path, codec_info_t*)` | 便捷封装：解析扩展名 → `f_open` → `ops->open` |

`codec_manager.c` 内部：静态数组 `s_ops[CODEC_MAX_REG=8]` 保存注册表；`codec_open_file` 会 `strrchr` 找扩展名、统一转小写，再匹配注册表。

## 3.3 WAV 解码器 `codec_wav.c`

源文件：`Core/Src/codec_wav.c`（注册接口 `codec_wav_register()`）

### 3.3.1 上下文

```c
typedef struct {
    uint32_t data_start;      // data 块起始文件偏移
    uint32_t data_bytes;      // data 块剩余字节
    uint16_t channels;
    uint16_t bits;
    uint16_t fmt;             // WAVE_FORMAT_*
    uint32_t block_align;     // 每帧字节数
    uint8_t  used;
    uint8_t  reserved[11];    // 用于对齐（见下）
    uint8_t  io_buf[WAV_IO_BYTES];  // 4096 字节 IO 缓冲
} wav_ctx_t;
```

### 3.3.2 关键函数

| 函数 | 说明 |
|---|---|
| `wav_open` | 解析 RIFF 头，遍历 `fmt `/`data` 子块，记录 `data_start/data_bytes/block_align`；支持 8/16/24/32-bit 与 IEEE float |
| `wav_read` | 按 `block_align` 读取，逐采样转成 int16，拆分左/右声道 |
| `wav_seek` | O(1)：`f_lseek(data_start + frame*block_align)` |
| `wav_close` | 释放 `wav_ctx_t` |

**关键细节（内存对齐）**：`io_buf` 前有 `reserved[11]`，使 `io_buf` 在结构体内 32 字节对齐；配合 `pvPortMalloc` 的 8 字节对齐基址，保证 SDMMC DMA 目标缓冲对齐，避免错位 1 字节导致爆音。

采样转换 `wav_sample_16`：8 位偏移 −128 后左移 8；16 位直接取；24 位右移 8；32 位右移 16。

## 3.4 MP3 解码器 `codec_mp3.c`（Helix）

源文件：`Core/Src/codec_mp3.c`（注册接口 `codec_mp3_register()`）

### 3.4.1 上下文

```c
typedef struct {
    HMP3Decoder   dec;
    unsigned char io[MP3_IO_BYTES];   // 输入环形区
    unsigned char *readptr;
    int           bytesleft;
    int           eof;
    int           nChans;
    int           tmp_n;          // 当前解码帧输出样本总数
    int           tmp_pos;        // 已输出样本索引
    int16_t       tmp[MP3_PCM_MAX]; // 一帧 PCM（MPEG1 立体声 1152*2）
    uint32_t      fsize;          // 音频数据总字节数（不含 ID3）
    uint32_t      data_start;     // 音频数据起始偏移（跳过 ID3v2）
    uint32_t      total_frames;   // 估算总帧数（CBR 精确，VBR 近似）
    uint32_t      played_frames;
    uint8_t       used;
} mp3_ctx_t;
```

### 3.4.2 关键函数

| 函数 | 说明 |
|---|---|
| `mp3_fill` | 把 `io` 剩余字节前移并从文件补充；EOF 置位 |
| `mp3_decode_frame` | 容错解码一帧到 `tmp`：同步字搜索、`INDATA/MAINDATA_UNDERFLOW` 重试、失败跳字节再 `FindSyncWord` |
| `mp3_open` | 初始化 Helix，检测并跳过 **ID3v2 标签**，记录 `data_start`，估算时长/总帧数，预读定位首帧同步字 |
| `mp3_read` | 输出 PCM（跨帧边界），单声道复制为双声道 |
| `mp3_seek` | O(1) 字节偏移：`byte_off = frame*fsize/total_frames` → `f_lseek(data_start+byte_off)`；重初始化解码器 |
| `mp3_close` | `MP3FreeDecoder` + 释放上下文 |

**关键设计**：

- **ID3v2 标签跳过**：`mp3_open` 读前 10 字节判断 `"ID3"`，按 synchsafe 整数计算标签长度并 `f_lseek` 跳过（`data_start = 10 + id3_size`），否则封面 JPEG 的 `0xFF 0xE0` 会被误判为同步字输出噪声。
- **位储备（bit reservoir）**：从帧边界起播时首帧可能返回 `MAINDATA_UNDERFLOW`（引用了上一帧主数据），解码器自动跳过，偏差 < 1 帧。
- **爆音修复**：`mp3_decode_frame` 在每帧解码前若 `bytesleft < 2048` 就提前 `mp3_fill`，避免帧头被 `memmove` 覆盖。

## 3.5 音频流 `audio_stream.h` / `audio_stream.c`

源文件：`Core/Inc/audio_stream.h`、`Core/Src/audio_stream.c`

### 3.5.1 常量与事件类型

```c
#define AUDIO_STREAM_HALF_FRAMES   512U   // 半缓冲立体声帧数

#define STREAM_EVT_M0   0U   // M0 缓冲传输完成
#define STREAM_EVT_M1   1U   // M1 缓冲传输完成
#define STREAM_EVT_ERR  2U   // DMA 错误

typedef void (*stream_evt_fn)(uint32_t evt, void *arg);
```

### 3.5.2 公开 API

| 函数 | 说明 |
|---|---|
| `void stream_init(void)` | 初始化（清回调与 active 标志） |
| `void stream_set_evt_cb(stream_evt_fn fn, void *arg)` | 注册 DMA 事件回调（ISR 上下文调用 `fn`） |
| `int stream_open(uint32_t fs, int16_t *buf0, int16_t *buf1, uint32_t half_frames)` | 按采样率重配 SAI/PLLI2S，启动双缓冲 DMA 循环播放，成功返回 0 |
| `void stream_close(void)` | 停止 DMA 并关闭流 |
| `int stream_active(void)` | 是否正在播放（DMA 已启动未关闭） |

另有诊断用全局变量（ISR 中写入，player 任务打印）：`s_dma_err_code/fe/dme/te/tc/state/cr/fcr/isr/ndtr`。

### 3.5.3 内部函数与关键逻辑

| 函数 | 说明 |
|---|---|
| `stream_find_clock` | 穷举 `N[50,432]`、`Q[2,15]`、`DivQ[1,32]`、`MCKDIV[0,15]`，最小化采样率误差，模拟 HAL 的 MCKDIV 取整 |
| `stream_dma_m0_cplt` / `stream_dma_m1_cplt` | M0/M1 完成回调 → 投递 `STREAM_EVT_M0/M1` |
| `stream_dma_error` | 只写全局诊断变量；仅 TE/DME 构成真错误时才上报 `STREAM_EVT_ERR`（FEIF 伪错误忽略） |

**`stream_open` 关键步骤**：

1. `stream_find_clock` 搜索最接近目标采样率的 PLLI2S 组合；
2. 写入全局 `audio_sai_plli2s_n/q/divq`（供 `HAL_SAI_MspInit` 使用）；
3. `HAL_SAI_DeInit` + `HAL_SAI_Init` 重配 SAI 与 PLLI2S；
4. 挂 DMA 回调（双缓冲循环模式），HT 回调置 `NULL` 禁用半传输中断；
5. `HAL_DMAEx_MultiBufferStart_IT` 启动双缓冲 DMA（半字数 = `half_frames * 2`）；
6. 清除 FE 中断标志（直接模式 FEIF 为伪错误）；
7. 使能 SAI `DMAEN` 与 `__HAL_SAI_ENABLE`。

**DMA 双缓冲事件映射**（F7 DMA DBM+CIRC 模式）：

- M0 完成 → `CT=1` → `XferCpltCallback` → `STREAM_EVT_M0`
- M1 完成 → `CT=0` → `XferM1CpltCallback` → `STREAM_EVT_M1`

**`stream_close` 顺序**：先 `HAL_DMA_Abort` 停 DMA，再 `__HAL_SAI_DISABLE` 禁 SAI（顺序颠倒会触发 DMA 传输错误中断误报）。

**ISR 安全**：`stream_dma_error` 不调用 `LOG()`（互斥量非 ISR 安全），只记录到全局变量。

## 3.6 播放列表 `playlist.h` / `playlist.c`

源文件：`Core/Inc/playlist.h`、`Core/Src/playlist.c`

### 3.6.1 常量与结构体

```c
#define PLAY_MAX_ITEMS     200
#define PLAY_NAME_MAX      128
#define PLAY_PATH_MAX      256

typedef struct {
    char     name[PLAY_NAME_MAX];
    char     path[PLAY_PATH_MAX];
    uint32_t size;
    uint8_t  is_dir;
    uint8_t  is_audio;
} playlist_item_t;
```

### 3.6.2 公开 API

| 函数 | 说明 |
|---|---|
| `void playlist_init(void)` | 初始化当前目录 `/`，分配条目表 |
| `int playlist_scan(void)` | 重扫当前目录，返回条目数（含目录） |
| `int playlist_enter(int idx)` | 进入第 `idx` 项（须为目录），成功返回新条目数，失败 −1 |
| `int playlist_up(void)` | 返回上级目录，已在根目录返回 −1 |
| `int playlist_count(void)` | 当前条目数 |
| `const playlist_item_t *playlist_get(int idx)` | 取第 `idx` 项 |
| `const char *playlist_cwd(void)` | 当前目录路径 |

**排序规则**：内部 `insert_sorted()` 目录优先，再按名称字典序插入。音频识别 `is_audio_ext()` 匹配 `.wav/.mp3`。

---

# 4. 驱动与应用函数详解

本章覆盖：WM8978 音频编解码驱动、GT9147 触摸驱动、LVGL GUI 与任务、FatFs 挂载、日志，以及启动流程。

## 4.1 WM8978 音频编解码驱动 `wm8978.h` / `wm8978.c`

源文件：`Core/Inc/wm8978.h`、`Core/Src/wm8978.c`

控制方式：**硬件 I2C2**（PH4/PH5，AF4 开漏），替换了早期位操作 I2C。设备 7 位地址 `0x1A`，共 58 个寄存器。

### 4.1.1 关键寄存器

仅列出本项目常用的（完整见头文件）：

| 寄存器 | 地址 | 说明 |
|---|---|---|
| `WM8978_REG_RESET` | 0 | 软复位 |
| `WM8978_REG_POWER1/2/3` | 1/2/3 | 电源管理 |
| `WM8978_REG_AUDIO_IF` | 4 | 音频接口（I2S 格式/位宽） |
| `WM8978_REG_CLOCK` | 6 | 时钟控制 |
| `WM8978_REG_ADC_DAC_CTRL` | 10 | ADC/DAC 控制 |
| `WM8978_REG_OUTPUT_CTRL` | 49 | 输出配置 |
| `WM8978_REG_HP_LEFT/RIGHT_VOL` | 52/53 | 左右耳机音量 |
| `WM8978_REG_SPK_LEFT/RIGHT_VOL` | 54/55 | 左右喇叭音量 |

### 4.1.2 关键函数

| 函数 | 说明 |
|---|---|
| `uint8_t WM8978_Init(void)` | 芯片初始化 |
| `uint8_t WM8978_Write_Reg(uint8_t reg, uint16_t val)` | 写 9 位寄存器值 |
| `uint16_t WM8978_Read_Reg(uint8_t reg)` | 读寄存器（**返回本地缓存**，硬件不支持回读） |
| `void WM8978_ADDA_Cfg(uint8_t dacen, uint8_t adcen)` | DAC/ADC 使能 |
| `void WM8978_Input_Cfg(micen, lineinen, auxen)` | 输入通道配置 |
| `void WM8978_Output_Cfg(dacen, bpsen)` | 输出通道配置 |
| `void WM8978_I2S_Cfg(uint8_t fmt, uint8_t len)` | I2S 接口格式/位宽 |
| `void WM8978_HPvol_Set(uint8_t voll, uint8_t volr)` | 耳机音量 0~63（0 自动静音） |
| `void WM8978_SPKvol_Set(uint8_t volx)` | 喇叭音量 0~63 |
| `void WM8978_MIC_Gain / LINEIN_Gain / AUX_Gain` | 各输入增益 |
| `void WM8978_3D_Set(uint8_t depth)` | 3D 环绕 0~15 |
| `void WM8978_EQ_3D_Dir(uint8_t dir)` | EQ/3D 作用方向 |
| `void WM8978_EQ1..EQ5_Set(cfreq, gain)` | 五段 EQ 参数 |

**I2S 格式宏**：`WM8978_I2S_FMT_LSB/MSB/PHILIPS/PCM`；位宽 `WM8978_I2S_LEN_16/20/24/32BIT`。

> 播放器固定配置（见 `player_init`）：I2S Philips、16-bit，耳机 + 喇叭输出。

## 4.2 GT9147 触摸驱动 `gt9147.h` / `gt9147.c` + `ctiic.c`

源文件：`Core/Inc/gt9147.h`、`Core/Src/gt9147.c`、`Core/Inc/ctiic.h`、`Core/Src/ctiic.c`

通信方式：软件 I2C（PH6 = SCL，PI3 = SDA）；复位脚 PI8；中断脚 PH7。

### 4.2.1 结构体

```c
typedef struct {
    uint8_t  touch_id;   // 触摸点 ID（0~4）
    uint16_t x;          // X 坐标（0~4095）
    uint16_t y;          // Y 坐标（0~4095）
    uint8_t  pressure;   // 压力
    uint8_t  area;       // 面积
    uint8_t  valid;      // 有效标志
} GT9147_Touch_Point_t;

typedef struct {
    uint8_t            touch_num;    // 触摸点数量（0~5）
    GT9147_Touch_Point_t point[5];
} GT9147_Touch_Data_t;
```

### 4.2.2 关键函数

| 函数 | 说明 |
|---|---|
| `uint8_t GT9147_Init(void)` | 初始化（校验 IC 型号），返回 0 成功 / 1 失败 |
| `uint8_t GT9147_Send_Cfg(uint8_t mode)` | 发送配置（mode=1 写 FLASH） |
| `uint8_t GT9147_WR_Reg(reg, buf, len)` | 写寄存器 |
| `void GT9147_RD_Reg(reg, buf, len)` | 读寄存器 |
| `GT9147_Touch_Data_t GT9147_Scan_Touch(void)` | 主动扫描触摸，最多 5 点 |

> 主循环 / LVGL 输入回调通过 `GT9147_Scan_Touch()` 轮询触摸，读完后清状态寄存器标志避免重复读取同帧数据。

## 4.3 LVGL GUI `player_gui.c` 与任务 `bsp_lvgl_os_port.c`

源文件：`Core/Src/player_gui.c`、`Core/Src/bsp_lvgl_os_port.c`

### 4.3.1 LVGL 任务

`bsp_lvgl_os_port.c`：

- `void lvgl_start(void)`：`lv_init()` → `lv_port_disp_init()` → `lv_port_indev_init()` → `lv_tick_set_cb(xTaskGetTickCount)` → 创建 `task_lvgl`（优先级 7，栈 4096）。
- `void task_lvgl(void*)`：循环 `lv_timer_handler()` 并 `vTaskDelay` 刷新 GUI。

### 4.3.2 两个界面

`player_gui.c` 维护两个屏（`s_scr_list` 文件列表页、`s_scr_player` 播放器页）：

- **文件列表页**：`Up / Refresh / Player` 按钮 + 可滚动列表。点击目录进入，点击音频文件播放。
- **播放器页**：标题、状态标签、进度滑块、控制按钮（上一首/播放暂停/下一首/停止）、音量滑块、返回。

### 4.3.3 关键回调

| 回调 / 函数 | 说明 |
|---|---|
| `list_item_click_cb` | 列表项点击：目录则 `playlist_enter`，音频则 `player_play_index` 并切到播放页 |
| `refresh_list` | `playlist_scan` + 重建列表控件 |
| `progress_slider_cb` | 进度条：`LV_EVENT_PRESSED` 置拖动标志；`LV_EVENT_RELEASED` 计算目标毫秒并 `player_seek_ms` |
| `vol_slider_cb` | 音量滑块 → `player_set_volume` |
| `refresh_cb`（500 ms 定时器） | 调用 `player_get_status` 刷新进度与状态 |

> 关键细节：进度条拖动用全局 `s_ui_dragging` 标志，避免定时器在拖动过程中覆盖滑块位置；临界区用 `lv_lock/lv_unlock` 保护（与 LVGL OS 集成配合）。

## 4.4 FatFs 挂载 `fatfs.c`

源文件：`FATFS/App/fatfs.c`（头 `FATFS/App/fatfs.h`）

| 函数 / 变量 | 说明 |
|---|---|
| `MX_FATFS_Init(void)` | 链接 SD 驱动：`FATFS_LinkDriver(&SD_Driver, SDPath)` |
| `void sdcard_mount(void*)` | 挂载任务：`f_mount`，无文件系统时 `f_mkfs` 格式化后重挂；成功置 `sdcard_ready=1`，随后自毁 |
| `void sdcard_create_task(void)` | 创建 `sdcard_mount` 任务（优先级 5，栈 1024） |
| `uint8_t sdcard_get_ready(void)` | 返回挂载就绪标志（`main_init_task` 轮询） |
| `DWORD get_fattime(void)` | FatFs 时间戳回调（当前返回 0） |

**挂载流程**：

```
sdcard_mount
  ├─ pvPortMalloc(8KB 工作缓冲)
  ├─ f_mount(&SDFatFS, SDPath, 1)
  │     ├─ FR_NO_FILESYSTEM → f_mkfs(FM_FAT32) → 卸载再挂载 → ready=1
  │     ├─ FR_OK           → ready=1
  │     └─ 其他           → 报错
  └─ vTaskDelete(NULL)
```

## 4.5 日志 `log.c`

源文件：`Core/Src/log.c`（头 `Core/Inc/log.h`）

- `LOG(...)` 宏：使用 `vprintf` + `fputc` 轮询写 USART1（1 Mbps），互斥量保护并发访问。
- 调度器启动前直接输出；`log_task_create()` 只创建队列与互斥量，不真正启动日志任务。
- **注意**：`LOG()` 使用 FreeRTOS 互斥量，**不可在中断上下文调用**（会导致死锁）——DMA 错误信息由 ISR 写全局变量，player 任务统一打印。

## 4.6 启动入口 `main.c`

源文件：`Core/Src/main.c`

### 4.6.1 `main()`

```
SCB_EnableICache()
  → HAL_Init()
  → SystemClock_Config()
  → MX_GPIO/DMA/USART1/FMC/LTDC/DMA2D/SDMMC1/FATFS/SAI1/I2C2_Init
  → osKernelInitialize()
  → osThreadNew(StartDefaultTask, ...)          // defaultTask
  → xTaskCreate(main_init_task, "init", 1024, NULL, 10, NULL)
  → osKernelStart()
```

### 4.6.2 `main_init_task()`

```
log_task_create()
  → sdcard_create_task()
  → GT9147_Init()
  → lvgl_start()
  → 等待 sdcard_get_ready()==1
  → player_init()
  → player_gui_init()
  → vTaskDelete(NULL)
```

### 4.6.3 外设句柄

`main.c` 定义全局外设句柄：`hdma2d / hi2c2 / hltdc / hsai_BlockA1 / hdma_sai1_a / hsd1 / hdma_sdmmc1_rx/tx / huart1 / hsdram1`。

### 4.6.4 时钟与外设关键初始化参数

- `SystemClock_Config`：HSE 25 MHz，PLLM=25、PLLN=432、PLLP=2 → SYSCLK 216 MHz，PLLQ=9、PLLR=2；OverDrive 使能；Flash 7 等待。
- SAI1：`SAI_MODEMASTER_TX`，标准 I2S 每声道 32 位、帧长 64（对齐正点原子例程），`DataSize 16`，两个槽。
- SDMMC1：初始化 `BusWide 1B`（DMA 传输时在驱动/`HAL_SAI` 上下文切 4-bit，实际见 `bsp_driver_sd.c`）。
- LTDC：480×272 RGB565，帧缓冲地址 `0xC0000000`（`FBStartAdress = 3221225472`）。
- USART1：1 Mbps。

### 4.6.5 调试性辅助函数

| 函数 | 说明 |
|---|---|
| `SDRAM_Initialization_sequence` | SDRAM 上电初始化序列 |
| `FMC_SDRAM_WriteBuffer / ReadBuffer` | 字节级 SDRAM 读写 |
| `sdram_test` | SDRAM 读写自检 |
| `lcd_buffer_fill` | LCD 帧缓冲填色 |
| `touch_test` | 触摸扫描测试（打印坐标） |
| `lcd_test` / `lvgl_test` | 屏保 / LVGL 控件测试 |
| `SD_CardTestTask` / `SD_TestTaskCreate` | SD 卡读写测试任务 |

这些辅助函数默认不参与正式播放流程，主要用于分阶段调试。

---

# 5. 依赖关系

## 5.1 软件栈与第三方库

| 组件 | 版本 | 说明 |
|---|---|---|
| STM32Cube FW_F7 | V1.17.4 | HAL 库 |
| ARM CMSIS | 5.6.0 | Core 头文件 / DSP |
| FreeRTOS | 10.2.1 | CMSIS-RTOS V2 封装，heap_5 |
| LVGL | 9.6.0-dev | RGB565，DMA2D，FreeRTOS 移植 |
| FatFs | R0.12c | LFN，可重入，单卷 |
| Helix MP3 | （`Middlewares/helix_mp3`） | MP3 解码 |
| Keil MDK | 5.32 | ARM Compiler 6/5 |
| STM32CubeMX | 6.15.0 | IOC 配置 |

## 5.2 模块间依赖（代码级）

以下为 `#include` 与符号依赖关系（核心部分）：

| 源文件 | 依赖（包含 / 引用） |
|---|---|
| `player.c` | `player.h`、`codec.h`、`codec_wav.h`、`codec_mp3.h`、`audio_stream.h`、`playlist.h`、`wm8978.h`、`log.h`、FreeRTOS（task/queue） |
| `codec_manager.c` | `codec.h`（仅框架，不含具体解码器） |
| `codec_wav.c` | `codec.h`、FreeRTOS（`pvPortMalloc`） |
| `codec_mp3.c` | `codec.h`、`mp3dec.h`（Helix）、FreeRTOS |
| `audio_stream.c` | `audio_stream.h`、`wm8978.h`、`log.h`、`stm32f7xx_hal.h`（引用 `hsai_BlockA1`/`hdma_sai1_a`） |
| `playlist.c` | `playlist.h`、`ff.h`、FreeRTOS |
| `player_gui.c` | `player_gui.h`、`playlist.h`、`player.h`、`lvgl.h`、`log.h` |
| `bsp_lvgl_os_port.c` | `bsp_lvgl_os_port.h`、`lvgl.h`、`log.h`、FreeRTOS |
| `wm8978.c` | `wm8978.h`、`stm32f7xx_hal.h`（I2C2） |
| `gt9147.c` | `gt9147.h`、`ctiic.h`、`log.h` |
| `ctiic.c` | `ctiic.h`、GPIO |
| `fatfs.c` | `fatfs.h`、`ff.h`、`sd_diskio.h`、CMSIS-RTOS、`log.h` |
| `log.c` | `log.h`、USART1 |
| `main.c` | `main.h`、`cmsis_os.h`、`fatfs.h`、`sdram.h`、`lcd.h`、`lvgl.h`、`log.h`、`bsp_lvgl_os_port.h`、`audio_test.h`、`wm8978.h` |
| `stm32f7xx_hal_msp.c` | `stm32f7xx_hal.h`、`audio_stream` 全局 `audio_sai_plli2s_*` |

**依赖分层原则**：

- 应用层 → 播放核心层 → 音频流/文件系统层 → HAL。上层只依赖下层公开接口，不反向依赖。
- 具体解码器（wav/mp3）只依赖 `codec.h` 抽象，通过 `codec_register()` 注册，实现「开闭原则」——新增格式无需改动 `player.c`。
- `audio_stream.c` 与 `player.c` 之间通过回调 `stream_set_evt_cb(player_dma_evt)` 解耦，音频流层不感知播放器存在。

## 5.3 硬件依赖（外设 ↔ 驱动）

| 外设 | 引脚 | 对应驱动/模块 |
|---|---|---|
| USART1（调试 1 Mbps） | PA9 / PA10 | `log.c` |
| LCD 背光 | PB5（高有效） | LCD / `main.h` |
| SD 卡检测 | PC6（下拉输入） | SD 检测 |
| SDMMC1 数据 + 时钟 | PC8–PC12、PD2 | `bsp_driver_sd.c` / FatFs |
| SAI1 音频 | PE2(MCLK)/PE4(FS)/PE5(SCK)/PE6(SD) | `audio_stream.c` |
| I2C2（WM8978 控制） | PH4(SCL)/PH5(SDA)，AF4 | `wm8978.c` |
| GT9147 触摸软件 I2C | PH6(SCL)/PI3(SDA)，中断 PH7，复位 PI8 | `gt9147.c` / `ctiic.c` |
| FMC SDRAM | PF/PG/PD/PE/PC 等（地址/数据/控制） | `main.c` / SDRAM 初始化 |
| LTDC RGB 数据 + 时序 | PI/PH/PF/PG 等 | `main.c`（LTDC） |

完整引脚映射见根目录 `README.md` 的「Pin Mapping」小节。

## 5.4 时钟依赖

| 外设时钟 | 来源 | 用途 |
|---|---|---|
| SYSCLK 216 MHz | PLL（HSE×432÷2） | CPU/AHB |
| PLLQ 48 MHz | PLL ÷ 9 | SDMMC/USB |
| PLLSAIR 12 MHz | PLLSAI | LTDC 像素时钟 |
| PLLI2SR（动态） | `stream_find_clock` 计算的 N/Q/DivQ | SAI1 音频时钟 → WM8978 |

> `audio_stream.c` 中 `audio_sai_plli2s_n/q/divq` 是「音频流层 → HAL MSP」的关键耦合点：`stream_open` 写这些全局，`HAL_SAI_MspInit` 读它们来重配 PLLI2S。详见第 1.5 节。

## 5.5 内存依赖

| 资源 | 分配方式 | 分配者 |
|---|---|---|
| 播放双缓冲 `s_buf[2]` | `pvPortMalloc`（heap_5） | `player.c → player_init` |
| 解码器上下文（wav/mp3 ctx） | `pvPortMalloc` | `codec_wav.c` / `codec_mp3.c` |
| 播放列表 `s_items` | `pvPortMalloc` | `playlist.c` |
| FatFs 格式化工作缓冲 | `pvPortMalloc`（8 KB） | `fatfs.c → sdcard_mount` |
| LVGL 绘制缓冲 / 帧缓冲 | SDRAM 低位区域 | LVGL 移植 / LTDC |
| RTOS 对象、栈 | DTCM / SRAM（heap_5 之外） | FreeRTOS |

> 关键约束：凡是**会被 DMA 访问**的缓冲（播放缓冲、`wav_ctx_t.io_buf` 的 `f_read` 目标）必须由 `pvPortMalloc`（heap_5，位于 SDRAM）分配，且满足 4/8 字节对齐，不能落在 DTCM（DTCM 不可被 DMA 访问）。

## 5.6 构建 / 工具链依赖

- IDE：Keil µVision（MDK-ARM v5.32+），工程文件 `MDK-ARM/music.uvprojx`。
- Device Pack：STM32F7 系列支持包（Keil.STM32F7xx_DFP）。
- 调试器：J-Link（或兼容）。

---

# 6. 运行方式

## 6.1 构建工具链

本项目使用 **Keil MDK-ARM** 作为主构建系统。

| 项 | 要求 |
|---|---|
| IDE | Keil µVision 5.32 或更高 |
| Device Pack | Keil.STM32F7xx_DFP（对应 FW_F7 V1.17.4） |
| 调试器 | J-Link（或兼容） |
| 工程文件 | `MDK-ARM/music.uvprojx` |

## 6.2 构建步骤

1. 安装 Keil MDK-ARM v5.32（或更高）。
2. 安装 STM32F7 设备支持包（FW_F7 V1.17.4）。
3. 用 Keil µVision 打开 `MDK-ARM/music.uvprojx`。
4. 选择目标配置（Debug / Release）。
5. 编译（快捷键 **F7**）。
6. 下载到目标板（快捷键 **F8**）。

## 6.3 快速上手

1. 通过 USB-UART 连接开发板到串口终端（**1 Mbps**，8-N-1），查看调试日志。
2. 插入一张 **FAT32** 格式化的 microSD 卡，根目录放若干 `.wav` / `.mp3` 文件。
3. 上电或复位。
4. 系统将：
   - 初始化时钟、SDRAM 与所有外设；
   - 挂载 SD 卡（若无文件系统则自动格式化为 FAT32）并列出文件；
   - 在 LCD 上启动 LVGL 图形界面；
   - 通过 3.5 mm 耳机孔 / 喇叭播放音频。

## 6.4 操作说明

| 操作 | 方式 |
|---|---|
| 浏览文件 | 列表页点击目录进入、点击 `Up` 返回上级、`Refresh` 刷新 |
| 播放 | 点击列表中的音频文件 |
| 暂停 / 恢复 | 播放页点击 播放/暂停 按钮 |
| 切歌 | 上一首 / 下一首 按钮 |
| 停止 | 停止 按钮 |
| 进度跳转 | 拖动进度条 |
| 音量 | 拖动音量条 |
| 返回列表 | 播放页返回按钮 |

## 6.5 调试手段

### 6.5.1 串口日志

- `LOG(...)` 输出到 USART1（1 Mbps），是主要调试通道。
- 播放运行中，`player_task` 每 2 秒打印一次回填统计：`evt total / dropped / fill n / max / avg / last`（CPU 占用与解码耗时可据此评估）。
- DMA 出错时打印完整错误快照：`code/fe/dme/te/tc/state/cr/fcr/isr/ndtr`。

### 6.5.2 J-Link 可读的诊断变量

这些 `volatile` 全局量可挂到 J-Link 观察：

| 变量 | 含义 |
|---|---|
| `s_dma_err_*`（`audio_stream.c`） | 最近一次 DMA 错误快照 |
| `s_dbg_fptr / s_dbg_got / s_dbg_fr0 / s_dbg_fr1 / s_dbg_read_err` 等（`player.c`） | 最近一次缓冲回填状态 |
| `s_wdbg_fr / s_wdbg_br / s_wdbg_fptr / s_wdbg_data_bytes / s_wdbg_status / s_wdbg_rdcnt`（`codec_wav.c`） | WAV 读取状态 |
| `s_evt_dropped / s_evt_total / s_fill_us_max`（`player.c`） | 事件丢失与回填耗时 |

### 6.5.3 内置测试函数

`main.c` 中提供了多个分阶段调试入口（默认不参与播放流程）：

- `sdram_test()` — SDRAM 读写自检。
- `lcd_buffer_fill()` / `lcd_test()` — LCD 帧缓冲上色 / 屏保动画。
- `touch_test()` — 打印触摸坐标。
- `SD_CardTestTask()` — SD 卡读写测试（`SD_TestTaskCreate` 创建）。
- `lvgl_test()` — LVGL 控件测试（spinner/button/switch/label）。
- `audio_test`（`BEEP_Audio_Test`）— 播放 1 kHz 正弦波 1 秒测试音频。

## 6.6 关键设计决策与踩坑记录

这些经验在二次开发时务必注意（详见源码内注释）：

1. **DMA 双缓冲（DBM+CIRC）**：`AUDIO_STREAM_HALF_FRAMES=512`，M0/M1 各触发一次中断，实现「播一半、填一半」无缝播放；HT 中断被禁用（回调置 `NULL`）。
2. **会话号防陈旧流**：`s_session` 过滤 stop/seek 遗留的 DMA 事件，避免误切歌/停止。
3. **MP3 爆音根因**：早期缓冲欠载导致 `memmove` 覆盖帧头、破坏位储备；通过「解码前保证缓冲 ≥ 2048 字节」修复（`codec_mp3.c`）。
4. **DCache 一致性**：LTDC 刷新需「定向 clean」而非全量 clean，否则 HardFault。
5. **FEIF 伪错误**：直接模式（FIFOMode=DISABLE）下 FE 中断非真实故障，屏蔽 FE 中断，仅 TE/DME 代表真错误。
6. **SDMMC DMA 对齐**：目标缓冲需 4/8 字节对齐，否则整体错位 1 字节造成爆音（WAV `io_buf` 对齐到 32 字节）。
7. **MP3 seek**：必须跳过 ID3v2 标签（否则封面 JPEG `0xFF 0xE0` 被误判同步字），并采用 O(1) 字节偏移定位（顺序解码 seek 会导致几十秒静音）。
8. **stream_close 顺序**：先停 DMA 再禁 SAI，避免 DMA 传输错误中断误报。
9. **ISR 安全**：`LOG()` 用互斥量，不可在 ISR 中调用；DMA 错误信息在 ISR 里只写全局变量，由 player 任务统一打印。
10. **WM8978 用硬件 I2C2**：早期位操作 I2C 占用 CPU 高、可靠性差，改用硬件 I2C2（PH4/PH5，AF4 开漏）。
11. **PLLI2S 时钟调优**：SAI1 位时钟来自 PLLI2SR；`MCKDIV` 仅 4 位，早期 `PLLI2SN=432` 使 SAI_CK=216 MHz 超出 MCKDIV 范围，改为 `PLLI2SN=200` 后由 `stream_find_clock` 动态计算。

## 6.7 常见问题排查

| 现象 | 可能原因 | 排查方向 |
|---|---|---|
| 无声音 | WM8978 未初始化 / SD 未挂载 | 看串口 `player: wm8978 ok` 与 `sdcrad mount successfull` 日志 |
| 播放爆音/杂音 | 缓冲未对齐 / DMA 缓冲在 DTCM | 检查 `s_buf` 是否由 `pvPortMalloc` 分配；WAV `io_buf` 是否 32 字节对齐 |
| 切歌卡顿/误停 | DMA 错误中断误报 | 确认 `stream_close` 先停 DMA 再禁 SAI；确认 FEIF 被忽略 |
| 拖动进度条静音 | MP3 seek 从头顺序解码 | 确认使用 O(1) 字节偏移 seek，且已跳过 ID3 标签 |
| GUI 卡死 | LVGL 临界区未加锁 | 检查 `lv_lock/lv_unlock`，确认 `task_lvgl` 正常调度 |
| SD 卡识别失败 | 无文件系统 | 观察是否进入 `f_mkfs` 自动格式化分支 |