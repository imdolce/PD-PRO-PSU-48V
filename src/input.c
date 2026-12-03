/* input.c — 4 kHz Gray-code quadrature encoder & 1 kHz debounced buttons
 *
 * NOTE: input_poll_encoder() runs at 4 kHz (250 us) and input_poll_buttons_1ms()
 * runs at 1 kHz inside TIM17_IRQHandler. Both remain strictly non-blocking.
 */
#include "input.h"
#include "system_init.h"

/* 16-entry Gray-code quadrature delta table indexed by (prev_ab << 2) | curr_ab.
 * Matches EC11 detent direction:
 *   CW  (11 -> 01 -> 00 -> 10 -> 11) sums +4 -> enc_delta++
 *   CCW (11 -> 10 -> 00 -> 01 -> 11) sums -4 -> enc_delta--
 * Contact bounce adds +1 then -1 (cancelling cleanly without resetting mid-detent).
 */
static const int8_t quad_table[16] = {
    /* curr: 00  01  10  11 */
     0, -1, +1,  0, /* prev = 00 */
    +1,  0,  0, -1, /* prev = 01 */
    -1,  0,  0, +1, /* prev = 10 */
     0, +1, -1,  0  /* prev = 11 */
};

static bool     enc_inited    = false;
static uint8_t  enc_prev      = 0x03;
static int8_t   quad_accum    = 0;
static uint16_t idle_ticks    = 0; /* 250 us ticks idle at detent 11 */
static volatile int8_t enc_delta = 0;

/* ---- Button debounce (1 kHz) ---- */
#define DEBOUNCE_MS 15U

static volatile uint8_t enc_btn_flag      = 0;
static volatile uint8_t enc_btn_long_flag = 0;
static uint16_t         enc_btn_hold_ms   = 0;
static bool             enc_btn_long_fired = false;

static volatile uint8_t load_btn_flag = 0;
static uint8_t          load_btn_cnt  = 0;
static uint8_t          load_btn_prev = 1;

static void debounce_button(GPIO_TypeDef *port, uint16_t pin,
                            uint8_t *cnt, uint8_t *prev, volatile uint8_t *flag)
{
    uint8_t state = (HAL_GPIO_ReadPin(port, pin) == GPIO_PIN_SET) ? 1U : 0U;
    if (state != *prev) {
        (*cnt)++;
        if (*cnt >= DEBOUNCE_MS) {
            *prev = state;
            *cnt  = 0;
            if (state == 0) { /* active low press */
                *flag = 1;
            }
        }
    } else {
        *cnt = 0;
    }
}

/* ---- Public API ---- */

void input_poll_encoder(void)
{
    uint32_t idr = ENC_PORT->IDR;
    uint8_t  a   = (idr & ENC_A_PIN) ? 1U : 0U;
    uint8_t  b   = (idr & ENC_B_PIN) ? 1U : 0U;
    uint8_t  ab  = (uint8_t)((a << 1) | b);

    if (!enc_inited) {
        enc_prev   = ab;
        enc_inited = true;
        return;
    }

    if (ab != enc_prev) {
        int8_t step = quad_table[(enc_prev << 2) | ab];
        enc_prev    = ab;
        idle_ticks  = 0;

        if (step != 0) {
            quad_accum += step;
            if (quad_accum >= 4) {
                quad_accum -= 4;
                if (enc_delta < 120) enc_delta++;
            } else if (quad_accum <= -4) {
                quad_accum += 4;
                if (enc_delta > -120) enc_delta--;
            }
        }
    } else if (ab == 0x03U && quad_accum != 0) {
        /* Idle at rest detent 11 for > 40 ms (160 * 250 us) -> re-sync partial jiggle */
        if (++idle_ticks >= 160U) {
            quad_accum = 0;
            idle_ticks = 0;
        }
    }
}

void input_poll_buttons_1ms(void)
{
    /* Encoder push button (PB5) with 1.5 s long-press detection */
    uint8_t enc_pin = (HAL_GPIO_ReadPin(ENC_PORT, ENC_BTN_PIN) == GPIO_PIN_SET) ? 1U : 0U;
    if (enc_pin == 0) {
        if (enc_btn_hold_ms < 60000U) {
            enc_btn_hold_ms++;
        }
        if (enc_btn_hold_ms >= 1500U && !enc_btn_long_fired) {
            enc_btn_long_fired = true;
            enc_btn_long_flag  = 1;
        }
    } else {
        if (enc_btn_hold_ms >= DEBOUNCE_MS && !enc_btn_long_fired) {
            enc_btn_flag = 1;
        }
        enc_btn_hold_ms    = 0;
        enc_btn_long_fired = false;
    }

    /* Load switch dedicated button (PA15) */
    debounce_button(LOAD_BTN_PORT, LOAD_BTN_PIN, &load_btn_cnt, &load_btn_prev, &load_btn_flag);
}

int8_t input_get_encoder_delta(void)
{
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    int8_t d  = enc_delta;
    enc_delta = 0;
    if (!primask) __enable_irq();
    return d;
}

bool input_encoder_button_pressed(void)
{
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    bool pressed = (enc_btn_flag != 0);
    enc_btn_flag = 0;
    if (!primask) __enable_irq();
    return pressed;
}

bool input_encoder_button_long_pressed(void)
{
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    bool pressed      = (enc_btn_long_flag != 0);
    enc_btn_long_flag = 0;
    if (!primask) __enable_irq();
    return pressed;
}

bool input_encoder_button_is_down(void)
{
    return (HAL_GPIO_ReadPin(ENC_PORT, ENC_BTN_PIN) == GPIO_PIN_RESET);
}

bool input_load_button_pressed(void)
{
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    bool pressed  = (load_btn_flag != 0);
    load_btn_flag = 0;
    if (!primask) __enable_irq();
    return pressed;
}
