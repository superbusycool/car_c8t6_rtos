#ifndef COURSE_CONFIG_H
#define COURSE_CONFIG_H

/* 首轮调试从低速开始。PWM 为 -99~99，正值前进。 */
#define COURSE_RUN_SPEED           55
#define COURSE_SLOW_SPEED          50
#define COURSE_SEARCH_SPEED        50
#define COURSE_LOSS_FILTER_MS       3U // 短暂全白先保持上次纠偏
/* 出入库共用原地右转。下列时间均为待实测初值。 */
#define GARAGE_DRIVE_PWM           50
#define GARAGE_EXIT_APPROACH_PWM   50 // 出库直行
#define GARAGE_EXIT_ADVANCE_MS     200U // 确认主线后继续直行，再原地右转
#define GARAGE_EXIT_PIVOT_PWM      75 // 左轮正转，右轮等幅反转
#define GARAGE_EXIT_TIMEOUT_MS   3000U // 出库找线超时
#define GARAGE_TURN_TIMEOUT_MS   1200U
#if GARAGE_EXIT_PIVOT_PWM <= 0 || GARAGE_EXIT_PIVOT_PWM > 99
#error "Exit pivot PWM must be in 1..99"
#endif
/* 入库专用，数组按1~4号车排列。先实测当前PWM下转90度的时间。 */
#define COURSE_ENTRY_OFFSET_MS     {500U,300U,300U,300U} // 目标边线确认到原地转向
#define COURSE_ENTRY_TURN_MS       {550U,500U,500U,500U} // 各车90度标定时间，非角度反馈
#define COURSE_ENTRY_ANGLE_DEG     {90U,90U,90U,90U}     // 目标角度，按时间比例估算
#define COURSE_PARK_DRIVE_MS       {2000U,450U,450U,450U} // 未见库底时最长前进时间
#define GARAGE_SEARCH_PWM           50  // 仅过终点后沿主线找库
#define GARAGE_EDGE_WINDOW_MS       20U // PA0首次见黑起，等待PA1确认的上限
#define GARAGE_EDGE_CONFIRM_MS       2U // PA1连续见黑时间，PA0可已离线
#if GARAGE_SEARCH_PWM < 1 || GARAGE_SEARCH_PWM > 99 || GARAGE_EDGE_CONFIRM_MS < 1 || GARAGE_EDGE_CONFIRM_MS >= GARAGE_EDGE_WINDOW_MS
#error "Invalid garage search speed or edge timing"
#endif
#define GARAGE_BAY_RELEASE_MS       20U // 终点或库线后稳定回到窄主线
#define GARAGE_BAY_GAP_MS          150U // 相邻库线最小间隔，不对终点到第一条库线生效
#define GARAGE_PARK_PWM             30  // 仅入库原地右转完成后的前进基准速度
#define GARAGE_PARK_STOP_MS          4U // 库底确认，确认期间先停轮
#define GARAGE_PARK_OUTER_PWM       75  // 偏向边线时加快靠线侧车轮
#if GARAGE_PARK_PWM < 1 || GARAGE_PARK_OUTER_PWM <= GARAGE_PARK_PWM || GARAGE_PARK_OUTER_PWM > 99
#error "Parking correction requires 0 < park PWM < outer PWM <= 99"
#endif

#define COURSE_START_SEARCH_MS    10000U
#define COURSE_MIN_LAP_MS          4000U
/* 最短圈时后首次有效全黑即到终点，停用多次计数。 */
// #define COURSE_FINISH_COUNT          1U
#define COURSE_LAP_TIMEOUT_MS     90000U
#define COURSE_GARAGE_SEARCH_MS   10000U
/* 丢线不再按时间报F6，改为持续左转搜线；见线立即恢复PID。 */

/* bit0~4 为从左到右，宽横线要求左右最外探头和中间探头同时为黑。
   右分支要求右侧两探头及中间为黑、最左为白。 */
#define COURSE_CROSS_MASK          0x15U
#define COURSE_BRANCH_MASK         0x1CU
#define COURSE_MARK_CONFIRM_MS        4U
#define COURSE_MARK_RELEASE_MS       20U
#define COURSE_MARK_GAP_MS          150U

/* 逆时针绕圈过终点后，右侧第 N 条库线对应 N 号库。 */
#define COURSE_BAY_ORDINALS         {1U,2U,3U,4U}
/* 比赛设0，仅单车调试需要按键启动2~4号时设1。 */
#define COURSE_ALLOW_LOCAL_START      1
/* 0完整任务，1过起点立即停且不交棒，2过终点立即停且不交棒。 */
#define COURSE_TEST_STOP              0
#if COURSE_TEST_STOP < 0 || COURSE_TEST_STOP > 2
#error "COURSE_TEST_STOP must be 0, 1 or 2"
#endif
#endif
