/* ina226.c — INA226 power monitor driver for 10 mΩ shunt
 * Ported from Linux kernel drivers/hwmon/ina2xx.c for STM32G0.
 * All registers are 16-bit, big-endian over I2C.
 */
#include "ina226.h"
#include "system_init.h"

/* Linux INA226_CONFIG_DEFAULT:
 * Bits [15]    = 0: Normal operation
 * Bits [14:12] = 100: Reserved (default)
 * Bits [11:9]  = 010: 16-sample averaging
 * Bits [8:6]   = 100: 1.1 ms bus voltage conversion time
 * Bits [5:3]   = 100: 1.1 ms shunt voltage conversion time
 * Bits [2:0]   = 111: Continuous shunt and bus measurement
 * Total = 0x4527
 */
#define INA226_CONFIG_DEFAULT  0x4527

/* Calibration for 10 mΩ shunt with 1 mA LSB:
 * CAL = 0.00512 / (Current_LSB * Rshunt)
 *     = 0.00512 / (0.001 * 0.010)
 *     = 512 = 0x0200
 *
 * Current register (0x04) will directly read 1 mA / LSB (signed 16-bit).
 * Power register (0x03) will read 25 mW / LSB (25 * Current_LSB = 25 mW).
 * Bus voltage register (0x02) has a fixed hardware LSB of 1.25 mV.
 */
#define INA226_CAL_VALUE       512

/* ---- I2C helpers ---- */

static bool ina226_write_reg(uint8_t reg, uint16_t val)
{
    uint8_t buf[2] = { (uint8_t)(val >> 8), (uint8_t)(val & 0xFF) };
    return HAL_I2C_Mem_Write(&hi2c1, INA226_ADDR << 1, reg,
                              I2C_MEMADD_SIZE_8BIT, buf, 2, 50) == HAL_OK;
}

static bool ina226_read_reg(uint8_t reg, uint16_t *val)
{
    uint8_t buf[2];
    if (HAL_I2C_Mem_Read(&hi2c1, INA226_ADDR << 1, reg,
                          I2C_MEMADD_SIZE_8BIT, buf, 2, 50) != HAL_OK) {
        return false;
    }
    *val = ((uint16_t)buf[0] << 8) | buf[1];
    return true;
}

/* ---- Public API ---- */

bool ina226_init(void)
{
    /* 1. Issue software reset (Bit 15 = 1) */
    if (!ina226_write_reg(INA226_REG_CONFIG, 0x8000)) return false;
    HAL_Delay(2);

    /* 2. Configure 16-sample averaging and continuous measurement */
    if (!ina226_write_reg(INA226_REG_CONFIG, INA226_CONFIG_DEFAULT)) return false;

    /* 3. Program calibration register for 10 mΩ shunt (1 mA LSB) */
    if (!ina226_write_reg(INA226_REG_CALIBRATION, INA226_CAL_VALUE)) return false;

    return true;
}

bool ina226_is_present(void)
{
    uint16_t id = 0;
    if (!ina226_read_reg(INA226_REG_DIE_ID, &id)) return false;
    /* INA226 Die ID bits [15:4] are 0x226 (e.g. 0x2260) */
    return ((id & 0xFFF0) == 0x2260);
}

uint16_t ina226_read_die_id(void)
{
    uint16_t id = 0;
    ina226_read_reg(INA226_REG_DIE_ID, &id);
    return id;
}

int32_t ina226_read_bus_voltage_mv(void)
{
    uint16_t raw;
    if (!ina226_read_reg(INA226_REG_BUS_VOLT, &raw)) return -1;
    /* Bus voltage register: unsigned 16-bit, LSB = 1.25 mV (1250 µV)
     * mV = (raw * 125) / 100 = (raw * 5) / 4
     */
    return ((int32_t)raw * 5) / 4;
}

int32_t ina226_read_current_ma(void)
{
    uint16_t raw;
    if (!ina226_read_reg(INA226_REG_CURRENT, &raw)) return 0;
    /* Current register: signed 16-bit, LSB = 1 mA (with CAL = 512 for 10 mΩ shunt) */
    return (int16_t)raw;
}

int32_t ina226_read_power_mw(void)
{
    uint16_t raw;
    if (!ina226_read_reg(INA226_REG_POWER, &raw)) return 0;
    /* Power register: unsigned 16-bit, LSB = 25 * Current_LSB = 25 mW */
    return (int32_t)raw * 25;
}
