/**
 * @file hcn_tag_bridge.c
 * @brief Bridge between cmus ported modules and musicplayer's music_scanner.
 *
 * Integration layer that calls cmus's id3_read_tags() and cue_from_file()
 * and maps results into our MusicInfo struct.
 *
 * Reference:
 *   Android: MediaID3Util.java (java.lang.ID3MetadataRetriever)
 *   cmus:    ip/mp3.c read_comments()
 *
 * File location: source/packages/application/musicplayer/awtk_app/src/hcn_tag_bridge.c
 *
 * Copyright (C) AutoChips Inc. All rights reserved.
 * Uses cmus code licensed under GPL-2.0+
 */

#include "hcn_tag_bridge.h"

#include "hcn_tag/hcn_tag_compat.h"
#include "hcn_tag/id3.h"
#include "hcn_tag/cue.h"
#include "hcn_tag/cue_utils.h"
#include "hcn_tag/comment.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <ctype.h>
#include <sys/stat.h>


static void copy_id3_field(struct id3tag *id3, enum id3_key key,
                           char *dst, size_t dst_len)
{
    char *val = id3_get_comment(id3, key);
    if (val) {
        size_t len = strlen(val);
        while (len > 0 && (val[len-1] == ' ' || val[len-1] == '\0'))
            len--;
        if (len >= dst_len) len = dst_len - 1;
        memcpy(dst, val, len);
        dst[len] = '\0';
        free(val);
    }
}

int hcn_tag_bridge_parse_tags(const char *filepath, MusicInfo *info)
{
    if (!filepath || !info) return -1;

    int fd = open(filepath, O_RDONLY);
    if (fd < 0) return -1;

    struct id3tag id3;
    id3_init(&id3);

    int rc = id3_read_tags(&id3, fd, ID3_V2 | ID3_V1);
    close(fd);

    if (rc != 0) {
        id3_free(&id3);
        return -1;
    }

    copy_id3_field(&id3, ID3_TITLE,  info->title,  sizeof(info->title));
    copy_id3_field(&id3, ID3_ARTIST, info->artist, sizeof(info->artist));
    copy_id3_field(&id3, ID3_ALBUM,  info->album,  sizeof(info->album));

    {
        char *track_str = id3_get_comment(&id3, ID3_TRACK);
        if (track_str) {
            char *slash = strchr(track_str, '/');
            if (slash) *slash = '\0';
            info->track_num = atoi(track_str);
            free(track_str);
        }
    }



    id3_free(&id3);

    printf("[hcn_tag_bridge] Parsed tags: '%s' - '%s' [%s] (track %d)\n",
           info->artist, info->title, info->album, info->track_num);
    return 0;
}


static int cue_frames_to_ms(int frames)
{
    return (frames * 1000) / 75;
}

int hcn_tag_bridge_is_cue(const char *filename)
{
    if (!filename) return 0;
    size_t len = strlen(filename);
    if (len < 5) return 0;

    const char *ext = filename + len - 4;
    return (ext[0] == '.' &&
            (ext[1] == 'c' || ext[1] == 'C') &&
            (ext[2] == 'u' || ext[2] == 'U') &&
            (ext[3] == 'e' || ext[3] == 'E'));
}

