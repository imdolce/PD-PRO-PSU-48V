/* display.c — Redesigned 320x240 Lab-Instrument UI for ILI9341 (INA237 + 48V
 * EPR)
 *
 * Zero framebuffer, fast partial redraws using existing 7x10, 11x18, 16x26
 * fonts. Layout:
 *   - Top Status Bar       (y=0..23):   Protocol badge, contract, VIN, NTC temp
 *   - Left Hero Card       (y=28..145): Equal 16x26 V & A readouts, SET/OCP,
 * live OCP bar, Power
 *   - Right Status Card    (y=28..145): ON/OFF/FAULT tile + Ah / Wh / hh:mm:ss
 * counters
 *   - Bottom Control Deck  (y=150..235): Partial-redraw 5x2 Rail Grid / 3-card
 * PPS Tune / 3-card Picker / High-contrast Latched Fault Banner
 *   - Settings Menus:                   Unified 24px breadcrumb bar + card-row
 * partial redraws
 */
#include "display.h"
#include "analog.h"
#include "fonts.h"
#include "ili9341.h"
#include "ili9341_gfx.h"
#include "settings.h"
#include "system_init.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static ili9341_t lcd_inst;
static ili9341_t *lcd = &lcd_inst;

/* ---- Cohesive Lab-Instrument RGB565 Palette ---- */
#define C_BG 0x0862       /* #0B0F14 Deep Charcoal Navy */
#define C_CARD 0x10C4     /* #131A22 Elevated Slate Card */
#define C_BORDER 0x2187   /* #25303D Subtle Structural Border */
#define C_TRACK 0x1926    /* #1E2630 Gauge Track / Standby Tile */
#define C_PILL 0x1926     /* #1B2430 Detected SPR Pill / Focused Row */
#define C_PILL_OFF 0x08A3 /* #0F141B Undetected Pill (true dark slate) */
#define C_EPR_BG 0x20C6   /* #201930 Detected EPR Pill BG */
#define C_EPR_BD 0x49AE   /* #4C3575 Detected EPR Pill Border */
#define C_PPS_BG 0x2902   /* #292012 PPS Pill BG */
#define C_PPS_BD 0x7A82   /* #785016 PPS Pill Border */
#define C_PRE_BG 0x1126   /* #142632 Preset Pill BG */
#define C_PRE_BD 0x1A4C   /* #1E4B63 Preset Pill Border */

#define C_TEXT 0xF7BF      /* #F0F4F8 Crisp Off-White */
#define C_MUTED 0x7C53     /* #7B8A9B Cool Slate */
#define C_DIM 0x3A2A       /* #3B4754 Dim Disabled Text */
#define C_CYAN 0x3DFF      /* #38BDF8 SPR Sky Cyan */
#define C_VIOLET 0xC43F    /* #C084FC EPR Violet */
#define C_VIOLET_LT 0xEEBF /* #E9D5FF EPR Light Violet */
#define C_AMBER 0xF4E1     /* #F59E0B Current / PPS / Edit Amber */
#define C_AMBER_LT 0xFE89  /* #FCD34D Light Amber */
#define C_GREEN 0x3693     /* #34D399 Power / OK Emerald */
#define C_ON_BG 0x1509     /* #16A34A Output ON Fill */
#define C_ON_SUB 0xD7DC    /* #D1FAE5 Output ON Sublabel */
#define C_RED 0xEA28       /* #EF4444 Danger / Fault Red */
#define C_FAULT_BG 0xD924  /* #DC2626 Fault Banner Fill */
#define C_FAULT_DK 0x2862  /* #2A0F12 Fault Card Dark BG */
#define C_FAULT_LT 0xFE59  /* #FECACA Fault Light Text */
#define C_CURSOR 0xFE62    /* #FACC15 Focus Ring Gold */

/* ---- Flicker-free partial redraw cache ---- */
static char cached_vbus[16];
static char cached_curr[16];
static char cached_pwr[16];
static char cached_pwr_pct[16];
static char cached_set[16];
static char cached_cap[16];
static char cached_ocp[16];
static char cached_ocp_pct[16];
static char cached_vin[16];
static char cached_temp[16];
static char cached_ah[16];
static char cached_wh[16];
static char cached_time[16];
static char cached_proto_sub[16];

static uint16_t cached_bar_px = 0xFFFF;
static uint16_t cached_bar_color = 0xFFFF;
static uint16_t cached_v_color = 0xFFFF;
static uint16_t cached_c_color = 0xFFFF;
static uint16_t cached_temp_color = 0xFFFF;
static uint8_t cached_proto_kind = 0xFF; /* 0:SPR, 1:PPS, 2:EPR, 3:NONE */
static uint8_t cached_tile_state = 0xFF; /* 0:OFF, 1:ON, 2+fault */
static uint8_t cached_focus_idx = 0xFF;
static uint8_t cached_contract_code = 0xFF;
static uint8_t cached_ui_mode = 0xFF;
static uint8_t cached_pps_prof = 0xFF;
static uint8_t cached_pps_field = 0xFF;
static bool cached_pps_edit = false;
static uint16_t cached_pps_mv = 0;
static uint16_t cached_pps_ma = 0;
static uint16_t cached_pps_step = 0;
static uint8_t cached_cust_prof = 0xFF;
static uint8_t cached_cust_start = 0xFF;
static uint32_t cached_caps_sig = 0xFFFFFFFFUL;
static psu_fault_t cached_fault_code = PSU_FAULT_NONE;
static uint32_t cached_fault_detail = 0xFFFFFFFFUL;

/* ---- Drawing primitives ---- */

static void draw_text(uint16_t x, uint16_t y, const char *str,
                      ili9341_color_t fg, ili9341_color_t bg,
                      const ili9341_font_t *font) {
  if (!str)
    return;
  ili9341_text_attr_t attr;
  attr.font = font;
  attr.fg_color = fg;
  attr.bg_color = bg;
  attr.origin_x = x;
  attr.origin_y = y;
  ili9341_draw_string(lcd, attr, (char *)str);
}

static void draw_text_centered(uint16_t box_x, uint16_t box_w, uint16_t y,
                               const char *str, ili9341_color_t fg,
                               ili9341_color_t bg, const ili9341_font_t *font) {
  if (!str)
    return;
  uint16_t sw = (uint16_t)strlen(str) * font->width;
  uint16_t tx = box_x + (box_w > sw ? (box_w - sw) / 2U : 0U);
  draw_text(tx, y, str, fg, bg, font);
}

static void draw_card(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                      ili9341_color_t bg, ili9341_color_t border) {
  ili9341_fill_rect(lcd, bg, x, y, w, h);
  ili9341_draw_rect(lcd, border, x, y, w, h);
}

static void draw_rect_thick(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                            ili9341_color_t color) {
  ili9341_draw_rect(lcd, color, x, y, w, h);
  if (w > 2 && h > 2) {
    ili9341_draw_rect(lcd, color, x + 1, y + 1, w - 2, h - 2);
  }
}

static bool is_fixed_pdo_active(const husb238a_caps_t *caps, uint8_t pdo_idx) {
  if (!caps)
    return false;
  if (pdo_idx <= 4) {
    return (caps->contract_code == (uint8_t)(pdo_idx + 1U));
  }
  if (pdo_idx <= 7) {
    return (caps->contract_code == (uint8_t)(0x0AU + (pdo_idx - 5U)));
  }
  return false;
}

static uint8_t contract_to_pill_idx(uint8_t contract_code) {
  if (contract_code >= 0x01 && contract_code <= 0x05) {
    return (uint8_t)(contract_code - 1U);
  }
  if (contract_code >= 0x0A && contract_code <= 0x0C) {
    return (uint8_t)(5U + (contract_code - 0x0AU));
  }
  if (contract_code >= 0x06 && contract_code <= 0x08) {
    return 8U;
  }
  return 0xFFU;
}

static const char *fault_short_tag(psu_fault_t f) {
  switch (f) {
  case PSU_FAULT_OCP:
    return "OCP";
  case PSU_FAULT_OVP:
    return "OVP";
  case PSU_FAULT_OTP:
    return "OTP";
  case PSU_FAULT_NTC:
    return "NTC";
  case PSU_FAULT_INA237:
    return "I2C";
  case PSU_FAULT_DETACH:
    return "USB";
  case PSU_FAULT_SRC_ALERT:
    return "SRC";
  default:
    return "ERR";
  }
}

/* ---- Public Lifecycle ---- */

void display_init(void) {
  memset(&lcd_inst, 0, sizeof(lcd_inst));

  lcd_inst.spi_hal = &hspi1;
  lcd_inst.reset_port = TFT_RST_PORT;
  lcd_inst.reset_pin = TFT_RST_PIN;
  lcd_inst.tft_select_port = TFT_CS_PORT;
  lcd_inst.tft_select_pin = TFT_CS_PIN;
  lcd_inst.data_command_port = TFT_DC_PORT;
  lcd_inst.data_command_pin = TFT_DC_PIN;
  lcd_inst.orientation = isoLandscape;
  lcd_inst.touch_support = itsNotSupported;
  lcd_inst.screen_size.width = 320;
  lcd_inst.screen_size.height = 240;

  extern void ili9341_init_static(ili9341_t * lcd);
  ili9341_init_static(lcd);

  ili9341_fill_screen(lcd, C_BG);
}

/* ---- Boot Diagnostics Screen ---- */

