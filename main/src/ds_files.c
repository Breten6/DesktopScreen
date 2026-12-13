#include "ds_files.h"
#include "ds_wifi_setup.h"

#include <dirent.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_partition.h"
#include "esp_spiffs.h"

#define FILE_ROOT "/storage"
#define PARTITION_LABEL "files"
#define STAGING_FILE FILE_ROOT "/.upload"
#define FILE_URI "/files/"
#define MAX_FILENAME_LENGTH 30
#define MAX_FILE_BYTES (256 * 1024)

static bool storage_ready;

static bool partition_is_erased(void)
{
    const esp_partition_t *partition = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, PARTITION_LABEL);
    if (partition == NULL) {
        return false;
    }

    uint8_t block[256];
    for (size_t offset = 0; offset < partition->size; offset += sizeof(block)) {
        size_t length = partition->size - offset;
        if (length > sizeof(block)) {
            length = sizeof(block);
        }
        if (esp_partition_read(partition, offset, block, length) != ESP_OK) {
            return false;
        }
        for (size_t i = 0; i < length; i++) {
            if (block[i] != 0xff) {
                return false;
            }
        }
    }
    return true;
}

esp_err_t ds_files_mount(void)
{
    esp_vfs_spiffs_conf_t config = {
        .base_path = FILE_ROOT,
        .partition_label = PARTITION_LABEL,
        .max_files = 3,
    };
    esp_err_t result = esp_vfs_spiffs_register(&config);
    if (result == ESP_FAIL && partition_is_erased()) {
        config.format_if_mount_failed = true;
        result = esp_vfs_spiffs_register(&config);
    }
    storage_ready = result == ESP_OK;
    if (storage_ready) {
        unlink(STAGING_FILE);
    }
    return result;
}

static bool ascii_alphanumeric(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

static bool valid_filename(const char *name)
{
    size_t length = strlen(name);
    if (length == 0 || length > MAX_FILENAME_LENGTH || !ascii_alphanumeric(name[0])) {
        return false;
    }
    for (size_t i = 1; i < length; i++) {
        if (!ascii_alphanumeric(name[i]) && name[i] != '.' && name[i] != '-' && name[i] != '_') {
            return false;
        }
    }
    return true;
}

static esp_err_t unavailable(httpd_req_t *request)
{
    esp_err_t result = httpd_resp_set_status(request, "503 Service Unavailable");
    return result == ESP_OK ? httpd_resp_sendstr(request, "File storage is unavailable.") : result;
}

static esp_err_t list_files(httpd_req_t *request)
{
    if (!storage_ready) {
        return unavailable(request);
    }

    DIR *files = opendir(FILE_ROOT);
    if (files == NULL) {
        return unavailable(request);
    }

    static const char page[] =
        "<!doctype html><html lang=\"en\"><meta charset=\"utf-8\">"
        "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
        "<title>Device Files</title><h1>Device Files</h1>"
        "<p>Choose a file up to 256 KiB. Names may contain letters, numbers, dots, "
        "hyphens and underscores and must begin with a letter or number.</p>"
        "<form id=\"upload\"><input id=\"file\" type=\"file\" required> "
        "<button>Upload</button></form><p id=\"status\" role=\"status\"></p>"
        "<p><a href=\"/\">Wi-Fi Setup</a></p><h2>Downloads</h2><ul>";
    static const char script[] =
        "</ul><script>"
        "const form=document.getElementById('upload');"
        "const statusText=document.getElementById('status');"
        "form.addEventListener('submit',async event=>{"
        "event.preventDefault();const file=document.getElementById('file').files[0];"
        "if(!file)return;"
        "const button=form.querySelector('button');button.disabled=true;"
        "statusText.textContent='Uploading...';"
        "try{const response=await fetch('/files/'+encodeURIComponent(file.name),"
        "{method:'PUT',body:file});"
        "if(response.ok){location.reload();return;}"
        "statusText.textContent=await response.text();"
        "}catch{statusText.textContent='Upload interrupted. Please try again.';}"
        "finally{button.disabled=false;}});"
        "</script></html>";

    esp_err_t result = httpd_resp_set_type(request, "text/html; charset=utf-8");
    if (result == ESP_OK) {
        result = httpd_resp_sendstr_chunk(request, page);
    }
    struct dirent *entry;
    while (result == ESP_OK && (entry = readdir(files)) != NULL) {
        if (!valid_filename(entry->d_name)) {
            continue;
        }
        char item[128];
        snprintf(item, sizeof(item), "<li><a href=\"/files/%.*s\" download>%.*s</a></li>",
                 MAX_FILENAME_LENGTH, entry->d_name, MAX_FILENAME_LENGTH, entry->d_name);
        result = httpd_resp_sendstr_chunk(request, item);
    }
    closedir(files);
    if (result == ESP_OK) {
        result = httpd_resp_sendstr_chunk(request, script);
    }
    return result == ESP_OK ? httpd_resp_sendstr_chunk(request, NULL) : result;
}

static esp_err_t download_file(httpd_req_t *request)
{
    if (!storage_ready) {
        return unavailable(request);
    }
    const char *name = request->uri + sizeof(FILE_URI) - 1;
    if (!valid_filename(name)) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid file name.");
    }

    char path[sizeof(FILE_ROOT) + MAX_FILENAME_LENGTH + 1];
    snprintf(path, sizeof(path), FILE_ROOT "/%s", name);
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND, "File not found.");
    }

    char disposition[64];
    snprintf(disposition, sizeof(disposition), "attachment; filename=\"%s\"", name);
    esp_err_t result = httpd_resp_set_type(request, "application/octet-stream");
    if (result == ESP_OK) {
        result = httpd_resp_set_hdr(request, "Content-Disposition", disposition);
    }
    char buffer[1024];
    size_t amount;
    while (result == ESP_OK && (amount = fread(buffer, 1, sizeof(buffer), file)) > 0) {
        result = httpd_resp_send_chunk(request, buffer, amount);
    }
    if (ferror(file)) {
        result = ESP_FAIL;
    }
    fclose(file);
    return result == ESP_OK ? httpd_resp_send_chunk(request, NULL, 0) : result;
}

