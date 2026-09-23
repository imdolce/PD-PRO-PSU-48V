/* display.c — Professional UI for ILI9341 320x240 landscape (JetBrains Mono/Consolas, 3x3 Table, Zero Flicker) */
#include "display.h"
#include "system_init.h"
#include "ili9341.h"
#include "ili9341_gfx.h"
#include "fonts.h"
#include "settings.h"
#include "power_monitor.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Static display instance */
static ili9341_t lcd_inst;
static ili9341_t *lcd = &lcd_inst;

/* Modern Dark Theme Color Palette */
#define COLOR_BG          0x0861  /* Deep Space Slate */
#define COLOR_CARD        0x10C3  /* Dark Slate Blue Card */
#define COLOR_CARD_BORDER 0x29A7  /* Subtle Slate Outline */
#define COLOR_HEADER_BG   0x08E4  /* Header Background */
#define COLOR_HEADER_LINE 0x03DF  /* Header Accent Line */

#define COLOR_WHITE       0xFFFF
#define COLOR_MUTED       0x8410  /* Muted silver-gray */
#define COLOR_CYAN        0x07FF  /* Electric Cyan */
#define COLOR_GREEN       0x07E0  /* Neon Emerald */
#define COLOR_AMBER       0xFD20  /* Amber Gold */
#define COLOR_RED         0xF800  /* Signal Red */
#define COLOR_PURPLE      0x981F  /* EPR Violet */
#define COLOR_BLUE_ACCENT 0x2A7E  /* Slate Blue Accent */
#define COLOR_DARK_GRAY   0x2104  /* Dark Button Fill */
#define COLOR_CURSOR      0xFFE0  /* Bright Neon Gold for Focus Cursor */

/* Cached strings and states to enable 100% flicker-free partial updates */
static char cached_vbus[16]    = {0};
static char cached_curr[16]    = {0};
static char cached_pwr[16]     = {0};
static char cached_temp[16]    = {0};
static char cached_vin[16]     = {0};
static char cached_mode[24]    = {0};
static char cached_ah[16]      = {0};
static char cached_wh[16]      = {0};
static char cached_time[16]    = {0};

static bool     cached_load_on       = false;
static uint8_t  cached_focus_idx     = 0xFF;
static uint8_t  cached_contract_code = 0xFF;
static uint8_t  cached_ui_mode       = 0xFF;
static uint8_t  cached_pps_prof      = 0xFF;
static uint8_t  cached_pps_field     = 0xFF;
static bool     cached_pps_edit      = false;
static uint16_t cached_pps_mv        = 0;
static uint16_t cached_pps_ma        = 0;
static uint16_t cached_pps_step      = 0;
static uint8_t  cached_cust_prof     = 0xFF;

/* ---- Graphics Helpers ---- */

static void draw_text(uint16_t x, uint16_t y, const char *str,
                      ili9341_color_t fg, ili9341_color_t bg,
                      const ili9341_font_t *font)
{
    ili9341_text_attr_t attr;
    attr.font     = font;
    attr.fg_color = fg;
    attr.bg_color = bg;
    attr.origin_x = x;
    attr.origin_y = y;
    ili9341_draw_string(lcd, attr, (char *)str);
}

static void draw_card(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                      ili9341_color_t bg, ili9341_color_t border)
{
    ili9341_fill_rect(lcd, bg, x, y, w, h);
    ili9341_draw_rect(lcd, border, x, y, w, h);
}

/* Helper to check if a specific Fixed PDO pill (0..7) is the active contract */
static bool is_fixed_pdo_active(const husb238a_caps_t *caps, uint8_t pdo_idx)
{
    if (!caps) return false;
    if (pdo_idx <= 4) {
        /* Fixed 5V..20V correspond to contract codes 0x01..0x05 */
        return (caps->contract_code == (pdo_idx + 1));
    } else if (pdo_idx <= 7) {
        /* Fixed EPR 28V..48V correspond to contract codes 0x0A..0x0C */
        return (caps->contract_code == (0x0A + (pdo_idx - 5)));
    }
    return false;
}

/* ---- Public API ---- */

void display_init(void)
{
    memset(&lcd_inst, 0, sizeof(lcd_inst));

    lcd_inst.spi_hal           = &hspi1;
    lcd_inst.reset_port        = TFT_RST_PORT;
    lcd_inst.reset_pin         = TFT_RST_PIN;
    lcd_inst.tft_select_port   = TFT_CS_PORT;
    lcd_inst.tft_select_pin    = TFT_CS_PIN;
    lcd_inst.data_command_port = TFT_DC_PORT;
    lcd_inst.data_command_pin  = TFT_DC_PIN;
    lcd_inst.orientation       = isoLandscape;

    lcd_inst.touch_support     = itsNotSupported;
    lcd_inst.screen_size.width  = 320;
    lcd_inst.screen_size.height = 240;

    extern void ili9341_init_static(ili9341_t *lcd);
    ili9341_init_static(lcd);

    ili9341_fill_screen(lcd, COLOR_BG);
}

void display_show_boot_and_i2c_scan(const i2c_scan_result_t *scan,
                                    bool ntc_ok, int16_t ntc_c10,
                                    bool vbus_ok, uint32_t vbus_mv)
{
    ili9341_fill_screen(lcd, COLOR_BG);

    /* Card 1: I2C Bus Scan (Fills y: 6 to 116) */
    draw_card(6, 6, 308, 110, COLOR_CARD, COLOR_CARD_BORDER);
    draw_text(14, 12, "I2C BUS SCAN (PB6/PB7 @ 400kHz)", COLOR_CYAN, COLOR_CARD, &FONT_UI_SMALL);

    char buf[48];
    if (scan->count == 0) {
        draw_text(14, 34, "No I2C devices found on bus!", COLOR_RED, COLOR_CARD, &FONT_UI_SMALL);
    } else {
        for (uint8_t i = 0; i < scan->count && i < 4; i++) {
            uint16_t y = 32 + (i * 18);
            snprintf(buf, sizeof(buf), "[0x%02X] %-20s [ONLINE]",
                     scan->devices[i].addr, scan->devices[i].name);
            draw_text(14, y, buf, COLOR_GREEN, COLOR_CARD, &FONT_UI_SMALL);
        }
    }

    /* Card 2: Hardware Checks (Fills y: 122 to 234) */
    draw_card(6, 122, 308, 112, COLOR_CARD, COLOR_CARD_BORDER);
    draw_text(14, 128, "HARDWARE SENSORS & STATUS", COLOR_CYAN, COLOR_CARD, &FONT_UI_SMALL);

    /* NTC */
    snprintf(buf, sizeof(buf), "NTC Thermistor (PA5): %d.%d C", ntc_c10 / 10, abs(ntc_c10 % 10));
    draw_text(14, 146, buf, ntc_ok ? COLOR_WHITE : COLOR_RED, COLOR_CARD, &FONT_UI_SMALL);
    draw_text(255, 146, ntc_ok ? "[PASS]" : "[FAIL]", ntc_ok ? COLOR_GREEN : COLOR_RED, COLOR_CARD, &FONT_UI_SMALL);

    /* VBUS ADC */
    snprintf(buf, sizeof(buf), "VBUS Sense ADC (PA0): %u.%02u V", (unsigned)(vbus_mv / 1000), (unsigned)((vbus_mv % 1000) / 10));
    draw_text(14, 164, buf, vbus_ok ? COLOR_WHITE : COLOR_RED, COLOR_CARD, &FONT_UI_SMALL);
    draw_text(255, 164, vbus_ok ? "[PASS]" : "[FAIL]", vbus_ok ? COLOR_GREEN : COLOR_RED, COLOR_CARD, &FONT_UI_SMALL);

    /* Display & Status */
    draw_text(14, 182, "ILI9341 & WS2812B (PB8): Active", COLOR_WHITE, COLOR_CARD, &FONT_UI_SMALL);
    draw_text(255, 182, "[READY]", COLOR_GREEN, COLOR_CARD, &FONT_UI_SMALL);

    /* Status footer */
    draw_text(14, 208, "Press LOAD switch (PA15) to toggle power", COLOR_MUTED, COLOR_CARD, &FONT_UI_SMALL);
}

