#include "animation_image.h"

#include "hcn_ui.h"
#include "ui_layout_page.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#define ANIMATION_IMAGE_PAGE_MAX 32u
#define ANIMATION_IMAGE_BIND_MAX 96u
#define ANIMATION_IMAGE_RESOURCE_MAX 64u
#define ANIMATION_IMAGE_STATE_MAX 96u
#define ANIMATION_IMAGE_THEME_MAX 64u
#define ANIMATION_IMAGE_PATH_MAX 512u
#define ANIMATION_IMAGE_NAME_MAX 256u

#define ANIMATION_IMAGE_DEFAULT_FPS 20u
#define ANIMATION_IMAGE_MIN_FPS 1u
#define ANIMATION_IMAGE_MAX_FPS 60u
#define ANIMATION_IMAGE_DEFAULT_MAX_FRAMES 256u

struct animation_image {
    char page[ANIMATION_IMAGE_PAGE_MAX];
    char bind[ANIMATION_IMAGE_BIND_MAX];
    char resource[ANIMATION_IMAGE_RESOURCE_MAX];
    char state[ANIMATION_IMAGE_STATE_MAX];
    char animation_theme[ANIMATION_IMAGE_THEME_MAX];

    lv_obj_t *target;
    lv_obj_t *anchor;
    lv_obj_t *frame_parent;
    lv_obj_t **frames;
    lv_obj_t *current_frame;

    uint16_t frame_count;
    uint16_t frame_index;
    uint16_t max_frames;
    uint32_t fps;

    lv_timer_t *timer;
    bool playing;
};

static int animation_image_copy(char *dst, size_t cap, const char *src)
{
    int written;

    if (dst == NULL || cap == 0u) {
        return -1;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return 0;
    }
    written = snprintf(dst, cap, "%s", src);
    if (written < 0 || (size_t)written >= cap) {
        dst[0] = '\0';
        return -1;
    }
    return 0;
}

static bool animation_image_is_png(const char *name)
{
    size_t len;

    if (name == NULL) {
        return false;
    }
    len = strlen(name);
    if (len < 4u) {
        return false;
    }
    name += len - 4u;
    return name[0] == '.' && tolower((unsigned char)name[1]) == 'p' &&
           tolower((unsigned char)name[2]) == 'n' && tolower((unsigned char)name[3]) == 'g';
}

static int animation_image_count_frames(const char *path)
{
    lv_fs_dir_t dir;
    lv_fs_res_t res;
    char name[ANIMATION_IMAGE_NAME_MAX];
    int count = 0;

    if (path == NULL || path[0] == '\0') {
        return -1;
    }
    res = lv_fs_dir_open(&dir, path);
    if (res != LV_FS_RES_OK) {
        return -1;
    }
    for (;;) {
        res = lv_fs_dir_read(&dir, name, sizeof(name));
        if (res != LV_FS_RES_OK || name[0] == '\0') {
            break;
        }
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
            continue;
        }
        if (animation_image_is_png(name)) {
            count++;
        }
    }
    (void)lv_fs_dir_close(&dir);
    return count;
}

static int animation_image_build_dir(const animation_image_t *anim, char *buf, size_t cap)
{
    const char *root;
    int written;

    if (anim == NULL || buf == NULL || cap == 0u) {
        return -1;
    }
    root = ui_asset_root();
    if (root == NULL) {
        return -1;
    }

    if (anim->resource[0] != '\0') {
        written = snprintf(buf, cap, "%s/image/%s_%s", root, anim->resource, anim->state);
    } else {
        written = snprintf(buf, cap, "%s/image/%s", root, anim->state);
    }
    if (written < 0 || (size_t)written >= cap) {
        return -1;
    }

    if (anim->animation_theme[0] != '\0') {
        size_t used = (size_t)written;
        written = snprintf(buf + used, cap - used, "/%s", anim->animation_theme);
        if (written < 0 || (size_t)written >= cap - used) {
            return -1;
        }
    }
    return 0;
}

static int animation_image_build_frame_path(const animation_image_t *anim, uint16_t index,
                                            char *buf, size_t cap)
{
    char dir[ANIMATION_IMAGE_PATH_MAX];
    int written;

    if (animation_image_build_dir(anim, dir, sizeof(dir)) != 0) {
        return -1;
    }
    written = snprintf(buf, cap, "%s/%03u.png", dir, (unsigned)index);
    if (written < 0 || (size_t)written >= cap) {
        return -1;
    }
    return 0;
}

static void animation_image_release_frame_objects(animation_image_t *anim)
{
    uint16_t i;

    if (anim == NULL || anim->frames == NULL) {
        return;
    }
    for (i = 0u; i < anim->frame_count; i++) {
        if (anim->frames[i] != NULL && lv_obj_is_valid(anim->frames[i])) {
            lv_obj_delete(anim->frames[i]);
        }
        anim->frames[i] = NULL;
    }
    anim->current_frame = NULL;
}

