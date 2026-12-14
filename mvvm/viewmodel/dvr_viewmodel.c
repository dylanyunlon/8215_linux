#include "dvr_viewmodel.h"
#include "../model/dvr_model.h"
#include <events/vs_events.h>
#include <stdio.h>
#include <stdint.h>

#include <string.h>

#define LOOP_MIN_MAX (3)

static bool s_open;
static unsigned s_model_subscription;
static dvr_presentation_t s_present;
static dvr_present_cb_t s_callback;
static void *s_context;
static uint64_t s_list_deadline, s_delete_deadline;
static void publish(void)
{
    if (s_open && s_callback != NULL) {
        s_callback(s_context);
    }
}
const dvr_presentation_t *dvr_viewmodel_get(void)
{
    return &s_present;
}

static int s_sub = DVR_SUB_MAIN;
static int s_dock_focus = 0;
static int s_cam_focus = 0;
static int s_tab = 0;
static int s_mode = 0;
static int s_offset = 0;
static int s_focus = 0;
static int s_count = 0;
static int s_act = 0;
static int s_set_focus = DVR_SET_ROW_VERSION;
static int s_loop = 0;
static int s_fmt = 0;
static int s_pop_focus = 1;
static int s_pop_src = DVR_POP_FILE_DEL;
static int s_no_sd_back = DVR_SUB_MAIN;
static bool s_pb_paused = false;

static bool s_list_wait = false;
static bool s_preview_on = false;
static int s_preview_x = -1;
static int s_preview_y = -1;
static int s_preview_width;
static int s_preview_height;
static int s_config_width;
static int s_config_height;

static void present_list_position(int count, int offset)
{
    s_present.count = count;
    s_present.offset = offset;
}
static void present_list_fill(const dvr_item_t *items, int count)
{
    memset(s_present.items, 0, sizeof(s_present.items));
    if (items != NULL && count > 0) {
        if (count > DVR_LIST_ROW_N) {
            count = DVR_LIST_ROW_N;
        }
        memcpy(s_present.items, items, (size_t)count * sizeof(*items));
    }
}
static void present_set_version(const char *version)
{
    snprintf(s_present.version, sizeof(s_present.version), "%s", version);
}
static void present_row_action(int row, int action)
{
    s_present.row_focus = row;
    s_present.row_action = action;
}

static bool has_sd(void)
{
    vs_dvr_status_t st;

    memset(&st, 0, sizeof(st));
    st = dvr_model_get()->status;
    return st.sd && !st.sd_err;
}

static bool preview_visible(void)
{
    return s_sub == DVR_SUB_MAIN || s_sub == DVR_SUB_CAM_SW || s_sub == DVR_SUB_PLAYBACK;
}

static int cur_index(void)
{
    return s_offset + s_focus;
}

static bool configure_preview(void)
{
    if (s_preview_width <= 0 || s_preview_height <= 0 ||
        !dvr_model_resize(s_preview_width, s_preview_height)) {
        return false;
    }
    if (s_config_width == s_preview_width && s_config_height == s_preview_height) {
        return true;
    }
    if (vs_dvr_set_preview(s_preview_x, s_preview_y, s_preview_width, s_preview_height,
                           VS_DVR_FMT_RGBA8888) != 0) {
        return false;
    }
    s_config_width = s_preview_width;
    s_config_height = s_preview_height;
    return true;
}
void dvr_viewmodel_preview_rect(int x, int y, int width, int height)
{
    if (s_preview_x == x && s_preview_y == y && s_preview_width == width &&
        s_preview_height == height && s_config_width == width && s_config_height == height) {
        return;
    }
    if (s_preview_x != x || s_preview_y != y) {
        s_config_width = 0;
    }
    s_preview_x = x;
    s_preview_y = y;
    s_preview_width = width;
    s_preview_height = height;
    if (s_open && preview_visible()) {
        s_preview_on = configure_preview();
        vs_dvr_set_preview_visible(s_preview_on ? 1 : 0);
        s_present.no_signal = !s_preview_on;
    }
}

