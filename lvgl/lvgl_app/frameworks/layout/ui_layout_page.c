/**
 * @file ui_layout_page.c
 * @brief Generic page loading, lifecycle and shared resource resolution.
 */

#include "ui_layout_page.h"
#include "ui_layout_internal.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef HCN_LAYOUT_SOURCE_DIR
#define HCN_LAYOUT_SOURCE_DIR "assets/layout"
#endif
#ifndef HCN_LAYOUT_GENERATED_DIR
#define HCN_LAYOUT_GENERATED_DIR "assets/layout"
#endif

static const ui_layout_resolver_t *s_default_resolver;
static ui_layout_asset_root_provider_t s_asset_root_provider;
static void *s_asset_root_user;
static ui_layout_theme_provider_t s_theme_provider;
static void *s_theme_user;

void ui_layout_page_set_default_resolver(const ui_layout_resolver_t *resolver)
{
    s_default_resolver = resolver;
}

const ui_layout_resolver_t *ui_layout_page_default_resolver(void)
{
    return s_default_resolver;
}

void ui_layout_page_set_asset_root_provider(ui_layout_asset_root_provider_t provider, void *user)
{
    s_asset_root_provider = provider;
    s_asset_root_user = user;
}

void ui_layout_page_set_theme_provider(ui_layout_theme_provider_t provider, void *user)
{
    s_theme_provider = provider;
    s_theme_user = user;
}

static bool layout_page_valid_name(const char *name)
{
    const char *p;

    if (name == NULL || name[0] == '\0') {
        return false;
    }
    for (p = name; *p != '\0'; p++) {
        if (!(isalnum((unsigned char)*p) || *p == '_')) {
            return false;
        }
    }
    return true;
}

#define UI_LAYOUT_PAGE_REGISTRY_MAX 16u

static ui_layout_page_t *s_active_pages[UI_LAYOUT_PAGE_REGISTRY_MAX];

void ui_layout_page_apply_theme_all(ui_layout_theme_t theme)
{
    size_t i;

    for (i = 0u; i < UI_LAYOUT_PAGE_REGISTRY_MAX; i++) {
        if (s_active_pages[i] != NULL && s_active_pages[i]->layout != NULL) {
            ui_layout_apply_theme(s_active_pages[i]->layout, theme);
        }
    }
}

void ui_layout_page_refresh_text_all(void)
{
    size_t index;

    for (index = 0u; index < UI_LAYOUT_PAGE_REGISTRY_MAX; index++) {
        if (s_active_pages[index] != NULL && s_active_pages[index]->layout != NULL) {
            ui_layout_refresh_text(s_active_pages[index]->layout);
        }
    }
}

#define UI_LAYOUT_ACTION_REGISTRY_MAX 64u

/** action 注册项；名称存副本，handler/user 借用到注销为止。 */
typedef struct {
    char page[32];                          /**< 所属活动页面名称。 */
    char action[UI_LAYOUT_ACTION_NAME_MAX]; /**< 布局声明的动作名称。 */
    ui_layout_action_handler_t handler;     /**< UI 事件上下文中的业务回调。 */
    void *user;                             /**< 宿主持有的回调上下文。 */
} layout_action_entry_t;

static layout_action_entry_t s_actions[UI_LAYOUT_ACTION_REGISTRY_MAX];

#define UI_LAYOUT_LIST_TAP_SLOP 20

/** 列表手势状态；区分拖动滚动与点击，防止一次手势重复派发。 */
typedef struct {
    ui_layout_page_t *page; /**< 所属页面，关闭时清除本项。 */
    uint16_t node_index;    /**< 页面模型内节点索引。 */
    lv_point_t press_point; /**< 按下时的输入设备坐标。 */
    bool pressed;           /**< 是否已有有效按下起点。 */
    bool click_sent;        /**< 当前手势是否已派发点击动作。 */
} layout_tap_state_t;

static layout_tap_state_t s_taps[UI_LAYOUT_MAX_NODES];

