/* buzzer.c — Non-blocking buzzer feedback driver for PA11 */
#include "buzzer.h"
#include "system_init.h"

static volatile uint16_t buzzer_ticks = 0;

void buzzer_init(void)
{
    buzzer_ticks = 0;
    HAL_GPIO_WritePin(BUZZER_PORT, BUZZER_PIN, GPIO_PIN_RESET);
}

void buzzer_beep(uint16_t duration_ms)
{
    if (duration_ms == 0) return;
    buzzer_ticks = duration_ms;
    HAL_GPIO_WritePin(BUZZER_PORT, BUZZER_PIN, GPIO_PIN_SET);
}

void buzzer_click(void)
{
    /* Crisp short tick for encoder step / button feedback */
    buzzer_beep(12);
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