static esp_err_t upload_file(httpd_req_t *request)
{
    if (!storage_ready) {
        return unavailable(request);
    }
    const char *name = request->uri + sizeof(FILE_URI) - 1;
    if (!valid_filename(name)) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                   "Use a valid file name of at most 30 characters.");
    }
    if (request->content_len > MAX_FILE_BYTES) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "File exceeds 256 KiB.");
    }

    char path[sizeof(FILE_ROOT) + MAX_FILENAME_LENGTH + 1];
    snprintf(path, sizeof(path), FILE_ROOT "/%s", name);
    struct stat existing;
    if (stat(path, &existing) == 0) {
        esp_err_t result = httpd_resp_set_status(request, "409 Conflict");
        return result == ESP_OK ? httpd_resp_sendstr(request, "A file with that name already exists.") : result;
    }
    if (errno != ENOENT) {
        return unavailable(request);
    }

    FILE *file = fopen(STAGING_FILE, "wb");
    if (file == NULL) {
        return unavailable(request);
    }

    char buffer[1024];
    size_t remaining = request->content_len;
    esp_err_t result = ESP_OK;
    while (remaining > 0) {
        size_t amount = remaining < sizeof(buffer) ? remaining : sizeof(buffer);
        int received = httpd_req_recv(request, buffer, amount);
        if (received <= 0) {
            result = ESP_FAIL;
            break;
        }
        if (fwrite(buffer, 1, received, file) != (size_t)received) {
            result = ESP_ERR_NO_MEM;
            break;
        }
        remaining -= (size_t)received;
    }
    if (fclose(file) != 0 && result == ESP_OK) {
        result = ESP_ERR_NO_MEM;
    }
    if (result == ESP_OK && rename(STAGING_FILE, path) != 0) {
        result = ESP_ERR_NO_MEM;
    }
    if (result != ESP_OK) {
        unlink(STAGING_FILE);
        if (result == ESP_ERR_NO_MEM) {
            httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "Could not store the file.");
        }
        return ESP_FAIL;
    }

    result = httpd_resp_set_status(request, "201 Created");
    return result == ESP_OK ? httpd_resp_sendstr(request, "Upload complete.") : result;
}

static esp_err_t handle_file_request(httpd_req_t *request)
{
    const httpd_uri_t *route = request->user_ctx;
    if (!ds_wifi_setup_begin_transfer()) {
        return unavailable(request);
    }
    esp_err_t result = route->handler(request);
    ds_wifi_setup_end_transfer();
    return result;
}

esp_err_t ds_files_register(httpd_handle_t server)
{
    static const httpd_uri_t routes[] = {
        {.uri = "/files", .method = HTTP_GET, .handler = list_files},
        {.uri = FILE_URI "*", .method = HTTP_GET, .handler = download_file},
        {.uri = FILE_URI "*", .method = HTTP_PUT, .handler = upload_file},
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++) {
        httpd_uri_t route = routes[i];
        route.user_ctx = (void *)&routes[i];
        route.handler = handle_file_request;
        esp_err_t result = httpd_register_uri_handler(server, &route);
        if (result != ESP_OK) {
            return result;
        }
    }
    return ESP_OK;
}
