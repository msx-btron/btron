#ifndef PS2_GIF_RING_H
#define PS2_GIF_RING_H

#include <stdint.h>

#ifndef PS2_GIF_RING_CAP
#define PS2_GIF_RING_CAP 512u
#endif

typedef struct {
    uint32_t posted;        /* descriptors accepted by post() */
    uint32_t started;       /* transfers the ring handed to channel 2 */
    uint32_t refused;       /* S_FULL: post() found the ring at capacity */
    uint32_t queued;        /* now: accepted, not yet started */
    uint32_t in_flight;     /* now: 1 while a started transfer has STR set */
    uint32_t cap;           /* PS2_GIF_RING_CAP, so a row names the bound it hit */
    uint32_t waits;         /* reap() calls that had to wait for the channel */
    uint32_t wait_us;
    uint32_t wait_max_us;   /* the longest single such wait */
    uint32_t hold_max_us;
    uint32_t sync_sends;
    uint32_t sync_us;       /* total µs spent inside those spins */
    uint32_t sync_max_us;   /* the longest single such spin */
} ps2_gif_stats_t;

int ps2_gif_post(const void *packet, uint32_t qwc);

uint32_t ps2_gif_drain(void);

uint32_t ps2_gif_reap(void);

uint32_t ps2_gif_pending(void);

void ps2_gif_stats(ps2_gif_stats_t *out);

void ps2_gif_stats_take(ps2_gif_stats_t *out);

void ps2_gif_note_sync(uint32_t waited_us);

int  ps2_gif_hw_busy(void);
void ps2_gif_hw_start(const void *packet, uint32_t qwc);
uint32_t ps2_gif_hw_us(void);

#endif /* PS2_GIF_RING_H */
