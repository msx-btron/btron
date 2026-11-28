#include "ps2_gs.h"

#include <btron/types.h>     /* BTRON_PIXEL_FB, the canvas's byte order */
#include <btron/dp.h>        /* btron_render_perf_us(), the ring's clock */
#include "ps2_gif_ring.h"    /* Hardware GIF DMA ring buffer */
#include "ps2_gs_env.h"      /* Environment packet builder and types */
#include "ps2_gs_pack.h"     /* GS register and field encoders */
#include "ps2_gs_read.h"     /* Local->Host VRAM readback builder */
#include "ps2_gs_vram.h"     /* VRAM page and framebuffer allocator */
#include "ps2_gs_tex.h"      /* Texture-plane registry */
#include "ps2_sif.h"         /* ps2_sif_flush_dcache: GIF DMA reads kseg1 */

static uint32_t *s_gs_canvas;

#define D_CTRL      (*(volatile uint32_t *)0x1000E000)
#define D_STAT      (*(volatile uint32_t *)0x1000E010)
#define D2_CHCR     (*(volatile uint32_t *)0x1000A000)
#define D2_MADR     (*(volatile uint32_t *)0x1000A010)
#define D2_QWC      (*(volatile uint32_t *)0x1000A020)

#define D1_CHCR     (*(volatile uint32_t *)0x10009000)
#define D1_MADR     (*(volatile uint32_t *)0x10009010)
#define D1_QWC      (*(volatile uint32_t *)0x10009020)
#define D1_STAT_MIF (1u << 1)         /* D_STAT's channel-1 flag, write-1-to-clear */

#define VIF1_STAT           (*(volatile uint32_t *)0x10003C00)
#define VIF1_STAT_FQC_MASK  0x1F000000u
#define VIF1_STAT_FDR       (1u << 23)

#define GS_CSR_FINISH       (1ULL << 1)

#define GS_READ_SPIN_STR    200000u
#define GS_READ_SPIN_GS     2000000u

#define UNCACHED(p) ((void *)((uintptr_t)(p) | 0x20000000UL))

static inline uint32_t *ps2_fb(void)
{
    return s_gs_canvas;
}

void ps2_gs_set_framebuffer(uint32_t *canvas)
{
    if (canvas) s_gs_canvas = canvas;
}

#define GS_SET_DISPLAY(dx, dy, magh, magv, dw, dh) \
    (((uint64_t)((dx) & 0xFFF) << 0)   | \
     ((uint64_t)((dy) & 0x7FF) << 12)  | \
     ((uint64_t)((magh) & 0x0F) << 23) | \
     ((uint64_t)((magv) & 0x07) << 27) | \
     ((uint64_t)((dw) & 0xFFF) << 32)  | \
     ((uint64_t)((dh) & 0x7FF) << 44))

static int s_current_mode = PS2_MODE_800X600;

int ps2_gs_get_width(void)  { return PS2_SCREEN_WIDTH; }
int ps2_gs_get_height(void) { return PS2_SCREEN_HEIGHT; }

extern void ps2_set_gs_crt(int16_t interlace, int16_t pal_ntsc, int16_t field);
extern void ps2_gs_put_imr(uint32_t mask);
extern const uint8_t* get_glyph_bitmap(uint16_t code, int16_t *out_width, int16_t *out_height);
extern void* tkl_memmove(void *dst, const void *src, size_t n);

void ps2_gs_gif_send(const void *packet, uint32_t qwc)
{
    uint32_t t0;

    (void)ps2_gif_reap();

    t0 = ps2_gif_hw_us();
    ps2_gif_hw_start(packet, qwc);

    while (ps2_gif_hw_busy())
        __asm__ volatile("nop" : : : "memory");

    ps2_gif_note_sync(ps2_gif_hw_us() - t0);

    __asm__ volatile("" : : : "memory");
}

int ps2_gif_hw_busy(void)
{
    return (D2_CHCR & (1 << 8)) != 0u;
}

void ps2_gif_hw_start(const void *packet, uint32_t qwc)
{

    D_STAT = (1 << 2);
    D2_MADR = ((uint32_t)(uintptr_t)packet) & 0x1FFFFFFF;
    D2_QWC  = qwc;

    __asm__ volatile("" : : : "memory");

    D2_CHCR = (1 << 0) | (1 << 8);
}

uint32_t ps2_gif_hw_us(void)
{
    return btron_render_perf_us();
}

