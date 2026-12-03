/* settings.c — System configuration & Flash Page 31 persistence */
#include "settings.h"
#include "system_init.h"
#include "buzzer.h"
#include "ws2812b.h"
#include <string.h>

/* Reserved top page of 64KB Flash on STM32G031 (Page 31: 0x0800F800..0x0800FFFF)
 * Protected by stm32g031g8_psu.ld (FLASH LENGTH = 62K).
 */
#define SETTINGS_FLASH_PAGE        31U
#define SETTINGS_FLASH_ADDR        0x0800F800UL
#define SETTINGS_FLASH_MAGIC       0x50535531UL  /* "PSU1" */
#define SETTINGS_FLASH_VERSION     1U

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t checksum;
    psu_settings_t data;
} __attribute__((packed)) settings_flash_record_t;

_Static_assert(sizeof(settings_flash_record_t) <= (16U * sizeof(uint64_t)),
               "settings_flash_record_t exceeds dwords[16] buffer");

psu_settings_t g_settings;

static uint16_t settings_calc_checksum(const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    uint16_t sum1 = 0;
    uint16_t sum2 = 0;
    for (size_t i = 0; i < len; i++) {
        sum1 = (uint16_t)((sum1 + p[i]) % 255U);
        sum2 = (uint16_t)((sum2 + sum1) % 255U);
    }
    return (uint16_t)((sum2 << 8) | sum1);
}

void settings_set_defaults(void)
{
    g_settings.otp_threshold_c    = 65;    /* 65 °C */
    g_settings.ocp_limit_ma       = 3500;  /* 3.50 A */
    g_settings.ocp_warn_pct       = 80;    /* 80 % of OCP */
    g_settings.buzzer_mode        = 0;     /* ALL ON */
    g_settings.lcd_backlight_pct  = 80;    /* 80 % */
    g_settings.ws2812b_bright_pct = 50;    /* 50 % */
    g_settings.vbus_trim_mv       = 0;     /* 0.00 V offset */

    static const custom_power_profile_t default_profs[CUSTOM_PROFILE_COUNT] = {
        {  5000, 3000 }, /* P01:  5.00V 3.00A */
        {  9000, 3000 }, /* P02:  9.00V 3.00A */
        { 12000, 3000 }, /* P03: 12.00V 3.00A */
        { 15000, 3000 }, /* P04: 15.00V 3.00A */
        { 20000, 3000 }, /* P05: 20.00V 3.00A */
        {  3300, 2000 }, /* P06:  3.30V 2.00A */
        {  5200, 2500 }, /* P07:  5.20V 2.50A */
        {  8400, 2000 }, /* P08:  8.40V 2.00A */
        { 12600, 2000 }, /* P09: 12.60V 2.00A */
        { 16800, 2000 }, /* P10: 16.80V 2.00A */
    };
    for (uint8_t i = 0; i < CUSTOM_PROFILE_COUNT; i++) {
        g_settings.profiles[i] = default_profs[i];
    }
}

bool settings_save(void)
{
    settings_flash_record_t record;
    memset(&record, 0, sizeof(record));
    record.magic    = SETTINGS_FLASH_MAGIC;
    record.version  = SETTINGS_FLASH_VERSION;
    record.data     = g_settings;
    record.checksum = settings_calc_checksum(&record.data, sizeof(record.data));

    /* Dirty check: skip Flash erase/program if existing record is already identical */
    const settings_flash_record_t *existing = (const settings_flash_record_t *)SETTINGS_FLASH_ADDR;
    if (memcmp(existing, &record, sizeof(record)) == 0) {
        return true;
    }

    uint64_t dwords[16];
    memset(dwords, 0xFF, sizeof(dwords));
    memcpy(dwords, &record, sizeof(record));
    size_t num_dwords = (sizeof(record) + 7U) / 8U;

    Watchdog_Refresh();
    Timer17_Pause(true);
    HAL_FLASH_Unlock();

    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_OPTVERR);
    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_FASTERR);
    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_MISERR);
    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_PGSERR);
    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_SIZERR);
    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_PGAERR);
    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_WRPERR);
    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_PROGERR);
    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_OPERR);
    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_EOP);

    FLASH_EraseInitTypeDef erase = {0};
    erase.TypeErase = FLASH_TYPEERASE_PAGES;
    erase.Banks     = FLASH_BANK_1;
    erase.Page      = SETTINGS_FLASH_PAGE;
    erase.NbPages   = 1;

    uint32_t page_error = 0;
    bool ok = (HAL_FLASHEx_Erase(&erase, &page_error) == HAL_OK);

    if (ok) {
        uint32_t addr = SETTINGS_FLASH_ADDR;
        for (size_t i = 0; i < num_dwords; i++) {
            if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_DOUBLEWORD, addr, dwords[i]) != HAL_OK) {
                ok = false;
                break;
            }
            addr += 8U;
        }
    }

    HAL_FLASH_Lock();
    Timer17_Pause(false);
    Watchdog_Refresh();

    if (!ok) return false;
    return (memcmp(existing, &record, sizeof(record)) == 0);
}