/** 查询 page/node 的手势槽；create 允许占用空槽，容量耗尽返回 NULL。 */
static layout_tap_state_t *layout_tap_state_get(ui_layout_page_t *page, uint16_t node_index,
                                                bool create)
{
    size_t i;
    size_t free_slot = UI_LAYOUT_MAX_NODES;

    for (i = 0u; i < UI_LAYOUT_MAX_NODES; i++) {
        if (s_taps[i].page == page && s_taps[i].node_index == node_index) {
            return &s_taps[i];
        }
        if (s_taps[i].page == NULL && free_slot >= UI_LAYOUT_MAX_NODES) {
            free_slot = i;
        }
    }
    if (!create || free_slot >= UI_LAYOUT_MAX_NODES) {
        return NULL;
    }
    memset(&s_taps[free_slot], 0, sizeof(s_taps[free_slot]));
    s_taps[free_slot].page = page;
    s_taps[free_slot].node_index = node_index;
    return &s_taps[free_slot];
}

/** 关闭页面前清除其全部手势槽，避免保留悬空 page 指针。 */
static void layout_tap_state_clear(ui_layout_page_t *page)
{
    size_t i;

    for (i = 0u; i < UI_LAYOUT_MAX_NODES; i++) {
        if (s_taps[i].page == page) {
            memset(&s_taps[i], 0, sizeof(s_taps[i]));
        }
    }
}

/** 按活动实例名查找页面；返回借用指针，未登记时为 NULL。 */
static ui_layout_page_t *layout_page_active_find(const char *name)
{
    size_t i;

    for (i = 0u; i < UI_LAYOUT_PAGE_REGISTRY_MAX; i++) {
        if (s_active_pages[i] != NULL && strcmp(s_active_pages[i]->name, name) == 0) {
            return s_active_pages[i];
        }
    }
    return NULL;
}

static int layout_page_active_add(ui_layout_page_t *page)
{
    size_t i;

    for (i = 0u; i < UI_LAYOUT_PAGE_REGISTRY_MAX; i++) {
        if (s_active_pages[i] == page) {
            return 0;
        }
        if (s_active_pages[i] != NULL && strcmp(s_active_pages[i]->name, page->name) == 0) {
            return -1;
        }
    }
    for (i = 0u; i < UI_LAYOUT_PAGE_REGISTRY_MAX; i++) {
        if (s_active_pages[i] == NULL) {
            s_active_pages[i] = page;
            return 0;
        }
    }
    return -1;
}

static void layout_page_active_remove(const ui_layout_page_t *page)
{
    size_t i;

    for (i = 0u; i < UI_LAYOUT_PAGE_REGISTRY_MAX; i++) {
        if (s_active_pages[i] == page) {
            s_active_pages[i] = NULL;
            return;
        }
    }
}

/** 匹配 page/action 注册项；返回注册表内借用槽位，不分配内存。 */
static layout_action_entry_t *layout_action_find(const char *page_name, const char *action)
{
    size_t i;

    for (i = 0u; i < UI_LAYOUT_ACTION_REGISTRY_MAX; i++) {
        if (s_actions[i].handler != NULL && strcmp(s_actions[i].page, page_name) == 0 &&
            strcmp(s_actions[i].action, action) == 0) {
            return &s_actions[i];
        }
    }
    return NULL;
}

static const char *layout_node_action_label(const ui_layout_t *layout, uint16_t node_index)
{
    const ui_layout_node_t *node = &layout->nodes[node_index];
    uint16_t a;

    if (node->action != NULL && node->action[0] != '\0') {
        return node->action;
    }
    for (a = 0u; a < layout->event_action_count; a++) {
        if (layout->event_actions[a].node_index == node_index) {
            return layout->event_actions[a].action;
        }
    }
    return "(events)";
}

/** 按节点声明和事件查找业务处理器并同步调用；返回是否完成派发。 */
static bool layout_action_dispatch(ui_layout_page_t *page, uint16_t node_index,
                                   lv_event_code_t code, lv_obj_t *widget)
{
    const ui_layout_node_t *node;
    const char *action;
    layout_action_entry_t *entry;

    if (page == NULL || page->layout == NULL || widget == NULL) {
        return false;
    }
    node = ui_layout_node_at(page->layout, node_index);
    if (node == NULL) {
        return false;
    }
    action = node->action;
    if (action == NULL || action[0] == '\0') {
        uint16_t mask = ui_layout_event_mask_from_code(code);
        const ui_layout_event_action_t *binding =
            ui_layout_event_action_find(page->layout, node_index, mask);
        if (binding == NULL) {
            return false;
        }
        action = binding->action;
    }
    if (action == NULL || action[0] == '\0') {
        return false;
    }
    entry = layout_action_find(page->name, action);
    if (entry == NULL) {
        return false;
    }
    entry->handler(entry->user, page->name, action, code, widget);
    return true;
}

