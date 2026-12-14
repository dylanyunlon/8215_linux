#ifndef __DEV_CONFIG_H__
#define __DEV_CONFIG_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stdio.h>
#include <stdint.h>

#define APP_VERSION_HEAD "HCN_8215E_01_"
#define MANUFACTURER_NAME "HCN"
#define CUSTMOER_NAME "HCN"
#define CAR_MODEL "8215E"
#define CONFIG_PARAM_VER "v001"
#define CAR_SUB_MODEL "01"
#define UI_VERSION "V1.0.0"

#define GPIO_LIGHT_ENABLE 0

/* ---------- 背光亮度调节(module/backlight, 走 hal_bl) ----------
 * 1=启用；0=关闭。可用外部 -D 覆盖（如 make CFLAGS+=-DMW_BL_PWM_ENABLE=1） */
#ifndef MW_BL_PWM_ENABLE
#define MW_BL_PWM_ENABLE 1
#endif

/* ---------- 背光 PWM 通道（hal_pwm 板级语义）---------- */
#ifndef MW_LCD_PWM_CH
#define MW_LCD_PWM_CH 0
#endif

#define MW_SET_PARAM_ENABLE 1

/* ---------- 看门狗+线程心跳(module/watchdog) ----------
 * 1=启用（硬件狗不可用自动退化为纯软件监测）
 * 0=关闭：mw_watchdog_* 变空转内联桩（调用点无需 #if），注册表 off */
#ifndef MW_WATCHDOG_ENABLE
#define MW_WATCHDOG_ENABLE 1
#endif

/* ---------- 按键(key_module)板级配置 ----------
 * ADC 模式(MW_KEY_USE_GPIO=0)：MW_ADC_KEY_CHANNEL 一路电压梯，
 *   窗口表(UP/DOWN/ENTER/BACK_AD)在 adc_key.c。
 * GPIO 模式(MW_KEY_USE_GPIO=1)：每键一个 GPIO（hal_gpio 逻辑名），
 *   按下电平 = MW_KEY_GPIO_ACTIVE_LEVEL。
 */
#ifndef MW_ADC_KEY_ENABLE
#define MW_ADC_KEY_ENABLE 0
#endif
#ifndef MW_ADC_KEY_CHANNEL
#define MW_ADC_KEY_CHANNEL 0 /* ADC 通道号（板级语义）*/
#endif
#ifndef MW_KEY_USE_GPIO
#define MW_KEY_USE_GPIO 0 /* 1=GPIO 独立按键；0=ADC 电压梯按键 */
#endif
#ifndef MW_KEY_GPIO_ACTIVE_LEVEL
#define MW_KEY_GPIO_ACTIVE_LEVEL 0 /* GPIO 模式按下电平：0=低 */
#endif

#ifndef MW_KEY_GPIO_UP
#define MW_KEY_GPIO_UP "PG.0"
#endif
#ifndef MW_KEY_GPIO_DOWN
#define MW_KEY_GPIO_DOWN "PG.1"
#endif
#ifndef MW_KEY_GPIO_ENTER
#define MW_KEY_GPIO_ENTER "PG.2"
#endif
#ifndef MW_KEY_GPIO_BACK
#define MW_KEY_GPIO_BACK "PG.3"
#endif

