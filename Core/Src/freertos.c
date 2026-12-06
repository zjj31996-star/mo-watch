/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * File Name          : freertos.c
  * Description        : Code for freertos applications
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2024 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */

/* Includes ------------------------------------------------------------------*/
#include "FreeRTOS.h"
#include "task.h"
#include "main.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "queue.h"
#include "timers.h"
#include "gpio.h"

#include "AppShared.h"
#include "KeyTask.h"
#include "BuzzerTask.h"
#include "UITask.h"
#include "SensorTask.h"
/* USER CODE END Includes */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* 任务栈大小, 单位 word (4 字节).
 * FreeRTOSConfig.h 中 configTOTAL_HEAP_SIZE 只有 8192 字节 (heap_4),
 * 实测内核结构体: TCB=84B Queue=72B Timer=44B, 空闲/定时器任务约 1.6KB:
 *   KeyTask    640 B : 只做消抖和入队
 *   BuzzerTask 512 B : 只操作 PWM
 *   UITask    1536 B : u8g2 绘制 + 字库解码
 *   SensorTask 640 B : DHT11 位操作 + 邮箱覆写
 * 合计约 5.9KB, 堆还剩约 2.2KB 余量. */
#define KEY_TASK_STACK_WORDS     160
#define BUZZER_TASK_STACK_WORDS  128
#define UI_TASK_STACK_WORDS      384
#define SENSOR_TASK_STACK_WORDS  160

/* 任务优先级: 按键响应最高, UI 次之, 蜂鸣器再次, 传感器采集最低 */
#define KEY_TASK_PRIORITY        4
#define UI_TASK_PRIORITY         3
#define BUZZER_TASK_PRIORITY     2
#define SENSOR_TASK_PRIORITY     1

/* 队列长度 */
#define KEY_EVENT_QUEUE_LEN      8
#define BUZZER_QUEUE_LEN         4

/* USER CODE END PD */

/* Private variables ---------------------------------------------------------*/
/* USER CODE BEGIN Variables */

/* ---------- 内核对象 (全工程唯一创建点: MX_FREERTOS_Init) ---------- */
QueueHandle_t g_xQueueKeyEvent = NULL;
QueueHandle_t g_xQueueBuzzer   = NULL;
QueueHandle_t g_xQueueDht11    = NULL;

TaskHandle_t xKeyTaskHandle    = NULL;
TaskHandle_t xBuzzerTaskHandle = NULL;
TaskHandle_t xUITaskHandle     = NULL;
TaskHandle_t xSensorTaskHandle = NULL;

TimerHandle_t g_Timer       = NULL;
TimerHandle_t g_Clock_Timer = NULL;

/* ---------- 旋转编码器 M13: S1(A相)=PB12  S2(B相)=PB0  按压=PB1 ---------- */
static uint8_t s_enc_prev = 0;   /* 上一次的 (S1<<1)|S2 */
static int8_t  s_enc_acc  = 0;   /* 累加器, 满 +-4 算一格 */

/* 正交解码状态表: index = (prev << 2) | cur, cur = (S1 << 1) | S2
 * 非法跳变(丢步/抖动)返回 0, 不会误计 */
static const int8_t s_enc_qtable[16] = {
     0, -1,  1,  0,
     1,  0,  0, -1,
    -1,  0,  0,  1,
     0,  1, -1,  0
};

/* 读两相电平, 查表累加. 必须在 S1/S2 双边沿中断里调用 */
static void Encoder_Update(void)
{
	uint8_t s1  = (HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_12) == GPIO_PIN_SET);
	uint8_t s2  = (HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_0)  == GPIO_PIN_SET);
	uint8_t cur = (uint8_t)((s1 << 1) | s2);
	uint8_t idx = (uint8_t)((s_enc_prev << 2) | cur);

	s_enc_acc += s_enc_qtable[idx];
	s_enc_prev = cur;
}

/* USER CODE END Variables */

/* Private function prototypes -----------------------------------------------*/
/* USER CODE BEGIN FunctionPrototypes */

void MX_FREERTOS_Init(void); /* (MISRA C 2004 rule 8.1) */

