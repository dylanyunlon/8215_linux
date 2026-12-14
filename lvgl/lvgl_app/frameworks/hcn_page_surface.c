#include "hcn_page_surface.h"

#include <stddef.h>

typedef struct {
    bool active;
    lv_obj_t *viewport;
    int32_t w;
    int32_t h;
} hcn_page_surface_t;

static hcn_page_surface_t s_surface;

static lv_obj_t *surface_viewport_create(lv_obj_t *parent, const hcn_page_region_t *region)
{
    lv_obj_t *viewport = lv_obj_create(parent);

    if (viewport == NULL) {
        return NULL;
    }
    lv_obj_remove_style_all(viewport);
    lv_obj_remove_flag(viewport, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(viewport, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(viewport, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_pos(viewport, region->x, region->y);
    lv_obj_set_size(viewport, region->w > 0 ? region->w : 1, region->h > 0 ? region->h : 1);
    return viewport;
}

bool hcn_page_surface_begin(const hcn_page_region_t *region)
{
    lv_obj_t *parent;

    if (region == NULL || s_surface.active) {
        return false;
    }

    parent = region->parent != NULL ? region->parent : lv_screen_active();
    if (parent == NULL || !lv_obj_is_valid(parent)) {
        return false;
    }

    s_surface.viewport = surface_viewport_create(parent, region);
    if (s_surface.viewport == NULL) {
        return false;
    }
    s_surface.w = region->w;
    s_surface.h = region->h;
    s_surface.active = true;
    return true;
}

lv_obj_t *hcn_page_surface_end(lv_obj_t *root)
{
    lv_obj_t *viewport = s_surface.viewport;

    if (!s_surface.active) {
        return NULL;
    }

    if (viewport != NULL && lv_obj_is_valid(viewport) && root != NULL &&
        lv_obj_get_parent(root) == viewport) {
        lv_obj_set_pos(root, 0, 0);
        if (s_surface.w > 0 && s_surface.h > 0) {
            lv_obj_set_size(root, s_surface.w, s_surface.h);
        }
        lv_obj_update_layout(root);
        if (s_surface.w <= 0 || s_surface.h <= 0) {
            lv_obj_set_size(viewport, s_surface.w > 0 ? s_surface.w : lv_obj_get_width(root),
                            s_surface.h > 0 ? s_surface.h : lv_obj_get_height(root));
        }
    }

    s_surface.active = false;
    s_surface.viewport = NULL;
    s_surface.w = 0;
    s_surface.h = 0;
    return viewport;
}

void hcn_page_surface_cancel(void)
{
    if (s_surface.viewport != NULL && lv_obj_is_valid(s_surface.viewport)) {
        lv_obj_delete(s_surface.viewport);
    }
    s_surface.active = false;
    s_surface.viewport = NULL;
    s_surface.w = 0;
    s_surface.h = 0;
}

bool hcn_page_surface_active(void)
{
    return s_surface.active;
}

lv_obj_t *hcn_page_surface_content_parent(void)
{
    return s_surface.active ? s_surface.viewport : NULL;
}

lv_obj_t *hcn_page_surface_create_root(void)
{
    lv_obj_t *parent = hcn_page_surface_content_parent();

    return parent != NULL ? lv_obj_create(parent) : lv_obj_create(NULL);
}

void hcn_page_surface_apply(lv_obj_t *viewport, lv_obj_t *root, const hcn_page_region_t *region)
{
    int32_t w;
    int32_t h;

    if (viewport == NULL || !lv_obj_is_valid(viewport) || region == NULL) {
        return;
    }

    if (region->parent != NULL && lv_obj_is_valid(region->parent) &&
        lv_obj_get_parent(viewport) != region->parent) {
        lv_obj_set_parent(viewport, region->parent);
    }
    lv_obj_set_pos(viewport, region->x, region->y);

    if (root != NULL && lv_obj_is_valid(root)) {
        if (region->w > 0 && region->h > 0 && lv_obj_get_parent(root) == viewport) {
            lv_obj_set_size(root, region->w, region->h);
        }
        lv_obj_update_layout(root);
    }
    w = region->w > 0 ? region->w
                      : (root != NULL && lv_obj_is_valid(root) ? lv_obj_get_width(root) : 1);
    h = region->h > 0 ? region->h
                      : (root != NULL && lv_obj_is_valid(root) ? lv_obj_get_height(root) : 1);
    lv_obj_set_size(viewport, w > 0 ? w : 1, h > 0 ? h : 1);
}
