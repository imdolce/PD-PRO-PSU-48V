/* ina237.c — TI INA237 85V power monitor driver for 10 mΩ shunt
 *
 * Register map per TI INA237 datasheet (SBOS993):
 *   0x00 CONFIG          (16-bit R/W, ADCRANGE=0 -> ±163.84 mV)
 *   0x01 ADC_CONFIG      (16-bit R/W)
 *   0x02 SHUNT_CAL       (16-bit R/W, 819.2e6 * Current_LSB * Rshunt)
 *   0x05 VBUS            (16-bit signed,   3.125 mV/LSB)
 *   0x06 DIETEMP         (12-bit signed in [15:4], 125 m°C/LSB)
 *   0x07 CURRENT         (16-bit signed,   1 mA/LSB with SHUNT_CAL=8192)
 *   0x08 POWER           (24-bit unsigned, 0.2 * Current_LSB = 0.2 mW/LSB)
 *   0x0B DIAG_ALRT       (16-bit R/W)
 *   0x3E MANUFACTURER_ID (16-bit R, 0x5449 "TI")
 *
 * NOTE: Unlike INA238, INA237 does NOT implement Device ID register 0x3F.
 */
#include "ina237.h"
#include "system_init.h"

#define INA237_REG_CONFIG        0x00
#define INA237_REG_ADC_CONFIG    0x01
#define INA237_REG_SHUNT_CAL     0x02
#define INA237_REG_SHUNT_VOLT    0x04
#define INA237_REG_BUS_VOLT      0x05
#define INA237_REG_DIE_TEMP      0x06
#define INA237_REG_CURRENT       0x07
#define INA237_REG_POWER         0x08
#define INA237_REG_DIAG_ALRT     0x0B
#define INA237_REG_MANUF_ID      0x3E

/* SHUNT_CAL for Rshunt = 10 mΩ, Current_LSB = 1 mA, ADCRANGE = 0 (±163.84 mV):
 * SHUNT_CAL = 819.2e6 * 0.001 A * 0.010 Ω = 8192 (0x2000).
 * Full-scale current = ±16.384 A (plenty of headroom for 5 A EPR).
 */
#define INA237_SHUNT_CAL_VAL     8192U

/* 16-sample averaging, 1052 µs conversion time, continuous shunt+bus+temp */
#define INA237_ADC_CONFIG_VAL    0xFB6AU

/* SLOWALERT: evaluate alerts on averaged values */
#define INA237_DIAG_ALRT_VAL     0x2000U

#define INA237_I2C_TIMEOUT_MS    25U

/* ---- I2C helpers ---- */

static bool ina237_write_reg16(uint8_t reg, uint16_t val)
{
    uint8_t buf[2] = { (uint8_t)(val >> 8), (uint8_t)(val & 0xFFU) };
    return HAL_I2C_Mem_Write(&hi2c1, (uint16_t)(INA237_ADDR << 1), reg,
                             I2C_MEMADD_SIZE_8BIT, buf, 2, INA237_I2C_TIMEOUT_MS) == HAL_OK;
}

static bool ina237_read_reg16(uint8_t reg, uint16_t *val)
{
    uint8_t buf[2];
    if (HAL_I2C_Mem_Read(&hi2c1, (uint16_t)(INA237_ADDR << 1), reg,
                         I2C_MEMADD_SIZE_8BIT, buf, 2, INA237_I2C_TIMEOUT_MS) != HAL_OK) {
        return false;
    }
    *val = ((uint16_t)buf[0] << 8) | buf[1];
    return true;
}

static bool ina237_read_reg24(uint8_t reg, uint32_t *val)
{
    uint8_t buf[3];
    if (HAL_I2C_Mem_Read(&hi2c1, (uint16_t)(INA237_ADDR << 1), reg,
                         I2C_MEMADD_SIZE_8BIT, buf, 3, INA237_I2C_TIMEOUT_MS) != HAL_OK) {
        return false;
    }
    *val = ((uint32_t)buf[0] << 16) | ((uint32_t)buf[1] << 8) | (uint32_t)buf[2];
    return true;
}

