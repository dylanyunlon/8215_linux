# lib_mw host 回归单测（无板子）

验证中间件各模块的**纯逻辑**（映射表/调度/队列/路由/方向过滤），内联 product
源码对应函数（注释标注来源），用宿主 GCC 编译即可跑。不依赖目标板/OS。

## 测试清单（各文件内联了对应模块的可测逻辑）

| 文件 | 对应模块 | 测什么 |
|---|---|---|
| `dualarm_host_test.c` | module/dualarm | header 编解码宏、静态消息池 alloc/free、parse 方向过滤 |
| `voice_cmd_host_test.c` | module/voice | 语音指令语义表(52条)、`voice_cmd_find`(大小写/非法/超长保护) |
| `voice_exec_host_test.c` | module/voice | 执行路由按 `cmd->domain` 分派、覆盖注册、未登记 no-handler |
| `sound_effect_host_test.c` | module/sound_effect | 音效映射表(22条)、优先级调度(CRIT/HIGH/NORMAL/LOW 抢占/打断) |
| `notify_host_test.c` | module/notify | 环形队列 FIFO、优先级插队、队列满丢、文本截断、TTL 清理 |
| `fault_manage_host_test.c` | module/fault_manage | 故障登记/去重/升级/清除、分级查询、表满丢弃 |

## 编译运行（宿主，任一台有 gcc 的机器）

通用做法：把测试依赖的 `dev_config.h` + 对应模块 `.h` 拷到当前目录，
并 `-D<MODULE_ENABLE>=1` 强制启用分支（模块默认 ENABLE=0）。示例（git bash）：

```bash
cd <tests 目录>
CFG=.../middleware/common/config
cp $CFG/dev_config.h .
cp .../<模块目录>/<模块>.h .      # 每个测试内联了自身逻辑，仅需类型/宏头
gcc -Wall -Wextra -I . -DMW_DUALARM_ENABLE?=1 <测试>.c -o t && ./t
```

> 注：这些 host 测试是**内联复刻**模块可测逻辑，不链接整个 `.c`（因 OS 依赖）。
> 各测试内部用 `#define MW_<MOD>_ENABLE 1`（如 `test_sound` 用 `MW_SOUND_ENABLE`）,
> host 编译时可用 `-D` 保持一致。确切命令以各文件内注释为准。

## 基线（归档时全部通过）

| 测试 | 断言数 | 结果 |
|---|---|---|
| `dualarm_host_test` | 25 | ALL PASS (0) |
| `voice_cmd_host_test` | 14 | ALL PASS (0) |
| `voice_exec_host_test` | 6  | ALL PASS (0) |
| `sound_effect_host_test` | 14 | ALL PASS (0) |
| `notify_host_test` | 14 | ALL PASS (0) |
| `fault_manage_host_test` | 17 | ALL PASS (0) |

共 **90** 项断言。退出码=失败数（0=全过）。

## 边界

只锁定各模块**自身算法**（表/队列/调度/路由），不覆盖真实链路：
串口/ioctl/内核驱动/设备。改动对应模块后重跑即回归。