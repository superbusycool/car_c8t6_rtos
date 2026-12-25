//
// Created by SuperChen on 2026/6/20.
//

#ifndef CAR_PROJECT1_KEY_H
#define CAR_PROJECT1_KEY_H
#include "main.h"
#include <stdbool.h>

// 按键状态定义
typedef enum {
    KEY_RELEASED = 0,    // 按键释放状态
    KEY_PRESSED,         // 按键按下状态
    KEY_HOLD,            // 按键长按状态
    KEY_JUST_RELEASED,   // 按键刚刚释放
    KEY_WAIT_RELEASE     // 上电后先确认松开
} Key_State;

// 按键结构体
typedef struct {
    GPIO_TypeDef* GPIO_Port;    //GPIO端口
    uint16_t GPIO_Pin;         //GPIO引脚号
    Key_State state;            //按键状态
    uint32_t level_since_ms;    // 最近一次电平变化时间
    uint32_t last_scan_ms;
    bool raw_pressed;           // 上一次采样的原始电平是否为低
    bool press_pending;         // 尚未被 Key_GetNum 取走的按下事件
} Key_Info;


// 函数声明
void Key_Init(Key_Info *Key);
void Key_Update(Key_Info *Key);
int8_t Key_GetNum(Key_Info *Key);
#endif //CAR_PROJECT1_KEY_H
