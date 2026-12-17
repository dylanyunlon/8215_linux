#include "vs_vehicle_control.h"
#include "../vehicle_event/vs_vehicle_event_internal.h"
#include <mw/coms_mcu.h>
#include <errno.h>
#include <stddef.h>

/* MCU 支持关闭时 MW 提供内联桩；统一检查，避免把不支持误报为已入队。 */
static int ready(void)
{
#if MW_MCU_COM_ENABLE
    return vs_vehicle_event_runtime_running() ? 0 : -EAGAIN;
#else
    return -ENOTSUP;
#endif
}

static int result(int value)
{
    return value == 0 ? 0 : -EIO;
}

static int config_key(vs_vehicle_config_key_e key, coms_mcu_eeprom_key_t *out)
{
    switch (key) {
    case VS_VEHICLE_CONFIG_AUTO_LOCK_MINUTES: *out = COMS_EEPROM_AUTO_LOCK_MINUTES; return 0;
    case VS_VEHICLE_CONFIG_POWER_SOUND: *out = COMS_EEPROM_POWER_SOUND; return 0;
    case VS_VEHICLE_CONFIG_RATED_VOLTAGE_DECI_V: *out = COMS_EEPROM_RATED_VOLTAGE; return 0;
    case VS_VEHICLE_CONFIG_UNIT_SYSTEM: *out = COMS_EEPROM_UNIT_SYSTEM; return 0;
    default: return -EINVAL;
    }
}

int vs_vehicle_control_request_can_status(void)
{
    int status = ready();
    return status != 0 ? status : result(coms_send_request_can_status());
}

int vs_vehicle_control_config_read(vs_vehicle_config_key_e key)
{
    coms_mcu_eeprom_key_t mapped;
    if (config_key(key, &mapped) != 0)
        return -EINVAL;
    int status = ready();
    return status != 0 ? status : result(coms_send_eeprom_read(mapped));
}

int vs_vehicle_control_config_write(vs_vehicle_config_key_e key, uint16_t value)
{
    coms_mcu_eeprom_key_t mapped;
    if (config_key(key, &mapped) != 0)
        return -EINVAL;
    if ((key == VS_VEHICLE_CONFIG_AUTO_LOCK_MINUTES && value > 255) ||
        ((key == VS_VEHICLE_CONFIG_POWER_SOUND || key == VS_VEHICLE_CONFIG_UNIT_SYSTEM) &&
         value > 1))
        return -EINVAL;
    int status = ready();
    return status != 0 ? status : result(coms_send_eeprom_write(mapped, value));
}

int vs_vehicle_control_power(uint8_t power_on)
{
    if (power_on > 1)
        return -EINVAL;
    int status = ready();
    return status != 0 ? status : result(coms_send_power_control(power_on));
}

int vs_vehicle_control_security(vs_vehicle_security_operation_e operation)
{
    coms_mcu_security_operation_t mapped;
    switch (operation) {
    case VS_VEHICLE_SECURITY_ARM: mapped = COMS_SECURITY_ARM; break;
    case VS_VEHICLE_SECURITY_DISARM: mapped = COMS_SECURITY_DISARM; break;
    case VS_VEHICLE_SECURITY_FIND_START: mapped = COMS_SECURITY_FIND_START; break;
    case VS_VEHICLE_SECURITY_FIND_STOP: mapped = COMS_SECURITY_FIND_STOP; break;
    default: return -EINVAL;
    }
    int status = ready();
    return status != 0 ? status : result(coms_send_security_control(mapped));
}

int vs_vehicle_control_drive(const vs_vehicle_drive_request_t *request)
{
    coms_mcu_drive_mode_t mapped;
    if (request == NULL || request->total_gear < 1 || request->total_gear > 15 ||
        request->headlight_on > 1)
        return -EINVAL;
    switch (request->drive_mode) {
    case VS_VEHICLE_DRIVE_ECO: mapped = COMS_DRIVE_MODE_ECO; break;
    case VS_VEHICLE_DRIVE_SPORT: mapped = COMS_DRIVE_MODE_SPORT; break;
    case VS_VEHICLE_DRIVE_NORMAL: mapped = COMS_DRIVE_MODE_NORMAL; break;
    default: return -EINVAL;
    }
    int status = ready();
    return status != 0 ? status : result(coms_send_vehicle_control(
        request->total_gear, mapped, request->target_gear, request->headlight_on));
}

int vs_vehicle_control_query_module_info(vs_vehicle_module_query_e query)
{
    coms_mcu_query_type_t mapped;
    switch (query) {
    case VS_VEHICLE_QUERY_MODULE_VERSION: mapped = COMS_QUERY_MODULE_VERSION; break;
    case VS_VEHICLE_QUERY_ICCID: mapped = COMS_QUERY_ICCID; break;
    case VS_VEHICLE_QUERY_IMEI: mapped = COMS_QUERY_IMEI; break;
    default: return -EINVAL;
    }
    int status = ready();
    return status != 0 ? status : result(coms_send_query_module_info(mapped));
}

int vs_vehicle_control_instrument_human_power(uint16_t human_power_w)
{
    int status = ready();
    return status != 0 ? status : result(coms_send_instrument_human_power(human_power_w));
}

int vs_vehicle_control_instrument_time(uint32_t total_ride_minutes, uint8_t max_shutdown_minutes)
{
    int status = ready();
    return status != 0 ? status : result(coms_send_instrument_time(total_ride_minutes,
                                                                max_shutdown_minutes));
}

int vs_vehicle_control_instrument_mileage_speed(uint32_t total_mileage_km,
                                               uint32_t trip_mileage_deci_km,
                                               uint16_t max_speed_deci_kmh)
{
    if (total_mileage_km > 0xFFFFFFu || trip_mileage_deci_km > 0xFFFFFFu)
        return -EINVAL;
    int status = ready();
    return status != 0 ? status : result(coms_send_instrument_mileage_speed(
        total_mileage_km, trip_mileage_deci_km, max_speed_deci_kmh));
}

int vs_vehicle_control_instrument_speed_maintenance(uint16_t average_speed_deci_kmh,
                                                   uint32_t maintenance_mileage_deci_km)
{
    if (maintenance_mileage_deci_km > 0xFFFFu)
        return -EINVAL;
    int status = ready();
    return status != 0 ? status : result(coms_send_instrument_speed_maintenance(
        average_speed_deci_kmh, maintenance_mileage_deci_km));
}
