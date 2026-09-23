/* settings.c — System configuration & calibration implementation */
#include "settings.h"
#include "system_init.h"
#include "buzzer.h"
#include "ws2812b.h"

psu_settings_t g_settings;

void settings_init(void)
{
    g_settings.otp_threshold_c    = 65;    /* 65 °C */
    g_settings.ocp_limit_ma       = 3500;  /* 3.50 A */
    g_settings.ocp_warn_pct       = 80;    /* 80 % of OCP */
    g_settings.buzzer_mode        = 0;     /* ALL ON */
    g_settings.lcd_backlight_pct  = 80;    /* 80 % */
    g_settings.ws2812b_bright_pct = 50;    /* 50 % */
    g_settings.vbus_trim_mv       = 0;     /* 0.00 V offset */

    Backlight_Set(g_settings.lcd_backlight_pct);
    ws2812b_set_brightness(g_settings.ws2812b_bright_pct);
    buzzer_set_mode(g_settings.buzzer_mode);
}

void settings_handle_knob(uint8_t cursor_idx, bool editing, int8_t delta)
{
    if (!editing || delta == 0) return;

    switch (cursor_idx) {
        case SETTING_OTP: {
            int16_t v = g_settings.otp_threshold_c + (delta * 5);
            if (v < 45) v = 45;
            if (v > 85) v = 85;
            g_settings.otp_threshold_c = v;
            break;
        }
        case SETTING_OCP: {
            int32_t v = (int32_t)g_settings.ocp_limit_ma + (delta * 100);
            if (v < 500) v = 500;
            if (v > 5000) v = 5000;
            g_settings.ocp_limit_ma = (uint16_t)v;
            break;
        }
        case SETTING_OCP_WARN: {
            int16_t v = (int16_t)g_settings.ocp_warn_pct + (delta * 5);
            if (v < 50) v = 50;
            if (v > 95) v = 95;
            g_settings.ocp_warn_pct = (uint8_t)v;
            break;
        }
        case SETTING_BEEP: {
            int8_t v = (int8_t)g_settings.buzzer_mode + delta;
            if (v < 0) v = 2;
            else if (v > 2) v = 0;
            g_settings.buzzer_mode = (uint8_t)v;
            buzzer_set_mode(g_settings.buzzer_mode);
            break;
        }
        case SETTING_BACKLIGHT: {
            int16_t v = (int16_t)g_settings.lcd_backlight_pct + (delta * 5);
            if (v < 10) v = 10;
            if (v > 100) v = 100;
            g_settings.lcd_backlight_pct = (uint8_t)v;
            Backlight_Set(g_settings.lcd_backlight_pct);
            break;
        }
        case SETTING_WS2812B: {
            int16_t v = (int16_t)g_settings.ws2812b_bright_pct + (delta * 5);
            if (v < 0) v = 0;
            if (v > 100) v = 100;
            g_settings.ws2812b_bright_pct = (uint8_t)v;
            ws2812b_set_brightness(g_settings.ws2812b_bright_pct);
            break;
        }
        case SETTING_VBUS_TRIM: {
            int32_t v = (int32_t)g_settings.vbus_trim_mv + (delta * 10); /* 10 mV = 0.01V */
            if (v < -2000) v = -2000;
            if (v > 2000) v = 2000;
            g_settings.vbus_trim_mv = (int16_t)v;
            break;
        }
        default:
            break;
    }
}
