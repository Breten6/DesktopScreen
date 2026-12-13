#include "ds_wifi_setup.h"

#include "ds_files.h"
#include "ds_web_data.h"
#include "ds_words.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_err.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "lwip/sockets.h"
#include "nvs.h"
#include "nvs_flash.h"

#define SETUP_SSID "DesktopScreen-Setup"
#define SETUP_PASSWORD "screen-setup"
#define WIFI_NVS_NAMESPACE "wifi_setup"
#define WIFI_NVS_KEY "home_wifi"
#define HOME_WIFI_CONNECTED BIT0
#define OPEN_MENU_REQUESTED BIT1
#define WORDS_UPDATED BIT2

static EventGroupHandle_t wifi_events;
static SemaphoreHandle_t station_lock;
static unsigned int reconnects_left;
static uint32_t setup_ipv4;
static portMUX_TYPE activity_lock = portMUX_INITIALIZER_UNLOCKED;
static bool radio_running;
static unsigned int active_transfers;
static int64_t last_web_activity;

typedef struct {
    uint8_t ssid[32];
    uint8_t password[64];
} saved_wifi_t;

static void note_web_activity(void)
{
    int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&activity_lock);
    last_web_activity = now;
    portEXIT_CRITICAL(&activity_lock);
}

bool ds_wifi_setup_begin_transfer(void)
{
    int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&activity_lock);
    bool allowed = radio_running;
    if (allowed) {
        last_web_activity = now;
        active_transfers++;
    }
    portEXIT_CRITICAL(&activity_lock);
    return allowed;
}

void ds_wifi_setup_end_transfer(void)
{
    int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&activity_lock);
    active_transfers--;
    last_web_activity = now;
    portEXIT_CRITICAL(&activity_lock);
}

static esp_err_t setup_page_get(httpd_req_t *request){
    note_web_activity();
    static const char page[] =
        "<!doctype html>"
        "<html lang=\"en\">"
        "<head>"
        "<meta charset=\"utf-8\">"
        "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
        "<title>Wi-Fi Setup</title>"
        "</head>"
        "<body>"
        "<h1>Wi-Fi Setup</h1>"
        "<p>Your phone is connected to DesktopScreen.</p>"
        "<form action=\"/wifi\" method=\"post\">"
        "<p><label>Home Wi-Fi name <input name=\"ssid\" required></label></p>"
        "<p><label>Home Wi-Fi password <input name=\"password\" type=\"password\"></label></p>"
        "<button type=\"submit\">Submit</button>"
        "</form>"
        "<p><a href=\"/settings\">Device settings</a></p>"
        "<p><a href=\"/words\">Word cards</a></p>"
        "<p><a href=\"/files\">Device files</a></p>"
        "<form method=\"post\" action=\"/back\"><button>Open screen menu</button></form>"
        "</body>"
        "</html>";
    esp_err_t result = httpd_resp_set_type(request, "text/html");
    return result == ESP_OK ? httpd_resp_sendstr(request, page) : result;
}

static esp_err_t setup_wifi_post(httpd_req_t *request);

static esp_err_t settings_page_get(httpd_req_t *request);
static esp_err_t settings_page_post(httpd_req_t *request);
static esp_err_t words_page_get(httpd_req_t *request);
static esp_err_t words_page_post(httpd_req_t *request);

static esp_err_t open_screen_menu(httpd_req_t *request)
{
    note_web_activity();
    xEventGroupSetBits(wifi_events, OPEN_MENU_REQUESTED);
    return httpd_resp_sendstr(request, "Screen menu requested. Return to the setup page to continue.");
}

static esp_err_t allow_setup_socket(httpd_handle_t server, int socket)
{
    (void)server;
    struct sockaddr_storage local;
    socklen_t length = sizeof(local);
    if (getsockname(socket, (struct sockaddr *)&local, &length) != 0) {
        return ESP_FAIL;
    }

    if (local.ss_family == AF_INET) {
        const struct sockaddr_in *address = (const struct sockaddr_in *)&local;
        return address->sin_addr.s_addr == setup_ipv4 ? ESP_OK : ESP_FAIL;
    }
#if CONFIG_LWIP_IPV6
    if (local.ss_family == AF_INET6) {
        const struct sockaddr_in6 *address = (const struct sockaddr_in6 *)&local;
        const uint8_t mapped_prefix[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff};
        const uint8_t *bytes = address->sin6_addr.s6_addr;
        if (memcmp(bytes, mapped_prefix, sizeof(mapped_prefix)) == 0 &&
            memcmp(bytes + sizeof(mapped_prefix), &setup_ipv4, sizeof(setup_ipv4)) == 0) {
            return ESP_OK;
        }
    }
#endif
    return ESP_FAIL;
}

