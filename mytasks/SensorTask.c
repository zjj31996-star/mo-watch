/* SensorTask: DHT11 温湿度采集 (每 2s 一次).
 *
 * 数据通路: DHT11 -> vTaskDelayUntil 周期采样 -> g_xQueueDht11 (长度 1 的邮箱,
 * xQueueOverwrite 覆写最新值) -> UITask 在温湿度页 xQueuePeek 非阻塞取用.
 *
 * 采集失败时 valid 置 0 但保留上次数值; UITask 只显示 valid 的帧.
 * 顺便每 2s 刷新一次 RtosStats 调试水位.
 */

#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"

#include "AppShared.h"
#include "SensorTask.h"
#include "driver_dht11.h"
#include "RtosStats.h"

#define SENSOR_PERIOD_MS   2000U

void SensorTask(void *argument)
{
    (void)argument;

    TickType_t last_wake = xTaskGetTickCount();
    Dht11Data_t data;

    data.temperature = 0;
    data.humidity    = 0;
    data.valid       = 0;
    xQueueOverwrite(g_xQueueDht11, &data);   /* 先占位, UI 侧 peek 不会取空 */

    DHT11_Init();

    for (;;)
    {
        int hum  = 0;
        int temp = 0;

        if (DHT11_Read(&hum, &temp) == 0 &&
            temp >= 0 && temp <= 99 && hum >= 0 && hum <= 99)
        {
            data.temperature = (int8_t)temp;
            data.humidity    = (int8_t)hum;
            data.valid       = 1;
        }
        else
        {
            /* 读失败: 保留上次数值, 标记本帧无效, 重新初始化传感器 */
            data.valid = 0;
            DHT11_Init();
        }

        xQueueOverwrite(g_xQueueDht11, &data);

        RtosStats_Update();

        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(SENSOR_PERIOD_MS));
    }
}
