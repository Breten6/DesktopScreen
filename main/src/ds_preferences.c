#include "ds_preferences.h"

#include <string.h>

#include "nvs.h"

#define PREFERENCES_NAMESPACE "desktop"
#define PREFERENCES_KEY "options_v2"

bool ds_preferences_valid(const ds_preferences_t *preferences)
{
    return preferences->focus_minutes >= 5 && preferences->focus_minutes <= 20 &&
           preferences->focus_minutes % 5 == 0 &&
           preferences->rest_minutes >= 5 && preferences->rest_minutes <= 20 &&
           preferences->rest_minutes % 5 == 0 &&
           preferences->rounds >= 1 && preferences->rounds <= 4 &&
           preferences->city < DS_CITY_COUNT;
}

ds_preferences_t ds_preferences_load(void)
{
    const ds_preferences_t defaults = {
        .focus_minutes = 20,
        .rest_minutes = 5,
        .rounds = 3,
        .city = DS_CITY_AUTO,
    };

    nvs_handle_t storage;
    if (nvs_open(PREFERENCES_NAMESPACE, NVS_READONLY, &storage) != ESP_OK) {
        return defaults;
    }

    ds_preferences_t saved;
    size_t size = sizeof(saved);
    esp_err_t result = nvs_get_blob(storage, PREFERENCES_KEY, &saved, &size);
    if (result == ESP_ERR_NVS_NOT_FOUND) {
        // The previous record begins with the same four preference bytes.
        uint8_t legacy[24];
        size_t legacy_size = sizeof(legacy);
        result = nvs_get_blob(storage, "options_v1", legacy, &legacy_size);
        if (result == ESP_OK && legacy_size >= sizeof(saved)) {
            memcpy(&saved, legacy, sizeof(saved));
        } else {
            result = ESP_ERR_INVALID_SIZE;
        }
    }
    nvs_close(storage);
    return result == ESP_OK && size == sizeof(saved) && ds_preferences_valid(&saved)
        ? saved : defaults;
}

esp_err_t ds_preferences_save(const ds_preferences_t *preferences)
{
    if (!ds_preferences_valid(preferences)) {
        return ESP_ERR_INVALID_ARG;
    }

    nvs_handle_t storage;
    esp_err_t result = nvs_open(PREFERENCES_NAMESPACE, NVS_READWRITE, &storage);
    if (result != ESP_OK) {
        return result;
    }

    result = nvs_set_blob(storage, PREFERENCES_KEY, preferences, sizeof(*preferences));
    if (result == ESP_OK) {
        result = nvs_commit(storage);
    }
    nvs_close(storage);
    return result;
}
