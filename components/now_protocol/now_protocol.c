#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "esp_event.h"
#include "esp_log.h"
#include "esp_now.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"

#include "driver/gpio.h"
#include "nvs_flash.h"

#include "now_protocol.h"

#include "data_serialize.h"
#include "espnow_types.h"
#include "global_var.h"
#include "logger.h"
/* ===================== CONFIG ===================== */

#define TAG "now_protocol.c"

#define LED_GPIO GPIO_NUM_2
#define BUTTON_GPIO GPIO_NUM_0

#define ESPNOW_CHANNEL 6

#define DEFAULT_TTL 10

/* ===================== GLOBAL ===================== */

static QueueHandle_t rx_queue;
static QueueHandle_t tx_queue;

static uint32_t alarm_counter = 1;
static uint32_t info_counter = 1;
static uint32_t ping_counter = 1;
static uint32_t discovery_counter = 1;
static bool led = false;

static void blink_led(int n, int d) {
  while (n--) {
    gpio_set_level(LED_GPIO, 1);
    vTaskDelay(pdMS_TO_TICKS(d));
    gpio_set_level(LED_GPIO, 0);
    vTaskDelay(pdMS_TO_TICKS(d));
  }
}

static void turn_on_off_led(bool on_off) {
  uint32_t level = on_off ? 1 : 0;
  gpio_set_level(LED_GPIO, level);
}

/* ===================== NEW PEER LIVENESS FEATURE ===================== */

#define PEER_TIMEOUT_MS 20000
#define PEER_CHECK_INTERVAL_MS 5000

static void update_peer_last_seen(const uint8_t *mac) {
  for (int i = 0; i < MAX_PEERS; i++) {
    if (peers[i].active && mac_equal(peers[i].mac, mac)) {
      peers[i].last_seen = esp_timer_get_time();
      return;
    }
  }
}

static void peer_liveness_task(void *arg) {
  while (1) {
    int64_t now = esp_timer_get_time();

    for (int i = 0; i < MAX_PEERS; i++) {
      if (!peers[i].active)
        continue;

      int64_t diff_ms = (now - peers[i].last_seen) / 1000;

      if (diff_ms > PEER_TIMEOUT_MS) {
        ESP_LOGW(TAG, "PEER TIMEOUT %02X:%02X:%02X:%02X:%02X:%02X",
                 peers[i].mac[0], peers[i].mac[1], peers[i].mac[2],
                 peers[i].mac[3], peers[i].mac[4], peers[i].mac[5]);

        peers[i].active = false;
      }
    }

    vTaskDelay(pdMS_TO_TICKS(PEER_CHECK_INTERVAL_MS));
  }
}

static void log_msg(const char *prefix, const espnow_msg_t *m) {
  ESP_LOGI(TAG,
           "%s forwarded=%s is_root=%s"
           " type=%s id=%u ttl=%u rssi=%d "
           "src=%02X:%02X:%02X:%02X:%02X:%02X "
           "dest=%02X:%02X:%02X:%02X:%02X:%02X "
           "origin=%02X:%02X:%02X:%02X:%02X:%02X "
           "data=%s",
           prefix, m->forwarded ? "true" : "false",
           m->is_root ? "true" : "false", msg_type_to_str(m->type), m->msg_id,
           m->ttl, m->rssi, m->src_mac[0], m->src_mac[1], m->src_mac[2],
           m->src_mac[3], m->src_mac[4], m->src_mac[5], m->dest_mac[0],
           m->dest_mac[1], m->dest_mac[2], m->dest_mac[3], m->dest_mac[4],
           m->dest_mac[5], m->origin_mac[0], m->origin_mac[1], m->origin_mac[2],
           m->origin_mac[3], m->origin_mac[4], m->origin_mac[5],
           m->data[0] ? m->data : "{}"); // show {} if no data
}
/* ===================== DEDUP ===================== */

