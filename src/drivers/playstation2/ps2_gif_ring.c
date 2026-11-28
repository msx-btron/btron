#include "ps2_gif_ring.h"

#if defined(BTRON_PS2_TARGET)
extern void btron_cooperative_input_pump(void);
#define GIF_INPUT_PUMP() btron_cooperative_input_pump()
#else
#define GIF_INPUT_PUMP() ((void)0)
#endif

typedef struct {
    const void *packet;
    uint32_t    qwc;
    uint32_t    posted_us;
} gif_desc_t;

static gif_desc_t s_gif_ring[PS2_GIF_RING_CAP];

static uint32_t s_gif_head, s_gif_tail, s_gif_n;

static uint32_t s_gif_in_flight;

static ps2_gif_stats_t s_gif_st;

#if (PS2_GIF_RING_CAP & (PS2_GIF_RING_CAP - 1u)) != 0u
#error "PS2_GIF_RING_CAP must be a power of two -- the ring indexes its cursors by mask"
#endif
#define PS2_GIF_RING_MASK (PS2_GIF_RING_CAP - 1u)

uint32_t ps2_gif_drain(void)
{
    uint32_t started = 0u;

    for (;;) {

        if (s_gif_in_flight) {
            if (ps2_gif_hw_busy()) break;
            s_gif_in_flight = 0u;
        }
        if (s_gif_n == 0u) break;

        {
            gif_desc_t *d = &s_gif_ring[s_gif_head];
            const uint32_t hold = ps2_gif_hw_us() - d->posted_us;

            if (hold > s_gif_st.hold_max_us) s_gif_st.hold_max_us = hold;
            ps2_gif_hw_start(d->packet, d->qwc);
            s_gif_in_flight = 1u;
            s_gif_head = (s_gif_head + 1u) & PS2_GIF_RING_MASK;
            s_gif_n--;
            s_gif_st.started++;
            started++;
            if ((started & 15u) == 0u) GIF_INPUT_PUMP();
        }
    }

    return started;
}

int ps2_gif_post(const void *packet, uint32_t qwc)
{
    if (packet == 0) return 1;

    if (qwc == 0u) return 0;

    if (s_gif_n + s_gif_in_flight >= PS2_GIF_RING_CAP) {

        s_gif_st.refused++;
        return 1;
    }

    s_gif_ring[s_gif_tail].packet = packet;
    s_gif_ring[s_gif_tail].qwc = qwc;
    s_gif_ring[s_gif_tail].posted_us = ps2_gif_hw_us();
    s_gif_tail = (s_gif_tail + 1u) & PS2_GIF_RING_MASK;
    s_gif_n++;
    s_gif_st.posted++;

    (void)ps2_gif_drain();
    return 0;
}

uint32_t ps2_gif_reap(void)
{
    const uint32_t t0 = ps2_gif_hw_us();
    uint32_t waited;

    for (;;) {
        uint32_t spins = 0u;
        (void)ps2_gif_drain();
        if (s_gif_n == 0u && !s_gif_in_flight) break;
        while (ps2_gif_hw_busy()) {
            if ((++spins & 255u) == 0u) GIF_INPUT_PUMP();
            __asm__ volatile("nop" : : : "memory");
        }
        s_gif_in_flight = 0u;
        GIF_INPUT_PUMP();
    }

    waited = ps2_gif_hw_us() - t0;
    if (waited != 0u) {
        s_gif_st.waits++;
        s_gif_st.wait_us += waited;
        if (waited > s_gif_st.wait_max_us) s_gif_st.wait_max_us = waited;
    }
    return waited;
}

uint32_t ps2_gif_pending(void)
{
    return s_gif_n + s_gif_in_flight;
}

void ps2_gif_stats(ps2_gif_stats_t *out)
{
    if (out == 0) return;
    s_gif_st.queued = s_gif_n;
    s_gif_st.in_flight = s_gif_in_flight;
    s_gif_st.cap = PS2_GIF_RING_CAP;
    *out = s_gif_st;
}

void ps2_gif_stats_take(ps2_gif_stats_t *out)
{
    ps2_gif_stats(out);
    if (out == 0) return;

    s_gif_st.posted = s_gif_st.started = s_gif_st.refused = 0u;
    s_gif_st.waits = s_gif_st.wait_us = s_gif_st.wait_max_us = 0u;
    s_gif_st.hold_max_us = 0u;
    s_gif_st.sync_sends = s_gif_st.sync_us = s_gif_st.sync_max_us = 0u;
}

void ps2_gif_note_sync(uint32_t waited_us)
{
    s_gif_st.sync_sends++;
    s_gif_st.sync_us += waited_us;
    if (waited_us > s_gif_st.sync_max_us) s_gif_st.sync_max_us = waited_us;
}
