#include "codec.h"

#include "FreeRTOS.h"

#include <string.h>

#define WAV_IO_BYTES          4096U

#define WAVE_FORMAT_PCM       0x0001U
#define WAVE_FORMAT_IEEE_FLOAT 0x0003U
#define WAVE_FORMAT_EXTENSIBLE 0xFFFEU

typedef struct
{
    uint32_t data_start;      /* data 块起始文件偏移 */
    uint32_t data_bytes;      /* data 块剩余字节 */
    uint16_t channels;
    uint16_t bits;
    uint16_t fmt;             /* WAVE_FORMAT_* */
    uint32_t block_align;     /* 每帧字节数 */
    uint8_t  used;
    /* SDMMC DMA bursts require a 4/8-byte aligned target. Aligning io_buf to 32
       bytes keeps its absolute address at least 8-byte aligned (pvPortMalloc
       returns an 8-byte aligned base), otherwise f_read's DMA would shift the
       data by 1 byte and cause crackling. */
    uint8_t  io_buf[WAV_IO_BYTES] __attribute__((aligned(32)));
} wav_ctx_t;

/* 诊断：wav_read 读取状态（J-Link 可读） */
volatile uint32_t s_wdbg_fr = 0;
volatile uint32_t s_wdbg_br = 0;
volatile uint32_t s_wdbg_fptr = 0;
volatile uint32_t s_wdbg_data_bytes = 0;
volatile uint32_t s_wdbg_status = 0;
volatile uint32_t s_wdbg_rdcnt = 0;

static wav_ctx_t *wav_alloc(void)
{
    wav_ctx_t *ctx = pvPortMalloc(sizeof(wav_ctx_t));

    if (ctx != NULL)
    {
        memset(ctx, 0, sizeof(*ctx));
        ctx->used = 1;
    }
    return ctx;
}

static void wav_free(wav_ctx_t *ctx)
{
    if (ctx != NULL)
    {
        vPortFree(ctx);
    }
}

/* 从 fmt 数据解析（小端） */
static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static codec_status_t wav_open(codec_t *c, FIL *fp, codec_info_t *info)
{
    wav_ctx_t *ctx;
    uint8_t hdr[12];
    uint8_t fhdr[8];
    uint8_t fmt[40];
    UINT br;
    uint32_t fmt_size = 0;
    uint16_t fmt_type = 0;
    FRESULT fr;

    ctx = wav_alloc();
    if (ctx == NULL)
    {
        return CODEC_ERR;
    }

    fr = f_lseek(fp, 0);
    if (fr != FR_OK)
    {
        wav_free(ctx);
        return CODEC_ERR_IO;
    }

    /* RIFF 头 */
    if (f_read(fp, hdr, 12, &br) != FR_OK || br != 12 ||
        memcmp(hdr, "RIFF", 4) != 0 || memcmp(hdr + 8, "WAVE", 4) != 0)
    {
        wav_free(ctx);
        return CODEC_ERR_UNSUPPORTED;
    }

    /* 遍历子块找 fmt/data */
    while (1)
    {
        if (f_read(fp, fhdr, 8, &br) != FR_OK || br != 8)
        {
            wav_free(ctx);
            return CODEC_ERR_UNSUPPORTED;
        }
        {
            uint32_t csize = rd32(fhdr + 4);

            if (memcmp(fhdr, "fmt ", 4) == 0)
            {
                fmt_size = csize < sizeof(fmt) ? csize : sizeof(fmt);
                if (f_read(fp, fmt, fmt_size, &br) != FR_OK || br != fmt_size || fmt_size < 16)
                {
                    wav_free(ctx);
                    return CODEC_ERR_UNSUPPORTED;
                }
                if (csize > sizeof(fmt))
                {
                    if (f_lseek(fp, f_tell(fp) + (csize - sizeof(fmt))) != FR_OK)
                    {
                        wav_free(ctx);
                        return CODEC_ERR_IO;
                    }
                }
                fmt_type = rd16(fmt);
                ctx->channels = rd16(fmt + 2);
                ctx->bits = rd16(fmt + 14);
                ctx->block_align = rd16(fmt + 12);
                info->sample_rate = rd32(fmt + 4);
            }
            else if (memcmp(fhdr, "data", 4) == 0)
            {
                ctx->data_start = f_tell(fp);
                ctx->data_bytes = csize;
                if (f_lseek(fp, ctx->data_start) != FR_OK)
                {
                    wav_free(ctx);
                    return CODEC_ERR_IO;
                }
                break;
            }
            else
            {
                uint32_t skip = (csize + 1) & ~1U; /* 块按偶字节对齐 */
                if (f_lseek(fp, f_tell(fp) + skip) != FR_OK)
                {
                    wav_free(ctx);
                    return CODEC_ERR_IO;
                }
            }
        }
    }

    /* 校验 fmt 信息 */
    if (fmt_size < 16 || ctx->channels < 1 || ctx->channels > 2 ||
        ctx->block_align == 0 || info->sample_rate == 0)
    {
        wav_free(ctx);
        return CODEC_ERR_UNSUPPORTED;
    }
    if (fmt_type != WAVE_FORMAT_PCM && fmt_type != WAVE_FORMAT_IEEE_FLOAT &&
        fmt_type != WAVE_FORMAT_EXTENSIBLE)
    {
        wav_free(ctx);
        return CODEC_ERR_UNSUPPORTED;
    }
    if (ctx->bits != 8 && ctx->bits != 16 && ctx->bits != 24 && ctx->bits != 32)
    {
        wav_free(ctx);
        return CODEC_ERR_UNSUPPORTED;
    }
    ctx->fmt = fmt_type;

    info->channels = ctx->channels;
    info->bits_per_sample = ctx->bits;
    info->total_frames = ctx->data_bytes / ctx->block_align;
    info->duration_ms = (uint32_t)((uint64_t)info->total_frames * 1000ULL / info->sample_rate);
    info->bit_rate = info->sample_rate * ctx->block_align * 8U;

    c->priv = ctx;
    return CODEC_OK;
}

