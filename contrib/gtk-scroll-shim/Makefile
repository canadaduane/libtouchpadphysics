PREFIX   ?= /usr/local
SHIM_DIR ?= $(PREFIX)/lib/tpp-gtk-scroll-shim

CC ?= cc

SHIM_SO      := libtpp_gtk_scroll_shim.so
UNIT_BIN     := test_gtk_scroll_shim_unit
RUNNER_BIN   := test_gtk_scroll_shim_runner
MOCK_DIR     := test-mocks

SHIM_CFLAGS   := -std=c11 -O2 -fPIC -fvisibility=hidden -pthread -Wall -Wextra -Werror
UNIT_CFLAGS   := -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -DTPP_SHIM_UNIT_TEST
RUNNER_CFLAGS := -std=c11 -O1 -g -Wall -Wextra -Werror
MOCK_CFLAGS   := -std=c11 -O2 -fPIC -Wall -Wextra -Werror
LDLIBS        := -ldl
UNIT_LDLIBS   := -lm
RUNNER_LDLIBS := -ldl -lm -pthread

MOCK_LIBS := \
	$(MOCK_DIR)/libgdk-3.so.0 \
	$(MOCK_DIR)/libgtk-4.so.1 \
	$(MOCK_DIR)/libwebkit2gtk-4.1.so.0 \
	$(MOCK_DIR)/libwebkitgtk-6.0.so.4 \
	$(MOCK_DIR)/libxul.so

.PHONY: all test install uninstall clean

all: $(SHIM_SO)

$(SHIM_SO): tpp_gtk_scroll_shim.c
	$(CC) $(CPPFLAGS) $(SHIM_CFLAGS) $(CFLAGS) -shared $(LDFLAGS) $< -o $@ $(LDLIBS)

$(UNIT_BIN): test_gtk_scroll_shim.c tpp_gtk_scroll_shim.c ../../tests/tpp_test.h
	$(CC) -I../../tests $(CPPFLAGS) $(UNIT_CFLAGS) $(CFLAGS) $(LDFLAGS) test_gtk_scroll_shim.c -o $@ $(UNIT_LDLIBS)

$(RUNNER_BIN): test_gtk_scroll_shim.c test_mocks.h ../../tests/tpp_test.h
	$(CC) -I. -I../../tests $(CPPFLAGS) $(RUNNER_CFLAGS) $(CFLAGS) $(LDFLAGS) test_gtk_scroll_shim.c -o $@ $(RUNNER_LDLIBS)

$(MOCK_DIR):
	mkdir -p $(MOCK_DIR)

$(MOCK_DIR)/libgdk-3.so.0: Makefile test_mocks.h | $(MOCK_DIR)
	printf '%s\n' \
		'#include "test_mocks.h"' \
		'MockDevice *gdk_event_get_source_device(const MockEvent *e) { return e ? e->device : 0; }' \
		'int gdk_device_get_source(MockDevice *d) { return d ? d->source : 0; }' \
		'int gdk_event_get_scroll_deltas(const MockEvent *e, double *x, double *y) {' \
		'  if (!e) return 0; if (x) *x = e->dx; if (y) *y = e->dy; return 1;' \
		'}' \
		'int gdk_event_is_scroll_stop_event(const MockEvent *e) { return e ? e->is_stop : 0; }' \
		| $(CC) -I. $(CPPFLAGS) $(MOCK_CFLAGS) $(CFLAGS) -shared $(LDFLAGS) -Wl,-soname,libgdk-3.so.0 -x c - -o $@

$(MOCK_DIR)/libgtk-4.so.1: Makefile test_mocks.h | $(MOCK_DIR)
	printf '%s\n' \
		'#include "test_mocks.h"' \
		'MockDevice *gdk_event_get_device(MockEvent *e) { return e ? e->device : 0; }' \
		'int gdk_device_get_source(MockDevice *d) { return d ? d->source : 0; }' \
		'int gdk_scroll_event_is_stop(MockEvent *e) { return e ? e->is_stop : 0; }' \
		| $(CC) -I. $(CPPFLAGS) $(MOCK_CFLAGS) $(CFLAGS) -shared $(LDFLAGS) -Wl,-soname,libgtk-4.so.1 -x c - -o $@

$(MOCK_DIR)/libwebkit2gtk-4.1.so.0: Makefile | $(MOCK_DIR)
	printf 'int tpp_mock_webkit41(void) { return 1; }\n' \
		| $(CC) $(CPPFLAGS) $(MOCK_CFLAGS) $(CFLAGS) -shared $(LDFLAGS) -Wl,-soname,libwebkit2gtk-4.1.so.0 -x c - -o $@

$(MOCK_DIR)/libwebkitgtk-6.0.so.4: Makefile | $(MOCK_DIR)
	printf 'int tpp_mock_webkit60(void) { return 1; }\n' \
		| $(CC) $(CPPFLAGS) $(MOCK_CFLAGS) $(CFLAGS) -shared $(LDFLAGS) -Wl,-soname,libwebkitgtk-6.0.so.4 -x c - -o $@

