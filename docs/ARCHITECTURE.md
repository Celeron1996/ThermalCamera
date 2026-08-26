# STM32F767 Music Player — Software Architecture & Call-Flow Analysis

> This document is based on the source code of the `music-pro/mdk5/music` project. It details the overall software framework, module responsibilities, multitasking model, and core call flows for future maintenance and secondary development.

---

## 1. Project Overview

An embedded music player running on the **ALIENTEK APOLLO STM32F767 board**, with the following capabilities:

- Reads WAV / MP3 audio files from an **SD card** (FatFs filesystem);
- Outputs stereo audio through the **WM8978** audio codec + **SAI1** interface;
- Provides a touch GUI (file browser, playback controls, progress bar, volume) on a **480×272 RGB565** LCD using **LVGL v9**;
- Multitasking based on **FreeRTOS**.

Core technology stack: STM32Cube HAL + FreeRTOS + LVGL + FatFs + Helix MP3 decoder + WM8978.

---

## 2. Hardware Platform & Resources

| Item | Specification |
|---|---|
| MCU | STM32F767IGTx, Cortex-M7 @ 216 MHz, LQFP176 |
| SDRAM | W9825G6KH, 32 MB, FMC Bank1, mapped at 0xC0000000 |
| LCD | RGB565 480×272, LTDC + DMA2D hardware acceleration |
| Touch | GT9147 capacitive touch, software I2C (PH6/PI3) |
| Audio Codec | WM8978, hardware I2C2 control (PH4/PH5) + SAI1 data (PE2/PE4/PE5/PE6) |
| SD Card | microSD, SDMMC1 4-bit, DMA2 |
| Debug UART | USART1 @ 1 Mbps (PA9/PA10) |

**Clock tree highlights**: HSE 25 MHz → PLL → SYSCLK 216 MHz; `PLLI2S` is dynamically configured by the `audio_stream` module according to the sample rate; `PLLSAI` provides the LTDC pixel clock.

**Memory layout**: the lower SDRAM region holds the LCD framebuffer and LVGL draw buffers; the upper 30 MB is allocated to the FreeRTOS `heap_5`; DTCM (128 KB) holds stacks and RTOS objects (**note: DTCM is not DMA-accessible**).

---

## 3. Overall Software Architecture

```
┌──────────────────────────────────────────────────────────────┐
│  Application layer                                            │
│  main.c(startup/task creation)  player_gui.c(LVGL)  playlist.c│
└───────────────▲──────────────────────────▲────────────────────┘
                │ player_xxx() API          │ playlist_xxx() API
┌───────────────┴──────────────────────────┴────────────────────┐
│  Player core layer                                            │
│  player.c(state machine + message loop + DMA event handling)  │
│  codec_manager.c / codec_wav.c / codec_mp3.c (codec abstraction)│
└───────────────▲──────────────────────────▲────────────────────┘
                │ codec_ops                │ stream_xxx() API
┌───────────────┴──────────────┬───────────┴────────────────────┐
│  Audio stream layer audio_stream.c  │  Filesystem FatFs (ff.c)│
│  SAI1 + DMA2 double buffer + PLLI2S │  SDMMC1 4-bit DMA        │
└───────────────▲──────────────┴───────────▲────────────────────┘
                │ HAL layer                 │ SD driver
┌───────────────┴───────────────────────────┴────────────────────┐
│  Hardware abstraction (STM32 HAL) + WM8978 driver + FreeRTOS/LVGL│
└───────────────────────────────────────────────────────────────┘
```

Layer responsibilities:

- **Application layer**: UI interaction and file browsing; only calls the player/playlist APIs, never touches the low level directly.
- **Player core layer**: wraps the codecs (via the `codec_ops` interface) and the playback state machine — the hub of the system.
- **Audio stream layer**: encapsulates SAI/DMA hardware details, exposing only `stream_open/close/active` upward.
- **Hardware abstraction layer**: STM32 HAL, WM8978, GT9147, LTDC peripheral drivers.

