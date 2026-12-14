#include "radio_viewmodel.h"
#include <audio/vs_audio.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

/** 先派生再通知 View；跨频段重置收藏替换槽位。 */
static void update(radio_viewmodel_t *vm, bool notify)
{
    vm->minimum = vm->model->range_valid ? vm->model->range.minimum : 0;
    vm->maximum = vm->model->range_valid ? vm->model->range.maximum : 0;
    vm->step = vm->model->range_valid ? vm->model->range.step : 0;
    if (vm->band != vm->model->info.band) {
        vm->band = vm->model->info.band;
        vm->save_slot = 0;
    }
    vm->selected = -1;
    for (int index = 0; index < vm->model->count; ++index) {
        if (vm->model->presets[index] > 0 && vm->model->presets[index] == vm->model->info.freq) {
            vm->selected = index;
            break;
        }
    }
    if (notify && vm->started && vm->changed != NULL)
        vm->changed(vm->context);
}

/** Model 通知和命令在同一消费线程串行执行。 */
static void model_changed(unsigned changes, void *context)
{
    (void)changes;
    update(context, true);
}

/** 命令后回读实际状态，弥补预置写入等同步接口缺少通知。 */
static int completed(int result)
{
    (void)radio_model_read(RADIO_MODEL_CHANGED_RADIO);
    return result;
}

void radio_viewmodel_init(radio_viewmodel_t *vm)
{
    memset(vm, 0, sizeof(*vm));
    vm->model = radio_model_get();
    vm->band = -1;
    vm->selected = -1;
}

int radio_viewmodel_start(radio_viewmodel_t *vm, radio_viewmodel_changed_cb_t changed,
                          void *context)
{
    if (vm->started)
        return -EALREADY;
    int result = radio_model_subscribe(model_changed, vm, &vm->subscription);
    if (result != 0)
        return result;
    result = vs_media_select(VS_MEDIA_RADIO);
    if (result != 0) {
        (void)radio_model_unsubscribe(vm->subscription);
        vm->subscription = 0;
        return result;
    }
    vm->changed = changed;
    vm->context = context;
    (void)radio_model_read(RADIO_MODEL_CHANGED_SOURCE);
    update(vm, false);
    vm->started = true;
    return 0;
}

void radio_viewmodel_stop(radio_viewmodel_t *vm)
{
    vm->started = false;
    if (vm->subscription != 0)
        (void)radio_model_unsubscribe(vm->subscription);
    vm->subscription = 0;
    vm->changed = NULL;
    vm->context = NULL;
}

void radio_viewmodel_format_frequency(int frequency, char *buffer, size_t size)
{
    if (frequency > 60000)
        snprintf(buffer, size, "%d.%02d", frequency / 1000, frequency % 1000 / 10);
    else if (frequency > 0)
        snprintf(buffer, size, "%d", frequency);
    else
        snprintf(buffer, size, "--");
}

int radio_viewmodel_frequency(const radio_viewmodel_t *vm, int position)
{
    if (!vm->model->range_valid || vm->step <= 0)
        return 0;
    int limit = (vm->maximum - vm->minimum) / vm->step;
    if (position < 0)
        position = 0;
    if (position > limit)
        position = limit;
    return vm->minimum + position * vm->step;
}

int radio_viewmodel_begin_tune(radio_viewmodel_t *vm)
{
    if (!vm->started)
        return -EINVAL;
    return vs_radio_is_scanning() ? completed(vs_radio_scan_stop()) : 0;
}

int radio_viewmodel_tune(radio_viewmodel_t *vm, int frequency)
{
    if (!vm->started || !vm->model->range_valid || frequency < vm->minimum || frequency > vm->maximum)
        return -EINVAL;
    int result = radio_viewmodel_begin_tune(vm);
    if (result != 0)
        return result;
    vs_radio_set_uiband_freq(vm->band, -1, frequency);
    return completed(0);
}

int radio_viewmodel_step(radio_viewmodel_t *vm, bool up)
{
    int result = radio_viewmodel_begin_tune(vm);
    if (result != 0)
        return result;
    return completed(up ? vs_radio_step_up() : vs_radio_step_down());
}

int radio_viewmodel_scan(radio_viewmodel_t *vm, int type)
{
    if (!vm->started || (type != VS_RADIO_SCAN_AS && type != VS_RADIO_SCAN_UP &&
                         type != VS_RADIO_SCAN_DOWN))
        return -EINVAL;
    if (vs_radio_is_scanning())
        return completed(vs_radio_scan_stop());
    return completed(type == VS_RADIO_SCAN_AS ? vs_radio_scan_as(RADIO_MODEL_PRESETS)
                                                  : vs_radio_scan(type));
}

int radio_viewmodel_select(radio_viewmodel_t *vm, int slot)
{
    if (!vm->started || slot < 0 || slot >= RADIO_MODEL_PRESETS)
        return -EINVAL;
    vm->save_slot = slot;
    if (vm->model->presets[slot] > 0)
        vs_radio_set_uiband_freq(vm->band, slot, vm->model->presets[slot]);
    return completed(0);
}

int radio_viewmodel_save(radio_viewmodel_t *vm, int slot)
{
    int candidate[RADIO_MODEL_PRESETS];
    if (!vm->started || slot < 0 || slot >= RADIO_MODEL_PRESETS ||
        vm->model->info.freq < vm->minimum || vm->model->info.freq > vm->maximum)
        return -EINVAL;
    memcpy(candidate, vm->model->presets, sizeof(candidate));
    candidate[slot] = vm->model->info.freq;
    int result = vs_radio_set_preset(vm->band, candidate, RADIO_MODEL_PRESETS);
    if (result == 0)
        vm->save_slot = slot;
    return completed(result);
}

int radio_viewmodel_favorite(radio_viewmodel_t *vm)
{
    int slot = vm->selected >= 0 ? vm->selected : vm->save_slot;
    if (vm->selected < 0) {
        for (int index = 0; index < RADIO_MODEL_PRESETS; ++index) {
            if (vm->model->presets[index] == 0) {
                slot = index;
                break;
            }
        }
    }
    return radio_viewmodel_save(vm, slot);
}

int radio_viewmodel_toggle_mute(radio_viewmodel_t *vm)
{
    if (!vm->started)
        return -EINVAL;
    bool previous = vm->model->info.mute;
    int result = vs_audio_set_mute(!previous);
    if (result == 0) {
        result = vs_radio_set_mute(!previous);
        if (result != 0)
            (void)vs_audio_set_mute(previous);
    }
    return completed(result);
}
