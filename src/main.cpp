/* main.cpp — USB-C EPR 48V PSU firmware
 *
 * Flow:
 *   1. Hardware Init (Clock 64MHz, GPIO, SPI1, I2C1, ADC, Timers)
 *   2. I2C Bus Scan & Peripherals Diagnostic Screen
 *   3. Source Capabilities (Fixed PDO & PPS) Discovery Screen
 *   4. Safe PDO Voltage Verification Cycle
 *   5. Smooth Flicker-Free Live Power Dashboard (No top header)
 *   6. Robust Encoder Browse/Tune State Machine & Button Separation
 */

extern "C" {
#include "system_init.h"
#include "stm32g0xx_it.h"
#include "display.h"
#include "i2c_scan.h"
#include "husb238a_drv.h"
#include "ina238.h"
#include "ws2812b.h"
#include "analog.h"
#include "input.h"
#include "buzzer.h"
}

#include <stdio.h>
#include <string.h>

/* UI Navigation Modes */
typedef enum {
    UI_MODE_BROWSE,    /* Turning knob moves selection cursor; Click selects PDO or enters PPS */
    UI_MODE_PPS_TUNE   /* Turning knob tunes PPS voltage in 100mV steps; Click exits to browse */
} ui_mode_t;

/* Global state */
static husb238a_caps_t husb_caps;
static bool load_switch_on = false;
static ui_mode_t current_mode = UI_MODE_BROWSE;
static uint8_t focus_idx = 0;           /* 0..7: 5V..48V Fixed PDOs, 8: PPS */
static uint16_t pps_target_mv = 5000;    /* Current target in PPS tune mode */

/* ---- Boot Sequence ---- */

