#include "track.h"
#include "config.h"
#include "adc.h"
#include "tim.h"

#define CHANNELS          5U
#define FRAMES_PER_HALF   5U  // TIM3 每 100 us 触发一次，半缓冲每 500 us 完成
#define HALF_SAMPLES      (CHANNELS * FRAMES_PER_HALF)
#define STOP_BIT          (1U << 5)

static volatile uint16_t samples[2 * HALF_SAMPLES] __attribute__((aligned(4)));
static TaskHandle_t controller;
static volatile uint16_t latest_adc[CHANNELS];
static volatile bool adc_valid;

void Track_EnableControl(TaskHandle_t chassis)
{
    controller = chassis;
}

bool Track_GetADC(uint16_t values[5])
{
    /* 只保护五个半字的复制，屏幕传输始终在临界区外。 */
    taskENTER_CRITICAL();
    bool valid = adc_valid;
    for (unsigned i = 0; i < CHANNELS; i++) values[i] = latest_adc[i];
    taskEXIT_CRITICAL();
    return valid;
}

bool Track_Start(TaskHandle_t chassis)
{
    controller = chassis;
    /* TIM3 和 TIM4 均为 1 MHz 计数、100 us 周期。起步前电机占空比为零。
       让 TIM3 更新落在红外 PWM 高电平开始约 15 us 后，五路扫描约需 28 us。 */
    taskENTER_CRITICAL();
    __HAL_TIM_SET_COUNTER(&htim3, (__HAL_TIM_GET_COUNTER(&htim4) + 100U - 15U) % 100U);
    taskEXIT_CRITICAL();
    return HAL_ADC_Start_DMA(&hadc1, (uint32_t *)samples, 2 * HALF_SAMPLES) == HAL_OK;
}

/* 只读已完成半区的最新一帧。中断只做阈值判断，PID 和电机操作留给底盘任务。 */
static void publish_frame(unsigned half)
{
    const volatile uint16_t *frame = &samples[(half + 1U) * HALF_SAMPLES - CHANNELS];
    const uint16_t v[CHANNELS] = {frame[0], frame[1], frame[2], frame[3], frame[4]};
    uint32_t mask = ((v[2] > BLACK_THRESHOLD) << 0)
                  | ((v[4] > BLACK_THRESHOLD) << 1)
                  | ((v[3] > BLACK_THRESHOLD) << 2)
                  | ((v[1] > BLACK_THRESHOLD) << 3)
                  | ((v[0] > BLACK_THRESHOLD) << 4);
    if (mask == 0x1FU && v[0] > STOP_THRESHOLD && v[1] > STOP_THRESHOLD
        && v[2] > STOP_THRESHOLD && v[3] > STOP_THRESHOLD && v[4] > STOP_THRESHOLD) {
        mask |= STOP_BIT;
    }

    /* 中断若延迟到 DMA 已经绕回本半区，丢弃这帧。 */
    uint32_t remaining = __HAL_DMA_GET_COUNTER(hadc1.DMA_Handle);
    unsigned writing_half = (remaining > HALF_SAMPLES || remaining == 0U) ? 0U : 1U;
    if (writing_half == half) return;

    for (unsigned i = 0; i < CHANNELS; i++) latest_adc[i] = v[i];
    adc_valid = true;
    if (controller == NULL) return;

    BaseType_t wake = pdFALSE;
    xTaskNotifyFromISR(controller, mask, eSetValueWithOverwrite, &wake);
    portYIELD_FROM_ISR(wake);
}

void HAL_ADC_ConvHalfCpltCallback(ADC_HandleTypeDef *adc)
{
    if (adc == &hadc1) publish_frame(0);
}

void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *adc)
{
    if (adc == &hadc1) publish_frame(1);
}

bool Track_WaitFrame(uint8_t *mask, bool *stop_candidate)
{
    uint32_t value;
    /* 同一帧的低五位用于转向，第六位单独表示满足停车阈值。 */
    if (xTaskNotifyWait(0, UINT32_MAX, &value, pdMS_TO_TICKS(5)) != pdTRUE) {
        return false;
    }
    *mask = value & 0x1FU;
    *stop_candidate = (value & STOP_BIT) != 0;
    return true;
}

int8_t Track_Error(uint8_t mask)
{
    /* 保留原有探头权重，居中、全黑和未定义组合均输出 0。 */
    static const int8_t error[32] = {
         0, -4, -2, -3,  0,  0, -1, -5,
         2,  0,  0,  0,  1,  0,  0, -6,
         4,  0,  0,  0,  0,  0,  0,  0,
         3,  0,  0,  0,  5,  0,  6,  0
    };
    return error[mask & 0x1FU];
}
