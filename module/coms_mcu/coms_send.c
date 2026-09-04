/**
 * @brief coms_send.c -- MCU 下发命令组帧（协议对齐 hcn_uart_send_cmd）
 * 每条命令 = 组 payload + coms_send_frame()。无缺失模块依赖，直移参考逻辑。
 */
#include "coms_core.h"
#include "coms_mcu.h"
#include <string.h>

#if MW_MCU_COM_ENABLE

int coms_send_heartbeat(void) {
    uint8_t d[1] = {0x00};
    return coms_send_frame(COMS_CMD_SHAKE_HANDS, 1, d);
}

int coms_send_req_version(void) {
    uint8_t d[1] = {0x00};
    return coms_send_frame(COMS_CMD_REQ_VER, 1, d);
}

int coms_send_checkself(uint8_t state) {
    uint8_t d[1] = {state};
    return coms_send_frame(COMS_CMD_CHECKSELF, 1, d);
}

int coms_send_shutdown(void) {
    uint8_t d[1] = {0x00};
    return coms_send_frame(COMS_CMD_SHUTDOWN, 1, d);
}

int coms_send_ctrl_system_mode(uint8_t abs_mode, uint8_t tcs_mode,
                               uint8_t trip_type) {
    uint8_t d[3] = {abs_mode, tcs_mode, trip_type};
    return coms_send_frame(COMS_CMD_CTRL_SYSTEM_MODE, 3, d);
}

int coms_send_set_time(uint16_t year, uint8_t mon, uint8_t day,
                       uint8_t hour, uint8_t min, uint8_t sec) {
    uint8_t d[7] = {(uint8_t)(year / 100), (uint8_t)(year % 100),
                    mon, day, hour, min, sec};
    return coms_send_frame(COMS_CMD_SET_TIME, sizeof(d), d);
}

int coms_send_set_odo(uint32_t odo) {
    uint8_t d[4] = {(uint8_t)(odo >> 24), (uint8_t)(odo >> 16),
                    (uint8_t)(odo >> 8), (uint8_t)(odo & 0xff)};
    return coms_send_frame(COMS_CMD_SET_ODO, sizeof(d), d);
}

int coms_send_request_odo(void) {
    uint8_t d[1] = {0x00};
    return coms_send_frame(COMS_CMD_REQ_ODO, 1, d);
}

int coms_send_set_trip_a(uint32_t trip_a) {
    uint8_t d[4] = {(uint8_t)(trip_a >> 24), (uint8_t)(trip_a >> 16),
                    (uint8_t)(trip_a >> 8), (uint8_t)(trip_a & 0xff)};
    return coms_send_frame(COMS_CMD_SET_TRIP_A, sizeof(d), d);
}

int coms_send_set_trip_b(uint32_t trip_b) {
    uint8_t d[4] = {(uint8_t)(trip_b >> 24), (uint8_t)(trip_b >> 16),
                    (uint8_t)(trip_b >> 8), (uint8_t)(trip_b & 0xff)};
    return coms_send_frame(COMS_CMD_SET_TRIP_B, sizeof(d), d);
}

int coms_send_request_trip(uint8_t type) {
    uint8_t d[1] = {type};
    return coms_send_frame(COMS_CMD_REQ_TRIP, 1, d);
}

int coms_send_clear_mileage(uint8_t type) {
    if (type > 2) return -1;
    uint8_t d[1] = {type};
    return coms_send_frame(COMS_CMD_CLR_SUB_MILEAGE, 1, d);
}

int coms_send_clear_eeprom(void) {
    uint8_t d[1] = {0x00};
    return coms_send_frame(COMS_CMD_CLR_EEPROM, 1, d);
}

/* ---- 占位下发命令(待恒晨协议校对, 对齐 hcn_uart_send_cmd 参考逻辑) ---- */
int coms_send_set_gear(uint8_t gear) {
    uint8_t d[1] = {gear};
    return coms_send_frame(COMS_CMD_SET_GEAR, 1, d);
}

int coms_send_set_drive_mode(uint8_t mode) {
    uint8_t d[1] = {mode};
    return coms_send_frame(COMS_CMD_SET_DRIVE_MODE, 1, d);
}

int coms_send_light_ctrl(uint8_t light_id, uint8_t on_off) {
    uint8_t d[2] = {light_id, on_off ? 1 : 0};
    return coms_send_frame(COMS_CMD_LIGHT_CTRL, 2, d);
}

int coms_send_find_vehicle(void) {
    uint8_t d[1] = {0x01};
    return coms_send_frame(COMS_CMD_FIND_VEHICLE, 1, d);
}

int coms_send_password_result(uint8_t ok) {
    uint8_t d[1] = {ok ? 1 : 0};
    return coms_send_frame(COMS_CMD_PASSWORD_RESULT, 1, d);
}

#endif /* MW_MCU_COM_ENABLE */