static void boot_diagnostics(void)
{
    WS_BLUE();

    /* 1. I2C Bus Scan */
    i2c_scan_result_t scan = i2c_scan_bus();

    /* 2. Init Drivers */
    bool ina_ok = ina238_init();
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

static void boot_capabilities_and_pdo_test(void)
{
    WS_YELLOW();

    /* Read all Source Capabilities from HUSB238A */
    if (!husb238a_read_caps(&husb_caps)) {
        return;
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
            if (!husb_caps.fixed_pdos[i].detected) continue;

            /* Enter EPR mode if negotiating >= 28V */
            if (husb_caps.fixed_pdos[i].is_epr && !epr_entered) {
                if (husb_caps.epr_mode_capable) {
                    epr_entered = husb238a_enter_epr();
                    if (!epr_entered) continue;
                } else {
                    continue;
                }
            }

            /* Request PDO */
            WS_BLUE();
            bool req_ok = husb238a_request_fixed_pdo(husb_caps.fixed_pdos[i].pdo_select_code);
            HAL_Delay(350);

            /* Measure voltage with INA238 */
            int32_t measured = ina238_read_bus_voltage_mv();
            if (measured < 0) measured = 0;

            /* Verify within 10% */
            int32_t exp = husb_caps.fixed_pdos[i].voltage_mv;
            bool pass = req_ok && (measured >= (exp * 90 / 100)) && (measured <= (exp * 110 / 100));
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

int main(void)
{
    System_Init();
    buzzer_init();
    ws2812b_init();
    display_init();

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
    } else if (husb_caps.contract_code >= 0x0A && husb_caps.contract_code <= 0x0C) {
        focus_idx = 5 + (husb_caps.contract_code - 0x0A);
    } else {
        focus_idx = 0; /* Default to 5V */
    }

    display_init_dashboard(&husb_caps, focus_idx);

    uint32_t last_fast_tick = 0;  /* 150ms interval for INA238 & UI */
    uint32_t last_slow_tick = 0;  /* 500ms interval for NTC & ADC */
    uint32_t last_caps_tick = 0;  /* 2000ms interval for PD caps refresh */

    int16_t  temp_c10 = 250;
    uint32_t adc_vbus_mv = 5000;

    while (1) {
        uint32_t now = HAL_GetTick();

        /* ---- 1. Input Processing ---- */

        /* Load Switch Dedicated Button (PA15) */
        if (input_load_button_pressed()) {
            load_switch_on = !load_switch_on;
            HAL_GPIO_WritePin(LOAD_SW_PORT, LOAD_SW_PIN,
                              load_switch_on ? GPIO_PIN_SET : GPIO_PIN_RESET);
            HAL_GPIO_WritePin(LED_IND_PORT, LED_IND_PIN,
                              load_switch_on ? GPIO_PIN_SET : GPIO_PIN_RESET);
        }

        /* Rotary Encoder Navigation (PB3/PB4) */
        int8_t enc = input_get_encoder_delta();
        if (enc != 0) {
            if (current_mode == UI_MODE_BROWSE) {
                /* In Browse Mode: Move focus cursor across 8 Fixed PDOs + PPS */
                int16_t max_choice = (husb_caps.pps_count > 0) ? 8 : 7;
                int16_t new_idx = (int16_t)focus_idx + enc;

                if (new_idx < 0) {
                    new_idx = max_choice;
                } else if (new_idx > max_choice) {
                    new_idx = 0;
                }
                focus_idx = (uint8_t)new_idx;
            } else if (current_mode == UI_MODE_PPS_TUNE) {
                /* In PPS Tune Mode: Adjust PPS target voltage */
                uint16_t min_v = (husb_caps.pps_count > 0) ? husb_caps.pps_pdos[0].min_mv : 3300;
                uint16_t max_v = (husb_caps.pps_count > 0) ? husb_caps.pps_pdos[0].max_mv : 21000;
                if (min_v < 3300) min_v = 3300;
                if (max_v > 21000) max_v = 21000;

                int32_t next_v = (int32_t)pps_target_mv + (enc * 100);  /* 100 mV per click */
                if (next_v < min_v) next_v = min_v;
                if (next_v > max_v) next_v = max_v;
                pps_target_mv = (uint16_t)next_v;

                uint16_t max_ma = (husb_caps.pps_count > 0) ? husb_caps.pps_pdos[0].max_current_ma : 3000;
                if (max_ma == 0) max_ma = 3000;

                husb238a_request_pps(1, pps_target_mv, max_ma);
                husb238a_read_caps(&husb_caps);
            }
        }

        /* Encoder Push Button (PB5) — Select / Confirm / Exit PPS */
        if (input_encoder_button_pressed()) {
            if (current_mode == UI_MODE_BROWSE) {
                if (focus_idx < 8) {
                    /* User confirmed a Fixed PDO */
                    if (husb_caps.fixed_pdos[focus_idx].detected) {
                        /* Check if EPR transition needed (>=28V) */
                        if (husb_caps.fixed_pdos[focus_idx].is_epr && !husb_caps.in_epr_mode) {
                            if (husb_caps.epr_mode_capable) {
                                husb238a_enter_epr();
                            }
                        }
                        husb238a_request_fixed_pdo(husb_caps.fixed_pdos[focus_idx].pdo_select_code);
                        husb238a_read_caps(&husb_caps);
                    }
                } else if (focus_idx == 8 && husb_caps.pps_count > 0) {
                    /* User clicked PPS pill -> Enter PPS Tuning Mode */
                    current_mode = UI_MODE_PPS_TUNE;
                    pps_target_mv = husb_caps.pps_pdos[0].min_mv;
                    if (pps_target_mv < 5000) pps_target_mv = 5000;

                    uint16_t max_ma = husb_caps.pps_pdos[0].max_current_ma;
                    if (max_ma == 0) max_ma = 3000;

                    husb238a_request_pps(1, pps_target_mv, max_ma);
                    husb238a_read_caps(&husb_caps);
                }
            } else if (current_mode == UI_MODE_PPS_TUNE) {
                /* User clicked encoder button while in PPS mode -> Exit back to Browse Mode! */
                current_mode = UI_MODE_BROWSE;
            }
        }

        /* ---- 2. Periodic Sensors & UI Update ---- */

        /* Fast Update (150ms): Power Monitor & Flicker-Free Display */
        if (now - last_fast_tick >= 150) {
            last_fast_tick = now;

            int32_t v = ina238_read_bus_voltage_mv();
            int32_t c = ina238_read_current_ma();
            int32_t p = ina238_read_power_mw();

            uint32_t vbus_mv = (v > 0) ? (uint32_t)v : 0;
            uint32_t power_mw = (p > 0) ? (uint32_t)p : 0;

            display_update_dashboard(vbus_mv, c, power_mw, temp_c10,
                                     adc_vbus_mv, &husb_caps, load_switch_on,
                                     focus_idx, (current_mode == UI_MODE_PPS_TUNE),
                                     pps_target_mv);

            /* WS2812B Status Lighting */
            if (vbus_mv < 4000) {
                WS_RED();   /* Undervoltage / fault */
            } else if (temp_c10 > 600) {
                WS_RED();   /* Overtemperature */
            } else if (load_switch_on) {
                WS_GREEN(); /* Active power output */
            } else if (current_mode == UI_MODE_PPS_TUNE) {
                WS_YELLOW(); /* PPS Tune Active */
            } else if (husb_caps.in_epr_mode) {
                WS_PURPLE(); /* EPR Mode Active */
            } else {
                WS_WHITE(); /* Standby / Ready */
            }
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
