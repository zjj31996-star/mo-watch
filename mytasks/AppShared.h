#ifndef APP_SHARED_H
#define APP_SHARED_H

/* 跨任务共享的数据类型与内核对象句柄.
 * 所有队列/定时器都在 Core/Src/freertos.c 的 MX_FREERTOS_Init 中创建一次. */

#include "FreeRTOS.h"
#include "queue.h"
#include "task.h"
#include "timers.h"

/* 旧外接键 PB10/PB11 在 M13 编码器改造后已不再使用.
 * 这两个引脚仍被 gpio.c 配置成上升沿 EXTI 输入, 闲置/悬空时边沿抖动
 * 会被当成按键, 导致菜单里蜂鸣器连响 —— 默认关闭它们的 EXTI 和事件映射.
 * 以后要把旧键接回来: 改成 1 即可. */
#define APP_LEGACY_KEYS_ENABLED  0

/* ---------- 按键事件 (ISR / KeyTask -> UITask) ---------- */
/* 队列元素是枚举整型, 无结构体填充, 不会携带栈上垃圾值 */
typedef enum
{
    KEY_EVENT_NONE = 0,
    KEY_EVENT_ENCODER_CW,     /* 编码器顺时针一格 */
    KEY_EVENT_ENCODER_CCW,    /* 编码器逆时针一格 */
    KEY_EVENT_ENCODER_PRESS,  /* 编码器轴按压 (PB1) */
    KEY_EVENT_K1_PRESS,       /* 板载 K1 (PB14) */
} KeyEvent_t;

/* ---------- 蜂鸣器音符 (UITask -> BuzzerTask) ---------- */
typedef struct
{
    uint16_t freq_hz;
    uint16_t duration_ms;
} BuzzerNote_t;

/* ---------- DHT11 数据 (SensorTask -> UITask) ----------
 * 长度 1 的队列, 用 xQueueOverwrite 做邮箱 */
typedef struct
{
    int8_t  temperature;
    int8_t  humidity;
    uint8_t valid;            /* 1 = 本次读数有效 */
} Dht11Data_t;

/* ---------- 内核对象句柄 (均由 freertos.c 创建) ---------- */
extern QueueHandle_t g_xQueueKeyEvent;   /* 长度 8, 元素 KeyEvent_t */
extern QueueHandle_t g_xQueueBuzzer;     /* 长度 4, 元素 BuzzerNote_t */
extern QueueHandle_t g_xQueueDht11;      /* 长度 1, 元素 Dht11Data_t (邮箱) */

extern TaskHandle_t xKeyTaskHandle;
extern TaskHandle_t xBuzzerTaskHandle;
extern TaskHandle_t xUITaskHandle;
extern TaskHandle_t xSensorTaskHandle;

/* 提示音开关: 0=有声(默认), 1=静音; 由设置页切换, Buzzer_Play 检查 */
extern uint8_t g_sound_muted;

extern TimerHandle_t g_Timer;            /* 1 s 周期: 主表盘走时 */
extern TimerHandle_t g_Clock_Timer;      /* 100 ms 周期: 时钟 App 秒表 */

#endif /* APP_SHARED_H */
