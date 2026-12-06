/* UITask: 全工程唯一的 UI 任务.
 *
 * 旧的 vTaskSuspend/vTaskResume 切页面方式已废除:
 * 只有一个任务持有 u8g2 并刷屏, 页面之间靠 PageState_t 状态机切换,
 * 不再出现多个任务各自 Setup 一个 u8g2 实例的情况.
 *
 * 当前接入:
 *   PAGE_TIME  主表盘 (秒/分 大数字 + 时 小数字, 1 s 定时器驱动走时)
 *   PAGE_MENU  App 菜单 (编码器滚动图标, 带逐像素滑动动画)
 * 其余子页面 (日历/手电/温湿度/时钟/设置) 第二步迁入, 菜单入口暂时只回一声提示音.
 */

#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "timers.h"
#include "main.h"

#include <stdbool.h>

#include "u8g2.h"
#include "Data.h"

#include "AppShared.h"
#include "BuzzerTask.h"
#include "UITask.h"

extern u8g2_t u8g2;   /* 定义在 Data.c, 全局唯一 */

/* ---------- 页面状态机 ---------- */
typedef enum
{
    PAGE_TIME = 0,
    PAGE_MENU,
    /* 第二步迁入: PAGE_CALENDAR / PAGE_FLASHLIGHT / PAGE_DHT11 / PAGE_CLOCK / PAGE_SETTING */
    PAGE_COUNT
} PageState_t;

/* ---------- 主表盘数据模型 (TimerCallBackFun 维护) ---------- */
static uint8_t s_sec_unit;
static uint8_t s_sec_decade;
static uint8_t s_min_unit;
static uint8_t s_min_decade;
static uint8_t s_hour_unit;
static uint8_t s_hour_decade;

/* ---------- 菜单页状态 ---------- */
#define MENU_ITEM_COUNT    5
#define MENU_ICON_W        30
#define MENU_ICON_H        30
#define MENU_SLOT_STEP     40    /* 图标横向间距 (px) */
#define MENU_CENTER_SLOT   2     /* 选中框所在的槽位号 */
#define MENU_SLOT_X0       (49 - MENU_CENTER_SLOT * MENU_SLOT_STEP)
#define MENU_ANIM_STEP     8     /* 每个动画节拍滑动像素 */
#define MENU_ANIM_TICK_MS  10
#define TIME_REFRESH_MS    250   /* 主表盘刷新周期 (与原 250ms 一致) */

static const char s_menu_label[MENU_ITEM_COUNT][10] =
{
    "cleder", "torch", "hum", "clock", "more"
};

static const uint8_t s_menu_dock_x[MENU_ITEM_COUNT] = { 45, 55, 65, 75, 85 };

static const uint8_t *const s_menu_icon[MENU_ITEM_COUNT] =
{
    cleder.data, torch.data, hum.data, clock.data, setting.data
};

static uint8_t s_menu_index = 2;          /* 当前选中项 (初始 "hum", 与原版一致) */
static int16_t s_menu_scroll;             /* 图标当前像素偏移 */
static int16_t s_menu_scroll_target;      /* 目标偏移 = (CENTER_SLOT - index) * STEP */
static bool    s_menu_animating;

/* ---------- 软件定时器回调 ---------- */

/* 1 s 周期: 主表盘走时. 修复原 hour_unit>5 的进位错误, 按 24 小时制进位 */
void TimerCallBackFun(TimerHandle_t xTimer)
{
    (void)xTimer;

    s_sec_unit++;
    if (s_sec_unit > 9)    { s_sec_unit = 0;    s_sec_decade++; }
    if (s_sec_decade > 5)  { s_sec_decade = 0;  s_min_unit++;    }
    if (s_min_unit > 9)    { s_min_unit = 0;    s_min_decade++;  }
    if (s_min_decade > 5)  { s_min_decade = 0;  s_hour_unit++;   }
    if (s_hour_unit > 9)   { s_hour_unit = 0;   s_hour_decade++; }
    /* 24:00 -> 00:00 */
    if (s_hour_decade >= 2 && s_hour_unit >= 4)
    {
        s_hour_decade = 0;
        s_hour_unit = 0;
    }
}

/* 100 ms 周期: 时钟 App 凑表用的 0.1s 计数 (页面第二步迁入, 逻辑同原版) */
static uint8_t s_clock_tick;
static uint8_t s_clock_real[4];   /* 分十位 / 分个位 / 秒十位 / 秒个位 */

