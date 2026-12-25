#include "key.h"
#include "config.h"

void Key_Init(Key_Info *key)
{
    key->GPIO_Port = KEY_GPIO_Port;
    key->GPIO_Pin = KEY_Pin;
    key->state = KEY_WAIT_RELEASE;
    key->press_pending = false;
    key->raw_pressed = HAL_GPIO_ReadPin(key->GPIO_Port, key->GPIO_Pin) == GPIO_PIN_RESET;
    key->last_scan_ms = HAL_GetTick();
    key->level_since_ms = key->last_scan_ms;
}

/* 由 sensor 任务约每 1 ms 调用一次，函数内不等待。 */
void Key_Update(Key_Info *key)
{
    bool pressed = HAL_GPIO_ReadPin(key->GPIO_Port, key->GPIO_Pin) == GPIO_PIN_RESET;
    uint32_t now = HAL_GetTick();

    /* 电平改变或漏扫一个消抖周期时重新计时，不能把断续低电平累加成长按。 */
    if (pressed != key->raw_pressed || now - key->last_scan_ms > KEY_DEBOUNCE_MS) {
        key->raw_pressed = pressed;
        key->level_since_ms = now;
    }
    key->last_scan_ms = now;
    uint32_t stable_ms = now - key->level_since_ms;

    if (key->state == KEY_JUST_RELEASED) key->state = KEY_RELEASED;
    if (stable_ms < KEY_DEBOUNCE_MS) return;

    if (!pressed) {
        if (key->state == KEY_WAIT_RELEASE) {
            key->state = KEY_RELEASED;
        } else if (key->state == KEY_PRESSED || key->state == KEY_HOLD) {
            key->state = KEY_JUST_RELEASED;
            key->press_pending = false;
        }
        return;
    }

    if (key->state == KEY_WAIT_RELEASE) return;
    if (key->state == KEY_RELEASED) {
        key->state = KEY_PRESSED;
        key->press_pending = true;
    }
    if (stable_ms >= KEY_HOLD_MS) key->state = KEY_HOLD;
}

/* 取走一次按下事件，不改变长按判定。 */
int8_t Key_GetNum(Key_Info *key)
{
    if (!key->press_pending) return -1;
    key->press_pending = false;
    return 0;
}
