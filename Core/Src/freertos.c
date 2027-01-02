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
#include "course.h"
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
PID_HandleTypeDef track_pid;
static uint8_t detect_current;
static bool stop_candidate, adc_started;
static Course course;
static bool course_started;

volatile int left_speed, right_speed;
volatile uint32_t track_period_us, track_process_us, track_max_period_us;
volatile bool track_adc_fault;

static void update_chassis(uint32_t now);

static void Start_display(void const *argument)
{
    (void)argument;
    /* 屏幕数字顺序严格对应车头看过去的左→右：A2,A4,A3,A1,A0。 */
    static const uint8_t channels[5] = {2, 4, 3, 1, 0};
    static const uint8_t lines[5] = {2, 2, 2, 3, 3};
    static const uint8_t columns[5] = {1, 6, 11, 1, 6};
    uint16_t values[5];
    uint16_t last[5] = {0xffff, 0xffff, 0xffff, 0xffff, 0xffff};
    char previous[4][17] = {{0}};
    osDelay(100);
    OLED_Init();
    for (;;) {
        RelayDebug radio;
        Relay_GetDebug(&radio);
        taskENTER_CRITICAL();
        const char *mission = course_started && course.searching ? "SEEK " :
                              Course_StateName(course_started ? course.state : COURSE_WAIT);
        uint8_t bays = course.bays;
        uint8_t fault = track_adc_fault ? COURSE_ADC_FAULT : course.fault;
        bool start_seen = course.start_seen;
        bool finish_seen = course.finish_seen;
        uint32_t exit_ms = course_started ? course.exit_line_ms : UINT32_MAX;
        taskEXIT_CRITICAL();

        char row1[] = "C0 ?X I E0 WAIT ";
        row1[1] = '0' + radio.car_id;
        row1[3] = radio.mode;
        if (fault != COURSE_NO_FAULT) {
            row1[6] = 'F';
            row1[7] = '0' + fault;
        } else {
            row1[6] = radio.state;
        }
        row1[9] = '0' + radio.error;
        for (unsigned i = 0; i < 5; i++) row1[11 + i] = mission[i];
        char row3[] = " S0 F0";
        row3[2] = '0' + start_seen;
        row3[5] = '0' + finish_seen;
        char row4[] = "G0R--T00F0 -----";
        static const char hex[] = "0123456789ABCDEF";
        row4[1] = '0' + bays;
        if (radio.has_rx) {
            row4[3] = hex[radio.last_rx >> 4];
            row4[4] = hex[radio.last_rx & 15U];
        }
        row4[6] = '0' + radio.attempts / 10U;
        row4[7] = '0' + radio.attempts % 10U;
        row4[9] = '0' + fault;
        row4[11] = radio.start_source;
        if (exit_ms != UINT32_MAX) {
            for (int col = 15; col >= 12; --col) {
                row4[col] = '0' + exit_ms % 10U;
                exit_ms /= 10U;
            }
        }
        /* 只更新变化的字符，OLED操作不放进临界区。 */
        const char *rows[] = {row1, row3, row4};
        const uint8_t screen_lines[] = {1, 3, 4};
        const uint8_t screen_columns[] = {1, 10, 1};
        for (unsigned r = 0; r < 3; r++) {
            for (unsigned col = 0; rows[r][col]; col++) {
                if (previous[r][col] != rows[r][col]) {
                    OLED_ShowChar(screen_lines[r], screen_columns[r] + col, rows[r][col]);
                    previous[r][col] = rows[r][col];
                }
            }
            osDelay(1);
        }
        if (Track_GetADC(values)) {
            for (unsigned i = 0; i < 5; i++) {
                uint16_t value = values[channels[i]];
                if (last[i] != value) {
                    OLED_ShowNum(lines[i], columns[i], value, 4);
                    last[i] = value;
                }
                osDelay(1);
            }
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
        /* 本赛道无障碍物，自动避障会干扰出入库，因此不触发测距。 */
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

    Course_Init(&course, RELAY_CAR_ID, HAL_GetTick());
    course_started = true;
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
    Course_Fail(&course, COURSE_ADC_FAULT, HAL_GetTick());
    left_speed = right_speed = 0;
    Car_move(0);
    HAL_ADC_Stop_DMA(&hadc1);
    for (;;) osDelay(1000);
  /* USER CODE END Start_chassis */
}

/* USER CODE BEGIN Application */
static void update_chassis(uint32_t now)
{
    CourseState previous_state = course.state;
    CourseOutput out = Course_Update(&course, detect_current, now, Relay_IsReleased());
    if (previous_state != course.state || !out.follow) pid_clear(&track_pid);
    left_speed = out.left;
    right_speed = out.right;
    if (out.follow) {
        pid_calculate(&track_pid, out.error);
        /* 普通寻迹允许内轮降到零，避免反复换向拖慢车身。 */
        int correction = (int)track_pid.output;
        if (correction > right_speed) correction = right_speed;
        if (correction < -left_speed) correction = -left_speed;
        left_speed += correction;
        right_speed -= correction;
    }
    Car_direction_change(0, left_speed, right_speed, (left_speed - right_speed) / 2);
    if (out.dispatch_next) Relay_DispatchNext();
    if (out.release_next) Relay_ReleaseNext();
}
/* USER CODE END Application */
