#include <stddef.h>
#include "music_player.h"
#include "abi_table.h"
#include <cstddef>

extern "C" const abi_entry_t *abi_engine_table(int *n)
{
    static const abi_entry_t t[] = {
        {"sizeof(MusicInfo)", sizeof(MusicInfo)},
        {"offsetof(MusicInfo,uid)", offsetof(MusicInfo, uid)},
        {"offsetof(MusicInfo,media_type)", offsetof(MusicInfo, media_type)},
        {"offsetof(MusicInfo,title)", offsetof(MusicInfo, title)},
        {"offsetof(MusicInfo,artist)", offsetof(MusicInfo, artist)},
        {"offsetof(MusicInfo,album)", offsetof(MusicInfo, album)},
        {"offsetof(MusicInfo,duration_ms)", offsetof(MusicInfo, duration_ms)},
        {"offsetof(MusicInfo,track_num)", offsetof(MusicInfo, track_num)},
        {"offsetof(MusicInfo,filepath)", offsetof(MusicInfo, filepath)},
        {"offsetof(MusicInfo,filename)", offsetof(MusicInfo, filename)},
        {"offsetof(MusicInfo,device_name)", offsetof(MusicInfo, device_name)},
        {"offsetof(MusicInfo,folder_path)", offsetof(MusicInfo, folder_path)},
        {"offsetof(MusicInfo,file_size)", offsetof(MusicInfo, file_size)},
        {"offsetof(MusicInfo,folder_index)", offsetof(MusicInfo, folder_index)},
        {"offsetof(MusicInfo,id3_parsed)", offsetof(MusicInfo, id3_parsed)},
        {"offsetof(MusicList,items)", offsetof(MusicList, items)},
        {"offsetof(MusicList,count)", offsetof(MusicList, count)},
        {"sizeof(TrackRef)", sizeof(TrackRef)},
        {"offsetof(TrackRef,uid)", offsetof(TrackRef, uid)},
        {"offsetof(TrackRef,filepath)", offsetof(TrackRef, filepath)},
        {"sizeof(MediaType)", sizeof(MediaType)},
        {"sizeof(ScanState)", sizeof(ScanState)},
        {"sizeof(PlayMode)", sizeof(PlayMode)},
        {"sizeof(PlayerState)", sizeof(PlayerState)},
        {"MUSIC_MAX_PATH_LEN", MUSIC_MAX_PATH_LEN},
        {"MUSIC_MAX_TAG_LEN", MUSIC_MAX_TAG_LEN},
        {"MEDIA_TYPE_MUSIC", MEDIA_TYPE_MUSIC},
        {"MEDIA_TYPE_VIDEO", MEDIA_TYPE_VIDEO},
        {"MEDIA_TYPE_IMAGE", MEDIA_TYPE_IMAGE},
        {"SCAN_IDLE", SCAN_IDLE},
        {"SCAN_SCANNING", SCAN_SCANNING},
        {"SCAN_DONE", SCAN_DONE},
        {"SCAN_ERROR", SCAN_ERROR},
        {"PLAY_MODE_SEQUENTIAL", PLAY_MODE_SEQUENTIAL},
        {"PLAY_MODE_REPEAT_ALL", PLAY_MODE_REPEAT_ALL},
        {"PLAY_MODE_REPEAT_ONE", PLAY_MODE_REPEAT_ONE},
        {"PLAY_MODE_SHUFFLE", PLAY_MODE_SHUFFLE},
        {"PLAYER_STATE_IDLE", PLAYER_STATE_IDLE},
        {"PLAYER_STATE_PLAYING", PLAYER_STATE_PLAYING},
        {"PLAYER_STATE_PAUSED", PLAYER_STATE_PAUSED},
        {"PLAYER_STATE_STOPPED", PLAYER_STATE_STOPPED},
        {"PLAYER_STATE_TRACK_FINISHED", PLAYER_STATE_TRACK_FINISHED},
        {"PLAYER_STATE_ERROR", PLAYER_STATE_ERROR},
        {"SCAN_PROGRESS_INTERVAL", SCAN_PROGRESS_INTERVAL},
        {"MUSIC_INIT_CAPACITY", MUSIC_INIT_CAPACITY},
        {"MUSIC_MAX_FILES", MUSIC_MAX_FILES},
    };
    *n = (int)(sizeof(t) / sizeof(t[0]));
    return t;
}
