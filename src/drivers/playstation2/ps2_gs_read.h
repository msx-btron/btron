#ifndef PS2_GS_READ_H
#define PS2_GS_READ_H

#include <stdint.h>

#define GS_READ_REQ_NREG   5u
#define GS_READ_REQ_QWC    (1u + GS_READ_REQ_NREG)

#define GS_READ_BLOCK_QWC  (1u + GS_READ_REQ_QWC)
#define GS_READ_BLOCK_U64  (2u * GS_READ_BLOCK_QWC)

#define GS_READ_MAX_TRX    4095u
#define GS_READ_MAX_SS     2047u

#define GS_READ_MAX_QWC    65535u

#define GS_VIF1_CODE(func, imm) (((uint32_t)(func) << 24) | ((uint32_t)(imm) & 0x00FFFFFFu))
#define GS_VIF1_NOP             GS_VIF1_CODE(0x00u, 0u)
#define GS_VIF1_MSKPATH3(mask)  GS_VIF1_CODE(0x06u, (mask))
#define GS_VIF1_FLUSHA          GS_VIF1_CODE(0x13u, 0u)
#define GS_VIF1_DIRECT(n)       GS_VIF1_CODE(0x50u, (n))

typedef struct {
    uint32_t vram_byte;
    uint32_t sbw64;       /* source buffer width in units of 64 pixels */
    uint32_t psm;
    uint32_t x, y;
    uint32_t w, h;        /* RRW/RRH: the area's size, in pixels and lines */
} gs_read_req;

typedef enum {
    GS_READ_OK = 0,
    GS_READ_E_ARGS,     /* a null packet, a null request, or no room for one */
    GS_READ_E_PSM,
    GS_READ_E_SIZE,     /* a zero or over-12-bit rectangle */
    GS_READ_E_QWC,
    GS_READ_E_POS,      /* an origin past the 11-bit source field */
    GS_READ_E_ALIGN,    /* the area does not begin or end on a GIF quadword */
    GS_READ_E_PITCH,    /* the area reaches past the source buffer's own row */
    GS_READ_E_PAGE
} gs_read_err;

uint32_t gs_read_bpp(uint32_t psm);

uint32_t gs_read_image_qwc(uint32_t w, uint32_t h, uint32_t psm);

int32_t gs_read_request_packet(const gs_read_req *r, uint64_t *qw, uint32_t cap_qw);

int32_t gs_read_block_packet(const gs_read_req *r, uint64_t *qw, uint32_t cap_qw);

gs_read_err gs_read_last_err(void);

#endif /* PS2_GS_READ_H */
