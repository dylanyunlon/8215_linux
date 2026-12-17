/**
 * @brief 云通达协议业务命令组帧，执行结果及查询响应异步经事件回调通知。
 */
#include "coms_core.h"
#include "coms_mcu.h"

#if MW_MCU_COM_ENABLE
int coms_send_request_can_status(void) {
    return coms_send_frame(COMS_CMD_REQ_CAN_STATUS, 0, NULL);
}
int coms_send_eeprom_read(coms_mcu_eeprom_key_t key) {
    if ((int)key < 1 || (int)key > 4) return -1;
    uint8_t payload[] = {COMS_EEPROM_READ, (uint8_t)key, 0};
    return coms_send_frame(COMS_CMD_EEPROM_CONFIG, sizeof(payload), payload);
}

int coms_send_eeprom_write(coms_mcu_eeprom_key_t key, uint16_t value) {
    if ((int)key < 1 || (int)key > 4 ||
        !coms_eeprom_value_valid((uint8_t)key, value)) return -1;
    int len = coms_eeprom_value_length((uint8_t)key);
    uint8_t payload[5] = {COMS_EEPROM_WRITE, (uint8_t)key, (uint8_t)len};
    if (len == 2) {
        payload[3] = (uint8_t)(value >> 8);
        payload[4] = (uint8_t)value;
    } else {
        payload[3] = (uint8_t)value;
    }
    return coms_send_frame(COMS_CMD_EEPROM_CONFIG, (uint16_t)(3 + len), payload);
}
int coms_send_power_control(uint8_t power_on) {
    if (power_on > 1) return -1;
    return coms_send_frame(COMS_CMD_SHUTDOWN, 1, &power_on);
}

int coms_send_security_control(coms_mcu_security_operation_t operation) {
    if (operation < COMS_SECURITY_ARM || operation > COMS_SECURITY_FIND_STOP) return -1;
    uint8_t data[] = {(uint8_t)operation, 0};
    return coms_send_frame(COMS_CMD_SECURITY_CTRL, sizeof(data), data);
}

int coms_send_vehicle_control(uint8_t total_gear, coms_mcu_drive_mode_t drive_mode,
                              uint8_t target_gear, uint8_t headlight_on) {
    if (total_gear < 1 || total_gear > 15 || drive_mode < COMS_DRIVE_MODE_ECO ||
        drive_mode > COMS_DRIVE_MODE_NORMAL || headlight_on > 1) return -1;
    uint8_t data[] = {total_gear, (uint8_t)drive_mode, target_gear, headlight_on};
    return coms_send_frame(COMS_CMD_VEHICLE_CTRL, sizeof(data), data);
}

int coms_send_query_module_info(coms_mcu_query_type_t query_type) {
    if ((int)query_type < COMS_QUERY_MODULE_VERSION || (int)query_type > COMS_QUERY_IMEI) return -1;
    uint8_t data = (uint8_t)query_type;
    return coms_send_frame(COMS_CMD_REQ_VER, 1, &data);
}

static void put_u24(uint8_t* out, uint32_t value) {
    out[0] = (uint8_t)(value >> 16);
    out[1] = (uint8_t)(value >> 8);
    out[2] = (uint8_t)value;
}

static void put_u16(uint8_t* out, uint16_t value) {
    out[0] = (uint8_t)(value >> 8);
    out[1] = (uint8_t)value;
}

static void put_u32(uint8_t* out, uint32_t value) {
    out[0] = (uint8_t)(value >> 24);
    out[1] = (uint8_t)(value >> 16);
    out[2] = (uint8_t)(value >> 8);
    out[3] = (uint8_t)value;
}

int coms_send_instrument_human_power(uint16_t human_power_w) {
    uint8_t payload[] = {0x33, 0x00, 1, 0x01, 2, 0, 0};
    put_u16(payload + 5, human_power_w);
    return coms_send_frame(COMS_CMD_CAN_DATA_WRITE, sizeof(payload), payload);
}

int coms_send_instrument_time(uint32_t total_ride_minutes, uint8_t max_shutdown_minutes) {
    uint8_t payload[] = {
        0x33, 0x01, 2,
        0x01, 4, 0, 0, 0, 0,
        0x02, 1, max_shutdown_minutes,
    };
    put_u32(payload + 5, total_ride_minutes);
    return coms_send_frame(COMS_CMD_CAN_DATA_WRITE, sizeof(payload), payload);
}

int coms_send_instrument_mileage_speed(uint32_t total_mileage_km,
                                      uint32_t trip_mileage_deci_km,
                                      uint16_t max_speed_deci_kmh) {
    if (total_mileage_km > 0xFFFFFFu || trip_mileage_deci_km > 0xFFFFFFu) return -1;
    uint8_t payload[] = {
        0x33, 0x02, 3,
        0x01, 3, 0, 0, 0,
        0x02, 3, 0, 0, 0,
        0x03, 2, 0, 0,
    };
    put_u24(payload + 5, total_mileage_km);
    put_u24(payload + 10, trip_mileage_deci_km);
    put_u16(payload + 15, max_speed_deci_kmh);
    return coms_send_frame(COMS_CMD_CAN_DATA_WRITE, sizeof(payload), payload);
}

int coms_send_instrument_speed_maintenance(uint16_t average_speed_deci_kmh,
                                          uint32_t maintenance_mileage_deci_km) {
    if (maintenance_mileage_deci_km > 0xFFFFu) return -1;
    uint8_t payload[] = {
        0x33, 0x03, 2,
        0x01, 2, 0, 0,
        0x02, 3, 0, 0, 0,
    };
    put_u16(payload + 5, average_speed_deci_kmh);
    put_u24(payload + 9, maintenance_mileage_deci_km);
    return coms_send_frame(COMS_CMD_CAN_DATA_WRITE, sizeof(payload), payload);
}
#endif