void display_show_capabilities(const husb238a_caps_t *caps)
{
    ili9341_fill_screen(lcd, COLOR_BG);

    /* Card 1: Fixed PDOs (Fills y: 6 to 112) */
    draw_card(6, 6, 308, 106, COLOR_CARD, COLOR_CARD_BORDER);
    draw_text(14, 12, "SOURCE FIXED PDO CAPABILITIES", COLOR_CYAN, COLOR_CARD, &FONT_UI_SMALL);

    char buf[48];
    uint8_t row = 0;
    for (uint8_t i = 0; i < HUSB_FIXED_COUNT; i++) {
        if (caps->fixed_pdos[i].detected) {
            uint16_t x = (row % 2 == 0) ? 14 : 165;
            uint16_t y = 30 + ((row / 2) * 18);

            snprintf(buf, sizeof(buf), "%2uV @ %u.%uA %s",
                     caps->fixed_pdos[i].voltage_mv / 1000,
                     caps->fixed_pdos[i].current_ma / 1000,
                     (caps->fixed_pdos[i].current_ma % 1000) / 100,
                     caps->fixed_pdos[i].is_epr ? "(EPR)" : "");

            draw_text(x, y, buf, caps->fixed_pdos[i].is_epr ? COLOR_PURPLE : COLOR_WHITE,
                      COLOR_CARD, &FONT_UI_SMALL);
            row++;
        }
    }
    if (row == 0) {
        draw_text(14, 32, "Default 5V Type-C Power Source", COLOR_AMBER, COLOR_CARD, &FONT_UI_SMALL);
    }

    /* Card 2: PPS & AVS Capabilities (Fills y: 118 to 234) */
    draw_card(6, 118, 308, 116, COLOR_CARD, COLOR_CARD_BORDER);
    draw_text(14, 124, "PPS & AVS CAPABILITIES", COLOR_CYAN, COLOR_CARD, &FONT_UI_SMALL);

    uint8_t pps_row = 0;
    for (uint8_t p = 0; p < 3; p++) {
        if (caps->pps_pdos[p].detected) {
            uint16_t y = 142 + (pps_row * 18);
            snprintf(buf, sizeof(buf), "PPS%u: %u.%u-%2u.%uV (Max %u.%uA)",
                     p + 1,
                     caps->pps_pdos[p].min_mv / 1000, (caps->pps_pdos[p].min_mv % 1000) / 100,
                     caps->pps_pdos[p].max_mv / 1000, (caps->pps_pdos[p].max_mv % 1000) / 100,
                     caps->pps_pdos[p].max_current_ma / 1000, (caps->pps_pdos[p].max_current_ma % 1000) / 100);
            draw_text(14, y, buf, COLOR_AMBER, COLOR_CARD, &FONT_UI_SMALL);
            pps_row++;
        }
    }
    if (caps->avs_pdo.detected) {
        uint16_t y = 142 + (pps_row * 18);
        snprintf(buf, sizeof(buf), "AVS:  %u.%u-%2u.%uV (Max %uW)",
                 caps->avs_pdo.min_mv / 1000, (caps->avs_pdo.min_mv % 1000) / 100,
                 caps->avs_pdo.max_mv / 1000, (caps->avs_pdo.max_mv % 1000) / 100,
                 caps->avs_pdo.max_pdp_w);
        draw_text(14, y, buf, COLOR_PURPLE, COLOR_CARD, &FONT_UI_SMALL);
        pps_row++;
    }
    if (caps->epr_avs_pdo.detected) {
        uint16_t y = 142 + (pps_row * 18);
        snprintf(buf, sizeof(buf), "EPR AVS: %u-%uV (Max %uW)",
                 caps->epr_avs_pdo.min_mv / 1000,
                 caps->epr_avs_pdo.max_mv / 1000,
                 caps->epr_avs_pdo.max_pdp_w);
        draw_text(14, y, buf, COLOR_PURPLE, COLOR_CARD, &FONT_UI_SMALL);
        pps_row++;
    }
    if (pps_row == 0) {
        draw_text(14, 142, "No PPS / Programmable modes advertised", COLOR_MUTED, COLOR_CARD, &FONT_UI_SMALL);
    }
}

void display_show_pdo_cycle_step(const char *name, uint16_t expected_mv,
                                 uint16_t measured_mv, bool pass, uint8_t index, uint8_t total)
{
    (void)total;
    uint16_t y = 30 + (index * 18);
    char buf[48];

    snprintf(buf, sizeof(buf), "%-10s Exp:%2uV  Meas:%2u.%02uV",
             name, expected_mv / 1000,
             measured_mv / 1000, (measured_mv % 1000) / 10);
    draw_text(14, y, buf, pass ? COLOR_WHITE : COLOR_RED, COLOR_CARD, &FONT_UI_SMALL);
    draw_text(255, y, pass ? "[PASS]" : "[FAIL]", pass ? COLOR_GREEN : COLOR_RED, COLOR_CARD, &FONT_UI_SMALL);
}

/* ---- Live Dashboard: 3x3 PDO/PPS Matrix + Detailed Right Info Panel ---- */

