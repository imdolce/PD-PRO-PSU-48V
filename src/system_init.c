/* system_init.c — Clock, GPIO, SPI1, I2C1 (+bus recovery), ADC1, TIM1/3/17, IWDG */
#include "system_init.h"

/* ---- Handle instances ---- */
SPI_HandleTypeDef  hspi1;
I2C_HandleTypeDef  hi2c1;
ADC_HandleTypeDef  hadc1;
TIM_HandleTypeDef  htim1;   /* Buzzer PWM (PA11 TIM1_CH4) */

static TIM_HandleTypeDef  htim3;   /* Backlight PWM (PB0 TIM3_CH3) */
static TIM_HandleTypeDef  htim17;  /* Encoder + buzzer 1 kHz tick */
static IWDG_HandleTypeDef hiwdg;
static bool               iwdg_started = false;

/* ---- Forward declarations ---- */
static void Clock_Config(void);
static void GPIO_Init(void);
static void SPI1_Init(void);
static void I2C1_Init(void);
static void ADC1_Init(void);
static void TIM1_Init(void);
static void TIM3_Init(void);
static void TIM17_Init(void);

/* ---- Public ---- */

void System_Init(void)
{
    HAL_Init();
    Clock_Config();
    GPIO_Init();
    SPI1_Init();
    I2C1_BusRecover(); /* Release any slave holding SDA low after reset */
    ADC1_Init();
    TIM1_Init();
    TIM3_Init();
    TIM17_Init();

    Backlight_Set(80);

    /* Start 1 kHz input + non-blocking buzzer timer */
    HAL_TIM_Base_Start_IT(&htim17);
}

void Backlight_Set(uint8_t percent)
{
    if (percent > 100) percent = 100;
    __HAL_TIM_SET_COMPARE(&htim3, TIM_CHANNEL_3, (uint32_t)percent * 10UL);
}

void Watchdog_Init(void)
{
    /* LSI ≈ 32 kHz, Prescaler /32 -> 1 kHz, Reload 2500 -> ~2.5 s timeout */
    hiwdg.Instance       = IWDG;
    hiwdg.Init.Prescaler = IWDG_PRESCALER_32;
    hiwdg.Init.Window    = IWDG_WINDOW_DISABLE;
    hiwdg.Init.Reload    = 2500U;
    if (HAL_IWDG_Init(&hiwdg) == HAL_OK) {
        iwdg_started = true;
    }
}

void Watchdog_Refresh(void)
{
    if (iwdg_started) {
        HAL_IWDG_Refresh(&hiwdg);
    }
}

void System_DelayMs(uint32_t ms)
{
    uint32_t start = HAL_GetTick();
    while ((HAL_GetTick() - start) < ms) {
        Watchdog_Refresh();
    }
}

void Timer17_Pause(bool pause)
{
    if (pause) {
        HAL_NVIC_DisableIRQ(TIM17_IRQn);
    } else {
        HAL_NVIC_EnableIRQ(TIM17_IRQn);
    }
}

/* ---- I2C1 Bus Recovery (9 SCL pulses + STOP) ---- */
static void i2c_bit_delay(void)
{
    for (volatile uint32_t i = 0; i < 64; i++) {
        __asm__ volatile("nop");
    }
}

void I2C1_BusRecover(void)
{
    __HAL_RCC_GPIOB_CLK_ENABLE();

    /* Reset I2C1 peripheral if previously enabled */
    __HAL_RCC_I2C1_FORCE_RESET();
    i2c_bit_delay();
    __HAL_RCC_I2C1_RELEASE_RESET();

    /* Configure PB6 (SCL) and PB7 (SDA) as open-drain GPIO outputs */
    GPIO_InitTypeDef g = {0};
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_6 | GPIO_PIN_7, GPIO_PIN_SET);
    g.Pin   = GPIO_PIN_6 | GPIO_PIN_7;
    g.Mode  = GPIO_MODE_OUTPUT_OD;
    g.Pull  = GPIO_PULLUP;
    g.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(GPIOB, &g);

    /* Clock up to 9 pulses until SDA is released high */
    for (uint8_t i = 0; i < 9; i++) {
        if (HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_7) == GPIO_PIN_SET) {
            break;
        }
        HAL_GPIO_WritePin(GPIOB, GPIO_PIN_6, GPIO_PIN_RESET);
        i2c_bit_delay();
        HAL_GPIO_WritePin(GPIOB, GPIO_PIN_6, GPIO_PIN_SET);
        i2c_bit_delay();
    }

    /* Generate explicit STOP condition: SDA low -> SCL high -> SDA high */
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_7, GPIO_PIN_RESET);
    i2c_bit_delay();
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_6, GPIO_PIN_SET);
    i2c_bit_delay();
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_7, GPIO_PIN_SET);
    i2c_bit_delay();

    /* Restore AF6 I2C1 pins and re-initialize peripheral */
    g.Pin       = GPIO_PIN_6 | GPIO_PIN_7;
    g.Mode      = GPIO_MODE_AF_OD;
    g.Pull      = GPIO_PULLUP;
    g.Speed     = GPIO_SPEED_FREQ_HIGH;
    g.Alternate = GPIO_AF6_I2C1;
    HAL_GPIO_Init(GPIOB, &g);

    I2C1_Init();
}

