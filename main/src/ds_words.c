#include "ds_words.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "nvs.h"

#define WORDS_NAMESPACE "word_cards"
#define WORDS_SLOT_KEY "french_slot"

typedef struct {
    uint16_t count;
    ds_word_t cards[DS_WORD_LIMIT];
} word_deck_t;

static const ds_word_t starter_cards[] = {
#include "ds_french_words.inc"
};

static const char *const deck_files[] = {
    "/storage/.words-v1-a", "/storage/.words-v1-b",
};
static const char *const TAG = "words";
static portMUX_TYPE deck_lock = portMUX_INITIALIZER_UNLOCKED;
static word_deck_t *current_deck;
static uint8_t active_slot;

uint32_t ds_words_next_codepoint(const char **text)
{
    const unsigned char *bytes = (const unsigned char *)*text;
    uint32_t value = *bytes++;
    if (value == 0) {
        return 0;
    }
    *text += 1;
    if (value < 0x80) {
        return value;
    }

    unsigned trailing;
    uint32_t minimum;
    if (value >= 0xc2 && value <= 0xdf) {
        value &= 0x1f;
        trailing = 1;
        minimum = 0x80;
    } else if (value >= 0xe0 && value <= 0xef) {
        value &= 0x0f;
        trailing = 2;
        minimum = 0x800;
    } else if (value >= 0xf0 && value <= 0xf4) {
        value &= 0x07;
        trailing = 3;
        minimum = 0x10000;
    } else {
        return 0xfffd;
    }

    for (unsigned i = 0; i < trailing; i++) {
        if ((bytes[i] & 0xc0) != 0x80) {
            return 0xfffd;
        }
        value = (value << 6) | (bytes[i] & 0x3f);
    }
    *text += trailing;
    if (value < minimum || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) {
        return 0xfffd;
    }
    return value;
}

int ds_words_glyph_columns(uint32_t codepoint)
{
    if (codepoint >= 0x300 && codepoint <= 0x36f) {
        return 0;
    }
    return codepoint == 0xc6 || codepoint == 0xe6 ||
           codepoint == 0x152 || codepoint == 0x153 ? 2 : 1;
}

static bool valid_field(const char *field, size_t capacity, size_t glyph_limit)
{
    if (field[0] == '\0' || strnlen(field, capacity) == capacity) {
        return false;
    }
    size_t glyphs = 0;
    while (*field != '\0') {
        uint32_t codepoint = ds_words_next_codepoint(&field);
        if (codepoint < 0x20 || (codepoint >= 0x7f && codepoint <= 0x9f) ||
            codepoint == 0xfffd) {
            return false;
        }
        int columns = ds_words_glyph_columns(codepoint);
        if (columns == 0 && glyphs == 0) {
            return false;
        }
        glyphs += columns;
    }
    return glyphs > 0 && glyphs <= glyph_limit;
}

static bool valid_card(const ds_word_t *card)
{
    return valid_field(card->word, sizeof(card->word), 24) &&
           valid_field(card->pronunciation, sizeof(card->pronunciation), 24) &&
           valid_field(card->meaning, sizeof(card->meaning), 64);
}

void ds_words_init(void)
{
    nvs_handle_t storage;
    if (nvs_open(WORDS_NAMESPACE, NVS_READONLY, &storage) != ESP_OK) {
        return;
    }
    uint8_t slot;
    esp_err_t result = nvs_get_u8(storage, WORDS_SLOT_KEY, &slot);
    nvs_close(storage);
    if (result != ESP_OK || slot >= sizeof(deck_files) / sizeof(deck_files[0])) {
        return;
    }
    active_slot = slot;

    word_deck_t *deck = malloc(sizeof(*deck));
    FILE *file = fopen(deck_files[slot], "rb");
    bool valid = deck != NULL && file != NULL &&
                 fread(&deck->count, sizeof(deck->count), 1, file) == 1 &&
                 deck->count > 0 && deck->count <= DS_WORD_LIMIT &&
                 fread(deck->cards, sizeof(deck->cards[0]), deck->count, file) == deck->count;
    if (file != NULL) {
        fclose(file);
    }
    for (size_t i = 0; valid && i < deck->count; i++) {
        valid = valid_card(&deck->cards[i]);
    }
    if (valid) {
        current_deck = deck;
    } else {
        free(deck);
        ESP_LOGW(TAG, "Could not read the saved word deck; using starter cards");
    }
}

size_t ds_words_count(void)
{
    portENTER_CRITICAL(&deck_lock);
    size_t count = current_deck ? current_deck->count :
                                 sizeof(starter_cards) / sizeof(starter_cards[0]);
    portEXIT_CRITICAL(&deck_lock);
    return count;
}

void ds_words_card(ds_word_t *card, size_t index, size_t *count)
{
    portENTER_CRITICAL(&deck_lock);
    const ds_word_t *cards = current_deck ? current_deck->cards : starter_cards;
    *count = current_deck ? current_deck->count :
                           sizeof(starter_cards) / sizeof(starter_cards[0]);
    *card = cards[index % *count];
    portEXIT_CRITICAL(&deck_lock);
}

