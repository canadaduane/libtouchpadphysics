// SPDX-License-Identifier: GPL-2.0
/* Host unit tests for PIXA3854 96 steps/mm HID-BPF descriptor patcher, ELF hid_id patcher,
 * sysfs/pin name parsers, and sync-state classifier (built with ASan + UBSan).
 */
#define TPP_PIXART_HIRES_NO_MAIN
#include "tpp_pixart_hires.c"

static int g_failures = 0;

#define CHECK(expr)                                                                           \
    do {                                                                                      \
        if (!(expr)) {                                                                        \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr);                   \
            g_failures++;                                                                     \
        }                                                                                     \
    } while (0)

/* Exact 687-byte PIXA3854 (093A:0274) report descriptor fixture captured from hardware. */
static const uint8_t PIXA3854_STOCK_RDESC[PIXART_HIRES_RDESC_LEN] = {
    0x05, 0x01, 0x09, 0x02, 0xa1, 0x01, 0x85, 0x02, 0x05, 0x01, 0x09, 0x01, 0xa1, 0x00, 0x05, 0x09,
    0x19, 0x01, 0x29, 0x02, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x02, 0x81, 0x02, 0x05, 0x0d,
    0x09, 0x32, 0x75, 0x01, 0x95, 0x01, 0x81, 0x02, 0x75, 0x05, 0x95, 0x01, 0x81, 0x03, 0x05, 0x01,
    0x75, 0x10, 0x95, 0x01, 0x35, 0x00, 0x45, 0x00, 0x16, 0x00, 0x80, 0x26, 0xff, 0x7f, 0x09, 0x30,
    0x81, 0x26, 0x16, 0x00, 0x80, 0x26, 0xff, 0x7f, 0x09, 0x31, 0x81, 0x26, 0xc0, 0xc0, 0x05, 0x0d,
    0x09, 0x05, 0xa1, 0x01, 0x85, 0x01, 0x05, 0x0d, 0x09, 0x22, 0xa1, 0x02, 0x09, 0x47, 0x09, 0x42,
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x02, 0x81, 0x02, 0x95, 0x06, 0x81, 0x03, 0x09, 0x51,
    0x25, 0x0f, 0x75, 0x08, 0x95, 0x01, 0x81, 0x02, 0x05, 0x01, 0x09, 0x30, 0x75, 0x10, 0x55, 0x0e,
    0x65, 0x11, 0x35, 0x00, 0x46, 0x5a, 0x04, 0x27, 0x39, 0x05, 0x00, 0x00, 0x81, 0x02, 0x09, 0x31,
    0x46, 0xda, 0x02, 0x27, 0x6c, 0x03, 0x00, 0x00, 0x81, 0x02, 0xc0, 0x05, 0x0d, 0x09, 0x22, 0xa1,
    0x02, 0x09, 0x47, 0x09, 0x42, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x02, 0x81, 0x02, 0x95,
    0x06, 0x81, 0x03, 0x09, 0x51, 0x25, 0x0f, 0x75, 0x08, 0x95, 0x01, 0x81, 0x02, 0x05, 0x01, 0x09,
    0x30, 0x75, 0x10, 0x55, 0x0e, 0x65, 0x11, 0x35, 0x00, 0x46, 0x5a, 0x04, 0x27, 0x39, 0x05, 0x00,
    0x00, 0x81, 0x02, 0x09, 0x31, 0x46, 0xda, 0x02, 0x27, 0x6c, 0x03, 0x00, 0x00, 0x81, 0x02, 0xc0,
    0x05, 0x0d, 0x09, 0x22, 0xa1, 0x02, 0x09, 0x47, 0x09, 0x42, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01,
    0x95, 0x02, 0x81, 0x02, 0x95, 0x06, 0x81, 0x03, 0x09, 0x51, 0x25, 0x0f, 0x75, 0x08, 0x95, 0x01,
    0x81, 0x02, 0x05, 0x01, 0x09, 0x30, 0x75, 0x10, 0x55, 0x0e, 0x65, 0x11, 0x35, 0x00, 0x46, 0x5a,
    0x04, 0x27, 0x39, 0x05, 0x00, 0x00, 0x81, 0x02, 0x09, 0x31, 0x46, 0xda, 0x02, 0x27, 0x6c, 0x03,
    0x00, 0x00, 0x81, 0x02, 0xc0, 0x05, 0x0d, 0x09, 0x22, 0xa1, 0x02, 0x09, 0x47, 0x09, 0x42, 0x15,
    0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x02, 0x81, 0x02, 0x95, 0x06, 0x81, 0x03, 0x09, 0x51, 0x25,
    0x0f, 0x75, 0x08, 0x95, 0x01, 0x81, 0x02, 0x05, 0x01, 0x09, 0x30, 0x75, 0x10, 0x55, 0x0e, 0x65,
    0x11, 0x35, 0x00, 0x46, 0x5a, 0x04, 0x27, 0x39, 0x05, 0x00, 0x00, 0x81, 0x02, 0x09, 0x31, 0x46,
    0xda, 0x02, 0x27, 0x6c, 0x03, 0x00, 0x00, 0x81, 0x02, 0xc0, 0x05, 0x0d, 0x09, 0x22, 0xa1, 0x02,
    0x09, 0x47, 0x09, 0x42, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x02, 0x81, 0x02, 0x95, 0x06,
    0x81, 0x03, 0x09, 0x51, 0x25, 0x0f, 0x75, 0x08, 0x95, 0x01, 0x81, 0x02, 0x05, 0x01, 0x09, 0x30,
    0x75, 0x10, 0x55, 0x0e, 0x65, 0x11, 0x35, 0x00, 0x46, 0x5a, 0x04, 0x27, 0x39, 0x05, 0x00, 0x00,
    0x81, 0x02, 0x09, 0x31, 0x46, 0xda, 0x02, 0x27, 0x6c, 0x03, 0x00, 0x00, 0x81, 0x02, 0xc0, 0x05,
    0x0d, 0x09, 0x54, 0x15, 0x00, 0x25, 0x05, 0x75, 0x08, 0x95, 0x01, 0x81, 0x02, 0x05, 0x09, 0x09,
    0x01, 0x09, 0x02, 0x09, 0x03, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x03, 0x81, 0x02, 0x95,
    0x05, 0x81, 0x03, 0x05, 0x0d, 0x09, 0x56, 0x55, 0x0c, 0x66, 0x01, 0x10, 0x35, 0x00, 0x47, 0xff,
    0xff, 0x00, 0x00, 0x15, 0x00, 0x27, 0xff, 0xff, 0x00, 0x00, 0x75, 0x10, 0x95, 0x01, 0x81, 0x02,
    0x05, 0x0d, 0x09, 0x55, 0x15, 0x00, 0x25, 0x05, 0x75, 0x08, 0x95, 0x01, 0x85, 0x03, 0xb1, 0x02,
    0x05, 0x0d, 0x09, 0x59, 0x15, 0x00, 0x25, 0x0f, 0x75, 0x08, 0x95, 0x01, 0x85, 0x04, 0xb1, 0x02,
    0x06, 0x00, 0xff, 0x85, 0x05, 0x75, 0x08, 0x15, 0x00, 0x09, 0xc6, 0x25, 0x08, 0x95, 0x01, 0xb1,
    0x02, 0x09, 0xc7, 0x26, 0xff, 0x00, 0x95, 0x20, 0xb1, 0x02, 0xc0, 0x05, 0x0d, 0x09, 0x0e, 0xa1,
    0x01, 0x05, 0x0d, 0x09, 0x22, 0xa1, 0x02, 0x09, 0x52, 0x15, 0x00, 0x25, 0x0a, 0x75, 0x08, 0x95,
    0x01, 0x85, 0x06, 0xb1, 0x02, 0xc0, 0x05, 0x0d, 0x09, 0x22, 0xa1, 0x00, 0x09, 0x57, 0x09, 0x58,
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x02, 0x85, 0x07, 0xb1, 0x02, 0x95, 0x06, 0xb1, 0x03,
    0xc0, 0x05, 0x0d, 0x09, 0x60, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x01, 0x85, 0x08, 0xb1,
    0x02, 0x95, 0x07, 0xb1, 0x03, 0xc0, 0x06, 0x00, 0xff, 0x09, 0x01, 0xa1, 0x01, 0x85, 0x42, 0x09,
    0x06, 0x15, 0x00, 0x26, 0xff, 0x00, 0x75, 0x08, 0x95, 0x03, 0xb1, 0x02, 0x06, 0x00, 0xff, 0x09,
    0x05, 0x15, 0x00, 0x26, 0xff, 0x00, 0x75, 0x08, 0x96, 0x00, 0x01, 0x85, 0x41, 0xb1, 0x02, 0x85,
    0x43, 0x09, 0x06, 0x15, 0x00, 0x26, 0xff, 0x00, 0x75, 0x08, 0x95, 0x03, 0xb1, 0x02, 0xc0,
};