/* Hook prototypes */
void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName);

/* USER CODE END FunctionPrototypes */

/* USER CODE BEGIN 4 */
void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
    /* 栈溢出现场: 关闭中断, 让板载 LED (PC13, 低电平点亮) 慢速闪烁.
     * 见到这种闪烁说明有任务栈设小了, 在这里下断点可看 xTask/pcTaskName. */
    (void)xTask;
    (void)pcTaskName;

    taskDISABLE_INTERRUPTS();

    for (;;)
    {
        HAL_GPIO_TogglePin(GPIOC, GPIO_PIN_13);
        for (volatile uint32_t i = 0; i < 800000U; i++)
        {
            __NOP();
        }
    }
}
/* USER CODE END 4 */

/**
  * @brief  FreeRTOS initialization
  * @param  None
  * @retval None
  */
void MX_FREERTOS_Init(void) {
  /* USER CODE BEGIN Init */

	/* 编码器初始相位: 先读一次真实电平, 否则第一格可能误判 */
	s_enc_prev = (uint8_t)(((HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_12) == GPIO_PIN_SET) << 1) |
	                       (HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_0)  == GPIO_PIN_SET));

#if (APP_LEGACY_KEYS_ENABLED == 0)
	/* 旧外接键 PB10/PB11 已拆除后悬空, 但 gpio.c 仍开着它们的 EXTI.
	 * 这里直接把 EXTI 线 10/11 从中断屏蔽寄存器里关掉 (引脚配置不动),
	 * 悬空抖动就不会再进中断, 更不会变成菜单里的按键事件. */
	EXTI->IMR &= ~(EXTI_IMR_MR10 | EXTI_IMR_MR11);
#endif

  /* USER CODE END Init */

  /* USER CODE BEGIN RTOS_MUTEX */
  /* add mutexes, ... */
  /* USER CODE END RTOS_MUTEX */

  /* USER CODE BEGIN RTOS_SEMAPHORES */
  /* add semaphores, ... */
  /* USER CODE END RTOS_SEMAPHORES */

  /* USER CODE BEGIN RTOS_TIMERS */
	/* 软件定时器: 只在这里创建一次, 子任务里不再出现 xTimerCreate */
	g_Timer = xTimerCreate("SecTimer",
				pdMS_TO_TICKS(1000),
				pdTRUE,
				NULL,
				TimerCallBackFun);

	g_Clock_Timer = xTimerCreate("Clock100ms",
				pdMS_TO_TICKS(100),
				pdTRUE,
				NULL,
				ClockTimerCallBackFun);

	configASSERT(g_Timer != NULL);
	configASSERT(g_Clock_Timer != NULL);

	/* 主表盘定时器开机即走; g_Clock_Timer 由时钟 App 页面按需启动 */
	xTimerStart(g_Timer, 0);
  /* USER CODE END RTOS_TIMERS */

  /* USER CODE BEGIN RTOS_QUEUES */
	/* 队列: 只在这里创建一次.
	 *   按键事件队列: 8 深度, 元素为 KeyEvent_t 枚举
	 *   蜂鸣器队列  : 4 深度, 元素为 BuzzerNote_t
	 *   DHT11 邮箱  : 长度 1, SensorTask 用 xQueueOverwrite 覆写最新读数 */
	g_xQueueKeyEvent = xQueueCreate(KEY_EVENT_QUEUE_LEN, sizeof(KeyEvent_t));
	g_xQueueBuzzer   = xQueueCreate(BUZZER_QUEUE_LEN, sizeof(BuzzerNote_t));
	g_xQueueDht11    = xQueueCreate(1, sizeof(Dht11Data_t));

	configASSERT(g_xQueueKeyEvent != NULL);
	configASSERT(g_xQueueBuzzer != NULL);
	configASSERT(g_xQueueDht11 != NULL);
  /* USER CODE END RTOS_QUEUES */

  /* USER CODE BEGIN RTOS_THREADS */
	/* 任务: 4 个应用任务 + 空闲/定时器服务任务 (内核自动创建) */
	xTaskCreate(KeyTask,    "KeyTask",
	            KEY_TASK_STACK_WORDS, NULL, KEY_TASK_PRIORITY,    &xKeyTaskHandle);
	xTaskCreate(BuzzerTask, "BuzzerTask",
	            BUZZER_TASK_STACK_WORDS, NULL, BUZZER_TASK_PRIORITY, &xBuzzerTaskHandle);
	xTaskCreate(UITask,     "UITask",
	            UI_TASK_STACK_WORDS, NULL, UI_TASK_PRIORITY,      &xUITaskHandle);
	xTaskCreate(SensorTask, "SensorTask",
	            SENSOR_TASK_STACK_WORDS, NULL, SENSOR_TASK_PRIORITY, &xSensorTaskHandle);

	configASSERT(xKeyTaskHandle != NULL);
	configASSERT(xBuzzerTaskHandle != NULL);
	configASSERT(xUITaskHandle != NULL);
	configASSERT(xSensorTaskHandle != NULL);
  /* USER CODE END RTOS_THREADS */

  /* USER CODE BEGIN RTOS_EVENTS */
  /* add events, ... */
  /* USER CODE END RTOS_EVENTS */

}

