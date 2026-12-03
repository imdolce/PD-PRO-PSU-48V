/* stm32g0xx_it.c — Interrupt and hardware failsafe fault handlers */
#include "stm32g0xx_it.h"
#include "system_init.h"
#include "input.h"
#include "buzzer.h"

/* Immediately isolate output MOSFET and indicator on fatal CPU fault */
static inline void emergency_cutoff_load(void)
{
    LOAD_SW_PORT->BSRR = (uint32_t)LOAD_SW_PIN << 16;
    LED_IND_PORT->BSRR = (uint32_t)LED_IND_PIN << 16;
    TIM1->BDTR &= ~TIM_BDTR_MOE;
}

void NMI_Handler(void)
{
    emergency_cutoff_load();
    NVIC_SystemReset();
}

void HardFault_Handler(void)
{
    emergency_cutoff_load();
    NVIC_SystemReset();
}

void SysTick_Handler(void)
{
    HAL_IncTick();
}

void TIM17_IRQHandler(void)
{
    if (TIM17->SR & TIM_SR_UIF) {
        TIM17->SR = ~TIM_SR_UIF;
        /* 4 kHz (250 us) quadrature encoder oversampling */
        input_poll_encoder();

        /* Divide by 4 -> 1 kHz (1 ms) button debounce & non-blocking buzzer */
        static uint8_t div4 = 0;
        if (++div4 >= 4U) {
            div4 = 0;
            input_poll_buttons_1ms();
            buzzer_poll_1ms();
        }
    }
}
