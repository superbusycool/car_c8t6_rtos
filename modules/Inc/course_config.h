#ifndef COURSE_CONFIG_H
#define COURSE_CONFIG_H

/* 上电测试开关：两项均为 0 时按键或无线启动，只能开启一项。 */
/* 1：上电直接循迹，忽略按键、无线和起终点。 */
#ifndef COURSE_TEST_TRACK
#define COURSE_TEST_TRACK 0
#endif

/* 1：本车上电直接出库、右转、识别起点，继续执行接力任务。 */
#ifndef COURSE_TEST_RELAY
#define COURSE_TEST_RELAY 0
#endif

#if COURSE_TEST_TRACK != 0 && COURSE_TEST_TRACK != 1
#error "COURSE_TEST_TRACK must be 0 or 1"
#endif
#if COURSE_TEST_RELAY != 0 && COURSE_TEST_RELAY != 1
#error "COURSE_TEST_RELAY must be 0 or 1"
#endif
#if COURSE_TEST_TRACK && COURSE_TEST_RELAY
#error "Enable only one of COURSE_TEST_TRACK and COURSE_TEST_RELAY"
#endif

/* 首轮调试从低速开始。PWM 为 -99~99，正值前进。 */
#define COURSE_RUN_SPEED           50
#define COURSE_SLOW_SPEED          40
#define COURSE_SEEK_RIGHT_BOOST   10 // SEEK 左轮保持阶段基础速度，右轮增加的 PWM
#define COURSE_LOSS_FILTER_MS       300U // 短暂全白先保持上次纠偏
/* 出入库共用原地右转。下列时间均为待实测初值。 */
#define GARAGE_EXIT_APPROACH_PWM   50 // 出库直行
#define GARAGE_EXIT_ADVANCE_MS     100U // 确认主线后继续直行，再原地右转
#define GARAGE_EXIT_PIVOT_PWM      65 // 左轮正转，右轮等幅反转
#define GARAGE_EXIT_TIMEOUT_MS   3000U // 出库找线超时
#define GARAGE_TURN_MIN_MS        100U // 从开始原地右转计时，期间不能切入循迹
#define GARAGE_TURN_CLEAR_MS        4U // 右内、右外同时离开出库线的确认时间
#define GARAGE_TURN_TIMEOUT_MS   3000U
#if GARAGE_EXIT_PIVOT_PWM <= 0 || GARAGE_EXIT_PIVOT_PWM > 99
#error "Exit pivot PWM must be in 1..99"
#endif
/* 1~4 号车依次对应数组中的四项，时间单位为 ms。 */
#define COURSE_ENTRY_OFFSET_MS     {1000U,760U,850U,950U} // 确认目标库线后以 COURSE_SLOW_SPEED 直行
#define COURSE_ENTRY_TURN_MS       {850U,820U,820U,850U} // 共用出库右转 PWM，按时间结束
#define GARAGE_EDGE_WINDOW_MS       20U // PA0首次见黑起，等待PA1确认的上限
#define GARAGE_EDGE_CONFIRM_MS       2U // PA1连续见黑时间，PA0可已离线
#if COURSE_SLOW_SPEED < 1 || COURSE_SLOW_SPEED > 99 || GARAGE_EDGE_CONFIRM_MS < 1 || GARAGE_EDGE_CONFIRM_MS >= GARAGE_EDGE_WINDOW_MS
#error "Invalid slow speed or edge timing"
#endif
#define GARAGE_BAY_RELEASE_MS       20U // 终点或库线后稳定回到窄主线
#define GARAGE_BAY_GAP_MS          150U // 相邻库线最小间隔，不对终点到第一条库线生效
#define GARAGE_PARK_PWM             40  // 右转完成后两轮直行 PWM
#define GARAGE_PARK_CORRECTION_PWM  35  // 单侧压线时，该侧加速，另一侧等量减速
#if GARAGE_PARK_CORRECTION_PWM < 1 || GARAGE_PARK_PWM - GARAGE_PARK_CORRECTION_PWM < 1 || GARAGE_PARK_PWM + GARAGE_PARK_CORRECTION_PWM > 99
#error "Both corrected parking PWM values must be in 1..99"
#endif

/* 出库右转结束后的起点保护时间，按 1、2、3、4 号车排列，单位 ms。 */
#define COURSE_START_GUARD_MS {3000U, 1500U, 400U, 20}
#define COURSE_START_SEARCH_MS    10000U
#define COURSE_MIN_LAP_MS          4000U
/* 最短圈时后首次有效全黑即到终点，停用多次计数。 */
// #define COURSE_FINISH_COUNT          1U
#define COURSE_LAP_TIMEOUT_MS     90000U
#define COURSE_GARAGE_SEARCH_MS   10000U
/* 丢线不再按时间报F6，改为持续前进微左转搜线；见线立即恢复PID。 */

/* bit0~4 为从左到右，宽横线要求左右最外探头和中间探头同时为黑。
   右分支要求右侧两探头及中间为黑、最左为白。 */
#define COURSE_CROSS_MASK          0x15U
#define COURSE_BRANCH_MASK         0x1CU
#define COURSE_MARK_CONFIRM_MS        2U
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