/* ---- Public API ---- */

bool ina237_is_present(void)
{
    uint16_t mid = 0;
    if (!ina237_read_reg16(INA237_REG_MANUF_ID, &mid)) return false;
    return (mid == INA237_MANUF_ID_TI);
}

uint16_t ina237_read_manuf_id(void)
{
    uint16_t mid = 0;
    ina237_read_reg16(INA237_REG_MANUF_ID, &mid);
    return mid;
}

bool ina237_init(void)
{
    /* Verify TI Manufacturer ID at 0x3E before touching configuration registers */
    if (!ina237_is_present()) return false;

    /* Issue software reset (Bit 15 = 1) */
    if (!ina237_write_reg16(INA237_REG_CONFIG, 0x8000U)) return false;
    HAL_Delay(2);

    /* Ensure ADCRANGE = 0 (±163.84 mV) */
    if (!ina237_write_reg16(INA237_REG_CONFIG, 0x0000U)) return false;

    /* Configure continuous shunt + bus + die temp with 16x averaging */
    if (!ina237_write_reg16(INA237_REG_ADC_CONFIG, INA237_ADC_CONFIG_VAL)) return false;

    /* Program SHUNT_CAL for 10 mΩ shunt, 1 mA LSB */
    if (!ina237_write_reg16(INA237_REG_SHUNT_CAL, INA237_SHUNT_CAL_VAL)) return false;

    /* Configure SLOWALERT */
    if (!ina237_write_reg16(INA237_REG_DIAG_ALRT, INA237_DIAG_ALRT_VAL)) return false;

    return true;
}

bool ina237_read_bus_voltage_mv(int32_t *mv_out)
{
    if (!mv_out) return false;
    uint16_t raw = 0;
    if (!ina237_read_reg16(INA237_REG_BUS_VOLT, &raw)) return false;

    /* VBUS is 16-bit signed two's complement, LSB = 3.125 mV = 25/8 mV */
    int16_t sraw = (int16_t)raw;
    if (sraw <= 0) {
        *mv_out = 0;
    } else {
        *mv_out = ((int32_t)sraw * 25) / 8;
    }
    return true;
}

bool ina237_read_current_ma(int32_t *ma_out)
{
    if (!ma_out) return false;
    uint16_t raw = 0;
    if (!ina237_read_reg16(INA237_REG_CURRENT, &raw)) return false;

    /* CURRENT is 16-bit signed two's complement, LSB = 1 mA */
    *ma_out = (int32_t)(int16_t)raw;
    return true;
}

bool ina237_read_power_mw(int32_t *mw_out)
{
    if (!mw_out) return false;
    uint32_t raw24 = 0;
    if (!ina237_read_reg24(INA237_REG_POWER, &raw24)) return false;

    /* POWER is 24-bit unsigned, LSB = 0.2 * Current_LSB = 0.2 mW
     * Max at 48V * 5A = 240W -> raw24 = 1,200,000 -> (raw24 + 2) / 5 = 240,000 mW
     */
    *mw_out = (int32_t)((raw24 + 2UL) / 5UL);
    return true;
}

bool ina237_read_die_temp_c10(int16_t *c10_out)
{
    if (!c10_out) return false;
    uint16_t raw = 0;
    if (!ina237_read_reg16(INA237_REG_DIE_TEMP, &raw)) return false;

    /* DIETEMP: 12-bit signed in [15:4], LSB = 125 m°C = 0.125 °C -> °C×10 = (raw>>4)*5/4 */
    int16_t signed_raw = (int16_t)raw >> 4;
    *c10_out = (int16_t)((signed_raw * 5) / 4);
    return true;
}

bool ina237_read_sample(ina237_sample_t *sample)
{
    if (!sample) return false;
    if (!ina237_read_bus_voltage_mv(&sample->bus_mv)) return false;
    if (!ina237_read_current_ma(&sample->current_ma)) return false;
    if (!ina237_read_power_mw(&sample->power_mw)) return false;
    return true;
}
