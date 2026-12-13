#ifndef DS_PREFERENCES_H
#define DS_PREFERENCES_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

typedef enum {
    DS_CITY_TORONTO,
    DS_CITY_GUANGZHOU,
    DS_CITY_SHENZHEN,
    DS_CITY_SHANGHAI,
    DS_CITY_BEIJING,
    DS_CITY_OTTAWA,
    DS_CITY_AUTO,
    DS_CITY_COUNT,
} ds_city_t;

typedef struct {
    uint8_t focus_minutes;
    uint8_t rest_minutes;
    uint8_t rounds;
    uint8_t city;
} ds_preferences_t;

bool ds_preferences_valid(const ds_preferences_t *preferences);
ds_preferences_t ds_preferences_load(void);
esp_err_t ds_preferences_save(const ds_preferences_t *preferences);

#endif
