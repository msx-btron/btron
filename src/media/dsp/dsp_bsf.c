/*
 * B-System (BTRON 3.20) — src/media/dsp/dsp_bsf.c
 * B-Sound Forth (BSF) 16-Voice Real-Time DSP Engine, Schroeder Reverb,
 * 4-Folder Catalogue Scanner, & InterCore Nexus Audio Engine
 * Pure C99, zero heap allocation on audio plane, NASA/JPL Power of Ten.
 */

#include <btron/bsf.h>
#include <btron/forth_vm.h>
#include <btron/libc_shim.h>
#include "dsp_synth.h"
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

extern int vfs_read_file(const char *path, char *buf, size_t cap, size_t *out_len);
extern int vfs_read_blob(const char *path, void *buf, size_t cap, size_t *out_len);

#if BTRON_HOSTED
#include <time.h>
#endif

/* Weak VirtIO audio driver hooks (same pattern as lilcu64_synth.c) */
__attribute__((weak)) int  virtio_sound_open(uint32_t sample_rate, uint8_t channels) {
    (void)sample_rate; (void)channels; return -1;
}
__attribute__((weak)) int  virtio_sound_write(const int16_t *samples, size_t frames) {
    (void)samples; (void)frames; return -1;
}
__attribute__((weak)) void     virtio_sound_close(void) {}
__attribute__((weak)) bool     virtio_sound_is_ready(void) { return false; }
__attribute__((weak)) uint32_t virtio_sound_get_queued_bytes(void) { return 0; }
__attribute__((weak)) void     virtio_sound_flush(void) {}
__attribute__((weak)) void     audio_nexus_vm_lock(void) {}
__attribute__((weak)) void     audio_nexus_vm_unlock(void) {}

/* ── Static Engine State ─────────────────────────────────────────── */
static uint32_t     s_rate = BSF_SAMPLE_RATE;
static BsfVoice     s_voices[BSF_MAX_VOICES];
static BsfTelemetry s_telem;
static bool         s_initialized = false;
static bool         s_base_loaded = false;
static bool         s_virtio_open = false;
static bool         s_preview_mode = false;
static int          s_y_out_cursor = 0;

/* Preview scratch buffer */
static fix16_t      s_prev_y[BSF_MAX_VOICES];
static uint8_t      s_prev_modes[BSF_MAX_VOICES];
static float        s_prev_echo_sec[BSF_MAX_VOICES];
static float        s_prev_echo_fb[BSF_MAX_VOICES];
static float        s_prev_echo_wet[BSF_MAX_VOICES];
static int          s_prev_count = 0;

/* Deterministic xorshift32 noise RNG */
static uint32_t     s_rng = 0x9E3779B9u;

/* 4-Comb Schroeder Hall Reverb (Orchestra Eq. 15, g = 0.78) */
#define BSF_COMB_MAX 2048
static const uint32_t k_comb_del[4] = { 1116, 1356, 1617, 1907 };
static float          s_comb_buf[4][BSF_COMB_MAX];
static uint32_t       s_comb_idx[4];
static float          s_comb_lp[4];
static float          s_reverb_mix = 0.0f;

/* Per-voice stereo / ping-pong echo primitive (4 independent damped delay buses, up to 800 ms @ 44.1 kHz) */
#define BSF_ECHO_VOICES 4
#if defined(BTRON_PS2_TARGET)
#define BSF_ECHO_MAX    4096
#else
#define BSF_ECHO_MAX    36864
#endif
static float          s_vecho_l[BSF_ECHO_VOICES][BSF_ECHO_MAX];
static float          s_vecho_r[BSF_ECHO_VOICES][BSF_ECHO_MAX];
static uint32_t       s_vecho_idx[BSF_ECHO_VOICES];
static uint32_t       s_vecho_del_l[BSF_ECHO_VOICES];
static uint32_t       s_vecho_del_r[BSF_ECHO_VOICES];
static float          s_vecho_lp_l[BSF_ECHO_VOICES];
static float          s_vecho_lp_r[BSF_ECHO_VOICES];
static float          s_vecho_damp[BSF_ECHO_VOICES];
static bool           s_vecho_pp[BSF_ECHO_VOICES];
static float          s_vecho_fb[BSF_ECHO_VOICES];
static float          s_vecho_wet[BSF_ECHO_VOICES];
static float          s_vecho_sec[BSF_ECHO_VOICES];

/*
 * Gated Slow-RMS Broadcast Auto-Leveler (ch03-waveforms-dsp.tex, Def. AGC):
 *   R_q      = sqrt( (1 / 2Q) * sum(x_L^2 + x_R^2) )
 *   R_hat    = R_hat + alpha * (R_q - R_hat)        if R_q > GATE_RMS (frozen on rests)
 *   g*       = clamp(TARGET_RMS / max(R_hat, FLOOR), GAIN_MIN, GAIN_MAX)
 *   g_agc    = g_agc + alpha_gain * (g* - g_agc)
 *   y_{L,R}  = 0.42 * tanh(1.15 * g_agc * g_track * x_{L,R})
 * Time constants: alpha = 1 - exp(-dt_q / tau), dt_q = Q / f_s.
 */
#define BSF_AGC_TARGET_RMS  0.26f   /* Pre-limiter RMS target (-11.7 dBFS -> ~-19 dBFS post-tanh) */
#define BSF_AGC_GATE_RMS    0.025f  /* Silence gate threshold (-32 dBFS): freezes gain on rests */
#define BSF_AGC_RMS_FLOOR   0.05f   /* Denominator safety floor */
#define BSF_AGC_GAIN_MIN    0.52f   /* -5.7 dB maximum attenuation */
#define BSF_AGC_GAIN_MAX    1.95f   /* +5.8 dB maximum makeup boost */
#define BSF_AGC_TAU_ATK_S   0.040f  /* 40 ms RMS attack time constant */
#define BSF_AGC_TAU_REL_S   0.240f  /* 240 ms RMS release time constant */
#define BSF_AGC_TAU_GAIN_S  0.050f  /* 50 ms zipper-free gain slew time constant */

static float          s_warm_lp_l = 0.0f;
static float          s_warm_lp_r = 0.0f;
static float          s_active_smooth = 2.0f;
static float          s_agc_rms = BSF_AGC_TARGET_RMS;
static float          s_agc_gain = 1.0f;
static float          s_pno_br_mul = 0.9998073f; /* exp(-8.5 / 44100) */
static float          s_pno_dc_mul = 0.9999433f; /* exp(-2.5 / 44100) */

/* Precompute Cytomic / Zavalishin TPT 2-pole SVF coefficients (unconditionally BIBO stable) */
static void voice_update_svf(BsfVoice *v) {
    float fc = v->filt_cutoff;
    float max_fc = 0.45f * (float)s_rate;
    if (fc < 20.0f) fc = 20.0f;
    if (fc > max_fc) fc = max_fc;
    float q = v->filt_q;
    if (q < 0.5f) q = 0.5f;
    if (q > 12.0f) q = 12.0f;
    float g = tanf(3.14159265f * fc / (float)s_rate);
    float k = 1.0f / q;
    float a1 = 1.0f / (1.0f + g * (g + k));
    v->svf_k  = k;
    v->svf_a1 = a1;
    v->svf_a2 = g * a1;
    v->svf_a3 = g * v->svf_a2;
}

/* Low-latency pump buffer (256 frames = 5.8 ms @ 44.1 kHz) */
#define BSF_PUMP_FRAMES        256u
#define BSF_TARGET_QUEUE_BYTES 4096u  /* ~23.2 ms low-latency B-Audio watermark */
static int16_t        s_pump_pcm[BSF_PUMP_FRAMES * 2];
static char           s_file_buf[24576];
static uint8_t        s_fbc_image[65536];

/* ── Canonical Base Libraries (14 Primitives + 16 Shims) ─────────── */
static const BsfLibItem k_prims[BSF_MAX_PRIMS] = {
    {  1, "Sine Oscillator",     "PRIM-SINE", "SINE", "/SYS/synth/primitives/01_sine.bsf" },
    {  2, "Triangle Oscillator", "PRIM-TRI",  "TRI",  "/SYS/synth/primitives/02_tri.bsf"  },
    {  3, "Band-Limited Saw",    "PRIM-SAW",  "SAW",  "/SYS/synth/primitives/03_saw.bsf"  },
    {  4, "Pulse / Square",      "PRIM-PLS",  "PLS",  "/SYS/synth/primitives/04_pls.bsf"  },
    {  5, "2-Op FM Synth",       "PRIM-FM",   "FM",   "/SYS/synth/primitives/05_fm.bsf"   },
    {  6, "Amplitude Mod",       "PRIM-AM",   "AM",   "/SYS/synth/primitives/06_am.bsf"   },
    {  7, "Stochastic Noise",    "PRIM-NSE",  "NSE",  "/SYS/synth/primitives/07_nse.bsf"  },
    {  8, "WaveShaper Sat",      "PRIM-SAT",  "SAT",  "/SYS/synth/primitives/08_sat.bsf"  },
    {  9, "Resonant Low-Pass",   "PRIM-LPF",  "LPF",  "/SYS/synth/primitives/09_lpf.bsf"  },
    { 10, "High-Pass Edge",      "PRIM-HPF",  "HPF",  "/SYS/synth/primitives/10_hpf.bsf"  },
    { 11, "Formant Band-Pass",   "PRIM-BPF",  "BPF",  "/SYS/synth/primitives/11_bpf.bsf"  },
    { 12, "Pitch / Ribbon LFO",  "PRIM-LFO",  "LFO",  "/SYS/synth/primitives/12_lfo.bsf"  },
    { 13, "Acoustic Piano",      "PRIM-PNO",  "PNO",  "/SYS/synth/primitives/13_pno.bsf"  },
    { 14, "Schroeder Reverb",    "PRIM-RVB",  "RVB",  "/SYS/synth/primitives/14_rvb.bsf"  },
    { 15, "Stereo Ping-Pong Echo","PRIM-ECHO","ECH",  "/SYS/synth/primitives/15_echo.bsf" }
};

static const BsfLibItem k_shims[BSF_MAX_SHIMS] = {
    {  1, "Pulse Squash",     "SHIM-PULSE-SQUASH", "SINE", "/SYS/synth/shims/01_pulse_squash.bsf" },
    {  2, "Frog Croak",       "SHIM-FROG-CROAK",   "AM",   "/SYS/synth/shims/02_frog_croak.bsf"   },
    {  3, "Pulse Bell",       "SHIM-PULSE-BELL",   "FM",   "/SYS/synth/shims/03_pulse_bell.bsf"   },
    {  4, "Waddle Bass",      "SHIM-WADDLE",       "LPF",  "/SYS/synth/shims/04_waddle.bsf"       },
    {  5, "Float Chord",      "SHIM-FLOAT",        "SINE", "/SYS/synth/shims/05_float.bsf"        },
    {  6, "Dance Cascade",    "SHIM-DANCE",        "SINE", "/SYS/synth/shims/06_dance.bsf"        },
    {  7, "Crystalline Ding", "SHIM-DING",         "SINE", "/SYS/synth/shims/07_ding.bsf"         },
    {  8, "Retro Kick",       "SHIM-KICK",         "SINE", "/SYS/synth/shims/08_kick.bsf"         },
    {  9, "Dual Snare",       "SHIM-SNARE",        "NSE",  "/SYS/synth/shims/09_snare.bsf"        },
    { 10, "Metallic Hi-Hat",  "SHIM-HIHAT",        "HPF",  "/SYS/synth/shims/10_hihat.bsf"        },
    { 11, "Jazz Guitar",      "SHIM-GUITAR",       "TRI",  "/SYS/synth/shims/11_guitar.bsf"       },
    { 12, "Grand Piano",      "SHIM-GRAND-PIANO",  "PNO",  "/SYS/synth/shims/12_grand_piano.bsf"  },
    { 13, "Pedal Sub-Bass",   "SHIM-PEDAL-BASS",   "TRI",  "/SYS/synth/shims/13_pedal_bass.bsf"   },
    { 14, "Industrial Kick",  "SHIM-IND-KICK",     "SAT",  "/SYS/synth/shims/14_ind_kick.bsf"     },
    { 15, "Industrial Bass",  "SHIM-IND-BASS",     "SAT",  "/SYS/synth/shims/15_ind_bass.bsf"     },
    { 16, "Cyber Lead",       "SHIM-CYBER-LEAD",   "SAT",  "/SYS/synth/shims/16_cyber_lead.bsf"   }
};

