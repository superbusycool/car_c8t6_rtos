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
    step(0, 1); step(31, 1); step(31, COURSE_MARK_CONFIRM_MS);
    assert(c.state == COURSE_EXIT_TURN);
    step(31, 5000); assert(c.state == COURSE_EXIT_TURN); // 旧横线不能结束转向
    step(0,1); step(0,COURSE_MARK_CONFIRM_MS);
    CourseOutput first = step(4,1);
    assert(first.follow && first.left == COURSE_SLOW_SPEED && first.right == COURSE_SLOW_SPEED);
    step(4,COURSE_MARK_CONFIRM_MS);
    assert(c.state == COURSE_START);
}
int main(void)
{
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
        mark(31); assert(c.state==COURSE_BAYS);
        step(31,200); assert(!c.bays); // 终点保持全黑，不算库
        const unsigned ord[]=COURSE_BAY_ORDINALS;
        for(unsigned n=1;n<=ord[car-1];n++) {
            uint32_t before = c.line_count;
            mark(28);
            assert(c.line_count == before + 1);
            assert(c.bays==n);
            assert(c.state==(n==ord[car-1]?COURSE_OFFSET:COURSE_BAYS));
            if(c.state==COURSE_BAYS) {step(28,100);assert(c.bays==n && c.line_count==before+1);}
        }
        const unsigned off[]=COURSE_ENTRY_OFFSET_MS;
        const unsigned turn[]=COURSE_ENTRY_TURN_MS;
        const unsigned drive[]=COURSE_PARK_DRIVE_MS;
        step(4,off[car-1]); assert(c.state==COURSE_ENTRY_TURN);
        o=step(0,turn[car-1]-1U); assert(c.state==COURSE_ENTRY_TURN && o.left==COURSE_TURN_SPEED && o.right==-COURSE_TURN_SPEED);
        step(0,1);assert(c.state==COURSE_PARK);
        o=step(0,1);assert(o.left==COURSE_SLOW_SPEED && o.right==COURSE_SLOW_SPEED);
        o=step(0,drive[car-1]);assert(c.state==COURSE_DONE && !o.left && !o.right);
        o = step(31,100);
        assert(!o.left && !o.right && !o.handoff);
        printf("car %u: complete route, ordinal %u, rollover OK\n",car,ord[car-1]);
    }
    Course_Init(&c,1,t);
    CourseOutput o=step(0,120000);assert(c.state==COURSE_EXIT && o.left>0 && c.fault==0);
    o=step(31,1);
    assert(c.state==COURSE_EXIT_TURN && o.left==COURSE_EXIT_TURN_PWM && o.right==-COURSE_EXIT_TURN_PWM);
    step(31,120000);assert(c.state==COURSE_EXIT_TURN && c.fault==0);
    step(0,1);step(0,COURSE_MARK_CONFIRM_MS);
    step(1,1);o=step(1,COURSE_MARK_CONFIRM_MS);
    assert(c.state==COURSE_EXIT_TURN && !o.follow);
    o=step(6,1);assert(c.state==COURSE_START && o.follow && o.error==-1);
    Course_Init(&c,1,t);
    step(31,1);step(31,COURSE_MARK_CONFIRM_MS);
    o=step(12,1);assert(c.state==COURSE_START && o.follow && o.error==1);
    Course_Init(&c,1,t);
    o=step(4,0);
    assert(c.state==COURSE_EXIT_TURN && o.left==COURSE_EXIT_TURN_PWM && o.right==-COURSE_EXIT_TURN_PWM);
    o=step(4,1);
    assert(o.left==-o.right && o.left>0 && c.line_count==1);
    assert(c.state==COURSE_EXIT_TURN);
    step(8,1);o=step(4,1);assert(c.state==COURSE_START && o.follow);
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
    puts("immediate pivot, PID corrections, left search, glitch rejection, resumed tracking and paused timers OK");
}
