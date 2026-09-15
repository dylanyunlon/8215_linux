/**
 * @file coms_parse.c
 * @brief MCU 上报命令解析分发（P0 已接宿主 vehicle_param）
 *
 * 每个整帧经 coms_parse_dispatch() 分发：
 *  - 控制型命令（握手/版本/点火）就地消费；
 *  - 数据型命令发布 vehicle_param(VEH_* id)，UI 经门面订阅刷新；
 *    现有已发布：里程(总/小计)、点火、速度、转速、SOC、温度、档位、
 *    骑行模式、网络信号格、充电、设防/Ready、故障、雷达告警、异动、
 *    头盔、录像、灯组位图、低电量、心率(预留)、胎压(预留)；
 *  - 未登记命令经事件钩子 coms_mcu_set_event_cb() 抛给宿主。
 *
 * 单位约定（校对点，待恒晨协议确认）：
 *  - ODO 上报原始值按 0.1km 解读，发布为米(raw*100)对齐
 *    VEH_MILEAGE_TOTAL（单位米，module/maintence 依赖）；
 *  - TRIP 原始值按 0.1km 解读，直发 VEH_MILEAGE_SUB_A/B（精度 0.1km）；
 *  - 若实际协议单位不同，仅需调整 ODO/TRIP 两处换算。
 *
 * MCU->SoC 状态上报命令 COMS_CMD_RPT_* 为占位值（cmd 码与 payload 布局
 * 均为建议格式，见 coms_core.h），协议校对后仅需替换宏值。
 */
#include "coms_core.h"
#include "coms_mcu.h"
#include "vehicle_param.h"
#include "fault_manage.h"
#include "osal.h"
#include "mw_log.h"
#include "mw_lock.h"
#include <string.h>

#if MW_MCU_COM_ENABLE

#define COMS_VER_MAX 30

static osal_mutex_t g_cb_lock = OSAL_MUTEX_INIT;
static coms_mcu_event_cb_t s_event_cb = NULL;

static bool s_acc_on = false;
static uint8_t s_status = 0;
static char s_version[COMS_VER_MAX] = {0};

int coms_mcu_set_event_cb(coms_mcu_event_cb_t cb) {
    MW_MUTEX_GUARD(&g_cb_lock);
    s_event_cb = cb;
    return 0;
}

bool coms_mcu_get_ign_state(void) { return s_acc_on; }
uint8_t coms_mcu_get_status(void) { return s_status; }
const char* coms_mcu_get_version(void) { return s_version; }

static void dispatch_event(uint16_t cmd, const uint8_t* payload,
                           uint16_t len) {
    coms_mcu_event_cb_t cb;
    { MW_MUTEX_GUARD(&g_cb_lock); cb = s_event_cb; }
    if (cb) cb(cmd, payload, len);
}

/* ---- 发布辅助 ---- */
static uint16_t rd_u16be(const uint8_t* p) {
    return (uint16_t)((uint16_t)p[0] << 8 | p[1]);
}

static uint32_t rd_u32be(const uint8_t* p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
           (uint32_t)p[2] << 8 | p[3];
}

/** ODO 原始值(假设 0.1km) -> 米；饱和防溢出 */
static int32_t convert_odo(uint32_t raw) {
    return raw > (uint32_t)(INT32_MAX / 100) ? INT32_MAX
                                             : (int32_t)(raw * 100u);
}

/* RPT_LIGHTS 位图位定义（占位，待协议校对） */
#define RPT_LIGHT_BIT_HIGH     (1u << 0)
#define RPT_LIGHT_BIT_LOW      (1u << 1)
#define RPT_LIGHT_BIT_TURN_L   (1u << 2)
#define RPT_LIGHT_BIT_TURN_R   (1u << 3)
#define RPT_LIGHT_BIT_HAZARD   (1u << 4)
#define RPT_LIGHT_BIT_LOCATION (1u << 5)
#define RPT_LIGHT_BIT_AUTO     (1u << 6)
#define RPT_LIGHT_BIT_PARKING  (1u << 7)
#define RPT_LIGHT_BIT_BRAKE    (1u << 8)