$(MOCK_DIR)/libxul.so: Makefile | $(MOCK_DIR)
	printf 'int tpp_mock_xul(void) { return 1; }\n' \
		| $(CC) $(CPPFLAGS) $(MOCK_CFLAGS) $(CFLAGS) -shared $(LDFLAGS) -Wl,-soname,libxul.so -x c - -o $@

test: $(SHIM_SO) $(UNIT_BIN) $(RUNNER_BIN) $(MOCK_LIBS)
	./$(UNIT_BIN)
	@echo "Checking exported dynamic symbols..."
	@exports="$$(nm -D --defined-only --format=posix $(SHIM_SO) | awk '$$2 ~ /^[TDRBWV]$$/ { print $$1 }' | LC_ALL=C sort)"; \
	expected="$$(printf '%s\n' gdk_event_get_scroll_deltas gdk_event_is_scroll_stop_event gdk_scroll_event_is_stop)"; \
	if [ "$$exports" != "$$expected" ]; then \
		echo "FAIL: unexpected exported symbols:" >&2; \
		echo "$$exports" >&2; \
		exit 1; \
	fi
	@echo "Checking undefined glibc symbol versions..."
	@arch="$$(uname -m)"; \
	if [ "$$arch" = "x86_64" ] || [ "$$arch" = "aarch64" ] || [ "$$arch" = "arm64" ]; then \
		if nm -D -u $(SHIM_SO) | grep -Eq 'GLIBC_2\.3[4-9]|GLIBC_2\.[4-9][0-9]'; then \
			echo "FAIL: binary requires glibc >= 2.34 symbols:" >&2; \
			nm -D -u $(SHIM_SO) >&2; \
			exit 1; \
		fi; \
	fi
	@echo "Running LD_PRELOAD integration scenarios..."
	LD_LIBRARY_PATH=./$(MOCK_DIR) LD_PRELOAD=./$(SHIM_SO) ./$(RUNNER_BIN) webkit4
	LD_LIBRARY_PATH=./$(MOCK_DIR) LD_PRELOAD=./$(SHIM_SO) ./$(RUNNER_BIN) webkit4-local
	LD_LIBRARY_PATH=./$(MOCK_DIR) LD_PRELOAD=./$(SHIM_SO) TPP_GTK_SCROLL_SCALE=0.5 TPP_GTK_SCROLL_KEEP_STOP=1 ./$(RUNNER_BIN) webkit4-keep-stop
	LD_LIBRARY_PATH=./$(MOCK_DIR) LD_PRELOAD=./$(SHIM_SO) TPP_GTK_SCROLL_PROFILE=off ./$(RUNNER_BIN) webkit4-off
	LD_LIBRARY_PATH=./$(MOCK_DIR) LD_PRELOAD=./$(SHIM_SO) TPP_GTK_SCROLL_PROFILE=gtk3_overlong_profile_value_that_exceeds_the_64_byte_snapshot_buffer_limit ./$(RUNNER_BIN) webkit4-off
	LD_LIBRARY_PATH=./$(MOCK_DIR) LD_PRELOAD=./$(SHIM_SO) ./$(RUNNER_BIN) gecko
	LD_LIBRARY_PATH=./$(MOCK_DIR) LD_PRELOAD=./$(SHIM_SO) TPP_GTK_SCROLL_PROFILE=webkit2gtk-4 TPP_GTK_SCROLL_SCALE=0.5 ./$(RUNNER_BIN) gecko-profile-override
	LD_LIBRARY_PATH=./$(MOCK_DIR) LD_PRELOAD=./$(SHIM_SO) ./$(RUNNER_BIN) gtk3-default
	LD_LIBRARY_PATH=./$(MOCK_DIR) LD_PRELOAD=./$(SHIM_SO) TPP_GTK_SCROLL_PROFILE=gtk3 ./$(RUNNER_BIN) gtk3-opt-in
	LD_LIBRARY_PATH=./$(MOCK_DIR) LD_PRELOAD=./$(SHIM_SO) ./$(RUNNER_BIN) gtk3-lazy-webkit4
	LD_LIBRARY_PATH=./$(MOCK_DIR) LD_PRELOAD=./$(SHIM_SO) ./$(RUNNER_BIN) env-snapshot-and-mt-reprobe
	LD_LIBRARY_PATH=./$(MOCK_DIR) LD_PRELOAD=./$(SHIM_SO) ./$(RUNNER_BIN) webkit6
	LD_LIBRARY_PATH=./$(MOCK_DIR) LD_PRELOAD=./$(SHIM_SO) ./$(RUNNER_BIN) webkit6-local
	LD_LIBRARY_PATH=./$(MOCK_DIR) LD_PRELOAD=./$(SHIM_SO) ./$(RUNNER_BIN) gtk4-plain

install: all
	install -d -m 0755 "$(DESTDIR)$(SHIM_DIR)"
	install -m 0755 $(SHIM_SO) "$(DESTDIR)$(SHIM_DIR)/$(SHIM_SO)"

uninstall:
	rm -f "$(DESTDIR)$(SHIM_DIR)/$(SHIM_SO)"
	rmdir "$(DESTDIR)$(SHIM_DIR)" 2>/dev/null || true

clean:
	rm -rf $(SHIM_SO) $(UNIT_BIN) $(RUNNER_BIN) $(MOCK_DIR)
