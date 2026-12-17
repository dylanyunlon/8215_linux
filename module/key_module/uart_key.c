#include <stdbool.h>
#include "uart_key.h"
#include "key_common.h"
#include "osal.h"

#define KEY_INPUT_QUEUE_LEN 32U
/* 长按判定阈值（毫秒）。 */
#define KEY_INPUT_LONG_MS 1000U
/* K1/K2 长按保持时，每满 1 秒补发一次长按事件，直到释放。 */
#define KEY_INPUT_REPEAT_MASK ((1U << KEY_INPUT_K1) | (1U << KEY_INPUT_K2))
/* 单次采样最多产生的事件数：K1/K2 长按保持时可能跨过多个 1s 边界。 */
#define KEY_INPUT_BATCH_MAX 4U

typedef struct {
    uint8_t key_id;
    bool pressed;
    /* 按下时刻；仅 pressed=true 时有效。 */
    uint64_t press_ms;
    /* 已投递的长按次数，K1/K2 用于判断下一个 1s 边界。 */
    uint32_t long_count;
} key_input_state_t;

/* 串口输入专用；与 key_common 的订阅表锁分离。队列发布后不再销毁。 */
static osal_mutex_t s_input_mutex = OSAL_MUTEX_INIT;
static osal_mq_t* s_input_queue = NULL;

static key_input_state_t s_key_state[6]; /* 下标即 key_input_id_e，0 号不用 */

static void* key_dispatch_thread(void* arg) {
    osal_mq_t* queue = (osal_mq_t*)arg;
    uint8_t event;
    for (;;) {
        if (osal_mq_recv(queue, &event, OSAL_WAIT_FOREVER) == OSAL_OK) {
            send_key_event(event);
        }
    }
    return NULL;
}

int key_input_init(void) {
    if (osal_mutex_lock(&s_input_mutex) != OSAL_OK) return -1;
    if (s_input_queue) {
        osal_mutex_unlock(&s_input_mutex);
        return 0;
    }

    osal_mq_t* queue = osal_mq_create(sizeof(uint8_t), KEY_INPUT_QUEUE_LEN);
    if (!queue) {
        osal_mutex_unlock(&s_input_mutex);
        return -1;
    }
    if (osal_thread_create(NULL, "key_dispatch", key_dispatch_thread, queue,
                           0, 0) != OSAL_OK) {
        osal_mq_delete(queue);
        osal_mutex_unlock(&s_input_mutex);
        return -1;
    }
    s_input_queue = queue;
    osal_mutex_unlock(&s_input_mutex);
    return 0;
}

/* 按键到 key_common 事件的映射；UP/DOWN 语义与 adc_key 的 MODE 保留一致。 */
static int key_input_short_event(uint8_t key_id, uint8_t* event) {
    switch (key_id) {
        case KEY_INPUT_K1: *event = UP_KEY_SHORT_PR; break;
        case KEY_INPUT_K2: *event = DOWN_KEY_SHORT_PR; break;
        case KEY_INPUT_K3: *event = SET_KEY_SHORT_PR; break;
        case KEY_INPUT_K4: *event = BACK_KEY_SHORT_PR; break;
        case KEY_INPUT_K5: *event = ENTER_KEY_SHORT_PR; break;
        default: return -1;
    }
    return 0;
}

static int key_input_long_event(uint8_t key_id, uint8_t* event) {
    switch (key_id) {
        case KEY_INPUT_K1: *event = UP_KEY_LONG_PR; break;
        case KEY_INPUT_K2: *event = DOWN_KEY_LONG_PR; break;
        case KEY_INPUT_K3: *event = SET_KEY_LONG_PR; break;
        case KEY_INPUT_K4: *event = BACK_KEY_LONG_PR; break;
        case KEY_INPUT_K5: *event = ENTER_KEY_LONG_PR; break;
        default: return -1;
    }
    return 0;
}

/* 非阻塞投递到分发队列：0 成功，1 队列满丢弃，-1 未初始化。 */
static int key_input_post(uint8_t event) {
    if (osal_mutex_lock(&s_input_mutex) != OSAL_OK) return -1;
    osal_mq_t* queue = s_input_queue;
    osal_mutex_unlock(&s_input_mutex);
    if (!queue) return -1;

    /* 不同步打日志、不回退到同步回调，避免占用串口解析线程。 */
    int ret = osal_mq_send(queue, &event, 0);
    if (ret == OSAL_OK) return 0;
    return ret == OSAL_TIMEOUT ? 1 : -1;
}

int key_input_event(uint8_t key_id, uint8_t action) {
    if (key_id < KEY_INPUT_K1 || key_id > KEY_INPUT_K5) return -1;
    if (action != KEY_INPUT_RELEASED && action != KEY_INPUT_PRESSED) return -1;
    if (osal_mutex_lock(&s_input_mutex) != OSAL_OK) return -1;
    if (!s_input_queue) {
        osal_mutex_unlock(&s_input_mutex);
        return -1;
    }
    osal_mutex_unlock(&s_input_mutex);

    key_input_state_t* state = &s_key_state[key_id];
    uint64_t now_ms = osal_tick_ms();
    uint8_t events[KEY_INPUT_BATCH_MAX];
    uint8_t count = 0;

    if (action == KEY_INPUT_PRESSED) {
        if (state->pressed) return 0; /* 重复按下：不重启计时 */
        state->pressed = true;
        state->press_ms = now_ms;
        state->long_count = 0;
        return 0;
    }

    if (!state->pressed) return 0; /* 未按下的释放：忽略 */

    /* 按住时长的长按次数（held 已由批量上限约束，不会巨量连发）；
     * K3～K5 只允许 1 次。 */
    uint32_t held = (uint32_t)(now_ms - state->press_ms);
    if (held < KEY_INPUT_LONG_MS) {
        uint8_t event;
        if (key_input_short_event(key_id, &event) != 0) return -1;
        events[count++] = event;
    } else {
        /* 按下期间应达到的长按次数；K3～K5 只允许 1 次。 */
        uint32_t expect = held / KEY_INPUT_LONG_MS;
        if (!(KEY_INPUT_REPEAT_MASK & (1U << key_id)) && expect > 1U) expect = 1U;
        while (state->long_count < expect && count < KEY_INPUT_BATCH_MAX) {
            uint8_t event;
            if (key_input_long_event(key_id, &event) != 0) break;
            events[count++] = event;
            state->long_count++;
        }
    }

    /* 释放即清空计时状态，释放后须重新按下才开启下一次按键事件。 */
    state->pressed = false;
    state->press_ms = 0;
    state->long_count = 0;

    int result = 0;
    for (uint8_t i = 0; i < count; i++) {
        if (key_input_post(events[i]) == 1) result = 1;
    }
    return result;
}
