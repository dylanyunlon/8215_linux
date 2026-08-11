#include "dev_state.h"
#include "vehicle_param.h"
#include "mw_log.h"
#include "gpio_light.h"
#include "dev_config.h"

#if GPIO_LIGHT_ENABLE

///< io 刷新周期
#define VEH_IO_CHECK_PERIOD (100)

///< gpio探测脚
#define VEH_LEFT_TURN_DET_GPIO  ("PD.7")
#define VEH_RIGHT_TURN_DET_GPIO ("PD.6")
#define VEH_HEAD_LIGHT_DET_GPIO ("PD.5")
#if !NFC_ENABLE
#define VEH_DAY_RUN_LIGHT_GPIO  ("PD.4")
#endif

#ifndef MW_CARLINK_EC_ENABLE
#define VEH_GB_T_DET_GPIO       ("PB.11")
#endif

static rt_thread_t g_gpio_light_tid = RT_NULL;

typedef struct {
    const char *pin_name;
    uint32_t pin;
} gpio_ctrl_t;

#ifdef GPIO_FILTER_ENABLE

///< gpio过滤时间值
#define GPIO_FILTER_TIME (300)

///< gpio过滤计数值
#define GPIO_FILTER_CNT(period) (GPIO_FILTER_TIME / period)

static uint8_t gpio_last_value[6] = {0};
static uint8_t gpio_count[6] = {0};
#endif

static gpio_ctrl_t pin_ctrl[5] = {
    [0] = {VEH_LEFT_TURN_DET_GPIO, 0},
    [1] = {VEH_RIGHT_TURN_DET_GPIO, 0},
    [2] = {VEH_HEAD_LIGHT_DET_GPIO, 0},
#if !NFC_ENABLE
    [3] = {VEH_DAY_RUN_LIGHT_GPIO, 0},
#endif

#ifndef MW_CARLINK_EC_ENABLE
    [4] = {VEH_GB_T_DET_GPIO, 0},
#endif
};

static void set_frame_light(uint32_t pin, int value) {
     if (pin == pin_ctrl[0].pin) {
        vehicle_set_data(VEH_INDICATOR_TURN_LEFT, !value);
     } else if (pin == pin_ctrl[1].pin) {
        vehicle_set_data(VEH_INDICATOR_TURN_RIGHT, !value);
     } else if (pin == pin_ctrl[2].pin) {
        vehicle_set_data(VEH_LIGHT_HIGH_BEAM, !value);
     } 
#if !NFC_ENABLE
     else if (pin == pin_ctrl[3].pin) {
        vehicle_set_data(VEH_AUTO_HEADLIGH, !value);
     } 
#endif

#ifndef MW_CARLINK_EC_ENABLE
     else if (pin == pin_ctrl[4].pin) {
        vehicle_set_data(VEH_LIGHT_GB, !value);
     }  
#endif
}

/**
 * @brief  检测外框灯
 * @param  pin IO编号
 * @param  io_index 过滤io序号
 * @param  is_filter 是否需要进行io过滤
 * @return none
 */
static void check_frame_light(uint32_t pin, int io_index, bool is_filter) {
    int value = rt_pin_read(pin);

    if (is_filter) {
        if (gpio_last_value[io_index] == value) {
            if (gpio_count[io_index] >= GPIO_FILTER_CNT(VEH_IO_CHECK_PERIOD)) {
                if (get_check_self_state() == CHECK_SELF_STATE_SUCCESS) {
                    set_frame_light(pin, value);
                }
            } else {
                gpio_count[io_index] += 1;
            }
        } else {
            gpio_last_value[io_index] = value;
            gpio_count[io_index] = 1;
        }
    } else {
        if (get_check_self_state() != CHECK_SELF_STATE_SUCCESS) {
            return;
        }

        set_frame_light(pin, value);
    }
}

static void scan_frame_light(void) {
      for (uint8_t i = 0; i < 5; i++) {    
#if NFC_ENABLE
        if (i == 3) {
            continue;
        }
#endif

#ifdef MW_CARLINK_EC_ENABLE
        if (i == 4) {
            continue;
        }
#endif
        check_frame_light(pin_ctrl[i].pin, i, false);
    }
}

static void set_light_gpio_input(void) {
    for (uint8_t i = 0; i < 5; i++) {
#if NFC_ENABLE
        if (i == 3) {
            continue;
        }
#endif

#ifdef MW_CARLINK_EC_ENABLE
        if (i == 4) {
            continue;
        }
#endif
        pin_ctrl[i].pin = rt_pin_get(pin_ctrl[i].pin_name);
        rt_pin_mode(pin_ctrl[i].pin, PIN_MODE_INPUT);
    }
}

static void gpio_control_thread(void *parameter) {
    set_light_gpio_input();

    while (1) {
        rt_thread_mdelay(VEH_IO_CHECK_PERIOD);
        scan_frame_light();
    }
}

int light_gpio_init(void) {
    g_gpio_light_tid = rt_thread_create("gpio_control_thread",
                           gpio_control_thread,
                           RT_NULL, 2048,
                           12, 10);
    if (g_gpio_light_tid != RT_NULL) {
        rt_thread_startup(g_gpio_light_tid);
    } else {
        rt_log_error("create can_rx thread failed!\n");
        return -1;
    }
    rt_log_info("gpio light init success!\n");

    return 0;
}

/* 休眠前清理: 仅需删除轮询线程, 没有中断/外设需要释放.
 * 引脚保持 INPUT 模式即可 (无内部上下拉切换需求, 由外部驱动决定电平). */
void light_gpio_sleep(void) {
    if (g_gpio_light_tid != RT_NULL) {
        rt_thread_delete(g_gpio_light_tid);
        g_gpio_light_tid = RT_NULL;
        rt_log_info("light gpio sleep: poll thread deleted\n");
    }
}

#endif
