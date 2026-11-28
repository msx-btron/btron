#include "xmb_wave.h"
#include <math.h>

#define WV_PASS __attribute__((noinline))

#if defined(BTRON_PS2_TARGET) && defined(BTRON_PS2_FP_HW)

#define WV_NEAR(x) BTRONFLT_LT(fabsf(x), 12.5663706f)

WV_PASS static float wv_sinf(float x)
{
    float s, c;

    if (WV_NEAR(x)) {
        btron_sincosf(x, &s, &c);
        return s;
    }
    return xb_float_u32(xb_sinf_far_u32(xb_bits_f(x)));
}

WV_PASS static float wv_cosf(float x)
{
    float s, c;

    if (WV_NEAR(x)) {
        btron_sincosf(x, &s, &c);
        return c;
    }
    return xb_float_u32(xb_cosf_far_u32(xb_bits_f(x)));
}

WV_PASS static float wv_sqrtf(float x)
{
    return sqrtf(x);
}

#else /* the soft build and every host build: the header's own dispatch, unchanged */

#define wv_sinf sinf
#define wv_cosf cosf
#define wv_sqrtf sqrtf

#endif

float xb_rib_e0[XB_RIBBON_ROWS][XB_RIBBON_COLS];   /* clip x, the surface's u */
float xb_rib_e1[XB_RIBBON_ROWS][XB_RIBBON_COLS];   /* clip y, negated for the screen */
float xb_rib_e2[XB_RIBBON_ROWS][XB_RIBBON_COLS];   /* clip z */
float xb_rib_bri[XB_RIBBON_ROWS][XB_RIBBON_COLS];  /* baked per-vertex brightness */
float xb_rib_px[XB_RIBBON_ROWS][XB_RIBBON_COLS];   /* (e0 + 1) * 0.5 * w_px */
float xb_rib_py[XB_RIBBON_ROWS][XB_RIBBON_COLS];   /* (1 - e1) * 0.5 * h_px */

static float xb_frac(float v) { return v - floorf(v); }

#define WV_T_HALF   0     /* t / 2          */
#define WV_T_FIFTH  1     /* t / 5          */
#define WV_T_TENTH  2     /* t / 10         */
#define WV_T_V3Y7   3     /* (-t/100) * 7   */
static float s_tk[4];

WV_PASS static void wv_time(uint32_t t_bits)
{
    const float t = xb_float_u32(t_bits);

    s_tk[WV_T_HALF]  = t / 2.0f;
    s_tk[WV_T_FIFTH] = t / 5.0f;
    s_tk[WV_T_TENTH] = t / 10.0f;
    s_tk[WV_T_V3Y7]  = (-t / 100.0f) * 7.0f;
}

#define XB_HASH_SLOTS 2048u
#define XB_HASH_SHIFT (32u - 11u)
static unsigned char s_hash_used[XB_HASH_SLOTS];    /* zero .bss means "slot empty" */
static int           s_hash_key[XB_HASH_SLOTS];
static float         s_hash_val[XB_HASH_SLOTS];
unsigned             xb_hash_hits, xb_hash_miss;

WV_PASS static float wv_hash_cold(int key, unsigned slot)
{
    const float v = xb_frac(wv_sinf((float)key) * 43758.5453f);

    s_hash_used[slot] = 1;
    s_hash_key[slot]  = key;
    s_hash_val[slot]  = v;
    xb_hash_miss++;
    return v;
}

static float wv_hash(int key)
{

    const unsigned slot = ((unsigned)key * 2654435761u) >> XB_HASH_SHIFT;

    if (s_hash_used[slot] && s_hash_key[slot] == key) {
        xb_hash_hits++;
        return s_hash_val[slot];
    }
    return wv_hash_cold(key, slot);
}

static float s_h[8];
static float s_w[3];
static const int s_off[8] = { 0, 1, 57, 58, 113, 114, 170, 171 };

WV_PASS static float xb_noise3(float x, float y, float z)
{
    const float px = floorf(x), py = floorf(y), pz = floorf(z);
    float fx = xb_frac(x), fy = xb_frac(y);
    const int nk = BTRON_F2I(px + py * 57.0f + 113.0f * pz);
    float a, b, c1, c2;
    int j;

    fx = fx * fx * (3.0f - 2.0f * fx);
    fy = fy * fy * (3.0f - 2.0f * fy);
    s_w[0] = fx;
    s_w[1] = fy;
    s_w[2] = xb_frac(z);

    for (j = 0; j < 8; j++)
        s_h[j] = wv_hash(nk + s_off[j]);

    a  = s_h[0] + (s_h[1] - s_h[0]) * s_w[0];
    b  = s_h[2] + (s_h[3] - s_h[2]) * s_w[0];
    c1 = a + (b - a) * s_w[1];
    a  = s_h[4] + (s_h[5] - s_h[4]) * s_w[0];
    b  = s_h[6] + (s_h[7] - s_h[6]) * s_w[0];
    c2 = a + (b - a) * s_w[1];
    return c1 + (c2 - c1) * s_w[2];
}

static float s_gxv[XB_RIBBON_COLS], s_v3x7[XB_RIBBON_COLS], s_colcos[XB_RIBBON_COLS];
static float s_gz[XB_RIBBON_ROWS], s_lean[XB_RIBBON_ROWS], s_v3z7[XB_RIBBON_ROWS];
static float s_rowcos[XB_RIBBON_ROWS];
static float s_nz[XB_RIBBON_ROWS][XB_RIBBON_COLS];

