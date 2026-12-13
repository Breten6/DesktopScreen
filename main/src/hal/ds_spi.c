#include "ds_spi.h"
#include "ds_gpio.h"

#include "driver/spi_master.h"
#include "esp_err.h"

#define PIN_NUM_MISO 23
#define PIN_NUM_MOSI 26
#define PIN_NUM_CLK  25
#define PIN_NUM_CS   27

static spi_device_handle_t spi_handle;

void ds_spi_init(void)
{
    spi_bus_config_t bus_config = {
        .mosi_io_num = PIN_NUM_MOSI,
        .miso_io_num = -1,
        .sclk_io_num = PIN_NUM_CLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
    };

    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus_config, SPI_DMA_DISABLED));

    spi_device_interface_config_t dev_config = {
        .clock_speed_hz = 1000000,
        .mode = 0,
        .spics_io_num = -1,
        .queue_size = 1,
    };

    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &dev_config, &spi_handle));
}

static void send_byte(uint8_t value, uint32_t dc_level)
{
    spi_transaction_t transaction = {
        .length = 8,
        .tx_buffer = &value,
    };

    ds_gpio_set_screen_dc(dc_level);
    ds_gpio_set_screen_cs(0);

    esp_err_t result = spi_device_polling_transmit(spi_handle, &transaction);

    ds_gpio_set_screen_cs(1);
    ESP_ERROR_CHECK(result);
}

void ds_spi_send_command(uint8_t command)
{
    send_byte(command, 0);
}

void ds_spi_send_data(uint8_t data)
{
    send_byte(data, 1);
}