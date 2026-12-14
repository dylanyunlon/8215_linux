#include "media_music_backend.h"
#include <media/vs_media_backend.h>
#include "media_music_engine.h"
#include "media_music_lyrics.h"
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <ctype.h>
#include <sys/stat.h>
#ifdef __linux__
#include <linux/magic.h>
#include <sys/vfs.h>
#endif

#define COMMAND_CAPACITY 32
#define MOUNT_CAPACITY 8

/** 控制队列项；只由播放线程执行，目录版本用于拒绝过期的选曲请求。 */
typedef struct {
    media_music_command_t type; /**< 播放控制命令类型。 */
    int value;                  /**< 命令参数；seek 使用毫秒，选曲使用零基索引。 */
    uint32_t revision;          /**< 选曲所依据的目录版本。 */
    vs_music_scope_t scope;  /**< 选曲时的分组范围。 */
    char key[512];              /**< 分组键副本，不借用调用方缓冲区。 */
} music_command_t;

/* mutex 保护控制队列、目录指针与快照；SDK 调用及磁盘 I/O 均在锁外执行。
 * generation 使用原子操作，扫描器借其取消任务；LVGL 不在这两个线程中调用。 */
static struct {
    pthread_mutex_t mutex;
    pthread_cond_t wake;
    pthread_t thread;
    pthread_t scan_thread;    /**< 独立的目录扫描/缓存线程。 */
    pthread_cond_t scan_wake; /**< 唤醒扫描器，避免与播放命令争用唤醒条件。 */
    bool scan_started;
    bool scan_requested; /**< 等待扫描器领取的最新请求。 */
    bool scan_needed;    /**< 首次激活、取消或主动重扫后需要启动扫描。 */
    char scan_paths[MOUNT_CAPACITY][512];
    int scan_path_count;
    int scan_generation;
    MusicList *pending_list; /**< 交接给播放线程的独立目录副本，消费时转移所有权。 */
    char pending_path[512];
    int pending_generation; /**< 副本所属扫描代次，旧代次结果不发布。 */
    int pending_error;
    bool pending_done; /**< 是否为该存储卷的最终校验结果。 */
    bool pending_ready;
    bool started;
    bool running;
    bool enabled;
    bool ended;
    volatile int generation;
    music_command_t commands[COMMAND_CAPACITY];
    unsigned head;
    unsigned count;
    vs_music_snapshot_t snapshot;
    const MusicList *catalogue;
    vs_music_scope_t scope;
    char key[512];
} backend = {.mutex = PTHREAD_MUTEX_INITIALIZER,
             .wake = PTHREAD_COND_INITIALIZER,
             .scan_wake = PTHREAD_COND_INITIALIZER};

static bool is_enabled(void)
{
    bool enabled;
    pthread_mutex_lock(&backend.mutex);
    enabled = backend.running && backend.enabled;
    pthread_mutex_unlock(&backend.mutex);
    return enabled;
}

static void set_error(int error)
{
    pthread_mutex_lock(&backend.mutex);
    backend.snapshot.last_error = error;
    if (error != 0)
        backend.snapshot.state = VS_MUSIC_ERROR;
    pthread_mutex_unlock(&backend.mutex);
    vs_media_backend_notify(VS_MEDIA_CHANGED_LOCAL);
    if (error != 0)
        fprintf(stderr, "[media-music] error=%d\n", error);
}

static void on_state(PlayerState state, void *user)
{
    (void)user;
    pthread_mutex_lock(&backend.mutex);
    if (state == PLAYER_STATE_PLAYING)
        backend.snapshot.state = VS_MUSIC_PLAYING;
    else if (state == PLAYER_STATE_PAUSED)
        backend.snapshot.state = VS_MUSIC_PAUSED;
    else if (state == PLAYER_STATE_STOPPED)
        backend.snapshot.state = VS_MUSIC_STOPPED;
    else if (state == PLAYER_STATE_IDLE)
        backend.snapshot.state = VS_MUSIC_IDLE;
    else
        backend.ended = true;
    pthread_mutex_unlock(&backend.mutex);
    vs_media_backend_notify(VS_MEDIA_CHANGED_LOCAL);
}

/*
 * SDK 使用 TrackRef 播放列表，切曲回调的 info 可能为空；在目录锁内补齐元数据。
 * index、path 与 ID3 一起更新，使封面和歌词跟随同一首歌，不能只更新曲目索引。
 */
static void on_track(int index, const MusicInfo *info, void *user)
{
    (void)user;
    pthread_mutex_lock(&backend.mutex);
    if (info == NULL && backend.catalogue != NULL && index >= 0 && index < backend.catalogue->count)
        info = &backend.catalogue->items[index];
    backend.snapshot.index = index;
    backend.snapshot.position_ms = 0;
    backend.ended = false;
    if (info != NULL) {
        const char *title = info->title[0] != '\0' ? info->title : info->filename;
        snprintf(backend.snapshot.title, sizeof(backend.snapshot.title), "%.*s",
                 MUSIC_MAX_TAG_LEN - 1, title);
        snprintf(backend.snapshot.artist, sizeof(backend.snapshot.artist), "%.*s",
                 MUSIC_MAX_TAG_LEN - 1, info->artist);
        snprintf(backend.snapshot.path, sizeof(backend.snapshot.path), "%.*s",
                 MUSIC_MAX_PATH_LEN - 1, info->filepath);
        backend.snapshot.duration_ms = info->duration_ms;
    }
    pthread_mutex_unlock(&backend.mutex);
    vs_media_backend_notify(VS_MEDIA_CHANGED_LOCAL);
}

