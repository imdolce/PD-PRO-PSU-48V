/* input.c — Rotary encoder (robust state machine) and debounced buttons */
#include "input.h"
#include "system_init.h"
#include "buzzer.h"

/* ---- Encoder state (Buxtronix state table with detent at 11) ---- */
#define DIR_NONE 0x00
#define DIR_CW   0x10
#define DIR_CCW  0x20

#define R_START     0x0
#define R_CW_FINAL  0x1
#define R_CW_BEGIN  0x2
#define R_CW_NEXT   0x3
#define R_CCW_BEGIN 0x4
#define R_CCW_FINAL 0x5
#define R_CCW_NEXT  0x6

static const uint8_t enc_table[7][4] = {
    /* 00          01           10           11 */
    {R_START,    R_CW_BEGIN,  R_CCW_BEGIN, R_START},           /* R_START */
    {R_CW_NEXT,  R_START,     R_CW_FINAL,  R_START | DIR_CW},  /* R_CW_FINAL */
    {R_CW_NEXT,  R_CW_BEGIN,  R_START,     R_START},           /* R_CW_BEGIN */
    {R_CW_NEXT,  R_CW_BEGIN,  R_CW_FINAL,  R_START},           /* R_CW_NEXT */
    {R_CCW_NEXT, R_START,     R_CCW_BEGIN, R_START},           /* R_CCW_BEGIN */
    {R_CCW_NEXT, R_CCW_FINAL, R_START,     R_START | DIR_CCW}, /* R_CCW_FINAL */
    {R_CCW_NEXT, R_CCW_FINAL, R_CCW_BEGIN, R_START},           /* R_CCW_NEXT */
};

static uint8_t enc_state = R_START;
static volatile int8_t enc_delta = 0;

/* ---- Button debounce ---- */
#define DEBOUNCE_MS 15

static volatile uint8_t enc_btn_flag = 0;
static volatile uint8_t enc_btn_long_flag = 0;
static uint16_t enc_btn_hold_ms = 0;
static bool enc_btn_long_fired = false;

static volatile uint8_t load_btn_flag = 0;
static uint8_t load_btn_cnt  = 0;
static uint8_t load_btn_prev = 1;

static void debounce_button(GPIO_TypeDef *port, uint16_t pin,
                            uint8_t *cnt, uint8_t *prev, volatile uint8_t *flag)
{
    uint8_t state = (HAL_GPIO_ReadPin(port, pin) == GPIO_PIN_SET) ? 1 : 0;
    if (state != *prev) {
        (*cnt)++;
        if (*cnt >= DEBOUNCE_MS) {
            *prev = state;
            *cnt = 0;
            if (state == 0) {  /* pressed (active low) */
                *flag = 1;
                buzzer_click();
            }
        }
    } else {
        *cnt = 0;
    }
}

/* ---- Public API ---- */

void input_poll(void)
{
    /* Read encoder pins PB3 (A) and PB4 (B) */
    uint8_t a = (HAL_GPIO_ReadPin(ENC_PORT, ENC_A_PIN) == GPIO_PIN_SET) ? 1 : 0;
    uint8_t b = (HAL_GPIO_ReadPin(ENC_PORT, ENC_B_PIN) == GPIO_PIN_SET) ? 1 : 0;
    uint8_t pin_state = (a << 1) | b;

    enc_state = enc_table[enc_state & 0x0F][pin_state];
    uint8_t result = enc_state & 0x30;

    if (result == DIR_CW) {
        enc_delta++;
        buzzer_click();
    } else if (result == DIR_CCW) {
        enc_delta--;
        buzzer_click();
    }

    /* Debounce Encoder button (PB5) with 1.5s long-press detection */
    uint8_t enc_pin = (HAL_GPIO_ReadPin(ENC_PORT, ENC_BTN_PIN) == GPIO_PIN_SET) ? 1 : 0;
    if (enc_pin == 0) {
        /* Pressed down (active low) */
        if (enc_btn_hold_ms < 60000) {
            enc_btn_hold_ms++;
        }
        if (enc_btn_hold_ms >= 1500 && !enc_btn_long_fired) {
            enc_btn_long_fired = true;
            enc_btn_long_flag = 1;
        }
    } else {
        /* Released (idle high) */
        if (enc_btn_hold_ms >= DEBOUNCE_MS) {
            if (!enc_btn_long_fired) {
                enc_btn_flag = 1;
                buzzer_click();
            }
        }
        enc_btn_hold_ms = 0;
        enc_btn_long_fired = false;
    }

    /* Debounce Load switch button (PA15) */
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

bool input_encoder_button_long_pressed(void)
{
    if (enc_btn_long_flag) {
        enc_btn_long_flag = 0;
        return true;
    }
    return false;
}

bool input_encoder_button_is_down(void)
{
    return (HAL_GPIO_ReadPin(ENC_PORT, ENC_BTN_PIN) == GPIO_PIN_RESET);
}

bool input_load_button_pressed(void)
{
    if (load_btn_flag) {
        load_btn_flag = 0;
        return true;
    }
    return false;
}
