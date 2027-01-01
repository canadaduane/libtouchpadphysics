// SPDX-License-Identifier: MIT
/* LD_PRELOAD scroll shim for WebKitGTK and GTK 3 under Wayland compositors
 * running libtouchpadphysics.
 *
 * WebKit2GTK 4.x (GTK 3) multiplies GDK 3's Wayland axis/10 deltas by a
 * hardcoded 40.0 px line step (4x net) and launches ScrollAnimationKinetic on
 * gdk_event_is_scroll_stop_event without honoring zwp_pointer_gesture_hold_v1.
 * WebKitGTK 6.0 (GTK 4) is already 1:1 via GDK_SCROLL_UNIT_SURFACE, but still
 * launches ScrollAnimationKinetic on gdk_scroll_event_is_stop.
 */

#define _GNU_SOURCE

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifndef TPP_SHIM_UNIT_TEST
#include <dlfcn.h>
#include <link.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#endif

#if !defined(TPP_SHIM_UNIT_TEST) && defined(__GLIBC__)
/* Pin dlopen/dlsym to baseline glibc versions so a host-built binary loads
 * inside older Flatpak runtimes (for example org.gnome.Platform/40 on 2.31).
 */
#if defined(__x86_64__)
__asm__(".symver dlopen,dlopen@GLIBC_2.2.5");
__asm__(".symver dlsym,dlsym@GLIBC_2.2.5");
#elif defined(__aarch64__)
__asm__(".symver dlopen,dlopen@GLIBC_2.17");
__asm__(".symver dlsym,dlsym@GLIBC_2.17");
#endif
#endif

/* GdkInputSource values differ between GTK 3 and GTK 4. */
#define TPP_GDK3_SOURCE_TOUCHPAD 6
#define TPP_GDK4_SOURCE_TOUCHPAD 4

#define TPP_WEBKIT4_DEFAULT_SCALE 0.25
#define TPP_MAX_SCROLL_SCALE 100.0

typedef struct GdkEvent GdkEvent;
typedef struct GdkDevice GdkDevice;

typedef struct {
    bool gecko;
    bool webkit2gtk_4;
    bool webkitgtk_6;
} tpp_loaded_toolkits_t;

typedef struct {
    const char *profile;
    const char *scale_raw;
    bool keep_stop;
} tpp_env_config_t;

typedef struct {
    const char *name;
    int priority;
    bool (*matches)(const tpp_loaded_toolkits_t *toolkits); /* NULL = opt-in only */
    double gtk3_touchpad_scale;
    bool gtk3_suppress_stop;
    bool gtk4_suppress_stop;
} tpp_toolkit_policy_t;

typedef struct {
    double gtk3_touchpad_scale;
    bool gtk3_suppress_stop;
    bool gtk4_suppress_stop;
    bool terminal;
} tpp_active_policy_t;

static const tpp_active_policy_t TPP_NOOP_POLICY = {
    .gtk3_touchpad_scale = 1.0,
    .gtk3_suppress_stop = false,
    .gtk4_suppress_stop = false,
    .terminal = false,
};

static const tpp_active_policy_t TPP_TERMINAL_NOOP_POLICY = {
    .gtk3_touchpad_scale = 1.0,
    .gtk3_suppress_stop = false,
    .gtk4_suppress_stop = false,
    .terminal = true,
};

/* -------------------------------------------------------------------------
 * Pure functional core (soname classification, env parsing, policy table)
 * ------------------------------------------------------------------------- */

static bool tpp_match_webkit2gtk_4(const tpp_loaded_toolkits_t *toolkits) {
    return toolkits->webkit2gtk_4;
}

static bool tpp_match_webkitgtk_6(const tpp_loaded_toolkits_t *toolkits) {
    return toolkits->webkitgtk_6;
}

static const tpp_toolkit_policy_t TPP_TOOLKIT_POLICIES[] = {
    {
        .name = "webkit2gtk-4",
        .priority = 50,
        .matches = tpp_match_webkit2gtk_4,
        .gtk3_touchpad_scale = TPP_WEBKIT4_DEFAULT_SCALE,
        .gtk3_suppress_stop = true,
        .gtk4_suppress_stop = false,
    },
    {
        .name = "webkitgtk-6",
        .priority = 40,
        .matches = tpp_match_webkitgtk_6,
        .gtk3_touchpad_scale = 1.0,
        .gtk3_suppress_stop = false,
        .gtk4_suppress_stop = true,
    },
    {
        .name = "gtk3",
        .priority = 0,
        .matches = NULL,
        .gtk3_touchpad_scale = 1.0,
        .gtk3_suppress_stop = true,
        .gtk4_suppress_stop = false,
    },
};

