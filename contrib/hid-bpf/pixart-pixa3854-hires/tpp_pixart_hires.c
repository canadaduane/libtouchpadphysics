// SPDX-License-Identifier: GPL-2.0
/* Standalone CLI and udev attach helper for optional PIXA3854 96 steps/mm (8x) HID-BPF unlock.
 *
 * Uses dlopen("libbpf.so.1") at runtime so building requires zero libbpf-dev headers.
 * Subcommands: attach, unload, status, uninstall.
 */
#define _POSIX_C_SOURCE 200809L

#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/hidraw.h>
#include <linux/input.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "pixart_hires_rdesc.h"

#ifndef PIXART_HIRES_BINDIR
#define PIXART_HIRES_BINDIR "/usr/local/bin"
#endif

#ifndef PIXART_HIRES_BPF_PATH
#define PIXART_HIRES_BPF_PATH "/usr/local/lib/firmware/hid/bpf/pixart_pixa3854_hires.bpf.o"
#endif

#ifndef PIXART_HIRES_UDEV_RULE_PATH
#define PIXART_HIRES_UDEV_RULE_PATH "/etc/udev/rules.d/99-tpp-pixart-hires.rules"
#endif

#define PIXART_HIRES_PIN_DIR           "/sys/fs/bpf/hid"
#define PIXART_HIRES_PIN_PREFIX        "tpp_pixart_pixa3854_hires_"
#define PIXART_HIRES_OPS_MAP_NAME      "pixart_pixa3854_hires_ops"
#define PIXART_HIRES_PATH_MAX          512
#define PIXART_HIRES_LOCK_ATTEMPTS     10
#define PIXART_HIRES_LOCK_SLEEP_NS     10000000L
#define PIXART_HIRES_IOCTL_RETRIES     3
#define PIXART_HIRES_IOCTL_SLEEP_NS    5000000L
#define PIXART_HIRES_ATTACH_WAIT_STEPS 30 /* 30 * 50 ms = 1.5 s */
#define PIXART_HIRES_UNLOAD_WAIT_STEPS 40 /* 40 * 50 ms = 2.0 s */
#define PIXART_HIRES_POLL_SLEEP_NS     50000000L

typedef enum {
    PIXART_HIRES_SYNC_8X = 0,
    PIXART_HIRES_SYNC_1X,
    PIXART_HIRES_MISMATCH,
    PIXART_HIRES_INCOMPLETE,
} pixart_hires_sync_state_t;

typedef struct {
    bool has_pin_info;
    bool pin_present;
    bool has_evdev;
    uint32_t evdev_x_max;
    uint32_t evdev_y_max;
    bool has_ram;
    uint32_t ram_width;
    uint32_t ram_height;
} pixart_hires_snapshot_t;

typedef enum {
    PIXART_HIRES_CMD_ATTACH = 0,
    PIXART_HIRES_CMD_UNLOAD,
    PIXART_HIRES_CMD_STATUS,
    PIXART_HIRES_CMD_UNINSTALL,
    PIXART_HIRES_CMD_HELP,
} pixart_hires_cmd_t;

typedef struct {
    pixart_hires_cmd_t cmd;
    const char *obj_path;
    const char *hid_dev_arg;
    uint32_t hid_id;
    bool force;
    bool verbose;
} pixart_hires_cli_t;

/* -------------------- Pure functional core -------------------- */

static uint16_t read_u16_le(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8U);
}

static uint32_t read_u32_le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8U) |
           ((uint32_t)p[2] << 16U) | ((uint32_t)p[3] << 24U);
}

static uint64_t read_u64_le(const uint8_t *p) {
    return (uint64_t)read_u32_le(p) | ((uint64_t)read_u32_le(p + 4U) << 32U);
}

static void write_i32_le(uint8_t *p, int32_t v) {
    uint32_t u = (uint32_t)v;
    p[0] = (uint8_t)(u & 0xFFU);
    p[1] = (uint8_t)((u >> 8U) & 0xFFU);
    p[2] = (uint8_t)((u >> 16U) & 0xFFU);
    p[3] = (uint8_t)((u >> 24U) & 0xFFU);
}

