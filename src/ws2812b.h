/* ws2812b.h — WS2812B single-LED driver via TIM16+DMA */
#ifndef WS2812B_H
#define WS2812B_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

void ws2812b_init(void);
void ws2812b_set_color(uint8_t r, uint8_t g, uint8_t b);

/* Convenience status colors */
#define WS_OFF()         ws2812b_set_color(0,   0,   0)
#define WS_GREEN()       ws2812b_set_color(0,   30,  0)
#define WS_RED()         ws2812b_set_color(30,  0,   0)
#define WS_BLUE()        ws2812b_set_color(0,   0,   30)
#define WS_YELLOW()      ws2812b_set_color(30,  20,  0)
#define WS_WHITE()       ws2812b_set_color(10,  10,  10)

#ifdef __cplusplus
}
#endif

#endif /* WS2812B_H */