#ifndef MW_LIGHT_SENSOR_ENABLE
#define MW_LIGHT_SENSOR_ENABLE 1
#endif
#ifndef MW_LIGHT_ADC_CHANNEL
#define MW_LIGHT_ADC_CHANNEL 2
#endif
#ifndef MW_LIGHT_SYSFS_PATH
#define MW_LIGHT_SYSFS_PATH "/sys/devices/platform/light_sensor/raw"
#endif
#ifndef MW_LIGHT_SAMPLE_MS
#define MW_LIGHT_SAMPLE_MS 250
#endif
#ifndef MW_LIGHT_VERY_DARK_MAX
#define MW_LIGHT_VERY_DARK_MAX 20
#endif
#ifndef MW_LIGHT_DARK_MAX
#define MW_LIGHT_DARK_MAX 50
#endif
#ifndef MW_LIGHT_NORMAL_MAX
#define MW_LIGHT_NORMAL_MAX 100
#endif
#ifndef MW_LIGHT_BRIGHT_MAX
#define MW_LIGHT_BRIGHT_MAX 200
#endif
#ifndef MW_LIGHT_LEVEL_HYSTERESIS
#define MW_LIGHT_LEVEL_HYSTERESIS 2
#endif
#ifndef MW_LIGHT_NIGHT_MAX
#define MW_LIGHT_NIGHT_MAX 40
#endif
#ifndef MW_LIGHT_DAY_MIN
#define MW_LIGHT_DAY_MIN 60
#endif
#ifndef MW_LIGHT_MODE_HOLD_MS
#define MW_LIGHT_MODE_HOLD_MS 0
#endif


/* ---------- CAN 模块(module/can_module) ----------
 * MW_CAN_MODULE_ENABLE  : 1=启用(编译进库, mw_init 拉起收发线程)
 * MW_CAN_DEV_NAME       : hal_can 通道名(Linux 映射 SocketCAN 接口名)
 * MW_CAN_BAUD           : 波特率(仅诊断输出; Linux 由内核侧 iproute2 配置)
 * MW_CAN_STB_ENABLE     : 收发器 STB 引脚控制(经 hal_gpio 逻辑名拉低)
 * MW_CAN_MILE_MSG_ENABLE: 0x776~0x779 里程/清 EEPROM 报文
 *   (依赖 storage_param2 与 UART 下发命令模块; 未启用时默认关闭,
 *    报文解析逻辑已就位)
 */
#ifndef MW_CAN_MODULE_ENABLE
#define MW_CAN_MODULE_ENABLE 0
#endif
#ifndef MW_CAN_DEV_NAME
#define MW_CAN_DEV_NAME "can0"
#endif
#ifndef MW_CAN_BAUD
#define MW_CAN_BAUD 500000
#endif
#ifndef MW_CAN_STB_ENABLE
#define MW_CAN_STB_ENABLE 0
#endif
#ifndef MW_CAN_STB_PIN
#define MW_CAN_STB_PIN "CAN_STB"
#endif
#ifndef MW_CAN_MILE_MSG_ENABLE
#define MW_CAN_MILE_MSG_ENABLE 0
#endif


/* ---------- 存储插拔消息(module/msg_manage) ----------
 * MW_MSG_MANAGE_ENABLE  : 1=启用(/proc/mounts 轮询 worker 线程)
 * MW_MSG_POLL_MS        : 轮询周期(ms)
 * MW_MSG_MAX_DEVS       : 快照表最大跟踪条目数(分区数)
 * MW_MSG_MOUNT_PREFIXES : 关注挂载点前缀列表(逗号分隔字符串，默认 /media/ /mnt/ /sdcard/ /storage/)
 */
#ifndef MW_MSG_MANAGE_ENABLE
#define MW_MSG_MANAGE_ENABLE 1
#endif
#ifndef MW_MSG_POLL_MS
#define MW_MSG_POLL_MS 500
#endif
#ifndef MW_MSG_MAX_DEVS
#define MW_MSG_MAX_DEVS 8
#endif
#ifndef MW_MSG_MOUNT_PREFIXES
///< ATCMountService 实际挂在 /media/(udisk*/ext_sdcard*)，兼容 /mnt/ 等传统路径 
#define MW_MSG_MOUNT_PREFIXES "/media/", "/mnt/", "/sdcard/", "/storage/"
#endif

/* ---------- 里程保养提醒(module/maintence) ----------
 * MW_MILEAGE_MAINTENCE_ENABLE: 1=启用(轮询线程计算剩余保养里程)
 * MW_MAINT_POLL_MS            : 里程轮询周期(ms)
 * MW_MAINT_FIRST_KM           : 首保间隔(km，保养次数=0 时)
 * MW_MAINT_NEXT_KM            : 常规保养间隔(km)
 */