static bool parse_exact_hex_u32(const char *s, size_t n_digits, uint32_t *out) {
    if (!s || n_digits == 0U || n_digits > 8U) return false;
    uint32_t val = 0U;
    for (size_t i = 0U; i < n_digits; i++) {
        unsigned char c = (unsigned char)s[i];
        uint32_t nib;
        if (c >= '0' && c <= '9') {
            nib = (uint32_t)(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            nib = (uint32_t)(c - 'a' + 10);
        } else if (c >= 'A' && c <= 'F') {
            nib = (uint32_t)(c - 'A' + 10);
        } else {
            return false;
        }
        val = (val << 4U) | nib;
    }
    *out = val;
    return true;
}

/* Match "0018:093A:0274.XXXX" (case-insensitive hex) and extract nonzero hid_id. */
bool pixart_hires_parse_hid_devname(const char *name, uint32_t *hid_id_out) {
    if (!name || !hid_id_out) return false;
    if (strlen(name) != 19U) return false;
    if (name[4] != ':' || name[9] != ':' || name[14] != '.') return false;

    uint32_t bus = 0U, vid = 0U, pid = 0U, hid_id = 0U;
    if (!parse_exact_hex_u32(name + 0U, 4U, &bus) ||
        !parse_exact_hex_u32(name + 5U, 4U, &vid) ||
        !parse_exact_hex_u32(name + 10U, 4U, &pid) ||
        !parse_exact_hex_u32(name + 15U, 4U, &hid_id)) {
        return false;
    }
    if (bus != PIXART_HIRES_BUS_I2C || vid != PIXART_HIRES_VID ||
        pid != PIXART_HIRES_PID || hid_id == 0U) {
        return false;
    }
    *hid_id_out = hid_id;
    return true;
}

/* Match "tpp_pixart_pixa3854_hires_XXXX" in /sys/fs/bpf/hid/ and extract nonzero hid_id. */
bool pixart_hires_pin_name_matches(const char *entry_name, uint32_t *hid_id_out) {
    if (!entry_name || !hid_id_out) return false;
    const size_t prefix_len = sizeof(PIXART_HIRES_PIN_PREFIX) - 1U;
    if (strlen(entry_name) != prefix_len + 4U) return false;
    if (memcmp(entry_name, PIXART_HIRES_PIN_PREFIX, prefix_len) != 0) return false;

    uint32_t hid_id = 0U;
    if (!parse_exact_hex_u32(entry_name + prefix_len, 4U, &hid_id) || hid_id == 0U) {
        return false;
    }
    *hid_id_out = hid_id;
    return true;
}

/* Patch hid_id (first int32) of .struct_ops.link in an ELF64 little-endian BPF object buffer. */
bool pixart_hires_elf_patch_hid_id(uint8_t *elf, size_t elf_len, int32_t hid_id) {
    if (!elf || elf_len < 64U || hid_id <= 0) return false;

    /* ELF64 header magic, class=ELFCLASS64 (2), data=ELFDATA2LSB (1), machine=EM_BPF (247). */
    if (elf[0] != 0x7FU || elf[1] != 'E' || elf[2] != 'L' || elf[3] != 'F') return false;
    if (elf[4] != 2U || elf[5] != 1U) return false;
    if (read_u16_le(elf + 18U) != 247U) return false;

    uint64_t e_shoff = read_u64_le(elf + 40U);
    uint16_t e_shentsize = read_u16_le(elf + 58U);
    uint16_t e_shnum = read_u16_le(elf + 60U);
    uint16_t e_shstrndx = read_u16_le(elf + 62U);

    if (e_shentsize < 64U || e_shnum == 0U || e_shstrndx >= e_shnum) return false;
    if (e_shoff > elf_len) return false;
    uint64_t sh_table_bytes = (uint64_t)e_shnum * (uint64_t)e_shentsize;
    if (sh_table_bytes > (uint64_t)elf_len - e_shoff) return false;

    uint64_t str_sh = e_shoff + (uint64_t)e_shstrndx * (uint64_t)e_shentsize;
    uint64_t shstr_off = read_u64_le(elf + str_sh + 24U);
    uint64_t shstr_size = read_u64_le(elf + str_sh + 32U);
    if (shstr_off > elf_len || shstr_size > (uint64_t)elf_len - shstr_off) return false;

    static const char target_sec[] = ".struct_ops.link";
    const size_t target_len = sizeof(target_sec) - 1U;

    for (uint16_t i = 0U; i < e_shnum; i++) {
        uint64_t sh = e_shoff + (uint64_t)i * (uint64_t)e_shentsize;
        uint32_t sh_name = read_u32_le(elf + sh + 0U);
        uint32_t sh_type = read_u32_le(elf + sh + 4U);
        uint64_t sh_offset = read_u64_le(elf + sh + 24U);
        uint64_t sh_size = read_u64_le(elf + sh + 32U);

        if ((uint64_t)sh_name >= shstr_size) continue;
        uint64_t max_name_len = shstr_size - (uint64_t)sh_name;
        if (max_name_len <= target_len) continue;

        const uint8_t *name_ptr = elf + shstr_off + sh_name;
        if (memcmp(name_ptr, target_sec, target_len) == 0 && name_ptr[target_len] == '\0') {
            if (sh_type == 8U) return false; /* SHT_NOBITS has no file payload */
            if (sh_size < 4U || sh_offset > (uint64_t)elf_len - 4U) return false;
            write_i32_le(elf + sh_offset, hid_id);
            return true;
        }
    }
    return false;
}

pixart_hires_sync_state_t pixart_hires_classify_status(const pixart_hires_snapshot_t *snap) {
    if (!snap) return PIXART_HIRES_INCOMPLETE;

    bool evdev_8x = snap->has_evdev &&
                    snap->evdev_x_max == PIXART_HIRES_TARGET_X_MAX &&
                    snap->evdev_y_max == PIXART_HIRES_TARGET_Y_MAX;
    bool evdev_1x = snap->has_evdev &&
                    snap->evdev_x_max == PIXART_HIRES_STOCK_X_MAX &&
                    snap->evdev_y_max == PIXART_HIRES_STOCK_Y_MAX;
    bool ram_8x = snap->has_ram &&
                  snap->ram_width == PIXART_HIRES_TARGET_WIDTH &&
                  snap->ram_height == PIXART_HIRES_TARGET_HEIGHT;
    bool ram_1x = snap->has_ram &&
                  snap->ram_width == PIXART_HIRES_STOCK_WIDTH &&
                  snap->ram_height == PIXART_HIRES_STOCK_HEIGHT;

    if (snap->has_evdev && snap->has_ram) {
        if (evdev_8x && ram_8x) {
            /* Warm reboot can preserve 8x RAM and firmware-generated 8x rdesc without a BPF pin. */
            return PIXART_HIRES_SYNC_8X;
        }
        if (evdev_1x && ram_1x) {
            if (snap->has_pin_info && snap->pin_present) {
                return PIXART_HIRES_MISMATCH;
            }
            return PIXART_HIRES_SYNC_1X;
        }
        return PIXART_HIRES_MISMATCH;
    }

    if (snap->has_pin_info && snap->has_evdev && snap->pin_present && !evdev_8x) {
        return PIXART_HIRES_MISMATCH;
    }
    return PIXART_HIRES_INCOMPLETE;
}

bool pixart_hires_parse_cli(int argc, const char *const *argv,
                            pixart_hires_cli_t *out,
                            const char **err_msg_out,
                            const char **err_tok_out) {
    if (err_msg_out) *err_msg_out = NULL;
    if (err_tok_out) *err_tok_out = NULL;
    if (!out || argc < 2 || !argv || !argv[1]) return false;

    memset(out, 0, sizeof(*out));
    out->obj_path = PIXART_HIRES_BPF_PATH;

    const char *cmd = argv[1];
    if (strcmp(cmd, "-h") == 0 || strcmp(cmd, "--help") == 0) {
        out->cmd = PIXART_HIRES_CMD_HELP;
        return true;
    } else if (strcmp(cmd, "attach") == 0) {
        out->cmd = PIXART_HIRES_CMD_ATTACH;
    } else if (strcmp(cmd, "unload") == 0) {
        out->cmd = PIXART_HIRES_CMD_UNLOAD;
    } else if (strcmp(cmd, "status") == 0) {
        out->cmd = PIXART_HIRES_CMD_STATUS;
    } else if (strcmp(cmd, "uninstall") == 0) {
        out->cmd = PIXART_HIRES_CMD_UNINSTALL;
    } else {
        if (err_msg_out) *err_msg_out = "unknown command";
        if (err_tok_out) *err_tok_out = cmd;
        return false;
    }

    for (int i = 2; i < argc; i++) {
        const char *arg = argv[i];
        if (!arg) {
            if (err_msg_out) *err_msg_out = "unknown option";
            if (err_tok_out) *err_tok_out = "";
            return false;
        }
        if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0) {
            out->cmd = PIXART_HIRES_CMD_HELP;
            return true;
        } else if (strcmp(arg, "--hid-dev") == 0) {
            if (i + 1 >= argc || !argv[i + 1]) {
                if (err_msg_out) *err_msg_out = "missing argument for";
                if (err_tok_out) *err_tok_out = arg;
                return false;
            }
            out->hid_dev_arg = argv[++i];
        } else if (strcmp(arg, "--obj") == 0) {
            if (out->cmd != PIXART_HIRES_CMD_ATTACH) {
                if (err_msg_out) *err_msg_out = "option only valid for attach";
                if (err_tok_out) *err_tok_out = arg;
                return false;
            }
            if (i + 1 >= argc || !argv[i + 1]) {
                if (err_msg_out) *err_msg_out = "missing argument for";
                if (err_tok_out) *err_tok_out = arg;
                return false;
            }
            out->obj_path = argv[++i];
        } else if (strcmp(arg, "--force") == 0) {
            if (out->cmd != PIXART_HIRES_CMD_ATTACH) {
                if (err_msg_out) *err_msg_out = "option only valid for attach";
                if (err_tok_out) *err_tok_out = arg;
                return false;
            }
            out->force = true;
        } else if (strcmp(arg, "-v") == 0 || strcmp(arg, "--verbose") == 0) {
            if (out->cmd != PIXART_HIRES_CMD_ATTACH) {
                if (err_msg_out) *err_msg_out = "option only valid for attach";
                if (err_tok_out) *err_tok_out = arg;
                return false;
            }
            out->verbose = true;
        } else {
            if (err_msg_out) *err_msg_out = "unknown option";
            if (err_tok_out) *err_tok_out = arg;
            return false;
        }
    }

    if (out->hid_dev_arg) {
        uint32_t hid_id = 0U;
        if (!pixart_hires_parse_hid_devname(out->hid_dev_arg, &hid_id)) {
            if (err_msg_out) {
                *err_msg_out = "unsupported HID device (expected 0018:093A:0274.XXXX)";
            }
            if (err_tok_out) *err_tok_out = out->hid_dev_arg;
            return false;
        }
        out->hid_id = hid_id;
    }

    return true;
}

