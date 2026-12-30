#include "course.h"
#include "course_config.h"

static const uint32_t entry_offset[4] = COURSE_ENTRY_OFFSET_MS;
static const uint32_t entry_turn[4] = COURSE_ENTRY_TURN_MS;
static const uint32_t entry_angle[4] = COURSE_ENTRY_ANGLE_DEG;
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
    /* 超时或左外压黑：放行，不计数。必须离线后才可再次触发，防止反复停轮。 */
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

/* 白底车位：单侧压线向另一侧纠偏，中心或两侧压黑先制动再确认。 */
static CourseOutput park_update(Course *c, uint8_t mask, uint32_t now, unsigned i)
{
    bool left = (mask & 0x03U) != 0;
    bool right = (mask & 0x18U) != 0;
    if (now - c->since >= park_drive[i]) {
        enter(c, COURSE_DONE, now);
        return (CourseOutput){0};
    }
    if (!c->armed) {
        /* 先脱离转向时扫过的库口主线，避免把它当成库底。 */
        if (!mask) c->armed = true;
    } else if ((mask & 4U) || (left && right)) {
        if (!c->timing_mark) { c->timing_mark = true; c->mark_since = now; }
        if (now - c->mark_since >= GARAGE_PARK_STOP_MS) enter(c, COURSE_DONE, now);
        return (CourseOutput){0};
    }
    c->timing_mark = false;
    return (CourseOutput){
        .left = c->armed && left ? GARAGE_PARK_OUTER_PWM : GARAGE_PARK_PWM,
        .right = c->armed && right ? GARAGE_PARK_OUTER_PWM : GARAGE_PARK_PWM
    };
}

/* 连续两帧匹配才确认，不按经过时间推进出库。确认后清空，供下一阶段使用。 */
static bool exit_confirm(Course *c, bool match)
{
    bool confirmed = match && c->exit_match;
    c->exit_match = match && !confirmed;
    return confirmed;
}