static void send_trx_setup_at(uint32_t dba, uint32_t dbw, uint32_t psm,
                              int dx, int dy, int w, int h)
{
    static uint64_t setup_pkt[5 * 2] __attribute__((aligned(16)));
    uint64_t *p = (uint64_t *)UNCACHED(setup_pkt);
    const uint64_t regs[4] = { GS_GP_BITBLTBUF, GS_GP_TRXPOS, GS_GP_TRXREG, GS_GP_TRXDIR };
    uint32_t i;

    p[0] = gs_pack_giftag(4u, 1u, 0u, 0u, GS_FLG_PACKED, 1u);
    p[1] = GS_NIB_AD;

    for (i = 0; i < 4u; i++) {
        uint64_t word;

        switch (i) {
        case 0u:
            word = gs_pack_bitbltbuf(0u, 0u, 0u, dba, dbw, psm);
            break;
        case 1u:
            word = gs_pack_trxpos(0u, 0u, (uint32_t)dx, (uint32_t)dy, 0u);
            break;
        case 2u:
            word = gs_pack_trxreg((uint32_t)w, (uint32_t)h);
            break;
        default:
            word = gs_pack_trxdir(0u);   /* Host -> Local */
            break;
        }
        p[2u + 2u * i] = word;
        p[3u + 2u * i] = regs[i];
    }

    ps2_gs_gif_send(setup_pkt, 5);
}

static void send_trx_setup(int dx, int dy, int w, int h)
{
    const gs_disp_page_t *pg = gs_disp_drawn();

    send_trx_setup_at(pg->tba, pg->fbw, pg->psm, dx, dy, w, h);
}

static void send_image_stream(const void *src, uint32_t qwc)
{
    #define CHUNK_QWC 8000

    static uint64_t img_tag[2] __attribute__((aligned(16)));
    uint64_t *tag = (uint64_t *)UNCACHED(img_tag);
    const uint8_t *p = (const uint8_t *)UNCACHED(src);

    while (qwc > 0) {
        uint32_t n = (qwc > CHUNK_QWC) ? CHUNK_QWC : qwc;
        tag[0] = gs_pack_giftag(n, 1u, 0u, 0u, GS_FLG_IMAGE, 0u);
        tag[1] = 0ULL;
        ps2_gs_gif_send(img_tag, 1);
        ps2_gs_gif_send(p, n);
        p += (uint32_t)n * 16u;
        qwc -= n;
    }
}

#define PS2_GS_STAGE_QWC      512u     /* Staging buffer: 8 KiB */
#define PS2_GS_STAGE_MAX_QWC  200u     /* Regions <= 800 px wide are gathered */
#define PS2_GS_STAGE_BYTES  (PS2_GS_STAGE_QWC * 16u)

extern void btron_cooperative_input_pump(void);

static uint64_t s_gs_stage[PS2_GS_STAGE_QWC * 2] __attribute__((aligned(16)));

static uint32_t s_gs_dither = 1u;

void ps2_gs_set_dither(uint32_t on)
{
    s_gs_dither = on ? 1u : 0u;
}

uint32_t ps2_gs_dither(void)
{
    return s_gs_dither;
}

static void upload_ct16(int x, int y, int w, int h)
{
    uint16_t *to = (uint16_t *)UNCACHED(s_gs_stage);
    const uint32_t row_bytes = (uint32_t)w * 2u;
    const uint32_t qwc = row_bytes / 16u;
    const uint32_t per = PS2_GS_STAGE_BYTES / row_bytes;
    const uint32_t row_words = PS2_SCREEN_PITCH / 4u;
    const uint32_t *from = (const uint32_t *)ps2_fb()
                         + (size_t)y * row_words + (size_t)x;
    uint32_t row = 0u;

    while (row < (uint32_t)h) {
        uint32_t n = (uint32_t)h - row;
        uint32_t i;

        if (n > per) n = per;
        for (i = 0u; i < n; i++) {
            gs_pack_5551_row(from + (size_t)i * row_words,
                             to + (size_t)i * (row_bytes / 2u), (uint32_t)w,
                             (uint32_t)x, (uint32_t)(y + (int)row) + i, s_gs_dither);
        }
        send_trx_setup(x, y + (int)row, w, (int)n);
        send_image_stream(s_gs_stage, qwc * n);

        from += (size_t)n * row_words;
        row += n;
        btron_cooperative_input_pump();
    }
}

