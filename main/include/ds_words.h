#ifndef DS_WORDS_H
#define DS_WORDS_H

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

enum {
    DS_WORD_LIMIT = 160,
    DS_WORD_LENGTH = 48,
    DS_PRONUNCIATION_LENGTH = 72,
    DS_MEANING_LENGTH = 96,
    DS_WORD_CSV_LIMIT = 24 * 1024,
};

typedef struct {
    char word[DS_WORD_LENGTH + 1];
    char pronunciation[DS_PRONUNCIATION_LENGTH + 1];
    char meaning[DS_MEANING_LENGTH + 1];
} ds_word_t;

typedef struct {
    size_t row;
    size_t saved;
} ds_words_import_t;

void ds_words_init(void);
size_t ds_words_count(void);
void ds_words_card(ds_word_t *card, size_t index, size_t *count);
esp_err_t ds_words_import_csv(const char *csv, ds_words_import_t *import);
uint32_t ds_words_next_codepoint(const char **text);
int ds_words_glyph_columns(uint32_t codepoint);

#endif
