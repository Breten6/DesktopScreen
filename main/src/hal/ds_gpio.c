#include "ds_gpio.h"

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_err.h"

/*
 * Pin assignments for the display and buzzer.
 *   CS=27  DC=14  RST=12  BUSY=13
 *   BEEP=15
 */

#define SCREEN_GPIO_OUTPUT_CS   27
#define SCREEN_GPIO_OUTPUT_DC   14
#define SCREEN_GPIO_OUTPUT_RES  12
#define SCREEN_GPIO_INPUT_BUSY  13
#define BEEP_GPIO_OUTPUT        15

void ds_screen_gpio_init(void)
{
    gpio_config_t io_conf = {0};

    io_conf.intr_type = GPIO_INTR_DISABLE;
    io_conf.mode = GPIO_MODE_OUTPUT;
    io_conf.pull_down_en = 0;
    io_conf.pull_up_en = 0;

    io_conf.pin_bit_mask = (1ULL << SCREEN_GPIO_OUTPUT_CS);
    gpio_config(&io_conf);

    io_conf.pin_bit_mask = (1ULL << SCREEN_GPIO_OUTPUT_DC);
    gpio_config(&io_conf);

    io_conf.pin_bit_mask = (1ULL << SCREEN_GPIO_OUTPUT_RES);
    gpio_config(&io_conf);

    /* Keep the display deselected and release reset. */
    gpio_set_level(SCREEN_GPIO_OUTPUT_CS, 1);
    gpio_set_level(SCREEN_GPIO_OUTPUT_DC, 0);
    gpio_set_level(SCREEN_GPIO_OUTPUT_RES, 1);

    io_conf.intr_type = GPIO_INTR_DISABLE;
    io_conf.mode = GPIO_MODE_INPUT;
    io_conf.pull_up_en = 1;
    io_conf.pin_bit_mask = (1ULL << SCREEN_GPIO_INPUT_BUSY);
    gpio_config(&io_conf);
}

void ds_gpio_set_screen_cs(uint32_t level)
{
    gpio_set_level(SCREEN_GPIO_OUTPUT_CS, level);
}

void ds_gpio_set_screen_dc(uint32_t level)
{
    gpio_set_level(SCREEN_GPIO_OUTPUT_DC, level);
}

void ds_gpio_set_screen_rst(uint32_t level)
{
    gpio_set_level(SCREEN_GPIO_OUTPUT_RES, level);
}

int ds_gpio_get_screen_busy(void)
{
    return gpio_get_level(SCREEN_GPIO_INPUT_BUSY);
}

void ds_beep_gpio_init(void)
{
    const ledc_timer_config_t timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_8_BIT,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = 4000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    const ledc_channel_config_t channel = {
        .gpio_num = BEEP_GPIO_OUTPUT,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .timer_sel = LEDC_TIMER_0,
        .duty = 0,
    };

    ESP_ERROR_CHECK(ledc_timer_config(&timer));
    ESP_ERROR_CHECK(ledc_channel_config(&channel));
}

void ds_gpio_set_beep(uint32_t level)
{
    ESP_ERROR_CHECK(ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, level ? 128 : 0));
    ESP_ERROR_CHECK(ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0));
}
