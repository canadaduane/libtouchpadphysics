/* SPDX-License-Identifier: GPL-2.0 */
#ifndef PIXART_HIRES_RDESC_H
#define PIXART_HIRES_RDESC_H

/* Shared PixArt PIXA3854 (PJP274, 093A:0274) descriptor and register constants.
 * Kept free of libc and kernel headers so both BPF (clang -target bpf) and host
 * C11 code include it directly without crossing the MIT/GPL boundary of core.
 */

#define PIXART_HIRES_BUS_I2C            0x0018U
#define PIXART_HIRES_VID                0x093AU
#define PIXART_HIRES_PID                0x0274U

#define PIXART_HIRES_REPORT_INPUT_MODE  0x06U
#define PIXART_HIRES_INPUT_MODE_PTP     0x03U
#define PIXART_HIRES_REPORT_USER_REG    0x43U
#define PIXART_HIRES_READ_FLAG          0x10U

#define PIXART_HIRES_USER_BANK_NAV      2U
#define PIXART_HIRES_REG_WIDTH_LO       0x00U
#define PIXART_HIRES_REG_WIDTH_HI       0x01U
#define PIXART_HIRES_REG_HEIGHT_LO      0x02U
#define PIXART_HIRES_REG_HEIGHT_HI      0x03U

#define PIXART_HIRES_STOCK_WIDTH        1338U
#define PIXART_HIRES_STOCK_HEIGHT       877U
#define PIXART_HIRES_STOCK_X_MAX        1337U
#define PIXART_HIRES_STOCK_Y_MAX        876U

#define PIXART_HIRES_TARGET_WIDTH       10704U /* 8x stock (96 steps/mm) */
#define PIXART_HIRES_TARGET_HEIGHT      7016U  /* 8x stock (96 steps/mm) */
#define PIXART_HIRES_TARGET_X_MAX       10703U
#define PIXART_HIRES_TARGET_Y_MAX       7015U

/* Exact 687-byte PIXA3854 report descriptor layout:
 * Five finger collections at 69-byte stride, each containing:
 *   X: Physical Max 1114 (46 5a 04) + Logical Max 1337 (27 39 05 00 00) at 132 + 69*i
 *   Y: Physical Max  730 (46 da 02) + Logical Max  876 (27 6c 03 00 00) at 144 + 69*i
 */
#define PIXART_HIRES_RDESC_LEN          687U
#define PIXART_HIRES_FINGER_COUNT       5U
#define PIXART_HIRES_FINGER_STRIDE      69U
#define PIXART_HIRES_X_SIG_OFF0         132U
#define PIXART_HIRES_Y_SIG_OFF0         144U
#define PIXART_HIRES_LOGICAL_VAL_DELTA  4U /* bytes from Physical Max tag to u32 Logical Max value */

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(PIXART_HIRES_STOCK_WIDTH == PIXART_HIRES_STOCK_X_MAX + 1U,
               "stock width must equal stock X max + 1");
_Static_assert(PIXART_HIRES_STOCK_HEIGHT == PIXART_HIRES_STOCK_Y_MAX + 1U,
               "stock height must equal stock Y max + 1");
_Static_assert(PIXART_HIRES_TARGET_WIDTH == PIXART_HIRES_TARGET_X_MAX + 1U,
               "target width must equal target X max + 1");
_Static_assert(PIXART_HIRES_TARGET_HEIGHT == PIXART_HIRES_TARGET_Y_MAX + 1U,
               "target height must equal target Y max + 1");
_Static_assert(PIXART_HIRES_STOCK_WIDTH <= 0xFFFFU && PIXART_HIRES_STOCK_HEIGHT <= 0xFFFFU &&
               PIXART_HIRES_TARGET_WIDTH <= 0xFFFFU && PIXART_HIRES_TARGET_HEIGHT <= 0xFFFFU,
               "User Bank 2 dimensions must fit in 16-bit registers");
_Static_assert(PIXART_HIRES_FINGER_COUNT > 0U, "at least one finger slot is required");
_Static_assert(PIXART_HIRES_LOGICAL_VAL_DELTA == 4U,
               "Logical Max value must immediately follow the 4-byte signature");
_Static_assert(PIXART_HIRES_X_SIG_OFF0 + PIXART_HIRES_LOGICAL_VAL_DELTA + 4U <=
               PIXART_HIRES_Y_SIG_OFF0,
               "X signature and Logical Max must precede Y field");
_Static_assert(PIXART_HIRES_Y_SIG_OFF0 + PIXART_HIRES_LOGICAL_VAL_DELTA + 4U <=
               PIXART_HIRES_X_SIG_OFF0 + PIXART_HIRES_FINGER_STRIDE,
               "Y signature and Logical Max must fit within finger stride");
_Static_assert(PIXART_HIRES_Y_SIG_OFF0 +
               (PIXART_HIRES_FINGER_COUNT - 1U) * PIXART_HIRES_FINGER_STRIDE +
               PIXART_HIRES_LOGICAL_VAL_DELTA + 4U <= PIXART_HIRES_RDESC_LEN,
               "all finger slots must fit inside PIXART_HIRES_RDESC_LEN");
#endif

/* Read the uniform X/Y Logical Maximum across all 5 finger slots of a 687-byte PIXA3854
 * report descriptor. Returns 1 if all 5 slots match the Physical Max signature and share
 * one Logical Max pair, 0 otherwise.
 */
