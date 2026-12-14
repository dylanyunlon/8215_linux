#include "link_page_key.h"
#include "window_manager.h"
#include "ui_objects.h"
#include "link_logic.h"
#include <projection/vs_projection.h>
#include "ui_feature_config.h"

void phone_manager_click(const click_e click)
{
    switch (click) {
    case CLICK_SHORT_BACK:
#if UI_CARLINK_EC_ENABLE
        vs_mirror_video_set(false);
#endif
        window_manager_set_target(WINDOW_MAIN);
        break;
    case CLICK_SHORT_UP:
        break;
    case CLICK_LONG_SET:
        break;

    default:
        break;
    }
}
