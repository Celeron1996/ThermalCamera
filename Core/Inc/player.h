#ifndef __PLAYER_H
#define __PLAYER_H

#include <stdint.h>

typedef enum
{
    PLAYER_STATE_IDLE = 0,
    PLAYER_STATE_PLAYING,
    PLAYER_STATE_PAUSED,
    PLAYER_STATE_STOPPED
} player_state_t;

typedef struct
{
    player_state_t state;
    int      cur_idx;        /* 当前播放的音频索引（playlist 下标） */
    uint32_t pos_ms;         /* 当前播放位置 */
    uint32_t duration_ms;    /* 当前曲目总时长 */
    uint32_t sample_rate;
    char     title[128];
} player_status_t;

/* 初始化：注册解码器、WM8978、创建播放线程 */
int player_init(void);

/* 控制接口（可在任意任务/回调中调用） */
int player_play_index(int idx);
int player_play_path(const char *path);
int player_toggle(void);
int player_next(void);
int player_prev(void);
int player_stop(void);
int player_seek_ms(uint32_t ms);
int player_set_volume(uint8_t vol);   /* 0~100，内部映射到芯片 0~63 */
int player_get_status(player_status_t *st);

#endif /* __PLAYER_H */