void ps2_gs_upload(int x, int y, int w, int h)
{
    const gs_disp_page_t *pg;
    uint32_t ppx;
    const uint8_t *canvas;

    if (w <= 0 || h <= 0) return;
    if (x < 0 || y < 0) return;
    if (x >= PS2_SCREEN_WIDTH || y >= PS2_SCREEN_HEIGHT) return;
    if (x + w > PS2_SCREEN_WIDTH)  w = PS2_SCREEN_WIDTH - x;
    if (y + h > PS2_SCREEN_HEIGHT) h = PS2_SCREEN_HEIGHT - y;

    pg = gs_disp_drawn();

    ppx = pg->px_per_qw;

    {
        int x1 = (int)(((uint32_t)(x + w) + ppx - 1u) & ~(ppx - 1u));
        x &= (int)~(ppx - 1u);
        if (x1 > PS2_SCREEN_WIDTH) x1 = PS2_SCREEN_WIDTH;
        w = x1 - x;
        if (w <= 0) return;
    }

    canvas = (const uint8_t *)ps2_fb();

    if (pg->bytes_pp == 2u) {
        upload_ct16(x, y, w, h);
        return;
    }

    if (x == 0 && w == PS2_SCREEN_WIDTH) {

        send_trx_setup(0, y, w, h);
        send_image_stream(canvas + (size_t)y * PS2_SCREEN_PITCH,
                          (uint32_t)((size_t)w * (size_t)h / 4u));
    } else if (w / 4 <= (int)PS2_GS_STAGE_MAX_QWC) {
        uint64_t *stage = s_gs_stage;
        uint32_t *to = (uint32_t *)UNCACHED(s_gs_stage);
        const uint32_t *from = (const uint32_t *)(canvas + (size_t)y * PS2_SCREEN_PITCH
                                                                + (size_t)x * 4u);
        const uint32_t qwc = (uint32_t)(w / 4);
        const uint32_t words = qwc * 4u;
        const uint32_t row_words = PS2_SCREEN_PITCH / 4u;
        const uint32_t per = PS2_GS_STAGE_QWC / qwc;
        uint32_t row = 0u;

        while (row < (uint32_t)h) {
            uint32_t n = (uint32_t)h - row;
            uint32_t i;
            if (n > per) n = per;
            for (i = 0u; i < n; i++) {
                uint32_t *dst = to + (size_t)i * words;
                uint32_t k;
                for (k = 0u; k < words; k++) dst[k] = from[k];
                from += row_words;
            }
            send_trx_setup(x, y + (int)row, w, (int)n);
            send_image_stream(stage, qwc * n);
            row += n;
            btron_cooperative_input_pump();
        }
    } else {

        const uint8_t *src = canvas + (size_t)y * PS2_SCREEN_PITCH + (size_t)x * 4u;
        uint32_t qwc = (uint32_t)(w / 4);
        for (int row = 0; row < h; row++, src += PS2_SCREEN_PITCH) {
            send_trx_setup(x, y + row, w, 1);
            send_image_stream(src, qwc);
            if ((row & 15) == 15) btron_cooperative_input_pump();
        }
    }
}

void ps2_gs_flush(void)
{
    ps2_gs_upload(0, 0, PS2_SCREEN_WIDTH, PS2_SCREEN_HEIGHT);
}

static gs_read_bus_err s_read_bus_err;

gs_read_bus_err ps2_gs_vram_read_err(void)
{
    return s_read_bus_err;
}

