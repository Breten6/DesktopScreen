#include <inttypes.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>

#include "esp_sntp.h"
#include "esp_timer.h"

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "ds_display.h"
#include "ds_gpio.h"
#include "ds_touch.h"
#include "ds_wifi_setup.h"
#include "ds_web_data.h"
#include "ds_words.h"

#define IDLE_TIMEOUT_US (10LL * 60 * 1000000)
#define SLEEP_CHECK_INTERVAL_US (60LL * 1000000)

static uint8_t frame[DS_DISPLAY_FRAME_BYTES];

static void draw_black_pixel(int x, int y)
{
    if (x < 0 || x >= DS_DISPLAY_WIDTH || y < 0 || y >= DS_DISPLAY_HEIGHT) {
        return;
    }

    int byte_index = y * (DS_DISPLAY_WIDTH / 8) + x / 8;
    uint8_t pixel_mask = 0x80 >> (x % 8);

    frame[byte_index] &= (uint8_t)~pixel_mask;
}

static void draw_wifi_icon(void)
{
    static const char *const rows[] = {
        ".......#####.......",
        "....###########....",
        "..####.......####..",
        "####...........####",
        "##....#######....##",
        "....###########....",
        "...###.......###...",
        "....#..#####..#....",
        "......#######......",
        "......##...##......",
        "...................",
        "........###........",
        "........###........",
    };
    for (size_t y = 0; y < sizeof(rows) / sizeof(rows[0]); y++) {
        for (size_t x = 0; rows[y][x] != '\0'; x++) {
            if (rows[y][x] == '#') {
                draw_black_pixel(8 + x, 8 + y);
            }
        }
    }
}

enum {
    GLYPH_WIDTH = 3,
    GLYPH_HEIGHT = 5,
};

static void draw_character(char character, int x, int y, int scale)
{
    static const char glyphs[128][GLYPH_HEIGHT][GLYPH_WIDTH + 1] = {
        ['0'] = {"111", "101", "101", "101", "111"},
        ['1'] = {"010", "110", "010", "010", "111"},
        ['2'] = {"111", "001", "111", "100", "111"},
        ['3'] = {"111", "001", "111", "001", "111"},
        ['4'] = {"101", "101", "111", "001", "001"},
        ['5'] = {"111", "100", "111", "001", "111"},
        ['6'] = {"111", "100", "111", "101", "111"},
        ['7'] = {"111", "001", "010", "010", "010"},
        ['8'] = {"111", "101", "111", "101", "111"},
        ['9'] = {"111", "101", "111", "001", "111"},
        [':'] = {"000", "010", "000", "010", "000"},
        ['-'] = {"000", "000", "111", "000", "000"},
        ['.'] = {"000", "000", "000", "000", "010"},
        [','] = {"000", "000", "000", "010", "100"},
        ['\''] = {"010", "100", "000", "000", "000"},
        ['!'] = {"010", "010", "010", "000", "010"},
        ['?'] = {"110", "001", "010", "000", "010"},
        ['('] = {"001", "010", "010", "010", "001"},
        [')'] = {"100", "010", "010", "010", "100"},
        ['['] = {"011", "010", "010", "010", "011"},
        [']'] = {"110", "010", "010", "010", "110"},
        [';'] = {"000", "010", "000", "010", "100"},
        ['"'] = {"101", "101", "000", "000", "000"},
        ['&'] = {"010", "101", "011", "110", "011"},
        ['<'] = {"001", "010", "100", "010", "001"},
        ['>'] = {"100", "010", "001", "010", "100"},
        ['/'] = {"001", "001", "010", "100", "100"},
        ['C'] = {"111", "100", "100", "100", "111"},
        ['D'] = {"110", "101", "101", "101", "110"},
        ['F'] = {"111", "100", "110", "100", "100"},
        ['I'] = {"111", "010", "010", "010", "111"},
        ['L'] = {"100", "100", "100", "100", "111"},
        ['O'] = {"111", "101", "101", "101", "111"},
        ['P'] = {"110", "101", "110", "100", "100"},
        ['R'] = {"110", "101", "110", "101", "101"},
        ['S'] = {"111", "100", "111", "001", "111"},
        ['T'] = {"111", "010", "010", "010", "010"},
        ['U'] = {"101", "101", "101", "101", "111"},
        ['W'] = {"101", "101", "101", "111", "101"},
        ['a'] = {"000", "011", "001", "111", "111"},
        ['c'] = {"000", "000", "111", "100", "111"},
        ['d'] = {"001", "001", "111", "101", "111"},
        ['e'] = {"000", "111", "110", "100", "111"},
        ['f'] = {"011", "010", "111", "010", "010"},
        ['h'] = {"100", "100", "110", "101", "101"},
        ['i'] = {"010", "000", "010", "010", "010"},
        ['k'] = {"100", "101", "110", "101", "101"},
        ['l'] = {"110", "010", "010", "010", "111"},
        ['m'] = {"000", "000", "111", "111", "101"},
        ['n'] = {"000", "000", "110", "101", "101"},
        ['o'] = {"000", "000", "111", "101", "111"},
        ['p'] = {"000", "110", "101", "110", "100"},
        ['r'] = {"000", "000", "110", "101", "100"},
        ['s'] = {"000", "011", "110", "011", "110"},
        ['t'] = {"010", "111", "010", "010", "011"},
        ['u'] = {"000", "000", "101", "101", "111"},
        ['w'] = {"000", "000", "101", "111", "111"},
        ['B'] = {"110", "101", "110", "101", "110"},
        ['G'] = {"111", "100", "101", "101", "111"},
        ['H'] = {"101", "101", "111", "101", "101"},
        ['N'] = {"101", "111", "111", "111", "101"},
        ['Y'] = {"101", "101", "010", "010", "010"},
        ['b'] = {"100", "100", "110", "101", "110"},
        ['g'] = {"000", "111", "101", "111", "001"},
        ['j'] = {"010", "000", "010", "010", "110"},
        ['v'] = {"000", "000", "101", "101", "010"},
        ['x'] = {"000", "000", "101", "010", "101"},
        ['y'] = {"000", "000", "101", "111", "001"},
        ['z'] = {"000", "000", "111", "010", "111"},
        ['%'] = {"101", "001", "010", "100", "101"},
        ['A'] = {"010", "101", "111", "101", "101"},
        ['E'] = {"111", "100", "110", "100", "111"},
        ['J'] = {"001", "001", "001", "101", "111"},
        ['K'] = {"101", "101", "110", "101", "101"},
        ['M'] = {"101", "111", "111", "101", "101"},
        ['Q'] = {"111", "101", "101", "111", "001"},
        ['V'] = {"101", "101", "101", "101", "010"},
        ['X'] = {"101", "101", "010", "101", "101"},
        ['Z'] = {"111", "001", "010", "100", "111"},
        ['q'] = {"000", "111", "101", "111", "001"},
    };

    unsigned char index = (unsigned char)character;
    if (index >= 128) {
        return;
    }

    for (int pixel_y = 0; pixel_y < GLYPH_HEIGHT * scale; pixel_y++) {
        for (int pixel_x = 0; pixel_x < GLYPH_WIDTH * scale; pixel_x++) {
            if (glyphs[index][pixel_y / scale][pixel_x / scale] == '1') {
                draw_black_pixel(x + pixel_x, y + pixel_y);
            }
        }
    }
}

