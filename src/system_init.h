/* system_init.h — Peripheral handles, pin map, watchdog, and I2C recovery */
#ifndef SYSTEM_INIT_H
#define SYSTEM_INIT_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>
#include "stm32g0xx_hal.h"

/* Peripheral handles (defined in system_init.c) */
extern SPI_HandleTypeDef  hspi1;
extern I2C_HandleTypeDef  hi2c1;
extern ADC_HandleTypeDef  hadc1;
extern TIM_HandleTypeDef  htim1;  /* Buzzer hardware PWM on PA11 (TIM1_CH4) */

/* Pin definitions */
#define ENC_A_PIN        GPIO_PIN_3
#define ENC_B_PIN        GPIO_PIN_4
#define ENC_BTN_PIN      GPIO_PIN_5
#define ENC_PORT         GPIOB

#define LOAD_BTN_PIN     GPIO_PIN_15
#define LOAD_BTN_PORT    GPIOA
#define LOAD_SW_PIN      GPIO_PIN_1
#define LOAD_SW_PORT     GPIOB

#define LED_IND_PIN      GPIO_PIN_12
#define LED_IND_PORT     GPIOA

#define BUZZER_PIN       GPIO_PIN_11
#define BUZZER_PORT      GPIOA

#define WS2812B_PIN      GPIO_PIN_8
#define WS2812B_PORT     GPIOB

#define TFT_CS_PIN       GPIO_PIN_4
#define TFT_CS_PORT      GPIOA
#define TFT_RST_PIN      GPIO_PIN_6
#define TFT_RST_PORT     GPIOA
#define TFT_DC_PIN       GPIO_PIN_8
#define TFT_DC_PORT      GPIOA

void System_Init(void);
void Backlight_Set(uint8_t percent);
void I2C1_BusRecover(void);
void Watchdog_Init(void);
void Watchdog_Refresh(void);
void System_DelayMs(uint32_t ms);
void Timer17_Pause(bool pause);

#ifdef __cplusplus
}
#endif

#endif /* SYSTEM_INIT_H */
