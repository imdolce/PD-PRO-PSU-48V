/* settings.h — System configuration & calibration settings */
#ifndef SETTINGS_H
#define SETTINGS_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>

#define SETTINGS_ITEM_COUNT 8

typedef enum {
    SETTING_OTP        = 0,
    SETTING_OCP        = 1,
    SETTING_OCP_WARN   = 2,
    SETTING_BEEP       = 3,
    SETTING_BACKLIGHT  = 4,
    SETTING_WS2812B    = 5,
    SETTING_VBUS_TRIM  = 6,
    SETTING_SAVE_EXIT  = 7
} setting_item_t;

typedef struct {
    int16_t  otp_threshold_c;     /* 45 .. 85 °C (default 65) */
    uint16_t ocp_limit_ma;        /* 500 .. 5000 mA in 100mA steps (default 3500) */
    uint8_t  ocp_warn_pct;        /* 50 .. 95 % in 5% steps (default 80) */
    uint8_t  buzzer_mode;         /* 0: ALL ON, 1: ALARM ONLY, 2: MUTE */
    uint8_t  lcd_backlight_pct;   /* 10 .. 100 % in 5% steps (default 80) */
    uint8_t  ws2812b_bright_pct;  /* 0 .. 100 % in 5% steps (default 50) */
    int16_t  vbus_trim_mv;        /* -2000 .. +2000 mV in 10mV steps (default 0) */
} psu_settings_t;

extern psu_settings_t g_settings;

void settings_init(void);
void settings_handle_knob(uint8_t cursor_idx, bool editing, int8_t delta);

#ifdef __cplusplus
}
#endif

#endif /* SETTINGS_H */