static void animation_image_clear_frames(animation_image_t *anim)
{
    if (anim == NULL) {
        return;
    }
    if (anim->frames != NULL) {
        animation_image_release_frame_objects(anim);
        lv_free(anim->frames);
        anim->frames = NULL;
    }
    anim->current_frame = NULL;
    anim->frame_count = 0u;
    anim->frame_index = 0u;
    anim->anchor = NULL;
    anim->frame_parent = NULL;
}

static lv_obj_t *animation_image_resolve_target(animation_image_t *anim)
{
    if (anim == NULL) {
        return NULL;
    }
    if (anim->target != NULL && lv_obj_is_valid(anim->target)) {
        return anim->target;
    }

    anim->target = NULL;
    if (anim->page[0] != '\0' && anim->bind[0] != '\0') {
        anim->target = ui_layout_page_bind_widget(anim->page, anim->bind);
    }
    return anim->target;
}

static void animation_image_sync_geometry(lv_obj_t *frame, lv_obj_t *anchor)
{
    if (frame == NULL || anchor == NULL) {
        return;
    }
    lv_image_set_pivot(frame, 50, 50);
    lv_image_set_offset_x(frame, 0);
    lv_image_set_offset_y(frame, 0);
    lv_image_set_rotation(frame, 0);
    lv_obj_set_pos(frame, lv_obj_get_x(anchor), lv_obj_get_y(anchor));
}

static lv_obj_t *animation_image_frame_object(animation_image_t *anim, uint16_t index)
{
    char path[ANIMATION_IMAGE_PATH_MAX];
    lv_obj_t *frame;

    if (anim == NULL || anim->frames == NULL || index >= anim->frame_count) {
        return NULL;
    }
    if (anim->anchor == NULL || anim->frame_parent == NULL) {
        return NULL;
    }

    frame = anim->frames[index];
    if (frame != NULL && !lv_obj_is_valid(frame)) {
        anim->frames[index] = NULL;
        frame = NULL;
    }
    if (frame != NULL) {
        animation_image_sync_geometry(frame, anim->anchor);
        return frame;
    }

    if (animation_image_build_frame_path(anim, index, path, sizeof(path)) != 0) {
        return NULL;
    }
    frame = lv_image_create(anim->frame_parent);
    if (frame == NULL) {
        return NULL;
    }
    animation_image_sync_geometry(frame, anim->anchor);
    lv_image_set_src(frame, path);
    lv_obj_set_hidden(frame, true);
    anim->frames[index] = frame;
    return frame;
}

static int animation_image_show_frame(animation_image_t *anim, uint16_t index)
{
    lv_obj_t *target;
    lv_obj_t *parent;
    lv_obj_t *frame;

    if (anim == NULL || anim->frame_count == 0u) {
        return -1;
    }
    target = animation_image_resolve_target(anim);
    if (target == NULL) {
        return -1;
    }
    parent = lv_obj_get_parent(target);
    if (parent == NULL) {
        return -1;
    }

    if (anim->anchor != target || anim->frame_parent != parent) {
        animation_image_release_frame_objects(anim);
        anim->anchor = target;
        anim->frame_parent = parent;
    }

    frame = animation_image_frame_object(anim, index);
    if (frame == NULL) {
        return -1;
    }
    if (anim->current_frame != NULL && anim->current_frame != frame &&
        lv_obj_is_valid(anim->current_frame)) {
        lv_obj_set_hidden(anim->current_frame, true);
    }
    anim->current_frame = frame;
    lv_obj_set_hidden(frame, false);
    anim->frame_index = index;
    return 0;
}

static void animation_image_timer_cb(lv_timer_t *timer)
{
    animation_image_t *anim;

    if (timer == NULL) {
        return;
    }
    anim = (animation_image_t *)lv_timer_get_user_data(timer);
    if (anim == NULL || !anim->playing || anim->frame_count == 0u) {
        return;
    }

    anim->frame_index = (uint16_t)((anim->frame_index + 1u) % anim->frame_count);
    (void)animation_image_show_frame(anim, anim->frame_index);
}

animation_image_t *animation_image_create(const animation_image_config_t *config)
{
    animation_image_t *anim;
    uint32_t fps;
    uint32_t max_frames;

    if (config == NULL || config->state == NULL || config->state[0] == '\0') {
        return NULL;
    }

    anim = (animation_image_t *)lv_malloc(sizeof(*anim));
    if (anim == NULL) {
        return NULL;
    }
    memset(anim, 0, sizeof(*anim));

    if (animation_image_copy(anim->page, sizeof(anim->page), config->page) != 0 ||
        animation_image_copy(anim->bind, sizeof(anim->bind), config->bind) != 0 ||
        animation_image_copy(anim->resource, sizeof(anim->resource), config->resource) != 0 ||
        animation_image_copy(anim->state, sizeof(anim->state), config->state) != 0 ||
        animation_image_copy(anim->animation_theme, sizeof(anim->animation_theme),
                             config->animation_theme) != 0) {
        animation_image_destroy(anim);
        return NULL;
    }
    if (anim->bind[0] != '\0' && anim->page[0] == '\0') {
        animation_image_destroy(anim);
        return NULL;
    }

    anim->target = config->target;
    fps = config->fps == 0u ? ANIMATION_IMAGE_DEFAULT_FPS : config->fps;
    if (fps < ANIMATION_IMAGE_MIN_FPS) {
        fps = ANIMATION_IMAGE_MIN_FPS;
    }
    if (fps > ANIMATION_IMAGE_MAX_FPS) {
        fps = ANIMATION_IMAGE_MAX_FPS;
    }
    anim->fps = fps;

    max_frames = config->max_frames == 0u ? ANIMATION_IMAGE_DEFAULT_MAX_FRAMES : config->max_frames;
    if (max_frames > UINT16_MAX) {
        max_frames = UINT16_MAX;
    }
    anim->max_frames = (uint16_t)max_frames;

    if (animation_image_reload(anim) != 0) {
        animation_image_destroy(anim);
        return NULL;
    }

    anim->timer = lv_timer_create(animation_image_timer_cb, 1000u / anim->fps, anim);
    if (anim->timer == NULL) {
        animation_image_destroy(anim);
        return NULL;
    }
    (void)animation_image_play(anim);
    return anim;
}