void display_show_boot_and_i2c_scan(const i2c_scan_result_t *scan, bool ina_ok,
                                    bool husb_ok, bool ntc_ok, int16_t ntc_c10,
                                    bool vbus_ok, uint32_t vbus_mv) {
  ili9341_fill_screen(lcd, C_BG);

  ili9341_fill_rect(lcd, C_CARD, 0, 0, 320, 24);
  ili9341_fill_rect(lcd, C_BORDER, 0, 23, 320, 1);
  draw_text(8, 7, "PD-PRO 48V EPR", C_CYAN, C_CARD, &FONT_UI_SMALL);
  draw_text(210, 7, "POST", C_MUTED, C_CARD, &FONT_UI_SMALL);

  draw_card(4, 28, 312, 92, C_CARD, C_BORDER);
  draw_text(12, 34, "PERIPHERAL CHECK", C_CYAN, C_CARD, &FONT_UI_SMALL);

  char buf[48];
  if (!scan || scan->count == 0) {
    draw_text(12, 54, "No I2C devices detected!", C_RED, C_CARD,
              &FONT_UI_SMALL);
  } else {
    for (uint8_t i = 0; i < scan->count && i < 4; i++) {
      uint16_t y = (uint16_t)(50 + (i * 16));
      snprintf(buf, sizeof(buf), "[0x%02X] %-22s [OK]", scan->devices[i].addr,
               scan->devices[i].name ? scan->devices[i].name : "Device");
      draw_text(12, y, buf, C_GREEN, C_CARD, &FONT_UI_SMALL);
    }
  }

  draw_card(4, 124, 312, 112, C_CARD, C_BORDER);
  draw_text(12, 130, "SUBSYSTEM CHECK", C_CYAN, C_CARD, &FONT_UI_SMALL);

  draw_text(12, 148, "INA237 (0x40):", C_TEXT, C_CARD, &FONT_UI_SMALL);
  draw_text(254, 148, ina_ok ? "[PASS]" : "[FAIL]", ina_ok ? C_GREEN : C_RED,
            C_CARD, &FONT_UI_SMALL);

  draw_text(12, 164, "HUSB238A PD/EPR:", C_TEXT, C_CARD, &FONT_UI_SMALL);
  draw_text(254, 164, husb_ok ? "[PASS]" : "[FAIL]", husb_ok ? C_GREEN : C_RED,
            C_CARD, &FONT_UI_SMALL);

  if (ntc_ok) {
    snprintf(buf, sizeof(buf), "NTC Temp: %d.%d C", ntc_c10 / 10,
             abs(ntc_c10 % 10));
  } else {
    snprintf(buf, sizeof(buf), "NTC Temp: OPEN/SHORT");
  }
  draw_text(12, 180, buf, ntc_ok ? C_TEXT : C_RED, C_CARD, &FONT_UI_SMALL);
  draw_text(254, 180, ntc_ok ? "[PASS]" : "[FAIL]", ntc_ok ? C_GREEN : C_RED,
            C_CARD, &FONT_UI_SMALL);

  snprintf(buf, sizeof(buf), "VIN: %u.%02u V", (unsigned)(vbus_mv / 1000UL),
           (unsigned)((vbus_mv % 1000UL) / 10UL));
  draw_text(12, 196, buf, vbus_ok ? C_TEXT : C_RED, C_CARD, &FONT_UI_SMALL);
  draw_text(254, 196, vbus_ok ? "[PASS]" : "[FAIL]", vbus_ok ? C_GREEN : C_RED,
            C_CARD, &FONT_UI_SMALL);
}

void display_show_capabilities(const husb238a_caps_t *caps) {
  ili9341_fill_screen(lcd, C_BG);

  ili9341_fill_rect(lcd, C_CARD, 0, 0, 320, 24);
  ili9341_fill_rect(lcd, C_BORDER, 0, 23, 320, 1);
  draw_text(8, 7, "SOURCE CAPABILITIES", C_CYAN, C_CARD, &FONT_UI_SMALL);
  if (caps && caps->epr_mode_capable) {
    draw_text(224, 7, "[USB PD 3.1]", C_VIOLET, C_CARD, &FONT_UI_SMALL);
  } else {
    draw_text(224, 7, "[USB PD SPR]", C_AMBER, C_CARD, &FONT_UI_SMALL);
  }

  draw_card(4, 28, 312, 98, C_CARD, C_BORDER);
  draw_text(12, 34, "FIXED VOLTAGE RAILS", C_CYAN, C_CARD, &FONT_UI_SMALL);

  char buf[48];
  uint8_t row = 0;
  if (caps) {
    for (uint8_t i = 0; i < HUSB_FIXED_COUNT; i++) {
      if (caps->fixed_pdos[i].detected) {
        uint16_t x = (row % 2 == 0) ? 12 : 164;
        uint16_t y = (uint16_t)(50 + ((row / 2) * 18));
        snprintf(buf, sizeof(buf), "%2uV @ %u.%uA %s",
                 caps->fixed_pdos[i].voltage_mv / 1000U,
                 caps->fixed_pdos[i].current_ma / 1000U,
                 (caps->fixed_pdos[i].current_ma % 1000U) / 100U,
                 caps->fixed_pdos[i].is_epr ? "(EPR)" : "");
        draw_text(x, y, buf, caps->fixed_pdos[i].is_epr ? C_VIOLET : C_TEXT,
                  C_CARD, &FONT_UI_SMALL);
        row++;
      }
    }
  }
  if (row == 0) {
    draw_text(12, 54, "Default 5V Type-C Power Source", C_AMBER, C_CARD,
              &FONT_UI_SMALL);
  }

  draw_card(4, 130, 312, 106, C_CARD, C_BORDER);
  draw_text(12, 136, "PROGRAMMABLE (PPS / AVS)", C_CYAN, C_CARD,
            &FONT_UI_SMALL);

  uint8_t p_row = 0;
  if (caps) {
    for (uint8_t p = 0; p < 3 && p_row < 4; p++) {
      if (caps->pps_pdos[p].detected) {
        uint16_t y = (uint16_t)(152 + (p_row * 18));
        snprintf(buf, sizeof(buf), "PPS%u: %u.%u-%2u.%uV (Max %u.%uA)", p + 1U,
                 caps->pps_pdos[p].min_mv / 1000U,
                 (caps->pps_pdos[p].min_mv % 1000U) / 100U,
                 caps->pps_pdos[p].max_mv / 1000U,
                 (caps->pps_pdos[p].max_mv % 1000U) / 100U,
                 caps->pps_pdos[p].max_current_ma / 1000U,
                 (caps->pps_pdos[p].max_current_ma % 1000U) / 100U);
        draw_text(12, y, buf, C_AMBER, C_CARD, &FONT_UI_SMALL);
        p_row++;
      }
    }
    if (caps->avs_pdo.detected && p_row < 4) {
      uint16_t y = (uint16_t)(152 + (p_row * 18));
      snprintf(buf, sizeof(buf), "SPR AVS: %u-%uV (Max %uW)",
               caps->avs_pdo.min_mv / 1000U, caps->avs_pdo.max_mv / 1000U,
               caps->avs_pdo.max_pdp_w);
      draw_text(12, y, buf, C_CYAN, C_CARD, &FONT_UI_SMALL);
      p_row++;
    }
    if (caps->epr_avs_pdo.detected && p_row < 4) {
      uint16_t y = (uint16_t)(152 + (p_row * 18));
      snprintf(buf, sizeof(buf), "EPR AVS: %u-%uV (Max %uW)",
               caps->epr_avs_pdo.min_mv / 1000U,
               caps->epr_avs_pdo.max_mv / 1000U, caps->epr_avs_pdo.max_pdp_w);
      draw_text(12, y, buf, C_VIOLET, C_CARD, &FONT_UI_SMALL);
      p_row++;
    }
  }
  if (p_row == 0) {
    draw_text(12, 154, "No PPS / AVS modes advertised", C_MUTED, C_CARD,
              &FONT_UI_SMALL);
  }
}

/* ---- Bottom Deck Partial-Redraw Primitives ---- */

static void render_rail_pill(const husb238a_caps_t *caps, uint8_t idx,
                             bool focused, uint8_t custom_prof_idx) {
  if (idx >= 10U)
    return;

  static const char *rail_labels[10] = {"5V",  "9V",  "12V", "15V", "20V",
                                        "28V", "36V", "48V", "PPS", "PRESET"};

  uint8_t r = idx / 5U;
  uint8_t c = idx % 5U;
  uint16_t px = (uint16_t)(10 + c * 61);
  uint16_t py = (uint16_t)(168 + r * 32);
  const uint16_t pw = 56, ph = 28;

  bool is_pps = (idx == 8);
  bool is_preset = (idx == 9);
  bool is_epr = (idx >= 5 && idx <= 7);
  bool det = false;
  bool act = false;

  char sub[10] = "--";
  if (idx < 8) {
    det = caps && caps->fixed_pdos[idx].detected;
    act = is_fixed_pdo_active(caps, idx);
    if (det) {
      uint16_t ma = caps->fixed_pdos[idx].current_ma;
      snprintf(sub, sizeof(sub), "%u.%uA", ma / 1000U, (ma % 1000U) / 100U);
    }
  } else if (is_pps) {
    det = caps && (caps->pps_count > 0);
    act = caps && (caps->contract_code >= 0x06 && caps->contract_code <= 0x08);
    if (det) {
      snprintf(sub, sizeof(sub), "%u PROF", caps->pps_count);
    }
  } else {
    det = caps && (caps->pps_count > 0);
    if (det) {
      snprintf(sub, sizeof(sub), "P%02u", custom_prof_idx + 1U);
    }
  }

  ili9341_color_t bg = C_PILL, bd = C_BORDER, fg1 = C_TEXT, fg2 = C_MUTED;
  if (!det) {
    bg = C_PILL_OFF;
    bd = C_PILL;
    fg1 = C_DIM;
    fg2 = C_DIM;
  } else if (act) {
    bg = is_pps ? C_AMBER : (is_epr ? C_VIOLET : C_CYAN);
    bd = bg;
    fg1 = C_BG;
    fg2 = C_BG;
  } else if (is_epr) {
    bg = C_EPR_BG;
    bd = C_EPR_BD;
    fg1 = C_VIOLET_LT;
    fg2 = C_VIOLET;
  } else if (is_pps) {
    bg = C_PPS_BG;
    bd = C_PPS_BD;
    fg1 = C_AMBER_LT;
    fg2 = C_AMBER;
  } else if (is_preset) {
    bg = C_PRE_BG;
    bd = C_PRE_BD;
    fg1 = C_CYAN;
    fg2 = C_MUTED;
  }

  ili9341_fill_rect(lcd, bg, px, py, pw, ph);
  if (focused) {
    draw_rect_thick(px, py, pw, ph, C_CURSOR);
  } else {
    ili9341_draw_rect(lcd, bd, px, py, pw, ph);
  }

  draw_text_centered(px, pw, (uint16_t)(py + 3), rail_labels[idx], fg1, bg,
                     &FONT_UI_SMALL);
  draw_text_centered(px, pw, (uint16_t)(py + 15), sub, fg2, bg, &FONT_UI_SMALL);
}

