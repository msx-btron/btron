#include <drivers/broadcom/xhci.h>
#include <drivers/broadcom/usb_audio_uac1.h>
#include <btron/arm64_mem.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#if (!defined(__STDC_HOSTED__) || __STDC_HOSTED__ == 0) && defined(__aarch64__)

extern uintptr_t g_mmio_base;
extern void uart_puts(const char *s);
extern void uart_hex32(uint32_t val);
extern void fb_log(const char *msg);
extern void fb_log_hex32(uint32_t val);
extern void fb_log_hex64(uint64_t val);
extern void fb_log_dec(uint32_t val);

static inline void dsb(void) {
    __asm__ volatile("dsb sy" : : : "memory");
}

static inline uint32_t xread32(uintptr_t addr) {
    return *(volatile uint32_t *)addr;
}

static inline void xwrite32(uintptr_t addr, uint32_t val) {
    *(volatile uint32_t *)addr = val;
}

static inline void xwrite64(uintptr_t addr, uint64_t val) {
    /* 1. Try lo-hi 32-bit writes (Linux standard lo_hi_writeq) */
    *(volatile uint32_t *)addr = (uint32_t)(val & 0xFFFFFFFFULL);
    dsb();
    *(volatile uint32_t *)(addr + 4) = (uint32_t)(val >> 32);
    dsb();

    if ((*(volatile uint32_t *)addr & ~0x3Fu) == 0 && (val & ~0x3Fu) != 0) {
        *(volatile uint64_t *)addr = val;
        dsb();
    }
}

static inline __attribute__((unused)) uint64_t xread64(uintptr_t addr) {
    uint32_t lo = *(volatile uint32_t *)addr;
    uint32_t hi = *(volatile uint32_t *)(addr + 4);
    return ((uint64_t)hi << 32) | lo;
}

static inline void delay_cycles(int n) {
    while (n-- > 0) __asm__ volatile("nop");
}

static inline uint32_t systimer_clo(void) {
    return *(volatile uint32_t *)(g_mmio_base + 0x00003004UL);
}

static inline void delay_us(uint32_t us) {
    uint32_t start = systimer_clo();
    while ((uint32_t)(systimer_clo() - start) < us) { __asm__ volatile("nop"); }
}

#define XHCI_RING_SIZE          256
#define XHCI_MAX_SLOTS          8
#define XHCI_DMA_BASE           ((uintptr_t)BTRON_NOCACHE_BASE) /* 2MB uncached DMA window */

static uint64_t * const                   s_dcbaa      = (uint64_t *)(XHCI_DMA_BASE + 0x0000); /* 1KB (32 slots * 8B) */
static xhci_erst_entry_t * const          s_erst       = (xhci_erst_entry_t *)(XHCI_DMA_BASE + 0x0800); /* 64B */
static uint32_t * const                   s_input_ctx  = (uint32_t *)(XHCI_DMA_BASE + 0x1000); /* 2KB */
static volatile xhci_trb_t * const        s_cmd_ring   = (volatile xhci_trb_t *)(XHCI_DMA_BASE + 0x2000); /* 4KB (256 TRBs) */
static volatile xhci_trb_t * const        s_event_ring = (volatile xhci_trb_t *)(XHCI_DMA_BASE + 0x3000); /* 4KB (256 TRBs) */

#define DEV_CTX_BASE(slot)   ((volatile uint32_t *)(XHCI_DMA_BASE + 0x4000 + ((slot) - 1) * 0x800))
#define EP0_RING_BASE(slot)  ((volatile xhci_trb_t *)(XHCI_DMA_BASE + 0x8000 + ((slot) - 1) * 0x1000))
#define EP1_RING_BASE(slot)  ((volatile xhci_trb_t *)(XHCI_DMA_BASE + 0x10000 + ((slot) - 1) * 0x1000))
#define AUDIO_RING_BASE(slot) ((volatile xhci_trb_t *)(XHCI_DMA_BASE + 0x20000 + ((slot) - 1) * 0x1000))

#define DMA_SCRATCH_BUF      ((volatile uint8_t *)(XHCI_DMA_BASE + 0x18000)) /* 4KB scratch buffer */

#define XHCI_KBD_TRB_DEPTH 4
#define KBD_BUF(k) ((volatile usb_kbd_report_t *)(XHCI_DMA_BASE + 0x19000 + ((k) * 16)))

#define XHCI_MOUSE_TRB_DEPTH 4
#define MOUSE_BUF(mouse, trb) ((volatile uint8_t *)(XHCI_DMA_BASE + 0x1A000 + \
                              (((mouse) * XHCI_MOUSE_TRB_DEPTH + (trb)) * 64)))

static uintptr_t s_cap_base = 0;
static uintptr_t s_op_base  = 0;
static uintptr_t s_rt_base  = 0;
static uintptr_t s_db_base  = 0;
static uint32_t  s_max_ports = 0;

static uint32_t   s_cmd_enqueue_idx   = 0;
static uint32_t   s_cmd_cycle_bit     = 1;
static uint32_t   s_event_dequeue_idx = 0;
static uint32_t   s_event_cycle_bit   = 1;

#define XHCI_MAX_SLOTS 8
static uint32_t   s_ep0_enqueue_idx[XHCI_MAX_SLOTS + 1] = {0};
static uint32_t   s_ep0_cycle[XHCI_MAX_SLOTS + 1]       = {1, 1, 1, 1, 1, 1, 1, 1, 1};
static uint32_t   s_ep1_enqueue_idx[XHCI_MAX_SLOTS + 1] = {0};
static uint32_t   s_ep1_cycle[XHCI_MAX_SLOTS + 1]       = {1, 1, 1, 1, 1, 1, 1, 1, 1};
static uint32_t   s_audio_enqueue_idx[XHCI_MAX_SLOTS + 1] = {0};
static uint32_t   s_audio_cycle[XHCI_MAX_SLOTS + 1]       = {1, 1, 1, 1, 1, 1, 1, 1, 1};
static uint32_t   s_audio_dci[XHCI_MAX_SLOTS + 1]         = {0};
static int        s_audio_slot_id                         = 0;

static int s_kbd_slot_id   = 0;
static uint32_t s_kbd_mps   = 8;

#define XHCI_MAX_MICE 4
typedef struct {
    int               slot_id;
    uint32_t          mps;
    volatile uint8_t *buf[XHCI_MOUSE_TRB_DEPTH];
    uint8_t           proto_mode; /* 0 = auto-detect, 1 = Boot Protocol (8-bit), 2 = Report ID 1 (16-bit) */
} xhci_mouse_t;

static xhci_mouse_t s_mice[XHCI_MAX_MICE];
static int          s_num_mice = 0;

#define XHCI_KBD_QUEUE_SIZE 32
#define XHCI_KBD_QUEUE_MASK (XHCI_KBD_QUEUE_SIZE - 1)
static usb_kbd_report_t s_kbd_queue[XHCI_KBD_QUEUE_SIZE];
static volatile uint32_t s_kbd_q_head = 0;
static volatile uint32_t s_kbd_q_tail = 0;
static volatile uint32_t s_kbd_dropped = 0;

#define XHCI_MOUSE_QUEUE_SIZE 32
#define XHCI_MOUSE_QUEUE_MASK (XHCI_MOUSE_QUEUE_SIZE - 1)
static usb_mouse_report_t s_mouse_queue[XHCI_MOUSE_QUEUE_SIZE];
static volatile uint32_t s_mouse_q_head = 0;
static volatile uint32_t s_mouse_q_tail = 0;
static volatile uint32_t s_mouse_dropped = 0;

static void xhci_decode_mouse_report(xhci_mouse_t *mouse, const volatile uint8_t *raw,
                                     uint32_t transferred, usb_mouse_report_t *out) {
    if (!mouse || !raw || !out) return;

    if (mouse->proto_mode == 0 && raw[0] == 0x01 && transferred >= 6) {
        mouse->proto_mode = 2; /* Report ID 1 (16-bit deltas) */
    }

    if (mouse->proto_mode == 2 || (mouse->proto_mode == 0 && raw[0] == 0x01 && transferred >= 6)) {

        if (transferred >= 6) {
            out->buttons = raw[1] & 0x07;

            int16_t x16 = (int16_t)((uint16_t)raw[2] | ((uint16_t)raw[3] << 8));
            int16_t y16 = (int16_t)((uint16_t)raw[4] | ((uint16_t)raw[5] << 8));

            /* Clamp deltas to ±512 */
            if (x16 > 512) x16 = 512;
            if (x16 < -512) x16 = -512;
            if (y16 > 512) y16 = 512;
            if (y16 < -512) y16 = -512;

            out->dx = x16;
            out->dy = y16;
            out->wheel = (transferred >= 7) ? (int16_t)(int8_t)raw[6] : 0;
            return;
        }
    }

    out->buttons = raw[0] & 0x07;
    out->dx      = (int16_t)(int8_t)raw[1];
    out->dy      = (int16_t)(int8_t)raw[2];
    out->wheel   = (transferred >= 4) ? (int16_t)(int8_t)raw[3] : 0;
}

