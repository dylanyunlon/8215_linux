#include "media_music_art.h"
#include <media/vs_media_backend.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef HCN_MEDIA_ART_SDK
#include <dlfcn.h>
#else
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "stb_image.h"
#endif

#define COVER_SIZE 240u
#define BACKGROUND_WIDTH 320u
#define BACKGROUND_HEIGHT 113u
#define TAG_LIMIT (4u * 1024u * 1024u)

struct vs_media_art {
    unsigned refs;
    uint8_t day_tint;
    uint8_t night_tint;
    uint8_t cover[COVER_SIZE * COVER_SIZE * 4];
    uint8_t background[BACKGROUND_WIDTH * BACKGROUND_HEIGHT * 4];
};
static struct {
    pthread_mutex_t mutex;
    pthread_cond_t wake;
    pthread_t thread;
    bool started;
    bool running;
    unsigned generation;
    unsigned completed_generation;
    char path[512];
    uint8_t *encoded;
    size_t encoded_size;
    vs_media_art_t *current;
} art_state = {.mutex = PTHREAD_MUTEX_INITIALIZER, .wake = PTHREAD_COND_INITIALIZER};

static unsigned be32(const uint8_t *data)
{
    return ((unsigned)data[0] << 24) | ((unsigned)data[1] << 16) | ((unsigned)data[2] << 8) |
           data[3];
}
static unsigned sync32(const uint8_t *data)
{
    return ((unsigned)(data[0] & 127) << 21) | ((unsigned)(data[1] & 127) << 14) |
           ((unsigned)(data[2] & 127) << 7) | (data[3] & 127);
}
static uint8_t *extract(const char *path, size_t *length)
{
    uint8_t header[10];
    uint8_t *tag = NULL, *picture = NULL;
    *length = 0;
    FILE *file = fopen(path, "rb");
    if (file == NULL)
        return NULL;
    if (fread(header, 1, 10, file) != 10 || memcmp(header, "ID3", 3) != 0 ||
        (header[3] != 3 && header[3] != 4) || (header[5] & 0x80))
        goto done;
    unsigned size = sync32(header + 6), pos = 0;
    if (size == 0 || size > TAG_LIMIT)
        goto done;
    tag = malloc(size);
    if (tag == NULL || fread(tag, 1, size, file) != size)
        goto done;
    if (header[5] & 0x40) {
        if (size < 4)
            goto done;
        unsigned ext = header[3] == 4 ? sync32(tag) : be32(tag);
        if (ext > size - 4)
            goto done;
        pos = header[3] == 4 ? ext : ext + 4;
    }
    while (pos <= size && size - pos >= 10) {
        unsigned frame_size = header[3] == 4 ? sync32(tag + pos + 4) : be32(tag + pos + 4);
        unsigned flags = tag[pos + 9];
        bool apic = memcmp(tag + pos, "APIC", 4) == 0;
        pos += 10;
        if (frame_size == 0 || frame_size > size - pos)
            break;
        unsigned end = pos + frame_size;
        if (apic && flags == 0 && frame_size > 4) {
            unsigned encoding = tag[pos], cursor = pos + 1;
            while (cursor < end && tag[cursor] != 0)
                cursor++;
            if (cursor + 2 >= end) {
                pos = end;
                continue;
            }
            cursor += 2;
            if (encoding == 0 || encoding == 3) {
                while (cursor < end && tag[cursor] != 0)
                    cursor++;
                if (cursor == end) {
                    pos = end;
                    continue;
                }
                cursor++;
            } else if (encoding == 1 || encoding == 2) {
                while (cursor + 1 < end && (tag[cursor] != 0 || tag[cursor + 1] != 0))
                    cursor += 2;
                if (cursor + 1 >= end) {
                    pos = end;
                    continue;
                }
                cursor += 2;
            } else {
                pos = end;
                continue;
            }
            if (cursor < end) {
                *length = end - cursor;
                picture = malloc(*length);
                if (picture != NULL)
                    memcpy(picture, tag + cursor, *length);
                else
                    *length = 0;
                break;
            }
        }
        pos = end;
    }
done:
    fclose(file);
    free(tag);
    return picture;
}
static void analyze_background(vs_media_art_t *art)
{
    unsigned histogram[256] = {0};
    unsigned count = BACKGROUND_WIDTH * BACKGROUND_HEIGHT;
    for (unsigned index = 0; index < count; index++) {
        const uint8_t *pixel = art->background + index * 4;
        unsigned luminance = (77u * pixel[2] + 150u * pixel[1] + 29u * pixel[0]) >> 8;
        histogram[luminance]++;
    }
    unsigned accumulated = 0, low = 0, high = 255;
    bool low_found = false;
    for (unsigned level = 0; level < 256; level++) {
        accumulated += histogram[level];
        if (!low_found && accumulated >= (count + 9) / 10) {
            low = level;
            low_found = true;
        }
        if (accumulated >= (count * 9 + 9) / 10) {
            high = level;
            break;
        }
    }
    unsigned day = low < 120 ? ((120 - low) * 255 + (255 - low) - 1) / (255 - low) : 0;
    unsigned night = high > 140 ? ((high - 140) * 255 + high - 1) / high : 0;
    art->day_tint = (uint8_t)(day < 26 ? 26 : (day > 77 ? 77 : day));
    art->night_tint = (uint8_t)(night < 38 ? 38 : (night > 89 ? 89 : night));
}

