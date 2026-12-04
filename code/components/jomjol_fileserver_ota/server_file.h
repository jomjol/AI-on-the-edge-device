#pragma once

#ifndef SERVERFILE_H
#define SERVERFILE_H

#include <esp_http_server.h>
#include <string>

void register_server_file_uri(httpd_handle_t server, const char *base_path);

void delete_all_in_directory(std::string _directory);

esp_err_t get_tflite_file_handler(httpd_req_t *req);
esp_err_t get_data_file_handler(httpd_req_t *req);
esp_err_t get_numbers_file_handler(httpd_req_t *req);
esp_err_t get_editflow_lists_file_handler(httpd_req_t *req);

#endif // SERVERFILE_H