static void layout_action_event_cb(lv_event_t *event)
{
    ui_layout_page_t *page = (ui_layout_page_t *)lv_event_get_user_data(event);
    lv_obj_t *widget = lv_event_get_current_target_obj(event);
    lv_event_code_t code = lv_event_get_code(event);
    uint16_t i;

    if (page == NULL || page->layout == NULL || widget == NULL) {
        return;
    }
    for (i = 0u; i < page->layout->node_count; i++) {
        if (page->layout->widgets[i] != widget) {
            continue;
        }
        if (code == LV_EVENT_CLICKED) {
            layout_tap_state_t *tap = layout_tap_state_get(page, i, false);
            if (tap != NULL && tap->click_sent) {
                tap->click_sent = false;
                return;
            }
        }
        (void)layout_action_dispatch(page, i, code, widget);
        return;
    }
}

static void layout_list_tap_event_cb(lv_event_t *event)
{
    layout_tap_state_t *state = (layout_tap_state_t *)lv_event_get_user_data(event);
    lv_obj_t *widget = lv_event_get_current_target_obj(event);
    lv_event_code_t code = lv_event_get_code(event);
    lv_indev_t *indev = lv_indev_active();
    lv_point_t point;
    int32_t dx;
    int32_t dy;

    if (state == NULL || state->page == NULL || state->page->layout == NULL || widget == NULL) {
        return;
    }
    if (code == LV_EVENT_PRESSED) {
        state->pressed = indev != NULL;
        state->click_sent = false;
        if (indev != NULL) {
            lv_indev_get_point(indev, &state->press_point);
        }
        return;
    }
    if (code != LV_EVENT_RELEASED || !state->pressed || indev == NULL) {
        return;
    }
    state->pressed = false;
    lv_indev_get_point(indev, &point);
    dx = point.x - state->press_point.x;
    dy = point.y - state->press_point.y;
    if (dx * dx + dy * dy > UI_LAYOUT_LIST_TAP_SLOP * UI_LAYOUT_LIST_TAP_SLOP) {
        return;
    }
    if (!lv_obj_hit_test(widget, &point)) {
        return;
    }
    if (layout_action_dispatch(state->page, state->node_index, LV_EVENT_CLICKED, widget) &&
        state->page != NULL) {
        state->click_sent = true;
    }
}

