#include "ui_layout_module.h"

#include "ui_layout_home.h"
#include "ui_layout_launcher.h"
#include "ui_layout_setting.h"
#include "ui_layout_radio.h"
#include "ui_layout_dvr.h"
#include "ui_layout_music.h"
#include "ui_layout_bt_music.h"

#include <stddef.h>
#include <string.h>

static const ui_layout_page_module_t *const s_modules[] = {
    &ui_layout_home_module,    &ui_layout_launcher_module, &ui_layout_setting_module,
    &ui_layout_radio_module,   &ui_layout_dvr_module,      &ui_layout_music_module,
    &ui_layout_bt_music_module};

static int s_initialized;

const ui_layout_page_module_t *ui_layout_page_module_find(const char *name)
{
    size_t i;

    if (name == NULL || name[0] == '\0') {
        return NULL;
    }
    for (i = 0u; i < sizeof(s_modules) / sizeof(s_modules[0]); i++) {
        if (s_modules[i]->name != NULL && strcmp(s_modules[i]->name, name) == 0) {
            return s_modules[i];
        }
    }
    return NULL;
}

int ui_layout_page_modules_init(void)
{
    if (s_initialized != 0) {
        return 0;
    }
    s_initialized = 1;
    return 0;
}

void ui_layout_page_modules_deinit(void)
{
    size_t i;

    if (s_initialized == 0) {
        return;
    }
    for (i = sizeof(s_modules) / sizeof(s_modules[0]); i > 0u; i--) {
        if (s_modules[i - 1u]->close != NULL) {
            s_modules[i - 1u]->close();
        }
    }
    s_initialized = 0;
}

lv_obj_t *ui_layout_page_module_open(const char *name)
{
    const ui_layout_page_module_t *module = ui_layout_page_module_find(name);

    if (module == NULL || module->open == NULL) {
        return NULL;
    }
    return module->open();
}
