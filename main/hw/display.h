/* Display + touch + LVGL port bring-up, and panel brightness. */
#pragma once
#include "esp_err.h"
#include "lvgl.h"

lv_display_t *display_start(void);          /* NULL on failure */
esp_err_t     display_brightness_set(int percent);   /* 0..100 */

/* Screen fully off (panel DISPOFF + SLPIN: driver IC and AMOLED supply idle) / back on.
 * Waking takes ~120 ms (the panel needs it after SLPOUT). Call with the LVGL lock held. */
void display_panel_power(bool on);

/* Touch while the screen is off: the normal touch interrupt (falling edge) can't wake the
 * chip from light sleep, so while asleep the touch INT pin is a low-level wake-up source
 * and a touch calls hw_touch_wake_from_isr() instead of feeding LVGL. */
void display_touch_sleep_mode(bool asleep);
