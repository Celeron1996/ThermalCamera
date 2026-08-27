# Code Wiki — STM32F767 热成像相机

> 本 Wiki 基于 `ThermalCamera` 工程源码整理，面向后续维护与二次开发。内容覆盖整体架构、模块职责、关键函数、数据流、依赖关系以及运行方式。
>
> 该工程由原「MP3 播放器」改造而来：复用其 SDRAM、FreeRTOS、LCD/LTDC、GT9147 触摸与 LVGL 基础设施，将音频链路替换为 **Melexis MLX90640** 32×24 远红外热像传感器。

## 项目一句话简介

一个运行在 **ALIENTEK 正点原子 APOLLO STM32F767 开发板** 上的嵌入式**红外热成像相机**：读取 **MLX90640** 32×24 温度矩阵，经**色图映射 + 双线性插值**得到彩色红外热图，在 **480×272 RGB565 液晶屏**上用 **LVGL v9** 提供实时预览页与设置页，并支持把当前帧以 **BMP** 保存到 **SD 卡（FatFs）**；底层由 **FreeRTOS** 提供多任务调度。

## 核心速览

| 维度 | 说明 |
|---|---|
| MCU | STM32F767IGTx，Cortex-M7 @ 216 MHz |
| RTOS | FreeRTOS v10.2.1（CMSIS-RTOS V2），heap_5 使用外部 SDRAM |
| GUI | LVGL v9.6.0，RGB565，DMA2D 硬件加速 |
| 热像传感器 | Melexis MLX90640，32×24，I²C 地址 `0x33`，硬件 I2C2（PH4/PH5）+ DMA |
| 图像处理 | 温度→RGB565 色图（蓝冷红热）+ 双线性插值 |
| 存储 | microSD，SDMMC1 4-bit，FatFs R0.12c（用于保存 BMP） |
| 触摸 | GT9147 电容触摸，软件 I2C（PH6/PI3） |
| 调试 | USART1 @ 1 Mbps |

## 目录