/* Default catalogue paths (20 samples + 6 compositions = 26 entries) */
static const char *k_default_tracks[26] = {
    "/SYS/synth/samples/01_harmonic_fan.bsf",
    "/SYS/synth/samples/02_burgundy_groove.bsf",
    "/SYS/synth/samples/03_motor_chord.bsf",
    "/SYS/synth/samples/04_sub_swell.bsf",
    "/SYS/synth/samples/05_lime_breakbeat.bsf",
    "/SYS/synth/samples/06_cobalt_euclid.bsf",
    "/SYS/synth/samples/07_crimson_acid.bsf",
    "/SYS/synth/samples/08_mint_swing.bsf",
    "/SYS/synth/samples/09_emerald_acid.bsf",
    "/SYS/synth/samples/10_violet_drift.bsf",
    "/SYS/synth/samples/11_bronze_pulse.bsf",
    "/SYS/synth/samples/12_obsidian_canon.bsf",
    "/SYS/synth/samples/13_sage_funk.bsf",
    "/SYS/synth/samples/14_sapphire_arp.bsf",
    "/SYS/synth/samples/15_neon_pluck.bsf",
    "/SYS/synth/samples/16_analytical_etudes.bsf",
    "/SYS/synth/samples/17_bsound_kinematic.bsf",
    "/SYS/synth/samples/18_bsound_percussion.bsf",
    "/SYS/synth/samples/19_bsound_orchestra.bsf",
    "/SYS/synth/samples/20_bsound_industrial.bsf",
    "/SYS/synth/compositions/21_carol_of_bells.bsf",
    "/SYS/synth/compositions/22_green_caterpillar.bsf",
    "/SYS/synth/compositions/23_house_of_rising_sun.bsf",
    "/SYS/synth/compositions/24_tron_init.bsf",
    "/SYS/synth/compositions/25_electro_glide.bsf",
    "/SYS/synth/compositions/26_carla_bley_440.bsf"
};

static BsfTrackInfo s_tracks[BSF_MAX_TRACKS];
static int          s_track_count = 0;

static const char *k_mode_names[BSF_MODE_COUNT] = {
    "SINE", "TRI", "SAW", "PLS", "FM", "AM", "NSE",
    "SAT",  "LPF", "HPF", "BPF", "LFO", "PNO", "RVB", "ECH"
};

const char *bsf_mode_name(uint8_t mode) {
    if (mode >= BSF_MODE_COUNT) return "SINE";
    return k_mode_names[mode];
}

/* ── VM-to-DSP Hook Implementations ──────────────────────────────── */
static void bsf_dsp_set_error(const char *msg) {
    if (!msg) return;
    strncpy(s_telem.last_error, msg, sizeof(s_telem.last_error) - 1);
    s_telem.last_error[sizeof(s_telem.last_error) - 1] = '\0';
}

static fix16_t bsf_dsp_get_x(void)       { return s_telem.x_pos; }
static int32_t bsf_dsp_get_part(void)    { return s_telem.part_idx; }
static int32_t bsf_dsp_get_samples(void) { return (int32_t)(s_telem.sample_counter & 0x7FFFFFFFu); }

static void bsf_dsp_set_reverb(fix16_t mix) {
    if (s_preview_mode) return;
    float m = fix16_to_float(mix);
    if (m < 0.0f) m = 0.0f;
    if (m > 0.65f) m = 0.65f;
    s_reverb_mix = m;
}

static void bsf_dsp_voice_echo(int idx, fix16_t delay_ms, fix16_t feedback, fix16_t mix) {
    if (idx < 0 || idx >= BSF_MAX_VOICES) return;
    float dms = fix16_to_float(delay_ms);
    if (dms < 20.0f) dms = 20.0f;
    if (dms > 800.0f) dms = 800.0f;
    float fb = fix16_to_float(feedback);
    if (fb < 0.0f) fb = 0.0f;
    if (fb > 0.78f) fb = 0.78f;
    float m = fix16_to_float(mix);
    if (m < 0.0f) m = 0.0f;
    if (m > 0.65f) m = 0.65f;

    if (s_preview_mode) {
        s_prev_echo_sec[idx] = dms * 0.001f;
        s_prev_echo_fb[idx]  = fb;
        s_prev_echo_wet[idx] = m;
        return;
    }
    if (idx >= BSF_ECHO_VOICES) return;
    uint32_t dl = (uint32_t)(dms * 0.001f * (float)s_rate);
    if (dl >= BSF_ECHO_MAX) dl = BSF_ECHO_MAX - 1u;
    /* Exact Haas stereo spread & tape damping matching synth-engine.js Track 5 */
    float spread_s = (dms < 300.0f) ? 0.014f : ((dms < 550.0f) ? 0.022f : 0.016f);
    uint32_t spread = (uint32_t)(spread_s * (float)s_rate);
    uint32_t dr = (dl + spread < BSF_ECHO_MAX) ? (dl + spread) : (BSF_ECHO_MAX - 1u);
    if (dr < 64u) dr = 64u;
    s_vecho_del_l[idx] = dl;
    s_vecho_del_r[idx] = dr;
    s_vecho_damp[idx]  = (dms >= 550.0f) ? 0.40f : 0.28f;
    s_vecho_pp[idx]    = (dms < 300.0f); /* 239ms ping-pong; 478/666ms parallel stereo */
    s_vecho_fb[idx]    = fb;
    s_vecho_wet[idx]   = m;
    s_vecho_sec[idx]   = dms * 0.001f;
}

static void bsf_dsp_set_echo(fix16_t delay_ms, fix16_t feedback, fix16_t mix) {
    bsf_dsp_voice_echo(0, delay_ms, feedback, mix);
}

static void bsf_dsp_set_voice_count(int n) {
    if (n < 0) n = 0;
    if (n > BSF_MAX_VOICES) n = BSF_MAX_VOICES;
    if (s_preview_mode) {
        s_prev_count = n;
    } else {
        s_telem.voice_count = n;
        for (int i = n; i < BSF_MAX_VOICES; i++) {
            s_voices[i].gate = false;
            s_voices[i].y_pitch = FIX16_QUIET;
            s_telem.voice_y[i] = FIX16_QUIET;
            s_telem.voice_active[i] = false;
        }
    }
}

static void bsf_dsp_voice_set(int idx, fix16_t y, int mode) {
    if (idx < 0 || idx >= BSF_MAX_VOICES) return;
    uint8_t m = (mode >= 0 && mode < BSF_MODE_COUNT) ? (uint8_t)mode : BSF_MODE_SINE;
    if (s_preview_mode) {
        s_prev_y[idx] = y;
        s_prev_modes[idx] = m;
        if (idx + 1 > s_prev_count) s_prev_count = idx + 1;
        return;
    }
    BsfVoice *v = &s_voices[idx];
    if (v->mode != m && m != BSF_MODE_LPF && m != BSF_MODE_HPF && m != BSF_MODE_BPF) {
        v->filt_type = 0; /* Clear stale filter insert when switching to a non-filter primitive */
    }
    v->mode = m;
    v->y_pitch = y;
    s_telem.voice_y[idx] = y;
    s_telem.voice_mode[idx] = m;
    if (y == FIX16_QUIET) {
        v->gate = false;
        s_telem.voice_active[idx] = false;
    } else {
        if (!v->gate || fix16_abs(y - v->prev_y) > 4096) {
            v->pno_age = 0.0f;
            v->pno_br  = 1.0f;
            v->pno_dc  = 1.0f;
        }
        v->prev_y = y;
        v->freq_hz = fix16_y_to_hz(y);
        v->active = true;
        v->gate = true;
        s_telem.voice_active[idx] = true;
    }
    if (idx + 1 > s_telem.voice_count) s_telem.voice_count = idx + 1;
}

static void bsf_dsp_voice_freq(int idx, fix16_t y) {
    if (idx < 0 || idx >= BSF_MAX_VOICES) return;
    int m = s_preview_mode ? s_prev_modes[idx] : s_voices[idx].mode;
    bsf_dsp_voice_set(idx, y, m);
}

static void bsf_dsp_voice_mode(int idx, int mode) {
    if (idx < 0 || idx >= BSF_MAX_VOICES) return;
    uint8_t m = (mode >= 0 && mode < BSF_MODE_COUNT) ? (uint8_t)mode : BSF_MODE_SINE;
    if (s_preview_mode) {
        s_prev_modes[idx] = m;
    } else {
        s_voices[idx].mode = m;
        s_telem.voice_mode[idx] = m;
    }
}

static void bsf_dsp_voice_amp(int idx, fix16_t amp) {
    if (s_preview_mode || idx < 0 || idx >= BSF_MAX_VOICES) return;
    float a = fix16_to_float(amp);
    if (a < 0.0f) a = 0.0f;
    if (a > 1.0f) a = 1.0f;
    s_voices[idx].amp = a;
}

static void bsf_dsp_voice_pan(int idx, fix16_t pan) {
    if (s_preview_mode || idx < 0 || idx >= BSF_MAX_VOICES) return;
    float p = fix16_to_float(pan);
    if (p < -1.0f) p = -1.0f;
    if (p > 1.0f) p = 1.0f;
    s_voices[idx].pan = p;
}

static void bsf_dsp_voice_on(int idx) {
    if (s_preview_mode || idx < 0 || idx >= BSF_MAX_VOICES) return;
    s_voices[idx].active = true;
    s_voices[idx].gate = true;
    s_telem.voice_active[idx] = true;
}

static void bsf_dsp_voice_off(int idx) {
    if (s_preview_mode || idx < 0 || idx >= BSF_MAX_VOICES) return;
    s_voices[idx].gate = false;
    s_voices[idx].y_pitch = FIX16_QUIET;
    s_telem.voice_y[idx] = FIX16_QUIET;
    s_telem.voice_active[idx] = false;
}

static void bsf_dsp_voice_filter(int idx, int type, fix16_t cutoff_hz, fix16_t q) {
    if (s_preview_mode || idx < 0 || idx >= BSF_MAX_VOICES) return;
    BsfVoice *v = &s_voices[idx];
    float fc = fix16_to_float(cutoff_hz);
    float fq = fix16_to_float(q);
    uint8_t ft = (type >= 0 && type <= 3) ? (uint8_t)type : 0u;
    bool changed = (v->filt_type != ft)
                || (fabsf(v->filt_cutoff - fc) > 0.5f)
                || (fabsf(v->filt_q - fq) > 0.01f);
    v->filt_type = ft;
    v->filt_cutoff = fc;
    v->filt_q = fq;
    if (changed) voice_update_svf(v);
}

static void bsf_dsp_voice_fm(int idx, fix16_t ratio, fix16_t index) {
    if (s_preview_mode || idx < 0 || idx >= BSF_MAX_VOICES) return;
    s_voices[idx].fm_ratio = fix16_to_float(ratio);
    s_voices[idx].fm_index = fix16_to_float(index);
}

static void bsf_dsp_voice_sat(int idx, fix16_t k) {
    if (s_preview_mode || idx < 0 || idx >= BSF_MAX_VOICES) return;
    s_voices[idx].sat_k = fix16_to_float(k);
}

