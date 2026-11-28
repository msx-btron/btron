#include "ps2_usb.h"
#include "ps2_iopram.h"
#include "ps2_irq.h"
#include <btron/async_rt.h>
#include <btron/nexus_ring.h>

extern void ps2_usb_on_key(uint32_t btron_key, int down, uint8_t mod);
extern void ps2_usb_on_mouse(int dx, int dy, uint8_t buttons);

extern uint32_t ps2_count_read(void);
extern void ps2_kprintf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

static volatile int s_usb_available = 0;
static int s_shadow_lost = 0;
static uint8_t s_caps_lock = 0;
static uint8_t s_prev_keys[6] = {0};

static int s_verdict = PS2_OHCI_NONE;
static int s_report_seen;            /* the first landed report has been announced */
static uint32_t s_kbd_reports = 0;
static uint32_t s_mouse_reports = 0;
static ps2_ohci_probe_t s_probe;

#define OHCI_REG(offset) (*(volatile uint32_t *)((uintptr_t)(OHCI_BASE_ADDR + (offset))))

#define HCCA_INTR_WORDS   32u                      /* 128-byte ED table */
#define HCCA_FRAME_WORD   HCCA_INTR_WORDS          /* u16 frame + u16 pad */
#define HCCA_DONE_WORD    (HCCA_INTR_WORDS + 1u)   /* u32 DoneHead */
#define HCCA_SENTINEL     0xA5A5A5A5u

static int s_count_runs = -1;

static int count_running(void)
{
    if (s_count_runs < 0) {
        uint32_t a = ps2_count_read();
        for (volatile int i = 0; i < 8000; i++) { }
        s_count_runs = (ps2_count_read() != a) ? 1 : 0;
    }
    return s_count_runs;
}

static void ohci_wait_us(uint32_t us)
{
    if (!count_running()) {
        for (volatile uint32_t i = 0; i < us * 50u; i++) { __asm__ volatile("nop"); }
        return;
    }
    uint32_t start = ps2_count_read();
    uint32_t budget = us * btron_ee_ticks_per_us();
    for (uint32_t spins = 0; (uint32_t)(ps2_count_read() - start) < budget; spins++) {
        if (spins > 20000000u) break;
    }
}

static int regs_look_live(uint32_t rev, uint32_t fminterval, uint32_t rh_a)
{

    if (rev == 0xFFu) return 0;
    if ((fminterval & 0xFFFFu) == 0xFFFFu || fminterval == 0u) return 0;
    if ((rh_a & 0x1Fu) == 0u) return 0;   /* NDP == 0 */
    return 1;
}

static void hcca_writeback_test(uint32_t iop_off, ps2_ohci_probe_t *p)
{
    volatile uint32_t *h = ps2_iopram_at(iop_off);

    for (uint32_t i = 0; i < HCCA_INTR_WORDS; i++) h[i] = 0u;
    h[HCCA_FRAME_WORD] = HCCA_SENTINEL;
    h[HCCA_DONE_WORD]  = HCCA_SENTINEL;
    __asm__ volatile("" : : : "memory");

    OHCI_REG(OHCI_REG_HCCA) = iop_off;

    OHCI_REG(OHCI_REG_CONTROL) = OHCI_CTRL_HCFS_OPER;

    ohci_wait_us(20000);   /* twenty frame periods */

    p->hcca_frame = h[HCCA_FRAME_WORD] & 0xFFFFu;
    p->hcca_done  = h[HCCA_DONE_WORD];
    p->int_after  = OHCI_REG(OHCI_REG_INTSTATUS);

    p->iop_dma_ok = (p->hcca_frame != 0xA5A5u);
}

int ps2_usb_probe(ps2_ohci_probe_t *out)
{
    ps2_ohci_probe_t p;
    for (unsigned i = 0; i < sizeof(p); i++) ((uint8_t *)&p)[i] = 0;

    p.rev        = OHCI_REG(OHCI_REG_REVISION) & 0xFF;
    p.ctrl       = OHCI_REG(OHCI_REG_CONTROL);
    p.cmd        = OHCI_REG(OHCI_REG_CMDSTATUS);
    p.intstatus  = OHCI_REG(OHCI_REG_INTSTATUS);
    p.fminterval = OHCI_REG(OHCI_REG_FMINTERVAL);
    p.rh_a       = OHCI_REG(OHCI_REG_RHDESCRIPTORA);
    p.regs_alive = regs_look_live(p.rev, p.fminterval, p.rh_a);

    OHCI_REG(OHCI_REG_INTDISABLE) = 0xFFFFFFFFu;
    p.intenable = OHCI_REG(OHCI_REG_INTENABLE);

    OHCI_REG(OHCI_REG_INTSTATUS) = 0xFFFFFFFFu;   /* acknowledge anything pending */

    p.port1 = OHCI_REG(OHCI_REG_RHPORT1);
    p.port2 = OHCI_REG(OHCI_REG_RHPORT2);

    OHCI_REG(OHCI_REG_PS2_ENABLE) = OHCI_PS2_ENABLE_VALUE;
    ohci_wait_us(1000);
    p.rev_enabled = OHCI_REG(OHCI_REG_REVISION) & 0xFF;

    p.fm_before = OHCI_REG(OHCI_REG_FMNUMBER);
    ohci_wait_us(5000);
    p.fm_after  = OHCI_REG(OHCI_REG_FMNUMBER);
    p.frames_run = (p.fm_after != p.fm_before);

    p.rh_status = OHCI_REG(OHCI_REG_RHSTATUS);
    p.port1_after = OHCI_REG(OHCI_REG_RHPORT1);
    p.port2_after = OHCI_REG(OHCI_REG_RHPORT2);

    p.hcca_iop = ps2_iopram_shadow_off();
    if (p.regs_alive && p.hcca_iop) hcca_writeback_test(p.hcca_iop, &p);

    if (!p.regs_alive)                 s_verdict = PS2_OHCI_NONE;
    else if (p.iop_dma_ok)             s_verdict = PS2_OHCI_IOP_DMA;
    else                               s_verdict = PS2_OHCI_ALIVE;

    s_probe = p;
    if (out) *out = p;
    s_usb_available = (s_verdict == PS2_OHCI_IOP_DMA);
    return s_verdict;
}

int ps2_usb_verdict(void) { return s_verdict; }

const ps2_ohci_probe_t *ps2_usb_last_probe(void) { return &s_probe; }

const char *ps2_usb_verdict_name(int verdict)
{
    switch (verdict) {
    case PS2_OHCI_NONE:    return "registers unreachable from the EE";
    case PS2_OHCI_ALIVE:   return "registers live, no descriptor writeback yet";
    case PS2_OHCI_IOP_DMA: return "OHCI masters IOP RAM the EE can read";
    default:               return "unknown";
    }
}

