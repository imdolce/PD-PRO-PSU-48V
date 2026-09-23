/* main.cpp — USB-C EPR 48V PSU firmware
 *
 * Flow:
 *   1. Hardware Init (Clock 64MHz, GPIO, SPI1, I2C1, ADC, Timers)
 *   2. I2C Bus Scan & Peripherals Diagnostic Screen
 *   3. Source Capabilities (Fixed PDO & PPS) Discovery Screen
 *   4. Safe PDO Voltage Verification Cycle
 *   5. Smooth Flicker-Free Live Power Dashboard (3x3 Matrix + Submenu)
 *   6. Double-Click PPS Submenu & Select/Unselect Parameter Tuning
 */

/*
 * ============================================================================
 * FONT SELECTION CONFIGURATION
 * Uncomment ONE of the following in lib/fonts/fonts.h to set active UI font:
 *   - USE_FONT_JETBRAINS_MONO (Default)
 *   - USE_FONT_CONSOLAS
 *   - USE_FONT_CLASSIC
 * ============================================================================
 */

/*
 * ============================================================================
 * POWER MONITOR SELECTION CONFIGURATION
 * Uncomment ONE of the following to select active power monitor chip:
 *   - USE_INA226 (Active drop-in replacement for testing <= 20V PDOs / PPS <= 21V, max 36V)
 *   - USE_INA238 (Standard 48V EPR monitor, max 85V)
 * Default: USE_INA238 (if neither is explicitly forced)
 * ============================================================================
 */
#define USE_INA226
// #define USE_INA238

extern "C" {
#include "analog.h"
#include "buzzer.h"
#include "display.h"
#include "fonts.h"
#include "husb238a_drv.h"
#include "i2c_scan.h"
#include "power_monitor.h"
#include "input.h"
#include "settings.h"
#include "stm32g0xx_it.h"
#include "system_init.h"
#include "ws2812b.h"
}

#include <stdio.h>
#include <string.h>

/* UI Navigation Modes */
typedef enum {
  UI_MODE_BROWSE,        /* Turning knob navigates 3x3 table; Click selects PDO */
  UI_MODE_PPS_SELECT,    /* Selecting preferred PPS profile from available options */
  UI_MODE_PPS_SUBMENU,   /* In PPS Submenu: adjust Voltage, Current, mV Step */
  UI_MODE_SETTINGS       /* In Settings Menu: configure protections & calibrations */
} ui_mode_t;

/* PPS Submenu fields */
typedef enum {
  PPS_FIELD_VOLT = 0,
  PPS_FIELD_CURR = 1,
  PPS_FIELD_STEP = 2
} pps_field_t;

/* Global state */
static husb238a_caps_t husb_caps;
static bool load_switch_on = false;
static ui_mode_t current_mode = UI_MODE_BROWSE;
static uint8_t focus_idx = 0; /* 0..7: 5V..48V Fixed PDOs, 8: PPS */

/* Settings Menu State */
static uint8_t settings_cursor = 0;
static bool settings_editing = false;

/* PPS Configuration State */
static uint8_t selected_pps_idx = 0;   /* 0: PPS1, 1: PPS2, 2: PPS3 */
static uint8_t pps_profile_cursor = 0; /* Cursor in UI_MODE_PPS_SELECT */

/* PPS Submenu Configuration State */
static pps_field_t pps_active_field = PPS_FIELD_VOLT;
static bool pps_field_editing = false; /* true = editing value; false = navigating fields */

static uint16_t pps_target_mv = 5000;
static uint16_t pps_target_ma = 3000;
static uint16_t pps_step_mv = 100;
static const uint16_t pps_step_options[5] = { 20, 50, 100, 500, 1000 };
static uint8_t pps_step_opt_idx = 2; /* 100 mV */

/* ---- Boot Sequence ---- */

