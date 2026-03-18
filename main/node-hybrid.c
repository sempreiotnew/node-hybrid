#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "now_protocol.h"

void app_main(void) {
  // esp_log_level_set("*", ESP_LOG_NONE); // disable all logs

  run_now();
}