#ifndef SDRAM_H
#define SDRAM_H


#define SDRAM_ADDRESS_START						((uint32_t)(0XC0000000))
#define SDRAM_SIZE_BYTES							(32 * 1024 * 1024)	// 32M bytes

#define SDRAM_HEAP_SIZE								(30 * 1024 * 1024)		// 30M bytes
#define SDRAM_HEAP_ADDRESS_START			((uint32_t)(SDRAM_ADDRESS_START + (SDRAM_SIZE_BYTES - SDRAM_HEAP_SIZE)))

#endif