#ifndef MW_MILEAGE_MAINTENCE_ENABLE
#define MW_MILEAGE_MAINTENCE_ENABLE 0
#endif
#ifndef MW_MAINT_POLL_MS
#define MW_MAINT_POLL_MS 1000
#endif
#ifndef MW_MAINT_FIRST_KM
#define MW_MAINT_FIRST_KM 1000
#endif
#ifndef MW_MAINT_NEXT_KM
#define MW_MAINT_NEXT_KM 3000
#endif

/* ---------- MCU 通信(module/coms_mcu) ----------
 * 定位: 恒晨 $$ 帧/BCC 协议通信框架(业务命令具体化)。两宏定全局:
 * MW_MCU_COM_ENABLE    : 总开关 1=启用(编译进库, mw_init 拉起线程)
 * MW_MCU_COM_TRANSPORT : 传输选择 0=UART 1=SPI(编译期确定, 参数组随之关联)
 *   UART: 从机主动流式上报, rx 线程滑窗组帧(对齐《恒晨两轮车仪表soc与mcu
 *         通信协议》), 周期握手心跳; 生效参数组 MW_MCU_COM_UART_*。
 *   SPI : 板=主机/MCU=从机(GD32L235RBT6, MODE0)。从机拉低门铃 GPIO(低有效)
 *         -> 主机发通用请求帧(cmd 0x4000) -> 从机单次最多上报 4 帧,
 *         每帧 payload 最大 1024B; 帧头第 2 字节 0x24 的 bit7:
 *         1(0xA4)=还有数据, 0(0x24)=最后一包。无自主心跳, 首个有效帧判活;
 *         生效参数组 MW_MCU_COM_SPI_*。设备节点、门铃 GPIO 和时钟
 *         按实际板级配置。
 * 缓冲容量: 静态消息池/队列(两种传输共用同一组)。
 */
#ifndef MW_MCU_COM_ENABLE
#define MW_MCU_COM_ENABLE 1
#endif
#ifndef MW_MCU_COM_TRANSPORT
#define MW_MCU_COM_TRANSPORT 0
#endif
#ifndef MW_MCU_COM_UART_DEV
#define MW_MCU_COM_UART_DEV "/dev/ttyMT1" /* 调试期改用串口2(开发板已引出); 打板后改回真 MCU 口 */
#endif
#ifndef MW_MCU_COM_UART_BAUD
#define MW_MCU_COM_UART_BAUD 115200
#endif
#ifndef MW_MCU_COM_UART_BITS
#define MW_MCU_COM_UART_BITS 8
#endif
#ifndef MW_MCU_COM_UART_PARITY
#define MW_MCU_COM_UART_PARITY 0
#endif
#ifndef MW_MCU_COM_UART_STOPS
#define MW_MCU_COM_UART_STOPS 1
#endif
#ifndef MW_MCU_COM_UART_FLOWCTL
#define MW_MCU_COM_UART_FLOWCTL 0
#endif
#ifndef MW_MCU_COM_SPI_DEV
#define MW_MCU_COM_SPI_DEV "/dev/spidev0.0" /* hal_spi 按名直开, 必须带 /dev/ 前缀 */
#endif
#ifndef MW_MCU_COM_SPI_MODE
#define MW_MCU_COM_SPI_MODE 0
#endif
#ifndef MW_MCU_COM_SPI_BITS
#define MW_MCU_COM_SPI_BITS 8
#endif
#ifndef MW_MCU_COM_SPI_SPEED_HZ
#define MW_MCU_COM_SPI_SPEED_HZ 1000000
#endif
#ifndef MW_MCU_COM_SPI_READY_GPIO
#define MW_MCU_COM_SPI_READY_GPIO ""  /* 门铃 GPIO 名(低有效); 空=按定时轮询 */
#endif
#ifndef MW_MCU_COM_SPI_GEN_REQ_CMD
#define MW_MCU_COM_SPI_GEN_REQ_CMD 0x4000 /* SPI 通用请求帧 cmd */
#endif
#ifndef MW_MCU_COM_SPI_MAX_FRAMES
#define MW_MCU_COM_SPI_MAX_FRAMES 4   /* 单次请求从机最多上报帧数 */
#endif
#ifndef MW_MCU_COM_SPI_POLL_MS
#define MW_MCU_COM_SPI_POLL_MS 50     /* 无门铃时 SPI 轮询排空周期 */
#endif
#ifndef MW_MCU_COM_MSG_POOL_SIZE
#define MW_MCU_COM_MSG_POOL_SIZE 64
#endif
#ifndef MW_MCU_COM_QUEUE_LEN
#define MW_MCU_COM_QUEUE_LEN 32
#endif
#ifndef MW_MCU_COM_RX_QUEUE_LEN
#define MW_MCU_COM_RX_QUEUE_LEN 32
#endif
#ifndef MW_MCU_COM_MSG_MAX_LEN
#define MW_MCU_COM_MSG_MAX_LEN 1040 /* SPI: payload<=1024, 帧总长<=1034, 留余量 */
#endif
#ifndef MW_MCU_COM_MSG_MIN_LEN
#define MW_MCU_COM_MSG_MIN_LEN 10
#endif
#ifndef MW_MCU_COM_HB_PERIOD_MS
#define MW_MCU_COM_HB_PERIOD_MS 100000
#endif
#ifndef MW_MCU_COM_HB_MAX_RETRY
#define MW_MCU_COM_HB_MAX_RETRY 5
#endif

