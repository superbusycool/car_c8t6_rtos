#ifndef CAR_PROJECT1_RELAY_H
#define CAR_PROJECT1_RELAY_H

#include <stdbool.h>
#include <stdint.h>
typedef struct {
    uint32_t rx_count;
    uint8_t car_id, last_rx, error, attempts;
    char state;
    bool has_rx;
} RelayDebug;

void Relay_GetDebug(RelayDebug *debug);

/* 每次复位只跑一轮，两个函数都由 sensor 任务调用。 */
void Relay_WaitForStart(void);
void Relay_Update(void);

#endif
