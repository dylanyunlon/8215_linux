/**
 * @file voice_cmd.c
 * @brief 在线语音指令语义表实现(module/voice) -- 静态只读表 + 查找
 *
 * 从《YTD-Y20在线语音指令清单-2026.08.31-华镇回复》"语音指令优先级"表提取，
 * 共 52 条。列: [id] [domain] [intent] [prio]。
 * prio 取源表首列 A/B/C(见 voice_cmd.h)。仅语义占位，不涉及任何功能调用。
 */
#include "voice_cmd.h"
#include <string.h>
#include <ctype.h>

/* 合法 ID 字符: 数字+字母(防误匹配任意串) */
static int id_char_ok(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9');
}

const voice_cmd_t voice_cmds[] = {
    /* ---- Navigation（导航, 手机投屏, 仪表仅显示 --> 占位）---- */
    {'A', "N01", VOICE_DOMAIN_NAV,      "导航到目的地"},
    {'A', "N02", VOICE_DOMAIN_NAV,      "开始导航"},
    {'A', "N03", VOICE_DOMAIN_NAV,      "暂停/继续/停止导航"},
    {'A', "N04", VOICE_DOMAIN_NAV,      "搜索附近POI"},
    {'A', "N05", VOICE_DOMAIN_NAV,      "查询剩余距离"},
    {'A', "N06", VOICE_DOMAIN_NAV,      "查询ETA"},
    {'A', "N07", VOICE_DOMAIN_NAV,      "查询当前位置"},

    /* ---- POI ---- */
    {'B', "P01", VOICE_DOMAIN_POI,      "搜索咖啡店/餐厅"},
    {'B', "P02", VOICE_DOMAIN_POI,      "搜索自行车店/维修店"},
    {'B', "P03", VOICE_DOMAIN_POI,      "搜索停车场"},
    {'B', "P04", VOICE_DOMAIN_POI,      "搜索厕所/酒店等"},

    /* ---- Smart AI ---- */
    {'B', "AI01", VOICE_DOMAIN_SMARTAI, "POI推荐+导航"},
    {'B', "AI02", VOICE_DOMAIN_SMARTAI, "智能路线规划"},
    {'B', "AI04", VOICE_DOMAIN_SMARTAI, "天气与骑行建议"},

    /* ---- Vehicle（车辆状态）---- */
    {'A', "V01", VOICE_DOMAIN_VEHICLE,  "查询剩余续航"},
    {'A', "V02", VOICE_DOMAIN_VEHICLE,  "判断能否到达目的地"},
    {'B', "V03", VOICE_DOMAIN_VEHICLE,  "查询故障"},
    {'A', "V04", VOICE_DOMAIN_VEHICLE,  "查询胎压"},
    {'A', "V05", VOICE_DOMAIN_VEHICLE,  "查询车辆异常"},

    /* ---- Media ---- */
    {'A', "M01", VOICE_DOMAIN_MEDIA,    "播放/暂停"},
    {'A', "M02", VOICE_DOMAIN_MEDIA,    "下一首/上一首"},
    {'A', "M03", VOICE_DOMAIN_MEDIA,    "音量调节"},

    /* ---- Phone ---- */
    {'B', "F01", VOICE_DOMAIN_PHONE,    "拨打联系人"},
    {'B', "F02", VOICE_DOMAIN_PHONE,    "接听/挂断电话"},

    /* ---- Ride Data（骑行数据）---- */
    {'C', "R01", VOICE_DOMAIN_RIDEDATA, "查询今日骑行距离"},
    {'C', "R02", VOICE_DOMAIN_RIDEDATA, "查询今日骑行时间"},
    {'C', "R03", VOICE_DOMAIN_RIDEDATA, "查询本次能耗"},
    {'C', "R04", VOICE_DOMAIN_RIDEDATA, "查询累计里程"},

    /* ---- Safety ---- */
    {'A', "S01", VOICE_DOMAIN_SAFETY,   "SOS/紧急求助"},

    /* ---- Camera（相机/行车记录）---- */
    {'A', "C01", VOICE_DOMAIN_CAMERA,   "保存刚才的视频"},
    {'A', "C02", VOICE_DOMAIN_CAMERA,   "拍照"},
    {'A', "C03", VOICE_DOMAIN_CAMERA,   "查询最近事件"},
    {'A', "C04", VOICE_DOMAIN_CAMERA,   "打开事件录像"},
    {'A', "C05", VOICE_DOMAIN_CAMERA,   "开启停车监控"},
    {'A', "C06", VOICE_DOMAIN_CAMERA,   "关闭停车监控"},
    {'A', "C07", VOICE_DOMAIN_CAMERA,   "查询停车事件"},
    {'A', "C08", VOICE_DOMAIN_CAMERA,   "查询录像状态"},
    {'A', "C09", VOICE_DOMAIN_CAMERA,   "开始录像"},
    {'A', "C10", VOICE_DOMAIN_CAMERA,   "停止录像"},
    {'A', "C11", VOICE_DOMAIN_CAMERA,   "切换前后摄像头"},
    {'B', "C12", VOICE_DOMAIN_CAMERA,   "查看最近录像"},
    {'B', "C13", VOICE_DOMAIN_CAMERA,   "查看最近照片"},
    {'B', "C14", VOICE_DOMAIN_CAMERA,   "查询存储空间"},
    {'B', "C17", VOICE_DOMAIN_CAMERA,   "删除当前视频"},
    {'C', "C18", VOICE_DOMAIN_CAMERA,   "删除指定视频"},
    {'B', "C19", VOICE_DOMAIN_CAMERA,   "删除全部视频"},
    {'C', "C20", VOICE_DOMAIN_CAMERA,   "按日期查找录像"},
    {'C', "C21", VOICE_DOMAIN_CAMERA,   "按事件查找录像"},
    {'C', "C24", VOICE_DOMAIN_CAMERA,   "查询存储卡状态"},

    /* ---- Rear View（后视）---- */
    {'A', "RV01", VOICE_DOMAIN_REARVIEW, "打开/关闭后视画面"},
    {'A', "RV02", VOICE_DOMAIN_REARVIEW, "临时查看后方"},

    /* ---- Vehicle Control ---- */
    {'A', "X04", VOICE_DOMAIN_VEHCtrl,  "指定助力模式切换"},
};
const unsigned voice_cmds_cnt = (unsigned)(sizeof(voice_cmds) / sizeof(voice_cmds[0]));

const voice_cmd_t* voice_cmd_find(const char* id, int id_len) {
    if (!id || id_len <= 0) return NULL;
    if (id_len > 6) return NULL;          /* 最长 "AI01"=4, 留余量 */
    for (int i = 0; i < id_len; i++)      /* 只接受字母数字, 防误匹配 */
        if (!id_char_ok(id[i])) return NULL;
    for (unsigned i = 0; i < voice_cmds_cnt; i++) {
        size_t n = strlen(voice_cmds[i].id);
        if ((int)n == id_len && strncmp(voice_cmds[i].id, id, n) == 0)
            return &voice_cmds[i];
    }
    return NULL;
}