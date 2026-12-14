#include "../media/vs_media_backend.h"
#include "../events/vs_events.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    LOCAL_ON = 1,
    LOCAL_OFF,
    LOCAL_PLAY,
    LOCAL_QUERY,
    BT_ON,
    BT_OFF,
    BT_PLAY,
    RADIO_ON,
    RADIO_OFF
};

struct vs_media_art {
    unsigned references;
};

typedef struct {
    vs_music_snapshot_t local;
    vs_bt_music_snapshot_t bluetooth;
    vs_radio_info_t radio;
    int events[64];
    unsigned event_count;
    unsigned polls;
    unsigned deinits;
    unsigned commands;
    unsigned requests;
    int stop_error;
    int start_error;
    int play_error;
    vs_media_source_t failing_source;
    bool pending;
    unsigned cover_copies;
    char cover_key[64];
    struct vs_media_art art;
} fixture_t;

typedef struct {
    unsigned calls;
    unsigned changes;
    vs_media_subscription_t self;
    vs_media_subscription_t other;
    bool remove_self;
    bool remove_other;
    bool reenter;
} observer_t;

static fixture_t fixture;
static const uint8_t pixels[] = {10, 20, 30, 255};

static void record(int event)
{
    assert(fixture.event_count < sizeof(fixture.events) / sizeof(fixture.events[0]));
    fixture.events[fixture.event_count++] = event;
}

static void local_deinit(void)
{
    fixture.deinits++;
}

static void local_poll(void)
{
    fixture.polls++;
}

static int select_result(vs_media_source_t source, bool active)
{
    if (fixture.failing_source != source) {
        return 0;
    }
    return active ? fixture.start_error : fixture.stop_error;
}

static int local_select(bool active)
{
    record(active ? LOCAL_ON : LOCAL_OFF);
    int result = select_result(VS_MEDIA_LOCAL_MUSIC, active);
    if (result == 0) {
        fixture.local.selected = active;
    }
    return result;
}

static int local_play(void)
{
    record(LOCAL_PLAY);
    return fixture.play_error;
}

static int command(void)
{
    fixture.commands++;
    return 0;
}

static int seek(int position_ms)
{
    fixture.local.position_ms = position_ms;
    return command();
}

static int set_mode(vs_music_mode_t mode)
{
    fixture.local.mode = mode;
    return command();
}

static int lyrics(const char *path, int position_ms, vs_music_lyric_line_t lines[5])
{
    assert(strcmp(path, "track") == 0);
    lines[0].time_ms = position_ms;
    strcpy(lines[0].text, "fixture lyric");
    return 1;
}

static int query_tracks(vs_music_scope_t scope, const char *key, int first,
                        vs_music_track_t *tracks, int capacity, uint32_t *revision)
{
    assert(scope == VS_MUSIC_ALL && strcmp(key, "") == 0);
    assert(first >= 0 && capacity > 0);
    *revision = fixture.local.catalogue_revision;
    if (first >= fixture.local.count) {
        return 0;
    }
    memset(tracks, 0, sizeof(*tracks));
    strcpy(tracks[0].title, "fixture track");
    return 1;
}

static int get_groups(vs_music_scope_t scope, int first, char (*keys)[512], int capacity,
                      uint32_t *revision)
{
    assert(scope == VS_MUSIC_FOLDER && first == 0 && capacity > 0);
    strcpy(keys[0], "fixture folder");
    *revision = fixture.local.catalogue_revision;
    return 1;
}

static int play_query(vs_music_scope_t scope, const char *key, int index, uint32_t revision)
{
    assert(scope == VS_MUSIC_ALL && strcmp(key, "") == 0 && index == 0);
    assert(revision == fixture.local.catalogue_revision);
    record(LOCAL_QUERY);
    return 0;
}

static void local_snapshot(vs_music_snapshot_t *snapshot)
{
    *snapshot = fixture.local;
}

static int bluetooth_select(bool active)
{
    record(active ? BT_ON : BT_OFF);
    return select_result(VS_MEDIA_BLUETOOTH, active);
}

static int bluetooth_play(void)
{
    record(BT_PLAY);
    return 0;
}

static void bluetooth_snapshot(vs_bt_music_snapshot_t *snapshot)
{
    *snapshot = fixture.bluetooth;
}