/* -------------------- Imperative OS shell -------------------- */

#ifndef TPP_PIXART_HIRES_NO_MAIN

typedef int (*libbpf_print_fn_t)(int level, const char *fmt, va_list args);

typedef struct {
    void *handle;
    libbpf_print_fn_t (*set_print)(libbpf_print_fn_t fn);
    void *(*open_mem)(const void *obj_buf, size_t obj_buf_sz, const void *opts);
    void *(*find_map_by_name)(const void *obj, const char *name);
    int (*load)(void *obj);
    void (*close)(void *obj);
    void *(*attach_struct_ops)(const void *map);
    int (*link_pin)(void *link, const char *path);
    int (*link_destroy)(void *link);
} libbpf_api_t;

static bool g_verbose = false;

static int on_libbpf_print(int level, const char *fmt, va_list args) {
    /* LIBBPF_WARN = 0, LIBBPF_INFO = 1, LIBBPF_DEBUG = 2 */
    if (level > 0 && !g_verbose) return 0;
    return vfprintf(stderr, fmt, args);
}

static bool load_libbpf(libbpf_api_t *api) {
    memset(api, 0, sizeof(*api));
    api->handle = dlopen("libbpf.so.1", RTLD_LAZY);
    if (!api->handle) {
        fprintf(stderr, "error: cannot load libbpf.so.1: %s\n", dlerror());
        return false;
    }

#define LOAD_SYM(field, sym)                                                                  \
    do {                                                                                      \
        void *p = dlsym(api->handle, (sym));                                                  \
        if (!p) {                                                                             \
            fprintf(stderr, "error: missing libbpf symbol %s: %s\n", (sym), dlerror());       \
            dlclose(api->handle);                                                             \
            api->handle = NULL;                                                               \
            return false;                                                                     \
        }                                                                                     \
        memcpy(&api->field, &p, sizeof(p));                                                   \
    } while (0)

    LOAD_SYM(set_print, "libbpf_set_print");
    LOAD_SYM(open_mem, "bpf_object__open_mem");
    LOAD_SYM(find_map_by_name, "bpf_object__find_map_by_name");
    LOAD_SYM(load, "bpf_object__load");
    LOAD_SYM(close, "bpf_object__close");
    LOAD_SYM(attach_struct_ops, "bpf_map__attach_struct_ops");
    LOAD_SYM(link_pin, "bpf_link__pin");
    LOAD_SYM(link_destroy, "bpf_link__destroy");
#undef LOAD_SYM

    api->set_print(on_libbpf_print);
    return true;
}

static void sleep_ns(long ns) {
    struct timespec req = { .tv_sec = ns / 1000000000L, .tv_nsec = ns % 1000000000L };
    struct timespec rem = { 0, 0 };
    while (nanosleep(&req, &rem) < 0 && errno == EINTR) {
        req = rem;
    }
}

static bool try_lock_hidraw(int fd) {
    for (int attempt = 0; attempt < PIXART_HIRES_LOCK_ATTEMPTS; attempt++) {
        for (;;) {
            if (flock(fd, LOCK_EX | LOCK_NB) == 0) return true;
            if (errno == EINTR) continue;
            break;
        }
        if (errno != EWOULDBLOCK) return false;
        if (attempt + 1 < PIXART_HIRES_LOCK_ATTEMPTS) {
            sleep_ns(PIXART_HIRES_LOCK_SLEEP_NS);
        }
    }
    return false;
}

static void unlock_hidraw(int fd) {
    while (flock(fd, LOCK_UN) < 0 && errno == EINTR) {
    }
}

static bool hid_set_feature(int fd, const uint8_t *buf, size_t len) {
    uint8_t tmp[16];
    if (len == 0U || len > sizeof(tmp)) return false;
    for (int attempt = 0; attempt < PIXART_HIRES_IOCTL_RETRIES; attempt++) {
        int r;
        do {
            memcpy(tmp, buf, len);
            r = ioctl(fd, HIDIOCSFEATURE(len), tmp);
        } while (r < 0 && errno == EINTR);
        if (r >= 0) return true;
        if (errno == ENODEV || errno == EBADF || errno == EACCES || errno == EPERM) return false;
        if (attempt + 1 < PIXART_HIRES_IOCTL_RETRIES) sleep_ns(PIXART_HIRES_IOCTL_SLEEP_NS);
    }
    return false;
}

