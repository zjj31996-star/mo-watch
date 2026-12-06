/* RtosStats: 系统运行时水位快照, 供调试观察.
 *
 * 在 VS Code 调试器的 Watch 窗口添加 "g_rtos_stats" 即可看到:
 * 剩余堆、历史最低剩余堆、各任务栈的历史最少剩余(word).
 */

#include "FreeRTOS.h"
#include "task.h"
#include "timers.h"

#include "AppShared.h"
#include "RtosStats.h"

volatile RtosStats_t g_rtos_stats;

void RtosStats_Update(void)
{
    TaskHandle_t timer_task = xTimerGetTimerDaemonTaskHandle();

    g_rtos_stats.free_heap_bytes     = (uint32_t)xPortGetFreeHeapSize();
    g_rtos_stats.min_free_heap_bytes = (uint32_t)xPortGetMinimumEverFreeHeapSize();

    g_rtos_stats.key_stack_min_free_words    = (uint32_t)uxTaskGetStackHighWaterMark(xKeyTaskHandle);
    g_rtos_stats.buzzer_stack_min_free_words = (uint32_t)uxTaskGetStackHighWaterMark(xBuzzerTaskHandle);
    g_rtos_stats.ui_stack_min_free_words     = (uint32_t)uxTaskGetStackHighWaterMark(xUITaskHandle);
    g_rtos_stats.sensor_stack_min_free_words = (uint32_t)uxTaskGetStackHighWaterMark(xSensorTaskHandle);

    g_rtos_stats.timer_stack_min_free_words =
        (timer_task != NULL) ? (uint32_t)uxTaskGetStackHighWaterMark(timer_task) : 0U;
}
