#include "settings_viewmodel.h"
#include "vehicle_services.h"
#include <audio/vs_audio.h>
#include <settings/vs_settings.h>
#include <errno.h>
#include <stddef.h>

/** 先复制 Model 再通知 View，渲染时无需再次读取服务。 */
static void model_changed(unsigned changes, void *context)
{
    settings_viewmodel_t *vm = context;
    vm->snapshot = *settings_model_get();
    vm->changed(changes, vm->context);
}

int settings_viewmodel_start(settings_viewmodel_t *vm,
                             void (*callback)(unsigned changes, void *context), void *context)
{
    if (vm == NULL || callback == NULL) {
        return -EINVAL;
    }
    if (vm->subscription != 0) {
        return -EALREADY;
    }
    int result = settings_model_subscribe(model_changed, vm, &vm->subscription);
    if (result != 0) {
        return result;
    }
    vm->changed = callback;
    vm->context = context;
    vm->snapshot = *settings_model_get();
    return 0;
}

void settings_viewmodel_stop(settings_viewmodel_t *vm)
{
    if (vm != NULL && vm->subscription != 0) {
        (void)settings_model_unsubscribe(vm->subscription);
        vm->subscription = 0;
        vm->changed = NULL;
        vm->context = NULL;
    }
}

int settings_viewmodel_set_language(settings_viewmodel_t *vm, int language)
{
    if (vm == NULL || vm->subscription == 0 || language < 0 || language > 1) {
        return -EINVAL;
    }
    return vs_setting_write(VS_SETTING_LANGUAGE, language);
}

int settings_viewmodel_set_theme(settings_viewmodel_t *vm, int theme)
{
    if (vm == NULL || vm->subscription == 0 || theme < 0 || theme > 2) {
        return -EINVAL;
    }
    return vs_setting_write(VS_SETTING_THEME, theme);
}

int settings_viewmodel_set_category_volume(settings_viewmodel_t *vm,
                                         vs_audio_volume_type_t type, int percent)
{
    if (vm == NULL || vm->subscription == 0 || percent < 0 || percent > 100) {
        return -EINVAL;
    }
    return vs_audio_set_category_volume(type, percent);
}

int settings_viewmodel_set_volume(settings_viewmodel_t *vm, int percent)
{
    if (vm == NULL || vm->subscription == 0 || percent < 0 || percent > 100) {
        return -EINVAL;
    }
    return vs_audio_set_volume(percent);
}

int settings_viewmodel_set_brightness(settings_viewmodel_t *vm, int percent)
{
    if (vm == NULL || vm->subscription == 0 || percent < 0 || percent > 100) {
        return -EINVAL;
    }
    return vs_brightness_set_percent(percent);
}

int settings_viewmodel_toggle_automatic(settings_viewmodel_t *vm)
{
    if (vm == NULL || vm->subscription == 0) {
        return -EINVAL;
    }
    if (!(vm->snapshot.valid & SETTINGS_MODEL_AUTOMATIC)) {
        return -ENODATA;
    }
    return vs_brightness_set_auto(!vm->snapshot.automatic);
}
