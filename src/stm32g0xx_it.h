/* stm32g0xx_it.h */
#ifndef STM32G0XX_IT_H
#define STM32G0XX_IT_H

#ifdef __cplusplus
extern "C" {
#endif

void SysTick_Handler(void);
void TIM17_IRQHandler(void);
void DMA1_Channel1_IRQHandler(void);

#ifdef __cplusplus
}
#endif

#endif /* STM32G0XX_IT_H */
