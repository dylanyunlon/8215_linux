/**
 * @file coms_parse.c
 * @brief 新协议接收分发：链路应答、业务状态入库及通用执行结果回调。
 */
#include "coms_core.h"
#include "coms_mcu.h"
#include "osal.h"
#include "mw_log.h"
#include "mw_lock.h"
#include "uart_key.h"
#include "vehicle_param.h"
#include <string.h>

#if MW_MCU_COM_ENABLE

#define COMS_ACK_PAYLOAD_LEN 5

#if MW_MCU_COM_TRANSPORT == 0
static int send_ack(uint16_t reply_id, const uint8_t* original, uint8_t result) {
    uint8_t payload[COMS_ACK_PAYLOAD_LEN];
    memcpy(payload, original + COMS_CMD_H_ADDR, 2);
    memcpy(payload + 2, original + COMS_SEQ_H_ADDR, 2);
    payload[4] = result;
    return coms_send_frame(reply_id, sizeof(payload), payload);
}
#endif

static osal_mutex_t g_cb_lock = OSAL_MUTEX_INIT;
static coms_mcu_event_cb_t s_event_cb = NULL;

int coms_mcu_set_event_cb(coms_mcu_event_cb_t cb) {
    MW_MUTEX_GUARD(&g_cb_lock);
    s_event_cb = cb;
    return 0;
}

static void dispatch_event(const coms_mcu_event_t* event) {
    coms_mcu_event_cb_t cb;
    { MW_MUTEX_GUARD(&g_cb_lock); cb = s_event_cb; }
    if (cb) cb(event);
}

static uint16_t read_u16(const uint8_t* p) {
    return (uint16_t)((uint16_t)p[0] << 8 | p[1]);
}

static uint16_t read_u16_le(const uint8_t* p) {
    return (uint16_t)((uint16_t)p[1] << 8 | p[0]);
}

static uint32_t read_u32(const uint8_t* p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
           (uint32_t)p[2] << 8 | p[3];
}

static int16_t read_s16(const uint8_t* p) {
    uint16_t value = read_u16(p);
    return (int16_t)(value < 0x8000u ? (int32_t)value : (int32_t)value - 65536);
}

static void set_u32_data(veh_data_e key, uint32_t value) {
    if (value > (uint32_t)INT32_MAX) {
        mw_log_error("[coms] vehicle key %u: uint32_t does not fit int32_t\n",
                     (unsigned)key);
        return;
    }
    vehicle_set_data(key, (int32_t)value);
}

static void set_battery_field(veh_data_e key, int32_t value,
                              veh_data_e valid_key, bool valid) {
    if (valid) vehicle_set_data(key, value);
    vehicle_set_data(valid_key, valid);
}

static void publish_battery(const uint8_t* p) {
    set_battery_field(VEH_TRAM_REMAIN_BATTARY, p[0], VEH_BATT_SOC_VALID, p[0] <= 100);
    set_battery_field(VEH_BATT_SOH_PERCENT, p[1], VEH_BATT_SOH_VALID, p[1] <= 100);
    set_battery_field(VEH_BATT_BUS_CURRENT_CENTI_A, read_s16(p + 2),
                      VEH_BATT_BUS_CURRENT_VALID, read_u16(p + 2) != 0x7FFF);
    uint16_t bus_voltage = read_u16(p + 4);
    set_battery_field(VEH_BATT_BUS_VOLTAGE_CENTI_V, bus_voltage,
                      VEH_BATT_BUS_VOLTAGE_VALID, bus_voltage != 0xFFFF);
    uint16_t device_voltage = read_u16(p + 6);
    set_battery_field(VEH_BATT_DEVICE_VOLTAGE_DECI_V, device_voltage,
                      VEH_BATT_DEVICE_VOLTAGE_VALID, device_voltage != 0xFFFF);
    int32_t raw_temp = p[8] < 128 ? p[8] : (int32_t)p[8] - 256;
    set_battery_field(VEH_TEMP_CONTROLLER, raw_temp - 40,
                      VEH_TEMP_CONTROLLER_VALID, p[8] != 0xFF);
}

