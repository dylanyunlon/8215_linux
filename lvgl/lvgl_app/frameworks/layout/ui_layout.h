/**
 * @file ui_layout.h
 * @brief Declarative LVGL layout model shared by JSON and UIB backends.
 */

#ifndef UI_LAYOUT_H
#define UI_LAYOUT_H

#include "lvgl.h"

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

#define UI_LAYOUT_MAX_NODES 128u
#define UI_LAYOUT_MAX_STRING_POOL 32768u
#define UI_LAYOUT_MAX_DEPTH 8u
#define UI_LAYOUT_SCHEMA_NAME "uib-layout"
#define UI_LAYOUT_SCHEMA_VERSION 1u
#define UI_LAYOUT_UIB_VERSION 13u
#define UI_LAYOUT_UIB_VERSION_MIN 1u
#define UI_LAYOUT_UIB_HEADER_SIZE 32u
#define UI_LAYOUT_UIB_NODE_SIZE 148u
#define UI_LAYOUT_UIB_NODE_SIZE_V12 128u
#define UI_LAYOUT_UIB_NODE_SIZE_V10 116u
#define UI_LAYOUT_UIB_NODE_SIZE_V8 108u
#define UI_LAYOUT_UIB_NODE_SIZE_V7 104u
#define UI_LAYOUT_UIB_ACTION_SIZE 8u
#define UI_LAYOUT_UIB_THEME_SIZE 40u
#define UI_LAYOUT_UIB_THEME_SIZE_V4 32u
#define UI_LAYOUT_UIB_BUTTON_STATE_SIZE 8u
#define UI_LAYOUT_UIB_THEME_STATE_SIZE 8u
#define UI_LAYOUT_FILE_MAX 1048576u
#define UI_LAYOUT_ACTION_NAME_MAX 64u
#define UI_LAYOUT_MAX_EVENT_ACTIONS 128u
#define UI_LAYOUT_MAX_THEME_OVERRIDES 192u

typedef enum {
    UI_LAYOUT_TYPE_NONE = 0,
    UI_LAYOUT_TYPE_SCREEN = 1,
    UI_LAYOUT_TYPE_CONTAINER = 2,
    UI_LAYOUT_TYPE_LABEL = 3,
    UI_LAYOUT_TYPE_IMAGE = 4,
    UI_LAYOUT_TYPE_BAR = 5,
    UI_LAYOUT_TYPE_BUTTON = 6,
    UI_LAYOUT_TYPE_LIST = 7,
    UI_LAYOUT_TYPE_LIST_ITEM = 8,
    UI_LAYOUT_TYPE_PAGER = 9,
    UI_LAYOUT_TYPE_SLIDER = 10,
    UI_LAYOUT_TYPE_SCROLL_VIEW = 11
} ui_layout_type_t;

typedef enum {
    UI_LAYOUT_BUTTON_STATE_RELEASED = 0,
    UI_LAYOUT_BUTTON_STATE_PRESSED = 1,
    UI_LAYOUT_BUTTON_STATE_FOCUSED = 2,
    UI_LAYOUT_BUTTON_STATE_DISABLED = 3,
    UI_LAYOUT_BUTTON_STATE_COUNT = 4
} ui_layout_button_state_t;

typedef enum {
    UI_LAYOUT_TEXT_VERTICAL_TOP = 0,
    UI_LAYOUT_TEXT_VERTICAL_CENTER = 1,
    UI_LAYOUT_TEXT_VERTICAL_BOTTOM = 2
} ui_layout_text_vertical_align_t;

