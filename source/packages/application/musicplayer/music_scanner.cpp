
#include "music_scanner.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <dirent.h>
#include <sys/stat.h>
#include <cctype>
#include <cerrno>
#include <unistd.h>

#ifdef USE_HCN_TAG
#include "hcn_tag_bridge.h"
#endif


static const char *get_filename(const char *path)
{
    const char *p = strrchr(path, '/');
    return p ? p + 1 : path;
}

static const char *get_extension(const char *filename)
{
    const char *p = strrchr(filename, '.');
    return p ? p : "";
}

static void str_to_lower(char *dst, const char *src, size_t len)
{
    size_t i;
    for (i = 0; i < len - 1 && src[i]; i++)
        dst[i] = tolower((unsigned char)src[i]);
    dst[i] = '\0';
}

static void trim_tag(char *s)
{
    int len = strlen(s);
    while (len > 0 && (s[len-1] == ' ' || s[len-1] == '\0'))
        len--;
    s[len] = '\0';
}

bool music_is_audio_file(const char *filename)
{
    char ext[16];
    const char *p = get_extension(filename);
    if (!p || !*p) return false;

    str_to_lower(ext, p, sizeof(ext));

    return (strcmp(ext, MUSIC_EXT_MP3)  == 0 ||
            strcmp(ext, MUSIC_EXT_WAV)  == 0 ||
            strcmp(ext, MUSIC_EXT_FLAC) == 0 ||
            strcmp(ext, MUSIC_EXT_AAC)  == 0 ||
            strcmp(ext, MUSIC_EXT_OGG)  == 0 ||
            strcmp(ext, MUSIC_EXT_WMA)  == 0 ||
            strcmp(ext, MUSIC_EXT_M4A)  == 0);
}



static uint32_t read_synchsafe(const uint8_t *buf)
{
    return ((uint32_t)buf[0] << 21) |
           ((uint32_t)buf[1] << 14) |
           ((uint32_t)buf[2] << 7)  |
           ((uint32_t)buf[3]);
}

static uint32_t read_be32(const uint8_t *buf)
{
    return ((uint32_t)buf[0] << 24) |
           ((uint32_t)buf[1] << 16) |
           ((uint32_t)buf[2] << 8)  |
           ((uint32_t)buf[3]);
}

static void extract_text_frame(const uint8_t *data, uint32_t size,
                               char *out, size_t out_len)
{
    if (size < 1) return;

    uint8_t encoding = data[0];
    const uint8_t *text = data + 1;
    uint32_t text_len = size - 1;

    if (encoding == 0x00 || encoding == 0x03) {
        uint32_t copy_len = (text_len < out_len - 1) ? text_len : (out_len - 1);
        memcpy(out, text, copy_len);
        out[copy_len] = '\0';
    } else if (encoding == 0x01 || encoding == 0x02) {
        uint32_t offset = 0;
        if (encoding == 0x01 && text_len >= 2) {
            offset = 2;
        }
        size_t j = 0;
        for (uint32_t i = offset; i + 1 < text_len && j < out_len - 1; i += 2) {
            uint16_t ch;
            if (encoding == 0x01 && text_len >= 2 &&
                text[0] == 0xFF && text[1] == 0xFE) {
                ch = text[i] | (text[i+1] << 8);
            } else {
                ch = (text[i] << 8) | text[i+1];
            }
            if (ch == 0) break;
            if (ch < 0x80) {
                out[j++] = (char)ch;
            } else {
                out[j++] = '?';
            }
        }
        out[j] = '\0';
    }
    trim_tag(out);
}

int music_parse_id3v2(const char *filepath, MusicInfo *info)
{
#ifdef USE_HCN_TAG
    return hcn_tag_bridge_parse_tags(filepath, info);
#else
    FILE *fp = fopen(filepath, "rb");
    if (!fp) return -1;

    uint8_t header[10];
    if (fread(header, 1, 10, fp) != 10) {
        fclose(fp);
        return -1;
    }

    if (header[0] != 'I' || header[1] != 'D' || header[2] != '3') {
        fclose(fp);
        return -1;
    }

    uint8_t version_major = header[3];
    uint32_t tag_size = read_synchsafe(&header[6]);

    if (tag_size == 0 || tag_size > 10 * 1024 * 1024) {
        fclose(fp);
        return -1;
    }

    uint8_t *tag_data = (uint8_t *)malloc(tag_size);
    if (!tag_data) {
        fclose(fp);
        return -1;
    }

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

        if (!isupper(frame_id[0]) && !isdigit(frame_id[0])) break;

        uint32_t frame_size;
        if (version_major >= 4) {
            frame_size = read_synchsafe(&tag_data[pos + 4]);
        } else {
            frame_size = read_be32(&tag_data[pos + 4]);
        }

        pos += 10;

        if (frame_size == 0 || pos + frame_size > tag_size) break;

        if (strcmp(frame_id, "TIT2") == 0) {
            extract_text_frame(&tag_data[pos], frame_size,
                               info->title, MUSIC_MAX_TAG_LEN);
        } else if (strcmp(frame_id, "TPE1") == 0) {
            extract_text_frame(&tag_data[pos], frame_size,
                               info->artist, MUSIC_MAX_TAG_LEN);
        } else if (strcmp(frame_id, "TALB") == 0) {
            extract_text_frame(&tag_data[pos], frame_size,
                               info->album, MUSIC_MAX_TAG_LEN);
        } else if (strcmp(frame_id, "TRCK") == 0) {
            char tmp[32] = {0};
            extract_text_frame(&tag_data[pos], frame_size, tmp, sizeof(tmp));
            info->track_num = atoi(tmp);
        }

        pos += frame_size;
    }

    free(tag_data);
    return 0;
#endif
}


#define MAX_SCAN_DEPTH 20

static int music_list_ensure_capacity(MusicList *list)
{
    if (static_cast<int>(list->vec.size()) >= MUSIC_MAX_FILES) {
        fprintf(stderr, "[MusicScanner] Safety ceiling reached: %d files\n",
                MUSIC_MAX_FILES);
        return -1;
    }
    return 0;
}

static MusicInfo *music_list_append(MusicList *list)
{
    if (music_list_ensure_capacity(list) != 0) return nullptr;

    try {
        list->vec.emplace_back();
    } catch (const std::bad_alloc &) {
        return nullptr;
    }
    memset(&list->vec.back(), 0, sizeof(MusicInfo));
    list->sync_view();
    return &list->vec.back();
}


#ifdef USE_HCN_MDB
#include "hcn_mdb/hcn_mdb.h"
#include <pthread.h>