typedef enum {
    FAST_U8 = 1,
    FAST_S8 = 2,
    FAST_U16 = 3,
    FAST_S16 = 4,
    FAST_U32 = 5,
    FAST_S32 = 6,
} fast_value_type_e;

typedef struct {
    uint16_t index;
    uint8_t signal_no;
    uint8_t type;
    veh_data_e key;
} fast_signal_t;

/* 按 (Index, SignalNo) 升序排列，供二分查找。 */
static const fast_signal_t fast_signals[] = {
    {0x3201, 0, FAST_U16, VEH_CAN_VEHICLE_SPEED_CENTI_KMH},
    {0x3201, 1, FAST_U16, VEH_CAN_ECU_BUS_CURRENT_CENTI_A},
    {0x3201, 2, FAST_U16, VEH_CAN_ECU_BUS_VOLTAGE_CENTI_V},
    {0x3201, 4, FAST_S16, VEH_CAN_MOTOR_TEMP_RAW},
    {0x3202, 0, FAST_U8,  VEH_CAN_WALK_ASSIST},
    {0x3202, 1, FAST_U8,  VEH_CAN_CRUISE},
    {0x3203, 0, FAST_U16, VEH_CAN_ECU_SPEED_LIMIT_CENTI_KMH},
    {0x3203, 1, FAST_U16, VEH_CAN_WHEEL_DIAMETER_RAW},
    {0x3203, 2, FAST_U16, VEH_CAN_TIRE_CIRCUMFERENCE_MM},
    {0x3204, 0, FAST_U8,  VEH_CAN_ECU_STATE},
    {0x3205, 0, FAST_U16, VEH_CAN_CALORIE_KCAL},
    {0x3206, 0, FAST_U8,  VEH_CAN_ECU_CURRENT_GEAR},
    {0x3206, 1, FAST_U8,  VEH_CAN_HEAD_LAMP},
    {0x3206, 2, FAST_U8,  VEH_CAN_TAIL_LAMP},
    {0x3206, 3, FAST_U8,  VEH_CAN_BRAKE_LAMP},
    {0x3208, 0, FAST_U16, VEH_CAN_MAN_POWER_W},
    {0x3209, 0, FAST_U8,  VEH_CAN_SHIFT_MOTOR_TOTAL_GEAR},
    {0x3209, 1, FAST_U8,  VEH_CAN_SHIFT_MOTOR_CURRENT_GEAR},
    {0x3209, 2, FAST_U8,  VEH_CAN_SHIFT_MOTOR_CALC_TYPE},
    {0x3209, 3, FAST_U8,  VEH_CAN_SHIFT_MOTOR_RECOMMENDED_GEAR},
    {0x320A, 0, FAST_U8,  VEH_CAN_MINUS_KEY},
    {0x320E, 0, FAST_U32, VEH_CAN_TOTAL_MILEAGE_CENTI_KM},
    {0x320E, 1, FAST_U32, VEH_CAN_TRIP_MILEAGE_CENTI_KM},
    {0x320F, 0, FAST_U8,  VEH_CAN_SPRINT_CONDITION},
    {0x320F, 1, FAST_U8,  VEH_CAN_SPRINT_ACTIVE},
    {0x3210, 0, FAST_U16, VEH_CAN_AVERAGE_SPEED_CENTI_KMH},
    {0x3210, 1, FAST_U16, VEH_CAN_MAXIMUM_SPEED_CENTI_KMH},
    {0x3210, 2, FAST_U32, VEH_CAN_RIDE_TIME_SECONDS},
    {0x3211, 0, FAST_U8,  VEH_CAN_ANTI_ROLL},
    {0x3212, 0, FAST_U16, VEH_CAN_DRIVE_SPEED_LIMIT_CENTI_KMH},
    {0x3212, 1, FAST_U16, VEH_CAN_THROTTLE_Q12},
    {0x3212, 2, FAST_U16, VEH_CAN_PEDAL_Q12},
    {0x3213, 0, FAST_U32, VEH_CAN_MAINTENANCE_MILEAGE_CENTI_KM},
    {0x3214, 0, FAST_U8,  VEH_CAN_DIRECT_DRIVE_LOCK},
    {0x3400, 0, FAST_U16, VEH_CAN_BATTERY_TOTAL_CAPACITY_MAH},
    {0x3400, 1, FAST_U16, VEH_CAN_BATTERY_REMAIN_CAPACITY_MAH},
    {0x3400, 3, FAST_U8,  VEH_CAN_BATTERY_ABSOLUTE_CAPACITY_PERCENT},
    {0x3401, 2, FAST_S16, VEH_CAN_BATTERY_TEMP_RAW},
    {0x3402, 0, FAST_U8,  VEH_CAN_BATTERY_HEATING},
    {0x3402, 1, FAST_U8,  VEH_CAN_BATTERY_CHARGING},
    {0x3402, 2, FAST_U8,  VEH_CAN_BATTERY_IN_USE},
    {0x3402, 3, FAST_U8,  VEH_CAN_BATTERY_CHARGING_FORBIDDEN},
    {0x3402, 4, FAST_U8,  VEH_CAN_BATTERY_DISCHARGE_FORBIDDEN},
    {0x3402, 5, FAST_U8,  VEH_CAN_BATTERY_CHARGER_ONLINE},
    {0x3402, 6, FAST_U8,  VEH_CAN_BATTERY_CHARGE_MOS_CLOSED},
    {0x3402, 7, FAST_U8,  VEH_CAN_BATTERY_DISCHARGE_MOS_CLOSED},
    {0x3402, 8, FAST_U8,  VEH_CAN_BATTERY_CHARGER_ONLINE_ENABLE},
    {0x3403, 0, FAST_U8,  VEH_CAN_BMS_SECOND_BCD},
    {0x3403, 1, FAST_U8,  VEH_CAN_BMS_MINUTE_BCD},
    {0x3403, 2, FAST_U8,  VEH_CAN_BMS_HOUR_BCD},
    {0x3403, 3, FAST_U8,  VEH_CAN_BMS_DAY_BCD},
    {0x3403, 4, FAST_U8,  VEH_CAN_BMS_MONTH_BCD},
    {0x3403, 5, FAST_U8,  VEH_CAN_BMS_YEAR_BCD},
    {0x3600, 0, FAST_U8,  VEH_CAN_TRANSMISSION_CURRENT_GEAR},
    {0x3600, 1, FAST_U8,  VEH_CAN_TRANSMISSION_TOTAL_GEAR},
    {0x3600, 2, FAST_U8,  VEH_CAN_TRANSMISSION_WORK_STATE},
    {0x3600, 3, FAST_U8,  VEH_CAN_TRANSMISSION_GEAR_MODE},
    {0x3700, 0, FAST_U8,  VEH_CAN_STEERING_LOCK},
    {0x3700, 1, FAST_U16, VEH_CAN_STEERING_LOCK_VOLTAGE_CENTI_V},
    {0x3700, 2, FAST_S16, VEH_CAN_STEERING_LOCK_CURRENT_CENTI_A},
    {0x371F, 0, FAST_U8,  VEH_CAN_MOTOR_LOCK},
    {0x3902, 0, FAST_U8,  VEH_CAN_IOT_CHARGE_STATE},
    {0x3902, 1, FAST_U8,  VEH_CAN_SCREEN_OFF},
    {0x3903, 0, FAST_U8,  VEH_CAN_APP_OPERATING},
    {0x3C01, 0, FAST_U16, VEH_CAN_BRAKING_DISTANCE_DECI_M},
    {0x3C01, 1, FAST_U16, VEH_CAN_BRAKING_TIME_DECI_S},
    {0x3C01, 2, FAST_U16, VEH_CAN_INITIAL_BRAKE_SPEED_DECI_KMH},
    {0x3C01, 3, FAST_U8,  VEH_CAN_HIGH_GRIP_TERRAIN},
    {0x3C01, 4, FAST_U8,  VEH_CAN_BRAKE_UPDATE_COUNT},
    {0x3E04, 0, FAST_U16, VEH_CAN_RATED_CHARGING_VOLTAGE_CENTI_V},
    {0x3E04, 1, FAST_U16, VEH_CAN_MAX_CHARGING_CURRENT_CENTI_A},
    {0x4600, 0, FAST_U8,  VEH_CAN_LEFT_TURN_LAMP},
    {0x4600, 1, FAST_U8,  VEH_CAN_RIGHT_TURN_LAMP},
    {0x4600, 2, FAST_U8,  VEH_CAN_DRL},
    {0x4600, 3, FAST_U8,  VEH_CAN_HORN_KEY},
    {0x4600, 4, FAST_U8,  VEH_CAN_LIGHT_EFFECT},
    {0x4600, 5, FAST_U8,  VEH_CAN_WHITE_LIGHT},
    {0x6304, 0, FAST_U8,  VEH_CAN_LIGHT_LEVEL},
    {0x6304, 1, FAST_U8,  VEH_CAN_CURRENT_SENSITIVITY},
    {0x6304, 2, FAST_U8,  VEH_CAN_BACKLIGHT_LEVEL},
    {0x6304, 3, FAST_U8,  VEH_CAN_BRIGHTNESS},
};