uint32_t ps2_usb_kbd_reports(void)   { return s_kbd_reports; }
uint32_t ps2_usb_mouse_reports(void) { return s_mouse_reports; }

void ps2_usb_reset_probe(void)
{
    s_usb_available = 0;
    s_shadow_lost = 0;
    s_verdict = PS2_OHCI_NONE;
}

void ps2_usb_init(void)
{
    (void)ps2_usb_probe(&s_probe);
}

int ps2_usb_shadow_lost(void) { return s_shadow_lost; }

#define BLK_HCCA          0x000u
#define BLK_ED            0x100u   /* 8 endpoint descriptors */
#define BLK_TD            0x180u
#define BLK_CTRL_PAY      0x340u   /* 10 x 64 B, one per control TD */
#define BLK_INT_PAY       0x600u   /* 16 x 16 B, eight per device */

#define ED_SLOTS          8u
#define TD_SLOTS          26u
#define CTRL_TD_BASE      0u
#define CTRL_TD_SLOTS     10u
#define INT_TD_BASE       10u      /* the control TDs end here; see the block map above */
#define INT_TD_PER_DEV    8u
#define DEV_SLOTS         2u

#define ED_CTRL           0u
#define ED_INTR(dev)      (1u + (uint32_t)(dev))

#define PAY_CTRL(i)       (BLK_CTRL_PAY + (uint32_t)(i) * 64u)
#define PAY_INT(dev, s)   (BLK_INT_PAY + (((uint32_t)(dev) * INT_TD_PER_DEV) + (uint32_t)(s)) * 16u)

#if (BLK_INT_PAY + DEV_SLOTS * INT_TD_PER_DEV * 16u) > PS2_IOP_GUARD_OFF
#error "interrupt TD ring outgrew the borrowed IOP block"
#endif

#define USB_REQ_GET_STATUS      0x00u
#define USB_REQ_SET_ADDRESS     0x05u
#define USB_REQ_GET_DESCRIPTOR  0x06u
#define USB_REQ_SET_CONFIGURATION 0x09u
#define USB_REQ_SET_PROTOCOL    0x0Bu
#define USB_DIR_IN              0x80u
#define USB_RT_DEVICE           0x00u
#define USB_RT_INTERFACE        0x01u
#define USB_DT_DEVICE           0x01u
#define USB_DT_CONFIG           0x02u
#define USB_TYPE_INTERFACE      0x04u
#define USB_TYPE_ENDPOINT       0x05u

#define MPS0_FALLBACK     8u
#define CTRL_WAIT_FRAMES  30u

#define CTRL_QUIET_FRAMES 2u

#define OHCI_SYNC() __asm__ volatile("" : : : "memory")

static uint32_t s_block;                  /* IOP RAM offset of the block, 0 = none */

static volatile int s_host_up;
static ps2_usb_dev_t s_devs[DEV_SLOTS];
static uint32_t s_live_devs;
static uint32_t s_host_us;
static uint32_t s_engine_rearms;   /* transfers that had to restart the frame engine */
static uint32_t s_async_releases;

#define ADDR_UNPOLLED   0xFFFFFFFFu
static uint32_t s_polled_addr;

typedef struct {

    uint8_t get;
    uint8_t arm;
    uint8_t queued;
    uint32_t burst;
} intr_state_t;
static intr_state_t s_intr[DEV_SLOTS];
static ps2_usb_plane_stats_t s_plane_stats;

static volatile void *blk_ptr(uint32_t off)
{
    return (volatile void *)ps2_iopram_at(s_block + off);
}

static volatile uint8_t *blk_bytes(uint32_t off)
{
    return (volatile uint8_t *)ps2_iopram_at(s_block + off);
}

static uint32_t iop_of(const volatile void *p)
{
    return (uint32_t)((uintptr_t)p - (uintptr_t)PS2_IOP_KSEG1);
}

static volatile ps2_ohci_ed_t *ed_at(uint32_t i)
{
    return (volatile ps2_ohci_ed_t *)blk_ptr(BLK_ED + i * sizeof(ps2_ohci_ed_t));
}

static volatile ps2_ohci_td_t *td_at(uint32_t i)
{
    return (volatile ps2_ohci_td_t *)blk_ptr(BLK_TD + i * sizeof(ps2_ohci_td_t));
}

static uint32_t ed_iop(uint32_t i) { return iop_of(ed_at(i)); }
static uint32_t td_iop(uint32_t i) { return iop_of(td_at(i)); }

static uint32_t td_after(uint32_t base, uint32_t n)
{
    return s_block + BLK_TD + (base + n) * sizeof(ps2_ohci_td_t);
}

static uint32_t td_cc(uint32_t i)
{
    return (td_at(i)->flags >> TD_CC_SHIFT) & 0xFu;
}

static int td_completed(uint32_t i)
{
    volatile ps2_ohci_td_t *td = td_at(i);
    return td->be != 0u && td->cbp == 0u;
}

static int td_retired(uint32_t i, uint32_t prog_next)
{
    return td_at(i)->next != prog_next || td_completed(i);
}

static uint32_t le32_of(const volatile uint8_t *b)
{
    return (uint32_t)b[0] | ((uint32_t)b[1] << 8) |
           ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
}

uint32_t ps2_usb_frame_number(void)
{
    return OHCI_REG(OHCI_REG_FMNUMBER);
}

uint32_t ps2_usb_reg(uint32_t off)
{
    return OHCI_REG(off);
}

static int ohci_wait_frame(uint32_t budget_us)
{
    uint32_t fm0 = ps2_usb_frame_number();

    for (uint32_t waited = 0; waited < budget_us; waited += 200u) {
        ohci_wait_us(200u);
        if (ps2_usb_frame_number() != fm0) return 1;
    }
    return 0;
}

static int td_wait_written(uint32_t last, uint32_t prog_next, uint32_t frames)
{
    for (uint32_t f = 1; f <= frames; f++) {
        ohci_wait_us(1050u);
        if (OHCI_REG(OHCI_REG_INTSTATUS) & OHCI_INTR_UE) return -1;
        if (td_retired(last, prog_next)) return (int)f;
    }
    return -2;
}

static void ohci_release_async(void)
{
    uint32_t ctl = OHCI_REG(OHCI_REG_CONTROL);

    if (!(ctl & OHCI_CTRL_CLE)) return;
    s_async_releases++;
    OHCI_REG(OHCI_REG_CONTROL) = ctl & ~OHCI_CTRL_CLE;
    ohci_wait_frame(4000u);
    OHCI_REG(OHCI_REG_CONTROL) = ctl | OHCI_CTRL_CLE;
}

static int ctrl_list_held(void)
{
    return (OHCI_REG(OHCI_REG_CMDSTATUS) & OHCI_CMD_CLF) != 0u;
}

