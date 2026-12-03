MUSICPLAYER_VERSION = 1.0
MUSICPLAYER_SITE = $(TOPDIR)/../source/packages/application/musicplayer
MUSICPLAYER_SITE_METHOD = local
MUSICPLAYER_ALWAYS_BUILD = YES
MUSICPLAYER_INSTALL_STAGING = YES
MUSICPLAYER_DEPENDENCIES += atcmediaplayer ffmpeg alsa-lib

MUSICPLAYER_MAKE_OPTS = \
	TOPDIR=$(TOPDIR)/.. \
	CC="$(TARGET_CXX)" \
	CC_C="$(TARGET_CC)" \
	SYSROOT_DIR=$(STAGING_DIR) \
	FFMPEG_SO=1

define MUSICPLAYER_BUILD_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) -C $(@D) $(MUSICPLAYER_MAKE_OPTS) all
	$(INSTALL) -m 0755 -D $(@D)/ffmpeg/libffmpeg.so $(STAGING_DIR)/usr/lib/libffmpeg.so
	@echo "Building musicplayer test binary..."
	-$(TARGET_CXX) \
		--sysroot=$(STAGING_DIR) \
		-I$(TOPDIR)/../prebuild/multimedia/mediaplayerserver/include \
		-I$(TOPDIR)/../prebuild/multimedia/libatcmultimedia/include \
		-I$(TOPDIR)/../prebuild/multimedia/mmisc/include \
		-I$(TOPDIR)/../prebuild/multimedia/mmisc/osal/include \
		-I$(TOPDIR)/../source/packages/multimedia/directrender/include \
		-I$(TOPDIR)/../source/packages/multimedia/directrender/src/utils \
		-std=c++11 -O2 \
		$(@D)/music_main.cpp \
		-o $(@D)/musicplayer_test \
		-L$(@D) -lmusicplayer \
		-L$(STAGING_DIR)/usr/lib -latcmediaplayer \
		-lpthread -Wl,-rpath,/usr/lib
	@echo "Building music_app_cli (full stack CLI test tool)..."
	-$(TARGET_MAKE_ENV) $(MAKE) -C $(@D) -f Makefile.cli \
		TOPDIR=$(TOPDIR)/.. \
		CROSS_COMPILE=$(TARGET_CROSS) \
		SYSROOT_DIR=$(STAGING_DIR)
endef

define MUSICPLAYER_INSTALL_STAGING_CMDS
	$(INSTALL) -m 0755 -D $(@D)/libmusicplayer.so $(STAGING_DIR)/usr/lib/libmusicplayer.so
	$(INSTALL) -m 0755 -D $(@D)/ffmpeg/libffmpeg.so $(STAGING_DIR)/usr/lib/libffmpeg.so
	$(INSTALL) -m 0644 -D $(@D)/music_scanner.h $(STAGING_DIR)/usr/include/music_scanner.h
	$(INSTALL) -m 0644 -D $(@D)/music_player.h $(STAGING_DIR)/usr/include/music_player.h
endef

define MUSICPLAYER_INSTALL_TARGET_CMDS
	$(INSTALL) -m 0755 -D $(STAGING_DIR)/usr/lib/libmusicplayer.so $(TARGET_DIR)/usr/lib/libmusicplayer.so
	$(INSTALL) -m 0755 -D $(STAGING_DIR)/usr/lib/libffmpeg.so $(TARGET_DIR)/usr/lib/libffmpeg.so
	-$(INSTALL) -m 0755 -D $(@D)/musicplayer_test $(TARGET_DIR)/usr/bin/musicplayer_test
	-$(INSTALL) -m 0755 -D $(@D)/music_app_cli $(TARGET_DIR)/usr/bin/music_app_cli
	mkdir -p $(TARGET_DIR)/data/music
endef

ifeq ($(BR2_PACKAGE_MUSICPLAYER_DB),y)
MUSICPLAYER_DEPENDENCIES += sqlite
MUSICPLAYER_MAKE_OPTS += HCN_MDB=1

define MUSICPLAYER_BUILD_DB
	$(TARGET_MAKE_ENV) $(MAKE) -C $(@D)/awtk_app/src/hcn_mdb \
		CC="$(TARGET_CC)" STRIP="$(TARGET_CROSS)strip" SYSROOT_DIR=$(STAGING_DIR)
	$(INSTALL) -m 0755 -D $(@D)/awtk_app/src/hcn_mdb/libhcn_music_db.so $(STAGING_DIR)/usr/lib/libhcn_music_db.so
endef
MUSICPLAYER_PRE_BUILD_HOOKS += MUSICPLAYER_BUILD_DB

define MUSICPLAYER_INSTALL_DB_TARGET
	$(INSTALL) -m 0755 -D $(@D)/awtk_app/src/hcn_mdb/libhcn_music_db.so $(TARGET_DIR)/usr/lib/libhcn_music_db.so
endef
MUSICPLAYER_POST_INSTALL_TARGET_HOOKS += MUSICPLAYER_INSTALL_DB_TARGET
endif

$(eval $(generic-package))