static const fast_signal_t* find_fast_signal(uint16_t index, uint8_t signal_no) {
    size_t lo = 0, hi = sizeof(fast_signals) / sizeof(fast_signals[0]);
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const fast_signal_t* signal = &fast_signals[mid];
        if (signal->index == index && signal->signal_no == signal_no) return signal;
        if (signal->index < index || (signal->index == index && signal->signal_no < signal_no))
            lo = mid + 1;
        else
            hi = mid;
    }
    return NULL;
}

static void publish_fast_record(const uint8_t* record) {
    uint16_t index = read_u16(record);
    const fast_signal_t* signal = find_fast_signal(index, record[2]);
    if (!signal) return;

    uint8_t type = record[3], len = record[4];
    if (type != signal->type) {
        mw_log_error("[coms] 0x0110 index=0x%04X signal=%u: ValueType=%u, expected %u\n",
                     (unsigned)index, (unsigned)record[2], (unsigned)type, (unsigned)signal->type);
        return;
    }
    /* ValueType 1/2: 1 字节，3/4: 2 字节，5/6: 4 字节。 */
    unsigned expected_len = 1u << ((type - 1u) / 2u);
    if (len != expected_len) {
        mw_log_error("[coms] 0x0110 index=0x%04X signal=%u: ValueLength=%u, expected %u\n",
                     (unsigned)index, (unsigned)record[2], (unsigned)len, expected_len);
        return;
    }

    const uint8_t* value = record + 5;
    switch (type) {
        case FAST_U8:  vehicle_set_data(signal->key, value[0]); break;
        case FAST_S8:  vehicle_set_data(signal->key, value[0] < 128 ? value[0] : (int32_t)value[0] - 256); break;
        case FAST_U16: vehicle_set_data(signal->key, read_u16(value)); break;
        case FAST_S16: vehicle_set_data(signal->key, read_s16(value)); break;
        case FAST_U32: set_u32_data(signal->key, read_u32(value)); break;
        case FAST_S32: {
            uint32_t raw = read_u32(value);
            int32_t signed_value = raw <= INT32_MAX ? (int32_t)raw : -1 - (int32_t)(UINT32_MAX - raw);
            vehicle_set_data(signal->key, signed_value);
            break;
        }
    }
}

