#include "ctiic.h"

/************************** 私有函数 **************************/
/**
 * @brief  2微秒延时函数（针对216MHz系统时钟校准）
 * @note   放置在D1 RAM区提升执行效率，volatile防止编译器优化
 * @param  无
 * @retval 无
 */
__attribute__((section(".RAM_D1"))) void delay_2us(void)
{
    volatile uint32_t i = 108; // 216MHz主频下，计数108约2us延时
    while(i--);
}

/**
 * @brief  I2C通信速度控制延时
 * @note   封装底层延时函数，统一IIC时序延时标准
 * @param  无
 * @retval 无
 */
void CT_Delay(void)
{
    delay_2us();
}

/************************** 公有函数实现 **************************/
/**
 * @brief  电容触摸芯片IIC接口初始化
 * @note   配置PH6(SCL)、PI3(SDA)为开漏输出、上拉、高速模式
 * @param  无
 * @retval 无
 */
void CT_IIC_Init(void)
{
    GPIO_InitTypeDef GPIO_Initure;
    
    __HAL_RCC_GPIOH_CLK_ENABLE();			// 使能GPIOH时钟
    __HAL_RCC_GPIOI_CLK_ENABLE();			// 使能GPIOI时钟

    // 配置PH6（SCL引脚）
    GPIO_Initure.Pin = GPIO_PIN_6;          
    GPIO_Initure.Mode = GPIO_MODE_OUTPUT_OD; // 开漏输出（IIC总线标准）
    GPIO_Initure.Pull = GPIO_PULLUP;        // 上拉电阻（保证空闲电平为高）
    GPIO_Initure.Speed = GPIO_SPEED_HIGH;   // 高速模式
    HAL_GPIO_Init(GPIOH, &GPIO_Initure);    // 初始化PH6

    // 配置PI3（SDA引脚）
    GPIO_Initure.Pin = GPIO_PIN_3;          
    HAL_GPIO_Init(GPIOI, &GPIO_Initure);    // 初始化PI3
}

/**
 * @brief  产生IIC起始信号
 * @note   起始条件：SCL高电平时，SDA从高到低跳变
 *         起始后拉低SCL，钳住总线准备收发数据
 * @param  无
 * @retval 无
 */
void CT_IIC_Start(void)
{
    CT_IIC_SDA(1);  // SDA先置高
    CT_IIC_SCL(1);  // SCL置高
    CT_Delay();     // 延时保证时序稳定
    CT_IIC_SDA(0);  // SDA拉低：SCL高时SDA从高到低跳变（起始信号）
    CT_Delay();     
    CT_IIC_SCL(0);  // 拉低SCL，总线进入数据收发状态
    CT_Delay();
}

/**
 * @brief  产生IIC停止信号
 * @note   停止条件：SCL高电平时，SDA从低到高跳变
 *         停止后释放总线，总线回到空闲状态
 * @param  无
 * @retval 无
 */
void CT_IIC_Stop(void)
{
    CT_IIC_SDA(0);  // SDA先置低
    CT_Delay();     
    CT_IIC_SCL(1);  // SCL置高
    CT_Delay();     
    CT_IIC_SDA(1);  // SDA拉高：SCL高时SDA从低到高跳变（停止信号）
    CT_Delay();
}

/**
 * @brief  等待从机的ACK应答信号
 * @note   超时时间约250*2us，超时则发送停止信号并返回失败
 * @param  无
 * @retval 1-接收应答失败；0-接收应答成功
 */
uint8_t CT_IIC_Wait_Ack(void)
{
    uint8_t ucErrTime = 0;  // 超时计数
    uint8_t rack = 0;       // 应答状态：0成功，1失败

    CT_IIC_SDA(1);  // 释放SDA总线，等待从机拉低
    CT_Delay();     
    CT_IIC_SCL(1);  // SCL置高，等待从机应答
    CT_Delay();

    // 等待SDA被从机拉低（应答）
    while (CT_READ_SDA)
    {
        ucErrTime++;
        // 超时判定：超过250次延时（约500us）则判定应答失败
        if (ucErrTime > 250)
        {
            CT_IIC_Stop();  // 发送停止信号
            rack = 1;       // 标记应答失败
            break;
        }
        CT_Delay();
    }

    CT_IIC_SCL(0);  // 拉低SCL，结束应答检测
    CT_Delay();
    return rack;    // 返回应答状态
}

/**
 * @brief  主动发送ACK应答信号
 * @note   主机接收完一字节后，向从机发送ACK确认，通知从机继续发送
 * @param  无
 * @retval 无
 */
void CT_IIC_Ack(void)
{
    CT_IIC_SDA(0);  // 拉低SDA表示ACK
    CT_Delay();     
    CT_IIC_SCL(1);  // SCL置高，让从机检测ACK
    CT_Delay();     
    CT_IIC_SCL(0);  // 拉低SCL
    CT_Delay();     
    CT_IIC_SDA(1);  // 释放SDA总线
    CT_Delay();
}

/**
 * @brief  发送nACK非应答信号
 * @note   主机接收完最后一字节后，发送nACK，通知从机停止发送
 * @param  无
 * @retval 无
 */
void CT_IIC_NAck(void)
{
    CT_IIC_SDA(1);  // 置高SDA表示nACK
    CT_Delay();     
    CT_IIC_SCL(1);  // SCL置高，让从机检测nACK
    CT_Delay();     
    CT_IIC_SCL(0);  // 拉低SCL
    CT_Delay();
}

/**
 * @brief  IIC总线发送一个字节数据
 * @note   高位先行，逐位发送8bit数据，发送完成后释放SDA
 * @param  txd：要发送的字节数据
 * @retval 无
 */
void CT_IIC_Send_Byte(uint8_t txd)
{
    uint8_t t;
    // 逐位发送8bit数据（高位先行）
    for (t = 0; t < 8; t++)
    {
        CT_IIC_SDA((txd & 0x80) >> 7); // 发送当前最高位
        CT_Delay();                    // 延时保证时序
        CT_IIC_SCL(1);                 // SCL置高，从机读取数据
        CT_Delay();                    // 延时保证时序
        CT_IIC_SCL(0);                 // SCL拉低，准备下一位
        txd <<= 1;                     // 左移一位，准备下一位数据
    }
    CT_IIC_SDA(1); // 发送完成后释放SDA总线
}

/**
 * @brief  IIC总线读取一个字节数据
 * @note   高位先行，逐位接收8bit数据，接收完成后发送ACK/nACK
 * @param  ack：1-发送ACK应答；0-发送nACK非应答
 * @retval 接收到的字节数据
 */
uint8_t CT_IIC_Read_Byte(uint8_t ack)
{
    uint8_t i, receive = 0;
    // 逐位接收8bit数据（高位先行）
    for (i = 0; i < 8; i++ )
    {
        receive <<= 1;        // 左移一位，准备接收下一位
        CT_IIC_SCL(1);        // SCL置高，从机输出数据
        CT_Delay();           // 延时保证时序
        
        if (CT_READ_SDA)      // 读取SDA电平，高则置1，低则保持0
            receive++;
        
        CT_IIC_SCL(0);        // SCL拉低，准备下一位
        CT_Delay();           // 延时保证时序
    }
    // 根据参数发送ACK或nACK
    if (!ack)
        CT_IIC_NAck(); // 发送nACK，终止接收
    else
        CT_IIC_Ack();  // 发送ACK，继续接收
    return receive;    // 返回接收到的字节
}
