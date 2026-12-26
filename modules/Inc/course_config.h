#ifndef COURSE_CONFIG_H
#define COURSE_CONFIG_H

/* 首轮调试从低速开始。PWM 为 -99~99，正值前进。 */
#define COURSE_RUN_SPEED           55
#define COURSE_SLOW_SPEED          50
#define COURSE_TURN_SPEED          60  // 仅入库原地右转，左正右反
#define COURSE_SEARCH_SPEED        40
#define COURSE_EXIT_TURN_PWM       50  // 出库原地右转，左轮正转、右轮反转
#define COURSE_LOSS_FILTER_MS       3U // 短暂全白先保持上次纠偏
/* 参数按车号排列，需调整不同车辆时只改本车对应项。 */
#define COURSE_ENTRY_OFFSET_MS     {300U,300U,300U,300U}
#define COURSE_ENTRY_TURN_MS       {300U,300U,300U,300U} // 提速后初值，需实测90度
#define COURSE_PARK_DRIVE_MS       {450U,450U,450U,450U}

/* 出库找线和出库右转均无时间限制，也无压线后前移延时。 */
#define COURSE_START_SEARCH_MS    10000U
#define COURSE_MIN_LAP_MS          4000U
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

/* 默认4~1顺序：第一个边界后是4号库，第四个边界后是1号库。 */
#define COURSE_BAY_ORDINALS         {4U,3U,2U,1U}
/* 比赛设0，仅单车调试需要按键启动2~4号时设1。 */
#define COURSE_ALLOW_LOCAL_START      1
/* 0完整任务，1过起点立即停且不交棒，2过终点立即停且不交棒。 */
#define COURSE_TEST_STOP              0
#if COURSE_TEST_STOP < 0 || COURSE_TEST_STOP > 2
#error "COURSE_TEST_STOP must be 0, 1 or 2"
#endif
#endif