static void show_sub(dvr_sub_e sub)
{
    bool was = preview_visible();
    s_sub = sub;
    s_present.sub = sub;
    if (preview_visible()) {
        if (configure_preview()) {
            if (!was)
                vs_dvr_start();
            s_preview_on = true;
            s_present.no_signal = false;
            vs_dvr_set_preview_visible(1);
        } else {
            s_preview_on = false;
            vs_dvr_set_preview_visible(0);
            s_present.no_signal = true;
        }
    } else if (was)
        vs_dvr_set_preview_visible(0);
}

static void list_fill(void)
{
    dvr_item_t items[DVR_LIST_ROW_N];
    vs_dvr_file_t f;
    int i;

    memset(items, 0, sizeof(items));
    for (i = 0; i < DVR_LIST_ROW_N; i++) {
        int fi = s_offset + i;

        if (fi >= s_count) {
            continue;
        }
        if (dvr_model_file(s_mode * 2 + s_tab, (uint16_t)fi, &f) == 0) {
            snprintf(items[i].name, sizeof(items[i].name), "%s", f.name);
            items[i].file_no = f.file_no;
            items[i].locked = f.locked;
        }
    }
    present_list_position(s_count, s_offset);
    present_list_fill(items, s_count - s_offset);
    s_present.no_sd = s_count == 0 && !has_sd();
}

static void request_list(int mode)
{
    vs_dvr_record_stop();
    s_delete_deadline = 0;

    s_mode = (mode >= 2) ? 1 : 0;
    s_tab = (mode == 1 || mode == 3) ? 1 : 0;
    s_offset = 0;
    s_focus = 0;
    s_count = 0;
    s_list_wait = true;
    s_list_deadline = vs_events_now_ms() + 3000;
    vs_events_schedule(VS_EVENT_DVR, 3000);

    s_present.mode = s_mode;
    s_present.tab = s_tab;
    present_list_position(0, 0);
    present_list_fill(NULL, 0);
    s_present.row_focus = -1;

    show_sub(DVR_SUB_LIST);
    if (vs_dvr_get_list(mode) != 0) {
        s_list_wait = false;
        s_list_deadline = 0;
        vs_dvr_clear_skip_jpeg();
    }
}

static void list_received(void)
{
    if (!s_list_wait || dvr_model_get()->list_mode != s_mode * 2 + s_tab) {
        return;
    }
    s_list_wait = false;
    s_list_deadline = 0;
    s_count = dvr_model_get()->status.file_count[s_mode * 2 + s_tab];
    if (s_count < 0)
        s_count = 0;
    if (s_count > VS_DVR_FILELIST_MAX)
        s_count = VS_DVR_FILELIST_MAX;
    vs_dvr_clear_skip_jpeg();

    int maximum_offset = s_count - (DVR_LIST_ROW_N - 1);
    if (maximum_offset < 0)
        maximum_offset = 0;
    if (s_offset > maximum_offset)
        s_offset = maximum_offset;
    if (s_focus >= s_count - s_offset)
        s_focus = s_count > s_offset ? s_count - s_offset - 1 : 0;
    if (s_focus > DVR_LIST_ROW_N - 2)
        s_focus = DVR_LIST_ROW_N - 2;
    list_fill();
    s_present.row_focus = (s_count > 0) ? s_focus : -1;
}

static void do_snapshot(void)
{
    char path[256];
    char stamp[64];
    time_t now = time(NULL);
    struct tm tm;

#if defined(_WIN32)
    localtime_s(&tm, &now);
#else
    localtime_r(&now, &tm);
#endif
    strftime(stamp, sizeof(stamp), "%Y%m%d_%H%M%S", &tm);
    snprintf(path, sizeof(path), "dvr_%s.jpg", stamp);

    vs_dvr_snapshot(path);
}

static void do_play_file(void)
{
    vs_dvr_file_t f;
    uint16_t file_no = (uint16_t)cur_index();

    if (dvr_model_file(s_mode * 2 + s_tab, (uint16_t)cur_index(), &f) == 0) {
        file_no = f.file_no;
    }
    if (cur_index() >= s_count || vs_dvr_pb_start(s_mode * 2 + s_tab, file_no) != 0)
        return;
    s_pb_paused = false;
    show_sub(DVR_SUB_PLAYBACK);
}