static void render_pps_select_card(const husb238a_caps_t *caps, uint8_t p,
                                   bool sel) {
  if (p >= 3U)
    return;
  char buf[24];
  uint16_t cx = (uint16_t)(10 + p * 102);
  bool det = caps && caps->pps_pdos[p].detected;
  bool active = caps && (caps->contract_code == (uint8_t)(HUSB_SEL_PPS1 + p));

  ili9341_color_t bg = !det ? C_PILL_OFF : (sel ? C_PPS_BG : C_PILL);
  ili9341_color_t bd =
      sel ? C_CURSOR : (active ? C_AMBER : (det ? C_PPS_BD : C_PILL));

  ili9341_fill_rect(lcd, bg, cx, 170, 96, 58);
  if (sel)
    draw_rect_thick(cx, 170, 96, 58, bd);
  else
    ili9341_draw_rect(lcd, bd, cx, 170, 96, 58);

  snprintf(buf, sizeof(buf), "PPS %u%s", p + 1U, active ? " *" : "");
  draw_text_centered(cx, 96, 175, buf,
                     det ? (sel ? C_AMBER_LT : C_AMBER) : C_DIM, bg,
                     &FONT_UI_SMALL);

  if (det) {
    snprintf(buf, sizeof(buf), "%u.%u-%uV", caps->pps_pdos[p].min_mv / 1000U,
             (caps->pps_pdos[p].min_mv % 1000U) / 100U,
             caps->pps_pdos[p].max_mv / 1000U);
    draw_text_centered(cx, 96, 193, buf, C_TEXT, bg, &FONT_UI_SMALL);
    snprintf(buf, sizeof(buf), "Max %u.%uA",
             caps->pps_pdos[p].max_current_ma / 1000U,
             (caps->pps_pdos[p].max_current_ma % 1000U) / 100U);
    draw_text_centered(cx, 96, 211, buf, C_MUTED, bg, &FONT_UI_SMALL);
  } else {
    draw_text_centered(cx, 96, 196, "-- N/A --", C_DIM, bg, &FONT_UI_SMALL);
  }
}

static void render_pps_tune_card(const husb238a_caps_t *caps,
                                 uint8_t pps_profile_idx, uint8_t f, bool sel,
                                 bool edit, uint16_t pps_target_mv,
                                 uint16_t pps_target_ma, uint16_t pps_step_mv) {
  if (f >= 3U)
    return;
  char buf[24];
  uint16_t cx = (uint16_t)(10 + f * 102);

  uint16_t min_v = (caps && caps->pps_count > 0 && pps_profile_idx < 3)
                       ? caps->pps_pdos[pps_profile_idx].min_mv
                       : 3300;
  uint16_t max_v = (caps && caps->pps_count > 0 && pps_profile_idx < 3)
                       ? caps->pps_pdos[pps_profile_idx].max_mv
                       : 21000;
  uint16_t max_i = (caps && caps->pps_count > 0 && pps_profile_idx < 3)
                       ? caps->pps_pdos[pps_profile_idx].max_current_ma
                       : 3000;

  ili9341_color_t bg = edit ? C_PPS_BG : C_PILL;
  ili9341_color_t bd = edit ? C_CURSOR : (sel ? C_CYAN : C_BORDER);
  ili9341_color_t lfg = edit ? C_AMBER_LT : (sel ? C_CYAN : C_MUTED);

  ili9341_fill_rect(lcd, bg, cx, 170, 96, 58);
  if (sel)
    draw_rect_thick(cx, 170, 96, 58, bd);
  else
    ili9341_draw_rect(lcd, bd, cx, 170, 96, 58);

  if (f == 0) {
    draw_text_centered(cx, 96, 175, edit ? "VOLT *" : "TARGET VOLT", lfg, bg,
                       &FONT_UI_SMALL);
    snprintf(buf, sizeof(buf), "%2u.%02uV", pps_target_mv / 1000U,
             (pps_target_mv % 1000U) / 10U);
    draw_text_centered(cx, 96, 191, buf, C_TEXT, bg, &FONT_UI_MEDIUM);
    snprintf(buf, sizeof(buf), "%u.%u-%u.%uV", min_v / 1000U,
             (min_v % 1000U) / 100U, max_v / 1000U, (max_v % 1000U) / 100U);
    draw_text_centered(cx, 96, 213, buf, C_AMBER, bg, &FONT_UI_SMALL);
  } else if (f == 1) {
    draw_text_centered(cx, 96, 175, edit ? "CURR *" : "CURR LIMIT", lfg, bg,
                       &FONT_UI_SMALL);
    snprintf(buf, sizeof(buf), "%u.%02uA", pps_target_ma / 1000U,
             (pps_target_ma % 1000U) / 10U);
    draw_text_centered(cx, 96, 191, buf, C_TEXT, bg, &FONT_UI_MEDIUM);
    snprintf(buf, sizeof(buf), "Max %u.%uA", max_i / 1000U,
             (max_i % 1000U) / 100U);
    draw_text_centered(cx, 96, 213, buf, C_MUTED, bg, &FONT_UI_SMALL);
  } else {
    draw_text_centered(cx, 96, 175, edit ? "STEP *" : "STEP SIZE", lfg, bg,
                       &FONT_UI_SMALL);
    snprintf(buf, sizeof(buf), "%4umV", pps_step_mv);
    draw_text_centered(cx, 96, 191, buf, C_CYAN, bg, &FONT_UI_MEDIUM);
    draw_text_centered(cx, 96, 213, "20mV..1V", C_MUTED, bg, &FONT_UI_SMALL);
  }
}

static uint8_t custom_window_start(uint8_t custom_prof_idx) {
  uint8_t start_p =
      (custom_prof_idx > 1U) ? (uint8_t)(custom_prof_idx - 1U) : 0U;
  if (start_p > (CUSTOM_PROFILE_COUNT - 3U)) {
    start_p = (uint8_t)(CUSTOM_PROFILE_COUNT - 3U);
  }
  return start_p;
}

static void render_custom_card(uint8_t slot, uint8_t idx, bool sel) {
  if (slot >= 3U || idx >= CUSTOM_PROFILE_COUNT)
    return;
  char buf[24];
  uint16_t cx = (uint16_t)(10 + slot * 102);

  ili9341_color_t bg = sel ? C_PRE_BG : C_PILL;
  ili9341_color_t bd = sel ? C_CURSOR : C_BORDER;

  ili9341_fill_rect(lcd, bg, cx, 170, 96, 58);
  if (sel)
    draw_rect_thick(cx, 170, 96, 58, bd);
  else
    ili9341_draw_rect(lcd, bd, cx, 170, 96, 58);

  snprintf(buf, sizeof(buf), "PRESET P%02u", idx + 1U);
  draw_text_centered(cx, 96, 175, buf, sel ? C_CYAN : C_MUTED, bg,
                     &FONT_UI_SMALL);

  uint16_t v = g_settings.profiles[idx].voltage_mv;
  uint16_t c = g_settings.profiles[idx].current_ma;
  snprintf(buf, sizeof(buf), "%2u.%02uV", v / 1000U, (v % 1000U) / 10U);
  draw_text_centered(cx, 96, 191, buf, C_TEXT, bg, &FONT_UI_MEDIUM);
  snprintf(buf, sizeof(buf), "%u.%02u A", c / 1000U, (c % 1000U) / 10U);
  draw_text_centered(cx, 96, 213, buf, C_AMBER, bg, &FONT_UI_SMALL);
}

static void render_fault_banner(psu_fault_t fault_code, uint32_t detail) {
  ili9341_fill_rect(lcd, C_FAULT_DK, 4, 150, 312, 86);
  draw_rect_thick(4, 150, 312, 86, C_RED);
  ili9341_fill_rect(lcd, C_FAULT_BG, 6, 152, 308, 18);

  const char *title = "! PROTECTION TRIPPED !";
  char line1[44] = "";

  switch (fault_code) {
  case PSU_FAULT_OCP:
    title = "! OVER-CURRENT PROTECTION !";
    snprintf(line1, sizeof(line1), "Peak: %u.%03u A  (Limit: %u.%02u A)",
             (unsigned)(detail / 1000UL), (unsigned)(detail % 1000UL),
             g_settings.ocp_limit_ma / 1000U,
             (g_settings.ocp_limit_ma % 1000U) / 10U);
    break;
  case PSU_FAULT_OVP:
    title = "! OVER-VOLTAGE PROTECTION !";
    snprintf(line1, sizeof(line1), "Measured VBUS: %u.%02u V (OVP)",
             (unsigned)(detail / 1000UL), (unsigned)((detail % 1000UL) / 10UL));
    break;
  case PSU_FAULT_OTP:
    title = "! OVER-TEMPERATURE FAULT !";
    snprintf(line1, sizeof(line1), "Temp: %u.%u C  (Limit: %d C)",
             (unsigned)(detail / 10UL), (unsigned)(detail % 10UL),
             g_settings.otp_threshold_c);
    break;
  case PSU_FAULT_NTC:
    title = "! NTC THERMISTOR FAULT !";
    snprintf(line1, sizeof(line1), "PA5 sensor open or shorted");
    break;
  case PSU_FAULT_INA237:
    title = "! INA237 I2C SENSOR FAULT !";
    snprintf(line1, sizeof(line1), "Power monitor communication lost");
    break;
  case PSU_FAULT_DETACH:
    title = "! USB-C SOURCE DETACHED !";
    snprintf(line1, sizeof(line1), "Input power or PD link dropped");
    break;
  case PSU_FAULT_SRC_ALERT:
    title = "! USB-C SOURCE ALERT !";
    snprintf(line1, sizeof(line1), "Adapter reported OVP/OCP/OTP");
    break;
  default:
    break;
  }

  draw_text_centered(6, 308, 156, title, C_TEXT, C_FAULT_BG, &FONT_UI_SMALL);
  draw_text(14, 176, line1, C_FAULT_LT, C_FAULT_DK, &FONT_UI_SMALL);
  draw_text(14, 192, "Output isolated (LOAD OFF).", C_TEXT, C_FAULT_DK,
            &FONT_UI_SMALL);

  draw_card(12, 210, 296, 18, C_CARD, C_RED);
  draw_text_centered(12, 296, 214, "Press LOAD button to clear fault",
                     C_FAULT_LT, C_CARD, &FONT_UI_SMALL);
}