static void draw_text(const char *text, int x, int y, int scale)
{
    for (const char *character = text; *character != '\0'; character++) {
        draw_character(*character, x, y, scale);
        x += (GLYPH_WIDTH + 1) * scale;
    }
}

static void draw_centered_text(const char *text, int center_x, int y, int scale)
{
    int width = ((int)strlen(text) * (GLYPH_WIDTH + 1) - 1) * scale;
    draw_text(text, center_x - width / 2, y, scale);
}

static void draw_setup_page(const ds_wifi_setup_info_t *setup)
{
    memset(frame, 0xFF, sizeof(frame));

    draw_centered_text("Wi-Fi Setup", 100, 15, 3);
    draw_text("SSID", 12, 45, 2);
    draw_text(setup->ssid, 12, 61, 2);
    draw_text("Password", 12, 84, 2);
    draw_text(setup->password, 12, 100, 2);
    draw_text("URL", 12, 123, 2);
    draw_text(setup->url, 12, 139, 2);
    draw_centered_text("Tap to open menu", 100, 177, 2);
}

typedef enum {
    PAGE_SETUP,
    PAGE_MENU,
    PAGE_CLOCK,
    PAGE_WEATHER,
    PAGE_WORDS,
    PAGE_POMODORO,
} page_t;

typedef struct {
    const char *label;
    page_t page;
    int left;
    int top;
    int width;
    int height;
} menu_option_t;

static const menu_option_t menu_options[] = {
    {"Wi-Fi Setup", PAGE_SETUP, 10, 41, 180, 33},
    {"Clock", PAGE_CLOCK, 10, 84, 86, 45},
    {"Weather", PAGE_WEATHER, 104, 84, 86, 45},
    {"Words", PAGE_WORDS, 10, 139, 86, 45},
    {"Pomodoro", PAGE_POMODORO, 104, 139, 86, 45},
};

