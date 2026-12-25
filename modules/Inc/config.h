//
// Created by SuperChen on 2026/6/20.
//

#ifndef CAR_PROJECT1_CONFIG_H
#define CAR_PROJECT1_CONFIG_H

/* 四车接力：烧录时只改车号 1、2、3、4，也可通过编译器 -D 指定。 */
#ifndef RELAY_CAR_ID
#define RELAY_CAR_ID 1
#endif
#if RELAY_CAR_ID < 1 || RELAY_CAR_ID > 4
#error "RELAY_CAR_ID must be 1, 2, 3 or 4"
#endif

/* 从本车获准起步开始计时，1~3 号车到时通知下一辆。 */
#define RELAY_DELAY_MS 5000U

/* 寻迹和停车独立判定，五路都超过停车阈值才开始确认。 */
#define BLACK_THRESHOLD       1600U
#define STOP_THRESHOLD        1800U
#define STOP_START_GUARD_MS   3000U
#define ALL_BLACK_STOP_MS      200U
#if BLACK_THRESHOLD > STOP_THRESHOLD || STOP_THRESHOLD >= 4095U || ALL_BLACK_STOP_MS == 0
#error "Check tracking and stop thresholds or stop duration"
#endif

/* 1 号车起步键，PC14 低电平有效。长按时间从最后一次变低算起。 */
#define KEY_DEBOUNCE_MS  30U
#define KEY_HOLD_MS     500U
#if KEY_DEBOUNCE_MS == 0 || KEY_HOLD_MS < KEY_DEBOUNCE_MS
#error "Require 0 < KEY_DEBOUNCE_MS <= KEY_HOLD_MS"
#endif

//电机最大速度约为6.4r/s
#include "pid.h"

#define Motor0Speed_KP_V         40
#define Motor0Speed_KI_V         35
#define Motor0Speed_KD_V         0
#define Motor0Speed_INTEGRAL_V   70
#define Motor0Speed_MAX_V        100

#define Motor1Speed_KP_V         40
#define Motor1Speed_KI_V         35
#define Motor1Speed_KD_V         0
#define Motor1Speed_INTEGRAL_V   70
#define Motor1Speed_MAX_V        100

#define CarTurn_KP_V         4.5f
#define CarTurn_KI_V         0.01f
#define CarTurn_KD_V         0.0001f
#define CarTurn_INTEGRAL_V   10
#define CarTurn_MAX_V        40

#define CarSelfTurn_KP_A         0.5
#define CarSelfTurn_KI_A         0
#define CarSelfTurn_KD_A         0.002f
#define CarSelfTurn_INTEGRAL_A   0
#define CarSelfTurn_MAX_A        3

#define eightline_search_KP         1.1f
#define eightline_search_KI         0
#define eightline_search_KD         0.001f
#define eightline_search_INTEGRAL   0    //积分项
#define eightline_search_MAX        2    //最大输出值



#define SR04_CONFIRM_COUNT 2U   /* 每 65 ms 测距，连续两次在 12~18 cm 内触发避障 */
#define SR04_TIMEOUT_US   30000  /* 超时时间 (us), 对应 ~5m         */
#define SR04_MAX_DIST_CM  400    /* 最大有效距离 (cm)               */


#endif //CAR_PROJECT1_CONFIG_H
