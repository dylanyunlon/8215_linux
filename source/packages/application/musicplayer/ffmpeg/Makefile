CC          ?= gcc
SYSROOT_DIR ?= /
LIBDIR       = $(SYSROOT_DIR)/usr/lib
PCDIR        = $(LIBDIR)/pkgconfig
FF_LIBS      = avformat avcodec swresample avutil
FF_A         = $(foreach l,$(FF_LIBS),$(LIBDIR)/lib$(l).a)
FF_PRIVATE   = $(sort $(filter-out -lav% -lsw% -L% -Wl%,$(shell sed -n 's/^Libs\(\.private\)\{0,1\}://p' $(foreach l,$(FF_LIBS),$(PCDIR)/lib$(l).pc))))
TARGET       = libffmpeg.so

all: $(TARGET)

$(TARGET): $(FF_A) libffmpeg.map
	$(CC) -shared -fPIC --sysroot=$(SYSROOT_DIR) -o $@ \
		-Wl,-soname,$(TARGET) -Wl,--version-script=libffmpeg.map -Wl,-Bsymbolic -Wl,--no-undefined \
		-Wl,--whole-archive $(FF_A) -Wl,--no-whole-archive \
		-L$(LIBDIR) $(FF_PRIVATE) -lm -lpthread
	@echo "[musicplayer] Built: $@ from $(notdir $(FF_A)) with $(FF_PRIVATE)"

clean:
	rm -f $(TARGET)

.PHONY: all clean
