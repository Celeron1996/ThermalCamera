/**
  ******************************************************************************
  * @file    wm8978.h
  * @brief   WM8978音频编解码器驱动头文件
  *          提供寄存器读写、音频通道配置、增益控制、EQ调节、I2S配置等接口
  ******************************************************************************
  * @attention
  * 本程序仅供学习使用，未经作者许可不得用于其他商业用途
  * 版权所有 (C) 广州市星翼电子科技有限公司 2014-2024
  ******************************************************************************
  */

#ifndef __WM8978_H
#define __WM8978_H

#include <stdint.h>
#include "stm32f7xx_hal.h"

/**************************** 器件基础参数 ****************************/
#define WM8978_DEV_ADDR           0x1AU  /* WM8978 I2C器件地址(7位) */
#define WM8978_REG_NUM            58U    /* 总寄存器数量 */

/**************************** 寄存器地址定义 ****************************/
#define WM8978_REG_RESET          0U     /* 软复位寄存器 */
#define WM8978_REG_POWER1         1U     /* 电源管理寄存器1 */
#define WM8978_REG_POWER2         2U     /* 电源管理寄存器2 */
#define WM8978_REG_POWER3         3U     /* 电源管理寄存器3 */
#define WM8978_REG_AUDIO_IF       4U     /* 音频接口控制寄存器 */
#define WM8978_REG_CLOCK          6U     /* 时钟控制寄存器 */
#define WM8978_REG_ADC_DAC_CTRL   10U    /* ADC/DAC控制寄存器 */
#define WM8978_REG_ADC_RATE       14U    /* ADC采样率控制寄存器 */
#define WM8978_REG_3D_CTRL        41U    /* 3D环绕控制寄存器 */
#define WM8978_REG_OUT_CTRL       43U    /* 输出相位控制寄存器 */
#define WM8978_REG_LEFT_MIC_PGA   45U    /* 左通道MIC PGA增益寄存器 */
#define WM8978_REG_RIGHT_MIC_PGA  46U    /* 右通道MIC PGA增益寄存器 */
#define WM8978_REG_LEFT_INPUT     47U    /* 左通道输入控制寄存器 */
#define WM8978_REG_RIGHT_INPUT    48U    /* 右通道输入控制寄存器 */
#define WM8978_REG_OUTPUT_CTRL    49U    /* 输出配置寄存器 */
#define WM8978_REG_INPUT_MUX      44U    /* 输入多路复用寄存器 */
#define WM8978_REG_LEFT_MIXER     50U    /* 左通道混音器控制寄存器 */
#define WM8978_REG_RIGHT_MIXER    51U    /* 右通道混音器控制寄存器 */
#define WM8978_REG_HP_LEFT_VOL    52U    /* 左声道耳机音量寄存器 */
#define WM8978_REG_HP_RIGHT_VOL   53U    /* 右声道耳机音量寄存器 */
#define WM8978_REG_SPK_LEFT_VOL   54U    /* 左声道喇叭音量寄存器 */
#define WM8978_REG_SPK_RIGHT_VOL  55U    /* 右声道喇叭音量寄存器 */
#define WM8978_REG_EQ1            18U    /* 均衡器1控制寄存器 */
#define WM8978_REG_EQ2            19U    /* 均衡器2控制寄存器 */
#define WM8978_REG_EQ3            20U    /* 均衡器3控制寄存器 */
#define WM8978_REG_EQ4            21U    /* 均衡器4控制寄存器 */
#define WM8978_REG_EQ5            22U    /* 均衡器5控制寄存器 */

/**************************** 功能位与参数宏定义 ****************************/
/* MIC增益参数: 0~63对应-12dB~+35.25dB, 步长0.75dB */
#define WM8978_MIC_GAIN_MASK      0x3FU

/* LINEIN/AUX增益参数: 0~7对应-12dB~+6dB, 步长3dB */
#define WM8978_LINEIN_GAIN_MASK   0x07U
#define WM8978_AUX_GAIN_MASK      0x07U

