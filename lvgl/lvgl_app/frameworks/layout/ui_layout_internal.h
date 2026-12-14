#ifndef UI_LAYOUT_INTERNAL_H
#define UI_LAYOUT_INTERNAL_H

#include "ui_layout.h"

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

/** 单个节点的声明式事件到 action 映射，action 字符串由模型持有。 */
typedef struct {
    uint16_t node_index; /**< 所属节点索引。 */
    uint16_t event_mask; /**< 待匹配事件位。 */
    const char *action;  /**< 注册分发器使用的动作名。 */
} ui_layout_event_action_t;

/** 布局模型与实例化映射；模型持有字符串池及辅助上下文，LVGL 对象须先于模型销毁。 */
struct ui_layout {
    ui_layout_node_t nodes[UI_LAYOUT_MAX_NODES]; /**< 解析后的固定容量节点表。 */
    ui_layout_event_action_t event_actions[UI_LAYOUT_MAX_EVENT_ACTIONS]; /**< 节点事件动作表。 */
    uint16_t event_action_count;                                         /**< 实际事件动作数量。 */
    lv_obj_t *widgets[UI_LAYOUT_MAX_NODES];          /**< 按节点索引保存的 LVGL 主对象。 */
    char *image_sources[UI_LAYOUT_MAX_NODES];        /**< 运行时图片路径副本，由模型释放。 */
    const void *image_data[UI_LAYOUT_MAX_NODES];     /**< 外部借用的动态图片源，不拥有像素。 */
    lv_obj_t *button_images[UI_LAYOUT_MAX_NODES];    /**< 按钮内部图片对象映射。 */
    lv_obj_t *button_labels[UI_LAYOUT_MAX_NODES];    /**< 按钮内部文字对象映射。 */
    lv_obj_t *list_item_labels[UI_LAYOUT_MAX_NODES]; /**< 列表项文字对象映射。 */
    lv_obj_t *list_item_arrows[UI_LAYOUT_MAX_NODES]; /**< 列表选中指示图对象映射。 */
    uint8_t list_item_selected[UI_LAYOUT_MAX_NODES]; /**< 各列表项的选中状态。 */
    void *button_state_ctx[UI_LAYOUT_MAX_NODES];     /**< 按钮状态回调使用的辅助上下文。 */
    uint16_t node_count;                             /**< 有效节点数量。 */
    uint16_t root_index;                             /**< 根节点索引。 */
    char *strings;                                   /**< 模型拥有的字符串池。 */
    uint32_t string_capacity;                        /**< 字符串池容量，字节。 */
    uint32_t string_used;                            /**< 字符串池已用字节数。 */
    ui_layout_resolver_t resolver;                   /**< 资源解析回调副本，user 仍归宿主持有。 */
    ui_layout_theme_t active_theme;                  /**< 当前已应用主题。 */
    ui_layout_stats_t stats;                         /**< 模型内存和时间计量。 */
    char error[224];                                 /**< 模型最近错误描述，含结尾 NUL。 */
};

/** JSON 事件名、内部位掩码和 LVGL 事件码之间的只读对应关系。 */
typedef struct {
    const char *name;     /**< JSON 使用的事件名称。 */
    uint16_t mask;        /**< 模型事件位。 */
    lv_event_code_t code; /**< LVGL 回调事件码。 */
    bool needs_clickable; /**< 安装该事件时是否需要启用点击。 */
} ui_layout_event_desc_t;

/** 返回只读事件描述表并写出项数；返回值为静态存储，不释放。 */
const ui_layout_event_desc_t *ui_layout_event_table(size_t *count);
/** 将事件名称映射为内部事件位；未知名称返回 0。 */
uint16_t ui_layout_event_mask_from_name(const char *name);
/** 将 LVGL 事件码映射为内部事件位；未支持事件返回 0。 */
uint16_t ui_layout_event_mask_from_code(lv_event_code_t code);
/** 按节点索引与事件位查找动作；返回模型内借用指针或 NULL。 */
const ui_layout_event_action_t *
ui_layout_event_action_find(const ui_layout_t *layout, uint16_t node_index, uint16_t event_mask);
/** 向模型登记节点事件动作；容量或参数无效返回 false。 */
bool ui_layout_event_action_add(ui_layout_t *layout, uint16_t node_index, uint16_t event_mask,
                                const char *action);

/** 分配并初始化空模型；分配失败返回 NULL，成功后须 destroy。 */
ui_layout_t *ui_layout_new(void);
/** 格式化保存模型错误说明，不向调用方转移缓冲区。 */
void ui_layout_set_error(ui_layout_t *layout, const char *fmt, ...);
/** 将文字复制到模型字符串池；返回池内借用指针，失败 NULL。 */
const char *ui_layout_intern(ui_layout_t *layout, const char *text);
/** 按字节偏移借用字符串池内容；非法偏移返回 NULL。 */
const char *ui_layout_string_at(const ui_layout_t *layout, uint32_t offset);
/** 校验节点树、类型与属性组合；失败返回 false 并保存模型错误。 */
bool ui_layout_validate_model(ui_layout_t *layout);
/** 返回运行时计时值，单位微秒，用于耗时差值。 */
uint64_t ui_layout_now_us(void);
/** 读取文件到新分配缓冲区；成功 0，调用方负责 free(*out_data)，失败 -1 并填写 err。 */
int ui_layout_read_file(const char *path, unsigned char **out_data, uint32_t *out_size, char *err,
                        size_t err_cap);
/** 计算输入字节的 FNV-1a 32 位校验值。 */
uint32_t ui_layout_fnv1a32(const unsigned char *data, size_t size);
/** 根据节点配置创建 LVGL 对象；UI 线程调用，失败 NULL。 */
lv_obj_t *ui_layout_apply_node(ui_layout_t *layout, uint16_t index, lv_obj_t *root_parent);

/** JSON 后端加载入口；成功交付模型所有权，失败 NULL 并填写错误缓冲区。 */
ui_layout_t *ui_layout_json_load(const char *path, const ui_layout_resolver_t *resolver, char *err,
                                 size_t err_cap);
/** UIB 后端加载入口；成功交付模型所有权，失败 NULL 并填写错误缓冲区。 */
ui_layout_t *ui_layout_uib_load(const char *path, const ui_layout_resolver_t *resolver, char *err,
                                size_t err_cap);

#endif /* UI_LAYOUT_INTERNAL_H */
