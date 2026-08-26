/**
  ******************************************************************************
  * @file    wm8978.c
  * @brief   WM8978音频编解码器驱动实现
  *          基于软件I2C实现寄存器配置，包含本地寄存器缓存机制
  ******************************************************************************
  * @attention
  * 本程序仅供学习使用，未经作者许可不得用于其他商业用途
  * 版权所有 (C) 广州市星翼电子科技有限公司 2014-2024
  ******************************************************************************
  */

#include "wm8978.h"
#include "stm32f7xx_hal.h"

/* I2C2句柄，由CubeMX生成，在main.c或i2c.c中定义 */
extern I2C_HandleTypeDef hi2c2;


/**************************** 本地寄存器缓存 ****************************/
/**
  * @brief WM8978寄存器值缓存区
  * @note  WM8978硬件不支持I2C读操作，因此本地维护所有寄存器镜像
  *        写寄存器时同步更新缓存，读寄存器直接返回缓存值
  *        寄存器值为9位宽度，使用uint16_t存储
  */
static uint16_t WM8978_REGVAL_TBL[WM8978_REG_NUM] =
{
    0X0000, 0X0000, 0X0000, 0X0000, 0X0050, 0X0000, 0X0140, 0X0000,
    0X0000, 0X0000, 0X0000, 0X00FF, 0X00FF, 0X0000, 0X0100, 0X00FF,
    0X00FF, 0X0000, 0X012C, 0X002C, 0X002C, 0X002C, 0X002C, 0X0000,
    0X0032, 0X0000, 0X0000, 0X0000, 0X0000, 0X0000, 0X0000, 0X0000,
    0X0038, 0X000B, 0X0032, 0X0000, 0X0008, 0X000C, 0X0093, 0X00E9,
    0X0000, 0X0000, 0X0000, 0X0000, 0X0003, 0X0010, 0X0010, 0X0100,
    0X0100, 0X0002, 0X0001, 0X0001, 0X0039, 0X0039, 0X0039, 0X0039,
    0X0001, 0X0001
};

/**
  * @brief  WM8978芯片初始化
  * @retval 0 - 初始化成功; 非0 - 错误代码
  */
uint8_t WM8978_Init(void)
{
    uint8_t res;    /* 操作返回状态 */

    /* I2C2已在CubeMX的MX_I2C2_Init()中初始化，此处无需额外操作 */

    res = WM8978_Write_Reg(WM8978_REG_RESET, 0X0000);       /* 执行软复位 */
    if (res != 0U)
    {
        return 1U;                                          /* 通信失败，芯片异常 */
    }

    /* 电源与基础模块配置 */
    WM8978_Write_Reg(WM8978_REG_POWER1, 0X001BU);           /* 使能MIC偏置、基准电压、VMID 5K阻抗 */
    WM8978_Write_Reg(WM8978_REG_POWER2, 0X01B0U);           /* 使能耳机输出、左右通道BOOST */
    WM8978_Write_Reg(WM8978_REG_POWER3, 0X006CU);           /* 使能喇叭输出、左右混音器 */
    WM8978_Write_Reg(WM8978_REG_CLOCK, 0X0000U);            /* MCLK由外部晶振提供 */

    /* 输出与增益配置 */
    WM8978_Write_Reg(WM8978_REG_OUT_CTRL, 1U << 4);         /* ROUT2相位反向，适配BTL喇叭驱动 */
    WM8978_Write_Reg(WM8978_REG_LEFT_INPUT, 1U << 8);       /* 左通道MIC BOOST 20dB增益 */
    WM8978_Write_Reg(WM8978_REG_RIGHT_INPUT, 1U << 8);      /* 右通道MIC BOOST 20dB增益 */
    WM8978_Write_Reg(WM8978_REG_OUTPUT_CTRL, 1U << 1);      /* 开启过热保护 */
    WM8978_Write_Reg(WM8978_REG_OUTPUT_CTRL, 1U << 2);      /* 喇叭输出1.5倍升压 */

    /* ADC/DAC采样配置 */
    WM8978_Write_Reg(WM8978_REG_ADC_DAC_CTRL, 1U << 3);    /* 关闭软静音，128倍过采样，最优信噪比 */
    WM8978_Write_Reg(WM8978_REG_ADC_RATE, 1U << 3);        /* ADC 128倍过采样率 */

    return 0U;
}

/**
  * @brief  WM8978寄存器写入
  * @param  reg: 寄存器地址 0~57
  * @param  val: 9位寄存器值
  * @retval 0 - 写入成功; 非0 - 错误代码
  * @note   WM8978 I2C帧格式: 器件地址 + (7位reg_addr + 1位数据最高位) + 数据低8位
  */
