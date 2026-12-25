/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * File Name          : freertos.c
  * Description        : Code for freertos applications
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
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
#include "module.h"
#include "relay.h"
#include "tim.h"
#include "adc.h"
#include "track.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
#define START_CHASSIS_SIGNAL  0x01
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
/* USER CODE BEGIN Variables */

/* USER CODE END Variables */
osThreadId sensorHandle;
osThreadId chassis_taskHandle;

/* Private function prototypes -----------------------------------------------*/
/* USER CODE BEGIN FunctionPrototypes */

/* USER CODE END FunctionPrototypes */

void Start_sensor(void const * argument);
void Start_chassis(void const * argument);
static void Start_display(void const *argument);

void MX_FREERTOS_Init(void); /* (MISRA C 2004 rule 8.1) */

/* GetIdleTaskMemory prototype (linked to static allocation support) */
void vApplicationGetIdleTaskMemory( StaticTask_t **ppxIdleTaskTCBBuffer, StackType_t **ppxIdleTaskStackBuffer, uint32_t *pulIdleTaskStackSize );

/* USER CODE BEGIN GET_IDLE_TASK_MEMORY */
static StaticTask_t xIdleTaskTCBBuffer;
static StackType_t xIdleStack[configMINIMAL_STACK_SIZE];

void vApplicationGetIdleTaskMemory( StaticTask_t **ppxIdleTaskTCBBuffer, StackType_t **ppxIdleTaskStackBuffer, uint32_t *pulIdleTaskStackSize )
{
  *ppxIdleTaskTCBBuffer = &xIdleTaskTCBBuffer;
  *ppxIdleTaskStackBuffer = &xIdleStack[0];
  *pulIdleTaskStackSize = configMINIMAL_STACK_SIZE;
  /* place for user code */
}
/* USER CODE END GET_IDLE_TASK_MEMORY */

/**
  * @brief  FreeRTOS initialization
  * @param  None
  * @retval None
  */
void MX_FREERTOS_Init(void) {
  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* USER CODE BEGIN RTOS_MUTEX */
  /* add mutexes, ... */
  /* USER CODE END RTOS_MUTEX */

  /* USER CODE BEGIN RTOS_SEMAPHORES */
  /* add semaphores, ... */
  /* USER CODE END RTOS_SEMAPHORES */

  /* USER CODE BEGIN RTOS_TIMERS */
  /* start timers, add new ones, ... */
  /* USER CODE END RTOS_TIMERS */

  /* USER CODE BEGIN RTOS_QUEUES */
  /* add queues, ... */
  /* USER CODE END RTOS_QUEUES */

  /* Create the thread(s) */
  /* definition and creation of sensor */
  osThreadDef(sensor, Start_sensor, osPriorityNormal, 0, 128);
  sensorHandle = osThreadCreate(osThread(sensor), NULL);

  /* definition and creation of chassis_task */
  osThreadDef(chassis_task, Start_chassis, osPriorityAboveNormal, 0, 128);
  chassis_taskHandle = osThreadCreate(osThread(chassis_task), NULL);

  /* USER CODE BEGIN RTOS_THREADS */
  osThreadDef(display, Start_display, osPriorityBelowNormal, 0, 128);
  if (osThreadCreate(osThread(display), NULL) == NULL) Error_Handler();
  /* USER CODE END RTOS_THREADS */

}

/* USER CODE BEGIN Header_Start_sensor */
static const float Basic_vel = 45.0f;
PID_HandleTypeDef track_pid;
static uint8_t detect_current;
static uint16_t distance;
static uint8_t distance_cnt;
static uint32_t obstacle_start_ms, obstacle_finish_ms, chassis_start_ms;
static bool obstacle_flag, obstacle_finish_flag, car_stop_flag;
static bool stop_candidate, adc_started;

#define TURN1_MS         400U
#define TURN2_MS        1200U
#define STRAIGHT_MS     1600U

volatile int left_speed, right_speed;
volatile uint32_t track_period_us, track_process_us, track_max_period_us;
volatile bool track_adc_fault;

static void update_chassis(uint32_t now);

static void Start_display(void const *argument)
{
    (void)argument;
    static const uint8_t lines[5] = {1, 1, 2, 2, 3};
    static const uint8_t columns[5] = {4, 12, 4, 12, 4};
    uint16_t last[5] = {0xffff, 0xffff, 0xffff, 0xffff, 0xffff};
    uint16_t values[5];
    osDelay(100);
    OLED_Init();
    OLED_ShowString(1, 1, "A0:---- A1:----");
    OLED_ShowString(2, 1, "A2:---- A3:----");
    OLED_ShowString(3, 1, "A4:---- C0 E0 S0");
    OLED_ShowString(4, 1, "R:-- N0000 I T00");
    RelayDebug last_radio = {0};
    bool radio_shown = false;
    bool last_stop = false;
    for (;;) {
        if (Track_GetADC(values)) {
            for (unsigned i = 0; i < 5; i++) {
                if (values[i] != last[i]) {
                    OLED_ShowNum(lines[i], columns[i], values[i], 4);
                    last[i] = values[i];
                }
                osDelay(1);
            }
        }
        RelayDebug radio;
        Relay_GetDebug(&radio);
        if (!radio_shown || radio.car_id != last_radio.car_id)
            OLED_ShowNum(3, 10, radio.car_id, 1);
        if (!radio_shown || radio.error != last_radio.error)
            OLED_ShowNum(3, 13, radio.error, 1);
        if (radio.has_rx && (!last_radio.has_rx || radio.last_rx != last_radio.last_rx))
            OLED_ShowHexNum(4, 3, radio.last_rx, 2);
        if (!radio_shown || radio.rx_count != last_radio.rx_count)
            OLED_ShowNum(4, 7, radio.rx_count < 9999U ? radio.rx_count : 9999U, 4);
        if (!radio_shown || radio.state != last_radio.state)
            OLED_ShowChar(4, 12, radio.state);
        if (!radio_shown || radio.attempts != last_radio.attempts)
            OLED_ShowNum(4, 15, radio.attempts, 2);
        last_radio = radio;
        radio_shown = true;
        bool stopped = car_stop_flag || track_adc_fault;
        if (stopped != last_stop) {
            OLED_ShowNum(3, 16, stopped, 1);
            last_stop = stopped;
        }
        osDelay(200);
    }
}
// #define USE_PLAYMUSIC
/* USER CODE END Header_Start_sensor */

