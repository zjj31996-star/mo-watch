/* UITask: 全工程唯一的 UI 任务.
 *
 * 页面用 PageState_t 状态机切换, 只有一个任务持有 u8g2 并刷屏,
 * 没有 vTaskSuspend/vTaskResume, 也没有第二个 u8g2 实例.
 *
 * 页面一览:
 *   PAGE_TIME       主表盘   (1 s 软件定时器驱动走时, K1 进菜单)
 *   PAGE_MENU       App 菜单 (编码器滚动图标, 编码器按压进入, K1 回表盘)
 *   PAGE_CALENDAR   日历     (2024 年月历, 转动翻月, 按压返回)
 *   PAGE_FLASHLIGHT 手电筒   (K1 切换白屏/图标, 按压返回)
 *   PAGE_DHT11      温湿度   (SensorTask 2s 采样, 邮箱 xQueuePeek 非阻塞读)
 *   PAGE_CLOCK      秒表时钟 (g_Clock_Timer 100ms 动态启停, 倒计时到点长鸣)
 *   PAGE_SETTING    设置     (K1 切换提示音开关, 按压返回)
 *
 * 所有子页面: 板载 K1 = 确认/操作, 编码器按压 = 返回菜单 (与原 exdata 一致).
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
    PAGE_CALENDAR,
    PAGE_FLASHLIGHT,
    PAGE_DHT11,
    PAGE_CLOCK,
    PAGE_SETTING,
    PAGE_COUNT
} PageState_t;

/* ======================================================================
 * 主表盘: 时间模型
 * TimerCallBackFun 运行在"定时器服务任务"(优先级高于 UI), 会随时改写时间.
 * UI 侧读之前先在临界区里拷贝一份快照, 避免读到进位中的撕裂值.
 * ====================================================================== */
typedef struct
{
    uint8_t sec_unit;
    uint8_t sec_decade;
    uint8_t min_unit;
    uint8_t min_decade;
    uint8_t hour_unit;
    uint8_t hour_decade;
} TimeDigits_t;

static TimeDigits_t s_time;

/* 1 s 周期: 主表盘走时 (24 小时制) */
void TimerCallBackFun(TimerHandle_t xTimer)
{
    (void)xTimer;

    s_time.sec_unit++;
    if (s_time.sec_unit > 9)   { s_time.sec_unit = 0;   s_time.sec_decade++; }
    if (s_time.sec_decade > 5) { s_time.sec_decade = 0; s_time.min_unit++;    }
    if (s_time.min_unit > 9)   { s_time.min_unit = 0;   s_time.min_decade++;  }
    if (s_time.min_decade > 5) { s_time.min_decade = 0; s_time.hour_unit++;   }
    if (s_time.hour_unit > 9)  { s_time.hour_unit = 0;  s_time.hour_decade++; }
    /* 24:00 -> 00:00 */
    if (s_time.hour_decade >= 2 && s_time.hour_unit >= 4)
    {
        s_time.hour_decade = 0;
        s_time.hour_unit = 0;
    }
}

static void page_time_draw(void)
{
    TimeDigits_t t;

    taskENTER_CRITICAL();
    t = s_time;
    taskEXIT_CRITICAL();

    u8g2_SetFont(&u8g2, u8g2_font_fur35_tf);

    u8g2_DrawXBMP(&u8g2, 0, 0, 23, 10, ShowPower);
    u8g2_DrawXBMP(&u8g2, 105, 0, 23, 10, ShowGame);

    /* 秒 (大数字) + 两个冒号点 */
    u8g2_DrawXBMP(&u8g2, 98, 15, 20, 40, BigNum[t.sec_unit]);
    u8g2_DrawXBMP(&u8g2, 71, 15, 20, 40, BigNum[t.sec_decade]);
    u8g2_DrawRBox(&u8g2, 62, 22, 4, 4, 1);
    u8g2_DrawRBox(&u8g2, 62, 39, 4, 4, 1);

    /* 分 (大数字) */
    u8g2_DrawXBMP(&u8g2, 35, 15, 20, 40, BigNum[t.min_unit]);
    u8g2_DrawXBMP(&u8g2, 8, 15, 20, 40, BigNum[t.min_decade]);

    /* 时 (小数字) */
    u8g2_DrawXBMP(&u8g2, 56, 2, 6, 8, Num_6x8[t.hour_decade]);
    u8g2_DrawXBMP(&u8g2, 66, 2, 6, 8, Num_6x8[t.hour_unit]);
}