static void popup_open(dvr_pop_e src, int focus)
{
    s_pop_src = (int)src;
    s_pop_focus = focus;
    s_present.popup = src;
    s_present.popup_focus = focus;
    show_sub(DVR_SUB_POPUP);
}

static void show_no_sd_popup(int back)
{
    s_no_sd_back = back;
    popup_open(DVR_POP_NO_SD, 0);
}

static void enter_settings(void)
{
    vs_dvr_status_t st;

    vs_dvr_req_id();
    vs_dvr_req_status();

    memset(&st, 0, sizeof(st));
    st = dvr_model_get()->status;
    if (st.loop_min >= 1 && st.loop_min <= LOOP_MIN_MAX) {
        s_loop = st.loop_min - 1;
    }
    present_set_version(st.version[0] ? st.version : "--");
    s_present.set_focus = s_set_focus;
    s_present.loop = s_loop;
    s_present.format = s_fmt;

    show_sub(DVR_SUB_SETTING);
}

static void key_set(void)
{
    switch (s_sub) {
    case DVR_SUB_MAIN:
        if (s_dock_focus == 0) {
            vs_dvr_status_t st;
            memset(&st, 0, sizeof(st));
            st = dvr_model_get()->status;
            s_cam_focus = (st.view_mode == VS_DVR_VIEW_REAR) ? 1 : 0;
            show_sub(DVR_SUB_CAM_SW);
            s_present.cam_focus = s_cam_focus;
        } else if (s_dock_focus == 1 || s_dock_focus == 2) {
            if (!has_sd()) {
                show_no_sd_popup(DVR_SUB_MAIN);
                break;
            }
            s_mode = (s_dock_focus == 2) ? 1 : 0;
            s_tab = 0;
            s_present.mode = s_mode;
            s_present.tab = s_tab;
            show_sub(DVR_SUB_LIST_SEL);
        } else {
            enter_settings();
        }
        break;

    case DVR_SUB_CAM_SW:
        if (s_cam_focus == 0 || s_cam_focus == 1) {
            vs_dvr_view_switch(s_cam_focus);
            s_present.cam_focus = s_cam_focus;
        } else {
            if (!has_sd()) {
                show_no_sd_popup(DVR_SUB_CAM_SW);
            } else {
                do_snapshot();
            }
        }
        break;

    case DVR_SUB_LIST_SEL:
        request_list(s_mode * 2 + s_tab);
        break;

    case DVR_SUB_LIST:
        if (cur_index() < s_count) {
            s_act = 0;
            show_sub(DVR_SUB_LIST_ACT);
            present_row_action(s_focus, 0);
        }
        break;

    case DVR_SUB_LIST_ACT:
        if (s_act == 0) {
            do_play_file();
        } else {
            popup_open(DVR_POP_FILE_DEL, 1);
        }
        break;

    case DVR_SUB_POPUP:
        if (s_pop_src == DVR_POP_NO_SD) {
            show_sub((dvr_sub_e)s_no_sd_back);
            break;
        }
        if (s_pop_focus == 0) {
            if (s_pop_src == DVR_POP_FILE_DEL) {
                vs_dvr_file_t f;
                uint16_t file_no = (uint16_t)cur_index();

                if (dvr_model_file(s_mode * 2 + s_tab, (uint16_t)cur_index(), &f) == 0) {
                    file_no = f.file_no;
                }
                vs_dvr_del_file(s_mode * 2 + s_tab, file_no);
                s_delete_deadline = vs_events_now_ms() + 400;
                vs_events_schedule(VS_EVENT_DVR, 400);
            } else if (s_pop_src == DVR_POP_FORMAT) {
                vs_dvr_record_stop();
                vs_dvr_format();
            } else if (s_pop_src == DVR_POP_FACTORY_RST) {
                vs_dvr_record_stop();
                vs_dvr_restore_default();
            }
        }
        if (s_pop_src == DVR_POP_FORMAT || s_pop_src == DVR_POP_FACTORY_RST) {
            show_sub(DVR_SUB_SETTING);
            s_present.set_focus = s_set_focus;
        } else {
            show_sub(DVR_SUB_LIST);
            list_fill();
            s_present.row_focus = (s_count > 0) ? s_focus : -1;
        }
        break;

    case DVR_SUB_SETTING:
        if (s_set_focus == DVR_SET_ROW_LOOP || s_set_focus == DVR_SET_ROW_FORMAT) {
            show_sub(DVR_SUB_SET_EDIT);
            if (s_set_focus == DVR_SET_ROW_LOOP) {
                s_present.loop = s_loop;
            } else {
                s_present.format = s_fmt;
            }
        }
        break;

    case DVR_SUB_SET_EDIT:
        if (s_set_focus == DVR_SET_ROW_LOOP) {
            vs_dvr_set_loop_time((uint8_t)(s_loop + 1));
            s_present.loop = s_loop;
            show_sub(DVR_SUB_SETTING);
            s_present.set_focus = s_set_focus;
        } else if (s_set_focus == DVR_SET_ROW_FORMAT) {
            if (s_fmt == 0) {
                popup_open(DVR_POP_FORMAT, 1);
            } else {
                popup_open(DVR_POP_FACTORY_RST, 1);
            }
        }
        break;

    case DVR_SUB_PLAYBACK:
        s_pb_paused = !s_pb_paused;
        vs_dvr_pb_pause();
        break;

    default:
        break;
    }
}