static void parse_rpt_lights(uint16_t bitmap) {
    vehicle_set_data(VEH_LIGHT_HIGH_BEAM,
                     (bitmap & RPT_LIGHT_BIT_HIGH) ? 1 : 0);
    vehicle_set_data(VEH_LIGHT_LOW_BEAM,
                     (bitmap & RPT_LIGHT_BIT_LOW) ? 1 : 0);
    vehicle_set_data(VEH_INDICATOR_TURN_LEFT,
                     (bitmap & RPT_LIGHT_BIT_TURN_L) ? 1 : 0);
    vehicle_set_data(VEH_INDICATOR_TURN_RIGHT,
                     (bitmap & RPT_LIGHT_BIT_TURN_R) ? 1 : 0);
    vehicle_set_data(VEH_LIGHT_HAZARD,
                     (bitmap & RPT_LIGHT_BIT_HAZARD) ? 1 : 0);
    vehicle_set_data(VEH_LIGHT_LOCATION,
                     (bitmap & RPT_LIGHT_BIT_LOCATION) ? 1 : 0);
    vehicle_set_data(VEH_AUTO_HEADLIGH,
                     (bitmap & RPT_LIGHT_BIT_AUTO) ? 1 : 0);
    vehicle_set_data(VEH_LIGHT_PARKING,
                     (bitmap & RPT_LIGHT_BIT_PARKING) ? 1 : 0);
    vehicle_set_data(VEH_LIGHT_BRAKE,
                     (bitmap & RPT_LIGHT_BIT_BRAKE) ? 1 : 0);
}

/* RPT_RADAR 位图位定义（占位，待协议校对） */
#define RPT_RADAR_BIT_FCW (1u << 0)
#define RPT_RADAR_BIT_BSD (1u << 1)
#define RPT_RADAR_BIT_LCA (1u << 2)
#define RPT_RADAR_BIT_RCW (1u << 3)

static void parse_rpt_radar(uint16_t bitmap) {
    vehicle_set_data(VEH_RADAR_FCW, (bitmap & RPT_RADAR_BIT_FCW) ? 1 : 0);
    vehicle_set_data(VEH_RADAR_BSD, (bitmap & RPT_RADAR_BIT_BSD) ? 1 : 0);
    vehicle_set_data(VEH_RADAR_LCA, (bitmap & RPT_RADAR_BIT_LCA) ? 1 : 0);
    vehicle_set_data(VEH_RADAR_RCW, (bitmap & RPT_RADAR_BIT_RCW) ? 1 : 0);
}

/** 胎压上报（预留）：pl[0]=位 0:FL 1:FR 2:RL 3:RR, pl[1..2]=压力 kPa,
 *  pl[3]=温度℃ */
static void parse_rpt_tpms(const uint8_t* pl, uint16_t datalen) {
    static const veh_data_e pres[4] = {
        VEH_TPMS_PRESSURE_FL, VEH_TPMS_PRESSURE_FR,
        VEH_TPMS_PRESSURE_RL, VEH_TPMS_PRESSURE_RR};
    static const veh_data_e temp[4] = {
        VEH_TPMS_TEMP_FL, VEH_TPMS_TEMP_FR,
        VEH_TPMS_TEMP_RL, VEH_TPMS_TEMP_RR};
    if (datalen < 4 || pl[0] > 3) return;
    vehicle_set_data(pres[pl[0]], (int32_t)rd_u16be(pl + 1));
    vehicle_set_data(temp[pl[0]], (int32_t)(int8_t)pl[3]);
}

