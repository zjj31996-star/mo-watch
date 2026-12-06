#ifndef KEY_TASK_H
#define KEY_TASK_H

#include "FreeRTOS.h"
#include "task.h"

/* 通知位: HAL_GPIO_EXTI_Callback -> KeyTask (物理按键走通知, 编码器转动脉冲走队列) */
#define KEY_NOTIFY_K1         (1UL << 0)   /* PB14 板载 K1, 下降沿=按下 */
#define KEY_NOTIFY_ENC_PRESS  (1UL << 1)   /* PB1 编码器轴按压, 上升沿=松开 */
#define KEY_NOTIFY_KEY_LEFT   (1UL << 2)   /* PB10 旧左键 (默认关闭, 见 APP_LEGACY_KEYS_ENABLED) */
#define KEY_NOTIFY_KEY_RIGHT  (1UL << 3)   /* PB11 旧右键 (默认关闭, 见 APP_LEGACY_KEYS_ENABLED) */

void KeyTask(void *argument);

#endif /* KEY_TASK_H */
