/* ina238.c — INA238 power monitor driver for 10 mΩ shunt
 * Register reference from Linux kernel ina238 driver.
 * All registers are 16-bit, big-endian over I2C.
 */
#include "ina238.h"
#include "system_init.h"

/* Register addresses */
#define REG_CONFIG           0x00
#define REG_ADC_CONFIG       0x01
#define REG_SHUNT_CAL        0x02
#define REG_SHUNT_VOLTAGE    0x04
#define REG_BUS_VOLTAGE      0x05
#define REG_DIE_TEMP         0x06
#define REG_CURRENT          0x07
#define REG_POWER            0x08
#define REG_DIAG_ALERT       0x0B
#define REG_DEVICE_ID        0x3F

/* Calibration for 10 mΩ shunt with 1 mA LSB:
 * SHUNT_CAL = 819.2e6 × CURRENT_LSB × Rshunt
 *           = 819200000 × 0.001 × 0.01 = 8192 = 0x2000
 */
#define SHUNT_CAL_VALUE      8192

/* 16-sample averaging, 1052 µs conversion, continuous shunt+bus+temp */
#define ADC_CONFIG_DEFAULT   0xFB6A

/* LSB values */
#define BUS_VOLTAGE_LSB_UV   3125   /* 3.125 mV in µV */
#define CURRENT_LSB_UA       1000   /* 1 mA in µA */

/* ---- I2C helpers ---- */

static bool ina_write_reg(uint8_t reg, uint16_t val)
{
    uint8_t buf[2] = { (uint8_t)(val >> 8), (uint8_t)(val & 0xFF) };
    return HAL_I2C_Mem_Write(&hi2c1, INA238_ADDR << 1, reg,
                              I2C_MEMADD_SIZE_8BIT, buf, 2, 50) == HAL_OK;
}

static bool ina_read_reg(uint8_t reg, uint16_t *val)
{
    uint8_t buf[2];
    if (HAL_I2C_Mem_Read(&hi2c1, INA238_ADDR << 1, reg,
                          I2C_MEMADD_SIZE_8BIT, buf, 2, 50) != HAL_OK) {
        return false;
    }
    *val = ((uint16_t)buf[0] << 8) | buf[1];
    return true;
}

/* ---- Public API ---- */

bool ina238_init(void)
{
    /* Reset */
    if (!ina_write_reg(REG_CONFIG, 0x8000)) return false;
    HAL_Delay(2);

    /* Configure ADC */
    if (!ina_write_reg(REG_ADC_CONFIG, ADC_CONFIG_DEFAULT)) return false;

    /* Set calibration */
    if (!ina_write_reg(REG_SHUNT_CAL, SHUNT_CAL_VALUE)) return false;

    /* Enable SLOWALERT (averaged values for alerts) */
    if (!ina_write_reg(REG_DIAG_ALERT, 0x2000)) return false;

    return true;
}

uint16_t ina238_read_device_id(void)
{
    uint16_t id = 0;
    ina_read_reg(REG_DEVICE_ID, &id);
    return id;
}

int32_t ina238_read_bus_voltage_mv(void)
{
    uint16_t raw;
    if (!ina_read_reg(REG_BUS_VOLTAGE, &raw)) return -1;
    /* Bus voltage register: unsigned, LSB = 3.125 mV */
    return ((int32_t)raw * BUS_VOLTAGE_LSB_UV) / 1000;
}

int32_t ina238_read_current_ma(void)
{
    uint16_t raw;
    if (!ina_read_reg(REG_CURRENT, &raw)) return 0;
    /* Current register: signed 16-bit, LSB = 1 mA (with our calibration) */
    return (int16_t)raw;
}

int32_t ina238_read_power_mw(void)
{
    uint16_t raw;
    if (!ina_read_reg(REG_POWER, &raw)) return 0;
    /* Power register: unsigned, LSB = 0.2 × CURRENT_LSB × 25
     * = 0.2 × 1 mA × 25 = 5 mW ... actually:
     * Power LSB = 3.2 × CURRENT_LSB = 3.2 mW per datasheet
     * ponytail: just use the formula from the datasheet directly
     */
    return ((int32_t)raw * 32) / 10;  /* ×3.2 mW */
}

int16_t ina238_read_die_temp_c10(void)
{
    uint16_t raw;
    if (!ina_read_reg(REG_DIE_TEMP, &raw)) return -999;
    /* Die temp register: signed, 12-bit in [15:4], LSB = 125 m°C = 0.125°C
     * To get °C×10: (raw >> 4) × 125 / 100 = (raw >> 4) × 5 / 4
     */
    int16_t signed_raw = (int16_t)raw >> 4;
    return (signed_raw * 5) / 4;
}
