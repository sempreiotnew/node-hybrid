#include "event_bus.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

static QueueHandle_t event_queue = NULL;

void event_bus_init(void) {
  event_queue = xQueueCreate(10, sizeof(system_event_t));
  if (event_queue == NULL) {
    // Critical failure: queue creation failed
    ESP_LOGE("EVENT_BUS", "Failed to create event queue!");
    abort(); // or handle gracefully
  }
}

void event_bus_post(system_event_t event) {
  if (event_queue != NULL) {
    BaseType_t ret = xQueueSend(event_queue, &event, 0);
    if (ret != pdPASS) {
      ESP_LOGW("EVENT_BUS", "Event queue full, event lost");
    }
  }
}

int event_bus_get(system_event_t *event) {
  if (event_queue != NULL) {
    return xQueueReceive(event_queue, event, portMAX_DELAY);
  }
  return 0;
}