static pthread_mutex_t g_scan_cache_mtx = PTHREAD_MUTEX_INITIALIZER;
static hcn_mdb_t *g_scan_cache = NULL;

struct scan_cache_ctx {
    MusicInfo *info;
    const struct stat *st;
    bool hit;
};

static void copy_tag(char *dst, const char *src)
{
    if (src) {
        strncpy(dst, src, MUSIC_MAX_TAG_LEN - 1);
        dst[MUSIC_MAX_TAG_LEN - 1] = '\0';
    }
}

static int scan_cache_visitor(const hcn_mdb_song_t *s, void *user_data)
{
    struct scan_cache_ctx *c = (struct scan_cache_ctx *)user_data;
    MusicInfo *m = c->info;

    if (s->mtime != c->st->st_mtime || s->file_size != (int64_t)c->st->st_size)
        return 1;
    copy_tag(m->title, s->tags[HCN_MDB_TAG_TITLE]);
    copy_tag(m->artist, s->tags[HCN_MDB_TAG_ARTIST]);
    copy_tag(m->album, s->tags[HCN_MDB_TAG_ALBUM]);
    if (s->tags[HCN_MDB_TAG_TRACK]) m->track_num = atoi(s->tags[HCN_MDB_TAG_TRACK]);
    m->duration_ms = s->duration_ms > 0 ? s->duration_ms : 0;
    m->id3_parsed = s->id3_parsed;
    if (m->title[0] == '\0') {
        copy_tag(m->title, m->filename);
        char *dot = strrchr(m->title, '.');
        if (dot) *dot = '\0';
    }
    if (m->artist[0] == '\0') copy_tag(m->artist, "Unknown");
    if (m->album[0] == '\0') copy_tag(m->album, "Unknown");
    c->hit = true;
    return 1;
}
#endif

static bool scan_cache_fill(MusicInfo *info, const struct stat *st)
{
#ifdef USE_HCN_MDB
    struct scan_cache_ctx c = { info, st, false };
    pthread_mutex_lock(&g_scan_cache_mtx);
    if (g_scan_cache)
        hcn_mdb_find(g_scan_cache, info->filepath, scan_cache_visitor, &c);
    pthread_mutex_unlock(&g_scan_cache_mtx);
    return c.hit;
#else
    (void)info;
    (void)st;
    return false;
#endif
}

int music_scan_set_cache(const char *db_path)
{
#ifdef USE_HCN_MDB
    pthread_mutex_lock(&g_scan_cache_mtx);
    if (g_scan_cache) hcn_mdb_close(g_scan_cache);
    g_scan_cache = NULL;
    if (db_path && db_path[0] && hcn_mdb_is_db_file(db_path))
        g_scan_cache = hcn_mdb_open(db_path);
    int ret = g_scan_cache ? 0 : -1;
    pthread_mutex_unlock(&g_scan_cache_mtx);
    return ret;
#else
    (void)db_path;
    return -1;
#endif
}

static int scan_dir_recursive(MusicList *list, const char *dir_path,
                              const char *device_name, int depth)
{
    if (depth > MAX_SCAN_DEPTH) {
        fprintf(stderr, "[MusicScanner] Max depth reached: %s\n", dir_path);
        return 0;
    }

    DIR *dir = opendir(dir_path);
    if (!dir) {
        fprintf(stderr, "[MusicScanner] Cannot open dir: %s (%s)\n",
                dir_path, strerror(errno));
        return -1;
    }

    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 ||
            strcmp(entry->d_name, "..") == 0)
            continue;

        if (entry->d_name[0] == '.')
            continue;

        char fullpath[MUSIC_MAX_PATH_LEN];
        snprintf(fullpath, sizeof(fullpath), "%s/%s", dir_path, entry->d_name);

        struct stat st;
        if (lstat(fullpath, &st) != 0) continue;

        if (S_ISLNK(st.st_mode)) continue;

        if (S_ISDIR(st.st_mode)) {
            if (strstr(fullpath, "/Android") ||
                strstr(fullpath, "/LOST.DIR") ||
                strstr(fullpath, "/System Volume Information") ||
                strstr(fullpath, "/DCIM")) {
                continue;
            }

            char nomedia[MUSIC_MAX_PATH_LEN];
            snprintf(nomedia, sizeof(nomedia), "%s/.nomedia", fullpath);
            struct stat nm_st;
            if (stat(nomedia, &nm_st) == 0) continue;

            scan_dir_recursive(list, fullpath, device_name, depth + 1);
        } else if (S_ISREG(st.st_mode)) {
#ifdef USE_HCN_TAG
            if (hcn_tag_bridge_is_cue(entry->d_name)) {
                int added = hcn_tag_bridge_scan_cue(fullpath, dir_path, list);
                if (added > 0)
                    printf("[MusicScanner] CUE: %d tracks from %s\n", added, entry->d_name);
                continue;
            }
#endif
            if (!music_is_audio_file(entry->d_name)) continue;

            MusicInfo *info = music_list_append(list);
            if (!info) {
                fprintf(stderr, "[MusicScanner] Cannot grow list, "
                        "stopping at %d files\n", list->count);
                closedir(dir);
                return 0;
            }

            info->uid = list->count;
            info->media_type = MEDIA_TYPE_MUSIC;
            info->file_size = (uint32_t)st.st_size;
            strncpy(info->filepath, fullpath, MUSIC_MAX_PATH_LEN - 1);
            strncpy(info->filename, entry->d_name, MUSIC_MAX_TAG_LEN - 1);
            strncpy(info->device_name, device_name, MUSIC_MAX_PATH_LEN - 1);
            if (scan_cache_fill(info, &st)) continue;

            char ext[16];
            str_to_lower(ext, get_extension(entry->d_name), sizeof(ext));

            if (strcmp(ext, MUSIC_EXT_MP3) == 0) {
                if (music_parse_id3v2(fullpath, info) == 0) {
#ifdef USE_HCN_TAG
                    info->id3_parsed = 2;
#else
                    info->id3_parsed = 1;
#endif
                } else {
                    strncpy(info->title, entry->d_name, MUSIC_MAX_TAG_LEN - 1);
                    char *dot = strrchr(info->title, '.');
                    if (dot) *dot = '\0';
                }
            } else {
                strncpy(info->title, entry->d_name, MUSIC_MAX_TAG_LEN - 1);
                char *dot = strrchr(info->title, '.');
                if (dot) *dot = '\0';
            }

            if (info->title[0] == '\0') {
                strncpy(info->title, entry->d_name, MUSIC_MAX_TAG_LEN - 1);
                char *dot = strrchr(info->title, '.');
                if (dot) *dot = '\0';
            }

            if (info->artist[0] == '\0')
                strncpy(info->artist, "Unknown", MUSIC_MAX_TAG_LEN - 1);
            if (info->album[0] == '\0')
                strncpy(info->album, "Unknown", MUSIC_MAX_TAG_LEN - 1);

            printf("[MusicScanner] [%d] %s - %s (%s) id3=%d\n",
                   info->uid, info->artist, info->title, info->filepath,
                   info->id3_parsed);
        }
    }

    closedir(dir);
    return 0;
}