static const size_t TPP_TOOLKIT_POLICY_COUNT =
    sizeof(TPP_TOOLKIT_POLICIES) / sizeof(TPP_TOOLKIT_POLICIES[0]);

static bool tpp_has_prefix(const char *str, const char *prefix) {
    return strncmp(str, prefix, strlen(prefix)) == 0;
}

static void tpp_classify_soname(const char *path, tpp_loaded_toolkits_t *out) {
    if (path == NULL || path[0] == '\0' || out == NULL) {
        return;
    }
    const char *slash = strrchr(path, '/');
    const char *base = (slash != NULL) ? (slash + 1) : path;

    if (tpp_has_prefix(base, "libxul.so")) {
        out->gecko = true;
    } else if (tpp_has_prefix(base, "libwebkit2gtk-4.")) {
        out->webkit2gtk_4 = true;
    } else if (tpp_has_prefix(base, "libwebkitgtk-6.0")) {
        out->webkitgtk_6 = true;
    }
}

/* Locale-independent ASCII decimal parser accepting [0-9]+(\.[0-9]*)? or \.[0-9]+
 * strictly within (0.0, TPP_MAX_SCROLL_SCALE]. Rejects all whitespace, signs,
 * commas, hex floats, and scientific notation with zero libm calls.
 */
static bool tpp_parse_positive_scale(const char *raw, double *out) {
    if (raw == NULL || raw[0] == '\0' || out == NULL) {
        return false;
    }

    double value = 0.0;
    uint64_t frac_num = 0;
    double frac_div = 1.0;
    unsigned int frac_digits = 0;
    bool saw_digit = false;
    bool saw_dot = false;

    for (const unsigned char *p = (const unsigned char *)raw; *p != '\0'; p++) {
        if (*p >= '0' && *p <= '9') {
            unsigned int digit = (unsigned int)(*p - '0');
            saw_digit = true;
            if (!saw_dot) {
                value = value * 10.0 + (double)digit;
                if (value > TPP_MAX_SCROLL_SCALE) {
                    return false;
                }
            } else {
                if (value == TPP_MAX_SCROLL_SCALE && digit > 0U) {
                    return false;
                }
                if (frac_digits < 18U) {
                    frac_num = frac_num * 10ULL + (uint64_t)digit;
                    frac_div *= 10.0;
                    frac_digits++;
                }
            }
        } else if (*p == '.' && !saw_dot) {
            saw_dot = true;
        } else {
            return false;
        }
    }

    if (!saw_digit) {
        return false;
    }
    if (frac_digits > 0U) {
        value += (double)frac_num / frac_div;
    }
    if (!isfinite(value) || value <= 0.0 || value > TPP_MAX_SCROLL_SCALE) {
        return false;
    }
    *out = value;
    return true;
}

static const tpp_toolkit_policy_t *tpp_find_policy_by_name(const char *name) {
    for (size_t i = 0; i < TPP_TOOLKIT_POLICY_COUNT; i++) {
        if (strcmp(TPP_TOOLKIT_POLICIES[i].name, name) == 0) {
            return &TPP_TOOLKIT_POLICIES[i];
        }
    }
    return NULL;
}

