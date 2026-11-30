/**
 * @file usb_monitor.h
 * @brief USB/SD storage hotplug monitor for Linux.
 *
 * Replaces Android BroadcastReceiver (MEDIA_MOUNTED/UNMOUNTED) + FileStorageState.
 * Uses kernel uevent netlink socket to detect block device add/remove,
 * plus /proc/mounts polling for mount-point readiness.
 *
 * Reference: android_ref/autoapps/AutoMediaPlayer/.../FileStorageState.java
 *            android_ref/autoapps/AutoMediaPlayer/.../LocalService.java (mount events)
 *            source/packages/mountservice/src/ATCMountServiceListener.cpp
 *
 * Thread model:
 *   - usb_monitor_start() spawns a background thread
 *   - Callbacks fire from that background thread
 *   - Caller must dispatch to UI thread if needed (via AWTK idle_queue_ex)
 *
 * Copyright (C) AutoChips Inc. All rights reserved.
 */

#ifndef USB_MONITOR_H
#define USB_MONITOR_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    STORAGE_TYPE_USB   = 0,
    STORAGE_TYPE_SD    = 1,
    STORAGE_TYPE_FLASH = 2,
} storage_type_t;

typedef enum {
    STORAGE_EVENT_MOUNTED   = 0,
    STORAGE_EVENT_UNMOUNTED = 1,
    STORAGE_EVENT_EJECT     = 2,
} storage_event_t;

#define STORAGE_PATH_MAX  256

typedef struct {
    storage_type_t  type;
    storage_event_t event;
    char            mount_point[STORAGE_PATH_MAX];
    char            dev_node[STORAGE_PATH_MAX];
} storage_device_info_t;

typedef void (*usb_monitor_callback_t)(const storage_device_info_t* info,
                                       void* user_data);


int usb_monitor_start(usb_monitor_callback_t cb, void* user_data);

void usb_monitor_stop(void);

bool usb_monitor_is_mounted(const char* path);

int usb_monitor_scan_existing(usb_monitor_callback_t cb, void* user_data);

storage_type_t usb_monitor_classify_path(const char* mount_point);

#ifdef __cplusplus
}
#endif

#endif
