#include "player.h"
#include "codec.h"
#include "codec_wav.h"
#include "codec_mp3.h"
#include "audio_stream.h"
#include "playlist.h"
#include "wm8978.h"
#include "log.h"

#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"

#include <string.h>

/* 播放器线程栈与优先级 */
#define PLAYER_STACK_SIZE  4096U
#define PLAYER_PRIORITY    8
#define PLAYER_QUEUE_LEN   32

/* 消息类型 */
typedef enum
{
    MSG_DMA_ERR = 0,
    MSG_CMD_PLAY_IDX,
    MSG_CMD_PLAY_PATH,
    MSG_CMD_TOGGLE,
    MSG_CMD_NEXT,
    MSG_CMD_PREV,
    MSG_CMD_STOP,
    MSG_CMD_SEEK_MS,
    MSG_CMD_VOLUME
} player_msg_type_t;

typedef struct
{
    uint8_t  type;
    uint32_t arg;
} player_msg_t;

static QueueHandle_t s_q = NULL;
static TaskHandle_t  s_task = NULL;

/* Protects the status area read by player_get_status() from the GUI task */
static SemaphoreHandle_t s_status_mutex = NULL;

#define PLAYER_STATUS_LOCK_MS 100

/* Lossless DMA half-completion accounting.
   s_half_count is incremented in the ISR on every M0/M1 event (monotonic,
   never reset). The player snapshots it to s_half_base when a stream starts;
   pending halves for the current session are s_half_count - s_half_base.
   s_next_half is the session-local index of the next half to refill; its LSB
   selects the target buffer (0 -> buf0, 1 -> buf1). */
static volatile uint32_t s_half_count = 0;
static uint32_t s_half_base = 0;
static uint32_t s_next_half = 0;

/* 诊断：回填耗时统计（DWT 周期，216MHz -> 216 cyc/us） */
static volatile uint32_t s_fill_cnt = 0;
static volatile uint32_t s_fill_us_max = 0;
static volatile uint32_t s_fill_us_total = 0;
static volatile uint32_t s_fill_us_last = 0;

/* 诊断：最近一次回填的状态（J-Link 可读） */
volatile uint32_t s_dbg_fptr = 0;
volatile uint32_t s_dbg_got = 0;
volatile uint32_t s_dbg_read_err = 0;
volatile uint32_t s_dbg_last_err = 0;
volatile int16_t  s_dbg_fr0 = 0;
volatile int16_t  s_dbg_fr1 = 0;
volatile uint32_t s_dbg_br = 0;
volatile uint32_t s_dbg_want = 0;

static volatile player_state_t s_state = PLAYER_STATE_IDLE;
static volatile uint32_t s_session = 0;   /* 播放会话号，用于丢弃旧流的残留 DMA 事件 */
static codec_t s_codec;
static codec_info_t s_info;
/* 播放缓冲由 heap_5 分配（内部 SRAM / SDRAM，均 DMA 可访问），避免落入 DTCM */
static int16_t *s_buf[2];
static uint32_t s_fs;
static volatile uint32_t s_written;      /* 已写入 DMA 的帧数 */
static volatile uint32_t s_played;       /* 已从 DMA 播出的帧数 */
static uint32_t s_base_frames;           /* seek 偏移帧 */
static int      s_cur_idx = -1;
static char     s_cmd_path[PLAY_PATH_MAX];
static char     s_title[128];

static uint32_t s_dur_ms;
static uint8_t  s_volume = 40;

/* ---- 内部工具 ---- */

static codec_status_t codec_read_frames(int16_t *pcm, uint32_t frames, uint32_t *got)
{
    if (s_codec.ops == NULL)
    {
        *got = 0;
        return CODEC_ERR;
    }
    return s_codec.ops->read(&s_codec, pcm, frames, got);
}