static bool msg_seen(const espnow_msg_t *m) {
  for (int i = 0; i < CACHE_SIZE; i++) {
    if (cache[i].type == m->type && cache[i].msg_id == m->msg_id &&
        mac_equal(cache[i].origin_mac, m->origin_mac)) {
      return true;
    }
  }

  memcpy(cache[cache_idx].origin_mac, m->origin_mac, 6);
  cache[cache_idx].msg_id = m->msg_id;
  cache[cache_idx].type = m->type;
  cache_idx = (cache_idx + 1) % CACHE_SIZE;

  return false;
}

/* ===================== PEER ===================== */

static void add_peer(const uint8_t *mac) {
  for (int i = 0; i < MAX_PEERS; i++) {

    if (mac_equal(peers[i].mac, mac)) {

      if (!peers[i].active) {

        peers[i].active = true;
        peers[i].last_seen = esp_timer_get_time();

        ESP_LOGI(TAG, "PEER REACTIVATED %02X:%02X:%02X:%02X:%02X:%02X", mac[0],
                 mac[1], mac[2], mac[3], mac[4], mac[5]);
      }

      return;
    }
  }

  for (int i = 0; i < MAX_PEERS; i++) {

    if (!peers[i].active) {

      memcpy(peers[i].mac, mac, 6);
      peers[i].active = true;
      peers[i].last_seen = esp_timer_get_time();

      if (!esp_now_is_peer_exist(mac)) {

        esp_now_peer_info_t p = {0};
        memcpy(p.peer_addr, mac, 6);
        p.ifidx = WIFI_IF_STA;
        p.encrypt = false;

        esp_now_add_peer(&p);
      }

      ESP_LOGI(TAG, "PEER ADDED %02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1],
               mac[2], mac[3], mac[4], mac[5]);

      blink_led(2, 60);
      return;
    }
  }
}

/* ===================== RX CALLBACK ===================== */

static void espnow_recv_cb(const esp_now_recv_info_t *info, const uint8_t *data,
                           int len) {

  if (len != sizeof(espnow_msg_t)) {
    ESP_LOGW(TAG, "Invalid packet size: %d", len);
    return;
  }
  espnow_msg_t msg;
  memcpy(&msg, data, sizeof(msg));
  memcpy(msg.src_mac, info->src_addr, 6);
  memcpy(msg.dest_mac, info->des_addr, 6);
  msg.rssi = info->rx_ctrl->rssi;

  xQueueSendFromISR(rx_queue, &msg, NULL);
}

static esp_err_t espnow_send_checked(const uint8_t *dest_mac,
                                     espnow_msg_t *msg) {
  esp_err_t err = esp_now_send(dest_mac, (uint8_t *)msg, sizeof(espnow_msg_t));

  if (err == ESP_OK) {

    if (msg->type != MSG_TYPE_DISCOVERY) {
      memcpy(msg->dest_mac, dest_mac, 6);
      log_msg(msg->forwarded ? "FWD" : "TX", msg);
    }

  } else {
    ESP_LOGE(TAG, "TX FAIL (%s) type=%s id=%lu → %s", esp_err_to_name(err),
             msg_type_to_str(msg->type), msg->msg_id, mac_to_str(dest_mac));
  }

  return err;
}

void forward(espnow_msg_t *msg) {

  // Stop if TTL expired
  if (msg->ttl == 0)
    return;

  //   uint8_t final_dest[6];

  //   if (!get_dest_mac_from_json(msg->data, final_dest)) {
  //     ESP_LOGW(TAG, "JSON Could not parse destination");
  //     return;
  //   }

  espnow_msg_t fwd = *msg;
  fwd.ttl--;
  fwd.forwarded = true;
  memcpy(fwd.src_mac, my_mac, 6);

  for (int i = 0; i < MAX_PEERS; i++) {

    if (!peers[i].active)
      continue;

    // avoid sending back to the node that sent it
    if (mac_equal(peers[i].mac, msg->src_mac))
      continue;

    memcpy(fwd.dest_mac, peers[i].mac, 6);

    xQueueSend(tx_queue, &fwd, 0);
    // log_msg("FWD", &fwd);
  }
}

