#include "media_music.h"
#include "media_music_lyrics.h"
#include <media/vs_media_backend.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <ctype.h>
typedef vs_music_lyric_line_t lrc_line_t;
typedef struct {
    lrc_line_t *lines;
    int count;
    int capacity;
} lrc_data_t;
static pthread_mutex_t lyrics_mutex = PTHREAD_MUTEX_INITIALIZER;
static lrc_data_t current;
static char current_path[512];
static char requested_path[512];

static int parse_lrc_time(const char *tag)
{
    char *end;
    long minutes = strtol(tag, &end, 10);
    if (end == tag || *end != ':' || minutes < 0 || minutes > 30000)
        return -1;
    const char *seconds_begin = end + 1;
    long seconds = strtol(seconds_begin, &end, 10);
    if (end == seconds_begin || seconds < 0 || seconds >= 60)
        return -1;
    int fraction = 0;
    if (*end == '.' || *end == ':') {
        end++;
        int scale = 100;
        if (*end < '0' || *end > '9')
            return -1;
        while (*end >= '0' && *end <= '9') {
            if (scale > 0)
                fraction += (*end - '0') * scale;
            scale /= 10;
            end++;
        }
    }
    return *end == '\0' ? (int)(minutes * 60000 + seconds * 1000 + fraction) : -1;
}

static void lrc_data_clear(lrc_data_t *lrc)
{
    if (lrc->lines) {
        free(lrc->lines);
        lrc->lines = NULL;
    }
    lrc->count = 0;
    lrc->capacity = 0;
}

static void lrc_data_add(lrc_data_t *lrc, int time_ms, const char *text)
{
    if (lrc->count >= 4096)
        return;
    if (lrc->count >= lrc->capacity) {
        int new_cap = lrc->capacity == 0 ? 64 : lrc->capacity * 2;
        lrc_line_t *new_lines = (lrc_line_t *)realloc(lrc->lines, new_cap * sizeof(lrc_line_t));
        if (!new_lines)
            return;
        lrc->lines = new_lines;
        lrc->capacity = new_cap;
    }

    lrc_line_t *line = &lrc->lines[lrc->count];
    line->time_ms = time_ms;
    snprintf(line->text, sizeof(line->text), "%s", text ? text : "");
    lrc->count++;
}

static int lrc_cmp(const void *a, const void *b)
{
    const lrc_line_t *la = (const lrc_line_t *)a;
    const lrc_line_t *lb = (const lrc_line_t *)b;
    return (la->time_ms > lb->time_ms) - (la->time_ms < lb->time_ms);
}

