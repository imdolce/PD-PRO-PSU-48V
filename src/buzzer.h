/* buzzer.h — Resonant high-volume buzzer driver for PA11 */
#ifndef BUZZER_H
#define BUZZER_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>

void buzzer_init(void);
void buzzer_tone(uint16_t freq_hz, uint16_t duration_ms);
void buzzer_beep(uint16_t duration_ms);
void buzzer_click(void);
void buzzer_pps_enter(void);  /* Rising chirp for entering fine-tune */
void buzzer_pps_exit(void);   /* Falling chirp for exiting fine-tune */
void buzzer_select(void);     /* High tone for select/unselect */
void buzzer_poll_1ms(void);

#ifdef __cplusplus
}
#endif

#endif /* BUZZER_H */
