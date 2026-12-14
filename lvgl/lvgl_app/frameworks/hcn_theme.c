/**
 * @file hcn_theme.c
 * @brief Theme state, persistence, automatic day/night resolution and transitions.
 */

#include "hcn_theme.h"
#include "hcn_theme_capture.h"
#if LV_USE_DRAW_OPENGLES
#include <lvgl/src/draw/opengles/lv_draw_opengles.h>
#endif
#include <lvgl/src/misc/cache/instance/lv_image_cache.h>
#include "ui_layout_page.h"
#include "vehicle_services.h"

#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HCN_THEME_ENV_NONE 0xffu
#define HCN_THEME_TRANSITION_MS_DEFAULT 1000u
#define HCN_THEME_TRANSITION_MS_ENV "HCN_THEME_TRANSITION_MS"
#define HCN_THEME_REFR_BOOST_MS 16u

/** UI 线程拥有主题观察者，通知时按句柄快照避免回调中注册的对象收到旧事件。 */
typedef struct {
    int handle;
    hcn_theme_changed_cb_t callback;
    void *context;
} theme_observer_t;

static theme_observer_t s_observers[8];
static int s_next_observer;

int hcn_theme_subscribe(hcn_theme_changed_cb_t callback, void *context)
{
    if (callback == NULL || s_next_observer == INT_MAX) {
        return -1;
    }
    for (size_t index = 0; index < 8; ++index) {
        if (s_observers[index].handle == 0) {
            s_observers[index].handle = ++s_next_observer;
            s_observers[index].callback = callback;
            s_observers[index].context = context;
            return s_observers[index].handle;
        }
    }
    return -1;
}

void hcn_theme_unsubscribe(int subscription)
{
    for (size_t index = 0; index < 8; ++index) {
        if (s_observers[index].handle == subscription) {
            memset(&s_observers[index], 0, sizeof(s_observers[index]));
            return;
        }
    }
}

static void theme_notify(ui_layout_theme_t theme)
{
    int handles[8];
    for (size_t index = 0; index < 8; ++index) {
        handles[index] = s_observers[index].handle;
    }
    for (size_t index = 0; index < 8; ++index) {
        theme_observer_t entry = s_observers[index];
        if (entry.handle != 0 && entry.handle == handles[index]) {
            entry.callback(theme, entry.context);
        }
    }
}

static uint8_t s_mode = HCN_THEME_MODE_AUTO;
static uint8_t s_env_mode = HCN_THEME_ENV_NONE;
static ui_layout_theme_t s_theme = UI_LAYOUT_THEME_NIGHT;
static bool s_initialized;
static vs_subscription_t s_signal_subscription;
static vs_setting_subscription_t s_setting_subscription;
static int32_t s_display_mode = 1;
static uint8_t s_service_mode = HCN_THEME_MODE_AUTO;
static void theme_reconcile(void);

static bool s_transition_active;
static uint32_t s_transition_ms = HCN_THEME_TRANSITION_MS_DEFAULT;
static lv_timer_t *s_refr_timer;
static uint32_t s_refr_period_backup;
static bool s_refr_boosted;

typedef struct {
    lv_obj_t *root;
    lv_obj_t *old_image;
    lv_draw_buf_t *old_buf;
} theme_dissolve_state_t;

static theme_dissolve_state_t s_dissolve;

static uint8_t theme_mode_from_env(void)
{
    const char *value = getenv("HCN_APPLICATION_THEME");

    if (value == NULL) {
        return HCN_THEME_ENV_NONE;
    }
    if (strcmp(value, "day") == 0) {
        return HCN_THEME_MODE_DAY;
    }
    if (strcmp(value, "night") == 0) {
        return HCN_THEME_MODE_NIGHT;
    }
    if (strcmp(value, "auto") == 0) {
        return HCN_THEME_MODE_AUTO;
    }
    (void)fprintf(stderr, "[theme] ignore HCN_APPLICATION_THEME=%s\n", value);
    return HCN_THEME_ENV_NONE;
}

