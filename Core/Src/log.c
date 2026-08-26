#include "log.h"
#include "task.h"

/* Background log pump: keep it at the lowest practical priority so it never
   preempts audio playback. It only runs when higher-priority tasks are idle. */
#define LOG_TASK_PRIORITY     (tskIDLE_PRIORITY + 1)
#define LOG_TASK_STACK_SIZE   512

QueueHandle_t log_queue_t;

/* Guards the short format + enqueue window of log_buffer. */
SemaphoreHandle_t log_binsemaph_t;

static char log_buffer[LOG_QUEUE_ITEM_SIZE];
static char log_print_buffer[LOG_QUEUE_ITEM_SIZE];

void LOG(const char *format, ...)
{
    va_list args;

    /* Before the scheduler runs, the queue and mutex do not exist yet, so print
       synchronously. */
    if (xTaskGetSchedulerState() != taskSCHEDULER_RUNNING)
    {
        va_start(args, format);
        vprintf(format, args);
        va_end(args);
        return;
    }

    /* Guard only the short format + enqueue window, not the UART itself, so the
       caller blocks for microseconds instead of the full UART transmit time. */
    if (xSemaphoreTake(log_binsemaph_t, pdMS_TO_TICKS(3)) != pdPASS)
    {
        return;   /* logging must never block a real-time task; drop the line */
    }

    va_start(args, format);
    vsnprintf(log_buffer, LOG_QUEUE_ITEM_SIZE, format, args);
    va_end(args);

    /* Non-blocking: drop this line if the queue is full. */
    xQueueSend(log_queue_t, log_buffer, 0);

    xSemaphoreGive(log_binsemaph_t);
}

int fputc(int c, FILE *stream)
{
    (void)stream;
    LOG_UART_SEND(&c, 1);
    return c;
}

void log_task(void *pvParameters)
{
    (void)pvParameters;

    for (;;)
    {
        if (xQueueReceive(log_queue_t, log_print_buffer, portMAX_DELAY) == pdPASS)
        {
            LOG_UART_SEND(log_print_buffer, strlen(log_print_buffer));
        }
    }
}

void log_task_create(void)
{
    log_queue_t = xQueueCreate(LOG_QUEUE_LENGTH, LOG_QUEUE_ITEM_SIZE);
    if (log_queue_t == NULL)
    {
        return;   /* LOG() is unusable before these objects exist */
    }

    log_binsemaph_t = xSemaphoreCreateMutex();
    if (log_binsemaph_t == NULL)
    {
        return;
    }

    xTaskCreate(log_task, "log", LOG_TASK_STACK_SIZE, NULL, LOG_TASK_PRIORITY, NULL);
}