static void start_setup_server(void){
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = 6144;
    config.open_fn = allow_setup_socket;
    config.uri_match_fn = httpd_uri_match_wildcard;
    config.max_uri_handlers = 10;
    httpd_handle_t server = NULL;

    const httpd_uri_t setup_uri = {
        .uri = "/",
        .method = HTTP_GET,
        .handler = setup_page_get,
    };

    const httpd_uri_t wifi_uri = {
        .uri = "/wifi",
        .method = HTTP_POST,
        .handler = setup_wifi_post,
    };

    const httpd_uri_t settings_get = {
        .uri = "/settings",
        .method = HTTP_GET,
        .handler = settings_page_get,
    };
    const httpd_uri_t settings_post = {
        .uri = "/settings",
        .method = HTTP_POST,
        .handler = settings_page_post,
    };
    const httpd_uri_t screen_menu = {
        .uri = "/back",
        .method = HTTP_POST,
        .handler = open_screen_menu,
    };
    const httpd_uri_t words_get = {
        .uri = "/words",
        .method = HTTP_GET,
        .handler = words_page_get,
    };
    const httpd_uri_t words_post = {
        .uri = "/words",
        .method = HTTP_POST,
        .handler = words_page_post,
    };

    ESP_ERROR_CHECK(httpd_start(&server, &config));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &setup_uri));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &wifi_uri));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &settings_get));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &settings_post));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &screen_menu));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &words_get));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &words_post));
    ESP_ERROR_CHECK(ds_files_register(server));
}

static int hex_digit_value(char digit)
{
    if (digit >= '0' && digit <= '9') {
        return digit - '0';
    }
    if (digit >= 'A' && digit <= 'F') {
        return digit - 'A' + 10;
    }
    if (digit >= 'a' && digit <= 'f') {
        return digit - 'a' + 10;
    }
    return -1;
}

static bool decode_form_value(char *value)
{
    char *read = value;
    char *write = value;

    while (*read != '\0') {
        if (*read == '+') {
            *write++ = ' ';
            read++;
        } else if (*read == '%') {
            if (read[1] == '\0' || read[2] == '\0') {
                return false;
            }

            int high = hex_digit_value(read[1]);
            int low = hex_digit_value(read[2]);
            if (high < 0 || low < 0 || (high == 0 && low == 0)) {
                return false;
            }

            *write++ = (char)(high * 16 + low);
            read += 3;
        } else {
            *write++ = *read++;
        }
    }

    *write = '\0';
    return true;
}

static esp_err_t read_form(httpd_req_t *request, char *body, size_t capacity)
{
    note_web_activity();
    size_t length = request->content_len;
    if (length == 0 || length >= capacity) {
        return ESP_ERR_INVALID_SIZE;
    }

    size_t received = 0;
    while (received < length) {
        int count = httpd_req_recv(request, body + received, length - received);
        if (count <= 0) {
            return ESP_FAIL;
        }
        received += (size_t)count;
    }
    if (memchr(body, '\0', received) != NULL) {
        return ESP_ERR_INVALID_SIZE;
    }
    body[received] = '\0';
    return ESP_OK;
}

static char *append_html_text(char *output, const char *input)
{
    while (*input != '\0') {
        const char *entity = NULL;
        switch (*input) {
        case '&': entity = "&amp;"; break;
        case '<': entity = "&lt;"; break;
        case '>': entity = "&gt;"; break;
        }
        if (entity != NULL) {
            size_t length = strlen(entity);
            memcpy(output, entity, length);
            output += length;
        } else {
            *output++ = *input;
        }
        input++;
    }
    *output = '\0';
    return output;
}

