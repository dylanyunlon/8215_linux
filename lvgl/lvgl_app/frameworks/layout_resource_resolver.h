/**
 * @file layout_resource_resolver.h
 * @brief Application resource resolution for layout text, font and image tokens.
 */

#ifndef LAYOUT_RESOURCE_RESOLVER_H
#define LAYOUT_RESOURCE_RESOLVER_H

#include "ui_layout.h"

#ifdef __cplusplus
extern "C" {
#endif

const ui_layout_resolver_t *hcn_layout_resource_resolver(void);
void hcn_layout_resource_resolver_register(void);

#ifdef __cplusplus
}
#endif

#endif /* LAYOUT_RESOURCE_RESOLVER_H */
