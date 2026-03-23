#pragma once
#include "cJSON.h"
#include "espnow_types.h"
#include "global_var.h"
#include <esp_timer.h>

char *espnow_msg_to_json(const espnow_msg_t *msg);
bool get_dest_mac_from_json(const char *json, uint8_t mac[6]);
char *espnow_msg_to_json_info(const espnow_msg_t *msg);
// char *data_msg_to_json(const data_t *data);
char *data_msg_to_json(const data_t *data, char *buffer, size_t size);
bool json_to_data(const char *json, data_t *out);