#include "relay.h"
#include "config.h"
#include "NRF24L01P.h"
#include "key.h"
#include "cmsis_os.h"
#include "FreeRTOS.h"
#include "task.h"

#define START_COMMAND    0x01U
#define RETRY_MS         100U
#define MAX_ATTEMPTS     20U

typedef enum {
    RELAY_INIT, RELAY_WAITING, RELAY_RUNNING,
    RELAY_SENDING, RELAY_DONE, RELAY_FAILED
} RelayState;

static volatile RelayState relay_state;  // 可在调试器中观察
static Key_Info start_key;
static volatile bool tx_ready;
static uint32_t start_ms;
static uint32_t last_attempt_ms;
static uint8_t attempts;
static uint32_t rx_count;
static uint8_t last_rx;
static bool has_rx;

void Relay_GetDebug(RelayDebug *debug)
{
    static const char states[] = {'I', 'W', 'R', 'T', 'D', 'F'};
    taskENTER_CRITICAL();
    debug->car_id = RELAY_CAR_ID;
    debug->rx_count = rx_count;
    debug->last_rx = last_rx;
    debug->has_rx = has_rx;
    debug->state = states[relay_state];
    debug->attempts = attempts;
    debug->error = NRF24L01_GetError();
    taskEXIT_CRITICAL();
}

static bool receive_command(uint8_t *command)
{
    if (!NRF24L01_RxPacket(command)) return false;
    last_rx = *command;
    has_rx = true;
    if (rx_count != UINT32_MAX) rx_count++;
    return true;
}

/* 接收时使用本车地址，发送时使用下一辆的地址。 */
static bool configure_link(bool transmit)
{
    uint8_t destination = RELAY_CAR_ID + (transmit ? 1U : 0U);
    const uint8_t address[NRF_ADDR_WIDTH] = {
        0xD0U + destination, 0x3A, 0xB1, 0x6C, 0x95
    };
    return transmit ? TX_Mode(address) : RX_Mode(address);
}

void Relay_WaitForStart(void)
{
    if (RELAY_CAR_ID == 1) {
        /* 只在松键时自检，不要求模块在线才能起步。CE 保持低，不发包。 */
        uint32_t last_check_ms = 0;
        Key_Init(&start_key);
        relay_state = RELAY_WAITING;
        do {
            osDelay(1);
            Key_State previous = start_key.state;
            Key_Update(&start_key);
            uint32_t now = HAL_GetTick();
            if (!tx_ready && start_key.state == KEY_RELEASED && !start_key.raw_pressed
                && now - last_check_ms >= 500U) {
                last_check_ms = now;
                tx_ready = NRF24L01_Init() && configure_link(true);
            }
            if (start_key.state == previous) continue;
            if (start_key.state == KEY_PRESSED || start_key.state == KEY_HOLD) {
                HAL_GPIO_WritePin(LED_HL_GPIO_Port, LED_HL_Pin, GPIO_PIN_SET);
            } else if (start_key.state == KEY_JUST_RELEASED) {
                HAL_GPIO_WritePin(LED_HL_GPIO_Port, LED_HL_Pin, GPIO_PIN_RESET);
            }
        } while (start_key.state != KEY_HOLD);
    } else {
        relay_state = RELAY_INIT;
        while (!NRF24L01_Init() || !configure_link(false)) {
            osDelay(250);
        }
        relay_state = RELAY_WAITING;
        uint8_t command;
        while (!receive_command(&command) || command != START_COMMAND) {
            osDelay(1);
        }
    }

    /* 起步后不再等待指令。接收车保留 RX，让模块自动应答前车的重发包。 */
    start_ms = HAL_GetTick();
    relay_state = RELAY_RUNNING;
}

void Relay_Update(void)
{
    /* 获准起步后、切换 TX 前继续读包，重复包只计数，不重置起步时间。 */
    if (RELAY_CAR_ID != 1 && !tx_ready) {
        uint8_t command;
        receive_command(&command);
    }
    if (RELAY_CAR_ID == 4) return;

    uint32_t now = HAL_GetTick();
    if (relay_state == RELAY_RUNNING) {
        if (now - start_ms < RELAY_DELAY_MS) return;
        relay_state = RELAY_SENDING;
    } else if (relay_state != RELAY_SENDING || now - last_attempt_ms < RETRY_MS) {
        return;
    }

    last_attempt_ms = now;
    attempts++;
    /* 头车交棒时重新配置，防止自检后模块单独掉电。 */
    if (!tx_ready || (RELAY_CAR_ID == 1 && attempts == 1)) {
        tx_ready = (RELAY_CAR_ID != 1 || NRF24L01_Init()) && configure_link(true);
    }
    if (tx_ready && NRF24L01_TxPacket(START_COMMAND)) {
        relay_state = RELAY_DONE;
    } else if (attempts >= MAX_ATTEMPTS) {
        relay_state = RELAY_FAILED;
    }
}