static void draw_menu_option(const menu_option_t *option)
{
    int right = option->left + option->width - 1;
    int bottom = option->top + option->height - 1;
    for (int x = option->left; x <= right; x++) {
        draw_black_pixel(x, option->top);
        draw_black_pixel(x, bottom);
    }
    for (int y = option->top + 1; y < bottom; y++) {
        draw_black_pixel(option->left, y);
        draw_black_pixel(right, y);
    }

    draw_centered_text(option->label, option->left + option->width / 2,
                       option->top + (option->height - GLYPH_HEIGHT * 2) / 2, 2);
}

static void draw_menu_page(void)
{
    memset(frame, 0xFF, sizeof(frame));

    draw_centered_text("Options", 100, 12, 4);
    for (size_t i = 0; i < sizeof(menu_options) / sizeof(menu_options[0]); i++) {
        draw_menu_option(&menu_options[i]);
    }
}

typedef struct {
    bool tracking;
    bool moved;
    bool discard_until_release;
    TickType_t started_at;
    ds_touch_sample_t origin;
    ds_touch_sample_t latest;
} touch_tracker_t;

typedef enum {
    TOUCH_NONE,
    TOUCH_TAP,
    TOUCH_HOLD,
    TOUCH_LEFT,
    TOUCH_RIGHT,
    TOUCH_DOWN,
} touch_action_t;

static bool clock_is_set(time_t now)
{
    return now >= 1704067200;
}

static void draw_detail_page(const char *title)
{
    memset(frame, 0xFF, sizeof(frame));
    draw_centered_text(title, 100, 16, 4);
    draw_text("Back", 12, 178, 3);
}

static void draw_clock_page(time_t now, const ds_weather_cache_t *weather)
{
    draw_detail_page("Clock");
    if (!clock_is_set(now)) {
        draw_centered_text("Waiting for time", 100, 86, 2);
        return;
    }

    struct tm local;
    char text[6];
    localtime_r(&now, &local);
    strftime(text, sizeof(text), "%H:%M", &local);
    draw_centered_text(text, 100, 74, 8);
    draw_centered_text("Eastern time", 100, 122, 2);
    if (weather != NULL) {
        char conditions[24];
        snprintf(conditions, sizeof(conditions), "%.0f C  %d%%",
                 weather->weather.temperature_c, weather->weather.humidity_percent);
        draw_centered_text(weather->location, 100, 140, 2);
        draw_centered_text(conditions, 100, 154, 2);
    }
}

typedef struct {
    ds_city_t city;
    esp_err_t status;
    ds_weather_cache_t cache;
} weather_response_t;

static QueueHandle_t weather_requests;
static QueueHandle_t weather_responses;

static void network_worker(void *arg)
{
    (void)arg;

    while (1) {
        ds_city_t city;
        if (xQueueReceive(weather_requests, &city, portMAX_DELAY) == pdTRUE) {
            weather_response_t response = {.city = city};
            int64_t started = esp_timer_get_time();
            response.status = ds_weather_fetch(city, &response.cache);
            printf("Weather request took %" PRId64 " ms: %s\n",
                   (esp_timer_get_time() - started) / 1000, esp_err_to_name(response.status));
            if (response.status == ESP_OK) {
                response.cache.fetched_at = time(NULL);
                esp_err_t saved = ds_weather_cache_save(city, &response.cache);
                if (saved != ESP_OK) {
                    printf("Could not save weather cache: %s\n", esp_err_to_name(saved));
                }
            }
            xQueueSend(weather_responses, &response, portMAX_DELAY);
        }
    }
}

static void draw_loading_page(const char *title)
{
    draw_detail_page(title);
    draw_centered_text("Loading...", 100, 87, 4);
}

typedef enum {
    WEATHER_NOTE_NONE,
    WEATHER_NOTE_UPDATING,
    WEATHER_NOTE_CACHED,
} weather_note_t;

static void draw_weather_page(ds_city_t city, esp_err_t result, const ds_weather_cache_t *cache,
                              weather_note_t note)
{
    draw_detail_page("Weather");
    const char *location = result == ESP_OK ? cache->location :
        city == DS_CITY_AUTO ? "IP location" : ds_weather_city_name(city);
    draw_centered_text(location, 100, 51, strlen(location) > 16 ? 2 : 3);

    if (result == ESP_OK) {
        const ds_weather_t *weather = &cache->weather;
        char text[24];
        snprintf(text, sizeof(text), "%.1f C", weather->temperature_c);
        draw_centered_text(text, 100, 78, 5);
        snprintf(text, sizeof(text), "Humidity %d%%", weather->humidity_percent);
        draw_centered_text(text, 100, 115, 2);
        draw_centered_text(ds_weather_description(weather->weather_code), 100, 130, 3);
        if (note != WEATHER_NOTE_NONE) {
            draw_centered_text(note == WEATHER_NOTE_UPDATING ? "Updating..." : "Cached weather",
                               100, 154, 2);
        }
    } else {
        const char *message = result == ESP_ERR_INVALID_STATE ? "Waiting for network"
                                                              : "Weather unavailable";
        draw_centered_text(message, 100, 88, 2);
    }

    draw_text("Refresh", 108, 178, 3);
}

