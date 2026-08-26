#ifndef HELIX_MEMORY_H
#define HELIX_MEMORY_H

#include "FreeRTOS.h"
#include "task.h"

/* 将 Helix 解码器的内存分配重定向到 FreeRTOS heap（heap_5，含 30MB SDRAM） */
#define helix_malloc    pvPortMalloc
#define helix_free      vPortFree

#endif /* HELIX_MEMORY_H */