static tpp_active_policy_t tpp_select_policy(const tpp_loaded_toolkits_t *toolkits,
                                             const tpp_env_config_t *env) {
    /* Gecko (Firefox/Zen/Betterbird) is unconditionally pass-through even if a
     * session environment sets TPP_GTK_SCROLL_PROFILE or TPP_GTK_SCROLL_SCALE.
     */
    if (toolkits != NULL && toolkits->gecko) {
        return TPP_TERMINAL_NOOP_POLICY;
    }

    const tpp_toolkit_policy_t *selected = NULL;

    if (env != NULL && env->profile != NULL && env->profile[0] != '\0') {
        if (strcmp(env->profile, "off") == 0 || strcmp(env->profile, "gecko") == 0) {
            return TPP_TERMINAL_NOOP_POLICY;
        }
        selected = tpp_find_policy_by_name(env->profile);
        if (selected == NULL) {
            return TPP_TERMINAL_NOOP_POLICY;
        }
    } else if (toolkits != NULL) {
        for (size_t i = 0; i < TPP_TOOLKIT_POLICY_COUNT; i++) {
            const tpp_toolkit_policy_t *cand = &TPP_TOOLKIT_POLICIES[i];
            if (cand->matches == NULL || !cand->matches(toolkits)) {
                continue;
            }
            if (selected == NULL || cand->priority > selected->priority) {
                selected = cand;
            }
        }
    }

    if (selected == NULL) {
        return TPP_NOOP_POLICY;
    }

    tpp_active_policy_t active = {
        .gtk3_touchpad_scale = selected->gtk3_touchpad_scale,
        .gtk3_suppress_stop = selected->gtk3_suppress_stop,
        .gtk4_suppress_stop = selected->gtk4_suppress_stop,
        .terminal = true,
    };

    if (env != NULL) {
        if (env->keep_stop) {
            active.gtk3_suppress_stop = false;
            active.gtk4_suppress_stop = false;
        }
        double override_scale = 1.0;
        if (tpp_parse_positive_scale(env->scale_raw, &override_scale)) {
            active.gtk3_touchpad_scale = override_scale;
        }
    }

    return active;
}

#ifndef TPP_SHIM_UNIT_TEST

/* -------------------------------------------------------------------------
 * Imperative shell (startup env snapshot, loader probing, atomic cache)
 * ------------------------------------------------------------------------- */

#define TPP_EXPORT __attribute__((visibility("default")))
#define TPP_ENV_BUF_SIZE 64U

typedef int (*tpp_gdk_event_get_scroll_deltas_fn)(const GdkEvent *, double *, double *);
typedef int (*tpp_gdk_event_is_scroll_stop_event_fn)(const GdkEvent *);
typedef GdkDevice *(*tpp_gdk_event_get_source_device_fn)(const GdkEvent *);
typedef int (*tpp_gdk_device_get_source_fn)(GdkDevice *);
typedef int (*tpp_gdk_scroll_event_is_stop_fn)(GdkEvent *);
typedef GdkDevice *(*tpp_gdk_event_get_device_fn)(GdkEvent *);

enum {
    TPP_POLICY_STATE_UNINIT = 0,
    TPP_POLICY_STATE_CACHED = 1,
    TPP_POLICY_STATE_TERMINAL = 2,
};

static char g_env_profile_buf[TPP_ENV_BUF_SIZE];
static char g_env_scale_buf[TPP_ENV_BUF_SIZE];
static tpp_env_config_t g_env_config = {0};

static pthread_mutex_t g_policy_mu = PTHREAD_MUTEX_INITIALIZER;
static _Atomic(int) g_policy_state = TPP_POLICY_STATE_UNINIT;
static tpp_active_policy_t g_terminal_policy;

static _Atomic(void *) g_real_gdk3_get_scroll_deltas = NULL;
static _Atomic(void *) g_real_gdk3_is_scroll_stop = NULL;
static _Atomic(void *) g_real_gdk3_get_source_device = NULL;
static _Atomic(void *) g_real_gdk3_device_get_source = NULL;

static _Atomic(void *) g_real_gdk4_scroll_event_is_stop = NULL;
static _Atomic(void *) g_real_gdk4_event_get_device = NULL;
static _Atomic(void *) g_real_gdk4_device_get_source = NULL;

static bool tpp_env_flag_enabled(const char *raw) {
    return raw != NULL && (strcmp(raw, "1") == 0 || strcmp(raw, "true") == 0);
}

static const char *tpp_copy_env_buf(const char *name,
                                    char *buf,
                                    size_t buf_size,
                                    const char *overlong_sentinel) {
    const char *raw = getenv(name);
    if (raw == NULL || raw[0] == '\0') {
        return NULL;
    }
    size_t len = strlen(raw);
    if (len >= buf_size) {
        return overlong_sentinel;
    }
    memcpy(buf, raw, len + 1U);
    return buf;
}