static vs_media_art_t *decode_art(const char *path, uint8_t *data, size_t size)
{
    uint8_t *rgba = NULL;
    if (data == NULL)
        data = extract(path, &size);
    vs_media_art_t *art = NULL;
    int width = 0, height = 0, channels = 0;
    if (data == NULL)
        return NULL;
#ifdef HCN_MEDIA_ART_SDK
    void *library = dlopen("libmusicplayer.so", RTLD_NOW | RTLD_LOCAL);
    int (*info)(const unsigned char *, int, int *, int *, int *) = NULL;
    unsigned char *(*load)(const unsigned char *, int, int *, int *, int *, int) = NULL;
    void (*release)(void *) = NULL;
    if (library != NULL) {
        *(void **)(&info) = dlsym(library, "stbi_info_from_memory");
        *(void **)(&load) = dlsym(library, "stbi_load_from_memory");
        *(void **)(&release) = dlsym(library, "stbi_image_free");
    }
#else
    int (*info)(const unsigned char *, int, int *, int *, int *) = stbi_info_from_memory;
    unsigned char *(*load)(const unsigned char *, int, int *, int *, int *, int) =
        stbi_load_from_memory;
    void (*release)(void *) = stbi_image_free;
#endif
    if (info == NULL || load == NULL || release == NULL ||
        !info(data, (int)size, &width, &height, &channels) || width <= 0 || height <= 0 ||
        (uint64_t)width * height > 2048u * 2048u)
        goto done;
    rgba = load(data, (int)size, &width, &height, &channels, 4);
    if (rgba == NULL)
        goto done;
    art = calloc(1, sizeof(*art));
    if (art == NULL)
        goto done;
    art->refs = 1;
    unsigned side = (unsigned)(width < height ? width : height);
    unsigned left = ((unsigned)width - side) / 2, top = ((unsigned)height - side) / 2;
    for (unsigned row = 0; row < COVER_SIZE; row++) {
        for (unsigned col = 0; col < COVER_SIZE; col++) {
            unsigned y0 = top + row * side / COVER_SIZE, y1 = top + (row + 1) * side / COVER_SIZE;
            unsigned x0 = left + col * side / COVER_SIZE, x1 = left + (col + 1) * side / COVER_SIZE;
            if (y1 <= y0)
                y1 = y0 + 1;
            if (x1 <= x0)
                x1 = x0 + 1;
            uint64_t sums[4] = {0};
            unsigned count = (x1 - x0) * (y1 - y0);
            for (unsigned yy = y0; yy < y1; yy++)
                for (unsigned xx = x0; xx < x1; xx++) {
                    const uint8_t *pixel = rgba + ((size_t)yy * width + xx) * 4;
                    for (unsigned ch = 0; ch < 4; ch++)
                        sums[ch] += pixel[ch];
                }
            uint8_t *dest = art->cover + ((size_t)row * COVER_SIZE + col) * 4;
            dest[0] = (uint8_t)(sums[2] / count);
            dest[1] = (uint8_t)(sums[1] / count);
            dest[2] = (uint8_t)(sums[0] / count);
            dest[3] = (uint8_t)(sums[3] / count);
        }
    }
    enum { GRID_MAX_WIDTH = 128, GRID_MAX_HEIGHT = 46, BLUR_PASSES = 3 };
    const unsigned weights[5] = {1, 4, 6, 4, 1};
    unsigned crop_width = (unsigned)width, crop_height = (unsigned)height;
    if (crop_width * BACKGROUND_HEIGHT > crop_height * BACKGROUND_WIDTH)
        crop_width = crop_height * BACKGROUND_WIDTH / BACKGROUND_HEIGHT;
    else
        crop_height = crop_width * BACKGROUND_HEIGHT / BACKGROUND_WIDTH;
    if (crop_width == 0)
        crop_width = 1;
    if (crop_height == 0)
        crop_height = 1;
    unsigned crop_left = ((unsigned)width - crop_width) / 2;
    unsigned crop_top = ((unsigned)height - crop_height) / 2;
    unsigned grid_width = crop_width < GRID_MAX_WIDTH ? crop_width : GRID_MAX_WIDTH;
    unsigned grid_height = (crop_height * grid_width + crop_width / 2) / crop_width;
    if (grid_height == 0)
        grid_height = 1;
    if (grid_height > GRID_MAX_HEIGHT)
        grid_height = GRID_MAX_HEIGHT;
    uint8_t grid[GRID_MAX_HEIGHT][GRID_MAX_WIDTH][3], blurred[GRID_MAX_HEIGHT][GRID_MAX_WIDTH][3];
    for (unsigned row = 0; row < grid_height; row++)
        for (unsigned col = 0; col < grid_width; col++) {
            uint64_t sums[3] = {0};
            unsigned y0 = crop_top + row * crop_height / grid_height;
            unsigned y1 = crop_top + (row + 1) * crop_height / grid_height;
            unsigned x0 = crop_left + col * crop_width / grid_width;
            unsigned x1 = crop_left + (col + 1) * crop_width / grid_width;
            for (unsigned yy = y0; yy < y1; yy++)
                for (unsigned xx = x0; xx < x1; xx++) {
                    const uint8_t *pixel = rgba + ((size_t)yy * width + xx) * 4;
                    for (unsigned ch = 0; ch < 3; ch++)
                        sums[ch] += pixel[2 - ch];
                }
            for (unsigned ch = 0; ch < 3; ch++)
                grid[row][col][ch] = (uint8_t)(sums[ch] / ((x1 - x0) * (y1 - y0)));
        }
    for (unsigned pass = 0; pass < BLUR_PASSES; pass++) {
        for (int row = 0; row < (int)grid_height; row++)
            for (int col = 0; col < (int)grid_width; col++) {
                unsigned sums[3] = {0};
                for (int offset = -2; offset <= 2; offset++) {
                    int sample = col + offset;
                    if (sample < 0)
                        sample = 0;
                    if (sample >= (int)grid_width)
                        sample = (int)grid_width - 1;
                    for (unsigned ch = 0; ch < 3; ch++)
                        sums[ch] += grid[row][sample][ch] * weights[offset + 2];
                }
                for (unsigned ch = 0; ch < 3; ch++)
                    blurred[row][col][ch] = (uint8_t)((sums[ch] + 8) / 16);
            }
        for (int row = 0; row < (int)grid_height; row++)
            for (int col = 0; col < (int)grid_width; col++) {
                unsigned sums[3] = {0};
                for (int offset = -2; offset <= 2; offset++) {
                    int sample = row + offset;
                    if (sample < 0)
                        sample = 0;
                    if (sample >= (int)grid_height)
                        sample = (int)grid_height - 1;
                    for (unsigned ch = 0; ch < 3; ch++)
                        sums[ch] += blurred[sample][col][ch] * weights[offset + 2];
                }
                for (unsigned ch = 0; ch < 3; ch++)
                    grid[row][col][ch] = (uint8_t)((sums[ch] + 8) / 16);
            }
    }
    for (unsigned row = 0; row < BACKGROUND_HEIGHT; row++)
        for (unsigned col = 0; col < BACKGROUND_WIDTH; col++) {
            unsigned fx = col * (grid_width - 1) * 256 / (BACKGROUND_WIDTH - 1);
            unsigned fy = row * (grid_height - 1) * 256 / (BACKGROUND_HEIGHT - 1);
            unsigned xx = fx / 256, yy = fy / 256;
            unsigned nx = xx + 1 < grid_width ? xx + 1 : xx,
                     ny = yy + 1 < grid_height ? yy + 1 : yy;
            unsigned tx = fx % 256, ty = fy % 256;
            uint8_t *dest = art->background + ((size_t)row * BACKGROUND_WIDTH + col) * 4;
            for (unsigned ch = 0; ch < 3; ch++) {
                unsigned upper = grid[yy][xx][ch] * (256 - tx) + grid[yy][nx][ch] * tx;
                unsigned lower = grid[ny][xx][ch] * (256 - tx) + grid[ny][nx][ch] * tx;
                dest[ch] = (uint8_t)((upper * (256 - ty) + lower * ty) >> 16);
            }
            dest[3] = 255;
        }
    analyze_background(art);
done:
    if (release != NULL && rgba != NULL)
        release(rgba);
    free(data);
#ifdef HCN_MEDIA_ART_SDK
    if (library != NULL)
        dlclose(library);
#endif
    return art;
}
/*
 * 引用计数和缓存替换共用 art_state.mutex；调用此内部函数前必须持锁。
 */
