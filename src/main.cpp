/* main.cpp — PD-Pro-STM32 USB-C 48V EPR Bench Power Supply Firmware
 *
 * Target: STM32G031G8 + HUSB238A (USB PD 3.1 EPR) + TI INA237 (85V) + LM5060 + ILI9341 + WS2812B
 */

extern "C" {
#include "analog.h"
#include "buzzer.h"
#include "display.h"
#include "fonts.h"
#include "husb238a_drv.h"
#include "i2c_scan.h"
#include "ina237.h"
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
  UI_MODE_BROWSE = 0,        /* 5x2 Rail Grid (5V..48V, PPS, Preset) */
  UI_MODE_PPS_SELECT = 1,    /* 3-card PPS profile picker */
  UI_MODE_PPS_SUBMENU = 2,   /* 3-card live PPS tuning (Volt, Curr, Step) */
  UI_MODE_CUSTOM_SELECT = 3, /* 3-card sliding window custom profile picker */
  UI_MODE_SETTINGS,          /* Main Settings categories */
  UI_MODE_SETTINGS_POWER,    /* OTP, OCP, OCP Warn, VBUS Trim, Back */
  UI_MODE_SETTINGS_DISP,     /* Backlight, WS2812B, Buzzer, Back */
  UI_MODE_SETTINGS_PROF,     /* P01..P10 + Back */
  UI_MODE_SETTINGS_ABOUT,    /* Credits, Versions, HW Specs, Adapter Info, Back */
  UI_MODE_SETTINGS_RESET,    /* Factory Reset confirmation submenu */
  UI_MODE_SETTINGS_ADAPTER   /* Full Adapter & Cable diagnostics */
} ui_mode_t;

typedef enum {
  PPS_FIELD_VOLT = 0,
  PPS_FIELD_CURR = 1,
  PPS_FIELD_STEP = 2
} pps_field_t;

/* ---- Global Application State ---- */
static husb238a_caps_t husb_caps;
static bool            load_switch_on = false;
static bool            ina_ready      = false;
static psu_fault_t     active_fault   = PSU_FAULT_NONE;
static uint32_t        fault_detail   = 0;

static ui_mode_t current_mode = UI_MODE_BROWSE;
static uint8_t   focus_idx    = 0; /* 0..7: 5V..48V, 8: PPS, 9: Preset */

/* Settings Menu State */
static uint8_t settings_main_cursor  = 0;
static uint8_t settings_pwr_cursor   = 0;
static uint8_t settings_disp_cursor  = 0;
static uint8_t settings_about_cursor = 0;
static uint8_t settings_reset_cursor = 0;
static uint8_t settings_prof_cursor  = 0;
static uint8_t settings_prof_field   = 0;
static bool    settings_editing      = false;

/* PPS Configuration & Coalesced Request State */
static uint8_t      selected_pps_idx   = 0;
static uint8_t      pps_profile_cursor = 0;
static pps_field_t  pps_active_field   = PPS_FIELD_VOLT;
static bool         pps_field_editing  = false;
static uint16_t     pps_target_mv      = 5000;
static uint16_t     pps_target_ma      = 3000;
static uint16_t     pps_step_mv        = 100;
static const uint16_t pps_step_options[5] = { 20, 50, 100, 500, 1000 };
static uint8_t      pps_step_opt_idx   = 2;

static bool     pps_req_pending    = false;
static uint32_t pps_req_due_ms     = 0;
static uint32_t ovp_blank_until_ms = 0;

/* Custom Profile State */
static uint8_t custom_prof_cursor = 0;

/* Energy & Capacity Accumulation */
static uint64_t accum_ma_ms      = 0;
static uint64_t accum_mw_ms      = 0;
static uint32_t energy_sec       = 0;
static uint32_t last_energy_tick = 0;
static uint32_t last_sec_tick    = 0;

/* ---- Safety Helpers ---- */

static void set_load_switch(bool on)
{
  load_switch_on = on;
  HAL_GPIO_WritePin(LOAD_SW_PORT, LOAD_SW_PIN, on ? GPIO_PIN_SET : GPIO_PIN_RESET);
  HAL_GPIO_WritePin(LED_IND_PORT, LED_IND_PIN, on ? GPIO_PIN_SET : GPIO_PIN_RESET);
  if (!on) {
    /* Proposal 2: reset power-on timer whenever load switch turns OFF (keep Ah/Wh) */
    energy_sec    = 0;
    last_sec_tick = HAL_GetTick();
  }
}

static void latch_fault(psu_fault_t code, uint32_t detail)
{
  set_load_switch(false);
  if (active_fault != code) {
    active_fault = code;
    fault_detail = detail;
    buzzer_fault_alarm();
    WS_RED();
  }
}

static uint8_t contract_to_focus_idx(uint8_t contract_code)
{
  if (contract_code >= 0x01 && contract_code <= 0x05) {
    return (uint8_t)(contract_code - 1U); /* 5V..20V -> 0..4 */
  }
  if (contract_code >= 0x0A && contract_code <= 0x0C) {
    return (uint8_t)(5U + (contract_code - 0x0AU)); /* 28V..48V -> 5..7 */
  }
  if (contract_code >= 0x06 && contract_code <= 0x08) {
    return 8U; /* PPS pill */
  }
  return 0U; /* Default 5V */
}

