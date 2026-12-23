//
// Created by SuperChen on 2026/6/20.
//

#include "key.h"
#include "cmsis_os.h"



// 按键初始化
void Key_Init(Key_Info *Key)
{
    // 初始化状态
    Key->state = KEY_RELEASED;
    Key->GPIO_Port = KEY_GPIO_Port;
    Key->GPIO_Pin = KEY_Pin;
    Key->state = KEY_RELEASED;
    Key->press_start_time = 0;
    Key->debounce_counter = 0;

}

// 按键状态更新（在TIM2中断中调用）
void Key_Update(Key_Info *Key)
{
    // 更新Key状态
    if (HAL_GPIO_ReadPin(Key->GPIO_Port, Key->GPIO_Pin) == GPIO_PIN_RESET) {
        // 按键按下
        osDelay(100);
        if(HAL_GPIO_ReadPin(Key->GPIO_Port, Key->GPIO_Pin) == GPIO_PIN_RESET){
            if (Key->debounce_counter < 5) {
                Key->debounce_counter++;
            }

            if (Key->debounce_counter == 5) {
                if (Key->state == KEY_RELEASED) {
                    Key->state = KEY_PRESSED;
                    Key->press_start_time = HAL_GetTick();
                } else if (HAL_GetTick() - Key->press_start_time > 500) {
                    Key->state = KEY_HOLD;
                }
            }

        }

    } else {
        // 按键释放
        if (Key->debounce_counter > 0) {
            Key->debounce_counter=0;
        }

        if (Key->debounce_counter == 0) {
            if (Key->state == KEY_PRESSED || Key->state == KEY_HOLD) {
                Key->state = KEY_JUST_RELEASED;
            } else {
                Key->state = KEY_RELEASED;
            }
        }
    }

}

// 获取按键事件
int8_t Key_GetNum(Key_Info *Key)
{
    int8_t keyNum = -1;

    // 检查Key
    if (Key->state == KEY_PRESSED) {
        keyNum = 0;
        Key->state = KEY_HOLD; // 防止重复检测
    }
        // 检查Key释放事件（可选）
    else if (Key->state == KEY_JUST_RELEASED) {
        // 可添加释放事件处理
        Key->state = KEY_RELEASED;
    }


    return keyNum;
}