static bool hid_get_feature(int fd, uint8_t report_id, uint8_t *buf, size_t len) {
    if (len == 0U || len > 16U) return false;
    for (int attempt = 0; attempt < PIXART_HIRES_IOCTL_RETRIES; attempt++) {
        int r;
        do {
            memset(buf, 0, len);
            buf[0] = report_id;
            r = ioctl(fd, HIDIOCGFEATURE(len), buf);
        } while (r < 0 && errno == EINTR);
        if (r >= (int)len) return true;
        if (r < 0 && (errno == ENODEV || errno == EBADF || errno == EACCES || errno == EPERM)) {
            return false;
        }
        if (attempt + 1 < PIXART_HIRES_IOCTL_RETRIES) sleep_ns(PIXART_HIRES_IOCTL_SLEEP_NS);
    }
    return false;
}

static bool read_user_reg(int fd, uint8_t bank, uint8_t addr, uint8_t *val_out) {
    uint8_t pkt[4] = {
        PIXART_HIRES_REPORT_USER_REG,
        addr,
        (uint8_t)(bank | PIXART_HIRES_READ_FLAG),
        0x00U,
    };
    if (!hid_set_feature(fd, pkt, sizeof(pkt))) return false;
    if (!hid_get_feature(fd, PIXART_HIRES_REPORT_USER_REG, pkt, sizeof(pkt))) return false;
    *val_out = pkt[3];
    return true;
}

static bool write_user_reg(int fd, uint8_t bank, uint8_t addr, uint8_t val) {
    uint8_t pkt[4] = { PIXART_HIRES_REPORT_USER_REG, addr, bank, val };
    return hid_set_feature(fd, pkt, sizeof(pkt));
}

static bool read_nav_dims_locked(int fd, uint32_t *w_out, uint32_t *h_out) {
    uint8_t w_lo = 0U, w_hi = 0U, h_lo = 0U, h_hi = 0U;
    if (!read_user_reg(fd, PIXART_HIRES_USER_BANK_NAV, PIXART_HIRES_REG_WIDTH_LO, &w_lo) ||
        !read_user_reg(fd, PIXART_HIRES_USER_BANK_NAV, PIXART_HIRES_REG_WIDTH_HI, &w_hi) ||
        !read_user_reg(fd, PIXART_HIRES_USER_BANK_NAV, PIXART_HIRES_REG_HEIGHT_LO, &h_lo) ||
        !read_user_reg(fd, PIXART_HIRES_USER_BANK_NAV, PIXART_HIRES_REG_HEIGHT_HI, &h_hi)) {
        return false;
    }
    *w_out = ((uint32_t)w_hi << 8U) | (uint32_t)w_lo;
    *h_out = ((uint32_t)h_hi << 8U) | (uint32_t)h_lo;
    return true;
}

static bool write_nav_dims_locked(int fd, uint32_t width, uint32_t height) {
    /* Write low byte first; high byte latches the 16-bit dimension in PixArt RAM. */
    return write_user_reg(fd, PIXART_HIRES_USER_BANK_NAV, PIXART_HIRES_REG_WIDTH_LO,
                          (uint8_t)(width & 0xFFU)) &&
           write_user_reg(fd, PIXART_HIRES_USER_BANK_NAV, PIXART_HIRES_REG_WIDTH_HI,
                          (uint8_t)((width >> 8U) & 0xFFU)) &&
           write_user_reg(fd, PIXART_HIRES_USER_BANK_NAV, PIXART_HIRES_REG_HEIGHT_LO,
                          (uint8_t)(height & 0xFFU)) &&
           write_user_reg(fd, PIXART_HIRES_USER_BANK_NAV, PIXART_HIRES_REG_HEIGHT_HI,
                          (uint8_t)((height >> 8U) & 0xFFU));
}

static bool discover_pixart_hid_dev(char *dev_name_out, size_t cap, uint32_t *hid_id_out) {
    DIR *dir = opendir("/sys/bus/hid/devices");
    if (!dir) return false;

    bool found = false;
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        uint32_t hid_id = 0U;
        if (pixart_hires_parse_hid_devname(ent->d_name, &hid_id)) {
            int n = snprintf(dev_name_out, cap, "%s", ent->d_name);
            if (n > 0 && (size_t)n < cap) {
                *hid_id_out = hid_id;
                found = true;
            }
            break;
        }
    }
    closedir(dir);
    return found;
}

static bool find_hidraw_for_hid_dev(const char *hid_dev, char *path_out, size_t cap) {
    char dir_path[PIXART_HIRES_PATH_MAX];
    int n = snprintf(dir_path, sizeof(dir_path), "/sys/bus/hid/devices/%s/hidraw", hid_dev);
    if (n <= 0 || (size_t)n >= sizeof(dir_path)) return false;

    DIR *dir = opendir(dir_path);
    if (!dir) return false;
    bool found = false;
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        if (strncmp(ent->d_name, "hidraw", 6) == 0) {
            int wn = snprintf(path_out, cap, "/dev/%s", ent->d_name);
            if (wn > 0 && (size_t)wn < cap) found = true;
            break;
        }
    }
    closedir(dir);
    return found;
}

static int open_locked_hidraw(const char *hid_dev) {
    char hidraw_path[PIXART_HIRES_PATH_MAX];
    if (!find_hidraw_for_hid_dev(hid_dev, hidraw_path, sizeof(hidraw_path))) return -1;

    int fd = open(hidraw_path, O_RDWR | O_CLOEXEC);
    if (fd < 0) return -1;
    if (!try_lock_hidraw(fd)) {
        close(fd);
        return -1;
    }
    return fd;
}

static bool read_pixart_ram_dims(const char *hid_dev, uint32_t *w_out, uint32_t *h_out) {
    int fd = open_locked_hidraw(hid_dev);
    if (fd < 0) return false;
    bool ok = read_nav_dims_locked(fd, w_out, h_out);
    unlock_hidraw(fd);
    close(fd);
    return ok;
}

static bool restore_pixart_stock_ram(const char *hid_dev) {
    int fd = open_locked_hidraw(hid_dev);
    if (fd < 0) return false;

    bool ok = false;
    uint32_t w = 0U, h = 0U;
    if (read_nav_dims_locked(fd, &w, &h) &&
        w == PIXART_HIRES_STOCK_WIDTH && h == PIXART_HIRES_STOCK_HEIGHT) {
        ok = true;
        goto out;
    }

    if (!write_nav_dims_locked(fd, PIXART_HIRES_STOCK_WIDTH, PIXART_HIRES_STOCK_HEIGHT)) {
        goto out;
    }

    if (read_nav_dims_locked(fd, &w, &h) &&
        w == PIXART_HIRES_STOCK_WIDTH && h == PIXART_HIRES_STOCK_HEIGHT) {
        ok = true;
    }

out:
    unlock_hidraw(fd);
    close(fd);
    return ok;
}