static void bsf_dsp_voice_lfo(int idx, fix16_t rate_hz, fix16_t depth_oct) {
    if (s_preview_mode || idx < 0 || idx >= BSF_MAX_VOICES) return;
    s_voices[idx].lfo_rate = fix16_to_float(rate_hz);
    s_voices[idx].lfo_depth = fix16_to_float(depth_oct);
}

static void bsf_dsp_voice_am(int idx, fix16_t rate_hz, fix16_t depth) {
    if (s_preview_mode || idx < 0 || idx >= BSF_MAX_VOICES) return;
    s_voices[idx].am_rate = fix16_to_float(rate_hz);
    s_voices[idx].am_depth = fix16_to_float(depth);
}

static void bsf_dsp_y_out(fix16_t y) {
    int idx = s_y_out_cursor++;
    if (idx < BSF_MAX_VOICES) {
        int m = s_preview_mode ? s_prev_modes[idx] : s_voices[idx].mode;
        bsf_dsp_voice_set(idx, y, m);
    }
}

/* Shell cwd. The volume object provides the real one; host tests keep this empty. */
__attribute__((weak)) char g_cwd_path[128];

#define BSF_ARENA_BYTES 32768u
#define BSF_USER_XT_MAX 512u

static ForthVM               s_bsf_vm;
static ForthVMMark           s_bsf_mark;
static forth_cell_t          s_bsf_dstack[BSF_DSTACK_MAX];
static forth_cell_t          s_bsf_rstack[BSF_RSTACK_MAX];
static forth_cell_t          s_bsf_cstack[BSF_CSTACK_MAX];
static uint32_t              s_bsf_user_xt[BSF_USER_XT_MAX];
static FORTH_ALIGN64 uint8_t s_bsf_arena[BSF_ARENA_BYTES];

static forth_cell_t s_track_eval_xt = -1;
static fix16_t      s_ev_acc        = FIX16_QUIET;
static char         s_err_line[128];
static size_t       s_err_pos       = 0;

static void bsf_vm_emit_err(char c) {
    if (c == '\n') {
        s_err_line[s_err_pos] = '\0';
        if (s_err_pos > 0) bsf_dsp_set_error(s_err_line);
        s_err_pos = 0;
    } else if (s_err_pos + 1 < sizeof(s_err_line)) {
        s_err_line[s_err_pos++] = c;
    }
}

static int bsf_try_load_fbc(const char *src_path);

static int bsf_vm_include_cb(ForthVM *vm, const char *path) {
    (void)vm;
    static char s_inc_buf[16384];
    size_t len = 0;
    if (bsf_try_load_fbc(path) == 0) return 0;
    if (bsf_read_text_file(path, s_inc_buf, sizeof(s_inc_buf) - 1, &len) != 0) {
        char err[128];
        snprintf(err, sizeof(err), "INCLUDE failed: %s", path);
        bsf_dsp_set_error(err);
        return -1;
    }
    s_inc_buf[len] = '\0';
    return bsf_compile_source(s_inc_buf, path);
}

static void bsf_ext7_dispatch(ForthVM *vm, uint8_t sub) {
    switch (sub) {
        case BSF_SUB_FMUL: {
            int32_t b = (int32_t)forth_pop(vm), a = (int32_t)forth_pop(vm);
            forth_push(vm, (forth_cell_t)fix16_mul(a, b));
            break;
        }
        case BSF_SUB_FDIV: {
            int32_t b = (int32_t)forth_pop(vm), a = (int32_t)forth_pop(vm);
            forth_push(vm, (forth_cell_t)fix16_div(a, b));
            break;
        }
        case BSF_SUB_IDIV: {
            int32_t b = (int32_t)forth_pop(vm), a = (int32_t)forth_pop(vm);
            forth_push(vm, (forth_cell_t)(b ? (a / b) : 0));
            break;
        }
        case BSF_SUB_STAR_SLASH: {
            int32_t c = (int32_t)forth_pop(vm), b = (int32_t)forth_pop(vm), a = (int32_t)forth_pop(vm);
            forth_push(vm, (forth_cell_t)(c ? (int32_t)(((int64_t)a * (int64_t)b) / (int64_t)c) : 0));
            break;
        }
        case BSF_SUB_FMOD: {
            int32_t b = (int32_t)forth_pop(vm), a = (int32_t)forth_pop(vm);
            forth_push(vm, (forth_cell_t)fix16_mod(a, b));
            break;
        }
        case BSF_SUB_IMOD: {
            int32_t b = (int32_t)forth_pop(vm), a = (int32_t)forth_pop(vm);
            if (b <= 0) { forth_push(vm, 0); break; }
            int32_t r = a % b;
            if (r < 0) r += b;
            forth_push(vm, (forth_cell_t)r);
            break;
        }
        case BSF_SUB_CLAMP: {
            int32_t hi = (int32_t)forth_pop(vm), lo = (int32_t)forth_pop(vm), x = (int32_t)forth_pop(vm);
            forth_push(vm, (forth_cell_t)fix16_clamp(x, lo, hi));
            break;
        }
        case BSF_SUB_CLAMP01:
            forth_push(vm, (forth_cell_t)fix16_clamp((int32_t)forth_pop(vm), 0, FIX16_ONE));
            break;
        case BSF_SUB_SMOOTHSTEP:
            forth_push(vm, (forth_cell_t)fix16_smoothstep((int32_t)forth_pop(vm)));
            break;
        case BSF_SUB_LSHIFT32: {
            int32_t s = (int32_t)forth_pop(vm), a = (int32_t)forth_pop(vm);
            forth_push(vm, (forth_cell_t)(int32_t)((uint32_t)a << (s & 31)));
            break;
        }
        case BSF_SUB_RSHIFT32: {
            int32_t s = (int32_t)forth_pop(vm), a = (int32_t)forth_pop(vm);
            forth_push(vm, (forth_cell_t)(int32_t)((uint32_t)a >> (s & 31)));
            break;
        }
        case BSF_SUB_F16:    forth_push(vm, (forth_cell_t)fix16_from_int((int32_t)forth_pop(vm))); break;
        case BSF_SUB_TO_INT: forth_push(vm, (forth_cell_t)fix16_to_int((int32_t)forth_pop(vm))); break;
        case BSF_SUB_QUIET:  forth_push(vm, (forth_cell_t)FIX16_QUIET); break;
        case BSF_SUB_PI:     forth_push(vm, (forth_cell_t)FIX16_PI); break;
        case BSF_SUB_2PI:    forth_push(vm, (forth_cell_t)FIX16_TWO_PI); break;
        case BSF_SUB_SIN:    forth_push(vm, (forth_cell_t)fix16_sin((int32_t)forth_pop(vm))); break;
        case BSF_SUB_COS:    forth_push(vm, (forth_cell_t)fix16_cos((int32_t)forth_pop(vm))); break;
        case BSF_SUB_EXP:    forth_push(vm, (forth_cell_t)fix16_exp((int32_t)forth_pop(vm))); break;
        case BSF_SUB_LOG2:   forth_push(vm, (forth_cell_t)fix16_log2((int32_t)forth_pop(vm))); break;
        case BSF_SUB_POW2:   forth_push(vm, (forth_cell_t)fix16_pow2((int32_t)forth_pop(vm))); break;
        case BSF_SUB_TANH:   forth_push(vm, (forth_cell_t)fix16_tanh((int32_t)forth_pop(vm))); break;
        case BSF_SUB_FRAC:   forth_push(vm, (forth_cell_t)fix16_frac((int32_t)forth_pop(vm))); break;
        case BSF_SUB_FLOOR:  forth_push(vm, (forth_cell_t)fix16_floor((int32_t)forth_pop(vm))); break;
        case BSF_SUB_BIT: {
            int32_t k = (int32_t)forth_pop(vm), m = (int32_t)forth_pop(vm);
            forth_push(vm, (forth_cell_t)fix16_bit((uint32_t)m, k));
            break;
        }
        case BSF_SUB_DIGIT: {
            int32_t idx = (int32_t)forth_pop(vm), num = (int32_t)forth_pop(vm);
            forth_push(vm, (forth_cell_t)fix16_digit((uint32_t)num, idx));
            break;
        }
        case BSF_SUB_DIAT:    forth_push(vm, (forth_cell_t)fix16_diat((int32_t)forth_pop(vm))); break;
        case BSF_SUB_HZ_TO_Y: forth_push(vm, (forth_cell_t)fix16_hz_to_y((int32_t)forth_pop(vm))); break;
        case BSF_SUB_Y_TO_HZ: forth_push(vm, (forth_cell_t)fix16_y_to_hz((int32_t)forth_pop(vm))); break;
        case BSF_SUB_NOTE_TO_Y: {
            int32_t midi = (int32_t)forth_pop(vm);
            forth_push(vm, (forth_cell_t)fix16_div(fix16_from_int(midi - 60), fix16_from_int(12)));
            break;
        }
        case BSF_SUB_SAT: {
            int32_t k = (int32_t)forth_pop(vm), x = (int32_t)forth_pop(vm);
            forth_push(vm, (forth_cell_t)fix16_waveshaper(x, k));
            break;
        }
        case BSF_SUB_EV_SEG: {
            fix16_t f1  = (fix16_t)forth_pop(vm);
            fix16_t dur = (fix16_t)forth_pop(vm);
            fix16_t f0  = (fix16_t)forth_pop(vm);
            fix16_t t0  = (fix16_t)forth_pop(vm);
            fix16_t t   = (fix16_t)forth_pop(vm);
            if (t < t0 || t >= t0 + dur || dur <= 0 || f0 <= 0) {
                forth_push(vm, (forth_cell_t)FIX16_QUIET);
            } else if (f1 <= 0 || f1 == f0) {
                forth_push(vm, (forth_cell_t)fix16_clamp(fix16_hz_to_y(f0), fix16_from_int(-3), fix16_from_int(3)));
            } else {
                fix16_t p  = fix16_clamp(fix16_div(t - t0, fix16_mul(dur, 49152)), 0, FIX16_ONE);
                fix16_t y0 = fix16_hz_to_y(f0);
                fix16_t y1 = fix16_hz_to_y(f1);
                forth_push(vm, (forth_cell_t)fix16_clamp(y0 + fix16_mul(y1 - y0, p), fix16_from_int(-3), fix16_from_int(3)));
            }
            break;
        }
        case BSF_SUB_EV_RESET:
            s_ev_acc = FIX16_QUIET;
            break;
        case BSF_SUB_EV: {
            fix16_t dur = (fix16_t)forth_pop(vm);
            fix16_t f0  = (fix16_t)forth_pop(vm);
            fix16_t t0  = (fix16_t)forth_pop(vm);
            fix16_t t   = (fix16_t)forth_pop(vm);
            if (s_ev_acc == FIX16_QUIET && t >= t0 && t < t0 + dur && f0 > 0) {
                s_ev_acc = fix16_clamp(fix16_hz_to_y(f0), fix16_from_int(-3), fix16_from_int(3));
            }
            break;
        }
        case BSF_SUB_EV_SLIDE: {
            fix16_t f1  = (fix16_t)forth_pop(vm);
            fix16_t dur = (fix16_t)forth_pop(vm);
            fix16_t f0  = (fix16_t)forth_pop(vm);
            fix16_t t0  = (fix16_t)forth_pop(vm);
            fix16_t t   = (fix16_t)forth_pop(vm);
            if (s_ev_acc == FIX16_QUIET && t >= t0 && t < t0 + dur && dur > 0 && f0 > 0) {
                if (f1 <= 0 || f1 == f0) {
                    s_ev_acc = fix16_clamp(fix16_hz_to_y(f0), fix16_from_int(-3), fix16_from_int(3));
                } else {
                    fix16_t p  = fix16_clamp(fix16_div(t - t0, fix16_mul(dur, 49152)), 0, FIX16_ONE);
                    fix16_t y0 = fix16_hz_to_y(f0);
                    fix16_t y1 = fix16_hz_to_y(f1);
                    s_ev_acc   = fix16_clamp(y0 + fix16_mul(y1 - y0, p), fix16_from_int(-3), fix16_from_int(3));
                }
            }
            break;
        }
        case BSF_SUB_EV_MIDI: {
            fix16_t dur  = (fix16_t)forth_pop(vm);
            int32_t midi = (int32_t)forth_pop(vm);
            fix16_t t0   = (fix16_t)forth_pop(vm);
            fix16_t t    = (fix16_t)forth_pop(vm);
            if (s_ev_acc == FIX16_QUIET && t >= t0 && t < t0 + dur) {
                fix16_t y = fix16_div(fix16_from_int(midi - 60), fix16_from_int(12));
                s_ev_acc  = fix16_clamp(y, fix16_from_int(-3), fix16_from_int(3));
            }
            break;
        }
        case BSF_SUB_EV_FETCH:
            forth_push(vm, (forth_cell_t)s_ev_acc);
            break;
        case BSF_SUB_VOICE_SET: {
            int32_t idx = (int32_t)forth_pop(vm), mode = (int32_t)forth_pop(vm), y = (int32_t)forth_pop(vm);
            bsf_dsp_voice_set(idx, y, mode);
            break;
        }
        case BSF_SUB_VOICE_FREQ: { int32_t idx = (int32_t)forth_pop(vm), y = (int32_t)forth_pop(vm); bsf_dsp_voice_freq(idx, y); break; }
        case BSF_SUB_VOICE_MODE: { int32_t idx = (int32_t)forth_pop(vm), m = (int32_t)forth_pop(vm); bsf_dsp_voice_mode(idx, m); break; }
        case BSF_SUB_VOICE_AMP:  { int32_t idx = (int32_t)forth_pop(vm), a = (int32_t)forth_pop(vm); bsf_dsp_voice_amp(idx, a); break; }
        case BSF_SUB_VOICE_PAN:  { int32_t idx = (int32_t)forth_pop(vm), p = (int32_t)forth_pop(vm); bsf_dsp_voice_pan(idx, p); break; }
        case BSF_SUB_VOICE_ON:   bsf_dsp_voice_on((int32_t)forth_pop(vm)); break;
        case BSF_SUB_VOICE_OFF:  bsf_dsp_voice_off((int32_t)forth_pop(vm)); break;
        case BSF_SUB_VOICE_FILTER: {
            int32_t idx = (int32_t)forth_pop(vm), q = (int32_t)forth_pop(vm);
            int32_t cut = (int32_t)forth_pop(vm), tp = (int32_t)forth_pop(vm);
            bsf_dsp_voice_filter(idx, tp, cut, q);
            break;
        }
        case BSF_SUB_VOICE_FM: {
            int32_t idx = (int32_t)forth_pop(vm), ind = (int32_t)forth_pop(vm), rat = (int32_t)forth_pop(vm);
            bsf_dsp_voice_fm(idx, rat, ind);
            break;
        }
        case BSF_SUB_VOICE_SAT: { int32_t idx = (int32_t)forth_pop(vm), k = (int32_t)forth_pop(vm); bsf_dsp_voice_sat(idx, k); break; }
        case BSF_SUB_VOICE_LFO: {
            int32_t idx = (int32_t)forth_pop(vm), dep = (int32_t)forth_pop(vm), rat = (int32_t)forth_pop(vm);
            bsf_dsp_voice_lfo(idx, rat, dep);
            break;
        }
        case BSF_SUB_VOICE_AM: {
            int32_t idx = (int32_t)forth_pop(vm), dep = (int32_t)forth_pop(vm), rat = (int32_t)forth_pop(vm);
            bsf_dsp_voice_am(idx, rat, dep);
            break;
        }
        case BSF_SUB_REVERB:   bsf_dsp_set_reverb((fix16_t)forth_pop(vm)); break;
        case BSF_SUB_ECHO: {
            int32_t mix = (int32_t)forth_pop(vm), fb = (int32_t)forth_pop(vm), dms = (int32_t)forth_pop(vm);
            bsf_dsp_set_echo(dms, fb, mix);
            break;
        }
        case BSF_SUB_VECHO: {
            int32_t idx = (int32_t)forth_pop(vm), mix = (int32_t)forth_pop(vm);
            int32_t fb  = (int32_t)forth_pop(vm), dms = (int32_t)forth_pop(vm);
            bsf_dsp_voice_echo(idx, dms, fb, mix);
            break;
        }
        case BSF_SUB_VOICES_N:      bsf_dsp_set_voice_count((int32_t)forth_pop(vm)); break;
        case BSF_SUB_Y_OUT:         bsf_dsp_y_out((fix16_t)forth_pop(vm)); break;
        case BSF_SUB_X_FETCH:       forth_push(vm, (forth_cell_t)bsf_dsp_get_x()); break;
        case BSF_SUB_PART_FETCH:    forth_push(vm, (forth_cell_t)bsf_dsp_get_part()); break;
        case BSF_SUB_SAMPLES_FETCH: forth_push(vm, (forth_cell_t)bsf_dsp_get_samples()); break;
        default:
            forth_abort(vm, "BSF unknown extension op");
            break;
    }
}

