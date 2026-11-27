CC          ?= gcc
STRIP       ?= strip
SYSROOT_DIR ?=
STRIP_ALL   ?= 1

TARGET   = libhcn_music_db.so
SRCS     = hcn_mdb.c
OBJS     = $(SRCS:.c=.o)

CFLAGS  += -std=gnu99 -Wall -Wextra -O2 -fPIC
LDFLAGS += -shared -Wl,--version-script=exports.map -Wl,-soname,$(TARGET)
LDLIBS  += -lsqlite3 -lpthread

ifneq ($(SYSROOT_DIR),)
CFLAGS  += --sysroot=$(SYSROOT_DIR)
LDFLAGS += --sysroot=$(SYSROOT_DIR) -L$(SYSROOT_DIR)/usr/lib
endif

all: $(TARGET)

$(TARGET): $(OBJS) exports.map
	$(CC) $(OBJS) -o $@ $(LDFLAGS) $(LDLIBS)
ifeq ($(STRIP_ALL),1)
	$(STRIP) --strip-all $@
endif

%.o: %.c hcn_mdb.h
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET)

.PHONY: all clean
