#ifndef LCD_H
#define LCD_H


#include "sdram.h"

#define LCD_BUFFER_ADDRESS_START		(SDRAM_ADDRESS_START)
#define LCD_BUFFER_WIDTH						(480)
#define LCD_BUFFER_HEIGHT						(272)
#define LCD_PIXEL_SIZE_BYTES				(2)



void LCD_Screensaver_Run(void);

#endif