---

## 4. Directory Structure

```
music/
├── Core/                        # Application code
│   ├── Inc/                     # Header files
│   │   ├── player.h             # Player public API
│   │   ├── codec.h              # Codec abstraction interface
│   │   ├── audio_stream.h       # Audio stream (DMA/SAI) interface
│   │   ├── playlist.h           # File list
│   │   ├── wm8978.h             # WM8978 registers + API
│   │   ├── gt9147.h / ctiic.h   # Touch driver / touch software I2C
│   │   ├── log.h                # UART logging
│   │   └── bsp_lvgl_os_port.h   # LVGL task wrapper
│   └── Src/
│       ├── main.c               # Entry + peripheral init + task creation
│       ├── player.c             # Player core (state machine/message loop)
│       ├── codec_manager.c      # Codec register/lookup
│       ├── codec_wav.c          # WAV codec
│       ├── codec_mp3.c          # MP3 codec (Helix)
│       ├── audio_stream.c       # SAI1+DMA2 double-buffer audio stream
│       ├── playlist.c           # SD card directory scan
│       ├── player_gui.c         # LVGL player UI
│       ├── wm8978.c             # WM8978 driver
│       └── stm32f7xx_hal_msp.c  # HAL MSP (GPIO/DMA/NVIC/PLLI2S)
├── Drivers/                     # CMSIS + STM32F7 HAL
├── FATFS/                       # FatFs application & low-level port
├── Middlewares/
│   ├── Third_Party/FreeRTOS/    # FreeRTOS v10.2.1
│   ├── Third_Party/FatFs/       # FatFs R0.12c
│   └── helix_mp3/               # Helix MP3 decoder
├── lvgl/                        # LVGL v9.6
├── MDK-ARM/                     # Keil project
├── lv_conf.h                    # LVGL configuration
└── music.ioc                    # CubeMX project
```

---

## 5. Multitasking / Thread Model

The system creates the following tasks:

| Task | Entry | Priority | Stack(words) | Role | Lifetime |
|---|---|---|---|---|---|
| `defaultTask` | `StartDefaultTask` | default | — | Empty task (CubeMX-generated) | resident |
| `init` | `main_init_task` | 10 | 1024 | Sequentially init log/SD/LVGL/player | self-deletes when done |
| `sdcard_mount` | `sdcard_mount` | 5 | 1024 | Mount SD card (format if necessary) | self-deletes after mount |
| `task_lvgl` | `task_lvgl` | 7 | 4096 | `lv_timer_handler` refreshes the GUI | resident |
| `player` | `player_task` | 8 | 4096 | Player message loop | resident |

> Note: `log.c` defines `log_task`, but `log_task_create()` only creates a queue and mutex — it never actually starts that task; `LOG()` directly calls `vprintf` to USART1, protected by a mutex (`log.h:21`).

**Inter-task communication**:

- GUI/App → Player: via `player_xxx()` API posting messages to the player queue `s_q` (`post_msg`).
- DMA interrupt → Player: `player_dma_evt` in ISR → `xQueueSendFromISR` posts `MSG_DMA_M0/M1/ERR`.
- SD card ready: `sdcard_get_ready()` polls a flag (`main_init_task` waits for mount completion before initializing the player).

---

## 6. Core Module Details

### 6.1 Player Core `player.c`

**State machine** (`player.h:6`): `IDLE → PLAYING / PAUSED / STOPPED`.

**Core state variables** (`player.c:66-82`):

```c
static volatile player_state_t s_state;   // playback state
static volatile uint32_t s_session;       // session id, discards stale DMA events
static codec_t s_codec;                   // current codec instance
static int16_t *s_buf[2];                 // double buffer (512 stereo frames each half)
static volatile uint32_t s_written;       // frames written to DMA
static volatile uint32_t s_played;        // frames played out by DMA
static uint32_t s_base_frames;            // seek offset frames
```

**Message loop** (`player.c:429`): `player_task` blocks on `xQueueReceive`, then `process_msg` dispatches:

