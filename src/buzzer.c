/* buzzer.c — Resonant high-volume buzzer driver for PA11 */
#include "buzzer.h"
#include "system_init.h"

static volatile uint16_t buzzer_ticks = 0;
static uint8_t s_buzzer_mode = 0; /* 0: ALL_ON, 1: ALARM_ONLY, 2: MUTE */

void buzzer_init(void)
{
    buzzer_ticks = 0;
    s_buzzer_mode = 0;
    HAL_GPIO_WritePin(BUZZER_PORT, BUZZER_PIN, GPIO_PIN_RESET);
}

void buzzer_set_mode(uint8_t mode)
{
    s_buzzer_mode = mode;
}

uint8_t buzzer_get_mode(void)
{
    return s_buzzer_mode;
}

void buzzer_tone(uint16_t freq_hz, uint16_t duration_ms)
{
    if (freq_hz == 0 || duration_ms == 0) return;
    if (s_buzzer_mode == 2) return; /* Complete Mute */

    /* Calculate cycles and half-period delay at 64MHz SYSCLK */
    uint32_t half_period_us = 1000000UL / ((uint32_t)freq_hz * 2UL);
    uint32_t total_cycles = ((uint32_t)freq_hz * (uint32_t)duration_ms) / 1000UL;
    uint32_t loop_count = (half_period_us * 64UL) / 6UL;

    for (uint32_t c = 0; c < total_cycles; c++) {
        /* Set PA11 HIGH */
        BUZZER_PORT->BSRR = (uint32_t)BUZZER_PIN;
        for (volatile uint32_t d = 0; d < loop_count; d++) {
            __asm__ volatile("nop");
        }

        /* Set PA11 LOW */
        BUZZER_PORT->BSRR = (uint32_t)BUZZER_PIN << 16;
        for (volatile uint32_t d = 0; d < loop_count; d++) {
            __asm__ volatile("nop");
        }
    }

    HAL_GPIO_WritePin(BUZZER_PORT, BUZZER_PIN, GPIO_PIN_RESET);
}

void buzzer_click(void)
{
    if (s_buzzer_mode != 0) return; /* Only in ALL_ON */
    /* Punchy 3.2 kHz resonant acoustic burst (20ms) for encoder clicks */
    buzzer_tone(3200, 20);
}

void buzzer_select(void)
{
    if (s_buzzer_mode != 0) return; /* Only in ALL_ON */
    /* High crisp tone (3.8 kHz, 30ms) for select/unselect */
    buzzer_tone(3800, 30);
}

void buzzer_pps_enter(void)
{
    if (s_buzzer_mode != 0) return;
    /* Energetic rising two-tone chirp */
    buzzer_tone(2700, 25);
    for (volatile uint32_t d = 0; d < 30000; d++) { __asm__ volatile("nop"); }
    buzzer_tone(3800, 45);
}

void buzzer_pps_exit(void)
{
    if (s_buzzer_mode != 0) return;
    /* Smooth falling two-tone chirp */
    buzzer_tone(3800, 25);
    for (volatile uint32_t d = 0; d < 30000; d++) { __asm__ volatile("nop"); }
    buzzer_tone(2400, 45);
}

void buzzer_beep(uint16_t duration_ms)
{
    /* 3.0 kHz tone for specified duration */
    buzzer_tone(3000, duration_ms);
}

void buzzer_poll_1ms(void)
{
    if (buzzer_ticks > 0) {
        buzzer_ticks--;
        if (buzzer_ticks == 0) {
            HAL_GPIO_WritePin(BUZZER_PORT, BUZZER_PIN, GPIO_PIN_RESET);
        }
    }
}