static void draw_word_mark(uint32_t mark, int x, int y, int scale)
{
    static const struct {
        uint32_t mark;
        uint8_t rows[2];
    } marks[] = {
        {0x300, {4, 2}}, // Grave
        {0x301, {1, 2}}, // Acute
        {0x302, {2, 5}}, // Circumflex
        {0x303, {3, 6}}, // Tilde
        {0x308, {5, 0}}, // Diaeresis
        {0x327, {2, 4}}, // Cedilla
    };
    for (size_t i = 0; i < sizeof(marks) / sizeof(marks[0]); i++) {
        if (marks[i].mark != mark) {
            continue;
        }
        int top = mark == 0x327 ? y + GLYPH_HEIGHT * scale : y - 3 * scale;
        for (int row = 0; row < 2 * scale; row++) {
            for (int col = 0; col < GLYPH_WIDTH * scale; col++) {
                if ((marks[i].rows[row / scale] & (4 >> (col / scale))) != 0) {
                    draw_black_pixel(x + col, top + row);
                }
            }
        }
        return;
    }
}

static void draw_word_glyph(uint32_t codepoint, int x, int y, int scale)
{
    static const struct {
        uint32_t codepoint;
        char base;
        uint16_t mark;
    } accented[] = {
        {0xc0, 'A', 0x300}, {0xc2, 'A', 0x302}, {0xc4, 'A', 0x308},
        {0xc7, 'C', 0x327}, {0xc8, 'E', 0x300}, {0xc9, 'E', 0x301},
        {0xca, 'E', 0x302}, {0xcb, 'E', 0x308}, {0xce, 'I', 0x302},
        {0xcf, 'I', 0x308}, {0xd4, 'O', 0x302}, {0xd6, 'O', 0x308},
        {0xd9, 'U', 0x300}, {0xdb, 'U', 0x302}, {0xdc, 'U', 0x308},
        {0xe0, 'a', 0x300}, {0xe2, 'a', 0x302}, {0xe4, 'a', 0x308},
        {0xe7, 'c', 0x327}, {0xe8, 'e', 0x300}, {0xe9, 'e', 0x301},
        {0xea, 'e', 0x302}, {0xeb, 'e', 0x308}, {0xee, 'i', 0x302},
        {0xef, 'i', 0x308}, {0xf4, 'o', 0x302}, {0xf6, 'o', 0x308},
        {0xf9, 'u', 0x300}, {0xfb, 'u', 0x302}, {0xfc, 'u', 0x308},
        {0xff, 'y', 0x308}, {0x178, 'Y', 0x308},
    };
    static const struct {
        uint32_t codepoint;
        uint8_t rows[5];
    } extra[] = {
        {0x00f8, {1, 7, 7, 7, 4}},                   // ø
        {0x0251, {0, 7, 5, 5, 7}},                   // ɑ
        {0x0254, {0, 6, 1, 1, 6}},                   // ɔ
        {0x0259, {0, 6, 3, 5, 2}},                   // ə
        {0x025b, {0, 3, 6, 4, 3}},                   // ɛ
        {0x0265, {0, 7, 5, 1, 1}},                   // ɥ
        {0x0272, {0, 6, 5, 5, 4}},                   // ɲ
        {0x0281, {0, 7, 5, 6, 5}},                   // ʁ
        {0x0283, {3, 2, 2, 2, 6}},                   // ʃ
        {0x0292, {7, 2, 3, 1, 6}},                   // ʒ
        {0x02c8, {2, 2, 0, 0, 0}},                   // ˈ
        {0x02cc, {0, 0, 0, 2, 2}},                   // ˌ
        {0x02d0, {7, 2, 0, 2, 7}},                   // ː
        {0x00c6, {15, 20, 30, 20, 23}},              // Æ
        {0x00e6, {0, 14, 11, 30, 31}},               // æ
        {0x0152, {15, 20, 22, 20, 15}},              // Œ
        {0x0153, {0, 15, 21, 22, 15}},               // œ
    };

    if (codepoint < 0x80) {
        draw_character((char)codepoint, x, y, scale);
        return;
    }
    if (codepoint == 0x0261 || codepoint == 0x2019 || codepoint == 0x2018 ||
        codepoint == 0x2013 || codepoint == 0x2014) {
        char base = codepoint == 0x0261 ? 'g' : codepoint >= 0x2018 ? '\'' : '-';
        draw_character(base, x, y, scale);
        return;
    }
    for (size_t i = 0; i < sizeof(accented) / sizeof(accented[0]); i++) {
        if (accented[i].codepoint == codepoint) {
            draw_character(accented[i].base, x, y, scale);
            draw_word_mark(accented[i].mark, x, y, scale);
            return;
        }
    }
    for (size_t i = 0; i < sizeof(extra) / sizeof(extra[0]); i++) {
        if (extra[i].codepoint != codepoint) {
            continue;
        }
        int width = ds_words_glyph_columns(codepoint) == 2 ? 5 : GLYPH_WIDTH;
        for (int row = 0; row < GLYPH_HEIGHT * scale; row++) {
            for (int col = 0; col < width * scale; col++) {
                if ((extra[i].rows[row / scale] & (1 << (width - 1 - col / scale))) != 0) {
                    draw_black_pixel(x + col, y + row);
                }
            }
        }
        return;
    }
    draw_character('?', x, y, scale);
}

