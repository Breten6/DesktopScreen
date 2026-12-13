#include "ds_web_data.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "nvs.h"

#define WEATHER_CACHE_NAMESPACE "weather_cache"
#define WEATHER_CACHE_TTL_SECONDS (15 * 60)

static bool valid_weather(const ds_weather_t *weather)
{
    return weather->temperature_c >= -100 && weather->temperature_c <= 70 &&
           weather->humidity_percent >= 0 && weather->humidity_percent <= 100 &&
           weather->weather_code >= 0 && weather->weather_code <= 99;
}

static bool valid_weather_cache(const ds_weather_cache_t *cache)
{
    return cache->fetched_at >= 1704067200 && valid_weather(&cache->weather) &&
           cache->location[0] != '\0' && memchr(cache->location, '\0', sizeof(cache->location)) != NULL;
}

bool ds_weather_cache_is_fresh(const ds_weather_cache_t *cache, int64_t now)
{
    return valid_weather_cache(cache) && now >= cache->fetched_at &&
           now - cache->fetched_at < WEATHER_CACHE_TTL_SECONDS;
}

bool ds_weather_cache_load(ds_city_t city, ds_weather_cache_t *cache)
{
    if ((unsigned int)city >= DS_CITY_COUNT) {
        return false;
    }

    char key[12];
    snprintf(key, sizeof(key), "city_v2_%u", (unsigned int)city);
    nvs_handle_t storage;
    if (nvs_open(WEATHER_CACHE_NAMESPACE, NVS_READONLY, &storage) != ESP_OK) {
        return false;
    }

    ds_weather_cache_t saved = {0};
    size_t size = sizeof(saved);
    esp_err_t result = nvs_get_blob(storage, key, &saved, &size);
    if (result == ESP_ERR_NVS_NOT_FOUND && city != DS_CITY_AUTO) {
        snprintf(key, sizeof(key), "city_v1_%u", (unsigned int)city);
        size_t legacy_size = offsetof(ds_weather_cache_t, location);
        result = nvs_get_blob(storage, key, &saved, &legacy_size);
        if (result == ESP_OK && legacy_size == offsetof(ds_weather_cache_t, location)) {
            snprintf(saved.location, sizeof(saved.location), "%s", ds_weather_city_name(city));
        } else {
            result = ESP_ERR_INVALID_SIZE;
        }
    }
    nvs_close(storage);
    if (result != ESP_OK || size != sizeof(saved) || !valid_weather_cache(&saved)) {
        return false;
    }

    *cache = saved;
    return true;
}

esp_err_t ds_weather_cache_save(ds_city_t city, const ds_weather_cache_t *cache)
{
    if ((unsigned int)city >= DS_CITY_COUNT || !valid_weather_cache(cache)) {
        return ESP_ERR_INVALID_ARG;
    }

    char key[12];
    snprintf(key, sizeof(key), "city_v2_%u", (unsigned int)city);
    nvs_handle_t storage;
    esp_err_t result = nvs_open(WEATHER_CACHE_NAMESPACE, NVS_READWRITE, &storage);
    if (result != ESP_OK) {
        return result;
    }

    result = nvs_set_blob(storage, key, cache, sizeof(*cache));
    if (result == ESP_OK) {
        result = nvs_commit(storage);
    }
    nvs_close(storage);
    return result;
}

static const struct {
    const char *name;
    const char *coordinates;
} cities[DS_CITY_COUNT] = {
    [DS_CITY_TORONTO] = {"Toronto", "latitude=43.65&longitude=-79.38"},
    [DS_CITY_GUANGZHOU] = {"Guangzhou", "latitude=23.13&longitude=113.26"},
    [DS_CITY_SHENZHEN] = {"Shenzhen", "latitude=22.54&longitude=114.06"},
    [DS_CITY_SHANGHAI] = {"Shanghai", "latitude=31.23&longitude=121.47"},
    [DS_CITY_BEIJING] = {"Beijing", "latitude=39.90&longitude=116.41"},
    [DS_CITY_OTTAWA] = {"Ottawa", "latitude=45.38&longitude=-75.71"},
    [DS_CITY_AUTO] = {"Auto (IP)", NULL},
};

static esp_err_t fetch_json(const char *url, cJSON **document)
{
    const esp_http_client_config_t config = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 3500,
    };

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == NULL) {
        return ESP_ERR_NO_MEM;
    }

    char body[1024];
    esp_err_t result = esp_http_client_open(client, 0);
    if (result == ESP_OK) {
        result = ESP_ERR_INVALID_RESPONSE;
        if (esp_http_client_fetch_headers(client) >= 0 &&
            esp_http_client_get_status_code(client) == 200) {
            int length = esp_http_client_read_response(client, body, sizeof(body) - 1);
            if (length > 0 && esp_http_client_is_complete_data_received(client)) {
                body[length] = '\0';
                *document = cJSON_Parse(body);
                if (*document != NULL) {
                    result = ESP_OK;
                }
            }
        }
    }

    esp_http_client_cleanup(client);
    return result;
}

