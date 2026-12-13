#include "ds_touch.h"

#include <stdint.h>
#include <stdio.h>

#include "driver/gpio.h"
#include "driver/i2c.h"
#include "esp_sleep.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TOUCH_I2C_PORT I2C_NUM_1
#define TOUCH_I2C_ADDRESS 0x38
#define TOUCH_STATUS_REGISTER 0x02
#define TOUCH_RESET_GPIO GPIO_NUM_5
#define TOUCH_INTERRUPT_GPIO GPIO_NUM_4
#define TOUCH_INTERRUPT_MODE_REGISTER 0xA4

static bool touch_wake_configured;

void ds_touch_init(void)
{
    ESP_ERROR_CHECK(gpio_set_direction(TOUCH_RESET_GPIO, GPIO_MODE_OUTPUT));
    ESP_ERROR_CHECK(gpio_set_level(TOUCH_RESET_GPIO, 0));
    vTaskDelay(pdMS_TO_TICKS(50));
    ESP_ERROR_CHECK(gpio_set_level(TOUCH_RESET_GPIO, 1));
    vTaskDelay(pdMS_TO_TICKS(100));

    const i2c_config_t config = {
        .mode = I2C_MODE_MASTER,
        .sda_io_num = GPIO_NUM_33,
        .scl_io_num = GPIO_NUM_32,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = 100000,
    };

    ESP_ERROR_CHECK(i2c_param_config(TOUCH_I2C_PORT, &config));
    ESP_ERROR_CHECK(i2c_driver_install(TOUCH_I2C_PORT, config.mode, 0, 0, 0));

    const gpio_config_t interrupt_config = {
        .pin_bit_mask = 1ULL << TOUCH_INTERRUPT_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&interrupt_config));

    // Keep the interrupt line asserted while a finger is present.
    const uint8_t mode[] = {TOUCH_INTERRUPT_MODE_REGISTER, 0};
    esp_err_t result = i2c_master_write_to_device(
        TOUCH_I2C_PORT, TOUCH_I2C_ADDRESS, mode, sizeof(mode), pdMS_TO_TICKS(50));
    touch_wake_configured = result == ESP_OK;
    if (!touch_wake_configured) {
        printf("Touch wake unavailable: %s\n", esp_err_to_name(result));
    }
}

esp_err_t ds_touch_read(ds_touch_sample_t *sample)
{
    const uint8_t reg = TOUCH_STATUS_REGISTER;
    uint8_t data[5];

    esp_err_t result = i2c_master_write_read_device(
        TOUCH_I2C_PORT, TOUCH_I2C_ADDRESS,
        &reg, sizeof(reg), data, sizeof(data), pdMS_TO_TICKS(30));

    if (result == ESP_OK) {
        *sample = (ds_touch_sample_t) {
            .pressed = (data[0] & 0x0F) != 0,
            .x = ((data[1] & 0x0F) << 8) | data[2],
            .y = ((data[3] & 0x0F) << 8) | data[4],
        };
    }

    return result;
}

bool ds_touch_sleep_until_contact(uint64_t timeout_us)
{
    if (!touch_wake_configured || gpio_get_level(TOUCH_INTERRUPT_GPIO) == 0) {
        return false;
    }

    esp_err_t result = gpio_wakeup_enable(TOUCH_INTERRUPT_GPIO, GPIO_INTR_LOW_LEVEL);
    if (result == ESP_OK) {
        result = esp_sleep_enable_gpio_wakeup();
    }
    if (result == ESP_OK) {
        result = esp_sleep_enable_timer_wakeup(timeout_us);
    }
    bool requested_sleep = result == ESP_OK;
    if (requested_sleep) {
        printf("Entering ESP32 light sleep.\n");
        result = esp_light_sleep_start();
    }

    gpio_wakeup_disable(TOUCH_INTERRUPT_GPIO);
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_GPIO);
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_TIMER);
    if (requested_sleep && (result == ESP_ERR_SLEEP_REJECT ||
                            result == ESP_ERR_SLEEP_TOO_SHORT_SLEEP_DURATION)) {
        return gpio_get_level(TOUCH_INTERRUPT_GPIO) == 0;
    }
    if (result != ESP_OK) {
        printf("Light sleep unavailable: %s\n", esp_err_to_name(result));
        touch_wake_configured = false;
        return false;
    }

    bool touched = esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_GPIO;
    printf("Woke from light sleep: %s.\n", touched ? "touch" : "timer");
    return touched;
}
