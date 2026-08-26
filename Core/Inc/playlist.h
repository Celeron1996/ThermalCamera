#ifndef __PLAYLIST_H
#define __PLAYLIST_H

#include <stdint.h>
#include <stddef.h>

#define PLAY_MAX_ITEMS     200
#define PLAY_NAME_MAX      128
#define PLAY_PATH_MAX      256

typedef struct
{
    char     name[PLAY_NAME_MAX];
    char     path[PLAY_PATH_MAX];
    uint32_t size;
    uint8_t  is_dir;
    uint8_t  is_audio;
} playlist_item_t;

void playlist_init(void);

/* 重新扫描当前目录，返回条目数（含目录） */
int playlist_scan(void);

/* 进入第 idx 项（须为目录），成功返回新条目数，失败返回 -1 */
int playlist_enter(int idx);

/* 返回上级目录，成功返回新条目数，已在根目录返回 -1 */
int playlist_up(void);

int playlist_count(void);

/* Copy item idx into caller-provided buffer. Returns 0 on success, -1 on failure. */
int playlist_get(int idx, playlist_item_t *out);

/* Copy current directory path into buf. Returns 0 on success, -1 on failure. */
int playlist_cwd(char *buf, size_t len);

#endif /* __PLAYLIST_H */
