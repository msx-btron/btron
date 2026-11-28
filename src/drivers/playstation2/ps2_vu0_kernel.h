#ifndef BTRON_PS2_VU0_KERNEL_H
#define BTRON_PS2_VU0_KERNEL_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float x, y, z, w;
} __attribute__((aligned(16))) vu0_vec4_t;

typedef struct {
    float m[3][3];       /* 3x3 Yaw-Pitch-Roll rotation matrix */
    float scale;         /* Uniform post-rotation scale */
    float z_offset;      /* Translation offset in Z */
    float min_denom;     /* Denominator clamp epsilon (default: 0.08f) */
} vu0_hopf_params_t;

void ps2_vu0_hopf_project_batch(const vu0_vec4_t *s3_pts,
                                size_t n,
                                const vu0_hopf_params_t *params,
                                vu0_vec4_t *out_r3);

void ps2_vu0_ribbon_lattice_batch(float phase, float amplitude, float frequency,
                                  uint32_t cols, uint32_t rows,
                                  vu0_vec4_t *out_grid);

void ps2_vu0_hopf_fiber_full_batch(float cos_eta, float sin_eta, float beta, float psi,
                                   int num_pts, const vu0_hopf_params_t *params,
                                   vu0_vec4_t *out_r3);

void ps2_vu0_damp_batch(float *current, const float *target, float lambda, float dt, size_t count);

void ps2_vu0_damp_angle_batch(float *current, const float *target, float lambda, float dt, size_t count);

void ps2_vu0_circle_ring_batch(float r, size_t num_segments, vu0_vec4_t *out_pts);

void ps2_vu0_v3_normalize(float v[3]);
void ps2_vu0_v3_cross(const float a[3], const float b[3], float out[3]);
void ps2_vu0_angle_vectors(const float angles[3],
                           float *forward, float *right, float *up);
void ps2_vu0_transform_batch(const float mvp[16],
                             const vu0_vec4_t *in, size_t n, vu0_vec4_t *out);

#ifdef __cplusplus
}
#endif

#endif /* BTRON_PS2_VU0_KERNEL_H */