static int parse_lrc_file(const char *lrc_path, lrc_data_t *out)
{
    FILE *fp = fopen(lrc_path, "r");
    if (!fp)
        return -1;

    lrc_data_clear(out);

    char line[1024];
    while (fgets(line, sizeof(line), fp)) {
        char *nl = strchr(line, '\n');
        if (nl)
            *nl = '\0';
        char *cr = strchr(line, '\r');
        if (cr)
            *cr = '\0';

        if (line[0] == '\0')
            continue;

        const char *p = line;
        int times[16];
        int time_count = 0;

        while (*p == '[' && time_count < 16) {
            const char *close = strchr(p, ']');
            if (!close)
                break;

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

        const char *text = p;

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

static uint32_t read_be32_art(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
static uint32_t read_synchsafe_art(const uint8_t *p)
{
    return (uint32_t)(p[0] & 127) << 21 | (uint32_t)(p[1] & 127) << 14 |
           (uint32_t)(p[2] & 127) << 7 | (p[3] & 127);
}

static int extract_uslt_from_file(const char *filepath, char **out_text, int *out_len)
{
    FILE *fp = fopen(filepath, "rb");
    if (!fp)
        return -1;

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
    if ((version_major != 3 && version_major != 4) || (header[5] & 0xc0)) {
        fclose(fp);
        return -1;
    }
    uint32_t tag_size = read_synchsafe_art(&header[6]);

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
    int found = -1;

    while (pos + 10 <= tag_size) {
        char frame_id[5];
        memcpy(frame_id, &tag_data[pos], 4);
        frame_id[4] = '\0';

        if (!isupper((unsigned char)frame_id[0]) && !isdigit((unsigned char)frame_id[0]))
            break;

        uint32_t frame_size;
        if (version_major >= 4) {
            frame_size = read_synchsafe_art(&tag_data[pos + 4]);
        } else {
            frame_size = read_be32_art(&tag_data[pos + 4]);
        }

        pos += 10;
        if (frame_size == 0 || frame_size > tag_size - pos)
            break;

        if (strcmp(frame_id, "USLT") == 0 && frame_size > 4) {
            uint32_t fpos = pos;
            uint8_t encoding = tag_data[fpos++];

            fpos += 3;

            if (encoding == 0 || encoding == 3) {

                while (fpos < pos + frame_size && tag_data[fpos] != 0)
                    fpos++;
                if (fpos < pos + frame_size)
                    fpos++;

                int text_len = (int)(pos + frame_size - fpos);
                if (text_len > 0) {
                    *out_text = (char *)malloc(text_len + 1);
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
                        is_le = 1;
                        fpos += 2;
                    } else if (tag_data[fpos] == 0xFE && tag_data[fpos + 1] == 0xFF) {
                        is_le = 0;
                        fpos += 2;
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
                        is_le = 1;
                        fpos += 2;
                    } else if (tag_data[fpos] == 0xFE && tag_data[fpos + 1] == 0xFF) {
                        is_le = 0;
                        fpos += 2;
                    }
                }

                int u16_bytes = (int)(pos + frame_size - fpos);
                int u16_chars = u16_bytes / 2;
                if (u16_chars > 0) {
                    char *utf8 = (char *)malloc(u16_chars * 3 + 1);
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
                            if (ch == 0)
                                continue;
                            if (ch >= 0xD800 && ch <= 0xDFFF)
                                continue;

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

            if (found == 0)
                break;
        }

        pos += frame_size;
    }

    free(tag_data);
    return found;
}

static int parse_uslt_to_lrc(const char *text, int text_len, int duration_ms, lrc_data_t *out)
{
    if (!text || text_len <= 0)
        return -1;

    lrc_data_clear(out);

    int has_lrc_tags = 0;
    const char *p = text;
    while (*p) {
        if (*p == '[') {
            const char *close = strchr(p, ']');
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
        const char *line_start = text;
        while (line_start && *line_start) {
            const char *line_end = strchr(line_start, '\n');
            int line_len = line_end ? (int)(line_end - line_start) : (int)strlen(line_start);

            char line[1024];
            if (line_len >= (int)sizeof(line))
                line_len = (int)sizeof(line) - 1;
            memcpy(line, line_start, line_len);
            line[line_len] = '\0';

            char *cr = strchr(line, '\r');
            if (cr)
                *cr = '\0';

            if (line[0] != '\0') {
                const char *lp = line;
                int times[16];
                int time_count = 0;

                while (*lp == '[' && time_count < 16) {
                    const char *close = strchr(lp, ']');
                    if (!close)
                        break;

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

                const char *lyric_text = lp;
                int ti;
                for (ti = 0; ti < time_count; ti++) {
                    lrc_data_add(out, times[ti], lyric_text);
                }
            }

            line_start = line_end ? line_end + 1 : NULL;
        }
    } else {
        int n_lines = 0;
        const char *lp = text;
        while (lp && *lp) {
            const char *nl = strchr(lp, '\n');
            int llen = nl ? (int)(nl - lp) : (int)strlen(lp);
            if (llen > 0 && !(llen == 1 && *lp == '\r')) {
                n_lines++;
            }
            lp = nl ? nl + 1 : NULL;
        }

        if (n_lines <= 0) {
            return -1;
        }

        if (duration_ms <= 0)
            duration_ms = 240000;
        int interval = duration_ms / (n_lines + 1);

        int idx = 0;
        lp = text;
        while (lp && *lp) {
            const char *nl = strchr(lp, '\n');
            int llen = nl ? (int)(nl - lp) : (int)strlen(lp);

            if (llen > 0 && !(llen == 1 && *lp == '\r')) {
                char line[256];
                if (llen >= (int)sizeof(line))
                    llen = (int)sizeof(line) - 1;
                memcpy(line, lp, llen);
                line[llen] = '\0';
                char *cr = strchr(line, '\r');
                if (cr)
                    *cr = '\0';

                lrc_data_add(out, interval * (idx + 1), line);
                idx++;
            }

            lp = nl ? nl + 1 : NULL;
        }
    }

    if (out->count > 1) {
        qsort(out->lines, out->count, sizeof(lrc_line_t), lrc_cmp);
    }

    printf("[music_app] Parsed embedded USLT: %d lines (lrc_tags=%d)\n", out->count, has_lrc_tags);
    return out->count > 0 ? 0 : -1;
}

void media_music_lyrics_update(const char *path, int duration_ms)
{
    if (path == NULL)
        path = "";
    pthread_mutex_lock(&lyrics_mutex);
    bool unchanged = strcmp(requested_path, path) == 0;
    if (!unchanged) {
        snprintf(requested_path, sizeof(requested_path), "%s", path);
        current_path[0] = '\0';
        lrc_data_clear(&current);
    }
    pthread_mutex_unlock(&lyrics_mutex);
    if (unchanged || path[0] == '\0')
        return;
    lrc_data_t loaded = {0};
    char sidecar[520];
    snprintf(sidecar, sizeof(sidecar), "%s", path);
    char *slash = strrchr(sidecar, '/');
    char *dot = strrchr(sidecar, '.');
    if (dot != NULL && (slash == NULL || dot > slash))
        *dot = '\0';
    size_t length = strlen(sidecar);
    snprintf(sidecar + length, sizeof(sidecar) - length, ".lrc");
    if (parse_lrc_file(sidecar, &loaded) != 0) {
        char *embedded = NULL;
        int size = 0;
        if (extract_uslt_from_file(path, &embedded, &size) == 0)
            (void)parse_uslt_to_lrc(embedded, size, duration_ms, &loaded);
        free(embedded);
    }
    bool published = false;
    pthread_mutex_lock(&lyrics_mutex);
    if (strcmp(requested_path, path) == 0) {
        published = true;
        current = loaded;
        memset(&loaded, 0, sizeof(loaded));
        snprintf(current_path, sizeof(current_path), "%s", path);
    }
    pthread_mutex_unlock(&lyrics_mutex);
    lrc_data_clear(&loaded);
    if (published)
        vs_media_backend_notify(VS_MEDIA_CHANGED_LOCAL);
}
int media_music_get_lyrics(const char *path, int position_ms, vs_music_lyric_line_t lines[5])
{
    if (path == NULL || lines == NULL)
        return -1;
    memset(lines, 0, 5 * sizeof(*lines));
    pthread_mutex_lock(&lyrics_mutex);
    if (strcmp(current_path, path) != 0 || current.count == 0) {
        pthread_mutex_unlock(&lyrics_mutex);
        return 0;
    }
    int low = 0, high = current.count;
    while (low < high) {
        int middle = low + (high - low) / 2;
        if (current.lines[middle].time_ms <= position_ms)
            low = middle + 1;
        else
            high = middle;
    }
    int selected = low - 1;
    for (int slot = 0; slot < 5; slot++) {
        int index = selected + slot - 2;
        if (index >= 0 && index < current.count)
            lines[slot] = current.lines[index];
    }
    int count = current.count;
    pthread_mutex_unlock(&lyrics_mutex);
    return count;
}
void media_music_lyrics_clear(void)
{
    pthread_mutex_lock(&lyrics_mutex);
    lrc_data_clear(&current);
    current_path[0] = requested_path[0] = '\0';
    pthread_mutex_unlock(&lyrics_mutex);
}
