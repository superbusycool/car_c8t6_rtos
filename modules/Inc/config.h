//
// Created by SuperChen on 2026/6/20.
//

#ifndef CAR_PROJECT1_CONFIG_H
#define CAR_PROJECT1_CONFIG_H

/* 四车接力：烧录时只改车号 1、2、3、4，也可通过编译器 -D 指定。 */
#ifndef RELAY_CAR_ID
#define RELAY_CAR_ID 3
#endif
#if RELAY_CAR_ID < 1 || RELAY_CAR_ID > 4
#error "RELAY_CAR_ID must be 1, 2, 3 or 4"
#endif

/* 赛道参数集中在 course_config.h；保留现场已标定的 ADC 阈值。 */
#if RELAY_CAR_ID == 1
#define BLACK_THRESHOLD       1600U
#define STOP_THRESHOLD        1800U
#elif (RELAY_CAR_ID == 2 )
#define BLACK_THRESHOLD       2000U
#define STOP_THRESHOLD        2000U
#else
#define BLACK_THRESHOLD       1900U
#define STOP_THRESHOLD        2000U
#endif
#include "course_config.h"

/* 起步键，1~4 号车通用，PC14 低电平有效。长按时间从最后一次变低算起。 */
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