static void on_position(int position_ms, int duration_ms, void *user)
{
    (void)user;
    pthread_mutex_lock(&backend.mutex);
    backend.snapshot.position_ms = position_ms;
    backend.snapshot.duration_ms = duration_ms;
    pthread_mutex_unlock(&backend.mutex);
    vs_media_backend_notify(VS_MEDIA_CHANGED_LOCAL);
}

static int mounted_paths(char paths[MOUNT_CAPACITY][512])
{
    static const char *prefixes[] = {"/mnt/usb", "/media/udisk", "/run/media/", "/tmp/mnt/usb",
                                     "/mnt/sd",  "/media/sd",    "/mnt/ext_sd", "/media/ext_sd"};
    char device[512], mount[512], filesystem[64], options[1024];
    int count = 0;
    FILE *mounts = fopen("/proc/mounts", "r");
    if (mounts == NULL)
        return 0;
    while (count < MOUNT_CAPACITY && fscanf(mounts, "%511s %511s %63s %1023s %*d %*d", device,
                                            mount, filesystem, options) == 4) {
        bool accepted = false;
        for (size_t index = 0; index < sizeof(prefixes) / sizeof(prefixes[0]); index++) {
            if (strncmp(mount, prefixes[index], strlen(prefixes[index])) == 0)
                accepted = true;
        }
        if (!accepted)
            continue;
        size_t output = 0;
        for (size_t input = 0; mount[input] != '\0' && output + 1 < 512; input++) {
            if (mount[input] == '\\' && mount[input + 1] >= '0' && mount[input + 1] <= '7' &&
                mount[input + 2] >= '0' && mount[input + 2] <= '7' && mount[input + 3] >= '0' &&
                mount[input + 3] <= '7') {
                paths[count][output++] =
                    (char)((mount[input + 1] - '0') * 64 + (mount[input + 2] - '0') * 8 +
                           mount[input + 3] - '0');
                input += 3;
            } else
                paths[count][output++] = mount[input];
        }
        paths[count++][output] = '\0';
    }
    fclose(mounts);
    return count;
}

static bool path_present(const char *path, char paths[MOUNT_CAPACITY][512], int count)
{
    for (int index = 0; index < count; index++) {
        if (strcmp(path, paths[index]) == 0)
            return true;
    }
    return false;
}

static int resume_paused_player(MusicPlayerContext *player)
{
    if (media_music_engine_player_get_state(player) == PLAYER_STATE_PAUSED)
        return media_music_engine_player_resume(player);
    return 0;
}

static int stop_player(MusicPlayerContext *player)
{
    int result = resume_paused_player(player);
    return result == 0 ? media_music_engine_player_stop(player) : result;
}

static void clear_playlist(MusicPlayerContext *player, MusicList **list)
{
    (void)stop_player(player);
    (void)media_music_engine_player_set_playlist_refs(player, NULL, 0);
    MusicList *previous = *list;
    *list = NULL;
    pthread_mutex_lock(&backend.mutex);
    backend.catalogue = NULL;
    backend.scope = VS_MUSIC_ALL;
    backend.key[0] = 0;
    backend.snapshot.catalogue_revision++;
    backend.snapshot.count = 0;
    backend.snapshot.index = -1;
    backend.snapshot.position_ms = 0;
    backend.snapshot.duration_ms = 0;
    backend.snapshot.title[0] = '\0';
    backend.snapshot.artist[0] = '\0';
    backend.snapshot.path[0] = '\0';
    backend.snapshot.mount_point[0] = '\0';
    backend.snapshot.state = VS_MUSIC_STOPPED;
    backend.ended = false;
    pthread_mutex_unlock(&backend.mutex);
    if (previous != NULL)
        media_music_engine_list_destroy(previous);
}

/** 扫描线程的私有目录；只发布副本，不将 SDK 扩容中的 items 借给 UI。 */
typedef struct {
    MusicList *list;          /**< 仅扫描线程可访问的 SDK 可变目录。 */
    const char *path;         /**< 当前任务栈上的挂载路径，回调期间有效。 */
    int generation;           /**< 当前任务的取消代次。 */
    int last_count;           /**< 上一次已发布的曲目数量。 */
    uint64_t last_publish_ms; /**< 上次发布的单调时钟毫秒值。 */
} music_scan_context_t;

static uint64_t scan_now_ms(void)
{
    struct timespec value;
    clock_gettime(CLOCK_MONOTONIC, &value);
    return (uint64_t)value.tv_sec * 1000u + (uint64_t)value.tv_nsec / 1000000u;
}

/** 字符串稳定校验值，用于区分缓存路径；不是安全或加密标识。 */
static uint32_t cache_hash(const char *text)
{
    uint32_t hash = 2166136261u;
    for (; *text; text++)
        hash = (hash ^ (unsigned char)*text) * 16777619u;
    return hash;
}

