/* i2c_scan.c — I2C bus scanner */
#include "i2c_scan.h"
#include "system_init.h"

static const char* identify_device(uint8_t addr)
{
    switch (addr) {
        case 0x40: {
            uint8_t buf[2];
            /* Test INA226: Register 0xFF is Die ID (0x2260) */
            if (HAL_I2C_Mem_Read(&hi2c1, 0x40 << 1, 0xFF, I2C_MEMADD_SIZE_8BIT, buf, 2, 20) == HAL_OK) {
                uint16_t id = ((uint16_t)buf[0] << 8) | buf[1];
                if ((id & 0xFFF0) == 0x2260) {
                    return "INA226 Power Mon";
                }
            }
            /* Test INA238: Register 0x3F is Device ID (0x2381 / 0x2382) */
            if (HAL_I2C_Mem_Read(&hi2c1, 0x40 << 1, 0x3F, I2C_MEMADD_SIZE_8BIT, buf, 2, 20) == HAL_OK) {
                uint16_t id = ((uint16_t)buf[0] << 8) | buf[1];
                if ((id & 0xFF00) == 0x2300) {
                    return "INA238 Power Mon";
                }
            }
#if defined(USE_INA226)
            return "INA226 Power Mon";
#else
            return "INA238 Power Mon";
#endif
        }
        case 0x62: return "HUSB238A PD (VDD)";
        case 0x42: return "HUSB238A PD (GND)";
        case 0x3C:
        case 0x3D: return "OLED/Display";
        case 0x68: return "RTC/IMU";
        default:   return "I2C Slave Device";
    }
}

i2c_scan_result_t i2c_scan_bus(void)
{
    i2c_scan_result_t res = {0};

    /* Scan standard 7-bit addresses 0x08 to 0x77 */
    for (uint8_t addr = 0x08; addr <= 0x77; addr++) {
        if (HAL_I2C_IsDeviceReady(&hi2c1, (uint16_t)(addr << 1), 2, 5) == HAL_OK) {
            if (res.count < I2C_SCAN_MAX_DEVICES) {
                res.devices[res.count].addr = addr;
                res.devices[res.count].name = identify_device(addr);
                res.count++;
            }
        }
    }

    return res;
}