static uint16_t expected_contract_mv(void)
{
  if (husb_caps.contract_code >= 0x06 && husb_caps.contract_code <= 0x08) {
    return pps_target_mv;
  }
  if (husb_caps.contract_voltage_mv > 0U) {
    return husb_caps.contract_voltage_mv;
  }
  return 5000U;
}

static void init_pps_defaults_from_caps(void)
{
  if (husb_caps.pps_count == 0) return;

  uint8_t  best_idx   = 0;
  uint16_t highest_mv = 0;
  for (uint8_t p = 0; p < 3; p++) {
    if (husb_caps.pps_pdos[p].detected && husb_caps.pps_pdos[p].max_mv > highest_mv) {
      highest_mv = husb_caps.pps_pdos[p].max_mv;
      best_idx   = p;
    }
  }
  selected_pps_idx   = best_idx;
  pps_profile_cursor = best_idx;
  pps_target_mv      = husb_caps.pps_pdos[best_idx].min_mv;
  if (pps_target_mv < 5000U) pps_target_mv = 5000U;
  pps_target_ma      = husb_caps.pps_pdos[best_idx].max_current_ma;
  if (pps_target_ma == 0U) pps_target_ma = 3000U;
}

/* Switch source to PPS mode with stored custom profile parameters.
 * Safety policy: isolates LOAD_SW before changing voltage rails.
 */
static bool activate_custom_profile(uint8_t prof_idx)
{
  if (prof_idx >= CUSTOM_PROFILE_COUNT) return false;
  if (husb_caps.pps_count == 0) return false;

  set_load_switch(false);

  uint16_t target_v = g_settings.profiles[prof_idx].voltage_mv;
  uint16_t target_i = g_settings.profiles[prof_idx].current_ma;

  uint8_t chosen_pps  = 0;
  bool    found_range = false;

  for (uint8_t p = 0; p < 3; p++) {
    if (husb_caps.pps_pdos[p].detected &&
        target_v >= husb_caps.pps_pdos[p].min_mv &&
        target_v <= husb_caps.pps_pdos[p].max_mv) {
      chosen_pps  = p;
      found_range = true;
      break;
    }
  }

  if (!found_range) {
    uint16_t max_span = 0;
    for (uint8_t p = 0; p < 3; p++) {
      if (husb_caps.pps_pdos[p].detected && husb_caps.pps_pdos[p].max_mv > max_span) {
        max_span   = husb_caps.pps_pdos[p].max_mv;
        chosen_pps = p;
      }
    }
  }

  uint16_t min_v = husb_caps.pps_pdos[chosen_pps].min_mv;
  uint16_t max_v = husb_caps.pps_pdos[chosen_pps].max_mv;
  if (min_v < 3000U)  min_v = 3000U;
  if (max_v > 21000U) max_v = 21000U;
  if (target_v < min_v) target_v = min_v;
  if (target_v > max_v) target_v = max_v;

  uint16_t max_i = husb_caps.pps_pdos[chosen_pps].max_current_ma;
  if (max_i == 0U) max_i = 3000U;
  if (target_i < 500U)  target_i = 500U;
  if (target_i > max_i) target_i = max_i;

  selected_pps_idx   = chosen_pps;
  pps_profile_cursor = chosen_pps;
  pps_target_mv      = target_v;
  pps_target_ma      = target_i;

  ovp_blank_until_ms = HAL_GetTick() + 400UL;
  bool ok = husb238a_request_pps((uint8_t)(selected_pps_idx + 1U), pps_target_mv, pps_target_ma);
  husb238a_read_caps(&husb_caps);
  return ok;
}

/* ---- Boot Sequence (No hazardous high-voltage boot sweep!) ---- */

static void boot_diagnostics(void)
{
  set_load_switch(false);
  WS_BLUE();

  i2c_scan_result_t scan = i2c_scan_bus();

  ina_ready    = ina237_init();
  bool husb_ok = husb238a_init();

  int16_t  ntc    = analog_read_ntc_temp_c10();
  bool     ntc_ok = (ntc > -200 && ntc < 1000 && ntc != ANALOG_NTC_FAULT_TEMP);

  uint32_t vbus_adc = analog_read_vbus_mv();
  bool     vbus_ok  = (vbus_adc > 3000UL && vbus_adc < 60000UL);

  display_show_boot_and_i2c_scan(&scan, ina_ready, husb_ok, ntc_ok, ntc, vbus_ok, vbus_adc);

  if (ina_ready && husb_ok && ntc_ok && vbus_ok) {
    WS_GREEN();
  } else {
    WS_RED();
  }

  System_DelayMs(1500);
}