void ClockTimerCallBackFun(TimerHandle_t xTimer)
{
    (void)xTimer;

    s_clock_tick++;
    if (s_clock_tick > 9)
    {
        s_clock_tick = 0;
        s_clock_real[3]++;
        if (s_clock_real[3] > 9)
        {
            s_clock_real[3] = 0;
            s_clock_real[2]++;
            if (s_clock_real[2] > 5)
            {
                s_clock_real[2] = 0;
                s_clock_real[1]++;
                if (s_clock_real[1] > 9)
                {
                    s_clock_real[1] = 0;
                    s_clock_real[0]++;
                }
            }
        }
    }
}

/* ---------- 主表盘页面 ---------- */
static void page_time_draw(void)
{
    u8g2_SetFont(&u8g2, u8g2_font_fur35_tf);

    u8g2_DrawXBMP(&u8g2, 0, 0, 23, 10, ShowPower);
    u8g2_DrawXBMP(&u8g2, 105, 0, 23, 10, ShowGame);

    /* 秒 (大数字) + 两个冒号点 */
    u8g2_DrawXBMP(&u8g2, 98, 15, 20, 40, BigNum[s_sec_unit]);
    u8g2_DrawXBMP(&u8g2, 71, 15, 20, 40, BigNum[s_sec_decade]);
    u8g2_DrawRBox(&u8g2, 62, 22, 4, 4, 1);
    u8g2_DrawRBox(&u8g2, 62, 39, 4, 4, 1);

    /* 分 (大数字) */
    u8g2_DrawXBMP(&u8g2, 35, 15, 20, 40, BigNum[s_min_unit]);
    u8g2_DrawXBMP(&u8g2, 8, 15, 20, 40, BigNum[s_min_decade]);

    /* 时 (小数字) */
    u8g2_DrawXBMP(&u8g2, 56, 2, 6, 8, Num_6x8[s_hour_decade]);
    u8g2_DrawXBMP(&u8g2, 66, 2, 6, 8, Num_6x8[s_hour_unit]);
}

/* ---------- 菜单页面 ---------- */
static void menu_set_index(int8_t new_index)
{
    s_menu_index = (uint8_t)new_index;
    s_menu_scroll_target =
        (int16_t)((MENU_CENTER_SLOT - (int16_t)s_menu_index) * MENU_SLOT_STEP);
    s_menu_animating = (s_menu_scroll != s_menu_scroll_target);
}

static void menu_reset_view(void)
{
    s_menu_scroll_target =
        (int16_t)((MENU_CENTER_SLOT - (int16_t)s_menu_index) * MENU_SLOT_STEP);
    s_menu_scroll = s_menu_scroll_target;
    s_menu_animating = false;
}

/* 推进一步滑动动画; 返回 false 表示已到位 */
static bool menu_anim_step(void)
{
    if (s_menu_scroll < s_menu_scroll_target)
    {
        s_menu_scroll += MENU_ANIM_STEP;
        if (s_menu_scroll > s_menu_scroll_target)
            s_menu_scroll = s_menu_scroll_target;
    }
    else if (s_menu_scroll > s_menu_scroll_target)
    {
        s_menu_scroll -= MENU_ANIM_STEP;
        if (s_menu_scroll < s_menu_scroll_target)
            s_menu_scroll = s_menu_scroll_target;
    }
    return (s_menu_scroll != s_menu_scroll_target);
}

/* 图标 y 随离选中槽的距离形成弧形: 距中心每远 4px 下沉 1px
 * (选中槽 x=49/y=17, 相邻 27, 最外 37; 动画滑动时连续变化) */
static uint8_t menu_icon_y_for_x(int16_t x)
{
    int16_t d = (x > 49) ? (int16_t)(x - 49) : (int16_t)(49 - x);

    if (d <= 40)
    {
        return (uint8_t)(17 + d / 4);
    }
    return (uint8_t)(27 + (d - 40) / 4);
}

