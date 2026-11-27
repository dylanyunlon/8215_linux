# Makefile for cmus ported modules
# Standalone build for verification; in production, integrate into musicplayer_awtk.mk

CC       ?= gcc
CFLAGS   ?= -Wall -I.
# For AC8215 cross-compile, override CC and CFLAGS:
#   make CC=arm-linux-gnueabihf-gcc CFLAGS="-Wall -I. -march=armv7-a"

SRCS = hcn_tag_compat.c xmalloc.c file.c convert.c uchar.c gbuf.c \
       keyval.c id3.c comment.c cue.c cue_utils.c
OBJS = $(SRCS:.c=.o)

# Static library
libhcn_tag_port.a: $(OBJS)
	$(AR) rcs $@ $^

# Test program
test_hcn_tag_port: test_hcn_tag_port.c libhcn_tag_port.a
	$(CC) $(CFLAGS) -o $@ $< -L. -lhcn_tag_port

# Individual object rules
%.o: %.c
	$(CC) $(CFLAGS) -c -o $@ $<

.PHONY: clean test
clean:
	rm -f *.o libhcn_tag_port.a test_hcn_tag_port

test: test_hcn_tag_port
	./test_hcn_tag_port
