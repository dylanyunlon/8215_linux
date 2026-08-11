# =====================================================================
#  lib_mw.a -- HCN 中间件纯 C 核心静态库
#
#  位置    : source/vendor/hcn/middleware/Makefile （编译本目录下代码）
#  方式    : 显式源码列表（可控，新增模块在此追加一行）
#  工具链  : SDK 自带 buildroot 内部工具链（arm-buildroot-linux-gnueabi-,
#            GCC 7.4.0 / glibc），默认由 out/host 推算，可被命令行覆盖
#  原则    : 尽量减少对外部依赖
#            - 纯 C，仅依赖 CC/AR
#            - .a 只归档不链接 -> 永无 -l 依赖；未解析符号在最终链入
#              AWTK 二进制时由链接器按需抽取 .o 解析
#            - 头文件搜索路径由 SRCS 所在目录派生，不调 find、不引入外部 -I
#            - 唯一外部头入口：EXTRA_INCFLAGS（默认空）
#
#  独立编译 : make                  （用 SDK 工具链，需先 build 出 out/host）
#  包内编译 : 由 Buildroot lib_mw.mk 调用，传入 CC=$(TARGET_CC) AR=$(TARGET_CROSS)ar
# =====================================================================

# ---------- 1. SDK 工具链 ----------
# HOST_DIR/CROSS 非 make 内置变量，?= 正常生效。
# CC/AR 是 make 内置变量（内置 CC=cc），必须用 `=` 覆盖；命令行 CC=/AR= 仍可覆盖此处
#   （Buildroot .mk 即以 `make CC=$(TARGET_CC) AR=$(TARGET_CROSS)ar` 传入，优先级最高）。
# ⚠勿把 CC 改回 ?=：?= 不覆盖内置 CC=cc，会回退宿主 cc 编出 x86-64（hcn_cjson 同类坑）。
HOST_DIR ?= $(CURDIR)/../../../../out/host
CROSS    ?= arm-buildroot-linux-gnueabi-
CC       = $(HOST_DIR)/usr/bin/$(CROSS)gcc
AR       = $(HOST_DIR)/usr/bin/$(CROSS)ar

# ---------- 2. 显式源码列表（★新增模块在此追加一行）----------
# 相对本 Makefile 的路径；新增模块在末尾追加一行即可（勿忘行尾 \）
# ⚠续行必须用空格缩进，不可用 TAB（TAB 是 recipe 专用，变量续行用 TAB 会报 missing separator）
SRCS := \
    3rd/cJson/cJSON.c \
    3rd/cJson/json_utils.c \
    common/pthread/mw_pthread.c \
    common/utils/usr_utils.c \
    module/mw_init/mw_init.c \
    module/mw_init/mw_common.c \
    module/set_param/find_file_name.c \
    module/set_param/json_param_parse.c \
    module/set_param/set_param.c \
    module/vehicle_param/vehicle_param.c \
    module/dashboard_state/dev_state.c \

#   mcu_comm/mcu_comm.c \
#   mcu_comm/protocol.c \
#   aw88082/aw88082.c \
#   fm_radio/fm_radio.c \
#   adc/adc.c \
#   datahub/datahub.c

# ---------- 3. 产物 ----------
TARGET := lib_mw.a
OBJDIR := build
OBJS := $(patsubst %.c,$(OBJDIR)/%.o,$(SRCS))
DEPS := $(OBJS:.o=.d)

# ---------- 4. 编译选项 ----------
# -fPIC     : .a 将链入 AWTK 二进制(可能 PIE)，须位置无关
# -std=gnu11: 固定语言标准，减少工具链默认差异
# -Wall -O2 : 警告 + 优化
# 头文件路径：由 SRCS 所在目录自动派生（. 与各模块目录），无需 find、无需单独维护 -I
#             仅覆盖本库内部头，不引入任何外部 include
# sysroot   : 由 SDK 交叉 gcc 包装器自带，无需显式 --sysroot
# -pthread  : 多线程编译规范（_REENTRANT；.a 不链接，pthread 符号由 AWTK -lpthread 解析）
CFLAGS  += -fPIC -std=gnu11 -Wall -O2 -pthread
CFLAGS  += $(addprefix -I,$(sort . common/config common/log common/lock module/uart_tpms $(dir $(SRCS))))
# 唯一外部头入口：默认空 = 零外部依赖；需要时由调用方传入，如
#   make EXTRA_INCFLAGS=-I$(STAGING_DIR)/usr/include
CFLAGS  += $(EXTRA_INCFLAGS)
ARFLAGS  := rcs

# ---------- 5. 规则 ----------
.PHONY: all clean checkcc

all: checkcc $(TARGET)
	@printf '\n\033[1;32m✅[hcn_mw] hcn middleware build success\033[0m  ->  %s\n' $(TARGET)

# 工具链存在性检查（仅 all 依赖；clean 不受影响）
checkcc:
	@test -x "$(CC)" || { echo "ERROR: SDK 工具链未找到: $(CC)（先编译 buildroot 工具链，或 make CC=... AR=... 覆盖）"; exit 1; }

# 归档：ar 仅打包 .o，不链接 -> 天然无外部库依赖
$(TARGET): $(OBJS)
	$(AR) $(ARFLAGS) $@ $^

# 编译：.o 落入 build/ 镜像源码目录结构，源码树不被 .o 污染
#       -MMD -MP 自动生成头文件依赖，改头后只重编受影响 .o
$(OBJDIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

-include $(DEPS)

clean:
	rm -rf $(OBJDIR) $(TARGET)

# =====================================================================
#  说明：cJSON 已并入本库统一编译（hcn_cjson 包已删除）
#  - cJSON.c/json_utils.c 编进 libhcn_mw.a；头文件 cJSON.h/json_utils.h
#    由 hcn_mw.mk 装到 staging/usr/include/（#include <cJSON.h> 兼容）。
#  - hcn_cjson 包已删除：源 Makefile 已删、源码改由本 Makefile 统一编译；
#    configs/package/hcn_cjson/、Config.in 的 source 行、defconfig 行均已移除。
#  - ⚠链接期 -lm：cJSON.c 用 sqrt/fabs（math.h），libhcn_mw.a 只归档不链接故
#    本 Makefile 无需 -lm；最终链入 AWTK 二进制时，AWTK 链接行需加 -lm，
#    否则报 pow/sqrt/fabs 等 undefined reference。
#  - 本库保持纯 C（路线A）；C++ 模块如需，另建 .so（dlopen），不并入本 .a。
# =====================================================================
