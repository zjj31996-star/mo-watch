#ifndef RTOS_STATS_H
#define RTOS_STATS_H

#include <stdint.h>

/* 系统运行时水位, 供 VS Code 调试器 Watch 窗口直接观察:
 *   g_rtos_stats
 * 由 SensorTask 每 2s 刷新一次 (见 SensorTask.c).
 *
 * 说明:
 *   - free_heap_bytes / min_free_heap_bytes 单位是字节;
 *   - *_stack_min_free_words 是 uxTaskGetStackHighWaterMark 的返回值,
 *     单位是 word(4 字节), 表示该任务栈"历史最少剩余".
 *     这个值越小离溢出越近, 长期稳定后建议 > 32 个 word 留余量. */
typedef struct
{
    uint32_t free_heap_bytes;              /* xPortGetFreeHeapSize() */
    uint32_t min_free_heap_bytes;          /* xPortGetMinimumEverFreeHeapSize() 历史最低 */

    uint32_t key_stack_min_free_words;     /* KeyTask */
    uint32_t buzzer_stack_min_free_words;  /* BuzzerTask */
    uint32_t ui_stack_min_free_words;      /* UITask */
    uint32_t sensor_stack_min_free_words;  /* SensorTask */
    uint32_t timer_stack_min_free_words;   /* 定时器服务任务 (软件定时器回调跑在这里) */
} RtosStats_t;

extern volatile RtosStats_t g_rtos_stats;

void RtosStats_Update(void);

#endif /* RTOS_STATS_H */
