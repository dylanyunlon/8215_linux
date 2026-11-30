#ifndef HCN_MUSIC_COMPAT_AWTK_H
#define HCN_MUSIC_COMPAT_AWTK_H

#define HCN_MUSIC_SHIM 1

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef int ret_t;
#define RET_OK      0
#define RET_FAIL    1
#define RET_REMOVE  2
#define RET_REPEAT  3

#define TK_INVALID_ID 0
#ifndef TRUE
#define TRUE  1
#endif
#ifndef FALSE
#define FALSE 0
#endif

typedef struct _idle_info_t  { void *ctx; } idle_info_t;
typedef struct _timer_info_t { void *ctx; uint32_t id; } timer_info_t;

typedef ret_t (*idle_func_t)(const idle_info_t *idle);
typedef ret_t (*timer_func_t)(const timer_info_t *timer);

ret_t    idle_queue(idle_func_t func, void *ctx);
uint32_t timer_add(timer_func_t func, void *ctx, uint32_t interval_ms);
ret_t    timer_remove(uint32_t id);

void music_mainloop_poll(void);
void music_mainloop_deinit(void);
int  music_mainloop_pending(void);

#ifdef __cplusplus
}
#endif
#endif