static uint32_t fill_buffer(uint32_t idx)
{
    uint32_t got;
    uint32_t i;
    int16_t *buf = s_buf[idx];
    uint32_t t0, t1, us;

    t0 = DWT->CYCCNT;
    if (codec_read_frames(buf, AUDIO_STREAM_HALF_FRAMES, &got) == CODEC_ERR)
    {
        got = 0;
    }
    s_dbg_fptr = (uint32_t)s_codec.fp.fptr;
    s_dbg_got = got;
    s_dbg_fr0 = buf[0];
    s_dbg_fr1 = buf[1];
    s_dbg_want = (uint32_t)AUDIO_STREAM_HALF_FRAMES * 4U;
    t1 = DWT->CYCCNT;
    us = (t1 - t0) / 216U;
    s_fill_us_last = us;
    s_fill_cnt++;
    s_fill_us_total += us;
    if (us > s_fill_us_max)
    {
        s_fill_us_max = us;
    }
    if (got < AUDIO_STREAM_HALF_FRAMES)
    {
        for (i = got; i < AUDIO_STREAM_HALF_FRAMES; i++)
        {
            buf[2 * i] = 0;
            buf[2 * i + 1] = 0;
        }
    }
    /* 只累计真实音频帧数，EOF 后 got=0 不再增长，避免与 s_played 同步推进 */
    s_written += got;
    if ((got < AUDIO_STREAM_HALF_FRAMES) || ((s_fill_cnt & 63U) == 0U))
    {
        LOG("dbg fill idx=%lu got=%lu fptr=%lu fr0=%d fr1=%d us=%lu\r\n",
            (unsigned long)idx, (unsigned long)got,
            (unsigned long)s_codec.fp.fptr,
            (int)buf[0], (int)buf[1], (unsigned long)us);
    }
    return got;
}

static void close_codec(void)
{
    if (s_codec.ops != NULL)
    {
        s_codec.ops->close(&s_codec);
        s_codec.ops = NULL;
    }
    s_codec.priv = NULL;
}

/* 从当前 codec 位置预填并启动流 */
static int start_stream(void)
{
    s_written = 0;
    s_played = 0;
    fill_buffer(0);
    fill_buffer(1);
    if (stream_open(s_fs, s_buf[0], s_buf[1], AUDIO_STREAM_HALF_FRAMES) != 0)
    {
        return -1;
    }
    s_session++;                 /* invalidate any unprocessed DMA events */
    /* Snap the ISR half counter so pending halves are counted from here, and
       reset the consume index to restart the alternation at buf0 (M0). */
    s_half_base = s_half_count;
    s_next_half = 0;
    s_state = PLAYER_STATE_PLAYING;
    return 0;
}

static void open_codec_path(const char *path)
{
    codec_info_t info;

    close_codec();
    if (codec_open_file(&s_codec, path, &info) != CODEC_OK)
    {
        s_state = PLAYER_STATE_STOPPED;
        s_fs = 0;
        return;
    }
    /* Publish metadata and title atomically so a reader never sees a torn title */
    if (s_status_mutex == NULL ||
        xSemaphoreTake(s_status_mutex, pdMS_TO_TICKS(PLAYER_STATUS_LOCK_MS)) != pdTRUE)
    {
        return;
    }
    s_info = info;
    s_fs = info.sample_rate;
    s_dur_ms = info.duration_ms;
    s_base_frames = 0;
    strncpy(s_title, path, sizeof(s_title) - 1);
    s_title[sizeof(s_title) - 1] = 0;
    xSemaphoreGive(s_status_mutex);
}

static void play_index(int n)
{
    int cnt;
    playlist_item_t it;

    if (s_state == PLAYER_STATE_PLAYING || s_state == PLAYER_STATE_PAUSED)
    {
        stream_close();
        close_codec();
    }
    cnt = playlist_count();
    while (n < cnt)
    {
        if (playlist_get(n, &it) == 0 && it.is_audio)
        {
            break;
        }
        n++;
    }
    if (n >= cnt)
    {
        s_state = PLAYER_STATE_STOPPED;
        s_fs = 0;
        s_cur_idx = -1;
        return;
    }
    s_cur_idx = n;
    open_codec_path(it.path);
    if (s_fs == 0)
    {
        return;
    }
    if (start_stream() != 0)
    {
        s_state = PLAYER_STATE_STOPPED;
    }
}

