#ifndef __CODEC_H
#define __CODEC_H

#include <stdint.h>
#include "ff.h"

/* 解码器返回状态 */
typedef enum
{
    CODEC_OK = 0,              /* 成功 */
    CODEC_ERR,                 /* 通用错误 */
    CODEC_END,                 /* 数据流播放到末尾（正常结束） */
    CODEC_ERR_UNSUPPORTED,     /* 不支持的格式/参数 */
    CODEC_ERR_IO,              /* 文件读写错误 */
    CODEC_ERR_PARAM            /* 非法参数 */
} codec_status_t;

/* 音频格式信息（open 成功后填充） */
typedef struct
{
    uint32_t sample_rate;      /* 采样率 Hz */
    uint16_t channels;         /* 1=单声道  2=立体声 */
    uint16_t bits_per_sample;  /* 原始位深: 8/16/24/32 */
    uint32_t total_frames;     /* 总帧数(每帧=每个采样通道的一个采样点)，未知填0 */
    uint32_t duration_ms;      /* 总时长 ms */
    uint32_t bit_rate;         /* 平均码率 bps，未知填0 */
} codec_info_t;

typedef struct codec codec_t;

/* 解码器实例接口。
   所有解码器统一输出交错 int16 立体声 PCM(左,右,左,右...)，
   单声道源由解码器内部复制到左右声道，位深 != 16 时内部转换。 */
typedef struct codec_ops
{
    const char *name;          /* 解码器名称，如 "wav" */
    const char **ext;          /* 支持的扩展名数组(小写,不带点)，NULL 结尾 */
    /* 打开文件。fp 由调用方 f_open 后传入，解码器接管并定位到数据起始。
       ctx: 解码器私有上下文句柄，解码器内部负责分配。成功填充 info。 */
    codec_status_t (*open)(codec_t *c, FIL *fp, codec_info_t *info);
    /* 解码最多 frames 帧到 pcm（立体声交错 int16），*got 返回实际解码帧数。
       读到文件尾返回 CODEC_END(*got 为最后一帧已读帧数)；出错返回 CODEC_ERR。 */
    codec_status_t (*read)(codec_t *c, int16_t *pcm, uint32_t frames, uint32_t *got);
    /* 定位到第 frame 帧，之后 read 从该帧继续。 */
    codec_status_t (*seek)(codec_t *c, uint32_t frame);
    /* 关闭解码器并释放资源（不关闭 fp）。 */
    void (*close)(codec_t *c);
} codec_ops_t;

/* 解码器实例 */
typedef struct codec
{
    const codec_ops_t *ops;    /* 所属解码器 */
    void *priv;                /* 解码器私有数据 */
    FIL  fp;                   /* 内嵌文件句柄 */
} codec_t;

/* 注册解码器，返回 CODEC_OK */
codec_status_t codec_register(const codec_ops_t *ops);

/* 按扩展名查找解码器，未找到返回 NULL */
const codec_ops_t *codec_find(const char *ext);

/* 便捷封装：f_open + ops->open */
codec_status_t codec_open_file(codec_t *c, const char *path, codec_info_t *info);

#endif /* __CODEC_H */