static __inline__ int pixart_hires_rdesc_read_logical_max(const unsigned char *rdesc,
                                                          unsigned int len,
                                                          unsigned int *x_max_out,
                                                          unsigned int *y_max_out) {
    if (!rdesc || len != PIXART_HIRES_RDESC_LEN || !x_max_out || !y_max_out) {
        return 0;
    }

    unsigned int first_x = 0U, first_y = 0U;
    for (unsigned int i = 0U; i < PIXART_HIRES_FINGER_COUNT; i++) {
        unsigned int xo = PIXART_HIRES_X_SIG_OFF0 + i * PIXART_HIRES_FINGER_STRIDE;
        unsigned int yo = PIXART_HIRES_Y_SIG_OFF0 + i * PIXART_HIRES_FINGER_STRIDE;
        if (rdesc[xo + 0U] != 0x46U || rdesc[xo + 1U] != 0x5AU ||
            rdesc[xo + 2U] != 0x04U || rdesc[xo + 3U] != 0x27U ||
            rdesc[yo + 0U] != 0x46U || rdesc[yo + 1U] != 0xDAU ||
            rdesc[yo + 2U] != 0x02U || rdesc[yo + 3U] != 0x27U) {
            return 0;
        }
        unsigned int xv = xo + PIXART_HIRES_LOGICAL_VAL_DELTA;
        unsigned int yv = yo + PIXART_HIRES_LOGICAL_VAL_DELTA;
        unsigned int x = (unsigned int)rdesc[xv + 0U] |
                         ((unsigned int)rdesc[xv + 1U] << 8U) |
                         ((unsigned int)rdesc[xv + 2U] << 16U) |
                         ((unsigned int)rdesc[xv + 3U] << 24U);
        unsigned int y = (unsigned int)rdesc[yv + 0U] |
                         ((unsigned int)rdesc[yv + 1U] << 8U) |
                         ((unsigned int)rdesc[yv + 2U] << 16U) |
                         ((unsigned int)rdesc[yv + 3U] << 24U);
        if (i == 0U) {
            first_x = x;
            first_y = y;
        } else if (x != first_x || y != first_y) {
            return 0;
        }
    }
    *x_max_out = first_x;
    *y_max_out = first_y;
    return 1;
}

static __inline__ int pixart_hires_rdesc_matches_max(const unsigned char *rdesc,
                                                     unsigned int len,
                                                     unsigned int expected_x_max,
                                                     unsigned int expected_y_max) {
    unsigned int x_max = 0U, y_max = 0U;
    return pixart_hires_rdesc_read_logical_max(rdesc, len, &x_max, &y_max) &&
           x_max == expected_x_max && y_max == expected_y_max;
}

static __inline__ int pixart_hires_rdesc_matches_stock(const unsigned char *rdesc,
                                                       unsigned int len) {
    return pixart_hires_rdesc_matches_max(rdesc, len,
                                          PIXART_HIRES_STOCK_X_MAX, PIXART_HIRES_STOCK_Y_MAX);
}

static __inline__ int pixart_hires_rdesc_matches_8x(const unsigned char *rdesc,
                                                    unsigned int len) {
    return pixart_hires_rdesc_matches_max(rdesc, len,
                                          PIXART_HIRES_TARGET_X_MAX, PIXART_HIRES_TARGET_Y_MAX);
}

/* Fail-closed in-place patch: validates all 10 (Physical Max, Logical Max) signatures
 * before modifying any byte. Returns 1 if patched, 0 if rejected untouched.
 */
static __inline__ int pixart_hires_rdesc_patch_8x(unsigned char *rdesc, unsigned int len) {
    if (!pixart_hires_rdesc_matches_stock(rdesc, len)) {
        return 0;
    }

    for (unsigned int i = 0U; i < PIXART_HIRES_FINGER_COUNT; i++) {
        unsigned int xv = PIXART_HIRES_X_SIG_OFF0 + i * PIXART_HIRES_FINGER_STRIDE +
                          PIXART_HIRES_LOGICAL_VAL_DELTA;
        unsigned int yv = PIXART_HIRES_Y_SIG_OFF0 + i * PIXART_HIRES_FINGER_STRIDE +
                          PIXART_HIRES_LOGICAL_VAL_DELTA;

        rdesc[xv + 0U] = (unsigned char)(PIXART_HIRES_TARGET_X_MAX & 0xFFU);
        rdesc[xv + 1U] = (unsigned char)((PIXART_HIRES_TARGET_X_MAX >> 8U) & 0xFFU);
        rdesc[xv + 2U] = (unsigned char)((PIXART_HIRES_TARGET_X_MAX >> 16U) & 0xFFU);
        rdesc[xv + 3U] = (unsigned char)((PIXART_HIRES_TARGET_X_MAX >> 24U) & 0xFFU);

        rdesc[yv + 0U] = (unsigned char)(PIXART_HIRES_TARGET_Y_MAX & 0xFFU);
        rdesc[yv + 1U] = (unsigned char)((PIXART_HIRES_TARGET_Y_MAX >> 8U) & 0xFFU);
        rdesc[yv + 2U] = (unsigned char)((PIXART_HIRES_TARGET_Y_MAX >> 16U) & 0xFFU);
        rdesc[yv + 3U] = (unsigned char)((PIXART_HIRES_TARGET_Y_MAX >> 24U) & 0xFFU);
    }
    return 1;
}

#endif /* PIXART_HIRES_RDESC_H */
