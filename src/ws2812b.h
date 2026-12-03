/* ws2812b.h — WS2812B single-LED driver for PB8 */
#ifndef WS2812B_H
#define WS2812B_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>

void    ws2812b_init(void);
void    ws2812b_set_color(uint8_t r, uint8_t g, uint8_t b);
void    ws2812b_set_brightness(uint8_t percent); /* 0 .. 100 % */
uint8_t ws2812b_get_brightness(void);

/* High-level status updater according to power tier and safety state */
void ws2812b_update_status(uint32_t now_ms, uint32_t vbus_mv, int32_t current_ma,
                           int16_t temp_c10, bool is_pps_tune, bool is_epr_mode,
                           bool load_on, uint32_t vin_adc_mv, bool fault_latched);

/* Convenience status colors */
#define WS_OFF()         ws2812b_set_color(0,   0,   0)
#define WS_GREEN()       ws2812b_set_color(0,   40,  0)
#define WS_RED()         ws2812b_set_color(50,  0,   0)
#define WS_BLUE()        ws2812b_set_color(0,   0,   45)
#define WS_YELLOW()      ws2812b_set_color(45,  25,  0)
#define WS_CYAN()        ws2812b_set_color(0,   40,  35)
#define WS_PURPLE()      ws2812b_set_color(45,  0,   45)
#define WS_WHITE()       ws2812b_set_color(15,  15,  15)

#ifdef __cplusplus
}
#endif

#endif /* WS2812B_H */
