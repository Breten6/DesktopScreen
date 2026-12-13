#ifndef _DS_GPIO_H_
#define _DS_GPIO_H_

#include <stdint.h>

/** Configure CS, DC, and RST as outputs and BUSY as an input. */
void ds_screen_gpio_init(void);

void ds_gpio_set_screen_cs(uint32_t level);
void ds_gpio_set_screen_dc(uint32_t level);
void ds_gpio_set_screen_rst(uint32_t level);
int ds_gpio_get_screen_busy(void);

/** Configure the buzzer pin as a GPIO output for the pulse test. */
void ds_beep_gpio_init(void);
void ds_gpio_set_beep(uint32_t level);

#endif
