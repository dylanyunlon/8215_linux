#ifndef VS_MUSIC_H
#define VS_MUSIC_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** 本地音乐播放状态；由后端快照报告。 */
typedef enum {
    VS_MUSIC_IDLE,
    VS_MUSIC_PLAYING,
    VS_MUSIC_PAUSED,
    VS_MUSIC_STOPPED,
    VS_MUSIC_ERROR
} vs_music_state_t;

/** 循环模式；枚举值按原 SDK 契约保留。 */
typedef enum {
    VS_MUSIC_SEQUENCE,
    VS_MUSIC_REPEAT_ALL,
    VS_MUSIC_REPEAT_ONE,
    VS_MUSIC_SHUFFLE
} vs_music_mode_t;

/** 单条定时歌词；文本存于结构体内，不借用解析器缓冲区。 */
typedef struct {
    int time_ms;    /**< 本行开始时间，单位毫秒。 */
    char text[256]; /**< UTF-8 歌词，固定容量含结尾 NUL。 */
} vs_music_lyric_line_t;

/** 目录筛选维度；YTD 仅呈现 ALL，服务保留其他查询能力。 */
typedef enum { VS_MUSIC_ALL, VS_MUSIC_FOLDER, VS_MUSIC_ALBUM, VS_MUSIC_ARTIST } vs_music_scope_t;

/** 目录条目副本；index 是全目录索引，不是当前筛选列表中的行号。 */
typedef struct {
    int index;        /**< 全目录零基曲目索引。 */
    int duration_ms;  /**< 曲目时长，单位毫秒。 */
    char title[256];  /**< 歌曲标题副本。 */
    char artist[256]; /**< 歌手名称副本。 */
    char album[256];  /**< 专辑名称副本。 */
    char folder[512]; /**< 所属文件夹键，供目录筛选使用。 */
} vs_music_track_t;

/** UI 读取的播放快照；字符串均为副本，目录 revision 用于检测选曲请求是否过期。 */
typedef struct {
    uint32_t catalogue_revision; /**< 目录版本；列表刷新后旧版本不能继续用于选曲。 */
    bool ready;                  /**< 后端可用状态。 */
    bool scanning;               /**< 正在扫描媒体目录。 */
    bool selected;               /**< 应用当前选择本地音乐作为媒体源。 */
    bool has_focus;              /**< 当前持有音频焦点。 */
    vs_music_state_t state;      /**< 后端播放状态。 */
    vs_music_mode_t mode;        /**< 当前播放循环策略。 */
    int count;                   /**< 目录曲目数量。 */
    int index;                   /**< 当前全目录零基索引；无选曲时为 -1。 */
    int position_ms;             /**< 播放位置，单位毫秒。 */
    int duration_ms;             /**< 当前曲目时长，单位毫秒。 */
    int last_error;              /**< 最近后端错误状态。 */
    char title[256];             /**< 当前歌曲标题副本。 */
    char artist[256];            /**< 当前歌手名称副本。 */
    char path[512];              /**< 当前媒体文件路径副本。 */
    char mount_point[512];       /**< 当前媒体挂载路径副本。 */
} vs_music_snapshot_t;

/*
 * 应用层控制接口由 UI 调用方串行使用；SDK 播放/扫描在后端线程执行。
 * 控制请求返回 0 表示已接收，不保证此时已经完成播放；失败沿用负 errno/底层返回值。
 * 后端由装配入口注册；未注册返回 -ENODEV。切源统一使用 vs_media_select。
 * 是否可播、当前曲目与错误从 snapshot 查询，避免 UI 直接访问 SDK 上下文。
 */
/** 请求播放；已选中且持有焦点并处于播放态时不重复启动。 */
int vs_music_play(void);
/** 根据当前状态提交播放或暂停请求；返回值只表示请求是否接收。 */
int vs_music_play_pause(void);
/** 异步提交下一曲命令；最终曲目与错误通过快照读取。 */
int vs_music_next(void);
/** 异步提交上一曲命令；最终曲目与错误通过快照读取。 */
int vs_music_previous(void);
/*
 * 定位单位为毫秒，必须非负，已知时长时不能超过歌曲时长。
 */
int vs_music_seek(int position_ms);
/** 提交媒体目录重扫请求；扫描完成后目录版本可能改变。 */
int vs_music_rescan(void);
/** 初始化后提交 mode 循环策略，由后端线程下发 SDK。 */
int vs_music_set_mode(vs_music_mode_t mode);
/** 按 path 和毫秒位置取周围最多 5 行；返回歌词总行数，非填充数；无歌词为 0，无效参数为 -1。 */
int vs_music_get_lyrics(const char *path, int position_ms, vs_music_lyric_line_t lines[5]);
/** 按 scope/key 筛选并复制曲目；first 是筛选结果零基偏移。key 不可为 NULL，ALL 可传空串。返回复制数量或负错误，目录变化返回 -EAGAIN。 */
int vs_music_query_tracks(vs_music_scope_t scope, const char *key, int first,
                          vs_music_track_t *tracks, int capacity, uint32_t *revision);
/** 分页复制去重的文件夹、专辑或歌手键；first 为分组零基偏移，keys 每项 512 字节。返回复制数量或负错误，并写出 revision。 */
int vs_music_get_groups(vs_music_scope_t scope, int first, char (*keys)[512], int capacity,
                        uint32_t *revision);
/** 播放筛选结果中零基 index 对应曲目；revision 必须与查询一致，过期返回 -EAGAIN，条目不存在返回 -ENOENT。 */
int vs_music_play_query(vs_music_scope_t scope, const char *key, int index, uint32_t revision);
/*
 * 分页复制曲目到调用方数组，first 为全局零基索引，capacity 为数组容量。
 * 成功返回复制数量并写出目录 revision；选曲时带回同一 revision，过期返回 -EAGAIN。
 */
int vs_music_get_tracks(int first, vs_music_track_t *tracks, int capacity, uint32_t *revision);
/** 按全目录零基 index 播放，revision 沿用列表读取值；目录过期则拒绝请求。 */
int vs_music_play_index(int index, uint32_t revision);
/*
 * 将当前状态复制到调用方结构体，包含字符串副本，不借出内部可变指针。
 * 后端状态与焦点状态分别加锁读取，并非同一次原子事务。
 */
void vs_music_get_snapshot(vs_music_snapshot_t *snapshot);

#ifdef __cplusplus
}
#endif
#endif