#define UI_LAYOUT_PROP_BG_COLOR (1u << 0)
#define UI_LAYOUT_PROP_TEXT_COLOR (1u << 1)
#define UI_LAYOUT_PROP_BORDER_COLOR (1u << 2)
#define UI_LAYOUT_PROP_INDICATOR_COLOR (1u << 3)
#define UI_LAYOUT_PROP_RADIUS (1u << 4)
#define UI_LAYOUT_PROP_BORDER_WIDTH (1u << 5)
#define UI_LAYOUT_PROP_BORDER_OPA (1u << 6)
#define UI_LAYOUT_PROP_BORDER_SIDE (1u << 7)
#define UI_LAYOUT_PROP_BG_OPA (1u << 8)
#define UI_LAYOUT_PROP_TEXT_OPA (1u << 9)
#define UI_LAYOUT_PROP_TEXT_ALIGN (1u << 10)
#define UI_LAYOUT_PROP_PAD_LEFT (1u << 11)
#define UI_LAYOUT_PROP_PAD_TOP (1u << 12)
#define UI_LAYOUT_PROP_PAD_RIGHT (1u << 13)
#define UI_LAYOUT_PROP_PAD_BOTTOM (1u << 14)
#define UI_LAYOUT_PROP_PIVOT (1u << 15)
#define UI_LAYOUT_PROP_OFFSET_X (1u << 16)
#define UI_LAYOUT_PROP_OFFSET_Y (1u << 17)
#define UI_LAYOUT_PROP_ROTATION (1u << 18)
#define UI_LAYOUT_PROP_BAR_RANGE (1u << 19)
#define UI_LAYOUT_PROP_BAR_VALUE (1u << 20)
#define UI_LAYOUT_PROP_X (1u << 21)
#define UI_LAYOUT_PROP_Y (1u << 22)
#define UI_LAYOUT_PROP_W (1u << 23)
#define UI_LAYOUT_PROP_H (1u << 24)
#define UI_LAYOUT_PROP_HIDDEN (1u << 25)
#define UI_LAYOUT_PROP_CLICKABLE (1u << 26)
#define UI_LAYOUT_PROP_SCROLLABLE (1u << 27)
#define UI_LAYOUT_PROP_RESET_STYLE (1u << 28)
#define UI_LAYOUT_PROP_TEXT_VERTICAL_ALIGN (1u << 29)
#define UI_LAYOUT_PROP_SELECTED_TEXT_COLOR (1u << 30)
#define UI_LAYOUT_PROP_IDLE_TEXT_COLOR (1u << 31)

/* Optional slider appearance; absent bits preserve the LVGL theme defaults. */
#define UI_LAYOUT_CONTROL_KNOB_COLOR (1u << 0)
#define UI_LAYOUT_CONTROL_KNOB_OPA (1u << 1)
#define UI_LAYOUT_CONTROL_KNOB_BORDER_COLOR (1u << 2)
#define UI_LAYOUT_CONTROL_KNOB_BORDER_WIDTH (1u << 3)
#define UI_LAYOUT_CONTROL_KNOB_RADIUS (1u << 4)
#define UI_LAYOUT_CONTROL_KNOB_PAD (1u << 5)
#define UI_LAYOUT_CONTROL_EXT_CLICK_AREA (1u << 6)

typedef enum {
    UI_LAYOUT_THEME_DAY = 0,
    UI_LAYOUT_THEME_NIGHT = 1,
    UI_LAYOUT_THEME_COUNT = 2
} ui_layout_theme_t;

#define UI_LAYOUT_THEME_BG_COLOR (1u << 0)
#define UI_LAYOUT_THEME_TEXT_COLOR (1u << 1)
#define UI_LAYOUT_THEME_BORDER_COLOR (1u << 2)
#define UI_LAYOUT_THEME_INDICATOR_COLOR (1u << 3)
#define UI_LAYOUT_THEME_BG_OPA (1u << 4)
#define UI_LAYOUT_THEME_TEXT_OPA (1u << 5)
#define UI_LAYOUT_THEME_SRC (1u << 6)
#define UI_LAYOUT_THEME_STATE_IMAGES (1u << 7)
#define UI_LAYOUT_THEME_SELECTED_TEXT_COLOR (1u << 8)
#define UI_LAYOUT_THEME_IDLE_TEXT_COLOR (1u << 9)

