#ifndef __VEHICLE_PARAM_H__
#define __VEHICLE_PARAM_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>

typedef enum {
    // 旧定义 BEGIN (其他模块虽关闭使能但存在引用，暂时保留)
    ///< Battery and Fuel Data
    VEH_VOLTAGE_BATTERY = 0x00,    ///< Battery voltage, precision 0.1
    VEH_FUEL_CONSUMPTION_A,        ///< Fuel consumption A, precision 0.1
    VEH_FUEL_CONSUMPTION_B,        ///< Fuel consumption B, precision 0.1
    VEH_FUEL_CONSUMPTION_INSTANT,  ///< Instant fuel consumption, precision
                                   ///< 0.001

    ///< Speed Data
    VEH_SPEED_AVG_A,    ///< Average speed A (km/h), precision 0.1
    VEH_SPEED_AVG_B,    ///< Average speed B (km/h), precision 0.1
    VEH_SPEED_CURRENT,  ///< Current vehicle speed (km/h)
    VEH_SPEED_ENGINE,   ///< Engine speed （rpm）

    ///< Power
    VEH_TRAM_POWR,            ///< Tram powr, unit:KW
    //VEH_TRAM_REMAIN_BATTARY,  ///< Tram remain,percentage(0-100) //现由下方 0x0012 业务定义

    ///< Mileage Data
    VEH_MILEAGE_ENDURANCE_A,     ///< Endurance mileage A, precision 0.1
    VEH_MILEAGE_ENDURANCE_B,     ///< Endurance mileage A, precision 0.1
    VEG_AVG_FUEL_CONSUMPTION_A,  ///< Average fuel consumption A, precision 0.1
    VEG_AVG_FUEL_CONSUMPTION_B,  ///< Average fuel consumption B, precision 0.1
    VEH_MILEAGE_TOTAL,           ///< Total mileage (m),precision 1
    VEH_MILEAGE_SUB_A,           ///< Subtotal mileage A (km), precision 0.1
    VEH_MILEAGE_SUB_B,           ///< Subtotal mileage B (km), precision 0.1

    ///< Temperature Data
    VEH_TEMP_WATER,        ///< Water temperature (℃ ), precision 0.1
    VEH_TEMP_WATER_LEVEL,  ///< Coolant temperature level, 0-5 levels, 0:open
                           ///< circuit
    VEH_TEMP_ENGINE_TEMP,  ///< engine temp(℃),precision 0.1

    ///< Light and Indicator Status
    VEH_LIGHT_HIGH_BEAM,        ///< High beam, 0: off, 1: on
    VEH_LIGHT_LOW_BEAM,         ///< Low beam, 0: off, 1: on
    VEH_INDICATOR_TURN_LEFT,    ///< Left turn signal, 0: off, 1: on
    VEH_INDICATOR_TURN_RIGHT,   ///< Right turn signal, 0: off, 1: on
    VEH_LIGHT_LOCATION,         ///< Location LED status, 0: off, 1: on
    VEH_LIGHT_OIL_PRESSURE,     ///< Oil pressure lamp, 0: off, 1: on
    VEH_LIGHT_ENGINE_FAULT,     ///< Engine fault light, 0: off, 1: on
    VEH_LIGHT_TIRE,             ///< Tire alarm 0: off, 1: on
    VEH_LIGHT_AUTO_START_STOP,  ///< 0: off, 1: on
    VEH_LIGHT_ABS,              ///< 0: off, no show , 1: ABS on
    VEH_LIGHT_WIFI,             ///< 0: off, 1: on
    VEH_AUTO_HEADLIGH,          ///< 0：off, 1:on
    VEH_LIGHT_BRAKE,            ///< 0：off, 1:on
    VEH_LIGHT_READY,            ///< 0：off, 1:on
    VEH_LIGHT_GPS,              ///< 0：off, 1:on
    VEH_LIGHT_GB,               ///< 0：off, 1:on

    ///< Gear and Oil Data
    VEH_GEAR_POSITION,   ///< Gear position, 0: neutral 1:D gear 2:R gear
    VEH_OIL_LEVEL,       ///< Oil level, scale value: 0-5
    VEH_OIL_RESISTANCE,  ///< Oil resistance 0x0:short circuit  0xFFF:open
                         ///< circuit;

    ///< Ignition and Side Stand Status
    VEH_IGNITION_SIGNAL,  ///< Ignition electric signal, 0: OFF, 1: ON
    VEH_IGNITION_STATUS,  ///< Ignition status, 0: OFF, 1: ON
    VEH_TILT_SWITCH,      ///< Veh tilt switch 0: OFF, 1: ON
    VEH_SIDE_STAND,       ///< Side stand status, 0: not deployed, 1: deployed

    ///< Maintenance Reminder
    VEH_MAINT_REMINDER,  ///< Maintenance reminder, 0: hidden, 1: required

    ///< WIFI
    VEH_CARLINK_CONNECTED,   ///< 0:disconnect  1:connect
    VEH_CARLINK_URL_STATUS,  ///< carlink url status 0: no url 1: has url

    ///< Bluetooth and Phone Status
    VEH_BT_DEV_STATE,  ///< Bluetooth device state, >=1: powered on and working
    VEH_BT_SWITCH_STATUS,     ///< Bluetooth switch status, 0: off, 1: on
    VEH_BT_CONNECTED_STATUS,  ///< Bluetooth connection status, 0: disconnected,
                              ///< 1: connected
    VEH_BT_CONECTED_REMOTE_DEV,  ///< Bluetooth connection remote bt dev: 0:
                                 ///< disconnected, 1: connected
    VEH_BT_PHONEBOOK_STATE,      ///< Phonebook state, 0: not downloaded, 1:
                                 ///< downloading, 2: completed
    VEH_BT_PHONEBOOK_COUNT,      ///< Phonebook contact count
    VEH_BT_CALLLOG_STATE,        ///< Call log state, 0: not downloaded, 1:
                           ///< downloading, 2: completed
    VEH_BT_CALLLOG_COUNT,  ///< Call log count
    VEH_BT_CALL_STATE,  ///< Bluetooth call state, 0: unsupported, 1-6: various
                        ///< states
    VEH_BT_PHONE_SIGNAL,   ///< Phone signal level, 0-5
    VEH_BT_PHONE_BATTERY,  ///< Phone battery level, 0-5

    ///< Weather and Navigation
    VEH_QUETY_WEATHER_STATUS,  ///< Query weather status 0: no 1: yes
    VEH_WEATHER_TYPE,  ///< Weather type, 0: none, 1-7: various weather types
    VEH_ENV_TEMP,      ///< Environmental temperature (℃)
    VEH_NAV_MODE,      ///< Navigation mode, 0: none, 1: basic, 2: full screen
    VEH_EASY_NAV_STATUS,  ///< Navigation status, 0: easy navi off, 1: easy navi
                          ///< on

    ///< Miscellaneous
    VEH_LICENSE_AUTH_STATUS,  ///< License authentication status, 0: not
                              ///< registered, 1: registered
    VEH_ACC_OFF_STATUS,  ///< ACC off status, 0: connected, 1: disconnected

    ///< Traction Control System (TCS)
    VEH_TCS_ENABLED,  ///< TCS allow status, 0: not allowed, 1: allowed
    VEH_TCS_MODE,     ///< TCS mode, 0:3 levels 0x01:2 levles 0x02：1 level
                      ///< 0x03：0FF
    VEH_TCS_SLASH_WARING,  ///< TCS slash warning lamp 0x00:off 1:on
    VEH_TCS_WARNING,       ///< TCS warning lamp, 0: OFF, 1: ON
    VEH_TCS_SYS_STATE,     ///< TCS system state 0x0:init 0x01:Normal 0x02:Fault
                           ///< 0x03：Diagnostic

    ///< ABS
    VEH_ABS_MODE,    ///< 0:3 levels 0x01:2 levles 0x02：1 level 0x03：0FF
    VEH_ABS_ENALE,   ///< abs allow status, 0: not allowed, 1: allowed
    VEH_DRIVE_MODE,  ///< drive mode:0x0:normal 0x01:eco 0x02:sport

    ///< Launch Control
    VEH_LAUNCH_CONTROL_STATUS,  ///< Launch control status, 0: OFF, 1: ON
    VEH_LAUNCH_CONTROL_SWITCH,  ///< Launch control switch, 0: OFF, 1: ON

    ///< altitude and compass
    VEH_ALTITUDE_INFO,   ///< Altitude unit:m  precision 0.1
    VEH_COMPASS,         ///< 0:north 1:west 2:south 3：east
    VEH_COMPASS_COURSE,  ///< angle  precision 0.1

    ///< clean odo status
    VEH_CLEAR_ODO,      ///< clear odo status:0:no  1:yes
    VEH_TBOX_SET_MILE,  ///< Tbox set odo or trip: 0:No 1:yes

    ///< display info
    VEH_CUR_DISPALY_MODE,  ///< auto display mode  0：day 1:night

    ///< Cruise infp
    VEH_CRUISE_MAIN_SWITCH,    ///< Cruise main switch 0: OFF, 1: ON
    VEH_CRUISE_STATUS,         ///< Cruise status 0: OFF, 1: ON
    VEH_CRUISE_CONTROL_SPEED,  ///< Cruise control speed Km/h

    ///< enter ota page state
    VEH_ENTER_OTA_PAGE_STATE,  ///< 0:not enter  1:enter ota page  2:exit ota
                               ///< page
    VEH_OTA_START_STATUS,  ///< 0:not start  1:starting  2:Startup successful

    VEH_MILEAGE_CHANGE_MSG,  ///< 0:not change, 1:tip a 2:trip b 3:odo

    ///<  NFC card learn status
    VEH_NFC_CARD_LEARN_STATUS,  ///< 0:unlearned 1:learning 2:learned 3:learning
                                ///< timeout 4:nfc card already learned

    ///< Mileage Maintenance (module/maintence 发布)
    VEH_MAINT_REMAIN_MILEAGE,  ///< Remaining mileage to next maintenance (km)

    /* ---- MCU 状态上报扩展(经 coms_parse 发布) ---- */
    VEH_LIGHT_HAZARD,          ///< 双闪灯, 0: off, 1: on
    VEH_LIGHT_PARKING,         ///< 驻车指示灯, 0: off, 1: on
    VEH_HELMET1_CONNECTED,     ///< 头盔/耳机1 连接, 0: off, 1: on
    VEH_HELMET2_CONNECTED,     ///< 头盔/耳机2 连接, 0: off, 1: on
    VEH_NET_4G_SIGNAL,         ///< 4G 信号格 0-4 (>24:4 20-24:3 15-19:2 10-14:1)
    VEH_NET_GPS_SIGNAL,        ///< GPS 信号格 0-3 (>9:3 6-9:2 4-5:1)
    VEH_CHARGER_CONNECTED,     ///< 充电器连接, 0: off, 1: on
    VEH_CHARGE_STATE,          ///< 充电中, 0: off, 1: on
    VEH_BATT_LOW_WARN,         ///< 低电量提醒(SOC<=10%), 0: off, 1: on
    VEH_TEMP_BATTERY,          ///< 电池温度 (℃)
    //VEH_TEMP_CONTROLLER,       ///< 控制器温度 (℃) //现由下方 0x0012 业务定义
    VEH_ARM_STATE,             ///< 设防状态, 0: 解防, 1: 设防
    VEH_FAULT_LEVEL,           ///< 当前故障级别, 0: 无 1: 一级(红) 2: 二级(黄)
    VEH_FAULT_CODE,            ///< 当前故障码 (含义按客户故障码表)
    VEH_RADAR_FCW,             ///< 前向碰撞预警, 0: off, 1: on
    VEH_RADAR_BSD,             ///< 盲区监测, 0: off, 1: on
    VEH_RADAR_LCA,             ///< 变道辅助, 0: off, 1: on
    VEH_RADAR_RCW,             ///< 后向碰撞/预警, 0: off, 1: on
    VEH_MOTION_ALARM,          ///< 异动报警(MCU 陀螺仪结果), 0: off, 1: on
    VEH_DVR_RECORD_STATE,      ///< DVR 录像状态, 0: 停止, 1: 录像中
    VEH_HEART_RATE,            ///< 手环心率 (bpm, SoC BLE, 预留)
    VEH_TPMS_PRESSURE_FL,      ///< 胎压 前左 (kPa, 预留)
    VEH_TPMS_PRESSURE_FR,      ///< 胎压 前右 (kPa, 预留)
    VEH_TPMS_PRESSURE_RL,      ///< 胎压 后左 (kPa, 预留)
    VEH_TPMS_PRESSURE_RR,      ///< 胎压 后右 (kPa, 预留)
    VEH_TPMS_TEMP_FL,          ///< 胎温 前左 (℃, 预留)
    VEH_TPMS_TEMP_FR,          ///< 胎温 前右 (℃, 预留)
    VEH_TPMS_TEMP_RL,          ///< 胎温 后左 (℃, 预留)
    VEH_TPMS_TEMP_RR,          ///< 胎温 后右 (℃, 预留)
    // 旧定义 end

    // 以下为当前 AC8215E 项目定义，数据均来源mcu串口协议解析
    /* 0x0012：valid=0 时保留对应字段的最后有效值，不写 0。 */
    VEH_TRAM_REMAIN_BATTARY, 	  ///< SOC，0～100%
    VEH_BATT_SOH_PERCENT,         ///< 0～100%
    VEH_BATT_BUS_CURRENT_CENTI_A, ///< 0.01 A，充电为正、放电为负
    VEH_BATT_BUS_VOLTAGE_CENTI_V, ///< 0.01 V
    VEH_BATT_DEVICE_VOLTAGE_DECI_V, ///< 0.1 V
    VEH_TEMP_CONTROLLER,         ///< 控制器温度（℃）
    VEH_BATT_SOC_VALID,
    VEH_BATT_SOH_VALID,
    VEH_BATT_BUS_CURRENT_VALID,
    VEH_BATT_BUS_VOLTAGE_VALID,
    VEH_BATT_DEVICE_VOLTAGE_VALID,
    VEH_TEMP_CONTROLLER_VALID,

    /* 0x0013 */
    VEH_NET_4G_SIGNAL_BARS,      ///< MCU 原始格数 0～5
    VEH_NET_REGISTRATION,       ///< 0 未注册，1 已注册，2 漫游
    VEH_NET_REGISTERED,
    VEH_NET_DATA_ONLINE,
    VEH_NET_SIM_VALID,

    /* 0x0014：最后一次刷卡结果，不保证每次刷卡都触发变更回调。 */
    VEH_NFC_UNLOCKED,            ///< 0 失败，1 解锁成功
    VEH_NFC_UID,                 ///< 4 字节大端无符号值；超出 int32_t 时保留上次入库值

    /* 0x0015 */
    VEH_GPS_LATITUDE_MICRODEGREES,  ///< 南纬为负；定位质量为 0 时不可用
    VEH_GPS_LONGITUDE_MICRODEGREES, ///< 西经为负；定位质量为 0 时不可用
    VEH_GPS_SATELLITE_COUNT,
    VEH_GPS_POSITION_QUALITY,    ///< 0 无效，1 单点，2 差分

    /* 0x0018：DATA_VALID=0 时不可使用轴数据。 */
    VEH_IMU_STATE,               ///< 0 未初始化，1 正常，2 数据无效，3 I2C 异常，4 芯片 ID 错误
    VEH_IMU_DATA_VALID,
    VEH_IMU_ACCEL_X_MG,
    VEH_IMU_ACCEL_Y_MG,
    VEH_IMU_ACCEL_Z_MG,
    VEH_IMU_GYRO_X_MDPS,
    VEH_IMU_GYRO_Y_MDPS,
    VEH_IMU_GYRO_Z_MDPS,

    /* 0x0019 / 0x001A：UTC 超出 int32_t 时保留上次入库值，其余字段照常更新。 */
    VEH_MCU_TIME_VALID,          ///< MCU 原始有效标志；不保证本帧 UTC 已入库
    VEH_MCU_TIME_SOURCE,         ///< 0 未同步，1 GNSS，2 网络，3 SoC 设置，4 RTC 保持
    VEH_MCU_TIME_UTC_SECONDS,
    VEH_MCU_CAN_INIT_STATE,      ///< 0 未初始化，1 成功，2 失败
    VEH_MCU_CAN_BUS_STATE,       ///< 0 正常，1 警告，2 被动，3 Bus-off，4 接收超时
    VEH_MCU_CAN_GENERATED_UTC_SECONDS, ///< 状态生成 UTC 秒，0 表示未同步

    /* 0x0016：配置回显，不是持久化成功确认。 */
    VEH_MCU_EEPROM_OPERATION,    ///< 1 读，2 写
    VEH_MCU_EEPROM_KEY,          ///< 最近一次回显的协议 Key（1～4）
    VEH_MCU_EEPROM_AUTO_LOCK_MINUTES,
    VEH_MCU_EEPROM_POWER_SOUND,  ///< 0 关，1 开
    VEH_MCU_EEPROM_RATED_VOLTAGE_DECI_V,
    VEH_MCU_EEPROM_UNIT_SYSTEM,  ///< 0 公制，1 英制

    /* 0x0017：文本不能无损转为 int32_t，仅记录响应元数据。 */
    VEH_MCU_MODULE_INFO_QUERY_TYPE, ///< 1 版本，2 ICCID，3 IMEI
    VEH_MCU_MODULE_INFO_LENGTH,     ///< 响应文本字节数，不含 NUL

    /* 0x0110：保存 CAN 信号原值，不做单位换算。*/
    /* CAN Index 0x3201～0x3206：电控状态 */
    VEH_CAN_VEHICLE_SPEED_CENTI_KMH,       ///< 0.01 km/h
    VEH_CAN_ECU_BUS_CURRENT_CENTI_A,       ///< 0.01 A，无符号
    VEH_CAN_ECU_BUS_VOLTAGE_CENTI_V,       ///< 0.01 V
    VEH_CAN_MOTOR_TEMP_RAW,                ///< 实际温度（℃）= 原值 - 40
    VEH_CAN_WALK_ASSIST,                    ///< 0 无助推，1 助推
    VEH_CAN_CRUISE,                         ///< 0 非巡航，1 巡航
    VEH_CAN_ECU_SPEED_LIMIT_CENTI_KMH,      ///< 0.01 km/h；>= 0x3FFF 表示软件不限速
    VEH_CAN_WHEEL_DIAMETER_RAW,             ///< 高 12 位为整数英寸，低 4 位为 0.1 英寸小数；0xFFFF 无效
    VEH_CAN_TIRE_CIRCUMFERENCE_MM,          ///< 1 mm；>= 0x0FFF 无效
    VEH_CAN_ECU_STATE,                      ///< 0 即将关机，1 正常运行
    VEH_CAN_CALORIE_KCAL,                   ///< 电控卡路里，1 kcal
    VEH_CAN_ECU_CURRENT_GEAR,               ///< 电控当前档位，枚举按控制器定义显示
    VEH_CAN_HEAD_LAMP,                      ///< 前灯：0 关，1 开
    VEH_CAN_TAIL_LAMP,                      ///< 尾灯：0 关，1 开
    VEH_CAN_BRAKE_LAMP,                     ///< 刹车灯：0 关，1 开

    /* CAN Index 0x3208～0x3214：骑行数据与控制状态 */
    VEH_CAN_MAN_POWER_W,                    ///< 电控人力功率，1 W
    VEH_CAN_SHIFT_MOTOR_TOTAL_GEAR,         ///< 变速电机总档位
    VEH_CAN_SHIFT_MOTOR_CURRENT_GEAR,       ///< 变速电机当前档位
    VEH_CAN_SHIFT_MOTOR_CALC_TYPE,          ///< 0 轮速，1 踏频
    VEH_CAN_SHIFT_MOTOR_RECOMMENDED_GEAR,   ///< 0 无，1 为 1 档
    VEH_CAN_MINUS_KEY,                      ///< 0 未按，1 按下
    VEH_CAN_TOTAL_MILEAGE_CENTI_KM,         ///< 总里程，0.01 km
    VEH_CAN_TRIP_MILEAGE_CENTI_KM,          ///< 单次里程，0.01 km
    VEH_CAN_SPRINT_CONDITION,               ///< 0 否，1 是
    VEH_CAN_SPRINT_ACTIVE,                  ///< 0 否，1 是
    VEH_CAN_AVERAGE_SPEED_CENTI_KMH,        ///< 0.01 km/h
    VEH_CAN_MAXIMUM_SPEED_CENTI_KMH,        ///< 0.01 km/h
    VEH_CAN_RIDE_TIME_SECONDS,              ///< 1 s
    VEH_CAN_ANTI_ROLL,                      ///< 0 非驻坡，1 驻坡
    VEH_CAN_DRIVE_SPEED_LIMIT_CENTI_KMH,    ///< 电控驱动整车限速，0.01 km/h
    VEH_CAN_THROTTLE_Q12,                   ///< 原值 0～0x0FFF；百分比 = 原值 × 100 / 4096
    VEH_CAN_PEDAL_Q12,                      ///< 原值 0～0x0FFF；百分比 = 原值 × 100 / 4096
    VEH_CAN_MAINTENANCE_MILEAGE_CENTI_KM,   ///< 保养里程，0.01 km
    VEH_CAN_DIRECT_DRIVE_LOCK,              ///< 0 锁定，1 解锁

    /* CAN Index 0x3400～0x3403：电池与 BMS */
    VEH_CAN_BATTERY_TOTAL_CAPACITY_MAH,     ///< 1 mAh
    VEH_CAN_BATTERY_REMAIN_CAPACITY_MAH,    ///< 1 mAh
    VEH_CAN_BATTERY_ABSOLUTE_CAPACITY_PERCENT, ///< 1%
    VEH_CAN_BATTERY_TEMP_RAW,               ///< 实际温度（℃）= 原值 - 40
    VEH_CAN_BATTERY_HEATING,                ///< 0 未加热，1 加热中
    VEH_CAN_BATTERY_CHARGING,               ///< 0 未充电，1 充电中
    VEH_CAN_BATTERY_IN_USE,                 ///< 0 未使用，1 使用中
    VEH_CAN_BATTERY_CHARGING_FORBIDDEN,     ///< 0 允许充电，1 禁止充电
    VEH_CAN_BATTERY_DISCHARGE_FORBIDDEN,    ///< 0 允许放电，1 禁止放电
    VEH_CAN_BATTERY_CHARGER_ONLINE,         ///< 0 充电器未在线，1 充电器在线
    VEH_CAN_BATTERY_CHARGE_MOS_CLOSED,      ///< 0 充电 MOS 管断开，1 闭合
    VEH_CAN_BATTERY_DISCHARGE_MOS_CLOSED,   ///< 0 放电 MOS 管断开，1 闭合
    VEH_CAN_BATTERY_CHARGER_ONLINE_ENABLE,  ///< 0 在线检测失能，1 在线检测使能
    VEH_CAN_BMS_SECOND_BCD,                 ///< BCD 秒
    VEH_CAN_BMS_MINUTE_BCD,                 ///< BCD 分钟
    VEH_CAN_BMS_HOUR_BCD,                   ///< BCD 小时
    VEH_CAN_BMS_DAY_BCD,                    ///< BCD 日
    VEH_CAN_BMS_MONTH_BCD,                  ///< BCD 月
    VEH_CAN_BMS_YEAR_BCD,                   ///< BCD 年

    /* CAN Index 0x3600：变速器 */
    VEH_CAN_TRANSMISSION_CURRENT_GEAR,     ///< 变速器当前档位
    VEH_CAN_TRANSMISSION_TOTAL_GEAR,       ///< 变速器总档位
    VEH_CAN_TRANSMISSION_WORK_STATE,       ///< 0 正常/换挡成功，1 超时，2 数值错误，3 位置错误，4 编码器错误，5 换挡中
    VEH_CAN_TRANSMISSION_GEAR_MODE,        ///< 0 空闲，1 手动换挡，2 自动换挡

    /* CAN Index 0x3700 / 0x371F：锁 */
    VEH_CAN_STEERING_LOCK,                 ///< 0 锁住，1 打开，2 中间状态
    VEH_CAN_STEERING_LOCK_VOLTAGE_CENTI_V, ///< 0.01 V
    VEH_CAN_STEERING_LOCK_CURRENT_CENTI_A, ///< 0.01 A，有符号
    VEH_CAN_MOTOR_LOCK,                    ///< 0 锁住，1 打开，2 中间状态，3 延迟断电

    /* CAN Index 0x3902 / 0x3903：IoT、屏幕和 App 状态 */
    VEH_CAN_IOT_CHARGE_STATE,              ///< 0 充电中，1 充电完成
    VEH_CAN_SCREEN_OFF,                    ///< 0 点屏，1 熄屏
    VEH_CAN_APP_OPERATING,                 ///< 0 未操作，1 正在操作

    /* CAN Index 0x3C01 / 0x3E04：刹车统计与充电规格 */
    VEH_CAN_BRAKING_DISTANCE_DECI_M,       ///< 0.1 m
    VEH_CAN_BRAKING_TIME_DECI_S,           ///< 0.1 s
    VEH_CAN_INITIAL_BRAKE_SPEED_DECI_KMH,  ///< 0.1 km/h
    VEH_CAN_HIGH_GRIP_TERRAIN,             ///< 0 否，1 是
    VEH_CAN_BRAKE_UPDATE_COUNT,            ///< 每刹车一次累加一次
    VEH_CAN_RATED_CHARGING_VOLTAGE_CENTI_V, ///< 0.01 V
    VEH_CAN_MAX_CHARGING_CURRENT_CENTI_A,  ///< 0.01 A

    /* CAN Index 0x4600：灯光与喇叭 */
    VEH_CAN_LEFT_TURN_LAMP,                ///< 左转向灯：0 关，1 开
    VEH_CAN_RIGHT_TURN_LAMP,               ///< 右转向灯：0 关，1 开
    VEH_CAN_DRL,                          ///< 日行灯：0 关，1 开
    VEH_CAN_HORN_KEY,                     ///< 喇叭按键：0 关，1 开
    VEH_CAN_LIGHT_EFFECT,                 ///< 灯效原始数值
    VEH_CAN_WHITE_LIGHT,                  ///< 0 关，1 开

    /* CAN Index 0x6304：光感与背光 */
    VEH_CAN_LIGHT_LEVEL,                  ///< 光感灵敏度等级
    VEH_CAN_CURRENT_SENSITIVITY,          ///< 当前光感灵敏度
    VEH_CAN_BACKLIGHT_LEVEL,              ///< 背光等级
    VEH_CAN_BRIGHTNESS,                   ///< 当前背光亮度

    /* 0x0113：雷达数据，Valid=0 时保留上次入库值。 */
    VEH_RADAR_REAR_STATUS,                 ///< 0x01 开机，0x02 硬件故障，0x04 其他故障，0x10 BSD 禁用，0x20 LCA 禁用
    VEH_RADAR_REAR_RIGHT_ALARM_LEVEL,      ///< 0 无报警，1 一级，2 二级
    VEH_RADAR_REAR_CENTER_ALARM_LEVEL,     ///< 0 无报警，1 一级，2 二级
    VEH_RADAR_REAR_LEFT_ALARM_LEVEL,       ///< 0 无报警，1 一级，2 二级
    VEH_RADAR_REAR_CENTER_ALARM_TYPE,      ///< 0 无报警，1 BSD，2 LCA，3 RCW
    VEH_RADAR_REAR_RIGHT_ALARM_TYPE,       ///< 0 无报警，1 BSD，2 LCA，3 RCW
    VEH_RADAR_REAR_LEFT_ALARM_TYPE,        ///< 0 无报警，1 BSD，2 LCA，3 RCW
    VEH_RADAR_FRONT_ALARM_FLAG,            ///< 0 无报警，1 有报警
    VEH_RADAR_FRONT_STATUS,                ///< 0x01 开机，0x02 硬件故障，0x04 其他故障，0x10 避障功能禁用
    VEH_RADAR_FRONT_TARGET_DISTANCE_DECI_M,  ///< U16，0.1 m
    VEH_RADAR_FRONT_TARGET_SPEED_DECI_MPS,   ///< S16，0.1 m/s
    VEH_RADAR_FRONT_TARGET_ANGLE_DECI_DEG,   ///< S8，0.1°

    VEH_DATA_END,
} veh_data_e;

void vehicle_set_data(veh_data_e id, int32_t value);
int32_t vehicle_get_data(veh_data_e id);

/**
 * @brief  车辆数据变更回调（单订阅者，后注册覆盖）
 * @param  id    变更的数据项
 * @param  value 新值
 * @note   契约：回调在 vehicle_set_data 调用者线程上下文执行（如 MCU 解析/CAN 接收
 *         线程），须快速返回 -- 只做存值/置脏，禁止 UI 操作、阻塞、或在
 *         回调内注销本回调。UI 据此自行安排刷新（脏标记+定时器扫描）。
 */
typedef void (*vehicle_change_cb_t)(veh_data_e id, int32_t value);

/**
 * @brief  注册/注销数据变更回调
 * @param  cb 回调指针；NULL=注销。仅值实际变化时派发。
 * @note   建议在 UI 初始化完成后、数据流开始前注册；锁内快照、锁外调用。
 */
void vehicle_param_set_change_cb(vehicle_change_cb_t cb);

#ifdef __cplusplus
}
#endif  //__cplusplus

#endif  // __VEHICLE_PARAM_H__
