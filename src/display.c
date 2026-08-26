/* display.c — Professional UI for ILI9341 320x240 landscape (Flicker-Free, No Header) */
#include "display.h"
#include "system_init.h"
#include "ili9341.h"
#include "ili9341_gfx.h"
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
static char cached_adc[16]     = {0};
static char cached_mode[24]    = {0};
static char cached_detail[64]  = {0};

static bool    cached_load_on       = false;
static uint8_t cached_focus_idx     = 0xFF;
static uint8_t cached_contract_code = 0xFF;
static bool    cached_pps_tune      = false;
static uint16_t cached_pps_mv       = 0;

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

static void draw_header(const char *title, const char *badge, ili9341_color_t badge_color)
{
    ili9341_fill_rect(lcd, COLOR_HEADER_BG, 0, 0, 320, 24);
    ili9341_draw_line(lcd, COLOR_HEADER_LINE, 0, 24, 319, 24);

    draw_text(8, 4, title, COLOR_WHITE, COLOR_HEADER_BG, &ili9341_font_11x18);

    if (badge && strlen(badge) > 0) {
        uint16_t badge_w = (uint16_t)(strlen(badge) * 7 + 10);
        uint16_t badge_x = 312 - badge_w;
        ili9341_fill_rect(lcd, badge_color, badge_x, 3, badge_w, 18);
        draw_text(badge_x + 5, 7, badge, COLOR_WHITE, badge_color, &ili9341_font_7x10);
    }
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
    draw_header("USB-C EPR PSU 48V", "BOOT INIT", COLOR_BLUE_ACCENT);

    /* Card 1: I2C Bus Scan */
    draw_card(6, 30, 308, 100, COLOR_CARD, COLOR_CARD_BORDER);
    draw_text(14, 36, "I2C BUS SCAN (PB6/PB7 @ 400kHz)", COLOR_CYAN, COLOR_CARD, &ili9341_font_7x10);

    char buf[48];
    if (scan->count == 0) {
        draw_text(14, 55, "No I2C devices found on bus!", COLOR_RED, COLOR_CARD, &ili9341_font_7x10);
    } else {
        for (uint8_t i = 0; i < scan->count && i < 4; i++) {
            uint16_t y = 52 + (i * 18);
            snprintf(buf, sizeof(buf), "[0x%02X] %-22s [ONLINE]",
                     scan->devices[i].addr, scan->devices[i].name);
            draw_text(14, y, buf, COLOR_GREEN, COLOR_CARD, &ili9341_font_7x10);
        }
    }

    /* Card 2: Hardware Checks */
    draw_card(6, 136, 308, 96, COLOR_CARD, COLOR_CARD_BORDER);
    draw_text(14, 142, "HARDWARE SENSORS & PERIPHERALS", COLOR_CYAN, COLOR_CARD, &ili9341_font_7x10);

    /* NTC */
    snprintf(buf, sizeof(buf), "NTC Thermistor (PA5): %d.%d C", ntc_c10 / 10, abs(ntc_c10 % 10));
    draw_text(14, 158, buf, ntc_ok ? COLOR_WHITE : COLOR_RED, COLOR_CARD, &ili9341_font_7x10);
    draw_text(260, 158, ntc_ok ? "[PASS]" : "[FAIL]", ntc_ok ? COLOR_GREEN : COLOR_RED, COLOR_CARD, &ili9341_font_7x10);

    /* VBUS ADC */
    snprintf(buf, sizeof(buf), "VBUS Sense ADC (PA0): %u.%02u V", (unsigned)(vbus_mv / 1000), (unsigned)((vbus_mv % 1000) / 10));
    draw_text(14, 176, buf, vbus_ok ? COLOR_WHITE : COLOR_RED, COLOR_CARD, &ili9341_font_7x10);
    draw_text(260, 176, vbus_ok ? "[PASS]" : "[FAIL]", vbus_ok ? COLOR_GREEN : COLOR_RED, COLOR_CARD, &ili9341_font_7x10);

    /* Display & Status */
    draw_text(14, 194, "ILI9341 TFT & WS2812B (PB8): Active", COLOR_WHITE, COLOR_CARD, &ili9341_font_7x10);
    draw_text(260, 194, "[READY]", COLOR_GREEN, COLOR_CARD, &ili9341_font_7x10);

    /* Status footer */
    draw_text(14, 214, "Press LOAD switch (PA15) to toggle power", COLOR_MUTED, COLOR_CARD, &ili9341_font_7x10);
}