static void test_rdesc_patch_and_fail_closed(void) {
    uint8_t buf[PIXART_HIRES_RDESC_LEN];
    memcpy(buf, PIXA3854_STOCK_RDESC, sizeof(buf));

    CHECK(pixart_hires_rdesc_matches_stock(buf, sizeof(buf)) == 1);
    CHECK(pixart_hires_rdesc_matches_8x(buf, sizeof(buf)) == 0);
    unsigned int rx = 0U, ry = 0U;
    CHECK(pixart_hires_rdesc_read_logical_max(buf, sizeof(buf), &rx, &ry) == 1);
    CHECK(rx == PIXART_HIRES_STOCK_X_MAX && ry == PIXART_HIRES_STOCK_Y_MAX);
    CHECK(pixart_hires_rdesc_patch_8x(buf, sizeof(buf)) == 1);
    CHECK(pixart_hires_rdesc_matches_8x(buf, sizeof(buf)) == 1);
    CHECK(pixart_hires_rdesc_read_logical_max(buf, sizeof(buf), &rx, &ry) == 1);
    CHECK(rx == PIXART_HIRES_TARGET_X_MAX && ry == PIXART_HIRES_TARGET_Y_MAX);

    /* Verify all 10 Logical Max values were patched and every other byte is untouched. */
    size_t changed_bytes = 0U;
    for (size_t idx = 0U; idx < sizeof(buf); idx++) {
        if (buf[idx] != PIXA3854_STOCK_RDESC[idx]) changed_bytes++;
    }
    /* High 2 bytes of each 32-bit Logical Max remain 0x00, so 2 bytes * 10 slots = 20 bytes differ. */
    CHECK(changed_bytes == 20U);

    for (unsigned int i = 0U; i < PIXART_HIRES_FINGER_COUNT; i++) {
        unsigned int xv = PIXART_HIRES_X_SIG_OFF0 + i * PIXART_HIRES_FINGER_STRIDE +
                          PIXART_HIRES_LOGICAL_VAL_DELTA;
        unsigned int yv = PIXART_HIRES_Y_SIG_OFF0 + i * PIXART_HIRES_FINGER_STRIDE +
                          PIXART_HIRES_LOGICAL_VAL_DELTA;
        CHECK(read_u32_le(buf + xv) == PIXART_HIRES_TARGET_X_MAX);
        CHECK(read_u32_le(buf + yv) == PIXART_HIRES_TARGET_Y_MAX);
    }

    /* Already-patched 8x descriptor must be rejected untouched. */
    uint8_t already_8x[PIXART_HIRES_RDESC_LEN];
    memcpy(already_8x, buf, sizeof(buf));
    CHECK(pixart_hires_rdesc_patch_8x(buf, sizeof(buf)) == 0);
    CHECK(memcmp(buf, already_8x, sizeof(buf)) == 0);

    /* Wrong lengths fail closed without mutation. */
    memcpy(buf, PIXA3854_STOCK_RDESC, sizeof(buf));
    CHECK(pixart_hires_rdesc_patch_8x(buf, PIXART_HIRES_RDESC_LEN - 1U) == 0);
    CHECK(pixart_hires_rdesc_patch_8x(buf, PIXART_HIRES_RDESC_LEN + 1U) == 0);
    CHECK(memcmp(buf, PIXA3854_STOCK_RDESC, sizeof(buf)) == 0);

    /* Corrupted slot-5 Physical Max or Logical Max rejects all 5 slots atomically. */
    unsigned int last_x_phys = PIXART_HIRES_X_SIG_OFF0 + 4U * PIXART_HIRES_FINGER_STRIDE;
    buf[last_x_phys + 1U] ^= 0x01U;
    uint8_t mutated_copy[PIXART_HIRES_RDESC_LEN];
    memcpy(mutated_copy, buf, sizeof(buf));
    CHECK(pixart_hires_rdesc_patch_8x(buf, sizeof(buf)) == 0);
    CHECK(memcmp(buf, mutated_copy, sizeof(buf)) == 0);

    memcpy(buf, PIXA3854_STOCK_RDESC, sizeof(buf));
    unsigned int last_y_val = PIXART_HIRES_Y_SIG_OFF0 + 4U * PIXART_HIRES_FINGER_STRIDE +
                              PIXART_HIRES_LOGICAL_VAL_DELTA;
    buf[last_y_val] ^= 0x01U;
    memcpy(mutated_copy, buf, sizeof(buf));
    CHECK(pixart_hires_rdesc_read_logical_max(NULL, PIXART_HIRES_RDESC_LEN, &rx, &ry) == 0);
    CHECK(pixart_hires_rdesc_patch_8x(NULL, PIXART_HIRES_RDESC_LEN) == 0);
    CHECK(pixart_hires_rdesc_read_logical_max(buf, sizeof(buf), &rx, &ry) == 0);
    CHECK(pixart_hires_rdesc_patch_8x(buf, sizeof(buf)) == 0);
    CHECK(memcmp(buf, mutated_copy, sizeof(buf)) == 0);
}