bool settings_load(void)
{
    settings_flash_record_t rec;
    memcpy(&rec, (const void *)SETTINGS_FLASH_ADDR, sizeof(rec));

    if (rec.magic != SETTINGS_FLASH_MAGIC) return false;
    if (rec.version != SETTINGS_FLASH_VERSION) return false;

    uint16_t chk = settings_calc_checksum(&rec.data, sizeof(rec.data));
    if (chk != rec.checksum) return false;

    if (rec.data.otp_threshold_c < 45 || rec.data.otp_threshold_c > 85) return false;
    if (rec.data.ocp_limit_ma < 500 || rec.data.ocp_limit_ma > 5000) return false;
    if (rec.data.ocp_warn_pct < 50 || rec.data.ocp_warn_pct > 95) return false;
    if (rec.data.buzzer_mode > 2) return false;
    if (rec.data.lcd_backlight_pct < 10 || rec.data.lcd_backlight_pct > 100) return false;
    if (rec.data.ws2812b_bright_pct > 100) return false;
    if (rec.data.vbus_trim_mv < -2000 || rec.data.vbus_trim_mv > 2000) return false;

    for (uint8_t i = 0; i < CUSTOM_PROFILE_COUNT; i++) {
        if (rec.data.profiles[i].voltage_mv < 3300 || rec.data.profiles[i].voltage_mv > 48000) return false;
        if (rec.data.profiles[i].current_ma < 500 || rec.data.profiles[i].current_ma > 5000) return false;
    }

    g_settings = rec.data;
    return true;
}

void settings_init(void)
{
    settings_set_defaults();

    if (!settings_load()) {
        settings_save();
    }

    Backlight_Set(g_settings.lcd_backlight_pct);
    ws2812b_set_brightness(g_settings.ws2812b_bright_pct);
    buzzer_set_mode(g_settings.buzzer_mode);
}

bool settings_factory_reset(void)
{
    settings_set_defaults();
    Backlight_Set(g_settings.lcd_backlight_pct);
    ws2812b_set_brightness(g_settings.ws2812b_bright_pct);
    buzzer_set_mode(g_settings.buzzer_mode);
    return settings_save();
}

void settings_handle_power_knob(uint8_t item_idx, int8_t delta)
{
    if (delta == 0) return;

    switch (item_idx) {
        case SETTING_PWR_OTP: {
            int16_t v = (int16_t)(g_settings.otp_threshold_c + (delta * 5));
            if (v < 45) v = 45;
            if (v > 85) v = 85;
            g_settings.otp_threshold_c = v;
            break;
        }
        case SETTING_PWR_OCP: {
            int32_t v = (int32_t)g_settings.ocp_limit_ma + (delta * 100);
            if (v < 500) v = 500;
            if (v > 5000) v = 5000;
            g_settings.ocp_limit_ma = (uint16_t)v;
            break;
        }
        case SETTING_PWR_OCP_WARN: {
            int16_t v = (int16_t)((int16_t)g_settings.ocp_warn_pct + (delta * 5));
            if (v < 50) v = 50;
            if (v > 95) v = 95;
            g_settings.ocp_warn_pct = (uint8_t)v;
            break;
        }
        case SETTING_PWR_VBUS_TRIM: {
            int32_t v = (int32_t)g_settings.vbus_trim_mv + (delta * 10);
            if (v < -2000) v = -2000;
            if (v > 2000) v = 2000;
            g_settings.vbus_trim_mv = (int16_t)v;
            break;
        }
        default:
            break;
    }
}

void settings_handle_disp_knob(uint8_t item_idx, int8_t delta)
{
    if (delta == 0) return;

    switch (item_idx) {
        case SETTING_DISP_BACKLIGHT: {
            int16_t v = (int16_t)((int16_t)g_settings.lcd_backlight_pct + (delta * 5));
            if (v < 10) v = 10;
            if (v > 100) v = 100;
            g_settings.lcd_backlight_pct = (uint8_t)v;
            Backlight_Set(g_settings.lcd_backlight_pct);
            break;
        }
        case SETTING_DISP_WS2812B: {
            int16_t v = (int16_t)((int16_t)g_settings.ws2812b_bright_pct + (delta * 5));
            if (v < 0) v = 0;
            if (v > 100) v = 100;
            g_settings.ws2812b_bright_pct = (uint8_t)v;
            ws2812b_set_brightness(g_settings.ws2812b_bright_pct);
            break;
        }
        case SETTING_DISP_BEEP: {
            int8_t v = (int8_t)((int8_t)g_settings.buzzer_mode + delta);
            if (v < 0) v = 2;
            else if (v > 2) v = 0;
            g_settings.buzzer_mode = (uint8_t)v;
            buzzer_set_mode(g_settings.buzzer_mode);
            break;
        }
        default:
            break;
    }
}

void settings_handle_profile_knob(uint8_t prof_idx, uint8_t edit_field, int8_t delta)
{
    if (prof_idx >= CUSTOM_PROFILE_COUNT || delta == 0) return;

    if (edit_field == 1) {
        /* Voltage: 3.30V to 21.00V in 100mV steps */
        int32_t v = (int32_t)g_settings.profiles[prof_idx].voltage_mv + (delta * 100);
        if (v < 3300) v = 3300;
        if (v > 21000) v = 21000;
        g_settings.profiles[prof_idx].voltage_mv = (uint16_t)v;
    } else if (edit_field == 2) {
        /* Current: 0.50A to 5.00A in 50mA steps */
        int32_t c = (int32_t)g_settings.profiles[prof_idx].current_ma + (delta * 50);
        if (c < 500) c = 500;
        if (c > 5000) c = 5000;
        g_settings.profiles[prof_idx].current_ma = (uint16_t)c;
    }
}
