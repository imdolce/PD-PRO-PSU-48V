/* i2c_scan.c — I2C bus scanner */
#include "i2c_scan.h"
#include "ina237.h"
#include "system_init.h"

static const char *identify_device(uint8_t addr)
{
    switch (addr) {
        case INA237_ADDR: {
            if (ina237_is_present()) {
                return "INA237 Power Mon";
            }
            return "Unknown @ 0x40";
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