static void render_bottom_deck_full(
    const husb238a_caps_t *caps, psu_fault_t fault_code, uint32_t fault_detail,
    uint8_t focus_idx, uint8_t ui_mode, uint8_t pps_profile_idx,
    uint8_t pps_field_idx, bool pps_field_editing, uint16_t pps_target_mv,
    uint16_t pps_target_ma, uint16_t pps_step_mv, uint8_t custom_prof_idx) {
  if (fault_code != PSU_FAULT_NONE) {
    render_fault_banner(fault_code, fault_detail);
    return;
  }

  draw_card(4, 150, 312, 86, C_CARD, C_BORDER);
  char buf[32];

  if (ui_mode == 2) {
    snprintf(buf, sizeof(buf), "PPS LIVE TUNE (P%u)", pps_profile_idx + 1U);
    draw_text(10, 154, buf, C_AMBER, C_CARD, &FONT_UI_SMALL);
    draw_text(176, 154,
              pps_field_editing ? "Knob:Adj Click:OK  " : "Click:Edit Dbl:Back",
              pps_field_editing ? C_AMBER : C_MUTED, C_CARD, &FONT_UI_SMALL);
    for (uint8_t f = 0; f < 3; f++) {
      render_pps_tune_card(caps, pps_profile_idx, f, (pps_field_idx == f),
                           (pps_field_idx == f && pps_field_editing),
                           pps_target_mv, pps_target_ma, pps_step_mv);
    }
    return;
  }

  if (ui_mode == 1) {
    draw_text(10, 154, "SELECT PPS PROFILE", C_AMBER, C_CARD, &FONT_UI_SMALL);
    draw_text(176, 154, "Click:Pick Dbl:Back", C_MUTED, C_CARD, &FONT_UI_SMALL);
    for (uint8_t p = 0; p < 3; p++) {
      render_pps_select_card(caps, p, (p == pps_profile_idx));
    }
    return;
  }

  if (ui_mode == 3) {
    draw_text(10, 154, "CUSTOM PROFILES", C_CYAN, C_CARD, &FONT_UI_SMALL);
    draw_text(176, 154, "Click:Load Dbl:Back", C_MUTED, C_CARD, &FONT_UI_SMALL);

    uint8_t start_p = custom_window_start(custom_prof_idx);
    for (uint8_t k = 0; k < 3; k++) {
      uint8_t idx = (uint8_t)(start_p + k);
      render_custom_card(k, idx, (idx == custom_prof_idx));
    }
    return;
  }

  /* State A: Browse Mode — Full-Width 5x2 Rail Grid */
  draw_text(10, 154, "OUTPUT RAILS", C_CYAN, C_CARD, &FONT_UI_SMALL);
  draw_text(176, 154, "Turn:Pick Click:Set", C_MUTED, C_CARD, &FONT_UI_SMALL);
  for (uint8_t i = 0; i < 10; i++) {
    render_rail_pill(caps, i, (i == focus_idx), custom_prof_idx);
  }
}

/* ---- Live Dashboard Init & Partial Update ---- */

void display_init_dashboard(const husb238a_caps_t *caps, uint8_t focus_idx) {
  ili9341_fill_screen(lcd, C_BG);

  /* 1. Top Status Bar (0, 0, 320, 24) — INA237 badge removed cleanly */
  ili9341_fill_rect(lcd, C_CARD, 0, 0, 320, 24);
  ili9341_fill_rect(lcd, C_BORDER, 0, 23, 320, 1);
  draw_text(116, 7, "VIN", C_MUTED, C_CARD, &FONT_UI_SMALL);

  /* 2. Left Hero Telemetry Card (4, 28, 206, 118) */
  draw_card(4, 28, 206, 118, C_CARD, C_BORDER);
  draw_text(113, 41, "V", C_MUTED, C_CARD, &FONT_UI_MEDIUM);
  draw_text(113, 73, "A", C_MUTED, C_CARD, &FONT_UI_MEDIUM);
  ili9341_fill_rect(lcd, C_TRACK, 12, 98, 190, 8);
  ili9341_fill_rect(lcd, C_BORDER, 12, 112, 190, 1);
  draw_text(82, 125, "W", C_MUTED, C_CARD, &FONT_UI_SMALL);

  /* 3. Right Output & Session Card (214, 28, 102, 118) */
  draw_card(214, 28, 102, 118, C_CARD, C_BORDER);
  ili9341_fill_rect(lcd, C_BORDER, 220, 85, 90, 1);

  /* Reset all partial-update caches */
  cached_vbus[0] = cached_curr[0] = cached_pwr[0] = cached_pwr_pct[0] = '\0';
  cached_set[0] = cached_cap[0] = cached_ocp[0] = cached_ocp_pct[0] = '\0';
  cached_vin[0] = cached_temp[0] = cached_ah[0] = cached_wh[0] = '\0';
  cached_time[0] = cached_proto_sub[0] = '\0';

  cached_bar_px = 0xFFFF;
  cached_bar_color = 0xFFFF;
  cached_v_color = 0xFFFF;
  cached_c_color = 0xFFFF;
  cached_temp_color = 0xFFFF;
  cached_proto_kind = 0xFF;
  cached_tile_state = 0xFF;
  cached_focus_idx = focus_idx;
  cached_contract_code = caps ? caps->contract_code : 0U;
  cached_ui_mode = 0U;
  cached_pps_prof = 0xFF;
  cached_pps_field = 0xFF;
  cached_pps_edit = false;
  cached_pps_mv = 0;
  cached_pps_ma = 0;
  cached_pps_step = 0;
  cached_cust_prof = 0U;
  cached_cust_start = 0xFF;
  cached_caps_sig = caps ? caps->caps_signature : 0UL;
  cached_fault_code = PSU_FAULT_NONE;
  cached_fault_detail = 0UL;

  render_bottom_deck_full(caps, PSU_FAULT_NONE, 0, focus_idx, 0, 0, 0, false,
                          5000, 3000, 100, 0);
}

