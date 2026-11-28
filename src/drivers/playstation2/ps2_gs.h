#ifndef PS2_GS_H
#define PS2_GS_H

#include <stdint.h>
#include <stddef.h>

#define GS_BASE                 0x12000000UL

void ps2_gs_poke64(uint32_t addr, uint32_t lo, uint32_t hi);
uint64_t ps2_gs_peek64(uint32_t addr);

#define GS_REG_POKE(offset, value)                                    \
    do {                                                              \
        const uint64_t gs_reg_value_ = (uint64_t)(value);             \
        ps2_gs_poke64((uint32_t)(GS_BASE + (offset)),                 \
                      (uint32_t)gs_reg_value_,                        \
                      (uint32_t)(gs_reg_value_ >> 32));               \
    } while (0)
#define GS_REG_PEEK(offset)                                           \
    (ps2_gs_peek64((uint32_t)(GS_BASE + (offset))))

#define GS_PMODE_OFFSET         0x0000
#define GS_SMODE2_OFFSET        0x0020
#define GS_DISPFB1_OFFSET       0x0070
#define GS_DISPLAY1_OFFSET      0x0080
#define GS_DISPFB2_OFFSET       0x0090
#define GS_DISPLAY2_OFFSET      0x00A0
#define GS_EXTBUF_OFFSET        0x00B0
#define GS_EXTDATA_OFFSET       0x00C0
#define GS_EXTWRITE_OFFSET      0x00D0
#define GS_BGCOLOR_OFFSET       0x00E0
#define GS_CSR_OFFSET           0x1000
#define GS_IMR_OFFSET           0x1010
#define GS_BUSDIR_OFFSET        0x1040
#define GS_SIGBLID_OFFSET       0x1080

#define PS2_SCREEN_WIDTH        800
#define PS2_SCREEN_HEIGHT       600
#define PS2_SCREEN_BPP          32
#define PS2_SCREEN_PITCH        (PS2_SCREEN_WIDTH * (PS2_SCREEN_BPP / 8))

#define PS2_MODE_800X600        0       /* 800x600 canvas, 720p progressive timing (Default) */
#define PS2_MODE_DTV_480P       1       /* DTV 480p 640x480 Progressive Scan */
#define PS2_MODE_NTSC_448I      2       /* NTSC 640x448 Frame Mode Interlaced */

#define GS_PSM_CT32             0x00    /* RGBA32 */
#define GS_PSM_CT24             0x01    /* RGB24 */
#define GS_PSM_CT16             0x02    /* RGBA16 (5551) */
#define GS_PSM_CT16S            0x0A

#define GS_PSMZ32               0x03
#define GS_PSMZ16               0x02

void ps2_gs_init(uint32_t width, uint32_t height);
void ps2_gs_set_mode(int mode);
int  ps2_gs_get_width(void);
int  ps2_gs_get_height(void);
void ps2_gs_set_bgcolor(uint8_t r, uint8_t g, uint8_t b);
void ps2_gs_vsync(void);

int ps2_gs_wait_vsync(void);
void ps2_gs_swap_buffers(void);
void ps2_gs_flush(void);

void ps2_gs_upload(int x, int y, int w, int h);

void     ps2_gs_set_dither(uint32_t on);
uint32_t ps2_gs_dither(void);

void ps2_gs_dispfb_store(void);

typedef enum {
    GS_READ_BUS_OK = 0,
    GS_READ_BUS_E_ARGS,
    GS_READ_BUS_E_BUSY,
    GS_READ_BUS_E_BUILD,
    GS_READ_BUS_E_STR,
    GS_READ_BUS_E_FINISH,
    GS_READ_BUS_E_FIFO,      /* VIF1's FIFO (STAT.FQC) never drained */
    GS_READ_BUS_E_DATA,
    GS_READ_BUS_E_PAGE
} gs_read_bus_err;

int32_t ps2_gs_vram_read(int x, int y, int w, int h, uint32_t *dst);
gs_read_bus_err ps2_gs_vram_read_err(void);

int32_t ps2_gs_plane_read(uint32_t index, int x, int y, int w, int h, uint32_t *dst);

void ps2_gs_gif_send(const void *packet, uint32_t qwc);
uint32_t *ps2_gs_get_framebuffer(void);

void ps2_gs_set_framebuffer(uint32_t *canvas);

uint32_t ps2_gs_flip(int aligned);

uint32_t ps2_gs_flip_count(void);
uint32_t ps2_gs_flip_unaligned(void);
uint32_t ps2_gs_flip_wait_max_us(void);
void ps2_gs_putpixel(int x, int y, uint32_t color);
void ps2_gs_fill_rect(int x, int y, int w, int h, uint32_t color);
void ps2_gs_draw_rect(int x, int y, int w, int h, uint32_t color);

void ps2_gs_text_init(void);
void ps2_gs_text_clear(void);
void ps2_gs_text_draw_char(int col, int row, char c, uint32_t fg, uint32_t bg);
void ps2_gs_text_putc(char c, uint32_t fg, uint32_t bg);
void ps2_gs_text_puts(const char *str, uint32_t fg);
void ps2_gs_text_flush(void);

#endif /* PS2_GS_H */