static void publish_fast_vehicle_data(const uint8_t* p, uint16_t len) {
    enum { SCHEMA_V1 = 1, PAYLOAD_HEADER_LEN = 2, RECORD_HEADER_LEN = 5 };
    if (len < PAYLOAD_HEADER_LEN) goto invalid_layout;
    if (p[0] != SCHEMA_V1) {
        mw_log_error("[coms] 0x0110: unsupported SchemaVersion=%u\n", (unsigned)p[0]);
        return;
    }

    /* 先校验整个帧的记录边界，避免截断帧或 RecordCount 错误时部分入库。 */
    size_t offset = PAYLOAD_HEADER_LEN;
    for (unsigned i = 0; i < p[1]; i++) {
        if (len - offset < RECORD_HEADER_LEN) goto invalid_layout;
        size_t record_len = RECORD_HEADER_LEN + p[offset + 4];
        if (len - offset < record_len) goto invalid_layout;
        offset += record_len;
    }
    if (offset != len) goto invalid_layout;

    for (offset = PAYLOAD_HEADER_LEN; offset < len; offset += RECORD_HEADER_LEN + p[offset + 4])
        publish_fast_record(p + offset);
    return;

invalid_layout:
    mw_log_error("[coms] 0x0110: invalid RecordCount or truncated/trailing payload\n");
}

