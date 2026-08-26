/* i2c_scan.h — I2C bus scanner for STM32 HAL */
#ifndef I2C_SCAN_H
#define I2C_SCAN_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>

#define I2C_SCAN_MAX_DEVICES 8

typedef struct {
    uint8_t addr;
    const char *name;
} i2c_device_t;

typedef struct {
    uint8_t count;
    i2c_device_t devices[I2C_SCAN_MAX_DEVICES];
} i2c_scan_result_t;

i2c_scan_result_t i2c_scan_bus(void);

#ifdef __cplusplus
}
#endif

#endif /* I2C_SCAN_H */
