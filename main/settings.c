#include "settings.h"

#include "esp_check.h"
#include "nvs.h"
#include "nvs_flash.h"

#define KEY "cfg1" /* change when settings_t changes */

settings_t cfg = SETTINGS_DEFAULT;

void settings_load(void) {
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        e = nvs_flash_init();
    }
    ESP_ERROR_CHECK(e);
    nvs_handle_t h;
    if (nvs_open("spectrum", NVS_READONLY, &h) != ESP_OK) return;
    settings_t s;
    size_t n = sizeof(s);
    if (nvs_get_blob(h, KEY, &s, &n) == ESP_OK && n == sizeof(s) && s.mhz >= 2402 && s.mhz <= 2484 &&
        (s.span == 80 || s.span == 40 || s.span == 16) && s.gain >= -1 && s.gain <= GAIN_MAX && s.range_db >= 20 &&
        s.range_db <= 90 && s.speed < SPEED_COUNT && s.hold < HOLD_COUNT && s.palette < PALETTE_COUNT &&
        s.brightness >= 10 && s.brightness <= 100)
        cfg = s;
    nvs_close(h);
}

void settings_save(void) {
    nvs_handle_t h;
    if (nvs_open("spectrum", NVS_READWRITE, &h) != ESP_OK) return;
    if (nvs_set_blob(h, KEY, &cfg, sizeof(cfg)) == ESP_OK) nvs_commit(h);
    nvs_close(h);
}