#define UI_LAYOUT_EVENT_CLICKED (1u << 0)
#define UI_LAYOUT_EVENT_PRESSED (1u << 1)
#define UI_LAYOUT_EVENT_RELEASED (1u << 2)
#define UI_LAYOUT_EVENT_SHORT_CLICKED (1u << 3)
#define UI_LAYOUT_EVENT_LONG_PRESSED (1u << 4)
#define UI_LAYOUT_EVENT_LONG_PRESSED_REPEAT (1u << 5)
#define UI_LAYOUT_EVENT_PRESS_LOST (1u << 6)
#define UI_LAYOUT_EVENT_VALUE_CHANGED (1u << 7)
#define UI_LAYOUT_EVENT_FOCUSED (1u << 8)
#define UI_LAYOUT_EVENT_DEFOCUSED (1u << 9)
#define UI_LAYOUT_EVENT_READY (1u << 10)
#define UI_LAYOUT_EVENT_CANCEL (1u << 11)
#define UI_LAYOUT_EVENT_SCROLL_BEGIN (1u << 12)
#define UI_LAYOUT_EVENT_SCROLL_END (1u << 13)
#define UI_LAYOUT_EVENT_SCROLL (1u << 14)
#define UI_LAYOUT_EVENT_DOUBLE_CLICKED (1u << 15)
#define UI_LAYOUT_EVENT_DEFAULT UI_LAYOUT_EVENT_CLICKED

/** 单个主题的稀疏覆盖；字符串由布局模型管理，不单独释放。 */
typedef struct {
    uint32_t props;               /**< 显式属性位掩码；未置位的属性使用默认值。 */
    uint32_t bg_color;            /**< 背景 RGB 颜色。 */
    uint32_t text_color;          /**< 文字 RGB 颜色。 */
    uint32_t border_color;        /**< 边框 RGB 颜色。 */
    uint32_t indicator_color;     /**< 指示部分 RGB 颜色。 */
    uint32_t selected_text_color; /**< 列表选中项文字 RGB 颜色。 */
    uint32_t idle_text_color;     /**< 列表未选中项文字 RGB 颜色。 */
    const char *src;              /**< 布局持有的图片资源引用。 */
    const char *state_images[UI_LAYOUT_BUTTON_STATE_COUNT]; /**< 按按钮状态索引的图片资源引用。 */
    uint8_t bg_opa;                                         /**< 背景透明度，0 透明、255 不透明。 */
    uint8_t text_opa;                                       /**< 文字透明度，0 透明、255 不透明。 */
} ui_layout_theme_override_t;

