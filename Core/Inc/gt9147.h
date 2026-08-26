#ifndef __GT9147_H
#define __GT9147_H	

#include "stdint.h"
#include "ctiic.h"
#include "stdio.h"
#include "string.h"

#include "log.h"
#define GT9147_LOG	LOG



/************************** IO操作宏定义 **************************/
/**
 * @brief  GT9147复位引脚控制
 * @param  n: 0-拉低复位引脚(复位) 1-拉高复位引脚(释放复位)
 * @note   复位引脚对应GPIOI_PIN_8，推挽输出模式
 */
#define GT_RST(n)  (n?HAL_GPIO_WritePin(GPIOI,GPIO_PIN_8,GPIO_PIN_SET):HAL_GPIO_WritePin(GPIOI,GPIO_PIN_8,GPIO_PIN_RESET))

/**
 * @brief  读取GT9147中断引脚状态
 * @note   中断引脚对应GPIOH_PIN_7，浮空输入模式
 * @retval GPIO_PIN_SET/GPIO_PIN_RESET
 */
#define GT_INT      HAL_GPIO_ReadPin(GPIOH,GPIO_PIN_7) 	

/************************** I2C通信命令定义 **************************/
#define GT_CMD_WR 		0X28     	// I2C写操作命令
#define GT_CMD_RD 		0X29		// I2C读操作命令
  
/************************** GT9147寄存器地址定义 **************************/
#define GT_CTRL_REG 	0X8040   	// 控制寄存器（软复位等操作）
#define GT_CFGS_REG 	0X8047   	// 配置参数起始地址寄存器
#define GT_CHECK_REG 	0X81FF   	// 配置参数校验和寄存器
#define GT_PID_REG 		0X8140   	// 产品ID寄存器（读取触摸IC型号）

#define GT_GSTID_REG 	0X814E   	// 当前触摸状态寄存器（检测触摸点数量等）
#define GT_TP1_REG 		0X8150  	// 第一个触摸点数据起始地址（坐标、压力等）
#define GT_TP2_REG 		0X8158		// 第二个触摸点数据起始地址
#define GT_TP3_REG 		0X8160		// 第三个触摸点数据起始地址
#define GT_TP4_REG 		0X8168		// 第四个触摸点数据起始地址
#define GT_TP5_REG 		0X8170		// 第五个触摸点数据起始地址  

/************************** 触摸数据结构体定义 **************************/
// 单个触摸点数据结构体
typedef struct
{
    uint8_t  touch_id;   // 触摸点ID（0~4，区分不同触摸点）
    uint16_t x;          // X轴坐标（0~4095）
    uint16_t y;          // Y轴坐标（0~4095）
    uint8_t  pressure;   // 触摸压力（0~255，部分GT9147版本不支持，固定为0）
    uint8_t  area;       // 触摸面积（0~255，部分GT9147版本不支持，固定为0）
    uint8_t  valid;      // 触摸点有效标志：1-有效，0-无效
} GT9147_Touch_Point_t;

// 全局触摸数据结构体
typedef struct
{
    uint8_t            touch_num;    // 当前触摸点数量（0~5）
    GT9147_Touch_Point_t point[5];   // 最多支持5个触摸点
} GT9147_Touch_Data_t;


/************************** 函数声明 **************************/
/**
 * @brief  向GT9147发送配置参数
 * @param  mode: 配置参数保存模式
 *         0-参数不写入FLASH（掉电丢失）
 *         1-参数写入FLASH（掉电保存）
 * @retval 0-发送成功
 */
uint8_t GT9147_Send_Cfg(uint8_t mode);

/**
 * @brief  向GT9147指定寄存器写入数据
 * @param  reg: 目标寄存器起始地址（16位）
 * @param  buf: 待写入数据缓冲区
 * @param  len: 写入数据长度
 * @retval 0-写入成功 1-写入失败
 */
uint8_t GT9147_WR_Reg(uint16_t reg,uint8_t *buf,uint8_t len);

/**
 * @brief  从GT9147指定寄存器读取数据
 * @param  reg: 目标寄存器起始地址（16位）
 * @param  buf: 数据接收缓冲区
 * @param  len: 读取数据长度
 * @retval 无
 */
void GT9147_RD_Reg(uint16_t reg,uint8_t *buf,uint8_t len); 

/**
 * @brief  GT9147触摸屏初始化
 * @retval 0-初始化成功 1-初始化失败（IC型号不匹配等）
 */
uint8_t GT9147_Init(void);

/**
 * @brief  GT9147触摸扫描函数（主动读取寄存器检测触摸状态）
 * @note   1. 直接读取触摸状态寄存器判断是否有触摸，无需中断/电平检测
 *         2. 支持最多5点触摸，数据封装到结构体中
 *         3. 读取后清除状态寄存器标志，避免重复读取同一帧数据
 * @retval GT9147_Touch_Data_t: 触摸数据结构体（包含触摸点数量和各点坐标）
 */
GT9147_Touch_Data_t GT9147_Scan_Touch(void);

#endif
