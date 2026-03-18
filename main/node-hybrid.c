#include "button_handler.h"
#include "esp_log.h"
#include "event_bus.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "now_protocol.h"

void app_main(void) {
  // esp_log_level_set("*", ESP_LOG_NONE); // disable all logs

  gpio_init_all();
  event_bus_init();
  run_now();
}