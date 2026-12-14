/**
 * @file vehicle_services_mock.h
 * @brief 车辆信号模拟源生命周期与快照查询，仅供服务门面使用。
 */

#ifndef VEHICLE_SERVICES_MOCK_H
#define VEHICLE_SERVICES_MOCK_H

#include <stdbool.h>
#include <stdint.h>

#include "../vehicle_services.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*vs_mock_emit_fn)(vs_signal_e id, int32_t value);

/* Starts the mock source when HCN_VS_MOCK is truthy. Returns true when the
 * mock is (already) active, false when it is disabled or cannot start. */
bool vs_mock_start(vs_mock_emit_fn emit);

/* Stops the mock thread. Safe to call when mock is disabled. */
void vs_mock_stop(void);

/* Returns the current mock value. False when mock is disabled or id is
 * outside VS_SIGNAL_*. */
bool vs_mock_get(vs_signal_e id, int32_t *out);

#ifdef __cplusplus
}
#endif

#endif /* VEHICLE_SERVICES_MOCK_H */
