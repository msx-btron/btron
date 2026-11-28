#include <drivers/broadcom/pcie.h>
#include <btron/arm64_mem.h>
#include <stdint.h>
#include <stdbool.h>

#if (!defined(__STDC_HOSTED__) || __STDC_HOSTED__ == 0) && defined(__aarch64__)

extern uintptr_t g_mmio_base;
extern void uart_puts(const char *s);
extern void uart_hex32(uint32_t val);
extern void fb_log(const char *msg);
extern void fb_log_hex32(uint32_t val);
extern void fb_log_hex64(uint64_t val);
extern void fb_log_dec(uint32_t val);

/* MMIO helpers */
static inline uint32_t mmio_read32(uintptr_t addr) {
    return *(volatile uint32_t *)addr;
}

static inline void mmio_write32(uintptr_t addr, uint32_t val) {
    *(volatile uint32_t *)addr = val;
}

static inline void dsb(void) {
    __asm__ volatile("dsb sy" : : : "memory");
}

static inline uint32_t systimer_clo(void) {
    return *(volatile uint32_t *)(g_mmio_base + 0x00003004UL);
}

static inline void delay_us(uint32_t us) {
    uint32_t start = systimer_clo();
    while ((uint32_t)(systimer_clo() - start) < us) {
        __asm__ volatile("nop");
    }
}

static inline uint32_t pcie_rc_read(uint32_t reg) {
    return mmio_read32(BCM2711_PCIE_REG_BASE + reg);
}

static inline void pcie_rc_write(uint32_t reg, uint32_t val) {
    mmio_write32(BCM2711_PCIE_REG_BASE + reg, val);
}

uint32_t pci_read_config32(uint32_t bus, uint32_t dev, uint32_t func, uint32_t offset) {
    if (bus == 0) {
        return pcie_rc_read(offset & 0x0FFC);
    }

    uint32_t bdf_idx = ((bus & 0xFF) << 20) |
                       ((dev & 0x1F) << 15) |
                       ((func & 0x07) << 12);

    pcie_rc_write(PCIE_EXT_CFG_INDEX, bdf_idx);
    dsb();
    return pcie_rc_read(PCIE_EXT_CFG_DATA + (offset & 0x0FFC));
}

void pci_write_config32(uint32_t bus, uint32_t dev, uint32_t func, uint32_t offset, uint32_t val) {
    if (bus == 0) {
        pcie_rc_write(offset & 0x0FFC, val);
        dsb();
        return;
    }

    uint32_t bdf_idx = ((bus & 0xFF) << 20) |
                       ((dev & 0x1F) << 15) |
                       ((func & 0x07) << 12);

    pcie_rc_write(PCIE_EXT_CFG_INDEX, bdf_idx);
    dsb();
    pcie_rc_write(PCIE_EXT_CFG_DATA + (offset & 0x0FFC), val);
    dsb();
}

#define MBOX_CH_PROP      8
#define MBOX_STATUS       0x18
#define MBOX_WRITE        0x20
#define MBOX_READ         0x00
#define MBOX_FULL         0x80000000u
#define MBOX_EMPTY        0x40000000u

#define VL805_NOTIFY_OK        0   /* VideoCore replied 0x80000000 */
#define VL805_NOTIFY_REJECTED  1   /* VideoCore replied with an error code */
#define VL805_NOTIFY_TIMEOUT   2   /* no channel-8 reply was consumed */
#define VL805_NOTIFY_SKIPPED   3

#define VL805_SKIP_FW_NOTIFY   0

