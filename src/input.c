/* input.c — Rotary encoder (gray code) and debounced buttons
 *
 * Called from TIM17 ISR at 1 kHz. All state is polled, no pin interrupts.
 * Encoder: PB3 (A), PB4 (B) — gray code state machine
 * Buttons: PB5 (encoder btn), PA15 (load btn) — 20 ms debounce
 */
#include "input.h"
#include "system_init.h"

/* ---- Encoder state ---- */
static volatile int8_t  enc_delta = 0;
static uint8_t enc_last = 0;

/* Gray code lookup: [old_AB << 2 | new_AB] → delta (-1, 0, +1) */
static const int8_t enc_table[16] = {
     0, -1,  1,  0,
     1,  0,  0, -1,
    -1,  0,  0,  1,
     0,  1, -1,  0
};

/* ---- Button debounce ---- */
#define DEBOUNCE_MS 20

static volatile uint8_t enc_btn_flag = 0;
static volatile uint8_t load_btn_flag = 0;
static uint8_t enc_btn_cnt  = 0;
static uint8_t enc_btn_prev = 1;  /* idle high */
static uint8_t load_btn_cnt  = 0;
static uint8_t load_btn_prev = 1;

static void debounce_button(GPIO_TypeDef *port, uint16_t pin,
                            uint8_t *cnt, uint8_t *prev, volatile uint8_t *flag)
{
    uint8_t state = HAL_GPIO_ReadPin(port, pin);
    if (state != *prev) {
        (*cnt)++;
        if (*cnt >= DEBOUNCE_MS) {
            *prev = state;
            *cnt = 0;
            if (state == 0) {  /* pressed = low */
                *flag = 1;
            }
        }
    } else {
        *cnt = 0;
    }
}

/* ---- Public API ---- */

void input_poll(void)
{
    /* Encoder gray code */
    uint8_t a = HAL_GPIO_ReadPin(ENC_PORT, ENC_A_PIN);
    uint8_t b = HAL_GPIO_ReadPin(ENC_PORT, ENC_B_PIN);
    uint8_t now = (a << 1) | b;
    enc_delta += enc_table[(enc_last << 2) | now];
    enc_last = now;

    /* Buttons */
    debounce_button(ENC_PORT, ENC_BTN_PIN, &enc_btn_cnt, &enc_btn_prev, &enc_btn_flag);
    debounce_button(LOAD_BTN_PORT, LOAD_BTN_PIN, &load_btn_cnt, &load_btn_prev, &load_btn_flag);
}

int8_t input_get_encoder_delta(void)
{
    int8_t d = enc_delta;
    enc_delta = 0;
    return d;
}

bool input_encoder_button_pressed(void)
{
    if (enc_btn_flag) {
        enc_btn_flag = 0;
        return true;
    }
    return false;
}

bool input_load_button_pressed(void)
{
    if (load_btn_flag) {
        load_btn_flag = 0;
        return true;
    }
    return false;
}