static void release_locked(vs_media_art_t *art)
{
    if (art != NULL && --art->refs == 0)
        free(art);
}
/*
 * 解码和模糊计算在锁外完成，避免阻塞 UI 读取缓存。
 * 仅发布与最新 generation 相符的结果；切曲后晚到的旧任务直接释放，不能覆盖新曲封面。
 */
static void *art_worker(void *user)
{
    unsigned processed = 0;
    (void)user;
    for (;;) {
        char path[512];
        unsigned generation;
        pthread_mutex_lock(&art_state.mutex);
        while (art_state.running && processed == art_state.generation)
            pthread_cond_wait(&art_state.wake, &art_state.mutex);
        if (!art_state.running) {
            pthread_mutex_unlock(&art_state.mutex);
            break;
        }
        generation = art_state.generation;
        memcpy(path, art_state.path, sizeof(path));
        uint8_t *encoded = art_state.encoded;
        size_t encoded_size = art_state.encoded_size;
        art_state.encoded = NULL;
        art_state.encoded_size = 0;
        pthread_mutex_unlock(&art_state.mutex);
        vs_media_art_t *result = path[0] ? decode_art(path, encoded, encoded_size) : NULL;
        if (!path[0])
            free(encoded);
        pthread_mutex_lock(&art_state.mutex);
        if (art_state.running && generation == art_state.generation) {
            release_locked(art_state.current);
            art_state.current = result;
            art_state.completed_generation = generation;
            result = NULL;
            fprintf(stderr, "[media-art] ready=%d path=%s\n", art_state.current != NULL, path);
        }
        if (generation == art_state.completed_generation)
            vs_media_backend_notify(VS_MEDIA_CHANGED_ARTWORK);
        release_locked(result);
        processed = generation;
        pthread_mutex_unlock(&art_state.mutex);
    }
    return NULL;
}
void media_music_art_request(const char *path)
{
    if (path == NULL)
        path = "";
    if (strlen(path) >= sizeof(art_state.path))
        path = "";
    pthread_mutex_lock(&art_state.mutex);
    if (strcmp(path, art_state.path) != 0) {
        snprintf(art_state.path, sizeof(art_state.path), "%s", path);
        art_state.generation++;
        free(art_state.encoded);
        art_state.encoded = NULL;
        art_state.encoded_size = 0;
        release_locked(art_state.current);
        art_state.current = NULL;
    }
    if (!art_state.started && path[0]) {
        art_state.running = true;
        if (pthread_create(&art_state.thread, NULL, art_worker, NULL) == 0)
            art_state.started = true;
        else
            art_state.running = false;
    }
    pthread_cond_signal(&art_state.wake);
    pthread_mutex_unlock(&art_state.mutex);
}
int media_music_art_request_data(const char *key, const uint8_t *data, size_t size)
{
    if (key == NULL || key[0] == '\0' || strlen(key) >= sizeof(art_state.path))
        return -1;
    pthread_mutex_lock(&art_state.mutex);
    if (strcmp(key, art_state.path) == 0 && art_state.started) {
        pthread_mutex_unlock(&art_state.mutex);
        return 0;
    }
    if (data == NULL || size == 0 || size > TAG_LIMIT) {
        pthread_mutex_unlock(&art_state.mutex);
        return -1;
    }
    uint8_t *copy = malloc(size);
    if (copy == NULL) {
        pthread_mutex_unlock(&art_state.mutex);
        return -1;
    }
    memcpy(copy, data, size);
    free(art_state.encoded);
    art_state.encoded = copy;
    art_state.encoded_size = size;
    snprintf(art_state.path, sizeof(art_state.path), "%s", key);
    art_state.generation++;
    release_locked(art_state.current);
    art_state.current = NULL;
    if (!art_state.started) {
        art_state.running = true;
        if (pthread_create(&art_state.thread, NULL, art_worker, NULL) == 0)
            art_state.started = true;
        else {
            art_state.running = false;
            art_state.path[0] = '\0';
            free(art_state.encoded);
            art_state.encoded = NULL;
        }
    }
    pthread_cond_signal(&art_state.wake);
    int result = art_state.started ? 0 : -1;
    pthread_mutex_unlock(&art_state.mutex);
    return result;
}
bool media_music_art_pending(const char *path)
{
    pthread_mutex_lock(&art_state.mutex);
    bool pending = path != NULL && path[0] != '\0' && strcmp(path, art_state.path) == 0 &&
                   art_state.running && art_state.completed_generation != art_state.generation;
    pthread_mutex_unlock(&art_state.mutex);
    return pending;
}
vs_media_art_t *media_music_art_acquire(const char *path)
{
    vs_media_art_t *result = NULL;
    pthread_mutex_lock(&art_state.mutex);
    if (path != NULL && strcmp(path, art_state.path) == 0 && art_state.current != NULL) {
        result = art_state.current;
        result->refs++;
    }
    pthread_mutex_unlock(&art_state.mutex);
    return result;
}
void media_music_art_release(vs_media_art_t *art)
{
    pthread_mutex_lock(&art_state.mutex);
    release_locked(art);
    pthread_mutex_unlock(&art_state.mutex);
}
vs_media_art_pixels_t media_music_art_cover(const vs_media_art_t *art)
{
    vs_media_art_pixels_t pixels = {art != NULL ? art->cover : NULL, COVER_SIZE, COVER_SIZE};
    return pixels;
}
vs_media_art_pixels_t media_music_art_background(const vs_media_art_t *art)
{
    vs_media_art_pixels_t pixels = {art != NULL ? art->background : NULL, BACKGROUND_WIDTH,
                                       BACKGROUND_HEIGHT};
    return pixels;
}
uint8_t media_music_art_background_tint(const vs_media_art_t *art, bool day)
{
    return art != NULL ? (day ? art->day_tint : art->night_tint) : 0;
}
void media_music_art_deinit(void)
{
    pthread_mutex_lock(&art_state.mutex);
    bool started = art_state.started;
    art_state.running = false;
    pthread_cond_signal(&art_state.wake);
    pthread_mutex_unlock(&art_state.mutex);
    if (started)
        pthread_join(art_state.thread, NULL);
    pthread_mutex_lock(&art_state.mutex);
    release_locked(art_state.current);
    art_state.current = NULL;
    art_state.path[0] = '\0';
    free(art_state.encoded);
    art_state.encoded = NULL;
    art_state.encoded_size = 0;
    art_state.started = false;
    art_state.generation = 0;
    art_state.completed_generation = 0;
    pthread_mutex_unlock(&art_state.mutex);
}
