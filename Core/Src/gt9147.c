#include "gt9147.h"

/**
 * @brief  STM32F767 216MHz 纯软件毫秒延时函数
 * @param  ms: 延时毫秒数 (范围: 0~4294967295)
 * @retval 无
 * @note   1. 纯CPU循环空转，阻塞执行；中断会轻微影响延时精度
 *         2. 216MHz主频下，内层21600次空循环≈1ms（精准校准）
 *         3. 使用__NOP()确保循环不被编译器优化
 */
void GT9147_Delay_ms(uint32_t ms)
{
  uint32_t i, j;
  // 外层循环：控制总延时毫秒数
  for (i = 0; i < ms; i++)
  {
    // 内层循环：单毫秒延时核心（21600次空循环匹配216MHz主频）
    for (j = 0; j < 21600; j++)
    {
      __NOP();  // 空执行指令，防止循环被优化
    }
  }
}

/**
 * @brief  GT9147触摸屏配置参数表
 * @note   1. 第一个字节为版本号(0X60)，新版本号≥FLASH原有版本号才会更新配置
 *         2. 包含触摸灵敏度、采样频率、触摸点数量、坐标范围等核心配置
 *         3. 配置表长度需与实际下发长度匹配，校验和基于此表计算
 */
const uint8_t GT9147_CFG_TBL[]=
{ 
  0X60,0XE0,0X01,0X20,0X03,0X05,0X35,0X00,0X02,0X08,
  0X1E,0X08,0X50,0X3C,0X0F,0X05,0X00,0X00,0XFF,0X67,
  0X50,0X00,0X00,0X18,0X1A,0X1E,0X14,0X89,0X28,0X0A,
  0X30,0X2E,0XBB,0X0A,0X03,0X00,0X00,0X02,0X33,0X1D,
  0X00,0X00,0X00,0X00,0X00,0X00,0X00,0X32,0X00,0X00,
  0X2A,0X1C,0X5A,0X94,0XC5,0X02,0X07,0X00,0X00,0X00,
  0XB5,0X1F,0X00,0X90,0X28,0X00,0X77,0X32,0X00,0X62,
  0X3F,0X00,0X52,0X50,0X00,0X52,0X00,0X00,0X00,0X00,
  0X00,0X00,0X00,0X00,0X00,0X00,0X00,0X00,0X00,0X00,
  0X00,0X00,0X00,0X00,0X00,0X00,0X00,0X00,0X00,0X0F,
  0X0F,0X03,0X06,0X10,0X42,0XF8,0X0F,0X14,0X00,0X00,
  0X00,0X00,0X1A,0X18,0X16,0X14,0X12,0X10,0X0E,0X0C,
  0X0A,0X08,0X00,0X00,0X00,0X00,0X00,0X00,0X00,0X00,
  0X00,0X00,0X00,0X00,0X00,0X00,0X00,0X00,0X00,0X00,
  0X00,0X00,0X29,0X28,0X24,0X22,0X20,0X1F,0X1E,0X1D,
  0X0E,0X0C,0X0A,0X08,0X06,0X05,0X04,0X02,0X00,0XFF,
  0X00,0X00,0X00,0X00,0X00,0X00,0X00,0X00,0X00,0X00,
  0X00,0XFF,0XFF,0XFF,0XFF,0XFF,0XFF,0XFF,0XFF,0XFF,
  0XFF,0XFF,0XFF,0XFF,
};  

/**
 * @brief  向GT9147发送配置参数并写入校验和
 * @param  mode: 配置保存模式
 *         0-参数不保存到FLASH（掉电丢失）
 *         1-参数保存到FLASH（掉电生效）
 * @retval 0-发送成功
 * @note   1. 先计算配置表的校验和（补码形式）
 *         2. 先下发配置表到GT_CFGS_REG起始地址
 *         3. 再下发校验和+保存模式到GT_CHECK_REG
 */
uint8_t GT9147_Send_Cfg(uint8_t mode)
{
  uint8_t buf[2];
  uint8_t i=0;
  buf[0]=0;
  buf[1]=mode;	// 是否写入到GT9147 FLASH（掉电保存标记）
  // 计算配置表校验和（累加后取补码）
  for(i=0;i<sizeof(GT9147_CFG_TBL);i++)buf[0]+=GT9147_CFG_TBL[i];
  buf[0]=(~buf[0])+1;
  // 发送配置参数到配置寄存器
  GT9147_WR_Reg(GT_CFGS_REG,(uint8_t*)GT9147_CFG_TBL,sizeof(GT9147_CFG_TBL));
  // 写入校验和与配置更新标记
  GT9147_WR_Reg(GT_CHECK_REG,buf,2);
  return 0;
} 

/**
 * @brief  向GT9147指定寄存器写入数据（I2C写操作）
 * @param  reg: 目标寄存器起始地址（16位）
 * @param  buf: 待写入数据缓冲区
 * @param  len: 写入数据长度
 * @retval 0-写入成功 1-写入失败（ACK异常）
 * @note   1. 遵循GT9147 I2C通信时序：起始位→写命令→高8位地址→低8位地址→数据→停止位
 *         2. 每发送1字节等待ACK，若ACK异常立即终止并返回失败
 */