static int bcm2711_reload_vl805_firmware(uint32_t *elapsed_us) {

    volatile uint32_t *mbox_buf = (volatile uint32_t *)BTRON_NOCACHE_MBOX_PCIE;
    uintptr_t mbox_base = g_mmio_base + 0x0000B880UL;
    volatile uint32_t *status_reg = (volatile uint32_t *)(mbox_base + MBOX_STATUS);
    volatile uint32_t *write_reg  = (volatile uint32_t *)(mbox_base + MBOX_WRITE);
    volatile uint32_t *read_reg   = (volatile uint32_t *)(mbox_base + MBOX_READ);

    mbox_buf[0] = 7 * sizeof(uint32_t);          /* total buffer length */
    mbox_buf[1] = 0;                             /* request code */
    mbox_buf[2] = RPI_FIRMWARE_NOTIFY_XHCI_RESET;/* tag: 0x00030058 */
    mbox_buf[3] = sizeof(uint32_t);              /* value buffer size */
    mbox_buf[4] = sizeof(uint32_t);              /* req/resp size */
    mbox_buf[5] = VL805_PCI_ADDR;                /* 0x00100000 (Bus 1, Dev 0, Func 0) */
    mbox_buf[6] = 0;                             /* end tag */

    uint32_t mbox_addr = (uint32_t)BTRON_NOCACHE_MBOX_PCIE;
    dsb();

    uint32_t t0 = systimer_clo();
    const uint32_t budget_us = 1000000u;

    while ((uint32_t)(systimer_clo() - t0) < budget_us && (*status_reg & MBOX_FULL)) {
        __asm__ volatile("nop");
    }
    *write_reg = ((mbox_addr & 0xFFFFFFF0u) | MBOX_CH_PROP);

    int replied = 0;
    while ((uint32_t)(systimer_clo() - t0) < budget_us) {
        if (*status_reg & MBOX_EMPTY) continue;
        uint32_t res = *read_reg;
        if ((res & 0xF) == MBOX_CH_PROP) {
            replied = 1;
            break;
        }
    }
    dsb();

    if (elapsed_us) *elapsed_us = (uint32_t)(systimer_clo() - t0);
    if (!replied) return VL805_NOTIFY_TIMEOUT;
    return mbox_buf[1] == 0x80000000u ? VL805_NOTIFY_OK : VL805_NOTIFY_REJECTED;
}

static uintptr_t s_vl805_mmio_base = 0;

uintptr_t bcm2711_pcie_get_vl805_mmio(void) {
    return s_vl805_mmio_base;
}