/** 读取存储卷 UUID；无法识别时跳过缓存，避免把另一张卡的目录误认成本卡。 */
static bool scan_cache_path(const char *mount, char *buffer, size_t capacity)
{
    char device[512], mounted[512], line[1024], uuid[128] = {0};
    FILE *mounts = fopen("/proc/mounts", "r");
    if (mounts == NULL)
        return false;
    device[0] = '\0';
    while (fgets(line, sizeof(line), mounts)) {
        if (sscanf(line, "%511s %511s", device, mounted) == 2 && strcmp(mounted, mount) == 0)
            break;
        device[0] = '\0';
    }
    fclose(mounts);
    if (device[0] == '\0')
        return false;
    for (const char *part = device; *part; part++)
        if (!isalnum((unsigned char)*part) && strchr("/_-.", *part) == NULL)
            return false;
    char command[560];
    snprintf(command, sizeof(command), "blkid '%s' 2>/dev/null", device);
    FILE *probe = popen(command, "r");
    if (probe == NULL)
        return false;
    if (fgets(line, sizeof(line), probe)) {
        char *value = strstr(line, " UUID=\"");
        if (value != NULL) {
            value += 7;
            size_t length = strcspn(value, "\"");
            if (length > 0 && length < sizeof(uuid)) {
                memcpy(uuid, value, length);
                uuid[length] = '\0';
            }
        }
    }
    pclose(probe);
    if (uuid[0] == '\0')
        return false;
    for (const char *part = uuid; *part; part++)
        if (!isalnum((unsigned char)*part) && *part != '-')
            return false;
    char volume_directory[768];
    const char *directory = getenv("HCN_MUSIC_CACHE_DIR");
    if (directory == NULL || directory[0] == '\0') {
        int length = snprintf(volume_directory, sizeof(volume_directory), "%s/.hcn-music-cache",
                              mount);
        if (length < 0 || (size_t)length >= sizeof(volume_directory))
            return false;
        directory = volume_directory;
    }
#ifdef _WIN32
    int created = mkdir(directory);
#else
    int created = mkdir(directory, 0755);
#endif
    if (created != 0 && errno != EEXIST)
        return false;
#ifdef __linux__
    /* 实机 JFFS2 上 SQLite WAL 报 I/O 错误；避开 SDK 会崩溃的失败路径。 */
    struct statfs filesystem;
    if (statfs(directory, &filesystem) != 0 || filesystem.f_type == JFFS2_SUPER_MAGIC) {
        fprintf(stderr, "[media-music] cache unavailable: %s\n", directory);
        return false;
    }
#endif
    int length = snprintf(buffer, capacity, "%s/%s-%08x.db", directory, uuid, cache_hash(mount));
    return length >= 0 && (size_t)length < capacity;
}

/** 扫描失败只结束当前扫描，不把仍在播放的曲目改成播放错误态。 */
static void scan_failed(int generation, int error)
{
    pthread_mutex_lock(&backend.mutex);
    if (generation == __atomic_load_n(&backend.generation, __ATOMIC_ACQUIRE)) {
        backend.snapshot.scanning = false;
        backend.snapshot.last_error = error;
    }
    pthread_mutex_unlock(&backend.mutex);
}

/** 增量发布前缀副本，最终结果转移所有权；持锁交接时不执行分配或磁盘访问。 */
static int scan_publish(music_scan_context_t *context, bool done, int error)
{
    int published_count = context->list->count;
    MusicList *copy = context->list;
    if (!done) {
        copy = media_music_engine_list_create(published_count > 0 ? published_count : 1);
        if (copy == NULL) {
            scan_failed(context->generation, -ENOMEM);
            return -ENOMEM;
        }
        for (int index = 0; index < published_count; index++) {
            if (media_music_engine_list_append(copy, &context->list->items[index]) < 0) {
                media_music_engine_list_destroy(copy);
                scan_failed(context->generation, -ENOMEM);
                return -ENOMEM;
            }
        }
    }
    pthread_mutex_lock(&backend.mutex);
    if (!backend.running || !backend.enabled ||
        context->generation != __atomic_load_n(&backend.generation, __ATOMIC_ACQUIRE)) {
        pthread_mutex_unlock(&backend.mutex);
        if (!done)
            media_music_engine_list_destroy(copy);
        return -ECANCELED;
    }
    MusicList *previous = backend.pending_list;
    backend.pending_list = copy;
    backend.pending_generation = context->generation;
    snprintf(backend.pending_path, sizeof(backend.pending_path), "%s", context->path);
    backend.pending_done = done;
    backend.pending_error = error;
    backend.pending_ready = true;
    if (done)
        context->list = NULL; /* 最终结果不再修改，直接转移所有权，避免再复制整份目录。 */
    pthread_cond_signal(&backend.wake);
    pthread_mutex_unlock(&backend.mutex);
    if (previous != NULL)
        media_music_engine_list_destroy(previous);
    context->last_count = published_count;
    context->last_publish_ms = scan_now_ms();
    return 0;
}

/** 首批 8 首立即发布；其后限频发布，防止每新增一首就复制整个目录。 */
static int scan_progress(int count, void *user)
{
    music_scan_context_t *context = user;
    if (context->generation != __atomic_load_n(&backend.generation, __ATOMIC_ACQUIRE))
        return -1;
    uint64_t elapsed = scan_now_ms() - context->last_publish_ms;
    if (context->last_count == 0 || (count - context->last_count >= 64 && elapsed >= 250) ||
        (count > context->last_count && elapsed >= 1000))
        return scan_publish(context, false, 0) == 0 ? 0 : -1;
    return 0;
}

