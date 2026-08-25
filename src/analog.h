/* analog.h — ADC readings for VBUS sense and NTC thermistor */
#ifndef ANALOG_H
#define ANALOG_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

uint32_t analog_read_vbus_mv(void);    /* VBUS voltage in mV via resistor divider */
int16_t  analog_read_ntc_temp_c10(void); /* Temperature in °C × 10 */

#ifdef __cplusplus
}
#endif

#endif /* ANALOG_H */
