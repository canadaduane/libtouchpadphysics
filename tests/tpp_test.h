#ifndef TPP_TEST_H
#define TPP_TEST_H

#include <inttypes.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#define TPP_MS(x) ((uint64_t)(x) * 1000000ULL)

#ifndef TPP_TEST_NO_CORE
#include "touchpadphysics.h"
#endif

#if !defined(__cplusplus) && !defined(__STDC_NO_ATOMICS__)
#include <stdatomic.h>
static _Atomic(int) tpp_test_fail_counter = 0;
static inline void tpp_test_record_fail(void) {
    atomic_fetch_add_explicit(&tpp_test_fail_counter, 1, memory_order_relaxed);
}
static inline int tpp_test_fail_count(void) {
    return atomic_load_explicit(&tpp_test_fail_counter, memory_order_relaxed);
}
#else
static int tpp_test_fail_counter = 0;
static inline void tpp_test_record_fail(void) {
    tpp_test_fail_counter++;
}
static inline int tpp_test_fail_count(void) {
    return tpp_test_fail_counter;
}
#endif

static int tpp_test_total_runs = 0;

#ifndef TPP_TEST_NO_CORE
static inline tpp_contact_t tpp_make_contact(int32_t id,
                                             tpp_contact_state_t state,
                                             double x_mm,
                                             double y_mm,
                                             double size) {
    tpp_contact_t c = {0};
    c.id = id;
    c.state = (uint32_t)state;
    c.flags = (isfinite(size) && size > 0.0) ? TPP_CONTACT_HAS_SIZE : 0U;
    c.x_mm = x_mm;
    c.y_mm = y_mm;
    c.size = size;
    return c;
}
#endif

#define TPP_CHECK(cond)                                                          \
    do {                                                                         \
        if (!(cond)) {                                                           \
            fprintf(stderr, "%s:%d: FAIL: %s\n", __FILE__, __LINE__, #cond);     \
            tpp_test_record_fail();                                              \
        }                                                                        \
    } while (0)

#define TPP_REQUIRE(cond)                                                        \
    do {                                                                         \
        if (!(cond)) {                                                           \
            fprintf(stderr, "%s:%d: FAIL (fatal): %s\n", __FILE__, __LINE__,     \
                    #cond);                                                      \
            tpp_test_record_fail();                                              \
            return;                                                              \
        }                                                                        \
    } while (0)

#define TPP_CHECK_EQ_I64(actual, expected)                                       \
    do {                                                                         \
        const int64_t tpp_a_ = (int64_t)(actual);                                \
        const int64_t tpp_e_ = (int64_t)(expected);                              \
        if (tpp_a_ != tpp_e_) {                                                  \
            fprintf(stderr, "%s:%d: FAIL: %s == %" PRId64 ", expected %" PRId64  \
                            " (%s)\n",                                           \
                    __FILE__, __LINE__, #actual, tpp_a_, tpp_e_, #expected);     \
            tpp_test_record_fail();                                              \
        }                                                                        \
    } while (0)

#define TPP_CHECK_EQ_U64(actual, expected)                                       \
    do {                                                                         \
        const uint64_t tpp_a_ = (uint64_t)(actual);                              \
        const uint64_t tpp_e_ = (uint64_t)(expected);                            \
        if (tpp_a_ != tpp_e_) {                                                  \
            fprintf(stderr, "%s:%d: FAIL: %s == %" PRIu64 ", expected %" PRIu64  \
                            " (%s)\n",                                           \
                    __FILE__, __LINE__, #actual, tpp_a_, tpp_e_, #expected);     \
            tpp_test_record_fail();                                              \
        }                                                                        \
    } while (0)

#define TPP_CHECK_NEAR(actual, expected, eps)                                    \
    do {                                                                         \
        const double tpp_a_ = (double)(actual);                                  \
        const double tpp_e_ = (double)(expected);                                \
        const double tpp_eps_ = (double)(eps);                                   \
        if (!isfinite(tpp_a_) || !isfinite(tpp_e_) || !isfinite(tpp_eps_) ||     \
            tpp_eps_ < 0.0 || fabs(tpp_a_ - tpp_e_) > tpp_eps_) {                \
            fprintf(stderr, "%s:%d: FAIL: %s == %.9g, expected %.9g +- %.9g\n",  \
                    __FILE__, __LINE__, #actual, tpp_a_, tpp_e_, tpp_eps_);      \
            tpp_test_record_fail();                                              \
        }                                                                        \
    } while (0)

#define TPP_RUN_TEST(fn)                                                         \
    do {                                                                         \
        int tpp_before_ = tpp_test_fail_count();                                 \
        tpp_test_total_runs++;                                                   \
        fn();                                                                    \
        int tpp_delta_ = tpp_test_fail_count() - tpp_before_;                    \
        if (tpp_delta_ == 0) {                                                   \
            printf("[PASS] %s\n", #fn);                                          \
        } else {                                                                 \
            fprintf(stderr, "[FAIL] %s (%d failure(s))\n", #fn, tpp_delta_);     \
        }                                                                        \
    } while (0)

static inline int tpp_test_finish(void) {
    int fails = tpp_test_fail_count();
    if (fails > 0) {
        fprintf(stderr, "[FAIL] %d failure(s) across %d test(s).\n",
                fails, tpp_test_total_runs);
        return 1;
    }
    return 0;
}

#endif /* TPP_TEST_H */