| Message | Handler | Description |
|---|---|---|
| `MSG_DMA_M0/M1` | refill buffer | half-buffer finished, decode next chunk and refill |
| `MSG_DMA_ERR` | `stop_play` | real DMA error → stop |
| `MSG_CMD_PLAY_IDX/PATH` | `play_index/play_path` | play |
| `MSG_CMD_TOGGLE` | `toggle_play` | play/pause |
| `MSG_CMD_NEXT/PREV` | `play_next/prev_internal` | skip track |
| `MSG_CMD_STOP` | `stop_play` | stop |
| `MSG_CMD_SEEK_MS` | `seek_ms` | seek |
| `MSG_CMD_VOLUME` | WM8978 volume | volume |

**Session-id mechanism**: `s_session` is incremented on every `start_stream()`. DMA events carry the `s_session` captured at ISR time (`player.c:342`); when the player task handles an event it drops it if `msg->arg != s_session`, thus ignoring residual interrupts from stopping an old stream (`player.c:362`).

### 6.2 Audio Stream `audio_stream.c`

Public API: `stream_init / stream_set_evt_cb / stream_open / stream_close / stream_active`.

**`stream_open` (`audio_stream.c:173`) key steps**:

1. `stream_find_clock(fs, &n, &q, &dv)`: searches the N/Q/DivQ parameter space for the PLLI2S combination closest to the target sample rate;
2. updates the globals `audio_sai_plli2s_n/q/divq` (read by `HAL_SAI_MspInit`);
3. `HAL_SAI_DeInit` + `HAL_SAI_Init`: reconfigure SAI and PLLI2S clock;
4. installs DMA callbacks (double-buffer circular mode);
5. `HAL_DMAEx_MultiBufferStart_IT` starts double-buffer DMA;
6. clears the FE interrupt flag (FEIF is a spurious error in direct mode);
7. enables SAI `DMAEN` and `__HAL_SAI_ENABLE`.

**DMA double-buffer event mapping** (F7 DMA DBM+CIRC mode, `audio_stream.c:209-221`):

- M0 complete → `CT=1` → `XferCpltCallback` → `STREAM_EVT_M0`
- M1 complete → `CT=0` → `XferM1CpltCallback` → `STREAM_EVT_M1`

**`stream_close` (`audio_stream.c:249`)**: `HAL_DMA_Abort` to stop DMA first, then `__HAL_SAI_DISABLE` (order matters — disabling SAI first would interrupt DMA and trigger a spurious error interrupt).

**DMA error handling (`audio_stream.c:50`)**: in ISR, only record error info into globals (cannot call `LOG`, which uses a mutex and is not ISR-safe); report `STREAM_EVT_ERR` only when the error contains `TE` or `DME` (a real error); `FEIF` in direct mode is ignored as spurious.

### 6.3 Codec Framework `codec.h / codec_manager.c`

Abstraction interface `codec_ops_t` (`codec.h:34`):

```c
typedef struct codec_ops {
    const char *name;
    const char **ext;                       // extension array
    codec_status_t (*open)(codec_t*, FIL*, codec_info_t*);
    codec_status_t (*read)(codec_t*, int16_t *pcm, uint32_t frames, uint32_t *got);
    codec_status_t (*seek)(codec_t*, uint32_t frame);
    void (*close)(codec_t*);
} codec_ops_t;
```

All codecs output **interleaved int16 stereo PCM** (mono sources are duplicated to both channels internally).

- `codec_register`: registers a codec (dedup, max 8).
- `codec_find(ext)`: matches by extension.
- `codec_open_file`: parse extension → `f_open` → `ops->open`.

The WAV and MP3 codecs are registered in `player_init` via `codec_wav_register()` / `codec_mp3_register()` (`player.c:490`).

### 6.4 WAV Codec `codec_wav.c`