static size_t cover_copy(unsigned revision, unsigned char **data)
{
    *data = NULL;
    if (revision != fixture.bluetooth.cover_revision)
        return 0;
    *data = malloc(sizeof(pixels));
    assert(*data != NULL);
    memcpy(*data, pixels, sizeof(pixels));
    fixture.cover_copies++;
    return sizeof(pixels);
}

static int radio_select(bool active)
{
    record(active ? RADIO_ON : RADIO_OFF);
    return select_result(VS_MEDIA_RADIO, active);
}

static void radio_snapshot(vs_radio_info_t *snapshot)
{
    *snapshot = fixture.radio;
}

static void art_request(const char *path)
{
    assert(strcmp(path, "cover") == 0);
    fixture.requests++;
}

static int art_request_data(const char *key, const uint8_t *data, size_t size)
{
    if (strncmp(key, "bt-cover:", 9) == 0) {
        if (data == NULL)
            return strcmp(key, fixture.cover_key) == 0 ? 0 : -1;
        assert(size == sizeof(pixels) && memcmp(data, pixels, size) == 0);
        snprintf(fixture.cover_key, sizeof(fixture.cover_key), "%s", key);
    } else {
        assert(strcmp(key, "cover") == 0 && data == pixels && size == sizeof(pixels));
    }
    fixture.requests++;
    return 0;
}

static bool art_pending(const char *path)
{
    assert(strcmp(path, "cover") == 0);
    return fixture.pending;
}

static vs_media_art_t *art_acquire(const char *path)
{
    assert(strcmp(path, "cover") == 0);
    fixture.art.references++;
    return &fixture.art;
}

static void art_release(vs_media_art_t *art)
{
    assert(art == &fixture.art && art->references > 0);
    art->references--;
}

static vs_media_art_pixels_t art_pixels(const vs_media_art_t *art)
{
    assert(art == &fixture.art && art->references > 0);
    vs_media_art_pixels_t result = {pixels, 1, 1};
    return result;
}

static uint8_t art_tint(const vs_media_art_t *art, bool day)
{
    assert(art == &fixture.art && art->references > 0);
    return day ? 40 : 80;
}

static const vs_music_backend_t local_backend = {
    .deinit = local_deinit,
    .poll = local_poll,
    .select = local_select,
    .play = local_play,
    .play_pause = command,
    .next = command,
    .previous = command,
    .seek = seek,
    .rescan = command,
    .set_mode = set_mode,
    .get_lyrics = lyrics,
    .query_tracks = query_tracks,
    .get_groups = get_groups,
    .play_query = play_query,
    .get_snapshot = local_snapshot,
};

static const vs_bt_music_backend_t bluetooth_backend = {
    .select = bluetooth_select,
    .play = bluetooth_play,
    .play_pause = command,
    .previous = command,
    .next = command,
    .snapshot = bluetooth_snapshot,
    .cover_copy = cover_copy,
};

static const vs_radio_session_backend_t radio_backend = {
    .select = radio_select,
    .snapshot = radio_snapshot,
};

static const vs_media_art_backend_t art_backend = {
    .request = art_request,
    .request_data = art_request_data,
    .pending = art_pending,
    .acquire = art_acquire,
    .release = art_release,
    .cover = art_pixels,
    .background = art_pixels,
    .background_tint = art_tint,
};

static void observe(unsigned changes, void *context)
{
    observer_t *observer = context;
    observer->calls++;
    observer->changes |= changes;
    if (observer->remove_other) {
        assert(vs_media_unsubscribe(observer->other) == 0);
    }
    if (observer->remove_self) {
        assert(vs_media_unsubscribe(observer->self) == 0);
    }
    if (observer->reenter) {
        vs_media_poll();
    }
}

static void reset_fixture(void)
{
    vs_media_deinit();
    memset(&fixture, 0, sizeof(fixture));
    fixture.local.catalogue_revision = 7;
    fixture.local.count = 1;
    fixture.local.index = -1;
    fixture.local.duration_ms = 1000;
    fixture.bluetooth.connected = true;
    fixture.radio.freq = 87500;
}

static void register_fixture(void)
{
    assert(vs_media_register_backends(&local_backend, &bluetooth_backend, &radio_backend,
                                      &art_backend) == 0);
}