static void key_up(void)
{
    switch (s_sub) {
    case DVR_SUB_MAIN:
        if (s_dock_focus > 0) {
            s_dock_focus--;
            s_present.dock_focus = s_dock_focus;
        }
        break;
    case DVR_SUB_CAM_SW:
        if (s_cam_focus > 0) {
            s_cam_focus--;
            s_present.cam_focus = s_cam_focus;
        }
        break;
    case DVR_SUB_LIST:
        if (s_focus > 0) {
            s_focus--;
            s_present.row_focus = s_focus;
        } else if (s_offset > 0) {
            s_offset--;
            list_fill();
            s_present.row_focus = 0;
        } else if (s_tab > 0) {
            request_list(s_mode * 2 + 0);
        }
        break;
    case DVR_SUB_SETTING:
        if (s_set_focus > 0) {
            s_set_focus--;
            s_present.set_focus = s_set_focus;
        }
        break;
    case DVR_SUB_SET_EDIT:
        if (s_set_focus == DVR_SET_ROW_LOOP) {
            s_loop = (s_loop > 0) ? s_loop - 1 : 2;
            s_present.loop = s_loop;
        } else {
            s_fmt = !s_fmt;
            s_present.format = s_fmt;
        }
        break;
    case DVR_SUB_POPUP:
        if (s_pop_src != DVR_POP_NO_SD && s_pop_focus != 0) {
            s_pop_focus = 0;
            s_present.popup_focus = s_pop_focus;
        }
        break;
    case DVR_SUB_LIST_ACT:
        if (s_act != 0) {
            s_act = 0;
            present_row_action(s_focus, 0);
        }
        break;
    case DVR_SUB_LIST_SEL:
        if (s_tab > 0) {
            s_tab--;
            s_present.tab = s_tab;
        }
        break;
    default:
        break;
    }
}

static void key_down(void)
{
    switch (s_sub) {
    case DVR_SUB_MAIN:
        if (s_dock_focus < 3) {
            s_dock_focus++;
            s_present.dock_focus = s_dock_focus;
        }
        break;
    case DVR_SUB_CAM_SW:
        if (s_cam_focus < 2) {
            s_cam_focus++;
            s_present.cam_focus = s_cam_focus;
        }
        break;
    case DVR_SUB_LIST:
        if (s_focus < DVR_LIST_ROW_N - 2 && (cur_index() + 1) < s_count) {
            s_focus++;
            s_present.row_focus = s_focus;
        } else if ((s_offset + DVR_LIST_ROW_N - 1) < s_count) {
            s_offset++;
            s_focus = DVR_LIST_ROW_N - 2;
            list_fill();
            s_present.row_focus = s_focus;
        } else if (s_tab < 1) {
            request_list(s_mode * 2 + 1);
        }
        break;
    case DVR_SUB_SETTING:
        if (s_set_focus < DVR_SET_ROW_NUM - 1) {
            s_set_focus++;
            s_present.set_focus = s_set_focus;
        }
        break;
    case DVR_SUB_SET_EDIT:
        if (s_set_focus == DVR_SET_ROW_LOOP) {
            s_loop = (s_loop + 1) % LOOP_MIN_MAX;
            s_present.loop = s_loop;
        } else {
            s_fmt = !s_fmt;
            s_present.format = s_fmt;
        }
        break;
    case DVR_SUB_POPUP:
        if (s_pop_src != DVR_POP_NO_SD && s_pop_focus != 1) {
            s_pop_focus = 1;
            s_present.popup_focus = s_pop_focus;
        }
        break;
    case DVR_SUB_LIST_ACT:
        if (s_act != 1) {
            s_act = 1;
            present_row_action(s_focus, 1);
        }
        break;
    case DVR_SUB_LIST_SEL:
        if (s_tab < 1) {
            s_tab++;
            s_present.tab = s_tab;
        }
        break;
    default:
        break;
    }
}

