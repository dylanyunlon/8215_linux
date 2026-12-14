#ifndef UI_LAYOUT_STATUSBAR_H
#define UI_LAYOUT_STATUSBAR_H

#include "lvgl/lvgl.h"

typedef enum {
    UI_LAYOUT_STATUSBAR_CENTER_READY = 0,
    UI_LAYOUT_STATUSBAR_CENTER_SPEED
} ui_layout_statusbar_center_t;

/*
 * 以下接口在 UI 线程调用。中间 READY/速度互斥，独立于收音或媒体页面。
 */
void ui_layout_statusbar_set_center(ui_layout_statusbar_center_t center);
/** UI 线程调用；测试车辆灯位，结束后立即重放状态栏缓存。 */
void ui_layout_statusbar_set_selfcheck(bool active);
int ui_layout_statusbar_init(lv_obj_t *parent);
void ui_layout_statusbar_deinit(void);
void ui_layout_statusbar_set_visible(bool visible);
bool ui_layout_statusbar_is_visible(void);
/*
 * 迁移状态栏根对象到指定父层；拒绝 NULL、自身和自身后代，成功 0，失败 -1。
 * 父层销毁前需先迁出或 deinit；移到前景只改变同一父层内的顺序。
 */
int ui_layout_statusbar_set_parent(lv_obj_t *parent);
void ui_layout_statusbar_move_foreground(void);
/*
 * name 使用 statusbar 的语义绑定后缀；不存在的节点不处理。
 * charging 与 low_battery 互斥，后续周期刷新仍可能依据服务状态更新可见性。
 */
void ui_layout_statusbar_set_icon_visible(const char *name, bool visible);
int32_t ui_layout_statusbar_height(void);

#endif
