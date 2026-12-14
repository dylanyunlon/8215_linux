#include "ui_layout_home.h"

#include "ui_layout_page.h"

#define HOME_LAYOUT_PAGE "home"

static ui_layout_page_t s_home_page;

static lv_obj_t *home_module_open(void)
{
    return ui_layout_page_create(&s_home_page, HOME_LAYOUT_PAGE);
}

static void home_module_close(void)
{
    ui_layout_page_close(&s_home_page);
}

const ui_layout_page_module_t ui_layout_home_module = {HOME_LAYOUT_PAGE, home_module_open,
                                                       home_module_close};
