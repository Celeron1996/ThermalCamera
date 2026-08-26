#include "audio_stream.h"

#include "wm8978.h"
#include "log.h"

#include "stm32f7xx_hal.h"

extern SAI_HandleTypeDef hsai_BlockA1;
extern DMA_HandleTypeDef hdma_sai1_a;

/* 由 HAL_SAI_MspInit 读取的目标 PLLI2S 参数（在 hal_msp.c 中使用） */
uint32_t audio_sai_plli2s_n    = 200;
uint32_t audio_sai_plli2s_q    = 10;
uint32_t audio_sai_plli2s_divq = 1;

static stream_evt_fn s_evt_fn = NULL;
static void *s_evt_arg = NULL;
static volatile uint32_t s_active = 0;

/* 诊断：最近一次 DMA 错误信息（ISR 中写入，player 任务打印，J-Link 可读） */
volatile uint32_t s_dma_err_code = 0;
volatile uint32_t s_dma_err_fe = 0;
volatile uint32_t s_dma_err_dme = 0;
volatile uint32_t s_dma_err_te = 0;
volatile uint32_t s_dma_err_tc = 0;
volatile uint32_t s_dma_err_state = 0;
volatile uint32_t s_dma_err_cr = 0;
volatile uint32_t s_dma_err_fcr = 0;
volatile uint32_t s_dma_err_isr = 0;
volatile uint32_t s_dma_err_ndtr = 0;

static void stream_dma_m0_cplt(DMA_HandleTypeDef *hdma)
{
    (void)hdma;
    if (s_evt_fn != NULL)
    {
        s_evt_fn(STREAM_EVT_M0, s_evt_arg);
    }
}

static void stream_dma_m1_cplt(DMA_HandleTypeDef *hdma)
{
    (void)hdma;
    if (s_evt_fn != NULL)
    {
        s_evt_fn(STREAM_EVT_M1, s_evt_arg);
    }
}

static void stream_dma_error(DMA_HandleTypeDef *hdma)
{
    /* 注意：此回调在 DMA ISR 上下文执行，不能调用 LOG()（其使用 FreeRTOS 互斥量，
       非 ISR-safe，会死锁）。只记录到全局变量，由 player 任务打印。 */
    s_dma_err_fe   = __HAL_DMA_GET_FLAG(hdma, __HAL_DMA_GET_FE_FLAG_INDEX(hdma));
    s_dma_err_dme  = __HAL_DMA_GET_FLAG(hdma, __HAL_DMA_GET_DME_FLAG_INDEX(hdma));
    s_dma_err_te   = __HAL_DMA_GET_FLAG(hdma, __HAL_DMA_GET_TE_FLAG_INDEX(hdma));
    s_dma_err_tc   = __HAL_DMA_GET_FLAG(hdma, __HAL_DMA_GET_TC_FLAG_INDEX(hdma));
    s_dma_err_code = hdma->ErrorCode;
    s_dma_err_state = hdma->State;
    s_dma_err_cr   = (hdma->Instance != NULL) ? hdma->Instance->CR : 0;
    s_dma_err_fcr  = (hdma->Instance != NULL) ? hdma->Instance->FCR : 0;
    s_dma_err_isr  = (hdma->StreamBaseAddress != 0) ? ((DMA_TypeDef *)hdma->StreamBaseAddress)->LISR : 0;
    s_dma_err_ndtr = (hdma->Instance != NULL) ? hdma->Instance->NDTR : 0;
    /* 直接模式（FIFOMode=DISABLE）下 FEIF 是伪错误，不构成播放故障；
       仅 TE（传输错误）/DME（直接模式错误）代表真实错误才上报停止。 */
    if ((hdma->ErrorCode & (HAL_DMA_ERROR_TE | HAL_DMA_ERROR_DME)) != 0)
    {
        if (s_evt_fn != NULL)
        {
            s_evt_fn(STREAM_EVT_ERR, s_evt_arg);
        }
    }
}

