#include "course.h"
#include "course_config.h"

static const uint32_t start_guard[4] = COURSE_START_GUARD_MS;
static const uint32_t entry_offset[4] = COURSE_ENTRY_OFFSET_MS;
static const uint32_t entry_turn[4] = COURSE_ENTRY_TURN_MS;
static const uint8_t ordinals[4] = COURSE_BAY_ORDINALS;

static void enter(Course *c, CourseState state, uint32_t now)
{
    c->state = state;
    c->previous_black = false;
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
    c->exit_line_ms = UINT32_MAX;
    if (car < 1 || car > 4) { Course_Fail(c, COURSE_EXIT_TIMEOUT, now); return; }
    enter(c, COURSE_TEST_TRACK ? COURSE_TRACK : COURSE_EXIT, now);
}

/* 起点全黑单帧确认，右分支和终点仍需普通线解锁及稳定计时。 */
static bool event(Course *c, uint8_t kind, uint32_t now)
{
    if (!kind) {
        c->timing_mark = false;
        if (!c->clearing) { c->clear_since = now; c->clearing = true; }
        if (now - c->clear_since >= COURSE_MARK_RELEASE_MS) c->armed = true;
        return false;
    }
    c->clearing = false;
    bool start_line = c->state == COURSE_START && kind == 1U;
    if (!start_line && !c->armed) return false;
    if (!c->timing_mark || c->mark != kind) {
        c->timing_mark = true; c->mark = kind; c->mark_since = now;
    }
    if ((!start_line && now - c->mark_since < COURSE_MARK_CONFIRM_MS) ||
        (c->have_event && now - c->last_event < COURSE_MARK_GAP_MS)) return false;
    c->have_event = true; c->last_event = now; c->armed = false;
    if (c->line_count != UINT32_MAX) c->line_count++;
    return true;
}
char Course_StateCode(CourseState state)
{
    static const char codes[] = "WEATSHLBOIPRDF";
    return state <= COURSE_FAULT ? codes[state] : '?';
}
const char *Course_StateName(CourseState state)
{
    static const char names[][6] = {
        "WAIT ", "EXIT ", "ALIGN", "TURN ", "START", "HOLD ", "LAP  ",
        "BAYS ", "SHIFT", "DOCK ",  "PARK ", "TRACK", "DONE ", "FAULT"
    };
    return (unsigned)state <= COURSE_FAULT ? names[state] : "FAULT";
}
/* 出入库独立差速控制，不调用巡线 PID，不写巡线误差。 */
static CourseOutput garage_turn(void)
{
    return (CourseOutput){.left = GARAGE_EXIT_PIVOT_PWM, .right = -GARAGE_EXIT_PIVOT_PWM};
}

/* PA0（右外）先触发，PA1（右内）可在后续帧独立确认。 */
static bool bay_edge(uint8_t mask)
{
    return (mask & 0x10U) && !(mask & 0x01U);
}

static bool bay_event(Course *c, uint8_t mask, uint32_t now)
{
    /* 终点全黑或横线再次出现：撤销候选并锁住计数，右侧尾沿不算库线。 */
    if ((mask & COURSE_CROSS_MASK) == COURSE_CROSS_MASK) {
        c->armed = c->clearing = c->timing_mark = false;
        return false;
    }
    /* 只允许普通窄主线连续稳定后解锁；全白和残余宽线都不算。 */
    if (!c->armed) {
        if (mask != 4U && mask != 6U && mask != 12U) {
            c->clearing = false;
        } else if (!c->clearing) {
            c->clearing = true;
            c->clear_since = now;
        } else if (now - c->clear_since >= GARAGE_BAY_RELEASE_MS) {
            c->armed = true;
        }
        return false;
    }
    if (!c->timing_mark) {
        if (!bay_edge(mask)) return false;
        c->timing_mark = true;
        c->mark_since = now;
        c->bay_inner_black = false;
    }
    /* 超时或左外压黑时取消候选，回到窄主线后再解锁。 */
    if ((mask & 0x01U) || now - c->mark_since > GARAGE_EDGE_WINDOW_MS) {
        c->armed = c->clearing = c->timing_mark = false;
        return false;
    }
    if (!(mask & 0x08U)) {
        c->bay_inner_black = false;
        return false;
    }
    if (!c->bay_inner_black) {
        c->bay_inner_black = true;
        c->bay_inner_since = now;
    }
    if (now - c->bay_inner_since < GARAGE_EDGE_CONFIRM_MS) return false;
    c->armed = c->clearing = c->timing_mark = false;
    if (c->bays && now - c->last_event < GARAGE_BAY_GAP_MS) {
        /* 保留相邻库线间隔过滤，过早的候选不计数、不停车。 */
        // Course_Fail(c, COURSE_BAY_CONFLICT, now);
        return false;
    }
    c->last_event = now;
    return true;
}

