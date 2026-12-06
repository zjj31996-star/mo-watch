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
#include "cmsis_os.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "event_groups.h"
#include "queue.h"
#include "u8g2.h"
#include "beep.h"
#include "Data.h"
#include "ShowTimeTask.h"
#include "ShowMenu.h"
//#include "ShowCalendar.h"
//#include "ShowClock.h"
//#include "ShowFlashLight.h"
//#include "ShowSetting.h"
//#include "ShowWoodenFish.h"
//#include "ShowHRSPO2.h"
//#include "RootTask.h"
/*dongshan_driver*/
//#include "driver_dht11.h"
//#include "driver_passive_buzzer.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

#define Task_default_size 128

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
/* USER CODE BEGIN Variables */
/* some task handle */
TimerHandle_t g_Timer;
TimerHandle_t g_Clock_Timer;

TaskHandle_t xRootTaskHandle = NULL;

TaskHandle_t xShowTimeTaskHandle = NULL;
TaskHandle_t xShowMenuTaskHandle = NULL;
TaskHandle_t xShowCalendarTaskHandle = NULL;
TaskHandle_t xShowClockTaskHandle = NULL;
TaskHandle_t xShowFlashLightTaskHandle = NULL;
TaskHandle_t xShowSettingTaskHandle = NULL;
TaskHandle_t xShowWoodenFishTaskHandle = NULL;
TaskHandle_t xShowDHT11TaskHandle = NULL;
TaskHandle_t xShowHRSPO2TaskHandle = NULL;

QueueHandle_t g_xQueueMenu;	
uint16_t key1_filter = 0;
uint16_t key2_filter = 0;
uint16_t key3_filter = 0;
uint16_t key4_filter = 0;

/* 板载 K1(PB14) 时间戳消抖 */
static uint32_t s_k1_last_ms = 0;

/* 旋转编码器 M13: S1(A相)=PB12  S2(B相)=PB0  按压=PB1 */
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
/* Definitions for defaultTask */
osThreadId_t defaultTaskHandle;
const osThreadAttr_t defaultTask_attributes = {
  .name = "defaultTask",
  .stack_size = 128 * 4,
  .priority = (osPriority_t) osPriorityNormal,
};

/* Private function prototypes -----------------------------------------------*/
/* USER CODE BEGIN FunctionPrototypes */

extern void ClockTimerCallBackFun(void);

extern void ShowDHT11Task(void *params);
extern void ShowCalendarTask(void *params);
extern void ShowFlashLightTask(void *params);
extern void ShowWoodenFishTask(void *params);
extern void ShowClockTimeTask(void *params);
extern void ShowSetting_Task(void *params);

/* USER CODE END FunctionPrototypes */

void StartDefaultTask(void *argument);

void MX_FREERTOS_Init(void); /* (MISRA C 2004 rule 8.1) */

/* Hook prototypes */
void vApplicationStackOverflowHook(xTaskHandle xTask, signed char *pcTaskName);

/* USER CODE BEGIN 4 */
void vApplicationStackOverflowHook(xTaskHandle xTask, signed char *pcTaskName)
{
   /* Run time stack overflow checking is performed if
   configCHECK_FOR_STACK_OVERFLOW is defined to 1 or 2. This hook function is
   called if a stack overflow is detected. */
}
/* USER CODE END 4 */

/**
  * @brief  FreeRTOS initialization
  * @param  None
  * @retval None
  */
void MX_FREERTOS_Init(void) {
  /* USER CODE BEGIN Init */
	buzzer_init();

	/* 编码器初始相位: 先读一次真实电平, 否则第一格可能误判 */
	s_enc_prev = (uint8_t)(((HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_12) == GPIO_PIN_SET) << 1) |
	                       (HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_0)  == GPIO_PIN_SET));
  /* USER CODE END Init */

  /* USER CODE BEGIN RTOS_MUTEX */
  /* add mutexes, ... */
  /* USER CODE END RTOS_MUTEX */

  /* USER CODE BEGIN RTOS_SEMAPHORES */
  /* add semaphores, ... */
  /* USER CODE END RTOS_SEMAPHORES */

  /* USER CODE BEGIN RTOS_TIMERS */
  /* start timers, add new ones, ... */
	/* time and clock's Timer */
	g_Timer = xTimerCreate("Timer1",
				1000,
				pdTRUE,
				NULL,
				(TimerCallbackFunction_t)TimerCallBackFun);
	
	g_Clock_Timer = xTimerCreate("Timer2",
				100,
				pdTRUE,
				NULL,
				(TimerCallbackFunction_t)ClockTimerCallBackFun);
  /* USER CODE END RTOS_TIMERS */

  /* USER CODE BEGIN RTOS_QUEUES */
  /* add queues, ... */
  /* USER CODE END RTOS_QUEUES */

  /* Create the thread(s) */
  /* creation of defaultTask */
  defaultTaskHandle = osThreadNew(StartDefaultTask, NULL, &defaultTask_attributes);

  /* USER CODE BEGIN RTOS_THREADS */
  /* add threads, ... */
  
  /* create some tasks */
	xTaskCreate(ShowTimeTask, "ShowTimeTask", 128, NULL, osPriorityNormal, &xShowTimeTaskHandle);
	xTaskCreate(ShowMenuTask, "ShowMenuTask", 256, NULL, osPriorityNormal, &xShowMenuTaskHandle);

