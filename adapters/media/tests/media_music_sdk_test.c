#include "media_music_backend.h"
#include "sdk_fixture.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <time.h>
#include <string.h>
#include <pthread.h>

static bool query_running;
static void *query_reader(void *user)
{
    (void)user;
    while (__atomic_load_n(&query_running, __ATOMIC_ACQUIRE)) {
        vs_music_track_t tracks[4];
        uint32_t revision;
        int count = media_music_backend_get_tracks(0, tracks, 4, &revision);
        assert(count >= 0 && count <= 3);
        for (int index = 0; index < count; index++) {
            assert(tracks[index].index == index);
            assert(strncmp(tracks[index].title, "SDK track ", 10) == 0);
        }
        struct timespec delay = {0, 1000000};
        nanosleep(&delay, NULL);
    }
    return NULL;
}
static vs_music_snapshot_t wait_state(vs_music_state_t expected, int count)
{
    vs_music_snapshot_t snapshot;
    for (int attempt = 0; attempt < 400; attempt++) {
        struct timespec delay = { 0, 10000000 };
        media_music_backend_snapshot(&snapshot);
        if (snapshot.state == expected && snapshot.count == count) return snapshot;
        nanosleep(&delay, NULL);
    }
    fprintf(stderr, "state=%d count=%d expected=%d/%d error=%d\n", snapshot.state, snapshot.count, expected, count, snapshot.last_error);
    assert(0);
    return snapshot;
}
static void wait_scan(void)
{
    vs_music_snapshot_t snapshot;
    for (int attempt = 0; attempt < 400; attempt++) {
        struct timespec delay = { 0, 10000000 };
        media_music_backend_snapshot(&snapshot);
        if (snapshot.scanning) return;
        nanosleep(&delay, NULL);
    }
    assert(0);
}
int main(void)
{
    vs_music_snapshot_t snapshot;
    assert(media_music_backend_init() == 0);
    pthread_t reader;
    __atomic_store_n(&query_running, true, __ATOMIC_RELEASE);
    assert(pthread_create(&reader, NULL, query_reader, NULL) == 0);
    media_music_backend_enable(true);
    assert(media_music_backend_command(MEDIA_MUSIC_COMMAND_PLAY, 0) == 0);
    snapshot = wait_state(VS_MUSIC_PLAYING, 3);
    assert(snapshot.ready && snapshot.index == 0);
    assert(strcmp(snapshot.title, "SDK track 1") == 0);
    vs_music_track_t tracks[4];
    uint32_t revision;
    assert(media_music_backend_get_tracks(0, tracks, 4, &revision) == 3);
    assert(revision == snapshot.catalogue_revision);
    assert(tracks[2].index == 2 && strcmp(tracks[2].title, "SDK track 3") == 0);
    assert(media_music_backend_play_index(1, revision + 1) == -EAGAIN);
    assert(media_music_backend_play_index(3, revision) == -EINVAL);
    assert(media_music_backend_play_index(2, revision) == 0);
    for (int attempt = 0; attempt < 100; attempt++) {
        struct timespec delay = {0, 10000000};
        media_music_backend_snapshot(&snapshot);
        if (snapshot.index == 2) break;
        nanosleep(&delay, NULL);
    }
    assert(snapshot.index == 2);
    assert(media_music_backend_play_index(0, revision) == 0);
    for (int attempt = 0; attempt < 100; attempt++) {
        struct timespec delay = {0, 10000000};
        media_music_backend_snapshot(&snapshot);
        if (snapshot.index == 0) break;
        nanosleep(&delay, NULL);
    }
    assert(snapshot.index == 0);
    assert(media_music_backend_command(MEDIA_MUSIC_COMMAND_NEXT, 0) == 0);
    for (int attempt = 0; attempt < 100; attempt++) {
        struct timespec delay = { 0, 10000000 };
        media_music_backend_snapshot(&snapshot);
        if (snapshot.index == 1) break;
        nanosleep(&delay, NULL);
    }
    assert(snapshot.index == 1);
    assert(media_music_backend_command(MEDIA_MUSIC_COMMAND_PAUSE, 0) == 0);
    (void)wait_state(VS_MUSIC_PAUSED, 3);
    assert(media_music_backend_command(MEDIA_MUSIC_COMMAND_PREVIOUS, 0) == 0);
    snapshot = wait_state(VS_MUSIC_PLAYING, 3);
    assert(snapshot.index == 0 && snapshot.last_error == 0);
    assert(media_music_backend_command(MEDIA_MUSIC_COMMAND_PAUSE, 0) == 0);
    (void)wait_state(VS_MUSIC_PAUSED, 3);
    assert(media_music_backend_command(MEDIA_MUSIC_COMMAND_PREVIOUS, 0) == 0);
    snapshot = wait_state(VS_MUSIC_PLAYING, 3);
    assert(snapshot.index == 2 && snapshot.last_error == 0);
    assert(media_music_backend_command(MEDIA_MUSIC_COMMAND_PAUSE, 0) == 0);
    (void)wait_state(VS_MUSIC_PAUSED, 3);
    assert(media_music_backend_command(MEDIA_MUSIC_COMMAND_NEXT, 0) == 0);
    snapshot = wait_state(VS_MUSIC_PLAYING, 3);
    assert(snapshot.index == 0 && snapshot.last_error == 0);
    media_music_backend_enable(false);
    (void)wait_state(VS_MUSIC_PAUSED, 3);
    media_music_backend_enable(true);
    (void)wait_state(VS_MUSIC_PLAYING, 3);
    media_test_mount(false);
    (void)wait_state(VS_MUSIC_STOPPED, 0);
    uint32_t removed_revision;
    assert(media_music_backend_get_tracks(0, tracks, 4, &removed_revision) == 0);
    assert(removed_revision != revision);
    assert(media_music_backend_play_index(0, revision) == -EAGAIN);
    media_test_mount(true);
    media_test_slow_scan(true);
    assert(media_music_backend_command(MEDIA_MUSIC_COMMAND_SCAN, 0) == 0);
    wait_scan();
    media_music_backend_enable(false);
    media_music_backend_deinit();
    media_music_backend_snapshot(&snapshot);
    assert(!snapshot.ready && !snapshot.scanning);
    __atomic_store_n(&query_running, false, __ATOMIC_RELEASE);
    assert(pthread_join(reader, NULL) == 0);
    media_test_slow_scan(false);
    media_test_available(false);
    assert(media_music_backend_init() == 0);
    for (int attempt = 0; attempt < 100; attempt++) {
        struct timespec delay = { 0, 10000000 };
        media_music_backend_snapshot(&snapshot);
        if (snapshot.last_error != 0) break;
        nanosleep(&delay, NULL);
    }
    assert(snapshot.last_error == -ENOSYS && !snapshot.ready);
    assert(media_music_backend_command(MEDIA_MUSIC_COMMAND_PLAY, 0) == -ENODEV);
    media_music_backend_deinit();
    puts("PASS: SDK worker scan, playback, focus gate, removal, scan cancellation, missing SDK");
    return 0;
}
