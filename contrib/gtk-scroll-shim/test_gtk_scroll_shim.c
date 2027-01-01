// SPDX-License-Identifier: MIT
/* Unit tests (pure policy/classifier core) and real-soname LD_PRELOAD
 * integration runner for libtpp_gtk_scroll_shim.so.
 */

#define _GNU_SOURCE
#define TPP_TEST_NO_CORE

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tpp_test.h"

#ifdef TPP_SHIM_UNIT_TEST

#include <locale.h>

#include "tpp_gtk_scroll_shim.c"

static void test_classify_soname(void) {
    tpp_loaded_toolkits_t tk = {0};

    tpp_classify_soname(NULL, &tk);
    tpp_classify_soname("", &tk);
    tpp_classify_soname("/usr/lib/x86_64-linux-gnu/libc.so.6", &tk);
    tpp_classify_soname("/usr/lib/libgdk-3.so.0", &tk);
    tpp_classify_soname("/usr/lib/libgtk-4.so.1", &tk);
    TPP_CHECK(!tk.gecko && !tk.webkit2gtk_4 && !tk.webkitgtk_6);

    tpp_classify_soname("/usr/lib/x86_64-linux-gnu/libwebkit2gtk-4.1.so.0.24.7", &tk);
    TPP_CHECK(tk.webkit2gtk_4 && !tk.webkitgtk_6);

    tpp_loaded_toolkits_t tk40 = {0};
    tpp_classify_soname("libwebkit2gtk-4.0.so.37", &tk40);
    TPP_CHECK(tk40.webkit2gtk_4);

    tpp_loaded_toolkits_t tk6 = {0};
    tpp_classify_soname("/app/lib/libwebkitgtk-6.0.so.4", &tk6);
    TPP_CHECK(tk6.webkitgtk_6 && !tk6.webkit2gtk_4);

    tpp_loaded_toolkits_t tk_gecko = {0};
    tpp_classify_soname("/app/lib/zen/libxul.so", &tk_gecko);
    TPP_CHECK(tk_gecko.gecko);
}

static void test_parse_positive_scale(void) {
    double out = 99.0;
    TPP_CHECK(!tpp_parse_positive_scale(NULL, &out));
    TPP_CHECK(!tpp_parse_positive_scale("", &out));
    TPP_CHECK(!tpp_parse_positive_scale(" 0.5", &out));
    TPP_CHECK(!tpp_parse_positive_scale("\t0.5", &out));
    TPP_CHECK(!tpp_parse_positive_scale("\v0.5", &out));
    TPP_CHECK(!tpp_parse_positive_scale("\f0.5", &out));
    TPP_CHECK(!tpp_parse_positive_scale("0.5 ", &out));
    TPP_CHECK(!tpp_parse_positive_scale("+0.5", &out));
    TPP_CHECK(!tpp_parse_positive_scale("0", &out));
    TPP_CHECK(!tpp_parse_positive_scale("0.0", &out));
    TPP_CHECK(!tpp_parse_positive_scale(".", &out));
    TPP_CHECK(!tpp_parse_positive_scale("0..5", &out));
    TPP_CHECK(!tpp_parse_positive_scale("0,25", &out));
    TPP_CHECK(!tpp_parse_positive_scale("-0.25", &out));
    TPP_CHECK(!tpp_parse_positive_scale("1e2", &out));
    TPP_CHECK(!tpp_parse_positive_scale("1e308", &out));
    TPP_CHECK(!tpp_parse_positive_scale("0x1p0", &out));
    TPP_CHECK(!tpp_parse_positive_scale("100.01", &out));
    TPP_CHECK(!tpp_parse_positive_scale("100.0000000000000000001", &out));
    TPP_CHECK(!tpp_parse_positive_scale("nan", &out));
    TPP_CHECK(!tpp_parse_positive_scale("inf", &out));
    TPP_CHECK(!tpp_parse_positive_scale("abc", &out));

    char huge_digits[402];
    memset(huge_digits, '9', 400);
    huge_digits[400] = '\0';
    TPP_CHECK(!tpp_parse_positive_scale(huge_digits, &out));
    TPP_CHECK_NEAR(out, 99.0, 1e-12);

    TPP_CHECK(tpp_parse_positive_scale("0.25", &out));
    TPP_CHECK_NEAR(out, 0.25, 1e-12);
    TPP_CHECK(tpp_parse_positive_scale("0.3", &out));
    TPP_CHECK_NEAR(out, 0.3, 1e-12);
    TPP_CHECK(tpp_parse_positive_scale(".5", &out));
    TPP_CHECK_NEAR(out, 0.5, 1e-12);
    TPP_CHECK(tpp_parse_positive_scale("2.", &out));
    TPP_CHECK_NEAR(out, 2.0, 1e-12);
    TPP_CHECK(tpp_parse_positive_scale("100", &out));
    TPP_CHECK_NEAR(out, 100.0, 1e-12);
    TPP_CHECK(tpp_parse_positive_scale("100.000", &out));
    TPP_CHECK_NEAR(out, 100.0, 1e-12);

    /* Parsing stays dot-decimal under comma-decimal LC_NUMERIC locales. */
    const char *comma_locales[] = {
        "de_DE.UTF-8", "de_DE.utf8", "fr_FR.UTF-8", "fr_FR.utf8", NULL
    };
    for (int i = 0; comma_locales[i] != NULL; i++) {
        if (setlocale(LC_NUMERIC, comma_locales[i]) != NULL) {
            out = 77.0;
            TPP_CHECK(tpp_parse_positive_scale("0.25", &out));
            TPP_CHECK_NEAR(out, 0.25, 1e-12);
            TPP_CHECK(!tpp_parse_positive_scale("0,25", &out));
            setlocale(LC_NUMERIC, "C");
            break;
        }
    }
}