MusicList *music_list_create(int capacity)
{
    if (capacity <= 0)
        capacity = MUSIC_INIT_CAPACITY;
    if (capacity > MUSIC_INIT_CAPACITY)
        capacity = MUSIC_INIT_CAPACITY;

    MusicList *list = new (std::nothrow) MusicList();
    if (!list) return nullptr;

    try {
        list->vec.reserve(capacity);
    } catch (const std::bad_alloc &) {
        delete list;
        return nullptr;
    }
    list->state = SCAN_IDLE;
    list->scan_path[0] = '\0';
    list->sync_view();
    return list;
}

void music_list_destroy(MusicList *list)
{
    delete list;
}

int music_list_append(MusicList *list, const MusicInfo *info)
{
    if (!list || !info) return -1;
    try {
        list->vec.push_back(*info);
    } catch (const std::bad_alloc &) {
        return -1;
    }
    list->sync_view();
    return 0;
}

void music_list_swap_contents(MusicList *dst, MusicList *src)
{
    if (!dst || !src) return;
    dst->vec.swap(src->vec);
    dst->state = src->state;
    dst->sync_view();
    src->sync_view();
}

int music_scan_directory(MusicList *list, const char *dir_path)
{
    if (!list || !dir_path) return -1;

    list->state = SCAN_SCANNING;
    list->vec.clear();
    list->sync_view();
    strncpy(list->scan_path, dir_path, MUSIC_MAX_PATH_LEN - 1);

    printf("[MusicScanner] Start scanning: %s\n", dir_path);

    int ret = scan_dir_recursive(list, dir_path, dir_path, 0);

    list->state = (ret == 0) ? SCAN_DONE : SCAN_ERROR;
    printf("[MusicScanner] Scan complete: %d files found\n", list->count);

    return ret;
}


static bool is_mount_alive(const char *mount_point) {
    struct stat st;
    if (stat(mount_point, &st) != 0) return false;
    return S_ISDIR(st.st_mode);
}

static int scan_dir_recursive_cancellable(
        MusicList *list,
        const char *dir_path,
        const char *device_name,
        int depth,
        const char *mount_root,
        const volatile int *cancel_flag,
        int expected_gen,
        scan_progress_fn progress_cb,
        void *cb_ctx)
{
    if (depth > MAX_SCAN_DEPTH) return 0;

    if (cancel_flag && *cancel_flag != expected_gen) {
        printf("[MusicScanner] Scan cancelled (gen mismatch) at %s\n", dir_path);
        return -2;
    }
    if (!is_mount_alive(mount_root)) {
        printf("[MusicScanner] Mount gone during scan: %s\n", mount_root);
        return -2;
    }

    DIR *dir = opendir(dir_path);
    if (!dir) {
        if (errno == ENOENT || errno == EACCES || errno == EIO) {
            fprintf(stderr, "[MusicScanner] Dir inaccessible (device removed?): %s\n",
                    dir_path);
            return -2;
        }
        return -1;
    }

    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (entry->d_name[0] == '.') continue;

        if (list->count > 0 && (list->count % SCAN_PROGRESS_INTERVAL) == 0) {
            if (cancel_flag && *cancel_flag != expected_gen) {
                closedir(dir);
                return -2;
            }
            if (!is_mount_alive(mount_root)) {
                closedir(dir);
                return -2;
            }
            if (progress_cb) {
                int cb_ret = progress_cb(list->count, cb_ctx);
                if (cb_ret != 0) {
                    closedir(dir);
                    return -2;
                }
            }
        }

        char fullpath[MUSIC_MAX_PATH_LEN];
        snprintf(fullpath, sizeof(fullpath), "%s/%s", dir_path, entry->d_name);

        struct stat st;
        if (lstat(fullpath, &st) != 0) {
            if (errno == EIO || errno == ENOENT) continue;
            continue;
        }

        if (S_ISLNK(st.st_mode)) continue;

        if (S_ISDIR(st.st_mode)) {
            if (strstr(fullpath, "/Android") ||
                strstr(fullpath, "/LOST.DIR") ||
                strstr(fullpath, "/System Volume Information") ||
                strstr(fullpath, "/DCIM")) {
                continue;
            }

            char nomedia[MUSIC_MAX_PATH_LEN];
            snprintf(nomedia, sizeof(nomedia), "%s/.nomedia", fullpath);
            struct stat nm_st;
            if (stat(nomedia, &nm_st) == 0) continue;

            int ret = scan_dir_recursive_cancellable(
                list, fullpath, device_name, depth + 1,
                mount_root, cancel_flag, expected_gen,
                progress_cb, cb_ctx);
            if (ret == -2) {
                closedir(dir);
                return -2;
            }
        } else if (S_ISREG(st.st_mode)) {
#ifdef USE_HCN_TAG
            if (hcn_tag_bridge_is_cue(entry->d_name)) {
                int added = hcn_tag_bridge_scan_cue(fullpath, dir_path, list);
                if (added > 0)
                    printf("[MusicScanner] CUE: %d tracks from %s\n", added, entry->d_name);
                continue;
            }
#endif
            if (!music_is_audio_file(entry->d_name)) continue;

            if (music_list_ensure_capacity(list) != 0) {
                fprintf(stderr, "[MusicScanner] Cannot grow list, "
                        "stopping at %d files\n", list->count);
                closedir(dir);
                return 0;
            }

            MusicInfo *info = music_list_append(list);
            if (!info) break;

            info->uid = list->count + 1;
            info->media_type = MEDIA_TYPE_MUSIC;
            info->file_size = (uint32_t)st.st_size;
            strncpy(info->filepath, fullpath, MUSIC_MAX_PATH_LEN - 1);
            strncpy(info->filename, entry->d_name, MUSIC_MAX_TAG_LEN - 1);
            strncpy(info->device_name, device_name, MUSIC_MAX_PATH_LEN - 1);
            if (scan_cache_fill(info, &st)) continue;

            char ext[16];
            str_to_lower(ext, get_extension(entry->d_name), sizeof(ext));

            if (strcmp(ext, MUSIC_EXT_MP3) == 0) {
                if (music_parse_id3v2(fullpath, info) == 0) {
#ifdef USE_HCN_TAG
                    info->id3_parsed = 2;
#else
                    info->id3_parsed = 1;
#endif
                } else {
                    strncpy(info->title, entry->d_name, MUSIC_MAX_TAG_LEN - 1);
                    char *dot = strrchr(info->title, '.');
                    if (dot) *dot = '\0';
                }
            } else {
                strncpy(info->title, entry->d_name, MUSIC_MAX_TAG_LEN - 1);
                char *dot = strrchr(info->title, '.');
                if (dot) *dot = '\0';
            }

            if (info->title[0] == '\0') {
                strncpy(info->title, entry->d_name, MUSIC_MAX_TAG_LEN - 1);
                char *dot = strrchr(info->title, '.');
                if (dot) *dot = '\0';
            }

            if (info->artist[0] == '\0')
                strncpy(info->artist, "Unknown", MUSIC_MAX_TAG_LEN - 1);
            if (info->album[0] == '\0')
                strncpy(info->album, "Unknown", MUSIC_MAX_TAG_LEN - 1);

            usleep(3000);
        }
    }

    closedir(dir);
    return 0;
}