void display_show_capabilities(const husb238a_caps_t *caps)
{
    ili9341_fill_screen(lcd, COLOR_BG);
    draw_header("USB-C EPR PSU 48V",
                caps->epr_mode_capable ? "EPR 48V CAPABLE" : "SPR 20V STANDARD",
                caps->epr_mode_capable ? COLOR_PURPLE : COLOR_BLUE_ACCENT);

    /* Card 1: Fixed PDOs */
    draw_card(6, 30, 308, 92, COLOR_CARD, COLOR_CARD_BORDER);
    draw_text(14, 36, "SOURCE FIXED PDO CAPABILITIES", COLOR_CYAN, COLOR_CARD, &ili9341_font_7x10);

    char buf[48];
    uint8_t row = 0;
    for (uint8_t i = 0; i < HUSB_FIXED_COUNT; i++) {
        if (caps->fixed_pdos[i].detected) {
            uint16_t x = (row % 2 == 0) ? 14 : 165;
            uint16_t y = 50 + ((row / 2) * 16);

            snprintf(buf, sizeof(buf), "%2uV @ %u.%uA %s",
                     caps->fixed_pdos[i].voltage_mv / 1000,
                     caps->fixed_pdos[i].current_ma / 1000,
                     (caps->fixed_pdos[i].current_ma % 1000) / 100,
                     caps->fixed_pdos[i].is_epr ? "(EPR)" : "");

            draw_text(x, y, buf, caps->fixed_pdos[i].is_epr ? COLOR_PURPLE : COLOR_WHITE,
                      COLOR_CARD, &ili9341_font_7x10);
            row++;
        }
    }
    if (row == 0) {
        draw_text(14, 52, "Default 5V Type-C Power Source", COLOR_AMBER, COLOR_CARD, &ili9341_font_7x10);
    }

    /* Card 2: PPS & AVS Capabilities */
    draw_card(6, 128, 308, 64, COLOR_CARD, COLOR_CARD_BORDER);
    draw_text(14, 134, "PPS & AVS CAPABILITIES", COLOR_CYAN, COLOR_CARD, &ili9341_font_7x10);

    uint8_t pps_row = 0;
    for (uint8_t p = 0; p < 3; p++) {
        if (caps->pps_pdos[p].detected) {
            uint16_t y = 148 + (pps_row * 16);
            snprintf(buf, sizeof(buf), "PPS%u: %u.%u - %2u.%uV (Max %u.%uA)",
                     p + 1,
                     caps->pps_pdos[p].min_mv / 1000, (caps->pps_pdos[p].min_mv % 1000) / 100,
                     caps->pps_pdos[p].max_mv / 1000, (caps->pps_pdos[p].max_mv % 1000) / 100,
                     caps->pps_pdos[p].max_current_ma / 1000, (caps->pps_pdos[p].max_current_ma % 1000) / 100);
            draw_text(14, y, buf, COLOR_AMBER, COLOR_CARD, &ili9341_font_7x10);
            pps_row++;
        }
    }
    if (pps_row == 0) {
        draw_text(14, 148, "No PPS / Programmable modes advertised", COLOR_MUTED, COLOR_CARD, &ili9341_font_7x10);
    }

    /* Active Contract Banner */
    ili9341_fill_rect(lcd, COLOR_HEADER_BG, 6, 196, 308, 36);
    ili9341_draw_rect(lcd, COLOR_CYAN, 6, 196, 308, 36);
    snprintf(buf, sizeof(buf), "Active Contract: %s (%u.%uA)",
             caps->contract_name,
             caps->contract_current_ma / 1000,
             (caps->contract_current_ma % 1000) / 100);
    draw_text(14, 208, buf, COLOR_GREEN, COLOR_HEADER_BG, &ili9341_font_11x18);
}