static bool key_back(void)
{
    switch (s_sub) {
    case DVR_SUB_CAM_SW:
        show_sub(DVR_SUB_MAIN);
        s_present.dock_focus = s_dock_focus;
        break;
    case DVR_SUB_LIST_SEL:
        show_sub(DVR_SUB_MAIN);
        s_present.dock_focus = s_dock_focus;
        vs_dvr_record_start(NULL);
        break;
    case DVR_SUB_LIST:
        show_sub(DVR_SUB_LIST_SEL);
        s_present.tab = s_tab;
        break;
    case DVR_SUB_LIST_ACT:
        show_sub(DVR_SUB_LIST);
        s_present.row_focus = s_focus;
        break;
    case DVR_SUB_SETTING:
        show_sub(DVR_SUB_MAIN);
        s_present.dock_focus = s_dock_focus;
        vs_dvr_record_start(NULL);
        break;
    case DVR_SUB_SET_EDIT:
        show_sub(DVR_SUB_SETTING);
        s_present.set_focus = s_set_focus;
        break;
    case DVR_SUB_POPUP:
        if (s_pop_src == DVR_POP_NO_SD) {
            show_sub((dvr_sub_e)s_no_sd_back);
        } else if (s_pop_src == DVR_POP_FORMAT || s_pop_src == DVR_POP_FACTORY_RST) {
            show_sub(DVR_SUB_SETTING);
            s_present.set_focus = s_set_focus;
        } else {
            show_sub(DVR_SUB_LIST);
            s_present.row_focus = (s_count > 0) ? s_focus : -1;
        }
        break;
    case DVR_SUB_PLAYBACK:
        vs_dvr_pb_stop();
        s_pb_paused = false;
        show_sub(DVR_SUB_LIST);
        list_fill();
        s_present.row_focus = (s_count > 0) ? s_focus : -1;
        break;
    case DVR_SUB_MAIN:
    default:
        return false;
    }
    return true;
}

static void service_changed(unsigned changes, void *context)
{
    (void)context;
    if (!s_open) {
        return;
    }
    if (changes & VS_DVR_CHANGED_STATUS) {
        const vs_dvr_status_t *status = &dvr_model_get()->status;
        present_set_version(status->version[0] ? status->version : "--");
        s_present.no_signal = s_preview_on && (!status->online || !status->running);
        if (s_sub != DVR_SUB_SET_EDIT && status->loop_min >= 1 &&
            status->loop_min <= LOOP_MIN_MAX) {
            s_loop = status->loop_min - 1;
            s_present.loop = s_loop;
        }
    }
    if (changes & VS_DVR_CHANGED_LIST) {
        list_received();
    }
    uint64_t now = vs_events_now_ms();
    if (s_delete_deadline != 0 && now >= s_delete_deadline) {
        s_delete_deadline = 0;
        if (s_sub == DVR_SUB_LIST) {
            s_list_wait = true;
            s_list_deadline = now + 3000;
            if (vs_dvr_get_list(s_mode * 2 + s_tab) != 0) {
                s_list_wait = false;
                s_list_deadline = 0;
                vs_dvr_clear_skip_jpeg();
            }
        }
    }
    if (s_list_wait && s_list_deadline != 0 && now >= s_list_deadline) {
        s_list_wait = false;
        s_list_deadline = 0;
        vs_dvr_clear_skip_jpeg();
        s_count = 0;
        list_fill();
        s_present.row_focus = -1;
    }
    uint64_t deadline = s_delete_deadline;
    if (s_list_wait && s_list_deadline && (!deadline || s_list_deadline < deadline)) {
        deadline = s_list_deadline;
    }
    if (deadline > now) {
        vs_events_schedule(VS_EVENT_DVR, (uint32_t)(deadline - now));
    }
    publish();
}

