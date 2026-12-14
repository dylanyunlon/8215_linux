#ifndef HCN_PAGER_H
#define HCN_PAGER_H

#include "lvgl.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * UI 线程创建分页对象，默认横向；可见的直接子对象各作为一页，隐藏子对象不计入页数。
 * 删除 LVGL 对象时自动释放分页上下文，调用方不单独 free。
 */
lv_obj_t *pager_create(lv_obj_t *parent);
/** 设置分页方向；vertical=true 为纵向，否则横向，UI 线程调用。 */
void pager_set_vertical(lv_obj_t *obj, bool vertical);
/** 子页面或可见性变化后重新计算布局和滚动定位。 */
void pager_refresh(lv_obj_t *obj);
/** 返回可见子页面数量；无子页面时为 0。 */
uint32_t pager_get_page_count(lv_obj_t *obj);
/** 返回当前零基页号；未登记的对象返回 0。 */
uint32_t pager_get_page(lv_obj_t *obj);
/*
 * page 为可见页面中的零基页号；返回是否接受此次切页，animated 控制滚动动画。
 */
bool pager_set_page(lv_obj_t *obj, uint32_t page, bool animated);

#ifdef __cplusplus
}
#endif
#endif
