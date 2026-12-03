/* buzzer.h — Non-blocking TIM1_CH4 hardware-PWM buzzer driver on PA11 */
#ifndef BUZZER_H
#define BUZZER_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>

void    buzzer_init(void);
void    buzzer_tone(uint16_t freq_hz, uint16_t duration_ms);
void    buzzer_beep(uint16_t duration_ms);
void    buzzer_click(void);
void    buzzer_pps_enter(void);
void    buzzer_pps_exit(void);
void    buzzer_select(void);
void    buzzer_fault_alarm(void);
void    buzzer_poll_1ms(void);
void    buzzer_set_mode(uint8_t mode); /* 0: ALL_ON, 1: ALARM_ONLY, 2: MUTE */
uint8_t buzzer_get_mode(void);

#ifdef __cplusplus
}
#endif

#endif /* BUZZER_H */
