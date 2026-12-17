#ifndef VS_VEHICLE_CONTROL_H
#define VS_VEHICLE_CONTROL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    VS_VEHICLE_CONFIG_AUTO_LOCK_MINUTES = 0,
    VS_VEHICLE_CONFIG_POWER_SOUND,
    VS_VEHICLE_CONFIG_RATED_VOLTAGE_DECI_V,
    VS_VEHICLE_CONFIG_UNIT_SYSTEM
} vs_vehicle_config_key_e;

typedef enum {
    VS_VEHICLE_SECURITY_ARM = 0,
    VS_VEHICLE_SECURITY_DISARM,
    VS_VEHICLE_SECURITY_FIND_START,
    VS_VEHICLE_SECURITY_FIND_STOP
} vs_vehicle_security_operation_e;

typedef enum {
    VS_VEHICLE_DRIVE_ECO = 0,
    VS_VEHICLE_DRIVE_SPORT,
    VS_VEHICLE_DRIVE_NORMAL
} vs_vehicle_drive_mode_e;

typedef enum {
    VS_VEHICLE_QUERY_MODULE_VERSION = 0,
    VS_VEHICLE_QUERY_ICCID,
    VS_VEHICLE_QUERY_IMEI
} vs_vehicle_module_query_e;

typedef struct {
    uint8_t total_gear; /**< 1..15。 */
    vs_vehicle_drive_mode_e drive_mode; /**< 不使用旧 VS_SIGNAL_DRIVE_MODE 编码。 */
    uint8_t target_gear; /**< 控制器原始编码，不按 total_gear 校验。 */
    uint8_t headlight_on; /**< 0/1。 */
} vs_vehicle_drive_request_t;

/** 所有命令：vs_init 成功后由 UI 消费线程调用，与 init/deinit 串行。
 * 返回 0 仅代表中间件发送入队成功，不是发送完成/MCU 执行成功。
 * -EINVAL=VS 参数检查失败，-EAGAIN=VS 未启动，-ENOTSUP=未编入 MCU 支持，
 * -EIO=中间件拒绝请求（底层未区分未启动/队列满等原因）。
 * 不等待应答、不自动重试、不提供请求句柄或超时；执行结果走车辆事件服务，
 * 状态及配置回显走 vs_signal_*。没有原始 MsgID/Flags/Payload 发送入口。 */
int vs_vehicle_control_request_can_status(void);
/** 配置属于 MCU EEPROM，不是 vs_setting_* 的 Linux 持久化参数。
 * AUTO_LOCK:0..255 min，POWER_SOUND:0/1，RATED_VOLTAGE:0..65535 (0.1V)，
 * UNIT_SYSTEM:0 公制/1 英制。读写返回均只表示请求入队。 */
int vs_vehicle_control_config_read(vs_vehicle_config_key_e key);
int vs_vehicle_control_config_write(vs_vehicle_config_key_e key, uint16_t value);
int vs_vehicle_control_power(uint8_t power_on); /**< 0/1。 */
int vs_vehicle_control_security(vs_vehicle_security_operation_e operation);
int vs_vehicle_control_drive(const vs_vehicle_drive_request_t *request);
/** 仅请求版本/ICCID/IMEI；当前 MW 只公开响应元数据，不提供文本内容。 */
int vs_vehicle_control_query_module_info(vs_vehicle_module_query_e query);
int vs_vehicle_control_instrument_human_power(uint16_t human_power_w);
int vs_vehicle_control_instrument_time(uint32_t total_ride_minutes, uint8_t max_shutdown_minutes);
/** 总里程/单次里程范围 0..0xFFFFFF，最高车速 0..65535 (0.1km/h)。 */
int vs_vehicle_control_instrument_mileage_speed(uint32_t total_mileage_km,
                                               uint32_t trip_mileage_deci_km,
                                               uint16_t max_speed_deci_kmh);
/** 保养里程虽编码为 U24，沿用当前 MW 限制 0..0xFFFF (0.1km)。 */
int vs_vehicle_control_instrument_speed_maintenance(uint16_t average_speed_deci_kmh,
                                                   uint32_t maintenance_mileage_deci_km);

#ifdef __cplusplus
}
#endif
#endif
