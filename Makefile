CC ?= cc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Werror -fPIC -fvisibility=hidden -Iinclude
LDFLAGS ?= -lm

SRCS = \
	src/physics_model.c \
	src/resampler.c \
	src/tap_click.c \
	src/engine.c \
	src/evdev_decoder.c

OBJS = $(SRCS:.c=.o)

all: libtouchpadphysics.so libtouchpadphysics.a

%.o: %.c
	$(CC) $(CFLAGS) -DTPP_BUILDING_SHARED -c $< -o $@

libtouchpadphysics.so: $(OBJS)
	$(CC) -shared $(OBJS) -o $@ $(LDFLAGS)

libtouchpadphysics.a: $(OBJS)
	$(AR) rcs $@ $(OBJS)

clean:
	rm -f $(OBJS) libtouchpadphysics.so libtouchpadphysics.a

.PHONY: all clean