static void assert_unregistered(void)
{
    assert(vs_media_selected() == VS_MEDIA_NONE);
    assert(vs_media_supports(VS_MEDIA_NONE));
    assert(!vs_media_supports(VS_MEDIA_LOCAL_MUSIC));
    assert(!vs_media_supports(VS_MEDIA_BLUETOOTH));
    assert(!vs_media_supports(VS_MEDIA_RADIO));
    assert(vs_music_play() == -ENODEV);
    assert(vs_bt_music_play() == -ENODEV);
    assert(vs_media_select(VS_MEDIA_RADIO) == -ENODEV);
    assert(vs_media_art_request_data("cover", pixels, sizeof(pixels)) == -ENODEV);
    assert(vs_media_art_acquire("cover") == NULL);
}

static void test_invalid(void)
{
    reset_fixture();
    assert_unregistered();
    assert(vs_media_select((vs_media_source_t)-1) == -EINVAL);
    assert(vs_media_select(VS_MEDIA_SOURCE_COUNT) == -EINVAL);
    assert(vs_music_seek(-1) == -EINVAL);
    assert(vs_music_set_mode((vs_music_mode_t)-1) == -EINVAL);
    assert(vs_music_set_mode((vs_music_mode_t)(VS_MUSIC_SHUFFLE + 1)) == -EINVAL);
    assert(vs_music_get_lyrics(NULL, 0, NULL) == -EINVAL);
    assert(vs_music_play_index(-1, 7) == -EINVAL);
    assert(vs_music_play_query(VS_MUSIC_ALL, NULL, 0, 7) == -EINVAL);
    assert(vs_media_art_request_data(NULL, pixels, sizeof(pixels)) == -EINVAL);
    assert(vs_media_art_request_data("cover", NULL, 1) == -EINVAL);
    vs_media_subscription_t handle = 0;
    assert(vs_media_subscribe(NULL, NULL, &handle) == -EINVAL);
    assert(vs_media_subscribe(observe, NULL, NULL) == -EINVAL);
    assert(vs_media_unsubscribe(0) == -EINVAL);
    assert(vs_media_unsubscribe(1234) == -ENOENT);
    vs_music_get_snapshot(NULL);
    vs_bt_music_get_snapshot(NULL);
    vs_media_art_request(NULL);
    vs_media_art_release(NULL);
    assert(!vs_media_art_pending(NULL));
    assert(vs_media_art_acquire(NULL) == NULL);
    assert(vs_media_art_cover(NULL).pixels == NULL);
    assert(vs_media_art_background(NULL).pixels == NULL);
    assert(vs_media_art_background_tint(NULL, true) == 0);
    vs_media_poll();
    assert(fixture.polls == 0);
    register_fixture();
    assert(vs_music_seek(fixture.local.duration_ms + 1) == -EINVAL);
    assert(vs_media_selected() == VS_MEDIA_NONE && fixture.event_count == 0);
    vs_music_track_t tracks[1];
    char keys[1][512];
    uint32_t revision = 0;
    assert(vs_music_query_tracks(VS_MUSIC_ALL, "", 0, NULL, 1, &revision) == -EINVAL);
    assert(vs_music_query_tracks(VS_MUSIC_ALL, "", -1, tracks, 1, &revision) == -EINVAL);
    assert(vs_music_query_tracks(VS_MUSIC_ALL, "", 0, tracks, 0, &revision) == -EINVAL);
    assert(vs_music_query_tracks(VS_MUSIC_ALL, "", 0, tracks, 1, NULL) == -EINVAL);
    assert(vs_music_get_groups(VS_MUSIC_ALL, 0, keys, 1, &revision) == -EINVAL);
    assert(fixture.event_count == 0 && fixture.commands == 0);
    fixture.bluetooth.connected = false;
    assert(vs_bt_music_play() == -ENOTCONN);
    assert(vs_bt_music_play_pause() == -ENOTCONN);
    assert(vs_bt_music_next() == -ENOTCONN);
    assert(vs_bt_music_previous() == -ENOTCONN);
    assert(fixture.event_count == 0);
}

