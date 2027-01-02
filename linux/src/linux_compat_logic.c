#include "linux_compat_logic.h"

#if defined(TPP_LINUX_HAS_COMPAT) && TPP_LINUX_HAS_COMPAT

#include <string.h>

bool tpp_linux_parse_proc_stat_starttime(const char *buf, size_t len, uint64_t *starttime_out) {
    if (!buf || len == 0U || !starttime_out) return false;

    /* Locate the LAST ')' ending field 2 (comm), which may contain spaces and ')'. */
    size_t rparen = len;
    for (size_t i = len; i > 0U; i--) {
        if (buf[i - 1U] == ')') {
            rparen = i - 1U;
            break;
        }
    }
    if (rparen >= len) return false;

    size_t pos = rparen + 1U;
    /* Fields after ')': index 0 is field 3 (state), ..., index 19 is field 22 (starttime). */
    for (unsigned int field_idx = 0U; field_idx <= 19U; field_idx++) {
        while (pos < len && (buf[pos] == ' ' || buf[pos] == '\t')) {
            pos++;
        }
        if (pos >= len) return false;

        size_t tok_start = pos;
        while (pos < len && buf[pos] != ' ' && buf[pos] != '\t' &&
               buf[pos] != '\n' && buf[pos] != '\r') {
            pos++;
        }
        size_t tok_end = pos;

        if (field_idx == 19U) {
            if (tok_end <= tok_start) return false;
            uint64_t val = 0ULL;
            for (size_t k = tok_start; k < tok_end; k++) {
                char c = buf[k];
                if (c < '0' || c > '9') return false;
                uint64_t digit = (uint64_t)(c - '0');
                if (val > (UINT64_MAX - digit) / 10ULL) return false;
                val = val * 10ULL + digit;
            }
            *starttime_out = val;
            return true;
        }
    }

    return false;
}

void tpp_linux_maps_scanner_init(tpp_linux_maps_scanner_t *scanner) {
    if (!scanner) return;
    memset(scanner, 0, sizeof(*scanner));
}

static void process_maps_line(const char *line, size_t len, tpp_compat_soname_scan_t *scan) {
    if (!line || len == 0U || !scan) return;

    /* Format: addr perms offset dev inode [pathname]
     * Skip the first 5 whitespace-separated fields, then pass pathname if it starts with '/'.
     */
    size_t pos = 0U;
    for (unsigned int field = 0U; field < 5U; field++) {
        while (pos < len && (line[pos] == ' ' || line[pos] == '\t')) pos++;
        if (pos >= len) return;
        while (pos < len && line[pos] != ' ' && line[pos] != '\t') pos++;
    }

    while (pos < len && (line[pos] == ' ' || line[pos] == '\t')) pos++;
    if (pos >= len || line[pos] != '/') return;

    size_t path_end = len;
    while (path_end > pos &&
           (line[path_end - 1U] == ' ' || line[path_end - 1U] == '\t' ||
            line[path_end - 1U] == '\r')) {
        path_end--;
    }
    /* Strip trailing " (deleted)" suffix if present. */
    static const char k_deleted[] = " (deleted)";
    const size_t k_deleted_len = sizeof(k_deleted) - 1U;
    if (path_end - pos > k_deleted_len &&
        memcmp(line + (path_end - k_deleted_len), k_deleted, k_deleted_len) == 0) {
        path_end -= k_deleted_len;
    }

    if (path_end > pos) {
        tpp_compat_soname_scan_feed_path(scan, line + pos, path_end - pos);
    }
}

void tpp_linux_maps_scanner_feed(tpp_linux_maps_scanner_t *scanner,
                                 const char *chunk,
                                 size_t chunk_len,
                                 tpp_compat_soname_scan_t *scan) {
    if (!scanner || !chunk || chunk_len == 0U || !scan) return;

    for (size_t i = 0U; i < chunk_len; i++) {
        char c = chunk[i];
        if (c == '\n') {
            if (!scanner->line_overflow && scanner->line_len > 0U) {
                process_maps_line(scanner->line_buf, scanner->line_len, scan);
            }
            scanner->line_len = 0U;
            scanner->line_overflow = false;
        } else if (!scanner->line_overflow) {
            if (scanner->line_len < TPP_LINUX_MAPS_LINE_BUF_CAP) {
                scanner->line_buf[scanner->line_len++] = c;
            } else {
                scanner->line_overflow = true;
            }
        }
    }
}

void tpp_linux_maps_scanner_finish(tpp_linux_maps_scanner_t *scanner,
                                   tpp_compat_soname_scan_t *scan) {
    if (!scanner || !scan) return;
    if (!scanner->line_overflow && scanner->line_len > 0U) {
        process_maps_line(scanner->line_buf, scanner->line_len, scan);
    }
    scanner->line_len = 0U;
    scanner->line_overflow = false;
}

void tpp_linux_pid_cache_init(tpp_linux_pid_cache_t *cache) {
    if (!cache) return;
    memset(cache, 0, sizeof(*cache));
}

void tpp_linux_pid_cache_clear(tpp_linux_pid_cache_t *cache) {
    tpp_linux_pid_cache_init(cache);
}

bool tpp_linux_pid_cache_lookup(tpp_linux_pid_cache_t *cache,
                                int32_t pid,
                                uint64_t starttime,
                                tpp_compat_soname_scan_t *scan_out) {
    if (!cache || pid <= 0) return false;

    for (size_t i = 0U; i < TPP_LINUX_PID_CACHE_CAPACITY; i++) {
        tpp_linux_pid_cache_entry_t *e = &cache->entries[i];
        if (e->occupied && e->pid == pid && e->starttime == starttime) {
            e->last_use_seq = ++cache->seq;
            if (scan_out) *scan_out = e->scan;
            return true;
        }
    }
    return false;
}

void tpp_linux_pid_cache_insert(tpp_linux_pid_cache_t *cache,
                                int32_t pid,
                                uint64_t starttime,
                                const tpp_compat_soname_scan_t *scan) {
    if (!cache || pid <= 0 || !scan) return;

    size_t free_slot = TPP_LINUX_PID_CACHE_CAPACITY;
    size_t oldest_slot = 0U;
    uint64_t oldest_seq = UINT64_MAX;

    for (size_t i = 0U; i < TPP_LINUX_PID_CACHE_CAPACITY; i++) {
        tpp_linux_pid_cache_entry_t *e = &cache->entries[i];
        if (e->occupied && e->pid == pid) {
            /* Update stale entry for reused PID in place. */
            free_slot = i;
            break;
        }
        if (!e->occupied) {
            if (free_slot == TPP_LINUX_PID_CACHE_CAPACITY) {
                free_slot = i;
            }
        } else if (e->last_use_seq < oldest_seq) {
            oldest_seq = e->last_use_seq;
            oldest_slot = i;
        }
    }

    size_t target = (free_slot < TPP_LINUX_PID_CACHE_CAPACITY) ? free_slot : oldest_slot;
    tpp_linux_pid_cache_entry_t *slot = &cache->entries[target];
    slot->pid = pid;
    slot->starttime = starttime;
    slot->last_use_seq = ++cache->seq;
    slot->scan = *scan;
    slot->occupied = true;
}

#endif /* TPP_LINUX_HAS_COMPAT */