void dvr_viewmodel_action(dvr_action_e action)
{
    if (!s_open) {
        return;
    }
    switch (action) {
    case DVR_ACTION_UP:
        key_up();
        break;
    case DVR_ACTION_DOWN:
        key_down();
        break;
    case DVR_ACTION_SELECT:
        key_set();
        break;
    default:
        break;
    }
    publish();
}

void dvr_viewmodel_click(dvr_click_e area, int index)
{
    if (!s_open || index < 0 || (area == DVR_CLICK_DOCK && index > 3) ||
        (area == DVR_CLICK_CAM && index > 2) ||
        ((area == DVR_CLICK_ROW || area == DVR_CLICK_ROW_PLAY || area == DVR_CLICK_ROW_DEL) &&
         (index >= DVR_LIST_ROW_N || s_offset + index >= s_count)) ||
        (area == DVR_CLICK_SET_ROW && index >= DVR_SET_ROW_NUM) ||
        (area == DVR_CLICK_SET_LOOP && index >= LOOP_MIN_MAX) ||
        (area == DVR_CLICK_SET_FMT && index > 1)) {
        return;
    }
    if ((area == DVR_CLICK_ROW || area == DVR_CLICK_ROW_PLAY || area == DVR_CLICK_ROW_DEL) &&
        (index < 0 || index >= DVR_LIST_ROW_N || s_offset + index >= s_count))
        return;
    if ((area == DVR_CLICK_ROW || area == DVR_CLICK_ROW_PLAY || area == DVR_CLICK_ROW_DEL) &&
        index == DVR_LIST_ROW_N - 1) {
        ++s_offset;
        --index;
        list_fill();
    }
    switch (area) {
    case DVR_CLICK_DOCK:
        if (index >= 0 && index < 4) {
            s_dock_focus = index;
            s_present.dock_focus = index;
            if (s_sub == DVR_SUB_MAIN) {
                key_set();
            }
        }
        break;
    case DVR_CLICK_CAM:
        s_cam_focus = index;
        s_present.cam_focus = index;
        if (s_sub == DVR_SUB_CAM_SW) {
            key_set();
        }
        break;
    case DVR_CLICK_TAB_LEFT:
    case DVR_CLICK_TAB_RIGHT:
        s_tab = (area == DVR_CLICK_TAB_RIGHT) ? 1 : 0;
        s_present.tab = s_tab;
        if (s_sub == DVR_SUB_LIST_SEL) {
            key_set();
        } else if (s_sub == DVR_SUB_LIST || s_sub == DVR_SUB_LIST_ACT) {
            request_list(s_mode * 2 + s_tab);
        }
        break;
    case DVR_CLICK_ROW:
        s_focus = index;
        s_present.row_focus = index;
        if (s_sub == DVR_SUB_LIST) {
            key_set();
        }
        break;
    case DVR_CLICK_ROW_PLAY:
        s_focus = index;
        s_present.row_focus = index;
        do_play_file();
        break;
    case DVR_CLICK_ROW_DEL:
        s_focus = index;
        s_present.row_focus = index;
        popup_open(DVR_POP_FILE_DEL, 1);
        break;
    case DVR_CLICK_SET_ROW:
        s_set_focus = index;
        s_present.set_focus = index;
        key_set();
        break;
    case DVR_CLICK_SET_LOOP:
        s_set_focus = DVR_SET_ROW_LOOP;
        s_loop = index;
        s_present.set_focus = s_set_focus;
        s_present.loop = s_loop;
        show_sub(DVR_SUB_SET_EDIT);
        key_set();
        break;
    case DVR_CLICK_SET_FMT:
        s_set_focus = DVR_SET_ROW_FORMAT;
        s_fmt = index;
        s_present.set_focus = s_set_focus;
        s_present.format = s_fmt;
        show_sub(DVR_SUB_SET_EDIT);
        key_set();
        break;
    case DVR_CLICK_POPUP_OK:
        s_pop_focus = 0;
        s_present.popup_focus = 0;
        key_set();
        break;
    case DVR_CLICK_POPUP_CANCEL:
        s_pop_focus = 1;
        s_present.popup_focus = 1;
        key_set();
        break;
    case DVR_CLICK_PREVIEW:
        if (s_sub == DVR_SUB_PLAYBACK) {
            key_set();
        }
        break;
    default:
        break;
    }
    publish();
}