static void xhci_queue_ep1_transfer(uint32_t slot_id, uintptr_t buf_addr, uint32_t len);

static volatile uint8_t *xhci_ep1_event_buffer(uint32_t slot_id, uint64_t event_param) {
    volatile xhci_trb_t *ring;
    uintptr_t trb_addr, ring_start, ring_end;

    if (slot_id == 0 || slot_id > XHCI_MAX_SLOTS) return NULL;
    ring = EP1_RING_BASE(slot_id);
    trb_addr = (uintptr_t)(event_param & ~0xFULL);
    ring_start = (uintptr_t)ring;
    ring_end = ring_start + (XHCI_RING_SIZE - 1) * sizeof(*ring);
    if (trb_addr < ring_start || trb_addr >= ring_end ||
        ((trb_addr - ring_start) % sizeof(*ring)) != 0) return NULL;
    return (volatile uint8_t *)(uintptr_t)((volatile xhci_trb_t *)trb_addr)->param;
}

static void xhci_handle_transfer_event(uint32_t ev_slot, uint32_t ev_epid, uint32_t ev_code,
                                       uint32_t ev_status, uint64_t ev_param) {
    if (s_audio_slot_id != 0 && ev_slot == (uint32_t)s_audio_slot_id) {
        extern void usb_audio_uac1_on_transfer_complete(void);
        usb_audio_uac1_on_transfer_complete();
        return;
    }

    if (ev_slot == (uint32_t)s_kbd_slot_id && ev_epid == 3) {
        volatile uint8_t *kbuf = xhci_ep1_event_buffer(ev_slot, ev_param);
        if (!kbuf) return; /* Never recycle an ambiguous DMA buffer. */
        if (ev_code == 1 || ev_code == 13 /* Success or Short Packet */) {
            uint32_t next_tail = (s_kbd_q_tail + 1) & XHCI_KBD_QUEUE_MASK;
            if (next_tail != s_kbd_q_head) {
                s_kbd_queue[s_kbd_q_tail] = *(volatile usb_kbd_report_t *)kbuf;
                dsb();
                s_kbd_q_tail = next_tail;
            } else {
                s_kbd_dropped++;
            }
        }
        xhci_queue_ep1_transfer(s_kbd_slot_id, (uintptr_t)kbuf, s_kbd_mps);
        return;
    }

    /* Check all registered mice */
    for (int m = 0; m < s_num_mice; m++) {
        if (ev_slot == (uint32_t)s_mice[m].slot_id && ev_epid == 3) {
            volatile uint8_t *buf = xhci_ep1_event_buffer(ev_slot, ev_param);
            if (!buf) return; /* Never recycle an ambiguous DMA buffer. */
            if (ev_code == 1 || ev_code == 13) {
                uint32_t rem = ev_status & 0xFFFFFF;
                uint32_t transferred = (rem <= s_mice[m].mps) ? (s_mice[m].mps - rem) : s_mice[m].mps;
                if (transferred == 0) transferred = s_mice[m].mps;

                usb_mouse_report_t temp_rep = {0};
                xhci_decode_mouse_report(&s_mice[m], buf, transferred, &temp_rep);

                for (uint32_t b = 0; b < s_mice[m].mps; b++) {
                    buf[b] = 0;
                }
                dsb();

                uint32_t next_tail = (s_mouse_q_tail + 1) & XHCI_MOUSE_QUEUE_MASK;
                if (next_tail != s_mouse_q_head) {
                    s_mouse_queue[s_mouse_q_tail] = temp_rep;
                    dsb();
                    s_mouse_q_tail = next_tail;
                } else {
                    s_mouse_dropped++;
                }
            }

            xhci_queue_ep1_transfer(s_mice[m].slot_id, (uintptr_t)buf, s_mice[m].mps);
            return;
        }
    }
}

static inline void xhci_ring_doorbell(uint32_t slot_id, uint32_t target) {
    dsb();
    xwrite32(s_db_base + (slot_id * 4), target);
    dsb();
}

static int xhci_cmd_submit(uint64_t param, uint32_t status, uint32_t trb_type, uint32_t slot_id, uint32_t *out_slot_id) {
    uint32_t idx = s_cmd_enqueue_idx;
    uint32_t cycle = s_cmd_cycle_bit;

    s_cmd_ring[idx].param   = param;
    s_cmd_ring[idx].status  = status;
    s_cmd_ring[idx].control = (trb_type << 10) | (slot_id << 24) | cycle;
    dsb();

    s_cmd_enqueue_idx++;
    if (s_cmd_enqueue_idx >= (XHCI_RING_SIZE - 1)) {
        s_cmd_ring[s_cmd_enqueue_idx].param   = (uint64_t)(uintptr_t)s_cmd_ring;
        s_cmd_ring[s_cmd_enqueue_idx].status  = 0;
        s_cmd_ring[s_cmd_enqueue_idx].control = (XHCI_TRB_LINK << 10) | (1u << 1) | cycle;
        s_cmd_enqueue_idx = 0;
        s_cmd_cycle_bit ^= 1;
    }

    /* Ring Host Controller Command Doorbell (Slot 0, Target 0) */
    xhci_ring_doorbell(0, 0);

    const uint32_t cmd_deadline = systimer_clo() + 50000u;
    for (;;) {
        uint32_t ev_idx = s_event_dequeue_idx;
        uint32_t ev_ctrl = s_event_ring[ev_idx].control;
        uint32_t ev_cycle = ev_ctrl & 1;

        if (ev_cycle == s_event_cycle_bit) {
            uint32_t ev_type = (ev_ctrl >> 10) & 0x3F;
            uint32_t ev_slot = (ev_ctrl >> 24) & 0xFF;
            uint32_t ev_epid = (ev_ctrl >> 16) & 0x1F;
            uint32_t ev_status = s_event_ring[ev_idx].status;
            uint64_t ev_param = s_event_ring[ev_idx].param;
            uint32_t ev_completion_code = (ev_status >> 24) & 0xFF;

            /* Advance Event Dequeue */
            s_event_dequeue_idx++;
            if (s_event_dequeue_idx >= XHCI_RING_SIZE) {
                s_event_dequeue_idx = 0;
                s_event_cycle_bit ^= 1;
            }

            uintptr_t ir0 = s_rt_base + 0x20;
            xwrite64(ir0 + XHCI_IR_ERDP,
                     ((uint64_t)(uintptr_t)&s_event_ring[s_event_dequeue_idx] & ~0xFULL) | (1u << 3 /* EHB */));
            dsb();

            if (ev_type == XHCI_TRB_EVT_CMD_COMPL) {
                if (out_slot_id) *out_slot_id = ev_slot;
                return (ev_completion_code == 1 /* Success */) ? 0 : (int)ev_completion_code;
            } else if (ev_type == XHCI_TRB_EVT_TRANSFER) {
                xhci_handle_transfer_event(ev_slot, ev_epid, ev_completion_code, ev_status, ev_param);
            }
        }
        delay_cycles(20);
        if ((int32_t)(cmd_deadline - systimer_clo()) <= 0) break;
    }

    uint32_t sts = xread32(s_op_base + XHCI_OP_USBSTS);
    fb_log("[XHCI] CMD Timeout! USBSTS=");
    fb_log_hex32(sts);
    fb_log("\n");
    return -1;
}