CourseOutput Course_Update(Course *c, uint8_t mask, uint32_t now)
{
    CourseOutput out = {0};
    /* 仅正常循迹阶段丢线时向左搜线，出入库白区不触发。 */
    bool tracking = c->state == COURSE_START || c->state == COURSE_LAP ||
                    c->state == COURSE_BAYS;
    /* 候选窗口内允许两探头信号之间短暂全白，不让搜线动作打断确认。 */
    bool pending_edge = c->state == COURSE_BAYS && c->timing_mark;
    if (tracking && !mask && !pending_edge) {
        c->timing_mark = false;
        if (!c->searching && now - c->last_line < COURSE_LOSS_FILTER_MS) {
            out.follow = true;
            out.error = c->last_error;
            out.left = out.right = c->state == COURSE_BAYS ? GARAGE_SEARCH_PWM :
                                   (c->state == COURSE_LAP ? COURSE_RUN_SPEED : COURSE_SLOW_SPEED);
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
    /* 仅数库阶段屏蔽右分隔线的纠偏，起点和绕圈仍用原标志规则。 */
    if (c->state == COURSE_BAYS && !cross && (bay_edge(mask) || pending_edge)) kind = 2U;
    switch (c->state) {
    case COURSE_EXIT:
        if (elapsed >= GARAGE_EXIT_TIMEOUT_MS) {
            Course_Fail(c, COURSE_EXIT_TIMEOUT, now);
            break;
        }
        /* 确认横线后短距离直行，不阻塞底盘任务。 */
        if (!exit_confirm(c, cross)) {
            out.left = out.right = GARAGE_EXIT_APPROACH_PWM;
            break;
        }
        c->line_count++;
        enter(c, COURSE_EXIT_ADVANCE, now);
        elapsed = 0;
        /* fall through */
    case COURSE_EXIT_ADVANCE:
        if (elapsed < GARAGE_EXIT_ADVANCE_MS) {
            out.left = out.right = GARAGE_EXIT_APPROACH_PWM;
            break;
        }
        enter(c, COURSE_EXIT_TURN, now);
        elapsed = 0;
        /* fall through */
    case COURSE_EXIT_TURN:
        if (elapsed >= GARAGE_TURN_TIMEOUT_MS) {
            Course_Fail(c, COURSE_TURN_TIMEOUT, now);
            break;
        }
        /* 右转时主线从右侧扫回中心，排除未对正时孤立的中心信号。 */
        if (mask == 0 || cross) c->exit_right_seen = false;
        else if ((mask & 0x18U) && !(mask & 0x07U)) c->exit_right_seen = true;
        if (!exit_confirm(c, c->exit_right_seen && (mask == 4U || mask == 6U || mask == 12U))) {
            out = garage_turn();
            break;
        }
        enter(c, COURSE_START, now);
        elapsed = 0;
        /* fall through */
    case COURSE_START:
    case COURSE_LAP:
    case COURSE_BAYS:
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
            } else if (kind && mask != 0x1FU) {
                /* 部分横线和分支不计终点，也不消耗下一次全黑的触发资格。 */
                c->clearing = c->timing_mark = false;
            } else if (event(c, mask == 0x1FU ? 1U : 0U, now)) {
                // if (++c->finish_count >= COURSE_FINISH_COUNT) {
                enter(c, COURSE_TEST_STOP == 2 ? COURSE_DONE : COURSE_BAYS, now);
                // }
            }
            if (elapsed >= COURSE_LAP_TIMEOUT_MS) Course_Fail(c, COURSE_LAP_TIMEOUT, now);
        } else if (c->state == COURSE_BAYS) {
            if (elapsed >= COURSE_GARAGE_SEARCH_MS) {
                Course_Fail(c, COURSE_BAYS_TIMEOUT, now);
            } else if (bay_event(c, mask, now)) {
                if (c->line_count != UINT32_MAX) c->line_count++;
                if (++c->bays == ordinals[i]) {
                    if (entry_offset[i] == 0U) {
                        /* 零补偿：确认当帧直接原地转，不再插入一帧前进。 */
                        enter(c, COURSE_ENTRY_TURN, now);
                        out = garage_turn();
                    } else {
                        enter(c, COURSE_OFFSET, now);
                        out = (CourseOutput){.left = GARAGE_DRIVE_PWM, .right = GARAGE_DRIVE_PWM};
                    }
                }
            } else if (c->timing_mark && c->bays + 1U == ordinals[i]) {
                /* 仅目标库提前撤销动力，其他库保持找库速度通过。 */
                out = (CourseOutput){0};
            }
        }
        break;
    case COURSE_OFFSET:
        /* 保留候选确认时序，前移期间再次确认库线不再报 F8。 */
        // if (bay_event(c, mask, now)) Course_Fail(c, COURSE_BAY_CONFLICT, now);
        (void)bay_event(c, mask, now);
        if (elapsed >= entry_offset[i] && c->timing_mark) {
            /* 到达转向点时新边线尚待确认，先停轮。 */
            break;
        }
        if (elapsed < entry_offset[i]) {
            out.left = out.right = GARAGE_DRIVE_PWM;
            break;
        }
        enter(c, COURSE_ENTRY_TURN, now);
        elapsed = 0;
        /* fall through */
    case COURSE_ENTRY_TURN:
        if (elapsed < (entry_turn[i] * entry_angle[i] + 45U) / 90U) {
            out = garage_turn();
            break;
        }
        enter(c, COURSE_PARK, now);
        /* fall through */
    case COURSE_PARK:
        out = park_update(c, mask, now, i);
        break;
    default: break;
    }
    /* 包含终点确认当帧；不覆盖目标候选停轮或丢线搜线。 */
    if (c->state == COURSE_BAYS && out.follow) out.left = out.right = GARAGE_SEARCH_PWM;
    if (c->state == COURSE_DONE || c->state == COURSE_FAULT) out = (CourseOutput){0};
    return out;
}