static esp_err_t words_page_get(httpd_req_t *request)
{
    note_web_activity();
    static const char page[] =
        "<!doctype html><html lang=\"en\"><meta charset=\"utf-8\">"
        "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
        "<title>French Word Cards</title>"
        "<style>body{font:1rem system-ui,sans-serif;max-width:44rem;margin:2rem auto;padding:0 1rem}"
        "textarea{box-sizing:border-box;width:100%;font:inherit}"
        "button{font:inherit;padding:.5rem 1rem}table{width:100%;border-collapse:collapse}"
        "th,td{text-align:left;padding:.4rem;border-bottom:1px solid #ddd;overflow-wrap:anywhere}"
        "</style>"
        "<h1>French Word Cards</h1><p><a href=\"/\">Wi-Fi Setup</a></p>"
        "<form id=\"import\"><label for=\"csv\">Paste CSV</label>"
        "<p>Use three columns in this order: word, pronounciation, meaning. "
        "The header is optional. Put fields containing commas inside double quotes.</p>"
        "<textarea id=\"csv\" rows=\"9\" spellcheck=\"false\" autocapitalize=\"off\" required "
        "placeholder=\"word,pronounciation,meaning&#10;bonjour,/bɔ̃.ʒuʁ/,&quot;hello, good morning&quot;\">"
        "</textarea><p><button>Import CSV</button></p></form><p id=\"result\" role=\"status\"></p>"
        "<h2>Saved cards</h2>";
    static const char script[] =
        "</tbody></table><script>"
        "const form=document.getElementById('import');"
        "const result=document.getElementById('result');"
        "const csv=document.getElementById('csv');"
        "const button=form.querySelector('button');"
        "const saved=sessionStorage.getItem('wordImportResult');"
        "if(saved){result.textContent=saved;sessionStorage.removeItem('wordImportResult');}"
        "form.addEventListener('submit',async event=>{"
        "event.preventDefault();button.disabled=true;result.textContent='Importing…';"
        "try{const response=await fetch('/words',{method:'POST',"
        "headers:{'Content-Type':'text/csv; charset=utf-8'},body:csv.value});"
        "result.textContent=await response.text();"
        "if(response.ok){sessionStorage.setItem('wordImportResult',result.textContent);location.reload();}"
        "}catch{result.textContent='The connection was interrupted. You can retry this import.';}"
        "finally{button.disabled=false;}});</script></html>";

    size_t count = ds_words_count();
    char heading[192];
    snprintf(heading, sizeof(heading),
             "<p>%u of %u cards</p><table><thead><tr><th>Word</th><th>Pronunciation</th>"
             "<th>Meaning</th></tr></thead><tbody>", (unsigned)count, DS_WORD_LIMIT);
    esp_err_t result = httpd_resp_set_type(request, "text/html; charset=utf-8");
    if (result == ESP_OK) {
        result = httpd_resp_sendstr_chunk(request, page);
    }
    if (result == ESP_OK) {
        result = httpd_resp_sendstr_chunk(request, heading);
    }
    for (size_t i = 0; result == ESP_OK && i < count; i++) {
        ds_word_t card;
        ds_words_card(&card, i, &count);
        // HTML text escapes expand one byte to at most five bytes.
        char row[5 * (DS_WORD_LENGTH + DS_PRONUNCIATION_LENGTH + DS_MEANING_LENGTH) + 48];
        char *end = append_html_text(stpcpy(row, "<tr><td lang=\"fr\">"), card.word);
        end = append_html_text(stpcpy(end, "</td><td>"), card.pronunciation);
        end = append_html_text(stpcpy(end, "</td><td>"), card.meaning);
        strcpy(end, "</td></tr>");
        result = httpd_resp_sendstr_chunk(request, row);
    }
    if (result == ESP_OK) {
        result = httpd_resp_sendstr_chunk(request, script);
    }
    return result == ESP_OK ? httpd_resp_sendstr_chunk(request, NULL) : result;
}