static int xhci_ep0_control_transfer(uint32_t slot_id, uint8_t bmRequestType, uint8_t bRequest,
                                     uint16_t wValue, uint16_t wIndex, uint16_t wLength,
                                     void *data_buf)
{
    if (slot_id == 0 || slot_id > XHCI_MAX_SLOTS) return -1;
    volatile xhci_trb_t *ring = EP0_RING_BASE(slot_id);
    uint32_t idx = s_ep0_enqueue_idx[slot_id];
    uint32_t cycle = s_ep0_cycle[slot_id];

    uint32_t trt = 0;
    if (wLength > 0) {
        trt = (bmRequestType & 0x80) ? 3 : 2; /* 3=IN, 2=OUT */
        if (!(bmRequestType & 0x80) && data_buf) {
            uint8_t *src = (uint8_t *)data_buf;
            for (uint32_t i = 0; i < wLength; i++) {
                DMA_SCRATCH_BUF[i] = src[i];
            }
        }
    }

    /* 1. Setup Stage TRB */
    ring[idx].param = (uint64_t)bmRequestType |
                      ((uint64_t)bRequest << 8) |
                      ((uint64_t)wValue << 16) |
                      ((uint64_t)wIndex << 32) |
                      ((uint64_t)wLength << 48);
    ring[idx].status = 8;
    ring[idx].control = (XHCI_TRB_SETUP_STAGE << 10) | (1u << 6 /* IDT */) | (trt << 16) | cycle;
    idx++;

    /* 2. Data Stage TRB (if wLength > 0) */
    if (wLength > 0) {
        ring[idx].param = (uint64_t)(uintptr_t)DMA_SCRATCH_BUF;
        ring[idx].status = wLength;
        ring[idx].control = (XHCI_TRB_DATA_STAGE << 10) |
                            ((bmRequestType & 0x80) ? (1u << 16 /* DIR=IN */) : 0) |
                            cycle;
        idx++;
    }

    /* 3. Status Stage TRB */
    ring[idx].param = 0;
    ring[idx].status = 0;
    ring[idx].control = (XHCI_TRB_STATUS_STAGE << 10) |
                        ((bmRequestType & 0x80) ? 0 : (1u << 16 /* DIR=IN */)) |
                        (1u << 5 /* IOC */) | cycle;
    idx++;

    if (idx >= (XHCI_RING_SIZE - 4)) {
        ring[idx].param = (uint64_t)(uintptr_t)ring;
        ring[idx].status = 0;
        ring[idx].control = (XHCI_TRB_LINK << 10) | (1u << 1 /* TC */) | cycle;
        idx = 0;
        cycle ^= 1;
    }
    s_ep0_enqueue_idx[slot_id] = idx;
    s_ep0_cycle[slot_id] = cycle;
    dsb();

    /* Ring EP0 Doorbell (Target = 1) */
    xhci_ring_doorbell(slot_id, 1);

    /* Poll Event Ring for Transfer Completion Event */
    const uint32_t ep0_deadline = systimer_clo() + 100000u;
    for (;;) {
        uint32_t ev_idx = s_event_dequeue_idx;
        uint32_t ev_ctrl = s_event_ring[ev_idx].control;
        if ((ev_ctrl & 1) == s_event_cycle_bit) {
            uint32_t ev_type = (ev_ctrl >> 10) & 0x3F;
            uint32_t ev_slot = (ev_ctrl >> 24) & 0xFF;
            uint32_t ev_epid = (ev_ctrl >> 16) & 0x1F;
            uint32_t ev_status = s_event_ring[ev_idx].status;
            uint64_t ev_param = s_event_ring[ev_idx].param;
            uint32_t ev_code = (ev_status >> 24) & 0xFF;

            s_event_dequeue_idx++;
            if (s_event_dequeue_idx >= XHCI_RING_SIZE) {
                s_event_dequeue_idx = 0;
                s_event_cycle_bit ^= 1;
            }

            uintptr_t ir0 = s_rt_base + 0x20;
            xwrite64(ir0 + XHCI_IR_ERDP,
                     ((uint64_t)(uintptr_t)&s_event_ring[s_event_dequeue_idx] & ~0xFULL) | (1u << 3 /* EHB */));
            dsb();

            if (ev_type == XHCI_TRB_EVT_TRANSFER && ev_slot == slot_id && ev_epid == 1) {
                if (ev_code == 1 || ev_code == 13 /* Success or Short Packet */) {
                    if ((bmRequestType & 0x80) && wLength > 0 && data_buf) {
                        uint8_t *dst = (uint8_t *)data_buf;
                        for (uint32_t i = 0; i < wLength; i++) {
                            dst[i] = DMA_SCRATCH_BUF[i];
                        }
                    }
                    return 0;
                }
                fb_log("[XHCI] EP0 Transfer Error Code=");
                fb_log_dec(ev_code);
                fb_log("\n");
                return (int)ev_code;
            } else if (ev_type == XHCI_TRB_EVT_TRANSFER) {
                xhci_handle_transfer_event(ev_slot, ev_epid, ev_code, ev_status, ev_param);
            } else {
                fb_log("[XHCI] EP0 Evt (Type=");
                fb_log_dec(ev_type);
                fb_log(" Slot=");
                fb_log_dec(ev_slot);
                fb_log(" EP=");
                fb_log_dec(ev_epid);
                fb_log(" Code=");
                fb_log_dec(ev_code);
                fb_log(")\n");
            }
        }
        delay_cycles(20);
        if ((int32_t)(ep0_deadline - systimer_clo()) <= 0) break;
    }

    uint32_t sts = xread32(s_op_base + XHCI_OP_USBSTS);
    fb_log("[XHCI] EP0 Timeout! USBSTS=");
    fb_log_hex32(sts);
    fb_log("\n");
    return -1;
}

static int xhci_address_device(uint32_t slot_id, uint32_t root_port, uint32_t speed,
                               bool is_split, uint32_t hub_slot, uint32_t hub_port,
                               uint32_t max_packet_size)
{
    if (slot_id == 0 || slot_id > XHCI_MAX_SLOTS) return -1;

    /* Zero 2KB Input Context */
    for (int i = 0; i < 2048 / 4; i++) {
        s_input_ctx[i] = 0;
    }

    /* Zero Device Context for this slot */
    volatile uint32_t *dev_ctx = DEV_CTX_BASE(slot_id);
    for (int i = 0; i < 1024 / 4; i++) {
        dev_ctx[i] = 0;
    }

    /* Zero EP0 ring */
    volatile xhci_trb_t *ep0_ring = EP0_RING_BASE(slot_id);
    for (int i = 0; i < XHCI_RING_SIZE; i++) {
        ep0_ring[i].param = 0;
        ep0_ring[i].status = 0;
        ep0_ring[i].control = 0;
    }
    s_ep0_enqueue_idx[slot_id] = 0;
    s_ep0_cycle[slot_id] = 1;

    /* Zero EP1 ring and pre-initialize static Link TRB at ring boundary */
    volatile xhci_trb_t *ep1_ring = EP1_RING_BASE(slot_id);
    for (int i = 0; i < XHCI_RING_SIZE; i++) {
        ep1_ring[i].param = 0;
        ep1_ring[i].status = 0;
        ep1_ring[i].control = 0;
    }
    ep1_ring[XHCI_RING_SIZE - 1].param = (uint64_t)(uintptr_t)ep1_ring;
    ep1_ring[XHCI_RING_SIZE - 1].status = 0;
    ep1_ring[XHCI_RING_SIZE - 1].control = (XHCI_TRB_LINK << 10) | (1u << 1 /* TC */) | 1u;
    s_ep1_enqueue_idx[slot_id] = 0;
    s_ep1_cycle[slot_id] = 1;

    /* 1. Input Control Context (offset 0) */
    s_input_ctx[0] = 0;                       /* Drop flags */
    s_input_ctx[1] = (1u << 0) | (1u << 1);  /* Add flags: A0 (Slot) + A1 (EP0) */

    s_input_ctx[8]  = ((speed & 0xF) << 20) | (1u << 27 /* Context Entries = 1 */);
    s_input_ctx[9]  = (root_port & 0xFF) << 16;
    s_input_ctx[10] = is_split ? ((hub_slot & 0xFF) | ((hub_port & 0xFF) << 8)) : 0;
    s_input_ctx[11] = 0;

    /* 3. EP0 Context (offset 0x40 = index 16 in 32-bit words) */
    s_input_ctx[16] = 0; /* ep_info1 */
    s_input_ctx[17] = (3u << 1 /* CErr=3 */) | (4u << 3 /* EP Type = 4 Control */) | ((max_packet_size & 0xFFFF) << 16);
    s_input_ctx[18] = (uint32_t)(uintptr_t)ep0_ring | 1u /* DCS = 1 */;
    s_input_ctx[19] = (uint32_t)((uint64_t)(uintptr_t)ep0_ring >> 32);
    s_input_ctx[20] = 8; /* Average TRB Length = 8 */

    /* Set DCBAA[slot_id] */
    s_dcbaa[slot_id] = (uint64_t)(uintptr_t)dev_ctx;
    dsb();

    /* Submit Address Device Command */
    int ret = xhci_cmd_submit((uint64_t)(uintptr_t)s_input_ctx, 0, XHCI_TRB_ADDRESS_DEV, slot_id, NULL);
    return ret;
}