static void play_path(const char *path)
{
    if (s_state == PLAYER_STATE_PLAYING || s_state == PLAYER_STATE_PAUSED)
    {
        stream_close();
        close_codec();
    }
    s_cur_idx = -1;
    open_codec_path(path);
    if (s_fs == 0)
    {
        return;
    }
    if (start_stream() != 0)
    {
        s_state = PLAYER_STATE_STOPPED;
    }
}

static void play_next_internal(void)
{
    play_index(s_cur_idx + 1);
}

static void play_prev_internal(void)
{
    int n = s_cur_idx - 1;
    while (n >= 0)
    {
        playlist_item_t it;
        if (playlist_get(n, &it) == 0 && it.is_audio)
        {
            play_index(n);
            return;
        }
        n--;
    }
    play_index(0);
}

static void on_track_end(void)
{
    if (s_state != PLAYER_STATE_PLAYING)
    {
        return;
    }
    stream_close();
    close_codec();
    play_index(s_cur_idx + 1);
}

static void toggle_play(void)
{
    if (s_state == PLAYER_STATE_PLAYING)
    {
        stream_close();
        s_state = PLAYER_STATE_PAUSED;
    }
    else if (s_state == PLAYER_STATE_PAUSED)
    {
        if (s_fs != 0 && start_stream() == 0)
        {
            s_state = PLAYER_STATE_PLAYING;
        }
    }
    else if (s_state == PLAYER_STATE_STOPPED && s_cur_idx >= 0)
    {
        /* stop 后再次播放：从头重播当前曲目 */
        play_index(s_cur_idx);
    }
}

static void stop_play(void)
{
    stream_close();
    close_codec();
    s_state = PLAYER_STATE_STOPPED;
    s_fs = 0;
    s_base_frames = 0;
    /* 保留 s_cur_idx，使 stop 后能再次播放当前曲目 */
}

static void seek_ms(uint32_t ms)
{
    uint64_t frame;

    if (s_codec.ops == NULL || s_fs == 0)
    {
        return;
    }
    frame = (uint64_t)ms * s_fs / 1000ULL;
    if (s_info.total_frames > 0 && frame >= s_info.total_frames)
    {
        frame = s_info.total_frames - 1;
    }
    /* 先停输出，seek 后再重启流，避免 DMA 继续播放旧缓冲 */
    if (s_state == PLAYER_STATE_PLAYING)
    {
        stream_close();
    }
    if (s_codec.ops->seek != NULL)
    {
        s_codec.ops->seek(&s_codec, (uint32_t)frame);
    }
    s_base_frames = (uint32_t)frame;
    if (s_state == PLAYER_STATE_PLAYING)
    {
        start_stream();
    }
}

/* ---- DMA 事件回调（中断上下文） ---- */
static void player_dma_evt(uint32_t evt, void *arg)
{
    BaseType_t hpw = pdFALSE;

    (void)arg;
    switch (evt)
    {
    case STREAM_EVT_M0:
    case STREAM_EVT_M1:
        /* Lossless: count every half completion and wake the player task. The
           counter (not a queue message) is the source of truth, so the state
           survives even when the task is temporarily stalled. */
        s_half_count++;
        if (s_task != NULL)
        {
            vTaskNotifyGiveFromISR(s_task, &hpw);
        }
        break;

    case STREAM_EVT_ERR:
    {
        player_msg_t m;
        m.type = MSG_DMA_ERR;
        m.arg = s_session;
        (void)xQueueSendFromISR(s_q, &m, &hpw);
        if (s_task != NULL)
        {
            vTaskNotifyGiveFromISR(s_task, &hpw);
        }
        break;
    }

    default:
        break;
    }
    portYIELD_FROM_ISR(hpw);
}