uint8_t GT9147_WR_Reg(uint16_t reg,uint8_t *buf,uint8_t len)
{
  uint8_t i;
  uint8_t ret=0;
  CT_IIC_Start();	// I2C起始信号
  CT_IIC_Send_Byte(GT_CMD_WR);   	// 发送I2C写命令 	 
  CT_IIC_Wait_Ack();
  CT_IIC_Send_Byte(reg>>8);   	// 发送寄存器地址高8位
  CT_IIC_Wait_Ack(); 	 										  		   	
  CT_IIC_Send_Byte(reg&0XFF);   	// 发送寄存器地址低8位
  CT_IIC_Wait_Ack();  
  // 循环发送数据字节
  for(i=0;i<len;i++)
  {	   
    CT_IIC_Send_Byte(buf[i]);  	// 发送1字节数据
    ret=CT_IIC_Wait_Ack();      // 等待ACK响应
    if(ret)break;               // ACK异常则退出
  }
  CT_IIC_Stop();					// I2C停止信号	    
  return ret; 
}

/**
 * @brief  从GT9147指定寄存器读取数据（I2C读操作）
 * @param  reg: 目标寄存器起始地址（16位）
 * @param  buf: 数据接收缓冲区
 * @param  len: 读取数据长度
 * @retval 无
 * @note   1. 遵循GT9147 I2C通信时序：起始位→写命令→地址→重复起始→读命令→数据→停止位
 *         2. 最后1字节读取时发送NACK，其余字节发送ACK
 */
void GT9147_RD_Reg(uint16_t reg,uint8_t *buf,uint8_t len)
{
  uint8_t i; 
  CT_IIC_Start();	// I2C起始信号
  CT_IIC_Send_Byte(GT_CMD_WR);   // 发送I2C写命令（先写地址） 	 
  CT_IIC_Wait_Ack();
  CT_IIC_Send_Byte(reg>>8);   	// 发送寄存器地址高8位
  CT_IIC_Wait_Ack(); 	 										  		   	
  CT_IIC_Send_Byte(reg&0XFF);   	// 发送寄存器地址低8位
  CT_IIC_Wait_Ack();  
  CT_IIC_Start();  	 	   		// I2C重复起始信号
  CT_IIC_Send_Byte(GT_CMD_RD);   // 发送I2C读命令		   	
  CT_IIC_Wait_Ack();	   
  // 循环读取数据字节
  for(i=0;i<len;i++)
  {	   
    // 最后1字节发NACK，其余发ACK
    buf[i]=CT_IIC_Read_Byte(i==(len-1)?0:1);
  } 
  CT_IIC_Stop();// I2C停止信号    
} 

/**
 * @brief  GT9147触摸屏初始化（GPIO+I2C+复位+ID校验）
 * @retval 0-初始化成功 1-初始化失败（IC型号不匹配）
 * @note   1. 初始化流程：GPIO配置→I2C初始化→硬件复位→读取产品ID→ID校验→软复位（仅9147）
 *         2. 支持的IC型号：GT911/9147/1158/9271，需硬件匹配对应触摸IC
 *         3. 复位引脚、中断引脚GPIO模式动态调整（复位阶段→正常工作阶段）
 */