#define REJECT_MISSING(table, field, local, bt, radio, art)                                        \
    do {                                                                                           \
        table.field = NULL;                                                                        \
        assert(vs_media_register_backends(local, bt, radio, art) == -EINVAL);                      \
        assert_unregistered();                                                                     \
        assert(fixture.event_count == 0 && fixture.deinits == 0);                                  \
    } while (0)

#define REJECT_LOCAL(field)                                                                        \
    do {                                                                                           \
        vs_music_backend_t incomplete = local_backend;                                             \
        REJECT_MISSING(incomplete, field, &incomplete, &bluetooth_backend, &radio_backend,         \
                       &art_backend);                                                              \
    } while (0)

#define REJECT_BT(field)                                                                           \
    do {                                                                                           \
        vs_bt_music_backend_t incomplete = bluetooth_backend;                                      \
        REJECT_MISSING(incomplete, field, &local_backend, &incomplete, &radio_backend,             \
                       &art_backend);                                                              \
    } while (0)

#define REJECT_ART(field)                                                                          \
    do {                                                                                           \
        vs_media_art_backend_t incomplete = art_backend;                                           \
        REJECT_MISSING(incomplete, field, &local_backend, &bluetooth_backend, &radio_backend,      \
                       &incomplete);                                                               \
    } while (0)

static void test_registration(void)
{
    reset_fixture();
    REJECT_LOCAL(deinit);
    REJECT_LOCAL(poll);
    REJECT_LOCAL(select);
    REJECT_LOCAL(play);
    REJECT_LOCAL(play_pause);
    REJECT_LOCAL(next);
    REJECT_LOCAL(previous);
    REJECT_LOCAL(seek);
    REJECT_LOCAL(rescan);
    REJECT_LOCAL(set_mode);
    REJECT_LOCAL(get_lyrics);
    REJECT_LOCAL(query_tracks);
    REJECT_LOCAL(get_groups);
    REJECT_LOCAL(play_query);
    REJECT_LOCAL(get_snapshot);
    REJECT_BT(select);
    REJECT_BT(play);
    REJECT_BT(play_pause);
    REJECT_BT(previous);
    REJECT_BT(next);
    REJECT_BT(snapshot);
    REJECT_BT(cover_copy);
    vs_radio_session_backend_t incomplete = radio_backend;
    REJECT_MISSING(incomplete, select, &local_backend, &bluetooth_backend, &incomplete,
                   &art_backend);
    incomplete = radio_backend;
    REJECT_MISSING(incomplete, snapshot, &local_backend, &bluetooth_backend, &incomplete,
                   &art_backend);
    REJECT_ART(request);
    REJECT_ART(request_data);
    REJECT_ART(pending);
    REJECT_ART(acquire);
    REJECT_ART(release);
    REJECT_ART(cover);
    REJECT_ART(background);
    REJECT_ART(background_tint);
    register_fixture();
    assert(vs_media_select(VS_MEDIA_RADIO) == 0);
    fixture.event_count = 0;
    assert(vs_media_register_backends(NULL, NULL, NULL, NULL) == -EBUSY);
    assert(vs_media_register_backends(&local_backend, &bluetooth_backend, &radio_backend,
                                      &art_backend) == -EBUSY);
    assert(vs_media_selected() == VS_MEDIA_RADIO && fixture.event_count == 0);
    assert(vs_media_supports(VS_MEDIA_LOCAL_MUSIC));
    assert(vs_media_supports(VS_MEDIA_BLUETOOTH));
    assert(vs_media_supports(VS_MEDIA_RADIO));
}