static void draw_word_line(const char *start, const char *end, int y, int max_scale)
{
    int columns = 0;
    for (const char *cursor = start; cursor < end;) {
        columns += ds_words_glyph_columns(ds_words_next_codepoint(&cursor));
    }
    int scale = columns <= 16 ? max_scale : 2;
    int x = (DS_DISPLAY_WIDTH - ((GLYPH_WIDTH + 1) * columns - 1) * scale) / 2;
    int previous_x = x;
    while (start < end) {
        uint32_t codepoint = ds_words_next_codepoint(&start);
        int glyph_columns = ds_words_glyph_columns(codepoint);
        if (glyph_columns == 0) {
            draw_word_mark(codepoint, previous_x, y, scale);
        } else {
            draw_word_glyph(codepoint, x, y, scale);
            previous_x = x;
            x += (GLYPH_WIDTH + 1) * scale * glyph_columns;
        }
    }
}

static void draw_words_page(unsigned int index)
{
    draw_detail_page("Words");
    ds_word_t card;
    size_t count;
    ds_words_card(&card, index, &count);
    draw_word_line(card.word, card.word + strlen(card.word), 61, 3);
    draw_word_line(card.pronunciation, card.pronunciation + strlen(card.pronunciation), 87, 2);

    enum { LINE_COLUMNS = 24 };
    const char *remaining = card.meaning;
    for (int y = 106; *remaining != '\0'; y += 14) {
        const char *end = remaining;
        const char *space = NULL;
        int columns = 0;
        while (*end != '\0') {
            const char *next = end;
            uint32_t codepoint = ds_words_next_codepoint(&next);
            columns += ds_words_glyph_columns(codepoint);
            if (codepoint == ' ') {
                space = end;
            }
            if (columns > LINE_COLUMNS) {
                if (space != NULL && space > remaining) {
                    end = space;
                }
                break;
            }
            end = next;
        }
        draw_word_line(remaining, end, y, 2);
        remaining = end;
        while (*remaining == ' ') {
            remaining++;
        }
    }

    char position[16];
    snprintf(position, sizeof(position), "%u/%u", (unsigned)(index % count + 1), (unsigned)count);
    draw_centered_text(position, 100, 183, 1);
    draw_text("Next", 140, 178, 3);
}

static int timer_seconds_left(int64_t deadline)
{
    int64_t remaining = deadline - esp_timer_get_time();
    return remaining > 0 ? (int)((remaining + 999999) / 1000000) : 0;
}

static void draw_pomodoro_page(int seconds, bool running, bool resting, int round, int rounds)
{
    draw_detail_page("Pomodoro");

    char text[16];
    snprintf(text, sizeof(text), "%02d:%02d", seconds / 60, seconds % 60);
    draw_centered_text(text, 100, 74, 8);
    snprintf(text, sizeof(text), "%s %d/%d", resting ? "Rest" : "Focus",
             round, rounds);
    draw_centered_text(text, 100, 51, 2);
    draw_centered_text(running ? "Tap to pause" : seconds == 0 ? "Session complete" : "Tap to start",
                       100, 128, 2);
    draw_text("Reset", 128, 178, 3);
}