/* 读 16/24/32 位有符号样点并转 16bit */
static int32_t wav_sample_16(const uint8_t *s, uint16_t bits)
{
    int32_t v;

    switch (bits)
    {
    case 8:
        v = (int32_t)((int16_t)s[0] - 128);
        return v << 8;
    case 16:
        v = (int32_t)(int16_t)rd16(s);
        return v;
    case 24:
        v = (int32_t)(int8_t)s[2];
        v = (v << 16) | (s[1] << 8) | s[0];
        return v >> 8;
    default:
        v = (int32_t)rd32(s);
        return v >> 16;
    }
}

static codec_status_t wav_read(codec_t *c, int16_t *pcm, uint32_t frames, uint32_t *got)
{
    wav_ctx_t *ctx = (wav_ctx_t *)c->priv;
    UINT br;
    uint32_t want, n, f;
    const uint8_t *src;
    int16_t *dst;
    FRESULT fr;

    *got = 0;

    if (ctx->data_bytes == 0)
    {
        return CODEC_END;
    }

    want = frames * ctx->block_align;
    if (want > WAV_IO_BYTES)
    {
        want = WAV_IO_BYTES;
    }
    if (want > ctx->data_bytes)
    {
        want = ctx->data_bytes;
    }

    fr = f_read(&c->fp, ctx->io_buf, want, &br);
    s_wdbg_rdcnt++;
    s_wdbg_fr = (uint32_t)fr;
    s_wdbg_br = br;
    s_wdbg_fptr = (uint32_t)c->fp.fptr;
    s_wdbg_data_bytes = ctx->data_bytes;
    if (fr != FR_OK)
    {
        s_wdbg_status = 1;
        return CODEC_ERR_IO;
    }
    s_wdbg_status = 2;
    if (br < want)
    {
        /* 物理文件尾，数据视为耗尽 */
        ctx->data_bytes = 0;
    }
    else
    {
        ctx->data_bytes -= br;
    }

    n = br / ctx->block_align;
    src = ctx->io_buf;
    dst = pcm;

    for (f = 0; f < n; f++)
    {
        int16_t left, right;

        if (ctx->fmt == WAVE_FORMAT_IEEE_FLOAT)
        {
            float fl, fr_v;

            fl = *((const float *)src);
            fr_v = (ctx->channels == 2) ? *((const float *)(src + 4)) : fl;
            src += (uint32_t)ctx->channels * 4U;

            left = (int16_t)(fl * 32767.0f);
            right = (int16_t)(fr_v * 32767.0f);
        }
        else
        {
            left = (int16_t)wav_sample_16(src, ctx->bits);
            right = (ctx->channels == 2) ?
                    (int16_t)wav_sample_16(src + ctx->bits / 8U, ctx->bits) : left;
            src += (uint32_t)ctx->channels * (ctx->bits / 8U);
        }

        *dst++ = left;
        *dst++ = right;
    }

    *got = n;
    if (ctx->data_bytes == 0)
    {
        return CODEC_END;
    }
    return CODEC_OK;
}

static codec_status_t wav_seek(codec_t *c, uint32_t frame)
{
    wav_ctx_t *ctx = (wav_ctx_t *)c->priv;
    uint64_t off = (uint64_t)frame * ctx->block_align;

    if (off >= ctx->data_bytes)
    {
        return CODEC_ERR_PARAM;
    }
    if (f_lseek(&c->fp, ctx->data_start + off) != FR_OK)
    {
        return CODEC_ERR_IO;
    }
    ctx->data_bytes = ctx->data_bytes - (uint32_t)off;
    return CODEC_OK;
}

static void wav_close(codec_t *c)
{
    if (c->priv != NULL)
    {
        wav_free((wav_ctx_t *)c->priv);
        c->priv = NULL;
    }
}

static const char *s_wav_ext[] = { "wav", NULL };

static const codec_ops_t s_wav_ops = {
    "wav",
    s_wav_ext,
    wav_open,
    wav_read,
    wav_seek,
    wav_close,
};

void codec_wav_register(void)
{
    codec_register(&s_wav_ops);
}
