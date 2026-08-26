#ifndef LOG_H
#define LOG_H

#include <stdio.h>
#include <stdarg.h>
#include "cmsis_os.h"
#include "queue.h"
#include "string.h"
#include "semphr.h"
#include "stm32f7xx_hal.h"

////		while((USART1->ISR&0X40)==0);\
////		while((USART1->ISR&0X40)==0);\
extern UART_HandleTypeDef huart1;
//#define LOG_UART_SEND(data, len) do {\
//	for (uint32_t __len = 0; __len < len; __len++){\
//		data = data;\ 
//	}\
//}while(0)

#define LOG_UART_SEND(p_data, len) for (uint32_t __len = 0; __len < len; __len++){while((USART1->ISR&0X40)==0);USART1->TDR=*((uint8_t *)p_data + __len);}

	
//#define LOG_QUEUE_LENGTH		(3)
//#define LOG_QUEUE_ITEM_SIZE		(512)
#define LOG_QUEUE_LENGTH		(16)
#define LOG_QUEUE_ITEM_SIZE		(128)


void log_task_create(void);
void LOG(const char *format, ...);



#endif

