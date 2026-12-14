#include <string.h>
#include "button_manager.h"
#include "window_manager.h"
#include "hcn_ui.h"
#include "set_page_key.h"
#include "home_page_key.h"
#include "link_page_key.h"
#include "ota_page_key.h"
#include "radio_page_key.h"
#include "dvr_page_key.h"
#include "selfcheck.h"
#include "key_common.h"
#include "ui_feature_config.h"
#include <events/vs_events.h>
#include <pthread.h>
#include <stdio.h>

typedef enum {
    BUTTON_STATE_CALL,
    BUTTONG_STATE_NON_CALL,
} button_state_e;

typedef enum {
    BUTTON_ID_SHORT_UP = 17,
    BUTTON_ID_SHORT_DOWN = 18,
    BUTTON_ID_SHORT_SET = 10,
    BUTTON_ID_SHORT_BACK = 8
} button_id_e;

static click_e current_click = CLICK_END;
static button_state_e current_state = BUTTONG_STATE_NON_CALL;

static pthread_mutex_t s_key_lock = PTHREAD_MUTEX_INITIALIZER;
static click_e s_keys[64];
static unsigned s_key_head;
static unsigned s_key_count;

static void consume_keys(void *context)
{
    (void)context;
    for (;;) {
        pthread_mutex_lock(&s_key_lock);
        if (!s_key_count) {
            pthread_mutex_unlock(&s_key_lock);
            break;
        }
        click_e click = s_keys[s_key_head];
        s_key_head = (s_key_head + 1) % 64;
        --s_key_count;
        pthread_mutex_unlock(&s_key_lock);
        if (checkself_get_state() != CHECK_STATE_FINISHED)
            continue;
        current_click = click;
        button_manager_refresh();
    }
}

void button_manager_set_click(click_e click)
{
    if (click == CLICK_END) {
        current_click = CLICK_END;
        return;
    }
    pthread_mutex_lock(&s_key_lock);
    if (s_key_count < 64) {
        s_keys[(s_key_head + s_key_count) % 64] = click;
        ++s_key_count;
    } else {
        fprintf(stderr, "button event queue full\n");
    }
    pthread_mutex_unlock(&s_key_lock);
    if (vs_events_post(consume_keys, NULL) != 0)
        fprintf(stderr, "button event post failed\n");
}

click_e button_manager_get_click()
{
    return current_click;
}

static void handle_non_call_state()
{
    window_e window = window_manager_get();
    switch (window) {
    case WINDOW_MAIN:
        home_manager_click(current_click);
        break;
    case WINDOW_MENU:
        menu_manager_click(current_click);
        break;
    case WINDOW_MOBILE:
        phone_manager_click(current_click);
        break;
    case WINDOW_OTA:
        ota_manager_click(current_click);
        break;
    case WINDOW_RADIO:
        radio_manager_click(current_click);
        break;
    case WINDOW_DVR:
        dvr_manager_click(current_click);
        break;
    default:
        break;
    }
}

static void handle_call_state()
{
}

void button_manager_handle()
{
    if (current_state == BUTTON_STATE_CALL)
        handle_call_state();
    else
        handle_non_call_state();
}

void button_manager_refresh()
{
    if (button_manager_get_click() == CLICK_END)
        return;

    current_state = BUTTONG_STATE_NON_CALL;
    button_manager_handle();
    button_manager_set_click(CLICK_END);
}

void button_manager_event(uint8_t id)
{
#if UI_BTN_MANAGER_ENABLE
    click_e click = CLICK_END;
    switch (id) {
    case UP_KEY_SHORT_PR:
        click = CLICK_SHORT_UP;
        break;
    case UP_KEY_LONG_PR:
        click = CLICK_LONG_UP;
        break;
    case MODE_KEY_SHORT_PR:
        click = CLICK_SHORT_DOWN;
        break;
    case MODE_KEY_LONG_PR:
        click = CLICK_LONG_DOWN;
        break;
    case SET_KEY_SHORT_PR:
        click = CLICK_SHORT_SET;
        break;
    case BACK_KEY_SHORT_PR:
        click = CLICK_SHORT_BACK;
        break;
    case SET_KEY_LONG_PR:
        click = CLICK_LONG_SET;
        break;
    case BACK_KEY_LONG_PR:
        click = CLICK_LONG_BACK;
        break;
    case UP_KEY_SUPER_LONG_PR:
        click = CLICK_SUPER_LONG_UP;
        break;
    default:
        break;
    }
    if (click != CLICK_END)
        button_manager_set_click(click);
#else
    (void)id;
#endif

    // LV_LOG_WARN("Event ID = %u processed.", id);
}