/* ---------- ARM2 核间通信(module/dualarm) ----------
 * 定位: ARM1(Linux)<->ARM2(FreeRTOS) 16B 寄存器消息收发门面。
 * MW_ARM2_COM_ENABLE   : 总开关 1=启用(编译进库, mw_init 拉起三线程)
 * MW_ARM2_COM_DEV      : /dev/dualarm-dev
 * MW_ARM2_COM_RX_MODULE: receive 侧消费的 module id。单消费者语义:
 *   HWGetMessage 读并清 group, 同一 group 只能一个消费者。8215E 上所有可收
 *   group(AEC/BOOTANIMATION/ARM2SYSTEMSERVICE)均被内核 ISR 占用, 故默认
 *   0xFF(哨兵=不接收, rx 线程只保活)。
 *   可收值: 0=AEC 2=BOOTANIMATION 3=ARM2SYSTEMSERVICE (1=BCAR 不可收,
 *   HWGetMessage 未实现)。设值前确认目标 group 的内核消费者已停。
 * 不接管 panic/shutdown/心跳/resume-拉起(留内核 arm2system_service)。
 */
#ifndef MW_ARM2_COM_ENABLE
#define MW_ARM2_COM_ENABLE 0
#endif
#ifndef MW_ARM2_COM_DEV
#define MW_ARM2_COM_DEV "/dev/dualarm-dev"
#endif
#ifndef MW_ARM2_COM_RX_MODULE
#define MW_ARM2_COM_RX_MODULE 0xFFu  /* 哨兵: 不收(8215E 默认) */
#endif
#ifndef MW_ARM2_COM_RECV_TIMEOUT_MS
#define MW_ARM2_COM_RECV_TIMEOUT_MS 100u  /* rx 单次 recv 超时(驱动 tick) */
#endif
#ifndef MW_ARM2_COM_MSG_POOL_SIZE
#define MW_ARM2_COM_MSG_POOL_SIZE 64
#endif
#ifndef MW_ARM2_COM_QUEUE_LEN
#define MW_ARM2_COM_QUEUE_LEN 32
#endif
#ifndef MW_ARM2_COM_RX_QUEUE_LEN
#define MW_ARM2_COM_RX_QUEUE_LEN 32
#endif


/* ---------- 在线语音指令(module/voice) ----------
 * 定位: 独立串口接收语音识别模块发的"文档 ID 字符串"操作码("N01"等),
 * 查 voice_cmd 语义表映射到 功能域/Intent, 统一 event_cb 抛宿主。
 * 当前只接收并语义化, 不调用具体功能模块。
 * MW_VOICE_ENABLE : 总开关 1=启用(编译进库, mw_init 拉起 rx 线程)
 * MW_VOICE_UART_DEV: 语音识别串口节点；空串=不启动，节点由板级配置提供。
 *   (注意: 勿与 kernel console(ttyMT0) 冲突, 建议用独立 UART)
 * MW_VOICE_ID_MAX_LEN: 单个操作码 ID 最大长度("AI01"=4, 留余量)
 */