static esp_err_t words_page_post(httpd_req_t *request)
{
    size_t length = request->content_len;
    if (length == 0 || length > DS_WORD_CSV_LIMIT) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Paste a CSV list up to 24 KiB.");
    }
    if (!ds_wifi_setup_begin_transfer()) {
        httpd_resp_set_status(request, "503 Service Unavailable");
        return httpd_resp_sendstr(request, "Open Wi-Fi Setup on the device and try again.");
    }

    char *csv = malloc(length + 1);
    ds_words_import_t import = {0};
    esp_err_t result = csv != NULL ? read_form(request, csv, length + 1) : ESP_ERR_NO_MEM;
    if (result == ESP_OK) {
        result = ds_words_import_csv(csv, &import);
    }
    free(csv);

    char message[160];
    esp_err_t sent;
    switch (result) {
    case ESP_OK:
        xEventGroupSetBits(wifi_events, WORDS_UPDATED);
        snprintf(message, sizeof(message), "Imported %u CSV rows. The deck now has %u cards.",
                 (unsigned)import.saved, (unsigned)ds_words_count());
        sent = httpd_resp_sendstr(request, message);
        break;
    case ESP_ERR_INVALID_ARG:
        snprintf(message, sizeof(message),
                 "CSV row %u needs three fields with valid UTF-8 and no more than 24, 24 and 64 characters.",
                 (unsigned)import.row);
        sent = httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, message);
        break;
    case ESP_ERR_INVALID_SIZE:
        snprintf(message, sizeof(message), import.row != 0
                 ? "CSV row %u exceeds the %u-card limit. No rows were saved."
                 : "The CSV upload is invalid.", (unsigned)import.row, DS_WORD_LIMIT);
        sent = httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, message);
        break;
    case ESP_ERR_NOT_FOUND:
        sent = httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Paste at least one word card.");
        break;
    default:
        sent = httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                  "Could not store the CSV. Try again.");
        break;
    }
    ds_wifi_setup_end_transfer();
    return sent;
}

static esp_err_t setup_wifi_post(httpd_req_t *request)
{
    char body[320];
    esp_err_t read_result = read_form(request, body, sizeof(body));
    if (read_result == ESP_ERR_INVALID_SIZE) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid form size.");
    }
    if (read_result != ESP_OK) {
        return read_result;
    }

    char ssid[3 * 32 + 1];
    char password[3 * 64 + 1];

    if (httpd_query_key_value(body, "ssid", ssid, sizeof(ssid)) != ESP_OK ||
        httpd_query_key_value(body, "password", password, sizeof(password)) != ESP_OK ||
        !decode_form_value(ssid) || !decode_form_value(password) ||
        ssid[0] == '\0' || strlen(ssid) > 32 || strlen(password) > 64) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                   "Invalid Wi-Fi form values.");
    }

    printf("Wi-Fi form received.\n");

    wifi_config_t station_config = {0};
    memcpy(station_config.sta.ssid, ssid, strlen(ssid));
    memcpy(station_config.sta.password, password, strlen(password));

    xSemaphoreTake(station_lock, portMAX_DELAY);
    reconnects_left = 0;
    xEventGroupClearBits(wifi_events, HOME_WIFI_CONNECTED);
    esp_err_t result = esp_wifi_disconnect();
    if (result == ESP_OK) {
        result = esp_wifi_set_config(WIFI_IF_STA, &station_config);
    }
    if (result == ESP_OK) {
        result = esp_wifi_connect();
    }
    xSemaphoreGive(station_lock);
    if (result != ESP_OK) {
        printf("Could not start Wi-Fi connection: %s\n", esp_err_to_name(result));
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Could not start the Wi-Fi connection.");
    }

    return httpd_resp_sendstr(request,
                         "Trying to connect. Check the serial log for the result.");
}

