#ifndef _BTRON_DP_ACCEL_H_
#define _BTRON_DP_ACCEL_H_

#include <btron/types.h>

#ifdef __cplusplus
extern "C" {
#endif

int32_t dp_ptr_scale(int32_t raw, int32_t mult_fp, int32_t *carry);

int32_t dp_ptr_riscos(int32_t raw, int step, int32_t *carry);

#define DP_PTR_LIMIT_DEBT 2
int32_t dp_ptr_limit(int32_t want, int32_t max_step, int32_t *defer);

#define BTRON_PTR_GAIN_STEPS 7
extern const int32_t btron_ptr_gain_fp[BTRON_PTR_GAIN_STEPS];
extern int32_t g_ptr_gain_fp;

int btron_ptr_gain_index(int32_t fp);

const char *btron_ptr_gain_label(int index);

/* ── Pointer Polling Delay & Low-Delay Compensation Dial ──────────────── */
#define BTRON_PTR_DELAY_STEPS       6
#define BTRON_PTR_DELAY_COMP_MAX_US 500u

extern const uint32_t btron_ptr_delay_us[BTRON_PTR_DELAY_STEPS];
extern uint32_t g_ptr_delay_us;

int         btron_ptr_delay_index(uint32_t delay_us);
const char *btron_ptr_delay_label(int index);

#ifdef __cplusplus
}
#endif

#endif /* _BTRON_DP_ACCEL_H_ */