static int ctrl_list_quiet(uint32_t frames)
{
    uint32_t f;

    for (f = 1; f <= frames; f++) {
        if (!ctrl_list_held()) return (int)f;
        ohci_wait_us(1050u);
    }
    return -1;
}

static void ohci_rearm_engine(void)
{
    OHCI_REG(OHCI_REG_INTSTATUS) = 0xFFFFFFFFu;       /* the fatal flag among them */
    OHCI_REG(OHCI_REG_CONTROL) = OHCI_CTRL_CLE | OHCI_CTRL_PLE |
                                 OHCI_CTRL_HCFS_SUSPEND;
    ohci_wait_us(2000u);
    OHCI_REG(OHCI_REG_CONTROL) = OHCI_CTRL_CLE | OHCI_CTRL_PLE |
                                 OHCI_CTRL_HCFS_OPER;
    ohci_wait_us(2000u);
}

static void ed_unhalt(volatile ps2_ohci_ed_t *ed)
{
    if (ed->head & ED_H) {
        ed->head &= ~ED_H;
        OHCI_SYNC();
    }
}

static uint32_t td_stuck_index(uint32_t ntd, uint32_t tail)
{
    for (uint32_t i = 0; i < ntd; i++) {
        uint32_t prog = (i + 1u < ntd) ? td_iop(CTRL_TD_BASE + i + 1u) : tail;
        if (!td_retired(CTRL_TD_BASE + i, prog)) return i + 1u;
    }
    return 0;
}

static int ctrl_transfer(ps2_usb_dev_t *d, uint32_t func_addr, uint32_t mps0,
                         uint8_t req_type, uint8_t request, uint32_t value,
                         uint32_t index, uint32_t len, volatile uint8_t *data,
                         uint32_t tag)
{
    volatile ps2_ohci_ed_t *ed = ed_at(ED_CTRL);
    uint32_t ntd, chunk, i, tail, fm0, worst = 0, svc = 0;
    uint32_t dir_data = (req_type & USB_DIR_IN) ? TD_DIR_IN : TD_DIR_OUT;
    uint32_t dir_status = (req_type & USB_DIR_IN) ? TD_DIR_OUT : TD_DIR_IN;
    volatile uint8_t *setup;
    int r, quiet;

    ntd = 1u + (len ? (len + mps0 - 1u) / mps0 : 0u) + 1u;
    if (ntd > CTRL_TD_SLOTS) return -3;

    quiet = ctrl_list_quiet(CTRL_QUIET_FRAMES);
    if (quiet < 0) {
        ohci_release_async();
        quiet = ctrl_list_quiet(CTRL_QUIET_FRAMES);
    }

    setup = blk_bytes(PAY_CTRL(0));
    setup[0] = req_type;
    setup[1] = request;
    setup[2] = value & 0xFFu;
    setup[3] = (value >> 8) & 0xFFu;
    setup[4] = index & 0xFFu;
    setup[5] = (index >> 8) & 0xFFu;
    setup[6] = len & 0xFFu;
    setup[7] = (len >> 8) & 0xFFu;

    tail = td_after(CTRL_TD_BASE, TD_SLOTS);
    for (i = 0; i < ntd; i++) {
        volatile ps2_ohci_td_t *td = td_at(CTRL_TD_BASE + i);
        uint32_t dir = TD_DIR_SETUP, pay = 0, blen = 0;

        if (i == 0) {
            dir = TD_DIR_SETUP;
            pay = PAY_CTRL(0);
            blen = 8u;
        } else if (i < ntd - 1u) {
            uint32_t off = (i - 1u) * mps0;

            dir = dir_data;
            pay = PAY_CTRL(i);
            chunk = len - off;
            blen = chunk < mps0 ? chunk : mps0;

            for (uint32_t j = 0; j < blen; j++)
                blk_bytes(pay)[j] = (dir_data == TD_DIR_IN) ? 0u : data[off + j];
        } else {

            dir = dir_status;
        }

        td->flags = (dir << TD_DP_SHIFT) | (dir == TD_DIR_IN ? TD_R : 0u);
        td->cbp   = blen ? s_block + pay : 0u;
        td->be    = blen ? s_block + pay + blen - 1u : 0u;
        td->next  = (i + 1u < ntd) ? td_iop(CTRL_TD_BASE + i + 1u) : tail;
    }

    ed->flags = ((func_addr & 0x7Fu) << ED_FA_SHIFT) |
                (d->low_speed ? ED_S : 0u) |
                ((mps0 & 0x7Fu) << ED_MPS_SHIFT);
    ed->head  = td_iop(CTRL_TD_BASE);
    ed->tail  = tail;
    ed->next  = ed_iop(ED_CTRL);
    OHCI_SYNC();

    OHCI_REG(OHCI_REG_INTSTATUS) = OHCI_INTR_UE;      /* drop a stale fatal flag */
    OHCI_REG(OHCI_REG_CTRL_HEAD) = ed_iop(ED_CTRL);
    OHCI_REG(OHCI_REG_CMDSTATUS) = OHCI_CMD_CLF;

    fm0 = ps2_usb_frame_number();
    r = td_wait_written(CTRL_TD_BASE + ntd - 1u, tail, CTRL_WAIT_FRAMES);
    for (i = 0; i < ntd; i++) {
        uint32_t cc = td_cc(CTRL_TD_BASE + i);
        if (cc && !worst) worst = cc;

        if (td_completed(CTRL_TD_BASE + i)) svc |= 1u << i;
    }
    d->frames   = ps2_usb_frame_number() - fm0;
    d->wait_ret = r;
    d->stuck_td = td_stuck_index(ntd, tail);
    if (worst) d->cc = worst;
    {
        ps2_usb_tx_t tx;

        tx.port   = d->port;
        tx.tag    = tag;
        tx.req    = ((uint32_t)req_type << 8) | request;
        tx.ntd    = ntd;
        tx.result = r;
        tx.head   = ed->head;
        tx.done   = OHCI_REG(OHCI_REG_DONE_HEAD);
        tx.stuck  = d->stuck_td;
        tx.cc     = worst;
        tx.svc    = svc;
        tx.data0  = (ntd > 2u && (req_type & USB_DIR_IN))
                        ? le32_of(blk_bytes(PAY_CTRL(1))) : 0u;
        tx.quiet  = quiet;
        ps2_usb_log_tx(&tx);
    }
    ed_unhalt(ed);

    if (r < 0) {

        if (d->frames == 0u || r == -1) {
            s_engine_rearms++;
            ohci_rearm_engine();
        }
        return r;
    }
    if (worst) return (int)(worst + 2u);

    if ((req_type & USB_DIR_IN) && data) {

        for (i = 0; i + 2u < ntd; i++) {
            volatile uint8_t *src = blk_bytes(PAY_CTRL(i + 1u));
            uint32_t off = i * mps0;
            chunk = len - off;
            if (chunk > mps0) chunk = mps0;
            for (uint32_t j = 0; j < chunk; j++) data[off + j] = src[j];
        }
    }
    return (int)len;
}

