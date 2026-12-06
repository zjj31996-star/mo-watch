#ifndef UI_TASK_H
#define UI_TASK_H

#include "FreeRTOS.h"
#include "timers.h"

/* 唯一的 UI 任务: 初始化 u8g2, 消费按键事件, 按页面状态机刷屏 */
void UITask(void *argument);

/* 软件定时器回调 (定时器本体在 freertos.c 的 MX_FREERTOS_Init 中创建) */
void TimerCallBackFun(TimerHandle_t xTimer);       /* 1 s 周期: 主表盘走时 */
void ClockTimerCallBackFun(TimerHandle_t xTimer);  /* 100 ms 周期: 时钟 App 秒表 */

#endif /* UI_TASK_H */