/* Find the multitouch event* node under hid_dev (skipping the Mouse sub-device) and read X/Y max. */
static bool read_evdev_mt_max(const char *hid_dev, uint32_t *x_max_out, uint32_t *y_max_out) {
    char input_root[PIXART_HIRES_PATH_MAX];
    int n = snprintf(input_root, sizeof(input_root), "/sys/bus/hid/devices/%s/input", hid_dev);
    if (n <= 0 || (size_t)n >= sizeof(input_root)) return false;

    DIR *in_dir = opendir(input_root);
    if (!in_dir) return false;

    bool found = false;
    struct dirent *in_ent;
    while (!found && (in_ent = readdir(in_dir)) != NULL) {
        if (strncmp(in_ent->d_name, "input", 5) != 0) continue;

        char sub_path[PIXART_HIRES_PATH_MAX];
        n = snprintf(sub_path, sizeof(sub_path), "%s/%s", input_root, in_ent->d_name);
        if (n <= 0 || (size_t)n >= sizeof(sub_path)) continue;

        DIR *sub_dir = opendir(sub_path);
        if (!sub_dir) continue;

        struct dirent *ev_ent;
        while (!found && (ev_ent = readdir(sub_dir)) != NULL) {
            if (strncmp(ev_ent->d_name, "event", 5) != 0) continue;

            char dev_path[PIXART_HIRES_PATH_MAX];
            n = snprintf(dev_path, sizeof(dev_path), "/dev/input/%s", ev_ent->d_name);
            if (n <= 0 || (size_t)n >= sizeof(dev_path)) continue;

            int fd = open(dev_path, O_RDONLY | O_CLOEXEC);
            if (fd < 0) continue;

            unsigned long abs_bits[(ABS_MAX / (sizeof(unsigned long) * 8U)) + 1U];
            memset(abs_bits, 0, sizeof(abs_bits));
            if (ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(abs_bits)), abs_bits) >= 0) {
                size_t word_bits = sizeof(unsigned long) * 8U;
                bool has_mt_x = (abs_bits[ABS_MT_POSITION_X / word_bits] &
                                 (1UL << (ABS_MT_POSITION_X % word_bits))) != 0UL;
                bool has_mt_y = (abs_bits[ABS_MT_POSITION_Y / word_bits] &
                                 (1UL << (ABS_MT_POSITION_Y % word_bits))) != 0UL;
                if (has_mt_x && has_mt_y) {
                    struct input_absinfo ax, ay;
                    if (ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &ax) >= 0 &&
                        ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &ay) >= 0 &&
                        ax.maximum > 0 && ay.maximum > 0) {
                        *x_max_out = (uint32_t)ax.maximum;
                        *y_max_out = (uint32_t)ay.maximum;
                        found = true;
                    }
                }
            }
            close(fd);
        }
        closedir(sub_dir);
    }
    closedir(in_dir);
    return found;
}

static bool read_rdesc_mt_max(const char *hid_dev, uint32_t *x_max_out, uint32_t *y_max_out) {
    char path[PIXART_HIRES_PATH_MAX];
    int n = snprintf(path, sizeof(path), "/sys/bus/hid/devices/%s/report_descriptor", hid_dev);
    if (n <= 0 || (size_t)n >= sizeof(path)) return false;

    int fd;
    do {
        fd = open(path, O_RDONLY | O_CLOEXEC);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) return false;
    uint8_t buf[PIXART_HIRES_RDESC_LEN + 1U];
    size_t off = 0U;
    while (off < sizeof(buf)) {
        ssize_t r = read(fd, buf + off, sizeof(buf) - off);
        if (r < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return false;
        }
        if (r == 0) break;
        off += (size_t)r;
    }
    close(fd);
    if (off != PIXART_HIRES_RDESC_LEN) return false;

    unsigned int x = 0U, y = 0U;
    if (!pixart_hires_rdesc_read_logical_max(buf, PIXART_HIRES_RDESC_LEN, &x, &y)) return false;
    *x_max_out = x;
    *y_max_out = y;
    return true;
}

static void format_pin_path(uint32_t hid_id, char *out, size_t cap) {
    snprintf(out, cap, "%s/%s%04x", PIXART_HIRES_PIN_DIR, PIXART_HIRES_PIN_PREFIX, hid_id);
}

/* Check pin presence for hid_id; sets *has_info_out=false if bpffs directory is unreadable. */
static bool check_pin_present(uint32_t hid_id, bool *has_info_out) {
    char pin_path[PIXART_HIRES_PATH_MAX];
    format_pin_path(hid_id, pin_path, sizeof(pin_path));
    struct stat st;
    if (stat(pin_path, &st) == 0) {
        *has_info_out = true;
        return true;
    }
    if (errno == ENOENT) {
        *has_info_out = true;
        return false;
    }
    *has_info_out = false;
    return false;
}

/* Remove pinned links in /sys/fs/bpf/hid/. If keep_hid_id != 0, preserve that pin. */
static int remove_pins(uint32_t keep_hid_id) {
    DIR *dir = opendir(PIXART_HIRES_PIN_DIR);
    if (!dir) {
        return (errno == ENOENT) ? 0 : -1;
    }

    int removed = 0;
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        uint32_t entry_hid_id = 0U;
        if (!pixart_hires_pin_name_matches(ent->d_name, &entry_hid_id)) continue;
        if (keep_hid_id != 0U && entry_hid_id == keep_hid_id) continue;

        char full_path[PIXART_HIRES_PATH_MAX];
        int n = snprintf(full_path, sizeof(full_path), "%s/%s", PIXART_HIRES_PIN_DIR, ent->d_name);
        if (n > 0 && (size_t)n < sizeof(full_path)) {
            if (unlink(full_path) == 0) removed++;
        }
    }
    closedir(dir);
    return removed;
}

static void gather_snapshot(const char *hid_dev, uint32_t hid_id, bool allow_rdesc_fallback,
                            pixart_hires_snapshot_t *snap, bool *used_rdesc_fallback_out) {
    memset(snap, 0, sizeof(*snap));
    if (used_rdesc_fallback_out) *used_rdesc_fallback_out = false;
    snap->pin_present = check_pin_present(hid_id, &snap->has_pin_info);
    snap->has_evdev = read_evdev_mt_max(hid_dev, &snap->evdev_x_max, &snap->evdev_y_max);
    if (!snap->has_evdev && allow_rdesc_fallback &&
        read_rdesc_mt_max(hid_dev, &snap->evdev_x_max, &snap->evdev_y_max)) {
        snap->has_evdev = true;
        if (used_rdesc_fallback_out) *used_rdesc_fallback_out = true;
    }
    snap->has_ram = read_pixart_ram_dims(hid_dev, &snap->ram_width, &snap->ram_height);
}

