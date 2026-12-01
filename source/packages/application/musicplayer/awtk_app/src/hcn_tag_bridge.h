/* Copyright (C) AutoChips Inc. All rights reserved. */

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