# vehicle_services

VS 是 application 与中间件之间的服务边界，与 application、middleware 同级。设备源码对应 `source/vendor/hcn/vehicle_services`。

## 目录

```text
vehicle_services.c/.h   系统引导、设备后端、聚合公共入口
events/                 条件变量唤醒、合并任务与一次性到期调度
signal/                 信号字典、后端映射、读取及多订阅派发
vehicle_event/          MCU 执行结果/充电器故障 FIFO、多订阅及溢出统计
vehicle_control/        MCU 业务下发命令、参数校验及类型转换
settings/               持久化设置键、范围检查、错误分类及成功写入通知
time/                   共享分钟时钟源及消费线程通知
audio/                  音频公共契约、焦点、音源路由与 PCM 策略
radio/                  收音服务
dvr/                    DVR 服务
media/                  媒体会话、音乐/目录/歌词/封面契约及平台装配表
bluetooth/              连接、通话、电话簿/通话记录及消费线程通知
navigation/             导航值快照与导航设备名
projection/             CarPlay 状态/显示请求、亿连 URL/视频能力
tests/                  公共核心、真实门面 + mock MW 和音频测试
```

当前改造进度、修改前后代码、补丁与验证范围见 [VS 标准化改造](../application/docs/vs-standardization.md)。

## 公共入口

| 范围 | 接口 |
| --- | --- |
| 系统引导 | `vs_boot`，仅引导底层共享服务 |
| 信号服务生命周期 | `vs_init`、`vs_deinit`，init 包含 boot，deinit 不销毁共享中间件 |
| 能力查询 | `vs_has_capability`，表示编译支持，不表示硬件在线 |
| 信号 | `vs_signal_read`、`vs_signal_get`、`vs_signal_descriptor` |
| 多订阅 | `vs_signal_subscribe`、`vs_signal_unsubscribe`、`vs_signal_dispatch` |
| 车辆事件 | `vs_vehicle_event_subscribe/unsubscribe/get_stats`，UI 线程 FIFO 通知 |
| 车辆控制 | `vs_vehicle_control_*`，封装 11 个 `coms_send_*` 业务接口 |
| 设置 | `vs_setting_read`、`vs_setting_write`、`vs_usr_param_ready` |
| 设置通知 | `vs_setting_subscribe`、`vs_setting_unsubscribe`、`vs_setting_dispatch` |
| 分钟时钟 | `vs_datetime_get`、`vs_datetime_subscribe`、`vs_datetime_unsubscribe`、`vs_datetime_dispatch` |
| 设置简便入口 | `vs_unit_*`、`vs_theme_mode_*`、`vs_language_*` |
| 语义写命令 | `vs_ota_page_set`、`vs_mileage_change_ack` |
| 日期、光感、背光 | `vs_datetime_get/set`、`vs_light_status_get`、`vs_brightness_*` |
| 设备与存储 | `vs_soc_version`、`vs_key_cb_set`、`vs_boot_anim_*`、`vs_check_self_*`、`vs_storage_get_mounts`、`vs_arm2_*` |
| 音频、收音、DVR | 对应 audio/、radio/、dvr/ 的公共头 |
| 媒体会话 | vs_media_select/selected/supports、vs_media_poll、vs_media_subscribe/unsubscribe |
| 本地/蓝牙音乐及封面 | media/ 下的 vs_music_*、vs_bt_music_*、vs_media_art_* |
| 蓝牙连接/通话/PBAP | bluetooth/ 下的 vs_bt_*；异步启动、快照、命令、订阅及 poll |
| 导航与投屏 | vs_navigation_*、vs_carplay_*、vs_mirror_* |

原 `vs_get/set(int)`、`vs_usr_param_get/set(int,void*)`、单订阅 API 和始终返回 NOTINIT 的 `vs_bt_*` 占位入口已移除。实际蓝牙 SDK 仍在 `application/adapters/bt`；媒体和连接/通话/电话簿页面均已改用 VS 公共契约，SDK hooks、类型转换及焦点桥归应用 port 装配。新 vs_bt_* 是已装配后端驱动的接口，不是原先的恒定失败占位。

