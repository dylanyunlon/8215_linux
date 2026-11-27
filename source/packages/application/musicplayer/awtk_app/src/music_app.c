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
#define _GNU_SOURCE  /* for strdup, strcasestr */
#endif

#include "music_app.h"
#include "favorite_manager.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <pthread.h>
#include <time.h>

/* time_now_ms() is provided by AWTK (tkc/time_now.h, included via awtk.h).
 * For non-AWTK builds (e.g. music_app_cli), provide a fallback. */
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

/*============================================================================
 * Config paths (mirrors Android Preferences / IConstant)
 *==========================================================================*/
#define STATE_FILE_DIR   "/data/music"
#define STATE_FILE_PATH  "/data/music/last_state.cfg"

/*============================================================================
 * Module state
 *==========================================================================*/
static struct {
    music_app_state_t       state;
    MusicPlayerContext*     player;
    storage_device_state_t  devices[MAX_STORAGE_DEVICES];
    int                     device_count;
    music_app_ui_callback_t ui_cb;
    pthread_mutex_t         mutex;
    bool                    inited;

    /* [GAP-6] Prev/next debounce (Android ControlHandler 500ms filter) */
    uint64_t                last_prev_next_ms;

    /* [GAP-7] Error file auto-skip counter (Android mFileNotExistCount) */
    int                     error_count;

    /* Issue #A4: Player lock — true between play/next/prev command and
     * PLAYING/ERROR state callback. Prevents concurrent operations.
     * Mirrors Android mAppData.mIsMediaPlayerLocked. */
    volatile bool           player_locked;

    /* Async stop guard — mirrors VitamioPlayer.mIsAsyncReleasing.
     * True while async_stop_thread is running music_app_stop().
     * Player operations check this and [Reject] or wait. */
    volatile bool           is_async_stopping;

    /* [GAP-9] Delayed auto-next timer ID */
    uint32_t                auto_next_timer_id;

    /* [GAP-11] Periodic state save timer ID */
    uint32_t                save_timer_id;

    /* Issue #2: Folder list cache for folder browsing */
    StrPtrArray             folder_paths;  /* was: char* folder_paths[2000] */

    /* Issue #3: Album/Artist classification cache */
    GroupArray              album_groups;   /* was: music_group_t album_groups[256] */
    GroupArray              artist_groups;  /* was: music_group_t artist_groups[256] */

    /* Issue #7: Album art cache for current track */
    uint8_t*                album_art_data;
    int                     album_art_size;
    char                    album_art_path[MUSIC_MAX_PATH_LEN]; /* filepath of cached art */

    /* Issue #8: LRC lyrics cache for current track */
    lrc_data_t              lyrics;
    char                    lyrics_path[MUSIC_MAX_PATH_LEN]; /* filepath of cached lyrics */
} s_app;

/*============================================================================
 * Forward declarations
 *==========================================================================*/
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

/**
 * Helper: build TrackRef array from MusicList and set as player's playlist.
 * Avoids duplicating the conversion logic at every call site.
 * Returns 0 on success, -1 on failure.
 */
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

    int ret = music_player_set_playlist_refs(s_app.player, refs, list->count);
    free(refs);
    return ret;
}

/*============================================================================
 * AWTK main-thread dispatch helpers
 *
 * Callbacks from USB monitor / player threads use idle_queue to
 * deliver events to the AWTK main loop, ensuring thread safety
 * for widget updates.
 *==========================================================================*/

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

/*============================================================================
 * Async stop — mirrors AutoMediaPlayer VitamioPlayer.AsyncHandler pattern:
 *
 *   VitamioPlayer.onStopPlayer():
 *     mIsAsyncReleasing.set(true);
 *     mAsyncHandler.sendMessage(MSG_RELEASE_MEDIAPLAYER);
 *
 *   AsyncHandler.releaseMediaPlayer():
 *     mPlayerHandler.postDelayed(timeoutTask, 5000);  // 5s timeout
 *     mMediaPlayer.release();                          // may block
 *     mPlayerHandler.removeCallbacks(timeoutTask);
 *     mIsAsyncReleasing.set(false);
 *
 * We use a detached pthread instead of HandlerThread (no Java Looper in C),
 * so neither the USB monitor thread nor the AWTK main thread blocks.
 *==========================================================================*/