__weak void Start_sensor(void const *argument)
{
  /* USER CODE BEGIN Start_sensor */
    (void)argument;
    Relay_WaitForStart();
    osSignalSet(chassis_taskHandle, START_CHASSIS_SIGNAL);
#ifdef USE_PLAYMUSIC
    Music_Play_Start(Jingle_High, JINGLE_HIGH_LEN, 1, true);
#endif
    for (;;) {
        Relay_Update();
        SR04_Update();
#ifdef USE_PLAYMUSIC
        Music_Play_Update();
#endif
        osDelay(1);
    }
  /* USER CODE END Start_sensor */
}

/* USER CODE BEGIN Header_Start_chassis */
/* DMA 数据通知唤醒高优先级底盘，OLED 和无线由其他任务处理。 */
/* USER CODE END Header_Start_chassis */
__weak void Start_chassis(void const *argument)
{
  /* USER CODE BEGIN Start_chassis */
    (void)argument;
    pid_init(&track_pid);
    __HAL_TIM_SET_COMPARE(&htim4, TIM_CHANNEL_3, 60);
    Car_move(0);
    adc_started = Track_Start(NULL);
    while (osSignalWait(START_CHASSIS_SIGNAL, osWaitForever).status != osEventSignal) {
    }

    chassis_start_ms = HAL_GetTick();
    uint32_t previous = 0;
    const uint32_t cycles_per_us = SystemCoreClock / 1000000U;
    if (adc_started) {
        Track_EnableControl(chassis_taskHandle);
        while (Track_WaitFrame(&detect_current, &stop_candidate)) {
            uint32_t begin = DWT->CYCCNT;
            if (previous != 0) {
                track_period_us = (begin - previous) / cycles_per_us;
                if (track_period_us > track_max_period_us) track_max_period_us = track_period_us;
            }
            previous = begin;
            update_chassis(HAL_GetTick());
            track_process_us = (DWT->CYCCNT - begin) / cycles_per_us;
        }
    }
    /* ADC 启动失败或约 5 ms 没有新数据，停车锁定。 */
    track_adc_fault = true;
    left_speed = right_speed = 0;
    Car_move(0);
    HAL_ADC_Stop_DMA(&hadc1);
    for (;;) osDelay(1000);
  /* USER CODE END Start_chassis */
}

/* USER CODE BEGIN Application */
static void update_chassis(uint32_t now)
{
    static bool all_black;
    static uint32_t black_since_ms;

    if (SR04_TakeMeasurement(&distance) && !obstacle_flag && !car_stop_flag) {
        if (distance >= 12U && distance <= 18U) {
            if (++distance_cnt >= SR04_CONFIRM_COUNT) {
                distance_cnt = 0;
                obstacle_flag = true;
                obstacle_start_ms = now;
                pid_clear(&track_pid);
            }
        } else {
            distance_cnt = 0;
        }
    }

    if (!stop_candidate || obstacle_flag || now - chassis_start_ms < STOP_START_GUARD_MS) {
        all_black = false;
    } else if (!all_black) {
        all_black = true;
        black_since_ms = now;
    } else if (now - black_since_ms >= ALL_BLACK_STOP_MS) {
        car_stop_flag = true;
    }

    if (car_stop_flag) {
        left_speed = right_speed = 0;
        Car_move(0);
        return;
    }

    int8_t error = Track_Error(detect_current);
    if (obstacle_flag) {
        uint32_t elapsed = now - obstacle_start_ms;
        if (elapsed < TURN1_MS) {
            error = 10;
        } else if (elapsed < TURN1_MS + TURN2_MS) {
            error = -10;
        } else {
            error = 0;
            if (elapsed >= TURN1_MS + TURN2_MS + STRAIGHT_MS && detect_current != 0) {
                obstacle_flag = false;
                obstacle_finish_flag = true;
                obstacle_finish_ms = now;
            }
        }
    } else if (obstacle_finish_flag) {
        if (now - obstacle_finish_ms >= 2000U) {
            obstacle_finish_flag = false;
        } else if (detect_current == 0) {
            Car_move(-45);
            return;
        }
    }

    pid_calculate(&track_pid, error);
    left_speed = (int)(Basic_vel + track_pid.output);
    right_speed = (int)(Basic_vel - track_pid.output);
    Car_direction_change(Basic_vel, left_speed, right_speed, (int)track_pid.output);
}
/* USER CODE END Application */
