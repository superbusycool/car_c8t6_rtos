#include "course.h"
#include "course_config.h"
#include <assert.h>
#include <stdio.h>
static Course c;
static uint32_t t;
static CourseOutput step(uint8_t mask, uint32_t delta)
{
    t += delta;
    return Course_Update(&c, mask, t);
}
static CourseOutput mark(uint8_t mask)
{
    step(4, COURSE_MARK_GAP_MS + COURSE_MARK_RELEASE_MS);
    step(4, COURSE_MARK_RELEASE_MS);
    step(mask, 1);
    return step(mask, COURSE_MARK_CONFIRM_MS);
}
static void leave_garage(unsigned car)
{
    Course_Init(&c, car, t);
    CourseOutput o = step(4, 1);
    assert(c.state == COURSE_EXIT && o.left == o.right && o.left == GARAGE_EXIT_APPROACH_PWM);
    step(31, 0); step(0, 0);
    assert(c.state == COURSE_EXIT && !c.line_count);
    step(31, 0); o = step(31, 0);
    assert(c.state == COURSE_EXIT_ADVANCE && o.left == o.right && !o.follow);
    o = step(0, GARAGE_EXIT_ADVANCE_MS - 1U);
    assert(c.state == COURSE_EXIT_ADVANCE && o.left == GARAGE_EXIT_APPROACH_PWM && o.right == o.left);
    o = step(0, 1);
    assert(c.state == COURSE_EXIT_TURN && !o.follow);
    assert(o.left == GARAGE_EXIT_PIVOT_PWM && o.right == -GARAGE_EXIT_PIVOT_PWM);
    assert(o.left > 0 && o.left == -o.right);
    step(4, 300); step(4, 0); // 只有中心信号不算对正
    step(16, 0); step(0, 0); step(4, 0); step(4, 0);
    assert(c.state == COURSE_EXIT_TURN);
    step(16, 0); o = step(4, 0);
    assert(c.state == COURSE_EXIT_TURN && !o.follow);
    CourseOutput first = step(4, 0);
    assert(first.follow && first.left == COURSE_SLOW_SPEED && first.right == COURSE_SLOW_SPEED);
    step(4,COURSE_MARK_CONFIRM_MS);
    assert(c.state == COURSE_START);
}
int main(void)
{
    Course_Init(&c,1,t);
    step(31,0); step(31,0); step(31,GARAGE_EXIT_ADVANCE_MS);
    step(12,0); step(12,0); // 横线收窄不能直接结束转向
    assert(c.state==COURSE_EXIT_TURN);
    step(8,0);
    step(12,0); step(4,0);
    assert(c.state==COURSE_START); // 前移结束后按探头状态对线
    for(unsigned car=1;car<=4;car++) {
        t=UINT32_MAX-1000;
        leave_garage(car);
        assert(c.line_count == 1); // 出库首次找到主线，只计一次
        CourseOutput o = step(6,1);
        assert(o.follow && o.error == -1 && o.left == COURSE_SLOW_SPEED && o.right == COURSE_SLOW_SPEED);
        o = mark(28);
        assert(c.state == COURSE_START && !o.handoff && o.left == COURSE_SLOW_SPEED);
        o = mark(31);
        // 确认起点的这一帧仍用慢速，下一帧才用绕圈速度。
        assert(o.left == COURSE_SLOW_SPEED && o.right == COURSE_SLOW_SPEED);
        assert(c.state==COURSE_LAP && o.handoff==(car!=4));
        assert(c.line_count == 3); // 出库、途中右分支、起点
        o = step(31,1);
        assert(o.left == COURSE_RUN_SPEED && o.right == COURSE_RUN_SPEED);
        assert(!o.handoff); // 同一横线不重复交棒
        assert(c.line_count == 3);
        mark(31); assert(c.state==COURSE_LAP); // 最短圈时过滤
        step(4,COURSE_MIN_LAP_MS);
        mark(21); mark(28); // 非全黑横线、右分支不算终点
        assert(c.state==COURSE_LAP);
        o=mark(31); // 首次有效全黑即切换至找库
        assert(c.state==COURSE_BAYS);
        assert(o.left==GARAGE_SEARCH_PWM && o.right==GARAGE_SEARCH_PWM);
        step(31,200); assert(!c.bays); // 终点保持全黑，不算库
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
            o=step(16,1); // PA0 先到，仅在目标库撤销动力
            assert(o.left==(target ? 0 : GARAGE_SEARCH_PWM) && o.right==o.left);
            o=step(16,GARAGE_EDGE_WINDOW_MS+1U);
            assert(o.left==GARAGE_SEARCH_PWM && o.right==o.left && c.line_count==before);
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
                assert(c.state==COURSE_BAYS);
                step(28,100); assert(c.bays==n && c.line_count==before+1);
            }
        }
        const unsigned turn[]=COURSE_ENTRY_TURN_MS;
        const unsigned drive[]=COURSE_PARK_DRIVE_MS;
        const unsigned angle[]=COURSE_ENTRY_ANGLE_DEG;
        unsigned duration=(turn[car-1]*angle[car-1]+45U)/90U;
        if (off[car-1]) {
            o=step(4,off[car-1]-1U);
            assert(c.state==COURSE_OFFSET && !o.follow && o.left==GARAGE_DRIVE_PWM && o.right==o.left);
            o=step(4,1);
        }
        assert(c.state==COURSE_ENTRY_TURN && o.left==GARAGE_EXIT_PIVOT_PWM && o.right==-o.left);
        o=step(31,duration-1U); assert(c.state==COURSE_ENTRY_TURN && o.right==-o.left);
        o=step(31,1);assert(c.state==COURSE_PARK && o.left==GARAGE_PARK_PWM && o.right==GARAGE_PARK_PWM);
        o=step(0,1);assert(o.left==GARAGE_PARK_PWM && o.right==GARAGE_PARK_PWM);
        o=step(1,1);assert(o.left>o.right && o.right>0);
        o=step(16,1);assert(o.right>o.left && o.left>0);
        o=step(31,1);assert(!o.left && !o.right);
        o=step(0,1);assert(o.left>0 && o.right>0);
        if (car==1) o=step(0,drive[car-1]);
        else {step(31,1); o=step(31,GARAGE_PARK_STOP_MS);}
        assert(c.state==COURSE_DONE && !o.left && !o.right);
        o = step(31,100);
        assert(!o.left && !o.right && !o.handoff);
        printf("car %u: complete route, ordinal %u, rollover OK\n",car,ord[car-1]);
    }
    Course_Init(&c,1,t);
    c.state=COURSE_OFFSET; c.bays=1; c.last_event=t;
    step(4,1); step(4,GARAGE_BAY_RELEASE_MS);
    step(24,GARAGE_BAY_GAP_MS); CourseOutput o=step(24,GARAGE_EDGE_CONFIRM_MS);
    assert(c.fault==COURSE_NO_FAULT && c.bays==1 && o.left>0);
    Course_Init(&c,1,t);
    o=step(0,GARAGE_EXIT_TIMEOUT_MS);
    assert(c.fault==COURSE_EXIT_TIMEOUT && !o.left && !o.right);
    Course_Init(&c,1,t);
    step(31,1); step(31,0); step(31,GARAGE_EXIT_ADVANCE_MS);
    o=step(31,GARAGE_TURN_TIMEOUT_MS);
    assert(c.fault==COURSE_TURN_TIMEOUT && !o.left && !o.right);
    Course_Init(&c,1,t);
    step(31,1); step(31,0); step(31,GARAGE_EXIT_ADVANCE_MS);
    step(0,1); step(0,0);
    o=step(0,GARAGE_TURN_TIMEOUT_MS);
    assert(c.fault==COURSE_TURN_TIMEOUT && !o.left && !o.right);
    leave_garage(1);
    assert(!mark(28).handoff);
    assert(mark(31).handoff && c.state==COURSE_LAP);
    leave_garage(1);step(4,COURSE_START_SEARCH_MS);assert(c.fault==COURSE_START_TIMEOUT);
    leave_garage(1);
    o=step(1,1);assert(o.follow && o.error==-4);
    o=step(16,1);assert(o.follow && o.error==4);
    o=step(2,1);assert(o.follow && o.error==-2);
    o=step(0,1);assert(!c.searching && o.follow && o.error==-2);
    mark(31);
    uint32_t lines=c.line_count, lap=c.lap_since;
    o=step(0,COURSE_LOSS_FILTER_MS);
    assert(c.searching && !o.follow && o.left==-COURSE_SEARCH_SPEED && o.right==COURSE_SEARCH_SPEED);
    o=step(0,120000);
    assert(c.state==COURSE_LAP && c.fault==0 && c.searching && !o.handoff);
    o=step(4,1);assert(!c.searching && o.follow && o.left==COURSE_RUN_SPEED);
    step(4,1);o=step(4,COURSE_MARK_CONFIRM_MS);
    assert(!c.searching && o.follow && c.state==COURSE_LAP && c.fault==0);
    assert(c.line_count==lines && c.lap_since-lap>=120000U);
    // 搜索起点阶段同样暂停计时，不能在恢复后立刻触发F3。
    leave_garage(1);step(0,COURSE_LOSS_FILTER_MS);step(0,120000);
    step(4,1);o=step(4,COURSE_MARK_CONFIRM_MS);
    assert(c.state==COURSE_START && !c.fault && o.follow);
    assert(mark(31).handoff);
    leave_garage(1);mark(31);step(4,COURSE_LAP_TIMEOUT_MS);assert(c.fault==COURSE_LAP_TIMEOUT);
    puts("garage differential turns and timeouts, PID corrections, left search, glitch rejection, resumed tracking and paused timers OK");
}