uint8_t GT9147_Init(void)
{
  uint8_t temp[5]; 
  GPIO_InitTypeDef GPIO_Initure;
  
  __HAL_RCC_GPIOH_CLK_ENABLE();			// 开启GPIOH时钟（中断引脚）
  __HAL_RCC_GPIOI_CLK_ENABLE();			// 开启GPIOI时钟（复位引脚）
                
  // PH7（中断引脚）初始配置：上拉输入
  GPIO_Initure.Pin=GPIO_PIN_7;            // PH7
  GPIO_Initure.Mode=GPIO_MODE_INPUT;      // 输入模式
  GPIO_Initure.Pull=GPIO_PULLUP;          // 上拉
  GPIO_Initure.Speed=GPIO_SPEED_HIGH;     // 高速
  HAL_GPIO_Init(GPIOH,&GPIO_Initure);     // 初始化
            
  // PI8（复位引脚）配置：推挽输出
  GPIO_Initure.Pin=GPIO_PIN_8;            // PI8
  GPIO_Initure.Mode=GPIO_MODE_OUTPUT_PP;  // 推挽输出
  HAL_GPIO_Init(GPIOI,&GPIO_Initure);     // 初始化
	
  CT_IIC_Init();      	// 初始化电容屏I2C总线  
  GT_RST(0);				// 拉低复位引脚，硬件复位
  GT9147_Delay_ms(10);   // 复位保持时间
  GT_RST(1);				// 拉高复位引脚，释放复位		    
  GT9147_Delay_ms(10);   // 复位释放后稳定时间
	
  // 重新配置PH7（中断引脚）：浮空输入（匹配GT9147中断输出特性）
  GPIO_Initure.Pin=GPIO_PIN_7;            // PH7
  GPIO_Initure.Mode=GPIO_MODE_INPUT;      // 输入模式
  GPIO_Initure.Pull=GPIO_NOPULL;          // 浮空输入（不带上下拉）
  GPIO_Initure.Speed=GPIO_SPEED_HIGH;     // 高速
  HAL_GPIO_Init(GPIOH,&GPIO_Initure);     // 初始化
	
  GT9147_Delay_ms(100);  // 等待IC稳定  
  GT9147_RD_Reg(GT_PID_REG,temp,4);       // 读取产品ID（4字节）
  temp[4]=0;                              // 字符串结束符
  GT9147_LOG("CTP ID:%s\r\n",temp);	        // 打印ID用于调试
	
  /* 校验触摸IC型号，仅支持GT911/9147/1158/9271 */
  if (strcmp((char *)temp, "911") && strcmp((char *)temp, "9147") && strcmp((char *)temp, "1158") && strcmp((char *)temp, "9271"))
  {
    return 1;   // 型号不匹配，初始化失败（需检查硬件IC和I2C时序）
  }
	
  if(strcmp((char*)temp,"9147")==0)       // 若为GT9147型号
  {
    temp[0]=0X02;			
    GT9147_WR_Reg(GT_CTRL_REG,temp,1);  // 写入软复位指令
    GT9147_RD_Reg(GT_CFGS_REG,temp,1);  // 读取配置寄存器（等待复位完成）
    GT9147_Delay_ms(10);                // 软复位稳定时间
    temp[0]=0X00;	 
    GT9147_WR_Reg(GT_CTRL_REG,temp,1);  // 结束软复位   
    return 0;
  } 
  return 0;
}


/**
 * @brief  GT9147触摸扫描函数（主动读取寄存器检测触摸状态）
 * @note   1. 直接读取触摸状态寄存器判断是否有触摸，无需中断/电平检测
 *         2. 支持最多5点触摸，数据封装到结构体中
 *         3. 读取后清除状态寄存器标志，避免重复读取同一帧数据
 * @retval GT9147_Touch_Data_t: 触摸数据结构体（包含触摸点数量和各点坐标）
 */
GT9147_Touch_Data_t GT9147_Scan_Touch(void)
{
    GT9147_Touch_Data_t touch_data = {0}; // 初始化触摸数据为0
    uint8_t gst_data = 0;            // 状态寄存器数据缓存
    uint8_t tp_data[8] = {0};             // 单个触摸点数据缓存（8字节/点）
    uint8_t i, touch_num;

    if (GT_INT == 0){
    	return touch_data;
    }
    
    // 读取触摸状态寄存器（GT_GSTID_REG，1字节）
    GT9147_RD_Reg(GT_GSTID_REG, &gst_data, 1);
    
    // 解析触摸点数量（低4位为有效触摸点数量，0~5）
    touch_num = gst_data & 0x0F;
    if(touch_num > 5) touch_num = 0;      // 异常值处理
    touch_data.touch_num = touch_num;
    
		if (touch_num > 0)
		{
	    // 逐点读取触摸坐标数据（最多5个触摸点）
	    for(i = 0; i < touch_num; i++)
	    {
	        // 读取第i个触摸点的4字节数据（不同触摸点对应不同寄存器地址）
	        switch(i)
	        {
	            case 0: GT9147_RD_Reg(GT_TP1_REG, tp_data, 4); break;
	            case 1: GT9147_RD_Reg(GT_TP2_REG, tp_data, 4); break;
	            case 2: GT9147_RD_Reg(GT_TP3_REG, tp_data, 4); break;
	            case 3: GT9147_RD_Reg(GT_TP4_REG, tp_data, 4); break;
	            case 4: GT9147_RD_Reg(GT_TP5_REG, tp_data, 4); break;
	            default: break;
	        }
	        
	        // 解析触摸点数据（GT9147数据格式：高字节在前）
	        touch_data.point[i].touch_id  = 0;                  			// 触摸点ID
	        touch_data.point[i].x         = ((uint16_t)tp_data[1] << 8) | tp_data[0]; // X坐标
	        touch_data.point[i].y         = ((uint16_t)tp_data[3] << 8) | tp_data[2]; // Y坐标
	        touch_data.point[i].pressure  = tp_data[5];                  // 触摸压力（部分版本无效）
	        touch_data.point[i].area      = tp_data[6];                  // 触摸面积（部分版本无效）
	        touch_data.point[i].valid     = 1;                           // 标记为有效触摸点
	    }
		}
    
    // 清除触摸状态寄存器标志（写入0X00，告知IC已读取数据）
    if ( gst_data & 0x80 )
    {
		  gst_data = 0x00;
		  GT9147_WR_Reg(GT_GSTID_REG, &gst_data, 1);
    }

    return touch_data;
}

