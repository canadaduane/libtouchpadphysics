// SPDX-License-Identifier: GPL-2.0
/* Kernel HID-BPF struct_ops program unlocking native 96 steps/mm (8x) on PixArt PIXA3854 (093A:0274).
 *
 * Requires Linux >= 6.12 with CONFIG_HID_BPF=y and BTF.
 *
 * 1. hid_rdesc_fixup validates the 687-byte PIXA3854 report descriptor signature and
 *    scales all five finger X/Y Logical Maximum items in place (1337 -> 10703, 876 -> 7015).
 * 2. hid_hw_request intercepts kernel-originated (source == 0) Feature Report 0x06
 *    (mt_set_input_mode -> PTP mode 0x03) on probe, reconnect, and s2idle resume,
 *    forwards Report 0x06 first, then writes User Bank 2 WIDTH=10704 and HEIGHT=7016
 *    with read-back verification.
 */

#include "pixart_hires_rdesc.h"

typedef unsigned char __u8;
typedef unsigned short __u16;
typedef unsigned int __u32;
typedef unsigned long long __u64;
typedef int __s32;
typedef unsigned long size_t;

#define SEC(name) __attribute__((section(name), used))
#define __ksym __attribute__((section(".ksyms")))
#define __always_inline inline __attribute__((always_inline))

enum hid_report_type {
    HID_INPUT_REPORT = 0,
    HID_OUTPUT_REPORT = 1,
    HID_FEATURE_REPORT = 2,
};

enum hid_class_request {
    HID_REQ_GET_REPORT = 0x01,
    HID_REQ_SET_REPORT = 0x09,
};

struct hid_device;

struct hid_bpf_ctx {
    struct hid_device *hid;
    __u32 allocated_size;
    union {
        __s32 retval;
        __s32 size;
    };
};

struct hid_bpf_ops {
    int hid_id;
    __u32 flags;
    int (*hid_device_event)(struct hid_bpf_ctx *ctx, enum hid_report_type report_type, __u64 source);
    int (*hid_rdesc_fixup)(struct hid_bpf_ctx *ctx);
    int (*hid_hw_request)(struct hid_bpf_ctx *ctx, unsigned char reportnum,
                          enum hid_report_type rtype, enum hid_class_request reqtype,
                          __u64 source);
    int (*hid_hw_output_report)(struct hid_bpf_ctx *ctx, __u64 source);
} __attribute__((preserve_access_index));

extern __u8 *hid_bpf_get_data(struct hid_bpf_ctx *ctx, unsigned int offset,
                              const size_t rdwr_buf_size) __ksym;
extern int hid_bpf_hw_request(struct hid_bpf_ctx *ctx, __u8 *buf, size_t buf__sz,
                              enum hid_report_type rtype, enum hid_class_request reqtype) __ksym;

struct pixart_hires_bpf_state {
    __u32 rdesc_patched;
    __u32 rdesc_fixup_calls;
    __u32 last_rdesc_size;
    __u32 rep06_calls;
    __u32 ram_writes;
    __u32 last_width;
    __u32 last_height;
    __s32 last_hw_err;
};

struct pixart_hires_bpf_state state = { 0 };

static __always_inline int read_user_reg(struct hid_bpf_ctx *ctx, __u8 bank, __u8 addr,
                                         __u8 *val_out) {
    __u8 buf[4];
    int ret;

    buf[0] = PIXART_HIRES_REPORT_USER_REG;
    buf[1] = addr;
    buf[2] = (__u8)(bank | PIXART_HIRES_READ_FLAG);
    buf[3] = 0x00;

    ret = hid_bpf_hw_request(ctx, buf, sizeof(buf), HID_FEATURE_REPORT, HID_REQ_SET_REPORT);
    if (ret < 0)
        return ret;

    buf[0] = PIXART_HIRES_REPORT_USER_REG;
    buf[1] = 0x00;
    buf[2] = 0x00;
    buf[3] = 0x00;

    ret = hid_bpf_hw_request(ctx, buf, sizeof(buf), HID_FEATURE_REPORT, HID_REQ_GET_REPORT);
    if (ret < (int)sizeof(buf))
        return (ret < 0) ? ret : -5;

    *val_out = buf[3];
    return 0;
}

static __always_inline int write_user_reg(struct hid_bpf_ctx *ctx, __u8 bank, __u8 addr,
                                          __u8 val) {
    __u8 buf[4];
    int ret;

    buf[0] = PIXART_HIRES_REPORT_USER_REG;
    buf[1] = addr;
    buf[2] = bank;
    buf[3] = val;

    ret = hid_bpf_hw_request(ctx, buf, sizeof(buf), HID_FEATURE_REPORT, HID_REQ_SET_REPORT);
    return (ret < 0) ? ret : 0;
}

static __always_inline int read_nav_dims(struct hid_bpf_ctx *ctx, __u32 *w_out, __u32 *h_out) {
    __u8 w_lo = 0, w_hi = 0, h_lo = 0, h_hi = 0;
    int ret;

    ret = read_user_reg(ctx, PIXART_HIRES_USER_BANK_NAV, PIXART_HIRES_REG_WIDTH_LO, &w_lo);
    if (ret < 0)
        return ret;
    ret = read_user_reg(ctx, PIXART_HIRES_USER_BANK_NAV, PIXART_HIRES_REG_WIDTH_HI, &w_hi);
    if (ret < 0)
        return ret;
    ret = read_user_reg(ctx, PIXART_HIRES_USER_BANK_NAV, PIXART_HIRES_REG_HEIGHT_LO, &h_lo);
    if (ret < 0)
        return ret;
    ret = read_user_reg(ctx, PIXART_HIRES_USER_BANK_NAV, PIXART_HIRES_REG_HEIGHT_HI, &h_hi);
    if (ret < 0)
        return ret;

    *w_out = ((__u32)w_hi << 8U) | (__u32)w_lo;
    *h_out = ((__u32)h_hi << 8U) | (__u32)h_lo;
    return 0;
}