- `wav_open`: parses the RIFF header, walks `fmt `/`data` chunks, records `data_start`, `data_bytes`, `block_align`; supports 8/16/24/32-bit and IEEE float.
- `wav_read`: reads by `block_align`, converts each sample to 16-bit, splits into left/right channels.
- `wav_seek`: O(1) `f_lseek(data_start + frame*block_align)`.
- **Key detail**: `io_buf` is aligned to 32 bytes within the struct, combined with the 8-byte-aligned `pvPortMalloc` base, guaranteeing SDMMC DMA target-buffer alignment to avoid the 1-byte shift that causes crackle (`codec_wav.c:22-26`).

### 6.5 MP3 Codec `codec_mp3.c` (Helix)

- `mp3_open`: initializes the Helix decoder, detects and skips the **ID3v2 tag** (records `data_start`), estimates duration/total frames (exact for CBR, approximate for VBR), and pre-reads data to locate the first-frame sync word.
- `mp3_decode_frame`: fault-tolerant single-frame decode; internally handles data refill (`mp3_fill`), sync-word search, `INDATA_UNDERFLOW`/`MAINDATA_UNDERFLOW` retry, and skipping bytes to re-find the sync word on decode failure.
- `mp3_read`: outputs PCM from the `tmp` buffer, calls `mp3_decode_frame` across frame boundaries, duplicates mono to stereo.
- `mp3_seek`: **O(1) byte-offset seek** (`codec_mp3.c:316`), using `byte_off = frame * fsize / total_frames` to `f_lseek` directly; the decoder then auto-aligns to the next sync word on the first read. Exact to a frame for CBR, slight deviation for VBR.
- **Bit reservoir**: when starting from a frame boundary, the first frame may return `MAINDATA_UNDERFLOW` because it references the previous frame's main data; the decoder skips it automatically (deviation < 1 frame).

### 6.6 File List `playlist.c`

- Maintains the current directory `s_cwd` and `playlist_item_t[]` (`PLAY_MAX_ITEMS=200`).
- `playlist_scan`: `f_opendir/f_readdir` walks the current directory; directories first, sorted by name; identifies `.wav/.mp3` as audio.
- `playlist_enter/up`: enter/parent directory and rescan.

### 6.7 GUI `player_gui.c`

- Two screens: file-list page (`s_scr_list`) and player page (`s_scr_player`).
- File-list page: `Up / Refresh / Player` buttons + scrollable list (tap a directory to enter, tap an audio file to play).
- Player page: title, status label, **progress slider**, control buttons (prev/play-pause/next/stop), volume slider, back.
- Timer `refresh_cb` (500 ms) refreshes progress and status.
- Progress-bar interaction (`player_gui.c:193`): `LV_EVENT_PRESSED` sets the dragging flag `s_ui_dragging=1`; `LV_EVENT_RELEASED` computes the target milliseconds and calls `player_seek_ms(ms)`.
- LVGL is driven by the `task_lvgl` task in `bsp_lvgl_os_port.c` calling `lv_timer_handler`; `lv_lock/lv_unlock` guard critical sections (`player_gui.c:372`).

### 6.8 WM8978 Driver `wm8978.c`

- Reads/writes registers via hardware I2C2 (`WM8978_Write_Reg`).
- Key configuration APIs: `WM8978_ADDA_Cfg / Input_Cfg / Output_Cfg / I2S_Cfg / HPvol_Set / SPKvol_Set`.
- `player_init` fixes the configuration to I2S Philips, 16-bit, headphone+speaker output (`player.c:519-524`).

### 6.9 Logging `log.c`

- `LOG(...)` uses `vprintf` + `fputc` to poll-write USART1, with a mutex guarding concurrent access.
- Before the scheduler starts, it outputs directly (`log.c:16`).

---

## 7. Core Call Flows

### 7.1 System Startup