/* ======================================================================
 * 菜单页
 * ====================================================================== */
#define MENU_ITEM_COUNT    5
#define MENU_ICON_W        30
#define MENU_ICON_H        30
#define MENU_SLOT_STEP     40    /* 图标横向间距 (px) */
#define MENU_CENTER_SLOT   2     /* 选中框所在的槽位号 */
#define MENU_SLOT_X0       (49 - MENU_CENTER_SLOT * MENU_SLOT_STEP)
#define MENU_ANIM_STEP     8     /* 每个动画节拍滑动像素 */
#define MENU_ANIM_TICK_MS  10
#define TIME_REFRESH_MS    250   /* 主表盘刷新周期 */
#define DHT_REFRESH_MS     500   /* 温湿度页轮询邮箱周期 */
#define CLOCK_REFRESH_MS   100   /* 秒表运行时刷新周期 (对齐 0.1s 位) */
#define ANIM_TICK_MS       10    /* 通用动画节拍 */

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

/* 图标 y 随离选中槽的距离形成弧形: 距中心每远 4px 下沉 1px */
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

/* ======================================================================
 * 日历页 (2024 年月历, 转动翻月)
 * 算法移植自原 ShowCalendar.c, 修正了原文件里靠未初始化变量兜底的写法.
 * ====================================================================== */
static uint8_t s_cal_month = 1;   /* 1..12 */
static uint8_t s_cal_line  = 0;   /* 0..11, 右下角日期 = line + 1 */

static const char s_cal_month_day[32][3] =
{
    "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11",
    "12", "13", "14", "15", "16", "17", "18", "19", "20", "21", "22", "23",
    "24", "25", "26", "27", "28", "29", "30", "31"
};

static const char s_cal_week_header[7][3] =
{
    "Su", "Mo", "Tu", "We", "Th", "Fr", "Sa"
};

static const uint8_t s_cal_week_x[7] = { 0, 17, 34, 51, 68, 85, 102 };
static const uint8_t s_cal_week_y[6] = { 17, 26, 35, 44, 53, 62 };
static const uint8_t s_cal_line_y[12] = { 0, 11, 22, 33, 44, 55, 66, 77, 88, 99, 110, 121 };

static int cal_is_leap(int year)
{
    return (year % 400 == 0 || (year % 4 == 0 && year % 100 != 0)) ? 1 : 0;
}

/* 某年 1 月 1 日是星期几 (0=Su), 与原版 judge_week 相同算法 */
static int cal_week_of_year_start(int year)
{
    int sum = 0;

    if (year == 1)
    {
        return 1;
    }

    for (int i = 1; i < year; i++)
    {
        sum += cal_is_leap(i) ? 366 : 365;
    }
    return (sum + 1) % 7;
}

