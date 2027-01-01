#define _POSIX_C_SOURCE 200809L

#ifdef __linux__

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/hidraw.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include "../../src/assist_internal.h"
#include "pixart_protocol.h"

#define PIXART_IOCTL_RETRIES        3
#define PIXART_RETRY_SLEEP_NS       5000000L
#define PIXART_PROBE_LOCK_ATTEMPTS  6
#define PIXART_PROBE_LOCK_SLEEP_NS  10000000L
#define PIXART_FULFILLED_CAP        32
#define PIXART_RESULT_QUEUE_CAP     32
#define PIXART_PATH_MAX             512

typedef enum {
    PIXART_STATE_RUNNING = 0,
    PIXART_STATE_PAUSED,
    PIXART_STATE_STOPPING
} pixart_worker_state_t;

typedef struct {
    char hidraw_path[PIXART_PATH_MAX];
    int hidraw_fd;
    int notify_fd;
    tpp_heatmap_geometry_t geom;
    tpp_assist_options_t opts;
    tpp_assist_sinks_t *sinks;

    pthread_mutex_t mu;
    pthread_cond_t cv;
    pthread_t worker;
    pixart_worker_state_t state;
    bool worker_started;
    bool in_flight;
    uint64_t session_gen;

    tpp_assist_timing_t timing;
    tpp_telemetry_demand_t pending_demand;
    bool demand_dirty;

    int32_t fulfilled_ids[PIXART_FULFILLED_CAP];
    int fulfilled_count;
    int fulfilled_head;

    tpp_contact_telemetry_t results[PIXART_RESULT_QUEUE_CAP];
    int result_count;
} pixart_linux_t;