__attribute__((constructor))
static void tpp_snapshot_env(void) {
    g_env_config.profile = tpp_copy_env_buf(
        "TPP_GTK_SCROLL_PROFILE", g_env_profile_buf, sizeof(g_env_profile_buf), "<invalid>");
    g_env_config.scale_raw = tpp_copy_env_buf(
        "TPP_GTK_SCROLL_SCALE", g_env_scale_buf, sizeof(g_env_scale_buf), NULL);
    g_env_config.keep_stop = tpp_env_flag_enabled(getenv("TPP_GTK_SCROLL_KEEP_STOP"));
}

static void *tpp_resolve_symbol(const char *sym,
                                const char *fallback_soname,
                                _Atomic(void *) *cache) {
    void *fn = atomic_load_explicit(cache, memory_order_acquire);
    if (fn != NULL) {
        return fn;
    }

    fn = dlsym(RTLD_NEXT, sym);
    if (fn == NULL && fallback_soname != NULL) {
        /* Fallback for PyGObject/GJS apps that load GTK with RTLD_LOCAL. */
        void *handle = dlopen(fallback_soname, RTLD_LAZY | RTLD_NOLOAD);
        if (handle != NULL) {
            fn = dlsym(handle, sym);
        }
    }

    if (fn != NULL) {
        atomic_store_explicit(cache, fn, memory_order_release);
    }
    return fn;
}

static int tpp_phdr_callback(struct dl_phdr_info *info, size_t size, void *data) {
    (void)size;
    tpp_loaded_toolkits_t *toolkits = (tpp_loaded_toolkits_t *)data;
    if (info != NULL && info->dlpi_name != NULL) {
        tpp_classify_soname(info->dlpi_name, toolkits);
    }
    return 0;
}

static tpp_active_policy_t tpp_get_active_policy(bool allow_reprobe) {
    int state = atomic_load_explicit(&g_policy_state, memory_order_acquire);
    if (state == TPP_POLICY_STATE_TERMINAL) {
        return g_terminal_policy;
    }
    if (state == TPP_POLICY_STATE_CACHED && !allow_reprobe) {
        return TPP_NOOP_POLICY;
    }

    /* Probe dynamic loader state unlocked so g_policy_mu never nests around
     * glibc's internal dl_load_lock.
     */
    tpp_loaded_toolkits_t toolkits = {0};
    dl_iterate_phdr(tpp_phdr_callback, &toolkits);
    if (!toolkits.gecko && dlsym(RTLD_DEFAULT, "XRE_main") != NULL) {
        toolkits.gecko = true;
    }
    tpp_active_policy_t resolved = tpp_select_policy(&toolkits, &g_env_config);

    pthread_mutex_lock(&g_policy_mu);
    int cur = atomic_load_explicit(&g_policy_state, memory_order_relaxed);
    if (cur == TPP_POLICY_STATE_TERMINAL) {
        tpp_active_policy_t done = g_terminal_policy;
        pthread_mutex_unlock(&g_policy_mu);
        return done;
    }
    if (resolved.terminal) {
        g_terminal_policy = resolved;
        atomic_store_explicit(&g_policy_state, TPP_POLICY_STATE_TERMINAL, memory_order_release);
    } else if (cur == TPP_POLICY_STATE_UNINIT) {
        atomic_store_explicit(&g_policy_state, TPP_POLICY_STATE_CACHED, memory_order_release);
    }
    pthread_mutex_unlock(&g_policy_mu);
    return resolved;
}

static bool tpp_is_gdk3_touchpad_event(const GdkEvent *event) {
    if (event == NULL) {
        return false;
    }
    void *get_dev_ptr = tpp_resolve_symbol(
        "gdk_event_get_source_device", "libgdk-3.so.0", &g_real_gdk3_get_source_device);
    void *get_src_ptr = tpp_resolve_symbol(
        "gdk_device_get_source", "libgdk-3.so.0", &g_real_gdk3_device_get_source);
    if (get_dev_ptr == NULL || get_src_ptr == NULL) {
        return false;
    }

    tpp_gdk_event_get_source_device_fn get_dev = NULL;
    tpp_gdk_device_get_source_fn get_src = NULL;
    memcpy(&get_dev, &get_dev_ptr, sizeof(get_dev));
    memcpy(&get_src, &get_src_ptr, sizeof(get_src));

    GdkDevice *device = get_dev(event);
    if (device == NULL) {
        return false;
    }
    return get_src(device) == TPP_GDK3_SOURCE_TOUCHPAD;
}

