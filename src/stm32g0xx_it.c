/* stm32g0xx_it.c — Interrupt handlers */
#include "stm32g0xx_it.h"
#include "system_init.h"
#include "input.h"

void SysTick_Handler(void)
{
    HAL_IncTick();
}

void TIM17_IRQHandler(void)
{
    /* ponytail: clear flag directly, skip HAL overhead */
    if (__HAL_TIM_GET_FLAG(&(TIM_HandleTypeDef){.Instance = TIM17}, TIM_FLAG_UPDATE)) {
        __HAL_TIM_CLEAR_FLAG(&(TIM_HandleTypeDef){.Instance = TIM17}, TIM_FLAG_UPDATE);
        input_poll();
    }
}

void DMA1_Channel1_IRQHandler(void)
{
    HAL_DMA_IRQHandler(&hdma_tim16_ch1);
}
