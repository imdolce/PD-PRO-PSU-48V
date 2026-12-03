/* ws2812b.c — Cycle-accurate WS2812B single-LED driver for STM32G0 @ 64MHz (PB8) */
#include "ws2812b.h"
#include "system_init.h"
#include "settings.h"
#include "analog.h"

static uint8_t s_ws_bright_pct = 50;

void ws2812b_init(void)
{
    s_ws_bright_pct = 50;
    HAL_GPIO_WritePin(WS2812B_PORT, WS2812B_PIN, GPIO_PIN_RESET);
    ws2812b_set_color(0, 0, 0);
}

void ws2812b_set_brightness(uint8_t percent)
{
    if (percent > 100) percent = 100;
    s_ws_bright_pct = percent;
}

uint8_t ws2812b_get_brightness(void)
{
    return s_ws_bright_pct;
}

__attribute__((noinline, optimize("O3")))
void ws2812b_set_color(uint8_t r, uint8_t g, uint8_t b)
{
    /* Apply master brightness scaling */
    r = (uint8_t)(((uint16_t)r * s_ws_bright_pct) / 100U);
    g = (uint8_t)(((uint16_t)g * s_ws_bright_pct) / 100U);
    b = (uint8_t)(((uint16_t)b * s_ws_bright_pct) / 100U);

    /* WS2812B expects GRB order, MSB first */
    uint32_t grb = ((uint32_t)g << 16) | ((uint32_t)r << 8) | b;

    /* Reset pulse low BEFORE transfer — interrupts stay enabled here */
    WS2812B_PORT->BSRR = (uint32_t)WS2812B_PIN << 16;
    for (volatile uint32_t d = 0; d < 800; d++) {
        __asm__ volatile("nop");
    }

    register uint32_t bsrr_addr = (uint32_t)&(WS2812B_PORT->BSRR);
    register uint32_t pin_set   = (uint32_t)WS2812B_PIN;
    register uint32_t pin_rst   = (uint32_t)WS2812B_PIN << 16;
    register uint32_t data      = grb << 8;
    register uint32_t bits      = 24;

    /* Mask interrupts ONLY for the ~30 us bit-bang burst */
    uint32_t primask = __get_PRIMASK();
    __disable_irq();

    __asm__ volatile (
        ".syntax unified                 \n"
        "1:\n"
        "   str  %[set], [%[bsrr]]       \n" /* Pin HIGH */
        "   lsls %[data], %[data], #1    \n" /* MSB -> Carry */
        "   bcs  2f                      \n" /* If bit 1 -> branch */
        /* ---- Bit 0 (High ~300ns, Low ~700ns) ---- */
        "   nop; nop; nop; nop; nop;     \n"
        "   nop; nop; nop; nop; nop;     \n"
        "   nop; nop; nop;               \n"
        "   str  %[rst], [%[bsrr]]       \n" /* Pin LOW */
        "   nop; nop; nop; nop; nop;     \n"
        "   nop; nop; nop; nop; nop;     \n"
        "   nop; nop; nop; nop; nop;     \n"
        "   nop; nop; nop; nop; nop;     \n"
        "   nop; nop; nop; nop; nop;     \n"
        "   nop; nop; nop; nop; nop;     \n"
        "   nop; nop;                    \n"
        "   b    3f                      \n"
        /* ---- Bit 1 (High ~800ns, Low ~350ns) ---- */
        "2:\n"
        "   nop; nop; nop; nop; nop;     \n"
        "   nop; nop; nop; nop; nop;     \n"
        "   nop; nop; nop; nop; nop;     \n"
        "   nop; nop; nop; nop; nop;     \n"
        "   nop; nop; nop; nop; nop;     \n"
        "   nop; nop; nop; nop; nop;     \n"
        "   nop; nop; nop; nop; nop;     \n"
        "   nop; nop; nop; nop; nop;     \n"
        "   nop; nop; nop;               \n"
        "   str  %[rst], [%[bsrr]]       \n" /* Pin LOW */
        "   nop; nop; nop; nop; nop;     \n"
        "   nop; nop; nop; nop; nop;     \n"
        "   nop; nop; nop;               \n"
        /* ---- Loop counter ---- */
        "3:\n"
        "   subs %[bits], %[bits], #1    \n"
        "   bne  1b                      \n"
        : [data] "+l" (data), [bits] "+l" (bits)
        : [bsrr] "l" (bsrr_addr), [set] "l" (pin_set), [rst] "l" (pin_rst)
        : "cc", "memory"
    );

    WS2812B_PORT->BSRR = (uint32_t)WS2812B_PIN << 16;
    if (!primask) __enable_irq();

    /* Latch reset low AFTER transfer — interrupts enabled */
    for (volatile uint32_t d = 0; d < 800; d++) {
        __asm__ volatile("nop");
    }
}

void ws2812b_update_status(uint32_t now_ms, uint32_t vbus_mv, int32_t current_ma,
                           int16_t temp_c10, bool is_pps_tune, bool is_epr_mode,
                           bool load_on, uint32_t vin_adc_mv, bool fault_latched)
{
    uint32_t ocp_limit    = (uint32_t)g_settings.ocp_limit_ma;
    uint32_t ocp_warn     = (ocp_limit * g_settings.ocp_warn_pct) / 100UL;
    int16_t  otp_limit_10 = (int16_t)(g_settings.otp_threshold_c * 10);

    bool ntc_fault = (temp_c10 <= -200 || temp_c10 == ANALOG_NTC_FAULT_TEMP);
    bool uv_fault  = load_on ? (vbus_mv < 3000UL) : (vin_adc_mv > 0UL && vin_adc_mv < 3800UL);
    bool is_fault  = fault_latched || ntc_fault || (temp_c10 >= otp_limit_10) ||
                     (load_on && current_ma >= (int32_t)ocp_limit) || uv_fault;

    if (is_fault) {
        if ((now_ms / 250UL) & 1UL) {
            ws2812b_set_color(60, 0, 0); /* Bright Red Flashing */
        } else {
            ws2812b_set_color(0, 0, 0);
        }
        return;
    }

    if (load_on && current_ma >= (int32_t)ocp_warn) {
        if ((now_ms / 300UL) & 1UL) {
            ws2812b_set_color(50, 25, 0); /* Warning Amber Flashing */
        } else {
            ws2812b_set_color(10, 5, 0);
        }
        return;
    }

    uint32_t effective_v = load_on ? vbus_mv : vin_adc_mv;

    if (is_pps_tune) {
        uint32_t phase  = now_ms % 1200UL;
        uint8_t  bright = (uint8_t)((phase < 600UL) ? (6UL + (phase * 44UL) / 600UL)
                                                    : (50UL - ((phase - 600UL) * 44UL) / 600UL));
        ws2812b_set_color(bright, (uint8_t)((bright * 5U) / 8U), 0);
        return;
    }

    uint8_t scale = load_on ? 100U : 45U;

    if (is_epr_mode || effective_v >= 24000UL) {
        ws2812b_set_color((uint8_t)((45U * scale) / 100U), 0, (uint8_t)((45U * scale) / 100U));
        return;
    }

    if (effective_v > 7000UL) {
        ws2812b_set_color(0, (uint8_t)((40U * scale) / 100U), (uint8_t)((35U * scale) / 100U));
        return;
    }

    ws2812b_set_color(0, 0, (uint8_t)((45U * scale) / 100U));
}