uint8_t WM8978_Write_Reg(uint8_t reg, uint16_t val)
{
    uint8_t buf[2];

    /* WM8978 I2C帧: (reg[6:0] << 1 | val[8]) + val[7:0] */
    buf[0] = (reg << 1) | ((val >> 8) & 0x01U);
    buf[1] = val & 0xFFU;

    if (HAL_I2C_Master_Transmit(&hi2c2, WM8978_DEV_ADDR << 1, buf, 2U, 100U) != HAL_OK)
    {
        return 1U;
    }

    WM8978_REGVAL_TBL[reg] = val;                           /* 同步更新本地寄存器缓存 */

    return 0U;
}

/**
  * @brief  WM8978寄存器读取(读取本地缓存值)
  * @param  reg: 寄存器地址 0~57
  * @retval 本地缓存的9位寄存器值
  * @note   WM8978硬件不支持寄存器回读，返回值为本地维护的镜像
  */
uint16_t WM8978_Read_Reg(uint8_t reg)
{
    return WM8978_REGVAL_TBL[reg];
}

/**
  * @brief  DAC与ADC通道使能配置
  * @param  dacen: 1-使能DAC; 0-关闭DAC
  * @param  adcen: 1-使能ADC; 0-关闭ADC
  * @retval 无
  */
void WM8978_ADDA_Cfg(uint8_t dacen, uint8_t adcen)
{
    uint16_t regval;    /* 寄存器临时变量 */

    /* 配置DAC通道 */
    regval = WM8978_Read_Reg(WM8978_REG_POWER3);
    if (dacen != 0U)
    {
        regval |= 0x0003U;                              /* 使能左右声道DAC */
    }
    else
    {
        regval &= ~0x0003U;                             /* 关闭左右声道DAC */
    }
    WM8978_Write_Reg(WM8978_REG_POWER3, regval);

    /* 配置ADC通道 */
    regval = WM8978_Read_Reg(WM8978_REG_POWER2);
    if (adcen != 0U)
    {
        regval |= 0x0003U;                              /* 使能左右声道ADC */
    }
    else
    {
        regval &= ~0x0003U;                             /* 关闭左右声道ADC */
    }
    WM8978_Write_Reg(WM8978_REG_POWER2, regval);
}

/**
  * @brief  音频输入通道配置
  * @param  micen:    1-使能MIC输入; 0-关闭MIC输入
  * @param  lineinen: 1-使能LINEIN输入; 0-关闭LINEIN输入
  * @param  auxen:    1-使能AUX输入; 0-关闭AUX输入
  * @retval 无
  */
void WM8978_Input_Cfg(uint8_t micen, uint8_t lineinen, uint8_t auxen)
{
    uint16_t regval;    /* 寄存器临时变量 */

    /* MIC输入PGA使能控制 */
    regval = WM8978_Read_Reg(WM8978_REG_POWER2);
    if (micen != 0U)
    {
        regval |= 3U << 2;                              /* 开启左右通道输入PGA */
    }
    else
    {
        regval &= ~(3U << 2);                           /* 关闭左右通道输入PGA */
    }
    WM8978_Write_Reg(WM8978_REG_POWER2, regval);

    /* MIC输入路径开关 */
    regval = WM8978_Read_Reg(WM8978_REG_INPUT_MUX);
    if (micen != 0U)
    {
        regval |= (3U << 4) | (3U << 0);                /* 连接左右MIC差分输入到PGA */
    }
    else
    {
        regval &= ~((3U << 4) | (3U << 0));             /* 断开左右MIC输入路径 */
    }
    WM8978_Write_Reg(WM8978_REG_INPUT_MUX, regval);

    /* LINEIN通道增益控制 */
    if (lineinen != 0U)
    {
        WM8978_LINEIN_Gain(5U);                         /* LINEIN默认0dB增益 */
    }
    else
    {
        WM8978_LINEIN_Gain(0U);                         /* 关闭LINEIN通道 */
    }

    /* AUX通道增益控制 */
    if (auxen != 0U)
    {
        WM8978_AUX_Gain(7U);                            /* AUX默认+6dB增益 */
    }
    else
    {
        WM8978_AUX_Gain(0U);                            /* 关闭AUX通道 */
    }
}

/**
  * @brief  音频输出通道配置
  * @param  dacen:  1-使能DAC输出(放音); 0-关闭DAC输出
  * @param  bpsen:  1-使能Bypass直通输出; 0-关闭Bypass
  * @retval 无
  */
void WM8978_Output_Cfg(uint8_t dacen, uint8_t bpsen)
{
    uint16_t regval = 0U;

    if (dacen != 0U)
    {
        regval |= 1U << 0;                              /* 使能DAC到混音器 */
    }

    if (bpsen != 0U)
    {
        regval |= 1U << 1;                              /* 使能Bypass直通路径 */
        regval |= 5U << 2;                              /* Bypass路径默认0dB增益 */
    }

    WM8978_Write_Reg(WM8978_REG_LEFT_MIXER, regval);    /* 配置左通道混音器 */
    WM8978_Write_Reg(WM8978_REG_RIGHT_MIXER, regval);   /* 配置右通道混音器 */
}