```
main()
 └─ HAL_Init / SystemClock_Config
 └─ MX_GPIO/DMA/USART1/FMC/LTDC/DMA2D/SDMMC1/FATFS/SAI1/I2C2_Init
 └─ osKernelInitialize → create defaultTask → create main_init_task
 └─ osKernelStart
      └─ main_init_task (highest priority, runs first)
           ├─ log_task_create()                 # log queue/mutex
           ├─ sdcard_create_task()              # create sdcard_mount task
           ├─ GT9147_Init()                     # touch init
           ├─ lvgl_start()                      # LVGL + display/input port + task_lvgl
           ├─ wait until sdcard_get_ready()==1  # poll SD mount completion
           ├─ player_init()                     # register codecs/alloc buffers/init WM8978/create player_task
           ├─ player_gui_init()                 # create two screens + refresh timer
           └─ vTaskDelete(NULL)                 # init task self-deletes
```

### 7.2 Playback (tapping a list audio file)

```
GUI tap → list_item_click_cb → player_play_index(idx)
  → post_msg(MSG_CMD_PLAY_IDX, idx)            # post to player queue
  → player_task → play_index(n)
       ├─ if playing: stream_close + close_codec
       ├─ playlist_get(n) → open_codec_path(path)
       │     └─ codec_open_file → codec_find(ext) → f_open → ops->open
       │          (WAV: parse RIFF;  MP3: skip ID3/estimate duration)
       └─ start_stream()
             ├─ fill_buffer(0) / fill_buffer(1)   # decode 512 frames each
             │     └─ codec_read_frames → ops->read
             ├─ stream_open(fs, buf0, buf1, 512)  # config PLLI2S/SAI/DMA and start
             ├─ s_session++                       # new session
             └─ s_state = PLAYING
```

### 7.3 Playback Main Loop (DMA buffer refill)

The most real-time-critical data flow:

```
DMA finishes playing buf[0]
  → DMA2_Stream1_IRQHandler → HAL_DMA_IRQHandler
  → XferCpltCallback = stream_dma_m0_cplt
  → player_dma_evt(STREAM_EVT_M0)                # ISR context
  → xQueueSendFromISR(MSG_DMA_M0, s_session)
  → player_task → process_msg(MSG_DMA_M0)
       ├─ check s_state==PLAYING and msg->arg==s_session
       ├─ s_played += 512
       ├─ if s_played >= s_written → on_track_end() → play_index(next)
       └─ else fill_buffer(s_write_idx)           # decode into the just-finished half
             └─ s_write_idx ^= 1                  # toggle write pointer
```

M1 completion is analogous (`stream_dma_m1_cplt` → `MSG_DMA_M1`).

### 7.4 Pause / Resume

```
player_toggle() → post_msg(MSG_CMD_TOGGLE) → toggle_play()
  PLAYING → PAUSED: stream_close()               # stop DMA/SAI
  PAUSED → PLAYING: start_stream()               # prefill and restart
```

### 7.5 Skip Track (next / previous)

```
player_next() → post_msg(MSG_CMD_NEXT) → play_next_internal()
  → play_index(s_cur_idx + 1)                    # reuses the playback flow
```

Natural track end also goes through `on_track_end() → play_index(s_cur_idx+1)`.

### 7.6 Stop

```
player_stop() → post_msg(MSG_CMD_STOP) → stop_play()
  → stream_close + close_codec → s_state=STOPPED, s_cur_idx=-1, s_fs=0
```

### 7.7 Seek (progress-bar drag)

```
Slider RELEASED → progress_slider_cb → player_seek_ms(ms)
  → post_msg(MSG_CMD_SEEK_MS, ms)
  → player_task → seek_ms(ms)
       ├─ frame = ms * s_fs / 1000 (clamped to total_frames)
       ├─ stream_close()                          # stop output first, avoid replaying old buffer
       ├─ ops->seek(&s_codec, frame)
       │     WAV: f_lseek(data_start + frame*block_align)       # O(1)
       │     MP3: f_lseek(data_start + frame*fsize/total_frames) # O(1)
       ├─ s_base_frames = frame
       └─ start_stream()                          # re-prefill + restart DMA
```

### 7.8 Volume

