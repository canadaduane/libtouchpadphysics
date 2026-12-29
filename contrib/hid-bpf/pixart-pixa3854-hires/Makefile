PREFIX   ?= /usr/local
BINDIR   := $(PREFIX)/bin
BPF_DIR  := $(PREFIX)/lib/firmware/hid/bpf
UDEV_DIR ?= /etc/udev/rules.d

CC       ?= cc
CLANG    ?= clang

BPF_OBJ  := pixart_pixa3854_hires.bpf.o
BIN      := tpp-pixart-hires
TEST_BIN := test_hires

BPF_CFLAGS := -target bpf -O2 -g -Wall -Wextra -Werror
HOST_CFLAGS := -std=c11 -O2 -Wall -Wextra -Werror \
	-DPIXART_HIRES_BINDIR='"$(BINDIR)"' \
	-DPIXART_HIRES_BPF_PATH='"$(BPF_DIR)/$(BPF_OBJ)"' \
	-DPIXART_HIRES_UDEV_RULE_PATH='"$(UDEV_DIR)/99-tpp-pixart-hires.rules"'
TEST_CFLAGS := -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined

.PHONY: all test install uninstall clean

all: $(BPF_OBJ) $(BIN)

$(BPF_OBJ): pixart_pixa3854_hires.bpf.c pixart_hires_rdesc.h
	$(CLANG) $(BPF_CFLAGS) -c $< -o $@

$(BIN): tpp_pixart_hires.c pixart_hires_rdesc.h
	$(CC) $(HOST_CFLAGS) $< -o $@ -ldl

$(TEST_BIN): test_hires.c tpp_pixart_hires.c pixart_hires_rdesc.h
	$(CC) $(TEST_CFLAGS) $< -o $@

test: $(BPF_OBJ) $(BIN) $(TEST_BIN)
	./$(TEST_BIN) ./$(BPF_OBJ)

install: all
	install -d -m 0755 $(DESTDIR)$(BINDIR) $(DESTDIR)$(BPF_DIR) $(DESTDIR)$(UDEV_DIR)
	install -m 0755 $(BIN) $(DESTDIR)$(BINDIR)/$(BIN)
	install -m 0644 $(BPF_OBJ) $(DESTDIR)$(BPF_DIR)/$(BPF_OBJ)
	sed 's|@BINDIR@|$(BINDIR)|g' 99-tpp-pixart-hires.rules.in > $(DESTDIR)$(UDEV_DIR)/99-tpp-pixart-hires.rules
	chmod 0644 $(DESTDIR)$(UDEV_DIR)/99-tpp-pixart-hires.rules
	@if [ -z "$(DESTDIR)" ]; then \
		udevadm control --reload-rules && \
		$(BINDIR)/$(BIN) attach; \
	fi

uninstall:
	@if [ -x "$(BINDIR)/$(BIN)" ]; then \
		$(BINDIR)/$(BIN) uninstall; \
	else \
		rm -f $(UDEV_DIR)/99-tpp-pixart-hires.rules $(BPF_DIR)/$(BPF_OBJ) $(BINDIR)/$(BIN); \
		udevadm control --reload-rules || true; \
	fi

clean:
	rm -f $(BPF_OBJ) $(BIN) $(TEST_BIN)