static int cfg_parse(const uint8_t *c, uint32_t n, ps2_usb_dev_t *d)
{
    uint32_t i;
    int ep_found = 0;

    if (n < 9u || c[0] != 9u || c[1] != USB_DT_CONFIG) return 0;
    for (i = 0; i + 2u <= n; i += c[i]) {
        uint32_t bl = c[i];
        if (bl < 2u) break;
        if (c[i + 1] == USB_TYPE_INTERFACE && bl >= 9u) {

            d->is_keyboard = (c[i + 5] == 3u && c[i + 6] == 1u && c[i + 7] == 1u);
        }
        if (c[i + 1] == USB_TYPE_ENDPOINT && bl >= 7u && (c[i + 2] & 0x80u) &&
            (c[i + 3] & 3u) == 3u) {
            d->ep       = c[i + 2] & 0x0Fu;
            d->mps      = c[i + 4] | ((uint32_t)c[i + 5] << 8);
            d->interval = c[i + 6];
            ep_found = 1;
            break;
        }
    }
    return ep_found;
}

static uint32_t int_td_iop(uint32_t dev, uint32_t slot)
{
    return td_iop(INT_TD_BASE + dev * INT_TD_PER_DEV + slot);
}

static void intr_arm(uint32_t dev)
{
    intr_state_t *q = &s_intr[dev];
    uint32_t nxt = int_td_iop(dev, (q->arm + 1u) % INT_TD_PER_DEV);
    volatile ps2_ohci_td_t *td = td_at(INT_TD_BASE + dev * INT_TD_PER_DEV + q->arm);
    ps2_usb_dev_t *d = &s_devs[dev];

    td->flags = (TD_DIR_IN << TD_DP_SHIFT) | TD_R;
    td->cbp   = s_block + PAY_INT(dev, q->arm);
    td->be    = td->cbp + (d->mps ? d->mps - 1u : 7u);
    td->next  = nxt;
    ed_at(ED_INTR(dev))->tail = nxt;
    OHCI_SYNC();
    q->arm = (uint8_t)((q->arm + 1u) % INT_TD_PER_DEV);
    q->queued++;
}

static void intr_top_up(uint32_t dev)
{
    intr_state_t *q = &s_intr[dev];

    while (q->queued < INT_TD_PER_DEV - 1u) intr_arm(dev);
}

static void intr_ed_init(uint32_t dev)
{
    volatile ps2_ohci_ed_t *ed = ed_at(ED_INTR(dev));
    ps2_usb_dev_t *d = &s_devs[dev];

    ed->flags = ((d->addr & 0x7Fu) << ED_FA_SHIFT) |
                ((d->ep & 0xFu) << ED_EN_SHIFT) |
                (TD_DIR_IN << ED_D_SHIFT) |
                (d->low_speed ? ED_S : 0u) |
                (((d->mps & 0x7FFu)) << ED_MPS_SHIFT);
    ed->head = int_td_iop(dev, 0);
    ed->tail = ed->head;
    ed->next = 0;                    /* the periodic list is terminated, not cyclic */
    OHCI_SYNC();

    s_intr[dev].get = 0;
    s_intr[dev].arm = 0;
    s_intr[dev].queued = 0;
    d->step = PS2_USB_STEP_POLLING;
    d->live = 1;
}

static void periodic_install(void)
{
    volatile uint32_t *h = (volatile uint32_t *)blk_ptr(BLK_HCCA);
    uint32_t head_ed = 0;
    uint32_t prev_dev = 0xFFFFFFFFu;

    for (uint32_t i = 0; i < DEV_SLOTS; i++) {
        if (!s_devs[i].live) continue;
        if (!head_ed) head_ed = ed_iop(ED_INTR(i));
        if (prev_dev != 0xFFFFFFFFu) ed_at(ED_INTR(prev_dev))->next = ed_iop(ED_INTR(i));
        prev_dev = i;
    }

    if (prev_dev != 0xFFFFFFFFu) ed_at(ED_INTR(prev_dev))->next = 0;

    for (uint32_t n = 0; n < HCCA_INTR_WORDS; n++) h[n] = head_ed;
    OHCI_SYNC();
}

static void enumerate_port(uint32_t dev, uint32_t port)
{
    uint8_t desc[18];
    uint8_t cfg[80];
    ps2_usb_dev_t *d = &s_devs[dev];
    uint32_t mps0, total, n;
    int r;

    OHCI_REG(OHCI_REG_RHPORT1 + (port - 1u) * 4u) = OHCI_PORT_PRS;
    ohci_wait_us(20000u);                        /* spec: 10 ms reset, then recovery */
    OHCI_REG(OHCI_REG_RHPORT1 + (port - 1u) * 4u) = OHCI_PORT_PRSC;
    d->port_status = OHCI_REG(OHCI_REG_RHPORT1 + (port - 1u) * 4u);
    d->low_speed = (d->port_status & OHCI_PORT_LSDA) != 0;
    if (!(d->port_status & OHCI_PORT_PES)) return;
    d->step = PS2_USB_STEP_RESET;

    for (n = 0; n < sizeof(desc); n++) desc[n] = 0u;
    for (n = 0; n < sizeof(cfg); n++) cfg[n] = 0u;

    r = ctrl_transfer(d, 0u, MPS0_FALLBACK, USB_DIR_IN,
                      USB_REQ_GET_DESCRIPTOR, (uint32_t)USB_DT_DEVICE << 8,
                      0u, 8u, desc, PS2_TX_PLAIN);

    if (r < 8) return;
    mps0 = desc[7] ? desc[7] : MPS0_FALLBACK;
    d->step = PS2_USB_STEP_DESC0;

    if (ctrl_transfer(d, 0u, mps0, 0u, USB_REQ_SET_ADDRESS,
                      d->addr, 0u, 0u, 0, PS2_TX_SETADDR) < 0) return;
    for (n = 0; n < sizeof(desc); n++) desc[n] = 0u;
    r = ctrl_transfer(d, d->addr, mps0, USB_DIR_IN, USB_REQ_GET_DESCRIPTOR,
                      (uint32_t)USB_DT_DEVICE << 8, 0u, sizeof(desc), desc,
                      PS2_TX_READ_ADDR);
    if (r >= 8) {
        d->step = PS2_USB_STEP_ADDRESS;
        d->desc_id = (r >= 12) ? le32_of(desc + 8) : 0u;
    } else {

        for (n = 0; n < sizeof(desc); n++) desc[n] = 0u;
        r = ctrl_transfer(d, 0u, mps0, USB_DIR_IN, USB_REQ_GET_DESCRIPTOR,
                          (uint32_t)USB_DT_DEVICE << 8, 0u, sizeof(desc), desc,
                          PS2_TX_READ_AT0);
        if (r < 8) return;
        d->desc_id = (r >= 12) ? le32_of(desc + 8) : 0u;
        d->addr = 0u;
    }

    if (ctrl_transfer(d, d->addr, mps0, USB_DIR_IN,
                      USB_REQ_GET_DESCRIPTOR, (uint32_t)USB_DT_CONFIG << 8,
                      0u, 8u, cfg, PS2_TX_PLAIN) < 8) return;
    total = cfg[2] | ((uint32_t)cfg[3] << 8);
    if (!total || total > sizeof(cfg)) { d->cc = CC_DATAOVERRUN; return; }
    n = (uint32_t)ctrl_transfer(d, d->addr, mps0, USB_DIR_IN,
                                USB_REQ_GET_DESCRIPTOR, (uint32_t)USB_DT_CONFIG << 8,
                                0u, total, cfg, PS2_TX_PLAIN);
    if (n != total || !cfg_parse(cfg, n, d)) return;
    d->step = PS2_USB_STEP_CONFIG;

    if (ctrl_transfer(d, d->addr, mps0, 0u, USB_REQ_SET_CONFIGURATION,
                      1u, 0u, 0u, 0, PS2_TX_PLAIN) < 0) return;

    if (ctrl_transfer(d, d->addr, mps0, 0x21u, USB_REQ_SET_PROTOCOL,
                      0u, 0u, 0u, 0, PS2_TX_PLAIN) < 0) return;
    d->step = PS2_USB_STEP_CONFIGURED;

    if (d->addr == s_polled_addr) { d->step = PS2_USB_STEP_DUPADDR; return; }
    s_polled_addr = d->addr;

    if (ctrl_list_quiet(CTRL_QUIET_FRAMES) < 0) {
        ohci_release_async();
        ctrl_list_quiet(CTRL_QUIET_FRAMES);
    }

    intr_ed_init(dev);
    intr_top_up(dev);
}