```
Volume slider → vol_slider_cb → player_set_volume(v)
  → post_msg(MSG_CMD_VOLUME, v) → process_msg
  → WM8978_HPvol_Set(v,v) + WM8978_SPKvol_Set(v)
```

---

## 8. Data Flow Overview

```
SD card (microSD, SDMMC1 4-bit DMA)
   │  f_read
   ▼
FatFs (ff.c)
   │  codec_read_frames → ops->read
   ▼
Codec (WAV parse / Helix MP3 decode)
   │  outputs interleaved int16 stereo PCM
   ▼
s_buf[0] / s_buf[1]   (512 frames each, heap_5, DMA-accessible)
   │  DMA2 Stream1 (MEM→PERIPH, CIRCULAR double buffer)
   ▼
SAI1_A DR  (I2S Philips, 16-bit, DMAEN)
   │  MCLK/SCK/FS/SD
   ▼
WM8978 DAC ──► Headphone / Speaker
```

---

## 9. Clock & Dynamic PLLI2S Configuration

Different sample rates (44.1k / 48k / 32k …) require different PLLI2S divider combinations.

- `stream_find_clock` (`audio_stream.c:76`) exhaustively searches within the constraints `N ∈ [50,432]`, `Q ∈ [2,15]`, `DivQ ∈ [1,32]`, `MCKDIV ∈ [1,15]` to minimize the actual sample-rate error.
- The result is written to the globals `audio_sai_plli2s_n/q/divq`, read by `HAL_SAI_MspInit` (`stm32f7xx_hal_msp.c:800`), which calls `HAL_RCCEx_PeriphCLKConfig` to reconfigure PLLI2S.

---

## 10. Memory Layout

| Region | Address | Purpose |
|---|---|---|
| SDRAM | 0xC0000000 | LCD framebuffer + LVGL draw buffers |
| SDRAM | 0xC1E00000 (30 MB) | FreeRTOS heap_5 |
| ITCM | 0x00000000 | Critical code/ISR |
| DTCM | 0x20000000 (128 KB) | Stacks, RTOS objects (**not DMA-accessible**) |
| SRAM1 | 0x20020000 (368 KB) | General purpose |
| SRAM2 | 0x2007C000 (16 KB) | DMA buffers |

The playback double buffers `s_buf[0/1]` and codec contexts are allocated with `pvPortMalloc` (heap_5), ensuring DMA accessibility (avoiding DTCM, `player.c:70`).

---

## 11. Key Design Decisions & Debugging Experience

1. **DMA double buffer (DBM+CIRC)**: `AUDIO_STREAM_HALF_FRAMES=512`; M0/M1 completions each trigger one interrupt, realizing seamless "play one half while filling the other". HT (half-transfer) interrupts are disabled (callbacks set to NULL).
2. **Session-id anti-stale-stream**: residual DMA events from stop/seek are filtered by `s_session`, avoiding spurious track-skip or stop.
3. **MP3 crackle root cause**: early buffer underflow caused `memmove` to overwrite frame headers, corrupting the bit reservoir; fixed by "ensure sufficient buffer before decoding" (`codec_mp3.c:86`).
4. **DCache consistency**: LTDC flush requires a targeted clean rather than a full clean to prevent HardFault.
5. **FEIF spurious error in direct-mode SAI DMA**: under FIFOMode=DISABLE, FEIF is not a real fault; FE interrupt is masked, and only TE/DME indicate real errors.
6. **SDMMC DMA alignment**: the target buffer must be 4/8-byte aligned, otherwise the shift causes crackle (WAV `io_buf` aligned to 32 bytes).
7. **MP3 seek**: must skip the ID3v2 tag (otherwise the cover JPEG's `0xFF 0xE0` is misdetected as a sync word and outputs noise) and use O(1) byte-offset seek (sequential-decode seek causes tens of seconds of silence).
8. **stream_close order**: stop DMA before disabling SAI to avoid spurious DMA error interrupts.
9. **ISR safety**: `LOG` uses a mutex and cannot be called in ISR; DMA error info is only written to globals in ISR and printed uniformly by the player task.
