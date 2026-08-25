/* ws2812b.c — WS2812B single-LED driver via TIM16 CH1 + DMA
 *
 * TIM16 runs at 64 MHz with ARR=79 → 800 kHz (1.25 µs per bit).
 * DMA writes CCR1 on each update event to produce the PWM waveform.
 *
 * WS2812B timing (at 64 MHz, 1 tick = 15.625 ns):
 *   T0H = 0.4 µs → 26 ticks
 *   T1H = 0.8 µs → 51 ticks
 *   Period = 1.25 µs → 80 ticks (ARR = 79)
 */
#include "ws2812b.h"
#include "system_init.h"

#define WS_T0H  26
#define WS_T1H  51
#define WS_BITS 24
#define WS_RST  1     /* 1 trailing zero CCR to ensure line goes low */
#define WS_TOTAL (WS_BITS + WS_RST)

static uint16_t ws_buf[WS_TOTAL];
static volatile uint8_t ws_busy = 0;

/* DMA complete callback */
void HAL_TIM_PWM_PulseFinishedCallback(TIM_HandleTypeDef *htim)
{
    if (htim->Instance == TIM16) {
        HAL_TIM_PWM_Stop_DMA(&htim16, TIM_CHANNEL_1);
        /* Ensure output is low after transfer */
        __HAL_TIM_SET_COMPARE(&htim16, TIM_CHANNEL_1, 0);
        ws_busy = 0;
    }
}

void ws2812b_init(void)
{
    /* Fill reset slot */
    ws_buf[WS_BITS] = 0;
    ws2812b_set_color(0, 0, 0);
}

void ws2812b_set_color(uint8_t r, uint8_t g, uint8_t b)
{
    /* WS2812B expects GRB order, MSB first */
    uint32_t grb = ((uint32_t)g << 16) | ((uint32_t)r << 8) | b;

    for (int i = 0; i < WS_BITS; i++) {
        ws_buf[i] = (grb & (1UL << (23 - i))) ? WS_T1H : WS_T0H;
    }
    ws_buf[WS_BITS] = 0;  /* reset slot */

    /* Wait for any previous transfer */
    while (ws_busy) {}

    ws_busy = 1;

    /* Enable main output (TIM16 is advanced timer) */
    __HAL_TIM_MOE_ENABLE(&htim16);
    HAL_TIM_PWM_Start_DMA(&htim16, TIM_CHANNEL_1, (uint32_t *)ws_buf, WS_TOTAL);
}