static touch_action_t read_touch(touch_tracker_t *tracker, ds_touch_sample_t *origin)
{
    ds_touch_sample_t sample;
    if (ds_touch_read(&sample) != ESP_OK) {
        tracker->discard_until_release |= tracker->tracking;
        tracker->tracking = false;
        return TOUCH_NONE;
    }

    if (tracker->discard_until_release) {
        tracker->discard_until_release = sample.pressed;
        return TOUCH_NONE;
    }

    if (sample.pressed) {
        if (!tracker->tracking) {
            tracker->tracking = true;
            tracker->moved = false;
            tracker->origin = sample;
            tracker->started_at = xTaskGetTickCount();
        }
        tracker->latest = sample;
        tracker->moved |= abs((int)sample.x - tracker->origin.x) > 14 ||
                          abs((int)sample.y - tracker->origin.y) > 14;
        return TOUCH_NONE;
    }

    if (!tracker->tracking) {
        return TOUCH_NONE;
    }
    tracker->tracking = false;
    *origin = tracker->origin;

    if (origin->x >= DS_DISPLAY_WIDTH || origin->y >= DS_DISPLAY_HEIGHT ||
        tracker->latest.x >= DS_DISPLAY_WIDTH || tracker->latest.y >= DS_DISPLAY_HEIGHT) {
        return TOUCH_NONE;
    }

    TickType_t duration = xTaskGetTickCount() - tracker->started_at;
    if (!tracker->moved) {
        if (duration <= pdMS_TO_TICKS(300)) {
            return TOUCH_TAP;
        }
        return duration >= pdMS_TO_TICKS(1500) ? TOUCH_HOLD : TOUCH_NONE;
    }

    int dx = tracker->latest.x - origin->x;
    int dy = tracker->latest.y - origin->y;
    if (abs(dx) >= 24 && abs(dx) > abs(dy)) {
        return dx < 0 ? TOUCH_LEFT : TOUCH_RIGHT;
    }
    return dy >= 24 && dy > abs(dx) ? TOUCH_DOWN : TOUCH_NONE;
}

static page_t select_menu_option(ds_touch_sample_t tap)
{
    for (size_t i = 0; i < sizeof(menu_options) / sizeof(menu_options[0]); i++) {
        const menu_option_t *option = &menu_options[i];
        if (tap.x >= option->left && tap.x < option->left + option->width &&
            tap.y >= option->top && tap.y < option->top + option->height) {
            return option->page;
        }
    }
    return PAGE_MENU;
}