static void dispatch_vehicle_events(const uint8_t* p, uint16_t len) {
    enum {
        SCHEMA_V1 = 1, MAX_RECORD_COUNT = 4, PAYLOAD_HEADER_LEN = 2,
        RECORD_HEADER_LEN = 12, DATA_LENGTH_OFFSET = RECORD_HEADER_LEN - 1,
        RECORD_CAN_EVENT = 0x01, RECORD_COMMAND_RESULT = 0x02,
        SOURCE_CAN = 0x01, CHARGER_FAULT_INDEX = 0x1E00,
    };
    if (len < PAYLOAD_HEADER_LEN || p[0] != SCHEMA_V1 || p[1] > MAX_RECORD_COUNT)
        goto invalid_payload;

    /* 先验证所有记录边界，避免截断帧已经触发部分回调。 */
    const uint8_t* records[MAX_RECORD_COUNT];
    size_t offset = PAYLOAD_HEADER_LEN;
    for (unsigned i = 0; i < p[1]; i++) {
        if (len - offset < RECORD_HEADER_LEN) goto invalid_payload;
        size_t record_len = RECORD_HEADER_LEN + p[offset + DATA_LENGTH_OFFSET];
        if (len - offset < record_len) goto invalid_payload;
        records[i] = p + offset;
        offset += record_len;
    }
    if (offset != len) goto invalid_payload;

    for (unsigned i = 0; i < p[1]; i++) {
        const uint8_t* record = records[i];
        if (record[0] == RECORD_COMMAND_RESULT) {
            /* 这里可上报SoC命令的最终结果 */
            continue;
        }
        if (record[0] != RECORD_CAN_EVENT || record[2] != SOURCE_CAN) continue;
        /* 其他 CAN Index 暂不上报。 */
        if (read_u16(record + 3) != CHARGER_FAULT_INDEX) continue;

        uint8_t event_code = record[1];
        uint8_t severity = record[6];
        if (event_code != COMS_CHARGER_FAULT_RAISED && event_code != COMS_CHARGER_FAULT_RECOVERED)
            continue;
        if (record[5] > 2 || (severity > 2 && severity != 0xFF) ||
            read_u16(record + 7) != 0 || read_u16(record + 9) != 0 ||
            record[DATA_LENGTH_OFFSET] != 1) continue;

        const coms_mcu_event_t event = {
            .type = COMS_EVENT_CHARGER_FAULT,
            .data.charger_fault = {
                .fault_code = record[RECORD_HEADER_LEN],
                .event_code = event_code,
                .severity = severity,
            },
        };
        dispatch_event(&event);
    }
    return;

invalid_payload:
    mw_log_error("[coms] 0x0111: invalid event payload schema, count or length\n");
}

static int32_t rear_radar_alarm_level(uint16_t flags, unsigned level1_bit) {
    /* 每个方向的二级报警位紧邻一级报警位，且优先返回二级。 */
    if (flags & (1u << (level1_bit + 1u))) return 2;
    return (flags & (1u << level1_bit)) ? 1 : 0;
}