static void test_switches(void)
{
    reset_fixture();
    register_fixture();
    assert(vs_media_select(VS_MEDIA_BLUETOOTH) == 0);
    fixture.event_count = 0;
    assert(vs_music_play_pause() == 0);
    assert(fixture.commands == 0);
    assert(fixture.event_count == 3);
    assert(fixture.events[0] == BT_OFF);
    assert(fixture.events[1] == LOCAL_ON && fixture.events[2] == LOCAL_PLAY);
    assert(vs_music_play_pause() == 0 && fixture.commands == 1);
    fixture.event_count = 0;
    fixture.failing_source = VS_MEDIA_LOCAL_MUSIC;
    fixture.stop_error = -EIO;
    assert(vs_media_select(VS_MEDIA_RADIO) == -EIO);
    assert(vs_media_selected() == VS_MEDIA_LOCAL_MUSIC);
    assert(fixture.event_count == 1 && fixture.events[0] == LOCAL_OFF);
    fixture.stop_error = 0;
    fixture.failing_source = VS_MEDIA_RADIO;
    fixture.start_error = -EACCES;
    fixture.event_count = 0;
    assert(vs_media_select(VS_MEDIA_RADIO) == -EACCES);
    assert(vs_media_selected() == VS_MEDIA_NONE);
    assert(fixture.event_count >= 2);
    assert(fixture.events[0] == LOCAL_OFF && fixture.events[1] == RADIO_ON);
    fixture.start_error = 0;
    assert(vs_media_select(VS_MEDIA_RADIO) == 0);
    fixture.event_count = 0;
    fixture.play_error = -EIO;
    assert(vs_media_select(VS_MEDIA_LOCAL_MUSIC) == -EIO);
    assert(vs_media_selected() == VS_MEDIA_NONE);
    assert(fixture.event_count >= 3);
    assert(fixture.events[0] == RADIO_OFF);
    assert(fixture.events[1] == LOCAL_ON && fixture.events[2] == LOCAL_PLAY);
    fixture.play_error = 0;
    assert(vs_media_select(VS_MEDIA_RADIO) == 0);
    fixture.event_count = 0;
    fixture.commands = 0;
    assert(vs_bt_music_play_pause() == 0);
    assert(fixture.commands == 0);
    assert(fixture.events[0] == RADIO_OFF && fixture.events[1] == BT_ON);
    assert(vs_bt_music_play_pause() == 0 && fixture.commands == 1);
}

static void test_audio_startup(void)
{
    reset_fixture();
    register_fixture();
    assert(vs_media_set_audio_pending(true) == 0);
    assert(vs_music_play() == 0);
    assert(vs_media_select(VS_MEDIA_RADIO) == 0);
    assert(vs_bt_music_play() == 0);
    assert(vs_bt_music_next() == -EAGAIN);
    assert(vs_music_next() == -EAGAIN);
    assert(fixture.event_count == 0 && vs_media_selected() == VS_MEDIA_NONE);

    assert(vs_media_set_audio_pending(false) == 0);
    assert(vs_media_selected() == VS_MEDIA_BLUETOOTH);
    assert(fixture.event_count == 1 && fixture.events[0] == BT_ON);
    assert(vs_media_set_audio_pending(false) == 0 && fixture.event_count == 1);

    reset_fixture();
    register_fixture();
    assert(vs_media_set_audio_pending(true) == 0);
    assert(vs_media_select(VS_MEDIA_RADIO) == 0);
    assert(vs_media_select(VS_MEDIA_NONE) == 0);
    assert(vs_media_set_audio_pending(false) == 0);
    assert(fixture.event_count == 0 && vs_media_selected() == VS_MEDIA_NONE);
}

