#include "codec.h"

#include <string.h>

#define CODEC_MAX_REG 8

static const codec_ops_t *s_ops[CODEC_MAX_REG];
static uint32_t s_count = 0;

codec_status_t codec_register(const codec_ops_t *ops)
{
    uint32_t i;

    if (ops == NULL || ops->name == NULL || ops->ext == NULL ||
        ops->open == NULL || ops->read == NULL || ops->close == NULL)
    {
        return CODEC_ERR_PARAM;
    }
    if (s_count >= CODEC_MAX_REG)
    {
        return CODEC_ERR;
    }
    for (i = 0; i < s_count; i++)
    {
        if (s_ops[i] == ops)
        {
            return CODEC_OK;
        }
    }
    s_ops[s_count++] = ops;
    return CODEC_OK;
}

const codec_ops_t *codec_find(const char *ext)
{
    uint32_t i, j;

    if (ext == NULL)
    {
        return NULL;
    }
    for (i = 0; i < s_count; i++)
    {
        for (j = 0; s_ops[i]->ext[j] != NULL; j++)
        {
            if (strcmp(s_ops[i]->ext[j], ext) == 0)
            {
                return s_ops[i];
            }
        }
    }
    return NULL;
}

codec_status_t codec_open_file(codec_t *c, const char *path, codec_info_t *info)
{
    const codec_ops_t *ops;
    const char *dot;
    char ext[8];
    codec_status_t st;
    FRESULT fr;

    if (c == NULL || path == NULL)
    {
        return CODEC_ERR_PARAM;
    }

    dot = strrchr(path, '.');
    if (dot == NULL || dot[1] == '\0')
    {
        return CODEC_ERR_UNSUPPORTED;
    }
    if (strlen(dot + 1) >= sizeof(ext))
    {
        return CODEC_ERR_UNSUPPORTED;
    }
    strcpy(ext, dot + 1);
    {
        char *p;
        for (p = ext; *p; p++)
        {
            if (*p >= 'A' && *p <= 'Z')
            {
                *p = (char)(*p + ('a' - 'A'));
            }
        }
    }

    ops = codec_find(ext);
    if (ops == NULL)
    {
        return CODEC_ERR_UNSUPPORTED;
    }

    fr = f_open(&c->fp, path, FA_READ);
    if (fr != FR_OK)
    {
        return CODEC_ERR_IO;
    }

    c->ops = ops;
    c->priv = NULL;
    st = ops->open(c, &c->fp, info);
    if (st != CODEC_OK)
    {
        f_close(&c->fp);
    }
    return st;
}
