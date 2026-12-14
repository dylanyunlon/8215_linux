#ifndef UI_LAYOUT_DVR_H
#define UI_LAYOUT_DVR_H
#include "ui_layout_module.h"
#include "ui_layout.h"
/*
 * DVR 页面模块由 UI 线程打开/关闭，视频焦点和底层设备由既有服务路径管理。
 */
extern const ui_layout_page_module_t ui_layout_dvr_module;
lv_obj_t *ui_layout_dvr_widget(const char *member, ui_layout_type_t type);
void ui_layout_dvr_stop(void);
#endif