WV_PASS static void wv_columns(void)
{
    int c;

    for (c = 0; c < XB_RIBBON_COLS; c++) {
        s_gxv[c]  = (float)c / (float)(XB_RIBBON_COLS - 1) * 2.0f - 1.0f;
        s_v3x7[c] = ((s_gxv[c] - s_tk[WV_T_FIFTH]) / 4.0f) * 7.0f;
    }
    for (c = 0; c < XB_RIBBON_COLS; c++)
        s_colcos[c] = wv_cosf(s_gxv[c] * 2.0f - s_tk[WV_T_HALF]);
}

WV_PASS static void wv_rows(void)
{
    int r;

    for (r = 0; r < XB_RIBBON_ROWS; r++) {
        const float gz = (float)r / (float)(XB_RIBBON_ROWS - 1) * 2.0f - 1.0f;

        s_gz[r]    = gz;
        s_lean[r]  = gz + s_tk[WV_T_TENTH];
        s_v3z7[r]  = (gz - s_tk[WV_T_TENTH]) * 7.0f;
    }
    for (r = 0; r < XB_RIBBON_ROWS; r++)
        s_rowcos[r] = wv_cosf(s_gz[r] * 4.0f);
}

/* The noise field, one sample per grid point. */
WV_PASS static void wv_noise(void)
{
    int r, c;

    for (r = 0; r < XB_RIBBON_ROWS; r++)
        for (c = 0; c < XB_RIBBON_COLS; c++)
            s_nz[r][c] = xb_noise3(s_v3x7[c], s_tk[WV_T_V3Y7], s_v3z7[r]);
}

WV_PASS static void wv_sheet(void)
{
    int r, c;

    for (r = 0; r < XB_RIBBON_ROWS; r++)
        for (c = 0; c < XB_RIBBON_COLS; c++) {
            const float lc = wv_cosf(s_lean[r] + s_gxv[c]);
            const float nz = s_nz[r][c];
            const float vy = s_rowcos[r] * lc / 8.0f
                           - nz / 15.0f - s_colcos[c] / 5.0f + 0.3f;

            xb_rib_e0[r][c] = s_gxv[c];
            xb_rib_e1[r][c] = -vy;
            xb_rib_e2[r][c] = s_gz[r] - nz / 15.0f;
        }
}

static float s_nn[XB_RIBBON_ROWS][XB_RIBBON_COLS];
static float s_mm[XB_RIBBON_ROWS][XB_RIBBON_COLS];
static unsigned char s_flat[XB_RIBBON_ROWS][XB_RIBBON_COLS];

WV_PASS static void wv_shade_nm(void)
{
    int r, c;

    for (r = 0; r < XB_RIBBON_ROWS; r++) {
        int r0 = r > 0 ? r - 1 : r;
        int r1 = r < XB_RIBBON_ROWS - 1 ? r + 1 : r;
        for (c = 0; c < XB_RIBBON_COLS; c++) {
            int c0 = c > 0 ? c - 1 : c;
            int c1 = c < XB_RIBBON_COLS - 1 ? c + 1 : c;
            float ax = xb_rib_e0[r][c1] - xb_rib_e0[r][c0];
            float ay = xb_rib_e1[r][c1] - xb_rib_e1[r][c0];
            float az = xb_rib_e2[r][c1] - xb_rib_e2[r][c0];
            float by = xb_rib_e1[r1][c] - xb_rib_e1[r0][c];
            float bz = xb_rib_e2[r1][c] - xb_rib_e2[r0][c];

            if (BTRONFLT_LT(fabsf(ax), 1e-6f) || BTRONFLT_LT(fabsf(by), 1e-6f)) {

                s_flat[r][c] = 1u;
            } else {
                float n  = bz / by;

                s_flat[r][c] = 0u;
                s_nn[r][c] = n;
                s_mm[r][c] = (az - ay * n) / ax;
            }
        }
    }
}

WV_PASS static void wv_shade(void)
{
    int r, c;

    for (r = 0; r < XB_RIBBON_ROWS; r++)
        for (c = 0; c < XB_RIBBON_COLS; c++) {
            float cc;

            if (s_flat[r][c]) {
                cc = 1.0f;
            } else {
                float n = s_nn[r][c];
                float m = s_mm[r][c];

                cc = 1.0f + 1.0f / wv_sqrtf(m * m + n * n + 1.0f);
            }
            xb_rib_bri[r][c] = (1.0f - wv_cosf(cc * cc)) / 13.0f;
        }
}

WV_PASS static void wv_project(int w_px, int h_px)
{
    const float wf = (float)w_px, hf = (float)h_px;
    int r, c;

    for (r = 0; r < XB_RIBBON_ROWS; r++)
        for (c = 0; c < XB_RIBBON_COLS; c++) {
            xb_rib_px[r][c] = (xb_rib_e0[r][c] + 1.0f) * 0.5f * wf;
            xb_rib_py[r][c] = (1.0f - xb_rib_e1[r][c]) * 0.5f * hf;
        }
}

void xb_wave_step(uint32_t t_bits, int w_px, int h_px)
{
    wv_time(t_bits);
    wv_columns();
    wv_rows();
    wv_noise();
    wv_sheet();
    wv_shade_nm();
    wv_shade();
    wv_project(w_px, h_px);
}
