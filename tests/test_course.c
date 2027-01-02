#include "course.h"
#include "course_config.h"
#include <assert.h>
#include <stdio.h>
static Course c;
static uint32_t t;
static bool released;
static const uint32_t start_guard[4] = COURSE_START_GUARD_MS;
static CourseOutput step(uint8_t mask, uint32_t delta)
{
    t += delta;
    return Course_Update(&c, mask, t, released);
}
static CourseOutput mark(uint8_t mask)
{
    if (c.state == COURSE_START && t - c.since < start_guard[c.car - 1])
        step(4, start_guard[c.car - 1] - (t - c.since));
    step(4, COURSE_MARK_GAP_MS + COURSE_MARK_RELEASE_MS);
    step(4, COURSE_MARK_RELEASE_MS);
    if (c.state == COURSE_START && mask == 31) return step(mask, 1);
    step(mask, 1);
    return step(mask, COURSE_MARK_CONFIRM_MS);
}
static void reach_exit_line(void)
{
    step(31, 0);
    assert(c.state == COURSE_EXIT && !c.line_count);
    step(31, 0);
    assert(c.state == (GARAGE_EXIT_ADVANCE_MS ? COURSE_EXIT_ADVANCE : COURSE_EXIT_TURN));
    assert(c.line_count == 1);
    assert(c.exit_line_ms == 0);
}
static void leave_garage(unsigned car)
{
    released = false;
    Course_Init(&c, car, t);
    assert(c.exit_line_ms == UINT32_MAX);
    CourseOutput o = step(4, 1);
    assert(c.state == COURSE_EXIT && o.left == o.right && o.left == GARAGE_EXIT_APPROACH_PWM);
    step(31, 0); step(0, 0);
    assert(c.state == COURSE_EXIT && !c.line_count);
    for (unsigned mask = 0; mask < 31; ++mask) {
        step(31, 0); step(mask, 0); o = step(mask, 0);
        assert(c.state == COURSE_EXIT && !c.line_count && c.exit_line_ms == UINT32_MAX);
        assert(o.left == GARAGE_EXIT_APPROACH_PWM && o.right == o.left);
    }
    step(31, 456);
    assert(c.state == COURSE_EXIT);
    o = step(31, 0);
    assert(c.exit_line_ms == 457);
#if GARAGE_EXIT_ADVANCE_MS > 0
    assert(c.state == COURSE_EXIT_ADVANCE && o.left == o.right && !o.follow);
    o = step(0, GARAGE_EXIT_ADVANCE_MS - 1U);
    assert(c.state == COURSE_EXIT_ADVANCE && o.left == GARAGE_EXIT_APPROACH_PWM && o.right == o.left);
    o = step(24, 1); // 前移结束时仍压着横线右半边
#endif
    assert(c.state == COURSE_EXIT_TURN && !o.follow);
    assert(o.left == GARAGE_EXIT_PIVOT_PWM && o.right == -GARAGE_EXIT_PIVOT_PWM);
    assert(o.left > 0 && o.left == -o.right);
    o = step(16, GARAGE_TURN_MIN_MS + 1U); // 横线尾沿持续到最短时间之后
    assert(c.state == COURSE_EXIT_TURN && !o.follow && o.right < 0);
    step(0, 1); step(0, GARAGE_TURN_CLEAR_MS - 1U);
    o = step(8, 1); // 短暂白色不能解锁
    assert(c.state == COURSE_EXIT_TURN && !o.follow);
    step(4, 1); step(4, GARAGE_TURN_CLEAR_MS);
    assert(c.armed && c.state == COURSE_EXIT_TURN);
    step(21, 1); o = step(16, 1); // 横线再次出现，又只剩右侧
    assert(c.state == COURSE_EXIT_TURN && !o.follow && !c.armed);
    step(0, 1); step(6, GARAGE_TURN_CLEAR_MS);
    CourseOutput first = step(16, 1);
    assert(first.error == 4 && c.state == COURSE_START);
    assert(first.follow && first.left == COURSE_SLOW_SPEED && first.right == COURSE_SLOW_SPEED);
    assert(c.state == COURSE_START);
    assert(!c.start_seen && !c.finish_seen);
}
int main(void)
{
    // 已离开横线，仍须执行足够时间的原地右转。
    Course_Init(&c, 1, t);
    reach_exit_line(); step(31, GARAGE_EXIT_ADVANCE_MS);
    step(0, 1); step(0, GARAGE_TURN_CLEAR_MS);
    step(8, GARAGE_TURN_MIN_MS - GARAGE_TURN_CLEAR_MS - 2U);
    assert(c.state == COURSE_EXIT_TURN);
    assert(step(8, 1).follow && c.state == COURSE_START);
    // 离线和最短时间都满足后，右侧任一探头见黑可切入 PID。
    for (unsigned mask = 0; mask < 32; ++mask) {
        Course_Init(&c,1,t);
        reach_exit_line(); step(31,GARAGE_EXIT_ADVANCE_MS);
        assert(c.state == COURSE_EXIT_TURN);
        step(0, 1); step(0, GARAGE_TURN_CLEAR_MS);
        CourseOutput first = step(mask, GARAGE_TURN_MIN_MS);
        bool follow = mask >= 8 && mask != 21 && mask != 23 && mask != 29 && mask != 31;
        assert(c.state == (follow ? COURSE_START : COURSE_EXIT_TURN));
        assert(first.follow == follow && !c.start_seen && !first.dispatch_next);
        if (mask == 8) assert(first.error == 2);
        if (mask == 12) assert(first.error == 1);
    }
    for(unsigned car=1;car<=4;car++) {
        t=UINT32_MAX-1000;
        leave_garage(car);
        assert(c.line_count == 1); // 出库首次找到主线，只计一次
        CourseOutput o = step(6,1);
        assert(o.follow && o.error == -1 && o.left == COURSE_SLOW_SPEED && o.right == COURSE_SLOW_SPEED);
        uint32_t guard = start_guard[car - 1];
        if (guard > COURSE_MARK_RELEASE_MS + 2U) {
            step(4, COURSE_MARK_RELEASE_MS);
            assert(c.armed);
            o = step(31, guard - 1U - (t - c.since));
            assert(c.state == COURSE_START && !c.start_seen && o.follow && !o.dispatch_next);
            assert(!c.armed && c.line_count == 1);
            // 保护结束时仍在横线上，没有普通线也应立即确认。
            o = step(31, 1);
            assert(c.start_seen && o.dispatch_next == (car == 1));
            // 普通线已稳定时，保护结束的首帧全黑即可确认。
            leave_garage(car);
            step(4, guard - 1U);
            o = step(31, 1);
            assert(c.start_seen && o.dispatch_next == (car == 1));
            leave_garage(car);
        }
        // 先见普通线 20 ms，再计右分支；分支本身不算起点。
        step(31, 0); o = step(31, COURSE_MARK_CONFIRM_MS);
        assert(!c.start_seen && !o.dispatch_next && c.state == COURSE_START);
        step(4, 1); step(4, COURSE_MARK_RELEASE_MS - 1U);
        // 4 号车此时已过起点保护期，用右分支验证窄线解锁条件。
        o = step(28, 1);
        assert(!c.armed && !c.start_seen && !o.dispatch_next && c.line_count == 1);
        o = mark(28);
        assert(!c.armed && !c.start_seen && !o.dispatch_next && c.line_count == 2);
        o = step(31, COURSE_MARK_GAP_MS - 1U);
        assert(!c.start_seen && !o.dispatch_next);
        o = step(31, 1); // 分支后没有普通线，满足事件间隔即可确认
        assert(c.start_seen && o.dispatch_next == (car == 1));
        leave_garage(car);
        mark(28);
        step(4, COURSE_MARK_GAP_MS);
        step(4, COURSE_MARK_RELEASE_MS);
        // 缺任一必要探头都不能确认；分支转横线时重新计时。
        step(5, 1); step(5, COURSE_MARK_CONFIRM_MS);
        step(17, 1); step(17, COURSE_MARK_CONFIRM_MS);
        step(20, 1); step(20, COURSE_MARK_CONFIRM_MS);
        step(28, 1); step(28, COURSE_MARK_CONFIRM_MS - 1U);
        // 三路、四路横线持续压黑也不能确认。
        const uint8_t partial[] = {21, 23, 29};
        for (unsigned j = 0; j < sizeof partial; ++j) {
            step(partial[j], 1); o = step(partial[j], COURSE_MARK_CONFIRM_MS);
            assert(c.armed && !c.start_seen && !o.dispatch_next && c.line_count == 2);
        }
        // 各探头分别留白一帧均不能触发，随后全黑首帧立即确认。
        for (unsigned bit = 0; bit < 5; ++bit) {
            o = step(31U ^ (1U << bit), 0);
            assert(!c.start_seen && !o.dispatch_next && c.state == COURSE_START);
        }
        o = step(31, 0);
        assert(c.start_seen && !c.finish_seen);
        if (car == 1) {
            assert(o.left == COURSE_SLOW_SPEED && o.right == COURSE_SLOW_SPEED);
        } else {
            assert(c.state == COURSE_HOLD && !o.left && !o.right && !o.follow);
            assert(!o.dispatch_next && !o.release_next);
            o = step(0, COURSE_LAP_TIMEOUT_MS + 1);
            assert(c.state == COURSE_HOLD && !c.searching && !o.left && !o.right);
            assert(c.start_seen && !c.finish_seen);
            released = true;
            o = step(31, 1);
            assert(o.left == COURSE_RUN_SPEED && o.right == COURSE_RUN_SPEED);
        }
        assert(c.lap_since == t && !o.release_next);
        assert(c.state==COURSE_LAP && o.dispatch_next==(car!=4));
        assert(c.line_count == 3); // 出库、右分支和起点
        o = step(31,1);
        assert(o.left == COURSE_RUN_SPEED && o.right == COURSE_RUN_SPEED);
        assert(!o.dispatch_next); // 同一横线不重复交棒
        assert(c.line_count == 3);
        mark(31); assert(c.state==COURSE_LAP); // 最短圈时过滤
        step(4,COURSE_MIN_LAP_MS);
        step(31,1); o = step(31,COURSE_MARK_CONFIRM_MS);
        assert(c.state == COURSE_LAP && !c.finish_seen && !o.release_next); // 终点仍需普通线解锁
        mark(21); mark(28); // 非全黑横线、右分支不算终点
        assert(c.start_seen && !c.finish_seen);
        assert(c.state==COURSE_LAP);
        o=step(31,1);
        assert(c.state==COURSE_LAP && !c.finish_seen && !o.release_next);
        o=step(31,COURSE_MARK_CONFIRM_MS); // 终点仍需持续全黑
        assert(c.state==COURSE_BAYS && o.release_next==(car!=4) && !o.dispatch_next);
        assert(c.start_seen && c.finish_seen);
        assert(o.left==COURSE_SLOW_SPEED && o.right==COURSE_SLOW_SPEED);
        o=step(31,200); assert(!c.bays && !o.release_next); // 终点保持全黑，不算库
        step(24,10); step(24,GARAGE_EDGE_CONFIRM_MS); // 终点尾沿
        assert(!c.bays);
        uint32_t after_finish = c.line_count;
        step(4,1); step(4,GARAGE_BAY_RELEASE_MS); // 曾回到主线，计数已开启
        step(28,1); step(31,1); // 候选被全黑横线打断
        step(28,1); step(28,GARAGE_EDGE_CONFIRM_MS); // 横线右侧尾沿
        step(15,1); step(15,GARAGE_BAY_RELEASE_MS); // 残余宽线不能解锁
        step(24,1); step(24,GARAGE_EDGE_CONFIRM_MS);
        assert(!c.armed && !c.bays && c.line_count==after_finish && c.state==COURSE_BAYS);
        const unsigned ord[]=COURSE_BAY_ORDINALS;
        assert(ord[car-1] == car);
        const unsigned off[]=COURSE_ENTRY_OFFSET_MS;
        for(unsigned n=1;n<=ord[car-1];n++) {
            uint32_t before = c.line_count;
            bool target = n==ord[car-1];
            step(4,GARAGE_BAY_GAP_MS); step(4,GARAGE_BAY_RELEASE_MS);
            o=step(16,1); // PA0 先到，候选期间保持慢速
            assert(o.left==COURSE_SLOW_SPEED && o.right==o.left);
            o=step(16,GARAGE_EDGE_WINDOW_MS+1U);
            assert(o.left==COURSE_SLOW_SPEED && o.right==o.left && c.line_count==before);
            step(4,1); step(4,GARAGE_BAY_RELEASE_MS);
            step(8,1); step(8,GARAGE_EDGE_CONFIRM_MS); // PA1 单独出现不计
            assert(c.line_count==before);
            if (n%2) {
                step(16,1); step(0,1); step(8,1); // 两路无重叠
                o=step(8,GARAGE_EDGE_CONFIRM_MS);
            } else {
                step(28,1); o=step(28,GARAGE_EDGE_CONFIRM_MS);
            }
            assert(c.line_count==before+1 && c.bays==n);
            if (!target) {
                assert(c.state==COURSE_BAYS && !o.release_next && !o.dispatch_next);
                step(28,100); assert(c.bays==n && c.line_count==before+1);
            }
        }
        const unsigned turn[]=COURSE_ENTRY_TURN_MS;
        if (off[car-1]) {
            assert(c.state==COURSE_OFFSET && !o.follow && o.left==COURSE_SLOW_SPEED && o.right==o.left);
            o=step(16,off[car-1]-1U);
            assert(c.state==COURSE_OFFSET && !o.follow && o.left==COURSE_SLOW_SPEED && o.right==o.left);
            o=step(24,1);
        }
        if (turn[car-1]) {
            assert(c.state==COURSE_ENTRY_TURN && !o.follow && o.left==GARAGE_EXIT_PIVOT_PWM && o.right==-o.left);
            o=step(31,turn[car-1]-1U); // 转完之前全黑不停车
            assert(c.state==COURSE_ENTRY_TURN && o.left==GARAGE_EXIT_PIVOT_PWM && o.right==-o.left);
            o=step(0,1);
        }
        assert(c.state == COURSE_PARK && !o.follow && o.left == GARAGE_PARK_PWM && o.right == o.left);
        o = step(0, 5000); // 超过原定时直行时间，全白仍继续前进
        assert(c.state == COURSE_PARK && !c.searching && o.left == GARAGE_PARK_PWM && o.right == o.left);
        for (unsigned mask = 0; mask < 31; ++mask) {
            o = step(mask, 1);
            assert(c.state == COURSE_PARK && !o.follow && !c.searching);
            assert(!o.dispatch_next && !o.release_next && o.left > 0 && o.right > 0);
            switch (mask & 0x11U) {
            case 0x01U: assert(o.left > o.right); break; // 左外压线，向右
            case 0x10U: assert(o.left < o.right); break; // 右外压线，向左
            default: assert(o.left == GARAGE_PARK_PWM && o.right == o.left); break;
            }
        }
        o = step(31, 0); // 五路全黑当帧停车
        assert(c.state==COURSE_DONE && !o.follow && !o.left && !o.right);
        assert(c.start_seen && c.finish_seen && c.exit_line_ms == 457);
        o = step(0,100);
        assert(c.state == COURSE_DONE && !o.left && !o.right && !o.dispatch_next);
        printf("car %u: complete route, ordinal %u, rollover OK\n",car,ord[car-1]);
    }
    // 右转结束的首帧已到库底，直接停车。
    Course_Init(&c, 1, t);
    c.state = COURSE_ENTRY_TURN;
    const unsigned turn[] = COURSE_ENTRY_TURN_MS;
    CourseOutput parked = step(31, turn[0]);
    assert(c.state == COURSE_DONE && !parked.left && !parked.right && !parked.follow);
    Course_Init(&c,1,t);
    c.state=COURSE_OFFSET; c.bays=1; c.last_event=t;
    step(4,1); step(4,GARAGE_BAY_RELEASE_MS);
    step(24,GARAGE_BAY_GAP_MS); CourseOutput o=step(24,GARAGE_EDGE_CONFIRM_MS);
    assert(c.fault==COURSE_NO_FAULT && c.bays==1 && o.left>0);
    Course_Init(&c,1,t);
    o=step(0,GARAGE_EXIT_TIMEOUT_MS);
    assert(c.fault==COURSE_EXIT_TIMEOUT && !o.left && !o.right);
    for (unsigned car = 1; car <= 4; car++) {
        Course_Init(&c, car, t);
        reach_exit_line();
    }
    Course_Init(&c,1,t);
    reach_exit_line(); step(31,GARAGE_EXIT_ADVANCE_MS);
    o=step(31,GARAGE_TURN_TIMEOUT_MS);
    assert(c.fault==COURSE_TURN_TIMEOUT && !o.left && !o.right);
    Course_Init(&c,1,t);
    reach_exit_line(); step(31,GARAGE_EXIT_ADVANCE_MS);
    step(0,1); step(0,0);
    o=step(0,GARAGE_TURN_TIMEOUT_MS);
    assert(c.fault==COURSE_TURN_TIMEOUT && !o.left && !o.right);
    leave_garage(1);
    assert(!mark(28).dispatch_next);
    assert(mark(31).dispatch_next && c.state==COURSE_LAP);
    leave_garage(2);
    released = true; // 前车先到终点，仍须找到起点才允许出发
    o = mark(31);
    assert(c.state == COURSE_HOLD && !o.left && !o.right && !o.dispatch_next);
    o = step(21, 1);
    assert(c.state == COURSE_LAP && o.dispatch_next && c.lap_since == t);
    leave_garage(1);step(4,COURSE_START_SEARCH_MS);assert(c.fault==COURSE_START_TIMEOUT);
    leave_garage(1);
    o=step(1,1);assert(o.follow && o.error==-4);
    o=step(16,1);assert(o.follow && o.error==4);
    o=step(2,1);assert(o.follow && o.error==-2);
    o=step(0,1);assert(!c.searching && o.follow && o.error==-2);
    mark(31);
    uint32_t lines=c.line_count, lap=c.lap_since;
    o=step(0,COURSE_LOSS_FILTER_MS);
    assert(c.searching && !o.follow && o.left==COURSE_RUN_SPEED && o.right==o.left+10);
    o=step(0,120000);
    assert(c.state==COURSE_LAP && c.fault==0 && c.searching && !o.dispatch_next);
    o=step(4,1);assert(!c.searching && o.follow && o.left==COURSE_RUN_SPEED);
    step(4,1);o=step(4,COURSE_MARK_CONFIRM_MS);
    assert(!c.searching && o.follow && c.state==COURSE_LAP && c.fault==0);
    assert(c.line_count==lines && c.lap_since-lap>=120000U);
    // 搜索起点阶段同样暂停计时，不能在恢复后立刻触发F3。
    leave_garage(1); o=step(0,COURSE_LOSS_FILTER_MS);
    assert(c.searching && !o.follow && o.left==COURSE_SLOW_SPEED && o.right==o.left+10);
    step(0,120000);
    step(4,1);o=step(4,COURSE_MARK_CONFIRM_MS);
    assert(c.state==COURSE_START && !c.fault && o.follow);
    assert(mark(31).dispatch_next);
    leave_garage(1);mark(31);step(4,COURSE_LAP_TIMEOUT_MS);assert(c.fault==COURSE_LAP_TIMEOUT);
    Course_Init(&c,1,t);
    c.state=COURSE_BAYS;
    o=step(0,COURSE_LOSS_FILTER_MS-1U);
    assert(o.follow && !c.searching && o.left==COURSE_SLOW_SPEED && o.right==o.left);
    o=step(0,1);
    assert(c.searching && !o.follow && o.left==COURSE_SLOW_SPEED && o.right==o.left+10);
    o=step(0,1000);
    assert(o.left==COURSE_SLOW_SPEED && o.right==o.left+10);
    o=step(4,1);
    assert(!c.searching && o.follow && o.left==COURSE_SLOW_SPEED && o.right==o.left);
    puts("garage differential turns and timeouts, PID corrections, left search, glitch rejection, resumed tracking and paused timers OK");
}
