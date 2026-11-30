#include "usb_monitor.h"
#include "fake_usb.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>

static usb_monitor_callback_t g_cb;
static void *g_ud;
static char g_mounted[STORAGE_PATH_MAX];
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;

int usb_monitor_start(usb_monitor_callback_t cb, void *user_data)
{
    pthread_mutex_lock(&g_mu);
    g_cb = cb;
    g_ud = user_data;
    pthread_mutex_unlock(&g_mu);
    return 0;
}

void usb_monitor_stop(void)
{
    pthread_mutex_lock(&g_mu);
    g_cb = NULL;
    pthread_mutex_unlock(&g_mu);
}

bool usb_monitor_is_mounted(const char *path)
{
    bool r;
    pthread_mutex_lock(&g_mu);
    r = path && g_mounted[0] && strcmp(path, g_mounted) == 0;
    pthread_mutex_unlock(&g_mu);
    return r;
}

int usb_monitor_scan_existing(usb_monitor_callback_t cb, void *user_data)
{
    (void)cb;
    (void)user_data;
    return 0;
}

storage_type_t usb_monitor_classify_path(const char *mount_point)
{
    (void)mount_point;
    return STORAGE_TYPE_USB;
}

static void fire(const char *mp, storage_event_t ev)
{
    storage_device_info_t info;
    usb_monitor_callback_t cb;
    void *ud;

    memset(&info, 0, sizeof(info));
    info.type = STORAGE_TYPE_USB;
    info.event = ev;
    snprintf(info.mount_point, sizeof(info.mount_point), "%s", mp);
    snprintf(info.dev_node, sizeof(info.dev_node), "/dev/fake_sda1");
    pthread_mutex_lock(&g_mu);
    cb = g_cb;
    ud = g_ud;
    if (ev == STORAGE_EVENT_MOUNTED)
        snprintf(g_mounted, sizeof(g_mounted), "%s", mp);
    else
        g_mounted[0] = '\0';
    pthread_mutex_unlock(&g_mu);
    if (cb)
        cb(&info, ud);
}

void fake_usb_plug(const char *mp) { fire(mp, STORAGE_EVENT_MOUNTED); }
void fake_usb_unplug(const char *mp) { fire(mp, STORAGE_EVENT_UNMOUNTED); }
