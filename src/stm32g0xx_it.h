/* stm32g0xx_it.h — Interrupt & fault handler declarations */
#ifndef STM32G0XX_IT_H
#define STM32G0XX_IT_H

#ifdef __cplusplus
extern "C" {
#endif

void NMI_Handler(void);
void HardFault_Handler(void);
void SysTick_Handler(void);
void TIM17_IRQHandler(void);

#ifdef __cplusplus
}
#endif

#endif /* STM32G0XX_IT_H */