/* ===================== RX TASK ===================== */

static void espnow_rx_task(void *arg) {
  espnow_msg_t msg;

  while (1) {
    if (!xQueueReceive(rx_queue, &msg, portMAX_DELAY))
      continue;

    update_peer_last_seen(msg.src_mac);

    for (int i = 0; i < MAX_PEERS; i++) {

      if (!peers[i].active)
        continue;

      if (mac_equal(peers[i].mac, msg.src_mac)) {
        peers[i].rssi = msg.rssi;
        peers[i].last_seen = esp_timer_get_time();
        break;
      }
    }

    if (msg.type == MSG_TYPE_DATA && !mac_equal(msg.src_mac, my_mac) &&
        mac_equal(msg.origin_mac, my_mac)) {

      ESP_LOGI(TAG, "IGNORED SELF msg_id=%lu type=%s", msg.msg_id,
               msg_type_to_str(msg.type));
      continue;
    }

    if (msg.type == MSG_TYPE_DISCOVERY) {
      add_peer(msg.src_mac);
    }
    //  else {
    //   log_msg("RX", &msg);
    // }

    if (msg.type != MSG_TYPE_ACK && msg.type != MSG_TYPE_PING &&
        msg.type != MSG_TYPE_PONG) {
      if (msg_seen(&msg)) {
        ESP_LOGI(TAG, "DROPPING MESSAGE %lu", msg.msg_id);
        continue;
      }
    }

    if (msg.type != MSG_TYPE_DISCOVERY)
      log_msg("RX", &msg);

    switch (msg.type) {
    case MSG_TYPE_ACK: {
      memset(msg.data, 0, sizeof(msg.data));
      break;
    }

    case MSG_TYPE_DATA: {
      if (msg.is_root) {
        led = !led;
        turn_on_off_led(led);
      } else {
        blink_led(1, 40);
      }

      // Send ACK back to sender
      espnow_msg_t ack = {0};
      memcpy(ack.origin_mac, msg.origin_mac, 6);
      memcpy(ack.src_mac, my_mac, 6);
      memcpy(ack.data, msg.data, sizeof(msg.data));
      memcpy(ack.dest_mac, msg.src_mac, 6);
      ack.msg_id = msg.msg_id;
      ack.type = MSG_TYPE_ACK;
      xQueueSend(tx_queue, &ack, 0);

      forward(&msg);
      break;
    }

    case MSG_TYPE_INFO: {
      forward(&msg);
      break;
    }

    case MSG_TYPE_PING: {
      espnow_msg_t pong = {0};

      memcpy(pong.origin_mac, my_mac, 6);
      memcpy(pong.src_mac, my_mac, 6);
      memcpy(pong.dest_mac, msg.src_mac, 6);

      pong.msg_id = msg.msg_id;
      pong.type = MSG_TYPE_PONG;

      // xQueueSend(tx_queue, &pong, 0);
      espnow_send_checked(pong.dest_mac, &pong); // SEND DIRECTLY
      break;
    }

    default:
      break;
    }
  }
}

/* ===================== TX TASK ===================== */

