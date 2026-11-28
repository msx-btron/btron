#ifndef PS2_IRQ_H
#define PS2_IRQ_H

#include <stdint.h>

int ps2_irq_input_arm(void);

uint32_t ps2_irq_ticks(void);

uint32_t ps2_irq_wcet_ticks(void);
uint32_t ps2_irq_overruns(void);

uint32_t ps2_irq_input_period_us(void);
uint32_t ps2_irq_timer_compare(void);

uint32_t ps2_irq_status(void);

uint32_t ps2_irq_timer_mode(void);
uint32_t ps2_irq_timer_count(void);

uint32_t ps2_irq_gap_min_ticks(void);
uint32_t ps2_irq_gap_max_ticks(void);

uint32_t btron_ee_ticks_per_us(void);
int btron_ee_ticks_per_us_measured(void);

uint32_t ps2_irq_calib_periods(void);
uint32_t ps2_irq_calib_gap_ticks(void);

int ps2_irq_calib_wait(void);

typedef void (*ps2_irq_input_hook_t)(uint32_t entry_count);
void ps2_irq_input_set_hook(ps2_irq_input_hook_t hook);

#endif /* PS2_IRQ_H */