static int32_t gs_read_transfer(const gs_read_req *req, uint32_t *dst, uint32_t bytes_pp)
{
    static uint64_t s_blk[GS_READ_BLOCK_U64] __attribute__((aligned(16)));
    uint64_t *blk = (uint64_t *)UNCACHED(s_blk);
    uint32_t iqwc;
    uint32_t i;

    s_read_bus_err = GS_READ_BUS_OK;

    if (dst == 0 || (((uintptr_t)(void *)dst) & 15u) != 0u) {

        s_read_bus_err = GS_READ_BUS_E_ARGS;
        return -1;
    }
    if (req->w == 0u || req->h == 0u) {
        s_read_bus_err = GS_READ_BUS_E_ARGS;
        return -1;
    }

    (void)ps2_gif_reap();
    if (ps2_gif_hw_busy() || ps2_gif_pending() != 0u ||
        (D1_CHCR & (1u << 8)) != 0u || (D2_CHCR & (1u << 8)) != 0u) {
        s_read_bus_err = GS_READ_BUS_E_BUSY;
        return -1;
    }

    iqwc = gs_read_image_qwc(req->w, req->h, req->psm);

    if (iqwc == 0u || gs_read_block_packet(req, blk, GS_READ_BLOCK_QWC) < 0) {

        s_read_bus_err = GS_READ_BUS_E_BUILD;
        return -1;
    }

    GS_REG_POKE(GS_CSR_OFFSET, GS_CSR_FINISH);   /* clear the receipt, arming it for this packet */
    D_STAT = D1_STAT_MIF;

    D1_MADR = ((uint32_t)(uintptr_t)s_blk) & 0x1FFFFFFFu;
    D1_QWC  = GS_READ_BLOCK_QWC;

    __asm__ volatile("" : : : "memory");

    D1_CHCR = 0x101u;                            /* DIR = 1 (memory -> VIF1), STR = 1 */

    for (i = 0; i < GS_READ_SPIN_STR; i++) {
        if ((D1_CHCR & (1u << 8)) == 0u) break;
    }
    if ((D1_CHCR & (1u << 8)) != 0u) {
        s_read_bus_err = GS_READ_BUS_E_STR;
        D1_CHCR = 0u;
        return -1;
    }

    for (i = 0; i < GS_READ_SPIN_GS; i++) {
        if ((GS_REG_PEEK(GS_CSR_OFFSET) & GS_CSR_FINISH) != 0ULL) break;
    }
    if ((GS_REG_PEEK(GS_CSR_OFFSET) & GS_CSR_FINISH) == 0ULL) {
        s_read_bus_err = GS_READ_BUS_E_FINISH;
        D1_CHCR = 0u;
        return -1;
    }
    GS_REG_POKE(GS_CSR_OFFSET, GS_CSR_FINISH);   /* consume it, so the next read starts clean */

    for (i = 0; i < GS_READ_SPIN_GS; i++) {
        if ((VIF1_STAT & VIF1_STAT_FQC_MASK) == 0u) break;
    }
    if ((VIF1_STAT & VIF1_STAT_FQC_MASK) != 0u) {
        s_read_bus_err = GS_READ_BUS_E_FIFO;
        D1_CHCR = 0u;
        return -1;
    }

    VIF1_STAT = VIF1_STAT_FDR;
    GS_REG_POKE(GS_BUSDIR_OFFSET, 1ULL);

    D1_MADR = ((uint32_t)(uintptr_t)dst) & 0x1FFFFFFFu;
    D1_QWC  = iqwc;

    __asm__ volatile("" : : : "memory");

    D1_CHCR = 0x100u;                            /* DIR = 0 (peripheral -> memory), STR = 1 */

    for (i = 0; i < GS_READ_SPIN_GS; i++) {
        if ((D1_CHCR & (1u << 8)) == 0u) break;
    }
    if ((D1_CHCR & (1u << 8)) != 0u) s_read_bus_err = GS_READ_BUS_E_DATA;

    D1_CHCR = 0u;
    VIF1_STAT = 0u;
    GS_REG_POKE(GS_BUSDIR_OFFSET, 0ULL);

    __asm__ volatile("" : : : "memory");

    if (s_read_bus_err == GS_READ_BUS_OK && bytes_pp == 2u)
        gs_unpack_5551_image(dst, req->w * req->h);

    return (s_read_bus_err == GS_READ_BUS_OK) ? (int32_t)iqwc : -1;
}

int32_t ps2_gs_vram_read(int x, int y, int w, int h, uint32_t *dst)
{
    gs_read_req req;

    const gs_disp_page_t *shown = gs_disp_shown();

    if (x < 0 || y < 0 || w <= 0 || h <= 0) {
        s_read_bus_err = GS_READ_BUS_E_ARGS;
        return -1;
    }

    if (shown == 0 || (shown->bytes_pp != 4u && shown->bytes_pp != 2u)) {
        s_read_bus_err = GS_READ_BUS_E_PAGE;
        return -1;
    }

    req.vram_byte = shown->byte;                  /* the displayed page: what the census is about */
    req.sbw64     = shown->fbw;
    req.psm       = shown->psm;
    req.x         = (uint32_t)x;
    req.y         = (uint32_t)y;
    req.w         = (uint32_t)w;
    req.h         = (uint32_t)h;

    return gs_read_transfer(&req, dst, shown->bytes_pp);
}

