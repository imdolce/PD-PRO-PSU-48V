/* display.h — Professional UI for ILI9341 320x240 landscape */
#ifndef DISPLAY_H
#define DISPLAY_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>
#include "i2c_scan.h"
#include "husb238a_drv.h"

/* UI Lifecycle */
void display_init(void);

/* Boot screens */
void display_show_boot_and_i2c_scan(const i2c_scan_result_t *scan,
                                    bool ntc_ok, int16_t ntc_c10,
                                    bool vbus_ok, uint32_t vbus_mv);

void display_show_capabilities(const husb238a_caps_t *caps);

void display_show_pdo_cycle_step(const char *name, uint16_t expected_mv,
                                 uint16_t measured_mv, bool pass, uint8_t index, uint8_t total);

/* Live Dashboard (Zero flicker, top bar removed) */
void display_init_dashboard(const husb238a_caps_t *caps, uint8_t focus_idx);

void display_update_dashboard(uint32_t vbus_mv, int32_t current_ma,
                              uint32_t power_mw, int16_t temp_c10,
                              uint32_t adc_vbus_mv,
                              const husb238a_caps_t *caps,
                              bool load_on,
                              uint8_t focus_idx,
                              uint8_t ui_mode,
                              uint8_t pps_profile_idx,
                              uint8_t pps_field_idx,
                              bool pps_field_editing,
                              uint16_t pps_target_mv,
                              uint16_t pps_target_ma,
                              uint16_t pps_step_mv);

/* Settings Menu */
void display_init_settings(void);
void display_show_settings(uint8_t cursor_idx, bool editing);

#ifdef __cplusplus
}
#endif

#endif /* DISPLAY_H */
