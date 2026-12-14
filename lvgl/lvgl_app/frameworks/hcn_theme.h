/**
 * @file hcn_theme.h
 * @brief Application theme mode and transition controls.
 */
#ifndef HCN_THEME_H
#define HCN_THEME_H

#include "ui_layout.h"
#include "vehicle_services.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HCN_THEME_MODE_DAY VS_THEME_MODE_DAY
#define HCN_THEME_MODE_NIGHT VS_THEME_MODE_NIGHT
#define HCN_THEME_MODE_AUTO VS_THEME_MODE_AUTO

/*
 * 主题接口在 LVGL/UI 线程执行；初始化注册页面主题 provider 和来源事件，无轮询定时器。
 */
int hcn_theme_init(void);
void hcn_theme_deinit(void);
/*
 * 返回当前已应用到布局的主题，不表示溶解动画已经完成；完成状态查询 is_transitioning。
 */
ui_layout_theme_t hcn_theme_current(void);
uint8_t hcn_theme_mode(void);
bool hcn_theme_is_transitioning(void);
/*
 * mode 取 DAY/NIGHT/AUTO，非法值返回 -1；合法值返回 0，不表示持久化已经成功。
 * 普通入口立即应用主题；animated 入口在动画期间先记录模式，由动画结束回调处理缓存的最新目标。
 */
int hcn_theme_set_mode(uint8_t mode);
int hcn_theme_set_mode_animated(uint8_t mode);

/** 主题实际应用后的通知；与动画完成不同，UI 线程执行，context 为借用指针。
 *  注册不补发当前值，调用方先订阅再读取 current；最多 8 项，成功返回正句柄，
 *  失败 -1。可在回调注销，禁止回调启动另一轮主题切换或销毁主题服务。 */
typedef void (*hcn_theme_changed_cb_t)(ui_layout_theme_t theme, void *context);
int hcn_theme_subscribe(hcn_theme_changed_cb_t callback, void *context);
/** UI 线程注销正句柄；不存在时不处理，返回后不再访问该 context。 */
void hcn_theme_unsubscribe(int subscription);

#ifdef __cplusplus
}
#endif

#endif