static void test_catalogue_and_art(void)
{
    reset_fixture();
    register_fixture();
    vs_music_track_t tracks[1];
    char keys[1][512];
    uint32_t revision = 0;
    assert(vs_music_get_tracks(0, tracks, 1, &revision) == 1 && revision == 7);
    assert(strcmp(tracks[0].title, "fixture track") == 0);
    assert(vs_music_get_groups(VS_MUSIC_FOLDER, 0, keys, 1, &revision) == 1);
    assert(vs_media_select(VS_MEDIA_RADIO) == 0);
    fixture.local.catalogue_revision++;
    fixture.event_count = 0;
    assert(vs_music_play_index(0, revision) == -EAGAIN);
    assert(vs_music_play_query(VS_MUSIC_ALL, "", 0, revision) == -EAGAIN);
    assert(vs_media_selected() == VS_MEDIA_RADIO && fixture.event_count == 0);
    assert(vs_music_play_index(fixture.local.count, fixture.local.catalogue_revision) == -ENOENT);
    assert(vs_music_play_query(VS_MUSIC_ALL, "", fixture.local.count,
                               fixture.local.catalogue_revision) == -ENOENT);
    assert(vs_media_selected() == VS_MEDIA_RADIO && fixture.event_count == 0);
    assert(vs_music_play_index(0, fixture.local.catalogue_revision) == 0);
    assert(vs_media_selected() == VS_MEDIA_LOCAL_MUSIC);
    assert(fixture.event_count == 3);
    assert(fixture.events[0] == RADIO_OFF);
    assert(fixture.events[1] == LOCAL_ON && fixture.events[2] == LOCAL_QUERY);
    assert(vs_media_select(VS_MEDIA_RADIO) == 0);
    fixture.event_count = 0;
    assert(vs_music_play_query(VS_MUSIC_ALL, "", 0, fixture.local.catalogue_revision) == 0);
    assert(vs_media_selected() == VS_MEDIA_LOCAL_MUSIC);
    assert(fixture.event_count == 3);
    assert(fixture.events[0] == RADIO_OFF);
    assert(fixture.events[1] == LOCAL_ON && fixture.events[2] == LOCAL_QUERY);
    vs_music_lyric_line_t lines[5] = {0};
    assert(vs_music_get_lyrics("track", 123, lines) == 1);
    assert(lines[0].time_ms == 123 && strcmp(lines[0].text, "fixture lyric") == 0);
    vs_media_art_request("cover");
    assert(vs_media_art_request_data("cover", pixels, sizeof(pixels)) == 0);
    assert(fixture.requests == 2);
    fixture.pending = true;
    assert(vs_media_art_pending("cover"));
    fixture.pending = false;
    assert(!vs_media_art_pending("cover"));
    vs_media_art_t *art = vs_media_art_acquire("cover");
    assert(art == &fixture.art && fixture.art.references == 1);
    vs_media_art_pixels_t cover = vs_media_art_cover(art);
    assert(cover.pixels == pixels && cover.width == 1 && cover.height == 1);
    assert(vs_media_art_background(art).pixels == pixels);
    assert(vs_media_art_background_tint(art, true) == 40);
    assert(vs_media_art_background_tint(art, false) == 80);
    vs_media_art_release(art);
    assert(fixture.art.references == 0);
    fixture.bluetooth.connected = false;
    assert(vs_bt_music_art_request(7) == -ENOTCONN);
    fixture.bluetooth.connected = true;
    fixture.bluetooth.cover_revision = 7;
    assert(vs_bt_music_art_request(8) == -EAGAIN);
    assert(fixture.cover_copies == 0);
    assert(vs_bt_music_art_request(7) == 0);
    assert(fixture.cover_copies == 1 && strcmp(fixture.cover_key, "bt-cover:7") == 0);
    assert(vs_bt_music_art_request(7) == 0);
    assert(fixture.cover_copies == 1);
}

static void test_subscriptions(void)
{
    reset_fixture();
    register_fixture();
    vs_media_poll();
    observer_t first = {0};
    observer_t second = {0};
    assert(vs_media_subscribe(observe, &first, &first.self) == 0);
    assert(vs_media_subscribe(observe, &second, &second.self) == 0);
    assert(first.self != second.self);
    assert(vs_media_select(VS_MEDIA_RADIO) == 0);
    fixture.local.position_ms++;
    fixture.bluetooth.cover_revision++;
    fixture.radio.freq++;
    assert(first.calls == 0 && second.calls == 0);
    vs_media_poll();
    unsigned expected = VS_MEDIA_CHANGED_SOURCE | VS_MEDIA_CHANGED_LOCAL |
                        VS_MEDIA_CHANGED_BLUETOOTH | VS_MEDIA_CHANGED_RADIO;
    assert(first.calls == 1 && second.calls == 1);
    assert(first.changes == expected && second.changes == expected);
    vs_media_poll();
    assert(first.calls == 1 && second.calls == 1);
    assert(vs_media_unsubscribe(first.self) == 0);
    assert(vs_media_unsubscribe(first.self) == -ENOENT);
    fixture.local.position_ms++;
    vs_media_poll();
    assert(first.calls == 1 && second.calls == 2);
    assert(vs_media_unsubscribe(second.self) == 0);
    observer_t remover = {.remove_self = true, .remove_other = true};
    observer_t removed = {0};
    observer_t survivor = {.reenter = true};
    assert(vs_media_subscribe(observe, &remover, &remover.self) == 0);
    assert(vs_media_subscribe(observe, &removed, &removed.self) == 0);
    assert(vs_media_subscribe(observe, &survivor, &survivor.self) == 0);
    remover.other = removed.self;
    fixture.local.position_ms++;
    unsigned polls_before = fixture.polls;
    vs_media_poll();
    assert(remover.calls == 1 && removed.calls == 0 && survivor.calls == 1);
    assert(fixture.polls == polls_before + 1);
    assert(vs_media_unsubscribe(remover.self) == -ENOENT);
    assert(vs_media_unsubscribe(removed.self) == -ENOENT);
    fixture.local.position_ms++;
    vs_media_poll();
    assert(remover.calls == 1 && removed.calls == 0 && survivor.calls == 2);
    assert(vs_media_unsubscribe(survivor.self) == 0);
}