/* 前移和原地右转按时间执行，转完后才根据库线纠偏和停车。 */
static CourseOutput entry_update(Course *c, uint8_t mask, uint32_t now, unsigned i)
{
    if (c->state == COURSE_OFFSET) {
        if (now - c->since < entry_offset[i]) {
            return (CourseOutput){.left = COURSE_SLOW_SPEED, .right = COURSE_SLOW_SPEED};
        }
        enter(c, COURSE_ENTRY_TURN, now);
    }
    if (c->state == COURSE_ENTRY_TURN) {
        if (now - c->since < entry_turn[i]) return garage_turn();
        enter(c, COURSE_PARK, now);
    }
    if (mask == 0x1FU) {
        enter(c, COURSE_DONE, now);
        return (CourseOutput){0};
    }

    /* 库线是边界，左外压线向右避让，右外压线向左避让。 */
    bool left_black = (mask & 0x01U) != 0;
    bool right_black = (mask & 0x10U) != 0;
    int correction = 0;
    if (left_black && !right_black) correction = GARAGE_PARK_CORRECTION_PWM;
    if (right_black && !left_black) correction = -GARAGE_PARK_CORRECTION_PWM;
    return (CourseOutput){.left = GARAGE_PARK_PWM + correction,
                          .right = GARAGE_PARK_PWM - correction};
}

/* 出库线单独使用连续两帧五路全黑。 */
static bool exit_line_confirmed(Course *c, uint8_t mask)
{
    bool black = mask == 0x1FU;
    bool confirmed = black && c->previous_black;
    c->previous_black = black;
    return confirmed;
}

static void start_lap(Course *c, CourseOutput *out, uint32_t now)
{
    enter(c, COURSE_LAP, now);
    c->lap_since = now;
    out->dispatch_next = c->car < 4 && COURSE_TEST_STOP == 0;
}