int32_t ps2_gs_plane_read(uint32_t index, int x, int y, int w, int h, uint32_t *dst)
{
    const gs_tex_t *t = gs_tex_at(index);
    gs_read_req req;

    if (t == 0 || x < 0 || y < 0 || w <= 0 || h <= 0) {
        s_read_bus_err = GS_READ_BUS_E_ARGS;
        return -1;
    }
    req.vram_byte = t->byte;
    req.sbw64     = t->tbw;
    req.psm       = GS_PSM_CT32;
    req.x         = (uint32_t)x;
    req.y         = (uint32_t)y;
    req.w         = (uint32_t)w;
    req.h         = (uint32_t)h;

    return gs_read_transfer(&req, dst, 4u);
}

static void ps2_gs_tex_upload(const gs_tex_t *t)
{
    if (t == 0 || t->plane == 0 || t->qwc == 0u) return;

    ps2_sif_flush_dcache();

    send_trx_setup_at(t->tba, t->tbw, GS_PSM_CT32, 0, 0, (int)t->pad_w, (int)t->pad_h);
    send_image_stream(t->plane, t->qwc);
}

static void ps2_gs_tex_sink(uint32_t index)
{
    ps2_gs_tex_upload(gs_tex_at(index));
    gs_tex_uploaded(index);
}

void ps2_gs_dispfb_store(void)
{
    const gs_disp_page_t *pg = gs_disp_shown();
    uint64_t dispfb = ((uint64_t)pg->fba << 0) |
                      ((uint64_t)pg->fbw << 9) |
                      ((uint64_t)pg->psm << 15);

    GS_REG_POKE(GS_DISPFB1_OFFSET, dispfb);
    GS_REG_POKE(GS_DISPFB2_OFFSET, dispfb);
}

void ps2_gs_set_mode(int mode)
{
    s_current_mode = mode;

    if (mode == PS2_MODE_800X600) {

        ps2_set_gs_crt(0, 0x52, 0);

        GS_REG_POKE(GS_PMODE_OFFSET, 0xFF63ULL);

        GS_REG_POKE(GS_SMODE2_OFFSET, 0x00000000ULL);

        ps2_gs_dispfb_store();

        uint64_t display = GS_SET_DISPLAY(420, 40, 0, 0, PS2_SCREEN_WIDTH - 1, PS2_SCREEN_HEIGHT - 1);
        GS_REG_POKE(GS_DISPLAY1_OFFSET, display);
        GS_REG_POKE(GS_DISPLAY2_OFFSET, display);

    } else if (mode == PS2_MODE_DTV_480P) {

        ps2_set_gs_crt(0, 0x50, 0);
        GS_REG_POKE(GS_PMODE_OFFSET, 0xFF63ULL);
        GS_REG_POKE(GS_SMODE2_OFFSET, 0x00000000ULL);

        uint64_t dispfb = (0ULL << 0) | (10ULL << 9) | ((uint64_t)GS_PSM_CT32 << 15);
        GS_REG_POKE(GS_DISPFB1_OFFSET, dispfb);
        GS_REG_POKE(GS_DISPFB2_OFFSET, dispfb);

        uint64_t display = GS_SET_DISPLAY(232, 35, 1, 0, 1439, 479);
        GS_REG_POKE(GS_DISPLAY1_OFFSET, display);
        GS_REG_POKE(GS_DISPLAY2_OFFSET, display);

    } else {

        ps2_set_gs_crt(1, 2, 1);
        GS_REG_POKE(GS_PMODE_OFFSET, 0xFF63ULL);
        GS_REG_POKE(GS_SMODE2_OFFSET, 0x00000003ULL); /* INT=1, FFMD=1 */

        uint64_t dispfb = (0ULL << 0) | (10ULL << 9) | ((uint64_t)GS_PSM_CT32 << 15);
        GS_REG_POKE(GS_DISPFB1_OFFSET, dispfb);
        GS_REG_POKE(GS_DISPFB2_OFFSET, dispfb);

        uint64_t display = GS_SET_DISPLAY(636, 50, 3, 0, 2559, 447);
        GS_REG_POKE(GS_DISPLAY1_OFFSET, display);
        GS_REG_POKE(GS_DISPLAY2_OFFSET, display);
    }

    ps2_gs_set_bgcolor(24, 48, 80);
}