static esp_err_t settings_page_get(httpd_req_t *request)
{
    note_web_activity();
    ds_preferences_t settings = ds_preferences_load();
    char city_options[320];
    size_t used = 0;
    for (unsigned int city = 0; city < DS_CITY_COUNT; city++) {
        int length = snprintf(city_options + used, sizeof(city_options) - used,
                              "<option value=\"%u\"%s>%s</option>", city,
                              city == settings.city ? " selected" : "",
                              ds_weather_city_name(city));
        if (length < 0 || (size_t)length >= sizeof(city_options) - used) {
            return ESP_FAIL;
        }
        used += (size_t)length;
    }

    char page[1500];
    int length = snprintf(page, sizeof(page),
        "<!doctype html><html lang=\"en\"><head><meta charset=\"utf-8\">"
        "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
        "<title>Device Settings</title></head><body><h1>Device Settings</h1>"
        "<form method=\"post\" action=\"/settings\">"
        "<fieldset><legend>Pomodoro</legend>"
        "<p><label>Focus minutes <input name=\"focus\" type=\"number\" min=\"5\" max=\"20\" "
        "step=\"5\" value=\"%u\" required></label></p>"
        "<p><label>Break minutes <input name=\"rest\" type=\"number\" min=\"5\" max=\"20\" "
        "step=\"5\" value=\"%u\" required></label></p>"
        "<p><label>Rounds <input name=\"rounds\" type=\"number\" min=\"1\" max=\"4\" "
        "value=\"%u\" required></label></p></fieldset>"
        "<fieldset><legend>Weather</legend><label>City <select name=\"city\">%s</select>"
        "</label><p>Auto (IP) estimates the city using your network's public IP address.</p></fieldset>"
        "<p><button>Save settings</button></p></form><a href=\"/\">Wi-Fi Setup</a></body></html>",
        settings.focus_minutes, settings.rest_minutes, settings.rounds, city_options);
    if (length < 0 || (size_t)length >= sizeof(page)) {
        return ESP_FAIL;
    }

    esp_err_t result = httpd_resp_set_type(request, "text/html");
    return result == ESP_OK ? httpd_resp_send(request, page, length) : result;
}

static bool read_number(const char *body, const char *name, uint32_t *number)
{
    char field[11];
    if (httpd_query_key_value(body, name, field, sizeof(field)) != ESP_OK || field[0] == '\0') {
        return false;
    }

    uint32_t value = 0;
    for (const char *digit = field; *digit != '\0'; digit++) {
        if (*digit < '0' || *digit > '9' || value > (UINT32_MAX - (*digit - '0')) / 10) {
            return false;
        }
        value = value * 10 + (*digit - '0');
    }
    *number = value;
    return true;
}

static esp_err_t settings_page_post(httpd_req_t *request)
{
    char body[160];
    esp_err_t result = read_form(request, body, sizeof(body));
    if (result == ESP_ERR_INVALID_SIZE) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid settings form.");
    }
    if (result != ESP_OK) {
        return result;
    }

    uint32_t focus, rest, rounds, city;
    ds_preferences_t settings = {0};
    if (!read_number(body, "focus", &focus) || !read_number(body, "rest", &rest) ||
        !read_number(body, "rounds", &rounds) || !read_number(body, "city", &city) ||
        focus > 20 || rest > 20 || rounds > 4 || city >= DS_CITY_COUNT) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid settings values.");
    }

    settings.focus_minutes = focus;
    settings.rest_minutes = rest;
    settings.rounds = rounds;
    settings.city = city;
    if (!ds_preferences_valid(&settings)) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid settings values.");
    }
    if (ds_preferences_save(&settings) != ESP_OK) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "Could not save settings.");
    }

    result = httpd_resp_set_status(request, "303 See Other");
    if (result == ESP_OK) {
        result = httpd_resp_set_hdr(request, "Location", "/settings");
    }
    return result == ESP_OK ? httpd_resp_send(request, NULL, 0) : result;
}

static esp_err_t save_home_wifi(void)
{
    wifi_config_t config = {0};
    esp_err_t result = esp_wifi_get_config(WIFI_IF_STA, &config);
    if (result != ESP_OK) {
        return result;
    }
    wifi_ap_record_t connected_ap;
    if (esp_wifi_sta_get_ap_info(&connected_ap) != ESP_OK ||
        strncmp((const char *)connected_ap.ssid, (const char *)config.sta.ssid, sizeof(config.sta.ssid)) != 0) {
        return ESP_ERR_INVALID_STATE;
    }

    saved_wifi_t saved;
    memcpy(saved.ssid, config.sta.ssid, sizeof(saved.ssid));
    memcpy(saved.password, config.sta.password, sizeof(saved.password));

    nvs_handle_t storage;
    result = nvs_open(WIFI_NVS_NAMESPACE, NVS_READWRITE, &storage);
    if (result != ESP_OK) {
        return result;
    }

    result = nvs_set_blob(storage, WIFI_NVS_KEY, &saved, sizeof(saved));
    if (result == ESP_OK) {
        result = nvs_commit(storage);
    }

    nvs_close(storage);
    return result;
}

