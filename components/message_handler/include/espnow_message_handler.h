#pragma once
#include "data_serialize.h"
#include "esp_random.h"
#include "espnow_types.h"
#include "global_var.h"
#include <string.h>

espnow_msg_t get_discovery_message(uint32_t counter, char *data);
espnow_msg_t get_ack_message(espnow_msg_t msg);
espnow_msg_t get_alarm_message();