static void page_menu_draw(void)
{
    u8g2_SetFont(&u8g2, u8g2_font_t0_11_tf);

    u8g2_DrawXBMP(&u8g2, 0, 0, 23, 10, LeftMove);
    u8g2_DrawXBMP(&u8g2, 104, 0, 23, 10, RightMove);
    u8g2_DrawStr(&u8g2, 53, 10, s_menu_label[s_menu_index]);

    for (uint8_t i = 0; i < MENU_ITEM_COUNT; i++)
    {
        int16_t x = (int16_t)MENU_SLOT_X0 + (int16_t)i * MENU_SLOT_STEP + s_menu_scroll;
        uint8_t y = menu_icon_y_for_x(x);
        u8g2_DrawXBMP(&u8g2, x, y, MENU_ICON_W, MENU_ICON_H, s_menu_icon[i]);
    }

    /* 底部导航点 + 选中框 (绘制顺序同原版) */
    u8g2_DrawDisc(&u8g2, s_menu_dock_x[s_menu_index], 58, 3, U8G2_DRAW_ALL);
    for (uint8_t i = 0; i < MENU_ITEM_COUNT; i++)
    {
        u8g2_DrawCircle(&u8g2, s_menu_dock_x[i], 58, 3, U8G2_DRAW_ALL);
    }
    u8g2_DrawFrame(&u8g2, 49, 16, 32, 32);
}

/* ---------- 事件分发 (按页面翻译按键语义) ---------- */

/* 切页时丢弃积压的旧事件, 避免上一页面的按键在新页面里回放 */
static void key_flush_pending(void)
{
    KeyEvent_t evt;

    while (xQueueReceive(g_xQueueKeyEvent, &evt, 0) == pdPASS)
    {
    }
}

static void ui_handle_event(KeyEvent_t evt, PageState_t *page)
{
    switch (*page)
    {
    case PAGE_TIME:
        /* K1: 进入菜单 */
        if (evt == KEY_EVENT_K1_PRESS)
        {
            Buzzer_Play(2500, 100);
            key_flush_pending();
            menu_reset_view();
            *page = PAGE_MENU;
        }
        break;

    case PAGE_MENU:
        switch (evt)
        {
        case KEY_EVENT_ENCODER_CW:      /* 顺时针: 上一项 */
            if (s_menu_index > 0)
            {
                menu_set_index((int8_t)(s_menu_index - 1));
            }
            /* 转动不响提示音: 声音会让蜂鸣器震动, 可能与编码器机械抖动
             * 形成"响 -> 误触发 -> 再响"的正反馈; 界面本身已有视觉反馈 */
            break;

        case KEY_EVENT_ENCODER_CCW:     /* 逆时针: 下一项 */
            if (s_menu_index < MENU_ITEM_COUNT - 1)
            {
                menu_set_index((int8_t)(s_menu_index + 1));
            }
            break;

        case KEY_EVENT_K1_PRESS:        /* K1: 退回表盘 */
            Buzzer_Play(2000, 100);
            key_flush_pending();
            *page = PAGE_TIME;
            break;

        case KEY_EVENT_ENCODER_PRESS:   /* 编码器按压: 进入所选 App */
            Buzzer_Play(2000, 100);
            /* 第二步: 按 s_menu_index 切换到 PAGE_CALENDAR 等子页面 */
            break;

        default:
            break;
        }
        break;

    default:
        break;
    }
}

/* ---------- 任务主体 ---------- */
void UITask(void *argument)
{
    (void)argument;

    PageState_t page = PAGE_TIME;

    u8g2_config();   /* Data.c: ssd1306 I2C 初始化 + 清屏, 全工程只在这里做一次 */

    /* 上电立即画一帧, 不用等第一个接收超时 */
    u8g2_ClearBuffer(&u8g2);
    page_time_draw();
    u8g2_SendBuffer(&u8g2);

    for (;;)
    {
        TickType_t wait = portMAX_DELAY;

        if (page == PAGE_MENU && s_menu_animating)
        {
            wait = pdMS_TO_TICKS(MENU_ANIM_TICK_MS);
        }
        else if (page == PAGE_TIME)
        {
            wait = pdMS_TO_TICKS(TIME_REFRESH_MS);
        }

        KeyEvent_t evt;
        if (xQueueReceive(g_xQueueKeyEvent, &evt, wait) == pdPASS)
        {
            ui_handle_event(evt, &page);
        }

        if (page == PAGE_MENU && s_menu_animating)
        {
            s_menu_animating = menu_anim_step();
        }

        u8g2_ClearBuffer(&u8g2);
        switch (page)
        {
        case PAGE_TIME: page_time_draw(); break;
        case PAGE_MENU: page_menu_draw(); break;
        default: break;
        }
        u8g2_SendBuffer(&u8g2);
    }
}