static void render_capability_tray(const husb238a_caps_t *caps, uint8_t focus_idx,
                                   uint8_t ui_mode, uint8_t pps_profile_idx,
                                   uint8_t pps_field_idx, bool pps_field_editing,
                                   uint16_t pps_target_mv, uint16_t pps_target_ma,
                                   uint16_t pps_step_mv, uint8_t custom_prof_idx)
{
    static const char *pill_labels[9] = {
        "5V", "9V", "12V",
        "15V", "20V", "28V",
        "36V", "48V", "PPS"
    };

    /* 1. Draw Mode Badge in top right of bottom card (x: 174, y: 153) */
    ili9341_fill_rect(lcd, COLOR_CARD, 174, 151, 136, 14);
    if (ui_mode == 3) { /* Custom Profile Select */
        draw_text(176, 153, "[ CUST SELECT ]", COLOR_CYAN, COLOR_CARD, &FONT_UI_SMALL);
    } else if (ui_mode == 2) { /* PPS Submenu */
        if (pps_field_editing) {
            draw_text(180, 153, "[ PPS EDIT ]", COLOR_AMBER, COLOR_CARD, &FONT_UI_SMALL);
        } else {
            draw_text(180, 153, "[ PPS TUNE ]", COLOR_CYAN, COLOR_CARD, &FONT_UI_SMALL);
        }
    } else if (ui_mode == 1) { /* PPS Profile Select */
        draw_text(180, 153, "[ PPS SELECT ]", COLOR_CYAN, COLOR_CARD, &FONT_UI_SMALL);
    } else { /* Browse */
        draw_text(180, 153, " [ BROWSE ] ", COLOR_MUTED, COLOR_CARD, &FONT_UI_SMALL);
    }

    /* 2. Draw 3x3 Matrix on the left (x: 8..124, y: 165..215) */
    for (uint8_t i = 0; i < 9; i++) {
        uint8_t row = i / 3;
        uint8_t col = i % 3;

        uint16_t pill_x = 8 + (col * 40);
        uint16_t pill_y = 165 + (row * 17);
        uint16_t pill_w = 36;
        uint16_t pill_h = 15;

        bool is_pps = (i == 8);
        bool detected = false;
        bool active = false;
        bool focused = (ui_mode == 1 || ui_mode == 2) ? is_pps : (i == focus_idx && ui_mode == 0);

        if (!is_pps) {
            detected = caps ? caps->fixed_pdos[i].detected : false;
            active   = is_fixed_pdo_active(caps, i);
        } else {
            detected = caps ? (caps->pps_count > 0) : false;
            active   = caps && (caps->contract_code >= 0x06 && caps->contract_code <= 0x08);
        }

        ili9341_color_t pill_bg = active ? (is_pps ? COLOR_AMBER : COLOR_CYAN) : (detected ? (is_pps ? 0x2984 : 0x1945) : COLOR_BG);
        ili9341_color_t pill_fg = active ? COLOR_BG : (detected ? (is_pps ? COLOR_AMBER : COLOR_WHITE) : 0x4208);
        ili9341_color_t pill_border = focused ? COLOR_CURSOR : (active ? (is_pps ? COLOR_AMBER : COLOR_CYAN) : (detected ? COLOR_CARD_BORDER : 0x2104));

        ili9341_fill_rect(lcd, pill_bg, pill_x, pill_y, pill_w, pill_h);
        ili9341_draw_rect(lcd, pill_border, pill_x, pill_y, pill_w, pill_h);
        if (focused) {
            /* 2-pixel inner cursor highlight cleanly within pill */
            ili9341_draw_rect(lcd, COLOR_CURSOR, pill_x + 1, pill_y + 1, pill_w - 2, pill_h - 2);
        }

        /* Dynamically and accurately center the label */
        uint16_t str_len = (uint16_t)strlen(pill_labels[i]);
        uint16_t str_w   = str_len * FONT_UI_SMALL.width;
        uint16_t tx      = pill_x + (pill_w > str_w ? (pill_w - str_w) / 2 : 0);
        uint16_t ty      = pill_y + 3;

        draw_text(tx, ty, pill_labels[i], pill_fg, pill_bg, &FONT_UI_SMALL);
    }

    /* 2b. Draw 10th Pill: Custom Profile (Row 3: x: 8, y: 217, w: 116, h: 16) */
    {
        uint16_t pill_x = 8;
        uint16_t pill_y = 217;
        uint16_t pill_w = 116;
        uint16_t pill_h = 16;

        bool focused = (ui_mode == 3) || (ui_mode == 0 && focus_idx == 9);
        bool active  = (ui_mode == 3);

        ili9341_color_t pill_bg = active ? COLOR_AMBER : 0x1945;
        ili9341_color_t pill_fg = active ? COLOR_BG : COLOR_WHITE;
        ili9341_color_t pill_border = focused ? COLOR_CURSOR : (active ? COLOR_AMBER : COLOR_CARD_BORDER);

        ili9341_fill_rect(lcd, pill_bg, pill_x, pill_y, pill_w, pill_h);
        ili9341_draw_rect(lcd, pill_border, pill_x, pill_y, pill_w, pill_h);
        if (focused) {
            ili9341_draw_rect(lcd, COLOR_CURSOR, pill_x + 1, pill_y + 1, pill_w - 2, pill_h - 2);
        }

        const char *cp_label = "CUSTOM PROFILE";
        uint16_t str_w = (uint16_t)strlen(cp_label) * FONT_UI_SMALL.width;
        uint16_t tx = pill_x + (pill_w > str_w ? (pill_w - str_w) / 2 : 0);
        uint16_t ty = pill_y + 3;
        draw_text(tx, ty, cp_label, pill_fg, pill_bg, &FONT_UI_SMALL);
    }

    /* 3. Partial Update: Clear Right Side Description Box (x: 132, y: 166, w: 180, h: 68) */
    uint16_t desc_x = 134;
    ili9341_fill_rect(lcd, COLOR_CARD, 132, 166, 180, 68);

    char buf[48];

    if (ui_mode == 3) {
        /* ---- Custom Profile Selection Menu ---- */
        draw_text(desc_x, 168, "[ CHOOSE PROFILE ]", COLOR_CYAN, COLOR_CARD, &FONT_UI_SMALL);

        uint8_t start_p = (custom_prof_idx > 1) ? (custom_prof_idx - 1) : 0;
        if (start_p > 7) start_p = 7;
        for (uint8_t p = 0; p < 3; p++) {
            uint8_t idx = start_p + p;
            bool is_cur = (idx == custom_prof_idx);
            snprintf(buf, sizeof(buf), "%c P%02u:%2u.%02uV %u.%02uA",
                     is_cur ? '>' : ' ',
                     idx + 1,
                     g_settings.profiles[idx].voltage_mv / 1000,
                     (g_settings.profiles[idx].voltage_mv % 1000) / 10,
                     g_settings.profiles[idx].current_ma / 1000,
                     (g_settings.profiles[idx].current_ma % 1000) / 10);
            draw_text(desc_x, 184 + (p * 15), buf, is_cur ? COLOR_AMBER : COLOR_WHITE, COLOR_CARD, &FONT_UI_SMALL);
        }
        draw_text(desc_x, 218, "<Knob:Sel | Click:Load>", COLOR_MUTED, COLOR_CARD, &FONT_UI_SMALL);
    } else if (ui_mode == 1) {
        /* ---- PPS Profile Selection Menu ---- */
        draw_text(desc_x, 168, "[ SELECT PPS OPTION ]", COLOR_CYAN, COLOR_CARD, &FONT_UI_SMALL);

        if (caps && caps->pps_count > 0) {
            for (uint8_t p = 0; p < caps->pps_count && p < 3; p++) {
                uint16_t y = 184 + (p * 16);
                bool is_cursor = (p == pps_profile_idx);
                bool is_active = (caps->contract_code == (HUSB_SEL_PPS1 + p));

                snprintf(buf, sizeof(buf), "%c P%u:%u.%u-%2u.%uV %uA%s",
                         is_cursor ? '>' : ' ',
                         p + 1,
                         caps->pps_pdos[p].min_mv / 1000, (caps->pps_pdos[p].min_mv % 1000) / 100,
                         caps->pps_pdos[p].max_mv / 1000, (caps->pps_pdos[p].max_mv % 1000) / 100,
                         caps->pps_pdos[p].max_current_ma / 1000,
                         is_active ? " *" : "");

                ili9341_color_t color = is_cursor ? COLOR_AMBER : (is_active ? COLOR_GREEN : COLOR_WHITE);
                draw_text(desc_x, y, buf, color, COLOR_CARD, &FONT_UI_SMALL);
            }
        }
        draw_text(desc_x, 218, "<Knob:Sel | Click:Pick>", COLOR_WHITE, COLOR_CARD, &FONT_UI_SMALL);
    } else if (ui_mode == 2) {
        /* ---- Inside PPS Fine-Tune Submenu ---- */

        /* Row 1: Voltage */
        if (pps_field_idx == 0) {
            if (pps_field_editing) {
                snprintf(buf, sizeof(buf), "> Volt: [%2u.%02uV] *", pps_target_mv / 1000, (pps_target_mv % 1000) / 10);
                draw_text(desc_x, 168, buf, COLOR_AMBER, COLOR_CARD, &FONT_UI_SMALL);
            } else {
                snprintf(buf, sizeof(buf), "> Volt:  %2u.%02u V (P%u)", pps_target_mv / 1000, (pps_target_mv % 1000) / 10, pps_profile_idx + 1);
                draw_text(desc_x, 168, buf, COLOR_CYAN, COLOR_CARD, &FONT_UI_SMALL);
            }
        } else {
            snprintf(buf, sizeof(buf), "  Volt:  %2u.%02u V (P%u)", pps_target_mv / 1000, (pps_target_mv % 1000) / 10, pps_profile_idx + 1);
            draw_text(desc_x, 168, buf, COLOR_MUTED, COLOR_CARD, &FONT_UI_SMALL);
        }

        /* Row 2: Current */
        if (pps_field_idx == 1) {
            if (pps_field_editing) {
                snprintf(buf, sizeof(buf), "> Curr: [%u.%02uA] *", pps_target_ma / 1000, (pps_target_ma % 1000) / 10);
                draw_text(desc_x, 184, buf, COLOR_AMBER, COLOR_CARD, &FONT_UI_SMALL);
            } else {
                snprintf(buf, sizeof(buf), "> Curr:   %u.%02u A", pps_target_ma / 1000, (pps_target_ma % 1000) / 10);
                draw_text(desc_x, 184, buf, COLOR_CYAN, COLOR_CARD, &FONT_UI_SMALL);
            }
        } else {
            snprintf(buf, sizeof(buf), "  Curr:   %u.%02u A", pps_target_ma / 1000, (pps_target_ma % 1000) / 10);
            draw_text(desc_x, 184, buf, COLOR_MUTED, COLOR_CARD, &FONT_UI_SMALL);
        }

        /* Row 3: mV Step */
        if (pps_field_idx == 2) {
            if (pps_field_editing) {
                snprintf(buf, sizeof(buf), "> Step: [%4umV] *", pps_step_mv);
                draw_text(desc_x, 200, buf, COLOR_AMBER, COLOR_CARD, &FONT_UI_SMALL);
            } else {
                snprintf(buf, sizeof(buf), "> Step:   %4u mV", pps_step_mv);
                draw_text(desc_x, 200, buf, COLOR_CYAN, COLOR_CARD, &FONT_UI_SMALL);
            }
        } else {
            snprintf(buf, sizeof(buf), "  Step:   %4u mV", pps_step_mv);
            draw_text(desc_x, 200, buf, COLOR_MUTED, COLOR_CARD, &FONT_UI_SMALL);
        }

        /* Row 4: Action Hint */
        if (pps_field_editing) {
            draw_text(desc_x, 218, "<Knob:Tune | Click:OK>", COLOR_AMBER, COLOR_CARD, &FONT_UI_SMALL);
        } else {
            draw_text(desc_x, 218, "<Click:Edit|Dbl:Exit>", COLOR_WHITE, COLOR_CARD, &FONT_UI_SMALL);
        }
    } else if (focus_idx == 9) {
        /* ---- Custom Profile Option Focused in Browse Mode ---- */
        draw_text(desc_x, 168, "[ CUSTOM PROFILE ]", COLOR_CYAN, COLOR_CARD, &FONT_UI_SMALL);

        snprintf(buf, sizeof(buf), "Preset: P%02u", custom_prof_idx + 1);
        draw_text(desc_x, 184, buf, COLOR_WHITE, COLOR_CARD, &FONT_UI_SMALL);

        snprintf(buf, sizeof(buf), "Config: %2u.%02uV %u.%02uA",
                 g_settings.profiles[custom_prof_idx].voltage_mv / 1000,
                 (g_settings.profiles[custom_prof_idx].voltage_mv % 1000) / 10,
                 g_settings.profiles[custom_prof_idx].current_ma / 1000,
                 (g_settings.profiles[custom_prof_idx].current_ma % 1000) / 10);
        draw_text(desc_x, 200, buf, COLOR_AMBER, COLOR_CARD, &FONT_UI_SMALL);

        draw_text(desc_x, 218, "> Click to Choose", COLOR_GREEN, COLOR_CARD, &FONT_UI_SMALL);
    } else if (focus_idx == 8) {
        /* ---- PPS Option Focused in Browse Mode ---- */
        if (caps && caps->pps_count > 0) {
            draw_text(desc_x, 168, "[ PPS PROGRAMMABLE ]", COLOR_AMBER, COLOR_CARD, &FONT_UI_SMALL);

            snprintf(buf, sizeof(buf), "Options: %u Detected", caps->pps_count);
            draw_text(desc_x, 184, buf, COLOR_WHITE, COLOR_CARD, &FONT_UI_SMALL);

            uint8_t cur_p = (caps->contract_code >= 0x06 && caps->contract_code <= 0x08) ?
                            (caps->contract_code - 0x06) : pps_profile_idx;
            if (cur_p >= caps->pps_count) cur_p = 0;
            snprintf(buf, sizeof(buf), "Active: P%u (%u-%uV)",
                     cur_p + 1,
                     caps->pps_pdos[cur_p].min_mv / 1000,
                     caps->pps_pdos[cur_p].max_mv / 1000);
            draw_text(desc_x, 200, buf, COLOR_CYAN, COLOR_CARD, &FONT_UI_SMALL);

            draw_text(desc_x, 218, "> Click to Choose PPS", COLOR_GREEN, COLOR_CARD, &FONT_UI_SMALL);
        } else {
            draw_text(desc_x, 168, "[ PPS NOT DETECTED ]", COLOR_MUTED, COLOR_CARD, &FONT_UI_SMALL);
            draw_text(desc_x, 184, "Source does not", COLOR_MUTED, COLOR_CARD, &FONT_UI_SMALL);
            draw_text(desc_x, 200, "advertise PPS mode", COLOR_MUTED, COLOR_CARD, &FONT_UI_SMALL);
            draw_text(desc_x, 218, "-- Not Available --", COLOR_MUTED, COLOR_CARD, &FONT_UI_SMALL);
        }
    } else {
        /* ---- Fixed PDO Option Selected (0..7) ---- */
        if (caps && caps->fixed_pdos[focus_idx].detected) {
            /* Row 1: Title */
            snprintf(buf, sizeof(buf), "[ %s FIXED (%s) ]",
                     pill_labels[focus_idx],
                     caps->fixed_pdos[focus_idx].is_epr ? "EPR" : "SPR");
            draw_text(desc_x, 168, buf, caps->fixed_pdos[focus_idx].is_epr ? COLOR_PURPLE : COLOR_CYAN, COLOR_CARD, &FONT_UI_SMALL);

            /* Row 2: Max Current */
            snprintf(buf, sizeof(buf), "Max Curr:  %u.%02u A",
                     caps->fixed_pdos[focus_idx].current_ma / 1000,
                     (caps->fixed_pdos[focus_idx].current_ma % 1000) / 10);
            draw_text(desc_x, 184, buf, COLOR_WHITE, COLOR_CARD, &FONT_UI_SMALL);

            /* Row 3: Max Power */
            uint32_t pwr_w10 = ((uint32_t)caps->fixed_pdos[focus_idx].voltage_mv * caps->fixed_pdos[focus_idx].current_ma) / 100000UL;
            snprintf(buf, sizeof(buf), "Max Power: %u.%u W", (unsigned)(pwr_w10 / 10), (unsigned)(pwr_w10 % 10));
            draw_text(desc_x, 200, buf, COLOR_AMBER, COLOR_CARD, &FONT_UI_SMALL);

            /* Row 4: Action Hint */
            if (is_fixed_pdo_active(caps, focus_idx)) {
                draw_text(desc_x, 218, "* ACTIVE CONTRACT *", COLOR_GREEN, COLOR_CARD, &FONT_UI_SMALL);
            } else {
                draw_text(desc_x, 218, "> Press knob to set", COLOR_WHITE, COLOR_CARD, &FONT_UI_SMALL);
            }
        } else {
            /* Not advertised by connected source */
            snprintf(buf, sizeof(buf), "[ %s NOT DETECTED ]", pill_labels[focus_idx]);
            draw_text(desc_x, 168, buf, COLOR_MUTED, COLOR_CARD, &FONT_UI_SMALL);

            draw_text(desc_x, 184, "Source does not", COLOR_MUTED, COLOR_CARD, &FONT_UI_SMALL);
            draw_text(desc_x, 200, "advertise this PDO", COLOR_MUTED, COLOR_CARD, &FONT_UI_SMALL);
            draw_text(desc_x, 218, "-- Not Available --", COLOR_MUTED, COLOR_CARD, &FONT_UI_SMALL);
        }
    }
}

