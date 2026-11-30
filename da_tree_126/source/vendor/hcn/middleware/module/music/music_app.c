#include "dev_config.h"

#if MW_MUSIC_ENABLE

/**
 * @file music_app.c
 * @brief AWTK Music Player Application Controller implementation.
 *
 * This is the "brain" of the music player, coordinating:
 *   1. USB hotplug → trigger scan
 *   2. Scan complete → load playlist
 *   3. Playback events → update UI
 *   4. State persistence → last-memory resume
 *
 * Reference: Android LocalService.java (~2600 lines, collapsed here to ~500)
 *
 * Copyright (C) AutoChips Inc. All rights reserved.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "music_app.h"
#include "favorite_manager.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <pthread.h>
#include <time.h>

#ifndef AWTK_LINUX_FB
static uint64_t time_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}
#endif
#include <unistd.h>
#include <sys/stat.h>
#include <ctype.h>

#define STATE_FILE_DIR   "/data/music"
#define STATE_FILE_PATH  "/data/music/last_state.cfg"

static struct {
    music_app_state_t       state;
    MusicPlayerContext*     player;
    storage_device_state_t  devices[MAX_STORAGE_DEVICES];
    int                     device_count;
    music_app_ui_callback_t ui_cb;
    pthread_mutex_t         mutex;
    bool                    inited;

    uint64_t                last_prev_next_ms;

    int                     error_count;

    volatile bool           player_locked;

    volatile bool           is_async_stopping;

    uint32_t                auto_next_timer_id;

    uint32_t                save_timer_id;

    StrPtrArray             folder_paths;

    GroupArray              album_groups;
    GroupArray              artist_groups;

    uint8_t*                album_art_data;
    int                     album_art_size;
    char                    album_art_path[MUSIC_MAX_PATH_LEN];

    lrc_data_t              lyrics;
    char                    lyrics_path[MUSIC_MAX_PATH_LEN];
} s_app;

static void on_storage_event(const storage_device_info_t* info, void* user_data);
static void on_player_state(PlayerState state, void* user_data);
static void on_player_track(int index, const MusicInfo* info, void* user_data);
static void on_player_position(int position_ms, int duration_ms, void* user_data);
static void scan_device_async(int dev_idx);
static void build_folder_cache(void);
static void build_classification_cache(void);
static void load_lyrics_for_current(void);
static void load_album_art_for_current(void);
static void lrc_data_clear(lrc_data_t* lrc);

static int set_player_playlist_from_list(const MusicList* list) {
    if (!s_app.player || !list || list->count <= 0) return -1;

    TrackRef* refs = (TrackRef*)calloc(list->count, sizeof(TrackRef));
    if (!refs) return -1;

    int i;
    for (i = 0; i < list->count; i++) {
        refs[i].uid = list->items[i].uid;
        strncpy(refs[i].filepath, list->items[i].filepath,
                sizeof(refs[i].filepath) - 1);
    }

    int ret = hal_music_player_set_playlist_refs(s_app.player, refs, list->count);
    free(refs);
    return ret;
}


typedef struct {
    music_app_event_t event;
    int               int_param;
} ui_event_data_t;

static ret_t ui_event_dispatch(const idle_info_t* idle) {
    ui_event_data_t* data = (ui_event_data_t*)idle->ctx;
    if (data && s_app.ui_cb) {
        s_app.ui_cb(data->event, &data->int_param);
    }
    free(data);
    return RET_REMOVE;
}

static void post_ui_event(music_app_event_t event, int param) {
    ui_event_data_t* data = (ui_event_data_t*)calloc(1, sizeof(ui_event_data_t));
    if (data) {
        data->event = event;
        data->int_param = param;
        idle_queue(ui_event_dispatch, data);
    }
}

static void* async_stop_thread_func(void* arg) {
    bool do_stop = (arg != NULL);

    if (s_app.player) {
        hal_music_player_set_playlist_refs(s_app.player, NULL, 0);
    }

    if (do_stop) {
        printf("[music_app] async_stop: stopping player on detached thread...\n");
        music_app_stop();
        printf("[music_app] async_stop: player stopped.\n");
    }

    s_app.is_async_stopping = false;
    return NULL;
}

static void async_stop_player(void) {
    s_app.is_async_stopping = true;

    pthread_t tid;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&tid, &attr, async_stop_thread_func, (void*)(intptr_t)1) != 0) {
        printf("[music_app] async_stop: thread create failed, inline fallback\n");
        if (s_app.player)
            hal_music_player_set_playlist_refs(s_app.player, NULL, 0);
        music_app_stop();
        s_app.is_async_stopping = false;
    }
    pthread_attr_destroy(&attr);
}

static void get_volume_uuid(const char* dev_node, char* uuid_out, int uuid_sz) {
    uuid_out[0] = '\0';
    if (!dev_node || !dev_node[0]) return;

    char cmd[512];
    snprintf(cmd, sizeof(cmd), "blkid %s 2>/dev/null", dev_node);
    FILE* fp = popen(cmd, "r");
    if (!fp) return;

    char buf[512];
    if (fgets(buf, sizeof(buf), fp)) {
        char* p = strstr(buf, "UUID=\"");
        if (p) {
            p += 6;
            char* q = strchr(p, '"');
            if (q) {
                int len = q - p;
                if (len >= uuid_sz) len = uuid_sz - 1;
                memcpy(uuid_out, p, len);
                uuid_out[len] = '\0';
            }
        }
    }
    pclose(fp);
}

static void get_cache_db_path(const char* uuid, char* path_out, int path_sz) {
    if (uuid[0])
        snprintf(path_out, path_sz, "%s/cache_%s.db", STATE_FILE_DIR, uuid);
    else
        snprintf(path_out, path_sz, "%s/music_0.db", STATE_FILE_DIR);
}


static int find_device_by_mount(const char* mp) {
    int i;
    for (i = 0; i < s_app.device_count; i++) {
        if (strcmp(s_app.devices[i].mount_point, mp) == 0) {
            return i;
        }
    }
    return -1;
}

static int add_device(const storage_device_info_t* info) {
    if (s_app.device_count >= MAX_STORAGE_DEVICES) {
        fprintf(stderr, "[music_app] Max storage devices reached\n");
        return -1;
    }

    int idx = s_app.device_count;
    storage_device_state_t* dev = &s_app.devices[idx];

    memset(dev, 0, sizeof(*dev));
    dev->mounted = true;
    dev->type = info->type;
    snprintf(dev->mount_point, sizeof(dev->mount_point), "%s", info->mount_point);
    dev->music_list = hal_music_list_create(MUSIC_MAX_FILES);

    s_app.device_count++;
    return idx;
}

static void remove_device(int idx) {
    if (idx < 0 || idx >= s_app.device_count) return;

    storage_device_state_t* dev = &s_app.devices[idx];
    if (dev->music_list) {
        hal_music_list_destroy(dev->music_list);
        dev->music_list = NULL;
    }

    int i;
    for (i = idx; i < s_app.device_count - 1; i++) {
        s_app.devices[i] = s_app.devices[i + 1];
    }
    s_app.device_count--;

    if (s_app.state.current_device_idx >= s_app.device_count) {
        s_app.state.current_device_idx = s_app.device_count - 1;
    }
    if (s_app.state.current_device_idx < 0) {
        s_app.state.current_device_idx = 0;
    }
}

static void on_storage_event(const storage_device_info_t* info, void* user_data) {
    (void)user_data;

    pthread_mutex_lock(&s_app.mutex);

    if (info->event == STORAGE_EVENT_MOUNTED) {
        int idx = find_device_by_mount(info->mount_point);
        if (idx < 0) {
            idx = add_device(info);
        }
        if (idx >= 0) {
            s_app.devices[idx].mounted = true;
            printf("[music_app] Storage mounted: %s (idx=%d)\n",
                   info->mount_point, idx);

            get_volume_uuid(info->dev_node,
                            s_app.devices[idx].volume_uuid,
                            sizeof(s_app.devices[idx].volume_uuid));
            printf("[music_app] Volume UUID: '%s'\n",
                   s_app.devices[idx].volume_uuid);

            s_app.state.current_device_idx = idx;

            pthread_mutex_unlock(&s_app.mutex);

            post_ui_event(APP_EVENT_STORAGE_MOUNTED, idx);

            {
                char db_path[MUSIC_MAX_PATH_LEN];
                get_cache_db_path(s_app.devices[idx].volume_uuid,
                                  db_path, sizeof(db_path));

                MusicList* list = s_app.devices[idx].music_list;
                int loaded = hal_music_db_load(list, db_path);

                if (loaded > 0) {
                    printf("[music_app] Cache hit: %d tracks from %s\n",
                           list->count, db_path);

                    if (s_app.player) {
                        set_player_playlist_from_list(list);
                    }
                    post_ui_event(APP_EVENT_PLAYLIST_CHANGED, idx);

                    if (s_app.state.last_path[0] != '\0' && s_app.player) {
                        int i;
                        for (i = 0; i < list->count; i++) {
                            if (strcmp(list->items[i].filepath,
                                       s_app.state.last_path) == 0) {
                                printf("[music_app] Cache resume: track %d, pos %d ms\n",
                                       i, s_app.state.last_position_ms);
                                hal_music_player_play(s_app.player, i);
                                if (s_app.state.last_position_ms > 0) {
                                    hal_music_player_seek(s_app.player,
                                                      s_app.state.last_position_ms);
                                }
                                s_app.state.last_path[0] = '\0';
                                s_app.state.last_position_ms = 0;
                                break;
                            }
                        }
                    }

                    build_folder_cache();
                    build_classification_cache();
                } else {
                    printf("[music_app] Cache miss: no DB or empty for UUID '%s'\n",
                           s_app.devices[idx].volume_uuid);
                }
            }

            scan_device_async(idx);
            return;
        }
    } else if (info->event == STORAGE_EVENT_UNMOUNTED ||
               info->event == STORAGE_EVENT_EJECT) {
        int idx = find_device_by_mount(info->mount_point);
        if (idx >= 0) {
            printf("[music_app] Storage unmounted: %s (idx=%d)\n",
                   info->mount_point, idx);

            bool should_stop = false;
            if (idx == s_app.state.current_device_idx) {
                should_stop = true;
                if (s_app.state.current_info != NULL) {
                    if (strncmp(s_app.state.current_info->filepath,
                                info->mount_point,
                                strlen(info->mount_point)) != 0) {
                        should_stop = false;
                    }
                }
                if (should_stop) {
                    s_app.state.current_info = NULL;
                    s_app.lyrics_path[0] = '\0';
                    lrc_data_clear(&s_app.lyrics);
                }
            }

            remove_device(idx);


            pthread_mutex_unlock(&s_app.mutex);

            post_ui_event(APP_EVENT_STORAGE_UNMOUNTED, idx);

            async_stop_player();
            return;
        }
    }

    pthread_mutex_unlock(&s_app.mutex);
}

typedef struct {
    int dev_idx;
    int resume_idx;
    int resume_pos_ms;
    MusicList* scan_list;
} scan_done_data_t;

static ret_t scan_done_main_thread_handler(const idle_info_t* idle) {
    scan_done_data_t* sd = (scan_done_data_t*)idle->ctx;
    if (!sd) return RET_REMOVE;

    int dev_idx = sd->dev_idx;
    int resume_idx = sd->resume_idx;
    int resume_pos_ms = sd->resume_pos_ms;
    MusicList* scan_list = sd->scan_list;
    free(sd);

    if (dev_idx < 0 || dev_idx >= s_app.device_count) {
        if (scan_list) hal_music_list_destroy(scan_list);
        return RET_REMOVE;
    }
    if (dev_idx != s_app.state.current_device_idx) {
        if (scan_list) hal_music_list_destroy(scan_list);
        return RET_REMOVE;
    }

    storage_device_state_t* dev = &s_app.devices[dev_idx];

    if (scan_list) {
        if (scan_list->count > 0 && dev->music_list) {
            hal_music_list_swap_contents(dev->music_list, scan_list);
            printf("[music_app] Atomic swap: %d tracks from scan_list → dev->music_list\n",
                   dev->music_list->count);

            if (s_app.state.current_info != NULL && s_app.player) {
                int cur_idx = hal_music_player_get_current_index(s_app.player);
                if (cur_idx >= 0 && cur_idx < dev->music_list->count) {
                    s_app.state.current_info = &dev->music_list->items[cur_idx];
                } else {
                    s_app.state.current_info = NULL;
                }
            }
        }
        hal_music_list_destroy(scan_list);
        scan_list = NULL;
    }

    if (!dev->music_list || dev->music_list->count == 0) return RET_REMOVE;

    if (s_app.player) {
        set_player_playlist_from_list(dev->music_list);
    }
    post_ui_event(APP_EVENT_PLAYLIST_CHANGED, dev_idx);

    if (resume_idx >= 0 && s_app.player) {
        printf("[music_app] Resuming on main thread: track %d, position %d ms\n",
               resume_idx, resume_pos_ms);
        hal_music_player_play(s_app.player, resume_idx);
        if (resume_pos_ms > 0) {
            hal_music_player_seek(s_app.player, resume_pos_ms);
        }
        s_app.state.last_path[0] = '\0';
        s_app.state.last_position_ms = 0;
    }

    return RET_REMOVE;
}

typedef struct {
    int dev_idx;
    int scan_generation;
    char volume_uuid[64];
} scan_task_t;

typedef struct {
    int dev_idx;
    bool first_batch_sent;
} scan_progress_ctx_t;

static int s_last_pushed_count = 0;

static ret_t incremental_playlist_handler(const idle_info_t* idle) {
    int dev_idx = (int)(intptr_t)idle->ctx;
    if (dev_idx < 0 || dev_idx >= s_app.device_count) return RET_REMOVE;
    if (dev_idx != s_app.state.current_device_idx) return RET_REMOVE;

    storage_device_state_t* dev = &s_app.devices[dev_idx];
    if (!dev->music_list || dev->music_list->count == 0) return RET_REMOVE;

    if (dev->music_list->count == s_last_pushed_count) return RET_REMOVE;
    s_last_pushed_count = dev->music_list->count;

    if (s_app.player) {
        set_player_playlist_from_list(dev->music_list);
    }

    if (!dev->scan_done && s_last_pushed_count <= SCAN_PROGRESS_INTERVAL) {
        printf("[music_app] First batch %d tracks → PLAYLIST_CHANGED\n",
               s_last_pushed_count);
        post_ui_event(APP_EVENT_PLAYLIST_CHANGED, dev_idx);
    } else {
        post_ui_event(APP_EVENT_SCAN_PROGRESS, dev_idx);
    }
    return RET_REMOVE;
}

static int scan_progress_cb(int current_count, void *ctx) {
    scan_progress_ctx_t *pctx = (scan_progress_ctx_t *)ctx;
    if (!pctx) return 0;

    idle_queue(incremental_playlist_handler, (void*)(intptr_t)pctx->dev_idx);

    if (!pctx->first_batch_sent) {
        pctx->first_batch_sent = true;
        printf("[music_app] First %d tracks pushed to UI\n", current_count);
    }

    return 0;
}

static void* scan_thread_func(void* arg) {
    scan_task_t* task = (scan_task_t*)arg;
    int dev_idx = task->dev_idx;
    int my_generation = task->scan_generation;
    char task_uuid[64];
    snprintf(task_uuid, sizeof(task_uuid), "%s", task->volume_uuid);
    free(task);

    s_last_pushed_count = 0;

    pthread_mutex_lock(&s_app.mutex);
    if (dev_idx < 0 || dev_idx >= s_app.device_count) {
        pthread_mutex_unlock(&s_app.mutex);
        return NULL;
    }

    storage_device_state_t* dev = &s_app.devices[dev_idx];

    if (dev->scan_generation != my_generation) {
        printf("[music_app] Scan thread superseded (gen %d vs %d), exiting\n",
               my_generation, dev->scan_generation);
        pthread_mutex_unlock(&s_app.mutex);
        return NULL;
    }

    dev->scanning = true;
    dev->scan_done = false;
    dev->id3_done = false;

    char path[STORAGE_PATH_MAX];
    snprintf(path, sizeof(path), "%s", dev->mount_point);
    MusicList* list = dev->music_list;

    bool cache_was_loaded = (list && list->count > 0);
    MusicList* scan_list = NULL;

    if (cache_was_loaded) {
        scan_list = hal_music_list_create(MUSIC_MAX_FILES);
        if (!scan_list) {
            printf("[music_app] WARN: temp list alloc failed, scanning in-place\n");
            cache_was_loaded = false;
        } else {
            list = scan_list;
            printf("[music_app] Cache-hit path: scanning into temp list "
                   "(dev->music_list has %d cached tracks)\n",
                   dev->music_list->count);
        }
    }
    pthread_mutex_unlock(&s_app.mutex);

    post_ui_event(APP_EVENT_SCAN_STARTED, dev_idx);


    printf("[music_app] Scanning %s (gen=%d) ...\n", path, my_generation);

    scan_progress_ctx_t progress_ctx;
    progress_ctx.dev_idx = dev_idx;
    progress_ctx.first_batch_sent = false;

    {
        char cache_path[MUSIC_MAX_PATH_LEN];
        get_cache_db_path(task_uuid, cache_path, sizeof(cache_path));
        hal_music_scan_set_cache(cache_path);
    }

    int scan_ret = hal_music_scan_directory_cancellable(
        list, path,
        &dev->scan_generation,
        my_generation,
        cache_was_loaded ? NULL : scan_progress_cb,
        cache_was_loaded ? NULL : &progress_ctx);

    hal_music_scan_set_cache(NULL);

    if (scan_ret == -2) {
        printf("[music_app] Scan cancelled for %s (gen=%d)\n", path, my_generation);
        if (scan_list) hal_music_list_destroy(scan_list);
        pthread_mutex_lock(&s_app.mutex);
        if (dev_idx < s_app.device_count) {
            s_app.devices[dev_idx].scanning = false;
        }
        pthread_mutex_unlock(&s_app.mutex);
        return NULL;
    }

    pthread_mutex_lock(&s_app.mutex);
    if (dev_idx >= s_app.device_count) {
        printf("[music_app] Scan results discarded (device %d removed, count=%d)\n",
               dev_idx, s_app.device_count);
        if (scan_list) hal_music_list_destroy(scan_list);
        pthread_mutex_unlock(&s_app.mutex);
        return NULL;
    }
    if (s_app.devices[dev_idx].scan_generation != my_generation) {
        printf("[music_app] Scan results discarded (superseded gen %d vs %d)\n",
               my_generation, s_app.devices[dev_idx].scan_generation);
        s_app.devices[dev_idx].scanning = false;
        if (scan_list) hal_music_list_destroy(scan_list);
        pthread_mutex_unlock(&s_app.mutex);
        return NULL;
    }
    pthread_mutex_unlock(&s_app.mutex);

    char db_path[MUSIC_MAX_PATH_LEN];
    mkdir(STATE_FILE_DIR, 0755);
    get_cache_db_path(task_uuid, db_path, sizeof(db_path));
    hal_music_db_save(list, db_path);
    printf("[music_app] Cache saved: %d tracks → %s\n", list->count, db_path);

    pthread_mutex_lock(&s_app.mutex);
    if (dev_idx < s_app.device_count) {
        dev = &s_app.devices[dev_idx];
        dev->scanning = false;
        dev->scan_done = true;
        dev->id3_done = true;
    }
    pthread_mutex_unlock(&s_app.mutex);

    printf("[music_app] Scan complete: %d files in %s\n", list->count, path);


    build_folder_cache();

    build_classification_cache();

    favorite_validate(list);

    pthread_mutex_lock(&s_app.mutex);
    bool is_current = (dev_idx == s_app.state.current_device_idx);
    pthread_mutex_unlock(&s_app.mutex);

    if (is_current && list->count > 0) {
        scan_done_data_t* sd = (scan_done_data_t*)calloc(1, sizeof(scan_done_data_t));
        if (sd) {
            sd->dev_idx = dev_idx;
            sd->resume_idx = -1;
            sd->resume_pos_ms = 0;
            sd->scan_list = scan_list;

            if (s_app.state.last_path[0] != '\0') {
                int i;
                for (i = 0; i < list->count; i++) {
                    if (strcmp(list->items[i].filepath, s_app.state.last_path) == 0) {
                        sd->resume_idx = i;
                        sd->resume_pos_ms = s_app.state.last_position_ms;
                        break;
                    }
                }
            }

            idle_queue(scan_done_main_thread_handler, sd);
            scan_list = NULL;
        }
    }

    if (scan_list) {
        hal_music_list_destroy(scan_list);
    }

    post_ui_event(APP_EVENT_SCAN_FINISHED, dev_idx);
    return NULL;
}

static void scan_device_async(int dev_idx) {
    scan_task_t* task = (scan_task_t*)calloc(1, sizeof(scan_task_t));
    if (!task) return;

    task->dev_idx = dev_idx;

    pthread_mutex_lock(&s_app.mutex);
    if (dev_idx >= 0 && dev_idx < s_app.device_count) {
        s_app.devices[dev_idx].scan_generation++;
        task->scan_generation = s_app.devices[dev_idx].scan_generation;
        snprintf(task->volume_uuid, sizeof(task->volume_uuid), "%s",
                 s_app.devices[dev_idx].volume_uuid);
    }
    pthread_mutex_unlock(&s_app.mutex);

    pthread_t t;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_create(&t, &attr, scan_thread_func, task);
    pthread_attr_destroy(&attr);
}

static ret_t delayed_auto_next_cb(const timer_info_t* timer) {
    (void)timer;
    s_app.auto_next_timer_id = TK_INVALID_ID;
    if (s_app.player) {
        hal_music_player_next(s_app.player);
    }
    return RET_REMOVE;
}

static ret_t periodic_save_cb(const timer_info_t* timer) {
    (void)timer;
    music_app_save_state();
    return RET_REPEAT;
}


static ret_t player_state_idle_handler(const idle_info_t* idle) {
    PlayerState state = (PlayerState)(intptr_t)idle->ctx;

    if (state == PLAYER_STATE_ERROR) {
        s_app.player_locked = false;
        s_app.error_count++;
        if (s_app.error_count >= 3) {
            printf("[music_app] 3 consecutive errors, triggering rescan\n");
            s_app.error_count = 0;
            post_ui_event(APP_EVENT_ERROR, 0);
            if (s_app.auto_next_timer_id != TK_INVALID_ID) {
                timer_remove(s_app.auto_next_timer_id);
                s_app.auto_next_timer_id = TK_INVALID_ID;
            }
            music_app_rescan();
        } else {
            printf("[music_app] Play error, auto-skip to next (err_count=%d)\n",
                   s_app.error_count);
            post_ui_event(APP_EVENT_ERROR, 0);
            if (s_app.auto_next_timer_id != TK_INVALID_ID) {
                timer_remove(s_app.auto_next_timer_id);
                s_app.auto_next_timer_id = TK_INVALID_ID;
            }
            s_app.auto_next_timer_id = timer_add(delayed_auto_next_cb, NULL, 500);
        }
        return RET_REMOVE;
    }

    if (state == PLAYER_STATE_TRACK_FINISHED) {
        printf("[music_app] Track finished, auto-next via main thread\n");
        music_app_next();
        return RET_REMOVE;
    }

    if (state == PLAYER_STATE_PLAYING) {
        s_app.error_count = 0;
        s_app.player_locked = false;
    }

    if (state == PLAYER_STATE_STOPPED) {
        pthread_mutex_lock(&s_app.mutex);
        s_app.state.last_position_ms = 0;
        s_app.state.current_position_ms = 0;
        int dev_idx = s_app.state.current_device_idx;
        bool has_playlist = (dev_idx >= 0 && dev_idx < s_app.device_count &&
                             s_app.devices[dev_idx].music_list != NULL &&
                             s_app.devices[dev_idx].music_list->count > 0);
        pthread_mutex_unlock(&s_app.mutex);

        if (s_app.auto_next_timer_id != TK_INVALID_ID) {
            timer_remove(s_app.auto_next_timer_id);
            s_app.auto_next_timer_id = TK_INVALID_ID;
        }
        if (has_playlist) {
            s_app.auto_next_timer_id = timer_add(delayed_auto_next_cb, NULL, 1000);
        }
    }

    if (state == PLAYER_STATE_PAUSED || state == PLAYER_STATE_STOPPED) {
        music_app_save_state();
    }

    post_ui_event(APP_EVENT_STATE_CHANGED, (int)state);
    return RET_REMOVE;
}

static void on_player_state(PlayerState state, void* user_data) {
    (void)user_data;
    pthread_mutex_lock(&s_app.mutex);
    s_app.state.player_state = state;
    pthread_mutex_unlock(&s_app.mutex);

    idle_queue(player_state_idle_handler, (void*)(intptr_t)state);
}

static ret_t track_changed_load_media_idle(const idle_info_t* idle) {
    (void)idle;
    load_album_art_for_current();
    load_lyrics_for_current();
    return RET_REMOVE;
}

static void on_player_track(int index, const MusicInfo* info, void* user_data) {
    (void)user_data;
    (void)info;

    pthread_mutex_lock(&s_app.mutex);

    s_app.state.current_info = NULL;
    if (s_app.player) {
        const TrackRef* ref = hal_music_player_get_track_ref(s_app.player, index);
        if (ref) {
            int dev_idx = s_app.state.current_device_idx;
            if (dev_idx >= 0 && dev_idx < s_app.device_count) {
                storage_device_state_t* dev = &s_app.devices[dev_idx];
                if (dev->music_list) {
                    if (s_app.state.playlist_type == PLAYLIST_TYPE_DEVICE &&
                        index >= 0 && index < dev->music_list->count) {
                        s_app.state.current_info = &dev->music_list->items[index];
                    } else {
                        int i;
                        for (i = 0; i < dev->music_list->count; i++) {
                            if (strcmp(dev->music_list->items[i].filepath,
                                       ref->filepath) == 0) {
                                s_app.state.current_info = &dev->music_list->items[i];
                                break;
                            }
                        }
                    }
                }
            }
        }
    }

    pthread_mutex_unlock(&s_app.mutex);

    idle_queue(track_changed_load_media_idle, NULL);

    post_ui_event(APP_EVENT_TRACK_CHANGED, index);
}

static void on_player_position(int position_ms, int duration_ms, void* user_data) {
    (void)user_data;
    pthread_mutex_lock(&s_app.mutex);
    s_app.state.current_position_ms = position_ms;
    if (duration_ms > 0) {
        s_app.state.current_duration_ms = duration_ms;
    }
    pthread_mutex_unlock(&s_app.mutex);
    post_ui_event(APP_EVENT_POSITION_CHANGED, position_ms);
}


int music_app_init(music_app_ui_callback_t ui_cb) {
    if (s_app.inited) {
        fprintf(stderr, "[music_app] Already initialized\n");
        return -1;
    }

    pthread_mutex_init(&s_app.mutex, NULL);
    memset(&s_app.state, 0, sizeof(s_app.state));
    s_app.player = NULL;
    memset(s_app.devices, 0, sizeof(s_app.devices));
    s_app.device_count = 0;
    s_app.ui_cb = ui_cb;
    s_app.state.play_mode = PLAY_MODE_REPEAT_ALL;
    s_app.state.current_device_idx = -1;
    s_app.auto_next_timer_id = TK_INVALID_ID;
    s_app.save_timer_id = TK_INVALID_ID;
    s_app.error_count = 0;
    s_app.player_locked = false;
    s_app.last_prev_next_ms = 0;
    s_app.folder_paths.count = 0;
    s_app.album_groups.count = 0;
    s_app.artist_groups.count = 0;

    StrPtrArray_init(&s_app.folder_paths, 64);
    GroupArray_init(&s_app.album_groups, 32);
    GroupArray_init(&s_app.artist_groups, 32);
    s_app.album_art_data = NULL;
    s_app.album_art_size = 0;
    s_app.album_art_path[0] = '\0';
    memset(&s_app.lyrics, 0, sizeof(s_app.lyrics));
    s_app.lyrics_path[0] = '\0';
    s_app.state.playlist_type = PLAYLIST_TYPE_DEVICE;

    s_app.player = hal_music_player_create();
    if (!s_app.player) {
        fprintf(stderr, "[music_app] Failed to create player\n");
    } else {
        hal_music_player_set_state_callback(s_app.player, on_player_state, NULL);
        hal_music_player_set_track_callback(s_app.player, on_player_track, NULL);
        hal_music_player_set_position_callback(s_app.player, on_player_position, NULL);
        hal_music_player_set_mode(s_app.player, s_app.state.play_mode);
    }

    if (usb_monitor_start(on_storage_event, NULL) != 0) {
        fprintf(stderr, "[music_app] WARNING: USB monitor failed to start. "
                "Hot-plug detection will not work. Check permissions.\n");
    }

    usb_monitor_scan_existing(on_storage_event, NULL);

    favorite_init(NULL);

    music_app_restore_state();

    s_app.save_timer_id = timer_add(periodic_save_cb, NULL, 30000);

    s_app.inited = true;
    printf("[music_app] Initialized, %d devices found\n", s_app.device_count);
    return 0;
}

void music_app_deinit(void) {
    if (!s_app.inited) return;

    music_app_save_state();

    if (s_app.auto_next_timer_id != TK_INVALID_ID) {
        timer_remove(s_app.auto_next_timer_id);
        s_app.auto_next_timer_id = TK_INVALID_ID;
    }
    if (s_app.save_timer_id != TK_INVALID_ID) {
        timer_remove(s_app.save_timer_id);
        s_app.save_timer_id = TK_INVALID_ID;
    }

    usb_monitor_stop();

    if (s_app.player) {
        hal_music_player_destroy(s_app.player);
        s_app.player = NULL;
    }

    favorite_deinit();

    if (s_app.album_art_data) {
        free(s_app.album_art_data);
        s_app.album_art_data = NULL;
    }

    if (s_app.lyrics.lines) {
        free(s_app.lyrics.lines);
        s_app.lyrics.lines = NULL;
    }

    {
        int fi;
        for (fi = 0; fi < s_app.folder_paths.count; fi++) {
            free(s_app.folder_paths.items[fi]);
        }
        StrPtrArray_destroy(&s_app.folder_paths);
    }

    {
        int gi;
        for (gi = 0; gi < s_app.album_groups.count; gi++) {
            MusicPtrArray_destroy(&s_app.album_groups.items[gi].items);
        }
        GroupArray_destroy(&s_app.album_groups);

        for (gi = 0; gi < s_app.artist_groups.count; gi++) {
            MusicPtrArray_destroy(&s_app.artist_groups.items[gi].items);
        }
        GroupArray_destroy(&s_app.artist_groups);
    }

    int i;
    for (i = 0; i < s_app.device_count; i++) {
        if (s_app.devices[i].music_list) {
            hal_music_list_destroy(s_app.devices[i].music_list);
        }
    }

    pthread_mutex_destroy(&s_app.mutex);
    memset(&s_app, 0, sizeof(s_app));

    printf("[music_app] Deinitialized\n");
}

const music_app_state_t* music_app_get_state(void) {
    return &s_app.state;
}

typedef struct {
    MusicPlayerContext* player;
    int index;
} play_async_ctx_t;

static void* play_async_worker(void* arg) {
    play_async_ctx_t* pa = (play_async_ctx_t*)arg;
    if (pa) {
        hal_music_player_play(pa->player, pa->index);
        free(pa);
    }
    return NULL;
}

void music_app_play(int index) {
    if (!s_app.player) return;

    play_async_ctx_t* pa = (play_async_ctx_t*)calloc(1, sizeof(play_async_ctx_t));
    if (!pa) return;
    pa->player = s_app.player;
    pa->index = index;

    pthread_t tid;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&tid, &attr, play_async_worker, pa) != 0) {
        hal_music_player_play(s_app.player, index);
        free(pa);
    }
    pthread_attr_destroy(&attr);
}

void music_app_pause(void) {
    if (s_app.player) {
        hal_music_player_pause(s_app.player);
    }
}

void music_app_resume(void) {
    if (s_app.player) {
        hal_music_player_resume(s_app.player);
    }
}

void music_app_stop(void) {
    if (s_app.player) {
        s_app.player_locked = false;
        hal_music_player_stop(s_app.player);
    }
}

#define PREV_NEXT_DEBOUNCE_MS 500

void music_app_next(void) {
    uint64_t now = (uint64_t)time_now_ms();
    if (now > 0 && (now - s_app.last_prev_next_ms) < PREV_NEXT_DEBOUNCE_MS) {
        return;
    }
    s_app.last_prev_next_ms = now;
    if (s_app.player) {
        hal_music_player_next(s_app.player);
    }
}

void music_app_prev(void) {
    uint64_t now = (uint64_t)time_now_ms();
    if (now > 0 && (now - s_app.last_prev_next_ms) < PREV_NEXT_DEBOUNCE_MS) {
        return;
    }
    s_app.last_prev_next_ms = now;
    if (s_app.player) {
        hal_music_player_prev(s_app.player);
    }
}

void music_app_seek(int position_ms) {
    if (s_app.player) {
        hal_music_player_seek(s_app.player, position_ms);
    }
}


void music_app_seek_forward(int step_ms) {
    if (!s_app.player) return;
    if (step_ms <= 0) step_ms = MUSIC_APP_SEEK_STEP_MS;

    pthread_mutex_lock(&s_app.mutex);
    int pos = s_app.state.current_position_ms;
    int dur = s_app.state.current_duration_ms;
    pthread_mutex_unlock(&s_app.mutex);

    if (dur <= 0) return;

    int target = pos + step_ms;
    if (target > dur) target = dur;
    hal_music_player_seek(s_app.player, target);
}

void music_app_seek_backward(int step_ms) {
    if (!s_app.player) return;
    if (step_ms <= 0) step_ms = MUSIC_APP_SEEK_STEP_MS;

    pthread_mutex_lock(&s_app.mutex);
    int pos = s_app.state.current_position_ms;
    pthread_mutex_unlock(&s_app.mutex);

    int target = pos - step_ms;
    if (target < 0) target = 0;
    hal_music_player_seek(s_app.player, target);
}


bool music_app_is_player_locked(void) {
    return s_app.player_locked;
}

int music_app_safe_play(int index) {
    if (s_app.player_locked) return -1;
    music_app_play(index);
    return 0;
}

int music_app_safe_next(void) {
    if (s_app.player_locked) return -1;
    music_app_next();
    return 0;
}

int music_app_safe_prev(void) {
    if (s_app.player_locked) return -1;
    music_app_prev();
    return 0;
}

void music_app_toggle_play_pause(void) {
    if (!s_app.player) return;
    PlayerState st = hal_music_player_get_state(s_app.player);
    if (st == PLAYER_STATE_PLAYING) {
        music_app_pause();
    } else if (st == PLAYER_STATE_PAUSED) {
        music_app_resume();
    } else {
        music_app_play(-1);
    }
}

void music_app_set_play_mode(PlayMode mode) {
    pthread_mutex_lock(&s_app.mutex);
    s_app.state.play_mode = mode;
    pthread_mutex_unlock(&s_app.mutex);
    if (s_app.player) {
        hal_music_player_set_mode(s_app.player, mode);
    }
}

void music_app_cycle_play_mode(void) {
    PlayMode cur = s_app.state.play_mode;
    PlayMode next = (PlayMode)((cur + 1) % 4);
    music_app_set_play_mode(next);
}

int music_app_get_playlist_count(void) {
    if (s_app.player) {
        return hal_music_player_get_playlist_count(s_app.player);
    }
    int dev_idx = s_app.state.current_device_idx;
    if (dev_idx < 0 || dev_idx >= s_app.device_count) return 0;
    storage_device_state_t* dev = &s_app.devices[dev_idx];
    return (dev->music_list) ? dev->music_list->count : 0;
}

const MusicInfo* music_app_get_track_info(int index) {

    int dev_idx = s_app.state.current_device_idx;
    if (dev_idx < 0 || dev_idx >= s_app.device_count) return NULL;

    storage_device_state_t* dev = &s_app.devices[dev_idx];
    if (!dev->music_list) return NULL;

    if (s_app.state.playlist_type == PLAYLIST_TYPE_DEVICE) {
        if (index >= 0 && index < dev->music_list->count) {
            return &dev->music_list->items[index];
        }
        return NULL;
    }

    const TrackRef* ref = hal_music_player_get_track_ref(s_app.player, index);
    if (!ref) return NULL;

    int i;
    for (i = 0; i < dev->music_list->count; i++) {
        if (strcmp(dev->music_list->items[i].filepath, ref->filepath) == 0) {
            return &dev->music_list->items[i];
        }
    }
    return NULL;
}

int music_app_get_current_index(void) {
    return s_app.player ? hal_music_player_get_current_index(s_app.player) : -1;
}

int music_app_get_device_count(void) {
    return s_app.device_count;
}

const storage_device_state_t* music_app_get_device(int idx) {
    if (idx >= 0 && idx < s_app.device_count) {
        return &s_app.devices[idx];
    }
    return NULL;
}

void music_app_switch_device(int idx) {
    if (idx < 0 || idx >= s_app.device_count) return;

    pthread_mutex_lock(&s_app.mutex);
    s_app.state.current_device_idx = idx;
    storage_device_state_t* dev = &s_app.devices[idx];
    pthread_mutex_unlock(&s_app.mutex);

    music_app_stop();

    if (dev->scan_done && dev->music_list && dev->music_list->count > 0) {
        set_player_playlist_from_list(dev->music_list);
        s_app.state.playlist_type = PLAYLIST_TYPE_DEVICE;
        post_ui_event(APP_EVENT_PLAYLIST_CHANGED, idx);
    } else if (!dev->scanning) {
        scan_device_async(idx);
    }
}

void music_app_rescan(void) {
    int idx = s_app.state.current_device_idx;
    if (idx >= 0 && idx < s_app.device_count) {
        music_app_stop();
        scan_device_async(idx);
    }
}


void music_app_save_state(void) {
    mkdir(STATE_FILE_DIR, 0755);
    FILE* fp = fopen(STATE_FILE_PATH, "w");
    if (!fp) return;

    pthread_mutex_lock(&s_app.mutex);
    fprintf(fp, "play_mode=%d\n", (int)s_app.state.play_mode);
    fprintf(fp, "device_idx=%d\n", s_app.state.current_device_idx);

    if (s_app.state.current_info) {
        fprintf(fp, "last_path=%s\n", s_app.state.current_info->filepath);
        fprintf(fp, "last_position=%d\n", s_app.state.current_position_ms);
    } else if (s_app.state.last_path[0]) {
        fprintf(fp, "last_path=%s\n", s_app.state.last_path);
        fprintf(fp, "last_position=%d\n", s_app.state.last_position_ms);
    }
    pthread_mutex_unlock(&s_app.mutex);

    fclose(fp);
    printf("[music_app] State saved\n");
}

void music_app_restore_state(void) {
    FILE* fp = fopen(STATE_FILE_PATH, "r");
    if (!fp) return;

    char line[1024];
    while (fgets(line, sizeof(line), fp)) {
        char* nl = strchr(line, '\n');
        if (nl) *nl = '\0';

        if (strncmp(line, "play_mode=", 10) == 0) {
            int m = atoi(line + 10);
            if (m >= 0 && m <= 3) {
                s_app.state.play_mode = (PlayMode)m;
                if (s_app.player) {
                    hal_music_player_set_mode(s_app.player, s_app.state.play_mode);
                }
            }
        } else if (strncmp(line, "device_idx=", 11) == 0) {
        } else if (strncmp(line, "last_path=", 10) == 0) {
            snprintf(s_app.state.last_path, sizeof(s_app.state.last_path),
                     "%s", line + 10);
        } else if (strncmp(line, "last_position=", 14) == 0) {
            s_app.state.last_position_ms = atoi(line + 14);
        }
    }
    fclose(fp);
    printf("[music_app] State restored: mode=%d last=%s\n",
           s_app.state.play_mode, s_app.state.last_path);
}


bool music_app_toggle_favorite(void) {
    const music_app_state_t* st = music_app_get_state();
    if (!st->current_info) return false;

    bool result = favorite_toggle(st->current_info);
    post_ui_event(APP_EVENT_FAVORITE_CHANGED, result ? 1 : 0);
    favorite_save();
    return result;
}

bool music_app_is_favorite(void) {
    const music_app_state_t* st = music_app_get_state();
    if (!st->current_info) return false;
    return favorite_contains(st->current_info->filepath);
}

int music_app_get_favorite_count(void) {
    int count = 0;
    favorite_get_list(&count);
    return count;
}

const MusicInfo* music_app_get_favorite_list(int* out_count) {
    return favorite_get_list(out_count);
}


static int str_ptr_cmp(const void* a, const void* b) {
    const char* sa = *(const char* const*)a;
    const char* sb = *(const char* const*)b;
    return strcmp(sa, sb);
}

static void build_folder_cache(void) {
    pthread_mutex_lock(&s_app.mutex);

    int i;
    for (i = 0; i < s_app.folder_paths.count; i++) {
        free(s_app.folder_paths.items[i]);
    }
    StrPtrArray_clear(&s_app.folder_paths);

    int dev_idx = s_app.state.current_device_idx;
    if (dev_idx < 0 || dev_idx >= s_app.device_count) {
        pthread_mutex_unlock(&s_app.mutex);
        return;
    }

    storage_device_state_t* dev = &s_app.devices[dev_idx];
    if (!dev->music_list) {
        pthread_mutex_unlock(&s_app.mutex);
        return;
    }

    MusicList* list = dev->music_list;


    char** all_dirs = (char**)malloc(list->count * sizeof(char*));
    int dir_count = 0;

    for (i = 0; i < list->count; i++) {
        char dir[MUSIC_MAX_PATH_LEN];
        snprintf(dir, sizeof(dir), "%s", list->items[i].filepath);
        char* slash = strrchr(dir, '/');
        if (slash && slash != dir) {
            *slash = '\0';
        } else {
            continue;
        }

        snprintf(list->items[i].folder_path, sizeof(list->items[i].folder_path),
                 "%s", dir);
        list->items[i].folder_index = i;

        if (all_dirs) {
            all_dirs[dir_count] = strdup(dir);
            if (all_dirs[dir_count]) dir_count++;
        }
    }

    if (all_dirs && dir_count > 1) {
        qsort(all_dirs, dir_count, sizeof(char*), str_ptr_cmp);
    }

    const char* last_kept = NULL;
    for (i = 0; i < dir_count; i++) {
        if (last_kept == NULL || strcmp(all_dirs[i], last_kept) != 0) {
            StrPtrArray_push(&s_app.folder_paths, (const char**)&all_dirs[i]);
            last_kept = all_dirs[i];
        } else {
            free(all_dirs[i]);
        }
    }

    free(all_dirs);

    printf("[music_app] Built folder cache: %d unique folders\n", s_app.folder_paths.count);
    pthread_mutex_unlock(&s_app.mutex);
}

void music_app_get_folder_list(const char*** out_folders, int* out_count) {
    if (s_app.folder_paths.count == 0) {
        build_folder_cache();
    }
    if (out_folders) *out_folders = (const char**)s_app.folder_paths.items;
    if (out_count) *out_count = s_app.folder_paths.count;
}

void music_app_play_folder(const char* folder_path) {
    if (!folder_path || !s_app.player) return;

    int dev_idx = s_app.state.current_device_idx;
    if (dev_idx < 0 || dev_idx >= s_app.device_count) return;

    storage_device_state_t* dev = &s_app.devices[dev_idx];
    if (!dev->music_list) return;

    MusicList* src = dev->music_list;
    int folder_len = (int)strlen(folder_path);

    MusicList* folder_list = hal_music_list_create(src->count);
    if (!folder_list) return;

    int i;
    for (i = 0; i < src->count; i++) {
        if (strncmp(src->items[i].filepath, folder_path, folder_len) == 0
            && src->items[i].filepath[folder_len] == '/') {
            const char* rest = src->items[i].filepath + folder_len + 1;
            if (strchr(rest, '/') == NULL) {
                hal_music_list_append(folder_list, &src->items[i]);
            }
        }
    }

    if (folder_list->count == 0) {
        printf("[music_app] No files found in folder: %s\n", folder_path);
        hal_music_list_destroy(folder_list);
        return;
    }

    hal_music_player_set_playlist(s_app.player, folder_list);

    pthread_mutex_lock(&s_app.mutex);
    s_app.state.playlist_type = PLAYLIST_TYPE_FOLDER;
    pthread_mutex_unlock(&s_app.mutex);

    post_ui_event(APP_EVENT_PLAYLIST_CHANGED, dev_idx);

    music_app_play(0);

    hal_music_list_destroy(folder_list);
}


static bool str_contains_ci(const char* haystack, const char* needle) {
    if (!haystack || !needle) return false;
    if (needle[0] == '\0') return true;

    int hlen = (int)strlen(haystack);
    int nlen = (int)strlen(needle);
    if (nlen > hlen) return false;

    int i, j;
    for (i = 0; i <= hlen - nlen; i++) {
        bool match = true;
        for (j = 0; j < nlen; j++) {
            if (tolower((unsigned char)haystack[i + j]) !=
                tolower((unsigned char)needle[j])) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

int music_app_search(const char* keyword, const MusicInfo** results, int max_results) {
    if (!keyword || !results || max_results <= 0) return 0;

    int dev_idx = s_app.state.current_device_idx;
    if (dev_idx < 0 || dev_idx >= s_app.device_count) return 0;

    storage_device_state_t* dev = &s_app.devices[dev_idx];
    if (!dev->music_list) return 0;

    MusicList* list = dev->music_list;
    int found = 0;
    int i;
    for (i = 0; i < list->count && found < max_results; i++) {
        const MusicInfo* info = &list->items[i];
        if (str_contains_ci(info->title, keyword) ||
            str_contains_ci(info->artist, keyword) ||
            str_contains_ci(info->album, keyword) ||
            str_contains_ci(info->filename, keyword)) {
            results[found++] = info;
        }
    }
    return found;
}


static music_group_t* find_or_create_group(GroupArray* arr, const char* key) {
    int i;
    const char* effective_key = (key && key[0]) ? key : "Unknown";

    for (i = 0; i < arr->count; i++) {
        if (strcmp(arr->items[i].key, effective_key) == 0) {
            return &arr->items[i];
        }
    }

    music_group_t new_group;
    memset(&new_group, 0, sizeof(new_group));
    snprintf(new_group.key, sizeof(new_group.key), "%s", effective_key);
    MusicPtrArray_init(&new_group.items, 16);

    if (GroupArray_push(arr, &new_group) != 0) {
        MusicPtrArray_destroy(&new_group.items);
        return NULL;
    }
    return &arr->items[arr->count - 1];
}

static void build_classification_cache(void) {
    pthread_mutex_lock(&s_app.mutex);

    int i;
    for (i = 0; i < s_app.album_groups.count; i++) {
        MusicPtrArray_destroy(&s_app.album_groups.items[i].items);
    }
    GroupArray_clear(&s_app.album_groups);

    for (i = 0; i < s_app.artist_groups.count; i++) {
        MusicPtrArray_destroy(&s_app.artist_groups.items[i].items);
    }
    GroupArray_clear(&s_app.artist_groups);

    int dev_idx = s_app.state.current_device_idx;
    if (dev_idx < 0 || dev_idx >= s_app.device_count) {
        pthread_mutex_unlock(&s_app.mutex);
        return;
    }

    storage_device_state_t* dev = &s_app.devices[dev_idx];
    if (!dev->music_list) {
        pthread_mutex_unlock(&s_app.mutex);
        return;
    }

    MusicList* list = dev->music_list;
    for (i = 0; i < list->count; i++) {
        const MusicInfo* info = &list->items[i];

        music_group_t* ag = find_or_create_group(
            &s_app.album_groups, info->album);
        if (ag) {
            MusicPtrArray_push(&ag->items, &info);
        }

        music_group_t* rg = find_or_create_group(
            &s_app.artist_groups, info->artist);
        if (rg) {
            MusicPtrArray_push(&rg->items, &info);
        }
    }

    printf("[music_app] Classification: %d albums, %d artists\n",
           s_app.album_groups.count, s_app.artist_groups.count);
    pthread_mutex_unlock(&s_app.mutex);
}

void music_app_get_album_list(const music_group_t** out_groups, int* out_count) {
    if (s_app.album_groups.count == 0) {
        build_classification_cache();
    }
    if (out_groups) *out_groups = s_app.album_groups.items;
    if (out_count) *out_count = s_app.album_groups.count;
}

void music_app_get_artist_list(const music_group_t** out_groups, int* out_count) {
    if (s_app.artist_groups.count == 0) {
        build_classification_cache();
    }
    if (out_groups) *out_groups = s_app.artist_groups.items;
    if (out_count) *out_count = s_app.artist_groups.count;
}

void music_app_play_group(const music_group_t* group, int index) {
    if (!group || index < 0 || index >= group->items.count) return;
    if (!s_app.player) return;

    MusicList* group_list = hal_music_list_create(group->items.count);
    if (!group_list) return;

    int i;
    for (i = 0; i < group->items.count; i++) {
        if (group->items.items[i]) {
            hal_music_list_append(group_list, group->items.items[i]);
        }
    }

    if (group_list->count == 0) {
        hal_music_list_destroy(group_list);
        return;
    }

    hal_music_player_set_playlist(s_app.player, group_list);

    pthread_mutex_lock(&s_app.mutex);
    bool is_artist = false;
    for (i = 0; i < s_app.artist_groups.count; i++) {
        if (&s_app.artist_groups.items[i] == group) {
            is_artist = true;
            break;
        }
    }
    s_app.state.playlist_type = is_artist ? PLAYLIST_TYPE_ARTIST : PLAYLIST_TYPE_ALBUM;
    pthread_mutex_unlock(&s_app.mutex);

    int dev_idx = s_app.state.current_device_idx;
    post_ui_event(APP_EVENT_PLAYLIST_CHANGED, dev_idx);

    music_app_play(index);

    hal_music_list_destroy(group_list);
}


static int parse_lrc_time(const char* tag) {
    int min = 0, sec = 0, ms = 0;

    if (sscanf(tag, "%d:%d.%d", &min, &sec, &ms) >= 2) {
        if (ms < 100) ms *= 10;
        return min * 60000 + sec * 1000 + ms;
    }
    if (sscanf(tag, "%d:%d:%d", &min, &sec, &ms) >= 2) {
        if (ms < 100) ms *= 10;
        return min * 60000 + sec * 1000 + ms;
    }
    return -1;
}

static void lrc_data_clear(lrc_data_t* lrc) {
    if (lrc->lines) {
        free(lrc->lines);
        lrc->lines = NULL;
    }
    lrc->count = 0;
    lrc->capacity = 0;
}

static void lrc_data_add(lrc_data_t* lrc, int time_ms, const char* text) {
    if (lrc->count >= lrc->capacity) {
        int new_cap = lrc->capacity == 0 ? 64 : lrc->capacity * 2;
        lrc_line_t* new_lines = (lrc_line_t*)realloc(lrc->lines,
                                                      new_cap * sizeof(lrc_line_t));
        if (!new_lines) return;
        lrc->lines = new_lines;
        lrc->capacity = new_cap;
    }

    lrc_line_t* line = &lrc->lines[lrc->count];
    line->time_ms = time_ms;
    snprintf(line->text, sizeof(line->text), "%s", text ? text : "");
    lrc->count++;
}

static int lrc_cmp(const void* a, const void* b) {
    const lrc_line_t* la = (const lrc_line_t*)a;
    const lrc_line_t* lb = (const lrc_line_t*)b;
    return la->time_ms - lb->time_ms;
}

static int parse_lrc_file(const char* lrc_path, lrc_data_t* out) {
    FILE* fp = fopen(lrc_path, "r");
    if (!fp) return -1;

    lrc_data_clear(out);

    char line[1024];
    while (fgets(line, sizeof(line), fp)) {
        char* nl = strchr(line, '\n');
        if (nl) *nl = '\0';
        char* cr = strchr(line, '\r');
        if (cr) *cr = '\0';

        if (line[0] == '\0') continue;

        const char* p = line;
        int times[16];
        int time_count = 0;

        while (*p == '[' && time_count < 16) {
            const char* close = strchr(p, ']');
            if (!close) break;

            char tag[32];
            int tag_len = (int)(close - p - 1);
            if (tag_len <= 0 || tag_len >= (int)sizeof(tag)) {
                p = close + 1;
                continue;
            }

            memcpy(tag, p + 1, tag_len);
            tag[tag_len] = '\0';

            int t = parse_lrc_time(tag);
            if (t >= 0) {
                times[time_count++] = t;
            }

            p = close + 1;
        }

        const char* text = p;

        int ti;
        for (ti = 0; ti < time_count; ti++) {
            lrc_data_add(out, times[ti], text);
        }
    }

    fclose(fp);

    if (out->count > 1) {
        qsort(out->lines, out->count, sizeof(lrc_line_t), lrc_cmp);
    }

    printf("[music_app] Parsed LRC: %d lines from %s\n", out->count, lrc_path);
    return out->count > 0 ? 0 : -1;
}


static uint32_t read_be32_art(const uint8_t* p);
static uint32_t read_synchsafe_art(const uint8_t* p);

static int extract_uslt_from_file(const char* filepath,
                                   char** out_text, int* out_len) {
    FILE* fp = fopen(filepath, "rb");
    if (!fp) return -1;

    uint8_t header[10];
    if (fread(header, 1, 10, fp) != 10) { fclose(fp); return -1; }

    if (header[0] != 'I' || header[1] != 'D' || header[2] != '3') {
        fclose(fp);
        return -1;
    }

    uint8_t version_major = header[3];
    uint32_t tag_size = read_synchsafe_art(&header[6]);

    if (tag_size == 0 || tag_size > 10 * 1024 * 1024) {
        fclose(fp);
        return -1;
    }

    uint8_t* tag_data = (uint8_t*)malloc(tag_size);
    if (!tag_data) { fclose(fp); return -1; }

    if (fread(tag_data, 1, tag_size, fp) != tag_size) {
        free(tag_data);
        fclose(fp);
        return -1;
    }
    fclose(fp);

    uint32_t pos = 0;
    int found = -1;

    while (pos + 10 <= tag_size) {
        char frame_id[5];
        memcpy(frame_id, &tag_data[pos], 4);
        frame_id[4] = '\0';

        if (!isupper((unsigned char)frame_id[0]) &&
            !isdigit((unsigned char)frame_id[0])) break;

        uint32_t frame_size;
        if (version_major >= 4) {
            frame_size = read_synchsafe_art(&tag_data[pos + 4]);
        } else {
            frame_size = read_be32_art(&tag_data[pos + 4]);
        }

        pos += 10;
        if (frame_size == 0 || pos + frame_size > tag_size) break;

        if (strcmp(frame_id, "USLT") == 0 && frame_size > 4) {
            uint32_t fpos = pos;
            uint8_t encoding = tag_data[fpos++];

            fpos += 3;

            if (encoding == 0 || encoding == 3) {

                while (fpos < pos + frame_size && tag_data[fpos] != 0) fpos++;
                if (fpos < pos + frame_size) fpos++;

                int text_len = (int)(pos + frame_size - fpos);
                if (text_len > 0) {
                    *out_text = (char*)malloc(text_len + 1);
                    if (*out_text) {
                        memcpy(*out_text, &tag_data[fpos], text_len);
                        (*out_text)[text_len] = '\0';
                        *out_len = text_len;
                        found = 0;
                    }
                }
            } else if (encoding == 1 || encoding == 2) {
                int is_le = 0;

                if (encoding == 1 && fpos + 2 <= pos + frame_size) {
                    if (tag_data[fpos] == 0xFF && tag_data[fpos + 1] == 0xFE) {
                        is_le = 1; fpos += 2;
                    } else if (tag_data[fpos] == 0xFE && tag_data[fpos + 1] == 0xFF) {
                        is_le = 0; fpos += 2;
                    }
                }

                while (fpos + 1 < pos + frame_size) {
                    if (tag_data[fpos] == 0 && tag_data[fpos + 1] == 0) {
                        fpos += 2;
                        break;
                    }
                    fpos += 2;
                }

                if (encoding == 1 && fpos + 2 <= pos + frame_size) {
                    if (tag_data[fpos] == 0xFF && tag_data[fpos + 1] == 0xFE) {
                        is_le = 1; fpos += 2;
                    } else if (tag_data[fpos] == 0xFE && tag_data[fpos + 1] == 0xFF) {
                        is_le = 0; fpos += 2;
                    }
                }

                int u16_bytes = (int)(pos + frame_size - fpos);
                int u16_chars = u16_bytes / 2;
                if (u16_chars > 0) {
                    char* utf8 = (char*)malloc(u16_chars * 3 + 1);
                    if (utf8) {
                        int wi = 0;
                        for (int i = 0; i < u16_chars; i++) {
                            uint16_t ch;
                            if (is_le) {
                                ch = tag_data[fpos + i * 2] |
                                     ((uint16_t)tag_data[fpos + i * 2 + 1] << 8);
                            } else {
                                ch = ((uint16_t)tag_data[fpos + i * 2] << 8) |
                                     tag_data[fpos + i * 2 + 1];
                            }
                            if (ch == 0) continue;
                            if (ch >= 0xD800 && ch <= 0xDFFF) continue;

                            if (ch < 0x80) {
                                utf8[wi++] = (char)ch;
                            } else if (ch < 0x800) {
                                utf8[wi++] = (char)(0xC0 | (ch >> 6));
                                utf8[wi++] = (char)(0x80 | (ch & 0x3F));
                            } else {
                                utf8[wi++] = (char)(0xE0 | (ch >> 12));
                                utf8[wi++] = (char)(0x80 | ((ch >> 6) & 0x3F));
                                utf8[wi++] = (char)(0x80 | (ch & 0x3F));
                            }
                        }
                        utf8[wi] = '\0';
                        *out_text = utf8;
                        *out_len = wi;
                        found = 0;
                    }
                }
            }

            if (found == 0) break;
        }

        pos += frame_size;
    }

    free(tag_data);
    return found;
}

static int parse_uslt_to_lrc(const char* text, int text_len,
                              int duration_ms, lrc_data_t* out) {
    if (!text || text_len <= 0) return -1;

    lrc_data_clear(out);

    int has_lrc_tags = 0;
    const char* p = text;
    while (*p) {
        if (*p == '[') {
            const char* close = strchr(p, ']');
            if (close && close - p > 3 && close - p < 15) {
                char tag[16];
                int tlen = (int)(close - p - 1);
                memcpy(tag, p + 1, tlen);
                tag[tlen] = '\0';
                if (parse_lrc_time(tag) >= 0) {
                    has_lrc_tags = 1;
                    break;
                }
            }
        }
        p++;
    }

    if (has_lrc_tags) {
        const char* line_start = text;
        while (line_start && *line_start) {
            const char* line_end = strchr(line_start, '\n');
            int line_len = line_end ? (int)(line_end - line_start) : (int)strlen(line_start);

            char line[1024];
            if (line_len >= (int)sizeof(line)) line_len = (int)sizeof(line) - 1;
            memcpy(line, line_start, line_len);
            line[line_len] = '\0';

            char* cr = strchr(line, '\r');
            if (cr) *cr = '\0';

            if (line[0] != '\0') {
                const char* lp = line;
                int times[16];
                int time_count = 0;

                while (*lp == '[' && time_count < 16) {
                    const char* close = strchr(lp, ']');
                    if (!close) break;

                    char tag[32];
                    int tlen = (int)(close - lp - 1);
                    if (tlen <= 0 || tlen >= (int)sizeof(tag)) {
                        lp = close + 1;
                        continue;
                    }

                    memcpy(tag, lp + 1, tlen);
                    tag[tlen] = '\0';

                    int t = parse_lrc_time(tag);
                    if (t >= 0) {
                        times[time_count++] = t;
                    }

                    lp = close + 1;
                }

                const char* lyric_text = lp;
                int ti;
                for (ti = 0; ti < time_count; ti++) {
                    lrc_data_add(out, times[ti], lyric_text);
                }
            }

            line_start = line_end ? line_end + 1 : NULL;
        }
    } else {
        int n_lines = 0;
        const char* lp = text;
        while (lp && *lp) {
            const char* nl = strchr(lp, '\n');
            int llen = nl ? (int)(nl - lp) : (int)strlen(lp);
            if (llen > 0 && !(llen == 1 && *lp == '\r')) {
                n_lines++;
            }
            lp = nl ? nl + 1 : NULL;
        }

        if (n_lines <= 0) {
            return -1;
        }

        if (duration_ms <= 0) duration_ms = 240000;
        int interval = duration_ms / (n_lines + 1);

        int idx = 0;
        lp = text;
        while (lp && *lp) {
            const char* nl = strchr(lp, '\n');
            int llen = nl ? (int)(nl - lp) : (int)strlen(lp);

            if (llen > 0 && !(llen == 1 && *lp == '\r')) {
                char line[256];
                if (llen >= (int)sizeof(line)) llen = (int)sizeof(line) - 1;
                memcpy(line, lp, llen);
                line[llen] = '\0';
                char* cr = strchr(line, '\r');
                if (cr) *cr = '\0';

                lrc_data_add(out, interval * (idx + 1), line);
                idx++;
            }

            lp = nl ? nl + 1 : NULL;
        }
    }

    if (out->count > 1) {
        qsort(out->lines, out->count, sizeof(lrc_line_t), lrc_cmp);
    }

    printf("[music_app] Parsed embedded USLT: %d lines (lrc_tags=%d)\n",
           out->count, has_lrc_tags);
    return out->count > 0 ? 0 : -1;
}

static void load_lyrics_for_current(void) {
    const music_app_state_t* st = music_app_get_state();
    if (!st->current_info) return;

    const char* filepath = st->current_info->filepath;

    if (strcmp(s_app.lyrics_path, filepath) == 0) {
        return;
    }

    lrc_data_clear(&s_app.lyrics);
    s_app.lyrics_path[0] = '\0';

    char lrc_path[MUSIC_MAX_PATH_LEN];
    snprintf(lrc_path, sizeof(lrc_path), "%s", filepath);
    char* dot = strrchr(lrc_path, '.');
    if (dot) {
        strcpy(dot, ".lrc");
    } else {
        snprintf(lrc_path + strlen(lrc_path),
                 sizeof(lrc_path) - strlen(lrc_path), ".lrc");
    }

    if (parse_lrc_file(lrc_path, &s_app.lyrics) == 0) {
        snprintf(s_app.lyrics_path, sizeof(s_app.lyrics_path), "%s", filepath);
        printf("[music_app] Lyrics loaded from external .lrc\n");
        return;
    }

    char* uslt_text = NULL;
    int uslt_len = 0;
    if (extract_uslt_from_file(filepath, &uslt_text, &uslt_len) == 0) {
        int dur = st->current_duration_ms > 0 ? st->current_duration_ms : 0;
        if (parse_uslt_to_lrc(uslt_text, uslt_len, dur, &s_app.lyrics) == 0) {
            snprintf(s_app.lyrics_path, sizeof(s_app.lyrics_path), "%s", filepath);
            printf("[music_app] Lyrics loaded from embedded USLT (%d bytes)\n", uslt_len);
        }
        free(uslt_text);
        return;
    }

    snprintf(s_app.lyrics_path, sizeof(s_app.lyrics_path), "%s", filepath);
    printf("[music_app] No lyrics found for %s\n", filepath);
}

const lrc_data_t* music_app_get_lyrics(void) {
    load_lyrics_for_current();
    return s_app.lyrics.count > 0 ? &s_app.lyrics : NULL;
}

int music_app_get_lyrics_line(int time_ms) {
    if (s_app.lyrics.count <= 0) return -1;

    if (time_ms < s_app.lyrics.lines[0].time_ms) return -1;

    int lo = 0, hi = s_app.lyrics.count - 1, result = 0;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (s_app.lyrics.lines[mid].time_ms <= time_ms) {
            result = mid;
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return result;
}


static uint32_t read_be32_art(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

static uint32_t read_synchsafe_art(const uint8_t* p) {
    return ((uint32_t)(p[0] & 0x7F) << 21) |
           ((uint32_t)(p[1] & 0x7F) << 14) |
           ((uint32_t)(p[2] & 0x7F) << 7)  |
           (uint32_t)(p[3] & 0x7F);
}

int extract_apic_from_file(const char* filepath,
                                  uint8_t** out_data, int* out_size) {
    FILE* fp = fopen(filepath, "rb");
    if (!fp) return -1;

    uint8_t header[10];
    if (fread(header, 1, 10, fp) != 10) { fclose(fp); return -1; }

    if (header[0] != 'I' || header[1] != 'D' || header[2] != '3') {
        fclose(fp);
        return -1;
    }

    uint8_t version_major = header[3];
    uint32_t tag_size = read_synchsafe_art(&header[6]);

    if (tag_size == 0 || tag_size > 10 * 1024 * 1024) {
        fclose(fp);
        return -1;
    }

    uint8_t* tag_data = (uint8_t*)malloc(tag_size);
    if (!tag_data) { fclose(fp); return -1; }

    if (fread(tag_data, 1, tag_size, fp) != tag_size) {
        free(tag_data);
        fclose(fp);
        return -1;
    }
    fclose(fp);

    uint32_t pos = 0;
    while (pos + 10 <= tag_size) {
        char frame_id[5];
        memcpy(frame_id, &tag_data[pos], 4);
        frame_id[4] = '\0';

        if (!isupper((unsigned char)frame_id[0]) &&
            !isdigit((unsigned char)frame_id[0])) break;

        uint32_t frame_size;
        if (version_major >= 4) {
            frame_size = read_synchsafe_art(&tag_data[pos + 4]);
        } else {
            frame_size = read_be32_art(&tag_data[pos + 4]);
        }

        pos += 10;
        if (frame_size == 0 || pos + frame_size > tag_size) break;

        if (strcmp(frame_id, "APIC") == 0) {
            uint32_t fpos = pos;
            fpos++;

            while (fpos < pos + frame_size && tag_data[fpos] != 0) fpos++;
            fpos++;

            fpos++;

            while (fpos < pos + frame_size && tag_data[fpos] != 0) fpos++;
            fpos++;

            int img_size = (int)(pos + frame_size - fpos);
            if (img_size > 0) {
                *out_data = (uint8_t*)malloc(img_size);
                if (*out_data) {
                    memcpy(*out_data, &tag_data[fpos], img_size);
                    *out_size = img_size;
                    free(tag_data);
                    return 0;
                }
            }
        }

        pos += frame_size;
    }

    free(tag_data);
    return -1;
}

static void load_album_art_for_current(void) {
    const music_app_state_t* st = music_app_get_state();
    if (!st->current_info) return;

    const char* filepath = st->current_info->filepath;

    if (strcmp(s_app.album_art_path, filepath) == 0) {
        return;
    }

    if (s_app.album_art_data) {
        free(s_app.album_art_data);
        s_app.album_art_data = NULL;
        s_app.album_art_size = 0;
    }
    s_app.album_art_path[0] = '\0';

    uint8_t* data = NULL;
    int size = 0;
    if (extract_apic_from_file(filepath, &data, &size) == 0) {
        s_app.album_art_data = data;
        s_app.album_art_size = size;
        snprintf(s_app.album_art_path, sizeof(s_app.album_art_path),
                 "%s", filepath);
        printf("[music_app] Album art: %d bytes from %s\n", size, filepath);
    }
}

int music_app_get_album_art(const uint8_t** out_data, int* out_size) {
    load_album_art_for_current();
    if (s_app.album_art_data && s_app.album_art_size > 0) {
        if (out_data) *out_data = s_app.album_art_data;
        if (out_size) *out_size = s_app.album_art_size;
        return 0;
    }
    return -1;
}

int music_app_extract_art(const char* filepath, uint8_t** out_data, int* out_size) {
    return extract_apic_from_file(filepath, out_data, out_size);
}


void music_app_on_acc_off(void) {
    printf("[music_app] ACC OFF — saving state and stopping playback\n");

    music_app_save_state();

    if (s_app.player) {
        PlayerState st = hal_music_player_get_state(s_app.player);
        if (st == PLAYER_STATE_PLAYING || st == PLAYER_STATE_PAUSED) {
            pthread_mutex_lock(&s_app.mutex);
            if (s_app.state.current_info) {
                snprintf(s_app.state.last_path, sizeof(s_app.state.last_path),
                         "%s", s_app.state.current_info->filepath);
                s_app.state.last_position_ms = s_app.state.current_position_ms;
            }
            pthread_mutex_unlock(&s_app.mutex);

            music_app_stop();
        }
    }

    music_app_save_state();
}

void music_app_on_acc_on(void) {
    printf("[music_app] ACC ON — restoring state\n");

    music_app_restore_state();
}


void music_app_restore_full_playlist(void) {
    if (!s_app.player) return;

    int dev_idx = s_app.state.current_device_idx;
    if (dev_idx < 0 || dev_idx >= s_app.device_count) return;

    storage_device_state_t* dev = &s_app.devices[dev_idx];
    if (!dev->music_list || dev->music_list->count == 0) return;

    set_player_playlist_from_list(dev->music_list);

    pthread_mutex_lock(&s_app.mutex);
    s_app.state.playlist_type = PLAYLIST_TYPE_DEVICE;
    pthread_mutex_unlock(&s_app.mutex);

    post_ui_event(APP_EVENT_PLAYLIST_CHANGED, dev_idx);

    printf("[music_app] Restored full playlist: %d tracks\n", dev->music_list->count);
}

#endif