int music_scan_directory_cancellable(
        MusicList *list,
        const char *dir_path,
        const volatile int *cancel_flag,
        int expected_gen,
        scan_progress_fn progress_cb,
        void *cb_ctx)
{
    if (!list || !dir_path) return -1;

    list->state = SCAN_SCANNING;
    list->vec.clear();
    list->sync_view();
    strncpy(list->scan_path, dir_path, MUSIC_MAX_PATH_LEN - 1);

    printf("[MusicScanner] Start cancellable scan: %s (gen=%d)\n",
           dir_path, expected_gen);

    int ret = scan_dir_recursive_cancellable(
        list, dir_path, dir_path, 0,
        dir_path,
        cancel_flag, expected_gen,
        progress_cb, cb_ctx);

    if (ret == -2) {
        list->state = SCAN_IDLE;
        printf("[MusicScanner] Scan cancelled at %d files\n", list->count);
        return -2;
    }

    list->state = (ret == 0) ? SCAN_DONE : SCAN_ERROR;
    printf("[MusicScanner] Scan complete: %d files found\n", list->count);
    return list->count;
}


int music_db_save_text(const MusicList *list, const char *db_path)
{
    if (!list || !db_path) return -1;
#ifdef USE_HCN_MDB
    return -1;
#endif

    char dir[MUSIC_MAX_PATH_LEN];
    strncpy(dir, db_path, MUSIC_MAX_PATH_LEN - 1);
    char *slash = strrchr(dir, '/');
    if (slash) {
        *slash = '\0';
        mkdir(dir, 0755);
    }

    FILE *fp = fopen(db_path, "w");
    if (!fp) {
        fprintf(stderr, "[MusicScanner] Cannot create text DB: %s (%s)\n",
                db_path, strerror(errno));
        return -1;
    }

    fprintf(fp, "#uid\ttype\ttitle\tartist\talbum\tduration\ttrack\tpath\tfilename\tdevice\tsize\n");

    for (int i = 0; i < list->count; i++) {
        const MusicInfo *m = &list->items[i];
        fprintf(fp, "%d\t%d\t%s\t%s\t%s\t%d\t%d\t%s\t%s\t%s\t%u\n",
                m->uid, m->media_type,
                m->title, m->artist, m->album,
                m->duration_ms, m->track_num,
                m->filepath, m->filename,
                m->device_name, m->file_size);
    }

    fclose(fp);
    printf("[MusicScanner] Text DB saved: %d records -> %s\n", list->count, db_path);
    return 0;
}

int music_db_load_text(MusicList *list, const char *db_path)
{
    if (!list || !db_path) return -1;
#ifdef USE_HCN_MDB
    return -1;
#endif

    FILE *fp = fopen(db_path, "r");
    if (!fp) return -1;

    char line[2048];
    list->vec.clear();
    list->sync_view();

    while (fgets(line, sizeof(line), fp)) {
        if (line[0] == '#') continue;

        if (music_list_ensure_capacity(list) != 0) {
            fprintf(stderr, "[MusicScanner] Cannot grow list during text DB load, "
                    "stopping at %d records\n", list->count);
            break;
        }

        MusicInfo *m = music_list_append(list);
        if (!m) break;

        int tmp_type = 0;
        int n = sscanf(line, "%d\t%d\t", &m->uid, &tmp_type);
        if (n < 2) continue;
        m->media_type = (MediaType)tmp_type;

        char *fields[11];
        int field_count = 0;
        char *p = line;
        while (field_count < 11 && p) {
            fields[field_count++] = p;
            p = strchr(p, '\t');
            if (p) *p++ = '\0';
        }

        if (field_count >= 11) {
            strncpy(m->title, fields[2], MUSIC_MAX_TAG_LEN - 1);
            strncpy(m->artist, fields[3], MUSIC_MAX_TAG_LEN - 1);
            strncpy(m->album, fields[4], MUSIC_MAX_TAG_LEN - 1);
            m->duration_ms = atoi(fields[5]);
            m->track_num = atoi(fields[6]);
            strncpy(m->filepath, fields[7], MUSIC_MAX_PATH_LEN - 1);
            strncpy(m->filename, fields[8], MUSIC_MAX_TAG_LEN - 1);
            strncpy(m->device_name, fields[9], MUSIC_MAX_PATH_LEN - 1);
            m->file_size = (uint32_t)strtoul(fields[10], NULL, 10);
        }
    }

    fclose(fp);
    list->state = SCAN_DONE;
    printf("[MusicScanner] Text DB loaded: %d records from %s\n", list->count, db_path);
    return list->count;
}


#ifdef USE_HCN_MDB

static int feed_song_to_hcn_mdb(hcn_mdb_t *db, const MusicInfo *m)
{
    hcn_mdb_song_t si;
    memset(&si, 0, sizeof(si));

    si.uri = m->filepath;

    struct stat st;
    if (stat(m->filepath, &st) == 0) {
        si.mtime = st.st_mtime;
        si.file_size = (int64_t)st.st_size;
    }

    si.duration_ms = m->duration_ms;
    si.id3_parsed = m->id3_parsed;

    char track_str[16];
    if (m->track_num > 0) {
        snprintf(track_str, sizeof(track_str), "%d", m->track_num);
    } else {
        track_str[0] = '\0';
    }

    si.tags[HCN_MDB_TAG_TITLE]  = m->title;
    si.tags[HCN_MDB_TAG_ARTIST] = m->artist;
    si.tags[HCN_MDB_TAG_ALBUM]  = m->album;
    si.tags[HCN_MDB_TAG_TRACK]  = track_str[0] ? track_str : NULL;

    return hcn_mdb_add_song(db, &si);
}