static void test_policy_selection_and_priority(void) {
    tpp_env_config_t empty_env = {0};

    /* WebKit2GTK 4.x activates 0.25x scale and GTK 3 stop suppression. */
    tpp_loaded_toolkits_t webkit4 = { .webkit2gtk_4 = true };
    tpp_active_policy_t p = tpp_select_policy(&webkit4, &empty_env);
    TPP_CHECK_NEAR(p.gtk3_touchpad_scale, 0.25, 1e-12);
    TPP_CHECK(p.gtk3_suppress_stop);
    TPP_CHECK(!p.gtk4_suppress_stop);
    TPP_CHECK(p.terminal);

    /* Gecko always wins over WebKit and env profile/scale overrides. */
    tpp_loaded_toolkits_t gecko = { .webkit2gtk_4 = true, .gecko = true };
    tpp_env_config_t gecko_override = { .profile = "webkit2gtk-4", .scale_raw = "0.5" };
    p = tpp_select_policy(&gecko, &gecko_override);
    TPP_CHECK_NEAR(p.gtk3_touchpad_scale, 1.0, 1e-12);
    TPP_CHECK(!p.gtk3_suppress_stop);
    TPP_CHECK(!p.gtk4_suppress_stop);
    TPP_CHECK(p.terminal);

    tpp_env_config_t gecko_gtk3 = { .profile = "gtk3" };
    p = tpp_select_policy(&gecko, &gecko_gtk3);
    TPP_CHECK_NEAR(p.gtk3_touchpad_scale, 1.0, 1e-12);
    TPP_CHECK(!p.gtk3_suppress_stop);
    TPP_CHECK(!p.gtk4_suppress_stop);
    TPP_CHECK(p.terminal);

    /* WebKitGTK 6.0 keeps 1:1 scaling and suppresses GTK 4 stop events. */
    tpp_loaded_toolkits_t webkit6 = { .webkitgtk_6 = true };
    p = tpp_select_policy(&webkit6, &empty_env);
    TPP_CHECK_NEAR(p.gtk3_touchpad_scale, 1.0, 1e-12);
    TPP_CHECK(!p.gtk3_suppress_stop);
    TPP_CHECK(p.gtk4_suppress_stop);
    TPP_CHECK(p.terminal);

    /* Unmatched toolkits (plain GTK 3 or GTK 4) stay non-terminal pass-through. */
    tpp_loaded_toolkits_t none = {0};
    p = tpp_select_policy(&none, &empty_env);
    TPP_CHECK_NEAR(p.gtk3_touchpad_scale, 1.0, 1e-12);
    TPP_CHECK(!p.gtk3_suppress_stop);
    TPP_CHECK(!p.gtk4_suppress_stop);
    TPP_CHECK(!p.terminal);
}