static ui_layout_theme_t theme_resolve(uint8_t mode)
{
    if (mode == HCN_THEME_MODE_DAY) {
        return UI_LAYOUT_THEME_DAY;
    }
    if (mode == HCN_THEME_MODE_NIGHT) {
        return UI_LAYOUT_THEME_NIGHT;
    }
    return s_display_mode == 0 ? UI_LAYOUT_THEME_DAY : UI_LAYOUT_THEME_NIGHT;
}

static const char *theme_name(ui_layout_theme_t theme)
{
    return theme == UI_LAYOUT_THEME_DAY ? "day" : "night";
}

static uint32_t theme_duration_from_env(const char *name, uint32_t fallback)
{
    const char *value = getenv(name);
    char *end = NULL;
    unsigned long parsed;

    if (value == NULL || value[0] == '\0') {
        return fallback;
    }
    parsed = strtoul(value, &end, 10);
    if (end == value || end[0] != '\0' || parsed < 80ul || parsed > 3000ul) {
        (void)fprintf(stderr, "[theme] ignore %s=%s, use %lu ms\n", name, value,
                      (unsigned long)fallback);
        return fallback;
    }
    return (uint32_t)parsed;
}

static const char *mode_name(uint8_t mode)
{
    if (mode == HCN_THEME_MODE_DAY) {
        return "day";
    }
    if (mode == HCN_THEME_MODE_NIGHT) {
        return "night";
    }
    return "auto";
}

static ui_layout_theme_t layout_theme_provider(void *user)
{
    (void)user;
    return s_theme;
}

static void theme_apply_now(ui_layout_theme_t theme)
{
    if (theme == s_theme) {
        return;
    }
    s_theme = theme;
    ui_layout_page_apply_theme_all(theme);
    theme_notify(theme);
    (void)fprintf(stderr, "[theme] applied %s\n", theme_name(theme));
}

static void theme_dissolve_opa_exec(void *var, int32_t value);
static void theme_dissolve_release(void);

static void theme_refr_boost_begin(void)
{
    lv_display_t *display = lv_display_get_default();

    if (display == NULL || s_refr_boosted) {
        return;
    }
    s_refr_timer = lv_display_get_refr_timer(display);
    if (s_refr_timer == NULL) {
        return;
    }
    s_refr_period_backup = LV_DEF_REFR_PERIOD;
    lv_timer_set_period(s_refr_timer, HCN_THEME_REFR_BOOST_MS);
    s_refr_boosted = true;
}

static void theme_refr_boost_end(void)
{
    if (!s_refr_boosted) {
        return;
    }
    if (s_refr_timer != NULL) {
        lv_timer_set_period(s_refr_timer, s_refr_period_backup);
    }
    s_refr_timer = NULL;
    s_refr_boosted = false;
}

static void theme_transition_cancel(void)
{
    if (s_dissolve.old_image != NULL) {
        (void)lv_anim_delete(s_dissolve.old_image, theme_dissolve_opa_exec);
    }
    theme_dissolve_release();
    theme_refr_boost_end();
    s_transition_active = false;
}

static void theme_dissolve_make_opaque(lv_draw_buf_t *buf)
{
    uint32_t y;

    for (y = 0; y < buf->header.h; y++) {
        uint8_t *px = buf->data + y * buf->header.stride;
        int32_t x;

        for (x = 0; x < (int32_t)buf->header.w; x++) {
            px[x * 4 + 3] = 0xff;
        }
    }
}

static void theme_dissolve_opa_exec(void *var, int32_t value)
{
    lv_obj_set_style_opa((lv_obj_t *)var, (lv_opa_t)value, 0);
}

static void theme_dissolve_release(void)
{
    if (s_dissolve.root != NULL) {
        lv_obj_delete(s_dissolve.root);
        s_dissolve.root = NULL;
    }
    s_dissolve.old_image = NULL;
    if (s_dissolve.old_buf != NULL) {
#if LV_USE_DRAW_OPENGLES
        lv_draw_opengles_set_retained_image(NULL);
#endif
        lv_image_cache_drop(s_dissolve.old_buf);
        lv_draw_buf_destroy(s_dissolve.old_buf);
        s_dissolve.old_buf = NULL;
    }
}

static void theme_dissolve_completed(lv_anim_t *anim)
{
    (void)anim;
    theme_dissolve_release();
    theme_refr_boost_end();
    s_transition_active = false;
    theme_reconcile();
}

