#include "playlist.h"
#include "ff.h"

#include "FreeRTOS.h"
#include "semphr.h"

#include <stdio.h>
#include <string.h>

static char s_cwd[PLAY_PATH_MAX];
/* Static array avoids fragmenting the internal SRAM heap (200 x ~392B = ~78KB) */
static playlist_item_t s_items[PLAY_MAX_ITEMS];
static int s_count = 0;

static SemaphoreHandle_t s_mutex = NULL;

#define PLAYLIST_LOCK_TIMEOUT_MS 1000

static const char *s_audio_ext[] = { "wav", "mp3" };

static int is_audio_ext(const char *name)
{
    const char *dot;
    char ext[8];
    size_t len;
    uint32_t i;
    const char *p;

    dot = strrchr(name, '.');
    if (dot == NULL || dot[1] == '\0')
    {
        return 0;
    }
    len = strlen(dot + 1);
    if (len >= sizeof(ext))
    {
        return 0;
    }
    strcpy(ext, dot + 1);
    for (p = ext; *p; p++)
    {
        if (*p >= 'A' && *p <= 'Z')
        {
            *((char *)p) = (char)(*p + ('a' - 'A'));
        }
    }
    for (i = 0; i < sizeof(s_audio_ext) / sizeof(s_audio_ext[0]); i++)
    {
        if (strcmp(ext, s_audio_ext[i]) == 0)
        {
            return 1;
        }
    }
    return 0;
}

void playlist_init(void)
{
    strcpy(s_cwd, "/");
    s_count = 0;
    if (s_mutex == NULL)
    {
        s_mutex = xSemaphoreCreateMutex();
    }
}

static void insert_sorted(playlist_item_t *it)
{
    int i;

    if (s_count >= PLAY_MAX_ITEMS)
    {
        return;
    }
    /* 目录优先，再按名称字典序插入 */
    for (i = s_count - 1; i >= 0; i--)
    {
        int cur_dir = s_items[i].is_dir ? 1 : 0;
        int new_dir = it->is_dir ? 1 : 0;

        if (cur_dir != new_dir)
        {
            if (cur_dir)
            {
                break;
            }
            continue;
        }
        if (strcmp(s_items[i].name, it->name) <= 0)
        {
            break;
        }
        s_items[i + 1] = s_items[i];
    }
    s_items[i + 1] = *it;
    s_count++;
}

static int playlist_scan_locked(void)
{
    DIR dir;
    FILINFO fno;
    FRESULT fr;
    playlist_item_t it;

    if (f_opendir(&dir, s_cwd) != FR_OK)
    {
        return -1;
    }
    s_count = 0;

    for (;;)
    {
        fr = f_readdir(&dir, &fno);
        if (fr != FR_OK || fno.fname[0] == 0)
        {
            break;
        }
        if (fno.fname[0] == '.')
        {
            continue;
        }
        memset(&it, 0, sizeof(it));

        /* FatFs R0.12c: _USE_LFN=3 时 LFN 已由 f_readdir 填入 fno.fname */
        strncpy(it.name, fno.fname, PLAY_NAME_MAX - 1);
        it.name[PLAY_NAME_MAX - 1] = 0;

        /* 拼接完整路径 */
        {
            size_t clen = strlen(s_cwd);

            if (clen == 1 && s_cwd[0] == '/')
            {
                snprintf(it.path, sizeof(it.path), "/%s", it.name);
            }
            else if (s_cwd[clen - 1] == '/')
            {
                snprintf(it.path, sizeof(it.path), "%s%s", s_cwd, it.name);
            }
            else
            {
                snprintf(it.path, sizeof(it.path), "%s/%s", s_cwd, it.name);
            }
        }

        if (fno.fattrib & AM_DIR)
        {
            it.is_dir = 1;
        }
        else
        {
            it.size = (uint32_t)fno.fsize;
            it.is_audio = is_audio_ext(it.name);
        }
        insert_sorted(&it);
    }
    f_closedir(&dir);
    return s_count;
}

int playlist_scan(void)
{
    int r;

    if (s_mutex == NULL)
    {
        return -1;
    }
    if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(PLAYLIST_LOCK_TIMEOUT_MS)) != pdTRUE)
    {
        return -1;
    }
    r = playlist_scan_locked();
    xSemaphoreGive(s_mutex);
    return r;
}

int playlist_enter(int idx)
{
    const playlist_item_t *it;
    size_t clen;
    int r;

    if (s_mutex == NULL)
    {
        return -1;
    }
    if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(PLAYLIST_LOCK_TIMEOUT_MS)) != pdTRUE)
    {
        return -1;
    }
    if (idx < 0 || idx >= s_count)
    {
        xSemaphoreGive(s_mutex);
        return -1;
    }
    it = &s_items[idx];
    if (!it->is_dir)
    {
        xSemaphoreGive(s_mutex);
        return -1;
    }
    strcpy(s_cwd, it->path);
    clen = strlen(s_cwd);
    if (clen > 1 && s_cwd[clen - 1] == '/')
    {
        s_cwd[clen - 1] = 0;
    }
    r = playlist_scan_locked();
    xSemaphoreGive(s_mutex);
    return r;
}

int playlist_up(void)
{
    char *slash;
    int r;

    if (s_mutex == NULL)
    {
        return -1;
    }
    if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(PLAYLIST_LOCK_TIMEOUT_MS)) != pdTRUE)
    {
        return -1;
    }
    if (strcmp(s_cwd, "/") == 0)
    {
        xSemaphoreGive(s_mutex);
        return -1;
    }
    slash = strrchr(s_cwd, '/');
    if (slash == NULL || slash == s_cwd)
    {
        strcpy(s_cwd, "/");
    }
    else
    {
        *slash = 0;
    }
    r = playlist_scan_locked();
    xSemaphoreGive(s_mutex);
    return r;
}

int playlist_count(void)
{
    int c;

    if (s_mutex == NULL)
    {
        return 0;
    }
    if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(PLAYLIST_LOCK_TIMEOUT_MS)) != pdTRUE)
    {
        return 0;
    }
    c = s_count;
    xSemaphoreGive(s_mutex);
    return c;
}

int playlist_get(int idx, playlist_item_t *out)
{
    if (s_mutex == NULL || out == NULL)
    {
        return -1;
    }
    if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(PLAYLIST_LOCK_TIMEOUT_MS)) != pdTRUE)
    {
        return -1;
    }
    if (idx >= 0 && idx < s_count)
    {
        *out = s_items[idx];
        xSemaphoreGive(s_mutex);
        return 0;
    }
    xSemaphoreGive(s_mutex);
    return -1;
}

int playlist_cwd(char *buf, size_t len)
{
    if (s_mutex == NULL || buf == NULL || len == 0)
    {
        return -1;
    }
    if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(PLAYLIST_LOCK_TIMEOUT_MS)) != pdTRUE)
    {
        return -1;
    }
    strncpy(buf, s_cwd, len - 1);
    buf[len - 1] = 0;
    xSemaphoreGive(s_mutex);
    return 0;
}
