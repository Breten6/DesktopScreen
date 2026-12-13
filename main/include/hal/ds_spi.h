#ifndef DS_SPI_H
#define DS_SPI_H

#include <stdint.h>

void ds_spi_init(void);
void ds_spi_send_command(uint8_t command);
void ds_spi_send_data(uint8_t data);
#endif