static void on_station_got_ip(void *arg, esp_event_base_t event_base,
    int32_t event_id, void *event_data)
{
    (void)arg;
    (void)event_base;
    (void)event_id;

    const ip_event_got_ip_t *event = event_data;

    xSemaphoreTake(station_lock, portMAX_DELAY);
    esp_netif_ip_info_t current_ip;
    wifi_ap_record_t connected_ap;
    if (!radio_running || esp_wifi_sta_get_ap_info(&connected_ap) != ESP_OK ||
        esp_netif_get_ip_info(event->esp_netif, &current_ip) != ESP_OK ||
        current_ip.ip.addr == 0 || current_ip.ip.addr != event->ip_info.ip.addr) {
        xSemaphoreGive(station_lock);
        return;
    }

    reconnects_left = 3;
    printf("Connected to home Wi-Fi. IP address: " IPSTR "\n",
    IP2STR(&event->ip_info.ip));
    xEventGroupSetBits(wifi_events, HOME_WIFI_CONNECTED);

    esp_err_t result = save_home_wifi();
    if (result == ESP_OK) {
        printf("Home Wi-Fi settings saved.\n");
    } else {
        printf("Could not save home Wi-Fi settings: %s\n", esp_err_to_name(result));
    }
    xSemaphoreGive(station_lock);
}

bool ds_wifi_setup_wait_connected(TickType_t timeout)
{
    EventBits_t events = xEventGroupWaitBits(
        wifi_events, HOME_WIFI_CONNECTED, pdFALSE, pdTRUE, timeout);
    return (events & HOME_WIFI_CONNECTED) != 0;
}

bool ds_wifi_setup_take_menu_request(void)
{
    EventBits_t events = xEventGroupWaitBits(
        wifi_events, OPEN_MENU_REQUESTED, pdTRUE, pdTRUE, 0);
    return (events & OPEN_MENU_REQUESTED) != 0;
}

bool ds_wifi_setup_take_words_update(void)
{
    EventBits_t events = xEventGroupWaitBits(wifi_events, WORDS_UPDATED, pdTRUE, pdTRUE, 0);
    return (events & WORDS_UPDATED) != 0;
}

static void on_station_disconnected(void *arg, esp_event_base_t event_base,
                                    int32_t event_id, void *event_data)
{
    (void)arg;
    (void)event_base;
    (void)event_id;
    const wifi_event_sta_disconnected_t *event = event_data;
    xSemaphoreTake(station_lock, portMAX_DELAY);
    xEventGroupClearBits(wifi_events, HOME_WIFI_CONNECTED);
    if (radio_running && event->reason != WIFI_REASON_ASSOC_LEAVE) {
        printf("Home Wi-Fi disconnected (reason %u).\n", (unsigned int)event->reason);
        if (reconnects_left > 0) {
            reconnects_left--;
            esp_err_t result = esp_wifi_connect();
            if (result != ESP_OK) {
                printf("Could not reconnect: %s\n", esp_err_to_name(result));
            }
        }
    }
    xSemaphoreGive(station_lock);
}

static bool connect_to_saved_home_wifi(void)
{
    nvs_handle_t storage;
    esp_err_t result = nvs_open(WIFI_NVS_NAMESPACE, NVS_READONLY, &storage);
    if (result == ESP_ERR_NVS_NOT_FOUND) {
        printf("No saved home Wi-Fi settings. Open the setup page.\n");
        return false;
    }
    if (result != ESP_OK) {
        printf("Could not open Wi-Fi storage: %s\n", esp_err_to_name(result));
        return false;
    }

    saved_wifi_t saved;
    size_t saved_size = sizeof(saved);
    result = nvs_get_blob(storage, WIFI_NVS_KEY, &saved, &saved_size);
    nvs_close(storage);

    if (result != ESP_OK || saved_size != sizeof(saved) || saved.ssid[0] == 0) {
        printf("No usable home Wi-Fi settings. Open the setup page.\n");
        return false;
    }

    wifi_config_t config = {0};
    memcpy(config.sta.ssid, saved.ssid, sizeof(saved.ssid));
    memcpy(config.sta.password, saved.password, sizeof(saved.password));

    result = esp_wifi_set_config(WIFI_IF_STA, &config);
    if (result == ESP_OK) {
        printf("Trying saved home Wi-Fi settings.\n");
        result = esp_wifi_connect();
    }
    if (result != ESP_OK) {
        printf("Could not start saved Wi-Fi connection: %s\n", esp_err_to_name(result));
    }
    return result == ESP_OK;
}

