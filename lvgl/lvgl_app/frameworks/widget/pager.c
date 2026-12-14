#include "pager.h"
#include <stdlib.h>

typedef struct pager_context {
    lv_obj_t *obj;
    bool vertical;
    bool updating;
    uint32_t visibility;
    lv_display_t *display;
    uint32_t page;
    struct pager_context *next;
} pager_context_t;

static pager_context_t *s_pagers;

static uint32_t pager_visibility(lv_obj_t *obj)
{
    uint32_t value = 2166136261u;
    for (uint32_t index = 0; index < lv_obj_get_child_count(obj); index++)
        value = (value ^
                 (lv_obj_has_flag(lv_obj_get_child(obj, index), LV_OBJ_FLAG_HIDDEN) ? 1u : 2u)) *
                16777619u;
    return value;
}

static void pager_display_refresh(lv_event_t *event)
{
    pager_context_t *context = lv_event_get_user_data(event);
    if (context->visibility != pager_visibility(context->obj))
        pager_refresh(context->obj);
}

static pager_context_t *pager_find(lv_obj_t *obj)
{
    pager_context_t *context = s_pagers;
    while (context != NULL && context->obj != obj)
        context = context->next;
    return context;
}

uint32_t pager_get_page_count(lv_obj_t *obj)
{
    uint32_t count = 0;
    if (pager_find(obj) == NULL)
        return 0;
    for (uint32_t index = 0; index < lv_obj_get_child_count(obj); index++) {
        if (!lv_obj_has_flag(lv_obj_get_child(obj, index), LV_OBJ_FLAG_HIDDEN))
            count++;
    }
    return count;
}

uint32_t pager_get_page(lv_obj_t *obj)
{
    pager_context_t *context = pager_find(obj);
    return context != NULL ? context->page : 0;
}

static void pager_update_page(pager_context_t *context, uint32_t page)
{
    if (context->page == page)
        return;
    context->page = page;
    lv_obj_send_event(context->obj, LV_EVENT_VALUE_CHANGED, NULL);
}

bool pager_set_page(lv_obj_t *obj, uint32_t page, bool animated)
{
    pager_context_t *context = pager_find(obj);
    if (context == NULL || page >= pager_get_page_count(obj))
        return false;
    lv_obj_update_layout(obj);
    int32_t extent =
        context->vertical ? lv_obj_get_content_height(obj) : lv_obj_get_content_width(obj);
    if (context->vertical)
        lv_obj_scroll_to_y(obj, (int32_t)page * extent, animated ? LV_ANIM_ON : LV_ANIM_OFF);
    else
        lv_obj_scroll_to_x(obj, (int32_t)page * extent, animated ? LV_ANIM_ON : LV_ANIM_OFF);
    if (!animated)
        pager_update_page(context, page);
    return true;
}

void pager_refresh(lv_obj_t *obj)
{
    pager_context_t *context = pager_find(obj);
    if (context == NULL || context->updating)
        return;
    context->updating = true;
    context->visibility = pager_visibility(obj);
    int32_t width = lv_obj_get_content_width(obj);
    int32_t height = lv_obj_get_content_height(obj);
    uint32_t visible = 0;
    for (uint32_t index = 0; index < lv_obj_get_child_count(obj); index++) {
        lv_obj_t *page = lv_obj_get_child(obj, index);
        if (lv_obj_has_flag(page, LV_OBJ_FLAG_HIDDEN))
            continue;
        lv_obj_set_size(page, width, height);
        lv_obj_set_pos(page, context->vertical ? 0 : (int32_t)visible * width,
                       context->vertical ? (int32_t)visible * height : 0);
        lv_obj_add_flag(page, LV_OBJ_FLAG_SNAPPABLE);
        visible++;
    }
    uint32_t next_page = visible == 0 ? 0 : (context->page < visible ? context->page : visible - 1);
    if (visible != 0)
        pager_set_page(obj, next_page, false);
    else {
        lv_obj_scroll_to(obj, 0, 0, LV_ANIM_OFF);
        pager_update_page(context, 0);
    }
    context->updating = false;
}

/*
 * 上下文挂在对象事件上：删除时先脱离全局链表并移除显示回调，再释放内存。
 * 刷新过程中产生的尺寸/子项事件由 updating 防止递归重排。
 */
static void pager_event(lv_event_t *event)
{
    pager_context_t *context = lv_event_get_user_data(event);
    lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_DELETE) {
        pager_context_t **entry = &s_pagers;
        while (*entry != NULL && *entry != context)
            entry = &(*entry)->next;
        if (*entry != NULL)
            *entry = context->next;
        lv_display_remove_event_cb_with_user_data(context->display, pager_display_refresh, context);
        free(context);
    } else if (code == LV_EVENT_SIZE_CHANGED || code == LV_EVENT_CHILD_CHANGED) {
        pager_refresh(context->obj);
    } else if (code == LV_EVENT_SCROLL_END && !context->updating) {
        int32_t extent = context->vertical ? lv_obj_get_content_height(context->obj)
                                           : lv_obj_get_content_width(context->obj);
        int32_t offset = context->vertical ? lv_obj_get_scroll_y(context->obj)
                                           : lv_obj_get_scroll_x(context->obj);
        uint32_t count = pager_get_page_count(context->obj);
        if (extent > 0 && count > 0) {
            uint32_t page = offset < 0 ? 0 : (uint32_t)((offset + extent / 2) / extent);
            pager_update_page(context, page < count ? page : count - 1);
        }
    }
}

void pager_set_vertical(lv_obj_t *obj, bool vertical)
{
    pager_context_t *context = pager_find(obj);
    if (context == NULL)
        return;
    context->vertical = vertical;
    lv_obj_set_scroll_dir(obj, vertical ? LV_DIR_VER : LV_DIR_HOR);
    lv_obj_set_scroll_snap_x(obj, vertical ? LV_SCROLL_SNAP_NONE : LV_SCROLL_SNAP_START);
    lv_obj_set_scroll_snap_y(obj, vertical ? LV_SCROLL_SNAP_START : LV_SCROLL_SNAP_NONE);
    pager_refresh(obj);
}

lv_obj_t *pager_create(lv_obj_t *parent)
{
    pager_context_t *context = calloc(1, sizeof(*context));
    if (context == NULL)
        return NULL;
    lv_obj_t *obj = lv_obj_create(parent);
    if (obj == NULL) {
        free(context);
        return NULL;
    }
    context->obj = obj;
    context->display = lv_obj_get_display(obj);
    lv_display_add_event_cb(context->display, pager_display_refresh, LV_EVENT_REFR_START, context);
    context->next = s_pagers;
    s_pagers = context;
    lv_obj_remove_style_all(obj);
    lv_obj_set_scrollbar_mode(obj, LV_SCROLLBAR_MODE_OFF);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_add_flag(obj, LV_OBJ_FLAG_SCROLL_ONE);
    lv_obj_add_event_cb(obj, pager_event, LV_EVENT_ALL, context);
    pager_set_vertical(obj, false);
    return obj;
}
