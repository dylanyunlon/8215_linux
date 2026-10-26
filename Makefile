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
SRCS    := vehicle_services.c tests/vehicle_services_mock.c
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
