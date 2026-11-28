#ifndef PS2_IOPRAM_H
#define PS2_IOPRAM_H

#include <stdint.h>

#define PS2_IOP_RAM_BYTES   0x00200000u
#define PS2_IOP_KSEG1       0xBC000000UL

#ifndef PS2_IOP_SHADOW_OFF
#define PS2_IOP_SHADOW_OFF  0u
#endif

#define PS2_IOP_SHADOW_SIZE 0x00000800u

#define PS2_IOP_GUARD_OFF   0x00000700u

typedef struct {
    uint32_t first_read;   /* window contents before we wrote anything */
    uint32_t canary;       /* what the first shadow word came back as */
    uint32_t after_settle; /* ...and what it was after the settle wait */
    uint32_t off;          /* claimed offset inside IOP RAM */
    uint32_t granules;     /* 1 KB granules inspected during the search */
    int      readable;     /* one word written through the window came back */
    int      write_ok;     /* pattern came back unchanged */
    int      survived;     /* pattern still there after the settle wait */
} ps2_iopram_t;

volatile uint8_t *ps2_iopram_window(void);
volatile uint32_t *ps2_iopram_at(uint32_t off);
uint32_t ps2_iopram_read32(uint32_t off);
void ps2_iopram_write32(uint32_t off, uint32_t value);

int ps2_iopram_claim(ps2_iopram_t *out);
const ps2_iopram_t *ps2_iopram_last(void);
void ps2_iopram_log(const ps2_iopram_t *r);
uint32_t ps2_iopram_shadow_off(void);   /* 0 until a claim succeeds */
int ps2_iopram_shadow_intact(void);     /* re-checks the sentinels */
uint32_t ps2_iopram_clobbered_at(void); /* byte offset of the first broken sentinel */

#endif /* PS2_IOPRAM_H */