/** 独立扫描线程只访问目录/缓存，不调用播放器；新请求用 generation 取消旧任务。 */
static void *music_scanner(void *user)
{
    (void)user;
    for (;;) {
        char paths[MOUNT_CAPACITY][512];
        int count, generation;
        pthread_mutex_lock(&backend.mutex);
        while (backend.running && !backend.scan_requested)
            pthread_cond_wait(&backend.scan_wake, &backend.mutex);
        if (!backend.running) {
            pthread_mutex_unlock(&backend.mutex);
            break;
        }
        memcpy(paths, backend.scan_paths, sizeof(paths));
        count = backend.scan_path_count;
        generation = backend.scan_generation;
        backend.scan_requested = false;
        pthread_mutex_unlock(&backend.mutex);
        for (int index = 0; index < count; index++) {
            MusicList *list = media_music_engine_list_create(MUSIC_INIT_CAPACITY);
            if (list == NULL) {
                scan_failed(generation, -ENOMEM);
                break;
            }
            music_scan_context_t context = {
                .list = list, .path = paths[index], .generation = generation};
            char cache[768];
            bool cached = scan_cache_path(paths[index], cache, sizeof(cache));
            if (cached && media_music_engine_db_load(list, cache) > 0) {
                /* 缓存中的绝对路径必须属于本挂载点，错误缓存不可发布。 */
                size_t length = strlen(paths[index]);
                bool valid = true;
                for (int track = 0; track < list->count; track++)
                    if (strncmp(list->items[track].filepath, paths[index], length) != 0 ||
                        list->items[track].filepath[length] != '/')
                        valid = false;
                if (valid) {
                    fprintf(stderr, "[media-music] cache hit: %s tracks=%d\n", paths[index],
                            list->count);
                    (void)scan_publish(&context, false, 0);
                }
            }
            media_music_engine_list_destroy(list);
            list = media_music_engine_list_create(MUSIC_INIT_CAPACITY);
            if (list == NULL) {
                scan_failed(generation, -ENOMEM);
                break;
            }
            context.list = list;
            /* 缓存先供 UI/播放使用，后台扫描始终使用独立的新列表。 */
            if (cached)
                (void)media_music_engine_scan_set_cache(cache);
            fprintf(stderr, "[media-music] scan begin: %s\n", paths[index]);
            int result = media_music_engine_scan_directory_cancellable(
                list, paths[index], &backend.generation, generation, scan_progress, &context);
            (void)media_music_engine_scan_set_cache(NULL);
            bool cancelled = generation != __atomic_load_n(&backend.generation, __ATOMIC_ACQUIRE);
            if (!cancelled && result >= 0 && cached) {
                char temporary[800];
                snprintf(temporary, sizeof(temporary), "%s.tmp", cache);
                if (media_music_engine_db_save(list, temporary) >= 0) {
                    if (rename(temporary, cache) != 0)
                        remove(temporary);
                } else
                    remove(temporary);
            }
            int tracks = list->count;
            if (!cancelled && (tracks > 0 || index == count - 1)) {
                (void)scan_publish(&context, true, result < 0 ? -EIO : 0);
                fprintf(stderr, "[media-music] scan done: %s tracks=%d result=%d\n", paths[index],
                        tracks, result);
            }
            bool found = tracks > 0;
            if (context.list != NULL)
                media_music_engine_list_destroy(context.list);
            if (cancelled || found)
                break;
        }
    }
    return NULL;
}

/** 排队最新挂载快照；扫描线程可取消，播放控制线程不等待扫描结束。 */
static void request_scan(char paths[MOUNT_CAPACITY][512], int count)
{
    pthread_mutex_lock(&backend.mutex);
    backend.scan_generation = __atomic_add_fetch(&backend.generation, 1, __ATOMIC_RELEASE);
    memcpy(backend.scan_paths, paths, sizeof(backend.scan_paths));
    backend.scan_path_count = count;
    backend.scan_requested = count > 0;
    backend.scan_needed = false;
    backend.snapshot.scanning = count > 0;
    pthread_cond_signal(&backend.scan_wake);
    pthread_mutex_unlock(&backend.mutex);
}

/** 找出同路径曲目，用于保留在播 UID 与索引顺序。仅处理不可变目录副本。 */
static int list_path_index(const MusicList *list, const char *path)
{
    if (list != NULL)
        for (int index = 0; index < list->count; index++)
            if (strcmp(list->items[index].filepath, path) == 0)
                return index;
    return -1;
}

/** 路径索引只借用不可变目录；槽值为节点索引加一，0 代表空槽。 */
typedef struct {
    const MusicList *list; /**< 索引引用的目录，须覆盖索引使用期。 */
    int *slots;            /**< 本索引拥有的开放寻址槽。 */
    size_t capacity;       /**< 槽数量，始终为 2 的幂。 */
} music_path_map_t;

static bool path_map_create(music_path_map_t *map, const MusicList *list)
{
    map->list = list;
    map->capacity = 16;
    while (list != NULL && map->capacity < (size_t)list->count * 2)
        map->capacity *= 2;
    map->slots = calloc(map->capacity, sizeof(*map->slots));
    if (map->slots == NULL)
        return false;
    if (list != NULL) {
        for (int index = 0; index < list->count; index++) {
            size_t slot = cache_hash(list->items[index].filepath) & (map->capacity - 1);
            while (map->slots[slot] != 0) {
                int previous = map->slots[slot] - 1;
                if (strcmp(list->items[previous].filepath, list->items[index].filepath) == 0)
                    break;
                slot = (slot + 1) & (map->capacity - 1);
            }
            map->slots[slot] = index + 1;
        }
    }
    return true;
}

static int path_map_find(const music_path_map_t *map, const char *file)
{
    size_t slot = cache_hash(file) & (map->capacity - 1);
    while (map->slots[slot] != 0) {
        int index = map->slots[slot] - 1;
        if (strcmp(map->list->items[index].filepath, file) == 0)
            return index;
        slot = (slot + 1) & (map->capacity - 1);
    }
    return -1;
}