/** JSON/UIB 共用的节点模型；字段顺序属于运行时数据契约，不能随意重排。 */
typedef struct {
    const char *id;               /**< 布局内节点字符串标识；内存由布局模型持有。 */
    uint16_t type;                /**< ui_layout_node_type_t 控件类型值。 */
    uint16_t parent;              /**< 父节点索引；根节点使用 0xffff。 */
    uint16_t depth;               /**< 节点在控件树中的层级。 */
    int16_t x;                    /**< 相对父对象的横坐标，像素。 */
    int16_t y;                    /**< 相对父对象的纵坐标，像素。 */
    int16_t w;                    /**< 节点宽度，像素。 */
    int16_t h;                    /**< 节点高度，像素。 */
    uint32_t props;               /**< 显式属性位掩码；未置位的属性使用默认值。 */
    uint32_t bg_color;            /**< 背景 RGB 颜色。 */
    uint32_t text_color;          /**< 文字 RGB 颜色。 */
    uint32_t border_color;        /**< 边框 RGB 颜色。 */
    uint32_t indicator_color;     /**< 指示部分 RGB 颜色。 */
    uint32_t selected_text_color; /**< 列表选中项文字 RGB 颜色。 */
    uint32_t idle_text_color;     /**< 列表未选中项文字 RGB 颜色。 */
    const char *text;             /**< 文字内容或字符串资源引用。 */
    const char *src;              /**< 布局持有的图片资源引用。 */
    const char *font;             /**< 交给字体 resolver 的字体引用。 */
    const char *bind;             /**< 业务使用的语义绑定键。 */
    const char *action;           /**< 节点默认动作名称。 */
    const char *state_images[UI_LAYOUT_BUTTON_STATE_COUNT]; /**< 按按钮状态索引的图片资源引用。 */
    uint8_t bg_opa;                                         /**< 背景透明度，0 透明、255 不透明。 */
    uint8_t text_opa;                                       /**< 文字透明度，0 透明、255 不透明。 */
    uint8_t radius;                                         /**< 圆角半径，像素。 */
    uint8_t border_width;                                   /**< 边框宽度，像素。 */
    uint8_t border_opa;                                     /**< 边框透明度，0 至 255。 */
    uint8_t border_side;                                    /**< LVGL 边框边掩码。 */
    uint8_t text_align;                                     /**< 文字水平对齐方式。 */
    uint8_t text_vertical_align;                            /**< 文字垂直对齐方式。 */
    uint8_t long_mode;                                      /**< 文字超出区域时的处理方式。 */
    uint8_t scrollbar_mode;                                 /**< 滚动条显示模式。 */
    uint8_t bar_mode;                                       /**< 进度条模式。 */
    uint8_t container_mode;                                 /**< 容器自由布局或网格布局模式。 */
    uint8_t direction;                                      /**< 分页或布局排列方向。 */
    uint16_t rows;                                          /**< 网格行数。 */
    uint16_t columns;                                       /**< 网格列数。 */
    uint16_t row_gap;                                       /**< 网格行间距，像素。 */
    uint16_t column_gap;                                    /**< 网格列间距，像素。 */
    int8_t clickable;                                       /**< 点击标志；-1 表示未显式配置。 */
    int8_t scrollable;                                      /**< 滚动标志；-1 表示未显式配置。 */
    uint8_t reset_style;                                    /**< 实例化时是否清除对象默认样式。 */
    uint8_t hidden;                                         /**< 初始隐藏标志。 */
    uint16_t events;                                        /**< 节点声明的事件位掩码。 */
    int16_t pad_left;                                       /**< 左侧内边距，像素。 */
    int16_t pad_top;                                        /**< 顶部内边距，像素。 */
    int16_t pad_right;                                      /**< 右侧内边距，像素。 */
    int16_t pad_bottom;                                     /**< 底部内边距，像素。 */
    int16_t pivot_x;                                        /**< 图片旋转中心横坐标，像素。 */
    int16_t pivot_y;                                        /**< 图片旋转中心纵坐标，像素。 */
    int16_t offset_x;                                       /**< 图片内容横向偏移，像素。 */
    int16_t offset_y;                                       /**< 图片内容纵向偏移，像素。 */
    int16_t rotation;                                       /**< 图片旋转角，单位 0.1 度。 */
    int16_t bar_min;                                        /**< 进度条最小值。 */
    int16_t bar_max;                                        /**< 进度条最大值。 */
    uint32_t knob_color;        /**< 滑块背景 RGB；由 control_props 标记是否配置。 */
    uint32_t knob_border_color; /**< 滑块边框 RGB。 */
    int16_t knob_radius;        /**< 滑块圆角，0..32767 像素；32767 表示圆形。 */
    uint8_t knob_opa;           /**< 滑块背景透明度，0..255。 */
    uint8_t knob_border_width;  /**< 滑块边框宽度，0..255 像素。 */
    uint8_t knob_pad;           /**< 滑块向轨道外扩展的尺寸，0..255 像素。 */
    uint8_t ext_click_area;     /**< 滑条额外触摸范围，0..64 像素。 */
    uint8_t control_props;      /**< 可选滑块样式位；0 保留主题默认，不占用通用 props。 */
    int16_t bar_value;                                      /**< 进度条初始值。 */
    ui_layout_theme_override_t
        themes[UI_LAYOUT_THEME_COUNT]; /**< 按主题索引的可选覆盖，仅应用对应属性位。 */
} ui_layout_node_t;

typedef struct ui_layout ui_layout_t;

/* Optional parent for pages without an explicit parent; NULL creates a screen.
 * Register and invoke on the UI thread. The user pointer remains host-owned. */
typedef lv_obj_t *(*ui_layout_root_parent_provider_t)(void *user);
void ui_layout_set_root_parent_provider(ui_layout_root_parent_provider_t provider, void *user);

