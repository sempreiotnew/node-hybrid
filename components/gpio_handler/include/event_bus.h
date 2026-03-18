// event_bus.h
#pragma once
#include "system_events.h"

void event_bus_init(void);
void event_bus_post(system_event_t event);
int event_bus_get(system_event_t *event); // blocking get