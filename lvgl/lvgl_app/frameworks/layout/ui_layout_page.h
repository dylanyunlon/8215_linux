/**
 * @file ui_layout_page.h
 * @brief Generic loader and lifecycle for declarative LVGL pages.
 */

#ifndef UI_LAYOUT_PAGE_H
#define UI_LAYOUT_PAGE_H

#include "ui_layout.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** UI 线程调用的资源根路径提供器；返回的字符串应覆盖本次加载使用期，user 由宿主持有。 */
typedef const char *(*ui_layout_asset_root_provider_t)(void *user);
/** UI 线程读取当前主题；user 由宿主持有，不由 runtime 释放。 */
typedef ui_layout_theme_t (*ui_layout_theme_provider_t)(void *user);

/*
 * page 由调用方持有并零初始化，open/close、注册和绑定查询须由 UI 线程串行执行。
 * root 和 layout 由 page 管理；close 后此前取得的 widget/node 指针均失效。
 */
typedef struct {
    ui_layout_t *layout; /**< 页面持有的布局模型；close 时销毁。 */
    lv_obj_t *root;      /**< 实例化根对象；close 后失效。 */
    char name[32];       /**< 活动页面注册名，用于语义绑定与 action 路由。 */
    char backend[8];     /**< 本次实际使用的加载后端名称。 */
} ui_layout_page_t;

/*
 * Page backend selection from HCN_LAYOUT_BACKEND:
 *   unset/empty/uib/UIB -> UIB, other -> JSON.
 * Selection is explicit; a missing file does not trigger JSON/C fallback.
 */
const char *ui_layout_page_backend(const char *name);

/* 保存 resolver 借用指针；调用方须保证其在注册使用期间有效，NULL 清除默认值。 */
void ui_layout_page_set_default_resolver(const ui_layout_resolver_t *resolver);
/** 返回注册的 resolver 借用指针；未注册时为 NULL。 */
const ui_layout_resolver_t *ui_layout_page_default_resolver(void);

/* Optional runtime asset root; layout files are loaded from <root>/layout/. */
void ui_layout_page_set_asset_root_provider(ui_layout_asset_root_provider_t provider, void *user);

/* Theme provider used when a page is opened and when pages are refreshed. */
void ui_layout_page_set_theme_provider(ui_layout_theme_provider_t provider, void *user);
/** 在 UI 线程将主题应用到全部活动布局页面。 */
void ui_layout_page_apply_theme_all(ui_layout_theme_t theme);
/** 在 UI 线程重新解析全部活动页面的字符串引用。 */
void ui_layout_page_refresh_text_all(void);

/*
 * Loads <name>.json or <name>.uib from <assets>/layout and instantiates it.
 * HCN_LAYOUT_FILE_<NAME> overrides the path; HCN_LAYOUT_FILE is the fallback.
 * Returns 0 on success, -1 on failure.
 */
int ui_layout_page_open(ui_layout_page_t *page, const char *name);
/** 显式指定 resolver 打开页面；传 NULL 使用默认 resolver。成功 0，失败 -1。 */
int ui_layout_page_open_with(ui_layout_page_t *page, const char *name,
                             const ui_layout_resolver_t *resolver);

/* Open and return the root object, or NULL on failure. */
lv_obj_t *ui_layout_page_create(ui_layout_page_t *page, const char *name);
/** 在有效 parent 下创建页面；成功返回根对象，失败 NULL，由 page_close 统一释放。 */
lv_obj_t *ui_layout_page_create_in(ui_layout_page_t *page, const char *name, lv_obj_t *parent);

/** 从 source 布局取 bind_key 子树并创建于 parent；instance 是活动实例名。返回根对象或 NULL。 */
lv_obj_t *ui_layout_page_create_fragment_in(ui_layout_page_t *page, const char *source,
                                            const char *bind_key, const char *instance,
                                            lv_obj_t *parent);

/* Delete the page screen and release the layout model. */
void ui_layout_page_close(ui_layout_page_t *page);

/** 借用页面模型，不移交所有权；页面关闭后不可再使用。 */
ui_layout_t *ui_layout_page_model(const ui_layout_page_t *page);
/** 借用页面根对象，不移交所有权；页面关闭后不可再使用。 */
lv_obj_t *ui_layout_page_root(const ui_layout_page_t *page);

/* Semantic binding lookup in the active layout page. */
/** 按活动页面名和语义 bind 查询控件；不存在返回 NULL，结果受页面生命周期约束。 */
lv_obj_t *ui_layout_page_bind_widget(const char *page_name, const char *bind_key);
/** 查询语义 bind 对应的只读节点；不存在返回 NULL，页面关闭后指针失效。 */
const ui_layout_node_t *ui_layout_page_bind_node(const char *page_name, const char *bind_key);
/** 借用列表项内部文字对象；绑定不存在或类型不符时返回 NULL。 */
lv_obj_t *ui_layout_page_bind_list_item_label(const char *page_name, const char *bind_key);
/** 更新列表项选中样式；绑定无效返回 false，成功返回 true。 */
bool ui_layout_page_list_item_set_selected(const char *page_name, const char *bind_key,
                                           bool selected);

/*
 * Declarative actions. A handler is registered once for a page/action
 * pair. When a page is instantiated, the runtime attaches the events declared
 * by the node and dispatches them by name with the LVGL event code.
 */
typedef void (*ui_layout_action_handler_t)(void *user, const char *page_name, const char *action,
                                           lv_event_code_t event, lv_obj_t *widget);

/*
 * 以 page/action 名注册处理器；名称复制到注册表，user 指针不复制其指向对象。
 * user 必须在注销前有效；handler 在 LVGL 事件上下文执行，0 成功，-1 参数或容量失败。
 */
int ui_layout_page_action_register(const char *page_name, const char *action,
                                   ui_layout_action_handler_t handler, void *user);
/** 注销 page/action 对应处理器；成功 0，参数无效或未注册返回 -1。 */
int ui_layout_page_action_unregister(const char *page_name, const char *action);

#define UI_LAYOUT_BIND_VALID(page_name, var, bind_key, ...)                                        \
    lv_obj_t *var = ui_layout_page_bind_widget((page_name), (bind_key));                           \
    do {                                                                                           \
        if (var == NULL) {                                                                         \
            LV_LOG_ERROR("layout bind not found: %s", (bind_key) != NULL ? (bind_key) : "(null)"); \
            return __VA_ARGS__;                                                                    \
        }                                                                                          \
    } while (0);

#ifdef __cplusplus
}
#endif

#endif /* UI_LAYOUT_PAGE_H */