媒体后端由应用装配入口在创建页面前注册，核心不反向依赖 application。后端变化提交事件并唤醒 UI，执行器仅在媒体任务就绪时调用 vs_media_poll 派发状态；封面对象必须在页面销毁时先释放，再调用 vs_media_deinit。vs_media_supports 表示已注册的能力，不能代替硬件在线状态。

来源线程投递状态并调用 `vs_events_raise()` 唤醒 UI。进程入口统一执行 `hcn_service_events_process()`，再使用 `hcn_service_events_wait(lv_timer_handler())` 的等效三步循环等待来源事件或 LVGL 最近到期任务；不再创建 5ms 服务轮询定时器。业务页面只订阅，具体域的 dispatch/poll 由执行器在 UI 线程按事件调用；订阅/注销/派发/init/deinit 在同一消费线程串行调用。最多 8 个独立订阅，同一信号合并为最新值，不能代替不可丢失的事件队列。具体参数、所有权、线程与返回值以头文件为准。

设置写入成功主动提交设置任务。分钟时钟使用一次性分钟边界到期任务，校时成功主动提交时钟任务；不再每轮读取 time(NULL)。设置成功写入后按键合并派发，失败不通知；分钟时钟没有独立线程/页面定时器，无订阅时不读取时钟，有订阅时按系统分钟边界安排下一次通知。两类订阅也各支持 8 个独立句柄，首次数据由调用方先订阅再读取快照。statusbar 的 Model/置脏/呈现流程和实际验证见 [MVVM 试点](../application/docs/statusbar-mvvm.md)。

`signal/vs_signals.def` 生成公共编号与元数据；`signal/vs_signal_mw.def` 仅供后端映射，不对应用导出。既有信号 0..18 编号保留。底层尚未统一提供信号有效性和超时状态，不将 0 值解释成无数据。

## 构建与测试

设备独立构建：

```sh
make MW_INC=<sysroot>/usr/include
cmake -S . -B build -DVS_MW_INC=<sysroot>/usr/include
cmake --build build
```

Makefile 与 CMake 使用同一模块集合，最终应用还需链接真实中间件与 pthread 等依赖。

不依赖 UI、真实中间件或硬件的 host 测试：

```sh
cmake -S . -B <workspace>/temp/vs-standard/build -DVS_CORE_TESTS_ONLY=ON
cmake --build <workspace>/temp/vs-standard/build
cd <workspace>/temp/vs-standard/build
ctest --output-on-failure
```

其中 `vs_real_facade` 编译真实 `vehicle_services.c`，使用 tests/mock_mw，测试关闭可选光感/PWM/存储/ARM2 分支。它不能替代设备验证或真实 MW ABI 集成测试。信号核心当前仍使用 pthread，RTOS 移植尚未完成。

连接域由 hcn_connection_services_init 在页面创建前装配；蓝牙 SDK 入队后唤醒 UI，执行器调用 vs_bt_poll，页面与媒体域销毁后再解除装配。命令返回 0 仅说明已提交，异步完成看快照；亿连缺 SDK 时视频入口明确返回 -ENOTSUP。

PC 应用使用自己的 MW 替身，但信号/设置/媒体/连接公共核心与设备共用。PC 不链接真实 HAL，也不重复编译焦点管理器。

## 同步与规范

遵守 [AGENTS.md](AGENTS.md)，VS 修改同步本地、服务器源码和服务器独立构建副本。公共头新增时同时更新 Buildroot 的 staging 导出。先重编并安装 VS，再重编 application，避免新头与旧静态库混用。

当前实现、事件源表、前后代码和验证见 [事件驱动与 MVVM 说明](../application/docs/statusbar-mvvm.md#公共派发收口2026-12-11)。

VS 公共契约不依赖 LVGL 或应用模型。应用直达中间件的剩余旧接口、完整域收口和 RTOS 验收，按标准化文档继续推进。
