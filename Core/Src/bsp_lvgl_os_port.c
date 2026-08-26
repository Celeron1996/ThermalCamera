#include "bsp_lvgl_os_port.h"
//#include "lv_port_disp_template.h"
//#include "lv_port_fs_template.h"
//#include "lv_port_indev_template.h"
#include "log.h"
#include "thermal_ui.h"


void task_lvgl(void *pvParameters)
{
	uint32_t next_time;
	
	while (1)
	{
		next_time = lv_timer_handler();
		vTaskDelay(pdMS_TO_TICKS(next_time));	
	}
}

extern void lv_port_disp_init(void);
extern void lv_port_indev_init(void);

void lvgl_start(void)
{
	lv_init();

	lv_port_disp_init();
	
	lv_port_indev_init();
	
	//lv_port_fs_init();

	lv_tick_set_cb(xTaskGetTickCount);

	thermal_ui_create();

	BaseType_t xReturned;
	TaskHandle_t xHandle = NULL;
	/* Create the task, storing the handle. */
	xReturned = xTaskCreate(
									task_lvgl,			 /* Function that implements the task. */
									"task_lvgl",					/* Text name for the task. */
									(4096),			/* Stack size in words, not bytes. */
									( void * ) 0, 	 /* Parameter passed into the task. */
									7,/* Priority at which the task is created. */									&xHandle ); 		 /* Used to pass out the created task's handle. */
									
	if( xReturned == pdPASS )
	{
		LOG("task_lvgl create successfull!\r\n");
	}
	else
	{
		LOG("task_lvgl create failed!!!\r\n");
	}
}