static int xhci_evaluate_hub_context(uint32_t slot_id, uint32_t num_ports) {
    if (slot_id == 0 || slot_id > XHCI_MAX_SLOTS) return -1;

    for (int i = 0; i < 2048 / 4; i++) {
        s_input_ctx[i] = 0;
    }

    s_input_ctx[0] = 0;
    s_input_ctx[1] = (1u << 0); /* Add Slot Context */

    volatile uint32_t *dev_ctx = DEV_CTX_BASE(slot_id);
    for (int i = 0; i < 8; i++) {
        s_input_ctx[8 + i] = dev_ctx[i];
    }
    s_input_ctx[8] |= (1u << 26); /* Hub = 1 */
    s_input_ctx[9] = (s_input_ctx[9] & ~(0xFFu << 24)) | ((num_ports & 0xFF) << 24);
    dsb();

    int ret = xhci_cmd_submit((uint64_t)(uintptr_t)s_input_ctx, 0, XHCI_TRB_EVAL_CTX, slot_id, NULL);
    return ret;
}

static int xhci_evaluate_ep0_max_packet(uint32_t slot_id, uint32_t max_p) {
    if (slot_id == 0 || slot_id > XHCI_MAX_SLOTS) return -1;

    for (int i = 0; i < 2048 / 4; i++) {
        s_input_ctx[i] = 0;
    }

    s_input_ctx[0] = 0;
    s_input_ctx[1] = (1u << 0) | (1u << 1); /* Add Slot Context (A0) + EP0 Context (A1) */

    volatile uint32_t *dev_ctx = DEV_CTX_BASE(slot_id);
    /* In Device Context, Slot context is at index 0..7 */
    for (int i = 0; i < 8; i++) {
        s_input_ctx[8 + i] = dev_ctx[i];
    }
    /* In Device Context, EP0 context is at offset 0x20 = index 8..15 */
    for (int i = 0; i < 8; i++) {
        s_input_ctx[16 + i] = dev_ctx[8 + i];
    }
    s_input_ctx[17] = (s_input_ctx[17] & ~(0xFFFFu << 16)) | ((max_p & 0xFFFF) << 16);
    dsb();

    int ret = xhci_cmd_submit((uint64_t)(uintptr_t)s_input_ctx, 0, XHCI_TRB_EVAL_CTX, slot_id, NULL);
    return ret;
}

static int xhci_configure_hid_endpoint(uint32_t slot_id, uint32_t speed, uint32_t interval, uint32_t max_packet_size) {
    if (slot_id == 0 || slot_id > XHCI_MAX_SLOTS) return -1;

    for (int i = 0; i < 2048 / 4; i++) {
        s_input_ctx[i] = 0;
    }

    s_input_ctx[0] = 0;                       /* Drop flags */
    s_input_ctx[1] = (1u << 0) | (1u << 3);  /* Add flags: A0 (Slot) + A3 (EP1 IN) */

    volatile uint32_t *dev_ctx = DEV_CTX_BASE(slot_id);
    for (int i = 0; i < 8; i++) {
        s_input_ctx[8 + i] = dev_ctx[i];
    }
    s_input_ctx[8] = (s_input_ctx[8] & ~(0x1Fu << 27)) | (3u << 27 /* Context Entries = 3 */);

    volatile xhci_trb_t *ep1_ring = EP1_RING_BASE(slot_id);
    s_input_ctx[32] = (interval & 0xFF) << 16; /* Interval in frames/ms */
    s_input_ctx[33] = (3u << 1 /* CErr=3 */) | (7u << 3 /* EP Type = 7 Interrupt IN */) | ((max_packet_size & 0xFFFF) << 16);
    s_input_ctx[34] = (uint32_t)(uintptr_t)ep1_ring | 1u /* DCS = 1 */;
    s_input_ctx[35] = (uint32_t)((uint64_t)(uintptr_t)ep1_ring >> 32);
    uint32_t payload = (max_packet_size > 0) ? max_packet_size : 8;
    s_input_ctx[36] = (payload & 0xFFFF) | ((payload & 0xFFFF) << 16); /* Average TRB Length, Max ESIT Payload */
    dsb();

    int ret = xhci_cmd_submit((uint64_t)(uintptr_t)s_input_ctx, 0, XHCI_TRB_CONFIG_EP, slot_id, NULL);
    return ret;
}

static void xhci_queue_ep1_transfer(uint32_t slot_id, uintptr_t buf_addr, uint32_t len) {
    if (slot_id == 0 || slot_id > XHCI_MAX_SLOTS) return;
    volatile xhci_trb_t *ring = EP1_RING_BASE(slot_id);
    uint32_t idx = s_ep1_enqueue_idx[slot_id];
    uint32_t cycle = s_ep1_cycle[slot_id];

    ring[idx].param = (uint64_t)buf_addr;
    ring[idx].status = len; /* TD Size = 0 for single-TRB TD */
    ring[idx].control = (XHCI_TRB_NORMAL << 10) | (1u << 5 /* IOC */) | (1u << 2 /* ISP */) | cycle;
    dsb();

    idx++;
    if (idx >= (XHCI_RING_SIZE - 1)) {
        ring[idx].param = (uint64_t)(uintptr_t)ring;
        ring[idx].status = 0;
        ring[idx].control = (XHCI_TRB_LINK << 10) | (1u << 1 /* TC */) | cycle;
        dsb();
        idx = 0;
        cycle ^= 1;
    }
    s_ep1_enqueue_idx[slot_id] = idx;
    s_ep1_cycle[slot_id] = cycle;

    /* Ring Doorbell for EP1 IN (Target = 3) */
    xhci_ring_doorbell(slot_id, 3);
}

int xhci_control_transfer(uint32_t slot_id, uint8_t bmRequestType, uint8_t bRequest,
                           uint16_t wValue, uint16_t wIndex, uint16_t wLength, void *data_buf) {
    return xhci_ep0_control_transfer(slot_id, bmRequestType, bRequest, wValue, wIndex, wLength, data_buf);
}

int xhci_configure_audio_endpoint(uint32_t slot_id, uint8_t ep_addr, uint32_t max_packet_size, uint32_t interval) {
    if (slot_id == 0 || slot_id > XHCI_MAX_SLOTS) return -1;
    uint32_t ep_num = ep_addr & 0x0Fu;
    uint32_t is_in = (ep_addr & 0x80u) ? 1u : 0u;
    uint32_t dci = (ep_num * 2u) + is_in;
    if (dci == 0 || dci > 31) return -1;

    s_audio_dci[slot_id] = dci;
    s_audio_slot_id = slot_id;
    s_audio_enqueue_idx[slot_id] = 0;
    s_audio_cycle[slot_id] = 1;

    for (int i = 0; i < 2048 / 4; i++) {
        s_input_ctx[i] = 0;
    }

    s_input_ctx[0] = 0;                        /* Drop flags */
    s_input_ctx[1] = (1u << 0) | (1u << dci);  /* Add flags: Slot + EP DCI */

    volatile uint32_t *dev_ctx = DEV_CTX_BASE(slot_id);
    for (int i = 0; i < 8; i++) {
        s_input_ctx[8 + i] = dev_ctx[i];
    }
    uint32_t cur_entries = (s_input_ctx[8] >> 27) & 0x1Fu;
    if (cur_entries < dci) {
        s_input_ctx[8] = (s_input_ctx[8] & ~(0x1Fu << 27)) | (dci << 27);
    }

    uint32_t ep_ctx_idx = (dci + 1) * 8;
    volatile xhci_trb_t *audio_ring = AUDIO_RING_BASE(slot_id);

    for (int t = 0; t < XHCI_RING_SIZE; t++) {
        audio_ring[t].param = 0;
        audio_ring[t].status = 0;
        audio_ring[t].control = 0;
    }

    uint32_t ep_interval = (interval > 0) ? interval : 3;
    uint32_t ep_type = is_in ? 5u : 1u; /* 1 = Isoch OUT, 5 = Isoch IN */
    s_input_ctx[ep_ctx_idx + 0] = (ep_interval & 0xFFu) << 16;
    s_input_ctx[ep_ctx_idx + 1] = (0u << 1 /* CErr=0 */) | (ep_type << 3) | ((max_packet_size & 0xFFFFu) << 16);
    s_input_ctx[ep_ctx_idx + 2] = (uint32_t)(uintptr_t)audio_ring | 1u /* DCS=1 */;
    s_input_ctx[ep_ctx_idx + 3] = (uint32_t)((uint64_t)(uintptr_t)audio_ring >> 32);
    uint32_t payload = (max_packet_size > 0) ? max_packet_size : 192;
    s_input_ctx[ep_ctx_idx + 4] = (payload & 0xFFFFu) | ((payload & 0xFFFFu) << 16);
    dsb();

    return xhci_cmd_submit((uint64_t)(uintptr_t)s_input_ctx, 0, XHCI_TRB_CONFIG_EP, slot_id, NULL);
}

