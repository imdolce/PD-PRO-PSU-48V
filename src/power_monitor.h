/* power_monitor.h — Unified power monitor abstraction for INA226 & INA238
 *
 * Allows switching between INA226 (temporary drop-in replacement, <= 36V)
 * and INA238 (production 48V EPR monitor, <= 85V).
 */
#ifndef POWER_MONITOR_H
#define POWER_MONITOR_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>
#include "ina226.h"
#include "ina238.h"

#if defined(USE_INA226)
  #define PWR_MON_NAME                 "INA226 (Max 36V)"
  #define PWR_MON_CHIP_LABEL           "INA226"
  #define PWR_MON_MAX_VOLTAGE_MV       36000
  #define pwr_mon_init                 ina226_init
  #define pwr_mon_read_bus_voltage_mv  ina226_read_bus_voltage_mv
  #define pwr_mon_read_current_ma      ina226_read_current_ma
  #define pwr_mon_read_power_mw        ina226_read_power_mw
  #define pwr_mon_read_id              ina226_read_die_id
  #define pwr_mon_is_ina226()          (true)
#else
  /* Default to INA238 */
  #define PWR_MON_NAME                 "INA238 (Max 85V)"
  #define PWR_MON_CHIP_LABEL           "INA238"
  #define PWR_MON_MAX_VOLTAGE_MV       85000
  #define pwr_mon_init                 ina238_init
  #define pwr_mon_read_bus_voltage_mv  ina238_read_bus_voltage_mv
  #define pwr_mon_read_current_ma      ina238_read_current_ma
  #define pwr_mon_read_power_mw        ina238_read_power_mw
  #define pwr_mon_read_id              ina238_read_device_id
  #define pwr_mon_is_ina226()          (false)
#endif

#ifdef __cplusplus
}
#endif

#endif /* POWER_MONITOR_H */