void display_show_pdo_cycle_step(const char *name, uint16_t expected_mv,
                                 uint16_t measured_mv, bool pass, uint8_t index, uint8_t total)
{
    (void)total;
    uint16_t y = 50 + (index * 18);
    char buf[48];

    snprintf(buf, sizeof(buf), "%-10s Exp:%2uV  Meas:%2u.%02uV",
             name, expected_mv / 1000,
             measured_mv / 1000, (measured_mv % 1000) / 10);
    draw_text(14, y, buf, pass ? COLOR_WHITE : COLOR_RED, COLOR_CARD, &ili9341_font_7x10);
    draw_text(260, y, pass ? "[PASS]" : "[FAIL]", pass ? COLOR_GREEN : COLOR_RED, COLOR_CARD, &ili9341_font_7x10);
}

/* ---- Live Dashboard (No Header Bar, Full 320x240 Utilization) ---- */

static void render_capability_tray(const husb238a_caps_t *caps, uint8_t focus_idx,
                                   bool pps_tune_active, uint16_t pps_target_mv)
{
    static const char *pill_labels[8] = { "5V", "9V", "12V", "15V", "20V", "28V", "36V", "48V" };
    uint16_t pill_x = 10;
    uint16_t pill_y = 174;
    uint16_t pill_w = 29;
    uint16_t pill_h = 22;

    /* Draw Header mode prompt */
    if (pps_tune_active) {
        draw_text(216, 158, "[ PPS TUNE ]", COLOR_AMBER, COLOR_CARD, &ili9341_font_7x10);
    } else {
        draw_text(224, 158, "[ BROWSE ]  ", COLOR_MUTED, COLOR_CARD, &ili9341_font_7x10);
    }

    /* Draw 8 Fixed PDO Pills */
    for (uint8_t i = 0; i < 8; i++) {
        bool detected = caps ? caps->fixed_pdos[i].detected : false;
        bool active = caps && ((caps->contract_code == (i + 1)) || (i >= 5 && caps->contract_code == (0x0A + (i - 5))));
        bool focused = (i == focus_idx) && !pps_tune_active;

        ili9341_color_t pill_bg = active ? COLOR_CYAN : (detected ? 0x1945 : COLOR_BG);
        ili9341_color_t pill_fg = active ? COLOR_BG : (detected ? COLOR_WHITE : 0x4208);
        ili9341_color_t pill_border = focused ? COLOR_CURSOR : (active ? COLOR_CYAN : (detected ? COLOR_CARD_BORDER : 0x2104));

        ili9341_fill_rect(lcd, pill_bg, pill_x, pill_y, pill_w, pill_h);
        ili9341_draw_rect(lcd, pill_border, pill_x, pill_y, pill_w, pill_h);
        if (focused) {
            /* 2-pixel thick cursor outline */
            ili9341_draw_rect(lcd, COLOR_CURSOR, pill_x - 1, pill_y - 1, pill_w + 2, pill_h + 2);
        }

        uint16_t tx = pill_x + ((i >= 4) ? 4 : 8);
        draw_text(tx, pill_y + 6, pill_labels[i], pill_fg, pill_bg, &ili9341_font_7x10);
        pill_x += 34;
    }

    /* Draw PPS Pill */
    bool pps_active = caps && (caps->contract_code >= 0x06 && caps->contract_code <= 0x08);
    bool pps_detected = caps && (caps->pps_count > 0);
    bool pps_focused = ((focus_idx == 8) || pps_tune_active);

    ili9341_color_t pps_bg = pps_active ? COLOR_AMBER : (pps_detected ? 0x2984 : COLOR_BG);
    ili9341_color_t pps_fg = pps_active ? COLOR_BG : (pps_detected ? COLOR_AMBER : 0x4208);
    ili9341_color_t pps_border = pps_focused ? COLOR_CURSOR : (pps_active ? COLOR_AMBER : COLOR_CARD_BORDER);

    ili9341_fill_rect(lcd, pps_bg, 282, pill_y, 30, pill_h);
    ili9341_draw_rect(lcd, pps_border, 282, pill_y, 30, pill_h);
    if (pps_focused) {
        ili9341_draw_rect(lcd, COLOR_CURSOR, 281, pill_y - 1, 32, pill_h + 2);
    }
    draw_text(287, pill_y + 6, "PPS", pps_fg, pps_bg, &ili9341_font_7x10);

    /* Detail Prompt below pills */
    char buf[64];
    if (pps_tune_active) {
        snprintf(buf, sizeof(buf), "< PPS TUNE: %2u.%02u V > (Knob:Tune, Click:Exit) ",
                 pps_target_mv / 1000, (pps_target_mv % 1000) / 10);
        draw_text(10, 206, buf, COLOR_AMBER, COLOR_CARD, &ili9341_font_7x10);
    } else if (focus_idx < 8) {
        if (caps && caps->fixed_pdos[focus_idx].detected) {
            snprintf(buf, sizeof(buf), "Focus: [%s @ %u.%uA %s] -> Press Knob to Set      ",
                     pill_labels[focus_idx],
                     caps->fixed_pdos[focus_idx].current_ma / 1000,
                     (caps->fixed_pdos[focus_idx].current_ma % 1000) / 100,
                     caps->fixed_pdos[focus_idx].is_epr ? "EPR" : "");
            draw_text(10, 206, buf, COLOR_WHITE, COLOR_CARD, &ili9341_font_7x10);
        } else {
            snprintf(buf, sizeof(buf), "Focus: [%s Not Offered by Source]               ", pill_labels[focus_idx]);
            draw_text(10, 206, buf, COLOR_MUTED, COLOR_CARD, &ili9341_font_7x10);
        }
    } else {
        if (pps_detected) {
            snprintf(buf, sizeof(buf), "Focus: [PPS %u.%u-%u.%uV Max %u.%uA] -> Press to Tune ",
                     caps->pps_pdos[0].min_mv / 1000, (caps->pps_pdos[0].min_mv % 1000) / 100,
                     caps->pps_pdos[0].max_mv / 1000, (caps->pps_pdos[0].max_mv % 1000) / 100,
                     caps->pps_pdos[0].max_current_ma / 1000, (caps->pps_pdos[0].max_current_ma % 1000) / 100);
            draw_text(10, 206, buf, COLOR_AMBER, COLOR_CARD, &ili9341_font_7x10);
        } else {
            draw_text(10, 206, "Focus: [PPS Not Supported by Source]           ", COLOR_MUTED, COLOR_CARD, &ili9341_font_7x10);
        }
    }
}