int xhci_queue_audio_isoch_transfer(uint32_t slot_id, uint8_t ep_addr, uintptr_t buf_phys, uint32_t length) {
    (void)ep_addr;
    if (slot_id == 0 || slot_id > XHCI_MAX_SLOTS) return -1;
    uint32_t dci = s_audio_dci[slot_id];
    if (dci == 0) return -1;

    volatile xhci_trb_t *ring = AUDIO_RING_BASE(slot_id);
    uint32_t idx = s_audio_enqueue_idx[slot_id];
    uint32_t cycle = s_audio_cycle[slot_id];

    ring[idx].param = (uint64_t)buf_phys;
    ring[idx].status = length;
    /* XHCI_TRB_ISOCH = 10, SIA (bit 31) = Start Isoch ASAP, IOC (bit 5) */
    ring[idx].control = (XHCI_TRB_ISOCH << 10) | (1u << 31 /* SIA */) | (1u << 5 /* IOC */) | cycle;
    dsb();

    idx++;
    if (idx >= (XHCI_RING_SIZE - 1)) {
        ring[idx].param = (uint64_t)(uintptr_t)ring;
        ring[idx].status = 0;
        ring[idx].control = (XHCI_TRB_LINK << 10) | (1u << 1 /* TC */) | cycle;
        dsb();
        idx = 0;
        cycle ^= 1;
    }

    s_audio_enqueue_idx[slot_id] = idx;
    s_audio_cycle[slot_id] = cycle;

    xhci_ring_doorbell(slot_id, dci);
    return 0;
}

static void xhci_hub_fail(const char *step, int ret) {
    if (ret == 0) return;
    fb_log("[XHCI] hub ");
    fb_log(step);
    fb_log(" ret=");
    fb_log_dec((uint32_t)ret);
    fb_log("\n");
}