static void boot_discover_capabilities(void)
{
  set_load_switch(false);
  WS_YELLOW();

  if (!husb238a_read_caps(&husb_caps)) {
    return;
  }

  /* If source is PD 3.1 EPR capable, briefly enter EPR at 5V (LOAD OFF) to cache
   * 28V/36V/48V/EPR AVS ratings, then return to SPR so both SPR PPS and EPR rails
   * are immediately known without slamming VBUS above 5V!
   */
  if (husb_caps.attached && husb_caps.epr_mode_capable) {
    husb238a_discover_epr_caps();
    husb238a_read_caps(&husb_caps);
  }

  init_pps_defaults_from_caps();
  display_show_capabilities(&husb_caps);
  System_DelayMs(1800);
  WS_GREEN();
}

/* ---- Single-Click & Double-Click Handlers ---- */

static void handle_double_click(void)
{
  if (current_mode == UI_MODE_SETTINGS_POWER ||
      current_mode == UI_MODE_SETTINGS_DISP ||
      current_mode == UI_MODE_SETTINGS_PROF ||
      current_mode == UI_MODE_SETTINGS_ABOUT ||
      current_mode == UI_MODE_SETTINGS_RESET) {
    current_mode     = UI_MODE_SETTINGS;
    settings_editing = false;
    display_init_settings(settings_main_cursor);
    buzzer_pps_exit();
  } else if (current_mode == UI_MODE_SETTINGS_ADAPTER) {
    current_mode = UI_MODE_SETTINGS_ABOUT;
    display_init_about_settings(settings_about_cursor);
    buzzer_pps_exit();
  } else if (current_mode == UI_MODE_SETTINGS) {
    settings_save();
    current_mode = UI_MODE_BROWSE;
    display_init_dashboard(&husb_caps, focus_idx);
    buzzer_pps_exit();
  } else if (current_mode == UI_MODE_PPS_SUBMENU ||
             current_mode == UI_MODE_PPS_SELECT ||
             current_mode == UI_MODE_CUSTOM_SELECT) {
    current_mode      = UI_MODE_BROWSE;
    pps_field_editing = false;
    buzzer_pps_exit();
  }
}