void display_init_dashboard(const husb238a_caps_t *caps, uint8_t focus_idx)
{
    ili9341_fill_screen(lcd, COLOR_BG);

    /* Left Card: Primary Output (y: 4 to 146) */
    draw_card(4, 4, 190, 142, COLOR_CARD, COLOR_CARD_BORDER);
    draw_text(12, 10, "VBUS OUTPUT", COLOR_CYAN, COLOR_CARD, &ili9341_font_7x10);

    /* Right Card: Monitor & Status (y: 4 to 146) */
    draw_card(198, 4, 118, 142, COLOR_CARD, COLOR_CARD_BORDER);
    draw_text(206, 10, "SYSTEM", COLOR_CYAN, COLOR_CARD, &ili9341_font_7x10);

    /* Bottom Card: PDO Capabilities Tray (y: 150 to 234) */
    draw_card(4, 150, 312, 84, COLOR_CARD, COLOR_CARD_BORDER);
    draw_text(10, 158, "SOURCE CAPABILITIES", COLOR_CYAN, COLOR_CARD, &ili9341_font_7x10);

    /* Clear all cached string buffers */
    memset(cached_vbus, 0, sizeof(cached_vbus));
    memset(cached_curr, 0, sizeof(cached_curr));
    memset(cached_pwr, 0, sizeof(cached_pwr));
    memset(cached_temp, 0, sizeof(cached_temp));
    memset(cached_adc, 0, sizeof(cached_adc));
    memset(cached_mode, 0, sizeof(cached_mode));
    memset(cached_detail, 0, sizeof(cached_detail));

    cached_load_on       = false;
    cached_focus_idx     = 0xFF;
    cached_contract_code = 0xFF;
    cached_pps_tune      = false;
    cached_pps_mv       = 0;

    /* Render initial capability tray */
    render_capability_tray(caps, focus_idx, false, 5000);
}

