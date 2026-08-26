#include "codec.h"
#include "mp3dec.h"

#include "FreeRTOS.h"

#include <string.h>

#define MP3_IO_BYTES      4096U
#define MP3_PCM_MAX       2304U   /* MPEG1 立体声一帧: 1152*2 */

typedef struct
{
    HMP3Decoder   dec;
    unsigned char io[MP3_IO_BYTES];
    unsigned char *readptr;
    int           bytesleft;
    int           eof;
    int           nChans;
    int           tmp_n;          /* 当前解码帧输出样本总数(mono=1152, stereo=2304) */
    int           tmp_pos;        /* 已输出样本索引 */
    int16_t       tmp[MP3_PCM_MAX];
    uint32_t      fsize;          /* 音频数据总字节数(不含 ID3) */
    uint32_t      data_start;     /* 音频数据起始偏移(跳过 ID3v2 标签) */
    uint32_t      total_frames;   /* 估算总帧数(采样帧)，CBR 精确，VBR 近似 */
    uint32_t      played_frames;  /* 累计输出立体声帧 */
    uint8_t       used;
} mp3_ctx_t;

static mp3_ctx_t *mp3_alloc(void)
{
    mp3_ctx_t *ctx = pvPortMalloc(sizeof(mp3_ctx_t));

    if (ctx != NULL)
    {
        memset(ctx, 0, sizeof(*ctx));
        ctx->used = 1;
    }
    return ctx;
}

static void mp3_free(mp3_ctx_t *ctx)
{
    if (ctx != NULL)
    {
        vPortFree(ctx);
    }
}

/* 把 io 中剩余字节前移并从文件补充 */
static int mp3_fill(mp3_ctx_t *ctx, FIL *fp)
{
    UINT br = 0;
    FRESULT fr;

    if (ctx->eof)
    {
        return ctx->bytesleft > 0;
    }
    if (ctx->bytesleft > 0)
    {
        memmove(ctx->io, ctx->readptr, (uint32_t)ctx->bytesleft);
    }
    ctx->readptr = ctx->io;
    fr = f_read(fp, ctx->io + ctx->bytesleft,
                (UINT)(MP3_IO_BYTES - (uint32_t)ctx->bytesleft), &br);
    if (fr != FR_OK)
    {
        ctx->eof = 1;
        return ctx->bytesleft > 0;
    }
    ctx->bytesleft += (int)br;
    if (br == 0)
    {
        ctx->eof = 1;
    }
    return 1;
}

/* 解码一帧到 ctx->tmp。成功返回 0；数据耗尽返回 1；出错返回 -1 */
static int mp3_decode_frame(mp3_ctx_t *ctx, FIL *fp)
{
    MP3FrameInfo fi;
    int offset;
    int err;

    while (1)
    {
        /* 提前补数据，保证每帧解码前缓冲充足，避免帧头被 mp3_fill 的 memmove 覆盖 */
        if (ctx->bytesleft < 2048 && !ctx->eof)
        {
            if (!mp3_fill(ctx, fp))
            {
                return 1;
            }
        }
        if (ctx->bytesleft == 0)
        {
            if (!mp3_fill(ctx, fp))
            {
                return 1;
            }
        }

        offset = MP3FindSyncWord(ctx->readptr, ctx->bytesleft);
        if (offset < 0)
        {
            ctx->bytesleft = 0;
            ctx->readptr = ctx->io;
            if (ctx->eof)
            {
                return 1;
            }
            continue;
        }
        ctx->readptr += offset;
        ctx->bytesleft -= offset;

        err = MP3Decode(ctx->dec, &ctx->readptr, &ctx->bytesleft, ctx->tmp, 0);
        if (err == ERR_MP3_NONE)
        {
            MP3GetLastFrameInfo(ctx->dec, &fi);
            ctx->nChans = fi.nChans;
            ctx->tmp_n = fi.outputSamps / fi.nChans;
            ctx->tmp_pos = 0;
            return 0;
        }
        if (err == ERR_MP3_INDATA_UNDERFLOW || err == ERR_MP3_MAINDATA_UNDERFLOW)
        {
            if (!mp3_fill(ctx, fp))
            {
                return 1;
            }
            continue;
        }
        /* 解码失败：跳过一个字节后，一次 FindSyncWord 跳到下一个同步字（避免逐字节自旋） */
        if (ctx->bytesleft > 0)
        {
            ctx->readptr++;
            ctx->bytesleft--;
            if (ctx->bytesleft > 0)
            {
                int nsync = MP3FindSyncWord(ctx->readptr, ctx->bytesleft);
                if (nsync >= 0)
                {
                    ctx->readptr += nsync;
                    ctx->bytesleft -= nsync;
                }
                else
                {
                    ctx->bytesleft = 0;
                    ctx->readptr = ctx->io;
                }
            }
        }
        else
        {
            ctx->bytesleft = 0;
            ctx->readptr = ctx->io;
        }
    }
}