static void handle_single_click(void)
{
  if (current_mode == UI_MODE_SETTINGS) {
    if (settings_main_cursor == SETTING_MAIN_POWER) {
      current_mode        = UI_MODE_SETTINGS_POWER;
      settings_pwr_cursor = 0;
      settings_editing    = false;
      display_init_power_settings();
      display_update_power_settings(0, false, 0);
      buzzer_select();
    } else if (settings_main_cursor == SETTING_MAIN_DISP) {
      current_mode         = UI_MODE_SETTINGS_DISP;
      settings_disp_cursor = 0;
      settings_editing     = false;
      display_init_disp_settings();
      display_update_disp_settings(0, false, 0);
      buzzer_select();
    } else if (settings_main_cursor == SETTING_MAIN_PROFILES) {
      current_mode         = UI_MODE_SETTINGS_PROF;
      settings_prof_cursor = 0;
      settings_prof_field  = 0;
      display_init_profile_settings();
      display_update_profile_settings(0, 0, 0);
      buzzer_select();
    } else if (settings_main_cursor == SETTING_MAIN_ABOUT) {
      current_mode          = UI_MODE_SETTINGS_ABOUT;
      settings_about_cursor = 0;
      display_init_about_settings(0);
      buzzer_select();
    } else if (settings_main_cursor == SETTING_MAIN_RESET) {
      current_mode          = UI_MODE_SETTINGS_RESET;
      settings_reset_cursor = SETTING_RESET_CANCEL; /* Default safely to Cancel */
      display_init_reset_settings(settings_reset_cursor);
      buzzer_select();
    } else if (settings_main_cursor == SETTING_MAIN_EXIT) {
      settings_save();
      current_mode = UI_MODE_BROWSE;
      display_init_dashboard(&husb_caps, focus_idx);
      buzzer_select();
    }
  } else if (current_mode == UI_MODE_SETTINGS_POWER) {
    if (settings_pwr_cursor == SETTING_PWR_BACK) {
      current_mode     = UI_MODE_SETTINGS;
      settings_editing = false;
      settings_main_cursor = SETTING_MAIN_POWER;
      display_init_settings(settings_main_cursor);
      buzzer_select();
    } else {
      settings_editing = !settings_editing;
      buzzer_select();
      display_update_power_settings(settings_pwr_cursor, settings_editing, settings_pwr_cursor);
    }
  } else if (current_mode == UI_MODE_SETTINGS_DISP) {
    if (settings_disp_cursor == SETTING_DISP_BACK) {
      current_mode     = UI_MODE_SETTINGS;
      settings_editing = false;
      settings_main_cursor = SETTING_MAIN_DISP;
      display_init_settings(settings_main_cursor);
      buzzer_select();
    } else {
      settings_editing = !settings_editing;
      buzzer_select();
      display_update_disp_settings(settings_disp_cursor, settings_editing, settings_disp_cursor);
    }
  } else if (current_mode == UI_MODE_SETTINGS_PROF) {
    if (settings_prof_cursor == CUSTOM_PROFILE_COUNT) {
      current_mode = UI_MODE_SETTINGS;
      settings_main_cursor = SETTING_MAIN_PROFILES;
      display_init_settings(settings_main_cursor);
      buzzer_select();
    } else {
      settings_prof_field = (uint8_t)((settings_prof_field + 1U) % 3U);
      buzzer_select();
      display_update_profile_settings(settings_prof_cursor, settings_prof_field, settings_prof_cursor);
    }
  } else if (current_mode == UI_MODE_SETTINGS_ABOUT) {
    if (settings_about_cursor == SETTING_ABOUT_ADAPTER) {
      husb238a_adapter_info_t ad_info;
      husb238a_read_adapter_info(&ad_info);
      current_mode = UI_MODE_SETTINGS_ADAPTER;
      display_show_adapter_info(&ad_info);
      buzzer_select();
    } else if (settings_about_cursor == SETTING_ABOUT_BACK) {
      current_mode         = UI_MODE_SETTINGS;
      settings_main_cursor = SETTING_MAIN_ABOUT;
      display_init_settings(settings_main_cursor);
      buzzer_select();
    }
  } else if (current_mode == UI_MODE_SETTINGS_RESET) {
    if (settings_reset_cursor == SETTING_RESET_CONFIRM) {
      settings_factory_reset();
      accum_ma_ms      = 0;
      accum_mw_ms      = 0;
      energy_sec       = 0;
      last_energy_tick = HAL_GetTick();
      last_sec_tick    = HAL_GetTick();
      current_mode         = UI_MODE_SETTINGS;
      settings_main_cursor = SETTING_MAIN_RESET;
      display_init_settings(settings_main_cursor);
      buzzer_pps_enter();
    } else {
      current_mode         = UI_MODE_SETTINGS;
      settings_main_cursor = SETTING_MAIN_RESET;
      display_init_settings(settings_main_cursor);
      buzzer_select();
    }
  } else if (current_mode == UI_MODE_SETTINGS_ADAPTER) {
    current_mode = UI_MODE_SETTINGS_ABOUT;
    display_init_about_settings(settings_about_cursor);
    buzzer_select();
  } else if (current_mode == UI_MODE_CUSTOM_SELECT) {
    if (activate_custom_profile(custom_prof_cursor)) {
      buzzer_pps_enter();
    } else {
      buzzer_tone(1500, 150);
    }
    current_mode = UI_MODE_BROWSE;
  } else if (current_mode == UI_MODE_PPS_SELECT) {
    if (!husb_caps.pps_pdos[pps_profile_cursor].detected) {
      buzzer_tone(1500, 120);
      return;
    }
    set_load_switch(false); /* Isolate output when entering PPS profile */
    selected_pps_idx = pps_profile_cursor;
    uint16_t min_v = husb_caps.pps_pdos[selected_pps_idx].min_mv;
    uint16_t max_v = husb_caps.pps_pdos[selected_pps_idx].max_mv;
    uint16_t max_i = husb_caps.pps_pdos[selected_pps_idx].max_current_ma;

    if (pps_target_mv < min_v) pps_target_mv = min_v;
    if (pps_target_mv > max_v) pps_target_mv = max_v;
    if (pps_target_ma > max_i || pps_target_ma == 0U) pps_target_ma = max_i;

    ovp_blank_until_ms = HAL_GetTick() + 400UL;
    if (husb238a_request_pps((uint8_t)(selected_pps_idx + 1U), pps_target_mv, pps_target_ma)) {
      husb238a_read_caps(&husb_caps);
      current_mode      = UI_MODE_PPS_SUBMENU;
      pps_active_field  = PPS_FIELD_VOLT;
      pps_field_editing = false;
      buzzer_pps_enter();
    } else {
      husb238a_read_caps(&husb_caps);
      buzzer_tone(1500, 150);
    }
  } else if (current_mode == UI_MODE_PPS_SUBMENU) {
    pps_field_editing = !pps_field_editing;
    buzzer_select();
  } else if (current_mode == UI_MODE_BROWSE) {
    if (active_fault != PSU_FAULT_NONE) {
      buzzer_tone(1500, 100);
      return;
    }
    if (focus_idx < 8) {
      if (husb_caps.fixed_pdos[focus_idx].detected) {
        /* Safety policy: isolate LOAD_SW before changing Fixed PDO rails */
        set_load_switch(false);
        ovp_blank_until_ms = HAL_GetTick() + 500UL;
        bool ok = husb238a_request_fixed_pdo(husb_caps.fixed_pdos[focus_idx].pdo_select_code);
        husb238a_read_caps(&husb_caps);
        if (ok) buzzer_select();
        else    buzzer_tone(1500, 150);
      } else {
        buzzer_tone(1500, 100);
      }
    } else if (focus_idx == 8) {
      if (husb_caps.pps_count > 0) {
        current_mode       = UI_MODE_PPS_SELECT;
        pps_profile_cursor = selected_pps_idx;
        if (pps_profile_cursor >= 3 || !husb_caps.pps_pdos[pps_profile_cursor].detected) {
          for (uint8_t p = 0; p < 3; p++) {
            if (husb_caps.pps_pdos[p].detected) { pps_profile_cursor = p; break; }
          }
        }
        buzzer_select();
      } else {
        buzzer_tone(1500, 150);
      }
    } else if (focus_idx == 9) {
      if (husb_caps.pps_count > 0) {
        current_mode = UI_MODE_CUSTOM_SELECT;
        buzzer_select();
      } else {
        buzzer_tone(1500, 100);
      }
    }
  }
}

