/* KeyTask: 物理按键的消抖与事件投递.
 *
 * 分工:
 *   - 编码器 A/B 相 (PB12/PB0): freertos.c 的 EXTI 回调里查表解码, 满一格
 *     直接把干净的 KeyEvent_t 枚举写入按键队列, 不经过本任务.
 *   - 物理按键 (PB14/PB1): EXTI 回调只做 xTaskNotifyFromISR, 本任务被唤醒后
 *     消抖确认, 再把 KeyEvent_t 写入同一个队列.
 *
 * 为什么不在 ISR 里 for 循环死等:
 *   机械键抖动会在几 ms ~ 几十 ms 内产生一串边沿, 在任务里采样过滤,
 *   不占用中断时间.
 */

#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "main.h"

#include <stdbool.h>

#include "AppShared.h"
#include "KeyTask.h"

#define K1_DEBOUNCE_MS          200U   /* 板载 K1: 与原上板验证过的 200ms 一致 */
#define K1_SETTLE_MS            20U    /* 按下后等抖动结束再回读电平 */

#define ENC_PRESS_DEBOUNCE_MS   100U   /* 两次有效按压之间的最小间隔 */
#define ENC_PRESS_SAMPLE_MS     5U     /* PB1 松开确认的采样周期 */
#define ENC_PRESS_STABLE_CNT    4U     /* 连续 4 次采样为高才算稳定松开 (约 20ms) */
#define ENC_PRESS_MAX_WAIT_MS   1000U  /* 按住不放时最多等 1s, 超时放弃本次 */

#if APP_LEGACY_KEYS_ENABLED
#define LEGACY_KEY_DEBOUNCE_MS  50U
#endif

static void key_post(KeyEvent_t evt)
{
    /* 队列满时丢弃最新事件: UI 稍后会继续消费, 转动不会卡死 */
    (void)xQueueSend(g_xQueueKeyEvent, &evt, 0);
}

/* 编码器轴按压 (PB1) 的按压周期消抖.
 *
 * PB1 空闲为上拉高电平, 松开产生上升沿, 且松开段抖动明显:
 * 只看某一次电平采样很容易撞上抖动反弹, 把整次按压丢掉.
 * 这里改成"等稳定松开": 连续多次采样都为高才说明抖动结束,
 * 一次物理按压只会在松开稳定后投递一条事件. */
static bool enc_press_wait_stable_high(void)
{
    uint8_t high_cnt = 0;

    for (uint16_t waited = 0; waited < ENC_PRESS_MAX_WAIT_MS;
         waited += ENC_PRESS_SAMPLE_MS)
    {
        if (HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_1) == GPIO_PIN_SET)
        {
            high_cnt++;
            if (high_cnt >= ENC_PRESS_STABLE_CNT)
            {
                return true;
            }
        }
        else
        {
            high_cnt = 0;   /* 抖动反弹: 重新数 */
        }

        vTaskDelay(pdMS_TO_TICKS(ENC_PRESS_SAMPLE_MS));
    }

    /* 超时(一直按住不放): 本次不投递, 等松开时的新边沿再走一轮 */
    return false;
}

void KeyTask(void *argument)
{
    (void)argument;

    uint32_t last_k1_ms        = 0;
    uint32_t last_enc_press_ms = 0;

#if APP_LEGACY_KEYS_ENABLED
    uint32_t last_left_ms      = 0;
    uint32_t last_right_ms     = 0;
#endif

    for (;;)
    {
        uint32_t notify_bits = 0;

        /* 阻塞等待 ISR 通知; 取到后清零全部通知位 */
        xTaskNotifyWait(0, 0xFFFFFFFFUL, &notify_bits, portMAX_DELAY);

        /* 板载 K1 (PB14): 下降沿=按下. 等 20ms 抖动结束后回读,
         * 仍为低才确认; 锁存窗口按"两次有效按压"计时, 抖动边沿不会烧掉窗口 */
        if ((notify_bits & KEY_NOTIFY_K1) != 0)
        {
            vTaskDelay(pdMS_TO_TICKS(K1_SETTLE_MS));

            if (HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_14) == GPIO_PIN_RESET)
            {
                uint32_t t = HAL_GetTick();

                if ((t - last_k1_ms) >= K1_DEBOUNCE_MS)
                {
                    last_k1_ms = t;
                    key_post(KEY_EVENT_K1_PRESS);
                }
            }
        }

        /* 编码器轴按压 (PB1): 上升沿可能来自松开, 也可能来自按压过程中的
         * 抖动反弹; 统一等"稳定松开"再投递, 一次按压一条事件 */
        if ((notify_bits & KEY_NOTIFY_ENC_PRESS) != 0)
        {
            if (enc_press_wait_stable_high())
            {
                uint32_t t = HAL_GetTick();

                if ((t - last_enc_press_ms) >= ENC_PRESS_DEBOUNCE_MS)
                {
                    last_enc_press_ms = t;
                    key_post(KEY_EVENT_ENCODER_PRESS);
                }
            }
        }

#if APP_LEGACY_KEYS_ENABLED
        {
            uint32_t now = HAL_GetTick();

            if ((notify_bits & KEY_NOTIFY_KEY_LEFT) != 0 &&
                (now - last_left_ms) >= LEGACY_KEY_DEBOUNCE_MS)
            {
                last_left_ms = now;
                key_post(KEY_EVENT_ENCODER_CCW);
            }

            if ((notify_bits & KEY_NOTIFY_KEY_RIGHT) != 0 &&
                (now - last_right_ms) >= LEGACY_KEY_DEBOUNCE_MS)
            {
                last_right_ms = now;
                key_post(KEY_EVENT_ENCODER_CW);
            }
        }
#endif
    }
}