/** 线性合并目录，保持旧顺序/UID；最终校验完成后移除过期条目。 */
static MusicList *merge_catalogue(const MusicList *previous, const MusicList *incoming, bool done)
{
    music_path_map_t old_map = {0}, new_map = {0};
    MusicList *merged = NULL;
    if (!path_map_create(&old_map, previous) || !path_map_create(&new_map, incoming))
        goto finished;
    int capacity = previous != NULL && !done ? previous->count : 0;
    if (previous != NULL && done)
        for (int index = 0; index < previous->count; index++)
            if (path_map_find(&new_map, previous->items[index].filepath) >= 0)
                capacity++;
    for (int index = 0; index < incoming->count; index++)
        if (path_map_find(&old_map, incoming->items[index].filepath) < 0)
            capacity++;
    merged = media_music_engine_list_create(capacity + 1);
    if (merged == NULL)
        goto finished;
    int next_uid = 0;
    if (previous != NULL) {
        for (int index = 0; index < previous->count; index++) {
            if (previous->items[index].uid >= next_uid)
                next_uid = previous->items[index].uid + 1;
            int found = path_map_find(&new_map, previous->items[index].filepath);
            if (done && found < 0)
                continue;
            MusicInfo info = found < 0 ? previous->items[index] : incoming->items[found];
            info.uid = previous->items[index].uid;
            if (media_music_engine_list_append(merged, &info) < 0)
                goto failed;
        }
    }
    for (int index = 0; index < incoming->count; index++) {
        if (path_map_find(&old_map, incoming->items[index].filepath) >= 0)
            continue;
        MusicInfo info = incoming->items[index];
        info.uid = next_uid++;
        if (media_music_engine_list_append(merged, &info) < 0)
            goto failed;
    }
    goto finished;
failed:
    media_music_engine_list_destroy(merged);
    merged = NULL;
finished:
    free(old_map.slots);
    free(new_map.slots);
    return merged;
}

/** 仅播放线程调用 SDK 替换 TrackRef；不调用 play/seek，现有 UID 保留当前流及播放位置。 */
static bool publish_scan_result(MusicPlayerContext *player, MusicList **list)
{
    pthread_mutex_lock(&backend.mutex);
    if (!backend.pending_ready) {
        pthread_mutex_unlock(&backend.mutex);
        return false;
    }
    MusicList *incoming = backend.pending_list;
    int generation = backend.pending_generation;
    bool done = backend.pending_done;
    int error = backend.pending_error;
    char mount[512];
    snprintf(mount, sizeof(mount), "%s", backend.pending_path);
    backend.pending_list = NULL;
    backend.pending_ready = false;
    bool valid =
        backend.enabled && generation == __atomic_load_n(&backend.generation, __ATOMIC_ACQUIRE);
    pthread_mutex_unlock(&backend.mutex);
    if (!valid) {
        media_music_engine_list_destroy(incoming);
        return false;
    }
    MusicList *merged = merge_catalogue(*list, incoming, done && error == 0);
    media_music_engine_list_destroy(incoming);
    if (merged == NULL) {
        scan_failed(generation, -ENOMEM);
        return false;
    }
    TrackRef *refs = calloc((size_t)merged->count + 1, sizeof(*refs));
    if (refs == NULL) {
        media_music_engine_list_destroy(merged);
        scan_failed(generation, -ENOMEM);
        return false;
    }
    for (int index = 0; index < merged->count; index++) {
        refs[index].uid = merged->items[index].uid;
        snprintf(refs[index].filepath, sizeof(refs[index].filepath), "%s",
                 merged->items[index].filepath);
    }
    vs_music_snapshot_t previous;
    media_music_backend_snapshot(&previous);
    int current = list_path_index(merged, previous.path);
    if (previous.index >= 0 && current < 0)
        (void)stop_player(player);
    int result = media_music_engine_player_set_playlist_refs(player, refs, merged->count);
    free(refs);
    if (result != 0) {
        media_music_engine_list_destroy(merged);
        scan_failed(generation, result);
        return false;
    }
    MusicList *old = *list;
    pthread_mutex_lock(&backend.mutex);
    *list = merged;
    backend.catalogue = merged;
    backend.snapshot.catalogue_revision++;
    backend.snapshot.count = merged->count;
    backend.snapshot.index = current;
    backend.snapshot.scanning = !done;
    backend.snapshot.last_error = error;
    snprintf(backend.snapshot.mount_point, sizeof(backend.snapshot.mount_point), "%s", mount);
    if (current >= 0) {
        const MusicInfo *info = &merged->items[current];
        snprintf(backend.snapshot.title, sizeof(backend.snapshot.title), "%s",
                 info->title[0] ? info->title : info->filename);
        snprintf(backend.snapshot.artist, sizeof(backend.snapshot.artist), "%s", info->artist);
    } else {
        backend.snapshot.path[0] = '\0';
        backend.snapshot.title[0] = '\0';
        backend.snapshot.artist[0] = '\0';
        backend.snapshot.position_ms = 0;
        backend.snapshot.duration_ms = 0;
    }
    pthread_mutex_unlock(&backend.mutex);
    if (old != NULL)
        media_music_engine_list_destroy(old);
    fprintf(stderr, "[media-music] catalogue tracks=%d scanning=%d current=%d position=%d\n",
            merged->count, !done, current, previous.position_ms);
    return true;
}