static void test_elf_hid_id_patch_on_compiled_bpf_object(const char *bpf_obj_path) {
    FILE *f = fopen(bpf_obj_path, "rb");
    CHECK(f != NULL);
    if (!f) return;

    CHECK(fseek(f, 0, SEEK_END) == 0);
    long sz_l = ftell(f);
    CHECK(sz_l > 64);
    if (sz_l <= 64) {
        fclose(f);
        return;
    }
    rewind(f);

    size_t sz = (size_t)sz_l;
    uint8_t *orig = (uint8_t *)malloc(sz);
    uint8_t *patched = (uint8_t *)malloc(sz);
    CHECK(orig != NULL && patched != NULL);
    if (!orig || !patched) {
        free(orig);
        free(patched);
        fclose(f);
        return;
    }

    CHECK(fread(orig, 1U, sz, f) == sz);
    fclose(f);
    memcpy(patched, orig, sz);

    CHECK(pixart_hires_elf_patch_hid_id(patched, sz, 0x0042) == true);

    /* Exactly the single hid_id byte (0x00 -> 0x42) changed in .struct_ops.link. */
    size_t diffs = 0U;
    size_t diff_off = 0U;
    for (size_t i = 0U; i < sz; i++) {
        if (patched[i] != orig[i]) {
            diffs++;
            diff_off = i;
        }
    }
    CHECK(diffs == 1U);
    CHECK(diff_off + 4U <= sz);
    if (diff_off + 4U <= sz) {
        CHECK(read_u32_le(patched + diff_off) == 0x0042U);
    }

    /* Invalid hid_id, truncated buffers, bad magic, and out-of-bounds shoff must fail safely. */
    CHECK(pixart_hires_elf_patch_hid_id(patched, sz, 0) == false);
    CHECK(pixart_hires_elf_patch_hid_id(patched, sz, -1) == false);
    CHECK(pixart_hires_elf_patch_hid_id(patched, 32U, 2) == false);

    uint8_t bad_magic[64];
    memcpy(bad_magic, orig, sizeof(bad_magic));
    bad_magic[0] = 0x00U;
    CHECK(pixart_hires_elf_patch_hid_id(bad_magic, sizeof(bad_magic), 2) == false);

    uint8_t bad_machine[128];
    memcpy(bad_machine, orig, sizeof(bad_machine));
    /* Overwrite e_machine (offset 18) from EM_BPF (247) to EM_X86_64 (62). */
    bad_machine[18] = 62U;
    bad_machine[19] = 0U;
    CHECK(pixart_hires_elf_patch_hid_id(bad_machine, sizeof(bad_machine), 2) == false);

    uint8_t oob_shoff[128];
    memcpy(oob_shoff, orig, sizeof(oob_shoff));
    write_i32_le(oob_shoff + 40U, 999999);
    CHECK(pixart_hires_elf_patch_hid_id(oob_shoff, sizeof(oob_shoff), 2) == false);

    free(orig);
    free(patched);
}

