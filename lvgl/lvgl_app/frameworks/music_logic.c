#include "music_logic.h"
#include "music_post.h"

#include <stdio.h>
#include <string.h>

#define MAX_LISTENERS 4

static hcn_music_mw_t *s_h;
static hcn_music_mw_query_t *s_queue;
static music_logic_listener_t s_listeners[MAX_LISTENERS];
static int s_nlisteners;
static hcn_music_mw_status_t s_status;

static void on_event(hcn_music_mw_event_t ev, int32_t arg, void *user)
{
    int i;
    (void)user;
    for (i = 0; i < s_nlisteners; i++)
        s_listeners[i](ev, arg);
}

int music_logic_open(void)
{
    hcn_music_mw_cfg_t cfg;
    int err = 0;

    if (s_h)
        return 0;
    if (hcn_music_mw_abi_check(HCN_MUSIC_MW_ABI_VERSION) != HCN_MUSIC_MW_OK) {
        fprintf(stderr, "[music_logic] libhcn_music ABI mismatch (header %d)\n", HCN_MUSIC_MW_ABI_VERSION);
        return -1;
    }
    memset(&cfg, 0, sizeof(cfg));
    cfg.size = sizeof(cfg);
    cfg.backend = HCN_MUSIC_MW_BACKEND_AUTO;
    cfg.flags = HCN_MUSIC_MW_CFG_MANUAL_POLL;
    cfg.cb = on_event;
    s_h = hcn_music_mw_open(&cfg, &err);
    if (!s_h) {
        fprintf(stderr, "[music_logic] hcn_music_mw_open failed (%d): music UI stays empty\n", err);
        return -1;
    }
    if (hcn_music_mw_query_open(s_h, HCN_MUSIC_MW_SCOPE_QUEUE, NULL, HCN_MUSIC_MW_DEVICE_ANY, 0, &s_queue) != HCN_MUSIC_MW_OK)
        s_queue = NULL;
    printf("[music_logic] %s\n", hcn_music_mw_version());
    return 0;
}

void music_logic_close(void)
{
    if (s_h) {
        hcn_music_mw_query_close(s_queue);
        s_queue = NULL;
        hcn_music_mw_close(s_h);
        s_h = NULL;
    }
    music_post_drain();
}

bool music_logic_is_open(void)
{
    return s_h != NULL;
}

void music_logic_poll(void)
{
    if (s_h)
        hcn_music_mw_poll(s_h);
    music_post_drain();
}

hcn_music_mw_t *music_logic_handle(void)
{
    return s_h;
}

hcn_music_mw_query_t *music_logic_queue(void)
{
    return s_queue;
}

void music_logic_add_listener(music_logic_listener_t cb)
{
    if (cb && s_nlisteners < MAX_LISTENERS)
        s_listeners[s_nlisteners++] = cb;
}

void music_logic_clear_listeners(void)
{
    s_nlisteners = 0;
}

const hcn_music_mw_status_t *music_logic_status(void)
{
    memset(&s_status, 0, sizeof(s_status));
    s_status.size = sizeof(s_status);
    if (!s_h || hcn_music_mw_get_status(s_h, &s_status) != HCN_MUSIC_MW_OK) {
        memset(&s_status, 0, sizeof(s_status));
        s_status.size = sizeof(s_status);
        s_status.device_id = -1;
    }
    return &s_status;
}

int music_logic_device_count(void)
{
    int n = s_h ? hcn_music_mw_device_count(s_h) : 0;
    return n > 0 ? n : 0;
}

bool music_logic_device(int index, hcn_music_mw_device_t *out)
{
    if (!s_h || !out)
        return false;
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    return hcn_music_mw_device_get(s_h, index, out) == HCN_MUSIC_MW_OK;
}