static bool matches_scope(const MusicInfo *info)
{
    const char *value = backend.scope == VS_MUSIC_FOLDER  ? info->folder_path
                        : backend.scope == VS_MUSIC_ALBUM ? info->album
                                                             : info->artist;
    return backend.scope == VS_MUSIC_ALL || strcmp(value, backend.key) == 0;
}
static int adjacent_index(const MusicList *list, int current, int delta, bool ended,
                          vs_music_mode_t mode)
{
    if (list == NULL || list->count == 0)
        return -1;
    if (ended && mode == VS_MUSIC_REPEAT_ONE && current >= 0)
        return current;
    int start = current;
    if (mode == VS_MUSIC_SHUFFLE)
        start = rand() % list->count;
    for (int step = 1; step <= list->count; step++) {
        int candidate = start + step * delta;
        if (ended && mode == VS_MUSIC_SEQUENCE && candidate >= list->count)
            return -1;
        candidate = (candidate % list->count + list->count) % list->count;
        if (matches_scope(&list->items[candidate]))
            return candidate;
    }
    return -1;
}

static int play_index(MusicPlayerContext *player, MusicList *list, int index)
{
    int result;
    if (!is_enabled())
        return -EAGAIN;
    if (list == NULL || list->count == 0)
        return -ENOENT;
    index = (index + list->count) % list->count;
    result = resume_paused_player(player);
    if (result == 0)
        result = media_music_engine_player_play(player, index);
    if (result == 0) {
        on_track(index, &list->items[index], NULL);
        set_error(0);
    }
    if (!is_enabled())
        (void)media_music_engine_player_pause(player);
    if (result != 0)
        set_error(result);
    return result;
}

/*
 * 播放线程串行执行 SDK 控制；扫描线程只通过不可变目录副本交接结果。
 * 调用 SDK 前不持有 backend.mutex，避免播放器同步回调再次获取同一把锁。
 */