static void reg_bsf(const char *name, uint8_t sub) {
    forth_register_prim2(&s_bsf_vm, name, FORTH_TOK_PFX_BSF, sub);
}

static void bsf_vm_reset_all(void) {
    ForthVMConfig cfg;
    forth_fbc_reset_modules();
    memset(&cfg, 0, sizeof(cfg));
    cfg.dstack      = s_bsf_dstack;
    cfg.dstack_cap  = BSF_DSTACK_MAX;
    cfg.rstack      = s_bsf_rstack;
    cfg.rstack_cap  = BSF_RSTACK_MAX;
    cfg.cstack      = s_bsf_cstack;
    cfg.cstack_cap  = BSF_CSTACK_MAX;
    cfg.arena       = s_bsf_arena;
    cfg.arena_cap   = BSF_ARENA_BYTES;
    cfg.ram         = s_bsf_arena;
    cfg.ram_cap     = BSF_ARENA_BYTES;
    cfg.user_xt     = s_bsf_user_xt;
    cfg.user_xt_cap = BSF_USER_XT_MAX;

    forth_vm_init_with_config(&s_bsf_vm, &cfg);
    s_bsf_vm.bsf_fix16_mode = true;
    s_bsf_vm.ext7_dispatch  = bsf_ext7_dispatch;
    s_bsf_vm.max_steps      = BSF_MAX_STEPS;
    s_bsf_vm.emit_fn        = bsf_vm_emit_err;
    s_bsf_vm.include_fn     = bsf_vm_include_cb;

    s_track_eval_xt = -1;
    s_ev_acc        = FIX16_QUIET;
    s_err_pos       = 0;

    forth_register_prim1(&s_bsf_vm, "I*", FORTH_TOK_MULT);
    reg_bsf("I/",         BSF_SUB_IDIV);
    reg_bsf("IMOD",       BSF_SUB_IMOD);
    reg_bsf("*",          BSF_SUB_FMUL);
    reg_bsf("/",          BSF_SUB_FDIV);
    reg_bsf("F*",         BSF_SUB_FMUL);
    reg_bsf("F/",         BSF_SUB_FDIV);
    reg_bsf("*/",         BSF_SUB_STAR_SLASH);
    reg_bsf("MOD",        BSF_SUB_FMOD);
    reg_bsf("CLAMP",      BSF_SUB_CLAMP);
    reg_bsf("CLAMP01",    BSF_SUB_CLAMP01);
    reg_bsf("SMOOTHSTEP", BSF_SUB_SMOOTHSTEP);
    reg_bsf("LSHIFT",     BSF_SUB_LSHIFT32);
    reg_bsf("RSHIFT",     BSF_SUB_RSHIFT32);
    reg_bsf("F16",        BSF_SUB_F16);
    reg_bsf(">INT",       BSF_SUB_TO_INT);
    reg_bsf("QUIET",      BSF_SUB_QUIET);
    reg_bsf("PI",         BSF_SUB_PI);
    reg_bsf("2PI",        BSF_SUB_2PI);
    reg_bsf("SIN",        BSF_SUB_SIN);
    reg_bsf("COS",        BSF_SUB_COS);
    reg_bsf("EXP",        BSF_SUB_EXP);
    reg_bsf("LOG2",       BSF_SUB_LOG2);
    reg_bsf("POW2",       BSF_SUB_POW2);
    reg_bsf("TANH",       BSF_SUB_TANH);
    reg_bsf("FRAC",       BSF_SUB_FRAC);
    reg_bsf("FLOOR",      BSF_SUB_FLOOR);
    reg_bsf("BIT",        BSF_SUB_BIT);
    reg_bsf("DIGIT",      BSF_SUB_DIGIT);
    reg_bsf("DIAT",       BSF_SUB_DIAT);
    reg_bsf("HZ>Y",       BSF_SUB_HZ_TO_Y);
    reg_bsf("Y>HZ",       BSF_SUB_Y_TO_HZ);
    reg_bsf("NOTE>Y",     BSF_SUB_NOTE_TO_Y);
    reg_bsf("SAT",        BSF_SUB_SAT);
    reg_bsf("EV-SEG",     BSF_SUB_EV_SEG);
    reg_bsf("EV-RESET",   BSF_SUB_EV_RESET);
    reg_bsf("EV",         BSF_SUB_EV);
    reg_bsf("EV-SLIDE",   BSF_SUB_EV_SLIDE);
    reg_bsf("EV-MIDI",    BSF_SUB_EV_MIDI);
    reg_bsf("EV@",        BSF_SUB_EV_FETCH);
    reg_bsf("VOICE-SET",     BSF_SUB_VOICE_SET);
    reg_bsf("VOICE-FREQ!",   BSF_SUB_VOICE_FREQ);
    reg_bsf("VOICE-MODE!",   BSF_SUB_VOICE_MODE);
    reg_bsf("VOICE-AMP!",    BSF_SUB_VOICE_AMP);
    reg_bsf("VOICE-PAN!",    BSF_SUB_VOICE_PAN);
    reg_bsf("VOICE-ON",      BSF_SUB_VOICE_ON);
    reg_bsf("VOICE-OFF",     BSF_SUB_VOICE_OFF);
    reg_bsf("VOICE-FILTER!", BSF_SUB_VOICE_FILTER);
    reg_bsf("VOICE-FM!",     BSF_SUB_VOICE_FM);
    reg_bsf("VOICE-SAT!",    BSF_SUB_VOICE_SAT);
    reg_bsf("VOICE-LFO!",    BSF_SUB_VOICE_LFO);
    reg_bsf("VOICE-AM!",     BSF_SUB_VOICE_AM);
    reg_bsf("REVERB!",       BSF_SUB_REVERB);
    reg_bsf("ECHO!",         BSF_SUB_ECHO);
    reg_bsf("VECHO!",        BSF_SUB_VECHO);
    reg_bsf("VOICES-N!",     BSF_SUB_VOICES_N);
    reg_bsf("Y-OUT",         BSF_SUB_Y_OUT);
    reg_bsf("X@",            BSF_SUB_X_FETCH);
    reg_bsf("PART@",         BSF_SUB_PART_FETCH);
    reg_bsf("SAMPLES@",      BSF_SUB_SAMPLES_FETCH);
}

static void bsf_vm_save_watermark(void) {
    forth_vm_mark(&s_bsf_vm, &s_bsf_mark);
}

static void bsf_vm_restore_watermark(void) {
    forth_vm_rewind(&s_bsf_vm, &s_bsf_mark);
    s_track_eval_xt = -1;
}