static codec_status_t mp3_open(codec_t *c, FIL *fp, codec_info_t *info)
{
    mp3_ctx_t *ctx;
    MP3FrameInfo fi;
    UINT br;
    int offset;
    FRESULT fr;
    uint8_t hdr10[10];
    uint32_t id3_size = 0;

    ctx = mp3_alloc();
    if (ctx == NULL)
    {
        return CODEC_ERR;
    }

    ctx->dec = MP3InitDecoder();
    if (ctx->dec == NULL)
    {
        mp3_free(ctx);
        return CODEC_ERR;
    }

    fr = f_lseek(fp, 0);
    if (fr != FR_OK)
    {
        MP3FreeDecoder(ctx->dec);
        mp3_free(ctx);
        return CODEC_ERR_IO;
    }
    ctx->fsize = f_size(fp);
    ctx->data_start = 0;

    /* 检测并跳过 ID3v2 标签 */
    if (f_read(fp, hdr10, 10, &br) == FR_OK && br == 10 &&
        hdr10[0] == 'I' && hdr10[1] == 'D' && hdr10[2] == '3')
    {
        id3_size = ((uint32_t)(hdr10[6] & 0x7F) << 21) |
                   ((uint32_t)(hdr10[7] & 0x7F) << 14) |
                   ((uint32_t)(hdr10[8] & 0x7F) << 7) |
                   ((uint32_t)(hdr10[9] & 0x7F));
        ctx->data_start = 10U + id3_size;
        if (f_lseek(fp, (FSIZE_t)ctx->data_start) != FR_OK)
        {
            MP3FreeDecoder(ctx->dec);
            mp3_free(ctx);
            return CODEC_ERR_IO;
        }
        ctx->fsize -= ctx->data_start;
    }
    else
    {
        f_lseek(fp, 0);
    }

    fr = f_read(fp, ctx->io, MP3_IO_BYTES, &br);
    if (fr != FR_OK)
    {
        MP3FreeDecoder(ctx->dec);
        mp3_free(ctx);
        return CODEC_ERR_IO;
    }
    ctx->bytesleft = (int)br;
    ctx->readptr = ctx->io;
    ctx->eof = (br < MP3_IO_BYTES) ? 1 : 0;

    offset = MP3FindSyncWord(ctx->readptr, ctx->bytesleft);
    if (offset < 0)
    {
        MP3FreeDecoder(ctx->dec);
        mp3_free(ctx);
        return CODEC_ERR_UNSUPPORTED;
    }
    if (MP3GetNextFrameInfo(ctx->dec, &fi, ctx->readptr + offset) < 0)
    {
        MP3FreeDecoder(ctx->dec);
        mp3_free(ctx);
        return CODEC_ERR_UNSUPPORTED;
    }

    ctx->readptr += offset;
    ctx->bytesleft -= offset;
    ctx->nChans = fi.nChans;

    info->sample_rate = (uint32_t)fi.samprate;
    info->channels = (uint16_t)fi.nChans;
    info->bits_per_sample = 16;
    info->total_frames = 0;
    if (fi.bitrate > 0 && ctx->fsize > 0)
    {
        /* 按 CBR 码率估算时长；VBR 略有偏差 */
        uint32_t ms = (uint32_t)((uint64_t)ctx->fsize * 8000ULL / (uint32_t)fi.bitrate);
        info->duration_ms = ms;
        info->total_frames = (uint32_t)((uint64_t)ms * (uint64_t)fi.samprate / 1000ULL);
    }
    else
    {
        info->duration_ms = 0;
    }
    info->bit_rate = (uint32_t)fi.bitrate;

    ctx->total_frames = info->total_frames;

    c->priv = ctx;
    return CODEC_OK;
}