/* ---- Clock: HSI16 -> PLL -> 64 MHz ---- */
static void Clock_Config(void)
{
    RCC_OscInitTypeDef osc = {0};
    osc.OscillatorType      = RCC_OSCILLATORTYPE_HSI | RCC_OSCILLATORTYPE_LSI;
    osc.HSIState            = RCC_HSI_ON;
    osc.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
    osc.LSIState            = RCC_LSI_ON;
    osc.PLL.PLLState        = RCC_PLL_ON;
    osc.PLL.PLLSource       = RCC_PLLSOURCE_HSI;
    osc.PLL.PLLM            = RCC_PLLM_DIV1;   /* 16 MHz into PLL */
    osc.PLL.PLLN            = 8;               /* VCO = 128 MHz   */
    osc.PLL.PLLR            = RCC_PLLR_DIV2;   /* PLLR = 64 MHz   */
    osc.PLL.PLLP            = RCC_PLLP_DIV2;
    HAL_RCC_OscConfig(&osc);

    RCC_ClkInitTypeDef clk = {0};
    clk.ClockType      = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_PCLK1;
    clk.SYSCLKSource   = RCC_SYSCLKSOURCE_PLLCLK;
    clk.AHBCLKDivider  = RCC_SYSCLK_DIV1;
    clk.APB1CLKDivider = RCC_HCLK_DIV1;
    HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_2);
}

