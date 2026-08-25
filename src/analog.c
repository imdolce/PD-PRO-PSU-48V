/* analog.c — ADC readings for VBUS voltage sense and NTC thermistor
 *
 * VBUS sense: PA0 (ADC ch0) reads 3.754% of VBUS via resistor divider
 * NTC: PA5 (ADC ch5), circuit: 3V3 → NTC(10K@25°C, β=3380) → PA5 → 10K → GND
 */
#include "analog.h"
#include "system_init.h"
#include <math.h>

/* Read a single ADC channel */
static uint32_t adc_read_channel(uint32_t channel)
{
    ADC_ChannelConfTypeDef cfg = {0};
    cfg.Channel = channel;
    cfg.Rank    = ADC_REGULAR_RANK_1;
    cfg.SamplingTime = ADC_SAMPLINGTIME_COMMON_1;
    HAL_ADC_ConfigChannel(&hadc1, &cfg);

    HAL_ADC_Start(&hadc1);
    HAL_ADC_PollForConversion(&hadc1, 10);
    uint32_t val = HAL_ADC_GetValue(&hadc1);
    HAL_ADC_Stop(&hadc1);
    return val;
}

uint32_t analog_read_vbus_mv(void)
{
    uint32_t raw = adc_read_channel(ADC_CHANNEL_0);
    /*
     * V_adc = raw × 3300 / 4095  (mV)
     * V_bus = V_adc / 0.03754
     *       = raw × 3300 / (4095 × 0.03754)
     *       = raw × 3300 / 153.72
     *       ≈ raw × 21466 / 1000
     */
    return (raw * 21466UL) / 1000UL;
}

int16_t analog_read_ntc_temp_c10(void)
{
    uint32_t raw = adc_read_channel(ADC_CHANNEL_5);
    if (raw == 0 || raw >= 4095) return -999;  /* open/short circuit */

    /* V_adc = raw × 3.3 / 4095
     * R_ntc = 10000 × (3.3 / V_adc - 1) = 10000 × (4095 / raw - 1)
     */
    float r_ntc = 10000.0f * ((4095.0f / (float)raw) - 1.0f);

    /* Steinhart-Hart simplified (Beta parameter):
     * 1/T = 1/T0 + (1/B) × ln(R/R0)
     * T0 = 298.15 K (25°C), R0 = 10000 Ω, B = 3380
     */
    float t_kelvin = 1.0f / (1.0f / 298.15f + (1.0f / 3380.0f) * logf(r_ntc / 10000.0f));
    float t_celsius = t_kelvin - 273.15f;

    return (int16_t)(t_celsius * 10.0f);
}
