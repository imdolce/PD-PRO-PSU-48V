/* analog.h — ADC readings for VBUS sense and NTC thermistor */
#ifndef ANALOG_H
#define ANALOG_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

#define ANALOG_NTC_FAULT_TEMP  (-999) /* Returned on open/short circuit or ADC timeout */

uint32_t analog_read_vbus_mv(void);       /* VBUS voltage in mV via resistor divider */
int16_t  analog_read_ntc_temp_c10(void);  /* Temperature in °C × 10, or ANALOG_NTC_FAULT_TEMP */
int16_t  analog_ntc_raw_to_c10(uint32_t raw); /* Pure LUT conversion (exposed for unit tests) */

#ifdef __cplusplus
}
#endif

#endif /* ANALOG_H */