static esp_err_t save_deck(const word_deck_t *deck)
{
    // Write the inactive file before switching the committed NVS slot.
    uint8_t slot = active_slot ^ 1;
    FILE *file = fopen(deck_files[slot], "wb");
    if (file == NULL) {
        return ESP_FAIL;
    }
    bool written = fwrite(&deck->count, sizeof(deck->count), 1, file) == 1 &&
                   fwrite(deck->cards, sizeof(deck->cards[0]), deck->count, file) == deck->count;
    int closed = fclose(file);
    if (!written || closed != 0) {
        return ESP_FAIL;
    }

    nvs_handle_t storage;
    esp_err_t result = nvs_open(WORDS_NAMESPACE, NVS_READWRITE, &storage);
    if (result == ESP_OK) {
        result = nvs_set_u8(storage, WORDS_SLOT_KEY, slot);
        if (result == ESP_OK) {
            result = nvs_commit(storage);
        }
        nvs_close(storage);
    }
    if (result == ESP_OK) {
        active_slot = slot;
    }
    return result;
}

static bool csv_end_of_row(char c)
{
    return c == '\0' || c == '\n' || c == '\r';
}

static void skip_csv_spaces(const char **input)
{
    while (**input == ' ' || **input == '\t') {
        (*input)++;
    }
}

static bool read_csv_field(const char **input, char *field, size_t capacity)
{
    skip_csv_spaces(input);
    const char *cursor = *input;
    bool quoted = *cursor == '"';
    if (quoted) {
        cursor++;
    }
    size_t length = 0;
    while (!csv_end_of_row(*cursor)) {
        if (*cursor == '"') {
            if (!quoted) {
                return false;
            }
            cursor++;
            if (*cursor != '"') {
                skip_csv_spaces(&cursor);
                quoted = false;
                break;
            }
        } else if (!quoted && *cursor == ',') {
            break;
        }
        if (length + 1 == capacity) {
            return false;
        }
        field[length++] = *cursor++;
    }
    if (quoted) {
        return false;
    }
    while (length > 0 && (field[length - 1] == ' ' || field[length - 1] == '\t')) {
        length--;
    }
    field[length] = '\0';
    *input = cursor;
    return true;
}

static bool read_csv_card(const char **csv, ds_word_t *card)
{
    if (!read_csv_field(csv, card->word, sizeof(card->word)) || **csv != ',') {
        return false;
    }
    (*csv)++;
    if (!read_csv_field(csv, card->pronunciation, sizeof(card->pronunciation)) || **csv != ',') {
        return false;
    }
    (*csv)++;
    return read_csv_field(csv, card->meaning, sizeof(card->meaning)) && csv_end_of_row(**csv);
}

static bool is_csv_header(const ds_word_t *card)
{
    return strcasecmp(card->word, "word") == 0 &&
           (strcasecmp(card->pronunciation, "pronounciation") == 0 ||
            strcasecmp(card->pronunciation, "pronunciation") == 0) &&
           strcasecmp(card->meaning, "meaning") == 0;
}

static esp_err_t merge_csv(word_deck_t *deck, const char *csv, ds_words_import_t *import)
{
    if (strncmp(csv, "\xef\xbb\xbf", 3) == 0) {
        csv += 3;
    }
    bool first_row = true;
    for (import->row = 1; *csv != '\0'; import->row++) {
        skip_csv_spaces(&csv);
        if (!csv_end_of_row(*csv)) {
            ds_word_t card = {0};
            if (!read_csv_card(&csv, &card)) {
                return ESP_ERR_INVALID_ARG;
            }
            if (!first_row || !is_csv_header(&card)) {
                if (!valid_card(&card)) {
                    return ESP_ERR_INVALID_ARG;
                }
                size_t index = 0;
                while (index < deck->count && strcasecmp(deck->cards[index].word, card.word) != 0) {
                    index++;
                }
                if (index == deck->count) {
                    if (deck->count == DS_WORD_LIMIT) {
                        return ESP_ERR_INVALID_SIZE;
                    }
                    deck->count++;
                }
                deck->cards[index] = card;
                import->saved++;
            }
            first_row = false;
        }
        if (*csv == '\r') {
            csv++;
        }
        if (*csv == '\n') {
            csv++;
        }
    }
    return import->saved == 0 ? ESP_ERR_NOT_FOUND : ESP_OK;
}

esp_err_t ds_words_import_csv(const char *csv, ds_words_import_t *import)
{
    *import = (ds_words_import_t){0};
    // The setup server serializes imports. Readers only copy individual cards.
    word_deck_t *staged = malloc(sizeof(*staged));
    if (staged == NULL) {
        return ESP_ERR_NO_MEM;
    }
    if (current_deck != NULL) {
        staged->count = current_deck->count;
        memcpy(staged->cards, current_deck->cards, staged->count * sizeof(staged->cards[0]));
    } else {
        staged->count = sizeof(starter_cards) / sizeof(starter_cards[0]);
        memcpy(staged->cards, starter_cards, sizeof(starter_cards));
    }

    esp_err_t result = merge_csv(staged, csv, import);
    if (result == ESP_OK) {
        result = save_deck(staged);
    }
    if (result == ESP_OK) {
        portENTER_CRITICAL(&deck_lock);
        word_deck_t *previous = current_deck;
        current_deck = staged;
        portEXIT_CRITICAL(&deck_lock);
        free(previous);
    } else {
        free(staged);
    }
    return result;
}
