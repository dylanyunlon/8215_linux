#ifndef ABI_TABLE_H
#define ABI_TABLE_H
#include <stddef.h>
typedef struct {
    const char *name;
    size_t value;
} abi_entry_t;
#ifdef __cplusplus
extern "C" {
#endif
const abi_entry_t *abi_mw_table(int *n);
const abi_entry_t *abi_engine_table(int *n);
#ifdef __cplusplus
}
#endif
#endif
