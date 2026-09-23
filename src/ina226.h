/* ina226.h — INA226 power monitor driver
 * Ported from Linux kernel drivers/hwmon/ina2xx.c for STM32G0.
 *
 * NOTE: INA226 max VBUS is 36V! Use ONLY for testing <= 20V PDOs / PPS <= 21V.
 * Do NOT apply 28V, 36V, or 48V EPR when INA226 is populated.
 */
#ifndef INA226_H
#define INA226_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>

#define INA226_ADDR            0x40  /* A0=GND, A1=GND */

/* Linux kernel ina2xx register definitions for INA226 */
#define INA226_REG_CONFIG      0x00
#define INA226_REG_SHUNT_VOLT  0x01
#define INA226_REG_BUS_VOLT    0x02
#define INA226_REG_POWER       0x03
#define INA226_REG_CURRENT     0x04
#define INA226_REG_CALIBRATION 0x05
#define INA226_REG_MASK_ENABLE 0x06
#define INA226_REG_ALERT_LIMIT 0x07
#define INA226_REG_MANUF_ID    0xFE  /* 0x5449 ("TI") */
#define INA226_REG_DIE_ID      0xFF  /* 0x2260 */

bool     ina226_init(void);
bool     ina226_is_present(void);
uint16_t ina226_read_die_id(void);
int32_t  ina226_read_bus_voltage_mv(void);
int32_t  ina226_read_current_ma(void);
int32_t  ina226_read_power_mw(void);

#ifdef __cplusplus
}
#endif

#endif /* INA226_H */