static void* async_stop_thread_func(void* arg) {
    bool do_stop = (arg != NULL);

    /* Clear playlist (needs ctx->mtx which may be held by a
     * transport/decoder thread doing I/O on the vanished USB).
     * Doing this here means the monitor thread NEVER touches ctx->mtx. */
    if (s_app.player) {
        music_player_set_playlist_refs(s_app.player, NULL, 0);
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
    /* Pass (void*)1 if should_stop, NULL if just clearing playlist */
    if (pthread_create(&tid, &attr, async_stop_thread_func, (void*)(intptr_t)1) != 0) {
        printf("[music_app] async_stop: thread create failed, inline fallback\n");
        if (s_app.player)
            music_player_set_playlist_refs(s_app.player, NULL, 0);
        music_app_stop();
        s_app.is_async_stopping = false;
    }
    pthread_attr_destroy(&attr);
}

/*============================================================================
 * Volume UUID — cache key for DB (Auxio associateBy { it.uri } pattern)
 *
 * plexify principle: "Stale beats empty, every time."
 * Same UUID → load cached DB instantly → background diff scan
 * Different UUID → new device, full scan
 *==========================================================================*/
static void get_volume_uuid(const char* dev_node, char* uuid_out, int uuid_sz) {
    uuid_out[0] = '\0';
    if (!dev_node || !dev_node[0]) return;

    /* BusyBox blkid doesn't support -s/-o flags.
     * Raw output: /dev/sda1: UUID="6165-6261" TYPE="vfat"
     * Parse UUID="..." from the output. */
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "blkid %s 2>/dev/null", dev_node);
    FILE* fp = popen(cmd, "r");
    if (!fp) return;

    char buf[512];
    if (fgets(buf, sizeof(buf), fp)) {
        /* Find UUID=" and extract the value between quotes */
        char* p = strstr(buf, "UUID=\"");
        if (p) {
            p += 6; /* skip UUID=" */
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

/*============================================================================
 * Storage device management
 *==========================================================================*/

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
    dev->music_list = music_list_create(MUSIC_MAX_FILES);

    s_app.device_count++;
    return idx;
}

static void remove_device(int idx) {
    if (idx < 0 || idx >= s_app.device_count) return;

    storage_device_state_t* dev = &s_app.devices[idx];
    if (dev->music_list) {
        music_list_destroy(dev->music_list);
        dev->music_list = NULL;
    }

    /* Shift remaining devices down */
    int i;
    for (i = idx; i < s_app.device_count - 1; i++) {
        s_app.devices[i] = s_app.devices[i + 1];
    }
    s_app.device_count--;

    /* Fix current device index */
    if (s_app.state.current_device_idx >= s_app.device_count) {
        s_app.state.current_device_idx = s_app.device_count - 1;
    }
    if (s_app.state.current_device_idx < 0) {
        s_app.state.current_device_idx = 0;
    }
}

/*============================================================================
 * USB monitor callback (called from monitor thread)
 *==========================================================================*/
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

            /* Get volume UUID for cache keying (Auxio associateBy pattern) */
            get_volume_uuid(info->dev_node,
                            s_app.devices[idx].volume_uuid,
                            sizeof(s_app.devices[idx].volume_uuid));
            printf("[music_app] Volume UUID: '%s'\n",
                   s_app.devices[idx].volume_uuid);

            /* Auto-switch to newly inserted device */
            s_app.state.current_device_idx = idx;

            pthread_mutex_unlock(&s_app.mutex);

            post_ui_event(APP_EVENT_STORAGE_MOUNTED, idx);

            /*================================================================
             * Issue #65: Stale-while-revalidate — plexify pattern
             * "Stale beats empty, every time."
             *
             * 1. Try loading cached DB for this UUID
             * 2. If hit → instant full list to UI + restore position
             * 3. Always start background scan (diff mode if cache loaded)
             *
             * Auxio equivalent:
             *   val cache = if (withCache) cache else WriteOnlyMutableCache(cache)
             *   → cache hit → NeedsHydration (skip ID3 parse)
             *   → cache miss → NewSong (full parse)
             *===============================================================*/
            {
                char db_path[MUSIC_MAX_PATH_LEN];
                get_cache_db_path(s_app.devices[idx].volume_uuid,
                                  db_path, sizeof(db_path));

                /* Try loading cached DB */
                MusicList* list = s_app.devices[idx].music_list;
                int loaded = music_db_load(list, db_path);

                if (loaded > 0) {
                    printf("[music_app] Cache hit: %d tracks from %s\n",
                           list->count, db_path);

                    /* Instant UI — set playlist + notify.
                     * Safe even while async_stop_thread is running: stop()
                     * no longer holds ctx->mtx (hardware/software player has
                     * its own synchronization), so set_playlist_refs proceeds
                     * immediately. */
                    if (s_app.player) {
                        set_player_playlist_from_list(list);
                    }
                    post_ui_event(APP_EVENT_PLAYLIST_CHANGED, idx);

                    /* Restore last played position */
                    if (s_app.state.last_path[0] != '\0' && s_app.player) {
                        int i;
                        for (i = 0; i < list->count; i++) {
                            if (strcmp(list->items[i].filepath,
                                       s_app.state.last_path) == 0) {
                                printf("[music_app] Cache resume: track %d, pos %d ms\n",
                                       i, s_app.state.last_position_ms);
                                music_player_play(s_app.player, i);
                                if (s_app.state.last_position_ms > 0) {
                                    music_player_seek(s_app.player,
                                                      s_app.state.last_position_ms);
                                }
                                s_app.state.last_path[0] = '\0';
                                s_app.state.last_position_ms = 0;
                                break;
                            }
                        }
                    }

                    /* Build caches from loaded data */
                    build_folder_cache();
                    build_classification_cache();
                } else {
                    printf("[music_app] Cache miss: no DB or empty for UUID '%s'\n",
                           s_app.devices[idx].volume_uuid);
                }
            }

            /* Always scan in background — diff if cache was loaded, full if not */
            scan_device_async(idx);
            return;
        }
    } else if (info->event == STORAGE_EVENT_UNMOUNTED ||
               info->event == STORAGE_EVENT_EJECT) {
        int idx = find_device_by_mount(info->mount_point);
        if (idx >= 0) {
            printf("[music_app] Storage unmounted: %s (idx=%d)\n",
                   info->mount_point, idx);

            /* [GAP-2] Only stop if current track is ON the unmounted device.
             * Android: checks mCurrentMediaInfo.mFilePath.contains(strPath) */
            bool should_stop = false;
            if (idx == s_app.state.current_device_idx) {
                should_stop = true;
                if (s_app.state.current_info != NULL) {
                    /* Check if the current file path starts with the unmounted mount point */
                    if (strncmp(s_app.state.current_info->filepath,
                                info->mount_point,
                                strlen(info->mount_point)) != 0) {
                        should_stop = false; /* Playing from a different partition */
                    }
                }
                if (should_stop) {
                    /* Clear state BEFORE stop — prevents lyrics timer from
                     * accessing freed track info during the stop sequence */
                    s_app.state.current_info = NULL;
                    s_app.lyrics_path[0] = '\0';
                    lrc_data_clear(&s_app.lyrics);
                }
            }

            remove_device(idx);

            /* Playlist clear moved to async_stop_thread_func — the monitor
             * thread must NEVER touch ctx->mtx because transport/decoder
             * threads can hold it indefinitely on a vanished USB device. */

            pthread_mutex_unlock(&s_app.mutex);

            /* ★ Fix: Post UI event BEFORE calling stop().
             *
             * Problem: When paused, the hardware MediaPlayer::stop() sends
             * a StopCmd to its command thread and waits for reply_sema.
             * The command thread tries to close/cleanup file handles that
             * point to the now-removed USB device.  The kernel close() on
             * a vanished block device can block for seconds (USB timeout),
             * so music_app_stop() hangs — and the old code had
             * post_ui_event() AFTER stop(), meaning the UI never received
             * APP_EVENT_STORAGE_UNMOUNTED and the play view stayed visible.
             *
             * When actively playing, the decoder's read thread hits an I/O
             * error immediately, so stop() returns fast — that's why
             * "playing + unplug" worked but "paused + unplug" didn't.
             *
             * Fix: post the UNMOUNTED event first so the UI switches to
             * the empty list view immediately, then call stop() which may
             * block but the user already sees the correct screen. */
            post_ui_event(APP_EVENT_STORAGE_UNMOUNTED, idx);

            /* ★ Fix: Async stop on a detached thread — neither the USB
             * monitor thread nor the AWTK main thread blocks.
             *
             * Mirrors AutoMediaPlayer VitamioPlayer.AsyncHandler:
             *   mAsyncHandler.sendMessage(MSG_RELEASE_MEDIAPLAYER)
             *   → releaseMediaPlayer() on HandlerThread (not UI thread)
             *   → mMediaPlayer.release() may block for seconds
             *
             * Without this, the monitor thread's while-loop is stuck in
             * music_app_stop() and the next USB "add" uevent is never
             * processed — re-insert appears dead. */
            /* Always run async cleanup: clears player playlist (needs
             * ctx->mtx) and optionally stops playback.  The monitor
             * thread must not touch ctx->mtx directly. */
            async_stop_player();
            return;
        }
    }

    pthread_mutex_unlock(&s_app.mutex);
}

/*============================================================================
 * Issue #38: Scan-done handler — runs on AWTK main thread.
 * Called via idle_queue() from scan_thread_func after scan completes.
 * Safely invokes player API (set_playlist/play/seek) from the main thread.
 *==========================================================================*/
typedef struct {
    int dev_idx;
    int resume_idx;
    int resume_pos_ms;
    MusicList* scan_list;  /* non-NULL when scan used a temp list (cache-hit path) */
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
        if (scan_list) music_list_destroy(scan_list);
        return RET_REMOVE;
    }
    if (dev_idx != s_app.state.current_device_idx) {
        if (scan_list) music_list_destroy(scan_list);
        return RET_REMOVE;
    }

    storage_device_state_t* dev = &s_app.devices[dev_idx];

    /*================================================================
     * Bug #1 fix: Atomic swap of scan results into dev->music_list.
     *
     * When cache was loaded before scan, the scan ran into a temporary
     * scan_list so that dev->music_list (the cache data) stayed intact
     * for UI reads during the entire scan.  Now that we're on the main
     * thread (no concurrent UI reads), swap the fresh scan results in.
     *===============================================================*/
    if (scan_list) {
        if (scan_list->count > 0 && dev->music_list) {
            music_list_swap_contents(dev->music_list, scan_list);
            printf("[music_app] Atomic swap: %d tracks from scan_list → dev->music_list\n",
                   dev->music_list->count);

            /* Re-resolve current_info after swap.
             * current_info is a raw pointer into the old items[] which
             * is now in scan_list and about to be freed. */
            if (s_app.state.current_info != NULL && s_app.player) {
                int cur_idx = music_player_get_current_index(s_app.player);
                if (cur_idx >= 0 && cur_idx < dev->music_list->count) {
                    s_app.state.current_info = &dev->music_list->items[cur_idx];
                } else {
                    s_app.state.current_info = NULL;
                }
            }
        }
        music_list_destroy(scan_list);
        scan_list = NULL;
    }

    if (!dev->music_list || dev->music_list->count == 0) return RET_REMOVE;

    /* Set lightweight TrackRef playlist — player only stores filepath+uid.
     * Full MusicInfo stays in dev->music_list, queried on-demand.
     * Note: set playlist even when player is NULL (setup failed) so the
     * UI can still display the song list in browse-only mode. */
    if (s_app.player) {
        set_player_playlist_from_list(dev->music_list);
    }
    post_ui_event(APP_EVENT_PLAYLIST_CHANGED, dev_idx);

    if (resume_idx >= 0 && s_app.player) {
        printf("[music_app] Resuming on main thread: track %d, position %d ms\n",
               resume_idx, resume_pos_ms);
        music_player_play(s_app.player, resume_idx);
        if (resume_pos_ms > 0) {
            music_player_seek(s_app.player, resume_pos_ms);
        }
        /* Clear last_path so we don't re-seek on next scan */
        s_app.state.last_path[0] = '\0';
        s_app.state.last_position_ms = 0;
    }

    return RET_REMOVE;
}

/*============================================================================
 * Async scanning (runs in a background thread)
 *
 * Mirrors Android RemoteService's file scan + ID3 parse pipeline.
 *==========================================================================*/
typedef struct {
    int dev_idx;
    int scan_generation;   /* Issue #51: generation at time of dispatch */
    char volume_uuid[64];  /* Issue #65: snapshot at scan start, survives USB disconnect */
} scan_task_t;