static uint8_t *read_entire_file(const char *path, size_t *len_out) {
    int fd;
    do {
        fd = open(path, O_RDONLY | O_CLOEXEC);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) return NULL;

    struct stat st;
    if (fstat(fd, &st) != 0) {
        int err = errno;
        close(fd);
        errno = err;
        return NULL;
    }
    if (st.st_size <= 0) {
        close(fd);
        errno = EINVAL;
        return NULL;
    }
    if (st.st_size > 4 * 1024 * 1024) {
        close(fd);
        errno = EFBIG;
        return NULL;
    }

    size_t sz = (size_t)st.st_size;
    uint8_t *buf = (uint8_t *)malloc(sz);
    if (!buf) {
        int err = errno;
        close(fd);
        errno = err;
        return NULL;
    }

    size_t off = 0U;
    while (off < sz) {
        ssize_t r = read(fd, buf + off, sz - off);
        if (r < 0) {
            if (errno == EINTR) continue;
            int err = errno;
            free(buf);
            close(fd);
            errno = err;
            return NULL;
        }
        if (r == 0) break;
        off += (size_t)r;
    }
    close(fd);
    if (off != sz) {
        free(buf);
        errno = EIO;
        return NULL;
    }
    *len_out = sz;
    return buf;
}

static int run_udevadm_reload(void) {
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        execlp("udevadm", "udevadm", "control", "--reload-rules", (char *)NULL);
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) return -1;
    }
    return (WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 0 : -1;
}

static bool resolve_target_hid(const char *hid_dev_arg, char *dev_out, size_t cap,
                               uint32_t *hid_id_out) {
    if (hid_dev_arg) {
        if (!pixart_hires_parse_hid_devname(hid_dev_arg, hid_id_out)) {
            fprintf(stderr, "error: unsupported HID device '%s' (expected 0018:093A:0274.XXXX)\n",
                    hid_dev_arg);
            return false;
        }
        int n = snprintf(dev_out, cap, "%s", hid_dev_arg);
        return n > 0 && (size_t)n < cap;
    }
    if (!discover_pixart_hid_dev(dev_out, cap, hid_id_out)) {
        fprintf(stderr, "error: no PIXA3854 (0018:093A:0274.*) device found in /sys/bus/hid/devices\n");
        return false;
    }
    return true;
}

static bool write_sysfs_string(const char *path, const char *val) {
    int fd;
    do {
        fd = open(path, O_WRONLY | O_CLOEXEC);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) return false;
    size_t len = strlen(val);
    size_t off = 0U;
    while (off < len) {
        ssize_t w = write(fd, val + off, len - off);
        if (w < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return false;
        }
        if (w == 0) {
            close(fd);
            return false;
        }
        off += (size_t)w;
    }
    close(fd);
    return true;
}

/* Rebind parent i2c-hid driver so Linux re-reads the firmware report descriptor after RAM restore. */
static bool rebind_parent_i2c_hid(const char *hid_dev) {
    char parent_link[PIXART_HIRES_PATH_MAX];
    int n = snprintf(parent_link, sizeof(parent_link), "/sys/bus/hid/devices/%s/..", hid_dev);
    if (n <= 0 || (size_t)n >= sizeof(parent_link)) return false;

    char *parent_real = realpath(parent_link, NULL);
    if (!parent_real) return false;

    bool ok = false;
    char *driver_real = NULL;
    const char *i2c_name = strrchr(parent_real, '/');
    if (!i2c_name || i2c_name[1] == '\0') goto out;
    i2c_name++;

    char driver_link[PIXART_HIRES_PATH_MAX];
    n = snprintf(driver_link, sizeof(driver_link), "%s/driver", parent_real);
    if (n <= 0 || (size_t)n >= sizeof(driver_link)) goto out;

    driver_real = realpath(driver_link, NULL);
    if (!driver_real) goto out;

    char unbind_path[PIXART_HIRES_PATH_MAX];
    char bind_path[PIXART_HIRES_PATH_MAX];
    n = snprintf(unbind_path, sizeof(unbind_path), "%s/unbind", driver_real);
    if (n <= 0 || (size_t)n >= sizeof(unbind_path)) goto out;
    n = snprintf(bind_path, sizeof(bind_path), "%s/bind", driver_real);
    if (n <= 0 || (size_t)n >= sizeof(bind_path)) goto out;

    if (!write_sysfs_string(unbind_path, i2c_name)) goto out;
    sleep_ns(100000000L);
    ok = write_sysfs_string(bind_path, i2c_name);

out:
    free(driver_real);
    free(parent_real);
    return ok;
}

