/* input.h — Rotary encoder and button handling */
#ifndef INPUT_H
#define INPUT_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>

void   input_poll(void);                  /* Called from TIM17 ISR at 1 kHz */
int8_t input_get_encoder_delta(void);     /* Returns accumulated clicks since last call, resets */
bool   input_encoder_button_pressed(void); /* Returns true once per short press (on release) */
bool   input_encoder_button_long_pressed(void); /* Returns true once when held for >= 1.5s */
bool   input_encoder_button_is_down(void);  /* Returns true continuously while held down */
bool   input_load_button_pressed(void);    /* Returns true once per press */

#ifdef __cplusplus
}
#endif

#endif /* INPUT_H */