static lv_obj_t *theme_dissolve_image_create(lv_obj_t *parent, lv_draw_buf_t *buf)
{
    lv_obj_t *image = lv_image_create(parent);

    if (image == NULL) {
        return NULL;
    }
    lv_image_set_src(image, buf);
    lv_obj_set_pos(image, 0, 0);
    lv_obj_remove_flag(image, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(image, LV_OBJ_FLAG_SCROLLABLE);
    return image;
}

static void theme_transition_dissolve(ui_layout_theme_t theme)
{
    (void)fprintf(stderr, "[theme] dissolve transition -> %s (%lu ms)\n", theme_name(theme),
                  (unsigned long)s_transition_ms);
    lv_obj_t *screen = lv_screen_active();
    lv_draw_buf_t *old_buf;
    lv_obj_t *root;
    lv_obj_t *old_image;
    int32_t width;
    int32_t height;
    lv_anim_t anim;

    if (screen == NULL) {
        theme_apply_now(theme);
        return;
    }

    width = lv_obj_get_width(screen);
    height = lv_obj_get_height(screen);

    old_buf = hcn_theme_capture_frame(lv_obj_get_display(screen));
    if (old_buf == NULL) {
        (void)fprintf(stderr, "[theme] frame capture unavailable, apply theme directly\n");
        theme_apply_now(theme);
        return;
    }
    theme_dissolve_make_opaque(old_buf);
    /* The capture always covers the whole display, not just the active screen. */
    width = (int32_t)old_buf->header.w;
    height = (int32_t)old_buf->header.h;

    theme_apply_now(theme);

    root = lv_obj_create(lv_layer_top());
    if (root == NULL) {
        (void)fprintf(stderr, "[theme] dissolve overlay alloc failed\n");
        lv_draw_buf_destroy(old_buf);
        return;
    }

    lv_obj_remove_style_all(root);
    lv_obj_set_pos(root, 0, 0);
    lv_obj_set_size(root, width, height);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    old_image = theme_dissolve_image_create(root, old_buf);
    if (old_image == NULL) {
        (void)fprintf(stderr, "[theme] dissolve image create failed\n");
        lv_obj_delete(root);
        lv_draw_buf_destroy(old_buf);
        return;
    }
    lv_obj_set_style_opa(old_image, LV_OPA_COVER, 0);

    s_dissolve.root = root;
    s_dissolve.old_image = old_image;
    s_dissolve.old_buf = old_buf;
#if LV_USE_DRAW_OPENGLES
    lv_draw_opengles_set_retained_image(old_buf);
#endif
    s_transition_active = true;
    theme_refr_boost_begin();

    lv_anim_init(&anim);
    lv_anim_set_var(&anim, old_image);
    lv_anim_set_values(&anim, LV_OPA_COVER, LV_OPA_TRANSP);
    lv_anim_set_duration(&anim, s_transition_ms);
    lv_anim_set_path_cb(&anim, lv_anim_path_linear);
    lv_anim_set_exec_cb(&anim, theme_dissolve_opa_exec);
    lv_anim_set_completed_cb(&anim, theme_dissolve_completed);
    if (lv_anim_start(&anim) == NULL) {
        theme_dissolve_release();
        theme_refr_boost_end();
        s_transition_active = false;
    }
}

static void theme_apply(ui_layout_theme_t theme)
{
    theme_transition_cancel();
    theme_apply_now(theme);
}

static void theme_apply_animated(ui_layout_theme_t theme)
{
    if (theme == s_theme) {
        return;
    }
    theme_transition_cancel();
    theme_transition_dissolve(theme);
}

/** 自动主题只消费实际光感与设置事件；动画中缓存目标，完成后应用最新值。 */
static void theme_signal_changed(vs_signal_e signal, int32_t value, void *context)
{
    (void)signal;
    (void)context;
    if (value != 0 && value != 1)
        return;
    s_display_mode = value;
    theme_reconcile();
}
static void theme_setting_changed(vs_setting_e key, int32_t value, void *context)
{
    (void)key;
    (void)context;
    if (value < 0 || value > HCN_THEME_MODE_AUTO)
        return;
    s_service_mode = (uint8_t)value;
    theme_reconcile();
}

int hcn_theme_init(void)
{
    uint8_t mode;

    if (s_initialized) {
        return 0;
    }

    s_transition_ms =
        theme_duration_from_env(HCN_THEME_TRANSITION_MS_ENV, HCN_THEME_TRANSITION_MS_DEFAULT);

    s_env_mode = theme_mode_from_env();
    if (s_env_mode != HCN_THEME_ENV_NONE && vs_theme_mode_set((vs_theme_mode_e)s_env_mode) != 0) {
        (void)fprintf(stderr, "[theme] cannot update vehicle theme mode=%s\n",
                      mode_name(s_env_mode));
    }
    mode = s_env_mode != HCN_THEME_ENV_NONE ? s_env_mode : vs_theme_mode_get();
    s_service_mode = mode;
    int32_t display_mode;
    if (vs_signal_read(VS_SIGNAL_DISPLAY_MODE, &display_mode) == 0 &&
        (display_mode == 0 || display_mode == 1))
        s_display_mode = display_mode;
    s_mode = mode;
    s_theme = theme_resolve(mode);
    s_transition_active = false;
    ui_layout_page_set_theme_provider(layout_theme_provider, NULL);
    if (vs_signal_subscribe(VS_SIGNAL_DISPLAY_MODE, theme_signal_changed, NULL,
                            &s_signal_subscription) != 0 ||
        vs_setting_subscribe(VS_SETTING_THEME, theme_setting_changed, NULL,
                             &s_setting_subscription) != 0) {
        if (s_signal_subscription)
            (void)vs_signal_unsubscribe(s_signal_subscription);
        s_signal_subscription = 0;
        ui_layout_page_set_theme_provider(NULL, NULL);
        return -1;
    }
    s_initialized = true;

    (void)fprintf(stderr, "[theme] mode=%s current=%s transition=%lu ms\n", mode_name(s_mode),
                  theme_name(s_theme), (unsigned long)s_transition_ms);
    return 0;
}

void hcn_theme_deinit(void)
{
    memset(s_observers, 0, sizeof(s_observers));
    theme_transition_cancel();
    if (s_signal_subscription)
        (void)vs_signal_unsubscribe(s_signal_subscription);
    if (s_setting_subscription)
        (void)vs_setting_unsubscribe(s_setting_subscription);
    s_signal_subscription = s_setting_subscription = 0;
    s_initialized = false;
    ui_layout_page_set_theme_provider(NULL, NULL);
    s_env_mode = HCN_THEME_ENV_NONE;
}

ui_layout_theme_t hcn_theme_current(void)
{
    return s_theme;
}

uint8_t hcn_theme_mode(void)
{
    return s_mode;
}

bool hcn_theme_is_transitioning(void)
{
    return s_transition_active;
}

int hcn_theme_set_mode(uint8_t mode)
{
    ui_layout_theme_t theme;

    if (mode > HCN_THEME_MODE_AUTO) {
        return -1;
    }

    s_env_mode = HCN_THEME_ENV_NONE;
    s_mode = mode;
    s_service_mode = mode;
    (void)vs_theme_mode_set((vs_theme_mode_e)mode);
    theme = theme_resolve(mode);
    theme_apply(theme);
    return 0;
}

int hcn_theme_set_mode_animated(uint8_t mode)
{
    ui_layout_theme_t theme;

    if (mode > HCN_THEME_MODE_AUTO) {
        return -1;
    }
    s_env_mode = HCN_THEME_ENV_NONE;
    s_mode = mode;
    s_service_mode = mode;
    (void)vs_theme_mode_set((vs_theme_mode_e)mode);
    if (hcn_theme_is_transitioning()) {
        return 0;
    }
    theme = theme_resolve(mode);
    theme_apply_animated(theme);
    return 0;
}

/*
 * 溶解期间不重入切换；结束后重新读服务最新模式，不依赖中间每条光感消息都被消费。
 */
static void theme_reconcile(void)
{
    uint8_t mode;
    ui_layout_theme_t theme;

    if (!s_initialized || s_transition_active) {
        return;
    }

    mode = s_env_mode != HCN_THEME_ENV_NONE ? s_env_mode : s_service_mode;
    s_mode = mode;
    theme = theme_resolve(mode);
    theme_apply_animated(theme);
}
