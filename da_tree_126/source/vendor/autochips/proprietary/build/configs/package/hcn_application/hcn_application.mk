################################################################################
#
# hcn_application -- HCN UI 应用（LVGL 仪表，AC8215 / AC83xx，CMake 工程）
#
# 构建命令：
#     make -C <树>/buildroot O=<树>/out hcn_application-rebuild
# 使用 buildroot 自带的 cmake-package。
#
# lvgl 不在本包编：它是独立包 package/lvgl/lvgl.mk，已经产出
#     $(STAGING_DIR)/usr/lib/liblvgl.a
#     $(STAGING_DIR)/usr/include/lvgl/{lvgl.h,lv_conf.h,...}
# 本包只链接它（所以给 CMake 的 HCN_APPLICATION_LVGL_DIR 故意不传）。好处是 lv_conf.h
# 天然只有一份 ——就是编 liblvgl.a 用的那份，不会 ABI 分裂。
#
# 包名与应用同名，前缀都是 HCN_APPLICATION（靠写法区分）：
#     HCN_APPLICATION_*    = buildroot 包变量（前缀来自包名 hcn_application）
#     -DHCN_APPLICATION_*  = 传给应用 CMakeLists 的 CMake 选项（带 -D）
#
# 落盘位置：<树>/source/vendor/autochips/proprietary/build/configs/package/hcn_application/
# external.mk:4 用  include $(sort $(wildcard $(BR2_EXTERNAL_AC8X_PATH)/package/*/*.mk))
# 自动包含，无需手工 include。但要额外两行：
#   ① configs/Config.in 末尾加
#        source "$BR2_EXTERNAL_AC8X_PATH/package/hcn_application/Config.in"
#   ② configs/configs/ac83xx_defconfig 加一行  BR2_PACKAGE_HCN_APPLICATION=y
#
# 安装：/usr/bin/hcn_application + /etc/init.d/S01hcn_application（由宿主 CMakeLists 的 install() 规则
#       负责）+ assets 进 rootfs
#
################################################################################

HCN_APPLICATION_VERSION = 1.0
HCN_APPLICATION_SITE = $(TOPDIR)/../source/vendor/hcn/application
HCN_APPLICATION_SITE_METHOD = local
HCN_APPLICATION_LICENSE = Proprietary
HCN_APPLICATION_ALWAYS_BUILD = YES

# 必须 out-of-source 构建（cmake 产物落 $(@D)/buildroot-build）：
# 本包源码目录自带一份给人手用的 `Makefile`（宿主 make -> cmake 的包装）。而 buildroot 的
# cmake-package 默认 in-source（pkg-cmake.mk:63/66-70 -> BUILDDIR=$(SRCDIR)），cmake 会在
# SRCDIR 里生成**同名**的 Makefile；pkg-generic.mk:187 的 `rsync -au`（无 --delete）随后又把
# 源码那份盖回去。于是 pkg-cmake.mk:169 的 `make -C $(BUILDDIR)` 跑到的是宿主那份 Makefile：
# 它自己调 host cmake、且不带 toolchainfile，应用 CMakeLists 里 find_library 找不到 liblvgl.a
# 就直接 FATAL_ERROR —— 在 buildroot 里表现成：
#   CMakeLists.txt:63 (message): 没找到 lvgl target ... include=-NOTFOUND lib=-NOTFOUND
# 置 NO 后 cmake 产物落在 buildroot-build/，两个 Makefile 不再撞名
# （同款写法：buildroot/package/opencv、libssh、zxing-cpp）。
HCN_APPLICATION_SUPPORTS_IN_SOURCE_BUILD = NO

HCN_APPLICATION_INSTALL_STAGING = NO
HCN_APPLICATION_INSTALL_TARGET = YES

# lib_mw 一个包同时产出 lib_mw.a + lib_mw_vendor_hal.a；两者都没有独立包。
# DVR 硬解：宿主 CMakeLists 的 device 分支在 configure 阶段就会检查
# $(STAGING_DIR)/usr/lib 下有没有 libdirectrender.so / libsurface_atc.so / libosal.so，
# 缺了就 FATAL_ERROR —— 所以 directrender 必须显式写进依赖（它自己已依赖
# mmisc / atcomx / libatcsurface，三个 .so 全在这一条链上）。
HCN_APPLICATION_DEPENDENCIES = lvgl lib_mw vehicle_services directrender musicplayer

# 故意不传 -DHCN_APPLICATION_LVGL_DIR：不编 lvgl 源码，用 staging 里的 liblvgl.a。
# 图片/字体均已编译为 C 数组，不需要往 rootfs 安装 assets 目录。
HCN_APPLICATION_CONF_OPTS = \
	-DHCN_APPLICATION_VS_INC=$(STAGING_DIR)/usr/include \
	-DHCN_APPLICATION_VS_LIB=$(STAGING_DIR)/usr/lib/libvehicle_services.a \
	-DHCN_APPLICATION_MW_INC=$(STAGING_DIR)/usr/include \
	-DHCN_APPLICATION_MW_LIB=$(STAGING_DIR)/usr/lib \
	-DHCN_APP_SETTINGS_INC=$(TOPDIR)/../source/packages/graphics/libsettings_atc/include \
	-DHCN_APP_MUSIC_SRC=$(TOPDIR)/../source/packages/application/musicplayer

$(eval $(cmake-package))
