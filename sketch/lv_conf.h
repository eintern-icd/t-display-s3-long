/**
 * LVGL 8.3 configuration for the LilyGO T-Display-S3-Long calculator.
 * Only the settings that differ from LVGL's defaults are listed; everything else
 * is filled in by lv_conf_internal.h.
 */
#if 1 /* Set it to "1" to enable content */

#ifndef LV_CONF_H
#define LV_CONF_H

#include <stdint.h>

/* 16-bit colour, bytes swapped for the SPI panel (the sketch handles either setting) */
#define LV_COLOR_DEPTH 16
#define LV_COLOR_16_SWAP 1

/* LVGL heap (internal RAM) */
#define LV_MEM_CUSTOM 0
#define LV_MEM_SIZE (48U * 1024U)

/* Millisecond tick from Arduino's millis() */
#define LV_TICK_CUSTOM 1
#if LV_TICK_CUSTOM
    #define LV_TICK_CUSTOM_INCLUDE "Arduino.h"
    #define LV_TICK_CUSTOM_SYS_TIME_EXPR (millis())
#endif

#define LV_USE_LOG 0

/* Fonts used by the calculator */
#define LV_FONT_MONTSERRAT_14 1
#define LV_FONT_MONTSERRAT_18 1
#define LV_FONT_MONTSERRAT_28 1

#endif /*LV_CONF_H*/

#endif /*End of "Content enable"*/
