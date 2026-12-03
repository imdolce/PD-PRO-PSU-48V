/* input.h — Rotary encoder (4 kHz Gray-code quadrature) and debounced buttons */
#ifndef INPUT_H
#define INPUT_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>

void   input_poll_encoder(void);              /* Called from TIM17 ISR at 4 kHz (250 us) */
void   input_poll_buttons_1ms(void);          /* Called from TIM17 ISR at 1 kHz (1 ms) */
int8_t input_get_encoder_delta(void);         /* Returns accumulated detents since last call */
bool   input_encoder_button_pressed(void);    /* Returns true once per short press (on release) */
bool   input_encoder_button_long_pressed(void); /* Returns true once when held >= 1.5 s */
bool   input_encoder_button_is_down(void);    /* Returns true while held down */
bool   input_load_button_pressed(void);       /* Returns true once per press */

#ifdef __cplusplus
}
#endif

#endif /* INPUT_H */