/* 搜索 PLLI2S(N,Q,DivQ) 使实际采样率最接近 fs。成功返回 0。 */
static int stream_find_clock(uint32_t fs, uint32_t *out_n, uint32_t *out_q, uint32_t *out_divq)
{
    uint32_t q, dv, md;
    uint32_t best_n = 200, best_q = 10, best_divq = 1;
    uint64_t best_err = 0xFFFFFFFFFFFFFFFFULL;
    uint32_t found = 0;

    for (q = 2; q <= 15; q++)
    {
        for (dv = 1; dv <= 32; dv++)
        {
            uint32_t div = dv + 1;

            for (md = 0; md <= 15; md++)
            {
                /* 目标 SAI_CK = fs*512*md (md>0) 或 fs*256 (md==0) */
                uint64_t need_sai;
                uint64_t n, sai_ck;
                uint64_t t, d, tmpval;
                uint64_t rem;
                uint32_t mck;
                uint64_t actual_fs, err;

                if (md == 0)
                {
                    need_sai = (uint64_t)fs * 256ULL;
                }
                else
                {
                    need_sai = (uint64_t)fs * 512ULL * md;
                }
                n = (need_sai * (uint64_t)q * div + 500000ULL) / 1000000ULL;
                if (n < 50 || n > 432)
                {
                    continue;
                }
                sai_ck = n * 1000000ULL / ((uint64_t)q * div);

                /* 模拟 HAL_SAI_Init 的 MCKDIV 计算 */
                d = (uint64_t)fs * 512ULL;
                t = sai_ck * 10ULL;
                tmpval = t / d;
                rem = tmpval % 10ULL;
                if (rem > 8)
                {
                    tmpval += 10ULL - rem;
                }
                else
                {
                    tmpval -= rem;
                }
                mck = (uint32_t)(tmpval / 10ULL);
                if (mck > 15)
                {
                    continue;
                }
                if (mck == 0)
                {
                    actual_fs = sai_ck / 256ULL;
                }
                else
                {
                    actual_fs = sai_ck / (512ULL * mck);
                }
                err = (actual_fs > fs) ? (actual_fs - fs) : (fs - actual_fs);
                if (err < best_err)
                {
                    best_err = err;
                    best_n = (uint32_t)n;
                    best_q = q;
                    best_divq = dv;
                    found = 1;
                    if (err == 0)
                    {
                        break;
                    }
                }
            }
        }
    }

    if (!found)
    {
        return -1;
    }
    *out_n = best_n;
    *out_q = best_q;
    *out_divq = best_divq;
    return 0;
}

void stream_set_evt_cb(stream_evt_fn fn, void *arg)
{
    s_evt_fn = fn;
    s_evt_arg = arg;
}

