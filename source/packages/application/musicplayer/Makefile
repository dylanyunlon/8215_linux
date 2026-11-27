# Makefile for musicplayer library
#
# Build: libmusicplayer.so
# Dependencies: libatcmediaplayer.so (prebuild); with HCN_MDB=1 also libhcn_music_db.so + libsqlite3
#
# Follows the same build pattern as other AC8317 packages.

# Variables from build system (passed via .mk)
TOPDIR      ?= $(shell cd ../../../.. && pwd)
CC          ?= $(TOPDIR)/out/host/bin/arm-buildroot-linux-gnueabi-g++
CC_C        ?= $(TOPDIR)/out/host/bin/arm-buildroot-linux-gnueabi-gcc
SYSROOT_DIR ?= $(TOPDIR)/out/host/arm-buildroot-linux-gnueabi/sysroot

AWTK_APP_SRC = $(TOPDIR)/source/packages/application/musicplayer/awtk_app/src
HCN_AUDIO_SRC = $(AWTK_APP_SRC)/hcn_audio

TARGET      = libmusicplayer.so

# Source files (both are now C++)
CPP_SRCS    = music_scanner.cpp music_player.cpp

HCN_MDB     ?= 0
HCN_MDB_DIR  = $(AWTK_APP_SRC)/hcn_mdb
HCN_MDB_SO   = $(HCN_MDB_DIR)/libhcn_music_db.so
STRIP       ?= $(patsubst %-g++,%-strip,$(CC))

# musikcube audio engine sources (GaplessTransport + Player/Stream/Buffer + FFmpeg + ALSA)
SOFT_CPP_SRCS = $(HCN_AUDIO_SRC)/audio/GaplessTransport.cpp \
                $(HCN_AUDIO_SRC)/audio/Player.cpp \
                $(HCN_AUDIO_SRC)/audio/Stream.cpp \
                $(HCN_AUDIO_SRC)/audio/Streams.cpp \
                $(HCN_AUDIO_SRC)/audio/Outputs.cpp \
                $(HCN_AUDIO_SRC)/audio/Buffer.cpp \
                $(HCN_AUDIO_SRC)/io/DataStreamFactory.cpp \
                $(HCN_AUDIO_SRC)/io/LocalFileStream.cpp \
                $(HCN_AUDIO_SRC)/plugins/ffmpegdecoder/FfmpegDecoder.cpp \
                $(HCN_AUDIO_SRC)/plugins/alsaout/AlsaOut.cpp \
                $(AWTK_APP_SRC)/img_blur.cpp