int xhci_init(uintptr_t mmio_base) {
    if (!mmio_base) {
        return -1;
    }

    uint32_t t_xhci = systimer_clo();
    uint32_t hub_wait_us = 0;

    s_cap_base = mmio_base;
    uint32_t cap_reg0 = xread32(s_cap_base);

    if (cap_reg0 == 0xFFFFFFFF || cap_reg0 == 0xDEADDEAD) {
        fb_log("[XHCI] VL805 at base 0x600000000 is not responding (reg0=");
        fb_log_hex32(cap_reg0);
        fb_log("): outbound PCIe window dead\n");
        return -1;
    }

    uint32_t caplen = cap_reg0 & 0xFF;
    if (caplen < 0x20 || caplen >= 0xFF) {
        fb_log("[XHCI] Invalid CAPLEN=");
        fb_log_dec(caplen);
        fb_log("\n");
        return -1;
    }

    s_op_base = s_cap_base + caplen;

    uint32_t dboff = xread32(s_cap_base + 0x14) & ~3u;
    uint32_t rtsoff = xread32(s_cap_base + 0x18) & ~0x1Fu;
    s_db_base = s_cap_base + dboff;
    s_rt_base = s_cap_base + rtsoff;

    uint32_t hcsparams1 = xread32(s_cap_base + 0x04);
    s_max_ports = (hcsparams1 >> 24) & 0xFF;

    fb_log("[XHCI] VL805 host: reg0=");
    fb_log_hex32(cap_reg0);
    fb_log(" caplen=");
    fb_log_dec(caplen);
    fb_log(" ports=");
    fb_log_dec(s_max_ports);
    fb_log("\n");

    s_kbd_slot_id = 0;
    s_kbd_mps = 8;
    s_audio_slot_id = 0;
    for (int i = 0; i <= XHCI_MAX_SLOTS; i++) {
        s_audio_enqueue_idx[i] = 0;
        s_audio_cycle[i] = 1;
        s_audio_dci[i] = 0;
    }
    usb_audio_uac1_init();
    for (int i = 0; i < XHCI_MAX_MICE; i++) {
        s_mice[i].slot_id = 0;
        s_mice[i].mps = 0;
        for (int b = 0; b < XHCI_MOUSE_TRB_DEPTH; b++) s_mice[i].buf[b] = NULL;
        s_mice[i].proto_mode = 0;
    }
    s_num_mice = 0;
    s_kbd_q_head = 0;
    s_kbd_q_tail = 0;
    s_kbd_dropped = 0;
    s_mouse_q_head = 0;
    s_mouse_q_tail = 0;
    s_mouse_dropped = 0;

    /* 1. Stop Controller */
    uint32_t cmd = xread32(s_op_base + XHCI_OP_USBCMD);
    cmd &= ~XHCI_CMD_RS;
    xwrite32(s_op_base + XHCI_OP_USBCMD, cmd);
    dsb();

    for (uint32_t dl = systimer_clo() + 100000u;
         !(xread32(s_op_base + XHCI_OP_USBSTS) & XHCI_STS_HCH);) {
        if ((int32_t)(dl - systimer_clo()) <= 0) break;
        delay_us(1);
    }

    /* 2. Reset Controller */
    xwrite32(s_op_base + XHCI_OP_USBCMD, XHCI_CMD_HCRST);
    dsb();

    for (uint32_t dl = systimer_clo() + 100000u;
         xread32(s_op_base + XHCI_OP_USBCMD) & XHCI_CMD_HCRST;) {
        if ((int32_t)(dl - systimer_clo()) <= 0) break;
        delay_us(1);
    }
    for (uint32_t dl = systimer_clo() + 100000u;
         xread32(s_op_base + XHCI_OP_USBSTS) & XHCI_STS_CNR;) {
        if ((int32_t)(dl - systimer_clo()) <= 0) break;
        delay_us(1);
    }

    /* 3. Program Maximum Device Slots */
    xwrite32(s_op_base + XHCI_OP_CONFIG, XHCI_MAX_SLOTS);
    dsb();

    uint32_t t_zero = systimer_clo();
    volatile uint32_t *dma_words = (volatile uint32_t *)XHCI_DMA_BASE;
    for (uint32_t i = 0; i < 0x40000 / 4; i++) {
        dma_words[i] = 0;
    }
    uint32_t zero_us = (uint32_t)(systimer_clo() - t_zero);

    uint32_t hcsparams2 = xread32(s_cap_base + 0x08);
    uint32_t max_scratchpad = (hcsparams2 >> 27) & 0x1F;
    if (max_scratchpad > 32) max_scratchpad = 32;

    if (max_scratchpad > 0) {
        uint64_t *scratch_array = (uint64_t *)(XHCI_DMA_BASE + 0x40000);
        uintptr_t scratch_pages = (uintptr_t)(XHCI_DMA_BASE + 0x50000);
        for (uint32_t i = 0; i < max_scratchpad; i++) {
            scratch_array[i] = (uint64_t)(scratch_pages + i * 4096);
        }
        s_dcbaa[0] = (uint64_t)(uintptr_t)scratch_array;
    }

    /* 5. Configure Device Context Base Address Array (DCBAA) */
    xwrite64(s_op_base + XHCI_OP_DCBAAP, (uint64_t)(uintptr_t)s_dcbaa);

    /* 6. Configure Command Ring */
    s_cmd_enqueue_idx = 0;
    s_cmd_cycle_bit = 1;
    xwrite64(s_op_base + XHCI_OP_CRCR, ((uint64_t)(uintptr_t)s_cmd_ring) | 1u /* RCS */);

    /* 7. Configure Event Ring & Segment Table */
    s_event_dequeue_idx = 0;
    s_event_cycle_bit = 1;

    s_erst[0].seg_base = (uint64_t)(uintptr_t)s_event_ring;
    s_erst[0].seg_size = XHCI_RING_SIZE;
    s_erst[0].rsvd = 0;

    uintptr_t ir0 = s_rt_base + 0x20;
    xwrite32(ir0 + XHCI_IR_ERSTSZ, 1);
    xwrite64(ir0 + XHCI_IR_ERSTBA, (uint64_t)(uintptr_t)s_erst);
    xwrite64(ir0 + XHCI_IR_ERDP,   (uint64_t)(uintptr_t)&s_event_ring[0]);

    xwrite32(ir0 + XHCI_IR_IMAN, 0x2); /* IE = 1 */
    xwrite32(ir0 + XHCI_IR_IMOD, 0);

    uint32_t chk_crcr = xread32(s_op_base + XHCI_OP_CRCR);
    uint32_t chk_dcbaap = xread32(s_op_base + XHCI_OP_DCBAAP);

    /* 8. Start Controller */
    cmd = xread32(s_op_base + XHCI_OP_USBCMD);
    cmd |= XHCI_CMD_RS; /* Run */
    xwrite32(s_op_base + XHCI_OP_USBCMD, cmd);
    dsb();

    /* xHCI 4.9.1.1: the controller clears HCH within 16 ms of Run/Stop. */
    for (uint32_t dl = systimer_clo() + 100000u;
         xread32(s_op_base + XHCI_OP_USBSTS) & XHCI_STS_HCH;) {
        if ((int32_t)(dl - systimer_clo()) <= 0) break;
        delay_us(1);
    }

    fb_log("[XHCI] running scratch=");
    fb_log_dec(max_scratchpad);
    fb_log(" crcr=");
    fb_log_hex32(chk_crcr);
    fb_log(" dcbaap=");
    fb_log_hex32(chk_dcbaap);
    fb_log(" dma_zero=");
    fb_log_dec(zero_us);
    if (xread32(s_op_base + XHCI_OP_USBSTS) & XHCI_STS_HCH)
        fb_log("us -- HALTED, Run/Stop never took\n");
    else
        fb_log("us\n");

    /* 9. Power on Root Hub Ports */
    uint32_t total_ports = (s_max_ports > 0 && s_max_ports <= 8) ? s_max_ports : 8;
    uint32_t w1c_mask = (1u << 1) | (1u << 17) | (1u << 18) | (1u << 19) | (1u << 20) | (1u << 21) | (1u << 22);

    for (uint32_t p = 1; p <= total_ports; p++) {
        uintptr_t port_reg = s_op_base + XHCI_OP_PORTSC_BASE + (p - 1) * 0x10;
        uint32_t psc = xread32(port_reg);
        psc &= ~w1c_mask;
        psc |= XHCI_PORT_PP;
        xwrite32(port_reg, psc);
    }
    uintptr_t port1_reg = s_op_base + XHCI_OP_PORTSC_BASE;
    uint32_t psc;

    {
        const uint32_t ccs_deadline = systimer_clo() + 250000u;
        for (;;) {
            psc = xread32(port1_reg);
            if (psc & (XHCI_PORT_CCS | XHCI_PORT_CSC)) break;
            if ((int32_t)(ccs_deadline - systimer_clo()) <= 0) break;
            delay_us(100);
        }
    }

    psc = xread32(port1_reg);
    fb_log("[XHCI] rt port1 sc=");
    fb_log_hex32(psc);

    if (psc & (XHCI_PORT_CCS | XHCI_PORT_CSC)) {
        fb_log(", reset ");

        uint32_t reset_cmd = (psc & ~w1c_mask) | XHCI_PORT_PR | XHCI_PORT_PP;
        xwrite32(port1_reg, reset_cmd);

        const uint32_t pr_deadline = systimer_clo() + 250000u;
        for (;;) {
            psc = xread32(port1_reg);
            if (!(psc & XHCI_PORT_PR)) break;
            if ((int32_t)(pr_deadline - systimer_clo()) <= 0) break;
            delay_us(100);
        }

        uint32_t port_speed = (psc >> 10) & 0x0F;
        fb_log("done sc=");
        fb_log_hex32(psc);
        fb_log(" spd=");
        fb_log_dec(port_speed);
        fb_log((psc & XHCI_PORT_PED) ? " PED\n" : " !PED\n");

        /* Enable Slot 1 for the Internal USB 2.0 Hub */
        uint32_t hub_slot = 0;
        int ret = xhci_cmd_submit(0, 0, XHCI_TRB_ENABLE_SLOT, 0, &hub_slot);

        if (ret == 0 && hub_slot >= 1) {
            /* Address Hub Device (Root Port 1, High-Speed, Max Packet 64) */
            ret = xhci_address_device(1, 1, 3 /* High-Speed */, false, 0, 0, 64);
            xhci_hub_fail("ADDRESS_DEV", ret);

            /* USB 2.0 requires at least 2 ms of recovery after SET_ADDRESS. */
            delay_us(2000);

            /* Read Device Descriptor */
            usb_device_desc_t dev_desc = {0};
            ret = xhci_ep0_control_transfer(1, 0x80, USB_REQ_GET_DESCRIPTOR, (USB_DT_DEVICE << 8), 0, sizeof(dev_desc), &dev_desc);
            xhci_hub_fail("GET_DESC", ret);

            /* Set Configuration 1 */
            ret = xhci_ep0_control_transfer(1, 0x00, USB_REQ_SET_CONFIGURATION, 1, 0, 0, NULL);
            xhci_hub_fail("SET_CONFIG", ret);

            delay_us(2000);

            usb_hub_desc_t hub_desc = {0};
            uint32_t hub_ports = 4;
            uint32_t hub_power_good_us = 250000; /* safe fallback on error */
            ret = xhci_ep0_control_transfer(1, 0xA0, USB_REQ_GET_DESCRIPTOR,
                                            (USB_DT_HUB << 8), 0,
                                            sizeof(hub_desc), &hub_desc);
            if (ret == 0 && hub_desc.bDescriptorType == USB_DT_HUB &&
                hub_desc.bNbrPorts != 0) {
                hub_ports = hub_desc.bNbrPorts;
                if (hub_ports > 31) hub_ports = 31; /* device-supplied; the settle mask is one bit per port */
                /* bPwrOn2PwrGood is expressed in 2 ms units. */
                hub_power_good_us = (uint32_t)hub_desc.bPwrOn2PwrGood * 2000u;
                if (hub_power_good_us < 2000u) hub_power_good_us = 2000u;
            }

            /* Evaluate Hub Context before enabling its downstream ports. */
            ret = xhci_evaluate_hub_context(1, hub_ports);
            xhci_hub_fail("EVAL_CTX", ret);

            for (uint32_t hp = 1; hp <= hub_ports; hp++) {
                xhci_ep0_control_transfer(1, 0x23, USB_REQ_SET_FEATURE, HUB_FEAT_PORT_POWER, hp, 0, NULL);
            }
            {
                uint32_t t_hub = systimer_clo();
                const uint32_t conn_deadline = t_hub + hub_power_good_us + 200000u;
                uint32_t settled = 0xFFFFFFFFu;  /* no prior pass yet */
                for (;;) {
                    uint32_t mask = 0;
                    for (uint32_t hp = 1; hp <= hub_ports; hp++) {
                        usb_port_status_t st = {0};
                        if (xhci_ep0_control_transfer(1, 0xA3, USB_REQ_GET_STATUS, 0, hp, 4, &st) == 0 &&
                            (st.wPortStatus & HUB_PORT_STAT_CONNECTION))
                            mask |= 1u << hp;
                    }
                    if (mask && mask == settled) break;
                    settled = mask;
                    if ((int32_t)(conn_deadline - systimer_clo()) <= 0) break;
                    delay_us(2000);
                }
                hub_wait_us = (uint32_t)(systimer_clo() - t_hub);

                fb_log("[XHCI] hub slot=");
                fb_log_dec(hub_slot);
                fb_log(" ports=");
                fb_log_dec(hub_ports);
                fb_log(" ramp=");
                fb_log_dec(hub_power_good_us);
                fb_log("us settled=");
                fb_log_dec(hub_wait_us);
                fb_log("us\n");
            }

            /* Scan Hub Ports */
            for (uint32_t hp = 1; hp <= hub_ports; hp++) {
                usb_port_status_t pstat = {0};
                ret = xhci_ep0_control_transfer(1, 0xA3, USB_REQ_GET_STATUS, 0, hp, 4, &pstat);
                if (ret != 0) {
                    fb_log("[XHCI] hub port ");
                    fb_log_dec(hp);
                    fb_log(" GET_STATUS ret=");
                    fb_log_dec((uint32_t)ret);
                    fb_log("\n");
                    continue;
                }

                if (pstat.wPortStatus & HUB_PORT_STAT_CONNECTION) {
                    fb_log("[XHCI] hub port ");
                    fb_log_dec(hp);
                    fb_log(" attached, reset ");

                    xhci_ep0_control_transfer(1, 0x23, USB_REQ_SET_FEATURE, HUB_FEAT_PORT_RESET, hp, 0, NULL);
                    {
                        const uint32_t rst_deadline = systimer_clo() + 200000u;
                        for (;;) {
                            usb_port_status_t rs = {0};
                            if (xhci_ep0_control_transfer(1, 0xA3, USB_REQ_GET_STATUS,
                                                          0, hp, 4, &rs) != 0) break;
                            if (!(rs.wPortStatus & HUB_PORT_STAT_RESET)) break;
                            if ((int32_t)(rst_deadline - systimer_clo()) <= 0) break;
                            delay_us(1000);
                        }
                    }

                    /* Clear reset change and re-read Port Status */
                    xhci_ep0_control_transfer(1, 0x23, USB_REQ_CLEAR_FEATURE, HUB_FEAT_C_PORT_RESET, hp, 0, NULL);
                    delay_us(10000); /* T_RSTRCY: a device may take 10 ms after reset to answer */
                    xhci_ep0_control_transfer(1, 0xA3, USB_REQ_GET_STATUS, 0, hp, 4, &pstat);

                    uint32_t dev_speed = 1; /* Default Full-Speed */
                    if (pstat.wPortStatus & HUB_PORT_STAT_LOW_SPEED) {
                        dev_speed = 2; /* Low-Speed (1.5 Mbps) */
                    } else if (pstat.wPortStatus & HUB_PORT_STAT_HIGH_SPEED) {
                        dev_speed = 3; /* High-Speed (480 Mbps) */
                    }

                    fb_log("spd=");
                    fb_log_dec(dev_speed);
                    fb_log(" slot=");

                    /* Enable Slot for downstream device */
                    uint32_t dev_slot = 0;
                    ret = xhci_cmd_submit(0, 0, XHCI_TRB_ENABLE_SLOT, 0, &dev_slot);
                    if (ret != 0 || dev_slot == 0) {
                        fb_log("ENABLE_SLOT ret=");
                        fb_log_dec((uint32_t)ret);
                        fb_log("\n");
                        continue;
                    }
                    fb_log_dec(dev_slot);
                    fb_log(" ");

                    uint32_t ep0_init_mps = (dev_speed == 3) ? 64 : 8;
                    ret = xhci_address_device(dev_slot, 1, dev_speed, true, 1, hp, ep0_init_mps);
                    if (ret != 0) {
                        fb_log("ADDRESS_DEV ret=");
                        fb_log_dec((uint32_t)ret);
                        fb_log("\n");
                        continue;
                    }

                    delay_us(2000);

                    usb_device_desc_t ddesc = {0};
                    ret = xhci_ep0_control_transfer(dev_slot, 0x80, USB_REQ_GET_DESCRIPTOR, (USB_DT_DEVICE << 8), 0, 8, &ddesc);
                    if (ret != 0) {
                        fb_log(" - GET_DESC8 ret=");
                        fb_log_dec((uint32_t)ret);
                        fb_log("\n");
                        continue;
                    }

                    uint32_t real_mps = ddesc.bMaxPacketSize0;
                    if (real_mps < 8 || real_mps > 64) real_mps = 8;
                    if (real_mps != ep0_init_mps) {

                        ret = xhci_evaluate_ep0_max_packet(dev_slot, real_mps);

                        if (ret != 0) {
                            fb_log("EVAL_CTX ret=");
                            fb_log_dec((uint32_t)ret);
                            fb_log(" ");
                        }
                    }

                    /* Step 2: Read full 18-byte Device Descriptor */
                    ret = xhci_ep0_control_transfer(dev_slot, 0x80, USB_REQ_GET_DESCRIPTOR, (USB_DT_DEVICE << 8), 0, sizeof(ddesc), &ddesc);

                    uint8_t proto = 0;
                    uint32_t ep1_mps = 8;
                    uint32_t ep1_interval = 6; /* default 8ms */
                    bool is_keyboard = false;
                    bool is_mouse = false;
                    bool is_audio = false;
                    uint8_t audio_if_num = 0;
                    uint8_t audio_ep_addr = 0;
                    uint32_t audio_ep_mps = 0;
                    uint32_t audio_ep_interval = 1;

                    if (ddesc.idVendor == 0x04D9 /* Holtek Pi 400 Keyboard */) {
                        is_keyboard = true;
                        proto = 1;
                        ep1_mps = 8;
                        ep1_interval = 6;
                    } else {

                        uint8_t cfg_hdr[9] = {0};
                        ret = xhci_ep0_control_transfer(dev_slot, 0x80, USB_REQ_GET_DESCRIPTOR, (USB_DT_CONFIGURATION << 8), 0, 9, cfg_hdr);
                        uint32_t tot_len = (ret == 0 && cfg_hdr[0] >= 9) ? ((uint32_t)cfg_hdr[2] | ((uint32_t)cfg_hdr[3] << 8)) : 0;
                        if (tot_len > 256) tot_len = 256;

                        uint8_t cfg_buf[256] = {0};
                        if (tot_len > 0) {
                            ret = xhci_ep0_control_transfer(dev_slot, 0x80, USB_REQ_GET_DESCRIPTOR, (USB_DT_CONFIGURATION << 8), 0, tot_len, cfg_buf);
                        }

                        uint8_t cur_if_proto = 0;
                        uint8_t cur_if_class = 0;
                        uint8_t cur_if_subclass = 0;
                        for (uint32_t off = 0; off + 2 <= tot_len; ) {
                            uint8_t len = cfg_buf[off];
                            uint8_t type = cfg_buf[off + 1];
                            if (len < 2 || off + len > tot_len) break;

                            if (type == USB_DT_INTERFACE && len >= 9) {
                                uint8_t if_num = cfg_buf[off + 2];
                                cur_if_class = cfg_buf[off + 5];
                                cur_if_subclass = cfg_buf[off + 6];
                                cur_if_proto = cfg_buf[off + 7]; /* 1=Keyboard, 2=Mouse */
                                if (cur_if_class == 0x03 /* HID */) {
                                    if (cur_if_proto == 1) is_keyboard = true;
                                    if (cur_if_proto == 2) is_mouse = true;
                                } else if (cur_if_class == USB_CLASS_AUDIO &&
                                           cur_if_subclass == USB_SUBCLASS_AUDIOSTREAMING) {
                                    is_audio = true;
                                    audio_if_num = if_num;
                                }
                            } else if (type == USB_DT_ENDPOINT && len >= 7) {
                                uint8_t ep_addr = cfg_buf[off + 2];
                                uint8_t ep_attr = cfg_buf[off + 3];
                                uint32_t mps = cfg_buf[off + 4] | ((uint32_t)cfg_buf[off + 5] << 8);
                                uint8_t interval = cfg_buf[off + 6];

                                if (is_audio && !(ep_addr & 0x80) && ((ep_attr & 0x03) == 0x01)) {
                                    /* Isochronous OUT endpoint */
                                    audio_ep_addr = ep_addr;
                                    audio_ep_mps = mps;
                                    audio_ep_interval = interval;
                                } else if (ep_addr & 0x80) { /* IN endpoint */
                                    if (mps < 4 || mps > 64) mps = 8;

                                    if (cur_if_proto == 2) {
                                        is_mouse = true;
                                        proto = 2;
                                        ep1_mps = mps;
                                        ep1_interval = 3; /* Force 1 ms (1000 Hz) polling for instant response */
                                    } else if (cur_if_proto == 1 && !is_mouse) {
                                        is_keyboard = true;
                                        proto = 1;
                                        ep1_mps = 8;
                                        ep1_interval = 4; /* 2 ms (500 Hz) polling */
                                    } else if (!is_keyboard && !is_mouse && !is_audio) {
                                        ep1_mps = mps;
                                        ep1_interval = 3; /* Default to 1 ms polling */
                                    }
                                }
                            }
                            off += len;
                        }

                        if (!is_keyboard && !is_mouse && !is_audio) {
                            if (dev_speed == 2 && !s_kbd_slot_id) {
                                is_keyboard = true;
                                proto = 1;
                                ep1_mps = 8;
                                ep1_interval = 4;
                            } else {
                                is_mouse = true;
                                proto = 2;
                                if (ep1_mps < 8) ep1_mps = 8;
                                ep1_interval = 3;
                            }
                        }
                    }

                    /* Completes the row this device opened at "attached". */
                    fb_log("desc ");
                    fb_log_hex32(ddesc.idVendor);
                    fb_log(":");
                    fb_log_hex32(ddesc.idProduct);
                    fb_log(" proto=");
                    fb_log_dec(proto);
                    fb_log(" mps=");
                    fb_log_dec(is_audio ? audio_ep_mps : ep1_mps);
                    fb_log(" int=");
                    fb_log_dec(is_audio ? audio_ep_interval : ep1_interval);

                    /* Set Configuration 1 */
                    xhci_ep0_control_transfer(dev_slot, 0x00, USB_REQ_SET_CONFIGURATION, 1, 0, 0, NULL);
                    delay_us(10000); /* 10ms settle time after SET_CONFIGURATION */

                    if (is_audio) {
                        /* Select Alternate Setting 1 for AudioStreaming interface */
                        xhci_ep0_control_transfer(dev_slot, 0x01, USB_REQ_SET_INTERFACE, 1, audio_if_num, 0, NULL);
                        delay_us(5000);

                        ret = xhci_configure_audio_endpoint(dev_slot, audio_ep_addr,
                                                            audio_ep_mps ? audio_ep_mps : 192,
                                                            audio_ep_interval ? audio_ep_interval : 3);
                        if (ret != 0) {
                            fb_log(" CONFIG_AUDIO_EP ret=");
                            fb_log_dec((uint32_t)ret);
                            fb_log("\n");
                            continue;
                        }

                        usb_audio_uac1_attach(dev_slot, audio_ep_addr, audio_ep_mps);
                        fb_log(" -> USB Audio DAC (UAC1)\n");
                    } else {
                        /* Configure EP1 Interrupt IN */
                        ret = xhci_configure_hid_endpoint(dev_slot, dev_speed, ep1_interval, ep1_mps);
                        if (ret != 0) {
                            fb_log(" CONFIG_EP ret=");
                            fb_log_dec((uint32_t)ret);
                            fb_log("\n");
                            continue;
                        }

                        /* Bind Driver based on USB HID Interface Protocol / Device ID */
                        if (is_keyboard || proto == 1) {
                            s_kbd_slot_id = dev_slot;
                            s_kbd_mps = ep1_mps;
                            fb_log(" -> keyboard\n");
                        } else if (is_mouse || proto == 2) {
                            if (s_num_mice < XHCI_MAX_MICE) {
                                s_mice[s_num_mice].slot_id = dev_slot;
                                s_mice[s_num_mice].mps = ep1_mps;
                                for (int b = 0; b < XHCI_MOUSE_TRB_DEPTH; b++) {
                                    s_mice[s_num_mice].buf[b] = MOUSE_BUF(s_num_mice, b);
                                    for (uint32_t j = 0; j < 64; j++) s_mice[s_num_mice].buf[b][j] = 0;
                                }

                                if (ddesc.idVendor == 0x046D) {
                                    s_mice[s_num_mice].proto_mode = 0;
                                } else if (ddesc.idVendor == 0x093A) {
                                    s_mice[s_num_mice].proto_mode = 1;
                                } else {
                                    s_mice[s_num_mice].proto_mode = 0;
                                }
                                fb_log(" -> mouse ");
                                fb_log_dec(s_num_mice + 1);
                                fb_log("\n");
                                s_num_mice++;
                            } else {
                                fb_log(" -> mouse, table full\n");
                            }
                        } else {
                            fb_log(" -> not bound\n");
                        }
                    }
                }
            }
        } else {
            fb_log("[XHCI] hub ENABLE_SLOT ret=");
            fb_log_dec((uint32_t)ret);
            fb_log(" slot=");
            fb_log_dec(hub_slot);
            fb_log("\n");
        }
    } else {
        fb_log(" empty\n");
    }

    /* Arm Interrupt IN transfer rings for keyboard and all connected mice */
    if (s_kbd_slot_id) {
        for (int b = 0; b < XHCI_KBD_TRB_DEPTH; b++) {
            xhci_queue_ep1_transfer(s_kbd_slot_id, (uintptr_t)KBD_BUF(b), s_kbd_mps);
        }
    }
    for (int m = 0; m < s_num_mice; m++) {
        for (int b = 0; b < XHCI_MOUSE_TRB_DEPTH; b++) {
            xhci_queue_ep1_transfer(s_mice[m].slot_id, (uintptr_t)s_mice[m].buf[b], s_mice[m].mps);
        }
    }

    fb_log("[XHCI] bring-up total_us=");
    fb_log_dec((uint32_t)(systimer_clo() - t_xhci));
    fb_log("\n");

    return 0;
}