1. [整体架构](#1-整体架构)
   - 分层架构、线程模型、数据流、核心调用流程、内存
2. [模块职责与目录结构](#2-模块职责与目录结构)
   - 目录结构、各模块职责、模块间关系
3. [核心函数详解](#3-核心函数详解)
   - I2C 驱动、传感器驱动、图像处理、BMP 保存、应用控制、LVGL UI
4. [驱动与应用关键配置](#4-驱动与应用关键配置)
   - I2C2/DMA、刷新率、窗口尺寸、色温范围、辐射率
5. [依赖关系](#5-依赖关系)
6. [运行方式](#6-运行方式)

---

## 1. 整体架构

### 1.1 分层架构

```
应用层:  thermal_ui.c / thermal_app.c / thermal_processing.c / thermal_bmp.c / thermal_types.c
传感器层: mlx90640_sensor.c ──► mlx90640_i2c.c ──► example/mlx90640-library-master (官方算法库)
BSP/中间件: STM32Cube HAL · FreeRTOS · LVGL · FatFs
```

### 1.2 线程模型

| 任务 | 优先级 | 职责 |
|---|---|---|
| `init`（main_init_task） | 10 | 初始化日志、SD、触摸，启动热像采样任务与 LVGL |
| `thermal`（传感器采样） | 6 | 读 MLX90640，拼接子帧，发布温度快照 |
| `task_lvgl` | 7 | 运行 `lv_timer_handler()`（UI 渲染） |
| `sdcard_mount` | 5 | 挂载 SD 卡 |
| `log` | 1 | 打印 UART1 日志 |

> 触摸（`task_lvgl` 内）与热像（`thermal`）分别使用独立的 I2C 通道（软件 ctiic 与硬件 I2C2），不存在共享总线争用。

### 1.3 数据流（实时预览）

```
MLX90640 ──I2C2/DMA──► mlx90640_sensor.read_frame()
                         │  轮询状态就绪 → GetFrameData → CalculateTo
                         │  合并两个子帧(has0/has1) → 坏点校正
                         ▼
                    float temps[768] + ta/tmin/tmax
                         │  thermal_task 持锁发布
                         ▼
                    thermal_frame_t 快照 (s_new_frame)
                         │  LVGL 定时器 thermal_ui_timer_cb
                         ▼
                    选择范围(自动/手动) → 色图 + 双线性
                         ▼
                    RGB565 → canvas → D-Cache 冲刷 → DMA2D → LTDC
```

### 1.4 核心调用流程

- **启动**：`main()` → `MX_*` 初始化 → `osKernelStart` → `main_init_task` → `thermal_app_start()`（建传感器任务）+ `lvgl_start()`（建 UI + `task_lvgl`）。
- **传感器循环**：`thermal_task` → `mlx90640_sensor_init` → 循环读帧 → 发布快照 → 出错累计重初始化。
- **UI 刷新**：`thermal_ui_timer_cb` → `thermal_app_frame_new` → `thermal_render_rgb565` → 画布失效重绘。

---

## 2. 模块职责与目录结构

### 2.1 目录结构（Core 部分）

```
Core/Inc/
  main.h                    公共宏定义、LCD_BL
  mlx90640_i2c.h            MLX90640 底层 I2C 接口（I2C2 + DMA）
  mlx90640_sensor.h         MLX90640 高层传感器驱动
  thermal_types.h           共享类型/设置/帧结构
  thermal_processing.h      色图 + 双线性插值
  thermal_bmp.h             BMP 24 位编码（FatFs）
  thermal_app.h             应用控制器 + 采样任务 API
  thermal_ui.h              LVGL UI（预览页 + 设置页）
  gt9147.h / ctiic.h        触摸驱动（软件 I2C）
  lcd.h / sdram.h           液晶帧缓冲 / SDRAM 映射
  log.h                     UART1 日志（FreeRTOS 队列）
  bsp_lvgl_os_port.h        LVGL OS 移植（lvgl_start）

Core/Src/
  main.c                    入口、外设初始化、任务创建
  stm32f7xx_it.c            中断（含 I2C2 DMA 相关）
  stm32f7xx_hal_msp.c       MSP（GPIO/DMA/NVIC）
  stm32f7xx_hal_timebase_tim.c  HAL 时基（TIM14）
  mlx90640_i2c.c            MLX90640 底层 I2C 驱动
  mlx90640_sensor.c         MLX90640 高层传感器驱动
  thermal_types.c           刷新率表辅助函数
  thermal_processing.c      色图 + 双线性插值
  thermal_bmp.c             BMP 编码
  thermal_app.c             应用控制 + FreeRTOS 采样任务
  thermal_ui.c              LVGL UI
  gt9147.c / ctiic.c        触摸驱动
  lcd.c / log.c             液晶 / 日志
  bsp_lvgl_os_port.c        LVGL FreeRTOS 任务
```

### 2.2 模块职责

| 模块 | 职责 |
|---|---|
| `mlx90640_i2c.c/h` | 实现 Melexis 库所需的 `MLX90640_I2CRead/Write/GeneralReset/I2CInit/I2CFreqSet`，基于 HAL I2C2 **DMA**；用二进制信号量等待完成，`HAL_I2C_MemRx/TxCpltCallback` 收尾，将大端 16 位字还原。 |
| `mlx90640_sensor.c/h` | 传感器高层驱动：存在性检查、设置交错模式与刷新率、EEPROM 读取与参数提取、读帧（合并两个子帧、坏点校正）。 |
| `thermal_types.c/h` | 共享枚举（窗口/范围/状态）、设置结构体、帧快照结构体、刷新率表辅助（`thermal_refresh_hz/name`）。 |
| `thermal_processing.c/h` | 纯算法：构建色图 LUT、温度→RGB565、双线性插值到任意尺寸、计算显示窗口尺寸；不依赖 FreeRTOS/LVGL。 |
| `thermal_bmp.c/h` | 把 RGB565 渲染缓冲编码为标准自下而上的 24 位 BMP，经 FatFs `f_open/f_write/f_sync` 写卡。 |
| `thermal_app.c/h` | 持有 `mlx90640_sensor_t`、当前设置与最新帧；创建 FreeRTOS 采样任务；提供线程安全的 `config_get/config_set/frame_new`。 |
| `thermal_ui.c/h` | LVGL 两页（预览+设置）、canvas 画布、刷新定时器、保存按钮。 |
| `bsp_lvgl_os_port.c` | `lvgl_start()`：`lv_init`、显示/输入移植、`thermal_ui_create()`、`task_lvgl` 循环。 |

---

## 3. 核心函数详解

### 3.1 `mlx90640_i2c.c`（I2C2 + DMA 驱动）

| 函数 | 说明 |
|---|---|
| `MLX90640_I2CInit()` | 初始化二进制信号量；总线相关由 `MX_I2C2_Init` 完成。 |
| `MLX90640_I2CRead(addr, startAddr, nWords, data)` | `HAL_I2C_Mem_Read_DMA` 读 nWords 个 16 位大端字；NACK → `-MLX90640_I2C_NACK_ERROR`。 |
| `MLX90640_I2CWrite(addr, writeAddr, data)` | `HAL_I2C_Mem_Write_DMA` 写单个 16 位字。 |
| `MLX90640_I2CGeneralReset()` | I2C 通用呼叫软复位（0x00 + 0x06）。 |
| `MLX90640_I2CFreqSet(freq)` | 兼容接口；软件/外设频率由 `main.c` 决定，此处为空操作。 |
| HAL 回调 | `HAL_I2C_MemRx/TxCpltCallback`、`HAL_I2C_ErrorCallback` 给出信号量并记录错误状态。 |

### 3.2 `mlx90640_sensor.c`（高层驱动）

| 函数 | 说明 |
|---|---|
| `mlx90640_sensor_init()` | 存在性检查（读状态寄存器）→ 强制交错模式 → 设 8Hz → `MLX90640_DumpEE` → `MLX90640_ExtractParameters`；默认辐射率 0.95、反射温度 20°C。 |
| `mlx90640_sensor_set_refresh(code)` | 动态设置刷新率（码 0..6 → 0.5..32 Hz）。 |
| `mlx90640_sensor_read_frame(temps)` | 轮询数据就绪 → `MLX90640_GetFrameData` → `CalculateTo` → 合并子帧 → 坏点校正；0=完整帧，1=仅半个子帧，<0=错误。 |
| `mlx90640_sensor_get_ta()` | 返回最近一次 PTAT 传感器（环境）温度。 |

### 3.3 `thermal_processing.c`（色图 + 插值）

| 函数 | 说明 |
|---|---|
| `thermal_processing_init()` | 构建 256 项色图 LUT（冷蓝→热红）。 |
| `thermal_temp_to_color(t, tmin, tmax)` | 将温度归一化后映射为 RGB565。 |
| `thermal_render_rgb565(temps, min, max, out, w, h)` | 双线性插值，把 32×24 温度矩阵渲染到 w×h 的 RGB565 缓冲。 |
| `thermal_window_size(win, sw, sh, &w, &h)` | 按设置计算窗口像素尺寸（原始/半屏/全屏，保持 4:3）。 |

### 3.4 `thermal_bmp.c`（BMP 保存）

| 函数 | 说明 |
|---|---|
| `thermal_bmp_save(path, rgb565, w, h)` | 写 54 字节头部 + 自下而上 BGR24 行（4 字节对齐）到 FatFs。 |
| `thermal_bmp_save_auto(rgb565, w, h, name, len)` | 生成 `0:/THERMAL_<n>.bmp` 并保存。 |

### 3.5 `thermal_app.c`（应用控制）

| 函数 | 说明 |
|---|---|
| `thermal_app_start()` | 创建互斥锁、设置默认配置、创建 `thermal` 采样任务。 |
| `thermal_app_config_get/set()` | 线程安全地读写设置。 |
| `thermal_app_frame_new(out)` | 若有新帧则拷贝并在快照中清标记。 |
| `thermal_task()` | 初始化传感器 → 循环：应用设置（刷新率/辐射率）→ 读帧 → 计算 min/max → 持锁发布 → 错误累计重初始化。 |

> 默认配置：窗口=全屏，范围=自动，min 25°C / max 40°C，刷新率 8Hz，辐射率 0.95，显示叠加=开。

### 3.6 `thermal_ui.c`（LVGL UI）

| 对象/函数 | 说明 |
|---|---|
| 预览页 | 标题、图像容器 + canvas、温度叠加（中心/环境）、MIN/MAX、底部 `SETTINGS` / `SAVE` 按钮。 |
| 设置页 | `Window`、`Refresh`、`Range(auto/manual)`、`Min/Max` 滑杆（-20..80°C）、`Emissivity`（0.50..1.00）、`Overlay`、`BACK`。 |
| `thermal_ui_timer_cb()` | 每 40ms：同步窗口尺寸 → `thermal_app_frame_new` → 选择范围 → `thermal_render_rgb565` → 冲刷 D-Cache → 刷新叠字/失效画布。 |
| `on_btn_save()` | 调用 `thermal_bmp_save_auto` 保存当前渲染缓冲。 |

---

## 4. 驱动与应用关键配置

### 4.1 I2C2 / DMA

| 配置 | 值 |
|---|---|
| 外设 | I2C2，SCL=PH4，SDA=PH5（AF4 开漏上拉） |
| 时钟源 | PCLK1 = 54 MHz |
| SCL | 400 kHz（`hi2c2.Init.Timing = 0x12102021`） |
| DMA RX / TX | `DMA1_Stream3` / `DMA1_Stream7`，通道 7 |
| 中断 | `DMA1_Stream3_IRQn`、`DMA1_Stream7_IRQn`、`I2C2_EV_IRQn`、`I2C2_ER_IRQn` |

### 4.2 常用参数

- 传感器地址：`MLX90640_ADDR = 0x33`。
- 分辨率：32×24（`THERMAL_COLS/ROWS`），共 768 像素。
- 刷新率表：`THERMAL_REFRESH_COUNT = 7`（0.5/1/2/4/8/16/32 Hz）。
- 显示尺寸：LTDC 480×272，LVGL 旋转 90°，逻辑分辨率 272×480。

---

## 5. 依赖关系

| 组件 | 版本 | 用途 |
|---|---|---|
| STM32Cube FW_F7 | V1.17.4 | 硬件抽象（I2C/DMA/LTDC/DMA2D/SDMMC/UART/TIM/FMC） |
| FreeRTOS | 10.2.1 | 多任务（CMSIS-RTOS V2，heap_5 使用 SDRAM） |
| LVGL | 9.6.0-dev | GUI（RGB565 + DMA2D + FreeRTOS 移植） |
| FatFs | R0.12c | SD 卡文件系统（保存 BMP） |
| Melexis MLX90640 库 | 2017 | 传感器标定/温度计算（vendored 于 `example/mlx90640-library-master`） |

---

## 6. 运行方式

1. 安装 Keil MDK-ARM v5.32+，打开 `MDK-ARM/ThermalCamera.uvprojx`。
2. 连接 J-Link（或兼容）下载调试。
3. 将 **MLX90640** 接到 **I2C2**（SCL=PH4，SDA=PH5），VDD/VDDIO=3.3V、GND 接好，SD 卡插入（用于保存 BMP）。
4. 烧录后观察 UART1 日志：应出现 `MLX90640: initialized` 与 `thermal_ui: created`。
5. 界面上实时显示热像；点 **SETTINGS** 进设置，**SAVE** 保存 `0:/THERMAL_<n>.bmp`。

> 若日志显示 `MLX90640: not responding on I2C`，请检查传感器供电、I²C 接线与地址。
