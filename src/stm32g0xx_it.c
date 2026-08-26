/* stm32g0xx_it.c — Interrupt handlers */
#include "stm32g0xx_it.h"
#include "system_init.h"
#include "input.h"
#include "buzzer.h"

void SysTick_Handler(void)
{
    HAL_IncTick();
}

void TIM17_IRQHandler(void)
{
    if (TIM17->SR & TIM_SR_UIF) {
        TIM17->SR = ~TIM_SR_UIF;
        input_poll();
        buzzer_poll_1ms();
    }
}

void DMA1_Channel1_IRQHandler(void)
{
    HAL_DMA_IRQHandler(&hdma_tim16_ch1);
}
