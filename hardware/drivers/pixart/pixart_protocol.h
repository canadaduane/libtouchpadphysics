#ifndef TPP_HARDWARE_PIXART_PROTOCOL_H
#define TPP_HARDWARE_PIXART_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "touchpadphysics-assist.h"
#include "touchpadphysics-heatmap.h"

#define TPP_PIXART_VID               0x093AU
#define TPP_PIXART_PID_PJP274        0x0274U
#define TPP_PIXART_PART_ID_PJP274    0x0274U

#define TPP_PIXART_REPORT_BURST      0x41U
#define TPP_PIXART_REPORT_HW_REG     0x42U
#define TPP_PIXART_REPORT_USER_REG   0x43U
#define TPP_PIXART_READ_FLAG         0x10U

#define TPP_PIXART_BURST_PAYLOAD     256U
#define TPP_PIXART_BURST_REPORT_LEN  257U
#define TPP_PIXART_REG_REPORT_LEN    4U
#define TPP_PIXART_MAX_CHUNKS        16U
#define TPP_PIXART_DEFAULT_EST_NS    52000000ULL

/* PixArt PJP274 register addresses. */
#define TPP_PIXART_HW_BANK_SYS       0x00U
#define TPP_PIXART_HW_REG_PART_LO    0x78U
#define TPP_PIXART_HW_REG_PART_HI    0x79U

#define TPP_PIXART_USER_BANK_SYS     0x00U
#define TPP_PIXART_USER_REG_ROWS     0x6EU
#define TPP_PIXART_USER_REG_COLS     0x6FU

#define TPP_PIXART_HW_BANK_SRAM      0x06U
#define TPP_PIXART_HW_REG_SRAM_SEL   0x09U
#define TPP_PIXART_HW_REG_SRAM_NCS   0x0AU
#define TPP_PIXART_HW_REG_SRAM_COLS  0x0EU
#define TPP_PIXART_HW_REG_SRAM_ROWS  0x0FU
#define TPP_PIXART_SRAM_FRAME0       0x05U

typedef struct {
    bool should_read;
    uint32_t n_chunks;
    uint32_t total_bytes;
    int n_targets;
    tpp_telemetry_target_t targets[TPP_MAX_CONTACTS];
} tpp_pixart_read_plan_t;

/* Build 4-byte Feature Report packets for HW (0x42) and User (0x43) register operations. */
void tpp_pixart_encode_reg_write(uint8_t report_id,
                                 uint8_t bank,
                                 uint8_t addr,
                                 uint8_t value,
                                 uint8_t out_pkt[TPP_PIXART_REG_REPORT_LEN]);

void tpp_pixart_encode_reg_read_cmd(uint8_t report_id,
                                    uint8_t bank,
                                    uint8_t addr,
                                    uint8_t out_pkt[TPP_PIXART_REG_REPORT_LEN]);

uint16_t tpp_pixart_decode_u16_le(uint8_t lo, uint8_t hi);

bool tpp_pixart_is_supported_part(uint16_t part_id, uint32_t rows, uint32_t cols);

/* Parse a Linux HID sysfs uevent file body for HID_ID=BBBB:VVVVVVVV:PPPPPPPP.
 * Returns true if HID_ID was found and parsed.
 */
bool tpp_pixart_parse_hid_uevent(const char *uevent_text,
                                 uint32_t *bus_out,
                                 uint32_t *vid_out,
                                 uint32_t *pid_out);

/* Pure read planner (gather -> plan -> execute): filters already-fulfilled contact IDs,
 * checks deadline feasibility against timing, and computes minimal row-capped chunk count.
 */
void tpp_pixart_plan_read(const tpp_telemetry_demand_t *demand,
                          const int32_t *fulfilled_ids,
                          int n_fulfilled,
                          const tpp_assist_timing_t *timing,
                          uint64_t now_ns,
                          const tpp_heatmap_geometry_t *geom,
                          const tpp_assist_options_t *opts,
                          tpp_pixart_read_plan_t *plan_out);

/* Unpack little-endian signed 16-bit SRAM bytes into cells[0..rows*cols-1],
 * zero-filling any trailing rows omitted by a row-capped partial read.
 * Returns number of decoded cells (rows * cols), or 0 on invalid arguments.
 */
uint32_t tpp_pixart_unpack_sram(const uint8_t *raw_bytes,
                                uint32_t n_raw_bytes,
                                uint32_t rows,
                                uint32_t cols,
                                int16_t *cells_out);

#endif /* TPP_HARDWARE_PIXART_PROTOCOL_H */