void display_init_dashboard(const husb238a_caps_t *caps, uint8_t focus_idx)
{
    ili9341_fill_screen(lcd, COLOR_BG);

    /* Left Card: Primary Output (y: 4 to 144) */
    draw_card(4, 4, 190, 140, COLOR_CARD, COLOR_CARD_BORDER);
    draw_text(12, 10, "VBUS OUTPUT", COLOR_CYAN, COLOR_CARD, &FONT_UI_SMALL);

    /* Right Card: Monitor & Status (y: 4 to 144) */
    draw_card(198, 4, 118, 140, COLOR_CARD, COLOR_CARD_BORDER);
    draw_text(206, 10, "SYSTEM", COLOR_CYAN, COLOR_CARD, &FONT_UI_SMALL);

    /* Bottom Card: PDO Capabilities (y: 148 to 236) — Drawn ONCE statically */
    draw_card(4, 148, 312, 88, COLOR_CARD, COLOR_CARD_BORDER);
    draw_text(10, 153, "PDO SELECT", COLOR_CYAN, COLOR_CARD, &FONT_UI_SMALL);
    ili9341_fill_rect(lcd, COLOR_CARD_BORDER, 128, 152, 1, 80);
    draw_text(134, 153, "MODE:", COLOR_CYAN, COLOR_CARD, &FONT_UI_SMALL);

    /* Clear all cached string buffers */
    memset(cached_vbus, 0, sizeof(cached_vbus));
    memset(cached_curr, 0, sizeof(cached_curr));
    memset(cached_pwr, 0, sizeof(cached_pwr));
    memset(cached_temp, 0, sizeof(cached_temp));
    memset(cached_vin, 0, sizeof(cached_vin));
    memset(cached_mode, 0, sizeof(cached_mode));
    memset(cached_ah, 0, sizeof(cached_ah));
    memset(cached_wh, 0, sizeof(cached_wh));
    memset(cached_time, 0, sizeof(cached_time));

    cached_load_on       = false;
    cached_focus_idx     = 0xFF;
    cached_contract_code = 0xFF;
    cached_ui_mode       = 0xFF;
    cached_pps_prof      = 0xFF;
    cached_pps_field     = 0xFF;
    cached_pps_edit      = false;
    cached_pps_mv        = 0;
    cached_pps_ma        = 0;
    cached_pps_step      = 0;
    cached_cust_prof     = 0xFF;

    /* Render initial capability tray in Browse mode (ui_mode = 0, pps_profile_idx = 0) */
    render_capability_tray(caps, focus_idx, 0, 0, 0, false, 5000, 3000, 100, 0);
}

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
                              uint16_t pps_step_mv,
                              uint32_t ah_mah,
                              uint32_t wh_mwh,
                              uint32_t time_sec,
                              uint8_t custom_prof_idx)
{
    char buf[64];

    /* ---- 1. VBUS Voltage Readout (Large 16x26) ---- */
    snprintf(buf, sizeof(buf), "%2u.%03u", (unsigned)(vbus_mv / 1000), (unsigned)(vbus_mv % 1000));
    if (strcmp(buf, cached_vbus) != 0) {
        strcpy(cached_vbus, buf);
        draw_text(12, 24, buf, COLOR_WHITE, COLOR_CARD, &FONT_UI_LARGE);
        draw_text(164, 30, "V", COLOR_CYAN, COLOR_CARD, &FONT_UI_MEDIUM);
    }

    /* ---- 2. Current Readout ---- */
    if (current_ma < 0) current_ma = 0;
    snprintf(buf, sizeof(buf), "I:  %u.%03u A  ", (unsigned)(current_ma / 1000), (unsigned)(current_ma % 1000));
    if (strcmp(buf, cached_curr) != 0) {
        strcpy(cached_curr, buf);
        draw_text(12, 52, buf, COLOR_CYAN, COLOR_CARD, &FONT_UI_MEDIUM);
    }

    /* ---- 3. Power Readout (Always in Watts with 2 decimal places) ---- */
    snprintf(buf, sizeof(buf), "P: %3u.%02u W  ", (unsigned)(power_mw / 1000), (unsigned)((power_mw % 1000) / 10));
    if (strcmp(buf, cached_pwr) != 0) {
        strcpy(cached_pwr, buf);
        draw_text(12, 72, buf, COLOR_AMBER, COLOR_CARD, &FONT_UI_MEDIUM);
    }

    /* ---- 4. Capacity (Ampere-hours) ---- */
    snprintf(buf, sizeof(buf), "Ah:  %2u.%03u Ah", (unsigned)(ah_mah / 1000), (unsigned)(ah_mah % 1000));
    if (strcmp(buf, cached_ah) != 0) {
        strcpy(cached_ah, buf);
        draw_text(12, 94, buf, COLOR_WHITE, COLOR_CARD, &FONT_UI_SMALL);
    }

    /* ---- 5. Energy (Watt-hours) ---- */
    snprintf(buf, sizeof(buf), "Wh:  %2u.%02u Wh ", (unsigned)(wh_mwh / 1000), (unsigned)((wh_mwh % 1000) / 10));
    if (strcmp(buf, cached_wh) != 0) {
        strcpy(cached_wh, buf);
        draw_text(12, 108, buf, COLOR_WHITE, COLOR_CARD, &FONT_UI_SMALL);
    }

    /* ---- 6. Run Time (hh:mm:ss) ---- */
    uint32_t hh = time_sec / 3600;
    uint32_t mm = (time_sec % 3600) / 60;
    uint32_t ss = time_sec % 60;
    snprintf(buf, sizeof(buf), "T:   %02u:%02u:%02u ", (unsigned)hh, (unsigned)mm, (unsigned)ss);
    if (strcmp(buf, cached_time) != 0) {
        strcpy(cached_time, buf);
        draw_text(12, 122, buf, COLOR_MUTED, COLOR_CARD, &FONT_UI_SMALL);
    }

    /* ---- 7. Right Panel: Contract Mode, Thermals & VIN Sense ---- */
    if (caps) {
        snprintf(buf, sizeof(buf), "%-14s", caps->contract_name);
        if (strcmp(buf, cached_mode) != 0) {
            strcpy(cached_mode, buf);
            draw_text(206, 26, buf, COLOR_AMBER, COLOR_CARD, &FONT_UI_SMALL);
        }
    }

    snprintf(buf, sizeof(buf), "T: %2d.%d C ", temp_c10 / 10, abs(temp_c10 % 10));
    if (strcmp(buf, cached_temp) != 0) {
        strcpy(cached_temp, buf);
        ili9341_color_t tc = (temp_c10 > 550) ? COLOR_RED : (temp_c10 > 420) ? COLOR_AMBER : COLOR_GREEN;
        draw_text(206, 44, buf, tc, COLOR_CARD, &FONT_UI_SMALL);
    }

    /* 2 decimal places for VIN voltage reading */
    snprintf(buf, sizeof(buf), "VIN:%2u.%02uV", (unsigned)(adc_vbus_mv / 1000), (unsigned)((adc_vbus_mv % 1000) / 10));
    if (strcmp(buf, cached_vin) != 0) {
        strcpy(cached_vin, buf);
        draw_text(206, 62, buf, COLOR_MUTED, COLOR_CARD, &FONT_UI_SMALL);
    }

    /* ---- 8. Load Switch Badge (Bold, centered, high contrast "ON" / "OFF") ---- */
    if (load_on != cached_load_on || cached_contract_code == 0xFF) {
        cached_load_on = load_on;
        if (load_on) {
            ili9341_fill_rect(lcd, COLOR_GREEN, 204, 86, 106, 48);
            ili9341_draw_rect(lcd, COLOR_GREEN, 204, 86, 106, 48);
            /* Center "ON" (2 chars in Large font = 32px) */
            uint16_t on_x = 204 + (106 - (2 * FONT_UI_LARGE.width)) / 2;
            uint16_t on_y = 86 + (48 - FONT_UI_LARGE.height) / 2;
            draw_text(on_x, on_y, "ON", COLOR_BG, COLOR_GREEN, &FONT_UI_LARGE);
        } else {
            ili9341_fill_rect(lcd, COLOR_DARK_GRAY, 204, 86, 106, 48);
            ili9341_draw_rect(lcd, COLOR_CARD_BORDER, 204, 86, 106, 48);
            /* Center "OFF" (3 chars in Large font = 48px) */
            uint16_t off_x = 204 + (106 - (3 * FONT_UI_LARGE.width)) / 2;
            uint16_t off_y = 86 + (48 - FONT_UI_LARGE.height) / 2;
            draw_text(off_x, off_y, "OFF", COLOR_WHITE, COLOR_DARK_GRAY, &FONT_UI_LARGE);
        }
    }

    /* ---- 9. Capabilities & Selection Tray (Only redraws when state changes) ---- */
    uint8_t current_contract = caps ? caps->contract_code : 0;
    if (focus_idx != cached_focus_idx ||
        current_contract != cached_contract_code ||
        ui_mode != cached_ui_mode ||
        pps_profile_idx != cached_pps_prof ||
        pps_field_idx != cached_pps_field ||
        pps_field_editing != cached_pps_edit ||
        (ui_mode == 2 && pps_target_mv != cached_pps_mv) ||
        (ui_mode == 2 && pps_target_ma != cached_pps_ma) ||
        (ui_mode == 2 && pps_step_mv != cached_pps_step) ||
        (ui_mode == 3 && custom_prof_idx != cached_cust_prof))
    {
        cached_focus_idx     = focus_idx;
        cached_contract_code = current_contract;
        cached_ui_mode       = ui_mode;
        cached_pps_prof      = pps_profile_idx;
        cached_pps_field     = pps_field_idx;
        cached_pps_edit      = pps_field_editing;
        cached_pps_mv        = pps_target_mv;
        cached_pps_ma        = pps_target_ma;
        cached_pps_step      = pps_step_mv;
        cached_cust_prof     = custom_prof_idx;

        render_capability_tray(caps, focus_idx, ui_mode, pps_profile_idx,
                               pps_field_idx, pps_field_editing,
                               pps_target_mv, pps_target_ma, pps_step_mv, custom_prof_idx);
    }
}

