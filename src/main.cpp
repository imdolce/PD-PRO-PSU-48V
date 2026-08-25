/* main.cpp — USB-C EPR 48V PSU firmware
 *
 * Boot sequence:
 *   1. Init all peripherals
 *   2. Check HUSB238A, INA238, ADC
 *   3. Cycle through all available PDOs and verify voltage
 *   4. Return to 5V, enter live dashboard
 *
 * Main loop: read sensors, process input, update display + LED
 */

extern "C" {
#include "system_init.h"
#include "stm32g0xx_it.h"
#include "display.h"
#include "ina238.h"
#include "ws2812b.h"
#include "analog.h"
#include "input.h"
}

#include "HUSB238A.hpp"
#include "inc/RegOOP.h"
#include "reg/Conversion.hpp"

using namespace husb238a;

/* ---- HUSB238A instance ---- */
static const HUSB238A h238a(VDD);  /* 0x62 */

/* ---- PDO table ---- */
struct PdoEntry {
    SrcPDOXXV::Addresses src_addr;
    fval::PDOSelect::T   pdo_sel;
    uint16_t             expected_mv;
    const char          *name;
    bool                 is_epr;
};

static const PdoEntry pdo_table[] = {
    { SrcPDOXXV::V5,   fval::PDOSelect::SRC_PDO_5V,  5000,  " 5V", false },
    { SrcPDOXXV::V9,   fval::PDOSelect::SRC_PDO_9V,  9000,  " 9V", false },
    { SrcPDOXXV::V12,  fval::PDOSelect::SRC_PDO_12V, 12000, "12V", false },
    { SrcPDOXXV::V15,  fval::PDOSelect::SRC_PDO_15V, 15000, "15V", false },
    { SrcPDOXXV::V20,  fval::PDOSelect::SRC_PDO_20V, 20000, "20V", false },
    { SrcPDOXXV::V28,  fval::PDOSelect::SRC_PDO_28V, 28000, "28V", true  },
    { SrcPDOXXV::V36,  fval::PDOSelect::SRC_PDO_36V, 36000, "36V", true  },
    { SrcPDOXXV::V48,  fval::PDOSelect::SRC_PDO_48V, 48000, "48V", true  },
};
#define PDO_COUNT (sizeof(pdo_table) / sizeof(pdo_table[0]))

/* ---- Helpers ---- */

static bool select_pdo(fval::PDOSelect::T sel)
{
    SrcPDO src_pdo;
    src_pdo.pdo_select(sel);
    if (h238a.write_register(&src_pdo) != 0) return false;

    GoCommand go;
    go.go(fval::GoCommand::SELECT_PDO);
    if (h238a.write_register(&go) != 0) return false;

    /* Wait for negotiation to complete */
    for (int i = 0; i < 50; i++) {
        HAL_Delay(100);
        Status status;
        if (h238a.read_register(&status) && !status.ams_process()) {
            return true;
        }
    }
    return false;  /* timeout */
}

static bool enter_epr_mode(void)
{
    /* Get EPR source caps first */
    GoCommand go;
    go.go(fval::GoCommand::EPR_GET_SOURCE_CAP);
    if (h238a.write_register(&go) != 0) return false;
    HAL_Delay(500);

    /* Enter EPR mode */
    go.go(fval::GoCommand::EPR_MODE_ENTER);
    if (h238a.write_register(&go) != 0) return false;

    /* Wait for EPR mode confirmation */
    for (int i = 0; i < 30; i++) {
        HAL_Delay(100);
        Status status;
        if (h238a.read_register(&status) && status.pd_epr_snk()) {
            return true;
        }
    }
    return false;
}

static const char* get_contract_name(void)
{
    ContractStatus0 cs;
    if (!h238a.read_register(&cs)) return "???";

    switch (cs.get_pd_contract()) {
        case fval::PDContract::TYPE_C_5V:  return "TypeC 5V";
        case fval::PDContract::SRC_PDO_5V: return "PD 5V";
        case fval::PDContract::SRC_PDO_9V: return "PD 9V";
        case fval::PDContract::SRC_PDO_12V: return "PD 12V";
        case fval::PDContract::SRC_PDO_15V: return "PD 15V";
        case fval::PDContract::SRC_PDO_20V: return "PD 20V";
        case fval::PDContract::SRC_PDO_28V: return "PD 28V";
        case fval::PDContract::SRC_PDO_36V: return "PD 36V";
        case fval::PDContract::SRC_PDO_48V: return "PD 48V";
        default: return "Other";
    }
}

/* ---- Boot sequence ---- */

static void boot_peripheral_check(void)
{
    display_show_boot();
    WS_BLUE();

    uint8_t row = 0;
    bool all_ok = true;

    /* HUSB238A */
    bool husb_ok = false;
    for (int i = 0; i < 3 && !husb_ok; i++) {
        husb_ok = (HAL_I2C_IsDeviceReady(&hi2c1, VDD << 1, 1, 50) == HAL_OK);
        if (!husb_ok) HAL_Delay(100);
    }
    display_show_check("HUSB238A (PD)", husb_ok, row++);
    all_ok &= husb_ok;

    /* INA238 */
    bool ina_ok = ina238_init();
    if (ina_ok) {
        uint16_t id = ina238_read_device_id();
        ina_ok = (id != 0 && id != 0xFFFF);
    }
    display_show_check("INA238 (Power)", ina_ok, row++);
    all_ok &= ina_ok;

    /* NTC ADC */
    int16_t ntc = analog_read_ntc_temp_c10();
    bool ntc_ok = (ntc > -200 && ntc < 1000);  /* -20°C to 100°C is sane */
    display_show_check("NTC Thermistor", ntc_ok, row++);

    /* VBUS ADC */
    uint32_t vbus = analog_read_vbus_mv();
    bool vbus_ok = (vbus > 3000 && vbus < 60000);  /* should see at least 5V on boot */
    display_show_check("VBUS ADC", vbus_ok, row++);

    /* Display — if we got here, it works */
    display_show_check("ILI9341 Display", true, row++);

    all_ok ? WS_GREEN() : WS_RED();
    HAL_Delay(2000);
}