static int bsf_vm_resolve_track_entry(void) {
    s_track_eval_xt = forth_find_xt(&s_bsf_vm, "TRACK-EVAL");
    return (s_track_eval_xt >= 0) ? 0 : -1;
}

static int bsf_vm_run_track_eval(fix16_t x_pos, int32_t part_idx) {
    if (s_track_eval_xt < 0) return -1;
    forth_vm_reset_stacks(&s_bsf_vm);
    forth_push(&s_bsf_vm, (forth_cell_t)x_pos);
    forth_push(&s_bsf_vm, (forth_cell_t)part_idx);
    return forth_exec_xt(&s_bsf_vm, s_track_eval_xt);
}

int bsf_compile_source(const char *src, const char *origin) {
    ForthVMMark mark;
    if (!src) return -1;
    forth_vm_mark(&s_bsf_vm, &mark);
    s_bsf_vm.last_error = 0;
    if (forth_eval(&s_bsf_vm, src) != 0) return -1;
    if (s_bsf_vm.state) {
        bsf_dsp_set_error("Unterminated colon definition (missing ;)");
        s_bsf_vm.state = false;
        return -1;
    }
    /* Cache failure must not stop playback. The sample loop does not call this. */
    if (origin) {
        (void)forth_fbc_shadow(&s_bsf_vm, &mark, origin, s_fbc_image, sizeof(s_fbc_image), NULL, 0);
    }
    return 0;
}

static int bsf_read_bytes(const char *path, void *buf, size_t cap, size_t *out_len) {
    size_t n = 0;
    if (!path || !buf || cap == 0) return -1;
    if (vfs_read_blob(path, buf, cap, &n) == 0 && n > 0) {
        if (out_len) *out_len = n;
        return 0;
    }
#if BTRON_HOSTED || defined(__STDC_HOSTED__)
    {
        const char *rel = path;
        char candidates[4][256];
        int i;
        if (strncmp(path, "/SYS/", 5) == 0) rel = path + 5;
        else if (path[0] == '/') rel = path + 1;
        snprintf(candidates[0], sizeof(candidates[0]), "%s", path);
        snprintf(candidates[1], sizeof(candidates[1]), "assets/%s", rel);
        snprintf(candidates[2], sizeof(candidates[2]), "btron/assets/%s", rel);
        snprintf(candidates[3], sizeof(candidates[3]), "../btron/assets/%s", rel);
        for (i = 0; i < 4; i++) {
            FILE *f = fopen(candidates[i], "rb");
            long sz;
            size_t rd;
            if (!f) continue;
            if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return -1; }
            sz = ftell(f);
            if (sz <= 0 || (size_t)sz > cap) { fclose(f); continue; }
            if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return -1; }
            rd = fread(buf, 1, (size_t)sz, f);
            fclose(f);
            if (rd != (size_t)sz) continue;
            if (out_len) *out_len = rd;
            return 0;
        }
    }
#endif
    return -1;
}

int bsf_read_text_file(const char *path, char *buf, size_t cap, size_t *out_len) {
    size_t n = 0;
    if (!path || !buf || cap < 2) return -1;
    if (bsf_read_bytes(path, buf, cap - 1, &n) != 0) return -1;
    buf[n] = '\0';
    if (out_len) *out_len = n;
    return 0;
}

/* Sibling /SYS/synth/.../name.bsf → name.fbc. 0 when the image loads. */
static int bsf_try_load_fbc(const char *src_path) {
    char sib[256];
    size_t nlen;
    size_t n = 0;
    char entry[32];
    const char *dot;
    ForthVMMark mark;
    if (!src_path) return -1;
    nlen = strlen(src_path);
    if (nlen < 5 || nlen >= sizeof(sib)) return -1;
    memcpy(sib, src_path, nlen + 1);
    dot = strrchr(sib, '.');
    if (!dot || strchr(dot, '/')) return -1;
    if ((size_t)(dot - sib) + 4 >= sizeof(sib)) return -1;
    memcpy((char *)dot, ".fbc", 5);
    if (bsf_read_bytes(sib, s_fbc_image, sizeof(s_fbc_image), &n) != 0) return -1;
    /* A truncated image must not leave user words that shift later tokens. */
    forth_vm_mark(&s_bsf_vm, &mark);
    if (forth_fbc_load(&s_bsf_vm, s_fbc_image, n, entry, sizeof(entry)) != 0) {
        forth_vm_rewind(&s_bsf_vm, &mark);
        return -1;
    }
    return 0;
}

/* ── Voice Reset & Default Initialization ────────────────────────── */
static void reset_voices(void) {
    memset(s_voices, 0, sizeof(s_voices));
    for (int i = 0; i < BSF_MAX_VOICES; i++) {
        s_voices[i].y_pitch = FIX16_QUIET;
        s_voices[i].prev_y = FIX16_QUIET;
        s_voices[i].amp = 0.65f;
        s_voices[i].pan = (i % 2 == 0) ? -0.18f : 0.18f;
        s_voices[i].fm_ratio = 2.76f;
        s_voices[i].fm_index = 1.8f;
        s_voices[i].sat_k = 25.0f;
        s_voices[i].lfo_rate = 5.8f;
        s_voices[i].lfo_depth = 0.020f;
        s_voices[i].am_rate = 32.26f;
        s_voices[i].am_depth = 0.45f;
        s_voices[i].filt_cutoff = 1200.0f;
        s_voices[i].filt_q = 2.0f;
        s_voices[i].pno_br = 1.0f;
        s_voices[i].pno_dc = 1.0f;
        voice_update_svf(&s_voices[i]);
        s_telem.voice_y[i] = FIX16_QUIET;
        s_telem.voice_mode[i] = BSF_MODE_SINE;
        s_telem.voice_active[i] = false;
        s_telem.voice_echo_active[i] = false;
    }
    memset(s_comb_buf, 0, sizeof(s_comb_buf));
    memset(s_comb_idx, 0, sizeof(s_comb_idx));
    memset(s_comb_lp, 0, sizeof(s_comb_lp));
    memset(s_vecho_l, 0, sizeof(s_vecho_l));
    memset(s_vecho_r, 0, sizeof(s_vecho_r));
    memset(s_vecho_idx, 0, sizeof(s_vecho_idx));
    memset(s_vecho_lp_l, 0, sizeof(s_vecho_lp_l));
    memset(s_vecho_lp_r, 0, sizeof(s_vecho_lp_r));
    memset(s_vecho_wet, 0, sizeof(s_vecho_wet));
    memset(s_vecho_sec, 0, sizeof(s_vecho_sec));
    memset(s_vecho_fb, 0, sizeof(s_vecho_fb));
    memset(s_vecho_pp, 0, sizeof(s_vecho_pp));
    for (int e = 0; e < BSF_ECHO_VOICES; e++) {
        s_vecho_del_l[e] = 17640u;
        s_vecho_del_r[e] = 18346u;
        s_vecho_damp[e]  = 0.36f;
    }
    s_warm_lp_l = 0.0f;
    s_warm_lp_r = 0.0f;
    s_active_smooth = 2.0f;
    s_agc_rms = BSF_AGC_TARGET_RMS;
    s_agc_gain = 1.0f;
}

/* ── Header Metadata Parser for .bsf Tracks ──────────────────────── */
static void parse_track_metadata(const char *src, const char *path, BsfTrackInfo *info, int fallback_id) {
    char path_copy[128];
    strncpy(path_copy, path ? path : "", sizeof(path_copy) - 1);
    path_copy[sizeof(path_copy) - 1] = '\0';

    memset(info, 0, sizeof(*info));
    info->id = fallback_id;
    info->category = (fallback_id <= 16) ? BSF_CAT_MATH_SYNTH
                   : (fallback_id <= 20) ? BSF_CAT_BSOUND_DSP
                                         : BSF_CAT_COMPOSITION;
    snprintf(info->title, sizeof(info->title), "TRACK %02d", fallback_id);
    strncpy(info->filepath, path_copy, sizeof(info->filepath) - 1);
    info->part_count = 1;
    info->speed = fix16_from_float(2.0f);
    info->reverb_mix = 0.0f;
    info->gain = 1.0f;

    const char *p = src;
    while (p && *p) {
        const char *eol = strchr(p, '\n');
        size_t len = eol ? (size_t)(eol - p) : strlen(p);
        if (len > 3 && p[0] == '\\' && p[1] == ' ' && p[2] == '@') {
            char line[300];
            size_t body_len = len - 3;
            size_t clen = (body_len < sizeof(line) - 1) ? body_len : (sizeof(line) - 1);
            memcpy(line, p + 3, clen);
            line[clen] = '\0';
            while (clen > 0 && (line[clen - 1] == '\r' || line[clen - 1] == '\n' || line[clen - 1] == ' ')) {
                line[--clen] = '\0';
            }
            if (strncmp(line, "ID ", 3) == 0) {
                info->id = (int)strtol(line + 3, NULL, 10);
            } else if (strncmp(line, "TITLE ", 6) == 0) {
                strncpy(info->title, line + 6, sizeof(info->title) - 1);
            } else if (strncmp(line, "SUBTITLE ", 9) == 0) {
                strncpy(info->subtitle, line + 9, sizeof(info->subtitle) - 1);
            } else if (strncmp(line, "PARTS ", 6) == 0) {
                int pc = (int)strtol(line + 6, NULL, 10);
                if (pc >= 1 && pc <= BSF_MAX_PARTS) info->part_count = pc;
            } else if (strncmp(line, "PART ", 5) == 0) {
                /* Format: PART <1-based-idx> <name> */
                char *endp = NULL;
                int pi = (int)strtol(line + 5, &endp, 10) - 1;
                if (pi >= 0 && pi < BSF_MAX_PARTS && endp) {
                    while (*endp == ' ') endp++;
                    strncpy(info->part_names[pi], endp, sizeof(info->part_names[pi]) - 1);
                }
            } else if (strncmp(line, "SPEED ", 6) == 0) {
                float sp = (float)atof(line + 6);
                if (sp > 0.1f && sp < 32.0f) info->speed = fix16_from_float(sp);
            } else if (strncmp(line, "REVERB ", 7) == 0) {
                float rv = (float)atof(line + 7);
                if (rv >= 0.0f && rv <= 0.65f) info->reverb_mix = rv;
            } else if (strncmp(line, "GAIN ", 5) == 0) {
                float gn = (float)atof(line + 5);
                if (gn >= 0.1f && gn <= 4.0f) info->gain = gn;
            } else if (strncmp(line, "FORMULA ", 8) == 0) {
                strncpy(info->formula, line + 8, sizeof(info->formula) - 1);
            } else if (strncmp(line, "CATEGORY ", 9) == 0) {
                if (strstr(line + 9, "COMP")) info->category = BSF_CAT_COMPOSITION;
                else if (strstr(line + 9, "DSP") || strstr(line + 9, "SHIM")) info->category = BSF_CAT_BSOUND_DSP;
                else info->category = BSF_CAT_MATH_SYNTH;
            }
        }
        if (!eol) break;
        p = eol + 1;
    }

    for (int i = 0; i < info->part_count; i++) {
        if (info->part_names[i][0] == '\0') {
            snprintf(info->part_names[i], sizeof(info->part_names[i]), "Part %d/%d", i + 1, info->part_count);
        }
    }
}

/* Tokens added by one library stay in the VM. Record that span so a later
 * track image can name the module. The file being saved is not noted yet. */
static void bsf_note_span(const char *path, uint16_t before) {
    uint16_t after = s_bsf_vm.user_xt_count;
    if (path && after > before) {
        forth_fbc_note_module(before, (uint16_t)(after - before), path);
    }
}