static codec_status_t mp3_read(codec_t *c, int16_t *pcm, uint32_t frames, uint32_t *got)
{
    mp3_ctx_t *ctx = (mp3_ctx_t *)c->priv;
    int32_t out = 0;

    *got = 0;

    while (out < (int32_t)frames)
    {
        if (ctx->tmp_pos >= ctx->tmp_n)
        {
            if (mp3_decode_frame(ctx, &c->fp) != 0)
            {
                break;   /* 数据耗尽 */
            }
        }
        for (; ctx->tmp_pos < ctx->tmp_n && out < (int32_t)frames; ctx->tmp_pos++)
        {
            int16_t l, r;

            if (ctx->nChans == 2)
            {
                l = ctx->tmp[2 * ctx->tmp_pos];
                r = ctx->tmp[2 * ctx->tmp_pos + 1];
            }
            else
            {
                l = ctx->tmp[ctx->tmp_pos];
                r = l;
            }
            pcm[2 * out] = l;
            pcm[2 * out + 1] = r;
            out++;
        }
    }

    *got = (uint32_t)out;
    ctx->played_frames += (uint32_t)out;

    if (out < (int32_t)frames)
    {
        return CODEC_END;
    }
    return CODEC_OK;
}

static codec_status_t mp3_seek(codec_t *c, uint32_t frame)
{
    mp3_ctx_t *ctx = (mp3_ctx_t *)c->priv;
    uint64_t byte_off;

    MP3FreeDecoder(ctx->dec);
    ctx->dec = MP3InitDecoder();
    if (ctx->dec == NULL)
    {
        return CODEC_ERR;
    }

    if (ctx->fsize == 0 || ctx->total_frames == 0)
    {
        return CODEC_ERR_PARAM;
    }

    /* 按字节比例估算目标偏移：CBR 下逐帧精确，VBR 略有偏差。
       O(1) 定位，避免从头顺序解码导致的长时静音。 */
    byte_off = (uint64_t)frame * (uint64_t)ctx->fsize / (uint64_t)ctx->total_frames;
    if (byte_off >= ctx->fsize)
    {
        byte_off = ctx->fsize - 1U;
    }
    if (f_lseek(&c->fp, (FSIZE_t)(ctx->data_start + byte_off)) != FR_OK)
    {
        return CODEC_ERR_IO;
    }

    ctx->bytesleft = 0;
    ctx->readptr = ctx->io;
    ctx->eof = 0;
    ctx->tmp_n = 0;
    ctx->tmp_pos = 0;
    ctx->played_frames = 0;

    /* 首次 read 时 decode_frame 会自动向前搜索同步字并对齐，
       估算位置若落在帧中间只会向后顺延到下一帧边界，偏差 < 1 帧 */
    return CODEC_OK;
}

static void mp3_close(codec_t *c)
{
    mp3_ctx_t *ctx = (mp3_ctx_t *)c->priv;

    if (ctx != NULL)
    {
        if (ctx->dec != NULL)
        {
            MP3FreeDecoder(ctx->dec);
            ctx->dec = NULL;
        }
        mp3_free(ctx);
        c->priv = NULL;
    }
}

static const char *s_mp3_ext[] = { "mp3", NULL };

static const codec_ops_t s_mp3_ops = {
    "mp3",
    s_mp3_ext,
    mp3_open,
    mp3_read,
    mp3_seek,
    mp3_close,
};

void codec_mp3_register(void)
{
    codec_register(&s_mp3_ops);
}
