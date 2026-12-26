#include "course.h"
#include "course_config.h"

static const uint32_t entry_offset[4] = COURSE_ENTRY_OFFSET_MS;
static const uint32_t entry_turn[4] = COURSE_ENTRY_TURN_MS;
static const uint32_t park_drive[4] = COURSE_PARK_DRIVE_MS;
static const uint8_t ordinals[4] = COURSE_BAY_ORDINALS;

static void enter(Course *c, CourseState state, uint32_t now)
{
    c->state = state;
    c->since = now;
    c->armed = c->clearing = c->timing_mark = false;
    c->last_line = now;
}
void Course_Fail(Course *c, CourseFault fault, uint32_t now)
{
    c->fault = fault;
    enter(c, COURSE_FAULT, now);
}
void Course_Init(Course *c, uint8_t car, uint32_t now)
{
    *c = (Course){0};
    c->car = car;
    if (car < 1 || car > 4) { Course_Fail(c, COURSE_EXIT_TIMEOUT, now); return; }
    enter(c, COURSE_EXIT, now);
}
/* 一条标志只产生一个事件，必须先见普通线/白底再允许下一次触发。 */
static bool event(Course *c, uint8_t kind, uint32_t now)
{
    if (!kind) {
        c->timing_mark = false;
        if (!c->clearing) { c->clear_since = now; c->clearing = true; }
        if (now - c->clear_since >= COURSE_MARK_RELEASE_MS) c->armed = true;
        return false;
    }
    c->clearing = false;
    if (!c->armed) return false;
    if (!c->timing_mark || c->mark != kind) {
        c->timing_mark = true; c->mark = kind; c->mark_since = now;
    }
    if (now - c->mark_since < COURSE_MARK_CONFIRM_MS ||
        (c->have_event && now - c->last_event < COURSE_MARK_GAP_MS)) return false;
    c->have_event = true; c->last_event = now; c->armed = false;
    if (c->line_count != UINT32_MAX) c->line_count++;
    return true;
}
char Course_StateCode(CourseState state)
{
    static const char codes[] = "WEATSLBOIPDF";
    return state <= COURSE_FAULT ? codes[state] : '?';
}
const char *Course_StateName(CourseState state)
{
    static const char names[][6] = {
        "WAIT ", "EXIT ", "ALIGN", "TURN ", "START", "LAP  ",
        "BAYS ", "SHIFT", "DOCK ", "PARK ", "DONE ", "FAULT"
    };
    return (unsigned)state <= COURSE_FAULT ? names[state] : "FAULT";
}
CourseOutput Course_Update(Course *c, uint8_t mask, uint32_t now)
{
    CourseOutput out = {0};
    /* 仅正常循迹阶段丢线时向左搜线，出入库白区不触发。 */
    bool tracking = c->state == COURSE_START || c->state == COURSE_LAP ||
                    c->state == COURSE_BAYS || c->state == COURSE_OFFSET;
    if (tracking && !mask) {
        c->timing_mark = false;
        if (!c->searching && now - c->last_line < COURSE_LOSS_FILTER_MS) {
            out.follow = true;
            out.error = c->last_error;
            out.left = out.right = c->state == COURSE_LAP ? COURSE_RUN_SPEED : COURSE_SLOW_SPEED;
            return out;
        }
        if (!c->searching) {
            c->searching = true;
            c->recovery_since = c->last_line;
            c->armed = c->clearing = false;
        }
        out.left = -COURSE_SEARCH_SPEED;
        out.right = COURSE_SEARCH_SPEED;
        return out;
    }
    if (tracking && c->searching) {
        uint32_t paused = now - c->recovery_since;
        c->since += paused;
        if (c->state == COURSE_LAP) c->lap_since += paused;
        c->searching = false;
    }
    uint32_t elapsed = now - c->since;
    bool cross = (mask & COURSE_CROSS_MASK) == COURSE_CROSS_MASK;
    bool branch = !cross && (mask & COURSE_BRANCH_MASK) == COURSE_BRANCH_MASK && !(mask & 1U);
    uint8_t kind = cross ? 1U : branch ? 2U : 0U;
    unsigned i = c->car >= 1 && c->car <= 4 ? c->car - 1U : 0U;
    switch (c->state) {
    case COURSE_EXIT:
        if (!mask) {
            out.left = out.right = COURSE_SLOW_SPEED;
            break;
        }
        /* 仅出库首帧见黑直接转，起终点和库线仍走事件确认。 */
        c->line_count++;
        /* fall through */
    case COURSE_EXIT_ADVANCE:
        enter(c, COURSE_EXIT_TURN, now);
        c->turn_left_line = false;
        c->turn_wide = cross;
        /* fall through */
    case COURSE_EXIT_TURN:
        /* 宽线变窄或中心离线再回线时，当帧交给PID。 */
        out.left = COURSE_EXIT_TURN_PWM;
        // out.right = -COURSE_EXIT_TURN_PWM;
        out.right = -COURSE_EXIT_TURN_PWM - 5;
        if (!(mask & 4U)) c->turn_left_line = true;
        if (cross) c->turn_wide = true;
        if ((!c->turn_left_line && !c->turn_wide) || (mask != 4U && mask != 6U && mask != 12U)) break;
        enter(c, COURSE_START, now);
        elapsed = 0;
        /* fall through */
    case COURSE_START:
    case COURSE_LAP:
    case COURSE_BAYS:
    case COURSE_OFFSET:
        out.follow = true;
        out.left = out.right = c->state == COURSE_LAP ? COURSE_RUN_SPEED : COURSE_SLOW_SPEED;
        /* 横线和分支上直行，避免PID被宽线拉进邻库。 */
        if (kind) { out.error = c->last_error = 0; c->last_line = now; }
        else if (mask) {
            static const int8_t errors[32] = {
                 0,-4,-2,-3,0,0,-1,-5,2,0,0,0,1,0,0,-6,
                 4,0,0,0,0,0,0,0,3,0,0,0,5,0,6,0
            };
            out.error = c->last_error = errors[mask & 31U]; c->last_line = now;
        }
        if (c->state == COURSE_START) {
            if (event(c, kind, now) && cross) {
                out.handoff = c->car != 4 && COURSE_TEST_STOP == 0;
                enter(c, COURSE_LAP, now); c->lap_since = now;
                if (COURSE_TEST_STOP == 1) enter(c, COURSE_DONE, now);
            } else if (elapsed >= COURSE_START_SEARCH_MS) Course_Fail(c, COURSE_START_TIMEOUT, now);
        } else if (c->state == COURSE_LAP) {
            if (now - c->lap_since < COURSE_MIN_LAP_MS) {
                c->armed = c->clearing = c->timing_mark = false;
            } else if (event(c, kind, now) && cross) {
                enter(c, COURSE_TEST_STOP == 2 ? COURSE_DONE : COURSE_BAYS, now);
            }
            if (elapsed >= COURSE_LAP_TIMEOUT_MS) Course_Fail(c, COURSE_LAP_TIMEOUT, now);
        } else if (c->state == COURSE_BAYS) {
            if (event(c, kind, now) && branch && ++c->bays == ordinals[i]) enter(c, COURSE_OFFSET, now);
            else if (elapsed >= COURSE_GARAGE_SEARCH_MS) Course_Fail(c, COURSE_BAYS_TIMEOUT, now);
        } else if (c->state == COURSE_OFFSET && elapsed >= entry_offset[i]) enter(c, COURSE_ENTRY_TURN, now);
        break;
    case COURSE_ENTRY_TURN:
        out.left = COURSE_TURN_SPEED; out.right = -COURSE_TURN_SPEED;
        if (elapsed >= entry_turn[i]) enter(c, COURSE_PARK, now);
        break;
    case COURSE_PARK:
        out.left = out.right = COURSE_SLOW_SPEED;
        if (elapsed >= park_drive[i]) enter(c, COURSE_DONE, now);
        break;
    default: break;
    }
    if (c->state == COURSE_DONE || c->state == COURSE_FAULT) out = (CourseOutput){0};
    return out;
}