/**
  * @brief  MIC输入PGA增益设置
  * @param  gain: 增益值 0~63，对应-12dB~+35.25dB
  * @retval 无
  */
void WM8978_MIC_Gain(uint8_t gain)
{
    gain &= WM8978_MIC_GAIN_MASK;

    WM8978_Write_Reg(WM8978_REG_LEFT_MIC_PGA, gain);
    WM8978_Write_Reg(WM8978_REG_RIGHT_MIC_PGA, gain | (1U << 8));
}

/**
  * @brief  LINEIN输入增益设置
  * @param  gain: 增益值 0~7，0表示关闭通道，1~7对应-12dB~+6dB
  * @retval 无
  */
void WM8978_LINEIN_Gain(uint8_t gain)
{
    uint16_t regval;

    gain &= WM8978_LINEIN_GAIN_MASK;

    /* 左通道LINEIN增益 */
    regval = WM8978_Read_Reg(WM8978_REG_LEFT_INPUT);
    regval &= ~(7U << 4);
    WM8978_Write_Reg(WM8978_REG_LEFT_INPUT, regval | (gain << 4));

    /* 右通道LINEIN增益 */
    regval = WM8978_Read_Reg(WM8978_REG_RIGHT_INPUT);
    regval &= ~(7U << 4);
    WM8978_Write_Reg(WM8978_REG_RIGHT_INPUT, regval | (gain << 4));
}

/**
  * @brief  AUX输入增益设置
  * @param  gain: 增益值 0~7，0表示关闭通道，1~7对应-12dB~+6dB
  * @retval 无
  */
void WM8978_AUX_Gain(uint8_t gain)
{
    uint16_t regval;

    gain &= WM8978_AUX_GAIN_MASK;

    /* 左通道AUX增益 */
    regval = WM8978_Read_Reg(WM8978_REG_LEFT_INPUT);
    regval &= ~(7U << 0);
    WM8978_Write_Reg(WM8978_REG_LEFT_INPUT, regval | gain);

    /* 右通道AUX增益 */
    regval = WM8978_Read_Reg(WM8978_REG_RIGHT_INPUT);
    regval &= ~(7U << 0);
    WM8978_Write_Reg(WM8978_REG_RIGHT_INPUT, regval | gain);
}

/**
  * @brief  I2S接口工作模式配置
  * @param  fmt: 音频协议格式，参考WM8978_I2S_FMT_*定义
  * @param  len: 数据位宽，参考WM8978_I2S_LEN_*定义
  * @retval 无
  */
void WM8978_I2S_Cfg(uint8_t fmt, uint8_t len)
{
    fmt &= 0x03U;
    len &= 0x03U;

    WM8978_Write_Reg(WM8978_REG_AUDIO_IF, (fmt << 3) | (len << 5));
}

/**
  * @brief  耳机左右声道音量设置
  * @param  voll: 左声道音量 0~63
  * @param  volr: 右声道音量 0~63
  * @retval 无
  * @note   音量为0时自动开启静音，右声道带音量更新位
  */
void WM8978_HPvol_Set(uint8_t voll, uint8_t volr)
{
    voll &= WM8978_VOLUME_MASK;
    volr &= WM8978_VOLUME_MASK;

    /* 音量为0时自动置位静音位 */
    if (voll == 0U)
    {
        voll |= WM8978_VOLUME_MUTE_Msk;
    }
    if (volr == 0U)
    {
        volr |= WM8978_VOLUME_MUTE_Msk;
    }

    WM8978_Write_Reg(WM8978_REG_HP_LEFT_VOL, voll);
    /* 右声道带HPVU位，写入后同步更新双声道音量 */
    WM8978_Write_Reg(WM8978_REG_HP_RIGHT_VOL, volr | WM8978_VOLUME_UPDATE_Msk);
}

/**
  * @brief  喇叭音量设置
  * @param  volx: 喇叭音量 0~63
  * @retval 无
  * @note   音量为0时自动开启静音，右声道带音量更新位
  */
void WM8978_SPKvol_Set(uint8_t volx)
{
    volx &= WM8978_VOLUME_MASK;

    /* 音量为0时自动置位静音位 */
    if (volx == 0U)
    {
        volx |= WM8978_VOLUME_MUTE_Msk;
    }

    WM8978_Write_Reg(WM8978_REG_SPK_LEFT_VOL, volx);
    /* 右声道带SPKVU位，写入后同步更新双声道音量 */
    WM8978_Write_Reg(WM8978_REG_SPK_RIGHT_VOL, volx | WM8978_VOLUME_UPDATE_Msk);
}