/******** 5 apps ********/
	/*1*/
  	xTaskCreate(ShowCalendarTask, "ShowCalendarTask", 256, NULL, osPriorityNormal, &xShowCalendarTaskHandle);
	/*2*/
  	xTaskCreate(ShowFlashLightTask, "ShowFlashLightTask", Task_default_size, NULL, osPriorityNormal, &xShowFlashLightTaskHandle);
    /*3*/
  	xTaskCreate(ShowDHT11Task, "ShowDHT11Task", Task_default_size, NULL, osPriorityNormal, &xShowDHT11TaskHandle);
	//xTaskCreate(ShowWoodenFishTask, "ShowWoodenFishTask", Task_default_size, NULL, osPriorityNormal, &xShowWoodenFishTaskHandle);
    /*4*/
  	xTaskCreate(ShowClockTimeTask, "ShowClockTimeTask", Task_default_size, NULL, osPriorityNormal, &xShowClockTaskHandle);
	/*5*/
  	xTaskCreate(ShowSetting_Task, "ShowSetting_Task", 256, NULL, osPriorityNormal, &xShowSettingTaskHandle);

//	PassiveBuzzer_Test();
  /* USER CODE END RTOS_THREADS */

  /* USER CODE BEGIN RTOS_EVENTS */
  /* add events, ... */
  /* USER CODE END RTOS_EVENTS */

}

/* USER CODE BEGIN Header_StartDefaultTask */
/**
  * @brief  Function implementing the defaultTask thread.
  * @param  argument: Not used
  * @retval None
  */
/* USER CODE END Header_StartDefaultTask */
void StartDefaultTask(void *argument)
{
  /* USER CODE BEGIN StartDefaultTask */
  /* Infinite loop */
	
	/* launch time Timer */
	if(g_Timer != NULL)
	{
		xTimerStart(g_Timer, 0);
	}
	for(;;)
	{
		osDelay(1);
	}
  /* USER CODE END StartDefaultTask */
}

/* Private application code --------------------------------------------------*/
/* USER CODE BEGIN Application */
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{	
	/* key interrupt : send data to queue */
	
	/* some data maybe useless */
	extern BaseType_t end_flag;
	extern BaseType_t seclect_end;
	BaseType_t  RM_Flag, LM_Flag, EN_Flag, UP_Flag;
	Key_data key_data = {0};   /* 必须清零: 只写一个字段, 其余三字节会带栈上垃圾 */
		
    if(GPIO_Pin == GPIO_PIN_11)
	{ 
		for(int i = 0; i<5000; i++){}
		if(end_flag == 1&&seclect_end == 0)
		{
			RM_Flag = 1;
			key_data.rdata = RM_Flag;
			xQueueSendToBackFromISR(g_xQueueMenu, &key_data, NULL);
			HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_RESET);
			RM_Flag = 0;			
		}
	}
	if(GPIO_Pin == GPIO_PIN_10)
	{ 
		for(int i = 0; i<5000; i++){}
		if(end_flag == 1&&seclect_end == 0)
		{
		 	LM_Flag = 1;
			key_data.ldata = LM_Flag;
			xQueueSendToBackFromISR(g_xQueueMenu, &key_data, NULL);
			HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_RESET);
			LM_Flag = 0;
		}
	}
	if(GPIO_Pin == GPIO_PIN_1)
	{
		for(int i = 0; i<5000; i++){}		
		if(end_flag == 1&&seclect_end == 0)
		{
			EN_Flag = 1;
			key_data.exdata = EN_Flag;
			xQueueSendToBackFromISR(g_xQueueMenu, &key_data, NULL);
			HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_RESET);
			EN_Flag = 0;
		}
	}
	/* 旋转编码器 S1(PB12)/S2(PB0): 双边沿, 正交解码, 满 +-4 算一格 */
	if(GPIO_Pin == GPIO_PIN_12 || GPIO_Pin == GPIO_PIN_0)
	{
		Encoder_Update();

		if(s_enc_acc >= 4)
		{
			s_enc_acc = 0;
			if(end_flag == 1&&seclect_end == 0)
			{
				key_data.rdata = 1;   /* 顺时针 -> 右 */
				xQueueSendToBackFromISR(g_xQueueMenu, &key_data, NULL);
				HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_RESET);
			}
		}
		else if(s_enc_acc <= -4)
		{
			s_enc_acc = 0;
			if(end_flag == 1&&seclect_end == 0)
			{
				key_data.ldata = 1;   /* 逆时针 -> 左 */
				xQueueSendToBackFromISR(g_xQueueMenu, &key_data, NULL);
				HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_RESET);
			}
		}
	}
	/* 板载 K1(PB14): 发送 updata (确认/切换), 按下为下降沿 */
	if(GPIO_Pin == GPIO_PIN_14)
	{
		uint32_t now = HAL_GetTick();
		if(now - s_k1_last_ms > 200U)
		{
			s_k1_last_ms = now;
			if(end_flag == 1&&seclect_end == 0)
			{
				UP_Flag = 1;
				key_data.updata = UP_Flag;
				xQueueSendToBackFromISR(g_xQueueMenu, &key_data, NULL);
				HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_RESET);
				UP_Flag = 0;
			}
		}
	}
}
/* USER CODE END Application */

