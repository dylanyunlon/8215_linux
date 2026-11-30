/**
 * @file hcn_tag_bridge.h
 * @brief Bridge between cmus ported modules and musicplayer's music_scanner.
 *
 * Provides two integration points:
 *   1. hcn_tag_bridge_parse_tags() — replaces music_scanner.c's extract_text_frame()
 *      with cmus id3.c's full ID3v1/v2 parser (UTF-16, genre table, etc.)
 *   2. hcn_tag_bridge_scan_cue()  — CUE sheet parsing for split-track playback
 *
 * File location: source/packages/application/musicplayer/awtk_app/src/hcn_tag_bridge.h
 *
 * Copyright (C) AutoChips Inc. All rights reserved.
 * Uses cmus code licensed under GPL-2.0+
 */

#ifndef HCN_TAG_BRIDGE_H
#define HCN_TAG_BRIDGE_H

#include "music_scanner.h"

#ifdef __cplusplus
extern "C" {
#endif

int hcn_tag_bridge_parse_tags(const char *filepath, MusicInfo *info);

int hcn_tag_bridge_scan_cue(const char *cue_path, const char *dir_path,
                         MusicList *list);

int hcn_tag_bridge_is_cue(const char *filename);

#ifdef __cplusplus
}
#endif

#endif