static void boot_pdo_test(void)
{
    display_clear_content();

    SourceCapInfo sci;
    if (!h238a.read_register(&sci)) return;

    bool epr_capable = sci.epr_mode_capable();
    bool epr_entered = false;

    WS_YELLOW();
    uint8_t test_row = 0;

    /* Ensure load switch is OFF during voltage transitions */
    HAL_GPIO_WritePin(LOAD_SW_PORT, LOAD_SW_PIN, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(LED_IND_PORT, LED_IND_PIN, GPIO_PIN_RESET);

    for (uint8_t i = 0; i < PDO_COUNT; i++) {
        const PdoEntry &pdo = pdo_table[i];

        /* Check if this PDO is detected */
        SrcPDOXXV src(pdo.src_addr);
        if (!h238a.read_register(&src) || !src.detect()) {
            continue;  /* source doesn't support this voltage */
        }

        /* Enter EPR mode if needed and not already done */
        if (pdo.is_epr && !epr_entered) {
            if (!epr_capable) continue;  /* source not EPR capable */
            epr_entered = enter_epr_mode();
            if (!epr_entered) continue;
        }

        /* Select the PDO */
        WS_BLUE();
        if (!select_pdo(pdo.pdo_sel)) {
            display_show_pdo_test(pdo.name, 0, false, test_row++);
            continue;
        }

        /* Wait for voltage to stabilize */
        HAL_Delay(500);

        /* Measure actual voltage */
        int32_t measured = ina238_read_bus_voltage_mv();
        if (measured < 0) measured = 0;

        /* Check within ±10% of expected */
        int32_t lo = (int32_t)pdo.expected_mv * 90 / 100;
        int32_t hi = (int32_t)pdo.expected_mv * 110 / 100;
        bool pass = (measured >= lo && measured <= hi);

        display_show_pdo_test(pdo.name, (uint16_t)measured, pass, test_row++);
        WS_YELLOW();
        HAL_Delay(300);
    }

    /* Return to 5V for safe operation */
    select_pdo(fval::PDOSelect::SRC_PDO_5V);
    HAL_Delay(500);

    WS_GREEN();
    HAL_Delay(1500);
}

/* ---- Main ---- */

static bool load_on = false;

int main(void)
{
    System_Init();
    ws2812b_init();
    display_init();

    /* Boot sequence */
    boot_peripheral_check();
    boot_pdo_test();

    /* Switch to dashboard */
    display_clear_content();

    uint32_t last_fast_update = 0;   /* INA238: every 200 ms */
    uint32_t last_slow_update = 0;   /* ADC: every 500 ms */

    int16_t temp_c10 = 250;  /* default 25°C */

    while (1) {
        uint32_t now = HAL_GetTick();

        /* ---- Inputs ---- */

        /* Load switch toggle */
        if (input_load_button_pressed()) {
            load_on = !load_on;
            HAL_GPIO_WritePin(LOAD_SW_PORT, LOAD_SW_PIN,
                              load_on ? GPIO_PIN_SET : GPIO_PIN_RESET);
            HAL_GPIO_WritePin(LED_IND_PORT, LED_IND_PIN,
                              load_on ? GPIO_PIN_SET : GPIO_PIN_RESET);
        }

        /* Encoder — PDO selection (future: menu navigation) */
        int8_t enc = input_get_encoder_delta();
        (void)enc;  /* TODO: use for menu/PDO selection */

        /* Encoder button */
        if (input_encoder_button_pressed()) {
            /* TODO: confirm PDO selection or toggle menu */
        }

        /* ---- Sensor reads ---- */
        uint16_t vbus_mv = 0;
        int16_t  current_ma = 0;
        uint16_t power_mw = 0;

        if (now - last_fast_update >= 200) {
            last_fast_update = now;

            int32_t v = ina238_read_bus_voltage_mv();
            int32_t c = ina238_read_current_ma();
            int32_t p = ina238_read_power_mw();

            vbus_mv    = (v > 0) ? (uint16_t)v : 0;
            current_ma = (int16_t)c;
            power_mw   = (p > 0) ? (uint16_t)p : 0;

            const char *pdo = get_contract_name();

            display_show_dashboard(vbus_mv, current_ma, power_mw,
                                   temp_c10, pdo, load_on);

            /* WS2812B status color */
            if (vbus_mv < 4000) {
                WS_RED();   /* fault: no VBUS */
            } else if (load_on) {
                WS_GREEN(); /* normal operation */
            } else {
                WS_WHITE(); /* standby */
            }
        }

        if (now - last_slow_update >= 500) {
            last_slow_update = now;
            temp_c10 = analog_read_ntc_temp_c10();

            /* Over-temperature warning */
            if (temp_c10 > 600) {  /* >60°C */
                WS_RED();
            }
        }
    }

    return 0;
}
