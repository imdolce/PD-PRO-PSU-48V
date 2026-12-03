/* ina237.h — TI INA237 85V high-side power monitor driver (10 mΩ shunt) */
#ifndef INA237_H
#define INA237_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>

#define INA237_ADDR             0x40   /* A0=GND, A1=GND */
#define INA237_MANUF_ID_TI      0x5449 /* ASCII "TI" in reg 0x3E */
#define INA237_MAX_VOLTAGE_MV   85000  /* 85 V absolute rated common-mode */

typedef struct {
    int32_t bus_mv;    /* Clamped >= 0 mV */
    int32_t current_ma;/* Signed mA (1 mA/LSB) */
    int32_t power_mw;  /* Unsigned mW (0.2 mW/LSB from 24-bit POWER reg) */
} ina237_sample_t;

bool     ina237_init(void);
bool     ina237_is_present(void);
uint16_t ina237_read_manuf_id(void);

bool     ina237_read_sample(ina237_sample_t *sample);
bool     ina237_read_bus_voltage_mv(int32_t *mv_out);
bool     ina237_read_current_ma(int32_t *ma_out);
bool     ina237_read_power_mw(int32_t *mw_out);
bool     ina237_read_die_temp_c10(int16_t *c10_out);

#ifdef __cplusplus
}
#endif

#endif /* INA237_H */