/* ---- 播放线程 ---- */
static void process_msg(const player_msg_t *msg)
{
    switch (msg->type)
    {
    case MSG_DMA_ERR:
        if (msg->arg != s_session)
        {
            break;   /* 关闭旧流时产生的残留错误事件，忽略 */
        }
        LOG("player: DMA error, stop (session arg=%lu cur=%lu code=%lu fe=%lu dme=%lu te=%lu tc=%lu state=%lu cr=%08lx fcr=%08lx isr=%08lx ndtr=%lu)\r\n",
            (unsigned long)msg->arg, (unsigned long)s_session,
            (unsigned long)s_dma_err_code,
            (unsigned long)s_dma_err_fe, (unsigned long)s_dma_err_dme,
            (unsigned long)s_dma_err_te, (unsigned long)s_dma_err_tc,
            (unsigned long)s_dma_err_state,
            (unsigned long)s_dma_err_cr,
            (unsigned long)s_dma_err_fcr,
            (unsigned long)s_dma_err_isr,
            (unsigned long)s_dma_err_ndtr);
        stop_play();
        break;

    case MSG_CMD_PLAY_IDX:
        play_index((int)msg->arg);
        break;
    case MSG_CMD_PLAY_PATH:
        play_path(s_cmd_path);
        break;
    case MSG_CMD_TOGGLE:
        toggle_play();
        break;
    case MSG_CMD_NEXT:
        play_next_internal();
        break;
    case MSG_CMD_PREV:
        play_prev_internal();
        break;
    case MSG_CMD_STOP:
        stop_play();
        break;
    case MSG_CMD_SEEK_MS:
        seek_ms(msg->arg);
        break;
    case MSG_CMD_VOLUME:
        s_volume = (uint8_t)msg->arg;
        WM8978_HPvol_Set(s_volume, s_volume);
        WM8978_SPKvol_Set(s_volume);
        break;
    default:
        break;
    }
}

/* Refill every completed half-buffer for the current session, derived purely
   from the lossless ISR counter. This recovers any number of missed events
   (e.g. when the task was stalled on a slow SD read) without dropping audio,
   and keeps s_played in sync with the actual DMA position. */
static void process_pending_halves(void)
{
    while (s_next_half < (s_half_count - s_half_base))
    {
        uint32_t buf = s_next_half & 1U;

        s_next_half++;
        if (s_state != PLAYER_STATE_PLAYING)
        {
            break;
        }
        s_played += AUDIO_STREAM_HALF_FRAMES;
        if (s_played >= s_written)
        {
            on_track_end();
            break;
        }
        fill_buffer(buf);
    }
}

static void player_task(void *arg)
{
    player_msg_t msg;
    TickType_t last_log = 0;

    (void)arg;
    for (;;)
    {
        /* Block until a DMA event (ISR) or a command (post_msg) signals us.
           Each wake drains the command queue and reconciles the DMA counter. */
        (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(50));

        /* Drain all queued commands / errors first (rare), then refill the
           pending DMA halves (continuous). */
        while (xQueueReceive(s_q, &msg, 0) == pdTRUE)
        {
            process_msg(&msg);
        }
        process_pending_halves();

        if (s_state == PLAYER_STATE_PLAYING && !stream_active())
        {
            /* Stream stopped unexpectedly (e.g. DMA failed to start). */
            stop_play();
        }
        if (s_state == PLAYER_STATE_PLAYING)
        {
            TickType_t now = xTaskGetTickCount();
            if ((now - last_log) >= pdMS_TO_TICKS(2000))
            {
                last_log = now;
                LOG("player: halves=%lu next=%lu fill n=%lu max=%luus avg=%luus last=%luus\r\n",
                    (unsigned long)s_half_count,
                    (unsigned long)s_next_half,
                    (unsigned long)s_fill_cnt,
                    (unsigned long)s_fill_us_max,
                    (unsigned long)(s_fill_cnt ? s_fill_us_total / s_fill_cnt : 0),
                    (unsigned long)s_fill_us_last);
            }
        }
    }
}

/* ---- 对外 API ---- */

static int post_msg(player_msg_type_t type, uint32_t arg)
{
    player_msg_t m;

    if (s_q == NULL)
    {
        return -1;
    }
    m.type = (uint8_t)type;
    m.arg = arg;
    if (xQueueSend(s_q, &m, pdMS_TO_TICKS(20)) != pdTRUE)
    {
        return -1;
    }
    if (s_task != NULL)
    {
        xTaskNotifyGive(s_task);
    }
    return 0;
}

