/**
 * @file hcn_page_surface.h
 * @brief Host region used when a page is opened as a child instead of a screen.
 */

#ifndef HCN_PAGE_SURFACE_H
#define HCN_PAGE_SURFACE_H

#include "displayfocusmanager.h"
#include "lvgl.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

bool hcn_page_surface_begin(const hcn_page_region_t *region);
lv_obj_t *hcn_page_surface_end(lv_obj_t *root);
void hcn_page_surface_cancel(void);
bool hcn_page_surface_active(void);
lv_obj_t *hcn_page_surface_content_parent(void);
lv_obj_t *hcn_page_surface_create_root(void);
void hcn_page_surface_apply(lv_obj_t *viewport, lv_obj_t *root, const hcn_page_region_t *region);

#ifdef __cplusplus
}
#endif

#endif /* HCN_PAGE_SURFACE_H */