static void test_env_overrides(void) {
    tpp_loaded_toolkits_t plain = {0};
    tpp_env_config_t gtk3_profile = { .profile = "gtk3" };
    tpp_active_policy_t p = tpp_select_policy(&plain, &gtk3_profile);
    TPP_CHECK_NEAR(p.gtk3_touchpad_scale, 1.0, 1e-12);
    TPP_CHECK(p.gtk3_suppress_stop);
    TPP_CHECK(p.terminal);

    tpp_loaded_toolkits_t webkit4 = { .webkit2gtk_4 = true };
    tpp_env_config_t off_profile = { .profile = "off", .scale_raw = "0.5" };
    p = tpp_select_policy(&webkit4, &off_profile);
    TPP_CHECK_NEAR(p.gtk3_touchpad_scale, 1.0, 1e-12);
    TPP_CHECK(!p.gtk3_suppress_stop);
    TPP_CHECK(p.terminal);

    tpp_env_config_t gecko_profile = { .profile = "gecko", .scale_raw = "0.5" };
    p = tpp_select_policy(&webkit4, &gecko_profile);
    TPP_CHECK_NEAR(p.gtk3_touchpad_scale, 1.0, 1e-12);
    TPP_CHECK(!p.gtk3_suppress_stop);
    TPP_CHECK(p.terminal);

    tpp_env_config_t unknown_profile = { .profile = "nonexistent" };
    p = tpp_select_policy(&webkit4, &unknown_profile);
    TPP_CHECK_NEAR(p.gtk3_touchpad_scale, 1.0, 1e-12);
    TPP_CHECK(!p.gtk3_suppress_stop);
    TPP_CHECK(p.terminal);

    tpp_env_config_t custom = { .scale_raw = "0.5", .keep_stop = true };
    p = tpp_select_policy(&webkit4, &custom);
    TPP_CHECK_NEAR(p.gtk3_touchpad_scale, 0.5, 1e-12);
    TPP_CHECK(!p.gtk3_suppress_stop);

    tpp_env_config_t bad_scale = { .scale_raw = "-2.0" };
    p = tpp_select_policy(&webkit4, &bad_scale);
    TPP_CHECK_NEAR(p.gtk3_touchpad_scale, 0.25, 1e-12);
    TPP_CHECK(p.gtk3_suppress_stop);
}

static void test_non_terminal_policy_is_always_noop(void) {
    /* Runtime cache invariant: any non-terminal policy returned by tpp_select_policy()
     * must equal TPP_NOOP_POLICY so CACHED readers never need mutable storage.
     */
    const char *profiles[] = { NULL, "", "off", "gecko", "gtk3", "webkit2gtk-4", "webkitgtk-6", "bad" };
    const char *scales[] = { NULL, "0.5", "2.0", "-1.0" };
    for (int mask = 0; mask < 8; mask++) {
        tpp_loaded_toolkits_t tk = {
            .gecko = (mask & 1) != 0,
            .webkit2gtk_4 = (mask & 2) != 0,
            .webkitgtk_6 = (mask & 4) != 0,
        };
        for (size_t pi = 0; pi < sizeof(profiles) / sizeof(profiles[0]); pi++) {
            for (size_t si = 0; si < sizeof(scales) / sizeof(scales[0]); si++) {
                for (int ks = 0; ks < 2; ks++) {
                    tpp_env_config_t env = {
                        .profile = profiles[pi],
                        .scale_raw = scales[si],
                        .keep_stop = ks != 0,
                    };
                    tpp_active_policy_t p = tpp_select_policy(&tk, &env);
                    if (!p.terminal) {
                        TPP_CHECK_NEAR(p.gtk3_touchpad_scale, 1.0, 1e-12);
                        TPP_CHECK(!p.gtk3_suppress_stop);
                        TPP_CHECK(!p.gtk4_suppress_stop);
                    }
                }
            }
        }
    }
}

