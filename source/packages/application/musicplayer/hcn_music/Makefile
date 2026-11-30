TARGET_NAME ?= hcn_music
TARGET      := lib$(TARGET_NAME).so
SONAME      := $(TARGET)

CC          ?= gcc

HERE        := $(CURDIR)
TOPDIR      ?= $(abspath $(CURDIR)/../../../../..)
MP_SRC      ?= $(abspath $(HERE)/..)
APP_SRC     ?= $(MP_SRC)/awtk_app/src
ADAPTER_DIR ?= $(TOPDIR)/source/vendor/hcn/application/adapters/music
MP_LIBDIR   ?=
NM          ?= $(if $(filter %gcc,$(CC)),$(patsubst %gcc,%nm,$(CC)),nm)
BUILD       ?= build

SRCS        := $(HERE)/hcn_music_core.c \
               $(ADAPTER_DIR)/src/music_mainloop.c \
               $(ADAPTER_DIR)/src/music_adapter.c \
               $(APP_SRC)/music_app.c \
               $(APP_SRC)/favorite_manager.c \
               $(APP_SRC)/usb_monitor.c
OBJS        := $(patsubst %.c,$(BUILD)/%.o,$(notdir $(SRCS)))

CFLAGS      += -std=gnu99 -fPIC -O2 -Wall -D_GNU_SOURCE -pthread -fvisibility=hidden
CFLAGS      += -I$(ADAPTER_DIR)/include/compat -I$(ADAPTER_DIR)/include
CFLAGS      += -I$(HERE)/include -I$(MP_SRC) -I$(APP_SRC) -I$(APP_SRC)/hcn_tag
CFLAGS      += $(EXTRA_INCFLAGS)

STRIP_ALL   ?= 1
LDFLAGS     += -shared -fPIC -Wl,-soname,$(SONAME) -Wl,--exclude-libs,ALL
ifeq ($(STRIP_ALL),1)
LDFLAGS     += -Wl,--strip-all
endif
LDFLAGS     += -Wl,--version-script=$(HERE)/hcn_music.map
ifneq ($(MP_LIBDIR),)
LDFLAGS     += -L$(MP_LIBDIR) -Wl,-rpath-link,$(MP_LIBDIR)
endif
LDFLAGS     += $(EXTRA_LDFLAGS)
LDLIBS      += -lmusicplayer -lpthread

.PHONY: all clean install check test
all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $(OBJS) $(LDLIBS)

define compile_rule
$(BUILD)/$(notdir $(basename $(1))).o: $(1)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -MMD -MP -c $$< -o $$@
endef
$(foreach s,$(SRCS),$(eval $(call compile_rule,$(s))))

check: $(TARGET)
	@$(NM) -D --defined-only $(TARGET) | awk '$$2 ~ /[TtWwDdBbRr]/ {print $$3}' | sort > $(BUILD)/exports.txt
	@grep -oE '\bhcn_music_[a-z_]+\(' $(HERE)/include/hcn_music.h | tr -d '(' | sort -u > $(BUILD)/declared.txt
	@bad=$$(grep -v '^hcn_music_' $(BUILD)/exports.txt || true); \
	if [ -n "$$bad" ]; then echo "unexpected exports:"; echo "$$bad"; exit 1; fi
	@if ! cmp -s $(BUILD)/exports.txt $(BUILD)/declared.txt; then \
		echo "exports differ from header:"; diff $(BUILD)/declared.txt $(BUILD)/exports.txt; exit 1; fi
	@echo "exports: $$(wc -l < $(BUILD)/exports.txt) symbols, match hcn_music.h"

test:
	ADAPTER_DIR=$(ADAPTER_DIR) $(HERE)/test/run_tests.sh
	ADAPTER_DIR=$(ADAPTER_DIR) $(HERE)/test/run_stack_tests.sh plain
	ADAPTER_DIR=$(ADAPTER_DIR) $(HERE)/test/run_stack_tests.sh asan

install: $(TARGET)
	install -m 0755 -D $(TARGET) $(DESTDIR)/usr/lib/$(TARGET)
	install -m 0644 -D $(HERE)/include/hcn_music.h $(DESTDIR)/usr/include/mw/hcn_music.h

clean:
	rm -rf $(BUILD) $(TARGET)

-include $(shell find $(BUILD) -name '*.d' 2>/dev/null)
