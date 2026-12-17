# libvehicle_services.a: HCN vehicle service facade.
#
# Standalone:
#   make MW_INC=<sysroot>/usr/include
# Buildroot:
#   CC/AR/MW_INC are passed by vehicle_services.mk.

HOST_DIR ?= $(CURDIR)/../../../../out/host
CROSS    ?= arm-buildroot-linux-musleabihf-

CC        = $(HOST_DIR)/usr/bin/$(CROSS)gcc
AR        = $(HOST_DIR)/usr/bin/$(CROSS)ar
MW_INC   ?= $(HOST_DIR)/arm-buildroot-linux-musleabihf/sysroot/usr/include

CFLAGS  += -fPIC -std=gnu11 -Wall -Wextra -O2 -pthread -I$(MW_INC)

# Mock 源位于 tests/，默认休眠；HCN_VS_MOCK=1 时启用。
SRCS    := events/vs_events.c vehicle_services.c tests/vehicle_services_mock.c signal/vs_signal.c settings/vs_settings.c time/vs_datetime.c
SRCS += audio/audiofocusmanager.c audio/audiomanager.c audio/pcm_policy.c
SRCS += radio/vs_radio.c dvr/vs_dvr.c dvr/vs_dvr_events.c media/vs_media.c
SRCS += bluetooth/vs_bt.c navigation/vs_navigation.c projection/vs_projection.c
SRCS += vehicle_event/vs_vehicle_event.c vehicle_control/vs_vehicle_control.c
OBJDIR  := build
OBJS    := $(patsubst %.c,$(OBJDIR)/%.o,$(SRCS))
DEPS    := $(OBJS:.o=.d)

.PHONY: all clean

all: libvehicle_services.a

libvehicle_services.a: $(OBJS)
	$(AR) rcs $@ $^

$(OBJDIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

-include $(DEPS)

clean:
	rm -rf $(OBJDIR) libvehicle_services.a

HOSTCC ?= cc
.PHONY: test-audio
test-audio:
	@mkdir -p build
	$(HOSTCC) -std=c11 -Wall -Wextra -Werror -Itests/include tests/audio_manager_test.c -o build/audio_manager_test
	./build/audio_manager_test
	./build/audio_manager_test

.PHONY: test-pcm-policy
test-pcm-policy:
	@mkdir -p build/pcm_include/mw
	cp ../middleware/hal/include/hal_audio_pcm_policy.h build/pcm_include/mw/
	$(HOSTCC) -std=gnu11 -Wall -Wextra -Werror -pthread -Ibuild/pcm_include tests/pcm_policy_test.c -o build/pcm_policy_test
	./build/pcm_policy_test

.PHONY: test-signals
test-signals:
	@mkdir -p build
	$(HOSTCC) -std=c11 -Wall -Wextra -Werror -pthread events/vs_events.c signal/vs_signal.c tests/signal_contract_test.c -o build/signal_contract_test
	./build/signal_contract_test

.PHONY: test-settings
test-settings:
	@mkdir -p build
	$(HOSTCC) -std=c11 -Wall -Wextra -Werror -pthread events/vs_events.c settings/vs_settings.c tests/settings_contract_test.c -o build/settings_contract_test
	./build/settings_contract_test