/** 为已实例化控件安装声明式事件回调；仅在 UI 线程操作 LVGL 对象。 */
static void layout_page_attach_actions(ui_layout_page_t *page)
{
    uint16_t i;
    size_t event_count = 0u;
    const ui_layout_event_desc_t *event_table;

    if (page == NULL || page->layout == NULL) {
        return;
    }
    event_table = ui_layout_event_table(&event_count);
    for (i = 0u; i < page->layout->node_count; i++) {
        const ui_layout_node_t *node = &page->layout->nodes[i];
        lv_obj_t *widget = page->layout->widgets[i];
        uint16_t events = 0u;
        uint16_t a;
        bool has_default;
        bool explicit_off;
        bool needs_clickable = false;
        bool attached = false;
        bool skipped_pointer = false;
        size_t e;

        if (widget == NULL) {
            continue;
        }
        has_default = node->action != NULL && node->action[0] != '\0';
        if (has_default) {
            if (strlen(node->action) >= UI_LAYOUT_ACTION_NAME_MAX) {
                (void)fprintf(stderr, "[layout] %s node '%s' action name too long\n", page->name,
                              node->id != NULL ? node->id : "?");
                continue;
            }
            events = node->events != 0u ? node->events : UI_LAYOUT_EVENT_DEFAULT;
        } else {
            for (a = 0u; a < page->layout->event_action_count; a++) {
                if (page->layout->event_actions[a].node_index == i) {
                    events |= page->layout->event_actions[a].event_mask;
                }
            }
        }
        if (events == 0u) {
            continue;
        }
        explicit_off = (node->props & UI_LAYOUT_PROP_CLICKABLE) != 0u && node->clickable == 0;
        for (e = 0u; e < event_count; e++) {
            if ((events & event_table[e].mask) != 0u && event_table[e].needs_clickable) {
                needs_clickable = true;
                break;
            }
        }
        if (needs_clickable && !explicit_off) {
            lv_obj_set_clickable(widget, true);
        }
        for (e = 0u; e < event_count; e++) {
            if ((events & event_table[e].mask) == 0u) {
                continue;
            }
            if (explicit_off && event_table[e].needs_clickable) {
                skipped_pointer = true;
                continue;
            }
            lv_obj_add_event_cb(widget, layout_action_event_cb, event_table[e].code, page);
            attached = true;
        }
        if (!attached) {
            if (skipped_pointer) {
                (void)fprintf(stderr,
                              "[layout] %s node '%s' action '%s' skipped: clickable=false\n",
                              page->name, node->id != NULL ? node->id : "?",
                              layout_node_action_label(page->layout, i));
            } else {
                (void)fprintf(stderr, "[layout] %s node '%s' action '%s' has no known events\n",
                              page->name, node->id != NULL ? node->id : "?",
                              layout_node_action_label(page->layout, i));
            }
            continue;
        }
        if (node->type == UI_LAYOUT_TYPE_LIST_ITEM && (events & UI_LAYOUT_EVENT_CLICKED) != 0u &&
            !explicit_off) {
            layout_tap_state_t *tap = layout_tap_state_get(page, i, true);
            if (tap != NULL) {
                tap->pressed = false;
                tap->click_sent = false;
                lv_obj_add_event_cb(widget, layout_list_tap_event_cb, LV_EVENT_PRESSED, tap);
                lv_obj_add_event_cb(widget, layout_list_tap_event_cb, LV_EVENT_RELEASED, tap);
            }
        }
        if (has_default) {
            if (layout_action_find(page->name, node->action) == NULL) {
                (void)fprintf(stderr, "[layout] %s node '%s' action '%s' has no handler\n",
                              page->name, node->id != NULL ? node->id : "?", node->action);
            }
        } else {
            for (a = 0u; a < page->layout->event_action_count; a++) {
                const ui_layout_event_action_t *binding = &page->layout->event_actions[a];
                bool seen = false;
                uint16_t previous;

                if (binding->node_index != i) {
                    continue;
                }
                for (previous = 0u; previous < a; previous++) {
                    if (page->layout->event_actions[previous].node_index == i &&
                        strcmp(page->layout->event_actions[previous].action, binding->action) ==
                            0) {
                        seen = true;
                        break;
                    }
                }
                if (!seen && layout_action_find(page->name, binding->action) == NULL) {
                    (void)fprintf(stderr, "[layout] %s node '%s' action '%s' has no handler\n",
                                  page->name, node->id != NULL ? node->id : "?", binding->action);
                }
            }
        }
    }
}

static int layout_page_env_name(const char *prefix, const char *name, char *buf, size_t cap)
{
    size_t prefix_len = strlen(prefix);
    size_t name_len = strlen(name);
    size_t i;

    if (prefix_len + name_len + 1u > cap) {
        return -1;
    }
    memcpy(buf, prefix, prefix_len);
    for (i = 0u; i < name_len; i++) {
        buf[prefix_len + i] = (char)toupper((unsigned char)name[i]);
    }
    buf[prefix_len + name_len] = '\0';
    return 0;
}

const char *ui_layout_page_backend(const char *name)
{
    const char *value;

    if (!layout_page_valid_name(name)) {
        return NULL;
    }
    value = getenv("HCN_LAYOUT_BACKEND");
    if (value == NULL || value[0] == '\0') {
        return "uib";
    }
    if (strcmp(value, "uib") == 0 || strcmp(value, "UIB") == 0) {
        return "uib";
    }
    return "json";
}

static void layout_page_path(const char *name, const char *backend, char *buf, size_t cap)
{
    char env[64];
    const char *override_path = NULL;
    const char *asset_root = NULL;

    if (layout_page_env_name("HCN_LAYOUT_FILE_", name, env, sizeof(env)) == 0) {
        override_path = getenv(env);
    }
    if (override_path == NULL || override_path[0] == '\0') {
        override_path = getenv("HCN_LAYOUT_FILE");
    }
    if (override_path != NULL && override_path[0] != '\0') {
        (void)snprintf(buf, cap, "%s", override_path);
        return;
    }
    if (s_asset_root_provider != NULL) {
        asset_root = s_asset_root_provider(s_asset_root_user);
    }
    if (asset_root != NULL && asset_root[0] != '\0') {
        (void)snprintf(buf, cap, "%s/layout/%s.%s", asset_root, name,
                       strcmp(backend, "uib") == 0 ? "uib" : "json");
        return;
    }
    if (strcmp(backend, "uib") == 0) {
        (void)snprintf(buf, cap, "%s/%s.uib", HCN_LAYOUT_GENERATED_DIR, name);
    } else {
        (void)snprintf(buf, cap, "%s/%s.json", HCN_LAYOUT_SOURCE_DIR, name);
    }
}