int hcn_tag_bridge_scan_cue(const char *cue_path, const char *dir_path,
                         MusicList *list)
{
    if (!cue_path || !dir_path || !list) return -1;


    struct stat st;
    if (stat(cue_path, &st) != 0 || !S_ISREG(st.st_mode)) {
        return -1;
    }


    FILE *fp = fopen(cue_path, "r");
    if (!fp) return -1;

    char line[1024];
    char audio_file[MUSIC_MAX_PATH_LEN] = {0};
    char album_title[MUSIC_MAX_TAG_LEN] = {0};
    char album_performer[MUSIC_MAX_TAG_LEN] = {0};

    int track_num = 0;
    char track_title[MUSIC_MAX_TAG_LEN] = {0};
    char track_performer[MUSIC_MAX_TAG_LEN] = {0};
    int track_offset_ms = 0;
    int tracks_added = 0;

    int in_track = 0;

    auto void extract_quoted(const char *src, char *dst, size_t dst_len);
    void extract_quoted(const char *src, char *dst, size_t dst_len) {
        const char *q1 = strchr(src, '"');
        if (!q1) return;
        q1++;
        const char *q2 = strchr(q1, '"');
        if (!q2) q2 = q1 + strlen(q1);
        size_t len = (size_t)(q2 - q1);
        if (len >= dst_len) len = dst_len - 1;
        memcpy(dst, q1, len);
        dst[len] = '\0';
    }

    auto int parse_index_time(const char *s);
    int parse_index_time(const char *s) {
        int mm = 0, ss = 0, ff = 0;
        if (sscanf(s, "%d:%d:%d", &mm, &ss, &ff) >= 2) {
            return mm * 60000 + ss * 1000 + cue_frames_to_ms(ff);
        }
        return 0;
    }

    auto void flush_track(void);
    void flush_track(void) {
        if (track_num <= 0 || audio_file[0] == '\0') return;
        if (list->count >= MUSIC_MAX_FILES) return;

        MusicInfo local_info;
        MusicInfo *info = &local_info;
        memset(info, 0, sizeof(MusicInfo));

        info->uid = list->count + 1;
        info->media_type = MEDIA_TYPE_MUSIC;

        snprintf(info->filepath, sizeof(info->filepath),
                 "%s/%s", dir_path, audio_file);

        if (track_title[0]) {
            snprintf(info->title, sizeof(info->title), "%s", track_title);
        } else {
            snprintf(info->title, sizeof(info->title),
                     "Track %02d", track_num);
        }

        if (track_performer[0]) {
            snprintf(info->artist, sizeof(info->artist), "%s", track_performer);
        } else if (album_performer[0]) {
            snprintf(info->artist, sizeof(info->artist), "%s", album_performer);
        } else {
            snprintf(info->artist, sizeof(info->artist), "Unknown");
        }

        if (album_title[0]) {
            snprintf(info->album, sizeof(info->album), "%s", album_title);
        } else {
            snprintf(info->album, sizeof(info->album), "Unknown");
        }

        info->track_num = track_num;

        const char *slash = strrchr(audio_file, '/');
        snprintf(info->filename, sizeof(info->filename),
                 "%s", slash ? slash + 1 : audio_file);

        info->folder_index = -(track_offset_ms + 1);

        if (music_list_append(list, info) != 0) return;
        tracks_added++;

        printf("[hcn_tag_bridge] CUE track %d: '%s' - '%s' [%s] offset=%dms\n",
               track_num, info->artist, info->title, info->album, track_offset_ms);
    }

    while (fgets(line, sizeof(line), fp)) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = '\0';
        nl = strchr(line, '\r');
        if (nl) *nl = '\0';

        char *p = line;
        if ((unsigned char)p[0] == 0xEF &&
            (unsigned char)p[1] == 0xBB &&
            (unsigned char)p[2] == 0xBF) {
            p += 3;
        }

        while (*p == ' ' || *p == '\t') p++;
        if (*p == '\0') continue;

        if (strncasecmp(p, "FILE ", 5) == 0) {
            extract_quoted(p + 5, audio_file, sizeof(audio_file));
        }
        else if (strncasecmp(p, "TITLE ", 6) == 0 && !in_track) {
            extract_quoted(p + 6, album_title, sizeof(album_title));
        }
        else if (strncasecmp(p, "PERFORMER ", 10) == 0 && !in_track) {
            extract_quoted(p + 10, album_performer, sizeof(album_performer));
        }
        else if (strncasecmp(p, "TRACK ", 6) == 0) {
            if (in_track) {
                flush_track();
            }
            in_track = 1;
            track_num = atoi(p + 6);
            track_title[0] = '\0';
            track_performer[0] = '\0';
            track_offset_ms = 0;
        }
        else if (strncasecmp(p, "TITLE ", 6) == 0 && in_track) {
            extract_quoted(p + 6, track_title, sizeof(track_title));
        }
        else if (strncasecmp(p, "PERFORMER ", 10) == 0 && in_track) {
            extract_quoted(p + 10, track_performer, sizeof(track_performer));
        }
        else if (strncasecmp(p, "INDEX 01 ", 9) == 0 && in_track) {
            track_offset_ms = parse_index_time(p + 9);
        }
        else if (strncasecmp(p, "REM ", 4) == 0) {
        }
    }

    if (in_track) {
        flush_track();
    }

    fclose(fp);

    printf("[hcn_tag_bridge] CUE parsed: %d tracks from %s\n",
           tracks_added, cue_path);
    return tracks_added;
}