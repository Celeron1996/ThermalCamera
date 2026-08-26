/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file   fatfs.c
  * @brief  Code for fatfs applications
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
#include "fatfs.h"

uint8_t retSD;    /* Return value for SD */
char SDPath[4];   /* SD logical drive path */
FATFS SDFatFS;    /* File system object for SD logical drive */
FIL SDFile;       /* File object for SD */

/* USER CODE BEGIN Variables */

/* USER CODE END Variables */

void MX_FATFS_Init(void)
{
  /*## FatFS: Link the SD driver ###########################*/
  retSD = FATFS_LinkDriver(&SD_Driver, SDPath);

  /* USER CODE BEGIN Init */
  /* additional user code for init */
  /* USER CODE END Init */
}

/**
  * @brief  Gets Time from RTC
  * @param  None
  * @retval Time in DWORD
  */
DWORD get_fattime(void)
{
  /* USER CODE BEGIN get_fattime */
  return 0;
  /* USER CODE END get_fattime */
}

/* USER CODE BEGIN Application */


#include "cmsis_os.h"
#include "stdio.h"
#include "log.h"
volatile static uint8_t sdcard_ready = 0;		// mount successfully flag
static uint8_t *buffer = NULL; /* a work buffer for the f_mkfs() */
#define BUFFER_SIZE	(8*1024)
void sdcard_mount(void *pvParameters)
{
  FRESULT res;

	buffer = pvPortMalloc(BUFFER_SIZE);
	if (buffer == NULL)
	{
		LOG("fatfs: malloc error!\r\n");
		return;
	}
	
	LOG("sdcard mount...\r\n");
	res = f_mount(&SDFatFS, (TCHAR const*)SDPath, 1);
	
	if (res == FR_NO_FILESYSTEM)
	{
		LOG("no file system, create now...!\r\n");
		res = f_mkfs((TCHAR const*)SDPath, FM_FAT32, 0, buffer, BUFFER_SIZE);
		if (res != FR_OK)
		{
			LOG("file system create failed! res = %d\r\n", res);
		}
		else
		{
			LOG("file system create successfull!\r\n");
			f_mount(NULL,SDPath,1);
			
			res = f_mount(&SDFatFS, (TCHAR const*)SDPath, 1);
			if (res != FR_OK)
			{
				LOG("mount failed! res = %d\r\n", res);
			}
			sdcard_ready = 1;
			LOG("sdcrad mount successfull!\r\n");
		}
	}
	else if(res == FR_OK)
	{
		sdcard_ready = 1;
		LOG("sdcrad mount successfull!\r\n");
	}
	else
	{
		LOG("mount failed! res = %d\r\n", res);
	}
	
	vTaskDelete(NULL);
}


void sdcard_create_task(void)
{
	BaseType_t xReturned;
	TaskHandle_t xHandle = NULL;
	
	xReturned = xTaskCreate(
									sdcard_mount,			 /* Function that implements the task. */
									"sdcard_mount",					/* Text name for the task. */
									1024,			/* Stack size in words, not bytes. */
									( void * ) 0, 	 /* Parameter passed into the task. */
									5,/* Priority at which the task is created. */
									&xHandle ); 		 /* Used to pass out the created task's handle. */
									
	if( xReturned == pdPASS )
	{
		LOG("sdcard_mount task create successfull!\r\n");
	}
	else
	{
		LOG("sdcard_mount task create failed!!!\r\n");
	}
}


uint8_t sdcard_get_ready(void)
{
	return sdcard_ready;
}


/* USER CODE END Application */