int ps2_usb_host_start(void)
{
    volatile uint32_t *h;
    uint32_t ndp;

    if (s_verdict != PS2_OHCI_IOP_DMA) return 0;
    s_block = ps2_iopram_shadow_off();
    if (!s_block) return 0;

    for (unsigned i = 0; i < sizeof(s_devs); i++) ((uint8_t *)s_devs)[i] = 0;
    for (unsigned i = 0; i < sizeof(s_intr); i++) ((uint8_t *)s_intr)[i] = 0;
    s_live_devs = 0;
    s_engine_rearms = 0;
    s_async_releases = 0;
    s_polled_addr = ADDR_UNPOLLED;

    h = (volatile uint32_t *)blk_ptr(BLK_HCCA);
    for (uint32_t i = 0; i < HCCA_INTR_WORDS; i++) h[i] = 0u;
    h[HCCA_FRAME_WORD] = 0u;
    h[HCCA_DONE_WORD]  = 0u;

    ed_at(ED_CTRL)->head = 0u;
    ed_at(ED_CTRL)->next = ed_iop(ED_CTRL);
    OHCI_SYNC();

    OHCI_REG(OHCI_REG_HCCA) = s_block + BLK_HCCA;
    OHCI_REG(OHCI_REG_CONTROL) = OHCI_CTRL_CLE | OHCI_CTRL_PLE | OHCI_CTRL_HCFS_OPER;
    ohci_wait_us(2000u);
    s_host_up = 1;
    s_plane_stats.queue_slots = INT_TD_PER_DEV;

    uint32_t t0 = ps2_count_read();
    ndp = s_probe.rh_a & 0x1Fu;
    if (ndp > DEV_SLOTS) ndp = DEV_SLOTS;
    for (uint32_t port = 1; port <= ndp; port++) {
        uint32_t dev = port - 1u;
        if (dev >= DEV_SLOTS) break;

        s_devs[dev].port = port;
        s_devs[dev].addr = dev + 1u;
        s_devs[dev].port_status = OHCI_REG(OHCI_REG_RHPORT1 + (port - 1u) * 4u);
        enumerate_port(dev, port);
        if (s_devs[dev].live) s_live_devs++;
    }

    periodic_install();

    {
        uint32_t dt = (uint32_t)(ps2_count_read() - t0);
        s_host_us = count_running() ? dt / btron_ee_ticks_per_us() : 0u;
    }
    return (int)s_live_devs;
}

int ps2_usb_host_up(void) { return s_host_up; }

const ps2_usb_dev_t *ps2_usb_dev(int index)
{
    if (index < 0 || index >= (int)DEV_SLOTS) return 0;
    if (!s_devs[index].port) return 0;
    return &s_devs[index];
}

uint32_t ps2_usb_host_us(void) { return s_host_us; }
uint32_t ps2_usb_engine_rearms(void) { return s_engine_rearms; }
uint32_t ps2_usb_async_releases(void) { return s_async_releases; }

uint32_t ps2_usb_intr_word(int index, int which)
{
    uint32_t slot, td_i;

    if (index < 0 || index >= (int)DEV_SLOTS) return 0u;
    slot  = s_intr[index].get;          /* the head of our side: the next report due */
    td_i  = INT_TD_BASE + (uint32_t)index * INT_TD_PER_DEV + slot;

    switch (which) {
    case INTR_W_ED_HEAD:  return ed_at(ED_INTR(index))->head;
    case INTR_W_ED_TAIL:  return ed_at(ED_INTR(index))->tail;
    case INTR_W_TD_IOP:   return td_iop(td_i);
    case INTR_W_TD_NEXT:  return td_at(td_i)->next;
    case INTR_W_TD_CC:    return td_cc(td_i);
    case INTR_W_TD_CBP:   return td_at(td_i)->cbp;
    case INTR_W_PENDING:  return (uint32_t)s_intr[index].queued;
    case INTR_W_SLOT:     return slot;
    case INTR_W_ARM:      return (uint32_t)s_intr[index].arm;
    case INTR_W_BURST:    return s_intr[index].burst;
    default:              return 0u;
    }
}

