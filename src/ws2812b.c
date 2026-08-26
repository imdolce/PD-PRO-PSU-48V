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
