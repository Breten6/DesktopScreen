#ifndef DS_FILES_H
#define DS_FILES_H

#include "esp_http_server.h"

esp_err_t ds_files_mount(void);
esp_err_t ds_files_register(httpd_handle_t server);

#endif
