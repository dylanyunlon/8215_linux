#include "../settings/vs_settings_internal.h"
#include "../vehicle_services.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>

static bool s_ready;
static int s_read_result;
static int s_write_result;
static int s_write_calls;
static int32_t s_value;

bool vs_usr_param_ready(void)
{
    return s_ready;
}

int vs_backend_setting_read(vs_setting_e key, int32_t *out)
{
    (void)key;
    *out = s_value;
    return s_read_result;
}

int vs_backend_setting_write(vs_setting_e key, int32_t value)
{
    (void)key;
    s_value = value;
    ++s_write_calls;
    return s_write_result;
}

static int s_events;
static int32_t s_notified_value;
static vs_setting_subscription_t s_self;
static vs_setting_subscription_t s_new;

static void observed(vs_setting_e key, int32_t value, void *context)
{
    (void)context;
    assert(key == VS_SETTING_UNIT);
    ++s_events;
    s_notified_value = value;
}

static void replace_observer(vs_setting_e key, int32_t value, void *context)
{
    (void)key;
    (void)value;
    (void)context;
    ++s_events;
    assert(vs_setting_dispatch() == VS_SETTING_ERR_BUSY);
    assert(vs_setting_unsubscribe(s_self) == 0);
    assert(vs_setting_subscribe(VS_SETTING_UNIT, observed, NULL, &s_new) == 0);
}

static void verify_events(void)
{
    vs_setting_subscription_t handle = 999;
    vs_setting_subscription_t capacity[8];
    s_write_result = VS_SETTING_OK;
    assert(vs_setting_subscribe(VS_SETTING_COUNT, NULL, NULL, &handle) == VS_SETTING_ERR_ARGUMENT);
    assert(handle == 999);
    assert(vs_setting_write(VS_SETTING_UNIT, 1) == 0);
    assert(vs_setting_subscribe(VS_SETTING_UNIT, observed, NULL, &handle) == 0);
    assert(vs_setting_dispatch() == 0);
    assert(vs_setting_write(VS_SETTING_UNIT, 0) == 0);
    assert(vs_setting_write(VS_SETTING_UNIT, 1) == 0);
    assert(vs_setting_dispatch() == 1 && s_events == 1 && s_notified_value == 1);
    s_write_result = VS_SETTING_ERR_BACKEND;
    assert(vs_setting_write(VS_SETTING_UNIT, 0) == VS_SETTING_ERR_BACKEND);
    assert(vs_setting_dispatch() == 0);
    s_write_result = VS_SETTING_OK;
    assert(vs_setting_unsubscribe(handle) == 0);
    assert(vs_setting_unsubscribe(handle) == VS_SETTING_ERR_NOT_FOUND);
    assert(vs_setting_subscribe(VS_SETTING_UNIT, replace_observer, NULL, &s_self) == 0);
    assert(vs_setting_write(VS_SETTING_UNIT, 0) == 0);
    assert(vs_setting_dispatch() == 1 && s_events == 2);
    assert(vs_setting_write(VS_SETTING_UNIT, 1) == 0);
    assert(vs_setting_dispatch() == 1 && s_events == 3);
    assert(vs_setting_unsubscribe(s_new) == 0);
    for (int index = 0; index < 8; ++index) {
        assert(vs_setting_subscribe(VS_SETTING_UNIT, observed, NULL, &capacity[index]) == 0);
    }
    handle = 999;
    assert(vs_setting_subscribe(VS_SETTING_UNIT, observed, NULL, &handle) ==
           VS_SETTING_ERR_CAPACITY);
    assert(handle == 999);
    vs_settings_events_reset();
    assert(vs_setting_unsubscribe(capacity[0]) == VS_SETTING_ERR_NOT_FOUND);
    assert(vs_setting_dispatch() == 0);
}

int main(void)
{
    int32_t output = 123;

    assert(vs_setting_read(VS_SETTING_LANGUAGE, &output) == VS_SETTING_ERR_NOT_READY);
    assert(output == 123);
    assert(vs_setting_write(VS_SETTING_LANGUAGE, 0) == VS_SETTING_ERR_NOT_READY);
    assert(s_write_calls == 0);
    s_ready = true;
    assert(vs_setting_read(VS_SETTING_COUNT, &output) == VS_SETTING_ERR_ARGUMENT);
    assert(vs_setting_read(VS_SETTING_LANGUAGE, NULL) == VS_SETTING_ERR_ARGUMENT);
    assert(vs_setting_write((vs_setting_e)-1, 0) == VS_SETTING_ERR_ARGUMENT);
    assert(vs_setting_write(VS_SETTING_UNIT, 256) == VS_SETTING_ERR_ARGUMENT);
    assert(vs_setting_write(VS_SETTING_THEME, -1) == VS_SETTING_ERR_ARGUMENT);
    assert(vs_setting_write(VS_SETTING_THEME, 3) == VS_SETTING_ERR_ARGUMENT);
    assert(vs_setting_write(VS_SETTING_BRIGHTNESS, 6) == VS_SETTING_ERR_ARGUMENT);
    assert(s_write_calls == 0);
    assert(vs_setting_write(VS_SETTING_THEME, 2) == VS_SETTING_OK);
    assert(vs_setting_read(VS_SETTING_THEME, &output) == VS_SETTING_OK && output == 2);
    s_read_result = VS_SETTING_ERR_BACKEND;
    output = 123;
    assert(vs_setting_read(VS_SETTING_THEME, &output) == VS_SETTING_ERR_BACKEND);
    assert(output == 123);
    s_read_result = VS_SETTING_OK;
    s_value = 99;
    assert(vs_setting_read(VS_SETTING_LANGUAGE, &output) == VS_SETTING_ERR_BACKEND);
    assert(output == 123);
    s_write_result = VS_SETTING_ERR_BACKEND;
    assert(vs_setting_write(VS_SETTING_UNIT, 1) == VS_SETTING_ERR_BACKEND);
    verify_events();
    puts("VS settings contract: PASS");
    return 0;
}