void ps2_gs_init(uint32_t width, uint32_t height)
{
    (void)width;
    (void)height;

    GS_REG_POKE(GS_CSR_OFFSET, (1ULL << 9));
    for (volatile int i = 0; i < 1000; i++) {}

    ps2_gs_put_imr(0xFF00);

    ps2_gs_set_mode(PS2_MODE_800X600);

    D_CTRL |= 1; /* DMAE = 1 */
    D2_CHCR = 0;

    {
        static uint64_t mode_pkt[3 * 2] __attribute__((aligned(16)));
        uint64_t *p = (uint64_t *)UNCACHED(mode_pkt);
        p[0] = gs_pack_giftag(2u, 1u, 0u, 0u, GS_FLG_PACKED, 1u);
        p[1] = GS_NIB_AD;
        p[2] = 1ULL; /* PRMODECONT: AC=1 (use PRIM register from GIFTAG) */
        p[3] = GS_GP_PRMODECONT;
        p[4] = 1ULL; /* COLCLAMP: enable clamping */
        p[5] = GS_GP_COLCLAMP;
        ps2_gs_gif_send(mode_pkt, 3);
    }

    gs_tex_init();
    gs_tex_install_sink(ps2_gs_tex_sink);

    uint32_t *fb = ps2_fb();
    for (int i = 0; i < PS2_SCREEN_WIDTH * PS2_SCREEN_HEIGHT; i++) {
        fb[i] = BTRON_PIXEL_FB(0xFF121B29u);
    }

    {
        static uint64_t pkt[18] __attribute__((aligned(16)));
        uint64_t *p = (uint64_t *)UNCACHED(pkt);
        const gs_disp_page_t *pg = gs_disp_drawn();
        const uint32_t w = GS_DISP_PX_W;
        const uint32_t h = GS_DISP_ROWS;

        p[0] = gs_pack_giftag(8u, 1u, 0u, 0u, GS_FLG_PACKED, 1u);
        p[1] = GS_NIB_AD;
        p[2] = gs_pack_xyoffset(GS_XYOFFSET_PAGE, GS_XYOFFSET_PAGE);
        p[3] = GS_GP_XYOFFSET_1;
        p[4] = gs_pack_scissor(0u, w - 1u, 0u, h - 1u);
        p[5] = GS_GP_SCISSOR_1;
        p[6] = gs_pack_frame(pg->fba, pg->fbw, pg->psm, 0u);
        p[7] = GS_GP_FRAME_1;
        p[8] = 0u;
        p[9] = GS_GP_TEST_1;
        p[10] = gs_pack_prim(GS_OP_SPRITE, 0u, 0u, 0u, 0u, 0u);
        p[11] = GS_GP_PRIM;
        p[12] = gs_pack_rgbaq(0x12u, 0x1Bu, 0x29u, 0xFFu, GS_Q_ONE);
        p[13] = GS_GP_RGBAQ;
        p[14] = gs_pack_xyz2(gs_vertex_coord16(0), gs_vertex_coord16(0), 0u);
        p[15] = GS_GP_XYZ2;
        p[16] = gs_pack_xyz2(gs_vertex_coord16((int32_t)w),
                            gs_vertex_coord16((int32_t)h), 0u);
        p[17] = GS_GP_XYZ2;
        ps2_gs_gif_send(pkt, 9);
    }

    ps2_gs_flush();

    ps2_gs_text_init();
}

void ps2_gs_set_bgcolor(uint8_t r, uint8_t g, uint8_t b)
{
    GS_REG_POKE(GS_BGCOLOR_OFFSET, ((uint64_t)r << 0) | ((uint64_t)g << 8) | ((uint64_t)b << 16));
}

#define TEXT_COLS 100
#define TEXT_ROWS 37

static int s_text_cursor_x = 0;
static int s_text_cursor_y = 0;

static int s_dirty_top = PS2_SCREEN_HEIGHT;
static int s_dirty_end = 0;

static void text_mark_dirty(int y, int nrows)
{
    if (y < s_dirty_top) s_dirty_top = y;
    if (y + nrows > s_dirty_end) s_dirty_end = y + nrows;
}

void ps2_gs_text_init(void)
{
    ps2_gs_text_clear();
}