/* 耳机/喇叭音量参数: 0~63级, bit6为静音位 */
#define WM8978_VOLUME_MASK        0x3FU
#define WM8978_VOLUME_MUTE_Pos    6U
#define WM8978_VOLUME_MUTE_Msk    (1U << WM8978_VOLUME_MUTE_Pos)
#define WM8978_VOLUME_UPDATE_Pos  8U
#define WM8978_VOLUME_UPDATE_Msk  (1U << WM8978_VOLUME_UPDATE_Pos)

/* 3D环绕深度参数: 0~15级 */
#define WM8978_3D_DEPTH_MASK      0x0FU

/* EQ参数: 截止频率0~3档, 增益0~24对应-12~+12dB */
#define WM8978_EQ_CFREQ_MASK      0x03U
#define WM8978_EQ_GAIN_MAX        24U
#define WM8978_EQ_DIR_Pos         8U
#define WM8978_EQ_DIR_Msk         (1U << WM8978_EQ_DIR_Pos)

/* I2S工作格式 */
#define WM8978_I2S_FMT_LSB        0U     /* 右对齐(LSB) */
#define WM8978_I2S_FMT_MSB        1U     /* 左对齐(MSB) */
#define WM8978_I2S_FMT_PHILIPS    2U     /* 飞利浦标准I2S */
#define WM8978_I2S_FMT_PCM        3U     /* PCM/DSP格式 */

/* I2S数据位宽 */
#define WM8978_I2S_LEN_16BIT      0U     /* 16位 */
#define WM8978_I2S_LEN_20BIT      1U     /* 20位 */
#define WM8978_I2S_LEN_24BIT      2U     /* 24位 */
#define WM8978_I2S_LEN_32BIT      3U     /* 32位 */

/**************************** EQ频段参数 ****************************/
/* EQ1 低频段截止频率 */
#define EQ1_80Hz                  0X00
#define EQ1_105Hz                 0X01
#define EQ1_135Hz                 0X02
#define EQ1_175Hz                 0X03

/* EQ2 中低频段中心频率 */
#define EQ2_230Hz                 0X00
#define EQ2_300Hz                 0X01
#define EQ2_385Hz                 0X02
#define EQ2_500Hz                 0X03

/* EQ3 中频段中心频率 */
#define EQ3_650Hz                 0X00
#define EQ3_850Hz                 0X01
#define EQ3_1100Hz                0X02
#define EQ3_14000Hz               0X03

/* EQ4 中高频段中心频率 */
#define EQ4_1800Hz                0X00
#define EQ4_2400Hz                0X01
#define EQ4_3200Hz                0X02
#define EQ4_4100Hz                0X03

/* EQ5 高频段中心频率 */
#define EQ5_5300Hz                0X00
#define EQ5_6900Hz                0X01
#define EQ5_9000Hz                0X02
#define EQ5_11700Hz               0X03

/**************************** 函数声明 ****************************/
/**
  * @brief  WM8978芯片初始化
  * @retval 0 - 初始化成功; 非0 - 错误代码
  */
uint8_t WM8978_Init(void);

/**
  * @brief  DAC与ADC通道使能配置
  * @param  dacen: 1-使能DAC; 0-关闭DAC
  * @param  adcen: 1-使能ADC; 0-关闭ADC
  * @retval 无
  */
void WM8978_ADDA_Cfg(uint8_t dacen, uint8_t adcen);

/**
  * @brief  音频输入通道配置
  * @param  micen:    1-使能MIC输入; 0-关闭MIC输入
  * @param  lineinen: 1-使能LINEIN输入; 0-关闭LINEIN输入
  * @param  auxen:    1-使能AUX输入; 0-关闭AUX输入
  * @retval 无
  */
void WM8978_Input_Cfg(uint8_t micen, uint8_t lineinen, uint8_t auxen);

/**
  * @brief  音频输出通道配置
  * @param  dacen:  1-使能DAC输出(放音); 0-关闭DAC输出
  * @param  bpsen:  1-使能Bypass直通输出; 0-关闭Bypass
  * @retval 无
  */
void WM8978_Output_Cfg(uint8_t dacen, uint8_t bpsen);

