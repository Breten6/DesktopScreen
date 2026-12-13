#ifndef DS_DISPLAY_H
#define DS_DISPLAY_H

#include <stdbool.h>
#include <stdint.h>

enum {
    DS_DISPLAY_WIDTH = 200,
    DS_DISPLAY_HEIGHT = 200,
    DS_DISPLAY_FRAME_BYTES = DS_DISPLAY_WIDTH * DS_DISPLAY_HEIGHT / 8,
};

void ds_display_init(void);
bool ds_display_present(const uint8_t frame[DS_DISPLAY_FRAME_BYTES], bool allow_partial);

#endif
