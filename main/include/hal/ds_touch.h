#ifndef DS_TOUCH_H
#define DS_TOUCH_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

void ds_touch_init(void);

typedef struct {
    bool pressed;
    uint16_t x;
    uint16_t y;
} ds_touch_sample_t;

esp_err_t ds_touch_read(ds_touch_sample_t *sample);
bool ds_touch_sleep_until_contact(uint64_t timeout_us);

#endif
