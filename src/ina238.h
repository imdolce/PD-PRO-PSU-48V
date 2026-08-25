/* ina238.h — INA238 power monitor driver */
#ifndef INA238_H
#define INA238_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>

#define INA238_ADDR  0x40  /* A0=GND, A1=GND */

bool     ina238_init(void);
uint16_t ina238_read_device_id(void);
int32_t  ina238_read_bus_voltage_mv(void);
int32_t  ina238_read_current_ma(void);
int32_t  ina238_read_power_mw(void);
int16_t  ina238_read_die_temp_c10(void);  /* °C × 10 */

#ifdef __cplusplus
}
#endif

#endif /* INA238_H */