static void test_hid_devname_and_pin_name_parsing(void) {
    uint32_t id = 0U;
    CHECK(pixart_hires_parse_hid_devname("0018:093A:0274.0002", &id) && id == 2U);
    CHECK(pixart_hires_parse_hid_devname("0018:093a:0274.000f", &id) && id == 15U);

    const char *bad_devs[] = {
        "",
        "0003:093A:0274.0002", /* USB instead of I2C */
        "0018:093B:0274.0002", /* wrong VID */
        "0018:093A:0275.0002", /* wrong PID */
        "0018:093A:0274.0000", /* zero hid_id */
        "0018:093A:0274.0002x",
        "0018:093A:0274-0002",
        "0018:093A:0274.002",
    };
    for (size_t i = 0U; i < sizeof(bad_devs) / sizeof(bad_devs[0]); i++) {
        CHECK(!pixart_hires_parse_hid_devname(bad_devs[i], &id));
    }

    CHECK(pixart_hires_pin_name_matches("tpp_pixart_pixa3854_hires_0002", &id) && id == 2U);
    CHECK(pixart_hires_pin_name_matches("tpp_pixart_pixa3854_hires_001a", &id) && id == 0x1AU);

    const char *bad_pins[] = {
        "tpp_pixart_pixa3854_hires_",
        "tpp_pixart_pixa3854_hires_0000",
        "tpp_pixart_pixa3854_hires_0002_extra",
        "other_hid_bpf_0002",
    };
    for (size_t i = 0U; i < sizeof(bad_pins) / sizeof(bad_pins[0]); i++) {
        CHECK(!pixart_hires_pin_name_matches(bad_pins[i], &id));
    }
}

