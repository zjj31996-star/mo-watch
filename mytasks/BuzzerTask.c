/* BuzzerTask: 蜂鸣器提示音的异步播放.
 *
 * UITask 只把 "频率 + 时长" 入队就返回; 真正打开 PWM、等待时长、关闭 PWM
 * 都在本任务里做. 提示音再长也不会拖住 UI 刷新.
 */

#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"

#include "AppShared.h"
#include "BuzzerTask.h"
#include "driver_passive_buzzer.h"

/* 提示音开关: 0=有声(默认), 1=静音. 设置页切换 (原工程叫 power_button) */
uint8_t g_sound_muted = 0;

void Buzzer_Play(uint16_t freq_hz, uint16_t duration_ms)
{
    BuzzerNote_t note;

    if (g_sound_muted)
    {
        return;
    }

    note.freq_hz     = freq_hz;
    note.duration_ms = duration_ms;

    /* 队列满就丢弃本条提示音, 声音只是反馈, 不能反压 UI */
    (void)xQueueSend(g_xQueueBuzzer, &note, 0);
}

void BuzzerTask(void *argument)
{
    (void)argument;

    BuzzerNote_t note;

    PassiveBuzzer_Init();
    PassiveBuzzer_Control(0);

    for (;;)
    {
        if (xQueueReceive(g_xQueueBuzzer, &note, portMAX_DELAY) == pdPASS)
        {
            PassiveBuzzer_Set_Freq_Duty(note.freq_hz, 50);
            vTaskDelay(pdMS_TO_TICKS(note.duration_ms));
            PassiveBuzzer_Control(0);
        }
    }
}
