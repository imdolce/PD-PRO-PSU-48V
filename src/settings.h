/* settings.h — System configuration & calibration settings */
#ifndef SETTINGS_H
#define SETTINGS_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>

#define SETTINGS_MAIN_COUNT 6
#define CUSTOM_PROFILE_COUNT 10

/* Main Categories Menu */
typedef enum {
    SETTING_MAIN_POWER    = 0,
    SETTING_MAIN_DISP     = 1,
    SETTING_MAIN_PROFILES = 2,
    SETTING_MAIN_ABOUT    = 3,
    SETTING_MAIN_RESET    = 4,
    SETTING_MAIN_EXIT     = 5
} setting_main_item_t;

/* "Power" Category Items */
typedef enum {
    SETTING_PWR_OTP       = 0,
    SETTING_PWR_OCP       = 1,
    SETTING_PWR_OCP_WARN  = 2,
    SETTING_PWR_VBUS_TRIM = 3,
    SETTING_PWR_BACK      = 4,
    SETTING_PWR_COUNT     = 5
} setting_pwr_item_t;

/* "Display, lighting & sounds" Category Items */
typedef enum {
    SETTING_DISP_BACKLIGHT = 0,
    SETTING_DISP_WS2812B   = 1,
    SETTING_DISP_BEEP      = 2,
    SETTING_DISP_BACK      = 3,
    SETTING_DISP_COUNT     = 4
} setting_disp_item_t;

/* "About" Submenu Items */
typedef enum {
    SETTING_ABOUT_ADAPTER = 0,
    SETTING_ABOUT_BACK    = 1,
    SETTING_ABOUT_COUNT   = 2
} setting_about_item_t;

/* "Factory Reset" Submenu Items */
typedef enum {
    SETTING_RESET_CANCEL  = 0,
    SETTING_RESET_CONFIRM = 1,
    SETTING_RESET_COUNT   = 2
} setting_reset_item_t;

typedef struct {
    uint16_t voltage_mv;          /* 3300 .. 21000 mV (or up to 48000 mV) */
    uint16_t current_ma;          /* 500 .. 5000 mA */
} custom_power_profile_t;

typedef struct {
    int16_t  otp_threshold_c;     /* 45 .. 85 °C (default 65) */
    uint16_t ocp_limit_ma;        /* 500 .. 5000 mA in 100mA steps (default 3500) */
    uint8_t  ocp_warn_pct;        /* 50 .. 95 % in 5% steps (default 80) */
    uint8_t  buzzer_mode;         /* 0: ALL ON, 1: ALARM ONLY, 2: MUTE */
    uint8_t  lcd_backlight_pct;   /* 10 .. 100 % in 5% steps (default 80) */
    uint8_t  ws2812b_bright_pct;  /* 0 .. 100 % in 5% steps (default 50) */
    int16_t  vbus_trim_mv;        /* -2000 .. +2000 mV in 10mV steps (default 0) */
    custom_power_profile_t profiles[CUSTOM_PROFILE_COUNT];
} psu_settings_t;

extern psu_settings_t g_settings;

void settings_init(void);
void settings_set_defaults(void);
bool settings_factory_reset(void);
bool settings_save(void);
bool settings_load(void);
void settings_handle_power_knob(uint8_t item_idx, int8_t delta);
void settings_handle_disp_knob(uint8_t item_idx, int8_t delta);
void settings_handle_profile_knob(uint8_t prof_idx, uint8_t edit_field, int8_t delta);

#ifdef __cplusplus
}
#endif

#endif /* SETTINGS_H */
