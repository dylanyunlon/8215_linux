################################################################################
#
# audio alsa-plugins
#
################################################################################
ALSA_PLUGINS_VERSION = 1.0.26
ALSA_PLUGINS_CODE_PATH = $(TOPDIR)/../source/packages/audio/alsa-plugins-1.0.26
ALSA_PLUGINS_SITE = $(ALSA_PLUGINS_CODE_PATH)
ALSA_PLUGINS_SITE_METHOD = local
ALSA_PLUGINS_LICENSE = GPL-2.0+

ALSA_PLUGINS_AUTORECONF = YES
ALSA_PLUGINS_INSTALL_STAGING = YES

ALSA_PLUGINS_DEPENDENCIES = alsa-lib dbus

ALSA_PLUGINS_CONF_OPTS = \
	--with-plugindir=/usr/lib/alsa \
	--disable-static \
	--enable-shared

# 预配置钩子：修复权限
define ALSA_PLUGINS_PRE_CONFIGURE_HOOK
	chmod +x $(@D)/configure
endef

ALSA_PLUGINS_PRE_CONFIGURE_HOOKS += ALSA_PLUGINS_PRE_CONFIGURE_HOOK

# 在 autoreconf 后创建目录，确保在安装前目录存在
define ALSA_PLUGINS_CREATE_DIRS_STAGING
	mkdir -p $(STAGING_DIR)/usr/lib/alsa-lib
	mkdir -p $(STAGING_DIR)/usr/share/alsa/alsa.conf.d
endef

define ALSA_PLUGINS_CREATE_DIRS_TARGET
	mkdir -p $(TARGET_DIR)/usr/lib/alsa-lib
	mkdir -p $(TARGET_DIR)/usr/share/alsa/alsa.conf.d
endef

# 使用 POST_BUILD_HOOKS 确保目录在构建后存在
ALSA_PLUGINS_POST_BUILD_HOOKS += ALSA_PLUGINS_CREATE_DIRS_STAGING
ALSA_PLUGINS_POST_INSTALL_TARGET_HOOKS += ALSA_PLUGINS_CREATE_DIRS_TARGET

ALSA_PLUGINS_MAKE_ENV = \
	$(TARGET_CONFIGURE_OPTS) \
	ATC_BUILD_DIR=$(pkgdir)/mak \
	RECURSION_MAK=$(pkgdir)/mak/recursion_build.mak \
	BUILD_EXECUTABLE=$(pkgdir)/mak/build_exe.mak \
	BUILD_SHARED_LIBRARY=$(pkgdir)/mak/build_share_lib.mak \
	BUILD_STATIC_LIBRARY=$(pkgdir)/mak/build_static_lib.mak \
	TARGET_VENDOR=$(TARGET_VENDOR) \
	DA_TOP=$(TOPDIR)/../source \
	DA_SYSROOT=$(STAGING_DIR)

# 逐个安装插件文件和配置文件
define ALSA_PLUGINS_INSTALL_STAGING_CMDS
	@echo "Installing alsa-plugins to staging..."
	@mkdir -p $(STAGING_DIR)/usr/lib/alsa-lib
	@mkdir -p $(STAGING_DIR)/usr/share/alsa/alsa.conf.d
	
	# 查找并安装所有插件文件
	@for plugin_dir in $(@D)/*/; do \
		if [ -d "$$plugin_dir.libs" ]; then \
			for plugin in "$$plugin_dir.libs"/libasound_module_*.so; do \
				if [ -f "$$plugin" ]; then \
					$(INSTALL) -m 0755 "$$plugin" $(STAGING_DIR)/usr/lib/alsa-lib/; \
					echo "Installed plugin: $$plugin"; \
				fi; \
			done; \
		fi; \
	done
	
	# 查找并安装所有配置文件
	@for conf_file in $(@D)/*.conf; do \
		if [ -f "$$conf_file" ]; then \
			$(INSTALL) -m 0644 "$$conf_file" $(STAGING_DIR)/usr/share/alsa/alsa.conf.d/; \
			echo "Installed config: $$conf_file"; \
		fi; \
	done
	
	# 查找各子目录下的配置文件
	@for plugin_dir in $(@D)/*/; do \
		if [ -d "$$plugin_dir" ]; then \
			for conf_file in "$$plugin_dir"*.conf; do \
				if [ -f "$$conf_file" ] && [ "$$conf_file" != "$$plugin_dir*.conf" ]; then \
					$(INSTALL) -m 0644 "$$conf_file" $(STAGING_DIR)/usr/share/alsa/alsa.conf.d/; \
					echo "Installed config: $$conf_file"; \
				fi; \
			done; \
		fi; \
	done
endef

define ALSA_PLUGINS_INSTALL_TARGET_CMDS
	@echo "Installing alsa-plugins to target..."
	@mkdir -p $(TARGET_DIR)/usr/lib/alsa-lib
	@mkdir -p $(TARGET_DIR)/usr/share/alsa/alsa.conf.d
	
	# 复制所有已安装到 staging 的插件文件到目标目录
	@for plugin in $(STAGING_DIR)/usr/lib/alsa-lib/libasound_module_*.so; do \
		if [ -f "$$plugin" ]; then \
			$(INSTALL) -m 0755 "$$plugin" $(TARGET_DIR)/usr/lib/alsa-lib/; \
			echo "Copied plugin to target: $$plugin"; \
		fi; \
	done
	
	# 复制所有已安装到 staging 的配置文件到目标目录
	@for conf_file in $(STAGING_DIR)/usr/share/alsa/alsa.conf.d/*.conf; do \
		if [ -f "$$conf_file" ]; then \
			$(INSTALL) -m 0644 "$$conf_file" $(TARGET_DIR)/usr/share/alsa/alsa.conf.d/; \
			echo "Copied config to target: $$conf_file"; \
		fi; \
	done
endef

ALSA_PLUGINS_CONF_OPTS += --disable-avcodec
$(eval $(autotools-package))