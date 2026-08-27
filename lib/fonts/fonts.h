/* fonts.h - Master font selector for ILI9341 display */
#ifndef FONTS_H
#define FONTS_H

#ifdef __cplusplus
extern "C" {
#endif

#include "font_consolas.h"
#include "font_jetbrains_mono.h"
#include "ili9341_font.h"

/*
 * ============================================================================
 * ACTIVE FONT CONFIGURATION
 * Uncomment ONE of the following to select the active UI font family across the
 * project:
 * ============================================================================
 */
#ifndef USE_FONT_JETBRAINS_MONO
#ifndef USE_FONT_CONSOLAS
#ifndef USE_FONT_CLASSIC

// #define USE_FONT_JETBRAINS_MONO   /* JetBrains Mono Regular (Default) */
// #define USE_FONT_CONSOLAS         /* Microsoft Consolas Regular */
#define USE_FONT_CLASSIC /* Original Classic Bitmap Font */

#endif
#endif
#endif

#if defined(USE_FONT_CONSOLAS)
#define FONT_UI_SMALL font_consolas_7x10
#define FONT_UI_MEDIUM font_consolas_11x18
#define FONT_UI_LARGE font_consolas_16x26
#elif defined(USE_FONT_CLASSIC)
#define FONT_UI_SMALL ili9341_font_7x10
#define FONT_UI_MEDIUM ili9341_font_11x18
#define FONT_UI_LARGE ili9341_font_16x26
#else /* Default: JetBrains Mono */
#define FONT_UI_SMALL font_jb_mono_7x10
#define FONT_UI_MEDIUM font_jb_mono_11x18
#define FONT_UI_LARGE font_jb_mono_16x26
#endif

#ifdef __cplusplus
}
#endif

#endif /* FONTS_H */
