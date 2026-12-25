#ifndef CAR_PROJECT1_TRACK_H
#define CAR_PROJECT1_TRACK_H

#include <stdbool.h>
#include <stdint.h>
#include "FreeRTOS.h"
#include "task.h"

bool Track_Start(TaskHandle_t chassis);
void Track_EnableControl(TaskHandle_t chassis);
bool Track_GetADC(uint16_t values[5]);
bool Track_WaitFrame(uint8_t *mask, bool *stop_candidate);
int8_t Track_Error(uint8_t mask);

#endif