/* ── Base Library Loading & Catalogue Scanning ───────────────────── */
int bsf_load_base_libraries(void) {
    bsf_vm_reset_all();
    s_telem.last_error[0] = '\0';

    /* 1. Primitives. A sibling .fbc is loaded as bytecode; source is compiled only when it is absent. */
    for (int i = 0; i < BSF_MAX_PRIMS; i++) {
        size_t len = 0;
        uint16_t before = s_bsf_vm.user_xt_count;
        if (bsf_try_load_fbc(k_prims[i].filepath) == 0) {
            bsf_note_span(k_prims[i].filepath, before);
            continue;
        }
        if (bsf_read_text_file(k_prims[i].filepath, s_file_buf, sizeof(s_file_buf), &len) != 0) {
            char err[128];
            snprintf(err, sizeof(err), "Missing primitive: %s", k_prims[i].filepath);
            bsf_dsp_set_error(err);
            return -1;
        }
        if (bsf_compile_source(s_file_buf, k_prims[i].filepath) != 0) {
            return -1;
        }
        bsf_note_span(k_prims[i].filepath, before);
    }

    /* 2. Shims, same order as the catalogue so user tokens match the cached images. */
    for (int i = 0; i < BSF_MAX_SHIMS; i++) {
        size_t len = 0;
        uint16_t before = s_bsf_vm.user_xt_count;
        if (bsf_try_load_fbc(k_shims[i].filepath) == 0) {
            bsf_note_span(k_shims[i].filepath, before);
            continue;
        }
        if (bsf_read_text_file(k_shims[i].filepath, s_file_buf, sizeof(s_file_buf), &len) != 0) {
            char err[128];
            snprintf(err, sizeof(err), "Missing shim: %s", k_shims[i].filepath);
            bsf_dsp_set_error(err);
            return -1;
        }
        if (bsf_compile_source(s_file_buf, k_shims[i].filepath) != 0) {
            return -1;
        }
        bsf_note_span(k_shims[i].filepath, before);
    }

    bsf_vm_save_watermark();
    s_base_loaded = true;
    return 0;
}

/* Join a shell-relative name onto the volume cwd. Absolute paths stay as given.
 * Host tests leave g_cwd_path empty, so asset-relative names are unchanged. */
static void bsf_qualify_source(const char *path, char *dst, size_t cap) {
    size_t cwd_n;
    if (!dst || cap == 0) return;
    dst[0] = '\0';
    if (!path) return;
    if (path[0] == '/' || g_cwd_path[0] == '\0') {
        snprintf(dst, cap, "%s", path);
        return;
    }
    cwd_n = strlen(g_cwd_path);
    if (cwd_n > 0 && g_cwd_path[cwd_n - 1] == '/') snprintf(dst, cap, "%s%s", g_cwd_path, path);
    else snprintf(dst, cap, "%s/%s", g_cwd_path, path);
}

static void bsf_copy_shell_err(char *err, size_t err_len, const char *fallback) {
    if (!err || err_len == 0) return;
    if (s_err_pos > 0) {
        s_err_line[s_err_pos] = '\0';
        bsf_dsp_set_error(s_err_line);
        s_err_pos = 0;
    }
    if (s_telem.last_error[0] != '\0') snprintf(err, err_len, "%s", s_telem.last_error);
    else snprintf(err, err_len, "%s", fallback ? fallback : "forthc: compile failed");
}

/* Compile one .bsf on the B-Sound VM (libraries already registered) and
 * write the sibling .fbc. On success, err receives that .fbc path. */
int bsf_shell_compile(const char *path, char *err, size_t err_len) {
    char full[256];
    char sib[256];
    size_t len = 0;
    size_t nlen;
    const char *dot;
    ForthVMMark mark;

    if (err && err_len > 0) err[0] = '\0';
    if (!path || path[0] == '\0') {
        if (err && err_len > 0) snprintf(err, err_len, "forthc: usage: forthc /SYS/mars.fth");
        return -1;
    }
    bsf_qualify_source(path, full, sizeof(full));
    if (!s_base_loaded && bsf_load_base_libraries() != 0) {
        bsf_copy_shell_err(err, err_len, "forthc: B-Sound libraries did not load");
        return -1;
    }
    if (bsf_read_text_file(full, s_file_buf, sizeof(s_file_buf), &len) != 0) {
        if (err && err_len > 0) snprintf(err, err_len, "forthc: cannot open '%s'", path);
        return -1;
    }

    audio_nexus_vm_lock();
    bsf_vm_restore_watermark();
    s_telem.last_error[0] = '\0';
    s_err_pos = 0;
    forth_vm_mark(&s_bsf_vm, &mark);
    s_bsf_vm.last_error = 0;
    if (forth_eval(&s_bsf_vm, s_file_buf) != 0 || s_bsf_vm.state) {
        if (s_bsf_vm.state) {
            bsf_dsp_set_error("Unterminated colon definition (missing ;)");
            s_bsf_vm.state = false;
        }
        forth_vm_rewind(&s_bsf_vm, &mark);
        audio_nexus_vm_unlock();
        bsf_copy_shell_err(err, err_len, "forthc: compile failed");
        return -1;
    }
    if (forth_fbc_shadow(&s_bsf_vm, &mark, full, s_fbc_image, sizeof(s_fbc_image), NULL, 0) != 0) {
        forth_vm_rewind(&s_bsf_vm, &mark);
        audio_nexus_vm_unlock();
        if (err && err_len > 0) snprintf(err, err_len, "forthc: FBC image was not written");
        return -1;
    }
    forth_vm_rewind(&s_bsf_vm, &mark);
    audio_nexus_vm_unlock();

    nlen = strlen(full);
    if (nlen < 5 || nlen >= sizeof(sib)) {
        if (err && err_len > 0) snprintf(err, err_len, "%s", full);
        return 0;
    }
    memcpy(sib, full, nlen + 1);
    dot = strrchr(sib, '.');
    if (!dot || strchr(dot, '/')) {
        if (err && err_len > 0) snprintf(err, err_len, "%s", full);
        return 0;
    }
    memcpy((char *)dot, ".fbc", 5);
    if (err && err_len > 0) snprintf(err, err_len, "%s", sib);
    return 0;
}

int bsf_scan_catalogue(void) {
    s_track_count = 0;
    for (int i = 0; i < 26 && s_track_count < BSF_MAX_TRACKS; i++) {
        size_t len = 0;
        if (bsf_read_text_file(k_default_tracks[i], s_file_buf, sizeof(s_file_buf), &len) == 0) {
            parse_track_metadata(s_file_buf, k_default_tracks[i], &s_tracks[s_track_count], i + 1);
            s_track_count++;
        }
    }
    return s_track_count;
}

int bsf_init(uint32_t sample_rate) {
    if (s_initialized) return 0;
    if (sample_rate == 0) sample_rate = BSF_SAMPLE_RATE;
    s_rate = sample_rate;
    s_pno_br_mul = expf(-8.5f / (float)s_rate);
    s_pno_dc_mul = expf(-2.5f / (float)s_rate);
    memset(&s_telem, 0, sizeof(s_telem));
    s_telem.x_pos = fix16_from_int(-8);
    s_telem.auto_advance = true;
    reset_voices();

    if (!s_base_loaded) {
        (void)bsf_load_base_libraries();
    }
    if (s_track_count == 0) {
        (void)bsf_scan_catalogue();
    }
    if (s_track_count > 0 && s_telem.track_idx >= 0) {
        (void)bsf_select_track(0, 0);
    }
    s_initialized = true;
    return 0;
}

void bsf_close(void) {
    s_telem.playing = false;
    /* Flush queued PCM without closing the shared system B-Audio device */
    virtio_sound_flush();
    s_virtio_open = false;
    reset_voices();
}

int bsf_select_track(int track_idx, int part_idx) {
    if (track_idx < 0 || track_idx >= s_track_count) return -1;
    if (!s_base_loaded && bsf_load_base_libraries() != 0) return -1;

    const BsfTrackInfo *tr = &s_tracks[track_idx];
    if (part_idx < 0) part_idx = 0;
    if (part_idx >= tr->part_count) part_idx = tr->part_count - 1;

    size_t len = 0;
    int have_text = bsf_read_text_file(tr->filepath, s_file_buf, sizeof(s_file_buf), &len) == 0;

    audio_nexus_vm_lock();
    /* Refresh metadata when the source is still on the volume. A lone .fbc keeps the catalogue row. */
    if (have_text) parse_track_metadata(s_file_buf, tr->filepath, &s_tracks[track_idx], tr->id);

    bsf_vm_restore_watermark();
    s_telem.last_error[0] = '\0';
    if (bsf_try_load_fbc(tr->filepath) == 0 && bsf_vm_resolve_track_entry() == 0) {
        reset_voices();
        virtio_sound_flush();
        s_reverb_mix = s_tracks[track_idx].reverb_mix;
        s_telem.track_idx = track_idx;
        s_telem.part_idx = part_idx;
        s_telem.part_count = s_tracks[track_idx].part_count;
        s_telem.x_pos = fix16_from_int(-8);
        s_telem.voice_count = 0;
        audio_nexus_vm_unlock();
        return 0;
    }
    bsf_vm_restore_watermark();
    s_telem.last_error[0] = '\0';
    if (!have_text) {
        bsf_dsp_set_error("Cannot open BSF track file");
        audio_nexus_vm_unlock();
        return -1;
    }
    if (bsf_compile_source(s_file_buf, tr->filepath) != 0) {
        audio_nexus_vm_unlock();
        return -1;
    }
    if (bsf_vm_resolve_track_entry() != 0) {
        bsf_dsp_set_error("BSF track missing TRACK-EVAL word");
        audio_nexus_vm_unlock();
        return -1;
    }

    reset_voices();
    virtio_sound_flush();
    s_reverb_mix = s_tracks[track_idx].reverb_mix;
    s_telem.track_idx = track_idx;
    s_telem.part_idx = part_idx;
    s_telem.part_count = s_tracks[track_idx].part_count;
    s_telem.x_pos = fix16_from_int(-8);
    s_telem.voice_count = 0;
    audio_nexus_vm_unlock();
    return 0;
}

int bsf_set_part(int part_idx) {
    if (s_telem.track_idx < 0 || s_telem.track_idx >= s_track_count) return -1;
    const BsfTrackInfo *tr = &s_tracks[s_telem.track_idx];
    if (part_idx < 0) part_idx = 0;
    if (part_idx >= tr->part_count) part_idx = tr->part_count - 1;
    s_telem.part_idx = part_idx;
    s_telem.x_pos = fix16_from_int(-8);
    virtio_sound_flush();
    return 0;
}

int bsf_reload(void) {
    bool was_playing = s_telem.playing;
    int tr = s_telem.track_idx;
    int pt = s_telem.part_idx;
    s_telem.playing = false;
    virtio_sound_flush();

    if (bsf_load_base_libraries() != 0) return -1;
    if (tr < 0 || tr >= s_track_count) tr = 0;
    if (bsf_select_track(tr, pt) != 0) return -1;
    if (was_playing) bsf_play();
    return 0;
}

void bsf_play(void) {
    if (!s_initialized) bsf_init(BSF_SAMPLE_RATE);
    if (!virtio_sound_is_ready()) {
        if (virtio_sound_open(s_rate, 2) == 0) {
            s_virtio_open = true;
        }
    } else {
        s_virtio_open = true;
    }
    s_telem.playing = true;
}

void bsf_pause(void) { s_telem.playing = false; virtio_sound_flush(); }
void bsf_stop(void)  { s_telem.playing = false; s_telem.x_pos = fix16_from_int(-8); virtio_sound_flush(); reset_voices(); }
void bsf_toggle_play(void) { if (s_telem.playing) bsf_pause(); else bsf_play(); }
void bsf_toggle_mute(void) { s_telem.muted = !s_telem.muted; if (s_telem.muted) virtio_sound_flush(); }
void bsf_toggle_auto_advance(void) { s_telem.auto_advance = !s_telem.auto_advance; }
bool bsf_is_playing(void) { return s_telem.playing; }