void app_main(void)
{
    printf("===== DesktopScreenLearn =====\n");

    ds_wifi_setup_info_t setup = ds_wifi_setup_start();
    ds_display_init();
    ds_beep_gpio_init();
    ds_touch_init();

    weather_requests = xQueueCreate(1, sizeof(ds_city_t));
    weather_responses = xQueueCreate(1, sizeof(weather_response_t));
    ESP_ERROR_CHECK(weather_requests != NULL && weather_responses != NULL
                    ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreate(network_worker, "web-data", 8192, NULL, 4, NULL) == pdPASS
                    ? ESP_OK : ESP_ERR_NO_MEM);

    setenv("TZ", "EST5EDT,M3.2.0/2,M11.1.0/2", 1);
    tzset();

    TickType_t startup_wait = setup.trying_saved_wifi ? pdMS_TO_TICKS(8000) : 0;
    page_t page = ds_wifi_setup_wait_connected(startup_wait) ? PAGE_CLOCK : PAGE_SETUP;
    bool open_clock_on_connect = page == PAGE_SETUP;
    touch_tracker_t touch = {0};
    bool redraw = true;
    bool sync_started = false;
    bool refresh_weather = false;
    bool weather_in_flight = false;
    ds_city_t requested_city = DS_CITY_COUNT;
    ds_preferences_t preferences = ds_preferences_load();
    ds_preferences_t timer_preferences = preferences;
    bool timer_started = false;
    int64_t next_preferences_check = 0;
    int64_t weather_retry_after = 0;
    ds_weather_cache_t weather = {0};
    bool has_weather = ds_weather_cache_load(preferences.city, &weather);
    esp_err_t weather_result = ESP_ERR_INVALID_STATE;
    unsigned int word_index = 0;
    int64_t timer_deadline = 0;
    int paused_seconds = timer_preferences.focus_minutes * 60;
    int pomodoro_round = 1;
    bool resting = false;
    time_t displayed_minute = -1;
    int displayed_timer_seconds = -1;
    page_t displayed_page = PAGE_SETUP;
    bool has_displayed_page = false;
    bool displayed_online = false;
    bool displayed_loading = false;
    weather_note_t displayed_weather_note = WEATHER_NOTE_NONE;
    int64_t last_user_activity = esp_timer_get_time();

    while (1) {
        bool online = ds_wifi_setup_wait_connected(0);
        if (online && !sync_started) {
            esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
            esp_sntp_setservername(0, "pool.ntp.org");
            esp_sntp_init();
            sync_started = true;
        }

        int64_t now_us = esp_timer_get_time();
        if (now_us >= next_preferences_check) {
            ds_preferences_t updated = ds_preferences_load();
            if (updated.city != preferences.city) {
                weather_result = ESP_ERR_INVALID_STATE;
                has_weather = ds_weather_cache_load(updated.city, &weather);
                weather_retry_after = 0;
                redraw = redraw || page == PAGE_WEATHER || page == PAGE_CLOCK;
            }
            if (!timer_started && (updated.focus_minutes != timer_preferences.focus_minutes ||
                                   updated.rest_minutes != timer_preferences.rest_minutes ||
                                   updated.rounds != timer_preferences.rounds)) {
                timer_preferences = updated;
                paused_seconds = timer_preferences.focus_minutes * 60;
                redraw = redraw || page == PAGE_POMODORO;
            }
            preferences = updated;
            next_preferences_check = now_us + 1000000;
        }

        ds_touch_sample_t tap;
        page_t previous = page;
        bool loading_view = displayed_loading && displayed_page == page;
        bool request_network = false;

        touch_action_t action = read_touch(&touch, &tap);
        if (action != TOUCH_NONE || touch.tracking) {
            last_user_activity = esp_timer_get_time();
        }
        if (action == TOUCH_RIGHT && page != PAGE_MENU) {
            page = PAGE_MENU;
            open_clock_on_connect = false;
        } else if (action == TOUCH_HOLD && page == PAGE_MENU) {
            page = PAGE_SETUP;
            open_clock_on_connect = false;
        } else if (action == TOUCH_LEFT && page == PAGE_WORDS) {
            word_index++;
            redraw = true;
        } else if (action == TOUCH_DOWN && !loading_view &&
                   (page == PAGE_MENU || page == PAGE_WEATHER || page == PAGE_CLOCK)) {
            refresh_weather = true;
            request_network = true;
        } else if (action == TOUCH_TAP && (!loading_view || (tap.y >= 166 && tap.x < 85))) {
            ds_gpio_set_beep(1);
            vTaskDelay(pdMS_TO_TICKS(20));
            ds_gpio_set_beep(0);
            if (page == PAGE_SETUP) {
                page = PAGE_MENU;
            } else if (page == PAGE_MENU) {
                page = select_menu_option(tap);
                open_clock_on_connect = false;
            } else if (tap.y >= 166 && tap.x < 85) {
                page = PAGE_MENU;
            } else if (page == PAGE_WEATHER && tap.y >= 166 && tap.x >= 100) {
                refresh_weather = true;
                request_network = true;
            } else if (page == PAGE_WORDS && tap.y >= 166 && tap.x >= 120) {
                word_index++;
                redraw = true;
            } else if (page == PAGE_POMODORO) {
                if (tap.y >= 166 && tap.x >= 110) {
                    timer_deadline = 0;
                    timer_started = false;
                    timer_preferences = preferences;
                    paused_seconds = timer_preferences.focus_minutes * 60;
                    pomodoro_round = 1;
                    resting = false;
                } else if (tap.y < 166) {
                    if (timer_deadline != 0) {
                        paused_seconds = timer_seconds_left(timer_deadline);
                        timer_deadline = 0;
                    } else {
                        if (paused_seconds == 0) {
                            timer_preferences = preferences;
                            paused_seconds = timer_preferences.focus_minutes * 60;
                            pomodoro_round = 1;
                            resting = false;
                        }
                        timer_started = true;
                        timer_deadline = esp_timer_get_time() + (int64_t)paused_seconds * 1000000;
                    }
                }
                redraw = true;
            }
        }

        if (ds_wifi_setup_take_menu_request()) {
            page = PAGE_MENU;
            open_clock_on_connect = false;
        }
        if (page == PAGE_SETUP && open_clock_on_connect && online && !touch.tracking) {
            page = PAGE_CLOCK;
            open_clock_on_connect = false;
        }
        if (page != previous) {
            last_user_activity = esp_timer_get_time();
            request_network |= page == PAGE_SETUP || page == PAGE_CLOCK ||
                               page == PAGE_WEATHER;
        }
        if (request_network) {
            esp_err_t result = ds_wifi_setup_resume();
            if (result != ESP_OK) {
                printf("Could not resume Wi-Fi: %s\n", esp_err_to_name(result));
            }
        }
        redraw = redraw || page != previous;

        time_t now = time(NULL);
        time_t minute = clock_is_set(now) ? now / 60 : -1;
        if (page == PAGE_CLOCK && minute != displayed_minute) {
            redraw = true;
        }

        int seconds_left = timer_deadline != 0 ? timer_seconds_left(timer_deadline)
                                               : paused_seconds;
        if (timer_deadline != 0 && seconds_left == 0) {
            if (!resting && pomodoro_round == timer_preferences.rounds) {
                timer_deadline = 0;
                paused_seconds = 0;
            } else {
                if (resting) {
                    pomodoro_round++;
                }
                resting = !resting;
                seconds_left = (resting ? timer_preferences.rest_minutes : timer_preferences.focus_minutes) * 60;
                timer_deadline += (int64_t)seconds_left * 1000000;
            }
            redraw = redraw || page == PAGE_POMODORO;
            ds_gpio_set_beep(1);
            vTaskDelay(pdMS_TO_TICKS(50));
            ds_gpio_set_beep(0);
        }
        if (page == PAGE_POMODORO && !touch.tracking &&
            seconds_left != displayed_timer_seconds) {
            redraw = true;
        }

        weather_response_t response;
        if (xQueueReceive(weather_responses, &response, 0) == pdTRUE) {
            weather_in_flight = false;
            if (response.city == (ds_city_t)preferences.city) {
                weather_result = response.status;
                if (response.status == ESP_OK) {
                    weather = response.cache;
                    has_weather = true;
                    weather_retry_after = 0;
                } else {
                    weather_retry_after = esp_timer_get_time() + 60000000;
                }
                redraw = redraw || page == PAGE_WEATHER || page == PAGE_CLOCK;
            }
        }

        bool fresh_weather = has_weather && ds_weather_cache_is_fresh(&weather, now);
        bool requested_current_city = weather_in_flight && requested_city == (ds_city_t)preferences.city;
        if (requested_current_city) {
            refresh_weather = false;
        }
        bool can_fetch = online && clock_is_set(now);
        bool needs_weather = ((page == PAGE_WEATHER || page == PAGE_CLOCK) && !fresh_weather &&
                              now_us >= weather_retry_after) ||
                             (refresh_weather && (page == PAGE_MENU || page == PAGE_WEATHER ||
                                                  page == PAGE_CLOCK));
        bool fetch_weather = can_fetch && needs_weather && !weather_in_flight;
        bool updating = requested_current_city || (can_fetch && needs_weather);
        bool loading = page == PAGE_WEATHER && !has_weather && updating;
        weather_note_t weather_note = WEATHER_NOTE_NONE;
        if (page == PAGE_WEATHER && has_weather) {
            if (updating) {
                weather_note = WEATHER_NOTE_UPDATING;
            } else if (!online || !fresh_weather || weather_result != ESP_OK) {
                weather_note = WEATHER_NOTE_CACHED;
            }
        }
        redraw = redraw || loading != displayed_loading || weather_note != displayed_weather_note;

        if (page == PAGE_WORDS && ds_wifi_setup_take_words_update()) {
            redraw = true;
        }

        if (redraw || online != displayed_online) {
            switch (page) {
            case PAGE_SETUP:
                draw_setup_page(&setup);
                break;
            case PAGE_MENU:
                draw_menu_page();
                break;
            case PAGE_CLOCK:
                draw_clock_page(now, has_weather ? &weather : NULL);
                displayed_minute = minute;
                break;
            case PAGE_WEATHER:
                if (loading) {
                    draw_loading_page("Weather");
                } else {
                    draw_weather_page(preferences.city, has_weather ? ESP_OK : weather_result,
                                      &weather, weather_note);
                }
                break;
            case PAGE_WORDS:
                draw_words_page(word_index);
                break;
            case PAGE_POMODORO:
                draw_pomodoro_page(seconds_left, timer_deadline != 0, resting,
                                   pomodoro_round, timer_preferences.rounds);
                displayed_timer_seconds = seconds_left;
                break;
            }

            if (online) {
                draw_wifi_icon();
            }
            bool partial = has_displayed_page && displayed_page == page &&
                           (!redraw || page == PAGE_CLOCK || page == PAGE_POMODORO ||
                            page == PAGE_WEATHER);
            if (!ds_display_present(frame, partial)) {
                return;
            }
            displayed_page = page;
            displayed_online = online;
            displayed_loading = loading;
            displayed_weather_note = weather_note;
            has_displayed_page = true;
            redraw = false;
        }

        if (fetch_weather) {
            ds_city_t city = preferences.city;
            if (xQueueSend(weather_requests, &city, 0) == pdTRUE) {
                requested_city = city;
                weather_in_flight = true;
                refresh_weather = false;
            }
        }

        now_us = esp_timer_get_time();
        if (page != PAGE_SETUP && now_us - last_user_activity >= IDLE_TIMEOUT_US &&
            !touch.tracking && !weather_in_flight &&
            ds_wifi_setup_idle(IDLE_TIMEOUT_US) && page == PAGE_MENU) {
            if (displayed_online) {
                continue;
            }
            int64_t sleep_us = SLEEP_CHECK_INTERVAL_US;
            if (timer_deadline != 0 && timer_deadline - now_us < sleep_us) {
                sleep_us = timer_deadline - now_us;
            }
            if (sleep_us > 0 && ds_touch_sleep_until_contact((uint64_t)sleep_us)) {
                last_user_activity = esp_timer_get_time();
                continue;
            }
        }

        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