static void test_status_classification_matrix(void) {
    /* Synced 8x (with pin, non-root without pin visibility, and warm reboot without pin). */
    pixart_hires_snapshot_t s = {
        .has_pin_info = true, .pin_present = true,
        .has_evdev = true, .evdev_x_max = 10703U, .evdev_y_max = 7015U,
        .has_ram = true, .ram_width = 10704U, .ram_height = 7016U,
    };
    CHECK(pixart_hires_classify_status(&s) == PIXART_HIRES_SYNC_8X);
    s.has_pin_info = false;
    s.pin_present = false;
    CHECK(pixart_hires_classify_status(&s) == PIXART_HIRES_SYNC_8X);
    s.has_pin_info = true;
    s.pin_present = false;
    CHECK(pixart_hires_classify_status(&s) == PIXART_HIRES_SYNC_8X);

    /* Synced stock 1x. */
    s = (pixart_hires_snapshot_t){
        .has_pin_info = true, .pin_present = false,
        .has_evdev = true, .evdev_x_max = 1337U, .evdev_y_max = 876U,
        .has_ram = true, .ram_width = 1338U, .ram_height = 877U,
    };
    CHECK(pixart_hires_classify_status(&s) == PIXART_HIRES_SYNC_1X);

    /* Split-brain: 8x evdev + 1x RAM (e.g., reset after resume). */
    s = (pixart_hires_snapshot_t){
        .has_pin_info = true, .pin_present = true,
        .has_evdev = true, .evdev_x_max = 10703U, .evdev_y_max = 7015U,
        .has_ram = true, .ram_width = 1338U, .ram_height = 877U,
    };
    CHECK(pixart_hires_classify_status(&s) == PIXART_HIRES_MISMATCH);

    /* Split-brain: 1x evdev + 8x RAM (e.g., unpinned without RAM restore). */
    s = (pixart_hires_snapshot_t){
        .has_pin_info = true, .pin_present = false,
        .has_evdev = true, .evdev_x_max = 1337U, .evdev_y_max = 876U,
        .has_ram = true, .ram_width = 10704U, .ram_height = 7016U,
    };
    CHECK(pixart_hires_classify_status(&s) == PIXART_HIRES_MISMATCH);

    /* Stale pin present while evdev and RAM are 1x. */
    s = (pixart_hires_snapshot_t){
        .has_pin_info = true, .pin_present = true,
        .has_evdev = true, .evdev_x_max = 1337U, .evdev_y_max = 876U,
        .has_ram = true, .ram_width = 1338U, .ram_height = 877U,
    };
    CHECK(pixart_hires_classify_status(&s) == PIXART_HIRES_MISMATCH);

    /* Stale pin present while evdev is 1x and RAM is unreadable. */
    s = (pixart_hires_snapshot_t){
        .has_pin_info = true, .pin_present = true,
        .has_evdev = true, .evdev_x_max = 1337U, .evdev_y_max = 876U,
        .has_ram = false,
    };
    CHECK(pixart_hires_classify_status(&s) == PIXART_HIRES_MISMATCH);

    /* Partial non-root visibility: RAM readable via uaccess, evdev/pin unreadable. */
    s = (pixart_hires_snapshot_t){
        .has_pin_info = false,
        .has_evdev = false,
        .has_ram = true, .ram_width = 10704U, .ram_height = 7016U,
    };
    CHECK(pixart_hires_classify_status(&s) == PIXART_HIRES_INCOMPLETE);
}

