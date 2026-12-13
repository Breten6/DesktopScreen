#ifndef DS_WEB_DATA_H
#define DS_WEB_DATA_H

#include <stdint.h>

#include "ds_preferences.h"

typedef struct {
    double temperature_c;
    int humidity_percent;
    int weather_code;
} ds_weather_t;

typedef struct {
    int64_t fetched_at;
    ds_weather_t weather;
    char location[24];
} ds_weather_cache_t;

const char *ds_weather_city_name(ds_city_t city);
const char *ds_weather_description(int weather_code);
esp_err_t ds_weather_fetch(ds_city_t city, ds_weather_cache_t *cache);
bool ds_weather_cache_load(ds_city_t city, ds_weather_cache_t *cache);
esp_err_t ds_weather_cache_save(ds_city_t city, const ds_weather_cache_t *cache);
bool ds_weather_cache_is_fresh(const ds_weather_cache_t *cache, int64_t now);

#endif
