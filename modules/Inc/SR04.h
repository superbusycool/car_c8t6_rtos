#ifndef CAR_PROJECT1_SR04_H
#define CAR_PROJECT1_SR04_H

#include <stdint.h>
#include <stdbool.h>

void SR04_Update(void);
bool SR04_TakeMeasurement(uint16_t *distance_cm);

#endif