/* ---- Main Settings Categories Menu ---- */

static void render_settings_main_row(uint8_t row_idx, bool is_sel)
{
    static const char *labels[SETTINGS_MAIN_COUNT] = {
        "Power",
        "Display, lighting & sounds",
        "Power profiles",
        "Additional info",
        "[ SAVE & EXIT ]"
    };
    if (row_idx >= SETTINGS_MAIN_COUNT) return;

    uint16_t y = 46 + (row_idx * 28);
    if (row_idx == SETTING_MAIN_EXIT) y = 186;

    char buf[48];
    ili9341_color_t color;

    if (row_idx == SETTING_MAIN_EXIT) {
        snprintf(buf, sizeof(buf), "%c [ SAVE & EXIT ]", is_sel ? '>' : ' ');
        color = is_sel ? COLOR_GREEN : COLOR_MUTED;
    } else {
        snprintf(buf, sizeof(buf), "%c %-28s >", is_sel ? '>' : ' ', labels[row_idx]);
        color = is_sel ? COLOR_CYAN : COLOR_WHITE;
    }

    ili9341_fill_rect(lcd, COLOR_CARD, 12, y, 296, 16);
    draw_text(14, y + 2, buf, color, COLOR_CARD, &FONT_UI_SMALL);
}

void display_init_settings(void)
{
    ili9341_fill_screen(lcd, COLOR_BG);

    /* Top Header Card (y: 4 to 32) */
    draw_card(4, 4, 312, 28, COLOR_CARD, COLOR_CARD_BORDER);
    draw_text(14, 9, "Settings", COLOR_CYAN, COLOR_CARD, &FONT_UI_MEDIUM);

    /* Active Power Monitor Chip indicator in header */
    char chip_buf[24];
    snprintf(chip_buf, sizeof(chip_buf), "[%s]", PWR_MON_CHIP_LABEL);
    draw_text(224, 13, chip_buf, COLOR_AMBER, COLOR_CARD, &FONT_UI_SMALL);

    /* Main Settings Container Card (y: 34 to 236) */
    draw_card(4, 34, 312, 202, COLOR_CARD, COLOR_CARD_BORDER);

    /* Bottom footer hints */
    draw_text(16, 220, "<Knob: Navigate | Click: Enter Category>", COLOR_MUTED, COLOR_CARD, &FONT_UI_SMALL);

    /* Draw all rows initially */
    for (uint8_t i = 0; i < SETTINGS_MAIN_COUNT; i++) {
        render_settings_main_row(i, i == 0);
    }
}