static uint64_t monotonic_now_ns(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0ULL;
    if (ts.tv_sec < 0 || ts.tv_nsec < 0) return 0ULL;
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static int open_eintr(const char *path, int flags) {
    int fd;
    do {
        fd = open(path, flags);
    } while (fd < 0 && errno == EINTR);
    return fd;
}

static bool is_fatal_hid_errno(int err) {
    return err == ENODEV || err == EBADF || err == EACCES || err == EPERM;
}

static void sleep_ns(long ns) {
    if (ns <= 0L) return;
    struct timespec req = {
        .tv_sec = ns / 1000000000L,
        .tv_nsec = ns % 1000000000L,
    };
    struct timespec rem = { 0, 0 };
    while (nanosleep(&req, &rem) < 0 && errno == EINTR) {
        req = rem;
    }
}

/* Advisory lock serializing Report 0x42/0x43/0x41 sequences across hidraw openers.
 * Uses LOCK_NB so contended worker reads return immediately without stalling pause() or destroy().
 */
static bool try_lock_hidraw(int fd, int max_attempts, long retry_ns) {
    for (int attempt = 0; attempt < max_attempts; attempt++) {
        for (;;) {
            if (flock(fd, LOCK_EX | LOCK_NB) == 0) {
                return true;
            }
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (errno != EWOULDBLOCK) {
            return false;
        }
        if (attempt + 1 < max_attempts && retry_ns > 0L) {
            sleep_ns(retry_ns);
        }
    }
    return false;
}

static void unlock_hidraw(int fd) {
    while (flock(fd, LOCK_UN) < 0 && errno == EINTR) {
    }
}

static bool hid_set_feature(int fd, const uint8_t *buf, size_t len) {
    uint8_t tmp[TPP_PIXART_BURST_REPORT_LEN];
    if (!buf || len == 0U || len > sizeof(tmp)) {
        errno = EINVAL;
        return false;
    }
    for (int attempt = 0; attempt < PIXART_IOCTL_RETRIES; attempt++) {
        int rc;
        do {
            memcpy(tmp, buf, len);
            rc = ioctl(fd, HIDIOCSFEATURE(len), tmp);
        } while (rc < 0 && errno == EINTR);
        if (rc >= (int)len) {
            return true;
        }
        if (rc >= 0) {
            errno = EIO;
        } else if (is_fatal_hid_errno(errno)) {
            return false;
        }
        if (attempt + 1 < PIXART_IOCTL_RETRIES) {
            sleep_ns(PIXART_RETRY_SLEEP_NS);
        }
    }
    return false;
}

static bool hid_get_feature(int fd, uint8_t report_id, uint8_t *buf, size_t len) {
    if (!buf || len == 0U || len > TPP_PIXART_BURST_REPORT_LEN) {
        errno = EINVAL;
        return false;
    }
    for (int attempt = 0; attempt < PIXART_IOCTL_RETRIES; attempt++) {
        int rc;
        do {
            memset(buf, 0, len);
            buf[0] = report_id;
            rc = ioctl(fd, HIDIOCGFEATURE(len), buf);
        } while (rc < 0 && errno == EINTR);
        if (rc >= (int)len) {
            return true;
        }
        if (rc >= 0) {
            errno = EIO;
        } else if (is_fatal_hid_errno(errno)) {
            return false;
        }
        if (attempt + 1 < PIXART_IOCTL_RETRIES) {
            sleep_ns(PIXART_RETRY_SLEEP_NS);
        }
    }
    return false;
}

static bool pixart_write_hw_reg(int fd, uint8_t bank, uint8_t addr, uint8_t value) {
    uint8_t pkt[TPP_PIXART_REG_REPORT_LEN];
    tpp_pixart_encode_reg_write(TPP_PIXART_REPORT_HW_REG, bank, addr, value, pkt);
    return hid_set_feature(fd, pkt, sizeof(pkt));
}

static bool pixart_read_reg(int fd, uint8_t report_id, uint8_t bank, uint8_t addr, uint8_t *val_out) {
    uint8_t pkt[TPP_PIXART_REG_REPORT_LEN];
    tpp_pixart_encode_reg_read_cmd(report_id, bank, addr, pkt);
    if (!hid_set_feature(fd, pkt, sizeof(pkt))) return false;
    if (!hid_get_feature(fd, report_id, pkt, sizeof(pkt))) return false;
    *val_out = pkt[3];
    return true;
}

static bool pixart_probe_device_registers(int fd,
                                          uint32_t *part_id_out,
                                          uint32_t *rows_out,
                                          uint32_t *cols_out,
                                          tpp_assist_probe_status_t *err_status_out,
                                          tpp_log_record_t *diag_out) {
    if (err_status_out) *err_status_out = TPP_ASSIST_PROBE_IO_ERROR;
    if (!try_lock_hidraw(fd, PIXART_PROBE_LOCK_ATTEMPTS, PIXART_PROBE_LOCK_SLEEP_NS)) {
        tpp_assist_fill_probe_fail(diag_out, TPP_LOG_ASSIST_PROBE_FLOCK, errno, 0U, 0U, 0U);
        return false;
    }

    bool ok = false;
    uint8_t part_lo = 0U, part_hi = 0U, rows = 0U, cols = 0U;
    if (!pixart_read_reg(fd, TPP_PIXART_REPORT_HW_REG,
                         TPP_PIXART_HW_BANK_SYS, TPP_PIXART_HW_REG_PART_LO, &part_lo)) {
        tpp_assist_fill_probe_fail(diag_out, TPP_LOG_ASSIST_PROBE_REG_READ, errno, 0U, 0U, 0U);
        goto out;
    }
    if (!pixart_read_reg(fd, TPP_PIXART_REPORT_HW_REG,
                         TPP_PIXART_HW_BANK_SYS, TPP_PIXART_HW_REG_PART_HI, &part_hi)) {
        tpp_assist_fill_probe_fail(diag_out, TPP_LOG_ASSIST_PROBE_REG_READ, errno, 0U, 0U, 0U);
        goto out;
    }
    uint16_t part_id = tpp_pixart_decode_u16_le(part_lo, part_hi);
    if (!pixart_read_reg(fd, TPP_PIXART_REPORT_USER_REG,
                         TPP_PIXART_USER_BANK_SYS, TPP_PIXART_USER_REG_ROWS, &rows)) {
        tpp_assist_fill_probe_fail(diag_out, TPP_LOG_ASSIST_PROBE_REG_READ, errno,
                                   (uint32_t)part_id, 0U, 0U);
        goto out;
    }
    if (!pixart_read_reg(fd, TPP_PIXART_REPORT_USER_REG,
                         TPP_PIXART_USER_BANK_SYS, TPP_PIXART_USER_REG_COLS, &cols)) {
        tpp_assist_fill_probe_fail(diag_out, TPP_LOG_ASSIST_PROBE_REG_READ, errno,
                                   (uint32_t)part_id, (uint32_t)rows, 0U);
        goto out;
    }
    if (!tpp_pixart_is_supported_part(part_id, (uint32_t)rows, (uint32_t)cols)) {
        if (err_status_out) *err_status_out = TPP_ASSIST_PROBE_UNSUPPORTED;
        tpp_assist_fill_probe_fail(diag_out, TPP_LOG_ASSIST_PROBE_UNSUPPORTED_PART, 0,
                                   (uint32_t)part_id, (uint32_t)rows, (uint32_t)cols);
        goto out;
    }
    /* Configure SRAM dimensions once at open/resume so steady reads skip 0x0E/0x0F. */
    if (!pixart_write_hw_reg(fd, TPP_PIXART_HW_BANK_SRAM,
                             TPP_PIXART_HW_REG_SRAM_COLS, (uint8_t)(cols - 1U))) {
        tpp_assist_fill_probe_fail(diag_out, TPP_LOG_ASSIST_PROBE_SRAM_INIT, errno,
                                   (uint32_t)part_id, (uint32_t)rows, (uint32_t)cols);
        goto out;
    }
    if (!pixart_write_hw_reg(fd, TPP_PIXART_HW_BANK_SRAM,
                             TPP_PIXART_HW_REG_SRAM_ROWS, (uint8_t)(rows - 1U))) {
        tpp_assist_fill_probe_fail(diag_out, TPP_LOG_ASSIST_PROBE_SRAM_INIT, errno,
                                   (uint32_t)part_id, (uint32_t)rows, (uint32_t)cols);
        goto out;
    }
    if (part_id_out) *part_id_out = (uint32_t)part_id;
    *rows_out = (uint32_t)rows;
    *cols_out = (uint32_t)cols;
    ok = true;

out:
    unlock_hidraw(fd);
    return ok;
}

static int open_and_probe_hidraw(const char *hidraw_path,
                                 uint32_t *part_id_out,
                                 uint32_t *rows_out,
                                 uint32_t *cols_out,
                                 tpp_assist_probe_status_t *err_status_out,
                                 tpp_log_record_t *diag_out) {
    int fd = open_eintr(hidraw_path, O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        int saved_errno = errno;
        if (err_status_out) {
            *err_status_out = (saved_errno == EACCES || saved_errno == EPERM)
                ? TPP_ASSIST_PROBE_NO_PERMISSION
                : TPP_ASSIST_PROBE_IO_ERROR;
        }
        tpp_assist_fill_probe_fail(diag_out, TPP_LOG_ASSIST_PROBE_OPEN, saved_errno, 0U, 0U, 0U);
        return -1;
    }
    if (!pixart_probe_device_registers(fd, part_id_out, rows_out, cols_out,
                                       err_status_out, diag_out)) {
        close(fd);
        return -1;
    }
    return fd;
}

static bool pixart_read_sram_chunks(int fd,
                                    uint32_t n_chunks,
                                    uint32_t total_bytes,
                                    uint8_t *raw_out,
                                    uint32_t *err_reason_out,
                                    int *err_no_out) {
    if (err_reason_out) *err_reason_out = 0U;
    if (err_no_out) *err_no_out = 0;
    if (!raw_out || total_bytes == 0U ||
        total_bytes > TPP_PIXART_MAX_CHUNKS * TPP_PIXART_BURST_PAYLOAD) {
        if (err_reason_out) *err_reason_out = TPP_LOG_ASSIST_ERR_IOCTL_FAIL;
        return false;
    }
    if (!try_lock_hidraw(fd, 1, 0L)) {
        if (err_no_out) *err_no_out = errno;
        if (err_reason_out) {
            *err_reason_out = (errno == EWOULDBLOCK)
                ? TPP_LOG_ASSIST_ERR_FLOCK_BUSY
                : TPP_LOG_ASSIST_ERR_IOCTL_FAIL;
        }
        return false;
    }

    bool ok = false;
    uint32_t offset = 0U;
    if (!pixart_write_hw_reg(fd, TPP_PIXART_HW_BANK_SRAM,
                             TPP_PIXART_HW_REG_SRAM_SEL, TPP_PIXART_SRAM_FRAME0)) {
        if (err_no_out) *err_no_out = errno;
        if (err_reason_out) *err_reason_out = TPP_LOG_ASSIST_ERR_IOCTL_FAIL;
        goto unlock;
    }
    if (!pixart_write_hw_reg(fd, TPP_PIXART_HW_BANK_SRAM,
                             TPP_PIXART_HW_REG_SRAM_NCS, 0x00U)) {
        if (err_no_out) *err_no_out = errno;
        if (err_reason_out) *err_reason_out = TPP_LOG_ASSIST_ERR_IOCTL_FAIL;
        goto unlock;
    }

    ok = true;
    uint8_t pkt[TPP_PIXART_BURST_REPORT_LEN];
    for (uint32_t c = 0U; c < n_chunks && offset < total_bytes; c++) {
        if (!hid_get_feature(fd, TPP_PIXART_REPORT_BURST, pkt, sizeof(pkt))) {
            if (err_no_out) *err_no_out = errno;
            if (err_reason_out) *err_reason_out = TPP_LOG_ASSIST_ERR_IOCTL_FAIL;
            ok = false;
            break;
        }
        uint32_t remaining = total_bytes - offset;
        uint32_t take = (remaining < TPP_PIXART_BURST_PAYLOAD) ? remaining : TPP_PIXART_BURST_PAYLOAD;
        memcpy(&raw_out[offset], &pkt[1], take);
        offset += take;
    }

    /* Always deassert NCS to leave PixArt SRAM state clean even after a burst error. */
    (void)pixart_write_hw_reg(fd, TPP_PIXART_HW_BANK_SRAM,
                              TPP_PIXART_HW_REG_SRAM_NCS, 0x01U);

unlock:
    unlock_hidraw(fd);
    return ok && (offset == total_bytes);
}

static bool find_pixart_hidraw_for_evdev(const char *evdev_sysname,
                                         char *hidraw_path_out,
                                         size_t path_cap) {
    if (!tpp_assist_is_valid_evdev_sysname(evdev_sysname)) return false;

    /* Resolve /sys/class/input/<evdev_sysname>/device/device (parent HID device). */
    char uevent_path[PIXART_PATH_MAX];
    int n = snprintf(uevent_path, sizeof(uevent_path),
                     "/sys/class/input/%s/device/device/uevent", evdev_sysname);
    if (n <= 0 || (size_t)n >= sizeof(uevent_path)) return false;

    int ufd = open_eintr(uevent_path, O_RDONLY | O_CLOEXEC);
    if (ufd < 0) return false;
    char ubuf[2048];
    size_t total = 0U;
    while (total < sizeof(ubuf) - 1U) {
        ssize_t r = read(ufd, ubuf + total, sizeof(ubuf) - 1U - total);
        if (r < 0) {
            if (errno == EINTR) continue;
            close(ufd);
            return false;
        }
        if (r == 0) break;
        total += (size_t)r;
    }
    close(ufd);
    if (total == 0U) return false;
    ubuf[total] = '\0';

    uint32_t bus = 0U, vid = 0U, pid = 0U;
    if (!tpp_pixart_parse_hid_uevent(ubuf, &bus, &vid, &pid)) return false;
    if (vid != TPP_PIXART_VID || pid != TPP_PIXART_PID_PJP274) return false;

    char hidraw_dir[PIXART_PATH_MAX];
    n = snprintf(hidraw_dir, sizeof(hidraw_dir),
                 "/sys/class/input/%s/device/device/hidraw", evdev_sysname);
    if (n <= 0 || (size_t)n >= sizeof(hidraw_dir)) return false;

    DIR *dir = opendir(hidraw_dir);
    if (!dir) return false;
    bool found = false;
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        if (strncmp(ent->d_name, "hidraw", 6) == 0) {
            int wn = snprintf(hidraw_path_out, path_cap, "/dev/%s", ent->d_name);
            if (wn > 0 && (size_t)wn < path_cap) {
                found = true;
            }
            break;
        }
    }
    closedir(dir);
    return found;
}

static void record_fulfilled_locked(pixart_linux_t *px, int32_t contact_id) {
    for (int i = 0; i < px->fulfilled_count; i++) {
        if (px->fulfilled_ids[i] == contact_id) return;
    }
    px->fulfilled_ids[px->fulfilled_head] = contact_id;
    px->fulfilled_head = (px->fulfilled_head + 1) % PIXART_FULFILLED_CAP;
    if (px->fulfilled_count < PIXART_FULFILLED_CAP) {
        px->fulfilled_count++;
    }
}

static void drain_notify_fd(int notify_fd) {
    if (notify_fd < 0) return;
    uint64_t val = 0ULL;
    while (read(notify_fd, &val, sizeof(val)) < 0 && errno == EINTR) {
    }
}

/* Clear telemetry session state only. Never disarm notify_fd here so unread logs and raw
 * heatmap frames in px->sinks stay awake for the sole disarmer (pixart_poll).
 */
static void clear_session_state_locked(pixart_linux_t *px) {
    px->session_gen++;
    px->fulfilled_count = 0;
    px->fulfilled_head = 0;
    px->result_count = 0;
}

static void *pixart_worker_main(void *arg) {
    pixart_linux_t *px = (pixart_linux_t *)arg;
    uint8_t raw_buf[TPP_PIXART_MAX_CHUNKS * TPP_PIXART_BURST_PAYLOAD];
    int16_t cells[TPP_HEATMAP_MAX_CELLS];
    tpp_heatmap_blob_t blobs[TPP_HEATMAP_MAX_BLOBS];
    tpp_contact_telemetry_t items[TPP_MAX_CONTACTS];

    pthread_mutex_lock(&px->mu);
    for (;;) {
        while (px->state != PIXART_STATE_STOPPING &&
               (px->state == PIXART_STATE_PAUSED || !px->demand_dirty || px->hidraw_fd < 0)) {
            pthread_cond_wait(&px->cv, &px->mu);
        }
        if (px->state == PIXART_STATE_STOPPING) break;

        tpp_pixart_read_plan_t plan;
        uint64_t now_ns = monotonic_now_ns();
        tpp_pixart_plan_read(&px->pending_demand,
                             px->fulfilled_ids, px->fulfilled_count,
                             &px->timing, now_ns,
                             &px->geom, &px->opts, &plan);
        px->demand_dirty = false;
        if (!plan.should_read) {
            continue;
        }

        int fd = px->hidraw_fd;
        uint64_t gen = px->session_gen;
        tpp_heatmap_geometry_t geom = px->geom;
        tpp_heatmap_params_t heatmap_params = px->opts.heatmap;
        px->in_flight = true;
        pthread_mutex_unlock(&px->mu);

        if (plan.is_reprobe &&
            tpp_assist_log_accepts(px->sinks, TPP_LOG_DEBUG, TPP_LOG_SUBSYS_ASSIST)) {
            tpp_log_record_t rec = tpp_assist_make_log(now_ns, TPP_LOG_DEBUG, TPP_LOG_ASSIST_REPROBE);
            rec.data.assist_reprobe.elapsed_ns = plan.reprobe_elapsed_ns;
            tpp_assist_log_push(px->sinks, &rec);
        }

        uint32_t err_reason = 0U;
        int err_no = 0;
        uint64_t t_start = monotonic_now_ns();
        bool ok = pixart_read_sram_chunks(fd, plan.n_chunks, plan.total_bytes, raw_buf,
                                          &err_reason, &err_no);
        uint64_t t_end = monotonic_now_ns();
        uint64_t dur_ns = (t_end >= t_start) ? (t_end - t_start) : 0ULL;

        int n_blobs = 0;
        int n_items = 0;
        uint32_t blobs_u32 = 0U;
        uint32_t matched_u32 = 0U;
        uint32_t decoded_cells = 0U;
        uint32_t n_cells = 0U;
        if (ok) {
            n_cells = tpp_pixart_unpack_sram(raw_buf, plan.total_bytes,
                                             geom.rows, geom.cols,
                                             cells, &decoded_cells);
            if (n_cells == 0U) {
                err_reason = TPP_LOG_ASSIST_ERR_UNPACK_FAIL;
                ok = false;
            } else if (!tpp_pixart_frame_is_plausible(cells, decoded_cells, n_cells)) {
                err_reason = TPP_LOG_ASSIST_ERR_IMPLAUSIBLE_FRAME;
                ok = false;
            } else {
                n_blobs = tpp_heatmap_segment(cells, &geom, &heatmap_params,
                                              blobs, TPP_HEATMAP_MAX_BLOBS);
                n_items = tpp_heatmap_match_targets(cells, &geom, &heatmap_params,
                                                    blobs, n_blobs,
                                                    plan.targets, (int)plan.n_targets,
                                                    t_end, items, TPP_MAX_CONTACTS);
                blobs_u32 = (n_blobs > 0) ? (uint32_t)n_blobs : 0U;
                matched_u32 = tpp_pixart_count_blob_matches(items, n_items);
            }
        }

        tpp_assist_heatmap_frame_t raw_frame;
        bool raw_ready = false;
        if (ok && tpp_assist_raw_is_enabled(px->sinks)) {
            memset(&raw_frame, 0, sizeof(raw_frame));
            raw_frame.t_start_ns = t_start;
            raw_frame.t_end_ns = t_end;
            raw_frame.geom = geom;
            raw_frame.rows_read = plan.rows_read;
            raw_frame.decoded_cells = decoded_cells;
            uint32_t nt = (plan.n_targets <= TPP_MAX_CONTACTS) ? plan.n_targets : TPP_MAX_CONTACTS;
            raw_frame.n_targets = nt;
            raw_frame.n_blobs = blobs_u32;
            raw_frame.n_matched = matched_u32;
            raw_frame.is_reprobe = plan.is_reprobe;
            if (nt > 0U) {
                memcpy(raw_frame.targets, plan.targets, nt * sizeof(tpp_telemetry_target_t));
            }
            uint32_t copy_cells = (n_cells <= TPP_HEATMAP_MAX_CELLS) ? n_cells : TPP_HEATMAP_MAX_CELLS;
            if (copy_cells > 0U) {
                memcpy(raw_frame.cells, cells, copy_cells * sizeof(int16_t));
            }
            raw_ready = true;
        }

        tpp_log_record_t pending_logs[2];
        uint32_t n_pending_logs = 0U;
        bool should_push_raw = false;
        bool need_notify = false;
        pthread_mutex_lock(&px->mu);
        if (px->state == PIXART_STATE_RUNNING && px->session_gen == gen) {
            should_push_raw = raw_ready;
            bool was_in_backoff = tpp_assist_timing_in_backoff(&px->timing);
            if (ok) {
                tpp_assist_timing_observe_ok(&px->timing, t_end, dur_ns);
                int enqueued = 0;
                for (int i = 0; i < n_items; i++) {
                    if (px->result_count < PIXART_RESULT_QUEUE_CAP) {
                        px->results[px->result_count++] = items[i];
                        record_fulfilled_locked(px, items[i].contact_id);
                        enqueued++;
                    }
                }
                if (enqueued > 0 || was_in_backoff) {
                    need_notify = true;
                }
                if (was_in_backoff &&
                    tpp_assist_log_accepts(px->sinks, TPP_LOG_INFO, TPP_LOG_SUBSYS_ASSIST)) {
                    tpp_log_record_t brec = tpp_assist_make_log(
                        t_end, TPP_LOG_INFO, TPP_LOG_ASSIST_BACKOFF_CHANGED);
                    brec.data.assist_backoff.in_backoff = false;
                    pending_logs[n_pending_logs++] = brec;
                }
                uint32_t read_ok_level = tpp_pixart_read_ok_log_level(plan.n_targets, matched_u32);
                if (tpp_assist_log_accepts(px->sinks, read_ok_level, TPP_LOG_SUBSYS_ASSIST)) {
                    tpp_log_record_t rrec = tpp_assist_make_log(
                        t_end, read_ok_level, TPP_LOG_ASSIST_READ_OK);
                    rrec.data.assist_read.duration_ns = dur_ns;
                    rrec.data.assist_read.rows_read = plan.rows_read;
                    rrec.data.assist_read.n_blobs = blobs_u32;
                    rrec.data.assist_read.n_matched = matched_u32;
                    rrec.data.assist_read.n_targets = plan.n_targets;
                    pending_logs[n_pending_logs++] = rrec;
                }
            } else {
                tpp_assist_timing_observe_err(&px->timing, t_end);
                bool now_in_backoff = tpp_assist_timing_in_backoff(&px->timing);
                uint32_t errs = px->timing.consecutive_errors;
                uint64_t backoff_ns = (now_in_backoff && px->timing.backoff_until_ns > t_end)
                    ? (px->timing.backoff_until_ns - t_end) : 0ULL;

                if (tpp_assist_log_accepts(px->sinks, TPP_LOG_WARN, TPP_LOG_SUBSYS_ASSIST)) {
                    tpp_log_record_t erec = tpp_assist_make_log(
                        t_end, TPP_LOG_WARN, TPP_LOG_ASSIST_READ_ERR);
                    erec.data.assist_read.duration_ns = dur_ns;
                    erec.data.assist_read.reason = err_reason;
                    erec.data.assist_read.os_errno = (int32_t)err_no;
                    erec.data.assist_read.consecutive_errors = errs;
                    erec.data.assist_read.n_targets = plan.n_targets;
                    pending_logs[n_pending_logs++] = erec;
                }

                if (!was_in_backoff && now_in_backoff) {
                    /* Always wake compositor on backoff entry so it syncs latency -> 0. */
                    need_notify = true;
                    if (tpp_assist_log_accepts(px->sinks, TPP_LOG_WARN, TPP_LOG_SUBSYS_ASSIST)) {
                        tpp_log_record_t brec = tpp_assist_make_log(
                            t_end, TPP_LOG_WARN, TPP_LOG_ASSIST_BACKOFF_CHANGED);
                        brec.data.assist_backoff.backoff_ns = backoff_ns;
                        brec.data.assist_backoff.consecutive_errors = errs;
                        brec.data.assist_backoff.in_backoff = true;
                        pending_logs[n_pending_logs++] = brec;
                    }
                }
            }
        }
        /* Keep in_flight true across the unlocked sink push and notify_fd signal so pause()
         * waits for quiescence, while avoiding nested px->mu -> sinks->mu locks and waking
         * the compositor at most once per read.
         */
        if (n_pending_logs > 0U || should_push_raw) {
            pthread_mutex_unlock(&px->mu);
            bool sinks_pushed = tpp_assist_sinks_push_no_notify(
                px->sinks, pending_logs, n_pending_logs,
                should_push_raw ? &raw_frame : NULL);
            if (need_notify || sinks_pushed) {
                tpp_assist_notify_signal(px->notify_fd);
            }
            pthread_mutex_lock(&px->mu);
        } else if (need_notify) {
            tpp_assist_notify_signal(px->notify_fd);
        }
        px->in_flight = false;
        /* Wake pause()/destroy() if they are waiting for in_flight to clear. */
        pthread_cond_broadcast(&px->cv);
    }
    pthread_mutex_unlock(&px->mu);
    return NULL;
}

static void *pixart_probe_evdev(const char *evdev_sysname,
                                const tpp_device_info_t *dev,
                                const tpp_assist_options_t *opts,
                                tpp_assist_sinks_t *sinks,
                                tpp_assist_probe_status_t *status_out,
                                tpp_log_record_t *diag_out) {
    char hidraw_path[PIXART_PATH_MAX];
    if (!find_pixart_hidraw_for_evdev(evdev_sysname, hidraw_path, sizeof(hidraw_path))) {
        if (status_out) *status_out = TPP_ASSIST_PROBE_UNSUPPORTED;
        return NULL;
    }

    int fd = -1;
    int efd = -1;
    pixart_linux_t *px = NULL;
    bool mu_init = false;
    bool cv_init = false;
    tpp_assist_probe_status_t err_status = TPP_ASSIST_PROBE_IO_ERROR;

    uint32_t part_id = 0U, rows = 0U, cols = 0U;
    fd = open_and_probe_hidraw(hidraw_path, &part_id, &rows, &cols, &err_status, diag_out);
    if (fd < 0) {
        goto fail;
    }

    efd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (efd < 0) {
        tpp_assist_fill_probe_fail(diag_out, TPP_LOG_ASSIST_PROBE_EVENTFD, errno,
                                   part_id, rows, cols);
        goto fail;
    }

    px = (pixart_linux_t *)calloc(1, sizeof(*px));
    if (!px) {
        int saved_errno = (errno != 0) ? errno : ENOMEM;
        tpp_assist_fill_probe_fail(diag_out, TPP_LOG_ASSIST_PROBE_ALLOC, saved_errno,
                                   part_id, rows, cols);
        goto fail;
    }

    memcpy(px->hidraw_path, hidraw_path, sizeof(px->hidraw_path));
    px->hidraw_path[sizeof(px->hidraw_path) - 1U] = '\0';
    px->hidraw_fd = fd;
    px->notify_fd = efd;
    px->sinks = sinks;
    px->geom.rows = rows;
    px->geom.cols = cols;
    px->geom.width_mm = dev->width_mm;
    px->geom.height_mm = dev->height_mm;
    px->geom.origin_top_left = true;
    px->opts = *opts;
    tpp_assist_timing_init(&px->timing, &opts->timing, TPP_PIXART_DEFAULT_EST_NS);

    int rc = pthread_mutex_init(&px->mu, NULL);
    if (rc != 0) {
        tpp_assist_fill_probe_fail(diag_out, TPP_LOG_ASSIST_PROBE_THREAD, rc,
                                   part_id, rows, cols);
        goto fail;
    }
    mu_init = true;

    rc = pthread_cond_init(&px->cv, NULL);
    if (rc != 0) {
        tpp_assist_fill_probe_fail(diag_out, TPP_LOG_ASSIST_PROBE_THREAD, rc,
                                   part_id, rows, cols);
        goto fail;
    }
    cv_init = true;

    tpp_assist_sinks_set_notify_fd(sinks, efd);
    rc = pthread_create(&px->worker, NULL, pixart_worker_main, px);
    if (rc != 0) {
        tpp_assist_sinks_set_notify_fd(sinks, -1);
        tpp_assist_fill_probe_fail(diag_out, TPP_LOG_ASSIST_PROBE_THREAD, rc,
                                   part_id, rows, cols);
        goto fail;
    }
    px->worker_started = true;
    if (status_out) *status_out = TPP_ASSIST_PROBE_OK;
    return px;

fail:
    if (cv_init) pthread_cond_destroy(&px->cv);
    if (mu_init) pthread_mutex_destroy(&px->mu);
    free(px);
    if (efd >= 0) close(efd);
    if (fd >= 0) close(fd);
    if (status_out) *status_out = err_status;
    return NULL;
}

static void pixart_destroy(void *impl) {
    pixart_linux_t *px = (pixart_linux_t *)impl;
    if (!px) return;

    if (px->worker_started) {
        pthread_mutex_lock(&px->mu);
        px->state = PIXART_STATE_STOPPING;
        pthread_cond_broadcast(&px->cv);
        pthread_mutex_unlock(&px->mu);
        pthread_join(px->worker, NULL);
    }

    tpp_assist_sinks_set_notify_fd(px->sinks, -1);
    pthread_cond_destroy(&px->cv);
    pthread_mutex_destroy(&px->mu);
    if (px->hidraw_fd >= 0) close(px->hidraw_fd);
    if (px->notify_fd >= 0) close(px->notify_fd);
    free(px);
}

static double pixart_get_firmware_deadband_mm(const void *impl) {
    (void)impl;
    return TPP_PIXART_FIRMWARE_DEADBAND_MM;
}

static int pixart_get_notify_fd(const void *impl) {
    const pixart_linux_t *px = (const pixart_linux_t *)impl;
    return px ? px->notify_fd : -1;
}

static void pixart_get_latency(const void *impl,
                               uint64_t *observed_tail_ns_out,
                               uint64_t *margin_ns_out) {
    pixart_linux_t *px = (pixart_linux_t *)impl;
    if (!px) return;
    pthread_mutex_lock(&px->mu);
    uint64_t tail = (px->state != PIXART_STATE_RUNNING || px->hidraw_fd < 0)
        ? 0ULL
        : tpp_assist_timing_observed_tail_ns(&px->timing);
    uint64_t margin = px->timing.params.budget_margin_ns;
    pthread_mutex_unlock(&px->mu);
    if (observed_tail_ns_out) *observed_tail_ns_out = tail;
    if (margin_ns_out) *margin_ns_out = margin;
}

static void pixart_update_demand(void *impl,
                                 uint64_t now_ns,
                                 const tpp_telemetry_demand_t *demand) {
    pixart_linux_t *px = (pixart_linux_t *)impl;
    (void)now_ns;
    if (!px || !demand) return;

    pthread_mutex_lock(&px->mu);
    px->pending_demand = *demand;
    if (demand->count > 0U && px->state == PIXART_STATE_RUNNING && px->hidraw_fd >= 0) {
        px->demand_dirty = true;
        pthread_cond_signal(&px->cv);
    } else {
        px->demand_dirty = false;
    }
    pthread_mutex_unlock(&px->mu);
}

static int pixart_poll(void *impl, tpp_contact_telemetry_t *out_items, int max_items) {
    pixart_linux_t *px = (pixart_linux_t *)impl;
    if (!px || !out_items || max_items <= 0) return 0;

    pthread_mutex_lock(&px->mu);
    drain_notify_fd(px->notify_fd);
    int take = (px->result_count < max_items) ? px->result_count : max_items;
    for (int i = 0; i < take; i++) {
        out_items[i] = px->results[i];
    }
    if (take < px->result_count) {
        memmove(&px->results[0], &px->results[take],
                (size_t)(px->result_count - take) * sizeof(tpp_contact_telemetry_t));
        px->result_count -= take;
        tpp_assist_notify_signal(px->notify_fd);
    } else {
        px->result_count = 0;
    }
    pthread_mutex_unlock(&px->mu);
    return take;
}

static void pixart_pause(void *impl) {
    pixart_linux_t *px = (pixart_linux_t *)impl;
    if (!px) return;
    pthread_mutex_lock(&px->mu);
    if (px->state == PIXART_STATE_STOPPING) {
        pthread_mutex_unlock(&px->mu);
        return;
    }
    px->state = PIXART_STATE_PAUSED;
    px->demand_dirty = false;
    while (px->in_flight) {
        pthread_cond_wait(&px->cv, &px->mu);
    }
    if (px->hidraw_fd >= 0) {
        close(px->hidraw_fd);
        px->hidraw_fd = -1;
    }
    clear_session_state_locked(px);
    pthread_mutex_unlock(&px->mu);
}

static void pixart_resume(void *impl) {
    pixart_linux_t *px = (pixart_linux_t *)impl;
    if (!px) return;
    tpp_log_record_t resume_err;
    bool emit_resume_err = false;
    pthread_mutex_lock(&px->mu);
    if (px->state == PIXART_STATE_STOPPING) {
        pthread_mutex_unlock(&px->mu);
        return;
    }
    tpp_assist_timing_reset(&px->timing);
    clear_session_state_locked(px);
    if (px->hidraw_fd < 0 && px->hidraw_path[0] != '\0') {
        uint32_t rows = 0U, cols = 0U;
        tpp_log_record_t resume_diag;
        memset(&resume_diag, 0, sizeof(resume_diag));
        int fd = open_and_probe_hidraw(px->hidraw_path, NULL, &rows, &cols, NULL, &resume_diag);
        if (fd >= 0) {
            px->hidraw_fd = fd;
            px->geom.rows = rows;
            px->geom.cols = cols;
        } else {
            resume_err = tpp_assist_make_log(
                monotonic_now_ns(), TPP_LOG_WARN, TPP_LOG_ASSIST_READ_ERR);
            resume_err.data.assist_read.reason = TPP_LOG_ASSIST_ERR_RESUME_OPEN_FAIL;
            resume_err.data.assist_read.os_errno = resume_diag.data.assist_probe.os_errno;
            emit_resume_err = true;
        }
    }
    px->state = PIXART_STATE_RUNNING;
    pthread_mutex_unlock(&px->mu);
    if (emit_resume_err) {
        tpp_assist_log_push(px->sinks, &resume_err);
    }
}

static void pixart_reset(void *impl) {
    pixart_linux_t *px = (pixart_linux_t *)impl;
    if (!px) return;
    pthread_mutex_lock(&px->mu);
    tpp_assist_timing_reset(&px->timing);
    clear_session_state_locked(px);
    px->demand_dirty = false;
    memset(&px->pending_demand, 0, sizeof(px->pending_demand));
    pthread_mutex_unlock(&px->mu);
}

const tpp_assist_driver_ops_t tpp_assist_driver_pixart_linux = {
    .name = "pixart",
    .probe_evdev = pixart_probe_evdev,
    .destroy = pixart_destroy,
    .get_firmware_deadband_mm = pixart_get_firmware_deadband_mm,
    .get_notify_fd = pixart_get_notify_fd,
    .get_latency = pixart_get_latency,
    .update_demand = pixart_update_demand,
    .poll = pixart_poll,
    .pause = pixart_pause,
    .resume = pixart_resume,
    .reset = pixart_reset,
};

#endif /* __linux__ */