static int cmd_unload(const char *hid_dev_arg, bool quiet_if_absent) {
    char hid_dev[PIXART_HIRES_PATH_MAX];
    uint32_t hid_id = 0U;
    bool has_dev = false;
    if (hid_dev_arg) {
        if (!resolve_target_hid(hid_dev_arg, hid_dev, sizeof(hid_dev), &hid_id)) {
            return 1;
        }
        has_dev = true;
    } else {
        has_dev = discover_pixart_hid_dev(hid_dev, sizeof(hid_dev), &hid_id);
    }

    int removed = remove_pins(0U);
    if (removed < 0) {
        fprintf(stderr, "error: cannot access %s (%s); run with sudo\n",
                PIXART_HIRES_PIN_DIR, strerror(errno));
        return 1;
    }

    if (!has_dev) {
        if (!quiet_if_absent) {
            fprintf(stderr, "note: removed %d BPF pin(s); no PIXA3854 device currently present\n",
                    removed);
        }
        return 0;
    }

    /* Wait for hid_bpf_reconnect() to finish re-enumerating hidraw and restore stock 1x RAM. */
    bool ram_restored = false;
    bool evdev_1x = false;
    for (int step = 0; step < PIXART_HIRES_UNLOAD_WAIT_STEPS; step++) {
        if (!ram_restored && restore_pixart_stock_ram(hid_dev)) {
            ram_restored = true;
        }
        if (ram_restored) {
            uint32_t ex = 0U, ey = 0U;
            bool got_evdev = read_evdev_mt_max(hid_dev, &ex, &ey);
            if (got_evdev && ex == PIXART_HIRES_STOCK_X_MAX && ey == PIXART_HIRES_STOCK_Y_MAX) {
                evdev_1x = true;
                break;
            }
            /* On warm reboot the firmware itself generated 8x rdesc at boot, so unpinning BPF
             * does not revert evdev; stop polling once evdev settles at 8x and rebind i2c-hid.
             */
            if (step >= 6 && got_evdev &&
                ex == PIXART_HIRES_TARGET_X_MAX && ey == PIXART_HIRES_TARGET_Y_MAX) {
                break;
            }
        }
        sleep_ns(PIXART_HIRES_POLL_SLEEP_NS);
    }

    if (!ram_restored) {
        fprintf(stderr, "error: unpinned BPF link, but failed to restore RAM to %ux%u\n",
                PIXART_HIRES_STOCK_WIDTH, PIXART_HIRES_STOCK_HEIGHT);
        return 1;
    }

    if (!evdev_1x && rebind_parent_i2c_hid(hid_dev)) {
        for (int step = 0; step < PIXART_HIRES_UNLOAD_WAIT_STEPS; step++) {
            char new_dev[PIXART_HIRES_PATH_MAX];
            uint32_t new_id = 0U;
            if (discover_pixart_hid_dev(new_dev, sizeof(new_dev), &new_id)) {
                uint32_t ex = 0U, ey = 0U;
                if (read_evdev_mt_max(new_dev, &ex, &ey) &&
                    ex == PIXART_HIRES_STOCK_X_MAX && ey == PIXART_HIRES_STOCK_Y_MAX) {
                    snprintf(hid_dev, sizeof(hid_dev), "%s", new_dev);
                    evdev_1x = true;
                    break;
                }
            }
            sleep_ns(PIXART_HIRES_POLL_SLEEP_NS);
        }
    }

    if (!evdev_1x) {
        fprintf(stderr, "error: RAM restored to %ux%u, but evdev did not return to %ux%u\n",
                PIXART_HIRES_STOCK_WIDTH, PIXART_HIRES_STOCK_HEIGHT,
                PIXART_HIRES_STOCK_X_MAX, PIXART_HIRES_STOCK_Y_MAX);
        return 1;
    }

    printf("Unloaded HID-BPF unlock for %s (restored stock 1x: %ux%u)\n",
           hid_dev, PIXART_HIRES_STOCK_WIDTH, PIXART_HIRES_STOCK_HEIGHT);
    return 0;
}

static int cmd_attach(const char *obj_path, const char *hid_dev_arg, bool force) {
    char hid_dev[PIXART_HIRES_PATH_MAX];
    uint32_t hid_id = 0U;
    if (!resolve_target_hid(hid_dev_arg, hid_dev, sizeof(hid_dev), &hid_id)) return 1;

    /* Remove pins belonging to any stale hid_id left behind by an earlier bind. */
    if (remove_pins(force ? 0U : hid_id) < 0) {
        fprintf(stderr, "error: cannot access %s (%s); run with sudo\n",
                PIXART_HIRES_PIN_DIR, strerror(errno));
        return 1;
    }

    char pin_path[PIXART_HIRES_PATH_MAX];
    format_pin_path(hid_id, pin_path, sizeof(pin_path));

    if (!force) {
        bool has_pin_info = false;
        bool pin_present = check_pin_present(hid_id, &has_pin_info);
        if (has_pin_info && pin_present) {
            pixart_hires_snapshot_t cur;
            gather_snapshot(hid_dev, hid_id, false, &cur, NULL);
            if (pixart_hires_classify_status(&cur) == PIXART_HIRES_SYNC_8X) {
                if (g_verbose) {
                    printf("Already attached to %s (%s)\n", hid_dev, pin_path);
                }
                return 0;
            }
            /* Pin exists for this hid_id but evdev/RAM are not synced at 8x: unlink and retry. */
            (void)unlink(pin_path);
        }
    }

    if (mkdir(PIXART_HIRES_PIN_DIR, 0700) != 0 && errno != EEXIST) {
        fprintf(stderr, "error: mkdir(%s) failed: %s (is /sys/fs/bpf mounted?)\n",
                PIXART_HIRES_PIN_DIR, strerror(errno));
        return 1;
    }

    size_t elf_len = 0U;
    uint8_t *elf_buf = read_entire_file(obj_path, &elf_len);
    if (!elf_buf) {
        fprintf(stderr, "error: cannot read BPF object '%s': %s\n", obj_path, strerror(errno));
        return 1;
    }

    if (!pixart_hires_elf_patch_hid_id(elf_buf, elf_len, (int32_t)hid_id)) {
        fprintf(stderr, "error: failed to patch hid_id=%u in '%s'\n", hid_id, obj_path);
        free(elf_buf);
        return 1;
    }

    libbpf_api_t bpf;
    if (!load_libbpf(&bpf)) {
        free(elf_buf);
        return 1;
    }

    int rc = 1;
    void *obj = bpf.open_mem(elf_buf, elf_len, NULL);
    free(elf_buf);
    if (!obj) {
        fprintf(stderr, "error: bpf_object__open_mem failed for '%s'\n", obj_path);
        goto out_dl;
    }

    void *ops_map = bpf.find_map_by_name(obj, PIXART_HIRES_OPS_MAP_NAME);
    if (!ops_map) {
        fprintf(stderr, "error: map '%s' not found in '%s'\n",
                PIXART_HIRES_OPS_MAP_NAME, obj_path);
        goto out_obj;
    }

    int err = bpf.load(obj);
    if (err != 0) {
        fprintf(stderr, "error: bpf_object__load failed (%d); verify kernel >= 6.12 and root\n",
                err);
        goto out_obj;
    }

    void *link = bpf.attach_struct_ops(ops_map);
    if (!link) {
        fprintf(stderr, "error: bpf_map__attach_struct_ops failed for %s\n", hid_dev);
        goto out_obj;
    }

    if (bpf.link_pin(link, pin_path) != 0) {
        fprintf(stderr, "error: bpf_link__pin(%s) failed\n", pin_path);
        (void)bpf.link_destroy(link);
        goto out_obj;
    }
    /* Close our userspace fd; the bpffs pin retains the kernel reference. */
    (void)bpf.link_destroy(link);

    /* Fail closed: confirm reconnected evdev + RAM converged to 8x, else roll back. */
    pixart_hires_snapshot_t snap;
    bool converged = false;
    for (int step = 0; step < PIXART_HIRES_ATTACH_WAIT_STEPS; step++) {
        gather_snapshot(hid_dev, hid_id, false, &snap, NULL);
        if (pixart_hires_classify_status(&snap) == PIXART_HIRES_SYNC_8X) {
            converged = true;
            break;
        }
        sleep_ns(PIXART_HIRES_POLL_SLEEP_NS);
    }

    if (!converged) {
        fprintf(stderr,
                "error: post-attach sync check failed for %s "
                "(evdev=%u:%ux%u ram=%u:%ux%u); rolling back to stock 1x\n",
                hid_dev, snap.has_evdev ? 1U : 0U, snap.evdev_x_max, snap.evdev_y_max,
                snap.has_ram ? 1U : 0U, snap.ram_width, snap.ram_height);
        (void)cmd_unload(hid_dev, true);
        goto out_obj;
    }

    printf("Attached HID-BPF 8x (96 steps/mm) unlock to %s (evdev=%ux%u, RAM=%ux%u)\n",
           hid_dev, snap.evdev_x_max, snap.evdev_y_max, snap.ram_width, snap.ram_height);
    rc = 0;

out_obj:
    bpf.close(obj);
out_dl:
    dlclose(bpf.handle);
    return rc;
}