void display_update_settings(uint8_t cursor, uint8_t prev_cursor)
{
    if (cursor != prev_cursor) {
        render_settings_main_row(prev_cursor, false);
        render_settings_main_row(cursor, true);
    } else {
        render_settings_main_row(cursor, true);
    }
}

/* ---- Submenu: Power Settings ---- */

static void render_settings_power_row(uint8_t row_idx, bool is_sel, bool editing)
{
    if (row_idx >= SETTING_PWR_COUNT) return;

    uint16_t y = 42 + (row_idx * 26);
    if (row_idx == SETTING_PWR_BACK) y = 186;

    char buf[48];
    ili9341_color_t color = is_sel ? (editing ? COLOR_AMBER : COLOR_CYAN) : COLOR_WHITE;

    switch (row_idx) {
        case SETTING_PWR_OTP:
            if (is_sel && editing) {
                snprintf(buf, sizeof(buf), "> OTP Temp Limit:    [%2d C] *", g_settings.otp_threshold_c);
            } else {
                snprintf(buf, sizeof(buf), "%c OTP Temp Limit:     %2d C", is_sel ? '>' : ' ', g_settings.otp_threshold_c);
            }
            break;

        case SETTING_PWR_OCP:
            if (is_sel && editing) {
                snprintf(buf, sizeof(buf), "> OCP Protect Limit: [%u.%02u A] *",
                         g_settings.ocp_limit_ma / 1000, (g_settings.ocp_limit_ma % 1000) / 10);
            } else {
                snprintf(buf, sizeof(buf), "%c OCP Protect Limit:  %u.%02u A", is_sel ? '>' : ' ',
                         g_settings.ocp_limit_ma / 1000, (g_settings.ocp_limit_ma % 1000) / 10);
            }
            break;

        case SETTING_PWR_OCP_WARN:
            if (is_sel && editing) {
                snprintf(buf, sizeof(buf), "> OCP Warning Limit: [%2u %%] of OCP *", g_settings.ocp_warn_pct);
            } else {
                snprintf(buf, sizeof(buf), "%c OCP Warning Limit:  %2u %% of OCP", is_sel ? '>' : ' ', g_settings.ocp_warn_pct);
            }
            break;

        case SETTING_PWR_VBUS_TRIM: {
            int16_t trim = g_settings.vbus_trim_mv;
            char sign = (trim < 0) ? '-' : '+';
            uint16_t abs_trim = (trim < 0) ? -trim : trim;
            uint16_t v_whole = abs_trim / 1000;
            uint16_t v_hund = (abs_trim % 1000) / 10;
            if (is_sel && editing) {
                snprintf(buf, sizeof(buf), "> VBUS Trim Offset:  [%c%u.%02u V] *",
                         sign, v_whole, v_hund);
            } else {
                snprintf(buf, sizeof(buf), "%c VBUS Trim Offset:   %c%u.%02u V",
                         is_sel ? '>' : ' ', sign, v_whole, v_hund);
            }
            break;
        }

        case SETTING_PWR_BACK:
            snprintf(buf, sizeof(buf), "%c [ BACK ]", is_sel ? '>' : ' ');
            color = is_sel ? COLOR_GREEN : COLOR_MUTED;
            break;

        default:
            return;
    }

    ili9341_fill_rect(lcd, COLOR_CARD, 12, y, 296, 16);
    draw_text(14, y + 2, buf, color, COLOR_CARD, &FONT_UI_SMALL);
}

void display_init_power_settings(void)
{
    ili9341_fill_screen(lcd, COLOR_BG);
    draw_card(4, 4, 312, 28, COLOR_CARD, COLOR_CARD_BORDER);
    draw_text(14, 9, "Power Settings", COLOR_CYAN, COLOR_CARD, &FONT_UI_MEDIUM);
    draw_text(220, 13, "[OTP/OCP]", COLOR_AMBER, COLOR_CARD, &FONT_UI_SMALL);

    draw_card(4, 34, 312, 202, COLOR_CARD, COLOR_CARD_BORDER);
    draw_text(16, 220, "<Knob: Sel/Adjust | Click: Edit/Save>", COLOR_MUTED, COLOR_CARD, &FONT_UI_SMALL);

    for (uint8_t i = 0; i < SETTING_PWR_COUNT; i++) {
        render_settings_power_row(i, i == 0, false);
    }
}

void display_update_power_settings(uint8_t cursor, bool editing, uint8_t prev_cursor)
{
    if (cursor != prev_cursor) {
        render_settings_power_row(prev_cursor, false, false);
        render_settings_power_row(cursor, true, editing);
    } else {
        render_settings_power_row(cursor, true, editing);
    }
}

/* ---- Submenu: Display, Lighting & Sounds ---- */