int stream_open(uint32_t fs, int16_t *buf0, int16_t *buf1, uint32_t half_frames)
{
    uint32_t n, q, dv;
    int ret;

    s_active = 0;

    if (fs == 0)
    {
        return -1;
    }

    if (stream_find_clock(fs, &n, &q, &dv) != 0)
    {
        LOG("stream: no PLLI2S combo for %lu Hz\r\n", (unsigned long)fs);
        return -1;
    }

    /* 更新目标 PLLI2S 参数，HAL_SAI_MspInit 将使用它们 */
    audio_sai_plli2s_n = n;
    audio_sai_plli2s_q = q;
    audio_sai_plli2s_divq = dv;

    /* 重初始化 SAI（内部触发 MspInit 配置 PLLI2S 并计算 MCKDIV） */
    HAL_SAI_DeInit(&hsai_BlockA1);
    hsai_BlockA1.Init.AudioFrequency = fs;
    if (HAL_SAI_Init(&hsai_BlockA1) != HAL_OK)
    {
        LOG("stream: SAI init failed for %lu Hz\r\n", (unsigned long)fs);
        return -1;
    }
    LOG("stream: fs=%lu N=%lu Q=%lu DivQ=%lu MCKDIV=%lu CR1=%08lx\r\n",
        (unsigned long)fs, (unsigned long)n, (unsigned long)q, (unsigned long)dv,
        (unsigned long)hsai_BlockA1.Init.Mckdiv,
        (unsigned long)SAI1_Block_A->CR1);

    /* 挂 DMA 回调（双缓冲循环模式）。
       F7 DMA 在 DBM+CIRC 下：每个缓冲完成各触发一次 TCIF（stm32f7xx_hal_dma.c）：
         M0 完成 -> CT=1 -> XferCpltCallback   （HAL 注释为 memory0 完成）
         M1 完成 -> CT=0 -> XferM1CpltCallback （HAL 注释为 memory1 完成）
       HTIF 是缓冲播放到一半的标志，不是缓冲完成，不能用它填充下一段。
       HTIE 仅当 XferHalfCpltCallback / XferM1HalfCpltCallback 非 NULL 才被使能，
       故将二者置 NULL 以禁用 HT 中断。 */
    hdma_sai1_a.XferCpltCallback       = stream_dma_m0_cplt;
    hdma_sai1_a.XferM1CpltCallback     = stream_dma_m1_cplt;
    hdma_sai1_a.XferErrorCallback      = stream_dma_error;
    hdma_sai1_a.XferHalfCpltCallback   = NULL;
    hdma_sai1_a.XferM1HalfCpltCallback = NULL;
    hdma_sai1_a.XferAbortCallback      = NULL;

    ret = HAL_DMAEx_MultiBufferStart_IT(&hdma_sai1_a,
                                        (uint32_t)buf0,
                                        (uint32_t)&SAI1_Block_A->DR,
                                        (uint32_t)buf1,
                                        (uint32_t)half_frames * 2U);   /* 半字数（16-bit 立体声） */
    if (ret != HAL_OK)
    {
        LOG("stream: DMA start failed\r\n");
        return -1;
    }

    /* 直接模式（FIFOMode=DISABLE）下 FEIF 是伪错误，禁用 FE 中断避免误报；
       仅保留 TE/DME 检测真实错误。HAL_DMAEx_MultiBufferStart_IT 会置 FEIE，
       这里在启动后清除（流已使能，FCR 位可在运行中修改）。 */
    hdma_sai1_a.Instance->FCR &= ~DMA_IT_FE;

    hsai_BlockA1.Instance->CR1 |= SAI_xCR1_DMAEN;
    __HAL_SAI_ENABLE(&hsai_BlockA1);
    s_active = 1;
    LOG("stream: started dma_state=%lu sai_sr=%08lx fcr=%08lx\r\n",
        (unsigned long)hdma_sai1_a.State,
        (unsigned long)SAI1_Block_A->SR,
        (unsigned long)hdma_sai1_a.Instance->FCR);
    return 0;
}

void stream_close(void)
{
    /* 先停 DMA 再禁 SAI：若先禁 SAI，DMA 传输被中断会触发 DMA 传输错误中断，
       经错误回调上报 MSG_DMA_ERR，导致切歌时被误判为 DMA 错误而停止 */
    if (hdma_sai1_a.Instance != NULL && hdma_sai1_a.State != HAL_DMA_STATE_RESET)
    {
        HAL_StatusTypeDef st = HAL_DMA_Abort(&hdma_sai1_a);
        LOG("stream: close abort=%d state=%lu\r\n", (int)st,
            (unsigned long)hdma_sai1_a.State);
    }
    if (hsai_BlockA1.Instance != NULL)
    {
        __HAL_SAI_DISABLE(&hsai_BlockA1);
    }
    s_active = 0;
}

int stream_active(void)
{
    return (int)s_active;
}

void stream_init(void)
{
    s_evt_fn = NULL;
    s_evt_arg = NULL;
    s_active = 0;
}
