/* Build with -DCOURSE_TEST_TRACK=1 and modules/Src/course.c. */
#include "course.h"
#include "course_config.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    assert(COURSE_TEST_TRACK == 1);
    for (unsigned car = 1; car <= 4; car++) {
        Course c;
        Course_Init(&c, car, 0);
        assert(c.state == COURSE_TRACK && strcmp(Course_StateName(c.state), "TRACK") == 0);
        CourseOutput o = Course_Update(&c, 6, 1, false);
        assert(o.follow && o.error == -1 && o.left == COURSE_RUN_SPEED && o.right == o.left);
        uint32_t now = COURSE_LAP_TIMEOUT_MS + 1;
        for (unsigned mask = 1; mask <= 31; mask++) {
            o = Course_Update(&c, mask, now++, true);
            assert(o.follow && !o.dispatch_next && !o.release_next);
        }
        now += COURSE_MARK_CONFIRM_MS;
        o = Course_Update(&c, 31, now, true);
        assert(o.follow && !o.dispatch_next && !o.release_next && !c.start_seen && !c.finish_seen);
        assert(c.state == COURSE_TRACK && !c.fault && !c.line_count);
        now += COURSE_LOSS_FILTER_MS;
        o = Course_Update(&c, 0, now, false);
        assert(c.searching && !o.follow && o.left == COURSE_RUN_SPEED);
        assert(o.right == o.left + COURSE_SEEK_RIGHT_BOOST);
        if (car % 2) {
            o = Course_Update(&c, 4, ++now, false);
            assert(!c.searching && o.follow && !o.error);
        }
        now += COURSE_LAP_TIMEOUT_MS;
        o = Course_Update(&c, car % 2 ? 31 : 0, now, false);
        assert(c.state == COURSE_TRACK && o.left > 0 && o.right > 0);
        o = Course_Update(&c, 4, ++now, false);
        assert(c.state == COURSE_TRACK && !c.searching && o.follow);
        Course_Init(&c, car, 0);
        Course_Fail(&c, COURSE_ADC_FAULT, 1);
        o = Course_Update(&c, 4, 3, false);
        assert(c.state == COURSE_FAULT && !o.left && !o.right);
    }
    puts("Track test mode: cars 1-4, PID inputs, marks, SEEK, continuous running and fault OK");
}
