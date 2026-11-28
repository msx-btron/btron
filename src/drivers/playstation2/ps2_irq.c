#include <stdint.h>

#include <btron/async_rt.h>
#include "ps2_irq.h"

extern int32_t ps2_ee_syscall3(int32_t nr, int32_t a0, int32_t a1, int32_t a2);
extern void ps2_ee_exit_handler(void);      /* sync; CP0.Status EIE set by hand */
extern void ps2_ee_enable_interrupts(void); /* same */
extern uint32_t ps2_count_read(void);       /* CP0 Count */

#define EE_SYS_ADD_INTC_HANDLER 0x10
#define EE_SYS_ENABLE_INTC      0x14

#define EE_INTC_TIM0 9

#define T0_COUNT (*(volatile uint32_t *)0xB0000000u)
#define T0_MODE  (*(volatile uint32_t *)0xB0000010u)
#define T0_COMP  (*(volatile uint32_t *)0xB0000020u)

#define T0_MODE_CLKS_BY_256 2u
#define T0_MODE_ZRET        (1u << 6)
#define T0_MODE_CUE         (1u << 7)
#define T0_MODE_CMPE        (1u << 8)
#define T0_MODE_CLR_FLAGS   ((1u << 10) | (1u << 11))

#define T0_MODE_RUN (T0_MODE_CLKS_BY_256 | T0_MODE_ZRET | T0_MODE_CUE | T0_MODE_CMPE | T0_MODE_CLR_FLAGS)
#define T0_TICKS_PER_SEC    576000u

#define EE_TICKS_PER_US_DOC 147u

#define CALIB_PERIODS 32u

#define CALIB_WAIT_SPINS 200000u

static volatile uint32_t s_ticks;
static volatile uint32_t s_wcet_ticks;
static volatile uint32_t s_overruns;
static volatile uint32_t s_last_count;
static volatile uint32_t s_gap_min_ticks = 0xFFFFFFFFu;
static volatile uint32_t s_gap_max_ticks;

static volatile uint32_t s_calib_gap_ticks;
static volatile uint32_t s_calib_periods;
static volatile uint32_t s_ticks_per_us;
static uint32_t s_period_us;
static uint32_t s_compare;
static uint32_t s_budget_ticks;
static int s_installed;
static volatile ps2_irq_input_hook_t s_hook;

static int32_t ps2_irq_input_on_period(int32_t cause)
{
    const uint32_t t0 = ps2_count_read();
    uint32_t spent, gap;

    (void)cause;

    gap = (uint32_t)(t0 - s_last_count);
    s_last_count = t0;
    s_ticks++;
    if (s_ticks > 1u) {
        if (gap < s_gap_min_ticks) s_gap_min_ticks = gap;
        if (gap > s_gap_max_ticks) s_gap_max_ticks = gap;

        if (s_calib_periods < CALIB_PERIODS) {
            s_calib_gap_ticks += gap;
            if (++s_calib_periods == CALIB_PERIODS) {
                const uint32_t real_us = s_calib_periods * s_period_us;
                s_ticks_per_us = (s_calib_gap_ticks + real_us / 2u) / real_us;
                if (s_ticks_per_us)
                    s_budget_ticks = ASYNC_ISR_BUDGET_US * s_ticks_per_us;
            }
        }
    }

    {
        const ps2_irq_input_hook_t hook = s_hook;
        if (hook) hook(t0);
    }

    T0_MODE = T0_MODE_RUN;

    spent = (uint32_t)(ps2_count_read() - t0);
    if (spent > s_wcet_ticks) s_wcet_ticks = spent;
    if (spent > s_budget_ticks) s_overruns++;

    ps2_ee_exit_handler();
    return 0;      /* 0 keeps the handler installed */
}

int ps2_irq_input_arm(void)
{
    const btron_plane_cfg_t *pl = btron_planes();
    int32_t r;

    if (s_installed) return 0;

    s_period_us = pl ? pl->input_period_us : ASYNC_INPUT_PERIOD_US;
    s_budget_ticks = ASYNC_ISR_BUDGET_US * btron_ee_ticks_per_us();

    s_compare = (s_period_us * (T0_TICKS_PER_SEC / 1000u)) / 1000u;
    if (s_compare < 1u || s_compare > 0xFFFFu) return -1;

    r = ps2_ee_syscall3(EE_SYS_ADD_INTC_HANDLER, EE_INTC_TIM0,
                        (int32_t)(unsigned long)ps2_irq_input_on_period, -1);
    if (r < 0) return r;

    T0_MODE = 0u;
    T0_COUNT = 0u;
    T0_COMP = s_compare;
    T0_MODE = T0_MODE_RUN;

    ps2_ee_syscall3(EE_SYS_ENABLE_INTC, EE_INTC_TIM0, 0, 0);
    ps2_ee_enable_interrupts();

    s_installed = 1;
    return 0;
}

uint32_t ps2_irq_ticks(void) { return s_ticks; }
uint32_t ps2_irq_input_period_us(void) { return s_period_us; }
uint32_t ps2_irq_timer_compare(void) { return s_compare; }

uint32_t ps2_irq_wcet_ticks(void) { return s_wcet_ticks; }
uint32_t ps2_irq_overruns(void) { return s_overruns; }

uint32_t ps2_irq_status(void)
{
    uint32_t st;
    __asm__ volatile ("mfc0 %0, $12, 0" : "=r" (st));
    return st;
}

uint32_t ps2_irq_timer_mode(void)  { return T0_MODE; }
uint32_t ps2_irq_timer_count(void) { return T0_COUNT; }

uint32_t ps2_irq_gap_min_ticks(void)
{
    return s_gap_min_ticks == 0xFFFFFFFFu ? 0u : s_gap_min_ticks;
}
uint32_t ps2_irq_gap_max_ticks(void) { return s_gap_max_ticks; }

uint32_t btron_ee_ticks_per_us(void)
{
    const uint32_t measured = s_ticks_per_us;
    return measured ? measured : EE_TICKS_PER_US_DOC;
}

int btron_ee_ticks_per_us_measured(void) { return s_ticks_per_us ? 1 : 0; }

uint32_t ps2_irq_calib_periods(void) { return s_calib_periods; }
uint32_t ps2_irq_calib_gap_ticks(void) { return s_calib_gap_ticks; }

int ps2_irq_calib_wait(void)
{
    uint32_t spin;

    for (spin = 0; spin < CALIB_WAIT_SPINS; spin++) {
        if (s_ticks_per_us) return 1;
        __asm__ volatile("nop" : : : "memory");
    }

    return s_ticks_per_us ? 1 : 0;
}

void ps2_irq_input_set_hook(ps2_irq_input_hook_t hook)
{
    s_hook = hook;
}