/*============================================================================
 * Incremental playlist push — 对标 Maestro Music Player 架构
 *
 * Maestro pattern:
 *   - importFolderFromTreeUri() 在后台 Dispatchers.IO 扫文件
 *   - 每100首 flushBatch() → Room insertTracks() (静默写DB)
 *   - 每20首 onProgress(count, title) (只推进度数字)
 *   - Room Flow<List<Track>> 内部去抖 → LazyColumn 只重绘可见item
 *   - 不在扫描期间反复重建整个歌曲列表
 *
 * 我们的映射:
 *   - 首批8首: PLAYLIST_CHANGED → UI立即出列表+cover_flow (用户马上能看到歌)
 *   - 后续增量: SCAN_PROGRESS → UI只更新count label ("Scanning... 397")
 *   - 扫描完成: scan_done → PLAYLIST_CHANGED → UI一次性重建列表+cover_flow
 *   - player playlist 每批更新 (用户随时能点播)
 *
 * 效果: 主线程零冻结, 对比之前125次全量遍历+封面读取
 *==========================================================================*/
typedef struct {
    int dev_idx;
    bool first_batch_sent;  /* 第一批是否已推过 */
} scan_progress_ctx_t;

static int s_last_pushed_count = 0; /* dedup: last playlist count pushed to player */

static ret_t incremental_playlist_handler(const idle_info_t* idle) {
    int dev_idx = (int)(intptr_t)idle->ctx;
    if (dev_idx < 0 || dev_idx >= s_app.device_count) return RET_REMOVE;
    if (dev_idx != s_app.state.current_device_idx) return RET_REMOVE;

    storage_device_state_t* dev = &s_app.devices[dev_idx];
    if (!dev->music_list || dev->music_list->count == 0) return RET_REMOVE;

    /* Only push when count actually grew — avoids redundant copies */
    if (dev->music_list->count == s_last_pushed_count) return RET_REMOVE;
    s_last_pushed_count = dev->music_list->count;

    /* Always update player playlist — user can tap and play at any time */
    if (s_app.player) {
        set_player_playlist_from_list(dev->music_list);
    }

    /*
     * Maestro分层: 首批 → PLAYLIST_CHANGED (UI构建列表+cover_flow)
     *             后续 → SCAN_PROGRESS (只推count, 不碰UI列表)
     *
     * 对比Auxio: emitIndexingProgress(progress) 只更新进度数字
     *           emitLibrary(result.library) 扫完后一次性原子交付
     */
    if (!dev->scan_done && s_last_pushed_count <= SCAN_PROGRESS_INTERVAL) {
        /* 首批: 发 PLAYLIST_CHANGED, UI 构建8首的列表+cover_flow */
        printf("[music_app] First batch %d tracks → PLAYLIST_CHANGED\n",
               s_last_pushed_count);
        post_ui_event(APP_EVENT_PLAYLIST_CHANGED, dev_idx);
    } else {
        /* 后续增量: 只发 SCAN_PROGRESS, UI 只更新 count label */
        post_ui_event(APP_EVENT_SCAN_PROGRESS, dev_idx);
    }
    return RET_REMOVE;
}

static int scan_progress_cb(int current_count, void *ctx) {
    scan_progress_ctx_t *pctx = (scan_progress_ctx_t *)ctx;
    if (!pctx) return 0;

    /* 推 playlist 更新到主线程 */
    idle_queue(incremental_playlist_handler, (void*)(intptr_t)pctx->dev_idx);

    if (!pctx->first_batch_sent) {
        pctx->first_batch_sent = true;
        printf("[music_app] First %d tracks pushed to UI\n", current_count);
    }

    return 0;  /* 0 = continue scanning */
}

