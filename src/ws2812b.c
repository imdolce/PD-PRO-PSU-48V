/* ws2812b.c — Cycle-accurate WS2812B single-LED driver for STM32G0 @ 64MHz (PB8) */
#include "ws2812b.h"
#include "system_init.h"

void ws2812b_init(void)
{
    /* Ensure output pin is low and settled */
    HAL_GPIO_WritePin(WS2812B_PORT, WS2812B_PIN, GPIO_PIN_RESET);
    ws2812b_set_color(0, 0, 0);
}

__attribute__((noinline, optimize("O3")))
void ws2812b_set_color(uint8_t r, uint8_t g, uint8_t b)
{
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
                           int16_t temp_c10, bool is_pps_tune, bool is_epr_mode)
{
    /* 1. Fault Conditions: Over-Temperature (>65°C), Over-Current (>5.2A), or Under-Voltage (<4.0V) -> Flashing Red */
    bool is_fault = (temp_c10 > 650) || (current_ma > 5200) || (vbus_mv < 4000);
    if (is_fault) {
        if ((now_ms / 250) & 1) {
            ws2812b_set_color(60, 0, 0); /* Bright Red */
        } else {
            ws2812b_set_color(0, 0, 0);  /* OFF */
        }
        return;
    }

    /* 2. PPS / AVS Dynamic Tuning Mode -> Breathing / Pulsing Amber */
    if (is_pps_tune) {
        uint32_t phase = now_ms % 1200;
        uint8_t bright = (phase < 600) ? (6 + (phase * 44) / 600) : (50 - ((phase - 600) * 44) / 600);
        uint8_t r = bright;
        uint8_t g = (bright * 5) / 8;
        ws2812b_set_color(r, g, 0);
        return;
    }

    /* 3. EPR High Voltage (28V — 48V) -> Solid Purple / Magenta */
    if (is_epr_mode || vbus_mv >= 24000) {
        ws2812b_set_color(45, 0, 45); /* Solid Purple / Magenta */
        return;
    }

    /* 4. Mid-Voltage PD (9V — 20V) -> Solid Cyan / Green */
    if (vbus_mv > 7000) {
        ws2812b_set_color(0, 40, 35); /* Solid Cyan / Green */
        return;
    }

    /* 5. Standard Voltage (<= 5V) -> Solid Blue */
    ws2812b_set_color(0, 0, 45); /* Solid Blue */
}