static int intr_take(uint32_t dev, uint8_t out[8], uint32_t *cc_out)
{
    volatile ps2_ohci_ed_t *ed = ed_at(ED_INTR(dev));
    ps2_usb_dev_t *d = &s_devs[dev];
    intr_state_t *q = &s_intr[dev];
    uint32_t cc, cur;

    if (!q->queued) return 0;
    cur = INT_TD_BASE + dev * INT_TD_PER_DEV + q->get;

    if (!td_retired(cur, int_td_iop(dev, (q->get + 1u) % INT_TD_PER_DEV)))
        return 0;

    cc = td_cc(cur);
    d->polls++;
    if (cc) {
        d->errors++;
        d->cc = cc;
        if (d->errors > 8u) d->live = 0;      /* give the endpoint up on */
    } else {
        volatile uint8_t *src = blk_bytes(PAY_INT(dev, q->get));
        for (uint32_t i = 0; i < 8; i++) out[i] = src[i];
    }

    q->get = (uint8_t)((q->get + 1u) % INT_TD_PER_DEV);
    q->queued--;
    ed_unhalt(ed);
    if (d->live) intr_top_up(dev);
    *cc_out = cc;
    return 1;
}

static volatile int      s_plane_collects;
static pointer_slot_t    s_pointer_slot;
static pointer_snapshot_t s_consumed;
static pointer_snapshot_t s_followed;   /* visual watermark; follow never commits s_consumed */
#define PS2_BTN_EDGE_N 64u
static volatile uint8_t  s_btn_edge[PS2_BTN_EDGE_N];
static volatile uint16_t s_btn_edge_h, s_btn_edge_t;
static uint8_t           s_isr_kbd[16][8];
static volatile uint32_t s_isr_kbd_w, s_isr_kbd_r;

static void ps2_pointer_seqlock_write(int32_t dx, int32_t dy, uint8_t buttons)
{
    uint32_t seq = s_pointer_slot.seq;
    s_pointer_slot.seq = seq + 1u;
    NEXUS_BARRIER();
    s_pointer_slot.acc_dx += dx;
    s_pointer_slot.acc_dy += dy;
    s_pointer_slot.buttons = buttons;
    s_pointer_slot.present = 1;
    if (dx != 0 || dy != 0) s_pointer_slot.motion_seq++;
    NEXUS_BARRIER();
    s_pointer_slot.seq = seq + 2u;
}

static int ps2_pointer_seqlock_read(pointer_snapshot_t *snap)
{
    uint32_t s1, s2;
    do {
        s1 = s_pointer_slot.seq;
        NEXUS_BARRIER();
        snap->acc_dx     = s_pointer_slot.acc_dx;
        snap->acc_dy     = s_pointer_slot.acc_dy;
        snap->acc_wheel  = s_pointer_slot.acc_wheel;
        snap->buttons    = s_pointer_slot.buttons;
        snap->present    = s_pointer_slot.present;
        snap->motion_seq = s_pointer_slot.motion_seq;
        NEXUS_BARRIER();
        s2 = s_pointer_slot.seq;
    } while ((s1 & 1u) != 0u || s1 != s2);
    snap->seq = s1;
    return snap->present;
}

int ps2_usb_pointer_consume(int32_t *dx, int32_t *dy, uint8_t *buttons)
{
    pointer_snapshot_t snap;
    if (!ps2_pointer_seqlock_read(&snap)) {
        if (dx) *dx = 0;
        if (dy) *dy = 0;
        if (buttons) *buttons = s_consumed.buttons;
        return 0;
    }
    if (dx) *dx = snap.acc_dx - s_consumed.acc_dx;
    if (dy) *dy = snap.acc_dy - s_consumed.acc_dy;
    if (buttons) *buttons = snap.buttons;
    s_consumed = snap;
    s_followed = snap;
    return 1;
}

int ps2_usb_pointer_follow(int32_t *dx, int32_t *dy)
{
    pointer_snapshot_t snap;
    int32_t rdx, rdy;
    if (!ps2_pointer_seqlock_read(&snap)) {
        if (dx) *dx = 0;
        if (dy) *dy = 0;
        return 0;
    }

    rdx = snap.acc_dx - s_followed.acc_dx;
    rdy = snap.acc_dy - s_followed.acc_dy;
    s_followed.acc_dx = snap.acc_dx;
    s_followed.acc_dy = snap.acc_dy;
    s_followed.acc_wheel = snap.acc_wheel;
    s_followed.motion_seq = snap.motion_seq;
    if (dx) *dx = rdx;
    if (dy) *dy = rdy;
    return (rdx != 0 || rdy != 0);
}

static volatile int s_collecting;

static void ps2_usb_collect_rings(void)
{
    uint8_t report[8];
    uint32_t cc;

    if (!s_usb_available || !s_host_up || !s_plane_collects) return;
    if (s_collecting) return;
    s_collecting = 1;

    for (uint32_t dev = 0; dev < DEV_SLOTS; dev++) {
        ps2_usb_dev_t *d = &s_devs[dev];
        if (!d->live) continue;
        while (intr_take(dev, report, &cc)) {
            if (cc) continue;
            s_plane_stats.plane_reports++;
            if (d->is_keyboard || d->mps >= 8u) {
                uint32_t w = s_isr_kbd_w;
                if ((uint32_t)(w - s_isr_kbd_r) < 16u) {
                    for (int k = 0; k < 8; k++) s_isr_kbd[w & 15u][k] = report[k];
                    NEXUS_BARRIER();
                    s_isr_kbd_w = w + 1u;
                }
            } else {
                const uint8_t btns = report[0];
                const int dx = (int)(int8_t)report[1];
                const int dy = (int)(int8_t)report[2];
                s_mouse_reports++;
                if (btns != s_pointer_slot.buttons) {
                    uint16_t next = (uint16_t)((s_btn_edge_h + 1u) & (PS2_BTN_EDGE_N - 1u));
                    if (next != s_btn_edge_t) {
                        s_btn_edge[s_btn_edge_h] = btns;
                        NEXUS_BARRIER();
                        s_btn_edge_h = next;
                    }
                }
                ps2_pointer_seqlock_write((int32_t)dx, (int32_t)dy, btns);
            }
        }
    }
    s_collecting = 0;
}

static void ps2_usb_input_tick(uint32_t tick)
{
    (void)tick;
    s_plane_stats.plane_periods++;
    ps2_usb_collect_rings();
}

void ps2_usb_collect(void)
{
    ps2_usb_collect_rings();
}

static uint32_t intr_drain_device(uint32_t dev)
{
    ps2_usb_dev_t *d = &s_devs[dev];
    uint8_t report[8];
    uint32_t cc, n = 0;
    int acc_dx = 0, acc_dy = 0, have_mouse = 0;
    uint8_t cur_btns = 0;

    while (intr_take(dev, report, &cc)) {
        n++;
        if (cc) continue;
        s_plane_stats.pass_reports++;

        if (d->is_keyboard || d->mps >= 8u) {
            ps2_usb_process_keyboard_report(report);
        } else {
            const uint8_t btns = report[0];
            const int dx = (int)(int8_t)report[1];
            const int dy = (int)(int8_t)report[2];

            s_mouse_reports++;
            ps2_usb_log_mouse_raw(s_mouse_reports,
                                  (uint32_t)report[0] | ((uint32_t)report[1] << 8) |
                                  ((uint32_t)report[2] << 16) | ((uint32_t)report[3] << 24));
            if (have_mouse && btns != cur_btns) {
                ps2_usb_on_mouse(acc_dx, acc_dy, cur_btns);
                acc_dx = 0;
                acc_dy = 0;
            }
            cur_btns = btns;
            acc_dx += dx;
            acc_dy += dy;
            have_mouse = 1;
        }
    }

    if (have_mouse) {
        ps2_usb_on_mouse(acc_dx, acc_dy, cur_btns);
    }
    return n;
}