/** 宿主资源解析回调；UI 实例化/刷新期间调用，返回字体须覆盖控件使用期。 */
typedef struct {
    void *user; /**< 宿主持有的回调上下文，不转移所有权。 */
    const char *(*resolve_text)(void *user, const char *token);
    const lv_font_t *(*resolve_font)(void *user, const char *token);
    const char *(*resolve_image)(void *user, const char *token, char *buf, size_t cap);
} ui_layout_resolver_t;

/** 布局解析器内部计量；不代表进程 RSS 或 GPU 内存。 */
typedef struct {
    uint32_t node_count;         /**< 布局模型节点总数。 */
    uint32_t input_bytes;        /**< 输入文件字节数。 */
    uint32_t ram_peak_bytes;     /**< 模型加载统计的内存峰值字节数，不含 LVGL/驱动总内存。 */
    uint32_t ram_retained_bytes; /**< 模型保留内存字节数，不含 LVGL 对象和驱动缓存。 */
    uint64_t parse_us;           /**< JSON 解析耗时，微秒。 */
    uint64_t load_us;            /**< 布局加载耗时，微秒。 */
    uint64_t instantiate_us;     /**< 控件实例化耗时，微秒。 */
} ui_layout_stats_t;

/** C、JSON、UIB 基准结果；时间单位由字段后缀指定。 */
typedef struct {
    uint32_t rounds;             /**< 基准执行轮数。 */
    uint32_t node_count;         /**< 布局模型节点总数。 */
    uint32_t json_bytes;         /**< JSON 文件字节数。 */
    uint32_t uib_bytes;          /**< UIB 文件字节数。 */
    double c_instantiate_ms;     /**< C 页面控件实例化时间，毫秒。 */
    double c_open_ms;            /**< C 页面创建总时间，毫秒。 */
    double json_parse_ms;        /**< JSON 解析时间，毫秒。 */
    double uib_load_ms;          /**< UIB 加载时间，毫秒。 */
    double json_instantiate_ms;  /**< JSON 模型实例化时间，毫秒。 */
    double uib_instantiate_ms;   /**< UIB 模型实例化时间，毫秒。 */
    double json_open_ms;         /**< JSON 页面加载与实例化总时间，毫秒。 */
    double uib_open_ms;          /**< UIB 页面加载与实例化总时间，毫秒。 */
    double numeric_lookup_ns;    /**< 按数值索引查找耗时，纳秒。 */
    double string_lookup_ns;     /**< 按字符串查找耗时，纳秒。 */
    uint32_t json_peak_bytes;    /**< JSON 模型加载统计内存峰值，字节。 */
    uint32_t uib_peak_bytes;     /**< UIB 模型加载统计内存峰值，字节。 */
    uint32_t ram_retained_bytes; /**< 模型保留内存字节数，不含 LVGL 对象和驱动缓存。 */
} ui_layout_bench_result_t;

/** 读取并解析 JSON 文件；成功返回调用方负责 destroy 的模型，失败 NULL，err/err_cap 接收错误说明。 */
ui_layout_t *ui_layout_load_json_file(const char *path, const ui_layout_resolver_t *resolver,
                                      char *err, size_t err_cap);
/** 读取并校验 UIB 文件；成功返回调用方负责 destroy 的模型，失败 NULL，err/err_cap 接收错误说明。 */
ui_layout_t *ui_layout_load_uib_file(const char *path, const ui_layout_resolver_t *resolver,
                                     char *err, size_t err_cap);
/*
 * 释放布局模型，不负责删除已经实例化的 LVGL 对象。
 * 应先 reset_instantiate 或由 page_close 删除对象，再销毁模型，避免事件持有失效 node 指针。
 */
void ui_layout_destroy(ui_layout_t *layout);

/** 借用模型最近错误字符串；不可修改或释放。 */
const char *ui_layout_error(const ui_layout_t *layout);
/** 按零基索引借用只读节点；越界或模型无效返回 NULL。 */
const ui_layout_node_t *ui_layout_node_at(const ui_layout_t *layout, uint32_t index);
/** 按节点 id 借用只读节点；找不到返回 NULL。 */
const ui_layout_node_t *ui_layout_find(const ui_layout_t *layout, const char *id);