int main(void) {
    TPP_RUN_TEST(test_classify_soname);
    TPP_RUN_TEST(test_parse_positive_scale);
    TPP_RUN_TEST(test_policy_selection_and_priority);
    TPP_RUN_TEST(test_env_overrides);
    TPP_RUN_TEST(test_non_terminal_policy_is_always_noop);
    return tpp_test_finish();
}

#else /* Real-soname LD_PRELOAD integration runner */

#include <dlfcn.h>
#include <pthread.h>
#include <stdatomic.h>

#include "test_mocks.h"

typedef int (*gdk3_deltas_fn)(const void *, double *, double *);
typedef int (*gdk3_stop_fn)(const void *);
typedef int (*gdk4_stop_fn)(void *);

static void *must_dlopen(const char *name, int flags) {
    void *h = dlopen(name, flags);
    if (h == NULL) {
        fprintf(stderr, "dlopen(%s) failed: %s\n", name, dlerror());
        exit(2);
    }
    return h;
}

static void *must_dlsym_default(const char *sym) {
    void *p = dlsym(RTLD_DEFAULT, sym);
    if (p == NULL) {
        fprintf(stderr, "dlsym(RTLD_DEFAULT, %s) failed: %s\n", sym, dlerror());
        exit(2);
    }
    return p;
}

static void run_gtk3_checks(double expected_scale,
                            int expected_tp_stop,
                            int dlopen_flags,
                            const char *lazy_load_after_stop) {
    must_dlopen("libgdk-3.so.0", dlopen_flags);

    gdk3_deltas_fn get_deltas = NULL;
    gdk3_stop_fn is_stop = NULL;
    void *p_deltas = must_dlsym_default("gdk_event_get_scroll_deltas");
    void *p_stop = must_dlsym_default("gdk_event_is_scroll_stop_event");
    memcpy(&get_deltas, &p_deltas, sizeof(get_deltas));
    memcpy(&is_stop, &p_stop, sizeof(is_stop));

    MockDevice tp_dev = { .source = 6 };    /* GDK3 GDK_SOURCE_TOUCHPAD */
    MockDevice mouse_dev = { .source = 0 }; /* GDK3 GDK_SOURCE_MOUSE */
    MockEvent tp_ev = { .device = &tp_dev, .dx = 4.0, .dy = -8.0, .is_stop = 1 };
    MockEvent mouse_ev = { .device = &mouse_dev, .dx = 4.0, .dy = -8.0, .is_stop = 1 };

    /* NULL events fail safely without mutating caller outputs. */
    double dx = 777.0, dy = 888.0;
    TPP_CHECK_EQ_I64(get_deltas(NULL, &dx, &dy), 0);
    TPP_CHECK_NEAR(dx, 777.0, 1e-9);
    TPP_CHECK_NEAR(dy, 888.0, 1e-9);
    TPP_CHECK_EQ_I64(is_stop(NULL), 0);

    dx = 0.0;
    dy = 0.0;
    TPP_CHECK_EQ_I64(get_deltas(&tp_ev, &dx, &dy), 1);
    TPP_CHECK_NEAR(dx, 4.0 * expected_scale, 1e-9);
    TPP_CHECK_NEAR(dy, -8.0 * expected_scale, 1e-9);

    /* NULL delta pointers must not crash and must still write the non-NULL output. */
    dy = 999.0;
    TPP_CHECK_EQ_I64(get_deltas(&tp_ev, NULL, &dy), 1);
    TPP_CHECK_NEAR(dy, -8.0 * expected_scale, 1e-9);
    dx = 999.0;
    TPP_CHECK_EQ_I64(get_deltas(&tp_ev, &dx, NULL), 1);
    TPP_CHECK_NEAR(dx, 4.0 * expected_scale, 1e-9);

    /* Mouse events are never altered. */
    dx = 999.0;
    dy = 999.0;
    TPP_CHECK_EQ_I64(get_deltas(&mouse_ev, &dx, &dy), 1);
    TPP_CHECK_NEAR(dx, 4.0, 1e-9);
    TPP_CHECK_NEAR(dy, -8.0, 1e-9);
    TPP_CHECK_EQ_I64(is_stop(&mouse_ev), 1);

    /* Touchpad stop event obeys policy. */
    TPP_CHECK_EQ_I64(is_stop(&tp_ev), expected_tp_stop);

    if (lazy_load_after_stop != NULL) {
        must_dlopen(lazy_load_after_stop, RTLD_LAZY | RTLD_LOCAL);
        /* Next scroll-stop re-probes and latches the lazily loaded WebKit2GTK policy. */
        TPP_CHECK_EQ_I64(is_stop(&tp_ev), 0);
        dx = 999.0;
        dy = 999.0;
        TPP_CHECK_EQ_I64(get_deltas(&tp_ev, &dx, &dy), 1);
        TPP_CHECK_NEAR(dx, 1.0, 1e-9);
        TPP_CHECK_NEAR(dy, -2.0, 1e-9);
    }
}

