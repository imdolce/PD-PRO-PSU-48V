/* analog.c — ADC readings for VBUS voltage sense and NTC thermistor
 *
 * VBUS sense: PA0 (ADC ch0) reads 3.754% of VBUS via resistor divider
 * NTC: PA5 (ADC ch5), circuit: 3V3 -> NTC(10K@25°C, β=3380) -> PA5 -> 10K -> GND
 *
 * Uses a 65-entry integer LUT + linear interpolation instead of libm logf(),
 * saving ~8-10 KB of Flash on Cortex-M0+ with <0.3 °C max error across -10..110 °C.
 */
#include "analog.h"
#include "system_init.h"
#include <stdbool.h>

#define ADC_AVG_SAMPLES 8U

/* Precomputed °C × 10 for raw = idx * 64 (idx = 0..64), 10K NTC β=3380, 10K pull-down */
static const int16_t ntc_lut_c10[65] = {
    -550, -548, -443, -376, -325, -283, -247, -215,
    -187, -160, -136, -113,  -91,  -71,  -51,  -32,
     -13,    5,   22,   39,   56,   73,   89,  105,
     122,  138,  154,  169,  185,  201,  218,  234,
     250,  267,  283,  300,  318,  335,  353,  372,
     391,  410,  431,  451,  473,  496,  519,  544,
     570,  598,  628,  659,  693,  731,  772,  817,
     869,  928,  997, 1081, 1188, 1331, 1550, 1978,
    2500
};

static bool adc_read_channel_avg(uint32_t channel, uint32_t *raw_out)
{
    ADC_ChannelConfTypeDef cfg = {0};
    cfg.Channel      = channel;
    cfg.Rank         = ADC_REGULAR_RANK_1;
    cfg.SamplingTime = ADC_SAMPLINGTIME_COMMON_1;
    if (HAL_ADC_ConfigChannel(&hadc1, &cfg) != HAL_OK) {
        return false;
    }

    uint32_t sum = 0;
    for (uint32_t i = 0; i < ADC_AVG_SAMPLES; i++) {
        if (HAL_ADC_Start(&hadc1) != HAL_OK) {
            return false;
        }
        if (HAL_ADC_PollForConversion(&hadc1, 10) != HAL_OK) {
            HAL_ADC_Stop(&hadc1);
            return false;
        }
        sum += HAL_ADC_GetValue(&hadc1);
        HAL_ADC_Stop(&hadc1);
    }

    *raw_out = (sum + (ADC_AVG_SAMPLES / 2U)) / ADC_AVG_SAMPLES;
    return true;
}

uint32_t analog_read_vbus_mv(void)
{
    uint32_t raw = 0;
    if (!adc_read_channel_avg(ADC_CHANNEL_0, &raw)) {
        return 0;
    }
    /* V_adc = raw * 3300 / 4095 mV; V_bus = V_adc / 0.03754 ≈ raw * 21466 / 1000 */
    return (raw * 21466UL) / 1000UL;
}

int16_t analog_ntc_raw_to_c10(uint32_t raw)
{
    /* Detect open-circuit (pulled to GND -> raw near 0) or short-circuit (near 3.3V -> 4095) */
    if (raw <= 30UL || raw >= 4060UL) {
        return ANALOG_NTC_FAULT_TEMP;
    }

    uint32_t idx = raw >> 6;         /* 0 .. 63 */
    uint32_t rem = raw & 0x3FUL;     /* 0 .. 63 */
    int32_t  t0  = ntc_lut_c10[idx];
    int32_t  t1  = ntc_lut_c10[idx + 1U];
    return (int16_t)(t0 + (((t1 - t0) * (int32_t)rem) >> 6));
}

int16_t analog_read_ntc_temp_c10(void)
{
    uint32_t raw = 0;
    if (!adc_read_channel_avg(ADC_CHANNEL_5, &raw)) {
        return ANALOG_NTC_FAULT_TEMP;
    }
    return analog_ntc_raw_to_c10(raw);
}