static void* scan_thread_func(void* arg) {
    scan_task_t* task = (scan_task_t*)arg;
    int dev_idx = task->dev_idx;
    int my_generation = task->scan_generation;  /* Issue #51 */
    char task_uuid[64];
    snprintf(task_uuid, sizeof(task_uuid), "%s", task->volume_uuid);
    free(task);

    s_last_pushed_count = 0;  /* reset dedup for new scan */

    pthread_mutex_lock(&s_app.mutex);
    if (dev_idx < 0 || dev_idx >= s_app.device_count) {
        pthread_mutex_unlock(&s_app.mutex);
        return NULL;
    }

    storage_device_state_t* dev = &s_app.devices[dev_idx];

    /* Issue #51: mLoadingIndex pattern from Android MediaLoadState.
     * If a newer scan was already requested, exit immediately. */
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

    /*===================================================================
     * Bug #1 fix: If cache data is already loaded (list->count > 0),
     * scan into a temporary list so that dev->music_list stays intact
     * for UI reads (get_track_info, rebuild_playlist_view, cover_flow).
     * The temp scan_list will be atomically swapped into dev->music_list
     * on the main thread after scan completes.
     *=================================================================*/
    bool cache_was_loaded = (list && list->count > 0);
    MusicList* scan_list = NULL;

    if (cache_was_loaded) {
        scan_list = music_list_create(MUSIC_MAX_FILES);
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

    /*=======================================================================
     * Phase 1: File scanning (fast) — Android EVENT_MEDIA_LOADING_COMPLETE
     *
     * Android 架构: HMediaService 扫描文件名 → 广播 LOADING_COMPLETE
     *              → LocalService 通过 IPC getMusicInfoList() 拉数据
     *              → 立即 set_playlist 出列表，用户可以看到歌曲名
     *
     * 我们的映射: scan_dir_recursive_cancellable 扫文件名+ID3
     *            → 完成后 idle_queue 到主线程 set_playlist
     *
     * 取消机制: scan_generation (= Android mLoadingIndex.incrementAndGet)
     *          + 挂载点存活检测 (is_mount_alive)
     *          拔U盘 → opendir/readdir 返回 EIO → 返回 -2 (cancelled)
     *=====================================================================*/

    printf("[music_app] Scanning %s (gen=%d) ...\n", path, my_generation);

    scan_progress_ctx_t progress_ctx;
    progress_ctx.dev_idx = dev_idx;
    progress_ctx.first_batch_sent = false;

    {
        char cache_path[MUSIC_MAX_PATH_LEN];
        get_cache_db_path(task_uuid, cache_path, sizeof(cache_path));
        music_scan_set_cache(cache_path);
    }

    int scan_ret = music_scan_directory_cancellable(
        list, path,
        &dev->scan_generation,  /* cancel_flag: 指向 scan_generation */
        my_generation,          /* expected value */
        cache_was_loaded ? NULL : scan_progress_cb,  /* no incremental push when cache loaded */
        cache_was_loaded ? NULL : &progress_ctx);

    music_scan_set_cache(NULL);

    /* 检查扫描是否被取消（拔U盘或新扫描覆盖） */
    if (scan_ret == -2) {
        printf("[music_app] Scan cancelled for %s (gen=%d)\n", path, my_generation);
        if (scan_list) music_list_destroy(scan_list);
        pthread_mutex_lock(&s_app.mutex);
        if (dev_idx < s_app.device_count) {
            s_app.devices[dev_idx].scanning = false;
        }
        pthread_mutex_unlock(&s_app.mutex);
        return NULL;
    }

    /* Issue #51: Double-check after scan completes.
     * ★ Fix: Also check if device was removed entirely (dev_idx >= device_count).
     * After USB removal, remove_device() decrements device_count.  The old code
     * only checked generation mismatch INSIDE "dev_idx < device_count", so when
     * the device was gone the entire check was skipped — the scan thread
     * continued to save a partial cache and post SCAN_FINISHED, causing the UI
     * to rebuild cover_flow with 1112 stale items (all get_track_info → NULL). */
    pthread_mutex_lock(&s_app.mutex);
    if (dev_idx >= s_app.device_count) {
        /* Device was removed during scan — discard everything */
        printf("[music_app] Scan results discarded (device %d removed, count=%d)\n",
               dev_idx, s_app.device_count);
        if (scan_list) music_list_destroy(scan_list);
        pthread_mutex_unlock(&s_app.mutex);
        return NULL;
    }
    if (s_app.devices[dev_idx].scan_generation != my_generation) {
        printf("[music_app] Scan results discarded (superseded gen %d vs %d)\n",
               my_generation, s_app.devices[dev_idx].scan_generation);
        s_app.devices[dev_idx].scanning = false;
        if (scan_list) music_list_destroy(scan_list);
        pthread_mutex_unlock(&s_app.mutex);
        return NULL;
    }
    pthread_mutex_unlock(&s_app.mutex);

    /*=======================================================================
     * Save to cache DB — SQLite 事务批量写入
     * 对标 Android HMediaService 的数据库存储
     *
     * 旧方式: music_db_save(list, "/data/music/music_0.db") — 文本文件
     *   问题1: title含TAB → sscanf解析错位 → 数据损坏
     *   问题2: 写一半断电 → 文件不完整 → 下次加载失败
     *   问题3: 10000条 fprintf → ~500ms
     *
     * 新方式: music_db_save_device(mount_point, list) — SQLite事务
     *   WAL模式: 写入崩溃安全（断电不丢数据）
     *   prepared statement: bind参数化（字段含任意字符都安全）
     *   事务批量: 10000条 INSERT → ~200ms
     *=====================================================================*/
    /* Save to UUID-keyed cache DB (Auxio MutableCache.writeAll pattern)
     * Use task's snapshot UUID — device may have been unplugged by now */
    char db_path[MUSIC_MAX_PATH_LEN];
    mkdir(STATE_FILE_DIR, 0755);
    get_cache_db_path(task_uuid, db_path, sizeof(db_path));
    music_db_save(list, db_path);
    printf("[music_app] Cache saved: %d tracks → %s\n", list->count, db_path);

    pthread_mutex_lock(&s_app.mutex);
    if (dev_idx < s_app.device_count) {
        dev = &s_app.devices[dev_idx];
        dev->scanning = false;
        dev->scan_done = true;
        dev->id3_done = true; /* ID3 is parsed during scan */
    }
    pthread_mutex_unlock(&s_app.mutex);

    printf("[music_app] Scan complete: %d files in %s\n", list->count, path);

    /*=======================================================================
     * Phase 2: Post-scan processing — Android EVENT_ID3_SCAN_FINISHED
     *
     * Android 架构: HMediaService ID3解析完 → 广播 ID3_SCAN_FINISHED
     *              → LocalService.onMediaId3ScanFinished():
     *                1. getMusicInfoList() 再次同步(ID3数据更新了)
     *                2. classifyMediaInfoList(device) → HashMap分类
     *                3. MSG_SYNC_ID3INFO_2_MUSIC_PLAYLIST → 更新已有playlist
     *
     * 我们的映射: 扫描时已经解析了ID3(同步的)，所以直接做分类
     *=====================================================================*/

    /* Issue #2: Rebuild folder cache after scan */
    build_folder_cache();

    /* Issue #3: Build album/artist classification
     * 对标 Android classifyMediaInfoList(storageDevice):
     *   storageDevice.mAlbumListMap.put(info.mAlbum, albumList)
     *   storageDevice.mArtistListMap.put(info.mArtist, artistList)
     *   storageDevice.mPathListMap.put(path, musicFileList) */
    build_classification_cache();

    /* Issue #1: Validate favorites against scan result — remove stale entries */
    favorite_validate(list);

    /*=======================================================================
     * Load playlist on AWTK main thread
     * 对标 Android LocalService.updateCurrentManager():
     *   → tryUpdateMusicPlaylist(position, device.mMusicInfoList)
     *   → requestExecuteMusicPlayTask(position)
     *
     * Issue #38: music_player_set_playlist/play/seek must NOT be called
     * from the scan thread — dispatch via idle_queue to AWTK main loop.
     *=====================================================================*/
    pthread_mutex_lock(&s_app.mutex);
    bool is_current = (dev_idx == s_app.state.current_device_idx);
    pthread_mutex_unlock(&s_app.mutex);

    if (is_current && list->count > 0) {
        scan_done_data_t* sd = (scan_done_data_t*)calloc(1, sizeof(scan_done_data_t));
        if (sd) {
            sd->dev_idx = dev_idx;
            sd->resume_idx = -1;
            sd->resume_pos_ms = 0;
            sd->scan_list = scan_list;  /* hand ownership to main thread */

            /* 对标 Android getLastMediaInfoPosition():
             * 在扫描结果中查找上次播放的文件，恢复播放位置 */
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
            scan_list = NULL;  /* ownership transferred */
        }
    }

    /* Safety: if scan_list was not handed off, free it */
    if (scan_list) {
        music_list_destroy(scan_list);
    }

    post_ui_event(APP_EVENT_SCAN_FINISHED, dev_idx);
    return NULL;
}

static void scan_device_async(int dev_idx) {
    scan_task_t* task = (scan_task_t*)calloc(1, sizeof(scan_task_t));
    if (!task) return;

    task->dev_idx = dev_idx;

    /* Issue #51: Increment scan generation. Any older scan thread for this
     * device will detect the mismatch and exit early, preventing data races
     * when the user rapidly unplugs/replugs USB.
     * Mirrors Android MediaFilePathScan.mLoadingIndex.incrementAndGet(). */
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

/*============================================================================
 * [GAP-9] Delayed auto-next timer callback
 * Android: H0.sendEmptyMessageDelayed(MSG_GOTO_NEXT_MEDIA, 1000)
 *==========================================================================*/
static ret_t delayed_auto_next_cb(const timer_info_t* timer) {
    (void)timer;
    s_app.auto_next_timer_id = TK_INVALID_ID;
    if (s_app.player) {
        music_player_next(s_app.player);
    }
    return RET_REMOVE;
}

/*============================================================================
 * [GAP-11] Periodic state save timer (every 30 seconds)
 * Android: writeCurrentMediaTime called on pause/stop/focus-loss
 *==========================================================================*/
static ret_t periodic_save_cb(const timer_info_t* timer) {
    (void)timer;
    music_app_save_state();
    return RET_REPEAT;
}

/*============================================================================
 * Player callbacks (called from player thread)
 *
 * Issue #15/27 fix: AWTK timer_add/timer_remove are NOT thread-safe.
 * All timer operations must be dispatched to the AWTK main thread via
 * idle_queue(). We post a state-change idle that handles timers + events
 * on the main thread.
 *==========================================================================*/

/* Idle handler: processes player state changes on AWTK main thread */
static ret_t player_state_idle_handler(const idle_info_t* idle) {
    PlayerState state = (PlayerState)(intptr_t)idle->ctx;

    /* [GAP-7] Error handling: auto-skip or rescan */
    if (state == PLAYER_STATE_ERROR) {
        /* Issue #A4: unlock on error too, otherwise player stays locked forever */
        s_app.player_locked = false;
        s_app.error_count++;
        if (s_app.error_count >= 3) {
            printf("[music_app] 3 consecutive errors, triggering rescan\n");
            s_app.error_count = 0;
            post_ui_event(APP_EVENT_ERROR, 0);
            /* Cancel pending auto-next (now safe — we're on main thread) */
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

    /* Track finished → auto-advance via main thread
     * (musikcube POST_STREAM_MESSAGE → ProcessMessage pattern)
     * Decoder thread signals here via state callback → idle_queue → main thread.
     * music_app_next() → music_app_play() → async worker → safe to join old decoder. */
    if (state == PLAYER_STATE_TRACK_FINISHED) {
        printf("[music_app] Track finished, auto-next via main thread\n");
        music_app_next();
        return RET_REMOVE;
    }

    /* Reset error counter on successful play */
    if (state == PLAYER_STATE_PLAYING) {
        s_app.error_count = 0;
        /* Issue #A4: Player is prepared and playing — unlock.
         * Matches Android: mAppData.mIsMediaPlayerLocked = false
         * after MediaPlayer.onPrepared() callback. */
        s_app.player_locked = false;
    }

    /* [GAP-8+9] Natural track completion → delayed auto-next */
    if (state == PLAYER_STATE_STOPPED) {
        pthread_mutex_lock(&s_app.mutex);
        s_app.state.last_position_ms = 0;
        s_app.state.current_position_ms = 0;
        /* ★ Fix: Check if device still has a valid playlist.
         * After USB removal, the STOPPED callback from MediaPlayer::stop()
         * arrives via idle_queue.  By that time remove_device() has already
         * destroyed the music_list, so auto-next would try to play from a
         * gone device — potentially crashing or re-showing the play view. */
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

    /* [GAP-11] Save state on pause/stop */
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

    /* Issue #15/27 fix: dispatch all timer/UI work to AWTK main thread.
     * We pass the PlayerState as the ctx pointer (cast to intptr_t). */
    idle_queue(player_state_idle_handler, (void*)(intptr_t)state);
}

/* Issue #37: Idle handler to load album art and lyrics on AWTK main thread.
 * This avoids blocking the player callback thread with file I/O. */
static ret_t track_changed_load_media_idle(const idle_info_t* idle) {
    (void)idle;
    load_album_art_for_current();
    load_lyrics_for_current();
    return RET_REMOVE;
}

static void on_player_track(int index, const MusicInfo* info, void* user_data) {
    (void)user_data;
    (void)info;  /* Now always NULL — player only stores TrackRef */

    pthread_mutex_lock(&s_app.mutex);

    /* Resolve full MusicInfo from device's music_list by index.
     * The player's playlist indices correspond 1:1 with the device list
     * when playlist_type == PLAYLIST_TYPE_DEVICE. For sub-playlists
     * (folder/album/artist), we look up by filepath from the TrackRef. */
    s_app.state.current_info = NULL;
    if (s_app.player) {
        const TrackRef* ref = music_player_get_track_ref(s_app.player, index);
        if (ref) {
            /* Try direct index first (fast path for full device playlist) */
            int dev_idx = s_app.state.current_device_idx;
            if (dev_idx >= 0 && dev_idx < s_app.device_count) {
                storage_device_state_t* dev = &s_app.devices[dev_idx];
                if (dev->music_list) {
                    /* For DEVICE playlist, index matches directly */
                    if (s_app.state.playlist_type == PLAYLIST_TYPE_DEVICE &&
                        index >= 0 && index < dev->music_list->count) {
                        s_app.state.current_info = &dev->music_list->items[index];
                    } else {
                        /* Sub-playlist: linear search by filepath */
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

    /* Issue #37 fix: Dispatch album art and lyrics loading to the AWTK main
     * thread. These functions perform file I/O (fopen/fread) which would
     * block the player callback thread and delay state updates.
     * Android loads album art asynchronously via BitmapCache. */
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

/*============================================================================
 * Public API
 *==========================================================================*/

int music_app_init(music_app_ui_callback_t ui_cb) {
    if (s_app.inited) {
        fprintf(stderr, "[music_app] Already initialized\n");
        return -1;
    }

    /* Issue #25 fix: Do NOT memset the entire struct — that would corrupt
     * a previously-destroyed mutex on reinit. Initialize each field explicitly.
     * This also avoids zeroing any field that might be referenced by a
     * lingering thread from a prior deinit cycle. */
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
    s_app.player_locked = false;  /* Issue #A4 */
    s_app.last_prev_next_ms = 0;
    s_app.folder_paths.count = 0;
    s_app.album_groups.count = 0;
    s_app.artist_groups.count = 0;

    /* Initialize darray containers */
    StrPtrArray_init(&s_app.folder_paths, 64);
    GroupArray_init(&s_app.album_groups, 32);
    GroupArray_init(&s_app.artist_groups, 32);
    s_app.album_art_data = NULL;
    s_app.album_art_size = 0;
    s_app.album_art_path[0] = '\0';
    memset(&s_app.lyrics, 0, sizeof(s_app.lyrics));
    s_app.lyrics_path[0] = '\0';
    /* Issue #23: Initialize playlist type tracking */
    s_app.state.playlist_type = PLAYLIST_TYPE_DEVICE;

    /* Create player */
    s_app.player = music_player_create();
    if (!s_app.player) {
        fprintf(stderr, "[music_app] Failed to create player\n");
        /* Non-fatal: app can still scan and display, just not play */
    } else {
        music_player_set_state_callback(s_app.player, on_player_state, NULL);
        music_player_set_track_callback(s_app.player, on_player_track, NULL);
        music_player_set_position_callback(s_app.player, on_player_position, NULL);
        music_player_set_mode(s_app.player, s_app.state.play_mode);
    }

    /* Start USB monitor */
    /* Issue #61: Check return value — if netlink socket creation fails
     * (e.g. insufficient permissions), log a warning but continue.
     * The app can still function if devices are manually specified. */
    if (usb_monitor_start(on_storage_event, NULL) != 0) {
        fprintf(stderr, "[music_app] WARNING: USB monitor failed to start. "
                "Hot-plug detection will not work. Check permissions.\n");
    }

    /* Discover already-mounted devices */
    usb_monitor_scan_existing(on_storage_event, NULL);

    /* Initialize favorite manager (Issue #1) */
    favorite_init(NULL);

    /* Restore last play state */
    music_app_restore_state();

    /* [GAP-11] Start periodic state save (every 30 seconds)
     * Android: writeCurrentMediaTime on timer + pause/stop */
    s_app.save_timer_id = timer_add(periodic_save_cb, NULL, 30000);

    s_app.inited = true;
    printf("[music_app] Initialized, %d devices found\n", s_app.device_count);
    return 0;
}

void music_app_deinit(void) {
    if (!s_app.inited) return;

    music_app_save_state();

    /* Clean up timers */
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
        music_player_destroy(s_app.player);
        s_app.player = NULL;
    }

    /* Cleanup favorite manager (Issue #1) */
    favorite_deinit();

    /* Cleanup album art cache (Issue #7) */
    if (s_app.album_art_data) {
        free(s_app.album_art_data);
        s_app.album_art_data = NULL;
    }

    /* Cleanup lyrics cache (Issue #8) */
    if (s_app.lyrics.lines) {
        free(s_app.lyrics.lines);
        s_app.lyrics.lines = NULL;
    }

    /* Cleanup folder path cache (Issue #2) — free each strdup'd string */
    {
        int fi;
        for (fi = 0; fi < s_app.folder_paths.count; fi++) {
            free(s_app.folder_paths.items[fi]);
        }
        StrPtrArray_destroy(&s_app.folder_paths);
    }

    /* Cleanup classification caches — destroy inner MusicPtrArrays */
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
            music_list_destroy(s_app.devices[i].music_list);
        }
    }

    pthread_mutex_destroy(&s_app.mutex);
    memset(&s_app, 0, sizeof(s_app));

    printf("[music_app] Deinitialized\n");
}

const music_app_state_t* music_app_get_state(void) {
    return &s_app.state;
}

/*============================================================================
 * Async play from UI thread — Android prepareAsync pattern
 *
 * music_player_play is synchronous (can block on Destroy→join).
 * UI layer dispatches to worker thread so AWTK main loop stays responsive.
 * Decoder-thread callers (auto-advance) call music_player_play directly
 * from their own dispatch thread (see on_transport_stream_state Finished).
 *==========================================================================*/
typedef struct {
    MusicPlayerContext* player;
    int index;
} play_async_ctx_t;

static void* play_async_worker(void* arg) {
    play_async_ctx_t* pa = (play_async_ctx_t*)arg;
    if (pa) {
        music_player_play(pa->player, pa->index);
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
        /* fallback: inline (will block UI, but better than not playing) */
        music_player_play(s_app.player, index);
        free(pa);
    }
    pthread_attr_destroy(&attr);
}

void music_app_pause(void) {
    if (s_app.player) {
        music_player_pause(s_app.player);
    }
}

void music_app_resume(void) {
    if (s_app.player) {
        music_player_resume(s_app.player);
    }
}

void music_app_stop(void) {
    if (s_app.player) {
        s_app.player_locked = false;  /* Issue #A4: stop clears lock */
        music_player_stop(s_app.player);
    }
}

/* [GAP-6] Prev/next debounce — Android ControlHandler 500ms filter
 * Vehicle rotary knobs can fire 5-10 events in 100ms */
#define PREV_NEXT_DEBOUNCE_MS 500

void music_app_next(void) {
    uint64_t now = (uint64_t)time_now_ms();
    if (now > 0 && (now - s_app.last_prev_next_ms) < PREV_NEXT_DEBOUNCE_MS) {
        return; /* Debounce: ignore rapid repeated presses */
    }
    s_app.last_prev_next_ms = now;
    if (s_app.player) {
        music_player_next(s_app.player);
    }
}

void music_app_prev(void) {
    uint64_t now = (uint64_t)time_now_ms();
    if (now > 0 && (now - s_app.last_prev_next_ms) < PREV_NEXT_DEBOUNCE_MS) {
        return;
    }
    s_app.last_prev_next_ms = now;
    if (s_app.player) {
        music_player_prev(s_app.player);
    }
}

void music_app_seek(int position_ms) {
    if (s_app.player) {
        music_player_seek(s_app.player, position_ms);
    }
}

/*============================================================================
 * Issue #A3: Fast-forward / rewind
 * Mirrors Android LocalService.onFastForward() / onSeekRewind()
 * SEEK_STEP = 5000ms (configurable via MUSIC_APP_SEEK_STEP_MS)
 *==========================================================================*/

void music_app_seek_forward(int step_ms) {
    if (!s_app.player) return;
    if (step_ms <= 0) step_ms = MUSIC_APP_SEEK_STEP_MS;

    pthread_mutex_lock(&s_app.mutex);
    int pos = s_app.state.current_position_ms;
    int dur = s_app.state.current_duration_ms;
    pthread_mutex_unlock(&s_app.mutex);

    if (dur <= 0) return;  /* no valid duration yet */

    int target = pos + step_ms;
    if (target > dur) target = dur;
    music_player_seek(s_app.player, target);
}

void music_app_seek_backward(int step_ms) {
    if (!s_app.player) return;
    if (step_ms <= 0) step_ms = MUSIC_APP_SEEK_STEP_MS;

    pthread_mutex_lock(&s_app.mutex);
    int pos = s_app.state.current_position_ms;
    pthread_mutex_unlock(&s_app.mutex);

    int target = pos - step_ms;
    if (target < 0) target = 0;
    music_player_seek(s_app.player, target);
}

/*============================================================================
 * Issue #A4: Player lock
 * Mirrors Android mAppData.mIsMediaPlayerLocked
 * Prevents concurrent play commands during preparing state.
 *==========================================================================*/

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
    PlayerState st = music_player_get_state(s_app.player);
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
        music_player_set_mode(s_app.player, mode);
    }
}

void music_app_cycle_play_mode(void) {
    PlayMode cur = s_app.state.play_mode;
    PlayMode next = (PlayMode)((cur + 1) % 4);
    music_app_set_play_mode(next);
}

int music_app_get_playlist_count(void) {
    /* When player is available, use its playlist count.
     * When player is NULL (setup failed), fall back to device music_list
     * so the UI can still display the song list in browse-only mode. */
    if (s_app.player) {
        return music_player_get_playlist_count(s_app.player);
    }
    int dev_idx = s_app.state.current_device_idx;
    if (dev_idx < 0 || dev_idx >= s_app.device_count) return 0;
    storage_device_state_t* dev = &s_app.devices[dev_idx];
    return (dev->music_list) ? dev->music_list->count : 0;
}

const MusicInfo* music_app_get_track_info(int index) {
    /* Player now stores TrackRef (no full MusicInfo).
     * Resolve from device's music_list. For DEVICE playlist, index maps 1:1.
     * For sub-playlists, look up by filepath from the player's TrackRef.
     * When player is NULL (setup failed), read directly from device list. */

    int dev_idx = s_app.state.current_device_idx;
    if (dev_idx < 0 || dev_idx >= s_app.device_count) return NULL;

    storage_device_state_t* dev = &s_app.devices[dev_idx];
    if (!dev->music_list) return NULL;

    if (s_app.state.playlist_type == PLAYLIST_TYPE_DEVICE) {
        /* Fast path: direct index */
        if (index >= 0 && index < dev->music_list->count) {
            return &dev->music_list->items[index];
        }
        return NULL;
    }

    /* Sub-playlist: resolve via TrackRef filepath */
    const TrackRef* ref = music_player_get_track_ref(s_app.player, index);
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
    return s_app.player ? music_player_get_current_index(s_app.player) : -1;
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

    /* Stop current playback */
    music_app_stop();

    /* If scan done, load playlist using lightweight refs */
    if (dev->scan_done && dev->music_list && dev->music_list->count > 0) {
        set_player_playlist_from_list(dev->music_list);
        s_app.state.playlist_type = PLAYLIST_TYPE_DEVICE;
        post_ui_event(APP_EVENT_PLAYLIST_CHANGED, idx);
    } else if (!dev->scanning) {
        /* Trigger scan if not already running */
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

/*============================================================================
 * State persistence (mirrors Android Preferences read/write)
 *==========================================================================*/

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
                    music_player_set_mode(s_app.player, s_app.state.play_mode);
                }
            }
        } else if (strncmp(line, "device_idx=", 11) == 0) {
            /* device_idx is informational; actual device is discovered at runtime */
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

/*============================================================================
 * Issue #1: Favorite management API
 * Mirrors Android FavoriteManager add/remove/toggle
 *==========================================================================*/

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

/*============================================================================
 * Issue #2: Folder browsing API
 * Mirrors Android FolderListLayout + MediaFilePathScan
 *==========================================================================*/

/* Issue #55: qsort comparator for char** (pointer-to-string) arrays.
 * qsort passes pointers to array elements, so a/b are char**. */
static int str_ptr_cmp(const void* a, const void* b) {
    const char* sa = *(const char* const*)a;
    const char* sb = *(const char* const*)b;
    return strcmp(sa, sb);
}

/**
 * Build unique folder list from the current device's scanned files.
 * Extracts dirname(filepath) for each file and deduplicates.
 */
static void build_folder_cache(void) {
    /* Issue #14 fix: protect shared folder cache with mutex since this
     * runs on scan thread while UI thread may call get_folder_list(). */
    pthread_mutex_lock(&s_app.mutex);

    /* Free old cache — each element is a strdup'd string */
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

    /* Issue #55: O(n*log(n)) approach — collect all dirs, sort, dedup.
     * Android uses HashMap O(1) lookup; we use sort+unique which is simpler
     * in C and still much better than the O(n*m) linear scan.
     * For 10000 files with 500 folders: O(n*m)=5M strcmp vs O(n*log(n))=~130K. */

    /* Phase 1: Extract all directory paths (with duplicates) */
    char** all_dirs = (char**)malloc(list->count * sizeof(char*));
    int dir_count = 0;

    for (i = 0; i < list->count; i++) {
        /* Extract directory from filepath */
        char dir[MUSIC_MAX_PATH_LEN];
        snprintf(dir, sizeof(dir), "%s", list->items[i].filepath);
        char* slash = strrchr(dir, '/');
        if (slash && slash != dir) {
            *slash = '\0';
        } else {
            continue;
        }

        /* Populate folder_path in the MusicInfo */
        snprintf(list->items[i].folder_path, sizeof(list->items[i].folder_path),
                 "%s", dir);
        list->items[i].folder_index = i;

        if (all_dirs) {
            all_dirs[dir_count] = strdup(dir);
            if (all_dirs[dir_count]) dir_count++;
        }
    }

    /* Phase 2: Sort all directory paths */
    if (all_dirs && dir_count > 1) {
        qsort(all_dirs, dir_count, sizeof(char*), str_ptr_cmp);
    }

    /* Phase 3: Deduplicate — adjacent equal entries collapse */
    for (i = 0; i < dir_count; i++) {
        if (i == 0 || strcmp(all_dirs[i], all_dirs[i - 1]) != 0) {
            /* Unique entry — transfer ownership to folder_paths */
            StrPtrArray_push(&s_app.folder_paths, (const char**)&all_dirs[i]);
        } else {
            /* Duplicate — free */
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

    /* Issue #16 fix: Build a sub-playlist containing only songs in this folder,
     * then set it as the player's current playlist. This way next/prev stays
     * within the folder. Mirrors Android updatePlaylist(FOLDER_LIST, list). */
    MusicList* src = dev->music_list;
    int folder_len = (int)strlen(folder_path);

    /* Create temporary list for folder songs */
    MusicList* folder_list = music_list_create(src->count);
    if (!folder_list) return;

    int i;
    for (i = 0; i < src->count; i++) {
        if (strncmp(src->items[i].filepath, folder_path, folder_len) == 0
            && src->items[i].filepath[folder_len] == '/') {
            const char* rest = src->items[i].filepath + folder_len + 1;
            if (strchr(rest, '/') == NULL) {
                /* Direct child of this folder */
                if (folder_list->count < folder_list->capacity) {
                    folder_list->items[folder_list->count] = src->items[i];
                    folder_list->count++;
                }
            }
        }
    }

    if (folder_list->count == 0) {
        printf("[music_app] No files found in folder: %s\n", folder_path);
        music_list_destroy(folder_list);
        return;
    }

    /* Set the folder sub-list as the player's playlist */
    music_player_set_playlist(s_app.player, folder_list);

    /* Issue #23: Track playlist type */
    pthread_mutex_lock(&s_app.mutex);
    s_app.state.playlist_type = PLAYLIST_TYPE_FOLDER;
    pthread_mutex_unlock(&s_app.mutex);

    post_ui_event(APP_EVENT_PLAYLIST_CHANGED, dev_idx);

    /* Start playing the first song */
    music_app_play(0);

    /* folder_list data was copied by set_playlist; we can destroy the container */
    music_list_destroy(folder_list);
}

/*============================================================================
 * Issue #6: Search API
 * Mirrors Android MusicSearchFragment keyword matching
 *==========================================================================*/

/**
 * Case-insensitive substring search (portable).
 */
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

/*============================================================================
 * Issue #3: Album/Artist classification
 * Mirrors Android MediaService.classifyMediaInfoList()
 *==========================================================================*/

/**
 * Find or create a group by key in the given GroupArray.
 * Returns pointer to the group (may be invalidated by next push if realloc happens).
 */
static music_group_t* find_or_create_group(GroupArray* arr, const char* key) {
    int i;
    /* Empty key → use placeholder */
    const char* effective_key = (key && key[0]) ? key : "Unknown";

    for (i = 0; i < arr->count; i++) {
        if (strcmp(arr->items[i].key, effective_key) == 0) {
            return &arr->items[i];
        }
    }

    /* Create new group */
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
    /* Issue #14 fix: protect shared classification cache with mutex since
     * this runs on scan thread while UI thread may call get_album/artist_list(). */
    pthread_mutex_lock(&s_app.mutex);

    /* Destroy old groups' inner MusicPtrArrays before clearing */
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

        /* Album grouping */
        music_group_t* ag = find_or_create_group(
            &s_app.album_groups, info->album);
        if (ag) {
            MusicPtrArray_push(&ag->items, &info);
        }

        /* Artist grouping */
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

    /* Issue #17 fix: Build a sub-playlist from the group's items, then set it
     * as the player's playlist. This way next/prev stays within the album/artist.
     * Mirrors Android behavior where clicking a song in an album plays that
     * album as the current playlist. */
    MusicList* group_list = music_list_create(group->items.count);
    if (!group_list) return;

    int i;
    for (i = 0; i < group->items.count; i++) {
        if (group->items.items[i] && group_list->count < group_list->capacity) {
            group_list->items[group_list->count] = *(group->items.items[i]);
            group_list->count++;
        }
    }

    if (group_list->count == 0) {
        music_list_destroy(group_list);
        return;
    }

    music_player_set_playlist(s_app.player, group_list);

    /* Issue #23: Determine playlist type from group context.
     * Caller knows whether this is album or artist, but we infer from
     * album_groups vs artist_groups membership. Default to ALBUM. */
    pthread_mutex_lock(&s_app.mutex);
    /* Check if this group is in the artist_groups array */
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

    /* Play the selected track within the group */
    music_app_play(index);

    music_list_destroy(group_list);
}

/*============================================================================
 * Issue #8: LRC lyrics parser
 * Mirrors Android LyricsManager + LyricsRow
 *
 * LRC format: [mm:ss.xx] lyrics text
 * Example:    [00:12.50] Hello world
 *==========================================================================*/

/**
 * Parse a single LRC time tag "[mm:ss.xx]" and return milliseconds.
 * Returns -1 on parse failure.
 */
static int parse_lrc_time(const char* tag) {
    /* tag points to the character after '[' */
    int min = 0, sec = 0, ms = 0;

    /* Try [mm:ss.xx] or [mm:ss.xxx] or [mm:ss:xx] */
    if (sscanf(tag, "%d:%d.%d", &min, &sec, &ms) >= 2) {
        /* ms might be 2 or 3 digits; normalize to milliseconds */
        if (ms < 100) ms *= 10; /* e.g. ".05" → 50ms, ".5" → 500ms */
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

/* Sort comparator for lrc lines by time */
static int lrc_cmp(const void* a, const void* b) {
    const lrc_line_t* la = (const lrc_line_t*)a;
    const lrc_line_t* lb = (const lrc_line_t*)b;
    return la->time_ms - lb->time_ms;
}

/**
 * Parse a .lrc file into lrc_data_t.
 * Handles multiple time tags per line: [00:01.00][00:05.00] text
 */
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

        /* Extract all time tags and the text content */
        const char* p = line;
        int times[16];
        int time_count = 0;

        while (*p == '[' && time_count < 16) {
            const char* close = strchr(p, ']');
            if (!close) break;

            char tag[32];
            int tag_len = (int)(close - p - 1);
            if (tag_len <= 0 || tag_len >= (int)sizeof(tag)) {
                /* Skip non-time tags like [ti:Title] [ar:Artist] */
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

        /* p now points to the lyrics text */
        const char* text = p;

        /* Add an entry for each time tag */
        int ti;
        for (ti = 0; ti < time_count; ti++) {
            lrc_data_add(out, times[ti], text);
        }
    }

    fclose(fp);

    /* Sort by time */
    if (out->count > 1) {
        qsort(out->lines, out->count, sizeof(lrc_line_t), lrc_cmp);
    }

    printf("[music_app] Parsed LRC: %d lines from %s\n", out->count, lrc_path);
    return out->count > 0 ? 0 : -1;
}

/*============================================================================
 * Issue #8b: Extract embedded lyrics (USLT frame) from ID3v2 tag
 *
 * ID3v2 USLT frame layout:
 *   [1 byte]  text encoding (0=ISO-8859-1, 1=UTF-16 BOM, 2=UTF-16BE, 3=UTF-8)
 *   [3 bytes] language code (e.g. "eng", "zho", "chi", "\0\0\0")
 *   [string]  content descriptor (null-terminated, encoding-dependent)
 *   [string]  lyrics text (remaining bytes, encoding-dependent)
 *
 * This reuses the same ID3v2 tag-reading pattern as extract_apic_from_file().
 *==========================================================================*/

/* Reuse helper from APIC code (already defined above) */
static uint32_t read_be32_art(const uint8_t* p);
static uint32_t read_synchsafe_art(const uint8_t* p);

/**
 * Extract USLT lyrics text from an MP3 file's ID3v2 tag.
 * @param filepath    Path to the audio file.
 * @param out_text    Receives malloc'd UTF-8 text (caller must free).
 * @param out_len     Receives text length in bytes (excluding null terminator).
 * @return 0 on success, -1 if no USLT found.
 */
static int extract_uslt_from_file(const char* filepath,
                                   char** out_text, int* out_len) {
    FILE* fp = fopen(filepath, "rb");
    if (!fp) return -1;

    uint8_t header[10];
    if (fread(header, 1, 10, fp) != 10) { fclose(fp); return -1; }

    /* Verify ID3v2 header */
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

    /* Scan for USLT frame */
    uint32_t pos = 0;
    int found = -1;

    while (pos + 10 <= tag_size) {
        char frame_id[5];
        memcpy(frame_id, &tag_data[pos], 4);
        frame_id[4] = '\0';

        /* End of frames: non-uppercase/digit first byte */
        if (!isupper((unsigned char)frame_id[0]) &&
            !isdigit((unsigned char)frame_id[0])) break;

        uint32_t frame_size;
        if (version_major >= 4) {
            frame_size = read_synchsafe_art(&tag_data[pos + 4]);
        } else {
            frame_size = read_be32_art(&tag_data[pos + 4]);
        }

        /* uint16_t frame_flags = (tag_data[pos+8] << 8) | tag_data[pos+9]; */
        pos += 10; /* skip frame header */
        if (frame_size == 0 || pos + frame_size > tag_size) break;

        if (strcmp(frame_id, "USLT") == 0 && frame_size > 4) {
            uint32_t fpos = pos;
            uint8_t encoding = tag_data[fpos++];

            /* 3-byte language code (skip it) */
            fpos += 3;

            if (encoding == 0 || encoding == 3) {
                /* ISO-8859-1 or UTF-8: null-terminated strings */

                /* Skip content descriptor (null-terminated) */
                while (fpos < pos + frame_size && tag_data[fpos] != 0) fpos++;
                if (fpos < pos + frame_size) fpos++; /* skip null */

                /* Remaining is lyrics text */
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
                /* UTF-16 with BOM (1) or UTF-16BE (2): double-null terminated */
                int is_le = 0; /* default big-endian */

                if (encoding == 1 && fpos + 2 <= pos + frame_size) {
                    /* Check BOM for descriptor */
                    if (tag_data[fpos] == 0xFF && tag_data[fpos + 1] == 0xFE) {
                        is_le = 1; fpos += 2;
                    } else if (tag_data[fpos] == 0xFE && tag_data[fpos + 1] == 0xFF) {
                        is_le = 0; fpos += 2;
                    }
                }

                /* Skip content descriptor (double-null terminated UTF-16) */
                while (fpos + 1 < pos + frame_size) {
                    if (tag_data[fpos] == 0 && tag_data[fpos + 1] == 0) {
                        fpos += 2;
                        break;
                    }
                    fpos += 2;
                }

                /* Check for lyrics BOM */
                if (encoding == 1 && fpos + 2 <= pos + frame_size) {
                    if (tag_data[fpos] == 0xFF && tag_data[fpos + 1] == 0xFE) {
                        is_le = 1; fpos += 2;
                    } else if (tag_data[fpos] == 0xFE && tag_data[fpos + 1] == 0xFF) {
                        is_le = 0; fpos += 2;
                    }
                }

                /* Convert UTF-16 to UTF-8 (simple BMP-only conversion) */
                int u16_bytes = (int)(pos + frame_size - fpos);
                int u16_chars = u16_bytes / 2;
                if (u16_chars > 0) {
                    /* Worst case: each UTF-16 char → 3 UTF-8 bytes */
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
                            /* Skip null chars and surrogates */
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

            if (found == 0) break; /* got lyrics, stop scanning */
        }

        pos += frame_size;
    }

    free(tag_data);
    return found;
}

/**
 * Parse USLT text that contains LRC time tags into lrc_data_t.
 * If no time tags found, treat each non-empty line as a standalone lyric
 * with evenly-spaced timestamps (fallback for plain-text USLT without [mm:ss]).
 */
static int parse_uslt_to_lrc(const char* text, int text_len,
                              int duration_ms, lrc_data_t* out) {
    if (!text || text_len <= 0) return -1;

    lrc_data_clear(out);

    /* First pass: check if the text contains LRC time tags */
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
        /* Has LRC tags — parse exactly like parse_lrc_file but from string */
        const char* line_start = text;
        while (line_start && *line_start) {
            /* Find end of line */
            const char* line_end = strchr(line_start, '\n');
            int line_len = line_end ? (int)(line_end - line_start) : (int)strlen(line_start);

            /* Copy line to temp buffer */
            char line[1024];
            if (line_len >= (int)sizeof(line)) line_len = (int)sizeof(line) - 1;
            memcpy(line, line_start, line_len);
            line[line_len] = '\0';

            /* Strip \r */
            char* cr = strchr(line, '\r');
            if (cr) *cr = '\0';

            if (line[0] != '\0') {
                /* Extract time tags and text — same logic as parse_lrc_file */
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
        /* No LRC tags — plain text lyrics.
         * Distribute lines evenly across the track duration. */
        /* Count non-empty lines first */
        int n_lines = 0;
        const char* lp = text;
        while (lp && *lp) {
            const char* nl = strchr(lp, '\n');
            int llen = nl ? (int)(nl - lp) : (int)strlen(lp);
            /* Skip empty lines and \r-only lines */
            if (llen > 0 && !(llen == 1 && *lp == '\r')) {
                n_lines++;
            }
            lp = nl ? nl + 1 : NULL;
        }

        if (n_lines <= 0) {
            return -1;
        }

        /* Default duration if unknown: 4 minutes */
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
                /* Strip trailing \r */
                char* cr = strchr(line, '\r');
                if (cr) *cr = '\0';

                lrc_data_add(out, interval * (idx + 1), line);
                idx++;
            }

            lp = nl ? nl + 1 : NULL;
        }
    }

    /* Sort by time */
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

    /* Already checked for this track? (lyrics_path is set even when none found) */
    if (strcmp(s_app.lyrics_path, filepath) == 0) {
        return;
    }

    lrc_data_clear(&s_app.lyrics);
    s_app.lyrics_path[0] = '\0';

    /* Strategy 1: External .lrc file (highest priority) */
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

    /* Strategy 2: Embedded ID3v2 USLT lyrics (fallback) */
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

    /* Cache the path so we don't re-scan this track every 500ms */
    snprintf(s_app.lyrics_path, sizeof(s_app.lyrics_path), "%s", filepath);
    printf("[music_app] No lyrics found for %s\n", filepath);
}

const lrc_data_t* music_app_get_lyrics(void) {
    load_lyrics_for_current();
    return s_app.lyrics.count > 0 ? &s_app.lyrics : NULL;
}

int music_app_get_lyrics_line(int time_ms) {
    if (s_app.lyrics.count <= 0) return -1;

    /* Issue #24 fix: if time_ms is before the first lyric line (e.g. during
     * intro/prelude), return -1 to indicate "no lyric line active yet".
     * Android LyricsManager does not highlight any line during the intro. */
    if (time_ms < s_app.lyrics.lines[0].time_ms) return -1;

    /* Binary search for the last line whose time <= time_ms */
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

/*============================================================================
 * Issue #7: Album art (APIC frame) extraction from ID3v2
 * Mirrors Android BitmapCache.loadNativeImage()
 *
 * ID3v2 APIC frame layout:
 *   [1 byte]  encoding
 *   [string]  MIME type (null-terminated)
 *   [1 byte]  picture type (03 = cover front)
 *   [string]  description (null-terminated)
 *   [data]    image data (JPEG or PNG)
 *==========================================================================*/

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

    /* Scan for APIC frame */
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
            /* Parse APIC frame */
            uint32_t fpos = pos;
            /* uint8_t encoding = tag_data[fpos]; */
            fpos++; /* skip encoding byte */

            /* Skip MIME type (null-terminated string) */
            while (fpos < pos + frame_size && tag_data[fpos] != 0) fpos++;
            fpos++; /* skip null terminator */

            /* Skip picture type byte */
            fpos++;

            /* Skip description (null-terminated) */
            while (fpos < pos + frame_size && tag_data[fpos] != 0) fpos++;
            fpos++; /* skip null terminator */

            /* Remaining is image data */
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

    /* Already loaded for this track? */
    if (strcmp(s_app.album_art_path, filepath) == 0) {
        return;
    }

    /* Free old data */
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

/*============================================================================
 * Issue #32: ACC OFF/ON lifecycle handling
 * Mirrors Android LocalService.onAccOffBroadcastEvent() / onAccOnBroadcastEvent()
 *
 * ACC OFF: Save state + stop playback + stop time position update timer.
 *          This prevents the amplifier from driving speakers while the
 *          vehicle is off, and ensures state is persisted for next start.
 *
 * ACC ON:  Restore state. Actual resume is deferred until a storage device
 *          is scanned — the scan_done handler will resume if last_path is set.
 *==========================================================================*/

void music_app_on_acc_off(void) {
    printf("[music_app] ACC OFF — saving state and stopping playback\n");

    /* Save current playback position */
    music_app_save_state();

    /* Stop playback */
    if (s_app.player) {
        PlayerState st = music_player_get_state(s_app.player);
        if (st == PLAYER_STATE_PLAYING || st == PLAYER_STATE_PAUSED) {
            /* Remember that we were playing, so ACC ON can auto-resume */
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

    /* Save state again with the remembered position */
    music_app_save_state();
}

void music_app_on_acc_on(void) {
    printf("[music_app] ACC ON — restoring state\n");

    /* Restore state from disk. The actual resume playback will happen
     * when a storage device is mounted and scanned — scan_thread_func
     * checks last_path and auto-resumes. */
    music_app_restore_state();
}

/*============================================================================
 * Issue #36: Restore full device playlist
 * Mirrors Android: switching back to "All Songs" tab resets the playlist
 * to the complete device scan result (MusicPlaylistEx.mFirstPlaylistEx).
 *==========================================================================*/

void music_app_restore_full_playlist(void) {
    if (!s_app.player) return;

    int dev_idx = s_app.state.current_device_idx;
    if (dev_idx < 0 || dev_idx >= s_app.device_count) return;

    storage_device_state_t* dev = &s_app.devices[dev_idx];
    if (!dev->music_list || dev->music_list->count == 0) return;

    /* Re-set the full device list as the player's playlist (lightweight refs) */
    set_player_playlist_from_list(dev->music_list);

    /* Update playlist type */
    pthread_mutex_lock(&s_app.mutex);
    s_app.state.playlist_type = PLAYLIST_TYPE_DEVICE;
    pthread_mutex_unlock(&s_app.mutex);

    post_ui_event(APP_EVENT_PLAYLIST_CHANGED, dev_idx);

    printf("[music_app] Restored full playlist: %d tracks\n", dev->music_list->count);
}