void coms_parse_dispatch(const uint8_t* buf, uint16_t cmd, uint16_t datalen) {
    if (datalen > MW_MCU_COM_MSG_MAX_LEN - COMS_DATA_START) return;
    const uint8_t* pl = buf + COMS_DATA_START;

    switch (cmd) {
        /* ---- 已确认协议命令 ---- */
        case COMS_CMD_ACK_SHAKE_HANDS:
            coms_handshake_success();
            break;

        case COMS_CMD_ACC_STATE:
            if (datalen >= 1) {
                s_acc_on = (pl[0] != 0);
                vehicle_set_data(VEH_IGNITION_SIGNAL, s_acc_on ? 1 : 0);
                mw_log_info("[coms] acc %s\n", s_acc_on ? "on" : "off");
            }
            break;

        case COMS_CMD_VER_INFO: {
            size_t n = datalen < COMS_VER_MAX - 1 ? datalen : COMS_VER_MAX - 1;
            memcpy(s_version, pl, n);
            s_version[n] = '\0';
            mw_log_info("[coms] mcu ver %s\n", s_version);
            break;
        }

        case COMS_CMD_ODO_INFO:
            if (datalen >= 4) {
                /* 校对点: 假设 ODO 原始单位 0.1km, 发布为米 */
                vehicle_set_data(VEH_MILEAGE_TOTAL,
                                 convert_odo(rd_u32be(pl)));
            }
            break;

        case COMS_CMD_TRIP_INFO:
            if (datalen >= 8) {
                /* 校对点: 假设 TRIP 原始单位 0.1km, 直发(精度 0.1km) */
                vehicle_set_data(VEH_MILEAGE_SUB_A,
                                 (int32_t)rd_u32be(pl));
                vehicle_set_data(VEH_MILEAGE_SUB_B,
                                 (int32_t)rd_u32be(pl + 4));
            }
            break;

        /* ---- 状态上报命令(占位 cmd 码, 待恒晨协议校对) ---- */
        case COMS_CMD_RPT_LIGHTS:
            if (datalen >= 2) parse_rpt_lights(rd_u16be(pl));
            break;

        case COMS_CMD_RPT_SPEED:
            if (datalen >= 2) {
                vehicle_set_data(VEH_SPEED_CURRENT,
                                 (int32_t)rd_u16be(pl));
            }
            break;

        case COMS_CMD_RPT_RPM:
            if (datalen >= 2) {
                vehicle_set_data(VEH_SPEED_ENGINE,
                                 (int32_t)rd_u16be(pl));
            }
            break;

        case COMS_CMD_RPT_SOC:
            if (datalen >= 1) {
                vehicle_set_data(VEH_TRAM_REMAIN_BATTARY, pl[0]);
            }
            break;

        case COMS_CMD_RPT_TEMP:
            if (datalen >= 2) {
                vehicle_set_data(VEH_TEMP_BATTERY, (int8_t)pl[0]);
                vehicle_set_data(VEH_TEMP_CONTROLLER, (int8_t)pl[1]);
            }
            break;

        case COMS_CMD_RPT_GEAR:
            if (datalen >= 1) vehicle_set_data(VEH_GEAR_POSITION, pl[0]);
            break;

        case COMS_CMD_RPT_DRIVE_MODE:
            if (datalen >= 1) vehicle_set_data(VEH_DRIVE_MODE, pl[0]);
            break;

        case COMS_CMD_RPT_NET_SIGNAL:
            if (datalen >= 2) {
                vehicle_set_data(VEH_NET_4G_SIGNAL, pl[0]);
                vehicle_set_data(VEH_NET_GPS_SIGNAL, pl[1]);
            }
            break;

        case COMS_CMD_RPT_BATT_LOW:
            if (datalen >= 1) vehicle_set_data(VEH_BATT_LOW_WARN, pl[0]);
            break;

        case COMS_CMD_RPT_CHARGE:
            if (datalen >= 2) {
                vehicle_set_data(VEH_CHARGER_CONNECTED, pl[0]);
                vehicle_set_data(VEH_CHARGE_STATE, pl[1]);
            }
            break;

        case COMS_CMD_RPT_ARM:
            if (datalen >= 2) {
                vehicle_set_data(VEH_ARM_STATE, pl[0]);
                vehicle_set_data(VEH_LIGHT_READY, pl[1]);
            }
            break;

        case COMS_CMD_RPT_FAULT:
            if (datalen >= 3) {
                uint16_t fcode = rd_u16be(pl + 1);
                uint8_t  flvl  = pl[0];
                /* 常态发布最新状态给 UI(红/黄灯图标+故障码文本) */
                vehicle_set_data(VEH_FAULT_LEVEL, flvl);
                vehicle_set_data(VEH_FAULT_CODE, fcode);
                /* 喂养 fault_manage: 升级登记/分级 + 联动 notify/音效;
                 * 协议占位约定: 分级==0=无故障 -> 清除(code==0 清全部) */
                if (flvl == 0) {
                    if (fcode == 0) (void)fault_manage_clear_all();
                    else            (void)fault_manage_clear(fcode);
                } else {
                    (void)fault_manage_report(fcode, (fault_level_e)flvl);
                }
            }
            break;

        case COMS_CMD_RPT_RADAR:
            if (datalen >= 2) parse_rpt_radar(rd_u16be(pl));
            break;

        case COMS_CMD_RPT_MOTION:
            if (datalen >= 1) vehicle_set_data(VEH_MOTION_ALARM, pl[0]);
            break;

        case COMS_CMD_RPT_HELMET:
            if (datalen >= 2) {
                vehicle_set_data(VEH_HELMET1_CONNECTED, pl[0]);
                vehicle_set_data(VEH_HELMET2_CONNECTED, pl[1]);
            }
            break;

        case COMS_CMD_RPT_DVR:
            if (datalen >= 1) vehicle_set_data(VEH_DVR_RECORD_STATE, pl[0]);
            break;

        case COMS_CMD_RPT_HEART:
            if (datalen >= 2) {
                vehicle_set_data(VEH_HEART_RATE, rd_u16be(pl));
            }
            break;

        case COMS_CMD_RPT_TPMS:
            parse_rpt_tpms(pl, datalen);
            break;

        default:
            /* 未登记命令：经事件钩子抛给宿主（含 RPM/灯光/挡位/ABS 等） */
            break;
    }

    /* 除握手结果外，一律转发给订阅者做下一步消费 */
    if (cmd != COMS_CMD_ACK_SHAKE_HANDS) dispatch_event(cmd, pl, datalen);
}

#endif /* MW_MCU_COM_ENABLE */