/* Resolve a node by its semantic bind key declared in the layout. */
const ui_layout_node_t *ui_layout_bind_node(const ui_layout_t *layout, const char *bind_key);
/** 按语义 bind 借用实例化对象；不存在或尚未实例化返回 NULL。 */
lv_obj_t *ui_layout_bind_widget(const ui_layout_t *layout, const char *bind_key);
/** 按语义 bind 更新文字；成功 0，绑定或控件无效返回 -1。 */
int ui_layout_set_label_text(ui_layout_t *layout, const char *bind_key, const char *text);
/*
 * image 是借用的 LVGL 图片源，不复制像素；调用方须保证绘制与缓存使用期间内存有效。
 * 传 NULL 恢复布局当前主题的资源；0 成功，-1 表示绑定类型或 widget 无效。
 */
int ui_layout_set_image_data(ui_layout_t *layout, const char *bind_key, const void *image);
/*
 * 在 UI 线程复制常态/黑夜与白天资源字符串；day_src 为空时复用 src。
 * 与上次成功设置的资源相同时直接返回，不分配内存或触发重绘；主题由 apply_theme 更新。
 * 成功返回 0，资源解析、绑定或内存分配失败返回 -1，不会接管调用方字符串。
 */
int ui_layout_set_image_sources(ui_layout_t *layout, const char *bind_key, const char *src,
                                const char *day_src);
/** 借用按钮内部文字对象；绑定不存在或类型不符返回 NULL。 */
lv_obj_t *ui_layout_bind_button_label(const ui_layout_t *layout, const char *bind_key);

/* List item helpers: the item widget is the bound widget, the label carries text. */
/** 借用列表项内部文字对象；绑定不存在或类型不符返回 NULL。 */
lv_obj_t *ui_layout_bind_list_item_label(const ui_layout_t *layout, const char *bind_key);
/** 更新列表项选中样式；成功 true，无效绑定 false。 */
bool ui_layout_list_item_set_selected(ui_layout_t *layout, const char *bind_key, bool selected);

/** 在默认父对象下实例化模型；成功返回根对象，失败 NULL；UI 线程调用。 */
lv_obj_t *ui_layout_instantiate(ui_layout_t *layout);
/** 在 parent 下实例化模型；返回根对象或 NULL；对象由 reset_instantiate 清理。 */
lv_obj_t *ui_layout_instantiate_in(ui_layout_t *layout, lv_obj_t *parent);
/** 在 parent 下仅实例化 bind_key 子树；返回子树根对象或 NULL。 */
lv_obj_t *ui_layout_instantiate_fragment_in(ui_layout_t *layout, const char *bind_key,
                                            lv_obj_t *parent);
/** 读取模型当前主题值。 */
ui_layout_theme_t ui_layout_get_theme(const ui_layout_t *layout);
/** 在 UI 线程应用主题覆盖并更新已实例化对象。 */
void ui_layout_apply_theme(ui_layout_t *layout, ui_layout_theme_t theme);
/** 在 UI 线程重新解析文字引用并更新对象。 */
void ui_layout_refresh_text(ui_layout_t *layout);
/** 将模型当前计量复制到 out；调用方持有输出结构体。 */
void ui_layout_get_stats(const ui_layout_t *layout, ui_layout_stats_t *out);
/*
 * 删除已实例化对象并清空 widget 映射，保留布局模型供后续重建。
 * 由 UI 线程调用，之前取出的 widget 指针随后失效。
 */
void ui_layout_reset_instantiate(ui_layout_t *layout);

/** 对 JSON/UIB 执行 rounds 轮加载与实例化基准；结果写入 out，错误写入 err，返回 0 或 -1。 */
int ui_layout_benchmark_files(const char *json_path, const char *uib_path,
                              const ui_layout_resolver_t *resolver, uint32_t rounds,
                              ui_layout_bench_result_t *out, char *err, size_t err_cap);
/** 将基准结果写到 report；流由调用方打开并关闭。 */
void ui_layout_benchmark_report(const ui_layout_bench_result_t *result, FILE *report);

#ifdef __cplusplus
}
#endif

#endif /* UI_LAYOUT_H */