static void run_gtk4_checks(int expected_tp_stop, int dlopen_flags) {
    must_dlopen("libgtk-4.so.1", dlopen_flags);

    gdk4_stop_fn is_stop = NULL;
    void *p_stop = must_dlsym_default("gdk_scroll_event_is_stop");
    memcpy(&is_stop, &p_stop, sizeof(is_stop));

    MockDevice tp_dev = { .source = 4 };    /* GTK4 GDK_SOURCE_TOUCHPAD */
    MockDevice mouse_dev = { .source = 0 }; /* GTK4 GDK_SOURCE_MOUSE */
    MockEvent tp_ev = { .device = &tp_dev, .dx = 10.0, .dy = -20.0, .is_stop = 1 };
    MockEvent mouse_ev = { .device = &mouse_dev, .dx = 10.0, .dy = -20.0, .is_stop = 1 };

    TPP_CHECK_EQ_I64(is_stop(NULL), 0);
    TPP_CHECK_EQ_I64(is_stop(&tp_ev), expected_tp_stop);
    TPP_CHECK_EQ_I64(is_stop(&mouse_ev), 1);
}

static void scenario_webkit4(void) {
    must_dlopen("libwebkit2gtk-4.1.so.0", RTLD_LAZY | RTLD_GLOBAL);
    run_gtk3_checks(0.25, 0, RTLD_LAZY | RTLD_GLOBAL, NULL);
}

static void scenario_webkit4_local(void) {
    must_dlopen("libwebkit2gtk-4.1.so.0", RTLD_LAZY | RTLD_LOCAL);
    run_gtk3_checks(0.25, 0, RTLD_LAZY | RTLD_LOCAL, NULL);
}

static void scenario_webkit4_keep_stop(void) {
    must_dlopen("libwebkit2gtk-4.1.so.0", RTLD_LAZY | RTLD_GLOBAL);
    run_gtk3_checks(0.5, 1, RTLD_LAZY | RTLD_GLOBAL, NULL);
}

static void scenario_webkit4_off(void) {
    must_dlopen("libwebkit2gtk-4.1.so.0", RTLD_LAZY | RTLD_GLOBAL);
    run_gtk3_checks(1.0, 1, RTLD_LAZY | RTLD_GLOBAL, NULL);
}

static void scenario_gecko(void) {
    must_dlopen("libxul.so", RTLD_LAZY | RTLD_LOCAL);
    must_dlopen("libwebkit2gtk-4.1.so.0", RTLD_LAZY | RTLD_GLOBAL);
    run_gtk3_checks(1.0, 1, RTLD_LAZY | RTLD_GLOBAL, NULL);
}

static void scenario_gecko_profile_override(void) {
    must_dlopen("libxul.so", RTLD_LAZY | RTLD_LOCAL);
    run_gtk3_checks(1.0, 1, RTLD_LAZY | RTLD_GLOBAL, NULL);
}

