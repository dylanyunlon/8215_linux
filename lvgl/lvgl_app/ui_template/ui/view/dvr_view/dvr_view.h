#ifndef DVR_VIEW_H__
#define DVR_VIEW_H__

#include "lvgl.h"
#include <stdbool.h>
#include <stdint.h>

#include "mvvm/viewmodel/dvr_viewmodel.h"

/*
 * 配色：直接取图片像素采样值，别凭感觉调
 *   底图 dvr_bg / dvr_list_bg   #FDDBC1（米色）
 *   dock_bg                     #E9B082（浅棕）
 *   未选中按钮底色              #4DB06311（30% 棕，叠在底图上）
 *   选中按钮底色                #FFB06412（橙棕）
 *   图标深蓝 #1C2E4D；进度条前景 #0E9AFF
 */
#define DVR_COLOR_TEXT 0x573508     /* 米底上的正文 */
#define DVR_COLOR_TEXT_SEL 0xffffff /* 橙底上的白字 */
#define DVR_COLOR_NAVY 0x1c2e4d     /* 未选中导航/图标深蓝 */
#define DVR_COLOR_FOCUS 0x00ff00    /* 列表焦点行绿字 */
#define DVR_COLOR_WHITE 0xffffff
#define DVR_COLOR_DIM 0x8a6a4a

typedef dvr_item_t dvr_view_item_t;

/* ---------------- 子视图 ---------------- */
/* 切视图，并在需要时开启预览 */
void dvr_view_show_sub(dvr_sub_e sub);

/* ---------------- 焦点 ---------------- */
void dvr_view_dock_focus(int index);          /* 0..3 */
void dvr_view_cam_focus(int index);           /* 0=前 1=后 2=抓拍 */
void dvr_view_tab_focus(int right);           /* 0=左 1=右（待机页/列表页共用同一状态） */
void dvr_view_row_focus(int index);           /* 列表焦点行 0..5，<0 = 无 */
void dvr_view_row_action(int index, int del); /* LIST_ACT：index 行，del=0 播放 1 删除 */
void dvr_view_set_focus(int row);             /* 设置页焦点行 0..3 */
void dvr_view_loop_sel(int v);                /* 循环时长选中标记 0..2 */
void dvr_view_fmt_sel(int f);                 /* 格式化/恢复出厂选中标记 0/1 */

/* ---------------- 内容 ---------------- */
void dvr_view_list_position(int count, int offset);
void dvr_view_list_fill(const dvr_view_item_t *items, int n); /* n<=0 清空 */
void dvr_view_list_no_sd(bool show);
void dvr_view_tab_text(int mode); /* mode 0=视频 1=照片：页签文案跟着变 */
void dvr_view_set_version(const char *ver);
/* 语言切换后重刷本页静态文案（文字来自 hcn_get_translation） */
void dvr_view_apply_language(void);
void dvr_view_popup(dvr_pop_e src, const char *title);
void dvr_view_popup_focus(int f);

/* ---------------- 预览 ---------------- */
/* 没有像素可画时在预览区居中显示一行提示（离线 / 启动中 / 硬解直铺 overlay） */
void dvr_view_show_preview_hint(const char *text);
/* 软解路径：把一帧 RGBA8888 像素贴进画布（每行 w*4 字节） */
void dvr_view_draw_preview(const uint8_t *rgba, uint32_t w, uint32_t h);
bool dvr_view_preview_rect(int *x, int *y, int *width, int *height);

#endif /* DVR_VIEW_H__ */
