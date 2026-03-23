#include "espnow_message_handler.h"

espnow_msg_t get_alarm_message() {
  espnow_msg_t msg = {0};
  data_t payload = {0};
  memcpy(msg.origin_mac, my_mac, 6);
  memcpy(msg.src_mac, my_mac, 6);
  //   msg.msg_id = alarm_counter++;
  uint64_t msg_id = ((uint64_t)esp_random() << 32) | esp_random();
  // msg.msg_id = alarm_counter++;
  msg.msg_id = msg_id;
  msg.ttl = DEFAULT_TTL;
  msg.type = MSG_TYPE_DATA;
  msg.is_root = false;
  msg.forwarded = false;
  msg.hop_count = 0;

  payload.event_id = msg_id;
  payload.alarm = true;
  strcpy(payload.name, "door_alarm_buttons");

  // memcpy(payload.origin_mac, my_mac, 6);
  memcpy(payload.src_mac, my_mac, 6);
  memcpy(payload.origin_mac, my_mac, 6);
  memcpy(payload.dest_mac, ZEROS_MAC, 6);

  // char *json = data_msg_to_json(&payload);

  // strncpy(msg.data, json, sizeof(msg.data) - 1);
  // msg.data[sizeof(msg.data) - 1] = '\0';

  data_msg_to_json(&payload, buffer, sizeof(buffer));

  strncpy(msg.data, buffer, sizeof(msg.data) - 1);
  msg.data[sizeof(msg.data) - 1] = '\0';
  // free(json);

  return msg;
}

espnow_msg_t get_discovery_message(uint32_t counter, char *data) {
  espnow_msg_t msg = {0};
  memcpy(msg.origin_mac, my_mac, 6);
  memcpy(msg.src_mac, my_mac, 6);
  memcpy(msg.dest_mac, ESPNOW_BROADCAST_MAC, 6);
  msg.msg_id = counter;
  msg.ttl = DEFAULT_TTL;
  msg.type = MSG_TYPE_DISCOVERY;
  msg.hop_count = 0;
  memcpy(msg.data, data, 10);

  return msg;
}

espnow_msg_t get_ack_message(espnow_msg_t msg) {
  espnow_msg_t ack = {0};
  memcpy(ack.origin_mac, msg.origin_mac, 6);
  memcpy(ack.src_mac, my_mac, 6);
  memcpy(ack.data, msg.data, sizeof(msg.data));
  memcpy(ack.dest_mac, msg.src_mac, 6);
  ack.msg_id = msg.msg_id;
  ack.type = MSG_TYPE_ACK;
  ack.ttl = DEFAULT_TTL;
  ack.hop_count = 0;

  return ack;
}