static void scenario_gtk3_default(void) {
    run_gtk3_checks(1.0, 1, RTLD_LAZY | RTLD_GLOBAL, NULL);
}

static void scenario_gtk3_opt_in(void) {
    run_gtk3_checks(1.0, 0, RTLD_LAZY | RTLD_GLOBAL, NULL);
}

static void scenario_gtk3_lazy_webkit4(void) {
    run_gtk3_checks(1.0, 1, RTLD_LAZY | RTLD_GLOBAL, "libwebkit2gtk-4.1.so.0");
}

typedef struct {
    gdk3_deltas_fn get_deltas;
    gdk3_stop_fn is_stop;
    _Atomic(bool) *stop_flag;
    int failures;
} MtWorkerCtx;

static void *mt_reprobe_worker(void *arg) {
    MtWorkerCtx *ctx = (MtWorkerCtx *)arg;
    MockDevice tp_dev = { .source = 6 };
    MockEvent tp_ev = { .device = &tp_dev, .dx = 4.0, .dy = -8.0, .is_stop = 1 };
    int fails = 0;

    for (int i = 0; i < 2000 || !atomic_load_explicit(ctx->stop_flag, memory_order_acquire); i++) {
        double dx = 999.0;
        double dy = 999.0;
        if (ctx->get_deltas(&tp_ev, &dx, &dy) != 1) {
            fails++;
            continue;
        }
        bool is_unscaled = (fabs(dx - 4.0) < 1e-9) && (fabs(dy - (-8.0)) < 1e-9);
        bool is_webkit = (fabs(dx - 1.0) < 1e-9) && (fabs(dy - (-2.0)) < 1e-9);
        if (!is_unscaled && !is_webkit) {
            fails++;
        }
        if ((i & 31) == 0) {
            int stop_val = ctx->is_stop(&tp_ev);
            if (stop_val != 0 && stop_val != 1) {
                fails++;
            }
        }
    }

    ctx->failures = fails;
    return NULL;
}

static void scenario_env_snapshot_and_mt_reprobe(void) {
    must_dlopen("libgdk-3.so.0", RTLD_LAZY | RTLD_GLOBAL);

    /* Post-startup env mutations must not override the constructor snapshot. */
    TPP_CHECK_EQ_I64(setenv("TPP_GTK_SCROLL_PROFILE", "off", 1), 0);
    TPP_CHECK_EQ_I64(setenv("TPP_GTK_SCROLL_SCALE", "0.5", 1), 0);

    gdk3_deltas_fn get_deltas = NULL;
    gdk3_stop_fn is_stop = NULL;
    void *p_deltas = must_dlsym_default("gdk_event_get_scroll_deltas");
    void *p_stop = must_dlsym_default("gdk_event_is_scroll_stop_event");
    memcpy(&get_deltas, &p_deltas, sizeof(get_deltas));
    memcpy(&is_stop, &p_stop, sizeof(is_stop));

    MockDevice tp_dev = { .source = 6 };
    MockEvent tp_ev = { .device = &tp_dev, .dx = 4.0, .dy = -8.0, .is_stop = 1 };

    /* Prime the CACHED non-terminal state before spawning workers. */
    double dx = 999.0, dy = 999.0;
    TPP_CHECK_EQ_I64(get_deltas(&tp_ev, &dx, &dy), 1);
    TPP_CHECK_NEAR(dx, 4.0, 1e-9);
    TPP_CHECK_NEAR(dy, -8.0, 1e-9);
    TPP_CHECK_EQ_I64(is_stop(&tp_ev), 1);

    enum { N_WORKERS = 4 };
    _Atomic(bool) stop_flag = false;
    pthread_t threads[N_WORKERS];
    MtWorkerCtx ctxs[N_WORKERS];

    for (int i = 0; i < N_WORKERS; i++) {
        ctxs[i].get_deltas = get_deltas;
        ctxs[i].is_stop = is_stop;
        ctxs[i].stop_flag = &stop_flag;
        ctxs[i].failures = 0;
        TPP_REQUIRE(pthread_create(&threads[i], NULL, mt_reprobe_worker, &ctxs[i]) == 0);
    }

    /* Lazily load WebKit2GTK while workers hammer delta and stop hooks concurrently. */
    must_dlopen("libwebkit2gtk-4.1.so.0", RTLD_LAZY | RTLD_LOCAL);
    TPP_CHECK_EQ_I64(is_stop(&tp_ev), 0);
    atomic_store_explicit(&stop_flag, true, memory_order_release);

    int total_worker_failures = 0;
    for (int i = 0; i < N_WORKERS; i++) {
        TPP_CHECK_EQ_I64(pthread_join(threads[i], NULL), 0);
        total_worker_failures += ctxs[i].failures;
    }
    TPP_CHECK_EQ_I64(total_worker_failures, 0);

    /* Once latched, TERMINAL never downgrades and ignores post-startup setenv(). */
    dx = 999.0;
    dy = 999.0;
    TPP_CHECK_EQ_I64(get_deltas(&tp_ev, &dx, &dy), 1);
    TPP_CHECK_NEAR(dx, 1.0, 1e-9);
    TPP_CHECK_NEAR(dy, -2.0, 1e-9);
    TPP_CHECK_EQ_I64(is_stop(&tp_ev), 0);
}