static void render_settings_disp_row(uint8_t row_idx, bool is_sel, bool editing)
{
    if (row_idx >= SETTING_DISP_COUNT) return;

    uint16_t y = 46 + (row_idx * 30);
    if (row_idx == SETTING_DISP_BACK) y = 186;

    char buf[48];
    ili9341_color_t color = is_sel ? (editing ? COLOR_AMBER : COLOR_CYAN) : COLOR_WHITE;

    switch (row_idx) {
        case SETTING_DISP_BACKLIGHT:
            if (is_sel && editing) {
                snprintf(buf, sizeof(buf), "> LCD Backlight:     [%3u %%] *", g_settings.lcd_backlight_pct);
            } else {
                snprintf(buf, sizeof(buf), "%c LCD Backlight:      %3u %%", is_sel ? '>' : ' ', g_settings.lcd_backlight_pct);
            }
            break;

        case SETTING_DISP_WS2812B:
            if (is_sel && editing) {
                snprintf(buf, sizeof(buf), "> WS2812B Brightness:[%3u %%] *", g_settings.ws2812b_bright_pct);
            } else {
                snprintf(buf, sizeof(buf), "%c WS2812B Brightness: %3u %%", is_sel ? '>' : ' ', g_settings.ws2812b_bright_pct);
            }
            break;

        case SETTING_DISP_BEEP: {
            const char *mode_str = (g_settings.buzzer_mode == 0) ? "ALL ON" :
                                   (g_settings.buzzer_mode == 1) ? "ALARM ONLY" : "MUTE";
            if (is_sel && editing) {
                snprintf(buf, sizeof(buf), "> Beep Enable:       [%s] *", mode_str);
            } else {
                snprintf(buf, sizeof(buf), "%c Beep Enable:        %s", is_sel ? '>' : ' ', mode_str);
            }
            break;
        }

        case SETTING_DISP_BACK:
            snprintf(buf, sizeof(buf), "%c [ BACK ]", is_sel ? '>' : ' ');
            color = is_sel ? COLOR_GREEN : COLOR_MUTED;
            break;

        default:
            return;
    }

    ili9341_fill_rect(lcd, COLOR_CARD, 12, y, 296, 16);
    draw_text(14, y + 2, buf, color, COLOR_CARD, &FONT_UI_SMALL);
}

void display_init_disp_settings(void)
{
    ili9341_fill_screen(lcd, COLOR_BG);
    draw_card(4, 4, 312, 28, COLOR_CARD, COLOR_CARD_BORDER);
    draw_text(14, 9, "Display & Sounds", COLOR_CYAN, COLOR_CARD, &FONT_UI_MEDIUM);
    draw_text(220, 13, "[UI/LED]", COLOR_AMBER, COLOR_CARD, &FONT_UI_SMALL);

    draw_card(4, 34, 312, 202, COLOR_CARD, COLOR_CARD_BORDER);
    draw_text(16, 220, "<Knob: Sel/Adjust | Click: Edit/Save>", COLOR_MUTED, COLOR_CARD, &FONT_UI_SMALL);

    for (uint8_t i = 0; i < SETTING_DISP_COUNT; i++) {
        render_settings_disp_row(i, i == 0, false);
    }
}

void display_update_disp_settings(uint8_t cursor, bool editing, uint8_t prev_cursor)
{
    if (cursor != prev_cursor) {
        render_settings_disp_row(prev_cursor, false, false);
        render_settings_disp_row(cursor, true, editing);
    } else {
        render_settings_disp_row(cursor, true, editing);
    }
}

/* ---- Submenu: Power Profiles (Intact with Partial Redraw) ---- */

static void render_settings_prof_row(uint8_t row_idx, bool is_sel, uint8_t edit_field)
{
    if (row_idx > CUSTOM_PROFILE_COUNT) return;

    uint16_t y = 38 + (row_idx * 15);
    char buf[48];
    ili9341_color_t color;

    if (row_idx < CUSTOM_PROFILE_COUNT) {
        uint16_t v_mv = g_settings.profiles[row_idx].voltage_mv;
        uint16_t c_ma = g_settings.profiles[row_idx].current_ma;

        if (is_sel) {
            if (edit_field == 1) {
                snprintf(buf, sizeof(buf), "> P%02u: [%2u.%02uV]* %u.%02uA",
                         row_idx + 1, v_mv / 1000, (v_mv % 1000) / 10,
                         c_ma / 1000, (c_ma % 1000) / 10);
                color = COLOR_AMBER;
            } else if (edit_field == 2) {
                snprintf(buf, sizeof(buf), "> P%02u:  %2u.%02uV [%u.%02uA]*",
                         row_idx + 1, v_mv / 1000, (v_mv % 1000) / 10,
                         c_ma / 1000, (c_ma % 1000) / 10);
                color = COLOR_AMBER;
            } else {
                snprintf(buf, sizeof(buf), "> P%02u:  %2u.%02uV  %u.%02uA",
                         row_idx + 1, v_mv / 1000, (v_mv % 1000) / 10,
                         c_ma / 1000, (c_ma % 1000) / 10);
                color = COLOR_CYAN;
            }
        } else {
            snprintf(buf, sizeof(buf), "  P%02u:  %2u.%02uV  %u.%02uA",
                     row_idx + 1, v_mv / 1000, (v_mv % 1000) / 10,
                     c_ma / 1000, (c_ma % 1000) / 10);
            color = COLOR_WHITE;
        }
    } else {
        /* Item 10: [ BACK ] */
        y = 196;
        snprintf(buf, sizeof(buf), "%c [ BACK ]", is_sel ? '>' : ' ');
        color = is_sel ? COLOR_GREEN : COLOR_MUTED;
    }

    ili9341_fill_rect(lcd, COLOR_CARD, 12, y, 296, 13);
    draw_text(14, y + 1, buf, color, COLOR_CARD, &FONT_UI_SMALL);
}

void display_init_profile_settings(void)
{
    ili9341_fill_screen(lcd, COLOR_BG);
    draw_card(4, 4, 312, 28, COLOR_CARD, COLOR_CARD_BORDER);
    draw_text(14, 9, "Power Profiles", COLOR_CYAN, COLOR_CARD, &FONT_UI_MEDIUM);
    draw_text(224, 13, "[PPS/AVS]", COLOR_AMBER, COLOR_CARD, &FONT_UI_SMALL);

    draw_card(4, 34, 312, 202, COLOR_CARD, COLOR_CARD_BORDER);
    draw_text(16, 220, "<Knob: Sel/Adj | Click: Edit/Save>", COLOR_MUTED, COLOR_CARD, &FONT_UI_SMALL);

    for (uint8_t i = 0; i <= CUSTOM_PROFILE_COUNT; i++) {
        render_settings_prof_row(i, i == 0, 0);
    }
}

void display_update_profile_settings(uint8_t cursor, uint8_t edit_field, uint8_t prev_cursor)
{
    if (cursor != prev_cursor) {
        render_settings_prof_row(prev_cursor, false, 0);
        render_settings_prof_row(cursor, true, edit_field);
    } else {
        render_settings_prof_row(cursor, true, edit_field);
    }
}

/* ---- Submenu: Additional Info ---- */

static void render_settings_info_row(uint8_t row_idx, bool is_sel)
{
    if (row_idx >= SETTING_INFO_COUNT) return;

    uint16_t y = 46 + (row_idx * 30);
    if (row_idx == SETTING_INFO_BACK) y = 186;

    char buf[48];
    ili9341_color_t color = is_sel ? COLOR_CYAN : COLOR_WHITE;

    switch (row_idx) {
        case SETTING_INFO_FW_VER:
            snprintf(buf, sizeof(buf), "%c Firmware:           v1.2.0 (EPR 48V)", is_sel ? '>' : ' ');
            break;

        case SETTING_INFO_CHIP:
            snprintf(buf, sizeof(buf), "%c Power Monitor:      %s (%s)",
                     is_sel ? '>' : ' ', PWR_MON_CHIP_LABEL,
#if defined(USE_INA226)
                     "36V Max"
#else
                     "85V Max"
#endif
            );
            break;

        case SETTING_INFO_ADAPTER:
            snprintf(buf, sizeof(buf), "%c Adapter Info        >", is_sel ? '>' : ' ');
            color = is_sel ? COLOR_AMBER : COLOR_WHITE;
            break;

        case SETTING_INFO_BACK:
            snprintf(buf, sizeof(buf), "%c [ BACK ]", is_sel ? '>' : ' ');
            color = is_sel ? COLOR_GREEN : COLOR_MUTED;
            break;

        default:
            return;
    }

    ili9341_fill_rect(lcd, COLOR_CARD, 12, y, 296, 16);
    draw_text(14, y + 2, buf, color, COLOR_CARD, &FONT_UI_SMALL);
}