void display_update_dashboard(uint32_t vbus_mv, int32_t current_ma,
                              uint32_t power_mw, int16_t temp_c10,
                              uint32_t adc_vbus_mv,
                              const husb238a_caps_t *caps,
                              bool load_on,
                              uint8_t focus_idx,
                              bool pps_tune_active,
                              uint16_t pps_target_mv)
{
    char buf[64];

    /* ---- 1. VBUS Voltage Readout (Large 16x26) ---- */
    snprintf(buf, sizeof(buf), "%2u.%03u", (unsigned)(vbus_mv / 1000), (unsigned)(vbus_mv % 1000));
    if (strcmp(buf, cached_vbus) != 0) {
        strcpy(cached_vbus, buf);
        draw_text(12, 28, buf, COLOR_WHITE, COLOR_CARD, &ili9341_font_16x26);
        draw_text(164, 34, "V", COLOR_CYAN, COLOR_CARD, &ili9341_font_11x18);
    }

    /* ---- 2. Current Readout ---- */
    if (current_ma < 0) current_ma = 0;
    snprintf(buf, sizeof(buf), "I:  %u.%03u A  ", (unsigned)(current_ma / 1000), (unsigned)(current_ma % 1000));
    if (strcmp(buf, cached_curr) != 0) {
        strcpy(cached_curr, buf);
        draw_text(12, 70, buf, COLOR_CYAN, COLOR_CARD, &ili9341_font_11x18);
    }

    /* ---- 3. Power Readout ---- */
    if (power_mw >= 1000) {
        snprintf(buf, sizeof(buf), "P: %3u.%02u W  ", (unsigned)(power_mw / 1000), (unsigned)((power_mw % 1000) / 10));
    } else {
        snprintf(buf, sizeof(buf), "P:   %4u mW  ", (unsigned)power_mw);
    }
    if (strcmp(buf, cached_pwr) != 0) {
        strcpy(cached_pwr, buf);
        draw_text(12, 104, buf, COLOR_AMBER, COLOR_CARD, &ili9341_font_11x18);
    }

    /* ---- 4. Right Panel: Contract Mode, Thermals & ADC ---- */
    if (caps) {
        snprintf(buf, sizeof(buf), "%-14s", caps->contract_name);
        if (strcmp(buf, cached_mode) != 0) {
            strcpy(cached_mode, buf);
            draw_text(206, 26, buf, COLOR_AMBER, COLOR_CARD, &ili9341_font_7x10);
        }
    }

    snprintf(buf, sizeof(buf), "T: %2d.%d C ", temp_c10 / 10, abs(temp_c10 % 10));
    if (strcmp(buf, cached_temp) != 0) {
        strcpy(cached_temp, buf);
        ili9341_color_t tc = (temp_c10 > 550) ? COLOR_RED : (temp_c10 > 420) ? COLOR_AMBER : COLOR_GREEN;
        draw_text(206, 44, buf, tc, COLOR_CARD, &ili9341_font_7x10);
    }

    snprintf(buf, sizeof(buf), "ADC:%2u.%01uV ", (unsigned)(adc_vbus_mv / 1000), (unsigned)((adc_vbus_mv % 1000) / 100));
    if (strcmp(buf, cached_adc) != 0) {
        strcpy(cached_adc, buf);
        draw_text(206, 62, buf, COLOR_MUTED, COLOR_CARD, &ili9341_font_7x10);
    }

    /* ---- 5. Load Switch Badge ---- */
    if (load_on != cached_load_on || cached_contract_code == 0xFF) {
        cached_load_on = load_on;
        if (load_on) {
            ili9341_fill_rect(lcd, COLOR_GREEN, 204, 88, 106, 48);
            draw_text(212, 102, "LOAD ON", COLOR_WHITE, COLOR_GREEN, &ili9341_font_11x18);
        } else {
            ili9341_fill_rect(lcd, COLOR_DARK_GRAY, 204, 88, 106, 48);
            ili9341_draw_rect(lcd, COLOR_CARD_BORDER, 204, 88, 106, 48);
            draw_text(210, 102, "LOAD OFF", COLOR_MUTED, COLOR_DARK_GRAY, &ili9341_font_11x18);
        }
    }

    /* ---- 6. Capabilities & Selection Tray (Only redraws when state changes) ---- */
    uint8_t current_contract = caps ? caps->contract_code : 0;
    if (focus_idx != cached_focus_idx ||
        current_contract != cached_contract_code ||
        pps_tune_active != cached_pps_tune ||
        (pps_tune_active && pps_target_mv != cached_pps_mv))
    {
        cached_focus_idx     = focus_idx;
        cached_contract_code = current_contract;
        cached_pps_tune      = pps_tune_active;
        cached_pps_mv        = pps_target_mv;

        render_capability_tray(caps, focus_idx, pps_tune_active, pps_target_mv);
    }
}