/* ---- Main Application ---- */

int main(void)
{
  System_Init();
  buzzer_init();
  ws2812b_init();
  display_init();
  settings_init();

  buzzer_beep(35);

  /* Step 1: Boot diagnostics & INA237/HUSB238A verification */
  boot_diagnostics();

  /* Step 2: Safe capability discovery (including cached EPR discovery at 5V) */
  boot_discover_capabilities();

  /* Arm hardware Independent Watchdog (~2.5 s) before entering main control loop */
  Watchdog_Init();

  /* Step 3: Initialize Redesigned Live Dashboard */
  husb238a_read_caps(&husb_caps);
  focus_idx = contract_to_focus_idx(husb_caps.contract_code);
  display_init_dashboard(&husb_caps, focus_idx);

  uint32_t last_safety_tick = 0; /* 20 ms: INA237 fast OCP / OVP supervisor */
  uint32_t last_led_tick    = 0; /* 50 ms: WS2812B status LED */
  uint32_t last_ui_tick     = 0; /* 150 ms: Flicker-free dashboard redraw */
  uint32_t last_slow_tick   = 0; /* 250 ms: NTC thermal, VIN ADC, HUSB faults */
  uint32_t last_caps_tick   = 0; /* 2000 ms: PD capabilities refresh */
  uint32_t last_warn_beep   = 0;
  uint32_t last_enc_tick    = 0; /* 30 ms fast-scroll UI/click coalescer */

  /* Deferred single-click / double-click resolver */
  bool     click_pending    = false;
  uint32_t click_pending_ms = 0;
  bool     ui_dirty         = false;

  int16_t  temp_c10       = analog_read_ntc_temp_c10();
  uint32_t adc_vbus_mv    = analog_read_vbus_mv();
  uint32_t raw_vbus_mv    = 0;
  uint32_t vbus_mv        = 0;
  int32_t  current_ma     = 0;
  uint32_t power_mw       = 0;
  uint8_t  ina_err_count  = 0;
  bool     was_attached   = husb_caps.attached;

  while (1) {
    Watchdog_Refresh();
    uint32_t now = HAL_GetTick();

    /* ---- 1. Fast Safety Supervisor (20 ms cadence) ---- */
    if (now - last_safety_tick >= 20UL) {
      last_safety_tick = now;

      ina237_sample_t samp;
      if (ina237_read_sample(&samp)) {
        ina_err_count = 0;
        ina_ready     = true;
        raw_vbus_mv   = (samp.bus_mv > 0) ? (uint32_t)samp.bus_mv : 0UL;
        current_ma    = samp.current_ma;
        power_mw      = (samp.power_mw > 0) ? (uint32_t)samp.power_mw : 0UL;

        /* Apply display trim offset */
        if (raw_vbus_mv > 0UL) {
          int32_t tv = (int32_t)raw_vbus_mv + g_settings.vbus_trim_mv;
          vbus_mv = (tv > 0) ? (uint32_t)tv : 0UL;
        } else {
          vbus_mv = 0UL;
        }

        /* Accumulate Capacity (Ah), Energy (Wh), and On-Time */
        if (load_switch_on) {
          if (last_energy_tick == 0UL) last_energy_tick = now;
          uint32_t dt = now - last_energy_tick;
          last_energy_tick = now;
          if (current_ma > 0) accum_ma_ms += (uint64_t)current_ma * dt;
          if (power_mw > 0UL) accum_mw_ms += (uint64_t)power_mw * dt;

          if (last_sec_tick == 0UL) last_sec_tick = now;
          if (now - last_sec_tick >= 1000UL) {
            uint32_t el = (now - last_sec_tick) / 1000UL;
            energy_sec    += el;
            last_sec_tick += el * 1000UL;
          }
        } else {
          last_energy_tick = now;
          last_sec_tick    = now;
        }

        /* Safety Check A: Over-Current Protection (OCP) */
        uint32_t ocp_limit = (uint32_t)g_settings.ocp_limit_ma;
        uint32_t ocp_warn  = (ocp_limit * g_settings.ocp_warn_pct) / 100UL;

        if (load_switch_on && current_ma >= (int32_t)ocp_limit) {
          latch_fault(PSU_FAULT_OCP, (uint32_t)current_ma);
        } else if (load_switch_on && current_ma >= (int32_t)ocp_warn) {
          if (now - last_warn_beep >= 800UL) {
            last_warn_beep = now;
            buzzer_tone(2400, 45);
          }
        }

        /* Safety Check B: Over-Voltage Protection (OVP) — raw untrimmed INA237 voltage */
        if (raw_vbus_mv > 52000UL) {
          latch_fault(PSU_FAULT_OVP, raw_vbus_mv);
        } else if (load_switch_on && (int32_t)(now - ovp_blank_until_ms) >= 0) {
          uint32_t exp_mv  = (uint32_t)expected_contract_mv();
          uint32_t margin  = (exp_mv / 8UL > 2000UL) ? (exp_mv / 8UL) : 2000UL;
          if (raw_vbus_mv > (exp_mv + margin)) {
            latch_fault(PSU_FAULT_OVP, raw_vbus_mv);
          }
        }
      } else {
        /* INA237 I2C failure — NEVER treat as 0 A! Attempt recovery then trip fault */
        if (ina_err_count < 255U) ina_err_count++;
        if (ina_err_count == 2U) {
          I2C1_BusRecover();
          ina_ready = ina237_init();
        } else if (ina_err_count >= 3U) {
          ina_ready = false;
          if (load_switch_on) {
            latch_fault(PSU_FAULT_INA237, 0);
          }
        }
      }
    }

    /* ---- 2. Coalesced PPS Request Execution (Non-blocking knob spin) ---- */
    if (pps_req_pending && (int32_t)(now - pps_req_due_ms) >= 0) {
      pps_req_pending    = false;
      ovp_blank_until_ms = now + 400UL;
      husb238a_request_pps((uint8_t)(selected_pps_idx + 1U), pps_target_mv, pps_target_ma);
      husb238a_read_caps(&husb_caps);
    }

    /* ---- 3. Input Processing ---- */

    /* Load Switch Dedicated Button (PA15) */
    if (input_load_button_pressed()) {
      if (active_fault != PSU_FAULT_NONE) {
        /* Explicit fault acknowledgment: verify condition cleared before clearing latch */
        bool ntc_bad = (temp_c10 <= -200 || temp_c10 == ANALOG_NTC_FAULT_TEMP);
        bool otp_hot = (temp_c10 >= (int16_t)(g_settings.otp_threshold_c * 10));
        if (!ina_ready || !husb_caps.attached || ntc_bad || otp_hot) {
          buzzer_tone(1400, 120);
        } else {
          active_fault = PSU_FAULT_NONE;
          fault_detail = 0;
          buzzer_select();
        }
      } else if (current_mode < UI_MODE_SETTINGS) {
        if (!load_switch_on) {
          /* Pre-enable safety gate */
          bool ntc_bad = (temp_c10 <= -200 || temp_c10 == ANALOG_NTC_FAULT_TEMP);
          bool otp_hot = (temp_c10 >= (int16_t)(g_settings.otp_threshold_c * 10));
          if (!ina_ready) {
            latch_fault(PSU_FAULT_INA237, 0);
          } else if (!husb_caps.attached) {
            latch_fault(PSU_FAULT_DETACH, 0);
          } else if (ntc_bad) {
            latch_fault(PSU_FAULT_NTC, 0);
          } else if (otp_hot) {
            latch_fault(PSU_FAULT_OTP, (uint32_t)temp_c10);
          } else {
            ovp_blank_until_ms = now + 250UL;
            set_load_switch(true);
            buzzer_select();
          }
        } else {
          set_load_switch(false);
          buzzer_click();
        }
      }
      ui_dirty = true;
    }

    /* Long-Press Encoder Button (1.5s): Enter or Exit Settings Menu */
    if (input_encoder_button_long_pressed()) {
      click_pending = false;
      if (current_mode < UI_MODE_SETTINGS) {
        set_load_switch(false);
        current_mode         = UI_MODE_SETTINGS;
        settings_main_cursor = 0;
        settings_editing     = false;
        display_init_settings(0);
        buzzer_pps_enter();
      } else {
        settings_save();
        current_mode = UI_MODE_BROWSE;
        display_init_dashboard(&husb_caps, focus_idx);
        buzzer_pps_exit();
      }
    }

    /* Rotary Encoder Navigation (PB3/PB4) — 0 ms first-detent latency, 30 ms fast-scroll coalescing */
    int8_t enc = (now - last_enc_tick >= 30UL) ? input_get_encoder_delta() : 0;
    if (enc != 0) {
      last_enc_tick = now;
      if (current_mode == UI_MODE_SETTINGS) {
        uint8_t prev = settings_main_cursor;
        int16_t sc = ((int16_t)settings_main_cursor + enc) % SETTINGS_MAIN_COUNT;
        if (sc < 0) sc += SETTINGS_MAIN_COUNT;
        settings_main_cursor = (uint8_t)sc;
        display_update_settings(settings_main_cursor, prev);
        buzzer_click();
      } else if (current_mode == UI_MODE_SETTINGS_POWER) {
        if (!settings_editing) {
          uint8_t prev = settings_pwr_cursor;
          int16_t sc = ((int16_t)settings_pwr_cursor + enc) % SETTING_PWR_COUNT;
          if (sc < 0) sc += SETTING_PWR_COUNT;
          settings_pwr_cursor = (uint8_t)sc;
          display_update_power_settings(settings_pwr_cursor, false, prev);
        } else {
          settings_handle_power_knob(settings_pwr_cursor, enc);
          display_update_power_value(settings_pwr_cursor);
        }
        buzzer_click();
      } else if (current_mode == UI_MODE_SETTINGS_DISP) {
        if (!settings_editing) {
          uint8_t prev = settings_disp_cursor;
          int16_t sc = ((int16_t)settings_disp_cursor + enc) % SETTING_DISP_COUNT;
          if (sc < 0) sc += SETTING_DISP_COUNT;
          settings_disp_cursor = (uint8_t)sc;
          display_update_disp_settings(settings_disp_cursor, false, prev);
        } else {
          settings_handle_disp_knob(settings_disp_cursor, enc);
          display_update_disp_value(settings_disp_cursor);
        }
        buzzer_click();
      } else if (current_mode == UI_MODE_SETTINGS_PROF) {
        if (settings_prof_field == 0) {
          uint8_t prev = settings_prof_cursor;
          int16_t sc = ((int16_t)settings_prof_cursor + enc) % (CUSTOM_PROFILE_COUNT + 1);
          if (sc < 0) sc += (CUSTOM_PROFILE_COUNT + 1);
          settings_prof_cursor = (uint8_t)sc;
          display_update_profile_settings(settings_prof_cursor, 0, prev);
        } else {
          settings_handle_profile_knob(settings_prof_cursor, settings_prof_field, enc);
          display_update_profile_value(settings_prof_cursor, settings_prof_field);
        }
        buzzer_click();
      } else if (current_mode == UI_MODE_SETTINGS_ABOUT) {
        uint8_t prev = settings_about_cursor;
        int16_t sc = ((int16_t)settings_about_cursor + enc) % SETTING_ABOUT_COUNT;
        if (sc < 0) sc += SETTING_ABOUT_COUNT;
        settings_about_cursor = (uint8_t)sc;
        display_update_about_settings(settings_about_cursor, prev);
        buzzer_click();
      } else if (current_mode == UI_MODE_SETTINGS_RESET) {
        uint8_t prev = settings_reset_cursor;
        int16_t sc = ((int16_t)settings_reset_cursor + enc) % SETTING_RESET_COUNT;
        if (sc < 0) sc += SETTING_RESET_COUNT;
        settings_reset_cursor = (uint8_t)sc;
        display_update_reset_settings(settings_reset_cursor, prev);
        buzzer_click();
      } else if (current_mode == UI_MODE_SETTINGS_ADAPTER) {
        current_mode = UI_MODE_SETTINGS_ABOUT;
        display_init_about_settings(settings_about_cursor);
        buzzer_click();
      } else if (current_mode == UI_MODE_BROWSE) {
        int16_t new_idx = ((int16_t)focus_idx + enc) % 10;
        if (new_idx < 0) new_idx += 10;
        focus_idx = (uint8_t)new_idx;
        ui_dirty  = true;
        buzzer_click();
      } else if (current_mode == UI_MODE_CUSTOM_SELECT) {
        int16_t p = ((int16_t)custom_prof_cursor + enc) % CUSTOM_PROFILE_COUNT;
        if (p < 0) p += CUSTOM_PROFILE_COUNT;
        custom_prof_cursor = (uint8_t)p;
        ui_dirty           = true;
        buzzer_click();
      } else if (current_mode == UI_MODE_PPS_SELECT) {
        int16_t p = ((int16_t)pps_profile_cursor + enc) % 3;
        if (p < 0) p += 3;
        pps_profile_cursor = (uint8_t)p;
        ui_dirty           = true;
        buzzer_click();
      } else if (current_mode == UI_MODE_PPS_SUBMENU) {
        if (!pps_field_editing) {
          int16_t f = ((int16_t)pps_active_field + enc) % 3;
          if (f < 0) f += 3;
          pps_active_field = (pps_field_t)f;
        } else if (pps_active_field == PPS_FIELD_VOLT) {
          uint16_t min_v = (husb_caps.pps_count > 0) ? husb_caps.pps_pdos[selected_pps_idx].min_mv : 3300U;
          uint16_t max_v = (husb_caps.pps_count > 0) ? husb_caps.pps_pdos[selected_pps_idx].max_mv : 21000U;
          if (min_v < 3000U)  min_v = 3000U;
          if (max_v > 21000U) max_v = 21000U;

          int32_t next_v = (int32_t)pps_target_mv + ((int32_t)enc * (int32_t)pps_step_mv);
          if (next_v < (int32_t)min_v) next_v = (int32_t)min_v;
          if (next_v > (int32_t)max_v) next_v = (int32_t)max_v;
          pps_target_mv   = (uint16_t)next_v;
          pps_req_pending = true;
          pps_req_due_ms  = now + 80UL;
        } else if (pps_active_field == PPS_FIELD_CURR) {
          uint16_t max_i = (husb_caps.pps_count > 0) ? husb_caps.pps_pdos[selected_pps_idx].max_current_ma : 3000U;
          if (max_i == 0U) max_i = 3000U;

          int32_t next_i = (int32_t)pps_target_ma + ((int32_t)enc * 50);
          if (next_i < 500) next_i = 500;
          if (next_i > (int32_t)max_i) next_i = (int32_t)max_i;
          pps_target_ma   = (uint16_t)next_i;
          pps_req_pending = true;
          pps_req_due_ms  = now + 80UL;
        } else if (pps_active_field == PPS_FIELD_STEP) {
          int16_t s = (int16_t)pps_step_opt_idx + enc;
          if (s < 0) s = 0;
          else if (s > 4) s = 4;
          pps_step_opt_idx = (uint8_t)s;
          pps_step_mv      = pps_step_options[pps_step_opt_idx];
        }
        ui_dirty = true;
        buzzer_click();
      }
    }

    /* Encoder Push Button (PB5) — Clean Deferred Single/Double-Click */
    if (input_encoder_button_pressed()) {
      if (current_mode == UI_MODE_BROWSE) {
        /* Zero-latency single click in browse mode */
        handle_single_click();
        ui_dirty = true;
      } else {
        if (click_pending && (now - click_pending_ms) <= 280UL) {
          click_pending = false;
          handle_double_click();
          ui_dirty = true;
        } else {
          click_pending    = true;
          click_pending_ms = now;
        }
      }
    }
    if (click_pending && (now - click_pending_ms) > 280UL) {
      click_pending = false;
      handle_single_click();
      ui_dirty = true;
    }

    /* ---- 4. Slow Sensors & HUSB238A Hardware Faults (250 ms) ---- */
    if (now - last_slow_tick >= 250UL) {
      last_slow_tick = now;

      temp_c10    = analog_read_ntc_temp_c10();
      adc_vbus_mv = analog_read_vbus_mv();

      bool ntc_bad = (temp_c10 <= -200 || temp_c10 == ANALOG_NTC_FAULT_TEMP);
      int16_t otp_limit_10 = (int16_t)(g_settings.otp_threshold_c * 10);

      if (load_switch_on && ntc_bad) {
        latch_fault(PSU_FAULT_NTC, 0);
      } else if (load_switch_on && temp_c10 >= otp_limit_10) {
        latch_fault(PSU_FAULT_OTP, (uint32_t)temp_c10);
      }

      husb238a_faults_t hfault;
      if (husb238a_read_faults(&hfault)) {
        if (!hfault.attached || hfault.detach_event) {
          husb238a_invalidate_epr_cache();
          if (load_switch_on) {
            latch_fault(PSU_FAULT_DETACH, 0);
          }
          was_attached = false;
        } else if (!was_attached && hfault.attached) {
          /* Source newly plugged in: refresh caps & discover EPR (LOAD is OFF) */
          was_attached = true;
          set_load_switch(false);
          husb238a_refresh_source_caps();
          husb238a_read_caps(&husb_caps);
          if (husb_caps.epr_mode_capable) {
            husb238a_discover_epr_caps();
            husb238a_read_caps(&husb_caps);
          }
          init_pps_defaults_from_caps();
        }

        if (load_switch_on &&
            (hfault.tsd || hfault.chip_fault || hfault.vbus_ov ||
             hfault.src_alert_ovp || hfault.src_alert_ocp || hfault.src_alert_otp)) {
          latch_fault(PSU_FAULT_SRC_ALERT, 0);
        }
      }
    }

    /* ---- 5. Live Dashboard UI Redraw (Immediate on input, 150 ms telemetry) ---- */
    if (ui_dirty || (now - last_ui_tick >= 150UL)) {
      if (!ui_dirty) last_ui_tick = now;
      ui_dirty = false;
      if (current_mode < UI_MODE_SETTINGS) {
        uint32_t ah_mah = (uint32_t)(accum_ma_ms / 3600000ULL);
        uint32_t wh_mwh = (uint32_t)(accum_mw_ms / 3600000ULL);
        display_update_dashboard(vbus_mv, current_ma, power_mw, temp_c10, adc_vbus_mv,
                                 &husb_caps, load_switch_on, active_fault, fault_detail,
                                 focus_idx, (uint8_t)current_mode,
                                 (current_mode == UI_MODE_PPS_SELECT ? pps_profile_cursor : selected_pps_idx),
                                 (uint8_t)pps_active_field, pps_field_editing,
                                 pps_target_mv, pps_target_ma, pps_step_mv,
                                 ah_mah, wh_mwh, energy_sec, custom_prof_cursor);
      }
    }

    /* ---- 6. Status LED Update (50 ms) ---- */
    if (now - last_led_tick >= 50UL) {
      last_led_tick = now;
      ws2812b_update_status(now, vbus_mv, current_ma, temp_c10,
                            (current_mode == UI_MODE_PPS_SUBMENU ||
                             current_mode == UI_MODE_PPS_SELECT ||
                             current_mode == UI_MODE_CUSTOM_SELECT),
                            husb_caps.in_epr_mode,
                            load_switch_on, adc_vbus_mv,
                            (active_fault != PSU_FAULT_NONE));
    }

    /* ---- 7. Periodic PD Capabilities Refresh (2000 ms) ---- */
    if (now - last_caps_tick >= 2000UL) {
      last_caps_tick = now;
      husb238a_read_caps(&husb_caps);
    }
  }

  return 0;
}