static void *music_worker(void *user)
{
    MusicList *list = NULL;
    MusicPlayerContext *player = NULL;
    char previous_mounts[MOUNT_CAPACITY][512] = {{0}};
    int previous_count = -1;
    bool want_play = false;
    bool enabled_before = false;
    unsigned mount_ticks = 0;
    (void)user;
    if (!media_music_engine_available()) {
        set_error(-ENOSYS);
        pthread_mutex_lock(&backend.mutex);
        backend.running = false;
        pthread_cond_signal(&backend.scan_wake);
        pthread_mutex_unlock(&backend.mutex);
        return NULL;
    }
    player = media_music_engine_player_create();
    if (player == NULL) {
        set_error(-EIO);
        pthread_mutex_lock(&backend.mutex);
        backend.running = false;
        pthread_cond_signal(&backend.scan_wake);
        pthread_mutex_unlock(&backend.mutex);
        return NULL;
    }
    media_music_engine_player_set_state_callback(player, on_state, NULL);
    media_music_engine_player_set_track_callback(player, on_track, NULL);
    media_music_engine_player_set_position_callback(player, on_position, NULL);
    media_music_engine_player_set_mode(player, PLAY_MODE_SEQUENTIAL);
    pthread_mutex_lock(&backend.mutex);
    backend.snapshot.ready = true;
    vs_media_backend_notify(VS_MEDIA_CHANGED_LOCAL);
    pthread_mutex_unlock(&backend.mutex);
    fprintf(stderr, "[media-music] SDK ready\n");
    for (;;) {
        music_command_t command;
        bool have_command;
        bool running;
        bool enabled;
        bool ended;
        pthread_mutex_lock(&backend.mutex);
        running = backend.running;
        enabled = backend.enabled;
        ended = backend.ended;
        backend.ended = false;
        have_command = backend.count > 0;
        if (have_command) {
            command = backend.commands[backend.head];
            backend.head = (backend.head + 1) % COMMAND_CAPACITY;
            backend.count--;
        }
        pthread_mutex_unlock(&backend.mutex);
        if (!running)
            break;
        bool catalogue_changed = publish_scan_result(player, &list);
        if (catalogue_changed)
            vs_media_backend_notify(VS_MEDIA_CHANGED_LOCAL);
        vs_music_snapshot_t snapshot;
        media_music_backend_snapshot(&snapshot);
        if (list != NULL && snapshot.index >= 0) {
            int current = media_music_engine_player_get_current_index(player);
            if (current >= 0 && current < list->count && current != snapshot.index) {
                on_track(current, &list->items[current], NULL);
                media_music_backend_snapshot(&snapshot);
                ended = false;
            }
        }
        if (ended && enabled && want_play && list != NULL) {
            if (snapshot.duration_ms > 0 && snapshot.position_ms >= snapshot.duration_ms - 500) {
                int next = adjacent_index(list, snapshot.index, 1, true, snapshot.mode);
                if (next >= 0)
                    (void)play_index(player, list, next);
                else {
                    want_play = false;
                    (void)stop_player(player);
                }
            } else {
                want_play = false;
                set_error(-EIO);
            }
        }
        if (!enabled && snapshot.state == VS_MUSIC_PLAYING)
            (void)media_music_engine_player_pause(player);
        if (have_command) {
            int result = 0;
            if (command.type == MEDIA_MUSIC_COMMAND_PAUSE) {
                want_play = false;
                result = media_music_engine_player_pause(player);
            } else if (command.type == MEDIA_MUSIC_COMMAND_MODE) {
                if (command.value >= VS_MUSIC_SEQUENCE && command.value <= VS_MUSIC_SHUFFLE) {
                    pthread_mutex_lock(&backend.mutex);
                    backend.snapshot.mode = (vs_music_mode_t)command.value;
                    pthread_mutex_unlock(&backend.mutex);
                    media_music_engine_player_set_mode(player, (PlayMode)command.value);
                }
            } else if (command.type == MEDIA_MUSIC_COMMAND_SCAN) {
                pthread_mutex_lock(&backend.mutex);
                backend.scan_needed = true;
                pthread_mutex_unlock(&backend.mutex);
            } else if (enabled) {
                if (command.type == MEDIA_MUSIC_COMMAND_PLAY) {
                    want_play = true;
                    if (list != NULL) {
                        if (snapshot.state == VS_MUSIC_PAUSED && snapshot.index >= 0)
                            result = media_music_engine_player_resume(player);
                        else
                            result =
                                play_index(player, list, snapshot.index < 0 ? 0 : snapshot.index);
                    }
                } else if (command.type == MEDIA_MUSIC_COMMAND_NEXT ||
                           command.type == MEDIA_MUSIC_COMMAND_PREVIOUS) {
                    want_play = true;
                    if (list != NULL) {
                        int next = adjacent_index(list, snapshot.index < 0 ? -1 : snapshot.index,
                                                  command.type == MEDIA_MUSIC_COMMAND_NEXT ? 1 : -1,
                                                  false, snapshot.mode);
                        if (next >= 0)
                            result = play_index(player, list, next);
                    }
                } else if (command.type == MEDIA_MUSIC_COMMAND_PLAY_INDEX) {
                    if (command.revision == snapshot.catalogue_revision && command.value >= 0 &&
                        command.value < snapshot.count) {
                        want_play = true;
                        backend.scope = command.scope;
                        snprintf(backend.key, sizeof(backend.key), "%s", command.key);
                        result = play_index(player, list, command.value);
                    }
                } else if (command.type == MEDIA_MUSIC_COMMAND_SEEK)
                    result = media_music_engine_player_seek(player, command.value);
            }
            if (result != 0)
                set_error(result);
            if (!is_enabled())
                (void)media_music_engine_player_pause(player);
        }
        if (enabled && !enabled_before && want_play && list != NULL &&
            snapshot.state == VS_MUSIC_PAUSED)
            (void)media_music_engine_player_resume(player);
        enabled_before = enabled;
        pthread_mutex_lock(&backend.mutex);
        bool scan_needed = backend.scan_needed;
        pthread_mutex_unlock(&backend.mutex);
        if ((scan_needed && enabled) || mount_ticks++ >= 20) {
            char mounts[MOUNT_CAPACITY][512] = {{0}};
            int count = mounted_paths(mounts);
            bool changed =
                count != previous_count || memcmp(mounts, previous_mounts, sizeof(mounts)) != 0;
            mount_ticks = 0;
            if (snapshot.mount_point[0] != '\0' &&
                !path_present(snapshot.mount_point, mounts, count))
                clear_playlist(player, &list);
            if (enabled && (scan_needed || changed))
                request_scan(mounts, count);
            if (enabled) {
                memcpy(previous_mounts, mounts, sizeof(mounts));
                previous_count = count;
            }
        }
        media_music_backend_snapshot(&snapshot);
        if (catalogue_changed && enabled && want_play && list != NULL && list->count > 0 &&
            snapshot.index < 0)
            (void)play_index(player, list, 0);
        media_music_backend_snapshot(&snapshot);
        media_music_lyrics_update(snapshot.path, snapshot.duration_ms);
        if (have_command)
            vs_media_backend_notify(VS_MEDIA_CHANGED_LOCAL);
        pthread_mutex_lock(&backend.mutex);
        if (backend.running && backend.count == 0 && !backend.pending_ready) {
            struct timespec deadline;
            clock_gettime(CLOCK_REALTIME, &deadline);
            deadline.tv_nsec += 100000000;
            if (deadline.tv_nsec >= 1000000000) {
                deadline.tv_sec++;
                deadline.tv_nsec -= 1000000000;
            }
            pthread_cond_timedwait(&backend.wake, &backend.mutex, &deadline);
        }
        pthread_mutex_unlock(&backend.mutex);
    }
    media_music_engine_player_set_state_callback(player, NULL, NULL);
    media_music_engine_player_set_track_callback(player, NULL, NULL);
    media_music_engine_player_set_position_callback(player, NULL, NULL);
    clear_playlist(player, &list);
    media_music_engine_player_destroy(player);
    media_music_lyrics_clear();
    return NULL;
}