struct load_ctx {
    MusicList *list;
};

static int hcn_mdb_to_musiclist_visitor(const hcn_mdb_song_t *song, void *user_data)
{
    struct load_ctx *ctx = (struct load_ctx *)user_data;
    MusicList *list = ctx->list;

    MusicInfo *m = music_list_append(list);
    if (!m) return -1;

    m->uid = list->count;
    m->media_type = MEDIA_TYPE_MUSIC;

    if (song->uri)
        strncpy(m->filepath, song->uri, MUSIC_MAX_PATH_LEN - 1);

    const char *fn = get_filename(m->filepath);
    if (fn)
        strncpy(m->filename, fn, MUSIC_MAX_TAG_LEN - 1);

    strncpy(m->device_name, "device1", MUSIC_MAX_PATH_LEN - 1);

    strncpy(m->folder_path, m->filepath, MUSIC_MAX_PATH_LEN - 1);
    char *last_slash = strrchr(m->folder_path, '/');
    if (last_slash)
        *last_slash = '\0';
    else
        m->folder_path[0] = '\0';

    m->duration_ms = song->duration_ms > 0 ? song->duration_ms : 0;
    m->id3_parsed = song->id3_parsed;
    m->file_size = (uint32_t)song->file_size;

    if (song->tags[HCN_MDB_TAG_TITLE] && song->tags[HCN_MDB_TAG_TITLE][0])
        strncpy(m->title, song->tags[HCN_MDB_TAG_TITLE], MUSIC_MAX_TAG_LEN - 1);
    else {
        strncpy(m->title, m->filename, MUSIC_MAX_TAG_LEN - 1);
        char *dot = strrchr(m->title, '.');
        if (dot) *dot = '\0';
    }

    if (song->tags[HCN_MDB_TAG_ARTIST] && song->tags[HCN_MDB_TAG_ARTIST][0])
        strncpy(m->artist, song->tags[HCN_MDB_TAG_ARTIST], MUSIC_MAX_TAG_LEN - 1);
    else
        strncpy(m->artist, "Unknown", MUSIC_MAX_TAG_LEN - 1);

    if (song->tags[HCN_MDB_TAG_ALBUM] && song->tags[HCN_MDB_TAG_ALBUM][0])
        strncpy(m->album, song->tags[HCN_MDB_TAG_ALBUM], MUSIC_MAX_TAG_LEN - 1);
    else
        strncpy(m->album, "Unknown", MUSIC_MAX_TAG_LEN - 1);

    if (song->tags[HCN_MDB_TAG_TRACK] && song->tags[HCN_MDB_TAG_TRACK][0])
        m->track_num = atoi(song->tags[HCN_MDB_TAG_TRACK]);


    return 0;
}


int music_db_save(const MusicList *list, const char *db_path)
{
    if (!list || !db_path) return -1;

    char dir[MUSIC_MAX_PATH_LEN];
    strncpy(dir, db_path, MUSIC_MAX_PATH_LEN - 1);
    dir[MUSIC_MAX_PATH_LEN - 1] = '\0';
    char *sl = strrchr(dir, '/');
    if (sl) {
        *sl = '\0';
        mkdir(dir, 0755);
    }

    if (access(db_path, F_OK) == 0 && !hcn_mdb_is_db_file(db_path)) {
        unlink(db_path);
    }

    hcn_mdb_t *db = hcn_mdb_open(db_path);
    if (!db) {
        fprintf(stderr, "[MusicScanner] hcn_mdb_open failed: %s\n", db_path);
        return -1;
    }

    hcn_mdb_clear(db);

    int errors = 0;
    for (int i = 0; i < list->count; i++) {
        if (feed_song_to_hcn_mdb(db, &list->items[i]) != 0) {
            errors++;
            fprintf(stderr, "[MusicScanner] hcn_mdb_add_song failed for: %s\n",
                    list->items[i].filepath);
        }
    }

    hcn_mdb_prune_user_data(db);
    int ret = hcn_mdb_save(db);
    hcn_mdb_close(db);

    if (ret != 0) {
        fprintf(stderr, "[MusicScanner] hcn_mdb_save failed: %s\n", db_path);
        return -1;
    }

    printf("[MusicScanner] DB saved: %d records -> %s (%d errors)\n",
           list->count, db_path, errors);
    return 0;
}


int music_db_load(MusicList *list, const char *db_path)
{
    if (!list || !db_path) return -1;

    FILE *fp = fopen(db_path, "rb");
    if (!fp) return -1;
    char magic[16];
    size_t n = fread(magic, 1, 16, fp);
    fclose(fp);
    if (n < 16 || memcmp(magic, "SQLite format 3\000", 16) != 0) {
        printf("[MusicScanner] Not a database, removed: %s\n", db_path);
        unlink(db_path);
        return -1;
    }

    hcn_mdb_t *db = hcn_mdb_open(db_path);
    if (!db) {
        fprintf(stderr, "[MusicScanner] hcn_mdb_open failed for load: %s\n",
                db_path);
        return -1;
    }

    list->vec.clear();
    list->sync_view();

    struct load_ctx ctx;
    ctx.list = list;

    int count = hcn_mdb_visit_all(db, hcn_mdb_to_musiclist_visitor, &ctx);
    hcn_mdb_close(db);

    if (count < 0) {
        fprintf(stderr, "[MusicScanner] hcn_mdb_visit_all failed\n");
        return -1;
    }

    list->state = SCAN_DONE;
    printf("[MusicScanner] DB loaded: %d records from %s\n",
           list->count, db_path);
    return list->count;
}


#include <sqlite3.h>