void ps2_gs_text_clear(void)
{
    uint32_t *fb = ps2_fb();
    for (int i = 0; i < PS2_SCREEN_WIDTH * PS2_SCREEN_HEIGHT; i++) {
        fb[i] = BTRON_PIXEL_FB(0xFF121B29u); /* Deep Slate Navy Console */
    }
    s_text_cursor_x = 0;
    s_text_cursor_y = 0;
    text_mark_dirty(0, PS2_SCREEN_HEIGHT);
}

void ps2_gs_text_draw_char(int col, int row, char c, uint32_t fg, uint32_t bg)
{
    if (col < 0 || col >= TEXT_COLS || row < 0 || row >= TEXT_ROWS) return;

    int16_t gw = 8, gh = 16;
    const uint8_t *bmp = get_glyph_bitmap((uint16_t)(uint8_t)c, &gw, &gh);
    uint32_t *fb = ps2_fb();
    int base_x = col * 8;
    int base_y = row * 16;

    for (int y = 0; y < 16; y++) {
        uint8_t bits = (bmp && y < gh) ? bmp[y] : 0;
        int py = base_y + y;
        if (py >= PS2_SCREEN_HEIGHT) break;
        for (int x = 0; x < 8; x++) {
            int px = base_x + x;
            if (px >= PS2_SCREEN_WIDTH) break;
            fb[py * PS2_SCREEN_WIDTH + px] = BTRON_PIXEL_FB((bits & (0x80 >> x)) ? fg : bg);
        }
    }
    text_mark_dirty(base_y, 16);
}

static void ps2_gs_text_scroll(void)
{
    uint32_t *fb = ps2_fb();

    tkl_memmove(fb, fb + (16 * PS2_SCREEN_WIDTH), (size_t)(PS2_SCREEN_HEIGHT - 16) * PS2_SCREEN_WIDTH * sizeof(uint32_t));

    for (int i = (PS2_SCREEN_HEIGHT - 16) * PS2_SCREEN_WIDTH; i < PS2_SCREEN_WIDTH * PS2_SCREEN_HEIGHT; i++) {
        fb[i] = BTRON_PIXEL_FB(0xFF121B29u);
    }
    text_mark_dirty(0, PS2_SCREEN_HEIGHT);
}

void ps2_gs_text_putc(char c, uint32_t fg, uint32_t bg)
{
    if (c == '\r') {
        s_text_cursor_x = 0;
        return;
    }
    if (c == '\n') {
        s_text_cursor_x = 0;
        s_text_cursor_y++;
        if (s_text_cursor_y >= TEXT_ROWS) {
            ps2_gs_text_scroll();
            s_text_cursor_y = TEXT_ROWS - 1;
        }
        return;
    }
    if (c == '\b') {
        if (s_text_cursor_x > 0) {
            s_text_cursor_x--;
            ps2_gs_text_draw_char(s_text_cursor_x, s_text_cursor_y, ' ', fg, bg);
        }
        return;
    }
    if (c == '\t') {
        s_text_cursor_x = (s_text_cursor_x + 4) & ~3;
        if (s_text_cursor_x >= TEXT_COLS) {
            s_text_cursor_x = 0;
            s_text_cursor_y++;
            if (s_text_cursor_y >= TEXT_ROWS) {
                ps2_gs_text_scroll();
                s_text_cursor_y = TEXT_ROWS - 1;
            }
        }
        return;
    }

    ps2_gs_text_draw_char(s_text_cursor_x, s_text_cursor_y, c, fg, bg);
    s_text_cursor_x++;
    if (s_text_cursor_x >= TEXT_COLS) {
        s_text_cursor_x = 0;
        s_text_cursor_y++;
        if (s_text_cursor_y >= TEXT_ROWS) {
            ps2_gs_text_scroll();
            s_text_cursor_y = TEXT_ROWS - 1;
        }
    }
}

void ps2_gs_text_puts(const char *str, uint32_t fg)
{
    if (!str) return;
    while (*str) {
        ps2_gs_text_putc(*str++, fg, 0xFF121B29);
    }
}

void ps2_gs_text_flush(void)
{
    if (s_dirty_end <= s_dirty_top) return;
    int top = s_dirty_top;
    int h = s_dirty_end - top;
    if (h > PS2_SCREEN_HEIGHT) h = PS2_SCREEN_HEIGHT;
    ps2_gs_upload(0, top, PS2_SCREEN_WIDTH, h);
    s_dirty_top = PS2_SCREEN_HEIGHT;
    s_dirty_end = 0;
}