/* Private application code --------------------------------------------------*/
/* USER CODE BEGIN Application */

/**
  * @brief  EXTI 回调: 只做最短的处理, 然后唤醒任务.
  *         编码器脉冲 -> 干净的 KeyEvent_t 枚举直接入队;
  *         物理按键   -> xTaskNotifyFromISR 唤醒 KeyTask 做时间戳消抖.
  */
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
	BaseType_t xHigherPriorityTaskWoken = pdFALSE;

	/* 内核对象尚未创建完成时(上电初始化瞬间引脚误触), 直接忽略,
	 * 防止把 NULL 句柄传进 FromISR API 触发 configASSERT */
	if (xKeyTaskHandle == NULL || g_xQueueKeyEvent == NULL)
	{
		return;
	}

	/* 旋转编码器 S1(PB12)/S2(PB0): 双边沿, 正交解码, 满 +-4 算一格 */
	if (GPIO_Pin == GPIO_PIN_12 || GPIO_Pin == GPIO_PIN_0)
	{
		KeyEvent_t evt = KEY_EVENT_NONE;

		Encoder_Update();

		if (s_enc_acc >= 4)
		{
			s_enc_acc = 0;
			evt = KEY_EVENT_ENCODER_CW;    /* 顺时针 -> 右 */
		}
		else if (s_enc_acc <= -4)
		{
			s_enc_acc = 0;
			evt = KEY_EVENT_ENCODER_CCW;   /* 逆时针 -> 左 */
		}

		if (evt != KEY_EVENT_NONE)
		{
			xQueueSendToBackFromISR(g_xQueueKeyEvent, &evt, &xHigherPriorityTaskWoken);
		}
	}
	/* 板载 K1(PB14): 下降沿 = 按下 */
	else if (GPIO_Pin == GPIO_PIN_14)
	{
		xTaskNotifyFromISR(xKeyTaskHandle, KEY_NOTIFY_K1, eSetBits,
		                   &xHigherPriorityTaskWoken);
	}
	/* 编码器轴按压(PB1): 上升沿 = 松开 */
	else if (GPIO_Pin == GPIO_PIN_1)
	{
		xTaskNotifyFromISR(xKeyTaskHandle, KEY_NOTIFY_ENC_PRESS, eSetBits,
		                   &xHigherPriorityTaskWoken);
	}
	/* 旧外接左右键 (PB10/PB11): 已被 M13 编码器取代, 默认关闭 (见 AppShared.h) */
#if APP_LEGACY_KEYS_ENABLED
	else if (GPIO_Pin == GPIO_PIN_10 || GPIO_Pin == GPIO_PIN_11)
	{
		xTaskNotifyFromISR(xKeyTaskHandle,
		                   (GPIO_Pin == GPIO_PIN_10) ? KEY_NOTIFY_KEY_LEFT
		                                             : KEY_NOTIFY_KEY_RIGHT,
		                   eSetBits, &xHigherPriorityTaskWoken);
	}
#endif

	portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
}
/* USER CODE END Application */
