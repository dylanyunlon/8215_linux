#ifndef HCN_DVR_VIEWMODEL_H
#define HCN_DVR_VIEWMODEL_H
#include <stdbool.h>
#include <stdint.h>
#define DVR_LIST_ROW_N 7

/* 设置项语义顺序；由 View 将这些行映射到具体控件。 */
enum {
    DVR_SET_ROW_VERSION = 0,
    DVR_SET_ROW_LOOP,
    DVR_SET_ROW_FORMAT,
    DVR_SET_ROW_ABOUT,
    DVR_SET_ROW_NUM
};

/* 子视图 */
typedef enum {
    DVR_SUB_MAIN = 0, /* 预览 + 主 dock */
    DVR_SUB_CAM_SW,   /* 摄头切换 dock（前/后/抓拍） */
    DVR_SUB_LIST_SEL, /* 待机页：选前/后摄头再进列表 */
    DVR_SUB_LIST,     /* 文件列表 */
    DVR_SUB_LIST_ACT, /* 列表上选"播放/删除" */
    DVR_SUB_SETTING,  /* 设置 */
    DVR_SUB_SET_EDIT, /* 设置子项编辑（循环时长 / 格式化） */
    DVR_SUB_POPUP,    /* 确认弹窗 / 无 SD 卡提示 */
    DVR_SUB_PLAYBACK, /* 回放（全屏预览，无 dock） */
} dvr_sub_e;

/* 弹窗来源 */
typedef enum {
    DVR_POP_FILE_DEL = 0,
    DVR_POP_FORMAT,
    DVR_POP_FACTORY_RST,
    DVR_POP_NO_SD,
} dvr_pop_e;

/* 触摸点击区域；index 的含义随 area 而定 */
typedef enum {
    DVR_CLICK_DOCK = 0,  /* index 0..3：预览 / 视频回放 / 照片回放 / 设置 */
    DVR_CLICK_CAM,       /* index 0=前摄 1=后摄 2=抓拍 */
    DVR_CLICK_TAB_LEFT,  /* 待机页/列表页 左页签 */
    DVR_CLICK_TAB_RIGHT, /* 右页签 */
    DVR_CLICK_ROW,       /* index 0..6：选中该行 */
    DVR_CLICK_ROW_PLAY,  /* index 0..5：播放该行 */
    DVR_CLICK_ROW_DEL,   /* index 0..5：删除该行 */
    DVR_CLICK_SET_ROW,   /* index 0..3：设置行 */
    DVR_CLICK_SET_LOOP,  /* index 0..2：循环时长候选 */
    DVR_CLICK_SET_FMT,   /* index 0=SD格式化 1=恢复出厂 */
    DVR_CLICK_POPUP_OK,
    DVR_CLICK_POPUP_CANCEL,
    DVR_CLICK_PREVIEW, /* 回放画面：暂停/继续 */
} dvr_click_e;

/* ViewModel 的可见列表条目；数组和字符串随呈现快照存活。 */
typedef struct {
    char name[32];    /* MOVI0001.avi */
    char time[20];    /* "09-28 10:00"，保留字段 */
    uint16_t file_no; /* 固件文件号，回放/删除用 */
    bool locked;
} dvr_item_t;

typedef enum {
    DVR_ACTION_UP = 0,
    DVR_ACTION_DOWN,
    DVR_ACTION_SELECT,
} dvr_action_e;
/** UI 线程的呈现快照；字符串和数组内嵌，帧数据由 Model 管理。 */
typedef struct {
    dvr_sub_e sub;
    int dock_focus;  /**< 零起主菜单索引，0..3。 */
    int cam_focus;   /**< 0 前摄、1 后摄、2 抓拍。 */
    int tab;         /**< 0 前摄、1 后摄。 */
    int mode;        /**< 0 视频、1 照片。 */
    int set_focus;   /**< DVR_SET_ROW_* 设置项。 */
    int loop;        /**< 0..2 对应 1..3 分钟。 */
    int format;      /**< 0 格式化、1 恢复默认。 */
    int row_focus;   /**< 可见行索引，-1 表示无焦点。 */
    int row_action;  /**< 0 播放、1 删除。 */
    int count;       /**< 当前模式文件总数。 */
    int offset;      /**< 首个可见行的零起绝对列表位置。 */
    int popup_focus; /**< 0 确认、1 取消。 */
    dvr_pop_e popup;
    bool no_sd, no_signal;
    char version[32];
    dvr_item_t items[DVR_LIST_ROW_N];
} dvr_presentation_t;
/** UI 线程注册呈现通知；context 借用至 close，回调内可读取 get。 */
typedef void (*dvr_present_cb_t)(void *context);
/** UI 线程初始化状态机并订阅服务；首次呈现同步回调，后续由输入或事件触发。 */
void dvr_viewmodel_open(dvr_present_cb_t callback, void *context);
/** UI 线程解绑通知、隐藏预览后停流并释放 Model；重复关闭无操作。 */
void dvr_viewmodel_close(void);
/** UI 线程借用呈现快照，调用方不得修改或释放。 */
const dvr_presentation_t *dvr_viewmodel_get(void);
/** View 提交屏幕坐标和尺寸，单位像素；无效矩形关闭预览。 */
void dvr_viewmodel_preview_rect(int x, int y, int width, int height);
/** UI 线程提交实体键语义；无效动作不迁移状态。 */
void dvr_viewmodel_action(dvr_action_e action);
/** UI 线程提交触摸语义及零起索引，范围由 area 决定；越界输入忽略。 */
void dvr_viewmodel_click(dvr_click_e area, int index);
/** UI 线程执行内部返回；true 表示已处理，false 表示由 View 导航离开页面。 */
bool dvr_viewmodel_back(void);
/** UI 线程提交零起列表偏移，自动裁剪至有效范围并刷新可见条目。 */
void dvr_viewmodel_list_offset(int offset);
#endif
