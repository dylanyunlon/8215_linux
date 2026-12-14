#ifndef UI_LAYOUT_LAUNCHER_H
#define UI_LAYOUT_LAUNCHER_H

#include "ui_layout_module.h"
#include <stdbool.h>

/*
 * UI 线程调用。src 为必需的常态/黑夜资源，day_src 为空时复用 src。
 * 两个字符串由 runtime 复制；0 表示已更新，-1 表示节点、资源或分配失败。
 */
int ui_layout_launcher_set_background(const char *src, const char *day_src);

/*
 * 简易导航更新入口；SDK 线程应先交接数据到 UI 线程，再修改节点显示。
 */
void ui_layout_launcher_update_navigation(const char *arrow, const char *distance, const char *road,
                                          bool visible);
void ui_layout_launcher_set_projection_connected(bool connected);
void ui_layout_launcher_set_status(const char *name, bool visible);

/** UI 线程启动扫表。finished 接收完成状态，页面关闭取消时传 false。 */
void ui_layout_launcher_start_selfcheck(void (*finished)(bool completed));

extern const ui_layout_page_module_t ui_layout_launcher_module;

#endif
