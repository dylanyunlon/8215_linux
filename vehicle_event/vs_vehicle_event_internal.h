#ifndef VS_VEHICLE_EVENT_INTERNAL_H
#define VS_VEHICLE_EVENT_INTERNAL_H

#include <stdbool.h>

int vs_vehicle_event_runtime_start(void);
void vs_vehicle_event_runtime_stop(void);
bool vs_vehicle_event_runtime_running(void);

#endif