void ps2_usb_poll(void)
{
    if (!s_usb_available) return;

    if (!ps2_iopram_shadow_intact()) {
        if (!s_shadow_lost) {
            s_shadow_lost = 1;
            ps2_kprintf("[USB] IOP shadow clobbered @%u; HID skip this pass\n",
                        (unsigned)ps2_iopram_clobbered_at());
        }
        return;
    }
    s_shadow_lost = 0;
    if (!s_host_up) return;

    if (s_plane_collects) {

        ps2_usb_collect_rings();
        while (s_isr_kbd_r != s_isr_kbd_w) {
            uint8_t kb[8];
            uint32_t r = s_isr_kbd_r;
            NEXUS_BARRIER();
            for (int k = 0; k < 8; k++) kb[k] = s_isr_kbd[r & 15u][k];
            NEXUS_BARRIER();
            s_isr_kbd_r = r + 1u;
            ps2_usb_process_keyboard_report(kb);
        }
        while (s_btn_edge_t != s_btn_edge_h) {
            uint8_t b;
            NEXUS_BARRIER();
            b = s_btn_edge[s_btn_edge_t];
            s_btn_edge_t = (uint16_t)((s_btn_edge_t + 1u) & (PS2_BTN_EDGE_N - 1u));
            ps2_usb_on_mouse(0, 0, b);
        }
        {
            int32_t dx = 0, dy = 0;
            uint8_t b = 0;
            if (ps2_usb_pointer_consume(&dx, &dy, &b))
                ps2_usb_on_mouse((int)dx, (int)dy, b);
        }
    } else {
        for (uint32_t i = 0; i < DEV_SLOTS; i++) {
            uint32_t n;

            if (!s_devs[i].live) continue;
            n = intr_drain_device(i);
            if (n > s_intr[i].burst) s_intr[i].burst = n;
            if (n) ps2_usb_log_ring(i, n, s_intr[i].burst, ps2_usb_frame_number());
        }
    }

    if (!s_report_seen && (s_kbd_reports || s_mouse_reports)) {
        s_report_seen = 1;
        ps2_usb_report_landed(s_kbd_reports, s_mouse_reports);
    }
}

void ps2_usb_input_plane(int on)
{
    if (on) {
        s_btn_edge_h = s_btn_edge_t = 0;
        s_isr_kbd_w = s_isr_kbd_r = 0u;
        s_plane_collects = 1;
        ps2_irq_input_set_hook(ps2_usb_input_tick);
    } else {
        ps2_irq_input_set_hook(0);
        s_plane_collects = 0;
    }
}

const ps2_usb_plane_stats_t *ps2_usb_plane_stats(void) { return &s_plane_stats; }

uint32_t ps2_usb_hid_to_btron_key(uint8_t mod, uint8_t code)
{
    int shift = (mod & 0x22) != 0; /* Left Shift (0x02) or Right Shift (0x20) */

    if (code >= 0x04 && code <= 0x1D) {
        int is_upper = shift ^ s_caps_lock;
        char base = is_upper ? 'A' : 'a';
        return (uint32_t)(base + (code - 0x04));
    }

    if (code >= 0x1E && code <= 0x26) {
        const char *num = "123456789";
        const char *sym = "!@#$%^&*(";
        return (uint32_t)(shift ? sym[code - 0x1E] : num[code - 0x1E]);
    }

    if (code == 0x27) return shift ? ')' : '0';

    if (code == 0x28) return 0x0A;  /* Return / Enter */
    if (code == 0x29) return 0x1B;  /* Escape */
    if (code == 0x2A) return 0x08;  /* Backspace */
    if (code == 0x2B) return 0x09;  /* Tab */
    if (code == 0x2C) return ' ';   /* Space */

    if (code == 0x2D) return shift ? '_' : '-';
    if (code == 0x2E) return shift ? '+' : '=';
    if (code == 0x2F) return shift ? '{' : '[';
    if (code == 0x30) return shift ? '}' : ']';
    if (code == 0x31) return shift ? '|' : '\\';
    if (code == 0x33) return shift ? ':' : ';';
    if (code == 0x34) return shift ? '"' : '\'';
    if (code == 0x35) return shift ? '~' : '`';
    if (code == 0x36) return shift ? '<' : ',';
    if (code == 0x37) return shift ? '>' : '.';
    if (code == 0x38) return shift ? '?' : '/';

    if (code == 0x39) {
        s_caps_lock = !s_caps_lock;
        return 0;
    }

    if (code >= 0x3A && code <= 0x45) {
        return BTRON_KEY_F1 + (code - 0x3A);
    }

    if (code == 0x49) return BTRON_KEY_INSERT;
    if (code == 0x4A) return BTRON_KEY_HOME;
    if (code == 0x4B) return BTRON_KEY_PGUP;
    if (code == 0x4C) return BTRON_KEY_DELETE;
    if (code == 0x4D) return BTRON_KEY_END;
    if (code == 0x4E) return BTRON_KEY_PGDN;

    if (code == 0x4F) return BTRON_KEY_RIGHT;
    if (code == 0x50) return BTRON_KEY_LEFT;
    if (code == 0x51) return BTRON_KEY_DOWN;
    if (code == 0x52) return BTRON_KEY_UP;

    if (code == 0x54) return '/';
    if (code == 0x55) return '*';
    if (code == 0x56) return '-';
    if (code == 0x57) return '+';
    if (code == 0x58) return 0x0A; /* Keypad Enter */

    if (code >= 0x59 && code <= 0x61) {
        return (uint32_t)('1' + (code - 0x59));
    }
    if (code == 0x62) return '0';
    if (code == 0x63) return '.';

    if (code == 0x88) return BTRON_KEY_HK_TOGGLE; /* Hiragana / Katakana Toggle */
    if (code == 0x8A) return BTRON_KEY_HENKAN;    /* Henkan (Convert) */
    if (code == 0x8B) return BTRON_KEY_MUHENKAN;  /* Muhenkan (Cancel) */

    return 0;
}

