/* stm32g0xx_hal_conf.h — HAL module configuration for STM32G031G8 */
#ifndef STM32G0XX_HAL_CONF_H
#define STM32G0XX_HAL_CONF_H

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Module enables ---- */
#define HAL_MODULE_ENABLED
#define HAL_GPIO_MODULE_ENABLED
#define HAL_RCC_MODULE_ENABLED
#define HAL_PWR_MODULE_ENABLED
#define HAL_CORTEX_MODULE_ENABLED
#define HAL_SPI_MODULE_ENABLED
#define HAL_I2C_MODULE_ENABLED
#define HAL_ADC_MODULE_ENABLED
#define HAL_TIM_MODULE_ENABLED
#define HAL_DMA_MODULE_ENABLED
#define HAL_FLASH_MODULE_ENABLED
#define HAL_EXTI_MODULE_ENABLED
#define HAL_IWDG_MODULE_ENABLED

/* ---- Oscillator values ---- */
#define HSE_VALUE            8000000U
#define HSE_STARTUP_TIMEOUT  100U
#define HSI_VALUE            16000000U
#define LSE_VALUE            32768U
#define LSE_STARTUP_TIMEOUT  5000U
#define LSI_VALUE            32000U
#define EXTERNAL_CLOCK_VALUE 12288000U

/* ---- System configuration ---- */
#define VDD_VALUE                    3300U
#define TICK_INT_PRIORITY            3U
#define USE_RTOS                     0U
#define PREFETCH_ENABLE              1U
#define INSTRUCTION_CACHE_ENABLE     1U

/* ---- SPI / I2C settings ---- */
#define USE_SPI_CRC                  0U

/* ---- Include HAL drivers ---- */
#ifdef HAL_RCC_MODULE_ENABLED
 #include "stm32g0xx_hal_rcc.h"
#endif
#ifdef HAL_GPIO_MODULE_ENABLED
 #include "stm32g0xx_hal_gpio.h"
#endif
#ifdef HAL_DMA_MODULE_ENABLED
 #include "stm32g0xx_hal_dma.h"
#endif
#ifdef HAL_CORTEX_MODULE_ENABLED
 #include "stm32g0xx_hal_cortex.h"
#endif
#ifdef HAL_ADC_MODULE_ENABLED
 #include "stm32g0xx_hal_adc.h"
 #include "stm32g0xx_hal_adc_ex.h"
#endif
#ifdef HAL_FLASH_MODULE_ENABLED
 #include "stm32g0xx_hal_flash.h"
 #include "stm32g0xx_hal_flash_ex.h"
#endif
#ifdef HAL_I2C_MODULE_ENABLED
 #include "stm32g0xx_hal_i2c.h"
#endif
#ifdef HAL_PWR_MODULE_ENABLED
 #include "stm32g0xx_hal_pwr.h"
 #include "stm32g0xx_hal_pwr_ex.h"
#endif
#ifdef HAL_SPI_MODULE_ENABLED
 #include "stm32g0xx_hal_spi.h"
#endif
#ifdef HAL_TIM_MODULE_ENABLED
 #include "stm32g0xx_hal_tim.h"
 #include "stm32g0xx_hal_tim_ex.h"
#endif
#ifdef HAL_EXTI_MODULE_ENABLED
 #include "stm32g0xx_hal_exti.h"
#endif
#ifdef HAL_IWDG_MODULE_ENABLED
 #include "stm32g0xx_hal_iwdg.h"
#endif

/* ---- Assert ---- */
/* #define USE_FULL_ASSERT 1U */

#ifdef __cplusplus
}
#endif

#endif /* STM32G0XX_HAL_CONF_H */
