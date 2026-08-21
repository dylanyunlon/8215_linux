#include <stdio.h>
#include <stdbool.h>
#include "vehicle_services.h"
#include <mw/vehicle_param.h>
#include <mw/mw_init.h>

static vs_change_cb_t s_ui_cb = NULL;

/* 中间件引导标志：防止 mw_init 被重复拉起（保持 vs_init 幂等） */
static bool s_mw_inited = false;

/* 中间件契约：本回调在 vehicle_set_data 调用者线程上下文（如 CAN 接收线程）
   执行，须快速返回。此处只做转发，不做 UI 操作/阻塞。 */
static void on_vehicle_change(veh_data_e id, int32_t value) {
    if (s_ui_cb) {
        s_ui_cb((int)id, value);
    }
}

int vs_init(void) {
    if (!s_mw_inited) {
        if (mw_init() != 0) {
            return -1;
        }
        s_mw_inited = true;
    }
    vehicle_param_set_change_cb(on_vehicle_change);
    printf("vehicle services init success!\n");
    return 0;
}

void vs_deinit(void) {
    vehicle_param_set_change_cb(NULL);
    s_ui_cb = NULL;
}

void vs_set_change_cb(vs_change_cb_t cb) {
    s_ui_cb = cb;
}

int32_t vs_get(int id) {
    return vehicle_get_data((veh_data_e)id);
}

void vs_set(int id, int32_t value) {
    vehicle_set_data((veh_data_e)id, value);
}
