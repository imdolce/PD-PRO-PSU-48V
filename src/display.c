/* display.c — UI rendering on ILI9341 320×240 landscape */
#include "display.h"
#include "system_init.h"
#include "ili9341.h"
#include "ili9341_gfx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Static display instance — ponytail: no malloc */
static ili9341_t lcd_inst;
static ili9341_t *lcd = &lcd_inst;

/* Layout constants for landscape 320×240 */
#define TITLE_Y      5
#define CONTENT_Y    30
#define ROW_HEIGHT   22
#define LEFT_MARGIN  10

/* Cached dashboard values for partial redraw */
static uint16_t prev_vbus = 0xFFFF;
static int16_t  prev_curr = 0x7FFF;
static uint16_t prev_pwr  = 0xFFFF;
static int16_t  prev_temp = 0x7FFF;
static bool     prev_load = false;
static char     prev_pdo[16] = {0};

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
    /* ponytail: reuse draw_string directly */
    ili9341_draw_string(lcd, attr, (char *)str);
}

static void draw_title(const char *title)
{
    ili9341_fill_rect(lcd, ILI9341_NAVY, 0, 0, 320, 26);
    draw_text(LEFT_MARGIN, TITLE_Y, title, ILI9341_WHITE, ILI9341_NAVY, &ili9341_font_11x18);
}

void display_init(void)
{
    /* Initialize the static lcd struct (replaces ili9341_new + malloc) */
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
    lcd_inst.touch_select_port = NULL;
    lcd_inst.touch_select_pin  = 0;
    lcd_inst.touch_irq_port    = NULL;
    lcd_inst.touch_irq_pin     = 0;

    /* Compute screen size for landscape */
    lcd_inst.screen_size.width  = 320;
    lcd_inst.screen_size.height = 240;

    /* Run the ILI9341 hardware init sequence (reset + register config) */
    /* ponytail: call the internal init directly.
     * The ili9341.c exposes reset/initialize through ili9341_new,
     * but we patched it to also work with ili9341_init_static(). */
    extern void ili9341_init_static(ili9341_t *lcd);
    ili9341_init_static(lcd);

    ili9341_fill_screen(lcd, ILI9341_BLACK);
}

void display_show_boot(void)
{
    ili9341_fill_screen(lcd, ILI9341_BLACK);
    draw_title("USB-C PSU 48V");

    draw_text(LEFT_MARGIN, 50, "Peripheral Check",
              ILI9341_YELLOW, ILI9341_BLACK, &ili9341_font_11x18);
}

void display_show_check(const char *name, bool ok, uint8_t row)
{
    uint16_t y = 80 + row * ROW_HEIGHT;
    char buf[32];

    /* Status icon */
    const char *icon = ok ? "[OK]" : "[!!]";
    ili9341_color_t color = ok ? ILI9341_GREEN : ILI9341_RED;

    snprintf(buf, sizeof(buf), "%s %s", icon, name);
    draw_text(LEFT_MARGIN, y, buf, color, ILI9341_BLACK, &ili9341_font_7x10);
}

void display_clear_content(void)
{
    ili9341_fill_rect(lcd, ILI9341_BLACK, 0, 28, 320, 212);
    /* Reset cached values */
    prev_vbus = 0xFFFF;
    prev_curr = 0x7FFF;
    prev_pwr  = 0xFFFF;
    prev_temp = 0x7FFF;
    prev_pdo[0] = 0;
}

void display_show_pdo_test(const char *name, uint16_t measured_mv, bool pass, uint8_t row)
{
    uint16_t y = 50 + row * ROW_HEIGHT;
    char buf[40];
    ili9341_color_t color = pass ? ILI9341_GREEN : ILI9341_RED;

    snprintf(buf, sizeof(buf), "%s %5umV %s", name, measured_mv, pass ? "PASS" : "FAIL");
    draw_text(LEFT_MARGIN, y, buf, color, ILI9341_BLACK, &ili9341_font_7x10);
}

void display_show_dashboard(uint16_t vbus_mv, int16_t current_ma,
                            uint16_t power_mw, int16_t temp_c10,
                            const char *pdo, bool load_on)
{
    char buf[32];

    /* Only redraw changed values */

    /* VBUS voltage — large font */
    if (vbus_mv != prev_vbus) {
        prev_vbus = vbus_mv;
        snprintf(buf, sizeof(buf), "%2u.%03uV ", vbus_mv / 1000, vbus_mv % 1000);
        draw_text(LEFT_MARGIN, 35, buf, ILI9341_WHITE, ILI9341_BLACK, &ili9341_font_16x26);
    }

    /* Current */
    if (current_ma != prev_curr) {
        prev_curr = current_ma;
        snprintf(buf, sizeof(buf), "I: %5dmA  ", current_ma);
        draw_text(LEFT_MARGIN, 70, buf, ILI9341_CYAN, ILI9341_BLACK, &ili9341_font_11x18);
    }

    /* Power */
    if (power_mw != prev_pwr) {
        prev_pwr = power_mw;
        if (power_mw >= 1000) {
            snprintf(buf, sizeof(buf), "P: %2u.%uW   ", power_mw / 1000, (power_mw % 1000) / 100);
        } else {
            snprintf(buf, sizeof(buf), "P: %4umW  ", power_mw);
        }
        draw_text(LEFT_MARGIN, 95, buf, ILI9341_CYAN, ILI9341_BLACK, &ili9341_font_11x18);
    }

    /* Temperature */
    if (temp_c10 != prev_temp) {
        prev_temp = temp_c10;
        snprintf(buf, sizeof(buf), "T: %3d.%dC  ", temp_c10 / 10, abs(temp_c10 % 10));
        ili9341_color_t tc = (temp_c10 > 500) ? ILI9341_RED :
                             (temp_c10 > 400) ? ILI9341_YELLOW : ILI9341_GREEN;
        draw_text(LEFT_MARGIN, 120, buf, tc, ILI9341_BLACK, &ili9341_font_11x18);
    }

    /* PDO */
    if (strcmp(pdo, prev_pdo) != 0) {
        strncpy(prev_pdo, pdo, sizeof(prev_pdo) - 1);
        snprintf(buf, sizeof(buf), "PDO: %-12s", pdo);
        draw_text(LEFT_MARGIN, 150, buf, ILI9341_ORANGE, ILI9341_BLACK, &ili9341_font_11x18);
    }

    /* Load switch */
    if (load_on != prev_load) {
        prev_load = load_on;
        snprintf(buf, sizeof(buf), "Load: %-4s", load_on ? "ON " : "OFF");
        ili9341_color_t lc = load_on ? ILI9341_GREEN : ILI9341_DARKGREY;
        draw_text(LEFT_MARGIN, 180, buf, lc, ILI9341_BLACK, &ili9341_font_11x18);
    }
}
