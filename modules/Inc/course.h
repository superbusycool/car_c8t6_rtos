#ifndef COURSE_H
#define COURSE_H
#include <stdbool.h>
#include <stdint.h>
typedef enum {
    COURSE_WAIT, COURSE_EXIT, COURSE_EXIT_ADVANCE, COURSE_EXIT_TURN,
    COURSE_START, COURSE_LAP, COURSE_BAYS, COURSE_OFFSET,
    COURSE_ENTRY_TURN, COURSE_PARK, COURSE_DONE, COURSE_FAULT
} CourseState;
typedef enum {
    COURSE_NO_FAULT, COURSE_EXIT_TIMEOUT, COURSE_TURN_TIMEOUT,
    COURSE_START_TIMEOUT, COURSE_LAP_TIMEOUT, COURSE_BAYS_TIMEOUT,
    COURSE_LINE_LOST, COURSE_ADC_FAULT
} CourseFault;
typedef struct {
    CourseState state;
    CourseFault fault;
    uint32_t since, lap_since, last_line, mark_since, clear_since, last_event;
    uint8_t car, bays, mark;
    uint32_t line_count;  // 已确认横线/分支事件，非控制循环次数
    uint32_t recovery_since;
    bool searching;
    bool armed, clearing, timing_mark, have_event, turn_left_line, turn_wide;
    int8_t last_error;
} Course;
typedef struct {
    int left, right;
    int8_t error;
    bool follow, handoff;
} CourseOutput;
void Course_Init(Course *c, uint8_t car, uint32_t now);
CourseOutput Course_Update(Course *c, uint8_t mask, uint32_t now);
void Course_Fail(Course *c, CourseFault fault, uint32_t now);
char Course_StateCode(CourseState state);
const char *Course_StateName(CourseState state); // 固定5字符，适配OLED
#endif