void display_update_dashboard(
    uint32_t vbus_mv, int32_t current_ma, uint32_t power_mw, int16_t temp_c10,
    uint32_t adc_vbus_mv, const husb238a_caps_t *caps, bool load_on,
    psu_fault_t fault_code, uint32_t fault_detail, uint8_t focus_idx,
    uint8_t ui_mode, uint8_t pps_profile_idx, uint8_t pps_field_idx,
    bool pps_field_editing, uint16_t pps_target_mv, uint16_t pps_target_ma,
    uint16_t pps_step_mv, uint32_t ah_mah, uint32_t wh_mwh, uint32_t time_sec,
    uint8_t custom_prof_idx) {
  char buf[32];

  bool is_epr = caps && (caps->in_epr_mode || (caps->contract_code >= 0x0A &&
                                               caps->contract_code <= 0x0D));
  bool is_pps =
      caps && (caps->contract_code >= 0x06 && caps->contract_code <= 0x09);

  /* ---- 1. Top Status Bar ---- */
  uint8_t proto_kind =
      (!caps || !caps->attached) ? 3 : (is_epr ? 2 : (is_pps ? 1 : 0));
  if (proto_kind != cached_proto_kind) {
    cached_proto_kind = proto_kind;
    ili9341_color_t pbg = (proto_kind == 2)   ? C_VIOLET
                          : (proto_kind == 1) ? C_AMBER
                          : (proto_kind == 0) ? C_CYAN
                                              : C_RED;
    const char *ptag = (proto_kind == 2)   ? "EPR"
                       : (proto_kind == 1) ? "PPS"
                       : (proto_kind == 0) ? "SPR"
                                           : "N/C";
    ili9341_fill_rect(lcd, pbg, 6, 4, 28, 16);
    draw_text_centered(6, 28, 7, ptag, C_BG, pbg, &FONT_UI_SMALL);
  }

  uint16_t c_mv = (caps && caps->attached) ? caps->contract_voltage_mv : 0U;
  uint16_t c_ma = (caps && caps->attached) ? caps->contract_current_ma : 0U;
  if (is_pps && c_mv == 0U)
    c_mv = pps_target_mv;
  if (caps && caps->attached) {
    snprintf(buf, sizeof(buf), "%2uV %u.%uA ", c_mv / 1000U, c_ma / 1000U,
             (c_ma % 1000U) / 100U);
  } else {
    snprintf(buf, sizeof(buf), "No USB-C  ");
  }
  if (strcmp(buf, cached_proto_sub) != 0) {
    strncpy(cached_proto_sub, buf, sizeof(cached_proto_sub) - 1U);
    draw_text(38, 7, buf, C_TEXT, C_CARD, &FONT_UI_SMALL);
  }

  snprintf(buf, sizeof(buf), "%2u.%uV ", (unsigned)(adc_vbus_mv / 1000UL),
           (unsigned)((adc_vbus_mv % 1000UL) / 100UL));
  if (strcmp(buf, cached_vin) != 0) {
    strncpy(cached_vin, buf, sizeof(cached_vin) - 1U);
    draw_text(142, 7, buf, C_TEXT, C_CARD, &FONT_UI_SMALL);
  }

  bool ntc_err = (temp_c10 <= -200 || temp_c10 == ANALOG_NTC_FAULT_TEMP);
  int16_t otp_10 = (int16_t)(g_settings.otp_threshold_c * 10);
  ili9341_color_t t_col =
      ntc_err ? C_RED
              : (temp_c10 >= otp_10
                     ? C_RED
                     : (temp_c10 >= (otp_10 - 120) ? C_AMBER : C_GREEN));
  if (ntc_err) {
    snprintf(buf, sizeof(buf), "NTC ERR ");
  } else {
    snprintf(buf, sizeof(buf), "%2d.%dC  ", temp_c10 / 10, abs(temp_c10 % 10));
  }
  if (strcmp(buf, cached_temp) != 0 || t_col != cached_temp_color) {
    strncpy(cached_temp, buf, sizeof(cached_temp) - 1U);
    cached_temp_color = t_col;
    draw_text(196, 7, buf, t_col, C_CARD, &FONT_UI_SMALL);
  }

  /* ---- 2. Left Hero Telemetry Card ---- */
  if (current_ma < 0)
    current_ma = 0;

  ili9341_color_t v_col =
      (!load_on || fault_code != PSU_FAULT_NONE)
          ? C_MUTED
          : (is_epr ? C_VIOLET : (is_pps ? C_AMBER : C_CYAN));
  snprintf(buf, sizeof(buf), "%2u.%03u", (unsigned)(vbus_mv / 1000UL),
           (unsigned)(vbus_mv % 1000UL));
  if (strcmp(buf, cached_vbus) != 0 || v_col != cached_v_color) {
    strncpy(cached_vbus, buf, sizeof(cached_vbus) - 1U);
    cached_v_color = v_col;
    draw_text(12, 34, buf, v_col, C_CARD, &FONT_UI_LARGE);
  }

  snprintf(buf, sizeof(buf), "SET %2u.%uV ", c_mv / 1000U,
           (c_mv % 1000U) / 100U);
  if (strcmp(buf, cached_set) != 0) {
    strncpy(cached_set, buf, sizeof(cached_set) - 1U);
    draw_text(132, 36, buf, C_MUTED, C_CARD, &FONT_UI_SMALL);
  }

  uint32_t max_w = ((uint32_t)c_mv * c_ma) / 1000000UL;
  if (max_w == 0)
    max_w = 15;
  snprintf(buf, sizeof(buf), "CAP %3uW  ", (unsigned)max_w);
  if (strcmp(buf, cached_cap) != 0) {
    strncpy(cached_cap, buf, sizeof(cached_cap) - 1U);
    draw_text(132, 49, buf, C_MUTED, C_CARD, &FONT_UI_SMALL);
  }

  snprintf(buf, sizeof(buf), "%2u.%03u", (unsigned)(current_ma / 1000L),
           (unsigned)(current_ma % 1000L));
  ili9341_color_t c_col =
      (!load_on || fault_code != PSU_FAULT_NONE) ? C_MUTED : C_AMBER;
  if (strcmp(buf, cached_curr) != 0 || (uint16_t)c_col != cached_c_color) {
    strncpy(cached_curr, buf, sizeof(cached_curr) - 1U);
    cached_c_color = (uint16_t)c_col;
    draw_text(12, 66, buf, c_col, C_CARD, &FONT_UI_LARGE);
  }

  uint32_t ocp_ma = (uint32_t)g_settings.ocp_limit_ma;
  if (ocp_ma == 0)
    ocp_ma = 500;
  uint32_t ocp_pct = ((uint32_t)current_ma * 100UL) / ocp_ma;
  if (ocp_pct > 100UL)
    ocp_pct = 100UL;

  snprintf(buf, sizeof(buf), "OCP %u.%02uA ", (unsigned)(ocp_ma / 1000UL),
           (unsigned)((ocp_ma % 1000UL) / 10UL));
  if (strcmp(buf, cached_ocp) != 0) {
    strncpy(cached_ocp, buf, sizeof(cached_ocp) - 1U);
    draw_text(132, 68, buf, C_MUTED, C_CARD, &FONT_UI_SMALL);
  }

  ili9341_color_t bar_col =
      (ocp_pct >= 95UL)
          ? C_RED
          : (ocp_pct >= g_settings.ocp_warn_pct ? C_AMBER : C_CYAN);
  snprintf(buf, sizeof(buf), "%3u%% %s", (unsigned)ocp_pct,
           (ocp_pct >= g_settings.ocp_warn_pct) ? "WARN" : "LOAD");
  if (strcmp(buf, cached_ocp_pct) != 0) {
    strncpy(cached_ocp_pct, buf, sizeof(cached_ocp_pct) - 1U);
    draw_text(132, 81, buf,
              (ocp_pct >= g_settings.ocp_warn_pct) ? bar_col : C_MUTED, C_CARD,
              &FONT_UI_SMALL);
  }

  uint16_t bar_px = (uint16_t)((190UL * ocp_pct) / 100UL);
  if (bar_px != cached_bar_px || bar_col != cached_bar_color) {
    cached_bar_px = bar_px;
    cached_bar_color = bar_col;
    ili9341_fill_rect(lcd, C_TRACK, 12, 98, 190, 8);
    if (bar_px > 0) {
      ili9341_fill_rect(lcd, bar_col, 12, 98, bar_px, 8);
    }
    uint16_t tick_x =
        (uint16_t)(12U + (190UL * g_settings.ocp_warn_pct) / 100UL);
    ili9341_fill_rect(lcd, C_TEXT, tick_x, 96, 1, 12);
  }

  snprintf(buf, sizeof(buf), "%3u.%02u", (unsigned)(power_mw / 1000UL),
           (unsigned)((power_mw % 1000UL) / 10UL));
  if (strcmp(buf, cached_pwr) != 0) {
    strncpy(cached_pwr, buf, sizeof(cached_pwr) - 1U);
    draw_text(12, 118, buf,
              (load_on && fault_code == PSU_FAULT_NONE) ? C_GREEN : C_MUTED,
              C_CARD, &FONT_UI_MEDIUM);
  }

  uint32_t cap_pct = ((power_mw / 1000UL) * 100UL) / max_w;
  if (cap_pct > 100UL)
    cap_pct = 100UL;
  snprintf(buf, sizeof(buf), "%3u%% OF %3uW", (unsigned)cap_pct,
           (unsigned)max_w);
  if (strcmp(buf, cached_pwr_pct) != 0) {
    strncpy(cached_pwr_pct, buf, sizeof(cached_pwr_pct) - 1U);
    draw_text(120, 125, buf, C_MUTED, C_CARD, &FONT_UI_SMALL);
  }

  /* ---- 3. Right Output Tile & Accumulators ---- */
  uint8_t tile_state = (fault_code != PSU_FAULT_NONE)
                           ? (uint8_t)(2U + (uint8_t)fault_code)
                           : (load_on ? 1U : 0U);
  if (tile_state != cached_tile_state) {
    cached_tile_state = tile_state;
    if (fault_code != PSU_FAULT_NONE) {
      ili9341_fill_rect(lcd, C_FAULT_BG, 220, 34, 90, 44);
      draw_text_centered(220, 90, 38, fault_short_tag(fault_code), C_TEXT,
                         C_FAULT_BG, &FONT_UI_LARGE);
      draw_text_centered(220, 90, 65, "TRIPPED", C_FAULT_LT, C_FAULT_BG,
                         &FONT_UI_SMALL);
    } else if (load_on) {
      ili9341_fill_rect(lcd, C_ON_BG, 220, 34, 90, 44);
      draw_text_centered(220, 90, 38, "ON", C_TEXT, C_ON_BG, &FONT_UI_LARGE);
      draw_text_centered(220, 90, 65, "OUTPUT LIVE", C_ON_SUB, C_ON_BG,
                         &FONT_UI_SMALL);
    } else {
      draw_card(220, 34, 90, 44, C_TRACK, C_BORDER);
      draw_text_centered(220, 90, 38, "OFF", C_TEXT, C_TRACK, &FONT_UI_LARGE);
      draw_text_centered(220, 90, 65, "STANDBY", C_MUTED, C_TRACK,
                         &FONT_UI_SMALL);
    }
  }

  snprintf(buf, sizeof(buf), "%2u.%03u Ah", (unsigned)(ah_mah / 1000UL),
           (unsigned)(ah_mah % 1000UL));
  if (strcmp(buf, cached_ah) != 0) {
    strncpy(cached_ah, buf, sizeof(cached_ah) - 1U);
    draw_text(224, 92, buf, C_TEXT, C_CARD, &FONT_UI_SMALL);
  }

  snprintf(buf, sizeof(buf), "%3u.%02u Wh", (unsigned)(wh_mwh / 1000UL),
           (unsigned)((wh_mwh % 1000UL) / 10UL));
  if (strcmp(buf, cached_wh) != 0) {
    strncpy(cached_wh, buf, sizeof(cached_wh) - 1U);
    draw_text(224, 108, buf, C_TEXT, C_CARD, &FONT_UI_SMALL);
  }

  uint32_t hh = time_sec / 3600UL;
  uint32_t mm = (time_sec % 3600UL) / 60UL;
  uint32_t ss = time_sec % 60UL;
  snprintf(buf, sizeof(buf), " %02u:%02u:%02u", (unsigned)hh, (unsigned)mm,
           (unsigned)ss);
  if (strcmp(buf, cached_time) != 0) {
    strncpy(cached_time, buf, sizeof(cached_time) - 1U);
    draw_text(224, 124, buf, C_MUTED, C_CARD, &FONT_UI_SMALL);
  }

  /* ---- 4. Bottom Control Deck (Fast Partial Redraws!) ---- */
  uint8_t cur_contract = caps ? caps->contract_code : 0U;
  uint32_t cur_sig = caps ? caps->caps_signature : 0UL;

  bool full_deck_needed =
      (ui_mode != cached_ui_mode) || (fault_code != cached_fault_code) ||
      (fault_code != PSU_FAULT_NONE && fault_detail != cached_fault_detail) ||
      (cur_sig != cached_caps_sig) ||
      (ui_mode == 2 && pps_profile_idx != cached_pps_prof);

  if (full_deck_needed) {
    render_bottom_deck_full(caps, fault_code, fault_detail, focus_idx, ui_mode,
                            pps_profile_idx, pps_field_idx, pps_field_editing,
                            pps_target_mv, pps_target_ma, pps_step_mv,
                            custom_prof_idx);
    if (ui_mode == 3) {
      cached_cust_start = custom_window_start(custom_prof_idx);
    }
  } else if (fault_code == PSU_FAULT_NONE) {
    if (ui_mode == 0) {
      /* Fast Path 1: Browse Mode — ONLY redraw the 2 touched rail pills (~6
       * ms)! */
      uint8_t old_foc = cached_focus_idx;
      uint8_t old_act = contract_to_pill_idx(cached_contract_code);
      uint8_t new_act = contract_to_pill_idx(cur_contract);

      if (focus_idx != old_foc) {
        if (old_foc < 10U)
          render_rail_pill(caps, old_foc, false, custom_prof_idx);
        if (focus_idx < 10U)
          render_rail_pill(caps, focus_idx, true, custom_prof_idx);
      }
      if (cur_contract != cached_contract_code) {
        if (old_act < 10U && old_act != old_foc && old_act != focus_idx) {
          render_rail_pill(caps, old_act, false, custom_prof_idx);
        }
        if (new_act < 10U && new_act != old_foc && new_act != focus_idx) {
          render_rail_pill(caps, new_act, false, custom_prof_idx);
        }
      }
      if (custom_prof_idx != cached_cust_prof && old_foc != 9U &&
          focus_idx != 9U) {
        render_rail_pill(caps, 9U, (focus_idx == 9U), custom_prof_idx);
      }
    } else if (ui_mode == 1) {
      /* Fast Path 2: PPS Select — ONLY redraw old & new selected card */
      if (pps_profile_idx != cached_pps_prof ||
          cur_contract != cached_contract_code) {
        if (cached_pps_prof < 3U)
          render_pps_select_card(caps, cached_pps_prof, false);
        if (pps_profile_idx < 3U)
          render_pps_select_card(caps, pps_profile_idx, true);
      }
    } else if (ui_mode == 2) {
      /* Fast Path 3: PPS Live Tune — ONLY redraw touched parameter card(s) */
      if (pps_field_editing != cached_pps_edit) {
        draw_text(
            176, 154,
            pps_field_editing ? "Knob:Adj Click:OK  " : "Click:Edit Dbl:Back",
            pps_field_editing ? C_AMBER : C_MUTED, C_CARD, &FONT_UI_SMALL);
        render_pps_tune_card(caps, pps_profile_idx, pps_field_idx, true,
                             pps_field_editing, pps_target_mv, pps_target_ma,
                             pps_step_mv);
      } else if (pps_field_idx != cached_pps_field) {
        if (cached_pps_field < 3U) {
          render_pps_tune_card(caps, pps_profile_idx, cached_pps_field, false,
                               false, pps_target_mv, pps_target_ma,
                               pps_step_mv);
        }
        render_pps_tune_card(caps, pps_profile_idx, pps_field_idx, true,
                             pps_field_editing, pps_target_mv, pps_target_ma,
                             pps_step_mv);
      } else if (pps_target_mv != cached_pps_mv ||
                 pps_target_ma != cached_pps_ma ||
                 pps_step_mv != cached_pps_step) {
        render_pps_tune_card(caps, pps_profile_idx, pps_field_idx, true,
                             pps_field_editing, pps_target_mv, pps_target_ma,
                             pps_step_mv);
      }
    } else if (ui_mode == 3) {
      /* Fast Path 4: Custom Profiles — partial 2-card or 3-card update without
       * erasing outer deck or header! */
      if (custom_prof_idx != cached_cust_prof) {
        uint8_t new_start = custom_window_start(custom_prof_idx);
        if (new_start == cached_cust_start) {
          /* Same sliding window: redraw ONLY old & new selected cards */
          if (cached_cust_prof >= new_start &&
              cached_cust_prof < (uint8_t)(new_start + 3U)) {
            render_custom_card((uint8_t)(cached_cust_prof - new_start),
                               cached_cust_prof, false);
          }
          render_custom_card((uint8_t)(custom_prof_idx - new_start),
                             custom_prof_idx, true);
        } else {
          /* Window slid: redraw ONLY the 3 card slots directly */
          for (uint8_t k = 0; k < 3U; k++) {
            uint8_t idx = (uint8_t)(new_start + k);
            render_custom_card(k, idx, (idx == custom_prof_idx));
          }
          cached_cust_start = new_start;
        }
      }
    }
  }

  cached_focus_idx = focus_idx;
  cached_contract_code = cur_contract;
  cached_caps_sig = cur_sig;
  cached_ui_mode = ui_mode;
  cached_fault_code = fault_code;
  cached_fault_detail = fault_detail;
  cached_pps_prof = pps_profile_idx;
  cached_pps_field = pps_field_idx;
  cached_pps_edit = pps_field_editing;
  cached_pps_mv = pps_target_mv;
  cached_pps_ma = pps_target_ma;
  cached_pps_step = pps_step_mv;
  cached_cust_prof = custom_prof_idx;
}