/* 2024 是闰年, 用闰年天数表 */
static int cal_days_in_month(int month)
{
    static const uint8_t days[12] = { 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

    return days[(month - 1) % 12];
}

static void page_calendar_draw(void)
{
    u8g2_SetFont(&u8g2, u8g2_font_spleen5x8_mf);

    for (uint8_t i = 0; i < 7; i++)
    {
        u8g2_DrawStr(&u8g2, s_cal_week_x[i], 8, s_cal_week_header[i]);
    }

    uint32_t month_days = (uint32_t)cal_days_in_month(s_cal_month);
    uint32_t wee = (uint32_t)cal_week_of_year_start(2024);

    for (int m = 1; m < s_cal_month; m++)
    {
        wee = (wee + (uint32_t)cal_days_in_month(m)) % 7;
    }

    uint32_t w  = wee;
    uint32_t w0 = wee;
    uint8_t  row = 0;

    /* 绘制当月日期 */
    for (uint32_t k = 1; k <= month_days; k++)
    {
        uint32_t col = w % 7;
        w++;
        if (k <= (7U - w0))
        {
            row = 0;
        }
        else if (col == 0)
        {
            row++;
        }
        u8g2_DrawStr(&u8g2, s_cal_week_x[col], s_cal_week_y[row], s_cal_month_day[k]);
    }

    u8g2_DrawLine(&u8g2, 115, 0, 115, 62);
    u8g2_DrawStr(&u8g2, 117, 32, s_cal_month_day[s_cal_line + 1]);
    u8g2_DrawHLine(&u8g2, s_cal_line_y[s_cal_line], 63, 11);
}

/* ======================================================================
 * 手电筒页 (K1 切换白屏/图标)
 * ====================================================================== */
static bool s_torch_white;

static void page_flashlight_draw(void)
{
    if (s_torch_white)
    {
        u8g2_DrawBox(&u8g2, 0, 0, 128, 64);
    }
    else
    {
        u8g2_DrawXBMP(&u8g2, 48, 16, 30, 30, light);
    }
}

/* ======================================================================
 * 温湿度页 (SensorTask 邮箱 + xQueuePeek 非阻塞读)
 * ====================================================================== */
static void page_dht_draw(void)
{
    Dht11Data_t d;

    u8g2_SetFont(&u8g2, u8g2_font_wqy16_t_chinese1);

    u8g2_DrawStr(&u8g2, 15, 15, "temp");
    u8g2_DrawStr(&u8g2, 85, 15, "Hum");

    /* 非阻塞看一眼最新读数; 没有新数据就画上一次的, 不会拖慢 UI */
    if (xQueuePeek(g_xQueueDht11, &d, 0) != pdPASS || !d.valid)
    {
        u8g2_DrawStr(&u8g2, 36, 48, "err");
        return;
    }

    uint8_t t10 = (uint8_t)((uint8_t)d.temperature / 10U);
    uint8_t t01 = (uint8_t)((uint8_t)d.temperature % 10U);
    uint8_t h10 = (uint8_t)((uint8_t)d.humidity / 10U);
    uint8_t h01 = (uint8_t)((uint8_t)d.humidity % 10U);

    u8g2_DrawXBMP(&u8g2, 10, 20, 20, 40, BigNum[t10]);
    u8g2_DrawXBMP(&u8g2, 35, 20, 20, 40, BigNum[t01]);
    u8g2_DrawXBMP(&u8g2, 75, 20, 20, 40, BigNum[h10]);
    u8g2_DrawXBMP(&u8g2, 100, 20, 20, 40, BigNum[h01]);
}

/* ======================================================================
 * 秒表时钟页 (g_Clock_Timer 100ms 动态启停)
 *   Set: 行 = 用户设定值, Ret: 行 = 运行值; '>' 位按 K1 启动.
 *   定时器回调 (定时器服务任务) 写 tick/real, UI 侧临界区快照读取.
 * ====================================================================== */
static uint8_t s_clock_tick;        /* 0.1s 计数 0..9 */
static uint8_t s_clock_real[4];     /* 运行值: 分十/分个/秒十/秒个 */
static uint8_t s_clock_set[4];      /* 设定值 (UI 任务写) */
static uint8_t s_clock_sel;         /* 选位 0..3=数字, 4='>' 启动 */
static bool    s_clock_running;

/* 100 ms 周期: 秒表计数 */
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

static void clock_snapshot(uint8_t *tick, uint8_t real[4])
{
    taskENTER_CRITICAL();
    *tick    = s_clock_tick;
    real[0]  = s_clock_real[0];
    real[1]  = s_clock_real[1];
    real[2]  = s_clock_real[2];
    real[3]  = s_clock_real[3];
    taskEXIT_CRITICAL();
}

static void clock_start(void)
{
    /* 从 0 开始计时, 保证每次启动都能跑到设定值 */
    taskENTER_CRITICAL();
    s_clock_tick    = 0;
    s_clock_real[0] = 0;
    s_clock_real[1] = 0;
    s_clock_real[2] = 0;
    s_clock_real[3] = 0;
    taskEXIT_CRITICAL();

    if (g_Clock_Timer != NULL)
    {
        xTimerStart(g_Clock_Timer, 0);
    }
    s_clock_running = true;
}

static void clock_stop(void)
{
    if (g_Clock_Timer != NULL)
    {
        xTimerStop(g_Clock_Timer, 0);
    }
    s_clock_running = false;
}

/* 运行中轮询: 到达设定值就停表并长鸣 */
static void clock_poll(void)
{
    uint8_t tick;
    uint8_t real[4];

    if (!s_clock_running)
    {
        return;
    }

    clock_snapshot(&tick, real);

    if (real[0] == s_clock_set[0] && real[1] == s_clock_set[1] &&
        real[2] == s_clock_set[2] && real[3] == s_clock_set[3])
    {
        clock_stop();
        Buzzer_Play(2500, 1000);
    }
}

static const uint8_t s_clock_num_x[6]  = { 1, 9, 25, 33, 41, 17 };
static const uint8_t s_clock_num_y[2]  = { 22, 52 };
static const uint8_t s_clock_sel_x[5]  = { 1, 9, 25, 33, 41 };
#define CLOCK_NUM_W 6
#define CLOCK_NUM_H 8

static void page_clock_draw(void)
{
    uint8_t tick;
    uint8_t real[4];

    clock_snapshot(&tick, real);

    u8g2_SetFont(&u8g2, u8g2_font_wqy16_t_chinese1);

    u8g2_uint_t len1 = u8g2_DrawStr(&u8g2, 0, 30, "Set:");
    u8g2_uint_t len2 = u8g2_DrawStr(&u8g2, 0, 60, "Ret:");

    /* Set: 行 = 设定值; Ret: 行 = 运行值 */
    for (uint8_t i = 0; i < 4; i++)
    {
        u8g2_DrawXBMP(&u8g2, len1 + s_clock_num_x[i], s_clock_num_y[0], CLOCK_NUM_W, CLOCK_NUM_H,
                      Num_6x8[s_clock_set[i]]);
        u8g2_DrawXBMP(&u8g2, len2 + s_clock_num_x[i], s_clock_num_y[1], CLOCK_NUM_W, CLOCK_NUM_H,
                      Num_6x8[real[i]]);
    }
    u8g2_DrawXBMP(&u8g2, len1 + s_clock_num_x[5], s_clock_num_y[0], CLOCK_NUM_W, CLOCK_NUM_H, Num_6x8[10]); /* ':' */
    u8g2_DrawXBMP(&u8g2, len1 + s_clock_num_x[4], s_clock_num_y[0], CLOCK_NUM_W, CLOCK_NUM_H, Num_6x8[11]); /* '>' */
    u8g2_DrawXBMP(&u8g2, len2 + s_clock_num_x[5], s_clock_num_y[1], CLOCK_NUM_W, CLOCK_NUM_H, Num_6x8[10]); /* ':' */

    /* 秒表圆环 + 0.1s 大数字 */
    u8g2_DrawCircle(&u8g2, 104, 31, 22, U8G2_DRAW_ALL);
    u8g2_DrawCircle(&u8g2, 104, 31, 23, U8G2_DRAW_ALL);
    u8g2_DrawDisc(&u8g2, 104, 31, 1, U8G2_DRAW_ALL);
    u8g2_DrawXBMP(&u8g2, 94, 12, 20, 40, BigNum[tick]);

    /* 当前选位框 */
    u8g2_DrawFrame(&u8g2, len1 + s_clock_sel_x[s_clock_sel] - 1, s_clock_num_y[0] - 2,
                   CLOCK_NUM_W + 2, CLOCK_NUM_H + 3);
}

/* ======================================================================
 * 设置页 (K1 切换提示音开关; 原工程的 power_button)
 * ====================================================================== */
static const char s_set_label[5][10] = { "<<<", "record", "Sound", "Power", "About" };
static const uint8_t s_set_row_y[5]  = { 11, 23, 36, 49, 62 };

static const int16_t s_set_frame_y_tab[5] = { 0, 13, 25, 38, 51 };
static const int16_t s_set_frame_w_tab[5] = { 24, 44, 37, 37, 37 };

static uint8_t s_set_index;
static int16_t s_set_frame_y;
static int16_t s_set_frame_w = 24;
static bool    s_set_animating;

static void setting_set_index(uint8_t idx)
{
    s_set_index = idx;
    s_set_animating = true;
}

static void setting_reset_view(void)
{
    s_set_frame_y = s_set_frame_y_tab[s_set_index];
    s_set_frame_w = s_set_frame_w_tab[s_set_index];
    s_set_animating = false;
}

static bool setting_anim_step(void)
{
    int16_t ty = s_set_frame_y_tab[s_set_index];
    int16_t tw = s_set_frame_w_tab[s_set_index];

    if (s_set_frame_y < ty)
    {
        s_set_frame_y += 2;
        if (s_set_frame_y > ty) s_set_frame_y = ty;
    }
    else if (s_set_frame_y > ty)
    {
        s_set_frame_y -= 2;
        if (s_set_frame_y < ty) s_set_frame_y = ty;
    }

    if (s_set_frame_w < tw)
    {
        s_set_frame_w += 2;
        if (s_set_frame_w > tw) s_set_frame_w = tw;
    }
    else if (s_set_frame_w > tw)
    {
        s_set_frame_w -= 2;
        if (s_set_frame_w < tw) s_set_frame_w = tw;
    }

    return (s_set_frame_y != ty) || (s_set_frame_w != tw);
}

static void setting_draw_switch(uint8_t muted)
{
    u8g2_DrawHLine(&u8g2, 70, 22, 40);
    u8g2_DrawHLine(&u8g2, 70, 40, 40);

    if (muted == 0)
    {
        u8g2_DrawDisc(&u8g2, 70, 31, 9, U8G2_DRAW_ALL);
        u8g2_DrawStr(&u8g2, 100, 34, "on");
        u8g2_DrawCircle(&u8g2, 110, 31, 9, U8G2_DRAW_UPPER_RIGHT | U8G2_DRAW_LOWER_RIGHT);
    }
    else
    {
        u8g2_DrawDisc(&u8g2, 110, 31, 9, U8G2_DRAW_ALL);
        u8g2_DrawStr(&u8g2, 69, 36, "off");
        u8g2_DrawCircle(&u8g2, 70, 31, 9, U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_LOWER_LEFT);
    }
}

static void page_setting_draw(void)
{
    u8g2_SetFont(&u8g2, u8g2_font_7x13_mf);

    for (uint8_t i = 0; i < 5; i++)
    {
        u8g2_DrawStr(&u8g2, 1, s_set_row_y[i], s_set_label[i]);
    }

    /* 右侧内容区 (按当前选中行, 内容同原版) */
    switch (s_set_index)
    {
    case 0:
        u8g2_DrawStr(&u8g2, 64, 25, "@moyiji");
        u8g2_DrawStr(&u8g2, 61, 50, "2021/05/27");
        break;

    case 1:
    case 2:
    case 3:
        setting_draw_switch(g_sound_muted);
        break;

    case 4:
        u8g2_DrawStr(&u8g2, 55, 13, "thank you");
        u8g2_DrawStr(&u8g2, 55, 27, "following");
        u8g2_DrawStr(&u8g2, 55, 41, "my project");
        u8g2_DrawStr(&u8g2, 55, 55, "@moyiji");
        break;

    default:
        break;
    }

    /* 选中框 + 右侧滚动条 (绘制顺序同原版) */
    u8g2_DrawFrame(&u8g2, 0, s_set_frame_y, s_set_frame_w, 13);
    u8g2_DrawBox(&u8g2, 48, s_set_frame_y, 5, 12);
    u8g2_DrawFrame(&u8g2, 48, 0, 5, 63);
}

/* ======================================================================
 * 事件分发 (按页面翻译按键语义)
 * ====================================================================== */

/* 切页时丢弃积压的旧事件, 避免上一页面的按键在新页面里回放 */
static void key_flush_pending(void)
{
    KeyEvent_t evt;

    while (xQueueReceive(g_xQueueKeyEvent, &evt, 0) == pdPASS)
    {
    }
}

/* 返回菜单的统一处理 */
static void ui_back_to_menu(PageState_t *page)
{
    Buzzer_Play(2500, 100);
    key_flush_pending();
    menu_reset_view();
    *page = PAGE_MENU;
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
        case KEY_EVENT_ENCODER_CW:
            if (s_menu_index > 0)
            {
                menu_set_index((int8_t)(s_menu_index - 1));
            }
            /* 转动不响提示音: 避免蜂鸣器振动与编码器机械抖动形成反馈 */
            break;

        case KEY_EVENT_ENCODER_CCW:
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
            key_flush_pending();
            switch (s_menu_index)
            {
            case 0: *page = PAGE_CALENDAR;   break;
            case 1: *page = PAGE_FLASHLIGHT; break;
            case 2: *page = PAGE_DHT11;      break;
            case 3: *page = PAGE_CLOCK;      break;
            case 4: setting_reset_view();
                    *page = PAGE_SETTING;    break;
            default: break;
            }
            break;

        default:
            break;
        }
        break;

    case PAGE_CALENDAR:
        switch (evt)
        {
        case KEY_EVENT_ENCODER_CW:      /* 顺时针: 下一个月 */
            s_cal_month = (s_cal_month % 12) + 1;
            s_cal_line = (s_cal_line + 1) % 12;
            break;

        case KEY_EVENT_ENCODER_CCW:     /* 逆时针: 上一个月 */
            s_cal_month = (s_cal_month == 1) ? 12 : (s_cal_month - 1);
            s_cal_line = (s_cal_line == 0) ? 11 : (s_cal_line - 1);
            break;

        case KEY_EVENT_ENCODER_PRESS:
            ui_back_to_menu(page);
            break;

        default:
            break;
        }
        break;

    case PAGE_FLASHLIGHT:
        if (evt == KEY_EVENT_K1_PRESS)
        {
            Buzzer_Play(2500, 100);
            s_torch_white = !s_torch_white;
        }
        else if (evt == KEY_EVENT_ENCODER_PRESS)
        {
            ui_back_to_menu(page);
        }
        break;

    case PAGE_DHT11:
        if (evt == KEY_EVENT_ENCODER_PRESS)
        {
            ui_back_to_menu(page);
        }
        break;

    case PAGE_CLOCK:
        switch (evt)
        {
        case KEY_EVENT_ENCODER_CW:      /* 选位右移 */
            s_clock_sel = (uint8_t)((s_clock_sel + 1) % 5);
            break;

        case KEY_EVENT_ENCODER_CCW:     /* 选位左移 */
            s_clock_sel = (uint8_t)((s_clock_sel + 4) % 5);
            break;

        case KEY_EVENT_K1_PRESS:
            Buzzer_Play(2500, 100);
            if (s_clock_sel == 4)
            {
                clock_start();          /* '>' 位: 启动秒表 */
            }
            else
            {
                s_clock_set[s_clock_sel] = (uint8_t)((s_clock_set[s_clock_sel] + 1) % 10);
            }
            break;

        case KEY_EVENT_ENCODER_PRESS:
            clock_stop();
            ui_back_to_menu(page);
            break;

        default:
            break;
        }
        break;

    case PAGE_SETTING:
        switch (evt)
        {
        case KEY_EVENT_ENCODER_CW:
            if (s_set_index < 4)
            {
                setting_set_index((uint8_t)(s_set_index + 1));
            }
            break;

        case KEY_EVENT_ENCODER_CCW:
            if (s_set_index > 0)
            {
                setting_set_index((uint8_t)(s_set_index - 1));
            }
            break;

        case KEY_EVENT_K1_PRESS:        /* 切换提示音开关 */
            Buzzer_Play(2500, 100);     /* 先按当前开关状态响一声, 再切换 */
            g_sound_muted = (uint8_t)!g_sound_muted;
            break;

        case KEY_EVENT_ENCODER_PRESS:
            ui_back_to_menu(page);
            break;

        default:
            break;
        }
        break;

    default:
        break;
    }
}