int media_music_backend_init(void)
{
    int result;
    pthread_mutex_lock(&backend.mutex);
    if (backend.started) {
        pthread_mutex_unlock(&backend.mutex);
        return 0;
    }
    memset(&backend.snapshot, 0, sizeof(backend.snapshot));
    backend.snapshot.index = -1;
    backend.scope = VS_MUSIC_ALL;
    backend.key[0] = '\0';
    backend.head = backend.count = 0;
    backend.enabled = false;
    backend.running = true;
    backend.ended = false;
    backend.scan_needed = true;
    backend.scan_requested = false;
    backend.pending_ready = false;
    backend.pending_list = NULL;
    result = pthread_create(&backend.scan_thread, NULL, music_scanner, NULL);
    backend.scan_started = result == 0;
    if (result == 0)
        result = pthread_create(&backend.thread, NULL, music_worker, NULL);
    if (result == 0)
        backend.started = true;
    else {
        backend.running = false;
        pthread_cond_signal(&backend.scan_wake);
    }
    bool join_scanner = result != 0 && backend.scan_started;
    pthread_mutex_unlock(&backend.mutex);
    if (join_scanner) {
        pthread_join(backend.scan_thread, NULL);
        backend.scan_started = false;
    }
    return result == 0 ? 0 : -result;
}
void media_music_backend_deinit(void)
{
    pthread_mutex_lock(&backend.mutex);
    if (!backend.started) {
        pthread_mutex_unlock(&backend.mutex);
        return;
    }
    backend.running = false;
    backend.enabled = false;
    __atomic_add_fetch(&backend.generation, 1, __ATOMIC_RELEASE);
    pthread_cond_signal(&backend.wake);
    pthread_cond_signal(&backend.scan_wake);
    pthread_mutex_unlock(&backend.mutex);
    pthread_join(backend.thread, NULL);
    if (backend.scan_started)
        pthread_join(backend.scan_thread, NULL);
    pthread_mutex_lock(&backend.mutex);
    backend.started = false;
    backend.scan_started = false;
    backend.snapshot.scanning = false;
    if (backend.pending_list != NULL) {
        media_music_engine_list_destroy(backend.pending_list);
        backend.pending_list = NULL;
    }
    backend.pending_ready = false;
    backend.snapshot.ready = false;
    pthread_mutex_unlock(&backend.mutex);
}
void media_music_backend_enable(bool enabled)
{
    pthread_mutex_lock(&backend.mutex);
    if (backend.enabled != enabled) {
        backend.enabled = enabled;
        if (!enabled) {
            if (backend.snapshot.scanning)
                backend.scan_needed = true;
            backend.snapshot.scanning = false;
            backend.scan_requested = false;
            __atomic_add_fetch(&backend.generation, 1, __ATOMIC_RELEASE);
            backend.head = backend.count = 0;
        }
        pthread_cond_signal(&backend.wake);
    }
    pthread_mutex_unlock(&backend.mutex);
}
int media_music_backend_command(media_music_command_t command, int value)
{
    int result = 0;
    pthread_mutex_lock(&backend.mutex);
    if (!backend.started || !backend.running)
        result = -ENODEV;
    else if (backend.count == COMMAND_CAPACITY)
        result = -EBUSY;
    else {
        unsigned tail = (backend.head + backend.count) % COMMAND_CAPACITY;
        backend.commands[tail].type = command;
        backend.commands[tail].value = value;
        backend.commands[tail].scope = VS_MUSIC_ALL;
        backend.commands[tail].key[0] = '\0';
        backend.count++;
        if (command == MEDIA_MUSIC_COMMAND_SCAN)
            __atomic_add_fetch(&backend.generation, 1, __ATOMIC_RELEASE);
        pthread_cond_signal(&backend.wake);
    }
    pthread_mutex_unlock(&backend.mutex);
    return result;
}
int media_music_backend_get_tracks(int first, vs_music_track_t *tracks, int capacity,
                                   uint32_t *revision)
{
    if (first < 0 || tracks == NULL || capacity <= 0 || revision == NULL)
        return -EINVAL;
    int count = 0;
    pthread_mutex_lock(&backend.mutex);
    *revision = backend.snapshot.catalogue_revision;
    if (backend.catalogue != NULL) {
        while (count < capacity && first < backend.catalogue->count) {
            const MusicInfo *info = &backend.catalogue->items[first];
            tracks[count].index = first++;
            tracks[count].duration_ms = info->duration_ms;
            snprintf(tracks[count].title, sizeof(tracks[count].title), "%.*s",
                     MUSIC_MAX_TAG_LEN - 1, info->title[0] ? info->title : info->filename);
            snprintf(tracks[count].artist, sizeof(tracks[count].artist), "%.*s",
                     MUSIC_MAX_TAG_LEN - 1, info->artist);
            snprintf(tracks[count].album, sizeof(tracks[count].album), "%.*s",
                     MUSIC_MAX_TAG_LEN - 1, info->album);
            snprintf(tracks[count].folder, sizeof(tracks[count].folder), "%.*s",
                     MUSIC_MAX_PATH_LEN - 1, info->folder_path);
            count++;
        }
    }
    pthread_mutex_unlock(&backend.mutex);
    return count;
}
int media_music_backend_play_index(int index, uint32_t revision)
{
    return media_music_backend_play_query(index, revision, VS_MUSIC_ALL, "");
}
int media_music_backend_play_query(int index, uint32_t revision, vs_music_scope_t scope,
                                   const char *key)
{
    int result = 0;
    pthread_mutex_lock(&backend.mutex);
    if (!backend.started || !backend.running)
        result = -ENODEV;
    else if (revision != backend.snapshot.catalogue_revision)
        result = -EAGAIN;
    else if (index < 0 || index >= backend.snapshot.count)
        result = -EINVAL;
    else if (backend.count == COMMAND_CAPACITY)
        result = -EBUSY;
    else {
        unsigned tail = (backend.head + backend.count) % COMMAND_CAPACITY;
        backend.commands[tail].type = MEDIA_MUSIC_COMMAND_PLAY_INDEX;
        backend.commands[tail].value = index;
        backend.commands[tail].revision = revision;
        backend.commands[tail].scope = scope;
        snprintf(backend.commands[tail].key, sizeof(backend.commands[tail].key), "%s", key);
        backend.count++;
        pthread_cond_signal(&backend.wake);
    }
    pthread_mutex_unlock(&backend.mutex);
    return result;
}
void media_music_backend_poll(void)
{
}
void media_music_backend_snapshot(vs_music_snapshot_t *snapshot)
{
    pthread_mutex_lock(&backend.mutex);
    *snapshot = backend.snapshot;
    pthread_mutex_unlock(&backend.mutex);
}
