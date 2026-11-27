################################################################################
#
# hcn_mw  (buildroot 包名 lib_mw -> 变量前缀 LIB_MW_，须与文件名 lib_mw.mk 一致)
#
################################################################################

LIB_MW_SITE = $(TOPDIR)/../source/vendor/hcn/middleware
LIB_MW_SITE_METHOD = local
LIB_MW_ALWAYS_BUILD = YES
LIB_MW_INSTALL_STAGING = YES
LIB_MW_DEPENDENCIES = directrender

# 对外公共头（显式列表，新增公共头在此追加一行 += ；装到 staging/usr/include/mw/）
# 路径相对 middleware/（即 LIB_MW_SITE）：mw_init、set_param 均在 module/ 下
LIB_MW_PUBLIC_HEADERS  = core/mw_init.h
LIB_MW_PUBLIC_HEADERS += core/mw_version.h
LIB_MW_PUBLIC_HEADERS += core/mw_modules.h
LIB_MW_PUBLIC_HEADERS += common/config/dev_config.h
LIB_MW_PUBLIC_HEADERS += common/pthread/mw_pthread.h
LIB_MW_PUBLIC_HEADERS += common/utils/usr_utils.h
# osal: pulled in by hal.h and mw_pthread.h (self-containment)
LIB_MW_PUBLIC_HEADERS += hal/osal/osal.h
# hal: umbrella + per-device + bsp registration
LIB_MW_PUBLIC_HEADERS += hal/include/hal.h
LIB_MW_PUBLIC_HEADERS += hal/include/hal_gpio.h
LIB_MW_PUBLIC_HEADERS += hal/include/hal_key.h
LIB_MW_PUBLIC_HEADERS += hal/include/hal_adc.h
LIB_MW_PUBLIC_HEADERS += hal/include/hal_pwm.h
LIB_MW_PUBLIC_HEADERS += hal/include/hal_i2c.h
LIB_MW_PUBLIC_HEADERS += hal/include/hal_can.h
LIB_MW_PUBLIC_HEADERS += hal/include/hal_wdg.h
LIB_MW_PUBLIC_HEADERS += hal/include/hal_bsp.h
# module: set_param.h also needs uart_tpms.h (kept for self-containment)
LIB_MW_PUBLIC_HEADERS += module/set_param/set_param.h
LIB_MW_PUBLIC_HEADERS += module/uart_tpms/uart_tpms.h
LIB_MW_PUBLIC_HEADERS += module/vehicle_param/vehicle_param.h
LIB_MW_PUBLIC_HEADERS += module/watchdog/mw_watchdog.h
LIB_MW_PUBLIC_HEADERS += module/msg_manage/msg_manage.h
LIB_MW_PUBLIC_HEADERS += module/backlight/usr_backlight.h
LIB_MW_PUBLIC_HEADERS += module/key_module/key_common.h
LIB_MW_PUBLIC_HEADERS += module/dev_state/dev_state.h
LIB_MW_PUBLIC_HEADERS += module/dualarm/dualarm.h
# DVR / radio 业务门面公共头；HAL 头只在 middleware 内部使用
LIB_MW_PUBLIC_HEADERS += module/dvr/dvr_mw.h
LIB_MW_PUBLIC_HEADERS += module/radio/radio_mw.h
LIB_MW_PUBLIC_HEADERS += hal/include/hal_music.h
LIB_MW_PUBLIC_HEADERS += module/music/music_mw.h

define LIB_MW_BUILD_CMDS
	# 同轮编出纯 C 库与厂商 C++ HAL 库；DIRECTRENDER_INC 只给后者使用
	$(TARGET_MAKE_ENV) $(MAKE) CC="$(TARGET_CC)" CXX="$(TARGET_CXX)" AR="$(TARGET_CROSS)ar" \
		DIRECTRENDER_INC="$(STAGING_DIR)/usr/include" -C $(@D)
endef

define LIB_MW_INSTALL_STAGING_CMDS
	$(INSTALL) -m 0644 -D $(@D)/lib_mw.a $(STAGING_DIR)/usr/lib
	$(INSTALL) -m 0644 -D $(@D)/lib_mw_vendor_hal.a $(STAGING_DIR)/usr/lib
	$(INSTALL) -m 0755 -D $(@D)/prebuilt/lib/libhcn_music_hal.so $(STAGING_DIR)/usr/lib/libhcn_music_hal.so
	# 对外公共头（显式列表）装到 staging/usr/include/mw/，供上层 #include <mw/xxx.h>
	@for h in $(LIB_MW_PUBLIC_HEADERS); do \
		$(INSTALL) -m 0644 -D $(@D)/$$h $(STAGING_DIR)/usr/include/mw/$$(basename $$h); \
	done
	# cJSON 公共头装到 staging/usr/include/（保持 #include <cJSON.h> / <json_utils.h> 兼容）
	$(INSTALL) -m 0644 -D $(@D)/3rd/cJson/cJSON.h $(STAGING_DIR)/usr/include/cJSON.h
	$(INSTALL) -m 0644 -D $(@D)/3rd/cJson/json_utils.h $(STAGING_DIR)/usr/include/json_utils.h
endef

# 默认配置 JSON + 投递脚本进 rootfs（静态库由应用链接，以下为数据/脚本部署）
# - JSON 装到只读 rootfs 暂存路径，OTA 随 rootfs 发布到设备
# - 投递脚本装为 init 脚本 S00setparam，排在 S01hcn_application 之前，启动时把默认 JSON
#   按版本投递到 /data/set_param/（投递点 SRC），供 mw 迁移逻辑读取
define LIB_MW_INSTALL_TARGET_CMDS
	$(INSTALL) -m 0644 -D $(@D)/module/set_param/setparam_8215E_v001.json \
		$(TARGET_DIR)/usr/share/hcn/set_param/setparam_8215E_v001.json
	$(INSTALL) -m 0755 -D $(@D)/module/set_param/set_param_init.sh \
		$(TARGET_DIR)/etc/init.d/S00setparam
	$(INSTALL) -m 0755 -D $(@D)/prebuilt/lib/libhcn_music_hal.so $(TARGET_DIR)/usr/lib/libhcn_music_hal.so
endef

$(eval $(generic-package))
