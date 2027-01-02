#ifndef CAR_PROJECT1_RELAY_H
#define CAR_PROJECT1_RELAY_H

#include <stdbool.h>
#include <stdint.h>
typedef struct {
    uint32_t rx_count;
    uint8_t car_id, last_rx, error, attempts;
    char state, mode, start_source;  // mode为R接收、T发送、?尚未成功配置
    bool has_rx;
} RelayDebug;

void Relay_GetDebug(RelayDebug *debug);

/* 每次复位只跑一轮，两个函数都由 sensor 任务调用。 */
void Relay_WaitForStart(void);
void Relay_Update(void);
/* 每轮只置位一次，底盘不阻塞等待无线收发。 */
bool Relay_IsReleased(void);
void Relay_DispatchNext(void);
void Relay_ReleaseNext(void);

#endif
