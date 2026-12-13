#include "ds_display.h"

#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "ds_gpio.h"
#include "ds_spi.h"

void ds_display_init(void)
{
    ds_screen_gpio_init();
    ds_spi_init();
}

static bool wait_for_screen_ready(int max_attempts)
{
    for (int attempt = 0; attempt < max_attempts; attempt++) {
        if (ds_gpio_get_screen_busy() == 0) {
            return true;
        }

        vTaskDelay(pdMS_TO_TICKS(100));
    }

    return false;
}

static bool reset_screen(void)
{
    ds_gpio_set_screen_rst(0);
    vTaskDelay(pdMS_TO_TICKS(10));
    ds_gpio_set_screen_rst(1);
    vTaskDelay(pdMS_TO_TICKS(100));
    if (!wait_for_screen_ready(10)) {
        printf("Display timed out after hard reset.\n");
        return false;
    }

    ds_spi_send_command(0x12);
    vTaskDelay(pdMS_TO_TICKS(100));

    if (!wait_for_screen_ready(10)) {
        printf("Display timed out after software reset.\n");
        return false;
    }

    return true;
}

enum {
    ROW_BYTES = DS_DISPLAY_WIDTH / 8,
    MAX_PARTIAL_UPDATES = 5,
};

typedef struct {
    int first_byte;
    int last_byte;
    int first_row;
    int last_row;
} display_region_t;

static uint8_t visible_frame[DS_DISPLAY_FRAME_BYTES];
static bool visible_frame_valid;
static unsigned int partial_updates;

static display_region_t changed_region(const uint8_t *frame)
{
    display_region_t region = {ROW_BYTES, -1, DS_DISPLAY_HEIGHT, -1};
    for (int row = 0; row < DS_DISPLAY_HEIGHT; row++) {
        for (int column = 0; column < ROW_BYTES; column++) {
            int index = row * ROW_BYTES + column;
            if (frame[index] == visible_frame[index]) {
                continue;
            }

            if (column < region.first_byte) {
                region.first_byte = column;
            }
            if (column > region.last_byte) {
                region.last_byte = column;
            }
            if (region.first_row > row) {
                region.first_row = row;
            }
            region.last_row = row;
        }
    }
    return region;
}

static void write_region(uint8_t command, const uint8_t *frame, display_region_t region)
{
    int first_y = DS_DISPLAY_HEIGHT - 1 - region.first_row;
    int last_y = DS_DISPLAY_HEIGHT - 1 - region.last_row;

    ds_spi_send_command(0x44);
    ds_spi_send_data(region.first_byte);
    ds_spi_send_data(region.last_byte);
    ds_spi_send_command(0x45);
    ds_spi_send_data(first_y & 0xff);
    ds_spi_send_data(first_y >> 8);
    ds_spi_send_data(last_y & 0xff);
    ds_spi_send_data(last_y >> 8);
    ds_spi_send_command(0x4E);
    ds_spi_send_data(region.first_byte);
    ds_spi_send_command(0x4F);
    ds_spi_send_data(first_y & 0xff);
    ds_spi_send_data(first_y >> 8);
    ds_spi_send_command(command);

    for (int row = region.first_row; row <= region.last_row; row++) {
        for (int column = region.first_byte; column <= region.last_byte; column++) {
            ds_spi_send_data(frame[row * ROW_BYTES + column]);
        }
    }
}

bool ds_display_present(const uint8_t frame[DS_DISPLAY_FRAME_BYTES], bool allow_partial)
{
    const display_region_t full_region = {0, ROW_BYTES - 1, 0, DS_DISPLAY_HEIGHT - 1};
    display_region_t region = full_region;
    bool partial = allow_partial && visible_frame_valid && partial_updates < MAX_PARTIAL_UPDATES;

    if (partial) {
        region = changed_region(frame);
        if (region.last_row < 0) {
            return true;
        }
    }

    if (!reset_screen()) {
        visible_frame_valid = false;
        return false;
    }

    ds_spi_send_command(0x01);
    ds_spi_send_data((DS_DISPLAY_HEIGHT - 1) & 0xff);
    ds_spi_send_data((DS_DISPLAY_HEIGHT - 1) >> 8);
    ds_spi_send_data(0x01);

    // Advance across each row, then decrement the controller's Y address.
    ds_spi_send_command(0x11);
    ds_spi_send_data(0x01);

    ds_spi_send_command(0x3C);
    ds_spi_send_data(partial ? 0x80 : 0x05);
    ds_spi_send_command(0x18);
    ds_spi_send_data(0x80);

    // Supply the previous pixels for differential updates.
    write_region(0x26, partial ? visible_frame : frame, region);
    write_region(0x24, frame, region);

    ds_spi_send_command(0x22);
    ds_spi_send_data(partial ? 0xFF : 0xF7);
    ds_spi_send_command(0x20);
    vTaskDelay(pdMS_TO_TICKS(20));

    if (!wait_for_screen_ready(100)) {
        printf("Display refresh timed out.\n");
        visible_frame_valid = false;
        return false;
    }

    if (partial) {
        write_region(0x26, frame, region);
    }
    memcpy(visible_frame, frame, sizeof(visible_frame));
    visible_frame_valid = true;
    partial_updates = partial ? partial_updates + 1 : 0;
    printf("%s display refresh complete.\n", partial ? "Partial" : "Full");

    ds_spi_send_command(0x10);
    ds_spi_send_data(0x01);
    vTaskDelay(pdMS_TO_TICKS(100));
    return true;
}
