#define _XOPEN_SOURCE 700

#include "linux_compat_logic.h"

#if defined(TPP_LINUX_HAS_COMPAT) && TPP_LINUX_HAS_COMPAT

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define TPP_LINUX_COMPAT_MAX_CONF_BYTES (256U * 1024U)
#define TPP_LINUX_COMPAT_MAX_MAPS_BYTES (2U * 1024U * 1024U)
#define TPP_LINUX_COMPAT_MAPS_CHUNK     8192U

static void load_conf_file(tpp_compat_table_t *table, uint32_t tier, const char *path) {
    if (!table || !path || path[0] == '\0') return;

    int fd;
    do {
        fd = open(path, O_RDONLY | O_CLOEXEC);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) return;

    char *buf = (char *)malloc(TPP_LINUX_COMPAT_MAX_CONF_BYTES);
    if (!buf) {
        close(fd);
        return;
    }

    size_t total = 0U;
    while (total < TPP_LINUX_COMPAT_MAX_CONF_BYTES) {
        ssize_t r;
        do {
            r = read(fd, buf + total, TPP_LINUX_COMPAT_MAX_CONF_BYTES - total);
        } while (r < 0 && errno == EINTR);
        if (r <= 0) break;
        total += (size_t)r;
    }
    close(fd);

    if (total > 0U) {
        (void)tpp_compat_table_load_text(table, tier, buf, total, NULL);
    }
    free(buf);
}

void tpp_linux_compat_load_default_configs(tpp_compat_table_t *table) {
    if (!table) return;

    load_conf_file(table, (uint32_t)TPP_COMPAT_TIER_SYSTEM, "/etc/touchpadphysics/compat.conf");

    const char *xdg = getenv("XDG_CONFIG_HOME");
    char user_path[PATH_MAX];
    int n = 0;
    if (xdg && xdg[0] != '\0') {
        n = snprintf(user_path, sizeof(user_path), "%s/touchpadphysics/compat.conf", xdg);
    } else {
        const char *home = getenv("HOME");
        if (home && home[0] != '\0') {
            n = snprintf(
                user_path, sizeof(user_path), "%s/.config/touchpadphysics/compat.conf", home);
        }
    }
    if (n > 0 && (size_t)n < sizeof(user_path)) {
        load_conf_file(table, (uint32_t)TPP_COMPAT_TIER_USER, user_path);
    }
}

static bool read_proc_stat_starttime(int32_t pid, uint64_t *starttime_out) {
    if (pid <= 0 || !starttime_out) return false;

    char path[64];
    int n = snprintf(path, sizeof(path), "/proc/%d/stat", (int)pid);
    if (n <= 0 || (size_t)n >= sizeof(path)) return false;

    int fd;
    do {
        fd = open(path, O_RDONLY | O_CLOEXEC);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) return false;

    char buf[1024];
    size_t total = 0U;
    while (total < sizeof(buf)) {
        ssize_t r;
        do {
            r = read(fd, buf + total, sizeof(buf) - total);
        } while (r < 0 && errno == EINTR);
        if (r <= 0) break;
        total += (size_t)r;
    }
    close(fd);

    return tpp_linux_parse_proc_stat_starttime(buf, total, starttime_out);
}

bool tpp_linux_compat_probe_pid(int32_t pid,
                                tpp_linux_pid_cache_t *cache,
                                tpp_compat_soname_scan_t *scan_out) {
    if (scan_out) tpp_compat_soname_scan_init(scan_out);
    if (pid <= 0 || !scan_out) return false;

    uint64_t starttime = 0ULL;
    if (!read_proc_stat_starttime(pid, &starttime)) {
        return false;
    }

    if (cache && tpp_linux_pid_cache_lookup(cache, pid, starttime, scan_out)) {
        return true;
    }

    char path[64];
    int n = snprintf(path, sizeof(path), "/proc/%d/maps", (int)pid);
    if (n <= 0 || (size_t)n >= sizeof(path)) return false;

    int fd;
    do {
        fd = open(path, O_RDONLY | O_CLOEXEC);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) return false;

    tpp_compat_soname_scan_t scan;
    tpp_compat_soname_scan_init(&scan);
    tpp_linux_maps_scanner_t scanner;
    tpp_linux_maps_scanner_init(&scanner);

    char chunk[TPP_LINUX_COMPAT_MAPS_CHUNK];
    size_t total = 0U;
    while (total < TPP_LINUX_COMPAT_MAX_MAPS_BYTES) {
        size_t want = TPP_LINUX_COMPAT_MAPS_CHUNK;
        if (want > TPP_LINUX_COMPAT_MAX_MAPS_BYTES - total) {
            want = TPP_LINUX_COMPAT_MAX_MAPS_BYTES - total;
        }
        ssize_t r;
        do {
            r = read(fd, chunk, want);
        } while (r < 0 && errno == EINTR);
        if (r <= 0) break;
        tpp_linux_maps_scanner_feed(&scanner, chunk, (size_t)r, &scan);
        total += (size_t)r;
    }
    close(fd);
    tpp_linux_maps_scanner_finish(&scanner, &scan);

    if (cache) {
        tpp_linux_pid_cache_insert(cache, pid, starttime, &scan);
    }
    *scan_out = scan;
    return true;
}

#endif /* TPP_LINUX_HAS_COMPAT */