uint32_t xhci_process_events_bounded(uint32_t max_trbs) {
    uint32_t trb_count = 0;
    for (; trb_count < max_trbs; trb_count++) {
        uint32_t ev_idx = s_event_dequeue_idx;
        uint32_t ev_ctrl = s_event_ring[ev_idx].control;
        if ((ev_ctrl & 1) != s_event_cycle_bit) {
            break; /* No more events */
        }

        uint32_t ev_type = (ev_ctrl >> 10) & 0x3F;
        uint32_t ev_slot = (ev_ctrl >> 24) & 0xFF;
        uint32_t ev_epid = (ev_ctrl >> 16) & 0x1F;
        uint32_t ev_status = s_event_ring[ev_idx].status;
        uint64_t ev_param = s_event_ring[ev_idx].param;
        uint32_t ev_code = (ev_status >> 24) & 0xFF;

        s_event_dequeue_idx++;
        if (s_event_dequeue_idx >= XHCI_RING_SIZE) {
            s_event_dequeue_idx = 0;
            s_event_cycle_bit ^= 1;
        }

        uintptr_t ir0 = s_rt_base + 0x20;
        xwrite64(ir0 + XHCI_IR_ERDP,
                 ((uint64_t)(uintptr_t)&s_event_ring[s_event_dequeue_idx] & ~0xFULL) | (1u << 3 /* EHB */));
        dsb();

        if (ev_type == XHCI_TRB_EVT_TRANSFER) {
            xhci_handle_transfer_event(ev_slot, ev_epid, ev_code, ev_status, ev_param);
        }
    }
    return trb_count;
}

