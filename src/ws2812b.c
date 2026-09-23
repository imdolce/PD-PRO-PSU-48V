/* ws2812b.c — Cycle-accurate WS2812B single-LED driver for STM32G0 @ 64MHz (PB8) */
#include "ws2812b.h"
#include "system_init.h"
#include "settings.h"

static uint8_t s_ws_bright_pct = 50;

void ws2812b_init(void)
{
    s_ws_bright_pct = 50;
    /* Ensure output pin is low and settled */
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
    r = (uint8_t)(((uint16_t)r * s_ws_bright_pct) / 100);
    g = (uint8_t)(((uint16_t)g * s_ws_bright_pct) / 100);
    b = (uint8_t)(((uint16_t)b * s_ws_bright_pct) / 100);

    /* WS2812B expects GRB order, MSB first */
    uint32_t grb = ((uint32_t)g << 16) | ((uint32_t)r << 8) | b;

    /* Disable interrupts during the ~30us transmission to prevent timing distortion */
    __disable_irq();

    /* Reset pulse low before transfer */
    WS2812B_PORT->BSRR = (uint32_t)WS2812B_PIN << 16;
    for (volatile uint32_t d = 0; d < 800; d++) {
        __asm__ volatile("nop");
    }

    register uint32_t bsrr_addr = (uint32_t)&(WS2812B_PORT->BSRR);
    register uint32_t pin_set   = (uint32_t)WS2812B_PIN;
    register uint32_t pin_rst   = (uint32_t)WS2812B_PIN << 16;
    register uint32_t data      = grb << 8; /* align 24 bits to MSB */
    register uint32_t bits      = 24;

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

    /* Reset pulse low after transfer (>100us low) to latch colors into LED */
    WS2812B_PORT->BSRR = (uint32_t)WS2812B_PIN << 16;
    for (volatile uint32_t d = 0; d < 800; d++) {
        __asm__ volatile("nop");
    }

    __enable_irq();
}

void ws2812b_update_status(uint32_t now_ms, uint32_t vbus_mv, int32_t current_ma,
                           int16_t temp_c10, bool is_pps_tune, bool is_epr_mode,
                           bool load_on, uint32_t vin_adc_mv)
{
    /* 1. Fault Conditions:
     * Over-Temperature (> otp_threshold_c) or Over-Current (> ocp_limit_ma).
     * Under-Voltage (<4.0V) is ONLY evaluated when the load switch is ON,
     * or on the input sense ADC rail, because INA226/INA238 sits on the output
     * side of the load switch and naturally reads 0V when load is OFF!
     */
    uint32_t ocp_limit = (uint32_t)g_settings.ocp_limit_ma;
    uint32_t ocp_warn = (ocp_limit * g_settings.ocp_warn_pct) / 100;
    int16_t otp_limit_c10 = g_settings.otp_threshold_c * 10;

    bool uv_fault = load_on ? (vbus_mv < 4000) : (vin_adc_mv > 0 && vin_adc_mv < 4000);
    bool is_fault = (temp_c10 > otp_limit_c10) || (load_on && current_ma > (int32_t)ocp_limit) || uv_fault;

    if (is_fault) {
        if ((now_ms / 250) & 1) {
            ws2812b_set_color(60, 0, 0); /* Bright Red Flashing */
        } else {
            ws2812b_set_color(0, 0, 0);  /* OFF */
        }
        return;
    }

    /* 2. Overcurrent Threshold Warning: current reaches ocp_warn_pct of limit */
    if (load_on && current_ma >= (int32_t)ocp_warn) {
        if ((now_ms / 300) & 1) {
            ws2812b_set_color(50, 25, 0); /* Warning Amber Flashing */
        } else {
            ws2812b_set_color(10, 5, 0);
        }
        return;
    }

    /* 2. Determine representative voltage:
     * When load switch is OFF, use the USB-C input rail voltage (vin_adc_mv)
     * so the LED correctly reflects the active negotiated USB-PD voltage tier!
     */
    uint32_t effective_v = load_on ? vbus_mv : vin_adc_mv;

    /* 3. PPS / AVS Dynamic Tuning Mode -> Breathing / Pulsing Amber */
    if (is_pps_tune) {
        uint32_t phase = now_ms % 1200;
        uint8_t bright = (phase < 600) ? (6 + (phase * 44) / 600) : (50 - ((phase - 600) * 44) / 600);
        uint8_t r = bright;
        uint8_t g = (bright * 5) / 8;
        ws2812b_set_color(r, g, 0);
        return;
    }

    /* 4. Color by Voltage Tier (Solid bright if load_on, slightly softer if in standby) */
    uint8_t scale = load_on ? 100 : 50;

    /* EPR High Voltage (28V — 48V) -> Solid Purple / Magenta */
    if (is_epr_mode || effective_v >= 24000) {
        ws2812b_set_color((45 * scale) / 100, 0, (45 * scale) / 100);
        return;
    }

    /* Mid-Voltage PD (9V — 20V) -> Solid Cyan / Green */
    if (effective_v > 7000) {
        ws2812b_set_color(0, (40 * scale) / 100, (35 * scale) / 100);
        return;
    }

    /* Standard Voltage (<= 5V) -> Solid Blue */
    ws2812b_set_color(0, 0, (45 * scale) / 100);
}