/** 统一加载整页或绑定子树、实例化并登记；失败返回 -1 并清理已创建资源。 */
static int layout_page_open_in(ui_layout_page_t *page, const char *name, const char *source,
                               const ui_layout_resolver_t *resolver, lv_obj_t *parent,
                               const char *fragment)
{
    char path[1024];
    char err[224];
    const char *backend;
    const ui_layout_resolver_t *active_resolver;
    ui_layout_t *layout;
    ui_layout_stats_t stats;

    if (page == NULL || !layout_page_valid_name(name) || !layout_page_valid_name(source)) {
        return -1;
    }
    if (strlen(name) >= sizeof(page->name)) {
        return -1;
    }
    if (page->root != NULL && lv_obj_is_valid(page->root)) {
        if (strcmp(page->name, name) == 0) {
            return 0;
        }
        ui_layout_page_close(page);
    }
    if (page->layout != NULL) {
        ui_layout_page_close(page);
    }

    backend = ui_layout_page_backend(name);
    if (backend == NULL) {
        (void)fprintf(stderr, "[layout] %s disabled by backend config\n", name);
        return -1;
    }

    active_resolver = resolver != NULL ? resolver : ui_layout_page_default_resolver();
    layout_page_path(source, backend, path, sizeof(path));
    err[0] = '\0';
    if (strcmp(backend, "uib") == 0) {
        layout = ui_layout_load_uib_file(path, active_resolver, err, sizeof(err));
    } else {
        layout = ui_layout_load_json_file(path, active_resolver, err, sizeof(err));
    }
    if (layout == NULL) {
        (void)fprintf(stderr, "[layout] %s load failed: %s: %s\n", name, path, err);
        return -1;
    }

    page->root = fragment != NULL ? ui_layout_instantiate_fragment_in(layout, fragment, parent)
                                  : ui_layout_instantiate_in(layout, parent);
    ui_layout_apply_theme(layout, s_theme_provider != NULL ? s_theme_provider(s_theme_user)
                                                           : UI_LAYOUT_THEME_DAY);
    if (page->root == NULL) {
        (void)fprintf(stderr, "[layout] %s instantiate failed: %s\n", name,
                      ui_layout_error(layout));
        ui_layout_destroy(layout);
        return -1;
    }

    page->layout = layout;
    (void)snprintf(page->name, sizeof(page->name), "%s", name);
    (void)snprintf(page->backend, sizeof(page->backend), "%s", backend);
    if (layout_page_active_add(page) != 0) {
        (void)fprintf(stderr, "[layout] %s is already active\n", name);
        ui_layout_page_close(page);
        return -1;
    }
    layout_page_attach_actions(page);
    ui_layout_get_stats(layout, &stats);
    (void)fprintf(stderr, "[layout] %s ready: backend=%s nodes=%u\n", page->name, page->backend,
                  (unsigned)stats.node_count);
    return 0;
}

lv_obj_t *ui_layout_page_create_fragment_in(ui_layout_page_t *page, const char *source,
                                            const char *bind_key, const char *instance,
                                            lv_obj_t *parent)
{
    if (bind_key == NULL || parent == NULL || !lv_obj_is_valid(parent) ||
        layout_page_open_in(page, instance, source, NULL, parent, bind_key) != 0)
        return NULL;
    return page->root;
}

int ui_layout_page_open_with(ui_layout_page_t *page, const char *name,
                             const ui_layout_resolver_t *resolver)
{
    return layout_page_open_in(page, name, name, resolver, NULL, NULL);
}

lv_obj_t *ui_layout_page_create_in(ui_layout_page_t *page, const char *name, lv_obj_t *parent)
{
    if (parent == NULL || !lv_obj_is_valid(parent) ||
        layout_page_open_in(page, name, name, NULL, parent, NULL) != 0) {
        return NULL;
    }
    return page->root;
}