/* ============================================================================
 * REDESIGNED LAB-INSTRUMENT MENU & SETTINGS UI
 * Unified 24px breadcrumb top bar, card-row items with right value pills,
 * 2x5 profile card grid, and bottom key-hint strip.
 * ============================================================================
 */

static void draw_menu_badge(const char *badge, ili9341_color_t bg,
                            ili9341_color_t fg) {
  ili9341_fill_rect(lcd, bg, 248, 4, 66, 16);
  draw_text_centered(248, 66, 7, badge, fg, bg, &FONT_UI_SMALL);
}

static void draw_menu_chrome(const char *breadcrumb, const char *badge,
                             ili9341_color_t badge_bg, ili9341_color_t badge_fg,
                             const char *footer_hint) {
  ili9341_fill_screen(lcd, C_BG);

  /* Top 24px Breadcrumb Bar (matches Dashboard top bar) */
  ili9341_fill_rect(lcd, C_CARD, 0, 0, 320, 24);
  ili9341_fill_rect(lcd, C_BORDER, 0, 23, 320, 1);
  draw_text(8, 7, breadcrumb, C_CYAN, C_CARD, &FONT_UI_SMALL);
  draw_menu_badge(badge, badge_bg, badge_fg);

  /* Bottom 18px Key-Hint Bar */
  ili9341_fill_rect(lcd, C_BORDER, 0, 222, 320, 1);
  ili9341_fill_rect(lcd, C_CARD, 0, 223, 320, 17);
  draw_text_centered(0, 320, 226, footer_hint, C_MUTED, C_CARD, &FONT_UI_SMALL);
}

/* Center text inside a fixed-width space-padded buffer so every glyph cell
 * overwrites old characters in-place with zero fill_rect flicker. */
static void draw_pill_text_padded(uint16_t box_x, uint16_t box_w, uint16_t y,
                                  const char *str, uint8_t max_chars,
                                  ili9341_color_t fg, ili9341_color_t bg) {
  char padded[16];
  if (max_chars >= sizeof(padded))
    max_chars = (uint8_t)(sizeof(padded) - 1U);
  size_t len = str ? strlen(str) : 0U;
  if (len > max_chars)
    len = max_chars;
  size_t pad_l = (max_chars - len) / 2U;
  memset(padded, ' ', max_chars);
  if (len > 0U)
    memcpy(padded + pad_l, str, len);
  padded[max_chars] = '\0';
  draw_text_centered(box_x, box_w, y, padded, fg, bg, &FONT_UI_SMALL);
}

/* Draw one sleek 304xh card row with 3px left accent bar + right 92px value
 * pill */
static void draw_menu_card_row_h(uint16_t y, uint16_t h, const char *label,
                                 const char *val_str, bool is_sel, bool is_edit,
                                 bool is_action, bool is_danger) {
  ili9341_color_t accent = is_edit     ? C_AMBER
                           : is_danger ? C_RED
                           : is_action ? C_GREEN
                                       : C_CYAN;
  ili9341_color_t bg = is_sel ? C_PILL : C_CARD;
  ili9341_color_t bd = is_sel ? accent : C_BORDER;
  ili9341_color_t lfg =
      is_sel ? (is_danger ? C_FAULT_LT : (is_action ? C_GREEN : C_TEXT))
             : (is_danger ? C_RED : (is_action ? C_MUTED : C_TEXT));

  draw_card(8, y, 304, h, bg, bd);
  if (is_sel) {
    ili9341_fill_rect(lcd, accent, 9, (uint16_t)(y + 1), 3, (uint16_t)(h - 2));
  }

  uint16_t text_y = (uint16_t)(y + (h - FONT_UI_SMALL.height) / 2U);
  draw_text(18, text_y, label, lfg, bg, &FONT_UI_SMALL);

  /* Right-aligned Value Pill (x=212, w=92) */
  uint16_t pill_h = (h >= 30U) ? 20U : 18U;
  uint16_t pill_y = (uint16_t)(y + (h - pill_h) / 2U);
  ili9341_color_t pbg =
      is_edit
          ? C_AMBER
          : (is_danger && is_sel ? C_FAULT_BG : (is_sel ? C_CARD : C_TRACK));
  ili9341_color_t pbd = is_edit ? C_CURSOR : (is_sel ? accent : C_BORDER);
  ili9341_color_t pfg =
      is_edit ? C_BG
              : (is_danger && is_sel ? C_TEXT : (is_sel ? accent : C_MUTED));

  draw_card(212, pill_y, 92, pill_h, pbg, pbd);
  draw_pill_text_padded(212, 92, text_y, val_str, 11U, pfg, pbg);
}

static void draw_menu_card_row(uint16_t y, const char *label,
                               const char *val_str, bool is_sel, bool is_edit,
                               bool is_action) {
  draw_menu_card_row_h(y, 30U, label, val_str, is_sel, is_edit, is_action,
                       false);
}

/* ---- Main Settings Categories Menu (6 rows) ---- */

static void render_settings_main_row(uint8_t row_idx, bool is_sel) {
  static const char *labels[SETTINGS_MAIN_COUNT] = {
      "Power & Protection",    "Display, LED & Sound",
      "Custom Power Profiles", "About",
      "Factory Reset",         "Save & Exit to Dashboard"};
  static const char *tags[SETTINGS_MAIN_COUNT] = {"OTP / OCP >", "UI / BEEP >",
                                                  "P01 - P10 >", "INFO >",
                                                  "RESET >",     "SAVE & EXIT"};
  if (row_idx >= SETTINGS_MAIN_COUNT)
    return;

  uint16_t y = (uint16_t)(28 + (row_idx * 31));
  if (row_idx == SETTING_MAIN_EXIT)
    y = 188;

  draw_menu_card_row_h(y, 26U, labels[row_idx], tags[row_idx], is_sel, false,
                       (row_idx == SETTING_MAIN_EXIT),
                       (row_idx == SETTING_MAIN_RESET));
}

void display_init_settings(uint8_t cursor) {
  if (cursor >= SETTINGS_MAIN_COUNT)
    cursor = 0;
  draw_menu_chrome("SETTINGS", "MENU", C_PILL, C_CYAN,
                   "Turn:Select   Click:Open   Hold:Exit");
  for (uint8_t i = 0; i < SETTINGS_MAIN_COUNT; i++) {
    render_settings_main_row(i, i == cursor);
  }
}

void display_update_settings(uint8_t cursor, uint8_t prev_cursor) {
  if (cursor != prev_cursor)
    render_settings_main_row(prev_cursor, false);
  render_settings_main_row(cursor, true);
}

/* ---- Submenu: Power Settings ---- */

static void format_power_value(uint8_t row_idx, char *val, size_t sz) {
  switch (row_idx) {
  case SETTING_PWR_OTP:
    snprintf(val, sz, "%d C", g_settings.otp_threshold_c);
    break;
  case SETTING_PWR_OCP:
    snprintf(val, sz, "%u.%02u A", g_settings.ocp_limit_ma / 1000U,
             (g_settings.ocp_limit_ma % 1000U) / 10U);
    break;
  case SETTING_PWR_OCP_WARN:
    snprintf(val, sz, "%u %%", g_settings.ocp_warn_pct);
    break;
  case SETTING_PWR_VBUS_TRIM: {
    int16_t trim = g_settings.vbus_trim_mv;
    char sign = (trim < 0) ? '-' : '+';
    uint16_t abs_t = (uint16_t)((trim < 0) ? -trim : trim);
    snprintf(val, sz, "%c%u.%02u V", sign, abs_t / 1000U,
             (abs_t % 1000U) / 10U);
    break;
  }
  case SETTING_PWR_BACK:
    snprintf(val, sz, "< BACK");
    break;
  default:
    val[0] = '\0';
    break;
  }
}

