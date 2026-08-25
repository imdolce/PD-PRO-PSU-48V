/* HUSB238A I2C HAL implementation for STM32 */
#include "I2C.hpp"
#include "stm32g0xx_hal.h"

extern I2C_HandleTypeDef hi2c1;

namespace husb238a {

I2C::I2C(uint8_t addr) : _addr(addr) {}

bool I2C::can_ack() const
{
    return HAL_I2C_IsDeviceReady(&hi2c1, _addr << 1, 1, 10) == HAL_OK;
}

int I2C::read_register(uint8_t reg_addr, uint8_t length) const
{
    uint8_t buf[2] = {0};
    if (length > 2) return -1;
    if (HAL_I2C_Mem_Read(&hi2c1, _addr << 1, reg_addr,
                          I2C_MEMADD_SIZE_8BIT, buf, length, 50) != HAL_OK) {
        return -1;
    }
    if (length == 1) return buf[0];
    return (buf[0] << 8) | buf[1];
}

int I2C::write_register(uint8_t reg_addr, uint8_t reg_value) const
{
    return HAL_I2C_Mem_Write(&hi2c1, _addr << 1, reg_addr,
                              I2C_MEMADD_SIZE_8BIT, &reg_value, 1, 50);
}

} // namespace husb238a