/* ---------- 各页面的接收超时 ---------- */
static TickType_t ui_next_wait(PageState_t page)
{
    switch (page)
    {
    case PAGE_TIME:
        return pdMS_TO_TICKS(TIME_REFRESH_MS);

    case PAGE_MENU:
        return s_menu_animating ? pdMS_TO_TICKS(MENU_ANIM_TICK_MS) : portMAX_DELAY;

    case PAGE_DHT11:
        return pdMS_TO_TICKS(DHT_REFRESH_MS);

    case PAGE_CLOCK:
        return s_clock_running ? pdMS_TO_TICKS(CLOCK_REFRESH_MS) : portMAX_DELAY;

    case PAGE_SETTING:
        return s_set_animating ? pdMS_TO_TICKS(ANIM_TICK_MS) : portMAX_DELAY;

    default:
        return portMAX_DELAY;
    }
}

/* ---------- 任务主体 ---------- */
static void ui_draw_page(PageState_t page)
{
    switch (page)
    {
    case PAGE_TIME:       page_time_draw();       break;
    case PAGE_MENU:       page_menu_draw();       break;
    case PAGE_CALENDAR:   page_calendar_draw();   break;
    case PAGE_FLASHLIGHT: page_flashlight_draw(); break;
    case PAGE_DHT11:      page_dht_draw();        break;
    case PAGE_CLOCK:      page_clock_draw();      break;
    case PAGE_SETTING:    page_setting_draw();    break;
    default: break;
    }
}