static void espnow_tx_task(void *arg) {
  espnow_msg_t msg;

  while (1) {
    if (xQueueReceive(tx_queue, &msg, portMAX_DELAY)) {

      switch (msg.type) {

      case MSG_TYPE_DATA:
        if (msg.forwarded) {
          // Forwarded messages → send only to dest_mac
          espnow_send_checked(msg.dest_mac, &msg);
        } else {
          // Local message → send to all connected peers
          for (int i = 0; i < MAX_PEERS; i++) {
            if (!peers[i].active)
              continue;
            espnow_send_checked(peers[i].mac, &msg);
          }
        }
        break;

      case MSG_TYPE_ACK:
        memset(msg.data, 0, sizeof(msg.data));
        espnow_send_checked(msg.dest_mac, &msg);
        break;

      case MSG_TYPE_DISCOVERY:
        espnow_send_checked(ESPNOW_BROADCAST_MAC, &msg);
        break;

      case MSG_TYPE_INFO:
        if (msg.forwarded) {

          espnow_send_checked(msg.dest_mac, &msg);

        } else {

          char *json = espnow_msg_to_json_info(&msg);
          strncpy(msg.data, json, sizeof(msg.data) - 1);
          msg.data[sizeof(msg.data) - 1] = '\0';
          free(json);

          for (int i = 0; i < MAX_PEERS; i++) {
            if (!peers[i].active)
              continue;

            memcpy(msg.dest_mac, peers[i].mac, 6);
            espnow_send_checked(msg.dest_mac, &msg);
          }
        }
        break;

      case MSG_TYPE_PING:
        espnow_send_checked(msg.dest_mac, &msg);
        break;

      case MSG_TYPE_PONG:
        espnow_send_checked(msg.dest_mac, &msg);
        break;

      default:
        ESP_LOGI(TAG, "Unidentified TYPE: %u", msg.type);
        break;
      }
    }
  }
}

/* ===================== DISCOVERY TASK ===================== */

static void discovery_task(void *arg) {
  while (1) {
    espnow_msg_t msg = {0};
    memcpy(msg.origin_mac, my_mac, 6);
    memcpy(msg.src_mac, my_mac, 6);
    memcpy(msg.dest_mac, ESPNOW_BROADCAST_MAC, 6);
    msg.msg_id = discovery_counter++;
    msg.ttl = DEFAULT_TTL;
    msg.type = MSG_TYPE_DISCOVERY;
    memcpy(msg.data, "teste", 10);

    xQueueSend(tx_queue, &msg, 0);

    vTaskDelay(pdMS_TO_TICKS(3000));
  }
}

/* ===================== BUTTON TASK ===================== */