bool dvr_viewmodel_back(void)
{
    if (!s_open) {
        return false;
    }
    bool handled = key_back();
    publish();
    return handled;
}

void dvr_viewmodel_open(dvr_present_cb_t callback, void *context)
{
    if (s_open)
        return;
    s_callback = callback;
    s_context = context;
    s_open = true;
    memset(&s_present, 0, sizeof(s_present));
    if (dvr_model_subscribe(service_changed, NULL, &s_model_subscription) != 0) {
        s_open = false;
        s_callback = NULL;
        s_context = NULL;
        return;
    }
    s_sub = DVR_SUB_MAIN;
    s_dock_focus = 0;
    s_cam_focus = 0;
    s_tab = 0;
    s_mode = 0;
    s_offset = 0;
    s_focus = 0;
    s_count = 0;
    s_act = 0;
    s_set_focus = DVR_SET_ROW_VERSION;
    s_loop = 0;
    s_fmt = 0;
    s_pop_focus = 1;
    s_pop_src = DVR_POP_FILE_DEL;
    s_no_sd_back = DVR_SUB_MAIN;
    s_pb_paused = false;
    s_list_wait = false;
    s_list_deadline = 0;
    s_delete_deadline = 0;

    s_present.sub = DVR_SUB_MAIN;
    s_present.dock_focus = 0;
    s_present.cam_focus = 0;
    s_present.mode = 0;
    s_present.tab = 0;
    s_present.set_focus = DVR_SET_ROW_VERSION;
    s_present.loop = 0;
    s_present.format = 0;
    s_present.row_focus = -1;
    present_list_fill(NULL, 0);
    s_present.popup_focus = 1;

    s_sub = DVR_SUB_MAIN;
    s_preview_on = true;

    if (!vs_dvr_is_active()) {
        vs_dvr_init();
    }
    dvr_model_update(VS_DVR_CHANGED_STATUS);

    if (!configure_preview()) {
        s_preview_on = false;
        s_present.no_signal = true;
    }
    vs_dvr_start();
    vs_dvr_req_id();
    vs_dvr_set_preview_visible(s_preview_on ? 1 : 0);
    vs_dvr_req_status();

    publish();
}

void dvr_viewmodel_close(void)
{
    if (!s_open) {
        return;
    }
    s_open = false;
    (void)dvr_model_unsubscribe(s_model_subscription);
    s_model_subscription = 0;
    vs_dvr_pb_stop();
    vs_dvr_set_preview_visible(0);
    vs_dvr_stop();
    s_callback = NULL;
    s_context = NULL;
    s_preview_on = false;
    s_config_width = 0;
    s_config_height = 0;
    s_list_wait = false;
    s_list_deadline = 0;
    s_delete_deadline = 0;
}

void dvr_viewmodel_list_offset(int offset)
{
    if (!s_open) {
        return;
    }
    int maximum = s_count - (DVR_LIST_ROW_N - 1);
    if (maximum < 0)
        maximum = 0;
    if (offset < 0)
        offset = 0;
    if (offset > maximum)
        offset = maximum;
    if (offset == s_offset)
        return;
    s_offset = offset;
    s_focus = 0;
    if (s_sub == DVR_SUB_LIST_ACT)
        show_sub(DVR_SUB_LIST);
    list_fill();
    s_present.row_focus = -1;
    publish();
}