CourseOutput Course_Update(Course *c, uint8_t mask, uint32_t now, bool released)
{
    CourseOutput out = {0};
    /* 仅正常循迹阶段丢线时向左搜线，出入库白区不触发。 */
    bool run_speed = c->state == COURSE_LAP || c->state == COURSE_TRACK;
    bool tracking = c->state == COURSE_START || run_speed ||
                    c->state == COURSE_BAYS;
    /* 候选窗口内允许两探头信号之间短暂全白，不让搜线动作打断确认。 */
    bool pending_edge = c->state == COURSE_BAYS && c->timing_mark;
    if (tracking && !mask && !pending_edge) {
        out.left = out.right = run_speed ? COURSE_RUN_SPEED : COURSE_SLOW_SPEED;
        c->timing_mark = false;
        if (!c->searching && now - c->last_line < COURSE_LOSS_FILTER_MS) {
            out.follow = true;
            out.error = c->last_error;
            return out;
        }
        if (!c->searching) {
            c->searching = true;
            c->recovery_since = c->last_line;
            c->armed = c->clearing = false;
        }
        out.right += COURSE_SEEK_RIGHT_BOOST;
        if (out.right > 99) out.right = 99;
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
    /* 仅数库阶段屏蔽右分隔线的纠偏，起点和绕圈仍用原标志规则。 */
    if (c->state == COURSE_BAYS && !cross && (bay_edge(mask) || pending_edge)) kind = 2U;
    switch (c->state) {
    case COURSE_HOLD:
        /* 停车期间不搜线、不计圈时。放行首帧直行离开横线。 */
        if (released) {
            start_lap(c, &out, now);
            out.left = out.right = COURSE_RUN_SPEED;
        }
        break;
    case COURSE_EXIT:
        if (elapsed >= GARAGE_EXIT_TIMEOUT_MS) {
            Course_Fail(c, COURSE_EXIT_TIMEOUT, now);
            break;
        }
        /* 出库线要求连续两帧五路全黑，部分横线继续直行。 */
        if (!exit_line_confirmed(c, mask)) {
            out.left = out.right = GARAGE_EXIT_APPROACH_PWM;
            break;
        }
        c->exit_line_ms = elapsed;
        c->line_count++;
        enter(c, COURSE_EXIT_ADVANCE, now);
        elapsed = 0;
        /* fall through */
    case COURSE_EXIT_ADVANCE:
#if GARAGE_EXIT_ADVANCE_MS > 0
        if (elapsed < GARAGE_EXIT_ADVANCE_MS) {
            out.left = out.right = GARAGE_EXIT_APPROACH_PWM;
            break;
        }
#endif
        enter(c, COURSE_EXIT_TURN, now);
        /* 前移结束这一帧只下发右转指令，不能用旧横线直接结束右转。 */
        out = garage_turn();
        break;
    case COURSE_EXIT_TURN:
        if (elapsed >= GARAGE_TURN_TIMEOUT_MS) {
            Course_Fail(c, COURSE_TURN_TIMEOUT, now);
            break;
        }
        /* 右侧连续离线后才接受新的黑线，重新压到横线则重新确认离线。 */
        out = garage_turn();
        if (cross) {
            c->armed = c->clearing = false;
            break;
        }
        if (!(mask & 0x18U)) {
            if (!c->clearing) {
                c->clear_since = now;
                c->clearing = true;
            }
            if (now - c->clear_since >= GARAGE_TURN_CLEAR_MS) c->armed = true;
            break;
        }
        c->clearing = false;
        if (!c->armed || elapsed < GARAGE_TURN_MIN_MS) break;
        enter(c, COURSE_START, now);
        elapsed = 0;
        /* fall through */
    case COURSE_START:
    case COURSE_LAP:
    case COURSE_TRACK:
    case COURSE_BAYS:
        out.follow = true;
        out.left = out.right = run_speed ? COURSE_RUN_SPEED : COURSE_SLOW_SPEED;
        /* 横线和分支上直行，避免PID被宽线拉进邻库。 */
        if (kind) { out.error = c->last_error = 0; c->last_line = now; }
        else if (mask) {
            static const int8_t errors[32] = {
                 0,-4,-2,-3,0,0,-1,-5,2,0,0,0,1,0,0,-6,
                 4,0,0,0,0,0,0,0,3,0,0,0,5,0,6,0
            };
            out.error = c->last_error = errors[mask & 31U]; c->last_line = now;
        }
        /* 纯循迹复用绕圈速度和误差表，跳过标志、交棒及赛程超时。 */
        if (c->state == COURSE_TRACK) break;
        if (c->state == COURSE_START) {
            /* 保护结束后即可判断当前帧，不要求先离开横线。 */
            if (cross && elapsed < start_guard[i]) {
                c->armed = c->clearing = c->timing_mark = false;
            } else if (cross && mask != 0x1FU) {
                /* 部分横线不算起点，也不消耗已取得的识别资格。 */
                c->clearing = c->timing_mark = false;
            } else if (event(c, kind, now) && mask == 0x1FU) {
                c->start_seen = true;
                if (COURSE_TEST_STOP == 1) enter(c, COURSE_DONE, now);
                else if (c->car > 1 && COURSE_TEST_STOP == 0) {
                    enter(c, COURSE_HOLD, now);
                    out = (CourseOutput){0};
                } else start_lap(c, &out, now);
            }
            if (c->state == COURSE_START && elapsed >= COURSE_START_SEARCH_MS)
                Course_Fail(c, COURSE_START_TIMEOUT, now);
        } else if (c->state == COURSE_LAP) {
            if (now - c->lap_since < COURSE_MIN_LAP_MS) {
                c->armed = c->clearing = c->timing_mark = false;
            } else if (kind && mask != 0x1FU) {
                /* 部分横线和分支不计终点，也不消耗下一次全黑的触发资格。 */
                c->clearing = c->timing_mark = false;
            } else if (event(c, mask == 0x1FU ? 1U : 0U, now)) {
                c->finish_seen = true;
                out.release_next = c->car < 4 && COURSE_TEST_STOP == 0;
                enter(c, COURSE_TEST_STOP == 2 ? COURSE_DONE : COURSE_BAYS, now);
                out.left = out.right = COURSE_SLOW_SPEED;
            }
            if (elapsed >= COURSE_LAP_TIMEOUT_MS) Course_Fail(c, COURSE_LAP_TIMEOUT, now);
        } else if (c->state == COURSE_BAYS) {
            if (elapsed >= COURSE_GARAGE_SEARCH_MS) {
                Course_Fail(c, COURSE_BAYS_TIMEOUT, now);
            } else if (bay_event(c, mask, now)) {
                if (c->line_count != UINT32_MAX) c->line_count++;
                if (++c->bays == ordinals[i]) {
                    enter(c, COURSE_OFFSET, now);
                    return entry_update(c, mask, now, i);
                }
            }
        }
        break;
    case COURSE_OFFSET:
    case COURSE_ENTRY_TURN:
    case COURSE_PARK:
        return entry_update(c, mask, now, i);
    default: break;
    }
    if (c->state == COURSE_DONE || c->state == COURSE_FAULT) out = (CourseOutput){0};
    return out;
}