static void button_task(void *arg) {
  int last = 1;

  while (1) {
    int cur = gpio_get_level(BUTTON_GPIO);

    if (last == 1 && cur == 0) { // button pressed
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

      payload.event_id = alarm_counter++;
      payload.alarm = true;
      strcpy(payload.name, "door_alarm_buttons");

      memcpy(payload.origin_mac, my_mac, 6);

      char *json = data_msg_to_json(&payload);

      strncpy(msg.data, json, sizeof(msg.data) - 1);
      msg.data[sizeof(msg.data) - 1] = '\0';

      free(json);

      xQueueSend(tx_queue, &msg, 0);
      blink_led(2, 80);
    }

    last = cur;
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}

/* ===================== INIT ===================== */

static void wifi_init(void) {
  esp_netif_init();
  esp_event_loop_create_default();

  wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
  esp_wifi_init(&cfg);
  esp_wifi_set_mode(WIFI_MODE_STA);
  esp_wifi_start();
  esp_wifi_set_channel(ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE);
}

static void espnow_init(void) {
  esp_now_init();
  esp_now_register_recv_cb(espnow_recv_cb);

  esp_now_peer_info_t b = {0};
  memcpy(b.peer_addr, ESPNOW_BROADCAST_MAC, 6);
  b.ifidx = WIFI_IF_STA;
  esp_now_add_peer(&b);
}

static void gpio_init_all(void) {
  gpio_config_t led = {.pin_bit_mask = 1ULL << LED_GPIO,
                       .mode = GPIO_MODE_OUTPUT};
  gpio_config(&led);

  gpio_config_t btn = {.pin_bit_mask = 1ULL << BUTTON_GPIO,
                       .mode = GPIO_MODE_INPUT,
                       .pull_up_en = GPIO_PULLUP_ENABLE};
  gpio_config(&btn);
}

static void info_task(void *arg) {
  while (1) {

    espnow_msg_t msg = {0};

    memcpy(msg.origin_mac, my_mac, 6);
    memcpy(msg.src_mac, my_mac, 6);

    uint64_t msg_id = ((uint64_t)esp_random() << 32) | esp_random();
    msg.msg_id = msg_id;

    msg.ttl = DEFAULT_TTL;
    msg.type = MSG_TYPE_INFO;
    msg.forwarded = false;

    uint8_t count = 0;

    for (int i = 0; i < MAX_PEERS; i++) {
      //   if (!peers[i].active)
      //     continue;

      memcpy(msg.peer_macs[count], peers[i].mac, 6);
      count++;

      if (count >= 10)
        break;
    }

    msg.peer_count = count;

    // ESP_LOGI(TAG, "INFO → sending %d peers", count);

    xQueueSend(tx_queue, &msg, 0);

    vTaskDelay(pdMS_TO_TICKS(30000));
  }
}

static void ping_peer_devices_task(void *arg) {

  while (1) {
    for (uint8_t i = 0; i < MAX_PEERS; i++) {
      if (!peers[i].active)
        continue;

      espnow_msg_t msg = {0};

      memcpy(msg.origin_mac, my_mac, 6);
      memcpy(msg.dest_mac, peers[i].mac, 6);
      memcpy(msg.src_mac, my_mac, 6);

      msg.msg_id = ping_counter++;
      msg.ttl = DEFAULT_TTL;
      msg.type = MSG_TYPE_PING;
      msg.forwarded = false;

      xQueueSend(tx_queue, &msg, 0);
    }

    vTaskDelay(pdMS_TO_TICKS(30000));
  }
}

/* ===================== PERIODIC SEND TASK ===================== */
static void periodic_send_task(void *arg) {
  while (1) {
    espnow_msg_t msg = {0};
    data_t payload = {0};
    memcpy(msg.origin_mac, my_mac, 6);
    memcpy(msg.src_mac, my_mac, 6);
    uint64_t msg_id = ((uint64_t)esp_random() << 32) | esp_random();
    // msg.msg_id = alarm_counter++;
    msg.msg_id = msg_id;
    msg.ttl = DEFAULT_TTL;
    msg.type = MSG_TYPE_DATA;
    msg.forwarded = false;

    payload.event_id = alarm_counter++;
    payload.alarm = true;
    strcpy(payload.name, "door_alarm");

    memcpy(payload.origin_mac, my_mac, 6);

    char *json = data_msg_to_json(&payload);

    strncpy(msg.data, json, sizeof(msg.data) - 1);
    msg.data[sizeof(msg.data) - 1] = '\0';

    free(json);

    xQueueSend(tx_queue, &msg, 0);

    vTaskDelay(pdMS_TO_TICKS(5000)); // wait 5 seconds
  }
}
/* ===================== MAIN ===================== */

void run_now(void) {
  nvs_flash_init();

  rx_queue = xQueueCreate(32, sizeof(espnow_msg_t));
  tx_queue = xQueueCreate(32, sizeof(espnow_msg_t));

  gpio_init_all();
  wifi_init();
  espnow_init();

  esp_wifi_get_mac(WIFI_IF_STA, my_mac);

  xTaskCreate(espnow_rx_task, "rx", 4096, NULL, 5, NULL);
  xTaskCreate(espnow_tx_task, "tx", 4096, NULL, 5, NULL);
  xTaskCreate(button_task, "button", 4096, NULL, 4, NULL);
  xTaskCreate(discovery_task, "discovery", 2048, NULL, 3, NULL);
  xTaskCreate(info_task, "info", 4096, NULL, 3, NULL);
  //   xTaskCreate(periodic_send_task, "periodic_send", 2048, NULL, 4, NULL);
  xTaskCreate(peer_liveness_task, "peer_liveness", 2048, NULL, 2, NULL);
  xTaskCreate(ping_peer_devices_task, "ping", 4096, NULL, 3, NULL);

  ESP_LOGI(TAG, "ESP-NOW MESH READY");
}