int ui_layout_page_open(ui_layout_page_t *page, const char *name)
{
    return ui_layout_page_open_with(page, name, NULL);
}

lv_obj_t *ui_layout_page_create(ui_layout_page_t *page, const char *name)
{
    if (ui_layout_page_open(page, name) != 0) {
        return NULL;
    }
    return page->root;
}

void ui_layout_page_close(ui_layout_page_t *page)
{
    if (page == NULL) {
        return;
    }
    layout_tap_state_clear(page);
    layout_page_active_remove(page);
    if (page->layout != NULL) {
        ui_layout_reset_instantiate(page->layout);
        ui_layout_destroy(page->layout);
    }
    page->layout = NULL;
    page->root = NULL;
    page->name[0] = '\0';
    page->backend[0] = '\0';
}

ui_layout_t *ui_layout_page_model(const ui_layout_page_t *page)
{
    return page != NULL ? page->layout : NULL;
}

lv_obj_t *ui_layout_page_root(const ui_layout_page_t *page)
{
    return page != NULL ? page->root : NULL;
}

int ui_layout_page_action_register(const char *page_name, const char *action,
                                   ui_layout_action_handler_t handler, void *user)
{
    layout_action_entry_t *entry;
    size_t i;

    if (!layout_page_valid_name(page_name) || action == NULL || action[0] == '\0' ||
        strlen(action) >= UI_LAYOUT_ACTION_NAME_MAX || handler == NULL ||
        strlen(page_name) >= sizeof(s_actions[0].page)) {
        return -1;
    }
    entry = layout_action_find(page_name, action);
    if (entry == NULL) {
        for (i = 0u; i < UI_LAYOUT_ACTION_REGISTRY_MAX; i++) {
            if (s_actions[i].handler == NULL) {
                entry = &s_actions[i];
                break;
            }
        }
    }
    if (entry == NULL) {
        return -1;
    }
    (void)snprintf(entry->page, sizeof(entry->page), "%s", page_name);
    (void)snprintf(entry->action, sizeof(entry->action), "%s", action);
    entry->handler = handler;
    entry->user = user;
    return 0;
}

int ui_layout_page_action_unregister(const char *page_name, const char *action)
{
    layout_action_entry_t *entry;

    if (!layout_page_valid_name(page_name) || action == NULL || action[0] == '\0') {
        return -1;
    }
    entry = layout_action_find(page_name, action);
    if (entry == NULL) {
        return -1;
    }
    memset(entry, 0, sizeof(*entry));
    return 0;
}

lv_obj_t *ui_layout_page_bind_widget(const char *page_name, const char *bind_key)
{
    ui_layout_page_t *page;

    if (!layout_page_valid_name(page_name) || bind_key == NULL || bind_key[0] == '\0') {
        return NULL;
    }
    page = layout_page_active_find(page_name);
    if (page == NULL || page->layout == NULL) {
        return NULL;
    }
    return ui_layout_bind_widget(page->layout, bind_key);
}

lv_obj_t *ui_layout_page_bind_list_item_label(const char *page_name, const char *bind_key)
{
    ui_layout_page_t *page;

    if (!layout_page_valid_name(page_name) || bind_key == NULL || bind_key[0] == '\0') {
        return NULL;
    }
    page = layout_page_active_find(page_name);
    if (page == NULL || page->layout == NULL) {
        return NULL;
    }
    return ui_layout_bind_list_item_label(page->layout, bind_key);
}

bool ui_layout_page_list_item_set_selected(const char *page_name, const char *bind_key,
                                           bool selected)
{
    ui_layout_page_t *page;

    if (!layout_page_valid_name(page_name) || bind_key == NULL || bind_key[0] == '\0') {
        return false;
    }
    page = layout_page_active_find(page_name);
    if (page == NULL || page->layout == NULL) {
        return false;
    }
    return ui_layout_list_item_set_selected(page->layout, bind_key, selected);
}

const ui_layout_node_t *ui_layout_page_bind_node(const char *page_name, const char *bind_key)
{
    ui_layout_page_t *page;

    if (!layout_page_valid_name(page_name) || bind_key == NULL || bind_key[0] == '\0') {
        return NULL;
    }
    page = layout_page_active_find(page_name);
    if (page == NULL || page->layout == NULL) {
        return NULL;
    }
    return ui_layout_bind_node(page->layout, bind_key);
}