#ifndef MW_VOICE_ENABLE
#define MW_VOICE_ENABLE 0
#endif
#ifndef MW_VOICE_UART_DEV
#define MW_VOICE_UART_DEV ""     /* 未配置时不启动 */
#endif
#ifndef MW_VOICE_UART_BAUD
#define MW_VOICE_UART_BAUD 115200
#endif
#ifndef MW_VOICE_UART_BITS
#define MW_VOICE_UART_BITS 8
#endif
#ifndef MW_VOICE_UART_PARITY
#define MW_VOICE_UART_PARITY 0
#endif
#ifndef MW_VOICE_UART_STOPS
#define MW_VOICE_UART_STOPS 1
#endif
#ifndef MW_VOICE_UART_FLOWCTL
#define MW_VOICE_UART_FLOWCTL 0
#endif
#ifndef MW_VOICE_ID_MAX_LEN
#define MW_VOICE_ID_MAX_LEN 8
#endif


/* ---------- 场景音效引擎(module/sound_effect) ----------
 * 定位: 由触发事件播放本地音效文件。事件→音效映射 + 优先级打断,
 * 实际播放交宿主 sound_playback_cb(SDK 音频服务)。
 * MW_SOUND_ENABLE : 总开关 1=启用(编译进库)
 */
#ifndef MW_SOUND_ENABLE
#define MW_SOUND_ENABLE 0
#endif


/* ---------- 消息通知服务(module/notify) ----------
 * 定位: 统一消息队列(来源:系统/功能/生态)+优先级+5s 展示策略。
 * 各业务模块 notify_post 投递, UI 拉取/订阅显示; 5s 消失由 UI, 本模块
 * notify_cleanup_expired 兜底清理。
 * MW_NOTIFY_ENABLE        : 总开关 1=启用(编译进库)
 * MW_NOTIFY_QUEUE_LEN     : 环形队列容量
 * MW_NOTIFY_TEXT_MAX      : 单条消息文本最大长(含\0)
 * MW_NOTIFY_TTL_MS_DEFAULT: 默认展示时长(5s)
 */
#ifndef MW_NOTIFY_ENABLE
#define MW_NOTIFY_ENABLE 0
#endif
#ifndef MW_NOTIFY_QUEUE_LEN
#define MW_NOTIFY_QUEUE_LEN 16
#endif
#ifndef MW_NOTIFY_TEXT_MAX
#define MW_NOTIFY_TEXT_MAX 64
#endif
#ifndef MW_NOTIFY_TTL_MS_DEFAULT
#define MW_NOTIFY_TTL_MS_DEFAULT 5000
#endif


/* ---------- 故障管理(module/fault_manage) ----------
 * 定位: MCU 上报故障码登记/一二级(红/黄)分级/清除/查询; 联动 notify+音效。
 * 数据源 coms_parse 发布 VEH_FAULT_CODE/VEH_FAULT_LEVEL。
 * MW_FAULT_MANAGE_ENABLE : 总开关 1=启用(编译进库)
 * MW_FAULT_MANAGE_MAX    : 活跃故障表容量
 */
#ifndef MW_FAULT_MANAGE_ENABLE
#define MW_FAULT_MANAGE_ENABLE 1
#endif
#ifndef MW_FAULT_MANAGE_MAX
#define MW_FAULT_MANAGE_MAX 8
#endif

/* ---------- DVR(module/dvr) ---------- */
#ifndef MW_DVR_ENABLE
#define MW_DVR_ENABLE 1
#endif

/* ---------- 收音(module/radio) ---------- */
#ifndef MW_RADIO_ENABLE
#define MW_RADIO_ENABLE 1
#endif

#ifdef __cplusplus
}
#endif

#endif /* __DEV_CONFIG_H__ */
