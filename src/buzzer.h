/* buzzer.h — Non-blocking buzzer feedback driver (PA11) */
#ifndef BUZZER_H
#define BUZZER_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>

void buzzer_init(void);
void buzzer_beep(uint16_t duration_ms);
void buzzer_click(void);
void buzzer_poll_1ms(void);

#ifdef __cplusplus
}
#endif

#endif /* BUZZER_H */