static void test_rebuild(void)
{
    reset_fixture();
    register_fixture();
    observer_t observers[9] = {0};
    for (unsigned index = 0; index < 8; index++) {
        assert(vs_media_subscribe(observe, &observers[index], &observers[index].self) == 0);
    }
    assert(vs_media_subscribe(observe, &observers[8], &observers[8].self) == -ENOSPC);
    assert(vs_media_select(VS_MEDIA_LOCAL_MUSIC) == 0);
    fixture.event_count = 0;
    vs_media_deinit();
    assert(fixture.deinits == 1);
    assert(fixture.event_count == 1 && fixture.events[0] == LOCAL_OFF);
    assert_unregistered();
    vs_media_poll();
    for (unsigned index = 0; index < 8; index++) {
        assert(observers[index].calls == 0);
        assert(vs_media_unsubscribe(observers[index].self) == -ENOENT);
    }
    vs_media_deinit();
    assert(fixture.deinits == 1);
    register_fixture();
    vs_media_poll();
    observer_t rebuilt = {0};
    assert(vs_media_subscribe(observe, &rebuilt, &rebuilt.self) == 0);
    for (unsigned index = 0; index < 8; index++) {
        assert(rebuilt.self != observers[index].self);
    }
    fixture.local.position_ms++;
    vs_media_poll();
    assert(rebuilt.calls == 1 && rebuilt.changes == VS_MEDIA_CHANGED_LOCAL);
    for (unsigned index = 0; index < 8; index++) {
        assert(observers[index].calls == 0);
    }
    vs_media_deinit();
    assert(fixture.deinits == 2);
    assert(vs_media_unsubscribe(rebuilt.self) == -ENOENT);
}

static void test_event_delivery(void)
{
    reset_fixture();
    register_fixture();
    observer_t observer = {0};
    assert(vs_media_subscribe(observe, &observer, &observer.self) == 0);
    vs_events_dispatch();
    unsigned baseline = observer.calls;
    unsigned polls = fixture.polls;
    for (unsigned index = 0; index < 1000; ++index)
        vs_events_dispatch();
    assert(fixture.polls == polls && observer.calls == baseline);
    fixture.local.position_ms++;
    vs_media_backend_notify(VS_MEDIA_CHANGED_LOCAL);
    vs_media_backend_notify(VS_MEDIA_CHANGED_LOCAL);
    assert(observer.calls == baseline);
    vs_events_dispatch();
    assert(observer.calls == baseline + 1 && fixture.polls == polls + 1);
    observer.changes = 0;
    vs_media_backend_notify(VS_MEDIA_CHANGED_ARTWORK);
    vs_events_dispatch();
    assert(observer.calls == baseline + 2 && observer.changes == VS_MEDIA_CHANGED_ARTWORK);
    observer.changes = 0;
    vs_media_backend_notify(VS_MEDIA_CHANGED_RADIO);
    vs_events_dispatch();
    assert(observer.calls == baseline + 3 && observer.changes == VS_MEDIA_CHANGED_RADIO);
    vs_media_backend_notify(VS_MEDIA_CHANGED_LOCAL);
    vs_media_deinit();
    vs_events_dispatch();
    assert(observer.calls == baseline + 3);
}

int main(void)
{
    test_event_delivery();
    test_invalid();
    test_registration();
    test_switches();
    test_audio_startup();
    test_catalogue_and_art();
    test_subscriptions();
    test_rebuild();
    puts("media_contract_test: PASS");
    return 0;
}
