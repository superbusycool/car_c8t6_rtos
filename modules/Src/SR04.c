#include "SR04.h"
#include "main.h"
#include "config.h"
#include "FreeRTOS.h"
#include "task.h"

#define PING_PERIOD_MS 65U
#define CYCLES_PER_US  (SystemCoreClock / 1000000U)

typedef enum { IDLE, WAIT_RISE, WAIT_FALL, READY } EchoState;
static volatile EchoState state;
static volatile uint32_t trigger_cycles, rise_cycles, pulse_cycles;

/* sensor 任务定期触发 PA8，等待回波时无需占用 CPU。 */
void SR04_Update(void)
{
    static uint32_t last_ms;
    uint32_t now = HAL_GetTick();
    if (state != IDLE || now - last_ms < PING_PERIOD_MS) return;

    last_ms = now;
    HAL_GPIO_WritePin(TRIGGER_GPIO_Port, TRIGGER_Pin, GPIO_PIN_SET);
    uint32_t start = DWT->CYCCNT;
    while (DWT->CYCCNT - start < 15U * CYCLES_PER_US) {}
    trigger_cycles = DWT->CYCCNT;
    state = WAIT_RISE;
    HAL_GPIO_WritePin(TRIGGER_GPIO_Port, TRIGGER_Pin, GPIO_PIN_RESET);
}

/* PA11 双边沿中断。使用原始周期差，避免跨毫秒或计数器回绕时误判。 */
void HAL_GPIO_EXTI_Callback(uint16_t pin)
{
    if (pin != ECHO_Pin) return;
    uint32_t now = DWT->CYCCNT;
    if (HAL_GPIO_ReadPin(ECHO_GPIO_Port, ECHO_Pin) == GPIO_PIN_SET) {
        if (state == WAIT_RISE) {
            rise_cycles = now;
            state = WAIT_FALL;
        }
    } else if (state == WAIT_FALL) {
        pulse_cycles = (now - trigger_cycles <= SR04_TIMEOUT_US * CYCLES_PER_US)
                     ? now - rise_cycles : 0;
        state = READY;
    }
}

/* 仅由高优先级底盘任务调用，每次测量只消费一次，超时记为 0 cm。 */
bool SR04_TakeMeasurement(uint16_t *distance_cm)
{
    if (state == IDLE) return false;
    if (state != READY && DWT->CYCCNT - trigger_cycles < SR04_TIMEOUT_US * CYCLES_PER_US)
        return false;

    taskENTER_CRITICAL();
    uint32_t cycles = state == READY ? pulse_cycles : 0;
    state = IDLE;
    taskEXIT_CRITICAL();
    uint32_t cm = cycles / (58U * CYCLES_PER_US);
    *distance_cm = cm <= SR04_MAX_DIST_CM ? (uint16_t)cm : 0;
    return true;
}