static void publish_rear_radar(const uint8_t* data) {
    uint16_t flags = read_u16_le(data);
    vehicle_set_data(VEH_RADAR_REAR_STATUS, data[3]);
    vehicle_set_data(VEH_RADAR_REAR_RIGHT_ALARM_LEVEL, rear_radar_alarm_level(flags, 0));
    vehicle_set_data(VEH_RADAR_REAR_CENTER_ALARM_LEVEL, rear_radar_alarm_level(flags, 2));
    vehicle_set_data(VEH_RADAR_REAR_LEFT_ALARM_LEVEL, rear_radar_alarm_level(flags, 4));
    vehicle_set_data(VEH_RADAR_REAR_CENTER_ALARM_TYPE, data[4]);
    vehicle_set_data(VEH_RADAR_REAR_RIGHT_ALARM_TYPE, data[5]);
    vehicle_set_data(VEH_RADAR_REAR_LEFT_ALARM_TYPE, data[6]);
}

static void publish_front_radar(const uint8_t* data) {
    uint16_t raw_speed = read_u16_le(data + 5);
    int32_t speed = raw_speed < 0x8000u ? (int32_t)raw_speed : (int32_t)raw_speed - 65536;
    int32_t angle = data[7] < 128 ? data[7] : (int32_t)data[7] - 256;

    vehicle_set_data(VEH_RADAR_FRONT_ALARM_FLAG, data[0]);
    vehicle_set_data(VEH_RADAR_FRONT_STATUS, data[2]);
    vehicle_set_data(VEH_RADAR_FRONT_TARGET_DISTANCE_DECI_M, read_u16_le(data + 3));
    vehicle_set_data(VEH_RADAR_FRONT_TARGET_SPEED_DECI_MPS, speed);
    vehicle_set_data(VEH_RADAR_FRONT_TARGET_ANGLE_DECI_DEG, angle);
}

static void publish_radar_data(const uint8_t* p, uint16_t len) {
    enum { SCHEMA_V1 = 1, REAR_RADAR = 0x01, FRONT_RADAR = 0x02, CAN_DATA_LEN = 8, PAYLOAD_LEN = 16 };
    /* Valid=0（未知、超时或不可用）时忽略整条记录。 */
    if (len != PAYLOAD_LEN || p[0] != SCHEMA_V1 || p[2] != 1 || p[7] != CAN_DATA_LEN) return;

    uint32_t can_id = read_u32(p + 3);
    const uint8_t* can_data = p + 8;
    if (p[1] == REAR_RADAR && can_id == 0x18F2ADA2u) {
        publish_rear_radar(can_data);
    } else if (p[1] == FRONT_RADAR && can_id == 0x18FD0D0Au) {
        publish_front_radar(can_data);
    }
}