void UITask(void *argument)
{
    (void)argument;

    PageState_t  page = PAGE_TIME;
    PageState_t  drawn_page = PAGE_COUNT;     /* 上次画的是哪一页 */
    Dht11Data_t  dht_drawn = { 0, 0, 0 };     /* 上次画的温湿度帧 */

    u8g2_config();   /* Data.c: ssd1306 I2C 初始化 + 清屏, 全工程只在这里做一次 */

    /* 上电立即画一帧, 不用等第一个接收超时 */
    u8g2_ClearBuffer(&u8g2);
    page_time_draw();
    u8g2_SendBuffer(&u8g2);
    drawn_page = PAGE_TIME;

    for (;;)
    {
        KeyEvent_t evt;

        if (xQueueReceive(g_xQueueKeyEvent, &evt, ui_next_wait(page)) == pdPASS)
        {
            ui_handle_event(evt, &page);
        }

        /* 页面内周期性动作 */
        if (page == PAGE_MENU && s_menu_animating)
        {
            s_menu_animating = menu_anim_step();
        }
        if (page == PAGE_SETTING && s_set_animating)
        {
            s_set_animating = setting_anim_step();
        }
        if (page == PAGE_CLOCK)
        {
            clock_poll();
        }

        /* 温湿度页: 抓的是 2s 一变的慢数据, 没变化就不刷屏——
         * 既省 I2C, 也避免长时间占用总线拖到 SensorTask 的位时序 */
        bool need_redraw = true;
        if (page == PAGE_DHT11 && drawn_page == PAGE_DHT11)
        {
            Dht11Data_t d;

            if (xQueuePeek(g_xQueueDht11, &d, 0) == pdPASS)
            {
                need_redraw = (d.valid != dht_drawn.valid) ||
                              (d.temperature != dht_drawn.temperature) ||
                              (d.humidity != dht_drawn.humidity);
                dht_drawn = d;
            }
        }

        if (need_redraw)
        {
            u8g2_ClearBuffer(&u8g2);
            ui_draw_page(page);
            u8g2_SendBuffer(&u8g2);
            drawn_page = page;

            if (page == PAGE_DHT11)
            {
                (void)xQueuePeek(g_xQueueDht11, &dht_drawn, 0);
            }
        }
    }
}
