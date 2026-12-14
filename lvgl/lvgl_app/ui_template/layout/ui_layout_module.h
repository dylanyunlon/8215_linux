/**
 * @file ui_layout_module.h
 * @brief Page module registry for declarative LVGL pages.
 */

#ifndef UI_LAYOUT_MODULE_H
#define UI_LAYOUT_MODULE_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * 模块描述及 name 必须在注册期间有效。open/close 和页面事件均在 UI 线程执行；
 * 模块负责定时器、action 与资源生命周期，close 后不能继续回调已删除控件。
 */
typedef struct {
    const char *name;
    lv_obj_t *(*open)(void);
    void (*close)(void);
} ui_layout_page_module_t;

int ui_layout_page_modules_init(void);
void ui_layout_page_modules_deinit(void);
const ui_layout_page_module_t *ui_layout_page_module_find(const char *name);
lv_obj_t *ui_layout_page_module_open(const char *name);

#ifdef __cplusplus
}
#endif

#endif /* UI_LAYOUT_MODULE_H */
