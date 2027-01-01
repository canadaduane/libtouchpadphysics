CC ?= cc
AR ?= ar
CPPFLAGS ?=
CFLAGS ?= -O2 -Wall -Wextra -Werror
LDFLAGS ?=
LDLIBS ?= -lm

TPP_CPPFLAGS = -Iinclude $(CPPFLAGS)
TPP_CFLAGS = -std=c11 -fPIC -fvisibility=hidden $(CFLAGS)

SRCS = \
	src/physics_model.c \
	src/resampler.c \
	src/tap_click.c \
	src/engine.c \
	src/evdev_decoder.c \
	src/log.c \
	src/config_overrides.c

HEADERS = \
	include/touchpadphysics.h \
	include/touchpadphysics-log.h \
	include/touchpadphysics-tuning.h \
	include/touchpadphysics-evdev.h \
	src/tpp_internal.h \
	src/ascii_internal.h \
	src/log_internal.h \
	src/physics_model_internal.h \
	src/resampler_internal.h \
	src/tap_click_internal.h

OBJS = $(SRCS:.c=.o)

all: libtouchpadphysics.so libtouchpadphysics.a

$(OBJS): $(HEADERS)

%.o: %.c
	$(CC) $(TPP_CPPFLAGS) $(TPP_CFLAGS) -DTPP_BUILDING_SHARED -c $< -o $@

libtouchpadphysics.so: $(OBJS)
	$(CC) -shared $(LDFLAGS) $(OBJS) -o $@ $(LDLIBS)

libtouchpadphysics.a: $(OBJS)
	$(AR) rcs $@ $(OBJS)

clean:
	rm -f $(OBJS) libtouchpadphysics.so libtouchpadphysics.a

.PHONY: all clean
