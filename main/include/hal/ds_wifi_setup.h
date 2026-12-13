#ifndef DS_WIFI_SETUP_H
#define DS_WIFI_SETUP_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"

typedef struct {
    const char *ssid;
    const char *password;
    char url[24];
    bool trying_saved_wifi;
} ds_wifi_setup_info_t;

ds_wifi_setup_info_t ds_wifi_setup_start(void);
bool ds_wifi_setup_wait_connected(TickType_t timeout);
bool ds_wifi_setup_take_menu_request(void);
bool ds_wifi_setup_take_words_update(void);
esp_err_t ds_wifi_setup_resume(void);
bool ds_wifi_setup_idle(int64_t timeout_us);
bool ds_wifi_setup_begin_transfer(void);
void ds_wifi_setup_end_transfer(void);

#endif