static bool tpp_is_gdk4_touchpad_event(GdkEvent *event) {
    if (event == NULL) {
        return false;
    }
    void *get_dev_ptr = tpp_resolve_symbol(
        "gdk_event_get_device", "libgtk-4.so.1", &g_real_gdk4_event_get_device);
    void *get_src_ptr = tpp_resolve_symbol(
        "gdk_device_get_source", "libgtk-4.so.1", &g_real_gdk4_device_get_source);
    if (get_dev_ptr == NULL || get_src_ptr == NULL) {
        return false;
    }

    tpp_gdk_event_get_device_fn get_dev = NULL;
    tpp_gdk_device_get_source_fn get_src = NULL;
    memcpy(&get_dev, &get_dev_ptr, sizeof(get_dev));
    memcpy(&get_src, &get_src_ptr, sizeof(get_src));

    GdkDevice *device = get_dev(event);
    if (device == NULL) {
        return false;
    }
    return get_src(device) == TPP_GDK4_SOURCE_TOUCHPAD;
}

TPP_EXPORT int gdk_event_get_scroll_deltas(const GdkEvent *event,
                                           double *delta_x,
                                           double *delta_y) {
    void *real_ptr = tpp_resolve_symbol(
        "gdk_event_get_scroll_deltas", "libgdk-3.so.0", &g_real_gdk3_get_scroll_deltas);
    if (real_ptr == NULL) {
        return 0;
    }

    tpp_gdk_event_get_scroll_deltas_fn real_fn = NULL;
    memcpy(&real_fn, &real_ptr, sizeof(real_fn));
    int ok = real_fn(event, delta_x, delta_y);
    if (!ok || event == NULL) {
        return ok;
    }

    /* Keep delta queries off dl_iterate_phdr() at 60 to 240 Hz; scroll-stop events
     * (~1 Hz) reprobe for lazily loaded WebKit libraries without intercepting dlopen.
     */
    tpp_active_policy_t policy = tpp_get_active_policy(false);
    if (policy.gtk3_touchpad_scale != 1.0 && tpp_is_gdk3_touchpad_event(event)) {
        if (delta_x != NULL) {
            *delta_x *= policy.gtk3_touchpad_scale;
        }
        if (delta_y != NULL) {
            *delta_y *= policy.gtk3_touchpad_scale;
        }
    }
    return ok;
}

TPP_EXPORT int gdk_event_is_scroll_stop_event(const GdkEvent *event) {
    void *real_ptr = tpp_resolve_symbol(
        "gdk_event_is_scroll_stop_event", "libgdk-3.so.0", &g_real_gdk3_is_scroll_stop);
    if (real_ptr == NULL) {
        return 0;
    }

    tpp_gdk_event_is_scroll_stop_event_fn real_fn = NULL;
    memcpy(&real_fn, &real_ptr, sizeof(real_fn));
    int is_stop = real_fn(event);
    if (!is_stop || event == NULL) {
        return is_stop;
    }

    tpp_active_policy_t policy = tpp_get_active_policy(true);
    if (policy.gtk3_suppress_stop && tpp_is_gdk3_touchpad_event(event)) {
        return 0;
    }
    return is_stop;
}

TPP_EXPORT int gdk_scroll_event_is_stop(GdkEvent *event) {
    void *real_ptr = tpp_resolve_symbol(
        "gdk_scroll_event_is_stop", "libgtk-4.so.1", &g_real_gdk4_scroll_event_is_stop);
    if (real_ptr == NULL) {
        return 0;
    }

    tpp_gdk_scroll_event_is_stop_fn real_fn = NULL;
    memcpy(&real_fn, &real_ptr, sizeof(real_fn));
    int is_stop = real_fn(event);
    if (!is_stop || event == NULL) {
        return is_stop;
    }

    tpp_active_policy_t policy = tpp_get_active_policy(true);
    if (policy.gtk4_suppress_stop && tpp_is_gdk4_touchpad_event(event)) {
        return 0;
    }
    return is_stop;
}

#endif /* TPP_SHIM_UNIT_TEST */