void bsf_set_x(fix16_t x_pos) {
    s_telem.x_pos = fix16_clamp(x_pos, fix16_from_int(-8), fix16_from_int(8));
    virtio_sound_flush();
}

/* ── Pure Preview Evaluation (Visualizer Curve Plotting) ─────────── */
int bsf_eval_preview(fix16_t x_pos, int part_idx,
                     fix16_t *out_y, uint8_t *out_modes, int max_voices) {
    if (!out_y || max_voices <= 0) return 0;
    int lim = (max_voices < BSF_MAX_VOICES) ? max_voices : BSF_MAX_VOICES;
    audio_nexus_vm_lock();
    for (int i = 0; i < lim; i++) {
        s_prev_y[i] = FIX16_QUIET;
        s_prev_modes[i] = BSF_MODE_SINE;
        s_prev_echo_sec[i] = 0.0f;
        s_prev_echo_fb[i] = 0.0f;
        s_prev_echo_wet[i] = 0.0f;
    }
    s_prev_count = 0;
    s_y_out_cursor = 0;
    s_preview_mode = true;
    (void)bsf_vm_run_track_eval(x_pos, part_idx);
    s_preview_mode = false;

    int cnt = (s_prev_count < lim) ? s_prev_count : lim;
    for (int i = 0; i < cnt; i++) {
        out_y[i] = s_prev_y[i];
        if (out_modes) out_modes[i] = s_prev_modes[i];
    }
    audio_nexus_vm_unlock();
    return cnt;
}

void bsf_get_preview_echo(int voice, float *out_sec, float *out_fb, float *out_wet) {
    if (voice < 0 || voice >= BSF_MAX_VOICES) {
        if (out_sec) *out_sec = 0.0f;
        if (out_fb)  *out_fb  = 0.0f;
        if (out_wet) *out_wet = 0.0f;
        return;
    }
    if (out_sec) *out_sec = s_prev_echo_sec[voice];
    if (out_fb)  *out_fb  = s_prev_echo_fb[voice];
    if (out_wet) *out_wet = s_prev_echo_wet[voice];
}

/* ── Oscillator & Filter Synthesis (Per-Sample, Zero Heap) ───────── */
static inline float fast_noise(void) {
    uint32_t x = s_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s_rng = x;
    return ((float)(int32_t)x) * (1.0f / 2147483648.0f);
}

static inline float fast_sin_u32(uint32_t ph) {
    fix16_t s = fix16_sin_norm((fix16_t)(ph >> 16));
    return fix16_to_float(s);
}

static inline float fast_tri(float ph_f) {
    /* Exact sin-phase (2/pi)*arcsin(sin(2*pi*ph_f)) for phase-coherent mixing */
    if (ph_f < 0.25f) return 4.0f * ph_f;
    if (ph_f < 0.75f) return 2.0f - 4.0f * ph_f;
    return 4.0f * ph_f - 4.0f;
}

static inline float fast_saw4(uint32_t ph) {
    /* 4-harmonic band-limited sawtooth (ch03-waveforms-dsp Def. 3.2) */
    return 0.62f * (fast_sin_u32(ph)
                    - 0.50f * fast_sin_u32(ph * 2u)
                    + 0.333333f * fast_sin_u32(ph * 3u)
                    - 0.25f * fast_sin_u32(ph * 4u));
}

static inline float svf_process(BsfVoice *v, float x, uint8_t type) {
    /* Cytomic / Zavalishin TPT 2-pole resonant SVF (zero transcendentals, zero div) */
    float v3 = x - v->bp_s2;
    float v1 = v->svf_a1 * v->bp_s1 + v->svf_a2 * v3;
    float v2 = v->bp_s2 + v->svf_a2 * v->bp_s1 + v->svf_a3 * v3;
    v->bp_s1 = 2.0f * v1 - v->bp_s1;
    v->bp_s2 = 2.0f * v2 - v->bp_s2;
    if (type == 1u) return v2;                               /* Resonant LP */
    if (type == 2u) return x - v->svf_k * v1 - v2;           /* Resonant HP */
    return v->svf_k * v1;                                    /* Unity-peak BP */
}

static inline float synth_voice_sample(BsfVoice *v, float inv_sr) {
    float f = fix16_to_float(v->freq_hz);
    if (f < 20.0f) f = 20.0f;
    if (f > 14000.0f) f = 14000.0f;

    /* LFO vibrato modulation (ch03-waveforms-dsp Eq. 17) */
    if (v->mode == BSF_MODE_LFO) {
        v->lfo_phase += (uint32_t)(v->lfo_rate * inv_sr * 4294967296.0f);
        float lfo = fast_sin_u32(v->lfo_phase);
        f *= (1.0f + lfo * v->lfo_depth * 0.693147f);
    }

    uint32_t inc = (uint32_t)(f * inv_sr * 4294967296.0f);
    v->phase += inc;
    float ph_f = (float)(v->phase >> 16) * (1.0f / 65536.0f); /* [0..1) */
    float s1 = fast_sin_u32(v->phase);
    float s = 0.0f;

    switch (v->mode) {
        case BSF_MODE_SINE: {
            s = (f < 95.0f) ? (0.90f * s1 + 0.10f * fast_sin_u32(v->phase << 1)) : s1;
            break;
        }
        case BSF_MODE_TRI: {
            s = fast_tri(ph_f);
            break;
        }
        case BSF_MODE_SAW:
        case BSF_MODE_LFO: {
            s = fast_saw4(v->phase);
            break;
        }
        case BSF_MODE_PLS: {
            s = 0.78f * fix16_to_float(fix16_tanh(fix16_from_float(3.4f * s1)));
            break;
        }
        case BSF_MODE_FM: {
            /* 2-Op FM synthesis (ch03-waveforms-dsp Eq. 12) */
            v->fm_phase += (uint32_t)(f * v->fm_ratio * inv_sr * 4294967296.0f);
            float mod = v->fm_index * fast_sin_u32(v->fm_phase);
            uint32_t ph_m = v->phase + (uint32_t)(int32_t)(mod * 683565276.0f);
            s = fast_sin_u32(ph_m);
            break;
        }
        case BSF_MODE_AM: {
            /* 4-harmonic band-limited saw with AM/tremolo (ch03-waveforms-dsp Eq. 19) */
            v->am_phase += (uint32_t)(v->am_rate * inv_sr * 4294967296.0f);
            float d = v->am_depth;
            if (d < 0.0f) d = 0.0f;
            if (d > 1.0f) d = 1.0f;
            float env_am = (1.0f - d) + d * fast_sin_u32(v->am_phase);
            s = fast_saw4(v->phase) * env_am;
            break;
        }
        case BSF_MODE_NSE: {
            /* Pitch-adaptive deterministic xorshift32 noise (ch03-waveforms-dsp Def. 3.5) */
            float n = fast_noise();
            if (f > 900.0f) {
                /* High percussion (hats/claps): shaped HP brush + metallic FM ping */
                v->hp_state += 0.45f * (n - v->hp_state);
                v->fm_phase += (uint32_t)(f * 2.76f * inv_sr * 4294967296.0f);
                float hp = n - v->hp_state;
                s = hp * 0.45f + s1 * fast_sin_u32(v->fm_phase) * 0.18f;
            } else {
                /* Low/mid percussion (snares/toms): LP body noise + fundamental */
                v->lp_state += 0.12f * (n - v->lp_state);
                s = v->lp_state * 0.72f + s1 * 0.28f;
            }
            break;
        }
        case BSF_MODE_SAT: {
            /* B-Sound WaveShaper C_k(x) normalized by C_k(1) (ch03-waveforms-dsp Eq. 14) */
            float raw;
            if (f < 100.0f) {
                raw = s1 * 1.45f;
            } else {
                float sq = fix16_to_float(fix16_tanh(fix16_from_float(2.4f * s1)));
                raw = (fast_saw4(v->phase) * 0.65f + sq * 0.45f) * 1.35f;
            }
            float k = v->sat_k;
            if (k < 0.0f) k = 0.0f;
            if (k > 100.0f) k = 100.0f;
            s = (raw * (3.14159265f + k)) / (3.14159265f + k * fabsf(raw));
            break;
        }
        case BSF_MODE_LPF: {
            /* Resonant 2-pole TPT SVF Low-Pass honoring filt_cutoff & filt_q */
            float saw3 = 0.65f * (s1 - 0.50f * fast_sin_u32(v->phase * 2u)
                                  + 0.333333f * fast_sin_u32(v->phase * 3u));
            float raw = saw3 + 0.35f * fast_tri(ph_f);
            s = svf_process(v, raw, 1u) * 1.30f;
            break;
        }
        case BSF_MODE_HPF: {
            /* Resonant 2-pole TPT SVF High-Pass honoring filt_cutoff & filt_q */
            float raw = 0.65f * fast_saw4(v->phase) + 0.35f * fast_noise();
            s = svf_process(v, raw, 2u) * 1.25f;
            break;
        }
        case BSF_MODE_BPF: {
            /* Resonant 2-pole TPT SVF Band-Pass honoring filt_cutoff & filt_q */
            float raw = 0.65f * fast_tri(ph_f) + 0.30f * fast_noise();
            s = svf_process(v, raw, 3u) * 1.35f;
            break;
        }
        case BSF_MODE_PNO:
        case BSF_MODE_ECHO: {
            /* Acoustic Piano-Drop Primitive (ch03-waveforms-dsp Def. 3.3, zero expf per sample) */
            float br = v->pno_br;
            float dc = v->pno_dc;
            v->pno_age += inv_sr;
            v->pno_br *= s_pno_br_mul;
            v->pno_dc *= s_pno_dc_mul;
            float body = 0.16f + 0.84f * dc;
            float hi_roll = (f > 480.0f) ? 0.55f : 1.0f;
            float a2 = 0.20f + 0.18f * br;
            float a3 = 0.06f + 0.12f * br;
            float a4 = 0.05f * br;
            s = 1.15f * body * (0.78f * s1
                                + hi_roll * (a2 * fast_sin_u32(v->phase * 2u)
                                             + a3 * fast_sin_u32(v->phase * 3u)
                                             + a4 * fast_sin_u32(v->phase * 4u)));
            break;
        }
        case BSF_MODE_RVB: {
            /* Hall reverb shimmer carrier (soft sine + airy 2.76f overtone) */
            v->fm_phase += (uint32_t)(f * 2.76f * inv_sr * 4294967296.0f);
            s = 0.72f * s1 + 0.14f * fast_sin_u32(v->fm_phase);
            break;
        }
        default:
            s = s1;
            break;
    }

    /* Optional post-oscillator TPT SVF insert when VOICE-FILTER! is chained onto a non-filter mode */
    if (v->filt_type != 0u
        && v->mode != BSF_MODE_LPF
        && v->mode != BSF_MODE_HPF
        && v->mode != BSF_MODE_BPF) {
        s = svf_process(v, s, v->filt_type);
    }

    /* Smooth anti-click envelope */
    float target = v->gate ? v->amp : 0.0f;
    float coeff = v->gate ? 0.012f : 0.004f;
    v->env += coeff * (target - v->env);
    if (!v->gate && v->env < 0.0004f) {
        v->env = 0.0f;
        v->active = false;
    }
    return s * v->env;
}

static uint64_t bsf_now_us(void) {
#if BTRON_HOSTED
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ull + (uint64_t)(ts.tv_nsec / 1000L);
#else
    return 0;
#endif
}