/**
  * @brief  MIC输入PGA增益设置
  * @param  gain: 增益值 0~63，对应-12dB~+35.25dB
  * @retval 无
  */
void WM8978_MIC_Gain(uint8_t gain);

/**
  * @brief  LINEIN输入增益设置
  * @param  gain: 增益值 0~7，0表示关闭通道，1~7对应-12dB~+6dB
  * @retval 无
  */
void WM8978_LINEIN_Gain(uint8_t gain);

/**
  * @brief  AUX输入增益设置
  * @param  gain: 增益值 0~7，0表示关闭通道，1~7对应-12dB~+6dB
  * @retval 无
  */
void WM8978_AUX_Gain(uint8_t gain);

/**
  * @brief  WM8978寄存器写入
  * @param  reg: 寄存器地址 0~57
  * @param  val: 9位寄存器值
  * @retval 0 - 写入成功; 非0 - 错误代码
  */
uint8_t WM8978_Write_Reg(uint8_t reg, uint16_t val);

/**
  * @brief  WM8978寄存器读取(读取本地缓存值)
  * @param  reg: 寄存器地址 0~57
  * @retval 本地缓存的9位寄存器值
  * @note   WM8978硬件不支持寄存器回读，返回值为本地缓存
  */
uint16_t WM8978_Read_Reg(uint8_t reg);

/**
  * @brief  耳机左右声道音量设置
  * @param  voll: 左声道音量 0~63
  * @param  volr: 右声道音量 0~63
  * @retval 无
  * @note   音量为0时自动开启静音
  */
void WM8978_HPvol_Set(uint8_t voll, uint8_t volr);

/**
  * @brief  喇叭音量设置
  * @param  volx: 喇叭音量 0~63
  * @retval 无
  * @note   音量为0时自动开启静音
  */
void WM8978_SPKvol_Set(uint8_t volx);

/**
  * @brief  I2S接口工作模式配置
  * @param  fmt: 音频协议格式，参考WM8978_I2S_FMT_*定义
  * @param  len: 数据位宽，参考WM8978_I2S_LEN_*定义
  * @retval 无
  */
void WM8978_I2S_Cfg(uint8_t fmt, uint8_t len);

/**
  * @brief  3D环绕声强度设置
  * @param  depth: 3D强度 0~15，0最弱，15最强
  * @retval 无
  */
void WM8978_3D_Set(uint8_t depth);

/**
  * @brief  EQ与3D作用方向选择
  * @param  dir: 0-作用于ADC路径; 1-作用于DAC路径(默认)
  * @retval 无
  */
void WM8978_EQ_3D_Dir(uint8_t dir);

/**
  * @brief  EQ1频段参数设置
  * @param  cfreq: 截止频率档位 0~3
  * @param  gain:  增益值 0~24，对应-12dB~+12dB
  * @retval 无
  */
void WM8978_EQ1_Set(uint8_t cfreq, uint8_t gain);

/**
  * @brief  EQ2频段参数设置
  * @param  cfreq: 中心频率档位 0~3
  * @param  gain:  增益值 0~24，对应-12dB~+12dB
  * @retval 无
  */
void WM8978_EQ2_Set(uint8_t cfreq, uint8_t gain);

/**
  * @brief  EQ3频段参数设置
  * @param  cfreq: 中心频率档位 0~3
  * @param  gain:  增益值 0~24，对应-12dB~+12dB
  * @retval 无
  */
void WM8978_EQ3_Set(uint8_t cfreq, uint8_t gain);

/**
  * @brief  EQ4频段参数设置
  * @param  cfreq: 中心频率档位 0~3
  * @param  gain:  增益值 0~24，对应-12dB~+12dB
  * @retval 无
  */
void WM8978_EQ4_Set(uint8_t cfreq, uint8_t gain);

/**
  * @brief  EQ5频段参数设置
  * @param  cfreq: 中心频率档位 0~3
  * @param  gain:  增益值 0~24，对应-12dB~+12dB
  * @retval 无
  */
void WM8978_EQ5_Set(uint8_t cfreq, uint8_t gain);

#endif /* __WM8978_H */