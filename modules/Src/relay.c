#include "relay.h"
#include "config.h"
#include "NRF24L01P.h"
#include "key.h"
#include "cmsis_os.h"
#include "FreeRTOS.h"
#include "task.h"

#define DISPATCH_COMMAND    0x01U
#define RELEASE_COMMAND  0x02U
#define RETRY_MS         100U
#define MAX_ATTEMPTS     20U

typedef enum {
    RELAY_INIT, RELAY_WAITING, RELAY_RUNNING,
    RELAY_SENDING, RELAY_DONE, RELAY_FAILED
} RelayState;

static volatile RelayState relay_state;  // 可在调试器中观察
static Key_Info start_key;
static volatile bool tx_ready;
static volatile bool rx_ready;
static volatile bool released;
static volatile bool dispatch_requested;
static volatile bool release_requested;
static uint8_t sending;
static uint32_t last_attempt_ms;
static uint8_t attempts;
static uint32_t rx_count;
static uint8_t last_rx;
static bool has_rx;
static char radio_mode = '?';
static char start_source = '-';

void Relay_GetDebug(RelayDebug *debug)
{
    static const char states[] = {'I', 'W', 'R', 'T', 'D', 'F'};
    taskENTER_CRITICAL();
    debug->car_id = RELAY_CAR_ID;
    debug->rx_count = rx_count;
    debug->last_rx = last_rx;
    debug->has_rx = has_rx;
    debug->state = states[relay_state];
    debug->mode = radio_mode;
    debug->start_source = start_source;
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
    bool ok = transmit ? TX_Mode(address) : RX_Mode(address);
    radio_mode = ok ? (transmit ? 'T' : 'R') : '?';
    return ok;
}

void Relay_WaitForStart(void)
{
    /* 1 号按键起步，2~4 号默认等待无线出库指令。 */
    uint32_t last_check_ms = 0;
    bool radio_start = false;
    uint8_t command;
    if (!COURSE_TEST_TRACK && !COURSE_TEST_RELAY) Key_Init(&start_key);

    if (RELAY_CAR_ID == 1 || COURSE_TEST_TRACK) {
        relay_state = RELAY_WAITING;
    } else {
        /* 接收车先按原逻辑初始化接收，不依赖按键状态。 */
        relay_state = RELAY_INIT;
        rx_ready = NRF24L01_Init() && configure_link(false);
        relay_state = rx_ready ? RELAY_WAITING : RELAY_INIT;
    }
    /* 自动接力只跳过出库等待，2~4 号仍需接收起点放行指令。 */
    if (COURSE_TEST_TRACK || COURSE_TEST_RELAY) {
        start_source = 'A';
        relay_state = RELAY_RUNNING;
        return;
    }
    do {
        osDelay(1);
        Key_State previous = start_key.state;
        Key_Update(&start_key);
        uint32_t now = HAL_GetTick();

        if (start_key.state != previous) {
            if (start_key.state == KEY_PRESSED || start_key.state == KEY_HOLD) {
                HAL_GPIO_WritePin(LED_HL_GPIO_Port, LED_HL_Pin, GPIO_PIN_SET);
            } else if (start_key.state == KEY_JUST_RELEASED) {
                HAL_GPIO_WritePin(LED_HL_GPIO_Port, LED_HL_Pin, GPIO_PIN_RESET);
            }
        }

        if (RELAY_CAR_ID == 1) {
            /* 只在松键时自检，不要求模块在线才能起步。CE 保持低，不发包。 */
            if (!tx_ready && start_key.state == KEY_RELEASED && !start_key.raw_pressed
                && now - last_check_ms >= 500U) {
                last_check_ms = now;
                tx_ready = NRF24L01_Init() && configure_link(true);
            }
        } else if (rx_ready) {
            if (receive_command(&command) && command == DISPATCH_COMMAND) {
                radio_start = true;
            }
        } else if (start_key.state == KEY_RELEASED && !start_key.raw_pressed
                   && now - last_check_ms >= 500U) {
            /* 模块不在线时仍可按键起步，按住按键期间不重试以免打断计时。 */
            last_check_ms = now;
            rx_ready = NRF24L01_Init() && configure_link(false);
            relay_state = rx_ready ? RELAY_WAITING : RELAY_INIT;
        }
    } while (!(start_key.state == KEY_HOLD &&
               (RELAY_CAR_ID == 1 || COURSE_ALLOW_LOCAL_START)) && !radio_start);

    start_source = radio_start ? 'W' : 'K';
    /* 出库后继续接收放行指令。 */
    relay_state = RELAY_RUNNING;
}

bool Relay_IsReleased(void)
{
    return released;
}

void Relay_DispatchNext(void)
{
    dispatch_requested = true;
}

void Relay_ReleaseNext(void)
{
    release_requested = true;
}

void Relay_Update(void)
{
    if (COURSE_TEST_TRACK) return; // 测试运行期间不读取按键或无线指令
    /* 出库后锁存放行，允许前车先到终点。重复出库包不会放行。 */
    if (RELAY_CAR_ID != 1 && rx_ready && !tx_ready) {
        uint8_t command;
        if (receive_command(&command) && command == RELEASE_COMMAND) released = true;
    }
    if (RELAY_CAR_ID == 4) return;

    uint32_t now = HAL_GetTick();
    if (relay_state != RELAY_SENDING) {
        if (dispatch_requested) {
            dispatch_requested = false;
            sending = DISPATCH_COMMAND;
        } else if (release_requested) {
            release_requested = false;
            sending = RELEASE_COMMAND;
        } else return;
        attempts = 0;
        relay_state = RELAY_SENDING;
    } else if (now - last_attempt_ms < RETRY_MS) {
        return;
    }

    last_attempt_ms = now;
    attempts++;
    /* 按键起步或接收后模块可能尚未初始化或单独掉电，发包前重新初始化并切到发射。 */
    if (!tx_ready || attempts == 1) {
        tx_ready = NRF24L01_Init() && configure_link(true);
    }
    if (tx_ready && NRF24L01_TxPacket(sending)) {
        relay_state = RELAY_DONE;
    } else if (attempts >= MAX_ATTEMPTS) {
        relay_state = RELAY_FAILED;
    }
}
