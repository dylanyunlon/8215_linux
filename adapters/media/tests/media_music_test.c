#include "media_music.h"
#include <vs_audio_focus.h>
#include <assert.h>
#include <stdio.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif

static void wait_progress(void)
{
#ifdef _WIN32
    Sleep(30);
#else
    struct timespec delay = { 0, 30000000 };
    nanosleep(&delay, NULL);
#endif
}
int main(void)
{
    vs_music_snapshot_t snapshot;
    audio_focus_request_t call = { VS_AUDIO_FOCUS_BLUETOOTH, FOCUS_CALL, FOCUS_GRANTED_TRANSIENT };
    assert(media_music_init() == 0);
    media_music_get_snapshot(&snapshot);
    assert(snapshot.ready && snapshot.count == 3);
    assert(!snapshot.selected && !snapshot.has_focus);
    assert(snapshot.state != VS_MUSIC_PLAYING);
    assert(media_music_select(true) == 0);
    assert(media_music_play() == 0);
    assert(media_music_play() == 0);
    wait_progress();
    media_music_poll();
    media_music_get_snapshot(&snapshot);
    assert(snapshot.state == VS_MUSIC_PLAYING && snapshot.position_ms > 0);
    assert(snapshot.selected && snapshot.has_focus);
    assert(media_music_next() == 0);
    media_music_get_snapshot(&snapshot);
    assert(snapshot.index == 1);
    assert(media_music_previous() == 0);
    assert(media_music_seek(12345) == 0);
    media_music_get_snapshot(&snapshot);
    assert(snapshot.index == 0 && snapshot.position_ms == 12345);
    assert(audiofocusmanager_request_focus(&call) == 0);
    media_music_get_snapshot(&snapshot);
    assert(!snapshot.has_focus && snapshot.state != VS_MUSIC_PLAYING);
    audiofocusmanager_release_focus(call.id);
    media_music_get_snapshot(&snapshot);
    assert(snapshot.has_focus && snapshot.state == VS_MUSIC_PLAYING);
    assert(media_music_select(false) == 0);
    media_music_get_snapshot(&snapshot);
    assert(!snapshot.selected && !snapshot.has_focus && snapshot.state != VS_MUSIC_PLAYING);
    assert(media_music_select(true) == 0);
    media_music_get_snapshot(&snapshot);
    assert(snapshot.state != VS_MUSIC_PLAYING);
    assert(media_music_play() == 0);
    assert(media_music_play_pause() == 0);
    media_music_get_snapshot(&snapshot);
    assert(snapshot.state == VS_MUSIC_PAUSED);
    assert(media_music_seek(-1) < 0);
    assert(media_music_seek(180001) < 0);
    media_music_deinit();
    media_music_deinit();
    assert(media_music_init() == 0);
    media_music_get_snapshot(&snapshot);
    assert(snapshot.index == 0 && !snapshot.selected && !snapshot.has_focus);
    media_music_deinit();
    puts("PASS: music controls, focus interruption/restoration, source release, lifecycle");
    return 0;
}
