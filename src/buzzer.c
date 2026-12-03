/* buzzer.c — 100% non-blocking TIM1_CH4 hardware PWM buzzer driver (PA11)
 *
 * Uses TIM1 @ 1 MHz tick to generate crisp square waves on PA11 with zero CPU
 * busy-wait, timed by buzzer_poll_1ms() inside TIM17_IRQHandler.
 */
#include "buzzer.h"
#include "system_init.h"

#define BUZZER_QUEUE_LEN 4

typedef struct {
    uint16_t freq_hz;     /* 0 = silence gap */
    uint16_t duration_ms;
} buzzer_step_t;

static volatile buzzer_step_t s_queue[BUZZER_QUEUE_LEN];
static volatile uint8_t       s_q_idx = 0;
static volatile uint8_t       s_q_len = 0;
static volatile uint16_t      s_rem_ms = 0;
static uint8_t                s_buzzer_mode = 0; /* 0: ALL_ON, 1: ALARM_ONLY, 2: MUTE */

static void pwm_apply(uint16_t freq_hz)
{
    if (freq_hz < 100U || freq_hz > 20000U) {
        __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_4, 0U);
        return;
    }
    uint32_t period = (1000000UL / (uint32_t)freq_hz);
    if (period < 2UL) period = 2UL;
    __HAL_TIM_SET_AUTORELOAD(&htim1, period - 1UL);
    __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_4, period / 2UL);
    htim1.Instance->CNT = 0;
    htim1.Instance->EGR = TIM_EGR_UG;
}

static void start_sequence(const buzzer_step_t *steps, uint8_t count)
{
    if (count == 0 || count > BUZZER_QUEUE_LEN) return;
    if (s_buzzer_mode == 2) return; /* Complete mute */

    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    for (uint8_t i = 0; i < count; i++) {
        s_queue[i] = steps[i];
    }
    s_q_idx  = 0;
    s_q_len  = count;
    s_rem_ms = steps[0].duration_ms;
    pwm_apply(steps[0].freq_hz);
    if (!primask) __enable_irq();
}

void buzzer_init(void)
{
    s_q_idx       = 0;
    s_q_len       = 0;
    s_rem_ms      = 0;
    s_buzzer_mode = 0;
    pwm_apply(0);
}

void buzzer_set_mode(uint8_t mode)
{
    if (mode > 2) mode = 0;
    s_buzzer_mode = mode;
    if (mode == 2) {
        s_q_len  = 0;
        s_rem_ms = 0;
        pwm_apply(0);
    }
}

uint8_t buzzer_get_mode(void)
{
    return s_buzzer_mode;
}

void buzzer_tone(uint16_t freq_hz, uint16_t duration_ms)
{
    if (freq_hz == 0 || duration_ms == 0) return;
    buzzer_step_t step = { freq_hz, duration_ms };
    start_sequence(&step, 1);
}

void buzzer_beep(uint16_t duration_ms)
{
    buzzer_tone(3000, duration_ms);
}

void buzzer_click(void)
{
    if (s_buzzer_mode != 0) return; /* ALL_ON only */
    buzzer_tone(3200, 12);
}

void buzzer_select(void)
{
    if (s_buzzer_mode != 0) return;
    buzzer_tone(3800, 22);
}

void buzzer_pps_enter(void)
{
    if (s_buzzer_mode != 0) return;
    static const buzzer_step_t seq[3] = {
        { 2700, 22 },
        { 0,    12 },
        { 3800, 40 }
    };
    start_sequence(seq, 3);
}

void buzzer_pps_exit(void)
{
    if (s_buzzer_mode != 0) return;
    static const buzzer_step_t seq[3] = {
        { 3800, 22 },
        { 0,    12 },
        { 2400, 40 }
    };
    start_sequence(seq, 3);
}

void buzzer_fault_alarm(void)
{
    if (s_buzzer_mode == 2) return; /* Plays in ALL_ON and ALARM_ONLY */
    static const buzzer_step_t seq[3] = {
        { 2600, 120 },
        { 0,     50 },
        { 1900, 180 }
    };
    start_sequence(seq, 3);
}

void buzzer_poll_1ms(void)
{
    if (s_q_len == 0) return;

    if (s_rem_ms > 0) {
        s_rem_ms--;
        if (s_rem_ms > 0) return;
    }

    s_q_idx++;
    if (s_q_idx < s_q_len) {
        s_rem_ms = s_queue[s_q_idx].duration_ms;
        pwm_apply(s_queue[s_q_idx].freq_hz);
    } else {
        s_q_len = 0;
        pwm_apply(0);
    }
}
