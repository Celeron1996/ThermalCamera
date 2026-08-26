#ifndef __AUDIO_STREAM_H
#define __AUDIO_STREAM_H

#include <stdint.h>

/* 半缓冲帧数（每个半缓冲的立体声帧数），播放器按此分块解码 */
#define AUDIO_STREAM_HALF_FRAMES   512U

/* DMA 事件类型（在中断上下文回调） */
#define STREAM_EVT_M0   0U   /* M0 缓冲传输完成 */
#define STREAM_EVT_M1   1U   /* M1 缓冲传输完成 */
#define STREAM_EVT_ERR  2U   /* DMA 错误 */

typedef void (*stream_evt_fn)(uint32_t evt, void *arg);

/* 初始化（首次启动时调用一次） */
void stream_init(void);

/* 注册 DMA 事件回调（ISR 上下文调用 fn） */
void stream_set_evt_cb(stream_evt_fn fn, void *arg);

/* 打开流：按采样率重配 SAI/PLLI2S，启动双缓冲 DMA 循环播放。
   buf0/buf1 必须已填充首批数据，half_frames 为每个缓冲的立体声帧数。
   成功返回 0。 */
int stream_open(uint32_t fs, int16_t *buf0, int16_t *buf1,
                uint32_t half_frames);

/* 停止 DMA 并关闭流。 */
void stream_close(void);

/* 是否正在播放（DMA 已启动未关闭） */
int stream_active(void);

/* 诊断：最近一次 DMA 错误信息（ISR 中写入，player 任务打印） */
extern volatile uint32_t s_dma_err_code;
extern volatile uint32_t s_dma_err_fe;
extern volatile uint32_t s_dma_err_dme;
extern volatile uint32_t s_dma_err_te;
extern volatile uint32_t s_dma_err_tc;
extern volatile uint32_t s_dma_err_state;
extern volatile uint32_t s_dma_err_cr;
extern volatile uint32_t s_dma_err_fcr;
extern volatile uint32_t s_dma_err_isr;
extern volatile uint32_t s_dma_err_ndtr;

#endif /* __AUDIO_STREAM_H */
