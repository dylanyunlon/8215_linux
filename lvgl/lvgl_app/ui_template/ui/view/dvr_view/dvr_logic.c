#include "dvr_logic.h"
#include "dvr_view.h"
#include "mvvm/model/dvr_model.h"
#include "hcn_lang.h"
#include <string.h>
static bool s_rendering;
static bool s_have_state;
static dvr_presentation_t s_previous;
static uint32_t s_frame_seq;
static int s_frame_width, s_frame_height;
static const char *popup_title(dvr_pop_e source)
{
    switch (source) {
    case DVR_POP_FORMAT:
        return hcn_get_translation(dvr_format);
    case DVR_POP_FACTORY_RST:
        return hcn_get_translation(dvr_factory_reset);
    case DVR_POP_NO_SD:
        return hcn_get_translation(dvr_no_sd);
    default:
        return hcn_get_translation(dvr_confirm_delete);
    }
}
static void render(void *context)
{
    (void)context;
    if (s_rendering) {
        return;
    }
    s_rendering = true;
    const dvr_presentation_t *state = dvr_viewmodel_get();
    const dvr_model_t *model = dvr_model_get();
    if (!s_have_state || memcmp(&s_previous, state, sizeof(*state)) != 0) {
        dvr_view_show_sub(state->sub);
        dvr_view_dock_focus(state->dock_focus);
        dvr_view_cam_focus(state->cam_focus);
        dvr_view_tab_text(state->mode);
        dvr_view_tab_focus(state->tab);
        dvr_view_set_focus(state->set_focus);
        dvr_view_loop_sel(state->loop);
        dvr_view_fmt_sel(state->format);
        dvr_view_list_position(state->count, state->offset);
        dvr_view_list_fill(state->items, state->count - state->offset);
        dvr_view_list_no_sd(state->no_sd);
        dvr_view_row_focus(state->row_focus);
        if (state->sub == DVR_SUB_LIST_ACT) {
            dvr_view_row_action(state->row_focus, state->row_action);
        }
        dvr_view_set_version(state->version);
        dvr_view_popup(state->popup, popup_title(state->popup));
        dvr_view_popup_focus(state->popup_focus);
        s_previous = *state;
        s_have_state = true;
    }
    int x, y, width, height;
    if (dvr_view_preview_rect(&x, &y, &width, &height)) {
        dvr_viewmodel_preview_rect(x, y, width, height);
    }
    if (model->software_frame && model->rgba != NULL) {
        if (s_frame_seq != model->frame_seq || s_frame_width != model->width ||
            s_frame_height != model->height) {
            dvr_view_draw_preview(model->rgba, model->width, model->height);
            s_frame_seq = model->frame_seq;
            s_frame_width = model->width;
            s_frame_height = model->height;
        }
    } else {
        dvr_view_show_preview_hint(state->no_signal ? "NO SIGNAL" : "");
    }
    s_rendering = false;
}
void dvr_page_init(void)
{
    s_have_state = false;
    s_frame_seq = 0;
    s_frame_width = 0;
    s_frame_height = 0;
    int x, y, width, height;
    if (dvr_view_preview_rect(&x, &y, &width, &height)) {
        dvr_viewmodel_preview_rect(x, y, width, height);
    }
    dvr_viewmodel_open(render, NULL);
}
void on_dvr_page_destory(void)
{
    dvr_viewmodel_close();
}
void dvr_logic_action(dvr_action_e action)
{
    dvr_viewmodel_action(action);
}
void dvr_logic_click(dvr_click_e area, int index)
{
    dvr_viewmodel_click(area, index);
}
bool dvr_logic_back(void)
{
    return dvr_viewmodel_back();
}
void dvr_logic_list_offset(int offset)
{
    dvr_viewmodel_list_offset(offset);
}
void dvr_logic_update_language(void)
{
    s_have_state = false;
    render(NULL);
}