static void query_row_to_musicinfo(sqlite3_stmt *stmt, MusicInfo *m)
{
    memset(m, 0, sizeof(MusicInfo));

    m->media_type = MEDIA_TYPE_MUSIC;

    const char *v;

    v = (const char *)sqlite3_column_text(stmt, 0);
    if (v) strncpy(m->filepath, v, MUSIC_MAX_PATH_LEN - 1);

    v = (const char *)sqlite3_column_text(stmt, 1);
    if (v) strncpy(m->filename, v, MUSIC_MAX_TAG_LEN - 1);

    m->duration_ms = sqlite3_column_int(stmt, 2);
    m->id3_parsed = sqlite3_column_int(stmt, 3);

    v = (const char *)sqlite3_column_text(stmt, 4);
    if (v && v[0])
        strncpy(m->title, v, MUSIC_MAX_TAG_LEN - 1);
    else {
        strncpy(m->title, m->filename, MUSIC_MAX_TAG_LEN - 1);
        char *dot = strrchr(m->title, '.');
        if (dot) *dot = '\0';
    }

    v = (const char *)sqlite3_column_text(stmt, 5);
    if (v && v[0])
        strncpy(m->artist, v, MUSIC_MAX_TAG_LEN - 1);
    else
        strncpy(m->artist, "Unknown", MUSIC_MAX_TAG_LEN - 1);

    v = (const char *)sqlite3_column_text(stmt, 6);
    if (v && v[0])
        strncpy(m->album, v, MUSIC_MAX_TAG_LEN - 1);
    else
        strncpy(m->album, "Unknown", MUSIC_MAX_TAG_LEN - 1);

    v = (const char *)sqlite3_column_text(stmt, 7);
    if (v && v[0])
        m->track_num = atoi(v);

    strncpy(m->device_name, "device1", MUSIC_MAX_PATH_LEN - 1);

    strncpy(m->folder_path, m->filepath, MUSIC_MAX_PATH_LEN - 1);
    char *sl = strrchr(m->folder_path, '/');
    if (sl)
        *sl = '\0';
    else
        m->folder_path[0] = '\0';
}

static void like_pattern(char *out, size_t cap, const char *term)
{
    size_t j = 0;
    if (cap < 3) { if (cap) out[0] = '\0'; return; }
    out[j++] = '%';
    for (const char *s = term ? term : ""; *s && j + 3 < cap; s++) {
        if (*s == '%' || *s == '_' || *s == '\\') out[j++] = '\\';
        out[j++] = *s;
    }
    out[j++] = '%';
    out[j] = '\0';
}

static int _sqlite_query(const char *db_path, const char *sql,
                         const char *param, MusicList *list)
{
    if (!db_path || !list) return -1;

    sqlite3 *db = NULL;
    int rc = sqlite3_open_v2(db_path, &db, SQLITE_OPEN_READONLY, NULL);
    if (rc != SQLITE_OK) {
        if (db) sqlite3_close(db);
        return -1;
    }
    sqlite3_busy_timeout(db, 3000);

    sqlite3_stmt *stmt = NULL;
    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        sqlite3_close(db);
        return -1;
    }

    if (param)
        sqlite3_bind_text(stmt, 1, param, -1, SQLITE_TRANSIENT);

    list->vec.clear();
    list->sync_view();
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (music_list_ensure_capacity(list) != 0)
            break;
        MusicInfo *m = music_list_append(list);
        if (!m) break;
        m->uid = list->count;
        query_row_to_musicinfo(stmt, m);
        m->uid = list->count;
    }

    sqlite3_finalize(stmt);
    sqlite3_close(db);
    if (rc != SQLITE_ROW && rc != SQLITE_DONE) {
        list->vec.clear();
        list->sync_view();
        return -1;
    }
    return list->count;
}

int music_db_query_by_device(const char *db_path, const char *device_name,
                             MusicList *list)
{
    static const char *sql =
        "SELECT uri, filename, duration_ms, id3_parsed, tag_title, tag_artist, tag_album, tag_track "
        "FROM songs WHERE uri = ?1 OR substr(uri, 1, length(?1) + 1) = ?1 || '/' ORDER BY uri";
    char prefix[MUSIC_MAX_PATH_LEN];
    snprintf(prefix, sizeof(prefix), "%s", device_name ? device_name : "");
    size_t n = strlen(prefix);
    while (n > 1 && prefix[n - 1] == '/') prefix[--n] = '\0';
    return _sqlite_query(db_path, sql, prefix, list);
}

int music_db_query_by_title(const char *db_path, const char *title,
                            MusicList *list)
{
    static const char *sql =
        "SELECT uri, filename, duration_ms, id3_parsed, tag_title, tag_artist, tag_album, tag_track "
        "FROM songs WHERE tag_title LIKE ? ESCAPE '\\' ORDER BY uri";
    char pattern[MUSIC_MAX_TAG_LEN * 2 + 4];
    like_pattern(pattern, sizeof(pattern), title);
    return _sqlite_query(db_path, sql, pattern, list);
}

int music_db_query_by_artist(const char *db_path, const char *artist,
                             MusicList *list)
{
    static const char *sql =
        "SELECT uri, filename, duration_ms, id3_parsed, tag_title, tag_artist, tag_album, tag_track "
        "FROM songs WHERE tag_artist LIKE ? ESCAPE '\\' ORDER BY uri";
    char pattern[MUSIC_MAX_TAG_LEN * 2 + 4];
    like_pattern(pattern, sizeof(pattern), artist);
    return _sqlite_query(db_path, sql, pattern, list);
}

int music_db_query_by_album(const char *db_path, const char *album,
                            MusicList *list)
{
    static const char *sql =
        "SELECT uri, filename, duration_ms, id3_parsed, tag_title, tag_artist, tag_album, tag_track "
        "FROM songs WHERE tag_album LIKE ? ESCAPE '\\' ORDER BY uri";
    char pattern[MUSIC_MAX_TAG_LEN * 2 + 4];
    like_pattern(pattern, sizeof(pattern), album);
    return _sqlite_query(db_path, sql, pattern, list);
}

int music_db_query_by_filepath(const char *db_path, const char *filepath,
                               MusicList *list)
{
    static const char *sql =
        "SELECT uri, filename, duration_ms, id3_parsed, tag_title, tag_artist, tag_album, tag_track "
        "FROM songs WHERE uri = ? LIMIT 1";
    return _sqlite_query(db_path, sql, filepath, list);
}

struct scan_to_hcn_mdb_ctx {
    hcn_mdb_t *db;
    const char *device_name;
    int count;
    int errors;
};