const char *ds_weather_city_name(ds_city_t city)
{
    return cities[(unsigned int)city < DS_CITY_COUNT ? city : DS_CITY_AUTO].name;
}

static esp_err_t fetch_ip_location(char *name, size_t name_size, char *coordinates, size_t coordinate_size)
{
    cJSON *root = NULL;
    esp_err_t result = fetch_json(
        "https://ipwho.is/?fields=success,city,latitude,longitude", &root);
    if (result != ESP_OK) {
        return result;
    }

    const cJSON *success = cJSON_GetObjectItemCaseSensitive(root, "success");
    const cJSON *latitude = cJSON_GetObjectItemCaseSensitive(root, "latitude");
    const cJSON *longitude = cJSON_GetObjectItemCaseSensitive(root, "longitude");
    const cJSON *city = cJSON_GetObjectItemCaseSensitive(root, "city");
    if (cJSON_IsTrue(success) && cJSON_IsNumber(latitude) && cJSON_IsNumber(longitude) &&
        latitude->valuedouble >= -90 && latitude->valuedouble <= 90 &&
        longitude->valuedouble >= -180 && longitude->valuedouble <= 180) {
        snprintf(coordinates, coordinate_size, "latitude=%.4f&longitude=%.4f",
                 latitude->valuedouble, longitude->valuedouble);

        size_t length = 0;
        if (cJSON_IsString(city) && city->valuestring != NULL) {
            for (const unsigned char *c = (const unsigned char *)city->valuestring;
                 *c != '\0' && length + 1 < name_size; c++) {
                if ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') ||
                    (*c >= '0' && *c <= '9') || *c == ' ' || *c == '-' || *c == '.') {
                    name[length++] = (char)*c;
                }
            }
        }
        if (length == 0) {
            snprintf(name, name_size, "IP location");
        } else {
            name[length] = '\0';
        }
    } else {
        result = ESP_ERR_INVALID_RESPONSE;
    }

    cJSON_Delete(root);
    return result;
}

const char *ds_weather_description(int code)
{
    if (code == 0) {
        return "Clear";
    }
    if (code <= 3) {
        return "Cloudy";
    }
    if (code <= 48) {
        return "Fog";
    }
    if ((code >= 71 && code <= 77) || code == 85 || code == 86) {
        return "Snow";
    }
    return code >= 95 ? "Thunder" : "Rain";
}

esp_err_t ds_weather_fetch(ds_city_t city, ds_weather_cache_t *cache)
{
    if ((unsigned int)city >= DS_CITY_COUNT) {
        return ESP_ERR_INVALID_ARG;
    }

    char auto_coordinates[64];
    const char *coordinates = cities[city].coordinates;
    if (city == DS_CITY_AUTO) {
        esp_err_t result = fetch_ip_location(cache->location, sizeof(cache->location),
                                             auto_coordinates, sizeof(auto_coordinates));
        if (result != ESP_OK) {
            printf("IP location lookup failed: %s\n", esp_err_to_name(result));
            return result;
        }
        coordinates = auto_coordinates;
    } else {
        snprintf(cache->location, sizeof(cache->location), "%s", cities[city].name);
    }

    char url[180];
    snprintf(url, sizeof(url), "https://api.open-meteo.com/v1/forecast?%s"
             "&current=temperature_2m,relative_humidity_2m,weather_code",
             coordinates);
    cJSON *root = NULL;
    esp_err_t result = fetch_json(url, &root);
    if (result != ESP_OK) {
        return result;
    }

    const cJSON *current = cJSON_GetObjectItemCaseSensitive(root, "current");
    const cJSON *temperature = cJSON_GetObjectItemCaseSensitive(current, "temperature_2m");
    const cJSON *humidity = cJSON_GetObjectItemCaseSensitive(current, "relative_humidity_2m");
    const cJSON *code = cJSON_GetObjectItemCaseSensitive(current, "weather_code");
    if (cJSON_IsNumber(temperature) && cJSON_IsNumber(humidity) && cJSON_IsNumber(code)) {
        cache->weather = (ds_weather_t) {temperature->valuedouble, humidity->valueint, code->valueint};
        if (!valid_weather(&cache->weather)) {
            result = ESP_ERR_INVALID_RESPONSE;
        }
    } else {
        result = ESP_ERR_INVALID_RESPONSE;
    }
    cJSON_Delete(root);
    return result;
}