# cmus ID3/CUE parser sources (proper UTF-16/GBK support)
HCN_TAG_C_SRCS = $(AWTK_APP_SRC)/hcn_tag_bridge.c \
              $(filter-out $(AWTK_APP_SRC)/hcn_tag/test_hcn_tag_port.c, $(wildcard $(AWTK_APP_SRC)/hcn_tag/*.c))

CPP_OBJS    = $(CPP_SRCS:.cpp=.o)
SOFT_OBJS   = $(notdir $(SOFT_CPP_SRCS:.cpp=.o))
HCN_TAG_OBJS   = $(notdir $(HCN_TAG_C_SRCS:.c=.o))
OBJS        = $(CPP_OBJS) $(SOFT_OBJS) $(HCN_TAG_OBJS)

# Compiler flags
CFLAGS      = -Wall -Wextra -Wno-unused-parameter -fPIC -O2
CFLAGS     += -DUSE_HCN_TAG
CFLAGS     += -DUSE_SOFT_PLAYER
ifeq ($(HCN_MDB),1)
CFLAGS     += -DUSE_HCN_MDB
endif
CFLAGS     += -I.
CFLAGS     += -I$(AWTK_APP_SRC)
CFLAGS     += -I$(AWTK_APP_SRC)/hcn_tag
CFLAGS     += -I$(HCN_AUDIO_SRC)
CFLAGS     += -I$(HCN_AUDIO_SRC)/sdk
CFLAGS     += -I$(TOPDIR)/prebuild/multimedia/mediaplayerserver/include
CFLAGS     += -I$(TOPDIR)/prebuild/multimedia/libatcmultimedia/include
CFLAGS     += -I$(TOPDIR)/prebuild/multimedia/mmisc/include
CFLAGS     += -I$(TOPDIR)/prebuild/multimedia/mmisc/osal/include
CFLAGS     += -I$(TOPDIR)/source/packages/multimedia/directrender/include
CFLAGS     += -I$(TOPDIR)/source/packages/multimedia/directrender/src/utils
# display.h (included by atcmediaplayer.h) and types.h (included by display.h)
CFLAGS     += -I$(TOPDIR)/source/kernel/kernel-3.18/include/media/atc
CFLAGS     += -I$(TOPDIR)/source/kernel/kernel-3.18/drivers/misc/atc/inc
CFLAGS     += --sysroot=$(SYSROOT_DIR)

CXXFLAGS    = $(CFLAGS) -std=c++14 -fexceptions -Wno-unused-variable -Wno-reorder -Wno-sign-compare

LDFLAGS     = -shared -fPIC
LDFLAGS    += --sysroot=$(SYSROOT_DIR)
LDFLAGS    += -L$(SYSROOT_DIR)/usr/lib
LDFLAGS    += -latcmediaplayer
LDFLAGS    += -lavformat -lavcodec -lavutil -lswresample
LDFLAGS    += -lasound
LDFLAGS    += -lpthread -lm -ldl -lz -latomic
ifeq ($(HCN_MDB),1)
LDFLAGS    += -L$(HCN_MDB_DIR) -lhcn_music_db -lsqlite3
endif

HCN_MUSIC_HAL_BUILD ?= 0
HCN_MUSIC_HAL_SO    = hcn_music_hal/libhcn_music_hal.so

# Rules
ALL_TARGETS = $(TARGET)
ifeq ($(HCN_MUSIC_HAL_BUILD),1)
ALL_TARGETS += $(HCN_MUSIC_HAL_SO)
endif

all: $(ALL_TARGETS)

ifeq ($(HCN_MDB),1)
$(TARGET): $(HCN_MDB_SO)

$(HCN_MDB_SO): FORCE
	$(MAKE) -C $(HCN_MDB_DIR) CC="$(CC_C)" STRIP="$(STRIP)" SYSROOT_DIR="$(SYSROOT_DIR)"
endif

$(HCN_MUSIC_HAL_SO): FORCE
	CXXFLAGS="--sysroot=$(SYSROOT_DIR)" LDFLAGS="--sysroot=$(SYSROOT_DIR) -L$(SYSROOT_DIR)/usr/lib" \
		$(MAKE) -C hcn_music_hal CXX="$(CC)" TOPDIR="$(TOPDIR)" HAL_MUSIC_HW=0

FORCE:

$(TARGET): $(OBJS)
	$(CC) $(OBJS) -o $@ $(LDFLAGS)
	@echo "[musicplayer] Built: $@"

%.o: %.cpp
	$(CC) $(CXXFLAGS) -c $< -o $@

# musikcube C++ sources from various subdirectories — compile to flat .o in build dir
%.o: $(HCN_AUDIO_SRC)/%.cpp
	$(CC) $(CXXFLAGS) -c $< -o $@

%.o: $(HCN_AUDIO_SRC)/audio/%.cpp
	$(CC) $(CXXFLAGS) -c $< -o $@

%.o: $(HCN_AUDIO_SRC)/io/%.cpp
	$(CC) $(CXXFLAGS) -c $< -o $@

%.o: $(HCN_AUDIO_SRC)/plugins/ffmpegdecoder/%.cpp
	$(CC) $(CXXFLAGS) -c $< -o $@

%.o: $(HCN_AUDIO_SRC)/plugins/alsaout/%.cpp
	$(CC) $(CXXFLAGS) -c $< -o $@

# cmus C sources live in awtk_app/src/hcn_tag/ — must use gcc (not g++)
# because hcn_tag_bridge.c uses GCC nested functions (auto void flush_track)
%.o: $(AWTK_APP_SRC)/hcn_tag/%.c
	$(CC_C) $(CFLAGS) -std=c11 -c $< -o $@

%.o: $(AWTK_APP_SRC)/%.c
	$(CC_C) $(CFLAGS) -std=c11 -c $< -o $@

# img_blur.cpp lives in awtk_app/src/ (C++, uses FFmpeg + swscale)
%.o: $(AWTK_APP_SRC)/%.cpp
	$(CC) $(CXXFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET)
	-$(MAKE) -C hcn_music_hal clean
	-$(MAKE) -C $(HCN_MDB_DIR) clean

install: $(TARGET)
	install -m 0755 -D $(TARGET) $(STAGING_DIR)/usr/lib/$(TARGET)
	install -m 0644 -D music_scanner.h $(STAGING_DIR)/usr/include/music_scanner.h
	install -m 0644 -D music_player.h $(STAGING_DIR)/usr/include/music_player.h

.PHONY: all clean install FORCE