static int scan_dir_to_hcn_mdb_recursive(struct scan_to_hcn_mdb_ctx *ctx,
                                      const char *dir_path, int depth)
{
    if (depth > MAX_SCAN_DEPTH) return 0;

    DIR *dir = opendir(dir_path);
    if (!dir) return -1;

    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (entry->d_name[0] == '.') continue;

        char fullpath[MUSIC_MAX_PATH_LEN];
        snprintf(fullpath, sizeof(fullpath), "%s/%s", dir_path, entry->d_name);

        struct stat st;
        if (lstat(fullpath, &st) != 0) continue;
        if (S_ISLNK(st.st_mode)) continue;

        if (S_ISDIR(st.st_mode)) {
            if (strstr(fullpath, "/Android") ||
                strstr(fullpath, "/LOST.DIR") ||
                strstr(fullpath, "/System Volume Information") ||
                strstr(fullpath, "/DCIM")) {
                continue;
            }

            char nomedia[MUSIC_MAX_PATH_LEN];
            snprintf(nomedia, sizeof(nomedia), "%s/.nomedia", fullpath);
            struct stat nm_st;
            if (stat(nomedia, &nm_st) == 0) continue;

            scan_dir_to_hcn_mdb_recursive(ctx, fullpath, depth + 1);
        } else if (S_ISREG(st.st_mode)) {
            if (!music_is_audio_file(entry->d_name)) continue;

            MusicInfo info;
            memset(&info, 0, sizeof(info));
            strncpy(info.filepath, fullpath, MUSIC_MAX_PATH_LEN - 1);
            strncpy(info.filename, entry->d_name, MUSIC_MAX_TAG_LEN - 1);
            info.file_size = (uint32_t)st.st_size;

            char ext[16];
            str_to_lower(ext, get_extension(entry->d_name), sizeof(ext));

            if (strcmp(ext, MUSIC_EXT_MP3) == 0) {
                if (music_parse_id3v2(fullpath, &info) == 0) {
#ifdef USE_HCN_TAG
                    info.id3_parsed = 2;
#else
                    info.id3_parsed = 1;
#endif
                } else {
                    strncpy(info.title, entry->d_name, MUSIC_MAX_TAG_LEN - 1);
                    char *dot = strrchr(info.title, '.');
                    if (dot) *dot = '\0';
                }
            } else {
                strncpy(info.title, entry->d_name, MUSIC_MAX_TAG_LEN - 1);
                char *dot = strrchr(info.title, '.');
                if (dot) *dot = '\0';
            }

            if (info.title[0] == '\0') {
                strncpy(info.title, entry->d_name, MUSIC_MAX_TAG_LEN - 1);
                char *dot = strrchr(info.title, '.');
                if (dot) *dot = '\0';
            }
            if (info.artist[0] == '\0')
                strncpy(info.artist, "Unknown", MUSIC_MAX_TAG_LEN - 1);
            if (info.album[0] == '\0')
                strncpy(info.album, "Unknown", MUSIC_MAX_TAG_LEN - 1);

            hcn_mdb_song_t si;
            memset(&si, 0, sizeof(si));
            si.uri = info.filepath;
            si.mtime = st.st_mtime;
            si.file_size = (int64_t)st.st_size;
            si.duration_ms = info.duration_ms;
            si.id3_parsed = info.id3_parsed;

            char track_str[16];
            if (info.track_num > 0) {
                snprintf(track_str, sizeof(track_str), "%d", info.track_num);
                si.tags[HCN_MDB_TAG_TRACK] = track_str;
            }
            si.tags[HCN_MDB_TAG_TITLE]  = info.title;
            si.tags[HCN_MDB_TAG_ARTIST] = info.artist;
            si.tags[HCN_MDB_TAG_ALBUM]  = info.album;

            if (hcn_mdb_add_song(ctx->db, &si) == 0) {
                ctx->count++;
                printf("[MusicScanner] [%d] %s - %s (%s) id3=%d\n",
                       ctx->count, info.artist, info.title, info.filepath,
                       info.id3_parsed);
            } else {
                ctx->errors++;
            }
        }
    }

    closedir(dir);
    return 0;
}

int music_scan_to_hcn_mdb(hcn_mdb_t *db, const char *dir_path)
{
    if (!db || !dir_path) return -1;

    printf("[MusicScanner] Direct scan -> DB: %s\n", dir_path);

    struct scan_to_hcn_mdb_ctx ctx;
    ctx.db = db;
    ctx.device_name = dir_path;
    ctx.count = 0;
    ctx.errors = 0;

    int ret = scan_dir_to_hcn_mdb_recursive(&ctx, dir_path, 0);
    if (ret != 0) return -1;

    printf("[MusicScanner] Scan complete: %d songs added, %d errors\n",
           ctx.count, ctx.errors);
    return ctx.count;
}


static int scan_dir_to_hcn_mdb_cancellable_recursive(
        struct scan_to_hcn_mdb_ctx *ctx,
        const char *dir_path, int depth,
        const char *mount_root,
        const volatile int *cancel_flag,
        int expected_gen,
        scan_progress_fn progress_cb,
        void *cb_ctx)
{
    if (depth > MAX_SCAN_DEPTH) return 0;

    if (cancel_flag && *cancel_flag != expected_gen) return -2;
    if (!is_mount_alive(mount_root)) return -2;

    DIR *dir = opendir(dir_path);
    if (!dir) {
        if (errno == ENOENT || errno == EACCES || errno == EIO) return -2;
        return -1;
    }

    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (entry->d_name[0] == '.') continue;

        if (ctx->count > 0 && (ctx->count % SCAN_PROGRESS_INTERVAL) == 0) {
            if (cancel_flag && *cancel_flag != expected_gen) {
                closedir(dir); return -2;
            }
            if (!is_mount_alive(mount_root)) {
                closedir(dir); return -2;
            }
            if (progress_cb && progress_cb(ctx->count, cb_ctx) != 0) {
                closedir(dir); return -2;
            }
        }

        char fullpath[MUSIC_MAX_PATH_LEN];
        snprintf(fullpath, sizeof(fullpath), "%s/%s", dir_path, entry->d_name);

        struct stat st;
        if (lstat(fullpath, &st) != 0) continue;
        if (S_ISLNK(st.st_mode)) continue;

        if (S_ISDIR(st.st_mode)) {
            if (strstr(fullpath, "/Android") ||
                strstr(fullpath, "/LOST.DIR") ||
                strstr(fullpath, "/System Volume Information") ||
                strstr(fullpath, "/DCIM")) {
                continue;
            }
            char nomedia[MUSIC_MAX_PATH_LEN];
            snprintf(nomedia, sizeof(nomedia), "%s/.nomedia", fullpath);
            struct stat nm_st;
            if (stat(nomedia, &nm_st) == 0) continue;

            int ret = scan_dir_to_hcn_mdb_cancellable_recursive(
                ctx, fullpath, depth + 1,
                mount_root, cancel_flag, expected_gen,
                progress_cb, cb_ctx);
            if (ret == -2) { closedir(dir); return -2; }
        } else if (S_ISREG(st.st_mode)) {
            if (!music_is_audio_file(entry->d_name)) continue;

            MusicInfo info;
            memset(&info, 0, sizeof(info));
            strncpy(info.filepath, fullpath, MUSIC_MAX_PATH_LEN - 1);
            strncpy(info.filename, entry->d_name, MUSIC_MAX_TAG_LEN - 1);
            info.file_size = (uint32_t)st.st_size;

            char ext[16];
            str_to_lower(ext, get_extension(entry->d_name), sizeof(ext));

            if (strcmp(ext, MUSIC_EXT_MP3) == 0) {
                if (music_parse_id3v2(fullpath, &info) == 0) {
#ifdef USE_HCN_TAG
                    info.id3_parsed = 2;
#else
                    info.id3_parsed = 1;
#endif
                } else {
                    strncpy(info.title, entry->d_name, MUSIC_MAX_TAG_LEN - 1);
                    char *dot = strrchr(info.title, '.'); if (dot) *dot = '\0';
                }
            } else {
                strncpy(info.title, entry->d_name, MUSIC_MAX_TAG_LEN - 1);
                char *dot = strrchr(info.title, '.'); if (dot) *dot = '\0';
            }

            if (info.title[0] == '\0') {
                strncpy(info.title, entry->d_name, MUSIC_MAX_TAG_LEN - 1);
                char *dot = strrchr(info.title, '.'); if (dot) *dot = '\0';
            }
            if (info.artist[0] == '\0')
                strncpy(info.artist, "Unknown", MUSIC_MAX_TAG_LEN - 1);
            if (info.album[0] == '\0')
                strncpy(info.album, "Unknown", MUSIC_MAX_TAG_LEN - 1);

            hcn_mdb_song_t si;
            memset(&si, 0, sizeof(si));
            si.uri = info.filepath;
            si.mtime = st.st_mtime;
            si.file_size = (int64_t)st.st_size;
            si.duration_ms = info.duration_ms;
            si.id3_parsed = info.id3_parsed;

            char track_str[16];
            if (info.track_num > 0) {
                snprintf(track_str, sizeof(track_str), "%d", info.track_num);
                si.tags[HCN_MDB_TAG_TRACK] = track_str;
            }
            si.tags[HCN_MDB_TAG_TITLE]  = info.title;
            si.tags[HCN_MDB_TAG_ARTIST] = info.artist;
            si.tags[HCN_MDB_TAG_ALBUM]  = info.album;

            if (hcn_mdb_add_song(ctx->db, &si) == 0)
                ctx->count++;
            else
                ctx->errors++;
        }
    }

    closedir(dir);
    return 0;
}