int bcm2711_pcie_init(void) {
    if (g_mmio_base != 0xFE000000UL) {
        /* Not a BCM2711 / Pi 4/400 */
        return -1;
    }

    fb_log("[PCIE] RC 0xFD500000 PERST# sequence, link ");

    uint32_t t_init = systimer_clo();

    uint32_t val;

    /* a) Assert BRIDGE_INIT (bit 1) + PERST# (bit 0) */
    val = pcie_rc_read(0x9210);
    val |= 0x3u;   /* bits [1:0] = 11 */
    pcie_rc_write(0x9210, val);
    delay_us(100);

    /* b) Enable SERDES — clear SERDES_IDDQ (bit 27) in HARD_DEBUG */
    val = pcie_rc_read(0x4204);
    val &= ~(1u << 27); /* SERDES_IDDQ = 0 (powered on) */
    pcie_rc_write(0x4204, val);
    delay_us(100);

    /* c) De-assert BRIDGE_INIT (bit 1), keep PERST# asserted */
    val = pcie_rc_read(0x9210);
    val &= ~0x2u;  /* clear BRIDGE_INIT only */
    pcie_rc_write(0x9210, val);
    delay_us(100); /* U-Boot udelay(100): let RC logic + SERDES PLL stabilize */

    /* d) De-assert PERST# (bit 0) — VL805 begins reset de-assertion sequence */
    val = pcie_rc_read(0x9210);
    val &= ~0x1u;  /* clear PERST# */
    pcie_rc_write(0x9210, val);
    delay_us(100);

    pcie_rc_write(0x4034, 0x11);   /* RC_BAR2_CONFIG_LO: 4GB (size code 17) */
    pcie_rc_write(0x4038, 0x00);   /* RC_BAR2_CONFIG_HI: PCI base addr = 0 */

    pcie_rc_write(0x4008, (17u << 27) | 0x2000u | 0x1000u | 0x400u | 0x80u);
    pcie_rc_write(0x402C, 0);      /* RC_BAR1: disable */
    pcie_rc_write(0x403C, 0);      /* RC_BAR3: disable */

    pcie_rc_write(0x40B4, 0x1);    /* UBUS_BAR2_CONFIG_REMAP: ACCESS_ENABLE = 1 */
    dsb();

    /* Set Little-Endian mode for Inbound Window BAR2 (0x0188 bits[3:2] = 0) */
    uint32_t vend_spec = pcie_rc_read(0x0188);
    vend_spec &= ~0x0Cu;
    pcie_rc_write(0x0188, vend_spec);
    dsb();

    /* (Controller already enabled by PERST# de-assertion above) */

    uint32_t t_link = systimer_clo();
    const uint32_t link_deadline = t_link + 100000u;
    for (;;) {
        if ((pcie_rc_read(0x4068) & 0x30) == 0x30) break;
        if ((int32_t)(link_deadline - systimer_clo()) <= 0) break;
    }
    uint32_t link_us = (uint32_t)(systimer_clo() - t_link);
    uint32_t state = pcie_rc_read(0x4068);
    uint32_t link_speed = pcie_rc_read(0x00BC) >> 16;
    fb_log(((state & 0x30) == 0x30) ? "up st=" : "TIMEOUT st=");
    fb_log_hex32(state);
    fb_log(" gen=");
    fb_log_dec(link_speed);
    fb_log(" in ");
    fb_log_dec(link_us);
    fb_log("us\n");

    /* 5. Set CPU->PCI Outbound memory window (0x600000000 -> 0xC0000000, 1GB) */
    pcie_rc_write(0x400C, BCM2711_PCIE_BUS_MEM_BASE); /* 0xC0000000 */
    pcie_rc_write(0x4010, 0x00000000u);
    pcie_rc_write(0x4070, 0x3FF00000u);               /* encode_cpu_window_low */
    pcie_rc_write(0x4080, 0x06u);                      /* encode_cpu_window_start_high */
    pcie_rc_write(0x4084, 0x06u);                      /* encode_cpu_window_end_high */
    dsb();

    /* 6. Configure Root Complex Class Code to PCI-to-PCI Bridge (0x060400) */
    pcie_rc_write(0x043C, (0x06 << 16) | (0x04 << 8)); /* PCI_ID_VAL3 */
    dsb();

    uint32_t hd = pcie_rc_read(0x4204);
    hd |= 0x2;        /* CLKREQ_ENABLE */
    hd |= 0x00200000; /* L1SS_ENABLE */
    pcie_rc_write(0x4204, hd);
    dsb();

    /* 8. Configure Root Port Bridge Type 1 Header (Bus 0, Dev 0, Func 0) */
    pci_write_config32(0, 0, 0, 0x18, 0x00010100u);   /* Primary=0, Secondary=1, Sub=1 */
    pci_write_config32(0, 0, 0, 0x20, 0xFFFFC000u);   /* Memory Base=0xC000, Limit=0xFFFF */
    pci_write_config32(0, 0, 0, 0x24, 0xFFFFC000u);   /* Prefetchable Base=0xC000, Limit=0xFFFF */

    uint32_t rc_cmd = pci_read_config32(0, 0, 0, PCI_COMMAND);
    rc_cmd |= (PCI_COMMAND_MEMORY | PCI_COMMAND_MASTER | (1u << 8));
    pci_write_config32(0, 0, 0, PCI_COMMAND, rc_cmd);
    dsb();

    /* 9. Enumerate VL805 at 01:00.0 */
    uint32_t id_reg = pci_read_config32(VL805_PCI_BUS, VL805_PCI_DEV, VL805_PCI_FUNC, PCI_VENDOR_ID);
    uint16_t vendor = (uint16_t)(id_reg & 0xFFFF);
    uint16_t device = (uint16_t)(id_reg >> 16);

    if (vendor == VL805_VENDOR_ID && device == VL805_DEVICE_ID) {

        uint32_t notify_us = 0;
        int notify = VL805_SKIP_FW_NOTIFY ? VL805_NOTIFY_SKIPPED
                                         : bcm2711_reload_vl805_firmware(&notify_us);
        fb_log("[PCIE] VL805 1106:3483 @01:00.0 notify=");
        switch (notify) {
            case VL805_NOTIFY_OK:       fb_log("ACK ");      break;
            case VL805_NOTIFY_REJECTED: fb_log("REJECTED "); break;
            case VL805_NOTIFY_TIMEOUT:  fb_log("TIMEOUT ");  break;
            default:                    fb_log("SKIPPED ");  break;
        }
        fb_log_dec(notify_us);
        fb_log("us");
        if (notify != VL805_NOTIFY_SKIPPED) {

            uint32_t t_ready = systimer_clo();
            const uint32_t ready_deadline = t_ready + 500000u;
            const uint32_t vl805_id = ((uint32_t)VL805_DEVICE_ID << 16) |
                                      (uint32_t)VL805_VENDOR_ID;
            for (;;) {
                uint32_t id = pci_read_config32(VL805_PCI_BUS, VL805_PCI_DEV,
                                                VL805_PCI_FUNC, PCI_VENDOR_ID);
                if (id == vl805_id) break;
                if ((int32_t)(ready_deadline - systimer_clo()) <= 0) break;
            }
            fb_log(" ready=");
            fb_log_dec((uint32_t)(systimer_clo() - t_ready));
            fb_log("us");
        }
        fb_log("\n");

        /* 11. Program BAR0 to PCI address 0xC0000000 (after firmware reload) */
        pci_write_config32(VL805_PCI_BUS, VL805_PCI_DEV, VL805_PCI_FUNC, PCI_BAR0, BCM2711_PCIE_BUS_MEM_BASE);
        pci_write_config32(VL805_PCI_BUS, VL805_PCI_DEV, VL805_PCI_FUNC, PCI_BAR0 + 4, 0x00000000UL);

        /* 12. Enable Bus Master + Memory Space in VL805 PCI Command Register */
        uint32_t cmd = (PCI_COMMAND_MEMORY | PCI_COMMAND_MASTER | (1u << 8) /* SERR */);
        pci_write_config32(VL805_PCI_BUS, VL805_PCI_DEV, VL805_PCI_FUNC, PCI_COMMAND, cmd);
        dsb();

        /* Verify configuration space readback */
        uint32_t check_bar0 = pci_read_config32(VL805_PCI_BUS, VL805_PCI_DEV, VL805_PCI_FUNC, PCI_BAR0);
        uint32_t check_cmd = pci_read_config32(VL805_PCI_BUS, VL805_PCI_DEV, VL805_PCI_FUNC, PCI_COMMAND);

        /* Ensure PCI-to-PCI Bridge Command has Master + Memory enabled */
        uint32_t bridge_cmd = pci_read_config32(0, 0, 0, PCI_COMMAND);
        bridge_cmd |= (PCI_COMMAND_MEMORY | PCI_COMMAND_MASTER | (1u << 8));
        pci_write_config32(0, 0, 0, PCI_COMMAND, bridge_cmd);
        dsb();

        /* Map VL805 MMIO to CPU 64-bit address 0x600000000 */
        s_vl805_mmio_base = (uintptr_t)BCM2711_PCIE_CPU_MEM_BASE;

        uint32_t test_read = *(volatile uint32_t *)s_vl805_mmio_base;
        fb_log("[PCIE] BAR0=");
        fb_log_hex32(check_bar0);
        fb_log(" CMD=");
        fb_log_hex32(check_cmd);
        fb_log(" cap=");
        fb_log_hex32(test_read);
        fb_log(" total_us=");
        fb_log_dec((uint32_t)(systimer_clo() - t_init));
        fb_log("\n");
        return 0;
    } else {
        fb_log("[PCIE] 01:00.0 ID=");
        fb_log_hex32(id_reg);
        fb_log(" is not VL805, total_us=");
        fb_log_dec((uint32_t)(systimer_clo() - t_init));
        fb_log("\n");
        return -1;
    }
}

#endif /* AArch64 */
