/**
 * @file hal_dvr.h
 * @brief DVR 视频显示 HAL —— 把一帧完整 JPEG 显示到屏幕（硬解 / 软解两条后端）
 *
 * dvr_mw 是纯 C 模块（编进 lib_mw.a）；AC8215 的硬件 MJPEG 入口是
 * directrender 的 C++ 类 AVCodec（mime "video/mjpeg"）。C++ 只存在于本 HAL，
 * 由 lib_mw_vendor_hal.a 提供，对外统一暴露 extern "C"。
 *
 * 两个后端（编译期 HAL_DVR_HW 二选一）：
 *   HW  hal_dvr_linux.cpp : directrender AVCodec("video/mjpeg") 硬解
 *                                 -> 结果直铺 surface overlay，UI 只出区域/占位
 *   SW  hal_dvr_sw.c      : libjpeg 软解 -> RGBA8888/RGB888 后台缓冲，UI 取走
 *
 * 硬解喂帧契约：
 *   一个输入 buffer 放一整个 JPEG(FFD8..FFD9)，不切分、不带 padding；
 *   长度 <= codecBuffer->capacity()；
 *   输出经 configure(w,h,surface) 内部 vsink 直上 overlay，无需手工 memcpy。
 */
#ifndef __HAL_DVR_H__
#define __HAL_DVR_H__

#include <stdint.h>
#include <stdbool.h>

/* 后端默认值（1=directrender AVCodec 硬解(JDEC/VDEC)，0=libjpeg 软解后台缓冲）。
 * 决定 hal_dvr_sw.c / hal_dvr_linux.cpp 哪个提供实体。
 * 软解产品这样覆盖: make CFLAGS+='-DHAL_DVR_HW=0' CXXFLAGS+='-DHAL_DVR_HW=0'
 * 注意：与下面 hal_dvr_backend_t 的 HAL_DVR_BACKEND_*(后端标识) 不是一回事。 */
#ifndef HAL_DVR_HW
#define HAL_DVR_HW 1
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* 像素格式(数值与 dvr_mw.h 的 dvr_fmt_t 一致; HAL 只吃 int, 不反向依赖 dvr_mw.h。
 * dvr_mw.c 里有 _Static_assert 钉住两侧取值, 错位即编译失败。) */
#define HAL_DVR_FMT_RGBA8888 0
#define HAL_DVR_FMT_RGB888   1

/* 后端标识（hal_dvr_backend() 的返回值） */
typedef enum {
    HAL_DVR_BACKEND_HW = 0,   /* directrender AVCodec 硬解 + overlay */
    HAL_DVR_BACKEND_SW = 1,   /* libjpeg 软解 + 后台缓冲 */
    HAL_DVR_BACKEND_NONE = 2, /* 未打开 */
} hal_dvr_backend_t;

/* 打开：设定屏幕区域与像素格式(fmt 取 dvr_fmt_t: 0=RGBA8888 1=RGB888)。
 * HW 后端按 w/h 建 surface；SW 后端按 w/h 分配后台缓冲。0=成功。 */
int  hal_dvr_open(int x, int y, int w, int h, int fmt);

/* 关闭并释放（可重复调用）。 */
void hal_dvr_close(void);

/* 起停内部解码/上屏流水线（HW: 配置并 start decoder+sink；SW: 起解码线程）。 */
int  hal_dvr_start(void);
int  hal_dvr_stop(void);

/* 显示/隐藏预览画面（离开预览区时调 0：设置页/文件列表/弹窗都要调）。
 *   HW: 硬解结果是**独立的 v4l2 overlay 图层**(atc_createsurface, layer z=3), 不受 LVGL
 *       绘制影响 —— 不主动隐藏就会一直盖在后面那些页面上, 所以在这里做 hide()/show();
 *   SW: 无操作（像素由 UI 自己贴, 不画就没了, 没有独立图层要藏）。
 * 只改"看不看得见": 取流/解码不停(HW 下等于不再往 overlay 刷)，回来不用重启流水线。0=成功。 */
int  hal_dvr_set_visible(int on);


/* 提交一帧完整 JPEG（调用方保证已按 FFD9 裁到真实长度）。
 * pts_us 仅用于显示节流/调试。0=已接受，负值=被拒（未打开/超长/解码失败）。 */
int  hal_dvr_submit(const uint8_t* jpg, uint32_t len, uint64_t pts_us);

/* SW 后端：把最近一帧按 open 时的尺寸/格式解到 dst（每行 stride 字节）。
 * HW 后端**固定返回 -1**：像素已由硬解直铺 overlay，UI 不需要也不应该搬运。 */
int  hal_dvr_get_rgba(uint8_t* dst, uint32_t stride, uint32_t w, uint32_t h);

/* 已上屏帧序号（每显示一帧自增，UI 据此判断"有没有新帧"）。 */
uint32_t hal_dvr_frame_seq(void);

/* 当前生效的后端(HAL_DVR_BACKEND_*)，未打开为 NONE。 */
int  hal_dvr_backend(void);

/* ---------- 自检信息 ----------
 * jdec_open        : 本进程是否已打开 /dev/jdec（MJPEG 硬解块）
 * sw_jpeg_present  : 本进程 maps 里是否有软件 JPEG 解码器（libjpeg/libimage）
 * 任一指针为 NULL 则跳过该项。HW 后端用 /proc/self/fd 与 /proc/self/maps 实现。 */
void hal_dvr_evidence(int* jdec_open, int* sw_jpeg_present);

/* 解码统计（HW: 提交/成功/失败；SW: 同）。 */
typedef struct {
    uint32_t submitted;   /* 提交的 JPEG 帧数 */
    uint32_t displayed;   /* 成功上屏的帧数 */
    uint32_t failed;      /* 解码失败/被拒帧数 */
    uint32_t dropped;     /* 因无空 buffer 等丢弃的帧数 */
} hal_dvr_stats_t;

void hal_dvr_get_stats(hal_dvr_stats_t* out);

#ifdef __cplusplus
}
#endif
#endif /* __HAL_DVR_H__ */
