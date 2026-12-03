/* display.h — Redesigned 320x240 Lab-Instrument UI for ILI9341 */
#ifndef DISPLAY_H
#define DISPLAY_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>
#include "i2c_scan.h"
#include "husb238a_drv.h"

/* Latched PSU safety fault codes */
typedef enum {
    PSU_FAULT_NONE = 0,
    PSU_FAULT_OCP,
    PSU_FAULT_OVP,
    PSU_FAULT_OTP,
    PSU_FAULT_NTC,
    PSU_FAULT_INA237,
    PSU_FAULT_DETACH,
    PSU_FAULT_SRC_ALERT
} psu_fault_t;

/* UI Lifecycle */
void display_init(void);

/* Boot screens */
void display_show_boot_and_i2c_scan(const i2c_scan_result_t *scan,
                                    bool ina_ok, bool husb_ok,
                                    bool ntc_ok, int16_t ntc_c10,
                                    bool vbus_ok, uint32_t vbus_mv);

void display_show_capabilities(const husb238a_caps_t *caps);

/* Live Lab-Instrument Dashboard (flicker-free partial updates) */
void display_init_dashboard(const husb238a_caps_t *caps, uint8_t focus_idx);

void display_update_dashboard(uint32_t vbus_mv, int32_t current_ma,
                              uint32_t power_mw, int16_t temp_c10,
                              uint32_t adc_vbus_mv,
                              const husb238a_caps_t *caps,
                              bool load_on,
                              psu_fault_t fault_code,
                              uint32_t fault_detail,
                              uint8_t focus_idx,
                              uint8_t ui_mode,
                              uint8_t pps_profile_idx,
                              uint8_t pps_field_idx,
                              bool pps_field_editing,
                              uint16_t pps_target_mv,
                              uint16_t pps_target_ma,
                              uint16_t pps_step_mv,
                              uint32_t ah_mah,
                              uint32_t wh_mwh,
                              uint32_t time_sec,
                              uint8_t custom_prof_idx);

/* Main Settings Categories Menu */
void display_init_settings(uint8_t cursor);
void display_update_settings(uint8_t cursor, uint8_t prev_cursor);

/* Submenu: Power */
void display_init_power_settings(void);
void display_update_power_settings(uint8_t cursor, bool editing, uint8_t prev_cursor);
void display_update_power_value(uint8_t cursor);

/* Submenu: Display, Lighting & Sounds */
void display_init_disp_settings(void);
void display_update_disp_settings(uint8_t cursor, bool editing, uint8_t prev_cursor);
void display_update_disp_value(uint8_t cursor);

/* Submenu: Power Profiles */
void display_init_profile_settings(void);
void display_update_profile_settings(uint8_t cursor, uint8_t edit_field, uint8_t prev_cursor);
void display_update_profile_value(uint8_t cursor, uint8_t edit_field);

/* Submenu: About (Credits, Hardware & Software Specs) */
void display_init_about_settings(uint8_t cursor);
void display_update_about_settings(uint8_t cursor, uint8_t prev_cursor);

/* Submenu: Factory Reset */
void display_init_reset_settings(uint8_t cursor);
void display_update_reset_settings(uint8_t cursor, uint8_t prev_cursor);

/* Adapter & Cable Diagnostics Screen */
void display_show_adapter_info(const husb238a_adapter_info_t *info);

#ifdef __cplusplus
}
#endif

#endif /* DISPLAY_H */