static void scenario_webkit6(void) {
    must_dlopen("libwebkitgtk-6.0.so.4", RTLD_LAZY | RTLD_GLOBAL);
    run_gtk4_checks(0, RTLD_LAZY | RTLD_GLOBAL);
}

static void scenario_webkit6_local(void) {
    must_dlopen("libwebkitgtk-6.0.so.4", RTLD_LAZY | RTLD_LOCAL);
    run_gtk4_checks(0, RTLD_LAZY | RTLD_LOCAL);
}

static void scenario_gtk4_plain(void) {
    run_gtk4_checks(1, RTLD_LAZY | RTLD_GLOBAL);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s <scenario>\n", argv[0]);
        return 2;
    }
    const char *scenario = argv[1];

    if (strcmp(scenario, "webkit4") == 0) {
        TPP_RUN_TEST(scenario_webkit4);
    } else if (strcmp(scenario, "webkit4-local") == 0) {
        TPP_RUN_TEST(scenario_webkit4_local);
    } else if (strcmp(scenario, "webkit4-keep-stop") == 0) {
        TPP_RUN_TEST(scenario_webkit4_keep_stop);
    } else if (strcmp(scenario, "webkit4-off") == 0) {
        TPP_RUN_TEST(scenario_webkit4_off);
    } else if (strcmp(scenario, "gecko") == 0) {
        TPP_RUN_TEST(scenario_gecko);
    } else if (strcmp(scenario, "gecko-profile-override") == 0) {
        TPP_RUN_TEST(scenario_gecko_profile_override);
    } else if (strcmp(scenario, "gtk3-default") == 0) {
        TPP_RUN_TEST(scenario_gtk3_default);
    } else if (strcmp(scenario, "gtk3-opt-in") == 0) {
        TPP_RUN_TEST(scenario_gtk3_opt_in);
    } else if (strcmp(scenario, "gtk3-lazy-webkit4") == 0) {
        TPP_RUN_TEST(scenario_gtk3_lazy_webkit4);
    } else if (strcmp(scenario, "env-snapshot-and-mt-reprobe") == 0) {
        TPP_RUN_TEST(scenario_env_snapshot_and_mt_reprobe);
    } else if (strcmp(scenario, "webkit6") == 0) {
        TPP_RUN_TEST(scenario_webkit6);
    } else if (strcmp(scenario, "webkit6-local") == 0) {
        TPP_RUN_TEST(scenario_webkit6_local);
    } else if (strcmp(scenario, "gtk4-plain") == 0) {
        TPP_RUN_TEST(scenario_gtk4_plain);
    } else {
        fprintf(stderr, "unknown scenario: %s\n", scenario);
        return 2;
    }

    return tpp_test_finish();
}

#endif