static int cmd_status(const char *hid_dev_arg) {
    char hid_dev[PIXART_HIRES_PATH_MAX];
    uint32_t hid_id = 0U;
    if (!resolve_target_hid(hid_dev_arg, hid_dev, sizeof(hid_dev), &hid_id)) return 1;

    pixart_hires_snapshot_t snap;
    bool used_rdesc_fallback = false;
    gather_snapshot(hid_dev, hid_id, true, &snap, &used_rdesc_fallback);
    pixart_hires_sync_state_t state = pixart_hires_classify_status(&snap);

    printf("HID device: %s (hid_id=%u)\n", hid_dev, hid_id);
    if (snap.has_pin_info) {
        printf("BPF link:   %s (%s/%s%04x)\n",
               snap.pin_present ? "pinned" : "not pinned",
               PIXART_HIRES_PIN_DIR, PIXART_HIRES_PIN_PREFIX, hid_id);
    } else {
        printf("BPF link:   unreadable (run with sudo to inspect %s)\n", PIXART_HIRES_PIN_DIR);
    }
    if (snap.has_evdev) {
        printf("%s  %u x %u%s\n",
               used_rdesc_fallback ? "rdesc max:" : "evdev max:",
               snap.evdev_x_max, snap.evdev_y_max,
               used_rdesc_fallback ? " (sysfs fallback; evdev needs root/input group)" : "");
    } else {
        printf("evdev max:  unreadable (run with sudo or check input permissions)\n");
    }
    if (snap.has_ram) {
        printf("RAM dims:   %u x %u\n", snap.ram_width, snap.ram_height);
    } else {
        printf("RAM dims:   unreadable (run with sudo or install hidraw uaccess rule)\n");
    }

    switch (state) {
        case PIXART_HIRES_SYNC_8X:
            printf("Status:     OK: 8x (96 steps/mm)\n");
            return 0;
        case PIXART_HIRES_SYNC_1X:
            printf("Status:     OK: stock 1x (12 steps/mm)\n");
            return 0;
        case PIXART_HIRES_MISMATCH:
            printf("Status:     MISMATCH (descriptor and RAM are out of sync)\n");
            return 2;
        case PIXART_HIRES_INCOMPLETE:
            printf("Status:     INCOMPLETE (re-run with sudo for full verification)\n");
            return 0;
    }
    return 1;
}

static int cmd_uninstall(const char *hid_dev_arg) {
    if (geteuid() != 0) {
        fprintf(stderr, "error: uninstall requires root (run with sudo)\n");
        return 1;
    }

    int rc = 0;
    /* Remove the udev rule and reload BEFORE unload so a warm-reboot i2c-hid rebind
     * cannot immediately re-attach the BPF program.
     */
    if (unlink(PIXART_HIRES_UDEV_RULE_PATH) != 0 && errno != ENOENT) {
        fprintf(stderr, "warn: failed to remove %s: %s\n",
                PIXART_HIRES_UDEV_RULE_PATH, strerror(errno));
        rc = 1;
    }
    if (run_udevadm_reload() != 0) {
        fprintf(stderr, "warn: udevadm control --reload-rules failed\n");
    }

    if (cmd_unload(hid_dev_arg, true) != 0) {
        rc = 1;
    }

    const char *paths[] = {
        PIXART_HIRES_BPF_PATH,
        PIXART_HIRES_BINDIR "/tpp-pixart-hires",
    };
    for (size_t i = 0U; i < sizeof(paths) / sizeof(paths[0]); i++) {
        if (unlink(paths[i]) != 0 && errno != ENOENT) {
            fprintf(stderr, "warn: failed to remove %s: %s\n", paths[i], strerror(errno));
            rc = 1;
        }
    }
    if (rc == 0) {
        printf("Uninstalled tpp-pixart-hires, BPF object, and udev rule.\n");
    }
    return rc;
}

static void print_usage(FILE *out, const char *prog) {
    fprintf(out,
            "Usage:\n"
            "  %s attach [--obj PATH] [--hid-dev 0018:093A:0274.XXXX] [--force] [-v]\n"
            "  %s unload [--hid-dev 0018:093A:0274.XXXX]\n"
            "  %s status [--hid-dev 0018:093A:0274.XXXX]\n"
            "  %s uninstall [--hid-dev 0018:093A:0274.XXXX]\n"
            "  %s -h | --help\n",
            prog, prog, prog, prog, prog);
}

int main(int argc, char **argv) {
    pixart_hires_cli_t cli;
    const char *err_msg = NULL;
    const char *err_tok = NULL;
    if (!pixart_hires_parse_cli(argc, (const char *const *)argv, &cli, &err_msg, &err_tok)) {
        if (err_msg && err_tok) {
            fprintf(stderr, "error: %s '%s'\n", err_msg, err_tok);
        } else if (err_msg) {
            fprintf(stderr, "error: %s\n", err_msg);
        }
        print_usage(stderr, argv[0]);
        return 2;
    }

    if (cli.cmd == PIXART_HIRES_CMD_HELP) {
        print_usage(stdout, argv[0]);
        return 0;
    }

    g_verbose = cli.verbose;
    switch (cli.cmd) {
        case PIXART_HIRES_CMD_ATTACH:
            return cmd_attach(cli.obj_path, cli.hid_dev_arg, cli.force);
        case PIXART_HIRES_CMD_UNLOAD:
            return cmd_unload(cli.hid_dev_arg, false);
        case PIXART_HIRES_CMD_STATUS:
            return cmd_status(cli.hid_dev_arg);
        case PIXART_HIRES_CMD_UNINSTALL:
            return cmd_uninstall(cli.hid_dev_arg);
        case PIXART_HIRES_CMD_HELP:
            return 0;
    }
    return 2;
}

#endif /* TPP_PIXART_HIRES_NO_MAIN */