/* ── Main Real-Time Block Renderer (32-Sample Quanta) ────────────── */
void bsf_render_frames(int16_t *out_pcm, size_t frames) {
    if (!out_pcm || frames == 0) return;
    if (!s_telem.playing || s_telem.muted) {
        memset(out_pcm, 0, frames * 2 * sizeof(int16_t));
        s_telem.peak_l *= 0.85f;
        s_telem.peak_r *= 0.85f;
        s_telem.rms_l  *= 0.85f;
        s_telem.rms_r  *= 0.85f;
        s_telem.limiter_hit = false;
        memset(s_telem.voice_echo_active, 0, sizeof(s_telem.voice_echo_active));
        return;
    }

    float inv_sr = 1.0f / (float)s_rate;
    fix16_t speed = (s_telem.track_idx >= 0 && s_telem.track_idx < s_track_count)
                    ? s_tracks[s_telem.track_idx].speed : fix16_from_int(2);
    /* dx per 32-sample quantum */
    fix16_t dx_q = fix16_mul(speed, fix16_from_float((float)BSF_QUANTUM * inv_sr));

    float pk_l = 0.0f, pk_r = 0.0f;
    float sq_l = 0.0f, sq_r = 0.0f;
    float vecho_pk[BSF_ECHO_VOICES] = { 0.0f, 0.0f, 0.0f, 0.0f };
    bool lim_hit = false;

    size_t done = 0;
    while (done < frames) {
        size_t q = frames - done;
        if (q > BSF_QUANTUM) q = BSF_QUANTUM;

        uint64_t t0 = bsf_now_us();

        /* 1. Evaluate BSF track word at current (x, part) */
        audio_nexus_vm_lock();
        s_y_out_cursor = 0;
        s_preview_mode = false;
        (void)bsf_vm_run_track_eval(s_telem.x_pos, s_telem.part_idx);
        audio_nexus_vm_unlock();

        /* Advance x cursor */
        s_telem.x_pos += dx_q;
        if (s_telem.x_pos >= fix16_from_int(8)) {
            s_telem.x_pos = fix16_from_int(-8);
            if (s_telem.auto_advance && s_telem.part_count > 1) {
                s_telem.part_idx = (s_telem.part_idx + 1) % s_telem.part_count;
            }
        }

        /* 2. Render q stereo samples (equal-RMS voicing + smoothed active-voice norm + gated slow-RMS leveler) */
        int cur_active = 0;
        for (int v = 0; v < BSF_MAX_VOICES; v++) {
            if (s_voices[v].gate || s_voices[v].env > 0.02f) cur_active++;
        }
        if (cur_active < 1) cur_active = 1;
        s_active_smooth += 0.08f * ((float)cur_active - s_active_smooth);
        float voice_norm = 1.0f / sqrtf(s_active_smooth > 1.0f ? s_active_smooth : 1.0f);
        float tr_gain = (s_telem.track_idx >= 0 && s_telem.track_idx < s_track_count)
                        ? s_tracks[s_telem.track_idx].gain : 1.0f;
        const float lp_alpha = 0.58f; /* ~7.2 kHz analog warmth LP @ 44.1 kHz */
        float q_pre_sq = 0.0f;

        for (size_t i = 0; i < q; i++) {
            float dry_l = 0.0f, dry_r = 0.0f;
            float echo_sum_l = 0.0f, echo_sum_r = 0.0f;
            for (int v = 0; v < BSF_MAX_VOICES; v++) {
                float vl = 0.0f, vr = 0.0f;
                if (s_voices[v].active || s_voices[v].gate) {
                    float s = synth_voice_sample(&s_voices[v], inv_sr) * voice_norm;
                    float pl = 0.5f * (1.0f - s_voices[v].pan);
                    float pr = 0.5f * (1.0f + s_voices[v].pan);
                    vl = s * pl;
                    vr = s * pr;
                    dry_l += vl;
                    dry_r += vr;
                }
                /* Per-voice tape-damped stereo / ping-pong echo (1:1 with synth-engine.js L2882-2903) */
                if (v < BSF_ECHO_VOICES && s_vecho_wet[v] > 0.005f) {
                    uint32_t wi = s_vecho_idx[v];
                    uint32_t rl_idx = (wi + BSF_ECHO_MAX - s_vecho_del_l[v]) % BSF_ECHO_MAX;
                    uint32_t rr_idx = (wi + BSF_ECHO_MAX - s_vecho_del_r[v]) % BSF_ECHO_MAX;
                    float rd_l = s_vecho_l[v][rl_idx];
                    float rd_r = s_vecho_r[v][rr_idx];
                    float dmp = s_vecho_damp[v];
                    s_vecho_lp_l[v] += (rd_l - s_vecho_lp_l[v]) * dmp;
                    s_vecho_lp_r[v] += (rd_r - s_vecho_lp_r[v]) * dmp;
                    if (s_vecho_pp[v]) {
                        s_vecho_l[v][wi] = vl + s_vecho_lp_r[v] * s_vecho_fb[v];
                        s_vecho_r[v][wi] = vr + s_vecho_lp_l[v] * s_vecho_fb[v];
                    } else {
                        s_vecho_l[v][wi] = vl + s_vecho_lp_l[v] * s_vecho_fb[v];
                        s_vecho_r[v][wi] = vr + s_vecho_lp_r[v] * s_vecho_fb[v];
                    }
                    s_vecho_idx[v] = (wi + 1u) % BSF_ECHO_MAX;
                    float el_out = s_vecho_lp_l[v] * s_vecho_wet[v];
                    float er_out = s_vecho_lp_r[v] * s_vecho_wet[v];
                    echo_sum_l += el_out;
                    echo_sum_r += er_out;
                    float ep = fabsf(el_out) + fabsf(er_out);
                    if (ep > vecho_pk[v]) vecho_pk[v] = ep;
                }
            }

            /* 1-pole analog warmth filter on dry + echo bus */
            float bus_l = dry_l + echo_sum_l;
            float bus_r = dry_r + echo_sum_r;
            s_warm_lp_l += (bus_l - s_warm_lp_l) * lp_alpha;
            s_warm_lp_r += (bus_r - s_warm_lp_r) * lp_alpha;
            float mix_l = s_warm_lp_l;
            float mix_r = s_warm_lp_r;

            /* 4-Comb Schroeder Hall Reverb fed by dry + echo (g = 0.78, damp = 0.28, synth-engine.js L2926-2941) */
            if (s_reverb_mix > 0.005f) {
                float mono = 0.5f * (mix_l + mix_r);
                float rl = 0.0f, rr = 0.0f;
                for (int c = 0; c < 4; c++) {
                    uint32_t ci = s_comb_idx[c];
                    float del = s_comb_buf[c][ci];
                    s_comb_lp[c] += (del - s_comb_lp[c]) * 0.28f;
                    s_comb_buf[c][ci] = mono + 0.78f * s_comb_lp[c];
                    s_comb_idx[c] = (ci + 1u) % k_comb_del[c];
                    if (c & 1) rr += del; else rl += del;
                }
                mix_l += rl * 0.5f * s_reverb_mix;
                mix_r += rr * 0.5f * s_reverb_mix;
            }

            q_pre_sq += 0.5f * (mix_l * mix_l + mix_r * mix_r);

            /* Master auto-leveled gain + optional @GAIN trim + soft-limiter bus (0.42 ceiling) */
            float pre_l = mix_l * 1.15f * s_agc_gain * tr_gain;
            float pre_r = mix_r * 1.15f * s_agc_gain * tr_gain;
            if (fabsf(pre_l) > 0.85f || fabsf(pre_r) > 0.85f) lim_hit = true;
            float out_l = tanhf(pre_l) * 0.42f;
            float out_r = tanhf(pre_r) * 0.42f;

            float al = fabsf(out_l), ar = fabsf(out_r);
            if (al > pk_l) pk_l = al;
            if (ar > pk_r) pk_r = ar;
            sq_l += out_l * out_l;
            sq_r += out_r * out_r;

            size_t idx = (done + i) * 2;
            out_pcm[idx]     = (int16_t)(out_l * 30000.0f);
            out_pcm[idx + 1] = (int16_t)(out_r * 30000.0f);
        }

        /* Gated slow-RMS broadcast auto-leveler (exact exponential time constants) */
        {
            float q_rms = sqrtf(q_pre_sq / (float)q);
            if (q_rms > BSF_AGC_GATE_RMS) {
                float dt_q = (float)q * inv_sr;
                float tau = (q_rms > s_agc_rms) ? BSF_AGC_TAU_ATK_S : BSF_AGC_TAU_REL_S;
                float a_rms = 1.0f - expf(-dt_q / tau);
                s_agc_rms += a_rms * (q_rms - s_agc_rms);

                float denom = (s_agc_rms > BSF_AGC_RMS_FLOOR) ? s_agc_rms : BSF_AGC_RMS_FLOOR;
                float desired = BSF_AGC_TARGET_RMS / denom;
                if (desired < BSF_AGC_GAIN_MIN) desired = BSF_AGC_GAIN_MIN;
                if (desired > BSF_AGC_GAIN_MAX) desired = BSF_AGC_GAIN_MAX;

                float a_gain = 1.0f - expf(-dt_q / BSF_AGC_TAU_GAIN_S);
                s_agc_gain += a_gain * (desired - s_agc_gain);
            }
        }

        uint64_t dt = bsf_now_us() - t0;
        if (dt < 50000u) s_telem.wcet_us = (uint32_t)dt;
        s_telem.sample_counter += q;
        done += q;
    }

    float inv_f = 1.0f / (float)frames;
    s_telem.peak_l = pk_l;
    s_telem.peak_r = pk_r;
    s_telem.rms_l  = sqrtf(sq_l * inv_f);
    s_telem.rms_r  = sqrtf(sq_r * inv_f);
    s_telem.limiter_hit = lim_hit;
    for (int e = 0; e < BSF_ECHO_VOICES; e++) {
        s_telem.voice_echo_active[e] = (s_vecho_wet[e] > 0.005f && vecho_pk[e] > 0.003f);
    }
    s_telem.balance = (pk_l + pk_r > 0.001f) ? ((pk_r - pk_l) / (pk_l + pk_r)) : 0.0f;
}

int bsf_audio_pump(void) {
    if (!s_telem.playing) return 0;
    if (!virtio_sound_is_ready()) {
        if (virtio_sound_open(s_rate, 2) == 0) s_virtio_open = true;
        else return 0;
    }
    /* Tight low-latency B-Audio watermark: ~23.2 ms (4096 bytes) in 5.8 ms (256-frame) chunks */
    uint32_t queued = virtio_sound_get_queued_bytes();
    int pumped = 0;
    for (int iter = 0; iter < 4 && queued < BSF_TARGET_QUEUE_BYTES; iter++) {
        bsf_render_frames(s_pump_pcm, BSF_PUMP_FRAMES);
        (void)virtio_sound_write(s_pump_pcm, BSF_PUMP_FRAMES);
        queued += BSF_PUMP_FRAMES * 4u;
        pumped += (int)BSF_PUMP_FRAMES;
    }
    return pumped;
}

/* ── Accessors ───────────────────────────────────────────────────── */
const BsfTelemetry *bsf_get_telemetry(void)  { return &s_telem; }
int                 bsf_get_track_count(void) { return s_track_count; }
const BsfTrackInfo *bsf_get_track_info(int idx) {
    return (idx >= 0 && idx < s_track_count) ? &s_tracks[idx] : NULL;
}
int                 bsf_get_prim_count(void) { return BSF_MAX_PRIMS; }
const BsfLibItem   *bsf_get_prim_info(int idx) {
    return (idx >= 0 && idx < BSF_MAX_PRIMS) ? &k_prims[idx] : NULL;
}
int                 bsf_get_shim_count(void) { return BSF_MAX_SHIMS; }
const BsfLibItem   *bsf_get_shim_info(int idx) {
    return (idx >= 0 && idx < BSF_MAX_SHIMS) ? &k_shims[idx] : NULL;
}