void animation_image_destroy(animation_image_t *anim)
{
    if (anim == NULL) {
        return;
    }
    if (anim->timer != NULL) {
        lv_timer_delete(anim->timer);
        anim->timer = NULL;
    }
    animation_image_clear_frames(anim);
    lv_free(anim);
}

int animation_image_set_target(animation_image_t *anim, lv_obj_t *target)
{
    if (anim == NULL) {
        return -1;
    }
    animation_image_release_frame_objects(anim);
    anim->target = target;
    anim->anchor = NULL;
    anim->frame_parent = NULL;
    anim->frame_index = 0u;
    if (anim->playing) {
        (void)animation_image_show_frame(anim, 0u);
    }
    return 0;
}

int animation_image_reload(animation_image_t *anim)
{
    char dir[ANIMATION_IMAGE_PATH_MAX];
    int count;

    if (anim == NULL) {
        return -1;
    }
    animation_image_clear_frames(anim);
    if (animation_image_build_dir(anim, dir, sizeof(dir)) != 0) {
        return -1;
    }
    count = animation_image_count_frames(dir);
    if (count <= 0) {
        LV_LOG_WARN("animation_image: no PNG frames in %s", dir);
        return -1;
    }
    if ((uint32_t)count > anim->max_frames) {
        count = (int)anim->max_frames;
    }

    anim->frames = (lv_obj_t **)lv_malloc((size_t)count * sizeof(*anim->frames));
    if (anim->frames == NULL) {
        return -1;
    }
    memset(anim->frames, 0, (size_t)count * sizeof(*anim->frames));
    anim->frame_count = (uint16_t)count;
    anim->frame_index = 0u;

    if (anim->playing) {
        (void)animation_image_show_frame(anim, 0u);
    }
    return 0;
}

int animation_image_set_state(animation_image_t *anim, const char *state)
{
    char previous[ANIMATION_IMAGE_STATE_MAX];

    if (anim == NULL || state == NULL || state[0] == '\0') {
        return -1;
    }
    if (animation_image_copy(previous, sizeof(previous), anim->state) != 0) {
        return -1;
    }
    if (animation_image_copy(anim->state, sizeof(anim->state), state) != 0) {
        return -1;
    }
    if (animation_image_reload(anim) != 0) {
        (void)animation_image_copy(anim->state, sizeof(anim->state), previous);
        (void)animation_image_reload(anim);
        return -1;
    }
    return 0;
}

int animation_image_set_animation_theme(animation_image_t *anim, const char *animation_theme)
{
    char previous[ANIMATION_IMAGE_THEME_MAX];

    if (anim == NULL) {
        return -1;
    }
    if (animation_image_copy(previous, sizeof(previous), anim->animation_theme) != 0) {
        return -1;
    }
    if (animation_image_copy(anim->animation_theme, sizeof(anim->animation_theme),
                             animation_theme) != 0) {
        return -1;
    }
    if (animation_image_reload(anim) != 0) {
        (void)animation_image_copy(anim->animation_theme, sizeof(anim->animation_theme), previous);
        (void)animation_image_reload(anim);
        return -1;
    }
    return 0;
}

int animation_image_play(animation_image_t *anim)
{
    if (anim == NULL || anim->frame_count == 0u) {
        return -1;
    }
    anim->playing = true;
    if (anim->timer != NULL) {
        lv_timer_resume(anim->timer);
    }
    (void)animation_image_show_frame(anim, anim->frame_index);
    return 0;
}

void animation_image_pause(animation_image_t *anim)
{
    if (anim == NULL) {
        return;
    }
    anim->playing = false;
    if (anim->timer != NULL) {
        lv_timer_pause(anim->timer);
    }
}

bool animation_image_is_playing(const animation_image_t *anim)
{
    return anim != NULL && anim->playing;
}

uint16_t animation_image_frame_count(const animation_image_t *anim)
{
    return anim == NULL ? 0u : anim->frame_count;
}

uint16_t animation_image_frame_index(const animation_image_t *anim)
{
    return anim == NULL ? 0u : anim->frame_index;
}