extern void ps2_pad_poll(void);
extern void ps2_usb_poll(void);

static int ps2_gs_vsync_wait_obs(void)
{
    int i;

    GS_REG_POKE(GS_CSR_OFFSET, (1ULL << 3));      /* clear it, so what arrives next is a new frame */
    for (i = 0; i < 200000; i++) {
        if (GS_REG_PEEK(GS_CSR_OFFSET) & (1ULL << 3)) return 1;
        if ((i & 0x1FF) == 0) {
            ps2_pad_poll();
            ps2_usb_poll();
        }
        __asm__ volatile("nop" : : : "memory");
    }
    return 0;                                      /* the bound ran out: no frame boundary was seen */
}

void ps2_gs_vsync(void)
{
    (void)ps2_gs_vsync_wait_obs();
}

int ps2_gs_wait_vsync(void)
{
    return ps2_gs_vsync_wait_obs();
}

void ps2_gs_swap_buffers(void)
{
    ps2_gs_wait_vsync();
    ps2_gs_flush();
}

uint32_t *ps2_gs_get_framebuffer(void)
{
    return ps2_fb();
}

static uint32_t s_flip_count;
static uint32_t s_flip_unaligned;
static uint32_t s_flip_wait_max_us;

uint32_t ps2_gs_flip(int aligned)
{
    uint32_t wait_us = 0u;

    if (!gs_disp_is_double()) return 0u;

    (void)ps2_gif_drain();
    (void)ps2_gif_reap();

    if (aligned) {
        const uint32_t t0 = ps2_gif_hw_us();
        const int saw = ps2_gs_wait_vsync();

        wait_us = ps2_gif_hw_us() - t0;
        if (wait_us > s_flip_wait_max_us) s_flip_wait_max_us = wait_us;
        if (!saw) s_flip_unaligned++;
    }

    gs_disp_flip_commit();
    ps2_gs_dispfb_store();

    s_flip_count++;
    return wait_us;
}

uint32_t ps2_gs_flip_count(void)      { return s_flip_count; }
uint32_t ps2_gs_flip_unaligned(void)  { return s_flip_unaligned; }
uint32_t ps2_gs_flip_wait_max_us(void){ return s_flip_wait_max_us; }

void ps2_gs_draw_rect(int x, int y, int w, int h, uint32_t color)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > PS2_SCREEN_WIDTH)  w = PS2_SCREEN_WIDTH - x;
    if (y + h > PS2_SCREEN_HEIGHT) h = PS2_SCREEN_HEIGHT - y;
    if (w <= 0 || h <= 0) return;

    uint32_t *fb = ps2_fb();
    for (int j = y; j < y + h; j++) {
        uint32_t *row = &fb[j * PS2_SCREEN_WIDTH + x];
        for (int i = 0; i < w; i++) {
            row[i] = BTRON_PIXEL_FB(color);
        }
    }
}

void ps2_gs_fill_rect(int x, int y, int w, int h, uint32_t color)
{
    ps2_gs_draw_rect(x, y, w, h, color);
}

void ps2_gs_putpixel(int x, int y, uint32_t color)
{
    if (x >= 0 && x < PS2_SCREEN_WIDTH && y >= 0 && y < PS2_SCREEN_HEIGHT) {
        ps2_fb()[y * PS2_SCREEN_WIDTH + x] = BTRON_PIXEL_FB(color);
    }
}

int ps2_gs_draw_env_apply(const gs_draw_env *env)
{

    static uint64_t env_pkt[(GS_ENV_NREG + 1u) * 2u] __attribute__((aligned(16)));
    uint64_t *p = (uint64_t *)UNCACHED(env_pkt);

    if (gs_draw_env_packet(env, p) != 0) return -1;

    if (ps2_gif_post(env_pkt, gs_draw_env_qwc()) != 0) return -1;
    return 0;
}

int ps2_gs_draw_dual_env_apply(const gs_draw_env *ctx1, const gs_draw_env *ctx2)
{
    static uint64_t dual_env_pkt[(GS_DUAL_ENV_NREG + 1u) * 2u] __attribute__((aligned(16)));
    uint64_t *p = (uint64_t *)UNCACHED(dual_env_pkt);

    if (gs_draw_dual_env_packet(ctx1, ctx2, p) != 0) return -1;

    if (ps2_gif_post(dual_env_pkt, gs_draw_dual_env_qwc()) != 0) return -1;
    return 0;
}
