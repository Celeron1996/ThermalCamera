#ifndef __MYCT_IIC_H
#define __MYCT_IIC_H

#include "stdint.h"
#include "stm32f7xx_hal.h"

/************************** IO方向/操作 宏定义 **************************/
// PI3 设置为输入模式（SDA引脚）
#define CT_SDA_IN()  {GPIOI->MODER&=~(3<<(3*2));GPIOI->MODER|=0<<3*2;}
// PI3 设置为输出模式（SDA引脚）
#define CT_SDA_OUT() {GPIOI->MODER&=~(3<<(3*2));GPIOI->MODER|=1<<3*2;}

// SCL引脚（PH6）电平设置：n=1 置高；n=0 置低
#define CT_IIC_SCL(n) (n?HAL_GPIO_WritePin(GPIOH,GPIO_PIN_6,GPIO_PIN_SET):HAL_GPIO_WritePin(GPIOH,GPIO_PIN_6,GPIO_PIN_RESET))
// SDA引脚（PI3）电平设置：n=1 置高；n=0 置低
#define CT_IIC_SDA(n) (n?HAL_GPIO_WritePin(GPIOI,GPIO_PIN_3,GPIO_PIN_SET):HAL_GPIO_WritePin(GPIOI,GPIO_PIN_3,GPIO_PIN_RESET))
// 读取SDA引脚（PI3）电平状态
#define CT_READ_SDA   HAL_GPIO_ReadPin(GPIOI,GPIO_PIN_3)

/************************** 函数声明 **************************/
/**
 * @brief  初始化IIC通信的IO口
 * @note   配置PH6(SCL)、PI3(SDA)为开漏输出、上拉、高速模式
 * @param  无
 * @retval 无
 */
void CT_IIC_Init(void);                

/**
 * @brief  发送IIC开始信号
 * @note   起始条件：SCL高电平时，SDA从高到低跳变
 * @param  无
 * @retval 无
 */
void CT_IIC_Start(void);			

/**
 * @brief  发送IIC停止信号
 * @note   停止条件：SCL高电平时，SDA从低到高跳变
 * @param  无
 * @retval 无
 */
void CT_IIC_Stop(void);	  			

/**
 * @brief  IIC总线发送一个字节数据
 * @note   高位先行，逐位发送8bit数据
 * @param  txd：要发送的字节数据
 * @retval 无
 */
void CT_IIC_Send_Byte(uint8_t txd);		

/**
 * @brief  IIC总线读取一个字节数据
 * @note   高位先行，逐位接收8bit数据，接收完成后发送ACK/nACK
 * @param  ack：1-发送ACK应答；0-发送nACK非应答
 * @retval 接收到的字节数据
 */
uint8_t CT_IIC_Read_Byte(uint8_t ack);	

/**
 * @brief  等待从机的ACK应答信号
 * @note   超时时间约250*2us，超时则返回应答失败
 * @param  无
 * @retval 1-接收应答失败；0-接收应答成功
 */
uint8_t CT_IIC_Wait_Ack(void); 			

/**
 * @brief  主动发送ACK应答信号
 * @note   主机接收完一字节后，向从机发送ACK确认
 * @param  无
 * @retval 无
 */
void CT_IIC_Ack(void);				

/**
 * @brief  发送nACK非应答信号
 * @note   主机接收完最后一字节后，发送nACK终止接收
 * @param  无
 * @retval 无
 */
void CT_IIC_NAck(void);				

#endif