esp_err_t ds_wifi_setup_resume(void)
{
    xSemaphoreTake(station_lock, portMAX_DELAY);
    if (radio_running) {
        xSemaphoreGive(station_lock);
        return ESP_OK;
    }

    esp_err_t result = esp_wifi_start();
    if (result == ESP_OK) {
        int64_t now = esp_timer_get_time();
        portENTER_CRITICAL(&activity_lock);
        radio_running = true;
        last_web_activity = now;
        portEXIT_CRITICAL(&activity_lock);
        connect_to_saved_home_wifi();
        printf("Wi-Fi resumed.\n");
    }
    xSemaphoreGive(station_lock);
    return result;
}

bool ds_wifi_setup_idle(int64_t timeout_us)
{
    xSemaphoreTake(station_lock, portMAX_DELAY);
    int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&activity_lock);
    bool stop = radio_running && active_transfers == 0 &&
                now - last_web_activity >= timeout_us;
    if (stop) {
        radio_running = false;
    }
    portEXIT_CRITICAL(&activity_lock);

    if (stop) {
        reconnects_left = 0;
        esp_err_t result = esp_wifi_stop();
        if (result == ESP_OK) {
            xEventGroupClearBits(wifi_events, HOME_WIFI_CONNECTED);
            printf("Wi-Fi stopped after inactivity.\n");
        } else {
            portENTER_CRITICAL(&activity_lock);
            radio_running = true;
            last_web_activity = now;
            portEXIT_CRITICAL(&activity_lock);
            printf("Could not stop Wi-Fi: %s\n", esp_err_to_name(result));
        }
    }
    bool stopped = !radio_running;
    xSemaphoreGive(station_lock);
    return stopped;
}

ds_wifi_setup_info_t ds_wifi_setup_start(void)
{
    wifi_events = xEventGroupCreate();
    ESP_ERROR_CHECK(wifi_events != NULL ? ESP_OK : ESP_ERR_NO_MEM);
    station_lock = xSemaphoreCreateMutex();
    ESP_ERROR_CHECK(station_lock != NULL ? ESP_OK : ESP_ERR_NO_MEM);

    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    esp_netif_t *ap = esp_netif_create_default_wifi_ap();
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t wifi_init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wifi_init));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    wifi_config_t ap_config = {
        .ap = {
            .ssid = SETUP_SSID,
            .password = SETUP_PASSWORD,
            .channel = 1,
            .max_connection = 1,
            .authmode = WIFI_AUTH_WPA2_PSK,
        },
    };
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_config));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
        on_station_got_ip, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED,
        on_station_disconnected, NULL));
    ESP_ERROR_CHECK(esp_wifi_start());
    radio_running = true;
    note_web_activity();

    ds_wifi_setup_info_t setup = {
        .ssid = SETUP_SSID,
        .password = SETUP_PASSWORD,
        .trying_saved_wifi = connect_to_saved_home_wifi(),
    };
    esp_netif_ip_info_t ip_info;
    ESP_ERROR_CHECK(esp_netif_get_ip_info(ap, &ip_info));
    setup_ipv4 = ip_info.ip.addr;
    snprintf(setup.url, sizeof(setup.url), "http://" IPSTR "/", IP2STR(&ip_info.ip));
    esp_err_t files_result = ds_files_mount();
    if (files_result != ESP_OK) {
        printf("Could not mount device files: %s\n", esp_err_to_name(files_result));
    }
    ds_words_init();
    start_setup_server();

    printf("Wi-Fi setup network: %s\n", setup.ssid);
    printf("Setup page: %s\n", setup.url);
    return setup;
}