/**
  * @brief  3D环绕声强度设置
  * @param  depth: 3D强度 0~15，0最弱，15最强
  * @retval 无
  */
void WM8978_3D_Set(uint8_t depth)
{
    depth &= WM8978_3D_DEPTH_MASK;
    WM8978_Write_Reg(WM8978_REG_3D_CTRL, depth);
}

/**
  * @brief  EQ与3D作用方向选择
  * @param  dir: 0-作用于ADC路径; 1-作用于DAC路径(默认)
  * @retval 无
  */
void WM8978_EQ_3D_Dir(uint8_t dir)
{
    uint16_t regval;

    regval = WM8978_Read_Reg(WM8978_REG_EQ1);
    if (dir != 0U)
    {
        regval |= WM8978_EQ_DIR_Msk;
    }
    else
    {
        regval &= ~WM8978_EQ_DIR_Msk;
    }
    WM8978_Write_Reg(WM8978_REG_EQ1, regval);
}

/**
  * @brief  EQ1频段参数设置
  * @param  cfreq: 截止频率档位 0~3
  * @param  gain:  增益值 0~24，对应-12dB~+12dB
  * @retval 无
  */
void WM8978_EQ1_Set(uint8_t cfreq, uint8_t gain)
{
    uint16_t regval;

    cfreq &= WM8978_EQ_CFREQ_MASK;
    if (gain > WM8978_EQ_GAIN_MAX)
    {
        gain = WM8978_EQ_GAIN_MAX;
    }
    gain = WM8978_EQ_GAIN_MAX - gain;

    regval = WM8978_Read_Reg(WM8978_REG_EQ1);
    regval &= WM8978_EQ_DIR_Msk;          /* 保留方向控制位 */
    regval |= cfreq << 5;
    regval |= gain;
    WM8978_Write_Reg(WM8978_REG_EQ1, regval);
}

/**
  * @brief  EQ2频段参数设置
  * @param  cfreq: 中心频率档位 0~3
  * @param  gain:  增益值 0~24，对应-12dB~+12dB
  * @retval 无
  */
void WM8978_EQ2_Set(uint8_t cfreq, uint8_t gain)
{
    uint16_t regval = 0U;

    cfreq &= WM8978_EQ_CFREQ_MASK;
    if (gain > WM8978_EQ_GAIN_MAX)
    {
        gain = WM8978_EQ_GAIN_MAX;
    }
    gain = WM8978_EQ_GAIN_MAX - gain;

    regval |= cfreq << 5;
    regval |= gain;
    WM8978_Write_Reg(WM8978_REG_EQ2, regval);
}

/**
  * @brief  EQ3频段参数设置
  * @param  cfreq: 中心频率档位 0~3
  * @param  gain:  增益值 0~24，对应-12dB~+12dB
  * @retval 无
  */
void WM8978_EQ3_Set(uint8_t cfreq, uint8_t gain)
{
    uint16_t regval = 0U;

    cfreq &= WM8978_EQ_CFREQ_MASK;
    if (gain > WM8978_EQ_GAIN_MAX)
    {
        gain = WM8978_EQ_GAIN_MAX;
    }
    gain = WM8978_EQ_GAIN_MAX - gain;

    regval |= cfreq << 5;
    regval |= gain;
    WM8978_Write_Reg(WM8978_REG_EQ3, regval);
}

/**
  * @brief  EQ4频段参数设置
  * @param  cfreq: 中心频率档位 0~3
  * @param  gain:  增益值 0~24，对应-12dB~+12dB
  * @retval 无
  */
void WM8978_EQ4_Set(uint8_t cfreq, uint8_t gain)
{
    uint16_t regval = 0U;

    cfreq &= WM8978_EQ_CFREQ_MASK;
    if (gain > WM8978_EQ_GAIN_MAX)
    {
        gain = WM8978_EQ_GAIN_MAX;
    }
    gain = WM8978_EQ_GAIN_MAX - gain;

    regval |= cfreq << 5;
    regval |= gain;
    WM8978_Write_Reg(WM8978_REG_EQ4, regval);
}

/**
  * @brief  EQ5频段参数设置
  * @param  cfreq: 中心频率档位 0~3
  * @param  gain:  增益值 0~24，对应-12dB~+12dB
  * @retval 无
  */
void WM8978_EQ5_Set(uint8_t cfreq, uint8_t gain)
{
    uint16_t regval = 0U;

    cfreq &= WM8978_EQ_CFREQ_MASK;
    if (gain > WM8978_EQ_GAIN_MAX)
    {
        gain = WM8978_EQ_GAIN_MAX;
    }
    gain = WM8978_EQ_GAIN_MAX - gain;

    regval |= cfreq << 5;
    regval |= gain;
    WM8978_Write_Reg(WM8978_REG_EQ5, regval);
}