void coms_parse_dispatch(const uint8_t* buf, uint16_t cmd, uint16_t datalen) {
    if (!buf || datalen > COMS_MAX_PAYLOAD) return;
#if MW_MCU_COM_TRANSPORT == 0
    if (cmd == COMS_CMD_SHAKE_HANDS || cmd == COMS_CMD_HEARTBEAT) {
        if (datalen != 0 || !(buf[COMS_FLAGS_ADDR] & COMS_FLAG_ACK_REQ)) return;
        if (cmd == COMS_CMD_SHAKE_HANDS) {
            if (send_ack(COMS_CMD_ACK_SHAKE_HANDS, buf, COMS_ACK_SUCCESS) != 0) {
                mw_log_warn("[coms] handshake reply enqueue failed\n");
                return;
            }
            coms_handshake_success();
        } else if (coms_mcu_get_handshake_state()) {
            if (send_ack(COMS_CMD_GENERAL_ACK, buf, COMS_ACK_SUCCESS) == 0)
                coms_heartbeat_success();
            else
                mw_log_warn("[coms] heartbeat reply enqueue failed\n");
        }
        return;
    }

    /* 已通过帧校验即视为接收成功，与业务命令是否已登记无关。 */
    if (cmd != COMS_CMD_GENERAL_ACK && (buf[COMS_FLAGS_ADDR] & COMS_FLAG_ACK_REQ)) {
        if (send_ack(COMS_CMD_GENERAL_ACK, buf, COMS_ACK_SUCCESS) != 0)
            mw_log_warn("[coms] general ack enqueue failed\n");
    }
#endif

    const uint8_t* p = buf + COMS_DATA_START;
    switch (cmd) {
        case COMS_CMD_BATTERY_INFO:
            if (datalen != 9) break;
            publish_battery(p);
            break;
        case COMS_CMD_NETWORK_INFO:
            if (datalen != 3 || p[0] > 5 || p[1] > 2) break;
            vehicle_set_data(VEH_NET_4G_SIGNAL_BARS, p[0]);
            vehicle_set_data(VEH_NET_REGISTRATION, p[1]);
            vehicle_set_data(VEH_NET_REGISTERED, (p[2] & 1) != 0);
            vehicle_set_data(VEH_NET_DATA_ONLINE, (p[2] & 2) != 0);
            vehicle_set_data(VEH_NET_SIM_VALID, (p[2] & 4) != 0);
            break;
        case COMS_CMD_NFC_EVENT:
            if (datalen != 5 || p[0] > 1) break;
            set_u32_data(VEH_NFC_UID, read_u32(p + 1));
            vehicle_set_data(VEH_NFC_UNLOCKED, p[0]);
            break;
        case COMS_CMD_GPS_INFO: {
            if (datalen != 11 || p[9] > 2) break;
            uint32_t lat = read_u32(p), lon = read_u32(p + 4);
            if (lat > 90000000u || lon > 180000000u) break;
            vehicle_set_data(VEH_GPS_LATITUDE_MICRODEGREES, (p[10] & 1) ? -(int32_t)lat : (int32_t)lat);
            vehicle_set_data(VEH_GPS_LONGITUDE_MICRODEGREES, (p[10] & 2) ? -(int32_t)lon : (int32_t)lon);
            vehicle_set_data(VEH_GPS_SATELLITE_COUNT, p[8]);
            vehicle_set_data(VEH_GPS_POSITION_QUALITY, p[9]);
            break;
        }
        case COMS_CMD_IMU_INFO:
            if (datalen != 14 || p[0] > 4 || p[1] > 1) break;
            vehicle_set_data(VEH_IMU_ACCEL_X_MG, read_s16(p + 2));
            vehicle_set_data(VEH_IMU_ACCEL_Y_MG, read_s16(p + 4));
            vehicle_set_data(VEH_IMU_ACCEL_Z_MG, read_s16(p + 6));
            vehicle_set_data(VEH_IMU_GYRO_X_MDPS, read_s16(p + 8));
            vehicle_set_data(VEH_IMU_GYRO_Y_MDPS, read_s16(p + 10));
            vehicle_set_data(VEH_IMU_GYRO_Z_MDPS, read_s16(p + 12));
            vehicle_set_data(VEH_IMU_STATE, p[0]);
            vehicle_set_data(VEH_IMU_DATA_VALID, p[1]);
            break;
        case COMS_CMD_TIME_STABLE:
            if (datalen != 2 || p[0] > 1 || p[1] > 4) break;
            set_u32_data(VEH_MCU_TIME_UTC_SECONDS, read_u32(buf + COMS_TIMESTAMP_ADDR));
            vehicle_set_data(VEH_MCU_TIME_SOURCE, p[1]);
            vehicle_set_data(VEH_MCU_TIME_VALID, p[0]);
            break;
        case COMS_CMD_FAST_VEHICLE_DATA:
            publish_fast_vehicle_data(p, datalen);
            break;
        case COMS_CMD_VEHICLE_EVENT:
            dispatch_vehicle_events(p, datalen);
            break;
        case COMS_CMD_KEY_EVENT: {
            if (datalen != 4 || p[0] != 0x01) break;

            /* K1～K5 直接对应 key_input_id_e；Event 仅打印，不参与判定，
             * 只使用 Pressed（0x00 释放 / 0x01 按住）。 */
            uint8_t key_id = p[1];
            uint8_t pressed = p[3];
            if (key_id < KEY_INPUT_K1 || key_id > KEY_INPUT_K5 ||
                pressed > KEY_INPUT_PRESSED) break;

            mw_log_info("[coms] 0x0112: KeyID=0x%02X Event=0x%02X Pressed=%u\n",
                        (unsigned)key_id, (unsigned)p[2], (unsigned)pressed);
            /* 解析线程内只投递，不阻塞：短按/长按判定在 key_input_event 内完成。 */
            key_input_event(key_id, pressed);
            break;
        }
        case COMS_CMD_RADAR_DATA:
            publish_radar_data(p, datalen);
            break;
        case COMS_CMD_CAN_STATUS:
            if (datalen != 2 || p[0] > COMS_CAN_INIT_FAILED ||
                p[1] > COMS_CAN_BUS_RX_TIMEOUT) break;
            set_u32_data(VEH_MCU_CAN_GENERATED_UTC_SECONDS, read_u32(buf + COMS_TIMESTAMP_ADDR));
            vehicle_set_data(VEH_MCU_CAN_INIT_STATE, p[0]);
            vehicle_set_data(VEH_MCU_CAN_BUS_STATE, p[1]);
            break;
        case COMS_CMD_EEPROM_RESPONSE: {
            if (datalen < 3 || (p[0] != COMS_EEPROM_READ && p[0] != COMS_EEPROM_WRITE)) break;
            int len = coms_eeprom_value_length(p[1]);
            if (len < 0 || p[2] != len || datalen != 3 + len) break;
            uint16_t value = len == 2 ? read_u16(p + 3) : p[3];
            if (!coms_eeprom_value_valid(p[1], value)) break;
            switch (p[1]) {
                case COMS_EEPROM_AUTO_LOCK_MINUTES:
                    vehicle_set_data(VEH_MCU_EEPROM_AUTO_LOCK_MINUTES, value);
                    break;
                case COMS_EEPROM_POWER_SOUND:
                    vehicle_set_data(VEH_MCU_EEPROM_POWER_SOUND, value);
                    break;
                case COMS_EEPROM_RATED_VOLTAGE:
                    vehicle_set_data(VEH_MCU_EEPROM_RATED_VOLTAGE_DECI_V, value);
                    break;
                case COMS_EEPROM_UNIT_SYSTEM:
                    vehicle_set_data(VEH_MCU_EEPROM_UNIT_SYSTEM, value);
                    break;
            }
            vehicle_set_data(VEH_MCU_EEPROM_OPERATION, p[0]);
            vehicle_set_data(VEH_MCU_EEPROM_KEY, p[1]);
            break;
        }
        case COMS_CMD_VER_INFO: {
            if (datalen < 2 || p[0] < COMS_QUERY_MODULE_VERSION || p[0] > COMS_QUERY_IMEI ||
                p[1] == 0 || datalen != 2 + p[1]) break;
            bool ascii = true;
            for (int i = 0; i < p[1]; i++) {
                if (p[2 + i] == 0 || p[2 + i] > 0x7F) { ascii = false; break; }
            }
            if (!ascii) break;
            /* 文本是标识符，不是数值；即使全为数字也不能丢掉前导零。 */
            mw_log_error("[coms] module info type %u: text cannot be stored as int32_t\n",
                         (unsigned)p[0]);
            vehicle_set_data(VEH_MCU_MODULE_INFO_LENGTH, p[1]);
            vehicle_set_data(VEH_MCU_MODULE_INFO_QUERY_TYPE, p[0]);
            break;
        }
        case COMS_CMD_GENERAL_ACK: {
            if (datalen != COMS_ACK_PAYLOAD_LEN ||
                (buf[COMS_FLAGS_ADDR] & COMS_FLAG_MASK) != 0 ||
                p[4] > COMS_ACK_PERMISSION_DENIED) break;
            const coms_mcu_event_t event = {
                .type = COMS_EVENT_EXECUTION_RESULT,
                .data.execution_result = {
                    .original_msg_id = read_u16(p),
                    .original_seq = read_u16(p + 2),
                    .result = p[4],
                },
            };
            dispatch_event(&event);
            break;
        }
        default:
            /* 未定义MsgID */
            break;
    }
}

#endif /* MW_MCU_COM_ENABLE */