int player_init(void)
{
    uint32_t i;

    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    DWT->CYCCNT = 0;

    stream_init();
    stream_set_evt_cb(player_dma_evt, NULL);

    codec_wav_register();
    codec_mp3_register();
    LOG("player: stream/codec ok\r\n");

    for (i = 0; i < 2; i++)
    {
        s_buf[i] = pvPortMalloc((size_t)AUDIO_STREAM_HALF_FRAMES * 2U * sizeof(int16_t));
        if (s_buf[i] == NULL)
        {
            LOG("player: buf alloc failed\r\n");
            return -1;
        }
    }
    LOG("player: buf ok\r\n");

    s_q = xQueueCreate(PLAYER_QUEUE_LEN, sizeof(player_msg_t));
    if (s_q == NULL)
    {
        LOG("player: queue create failed\r\n");
        return -1;
    }
    LOG("player: queue ok\r\n");

    s_status_mutex = xSemaphoreCreateMutex();
    if (s_status_mutex == NULL)
    {
        LOG("player: status mutex create failed\r\n");
        return -1;
    }

    if (WM8978_Init() != 0)
    {
        LOG("player: WM8978 init failed\r\n");
        return -1;
    }
    LOG("player: wm8978 ok\r\n");
    WM8978_ADDA_Cfg(1, 0);
    WM8978_Input_Cfg(0, 0, 0);
    WM8978_Output_Cfg(1, 0);
    WM8978_I2S_Cfg(WM8978_I2S_FMT_PHILIPS, WM8978_I2S_LEN_16BIT);
    WM8978_HPvol_Set(s_volume, s_volume);
    WM8978_SPKvol_Set(s_volume);
    LOG("player: wm8978 config ok\r\n");

    if (xTaskCreate(player_task, "player", PLAYER_STACK_SIZE, NULL,
                    PLAYER_PRIORITY, &s_task) != pdPASS)
    {
        LOG("player: task create failed\r\n");
        return -1;
    }
    s_state = PLAYER_STATE_IDLE;
    LOG("player: task ok\r\n");
    return 0;
}

int player_play_index(int idx)
{
    return post_msg(MSG_CMD_PLAY_IDX, (uint32_t)idx);
}

int player_play_path(const char *path)
{
    if (path == NULL)
    {
        return -1;
    }
    strncpy(s_cmd_path, path, sizeof(s_cmd_path) - 1);
    s_cmd_path[sizeof(s_cmd_path) - 1] = 0;
    return post_msg(MSG_CMD_PLAY_PATH, 0);
}

int player_toggle(void)
{
    return post_msg(MSG_CMD_TOGGLE, 0);
}

int player_next(void)
{
    return post_msg(MSG_CMD_NEXT, 0);
}

int player_prev(void)
{
    return post_msg(MSG_CMD_PREV, 0);
}

int player_stop(void)
{
    return post_msg(MSG_CMD_STOP, 0);
}

int player_seek_ms(uint32_t ms)
{
    return post_msg(MSG_CMD_SEEK_MS, ms);
}

int player_set_volume(uint8_t vol)
{
    /* UI 音量 0~100，映射到 WM8978 的 0~63 */
    if (vol > 100)
    {
        vol = 100;
    }
    vol = (uint8_t)(((uint16_t)vol * 63U) / 100U);
    return post_msg(MSG_CMD_VOLUME, vol);
}

int player_get_status(player_status_t *st)
{
    if (st == NULL)
    {
        return -1;
    }
    if (s_status_mutex == NULL ||
        xSemaphoreTake(s_status_mutex, pdMS_TO_TICKS(PLAYER_STATUS_LOCK_MS)) != pdTRUE)
    {
        return -1;
    }
    memset(st, 0, sizeof(*st));
    st->state = s_state;
    st->cur_idx = s_cur_idx;
    st->duration_ms = s_dur_ms;
    st->sample_rate = s_fs;
    if (s_fs != 0)
    {
        st->pos_ms = (uint32_t)(((uint64_t)(s_base_frames + s_played) * 1000ULL) / s_fs);
    }
    strncpy(st->title, s_title, sizeof(st->title) - 1);
    st->title[sizeof(st->title) - 1] = 0;
    xSemaphoreGive(s_status_mutex);
    return 0;
}