static void test_cli_parsing(void) {
    pixart_hires_cli_t cli;
    const char *err_msg = NULL;
    const char *err_tok = NULL;

    /* Valid attach with all options. */
    static const char *const argv_attach[] = {
        "tpp-pixart-hires", "attach", "--obj", "/tmp/x.bpf.o",
        "--hid-dev", "0018:093A:0274.0002", "--force", "-v",
    };
    CHECK(pixart_hires_parse_cli(8, argv_attach, &cli, &err_msg, &err_tok));
    CHECK(cli.cmd == PIXART_HIRES_CMD_ATTACH);
    CHECK(strcmp(cli.obj_path, "/tmp/x.bpf.o") == 0);
    CHECK(strcmp(cli.hid_dev_arg, "0018:093A:0274.0002") == 0);
    CHECK(cli.hid_id == 2U && cli.force && cli.verbose);

    /* Valid attach defaults and --verbose alias. */
    static const char *const argv_attach_def[] = { "tpp-pixart-hires", "attach", "--verbose" };
    CHECK(pixart_hires_parse_cli(3, argv_attach_def, &cli, &err_msg, &err_tok));
    CHECK(cli.cmd == PIXART_HIRES_CMD_ATTACH);
    CHECK(strcmp(cli.obj_path, PIXART_HIRES_BPF_PATH) == 0);
    CHECK(cli.hid_dev_arg == NULL && !cli.force && cli.verbose);

    /* Valid unload, status, uninstall with and without --hid-dev. */
    static const char *const argv_unload[] = {
        "tpp-pixart-hires", "unload", "--hid-dev", "0018:093a:0274.000f",
    };
    CHECK(pixart_hires_parse_cli(4, argv_unload, &cli, &err_msg, &err_tok));
    CHECK(cli.cmd == PIXART_HIRES_CMD_UNLOAD && cli.hid_id == 15U);

    static const char *const argv_status[] = { "tpp-pixart-hires", "status" };
    CHECK(pixart_hires_parse_cli(2, argv_status, &cli, &err_msg, &err_tok));
    CHECK(cli.cmd == PIXART_HIRES_CMD_STATUS && cli.hid_dev_arg == NULL);

    static const char *const argv_uninstall[] = { "tpp-pixart-hires", "uninstall" };
    CHECK(pixart_hires_parse_cli(2, argv_uninstall, &cli, &err_msg, &err_tok));
    CHECK(cli.cmd == PIXART_HIRES_CMD_UNINSTALL && cli.hid_dev_arg == NULL);

    /* Help flags (top-level and after subcommand, even with invalid --hid-dev). */
    static const char *const argv_h[] = { "tpp-pixart-hires", "-h" };
    CHECK(pixart_hires_parse_cli(2, argv_h, &cli, &err_msg, &err_tok));
    CHECK(cli.cmd == PIXART_HIRES_CMD_HELP);

    static const char *const argv_sub_help[] = {
        "tpp-pixart-hires", "attach", "--hid-dev", "bad", "--help",
    };
    CHECK(pixart_hires_parse_cli(5, argv_sub_help, &cli, &err_msg, &err_tok));
    CHECK(cli.cmd == PIXART_HIRES_CMD_HELP);

    /* Empty argv. */
    static const char *const argv_empty[] = { "tpp-pixart-hires" };
    CHECK(!pixart_hires_parse_cli(1, argv_empty, &cli, &err_msg, &err_tok));
    CHECK(err_msg == NULL);

    /* Unknown command. */
    static const char *const argv_bad_cmd[] = { "tpp-pixart-hires", "bogus" };
    CHECK(!pixart_hires_parse_cli(2, argv_bad_cmd, &cli, &err_msg, &err_tok));
    CHECK(err_msg && strcmp(err_msg, "unknown command") == 0);
    CHECK(err_tok && strcmp(err_tok, "bogus") == 0);

    /* Missing option values. */
    static const char *const argv_missing_obj[] = { "tpp-pixart-hires", "attach", "--obj" };
    CHECK(!pixart_hires_parse_cli(3, argv_missing_obj, &cli, &err_msg, &err_tok));
    CHECK(err_msg && strcmp(err_msg, "missing argument for") == 0);
    CHECK(err_tok && strcmp(err_tok, "--obj") == 0);

    static const char *const argv_missing_dev[] = { "tpp-pixart-hires", "status", "--hid-dev" };
    CHECK(!pixart_hires_parse_cli(3, argv_missing_dev, &cli, &err_msg, &err_tok));
    CHECK(err_msg && strcmp(err_msg, "missing argument for") == 0);
    CHECK(err_tok && strcmp(err_tok, "--hid-dev") == 0);

    /* Attach-only flags rejected on non-attach subcommands. */
    static const char *const argv_status_force[] = { "tpp-pixart-hires", "status", "--force" };
    CHECK(!pixart_hires_parse_cli(3, argv_status_force, &cli, &err_msg, &err_tok));
    CHECK(err_msg && strcmp(err_msg, "option only valid for attach") == 0);

    static const char *const argv_unload_obj[] = {
        "tpp-pixart-hires", "unload", "--obj", "/tmp/x.bpf.o",
    };
    CHECK(!pixart_hires_parse_cli(4, argv_unload_obj, &cli, &err_msg, &err_tok));
    CHECK(err_msg && strcmp(err_msg, "option only valid for attach") == 0);

    static const char *const argv_uninstall_v[] = { "tpp-pixart-hires", "uninstall", "-v" };
    CHECK(!pixart_hires_parse_cli(3, argv_uninstall_v, &cli, &err_msg, &err_tok));
    CHECK(err_msg && strcmp(err_msg, "option only valid for attach") == 0);

    /* Unknown option. */
    static const char *const argv_unknown_opt[] = { "tpp-pixart-hires", "status", "--nope" };
    CHECK(!pixart_hires_parse_cli(3, argv_unknown_opt, &cli, &err_msg, &err_tok));
    CHECK(err_msg && strcmp(err_msg, "unknown option") == 0);

    /* Invalid --hid-dev rejected across subcommands in the pure parser. */
    static const char *const argv_bad_dev_unload[] = {
        "tpp-pixart-hires", "unload", "--hid-dev", "typo",
    };
    CHECK(!pixart_hires_parse_cli(4, argv_bad_dev_unload, &cli, &err_msg, &err_tok));
    CHECK(err_msg && strstr(err_msg, "unsupported HID device") != NULL);
    CHECK(err_tok && strcmp(err_tok, "typo") == 0);

    static const char *const argv_bad_dev_uninstall[] = {
        "tpp-pixart-hires", "uninstall", "--hid-dev", "0018:093A:0274.0000",
    };
    CHECK(!pixart_hires_parse_cli(4, argv_bad_dev_uninstall, &cli, &err_msg, &err_tok));
    CHECK(err_msg && strstr(err_msg, "unsupported HID device") != NULL);
}

int main(int argc, char **argv) {
    const char *bpf_obj = (argc >= 2) ? argv[1] : "./pixart_pixa3854_hires.bpf.o";

    test_rdesc_patch_and_fail_closed();
    test_elf_hid_id_patch_on_compiled_bpf_object(bpf_obj);
    test_hid_devname_and_pin_name_parsing();
    test_status_classification_matrix();
    test_cli_parsing();

    if (g_failures != 0) {
        fprintf(stderr, "FAILED: %d check(s) failed\n", g_failures);
        return 1;
    }
    printf("OK: all pixart-pixa3854-hires unit tests passed (ASan+UBSan)\n");
    return 0;
}