static void render_settings_power_row(uint8_t row_idx, bool is_sel,
                                      bool editing) {
  if (row_idx >= SETTING_PWR_COUNT)
    return;
  uint16_t y = (uint16_t)(32 + (row_idx * 36));
  if (row_idx == SETTING_PWR_BACK)
    y = 180;

  static const char *labels[SETTING_PWR_COUNT] = {
      "OTP Temp Limit", "OCP Protect Limit", "OCP Warning Level",
      "VBUS Trim Offset", "Back to Settings"};
  char val[20] = "";
  format_power_value(row_idx, val, sizeof(val));
  bool is_back = (row_idx == SETTING_PWR_BACK);

  draw_menu_card_row(y, labels[row_idx], val, is_sel,
                     (is_sel && editing && !is_back), is_back);
}

void display_init_power_settings(void) {
  draw_menu_chrome("SETTINGS / POWER", "POWER", C_PILL, C_AMBER,
                   "Turn:Nav/Adj   Click:Edit   Dbl:Back");
  for (uint8_t i = 0; i < SETTING_PWR_COUNT; i++) {
    render_settings_power_row(i, i == 0, false);
  }
}

void display_update_power_settings(uint8_t cursor, bool editing,
                                   uint8_t prev_cursor) {
  draw_menu_badge(editing ? "EDITING" : "POWER", editing ? C_AMBER : C_PILL,
                  editing ? C_BG : C_AMBER);
  if (cursor != prev_cursor)
    render_settings_power_row(prev_cursor, false, false);
  render_settings_power_row(cursor, true, editing);
}

void display_update_power_value(uint8_t cursor) {
  if (cursor >= SETTING_PWR_BACK)
    return;
  uint16_t y = (uint16_t)(32 + (cursor * 36));
  char val[20] = "";
  format_power_value(cursor, val, sizeof(val));
  draw_pill_text_padded(212, 92, (uint16_t)(y + 10), val, 11U, C_BG, C_AMBER);
}

/* ---- Submenu: Display, Lighting & Sounds ---- */

static void format_disp_value(uint8_t row_idx, char *val, size_t sz) {
  switch (row_idx) {
  case SETTING_DISP_BACKLIGHT:
    snprintf(val, sz, "%u %%", g_settings.lcd_backlight_pct);
    break;
  case SETTING_DISP_WS2812B:
    snprintf(val, sz, "%u %%", g_settings.ws2812b_bright_pct);
    break;
  case SETTING_DISP_BEEP:
    snprintf(val, sz, "%s",
             (g_settings.buzzer_mode == 0)   ? "ALL ON"
             : (g_settings.buzzer_mode == 1) ? "ALARM"
                                             : "MUTE");
    break;
  case SETTING_DISP_BACK:
    snprintf(val, sz, "< BACK");
    break;
  default:
    val[0] = '\0';
    break;
  }
}

static void render_settings_disp_row(uint8_t row_idx, bool is_sel,
                                     bool editing) {
  if (row_idx >= SETTING_DISP_COUNT)
    return;
  uint16_t y = (uint16_t)(34 + (row_idx * 38));
  if (row_idx == SETTING_DISP_BACK)
    y = 180;

  static const char *labels[SETTING_DISP_COUNT] = {
      "LCD Backlight", "WS2812B Brightness", "Buzzer Mode", "Back to Settings"};
  char val[20] = "";
  format_disp_value(row_idx, val, sizeof(val));
  bool is_back = (row_idx == SETTING_DISP_BACK);

  draw_menu_card_row(y, labels[row_idx], val, is_sel,
                     (is_sel && editing && !is_back), is_back);
}

void display_init_disp_settings(void) {
  draw_menu_chrome("SETTINGS / DISPLAY", "UI/LED", C_PILL, C_CYAN,
                   "Turn:Nav/Adj   Click:Edit   Dbl:Back");
  for (uint8_t i = 0; i < SETTING_DISP_COUNT; i++) {
    render_settings_disp_row(i, i == 0, false);
  }
}

void display_update_disp_settings(uint8_t cursor, bool editing,
                                  uint8_t prev_cursor) {
  draw_menu_badge(editing ? "EDITING" : "UI/LED", editing ? C_AMBER : C_PILL,
                  editing ? C_BG : C_CYAN);
  if (cursor != prev_cursor)
    render_settings_disp_row(prev_cursor, false, false);
  render_settings_disp_row(cursor, true, editing);
}

void display_update_disp_value(uint8_t cursor) {
  if (cursor >= SETTING_DISP_BACK)
    return;
  uint16_t y = (uint16_t)(34 + (cursor * 38));
  char val[20] = "";
  format_disp_value(cursor, val, sizeof(val));
  draw_pill_text_padded(212, 92, (uint16_t)(y + 10), val, 11U, C_BG, C_AMBER);
}

/* ---- Submenu: Custom Power Profiles (2x5 Card Grid + Back Bar) ---- */

static void render_settings_prof_row(uint8_t row_idx, bool is_sel,
                                     uint8_t edit_field) {
  if (row_idx > CUSTOM_PROFILE_COUNT)
    return;
  char buf[16];

  if (row_idx == CUSTOM_PROFILE_COUNT) {
    /* Full-width Back Bar (x=8, y=192, w=304, h=24) */
    ili9341_color_t bg = is_sel ? C_PILL : C_CARD;
    ili9341_color_t bd = is_sel ? C_GREEN : C_BORDER;
    draw_card(8, 192, 304, 24, bg, bd);
    if (is_sel)
      ili9341_fill_rect(lcd, C_GREEN, 9, 193, 3, 22);
    draw_text_centered(8, 304, 199, "< BACK TO SETTINGS",
                       is_sel ? C_GREEN : C_MUTED, bg, &FONT_UI_SMALL);
    return;
  }

  /* 2 columns x 5 rows: P01..P05 left (x=8), P06..P10 right (x=164) */
  uint8_t col = row_idx / 5U;
  uint8_t r = row_idx % 5U;
  uint16_t cx = (col == 0) ? 8U : 164U;
  uint16_t cy = (uint16_t)(30 + (r * 32));

  bool editing = (is_sel && edit_field != 0);
  ili9341_color_t bg = is_sel ? C_PILL : C_CARD;
  ili9341_color_t bd = editing ? C_AMBER : (is_sel ? C_CYAN : C_BORDER);

  draw_card(cx, cy, 148, 28, bg, bd);
  if (is_sel) {
    ili9341_fill_rect(lcd, editing ? C_AMBER : C_CYAN, (uint16_t)(cx + 1),
                      (uint16_t)(cy + 1), 3, 26);
  }

  snprintf(buf, sizeof(buf), "P%02u", row_idx + 1U);
  draw_text((uint16_t)(cx + 7), (uint16_t)(cy + 9), buf,
            is_sel ? C_CYAN : C_MUTED, bg, &FONT_UI_SMALL);

  uint16_t v = g_settings.profiles[row_idx].voltage_mv;
  uint16_t c = g_settings.profiles[row_idx].current_ma;

  /* Voltage Pill (cx+33, w=54, h=20) */
  bool v_ed = (is_sel && edit_field == 1);
  ili9341_color_t vbg = v_ed ? C_AMBER : C_TRACK;
  ili9341_color_t vbd = v_ed ? C_CURSOR : (is_sel ? C_BORDER : C_PILL);
  ili9341_color_t vfg = v_ed ? C_BG : C_TEXT;
  draw_card((uint16_t)(cx + 33), (uint16_t)(cy + 4), 54, 20, vbg, vbd);
  snprintf(buf, sizeof(buf), "%2u.%02uV", v / 1000U, (v % 1000U) / 10U);
  draw_text_centered((uint16_t)(cx + 33), 54, (uint16_t)(cy + 9), buf, vfg, vbg,
                     &FONT_UI_SMALL);

  /* Current Pill (cx+91, w=51, h=20) */
  bool c_ed = (is_sel && edit_field == 2);
  ili9341_color_t cbg = c_ed ? C_AMBER : C_TRACK;
  ili9341_color_t cbd = c_ed ? C_CURSOR : (is_sel ? C_BORDER : C_PILL);
  ili9341_color_t cfg = c_ed ? C_BG : C_AMBER_LT;
  draw_card((uint16_t)(cx + 91), (uint16_t)(cy + 4), 51, 20, cbg, cbd);
  snprintf(buf, sizeof(buf), "%u.%02uA", c / 1000U, (c % 1000U) / 10U);
  draw_text_centered((uint16_t)(cx + 91), 51, (uint16_t)(cy + 9), buf, cfg, cbg,
                     &FONT_UI_SMALL);
}

void display_init_profile_settings(void) {
  draw_menu_chrome("SETTINGS / PROFILES", "P01-P10", C_PILL, C_AMBER,
                   "Click:Cycle V/A   Turn:Adj   Dbl:Back");
  for (uint8_t i = 0; i <= CUSTOM_PROFILE_COUNT; i++) {
    render_settings_prof_row(i, i == 0, 0);
  }
}

void display_update_profile_settings(uint8_t cursor, uint8_t edit_field,
                                     uint8_t prev_cursor) {
  const char *b =
      (edit_field == 1) ? "EDIT V" : ((edit_field == 2) ? "EDIT A" : "P01-P10");
  draw_menu_badge(b, (edit_field != 0) ? C_AMBER : C_PILL,
                  (edit_field != 0) ? C_BG : C_AMBER);
  if (cursor != prev_cursor)
    render_settings_prof_row(prev_cursor, false, 0);
  render_settings_prof_row(cursor, true, edit_field);
}

void display_update_profile_value(uint8_t cursor, uint8_t edit_field) {
  if (cursor >= CUSTOM_PROFILE_COUNT)
    return;
  uint8_t col = cursor / 5U;
  uint8_t r = cursor % 5U;
  uint16_t cx = (col == 0) ? 8U : 164U;
  uint16_t cy = (uint16_t)(30 + (r * 32));
  char buf[16];

  if (edit_field == 1U) {
    uint16_t v = g_settings.profiles[cursor].voltage_mv;
    snprintf(buf, sizeof(buf), "%2u.%02uV", v / 1000U, (v % 1000U) / 10U);
    draw_text_centered((uint16_t)(cx + 33), 54, (uint16_t)(cy + 9), buf, C_BG,
                       C_AMBER, &FONT_UI_SMALL);
  } else if (edit_field == 2U) {
    uint16_t c = g_settings.profiles[cursor].current_ma;
    snprintf(buf, sizeof(buf), "%u.%02uA", c / 1000U, (c % 1000U) / 10U);
    draw_text_centered((uint16_t)(cx + 91), 51, (uint16_t)(cy + 9), buf, C_BG,
                       C_AMBER, &FONT_UI_SMALL);
  }
}