static void boot_diagnostics(void) {
  WS_BLUE();

  /* 1. I2C Bus Scan */
  i2c_scan_result_t scan = i2c_scan_bus();

  /* 2. Init Drivers */
  bool ina_ok = pwr_mon_init();
  bool husb_ok = husb238a_init();

  /* 3. Sensor reads */
  int16_t ntc = analog_read_ntc_temp_c10();
  bool ntc_ok = (ntc > -200 && ntc < 1000);

  uint32_t vbus_adc = analog_read_vbus_mv();
  bool vbus_ok = (vbus_adc > 3000 && vbus_adc < 60000);

  /* Render Boot Diagnostic Screen */
  display_show_boot_and_i2c_scan(&scan, ntc_ok, ntc, vbus_ok, vbus_adc);

  if (ina_ok && husb_ok && ntc_ok && vbus_ok) {
    WS_GREEN();
  } else {
    WS_RED();
  }

  HAL_Delay(1800);
}

static void boot_capabilities_and_pdo_test(void) {
  WS_YELLOW();

  /* Read all Source Capabilities from HUSB238A */
  if (!husb238a_read_caps(&husb_caps)) {
    return;
  }

  /* Initialize PPS defaults from caps if available */
  if (husb_caps.pps_count > 0) {
    uint8_t best_idx = 0;
    uint16_t highest_mv = 0;
    for (uint8_t p = 0; p < husb_caps.pps_count && p < 3; p++) {
      if (husb_caps.pps_pdos[p].detected && husb_caps.pps_pdos[p].max_mv > highest_mv) {
        highest_mv = husb_caps.pps_pdos[p].max_mv;
        best_idx = p;
      }
    }
    selected_pps_idx = best_idx;
    pps_profile_cursor = selected_pps_idx;
    pps_target_mv = husb_caps.pps_pdos[selected_pps_idx].min_mv;
    if (pps_target_mv < 5000) pps_target_mv = 5000;
    pps_target_ma = husb_caps.pps_pdos[selected_pps_idx].max_current_ma;
    if (pps_target_ma == 0) pps_target_ma = 3000;
  }

  /* Display full breakdown of all supported Fixed PDOs and PPS ranges */
  display_show_capabilities(&husb_caps);
  HAL_Delay(2200);

  /* Test detected fixed PDOs if connected to a PD source */
  if (husb_caps.fixed_count > 1) {
    /* Ensure load switch is OFF during voltage cycling */
    HAL_GPIO_WritePin(LOAD_SW_PORT, LOAD_SW_PIN, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(LED_IND_PORT, LED_IND_PIN, GPIO_PIN_RESET);
    load_switch_on = false;

    bool epr_entered = false;

    for (uint8_t i = 0; i < HUSB_FIXED_COUNT; i++) {
      if (!husb_caps.fixed_pdos[i].detected)
        continue;

#if defined(USE_INA226)
      /* INA226 max VBUS is 36V! Skip testing EPR voltages (>= 28V) to protect hardware */
      if (husb_caps.fixed_pdos[i].is_epr || husb_caps.fixed_pdos[i].voltage_mv > 21000) {
        continue;
      }
#endif

      /* Enter EPR mode if negotiating >= 28V */
      if (husb_caps.fixed_pdos[i].is_epr && !epr_entered) {
        if (husb_caps.epr_mode_capable) {
          epr_entered = husb238a_enter_epr();
          if (!epr_entered)
            continue;
        } else {
          continue;
        }
      }

      /* Request PDO */
      WS_BLUE();
      bool req_ok =
          husb238a_request_fixed_pdo(husb_caps.fixed_pdos[i].pdo_select_code);
      HAL_Delay(350);

      /* Measure voltage with Power Monitor (INA226/INA238) */
      int32_t measured = pwr_mon_read_bus_voltage_mv();
      if (measured < 0)
        measured = 0;

      /* Verify within 10% */
      int32_t exp = husb_caps.fixed_pdos[i].voltage_mv;
      bool pass = req_ok && (measured >= (exp * 90 / 100)) &&
                  (measured <= (exp * 110 / 100));
      (void)pass;

      WS_YELLOW();
      HAL_Delay(200);
    }

    /* Safely return to 5V default PDO */
    husb238a_request_fixed_pdo(HUSB_SEL_5V);
    HAL_Delay(350);
    husb238a_read_caps(&husb_caps);
  }

  WS_GREEN();
}

/* ---- Main Application ---- */

int main(void) {
  System_Init();
  buzzer_init();
  ws2812b_init();
  display_init();
  settings_init();

  /* Welcome Beep */
  buzzer_beep(40);

  /* Step 1: Boot diagnostics & I2C scan */
  boot_diagnostics();

  /* Step 2: Display negotiated options & test PDOs */
  boot_capabilities_and_pdo_test();

  /* Step 3: Initialize Live Dashboard without top header */
  husb238a_read_caps(&husb_caps);

  /* Auto-set initial focus to the active contract */
  if (husb_caps.contract_code >= 1 && husb_caps.contract_code <= 8) {
    focus_idx = husb_caps.contract_code - 1;
  } else if (husb_caps.contract_code >= 0x0A &&
             husb_caps.contract_code <= 0x0C) {
    focus_idx = 5 + (husb_caps.contract_code - 0x0A);
  } else {
    focus_idx = 0; /* Default to 5V */
  }

  display_init_dashboard(&husb_caps, focus_idx);

  uint32_t last_fast_tick = 0; /* 150ms interval for INA238 & UI */
  uint32_t last_led_tick = 0;  /* 50ms interval for WS2812B breathing/flashing */
  uint32_t last_slow_tick = 0; /* 500ms interval for NTC & ADC */
  uint32_t last_caps_tick = 0; /* 2000ms interval for PD caps refresh */

  static uint32_t last_enc_btn_press_time = 0;

  int16_t temp_c10 = 250;
  uint32_t adc_vbus_mv = 5000;
  uint32_t vbus_mv = 5000;
  int32_t c = 0;
  uint32_t power_mw = 0;

  while (1) {
    uint32_t now = HAL_GetTick();

    /* ---- 1. Input Processing ---- */

    /* Load Switch Dedicated Button (PA15) */
    if (input_load_button_pressed()) {
      /* If in settings, loading switch cannot be enabled */
      if (current_mode != UI_MODE_SETTINGS) {
        load_switch_on = !load_switch_on;
        HAL_GPIO_WritePin(LOAD_SW_PORT, LOAD_SW_PIN,
                          load_switch_on ? GPIO_PIN_SET : GPIO_PIN_RESET);
        HAL_GPIO_WritePin(LED_IND_PORT, LED_IND_PIN,
                          load_switch_on ? GPIO_PIN_SET : GPIO_PIN_RESET);
      }
    }

    /* Long-Press Encoder Button (1.5s): Enter or Exit Settings Menu */
    if (input_encoder_button_long_pressed()) {
      if (current_mode != UI_MODE_SETTINGS) {
        /* Safety: Automatically disable load switch upon entering Settings */
        load_switch_on = false;
        HAL_GPIO_WritePin(LOAD_SW_PORT, LOAD_SW_PIN, GPIO_PIN_RESET);
        HAL_GPIO_WritePin(LED_IND_PORT, LED_IND_PIN, GPIO_PIN_RESET);

        current_mode = UI_MODE_SETTINGS;
        settings_cursor = 0;
        settings_editing = false;
        display_init_settings();
        display_show_settings(settings_cursor, settings_editing);
        buzzer_pps_enter();
      } else {
        /* Exit Settings back to Dashboard */
        current_mode = UI_MODE_BROWSE;
        display_init_dashboard(&husb_caps, focus_idx);
        buzzer_pps_exit();
      }
    }

    /* Rotary Encoder Navigation (PB3/PB4) */
    int8_t enc = input_get_encoder_delta();
    if (enc != 0) {
      if (current_mode == UI_MODE_SETTINGS) {
        if (!settings_editing) {
          int16_t sc = (int16_t)settings_cursor + enc;
          if (sc < 0) sc = SETTINGS_ITEM_COUNT - 1;
          else if (sc >= SETTINGS_ITEM_COUNT) sc = 0;
          settings_cursor = (uint8_t)sc;
        } else {
          settings_handle_knob(settings_cursor, settings_editing, enc);
        }
        display_show_settings(settings_cursor, settings_editing);
      } else if (current_mode == UI_MODE_BROWSE) {
        /* In Browse Mode: Move focus cursor across 3x3 Table (8 Fixed PDOs + PPS) */
        int16_t max_choice = (husb_caps.pps_count > 0) ? 8 : 7;
        int16_t new_idx = (int16_t)focus_idx + enc;

        if (new_idx < 0) {
          new_idx = max_choice;
        } else if (new_idx > max_choice) {
          new_idx = 0;
        }
        focus_idx = (uint8_t)new_idx;
      } else if (current_mode == UI_MODE_PPS_SELECT) {
        /* Navigate between available PPS profiles */
        if (husb_caps.pps_count > 1) {
          int8_t p = (int8_t)pps_profile_cursor + enc;
          if (p < 0) p = husb_caps.pps_count - 1;
          else if (p >= (int8_t)husb_caps.pps_count) p = 0;
          pps_profile_cursor = (uint8_t)p;
          buzzer_click();
        }
      } else if (current_mode == UI_MODE_PPS_SUBMENU) {
        if (!pps_field_editing) {
          /* Navigate between the 3 Submenu Fields (0: Volt, 1: Curr, 2: Step) */
          int8_t f = (int8_t)pps_active_field + enc;
          if (f < 0) f = 2;
          else if (f > 2) f = 0;
          pps_active_field = (pps_field_t)f;
        } else {
          /* Adjust the selected parameter value based on chosen profile limits */
          if (pps_active_field == PPS_FIELD_VOLT) {
            uint16_t min_v = (husb_caps.pps_count > 0) ? husb_caps.pps_pdos[selected_pps_idx].min_mv : 3300;
            uint16_t max_v = (husb_caps.pps_count > 0) ? husb_caps.pps_pdos[selected_pps_idx].max_mv : 21000;
            if (min_v < 3300) min_v = 3300;
            if (max_v > 21000) max_v = 21000;

            int32_t next_v = (int32_t)pps_target_mv + (enc * pps_step_mv);
            if (next_v < min_v) next_v = min_v;
            if (next_v > max_v) next_v = max_v;
            pps_target_mv = (uint16_t)next_v;

            /* Immediately request updated PPS voltage */
            husb238a_request_pps(selected_pps_idx + 1, pps_target_mv, pps_target_ma);
            husb238a_read_caps(&husb_caps);
          } else if (pps_active_field == PPS_FIELD_CURR) {
            uint16_t max_i = (husb_caps.pps_count > 0) ? husb_caps.pps_pdos[selected_pps_idx].max_current_ma : 3000;
            if (max_i == 0) max_i = 3000;

            int32_t next_i = (int32_t)pps_target_ma + (enc * 50); /* 50 mA steps */
            if (next_i < 500) next_i = 500;
            if (next_i > max_i) next_i = max_i;
            pps_target_ma = (uint16_t)next_i;

            /* Immediately request updated PPS current limit */
            husb238a_request_pps(selected_pps_idx + 1, pps_target_mv, pps_target_ma);
            husb238a_read_caps(&husb_caps);
          } else if (pps_active_field == PPS_FIELD_STEP) {
            int8_t s_idx = (int8_t)pps_step_opt_idx + enc;
            if (s_idx < 0) s_idx = 0;
            else if (s_idx > 4) s_idx = 4;
            pps_step_opt_idx = (uint8_t)s_idx;
            pps_step_mv = pps_step_options[pps_step_opt_idx];
          }
        }
      }
    }

    /* Encoder Push Button (PB5) — Single Click & Double Click Handling */
    if (input_encoder_button_pressed()) {
      bool is_double_click = false;

      if ((now - last_enc_btn_press_time <= 400) && (now - last_enc_btn_press_time >= 30)) {
        is_double_click = true;
        last_enc_btn_press_time = 0;
      } else {
        last_enc_btn_press_time = now;
      }

      if (is_double_click) {
        /* ---- Double-Click Action ---- */
        if (current_mode == UI_MODE_SETTINGS) {
          /* Exit settings on double click */
          current_mode = UI_MODE_BROWSE;
          display_init_dashboard(&husb_caps, focus_idx);
          buzzer_pps_exit();
        } else if (current_mode == UI_MODE_PPS_SUBMENU || current_mode == UI_MODE_PPS_SELECT) {
          /* Exit fine tune submenu / select -> return to browse mode */
          current_mode = UI_MODE_BROWSE;
          pps_field_editing = false;
          buzzer_pps_exit(); /* Falling tone */
        } else if (current_mode == UI_MODE_BROWSE) {
          /* If PPS option is focused or PPS contract is active, double-click enters PPS select */
          if (focus_idx == 8 || (husb_caps.contract_code >= 0x06 && husb_caps.contract_code <= 0x08)) {
            if (husb_caps.pps_count > 0) {
              focus_idx = 8;
              current_mode = UI_MODE_PPS_SELECT;
              pps_profile_cursor = selected_pps_idx;
              buzzer_select();
            }
          }
        }
      } else {
        /* ---- Single-Click Action ---- */
        if (current_mode == UI_MODE_SETTINGS) {
          if (settings_cursor == SETTING_SAVE_EXIT) {
            current_mode = UI_MODE_BROWSE;
            display_init_dashboard(&husb_caps, focus_idx);
            buzzer_select();
          } else {
            settings_editing = !settings_editing;
            buzzer_select();
            display_show_settings(settings_cursor, settings_editing);
          }
        } else if (current_mode == UI_MODE_PPS_SELECT) {
          /* Confirms selected PPS profile */
          selected_pps_idx = pps_profile_cursor;
          uint16_t min_v = husb_caps.pps_pdos[selected_pps_idx].min_mv;
          uint16_t max_v = husb_caps.pps_pdos[selected_pps_idx].max_mv;
          uint16_t max_i = husb_caps.pps_pdos[selected_pps_idx].max_current_ma;

          if (pps_target_mv < min_v) pps_target_mv = min_v;
          if (pps_target_mv > max_v) pps_target_mv = max_v;
          if (pps_target_ma > max_i || pps_target_ma == 0) pps_target_ma = max_i;

          /* Request active PPS profile */
          husb238a_request_pps(selected_pps_idx + 1, pps_target_mv, pps_target_ma);
          husb238a_read_caps(&husb_caps);

          /* Switch to fine tune submenu */
          current_mode = UI_MODE_PPS_SUBMENU;
          pps_active_field = PPS_FIELD_VOLT;
          pps_field_editing = false;
          buzzer_pps_enter();
        } else if (current_mode == UI_MODE_PPS_SUBMENU) {
          /* Toggle select / unselect on the active field */
          pps_field_editing = !pps_field_editing;
          buzzer_select();
        } else if (current_mode == UI_MODE_BROWSE) {
          if (focus_idx < 8) {
            /* User confirmed a Fixed PDO */
            if (husb_caps.fixed_pdos[focus_idx].detected) {
#if defined(USE_INA226)
              if (husb_caps.fixed_pdos[focus_idx].is_epr || husb_caps.fixed_pdos[focus_idx].voltage_mv > 21000) {
                /* Safe clamp: INA226 max VBUS is 36V; refuse EPR voltages >= 28V */
                buzzer_tone(1500, 150);
                continue;
              }
#endif
              /* Check if EPR transition needed (>=28V) */
              if (husb_caps.fixed_pdos[focus_idx].is_epr && !husb_caps.in_epr_mode) {
                if (husb_caps.epr_mode_capable) {
                  husb238a_enter_epr();
                }
              }
              husb238a_request_fixed_pdo(husb_caps.fixed_pdos[focus_idx].pdo_select_code);
              husb238a_read_caps(&husb_caps);
            }
          } else if (focus_idx == 8) {
            /* Single click on PPS in browse: present all PPS options! */
            if (husb_caps.pps_count > 0) {
              current_mode = UI_MODE_PPS_SELECT;
              pps_profile_cursor = selected_pps_idx;
              if (pps_profile_cursor >= husb_caps.pps_count) pps_profile_cursor = 0;
              buzzer_select();
            } else {
              buzzer_tone(1500, 150);
            }
          }
        }
      }
    }

    /* ---- 2. Periodic Sensors & UI Update ---- */

    /* Fast Update (150ms): Power Monitor & Flicker-Free Display */
    if (now - last_fast_tick >= 150) {
      last_fast_tick = now;

      int32_t v = pwr_mon_read_bus_voltage_mv();
      c = pwr_mon_read_current_ma();
      int32_t p = pwr_mon_read_power_mw();

      /* Apply calibrated VBUS trim offset */
      if (v > 0) {
        int32_t tv = v + g_settings.vbus_trim_mv;
        vbus_mv = (tv > 0) ? (uint32_t)tv : 0;
      } else {
        vbus_mv = 0;
      }
      power_mw = (p > 0) ? (uint32_t)p : 0;

      /* Overcurrent and Overtemperature Safety Protection & Warnings */
      uint32_t ocp_limit = (uint32_t)g_settings.ocp_limit_ma;
      uint32_t ocp_warn = (ocp_limit * g_settings.ocp_warn_pct) / 100;
      int16_t otp_limit_c10 = g_settings.otp_threshold_c * 10;

      bool ocp_trip = (load_switch_on && c >= (int32_t)ocp_limit);
      bool otp_trip = (load_switch_on && temp_c10 >= otp_limit_c10);
      bool ocp_warn_active = (load_switch_on && !ocp_trip && c >= (int32_t)ocp_warn);

      if (ocp_trip || otp_trip) {
        load_switch_on = false;
        HAL_GPIO_WritePin(LOAD_SW_PORT, LOAD_SW_PIN, GPIO_PIN_RESET);
        HAL_GPIO_WritePin(LED_IND_PORT, LED_IND_PIN, GPIO_PIN_RESET);
        buzzer_beep(200);
        WS_RED();
      }

      static uint32_t last_warn_beep = 0;
      if (ocp_warn_active && (now - last_warn_beep >= 800)) {
        last_warn_beep = now;
        buzzer_tone(2400, 50);
      }

      if (current_mode != UI_MODE_SETTINGS) {
        display_update_dashboard(vbus_mv, c, power_mw, temp_c10, adc_vbus_mv,
                                 &husb_caps, load_switch_on, focus_idx,
                                 (uint8_t)current_mode,
                                 (current_mode == UI_MODE_PPS_SELECT ? pps_profile_cursor : selected_pps_idx),
                                 (uint8_t)pps_active_field, pps_field_editing,
                                 pps_target_mv, pps_target_ma, pps_step_mv);
      }
    }

    /* LED Update (50ms): Fluid Breathing & Status Monitoring */
    if (now - last_led_tick >= 50) {
      last_led_tick = now;
      ws2812b_update_status(now, vbus_mv, c, temp_c10,
                            (current_mode == UI_MODE_PPS_SUBMENU || current_mode == UI_MODE_PPS_SELECT),
                            husb_caps.in_epr_mode,
                            load_switch_on, adc_vbus_mv);
    }

    /* Slow Update (500ms): Thermals & Analog Sense */
    if (now - last_slow_tick >= 500) {
      last_slow_tick = now;
      temp_c10 = analog_read_ntc_temp_c10();
      adc_vbus_mv = analog_read_vbus_mv();
    }

    /* Capabilities Refresh (2000ms): Check if cable or source changed */
    if (now - last_caps_tick >= 2000) {
      last_caps_tick = now;
      husb238a_read_caps(&husb_caps);
    }
  }

  return 0;
}
