TARGET_NAME ?= hcn_music_hal
TARGET      := lib$(TARGET_NAME).so
SONAME      := $(TARGET)

CXX         ?= g++
CC          ?= gcc

HAL_DIR     := $(CURDIR)
TOPDIR      ?= $(abspath $(CURDIR)/../../../../..)
HAL_INC     ?= $(TOPDIR)/source/vendor/hcn/middleware/hal/include
APP_SRC     ?= $(abspath $(HAL_DIR)/../awtk_app/src)
ENGINE_SRC  ?= $(APP_SRC)/hcn_audio
BUILD       ?= build

HAL_MUSIC_HW ?= 0

HAL_SRCS    := hal_music.cpp hal_music_sw.cpp hal_music_hw.cpp
ENGINE_SRCS := $(ENGINE_SRC)/soft_player.cpp \
               $(ENGINE_SRC)/audio/GaplessTransport.cpp \
               $(ENGINE_SRC)/audio/Player.cpp \
               $(ENGINE_SRC)/audio/Stream.cpp \
               $(ENGINE_SRC)/audio/Streams.cpp \
               $(ENGINE_SRC)/audio/Outputs.cpp \
               $(ENGINE_SRC)/audio/Buffer.cpp \
               $(ENGINE_SRC)/io/DataStreamFactory.cpp \
               $(ENGINE_SRC)/io/LocalFileStream.cpp \
               $(ENGINE_SRC)/plugins/ffmpegdecoder/FfmpegDecoder.cpp \
               $(ENGINE_SRC)/plugins/alsaout/AlsaOut.cpp

HAL_OBJS    := $(addprefix $(BUILD)/hal/,$(HAL_SRCS:.cpp=.o))
ENGINE_OBJS := $(patsubst $(ENGINE_SRC)/%.cpp,$(BUILD)/engine/%.o,$(ENGINE_SRCS))
OBJS        := $(HAL_OBJS) $(ENGINE_OBJS)

CXXFLAGS    += -std=c++14 -fPIC -O2 -Wall -fexceptions -funwind-tables -pthread
CXXFLAGS    += -fvisibility=hidden -fvisibility-inlines-hidden
CXXFLAGS    += -Wno-unused-variable -Wno-reorder -Wno-sign-compare
CXXFLAGS    += -DHAL_MUSIC_HW=$(HAL_MUSIC_HW)
CXXFLAGS    += -I$(HAL_DIR) -I$(HAL_INC) -I$(ENGINE_SRC) -I$(ENGINE_SRC)/sdk
CXXFLAGS    += $(EXTRA_INCFLAGS)

STRIP_ALL   ?= 1
LDFLAGS     += -shared -fPIC -Wl,-soname,$(SONAME) -Wl,--exclude-libs,ALL
ifeq ($(STRIP_ALL),1)
LDFLAGS     += -Wl,--strip-all
endif
LDFLAGS     += -Wl,--version-script=$(HAL_DIR)/hcn_music.map
LDLIBS      += -lavformat -lavcodec -lavutil -lswresample -lasound
LDLIBS      += -lpthread -lm -ldl -lz -latomic
ifeq ($(HAL_MUSIC_HW),1)
LDLIBS      += -latcmediaplayer
endif

.PHONY: all clean install check probe
all: $(TARGET)

$(TARGET): $(OBJS)
	$(CXX) $(LDFLAGS) -o $@ $(OBJS) $(LDLIBS)

$(BUILD)/hal/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/engine/%.o: $(ENGINE_SRC)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -MMD -MP -c $< -o $@

PROBE       := hcn_music_probe
SYSROOT_DIR ?=

probe: $(TARGET)
	$(CC) -std=gnu11 -O2 -I$(HAL_INC) -o $(PROBE) $(HAL_DIR)/hcn_music_probe.c -L$(HAL_DIR) -l$(TARGET_NAME) $(if $(SYSROOT_DIR),--sysroot=$(SYSROOT_DIR) -Wl$(comma)-rpath-link$(comma)$(SYSROOT_DIR)/usr/lib) -Wl$(comma)-rpath$(comma)/usr/lib

comma := ,

check: $(TARGET)
	@nm -D --defined-only $(TARGET) | awk '$$2 ~ /[TtWwDdBbRr]/ {print $$3}' | sort > $(BUILD)/exports.txt
	@bad=$$(grep -v '^hal_music_' $(BUILD)/exports.txt || true); \
	if [ -n "$$bad" ]; then echo "unexpected exports:"; echo "$$bad"; exit 1; fi
	@echo "exports: $$(wc -l < $(BUILD)/exports.txt) symbols, all hal_music_*"

install: $(TARGET)
	install -m 0755 -D $(TARGET) $(DESTDIR)/usr/lib/$(TARGET)
	install -m 0644 -D $(HAL_INC)/hal_music.h $(DESTDIR)/usr/include/mw/hal_music.h

clean:
	rm -rf $(BUILD) $(TARGET) $(PROBE)

-include $(shell find $(BUILD) -name '*.d' 2>/dev/null)