int music_scan_to_hcn_mdb_cancellable(
        hcn_mdb_t *db,
        const char *dir_path,
        const volatile int *cancel_flag,
        int expected_gen,
        scan_progress_fn progress_cb,
        void *cb_ctx)
{
    if (!db || !dir_path) return -1;

    printf("[MusicScanner] Direct cancellable scan -> DB: %s (gen=%d)\n",
           dir_path, expected_gen);

    struct scan_to_hcn_mdb_ctx ctx;
    ctx.db = db;
    ctx.device_name = dir_path;
    ctx.count = 0;
    ctx.errors = 0;

    int ret = scan_dir_to_hcn_mdb_cancellable_recursive(
        &ctx, dir_path, 0,
        dir_path, cancel_flag, expected_gen,
        progress_cb, cb_ctx);

    if (ret == -2) {
        printf("[MusicScanner] Scan cancelled at %d songs\n", ctx.count);
        return -2;
    }

    printf("[MusicScanner] Scan complete: %d songs, %d errors\n",
           ctx.count, ctx.errors);
    return ctx.count;
}


static int page_visitor(const hcn_mdb_song_t *song, void *user_data)
{
    MusicList *list = (MusicList *)user_data;

    if (list->count >= list->capacity())
        return -1;

    MusicInfo *m = music_list_append(list);
    if (!m) return -1;

    m->uid = list->count;
    m->media_type = MEDIA_TYPE_MUSIC;

    if (song->uri)
        strncpy(m->filepath, song->uri, MUSIC_MAX_PATH_LEN - 1);

    const char *fn = get_filename(m->filepath);
    if (fn)
        strncpy(m->filename, fn, MUSIC_MAX_TAG_LEN - 1);

    strncpy(m->device_name, "device1", MUSIC_MAX_PATH_LEN - 1);

    strncpy(m->folder_path, m->filepath, MUSIC_MAX_PATH_LEN - 1);
    char *last_slash = strrchr(m->folder_path, '/');
    if (last_slash) *last_slash = '\0';
    else m->folder_path[0] = '\0';

    m->duration_ms = song->duration_ms > 0 ? song->duration_ms : 0;
    m->id3_parsed = song->id3_parsed;
    m->file_size = (uint32_t)song->file_size;

    if (song->tags[HCN_MDB_TAG_TITLE] && song->tags[HCN_MDB_TAG_TITLE][0])
        strncpy(m->title, song->tags[HCN_MDB_TAG_TITLE], MUSIC_MAX_TAG_LEN - 1);
    else {
        strncpy(m->title, m->filename, MUSIC_MAX_TAG_LEN - 1);
        char *dot = strrchr(m->title, '.');
        if (dot) *dot = '\0';
    }

    if (song->tags[HCN_MDB_TAG_ARTIST] && song->tags[HCN_MDB_TAG_ARTIST][0])
        strncpy(m->artist, song->tags[HCN_MDB_TAG_ARTIST], MUSIC_MAX_TAG_LEN - 1);
    else
        strncpy(m->artist, "Unknown", MUSIC_MAX_TAG_LEN - 1);

    if (song->tags[HCN_MDB_TAG_ALBUM] && song->tags[HCN_MDB_TAG_ALBUM][0])
        strncpy(m->album, song->tags[HCN_MDB_TAG_ALBUM], MUSIC_MAX_TAG_LEN - 1);
    else
        strncpy(m->album, "Unknown", MUSIC_MAX_TAG_LEN - 1);

    if (song->tags[HCN_MDB_TAG_TRACK] && song->tags[HCN_MDB_TAG_TRACK][0])
        m->track_num = atoi(song->tags[HCN_MDB_TAG_TRACK]);

    return 0;
}

int music_db_load_page(hcn_mdb_t *db, int page, int page_size, MusicList *list)
{
    if (!db || !list || page < 0 || page_size <= 0) return -1;

    list->vec.clear();
    list->sync_view();

    int visited = hcn_mdb_visit_page(db, page, page_size, page_visitor, list);

    list->state = SCAN_DONE;
    printf("[MusicScanner] Page %d loaded: %d songs (page_size=%d)\n",
           page, list->count, page_size);
    return visited;
}

int music_db_get_total_count(hcn_mdb_t *db)
{
    if (!db) return 0;
    return hcn_mdb_song_count(db);
}

#endif

#ifndef USE_HCN_MDB

int music_db_save(const MusicList *list, const char *db_path)
{
    return music_db_save_text(list, db_path);
}

int music_db_load(MusicList *list, const char *db_path)
{
    return music_db_load_text(list, db_path);
}

#endif