/* ---- GPIO ---- */
static void GPIO_Init(void)
{
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();

    /* Pre-latch safe output states BEFORE configuring pins as outputs */
    HAL_GPIO_WritePin(LOAD_SW_PORT, LOAD_SW_PIN, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(LED_IND_PORT, LED_IND_PIN, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(WS2812B_PORT, WS2812B_PIN, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(TFT_CS_PORT,  TFT_CS_PIN,  GPIO_PIN_SET);
    HAL_GPIO_WritePin(TFT_RST_PORT, TFT_RST_PIN, GPIO_PIN_SET);
    HAL_GPIO_WritePin(TFT_DC_PORT,  TFT_DC_PIN,  GPIO_PIN_RESET);

    GPIO_InitTypeDef g = {0};

    /* Load switch MOSFET PB1 — output push-pull, guaranteed LOW */
    g.Pin   = LOAD_SW_PIN;
    g.Mode  = GPIO_MODE_OUTPUT_PP;
    g.Pull  = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(LOAD_SW_PORT, &g);

    /* LED indicator PA12 — output push-pull */
    g.Pin = LED_IND_PIN;
    HAL_GPIO_Init(LED_IND_PORT, &g);

    /* Encoder inputs PB3, PB4, PB5 — input pull-up */
    g.Pin   = ENC_A_PIN | ENC_B_PIN | ENC_BTN_PIN;
    g.Mode  = GPIO_MODE_INPUT;
    g.Pull  = GPIO_PULLUP;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(ENC_PORT, &g);

    /* Load button PA15 — input pull-up */
    g.Pin = LOAD_BTN_PIN;
    HAL_GPIO_Init(LOAD_BTN_PORT, &g);

    /* Buzzer PA11 — TIM1_CH4 hardware PWM (AF2) */
    g.Pin       = BUZZER_PIN;
    g.Mode      = GPIO_MODE_AF_PP;
    g.Pull      = GPIO_NOPULL;
    g.Speed     = GPIO_SPEED_FREQ_LOW;
    g.Alternate = GPIO_AF2_TIM1;
    HAL_GPIO_Init(BUZZER_PORT, &g);

    /* WS2812B LED DIN PB8 — direct GPIO high-speed output */
    g.Pin   = WS2812B_PIN;
    g.Mode  = GPIO_MODE_OUTPUT_PP;
    g.Pull  = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    HAL_GPIO_Init(WS2812B_PORT, &g);

    /* TFT control: CS(PA4), RST(PA6), DC(PA8) — output push-pull (MEDIUM slew for clean edges) */
    g.Pin   = TFT_CS_PIN | TFT_RST_PIN | TFT_DC_PIN;
    g.Speed = GPIO_SPEED_FREQ_MEDIUM;
    HAL_GPIO_Init(GPIOA, &g);

    /* SPI1 pins: PA1(SCK/AF0), PA7(MOSI/AF0) — MEDIUM slew prevents 8 MHz ringing/crosstalk */
    g.Pin       = GPIO_PIN_1 | GPIO_PIN_7;
    g.Mode      = GPIO_MODE_AF_PP;
    g.Pull      = GPIO_NOPULL;
    g.Speed     = GPIO_SPEED_FREQ_MEDIUM;
    g.Alternate = GPIO_AF0_SPI1;
    HAL_GPIO_Init(GPIOA, &g);

    /* ADC pins: PA0 (VBUS sense), PA5 (NTC) — analog */
    g.Pin  = GPIO_PIN_0 | GPIO_PIN_5;
    g.Mode = GPIO_MODE_ANALOG;
    g.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOA, &g);

    /* TIM3 CH3: PB0 (backlight PWM, AF1) */
    g.Pin       = GPIO_PIN_0;
    g.Mode      = GPIO_MODE_AF_PP;
    g.Pull      = GPIO_NOPULL;
    g.Speed     = GPIO_SPEED_FREQ_LOW;
    g.Alternate = GPIO_AF1_TIM3;
    HAL_GPIO_Init(GPIOB, &g);
}

/* ---- SPI1: ILI9341 display, master, 8 MHz ---- */
static void SPI1_Init(void)
{
    __HAL_RCC_SPI1_CLK_ENABLE();

    hspi1.Instance               = SPI1;
    hspi1.Init.Mode              = SPI_MODE_MASTER;
    hspi1.Init.Direction         = SPI_DIRECTION_2LINES;
    hspi1.Init.DataSize          = SPI_DATASIZE_8BIT;
    hspi1.Init.CLKPolarity       = SPI_POLARITY_LOW;
    hspi1.Init.CLKPhase          = SPI_PHASE_1EDGE;
    hspi1.Init.NSS               = SPI_NSS_SOFT;
    hspi1.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_8;  /* 64/8 = 8 MHz */
    hspi1.Init.FirstBit          = SPI_FIRSTBIT_MSB;
    hspi1.Init.TIMode            = SPI_TIMODE_DISABLE;
    hspi1.Init.CRCCalculation    = SPI_CRCCALCULATION_DISABLE;
    HAL_SPI_Init(&hspi1);
}

/* ---- I2C1: HUSB238A + INA237, 400 kHz ---- */
static void I2C1_Init(void)
{
    __HAL_RCC_I2C1_CLK_ENABLE();

    hi2c1.Instance             = I2C1;
    hi2c1.Init.Timing          = 0x00602173;  /* 400 kHz @ 64 MHz PCLK */
    hi2c1.Init.OwnAddress1     = 0;
    hi2c1.Init.AddressingMode  = I2C_ADDRESSINGMODE_7BIT;
    hi2c1.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
    hi2c1.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
    hi2c1.Init.NoStretchMode   = I2C_NOSTRETCH_DISABLE;
    HAL_I2C_Init(&hi2c1);
}

/* ---- ADC1: PA0 (ch0, VBUS), PA5 (ch5, NTC) ---- */
static void ADC1_Init(void)
{
    __HAL_RCC_ADC_CLK_ENABLE();

    hadc1.Instance                   = ADC1;
    hadc1.Init.ClockPrescaler        = ADC_CLOCK_SYNC_PCLK_DIV4;  /* 16 MHz */
    hadc1.Init.Resolution            = ADC_RESOLUTION_12B;
    hadc1.Init.DataAlign             = ADC_DATAALIGN_RIGHT;
    hadc1.Init.ScanConvMode          = ADC_SCAN_DISABLE;
    hadc1.Init.EOCSelection          = ADC_EOC_SINGLE_CONV;
    hadc1.Init.LowPowerAutoWait      = DISABLE;
    hadc1.Init.LowPowerAutoPowerOff  = DISABLE;
    hadc1.Init.ContinuousConvMode    = DISABLE;
    hadc1.Init.NbrOfConversion       = 1;
    hadc1.Init.DiscontinuousConvMode = DISABLE;
    hadc1.Init.ExternalTrigConv      = ADC_SOFTWARE_START;
    hadc1.Init.TriggerFrequencyMode  = ADC_TRIGGER_FREQ_LOW;
    hadc1.Init.SamplingTimeCommon1   = ADC_SAMPLETIME_39CYCLES_5;
    hadc1.Init.SamplingTimeCommon2   = ADC_SAMPLETIME_39CYCLES_5;
    hadc1.Init.Overrun               = ADC_OVR_DATA_OVERWRITTEN;
    HAL_ADC_Init(&hadc1);
    HAL_ADCEx_Calibration_Start(&hadc1);
}

/* ---- TIM1: Non-blocking Buzzer PWM on PA11 (CH4), 1 MHz base clock ---- */
static void TIM1_Init(void)
{
    __HAL_RCC_TIM1_CLK_ENABLE();

    htim1.Instance               = TIM1;
    htim1.Init.Prescaler         = 63;    /* 64 MHz / 64 = 1 MHz */
    htim1.Init.CounterMode       = TIM_COUNTERMODE_UP;
    htim1.Init.Period            = 332;   /* Default ~3 kHz */
    htim1.Init.ClockDivision     = TIM_CLOCKDIVISION_DIV1;
    htim1.Init.RepetitionCounter = 0;
    htim1.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE;
    HAL_TIM_PWM_Init(&htim1);

    TIM_OC_InitTypeDef oc = {0};
    oc.OCMode       = TIM_OCMODE_PWM1;
    oc.Pulse        = 0; /* Silent at boot */
    oc.OCPolarity   = TIM_OCPOLARITY_HIGH;
    oc.OCFastMode   = TIM_OCFAST_DISABLE;
    oc.OCIdleState  = TIM_OCIDLESTATE_RESET;
    HAL_TIM_PWM_ConfigChannel(&htim1, &oc, TIM_CHANNEL_4);
    HAL_TIM_PWM_Start(&htim1, TIM_CHANNEL_4);
}

/* ---- TIM3: Backlight PWM on PB0 (CH3), 1 kHz ---- */
static void TIM3_Init(void)
{
    __HAL_RCC_TIM3_CLK_ENABLE();

    htim3.Instance               = TIM3;
    htim3.Init.Prescaler         = 63;    /* 1 MHz */
    htim3.Init.CounterMode       = TIM_COUNTERMODE_UP;
    htim3.Init.Period            = 999;   /* 1 kHz */
    htim3.Init.ClockDivision     = TIM_CLOCKDIVISION_DIV1;
    htim3.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE;
    HAL_TIM_PWM_Init(&htim3);

    TIM_OC_InitTypeDef oc = {0};
    oc.OCMode     = TIM_OCMODE_PWM1;
    oc.Pulse      = 0;
    oc.OCPolarity = TIM_OCPOLARITY_HIGH;
    oc.OCFastMode = TIM_OCFAST_DISABLE;
    HAL_TIM_PWM_ConfigChannel(&htim3, &oc, TIM_CHANNEL_3);
    HAL_TIM_PWM_Start(&htim3, TIM_CHANNEL_3);
}

/* ---- TIM17: 4 kHz encoder oversampling (250 us) + 1 kHz button/buzzer tick ---- */
static void TIM17_Init(void)
{
    __HAL_RCC_TIM17_CLK_ENABLE();

    htim17.Instance               = TIM17;
    htim17.Init.Prescaler         = 63;    /* 1 MHz tick */
    htim17.Init.CounterMode       = TIM_COUNTERMODE_UP;
    htim17.Init.Period            = 249;   /* 4 kHz interrupt (250 us) */
    htim17.Init.ClockDivision     = TIM_CLOCKDIVISION_DIV1;
    htim17.Init.RepetitionCounter = 0;
    htim17.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
    HAL_TIM_Base_Init(&htim17);

    /* Priority 2 (SysTick stays at 3, keep ISR ultra-short < 5 µs) */
    HAL_NVIC_SetPriority(TIM17_IRQn, 2, 0);
    HAL_NVIC_EnableIRQ(TIM17_IRQn);
}