void ps2_usb_process_keyboard_report(const uint8_t report[8])
{
    uint8_t mod = report[0];
    s_kbd_reports++;

    for (int i = 2; i < 8; i++) {
        uint8_t code = report[i];
        if (code == 0) continue;

        int was_down = 0;
        for (int j = 0; j < 6; j++) {
            if (s_prev_keys[j] == code) {
                was_down = 1;
                break;
            }
        }

        if (!was_down) {
            uint32_t key = ps2_usb_hid_to_btron_key(mod, code);

            ps2_usb_log_kbd(mod, code, key, s_kbd_reports);
            if (key != 0) {
                ps2_usb_on_key(key, 1, mod);
            }
        }
    }

    for (int j = 0; j < 6; j++) {
        uint8_t prev = s_prev_keys[j];
        if (prev == 0) continue;

        int is_down = 0;
        for (int i = 2; i < 8; i++) {
            if (report[i] == prev) {
                is_down = 1;
                break;
            }
        }

        if (!is_down) {
            uint32_t key = ps2_usb_hid_to_btron_key(mod, prev);
            if (key != 0) {
                ps2_usb_on_key(key, 0, mod);
            }
        }
    }

    for (int k = 0; k < 6; k++) {
        s_prev_keys[k] = report[2 + k];
    }
}

void ps2_usb_process_mouse_report(const uint8_t report[4])
{
    uint8_t buttons = report[0];
    int8_t dx = (int8_t)report[1];
    int8_t dy = (int8_t)report[2];
    s_mouse_reports++;
    ps2_usb_log_mouse_raw(s_mouse_reports,
                          (uint32_t)report[0] | ((uint32_t)report[1] << 8) |
                          ((uint32_t)report[2] << 16) | ((uint32_t)report[3] << 24));
    ps2_usb_on_mouse((int)dx, (int)dy, buttons);
}

void ps2_usb_inject_keyboard(uint8_t mod, uint8_t keycode)
{
    uint8_t report[8] = { mod, 0, keycode, 0, 0, 0, 0, 0 };
    ps2_usb_process_keyboard_report(report);

    uint8_t release_report[8] = { 0 };
    ps2_usb_process_keyboard_report(release_report);
}

void ps2_usb_inject_mouse(uint8_t buttons, int8_t dx, int8_t dy)
{
    ps2_usb_on_mouse((int)dx, (int)dy, buttons);
}

void ps2_usb_log_tx(const ps2_usb_tx_t *t)
{
#if BTRON_HID_TRACE
    ps2_kprintf("[TX] p%u t%u %04x n%u r=%d hd=%x dn=%x st=%u cc=%u sv=%x d0=%x q%d\n",
                t->port, t->tag, t->req, t->ntd, (int)t->result, t->head, t->done,
                t->stuck, t->cc, t->svc, t->data0, (int)t->quiet);
#else
    (void)t;
#endif
}

void ps2_usb_report_landed(uint32_t kbd, uint32_t mouse)
{
    ps2_kprintf("[HID] first report landed, frame 0x%04x kbd=%u mouse=%u\n",
                (unsigned int)ps2_usb_frame_number(), kbd, mouse);
}

void ps2_usb_log_kbd(uint32_t mod, uint32_t code, uint32_t key, uint32_t reports)
{
#if BTRON_HID_TRACE
    ps2_kprintf("[KBD] mod=%02x c=%02x k=%x n=%u\n", mod, code, key, reports);
#else
    (void)mod; (void)code; (void)key; (void)reports;
#endif
}

void ps2_usb_log_mouse_raw(uint32_t reports, uint32_t b3b0)
{
#if BTRON_HID_TRACE
    if (reports <= 12u || (reports & 63u) == 0) {
        ps2_kprintf("[RAW] #%u %02x %02x %02x %02x\n", (unsigned int)reports,
                    (unsigned int)(b3b0 & 0xffu),
                    (unsigned int)((b3b0 >> 8) & 0xffu),
                    (unsigned int)((b3b0 >> 16) & 0xffu),
                    (unsigned int)((b3b0 >> 24) & 0xffu));
    }
#else
    (void)reports; (void)b3b0;
#endif
}

void ps2_usb_log_ring(uint32_t dev, uint32_t got, uint32_t burst, uint32_t frame)
{
#if BTRON_HID_TRACE
    const ps2_usb_dev_t *d = ps2_usb_dev((int)dev);
    static uint32_t s_ring_rows;

    if (!d || d->is_keyboard || d->mps >= 8u) return;
    if (s_ring_rows < 12u || (s_ring_rows & 63u) == 0u) {
        ps2_kprintf("[RING] n=%u max=%u f=%u\n", (unsigned int)got,
                    (unsigned int)burst, (unsigned int)frame);
    }
    s_ring_rows++;
#else
    (void)dev; (void)got; (void)burst; (void)frame;
#endif
}

int ps2_usb_log_host(void)
{
    static const char *const steps[] = {
        "none", "reset", "desc0", "addr", "cfg", "setcfg", "poll", "dupadd"
    };
    int live = 0;

    for (int i = 0; i < 2; i++) {
        const ps2_usb_dev_t *d = ps2_usb_dev(i);
        if (!d) continue;
        if (d->live) live++;
        ps2_kprintf("[HID] p%u %-6s ep=%u mps=%u cc=%u st=%u w=%d ad=%u id=%x pl=%u er=%u\n",
                    (unsigned int)d->port,
                    steps[d->step <= 7u ? d->step : 0u],
                    (unsigned int)d->ep,
                    (unsigned int)d->mps,
                    (unsigned int)d->cc,
                    (unsigned int)d->stuck_td,
                    d->wait_ret,
                    (unsigned int)d->addr,
                    (unsigned int)d->desc_id,
                    (unsigned int)d->polls,
                    (unsigned int)d->errors);
    }
#if BTRON_HID_TRACE
    ps2_kprintf("[USB] after host: ctl=0x%x cmd=0x%x int=0x%x frm=0x%x done=0x%x rel=%u rearm=%u\n",
                ps2_usb_reg(OHCI_REG_CONTROL), ps2_usb_reg(OHCI_REG_CMDSTATUS),
                ps2_usb_reg(OHCI_REG_INTSTATUS), ps2_usb_reg(OHCI_REG_FMNUMBER),
                ps2_usb_reg(OHCI_REG_DONE_HEAD),
                ps2_usb_async_releases(), ps2_usb_engine_rearms());
#endif
    ps2_kprintf("[HID] %s, %d us, frame 0x%04x  reports kbd=%u mouse=%u\n",
                live ? "host engine up" : "no device left polling",
                (int)ps2_usb_host_us(), (unsigned int)ps2_usb_frame_number(),
                (unsigned int)ps2_usb_kbd_reports(), (unsigned int)ps2_usb_mouse_reports());
    return live;
}
