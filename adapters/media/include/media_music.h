#ifndef MEDIA_MUSIC_H
#define MEDIA_MUSIC_H

#include <media/vs_music.h>

#ifdef __cplusplus
extern "C" {
#endif

/* SDK adapter 私有入口；应用页面只使用 VS 公共契约。 */
int media_music_init(void);
/** 关闭本地音乐后端并释放资源；销毁与 UI 控制调用须串行。 */
void media_music_deinit(void);
/** 在 UI 轮询中同步后端状态并推进选中媒体的封面请求。 */
void media_music_poll(void);
/** selected 为 false 时停用后端输出并释放焦点；返回切源请求结果。 */
int media_music_select(bool selected);
/** 请求播放；已选中且持有焦点并处于播放态时不重复启动。 */
int media_music_play(void);
/** 根据当前状态提交播放或暂停请求；返回值只表示请求是否接收。 */
int media_music_play_pause(void);
/** 异步提交下一曲命令；最终曲目与错误通过快照读取。 */
int media_music_next(void);
/** 异步提交上一曲命令；最终曲目与错误通过快照读取。 */
int media_music_previous(void);
/*
 * 定位单位为毫秒，必须非负，已知时长时不能超过歌曲时长。
 */
int media_music_seek(int position_ms);
/** 提交媒体目录重扫请求；扫描完成后目录版本可能改变。 */
int media_music_rescan(void);
/** 初始化后提交 mode 循环策略，由后端线程下发 SDK。 */
int media_music_set_mode(vs_music_mode_t mode);
/** 按 path 和毫秒位置取周围最多 5 行；返回歌词总行数，非填充数；无歌词为 0，无效参数为 -1。 */
int media_music_get_lyrics(const char *path, int position_ms, vs_music_lyric_line_t lines[5]);
/** 按 scope/key 筛选并复制曲目；first 是筛选结果零基偏移。key 不可为 NULL，ALL 可传空串。返回复制数量或负错误，目录变化返回 -EAGAIN。 */
int media_music_query_tracks(vs_music_scope_t scope, const char *key, int first,
                             vs_music_track_t *tracks, int capacity, uint32_t *revision);
/** 分页复制去重的文件夹、专辑或歌手键；first 为分组零基偏移，keys 每项 512 字节。返回复制数量或负错误，并写出 revision。 */
int media_music_get_groups(vs_music_scope_t scope, int first, char (*keys)[512], int capacity,
                           uint32_t *revision);
/** 播放筛选结果中零基 index 对应曲目；revision 必须与查询一致，过期返回 -EAGAIN，条目不存在返回 -ENOENT。 */
int media_music_play_query(vs_music_scope_t scope, const char *key, int index,
                           uint32_t revision);
/*
 * 分页复制曲目到调用方数组，first 为全局零基索引，capacity 为数组容量。
 * 成功返回复制数量并写出目录 revision；选曲时带回同一 revision，过期返回 -EAGAIN。
 */
int media_music_get_tracks(int first, vs_music_track_t *tracks, int capacity,
                           uint32_t *revision);
/** 按全目录零基 index 播放，revision 沿用列表读取值；目录过期则拒绝请求。 */
int media_music_play_index(int index, uint32_t revision);
/*
 * 将当前状态复制到调用方结构体，包含字符串副本，不借出内部可变指针。
 * 后端状态与焦点状态分别加锁读取，并非同一次原子事务。
 */
void media_music_get_snapshot(vs_music_snapshot_t *snapshot);

#ifdef __cplusplus
}
#endif
#endif
