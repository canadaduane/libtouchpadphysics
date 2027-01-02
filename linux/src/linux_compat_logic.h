#ifndef TPP_LINUX_COMPAT_LOGIC_H
#define TPP_LINUX_COMPAT_LOGIC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(TPP_LINUX_HAS_COMPAT) && TPP_LINUX_HAS_COMPAT
#include "touchpadphysics-compat.h"

#define TPP_LINUX_PID_CACHE_CAPACITY 64U
#define TPP_LINUX_MAPS_LINE_BUF_CAP  512U

typedef struct {
    int32_t pid;
    uint64_t starttime;
    uint64_t last_use_seq;
    tpp_compat_soname_scan_t scan;
    bool occupied;
} tpp_linux_pid_cache_entry_t;

typedef struct {
    tpp_linux_pid_cache_entry_t entries[TPP_LINUX_PID_CACHE_CAPACITY];
    uint64_t seq;
} tpp_linux_pid_cache_t;

typedef struct {
    char line_buf[TPP_LINUX_MAPS_LINE_BUF_CAP];
    size_t line_len;
    bool line_overflow;
} tpp_linux_maps_scanner_t;

/* Pure /proc/<pid>/stat field-22 (starttime) parser.
 * Scans backwards for the last ')' so spaces and ')' inside comm do not confuse field counting.
 */
bool tpp_linux_parse_proc_stat_starttime(const char *buf, size_t len, uint64_t *starttime_out);

/* Pure chunked /proc/<pid>/maps line splitter feeding mapped absolute paths to scan. */
void tpp_linux_maps_scanner_init(tpp_linux_maps_scanner_t *scanner);
void tpp_linux_maps_scanner_feed(tpp_linux_maps_scanner_t *scanner,
                                 const char *chunk,
                                 size_t chunk_len,
                                 tpp_compat_soname_scan_t *scan);
void tpp_linux_maps_scanner_finish(tpp_linux_maps_scanner_t *scanner,
                                   tpp_compat_soname_scan_t *scan);

/* Pure 64-entry fixed-capacity in-memory LRU cache keyed by (pid, starttime). */
void tpp_linux_pid_cache_init(tpp_linux_pid_cache_t *cache);
void tpp_linux_pid_cache_clear(tpp_linux_pid_cache_t *cache);
bool tpp_linux_pid_cache_lookup(tpp_linux_pid_cache_t *cache,
                                int32_t pid,
                                uint64_t starttime,
                                tpp_compat_soname_scan_t *scan_out);
void tpp_linux_pid_cache_insert(tpp_linux_pid_cache_t *cache,
                                int32_t pid,
                                uint64_t starttime,
                                const tpp_compat_soname_scan_t *scan);

/* Imperative Linux shell functions implemented in linux_compat_probe.c. */
void tpp_linux_compat_load_default_configs(tpp_compat_table_t *table);
bool tpp_linux_compat_probe_pid(int32_t pid,
                                tpp_linux_pid_cache_t *cache,
                                tpp_compat_soname_scan_t *scan_out);
#endif

#endif /* TPP_LINUX_COMPAT_LOGIC_H */
