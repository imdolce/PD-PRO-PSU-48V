/* display.h — ILI9341 display rendering */
#ifndef DISPLAY_H
#define DISPLAY_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>

void display_init(void);
void display_show_boot(void);
void display_show_check(const char *name, bool ok, uint8_t row);
void display_show_pdo_test(const char *name, uint16_t measured_mv, bool pass, uint8_t row);
void display_clear_content(void);  /* Clear below title bar */
void display_show_dashboard(uint16_t vbus_mv, int16_t current_ma,
                            uint16_t power_mw, int16_t temp_c10,
                            const char *pdo, bool load_on);

#ifdef __cplusplus
}
#endif

#endif /* DISPLAY_H */