static __always_inline int write_nav_dims(struct hid_bpf_ctx *ctx, __u32 width, __u32 height) {
    int ret;

    /* Write low byte first; high byte latches the 16-bit dimension in PixArt RAM. */
    ret = write_user_reg(ctx, PIXART_HIRES_USER_BANK_NAV, PIXART_HIRES_REG_WIDTH_LO,
                         (__u8)(width & 0xFFU));
    if (ret < 0)
        return ret;
    ret = write_user_reg(ctx, PIXART_HIRES_USER_BANK_NAV, PIXART_HIRES_REG_WIDTH_HI,
                         (__u8)((width >> 8U) & 0xFFU));
    if (ret < 0)
        return ret;
    ret = write_user_reg(ctx, PIXART_HIRES_USER_BANK_NAV, PIXART_HIRES_REG_HEIGHT_LO,
                         (__u8)(height & 0xFFU));
    if (ret < 0)
        return ret;
    return write_user_reg(ctx, PIXART_HIRES_USER_BANK_NAV, PIXART_HIRES_REG_HEIGHT_HI,
                          (__u8)((height >> 8U) & 0xFFU));
}

SEC("struct_ops.s/hid_rdesc_fixup")
int pixart_hires_rdesc_fixup(unsigned long long *ctx) {
    struct hid_bpf_ctx *hctx = (struct hid_bpf_ctx *)ctx[0];
    __u32 rdesc_size = (__u32)hctx->size;

    state.rdesc_fixup_calls++;
    state.last_rdesc_size = rdesc_size;
    state.rdesc_patched = 0;

    if (rdesc_size != PIXART_HIRES_RDESC_LEN)
        return 0;

    __u8 *data = hid_bpf_get_data(hctx, 0, PIXART_HIRES_RDESC_LEN);
    if (!data)
        return 0;

    /* Patch stock 1x descriptors in place; on warm reboot the PixArt firmware can already
     * generate an 8x descriptor from RAM, in which case we keep hid_hw_request armed.
     */
    if (pixart_hires_rdesc_patch_8x(data, PIXART_HIRES_RDESC_LEN) ||
        pixart_hires_rdesc_matches_8x(data, PIXART_HIRES_RDESC_LEN))
        state.rdesc_patched = 1;

    return 0;
}

SEC("struct_ops.s/hid_hw_request")
int pixart_hires_hw_request(unsigned long long *ctx) {
    struct hid_bpf_ctx *hctx = (struct hid_bpf_ctx *)ctx[0];
    unsigned char reportnum = (unsigned char)ctx[1];
    enum hid_report_type rtype = (enum hid_report_type)ctx[2];
    enum hid_class_request reqtype = (enum hid_class_request)ctx[3];
    __u64 source = (__u64)ctx[4];

    if (!state.rdesc_patched)
        return 0;
    if (source != 0 || reportnum != PIXART_HIRES_REPORT_INPUT_MODE ||
        rtype != HID_FEATURE_REPORT || reqtype != HID_REQ_SET_REPORT || hctx->size < 2)
        return 0;

    __u8 *data = hid_bpf_get_data(hctx, 0, 2);
    if (!data || data[0] != PIXART_HIRES_REPORT_INPUT_MODE ||
        data[1] != PIXART_HIRES_INPUT_MODE_PTP)
        return 0;

    state.rep06_calls++;

    /* Forward Report 0x06 first (from_bpf=true skips re-entry) before writing RAM. */
    __u8 rep06[2] = { data[0], data[1] };
    int rep_ret = hid_bpf_hw_request(hctx, rep06, sizeof(rep06),
                                     HID_FEATURE_REPORT, HID_REQ_SET_REPORT);
    if (rep_ret < 0) {
        state.last_hw_err = rep_ret;
        return rep_ret;
    }

    __u32 width = 0, height = 0;
    int hw_err = 0;
    for (int attempt = 0; attempt < 2; attempt++) {
        hw_err = read_nav_dims(hctx, &width, &height);
        if (hw_err == 0 && width == PIXART_HIRES_TARGET_WIDTH &&
            height == PIXART_HIRES_TARGET_HEIGHT)
            break;

        hw_err = write_nav_dims(hctx, PIXART_HIRES_TARGET_WIDTH, PIXART_HIRES_TARGET_HEIGHT);
        if (hw_err < 0)
            continue;
        state.ram_writes++;

        hw_err = read_nav_dims(hctx, &width, &height);
        if (hw_err == 0 && width == PIXART_HIRES_TARGET_WIDTH &&
            height == PIXART_HIRES_TARGET_HEIGHT)
            break;
        if (hw_err == 0)
            hw_err = -5; /* -EIO on read-back mismatch */
    }

    state.last_width = width;
    state.last_height = height;
    state.last_hw_err = hw_err;

    /* Returning rep_ret (>0) marks Report 0x06 handled so hid-core does not resend it. */
    return rep_ret;
}

SEC(".struct_ops.link")
struct hid_bpf_ops pixart_pixa3854_hires_ops = {
    .hid_rdesc_fixup = (void *)pixart_hires_rdesc_fixup,
    .hid_hw_request = (void *)pixart_hires_hw_request,
};

char _license[] SEC("license") = "GPL";