void xhci_process_events(void) {

    (void)xhci_process_events_bounded(32);
}

int xhci_poll_keyboard(usb_kbd_report_t *rep) {
    if (!s_kbd_slot_id || !rep) return 0;

    uint32_t head = s_kbd_q_head;
    if (head == s_kbd_q_tail) return 0;
    *rep = s_kbd_queue[head];
    dsb();
    s_kbd_q_head = (head + 1) & XHCI_KBD_QUEUE_MASK;
    return 1;
}

int xhci_poll_mouse(usb_mouse_report_t *rep) {
    if (s_num_mice == 0 || !rep) return 0;

    uint32_t head = s_mouse_q_head;
    if (head == s_mouse_q_tail) return 0;
    *rep = s_mouse_queue[head];
    dsb();
    s_mouse_q_head = (head + 1) & XHCI_MOUSE_QUEUE_MASK;
    return 1;
}

uint32_t xhci_kbd_dropped(void) {
    return s_kbd_dropped;
}

uint32_t xhci_mouse_dropped(void) {
    return s_mouse_dropped;
}

uint32_t xhci_mouse_count(void) {
    return (uint32_t)s_num_mice;
}

uint32_t xhci_kbd_bound(void) {
    return (s_kbd_slot_id != 0) ? 1u : 0u;
}

bool xhci_has_devices(void) {
    return (s_kbd_slot_id != 0 || s_num_mice > 0 || s_audio_slot_id != 0);
}

#endif /* AArch64 */