void display_init_info_settings(void)
{
    ili9341_fill_screen(lcd, COLOR_BG);
    draw_card(4, 4, 312, 28, COLOR_CARD, COLOR_CARD_BORDER);
    draw_text(14, 9, "Additional Info", COLOR_CYAN, COLOR_CARD, &FONT_UI_MEDIUM);
    draw_text(224, 13, "[INFO]", COLOR_AMBER, COLOR_CARD, &FONT_UI_SMALL);

    draw_card(4, 34, 312, 202, COLOR_CARD, COLOR_CARD_BORDER);
    draw_text(16, 220, "<Knob: Navigate | Click: View/Return>", COLOR_MUTED, COLOR_CARD, &FONT_UI_SMALL);

    for (uint8_t i = 0; i < SETTING_INFO_COUNT; i++) {
        render_settings_info_row(i, i == 0);
    }
}

void display_update_info_settings(uint8_t cursor, uint8_t prev_cursor)
{
    if (cursor != prev_cursor) {
        render_settings_info_row(prev_cursor, false);
        render_settings_info_row(cursor, true);
    } else {
        render_settings_info_row(cursor, true);
    }
}

void display_show_adapter_info(const husb238a_adapter_info_t *info)
{
    ili9341_fill_screen(lcd, COLOR_BG);

    /* Top Header Card (y: 4 to 32) */
    draw_card(4, 4, 312, 28, COLOR_CARD, COLOR_CARD_BORDER);
    draw_text(14, 9, "Adapter & Cable Info", COLOR_CYAN, COLOR_CARD, &FONT_UI_MEDIUM);

    if (info) {
        const char *badge = info->in_epr_mode ? "[EPR ACTIVE]" :
                            (info->epr_mode_capable ? "[EPR 240W]" :
                            (info->pd_active ? "[SPR 100W]" : "[TYPE-C 5V]"));
        ili9341_color_t badge_c = info->in_epr_mode ? COLOR_GREEN :
                                  (info->epr_mode_capable ? COLOR_PURPLE : COLOR_AMBER);
        draw_text(216, 13, badge, badge_c, COLOR_CARD, &FONT_UI_SMALL);
    }

    /* Main Container Card (y: 34 to 236) */
    draw_card(4, 34, 312, 202, COLOR_CARD, COLOR_CARD_BORDER);

    if (!info || !info->attached) {
        draw_text(14, 50, "-- NO SOURCE CONNECTED --", COLOR_RED, COLOR_CARD, &FONT_UI_SMALL);
        draw_text(14, 70, "Connect a USB-C Power Supply to view", COLOR_MUTED, COLOR_CARD, &FONT_UI_SMALL);
        draw_text(14, 85, "hardware and protocol capabilities.", COLOR_MUTED, COLOR_CARD, &FONT_UI_SMALL);
        draw_text(14, 196, "> [ BACK TO SETTINGS ]", COLOR_GREEN, COLOR_CARD, &FONT_UI_SMALL);
        draw_text(16, 220, "<Knob / Click to Return>", COLOR_MUTED, COLOR_CARD, &FONT_UI_SMALL);
        return;
    }

    char buf[64];

    /* Section 1: SOURCE POWER CAPABILITIES */
    draw_text(14, 40, "-- SOURCE SPECIFICATIONS --", COLOR_CYAN, COLOR_CARD, &FONT_UI_SMALL);

    /* Protocol & Max Power */
    snprintf(buf, sizeof(buf), "Protocol:  %s  (Max %uW)",
             info->epr_mode_capable ? "USB PD 3.1 (EPR)" : (info->pd_active ? "USB PD 3.0 (SPR)" : "Type-C Standard"),
             (unsigned)info->max_source_power_w);
    draw_text(14, 53, buf, COLOR_WHITE, COLOR_CARD, &FONT_UI_SMALL);

    /* Fixed PDOs & Max Voltage/Current */
    snprintf(buf, sizeof(buf), "PDO Count: %u Fixed (%u.%02uV, %u.%02uA Max)",
             info->fixed_count,
             info->max_voltage_mv / 1000, (info->max_voltage_mv % 1000) / 10,
             info->max_current_ma / 1000, (info->max_current_ma % 1000) / 10);
    draw_text(14, 66, buf, COLOR_WHITE, COLOR_CARD, &FONT_UI_SMALL);

    /* PPS & AVS ranges */
    snprintf(buf, sizeof(buf), "PPS / AVS: %u PPS %s%s",
             info->pps_count,
             info->epr_avs_detected ? "| EPR AVS" : (info->avs_detected ? "| AVS" : ""),
             (!info->avs_detected && !info->epr_avs_detected && info->pps_count == 0) ? "None" : "");
    draw_text(14, 79, buf, COLOR_WHITE, COLOR_CARD, &FONT_UI_SMALL);

    /* Features */
    snprintf(buf, sizeof(buf), "Features:  DRP:%c DRD:%c Comms:%c AC Wall:%c",
             info->drp ? 'Y' : 'N', info->drd ? 'Y' : 'N',
             info->usb_comms ? 'Y' : 'N', info->unconstrained_pwr ? 'Y' : 'N');
    draw_text(14, 92, buf, COLOR_MUTED, COLOR_CARD, &FONT_UI_SMALL);

    /* Section 2: CABLE & CONNECTION DIAGNOSTICS */
    draw_text(14, 108, "-- CABLE & CONNECTION --", COLOR_CYAN, COLOR_CARD, &FONT_UI_SMALL);

    /* Plug Orientation */
    snprintf(buf, sizeof(buf), "CC Line:   CC%u (%s)",
             info->cc_polarity,
             info->cc_polarity == 1 ? "Normal CC1" : "Flipped CC2");
    draw_text(14, 121, buf, COLOR_AMBER, COLOR_CARD, &FONT_UI_SMALL);

    /* Cable Rating */
    snprintf(buf, sizeof(buf), "Cable:     %s", info->cable_type_str);
    draw_text(14, 134, buf, COLOR_WHITE, COLOR_CARD, &FONT_UI_SMALL);

    /* CC Advertised Current */
    snprintf(buf, sizeof(buf), "CC Current: %u.%02u A (Type-C Level)",
             info->cc_advertised_ma / 1000, (info->cc_advertised_ma % 1000) / 10);
    draw_text(14, 147, buf, COLOR_WHITE, COLOR_CARD, &FONT_UI_SMALL);

    /* Hardware ID */
    if (info->vid != 0) {
        snprintf(buf, sizeof(buf), "Device ID: VID:0x%04X  PID:0x%04X", info->vid, info->pid);
    } else {
        snprintf(buf, sizeof(buf), "Device ID: Standard USB PD (No Vendor ID)");
    }
    draw_text(14, 160, buf, COLOR_MUTED, COLOR_CARD, &FONT_UI_SMALL);

    /* Active Contract */
    snprintf(buf, sizeof(buf), "Contract:  %s (%u.%02uW)",
             info->contract_name ? info->contract_name : "None",
             (unsigned)(info->contract_power_mw / 1000), (unsigned)((info->contract_power_mw % 1000) / 10));
    draw_text(14, 174, buf, COLOR_GREEN, COLOR_CARD, &FONT_UI_SMALL);

    /* Action & Footer */
    draw_text(14, 196, "> [ BACK TO SETTINGS ]", COLOR_GREEN, COLOR_CARD, &FONT_UI_SMALL);
    draw_text(16, 220, "<Turn Knob or Click Button to Return>", COLOR_MUTED, COLOR_CARD, &FONT_UI_SMALL);
}

