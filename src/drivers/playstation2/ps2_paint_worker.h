#ifndef PS2_PAINT_WORKER_H
#define PS2_PAINT_WORKER_H

#include <stdint.h>

#ifndef PS2_PW_MAX
#define PS2_PW_MAX 16u
#endif

#define PS2_PW_PAINT 1
#define PS2_PW_DEFER 0
#define PS2_PW_SEEN  2
#define PS2_PW_NOJOB (-1)     /* the table is full: the caller paints as before */

typedef struct {
    const void *wnd;         /* identity only; never dereferenced here */
    uint32_t est_us;
    uint32_t last_us;        /* the most recent single paint, as measured */
    uint32_t paints;         /* completed paints */
    uint32_t us_total;       /* µs spent inside its callbacks */
    uint32_t defers;         /* refusals this job got */
    uint32_t forceds;        /* admissions that overrode a too-expensive price */
    uint32_t last_done_us;
    unsigned layer : 1;      /* its picture is a GS stream, not a pixmap */
    unsigned seen  : 1;      /* it painted already in the pass now running */
} ps2_pw_job_t;

typedef struct {
    uint32_t asks;           /* candidate windows put in front of the policy */
    uint32_t paints;         /* PS2_PW_PAINT answers, forced ones included */
    uint32_t defers;         /* PS2_PW_DEFER answers */
    uint32_t forceds;
    uint32_t dups;
    uint32_t no_jobs;        /* the table was full */
    uint32_t paint_us;       /* µs the admitted paints cost, summed */
    uint32_t longest_us;
    uint32_t credit;         /* composite re-records this policy made unnecessary */
    uint32_t slice_us;
    uint32_t slice_left_us;
    uint32_t jobs;           /* live table entries */
} ps2_pw_stats_t;

void ps2_pw_reset(uint32_t starve_us);

void ps2_pw_pass_begin(uint32_t slice_us, uint32_t now_us);

int ps2_pw_ask(const void *wnd, int is_layer, uint32_t now_us);

void ps2_pw_done(const void *wnd, uint32_t us, uint32_t now_us);

void ps2_pw_unmark(const void *wnd);

void ps2_pw_credit(uint32_t avoided);

uint32_t ps2_pw_starve_us(void);

const ps2_pw_job_t *ps2_pw_find(const void *wnd);
int ps2_pw_job_at(uint32_t i, ps2_pw_job_t *out);

void ps2_pw_stats(ps2_pw_stats_t *out);
void ps2_pw_stats_take(ps2_pw_stats_t *out);   /* one profiling window, maxima included */

#endif /* PS2_PAINT_WORKER_H */