/* ---- Submenu: About (Credits, Versions & Hardware Specs) ---- */

static void render_settings_about_row(uint8_t row_idx, bool is_sel) {
  if (row_idx >= SETTING_ABOUT_COUNT)
    return;
  uint16_t y = (row_idx == SETTING_ABOUT_ADAPTER) ? 154U : 186U;
  if (row_idx == SETTING_ABOUT_ADAPTER) {
    draw_menu_card_row_h(y, 26U, "Adapter & Cable Info", "OPEN >", is_sel,
                         false, false, false);
  } else {
    draw_menu_card_row_h(y, 26U, "Back to Settings", "< BACK", is_sel, false,
                         true, false);
  }
}

void display_init_about_settings(uint8_t cursor) {
  if (cursor >= SETTING_ABOUT_COUNT)
    cursor = 0;
  draw_menu_chrome("SETTINGS / ABOUT", "ABOUT", C_PILL, C_CYAN,
                   "Turn:Select   Click:Open   Dbl:Back");

  /* Credits & Hardware Specs Card (x=8, y=28, w=304, h=120) */
  draw_card(8, 28, 304, 120, C_CARD, C_BORDER);
  draw_text(16, 33, "PD-PRO 48V EPR", C_CYAN, C_CARD, &FONT_UI_SMALL);
  draw_text(140, 33, "SW v1.0.0 b20 | HW 1BP3", C_AMBER_LT, C_CARD,
            &FONT_UI_SMALL);
  ili9341_fill_rect(lcd, C_BORDER, 14, 46, 292, 1);

  draw_text(16, 51, "Author   dolce_st", C_TEXT, C_CARD, &FONT_UI_SMALL);
  draw_text(16, 65, "Handle   github.com/imdolce", C_MUTED, C_CARD,
            &FONT_UI_SMALL);
  ili9341_fill_rect(lcd, C_BORDER, 14, 78, 292, 1);

  draw_text(16, 83, "MCU      STM32G031G8U6 64MHz", C_TEXT, C_CARD,
            &FONT_UI_SMALL);
  draw_text(16, 97, "PD / IC  HUSB238A + TI INA237", C_TEXT, C_CARD,
            &FONT_UI_SMALL);
  draw_text(16, 111, "Power    LM5060", C_MUTED, C_CARD, &FONT_UI_SMALL);
  draw_text(16, 125, "UI       ILI9341 2.8in 320x240 + WS2812B", C_MUTED,
            C_CARD, &FONT_UI_SMALL);

  for (uint8_t i = 0; i < SETTING_ABOUT_COUNT; i++) {
    render_settings_about_row(i, i == cursor);
  }
}

void display_update_about_settings(uint8_t cursor, uint8_t prev_cursor) {
  if (cursor != prev_cursor)
    render_settings_about_row(prev_cursor, false);
  render_settings_about_row(cursor, true);
}

/* ---- Submenu: Factory Reset ---- */

static void render_settings_reset_row(uint8_t row_idx, bool is_sel) {
  if (row_idx >= SETTING_RESET_COUNT)
    return;
  if (row_idx == SETTING_RESET_CANCEL) {
    draw_menu_card_row_h(140U, 30U, "Cancel & Go Back", "< CANCEL", is_sel,
                         false, true, false);
  } else {
    draw_menu_card_row_h(178U, 30U, "Confirm Factory Reset", "RESET !", is_sel,
                         false, false, true);
  }
}

void display_init_reset_settings(uint8_t cursor) {
  if (cursor >= SETTING_RESET_COUNT)
    cursor = 0;
  draw_menu_chrome("SETTINGS / RESET", "WARNING", C_FAULT_BG, C_TEXT,
                   "Turn:Select   Click:Confirm   Dbl:Back");

  /* Warning Card (x=8, y=30, w=304, h=98) */
  draw_card(8, 30, 304, 98, C_FAULT_DK, C_RED);
  ili9341_fill_rect(lcd, C_FAULT_BG, 10, 32, 300, 18);
  draw_text_centered(10, 300, 36, "! FACTORY RESET !", C_TEXT, C_FAULT_BG,
                     &FONT_UI_SMALL);
  draw_text_centered(12, 296, 58, "Restore all settings & profiles", C_TEXT,
                     C_FAULT_DK, &FONT_UI_SMALL);
  draw_text_centered(12, 296, 74, "to factory defaults (OTP, OCP,", C_FAULT_LT,
                     C_FAULT_DK, &FONT_UI_SMALL);
  draw_text_centered(12, 296, 90, "Trim, LED, Buzzer, P01-P10)", C_FAULT_LT,
                     C_FAULT_DK, &FONT_UI_SMALL);
  draw_text_centered(12, 296, 108, "and clear Ah / Wh / timer.", C_MUTED,
                     C_FAULT_DK, &FONT_UI_SMALL);

  for (uint8_t i = 0; i < SETTING_RESET_COUNT; i++) {
    render_settings_reset_row(i, i == cursor);
  }
}

void display_update_reset_settings(uint8_t cursor, uint8_t prev_cursor) {
  if (cursor != prev_cursor)
    render_settings_reset_row(prev_cursor, false);
  render_settings_reset_row(cursor, true);
}

/* ---- Adapter & Cable Diagnostics Screen (2-Card Instrument Layout) ---- */

void display_show_adapter_info(const husb238a_adapter_info_t *info) {
  char badge[16] = "NO SRC";
  ili9341_color_t badge_bg = C_FAULT_BG;
  ili9341_color_t badge_fg = C_TEXT;

  if (info && info->attached) {
    if (info->epr_mode_capable) {
      snprintf(badge, sizeof(badge), "%uW EPR",
               (unsigned)info->max_source_power_w);
      badge_bg = info->in_epr_mode ? C_ON_BG : C_VIOLET;
      badge_fg = info->in_epr_mode ? C_TEXT : C_BG;
    } else if (info->pd_active) {
      snprintf(badge, sizeof(badge), "%uW SPR",
               (unsigned)info->max_source_power_w);
      badge_bg = C_CYAN;
      badge_fg = C_BG;
    } else {
      snprintf(badge, sizeof(badge), "5V USB");
      badge_bg = C_AMBER;
      badge_fg = C_BG;
    }
  }

  draw_menu_chrome("ADAPTER INFO", badge, badge_bg, badge_fg,
                   "Turn knob or click to return");

  if (!info || !info->attached) {
    draw_card(8, 34, 304, 178, C_CARD, C_RED);
    draw_text_centered(8, 304, 86, "NO USB-C SOURCE CONNECTED", C_RED, C_CARD,
                       &FONT_UI_SMALL);
    draw_text_centered(8, 304, 108, "Connect a USB-C PD adapter to inspect",
                       C_MUTED, C_CARD, &FONT_UI_SMALL);
    draw_text_centered(8, 304, 124, "protocol, cable & contract details.",
                       C_MUTED, C_CARD, &FONT_UI_SMALL);
    return;
  }

  char buf[48];

  /* Card 1: Source Capabilities (y=30..118, h=88) */
  draw_card(8, 30, 304, 88, C_CARD, C_BORDER);
  draw_text(16, 35, "SOURCE CAPABILITIES", C_CYAN, C_CARD, &FONT_UI_SMALL);

  snprintf(buf, sizeof(buf), "Protocol  %s (%uW)",
           info->epr_mode_capable
               ? "USB PD 3.1 EPR"
               : (info->pd_active ? "USB PD 3.0 SPR" : "Type-C 5V"),
           (unsigned)info->max_source_power_w);
  draw_text(16, 51, buf, C_TEXT, C_CARD, &FONT_UI_SMALL);

  snprintf(buf, sizeof(buf), "Fixed     %u PDOs (%u.%02uV, %u.%02uA)",
           info->fixed_count, info->max_voltage_mv / 1000U,
           (info->max_voltage_mv % 1000U) / 10U, info->max_current_ma / 1000U,
           (info->max_current_ma % 1000U) / 10U);
  draw_text(16, 66, buf, C_TEXT, C_CARD, &FONT_UI_SMALL);

  snprintf(
      buf, sizeof(buf), "PPS/AVS   %u PPS %s%s", info->pps_count,
      info->epr_avs_detected ? "| EPR AVS"
                             : (info->avs_detected ? "| AVS" : ""),
      (!info->avs_detected && !info->epr_avs_detected && info->pps_count == 0)
          ? "None"
          : "");
  draw_text(16, 81, buf, C_AMBER, C_CARD, &FONT_UI_SMALL);

  snprintf(buf, sizeof(buf), "Flags     DRP:%c DRD:%c USB:%c AC:%c",
           info->drp ? 'Y' : 'N', info->drd ? 'Y' : 'N',
           info->usb_comms ? 'Y' : 'N', info->unconstrained_pwr ? 'Y' : 'N');
  draw_text(16, 96, buf, C_MUTED, C_CARD, &FONT_UI_SMALL);

  /* Card 2: Connection & Contract (y=124..216, h=92) */
  draw_card(8, 124, 304, 92, C_CARD, C_BORDER);
  draw_text(16, 129, "CONNECTION & CONTRACT", C_CYAN, C_CARD, &FONT_UI_SMALL);

  snprintf(buf, sizeof(buf), "Cable     %s",
           info->cable_type_str ? info->cable_type_str : "Unknown");
  draw_text(16, 145, buf, C_TEXT, C_CARD, &FONT_UI_SMALL);

  snprintf(buf, sizeof(buf), "CC Level  %u.%02uA  (PD: %s)",
           info->cc_advertised_ma / 1000U,
           (info->cc_advertised_ma % 1000U) / 10U,
           info->cc_pd_busy ? "Active" : "Idle");
  draw_text(16, 160, buf, C_AMBER, C_CARD, &FONT_UI_SMALL);

  if (info->vid != 0) {
    snprintf(buf, sizeof(buf), "Vendor    VID:0x%04X  PID:0x%04X", info->vid,
             info->pid);
  } else {
    snprintf(buf, sizeof(buf), "Vendor    Not Reported");
  }
  draw_text(16, 175, buf, C_MUTED, C_CARD, &FONT_UI_SMALL);

  snprintf(buf, sizeof(buf), "Contract  %s (%u.%02uW)",
           info->contract_name ? info->contract_name : "None",
           (unsigned)(info->contract_power_mw / 1000UL),
           (unsigned)((info->contract_power_mw % 1000UL) / 10UL));
  draw_text(16, 192, buf, C_GREEN, C_CARD, &FONT_UI_SMALL);
}
