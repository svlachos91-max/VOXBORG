/* SPDX-License-Identifier: MIT
 * CHOIR-1 4-voice procedural vocal formant synthesizer + chorus + stereo FDN reverb.
 * Strictly float-only using fm1-base fastmath.h (zero double, zero libm). */
#include "choir_dsp.h"
#include "fastmath.h"

/* 4-formant definition: frequency (Hz), bandwidth (Hz), linear peak gain. */
typedef struct {
    float f[4];
    float bw[4];
    float g[4];
} vowel_def_t;

/* 6 vowel rows per SATB voice type:
 *   0 = MM (closed nasal hum)
 *   1 = OO (/u/)
 *   2 = OH (/o/)
 *   3 = AH (/a/)
 *   4 = EH (/e/)
 *   5 = EE (/i/)
 * Tuned from classic Sundberg / Peterson-Barney choral formant measurements,
 * voiced warmly with balanced singer's formants (F3/F4) so 4-part chords blend cleanly. */
static const vowel_def_t VOWEL_TBL[CDSP_VOICES][6] = {
    /* 0: Bass */
    {
        {{240.0f,  920.0f, 2150.0f, 3050.0f}, { 65.0f, 140.0f, 220.0f, 280.0f}, {1.10f, 0.18f, 0.08f, 0.04f}}, /* MM */
        {{310.0f,  600.0f, 2250.0f, 2950.0f}, { 54.0f,  78.0f, 135.0f, 190.0f}, {1.05f, 0.48f, 0.22f, 0.12f}}, /* OO */
        {{400.0f,  760.0f, 2380.0f, 2950.0f}, { 60.0f,  86.0f, 135.0f, 185.0f}, {1.05f, 0.68f, 0.35f, 0.20f}}, /* OH */
        {{600.0f, 1040.0f, 2250.0f, 2850.0f}, { 78.0f,  96.0f, 140.0f, 190.0f}, {1.12f, 0.96f, 0.56f, 0.34f}}, /* AH */
        {{430.0f, 1650.0f, 2400.0f, 3050.0f}, { 62.0f, 108.0f, 150.0f, 200.0f}, {0.98f, 1.15f, 0.68f, 0.38f}}, /* EH */
        {{260.0f, 1850.0f, 2550.0f, 3150.0f}, { 52.0f, 108.0f, 155.0f, 205.0f}, {0.96f, 1.12f, 0.78f, 0.44f}}, /* EE */
    },
    /* 1: Tenor */
    {
        {{260.0f, 1020.0f, 2300.0f, 3200.0f}, { 68.0f, 145.0f, 225.0f, 285.0f}, {1.10f, 0.19f, 0.09f, 0.04f}}, /* MM */
        {{340.0f,  660.0f, 2350.0f, 3150.0f}, { 56.0f,  82.0f, 140.0f, 195.0f}, {1.05f, 0.50f, 0.24f, 0.13f}}, /* OO */
        {{430.0f,  830.0f, 2480.0f, 3150.0f}, { 62.0f,  90.0f, 140.0f, 190.0f}, {1.05f, 0.72f, 0.38f, 0.22f}}, /* OH */
        {{650.0f, 1110.0f, 2520.0f, 3080.0f}, { 80.0f, 100.0f, 145.0f, 195.0f}, {1.12f, 0.98f, 0.60f, 0.36f}}, /* AH */
        {{460.0f, 1780.0f, 2550.0f, 3250.0f}, { 66.0f, 112.0f, 155.0f, 205.0f}, {0.98f, 1.18f, 0.70f, 0.40f}}, /* EH */
        {{285.0f, 2050.0f, 2750.0f, 3350.0f}, { 54.0f, 112.0f, 160.0f, 210.0f}, {0.96f, 1.15f, 0.80f, 0.46f}}, /* EE */
    },
    /* 2: Alto */
    {
        {{275.0f, 1120.0f, 2450.0f, 3450.0f}, { 72.0f, 155.0f, 235.0f, 295.0f}, {1.10f, 0.20f, 0.09f, 0.04f}}, /* MM */
        {{355.0f,  720.0f, 2480.0f, 3420.0f}, { 58.0f,  86.0f, 148.0f, 210.0f}, {1.05f, 0.50f, 0.24f, 0.13f}}, /* OO */
        {{465.0f,  890.0f, 2600.0f, 3400.0f}, { 66.0f,  94.0f, 148.0f, 205.0f}, {1.05f, 0.72f, 0.36f, 0.21f}}, /* OH */
        {{720.0f, 1190.0f, 2680.0f, 3380.0f}, { 84.0f, 108.0f, 150.0f, 208.0f}, {1.12f, 0.96f, 0.58f, 0.34f}}, /* AH */
        {{520.0f, 1920.0f, 2720.0f, 3520.0f}, { 70.0f, 118.0f, 162.0f, 215.0f}, {0.96f, 1.16f, 0.68f, 0.38f}}, /* EH */
        {{310.0f, 2250.0f, 2920.0f, 3620.0f}, { 56.0f, 118.0f, 165.0f, 220.0f}, {0.95f, 1.12f, 0.78f, 0.44f}}, /* EE */
    },
    /* 3: Soprano (Lead) */
    {
        {{295.0f, 1220.0f, 2600.0f, 3700.0f}, { 75.0f, 160.0f, 240.0f, 310.0f}, {1.10f, 0.22f, 0.10f, 0.05f}}, /* MM */
        {{370.0f,  790.0f, 2650.0f, 3680.0f}, { 60.0f,  90.0f, 152.0f, 220.0f}, {1.05f, 0.52f, 0.26f, 0.14f}}, /* OO */
        {{490.0f,  960.0f, 2780.0f, 3680.0f}, { 68.0f,  98.0f, 152.0f, 215.0f}, {1.05f, 0.74f, 0.40f, 0.24f}}, /* OH */
        {{780.0f, 1260.0f, 2850.0f, 3680.0f}, { 88.0f, 112.0f, 156.0f, 218.0f}, {1.14f, 1.00f, 0.62f, 0.38f}}, /* AH */
        {{560.0f, 2080.0f, 2920.0f, 3820.0f}, { 74.0f, 122.0f, 170.0f, 225.0f}, {0.98f, 1.18f, 0.72f, 0.42f}}, /* EH */
        {{325.0f, 2480.0f, 3150.0f, 3920.0f}, { 58.0f, 124.0f, 175.0f, 230.0f}, {0.96f, 1.15f, 0.82f, 0.46f}}, /* EE */
    }
};

/* Per-voice subtle constants matching screen layout (Alto left, Bass mid-left, Tenor mid-right, Soprano front center). */
static const float VOICE_PAN[CDSP_VOICES]      = {-0.38f,  0.42f, -0.68f,  0.04f};
static const float VOICE_MIX_GAIN[CDSP_VOICES] = { 0.88f,  0.80f,  0.82f,  1.06f};
static const float VOICE_VIB_MUL[CDSP_VOICES]  = { 0.89f,  0.96f,  1.04f,  1.08f};
static const float VOICE_LAG_FRAC[CDSP_VOICES] = { 1.00f,  0.76f,  0.46f,  0.00f};
static const float VOICE_DET_SIGN[CDSP_VOICES] = { 1.00f, -0.88f,  0.79f, -1.00f};
static const float VOICE_MIDI_LO[CDSP_VOICES]  = {36.0f, 45.0f, 52.0f, 56.0f};
static const float VOICE_MIDI_HI[CDSP_VOICES]  = {62.0f, 70.0f, 76.0f, 84.0f};

static inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }

static inline uint32_t rng_next(uint32_t *s)
{
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

/* Uniform float in [-1, 1]. */
static inline float rng_bipolar(uint32_t *s)
{
    int32_t v = (int32_t)(rng_next(s) >> 8) - 8388608;
    return (float)v * (1.0f / 8388608.0f);
}

/* PolyBLEP residual for anti-aliasing step discontinuities at t ~ 0 / 1. */
static inline float poly_blep(float t, float dt)
{
    if (dt <= 0.0f)
        return 0.0f;
    if (t < dt) {
        float x = t / dt;
        return x + x - x * x - 1.0f;
    }
    if (t > 1.0f - dt) {
        float x = (t - 1.0f) / dt;
        return x * x + x + x + 1.0f;
    }
    return 0.0f;
}

/* Differentiated Rosenberg/LF-inspired glottal flow excitation (warm natural -12 dB/oct
 * spectral slope with bright controllable vocal-fold closure energy, DC-balanced). */
static inline float glottal_sample(float ph, float dt, float effort, float *open_out)
{
    /* Open quotient shrinks slightly as singer pushes louder/wider (0.64 -> 0.46). */
    float oq = 0.64f - 0.18f * effort;
    float tp = oq * 0.72f; /* peak glottal flow time */
    float g_flow, g_imp;

    if (ph < tp) {
        float u = ph / tp;
        /* Smooth rise: 0.5 * (1 - cos(pi * u)) approximated cheaply with cubic Hermite. */
        g_flow = u * u * (3.0f - 2.0f * u);
    } else if (ph < oq) {
        float u = (ph - tp) / (oq - tp);
        /* Brisk closing curve for vocal-fold snap (1 - u^2). */
        float c = 1.0f - u * u;
        g_flow = c * c;
    } else {
        g_flow = 0.0f;
    }
    *open_out = g_flow;

    /* Shift phase to place PolyBLEP saw edge right at glottal closure (ph == oq)
     * so upper formant harmonics stay rich & alias-free at any pitch. */
    float ps = ph - oq;
    if (ps < 0.0f)
        ps += 1.0f;
    g_imp = (2.0f * ps - 1.0f) - poly_blep(ps, dt);

    /* Blend smooth warm glottal body with brightness-weighted closure harmonics. */
    float body = g_flow * 2.0f - oq * 0.90f;
    float edge_w = 0.30f + 0.52f * effort;
    return body * (0.76f - 0.18f * effort) - g_imp * edge_w;
}

/* Cytomic/TPT 2-pole SVF bandpass step (gain pre-multiplied by k for exact peak control). */
static inline float svf_bp_step(cdsp_svf_t *f, float x)
{
    float v3 = x - f->ic2eq;
    float v1 = f->a1 * f->ic1eq + f->a2 * v3;
    float v2 = f->ic2eq + f->a2 * f->ic1eq + f->a3 * v3;
    f->ic1eq = 2.0f * v1 - f->ic1eq;
    f->ic2eq = 2.0f * v2 - f->ic2eq;
    return v1 * f->gain;
}

/* Compute target SVF coefficients and ramp slopes over CDSP_CTRL_DIV samples. */
static void svf_set_target(cdsp_svf_t *f, float fc, float bw, float peak_gain, int snap)
{
    float g, k, a1, a2, a3, gn;
    fc = fm_clampf(fc, 90.0f, 7800.0f);
    bw = fm_clampf(bw, 28.0f, 1800.0f);
    k = fm_clampf(bw / fc, 0.035f, 1.8f);
    g = fm_tanf(FM_PI * fc * (1.0f / CDSP_SR));
    a1 = 1.0f / (1.0f + g * (g + k));
    a2 = g * a1;
    a3 = g * a2;
    gn = k * peak_gain;

    if (snap) {
        f->a1 = a1; f->a2 = a2; f->a3 = a3; f->gain = gn;
        f->da1 = f->da2 = f->da3 = f->dgain = 0.0f;
    } else {
        const float inv = 1.0f / (float)CDSP_CTRL_DIV;
        f->da1 = (a1 - f->a1) * inv;
        f->da2 = (a2 - f->a2) * inv;
        f->da3 = (a3 - f->a3) * inv;
        f->dgain = (gn - f->gain) * inv;
    }
}

static inline float ms_to_coeff_ctrl(float ms)
{
    float sec = fm_maxf(ms * 0.001f, 0.002f);
    return 1.0f - fm_expf(-(float)CDSP_CTRL_DIV / (sec * CDSP_SR));
}

static inline float ms_to_coeff_samp(float ms)
{
    float sec = fm_maxf(ms * 0.001f, 0.002f);
    return 1.0f - fm_expf(-1.0f / (sec * CDSP_SR));
}

/* Linear-interpolated circular delay read (frac_delay >= 1, < len - 2). */
static inline float delay_read_lin(const float *buf, uint32_t len, uint32_t wr, float delay)
{
    uint32_t d0 = (uint32_t)delay;
    float frac = delay - (float)d0;
    uint32_t i0 = wr >= d0 ? wr - d0 : wr + len - d0;
    uint32_t i1 = i0 == 0u ? len - 1u : i0 - 1u;
    return buf[i0] + (buf[i1] - buf[i0]) * frac;
}

static void zero_floats(float *p, uint32_t n)
{
    uint32_t i;
    for (i = 0u; i < n; i++)
        p[i] = 0.0f;
}

void cdsp_default_params(cdsp_params_t *p)
{
    p->vowel = 0.45f;        /* warm OH-AH blend */
    p->stretch = 0.72f;      /* rich open singing */
    p->glide_ms = 68.0f;
    p->breath = 0.22f;
    p->head_size = 1.00f;
    p->attack_ms = 75.0f;
    p->release_ms = 340.0f;
    p->choir_lag_ms = 48.0f;
    p->vib_depth = 0.34f;
    p->vib_rate_hz = 5.2f;
    p->humanize = 0.42f;
    p->vib_delay_s = 0.35f;
    p->rev_mix = 0.46f;
    p->rev_size = 0.74f;
    p->rev_damp = 0.56f;
    p->width = 0.55f;
    p->pitch_bend = 0.0f;
    p->kind[0] = p->kind[1] = CDSP_MAN;
    p->kind[2] = p->kind[3] = CDSP_WOMAN;
    p->size = 1u;
    p->voc_src = VOC_SRC_MIC;
    p->voc_shift = 0;
    p->voc_mix = 0.0f;
    p->voc_drive = 1.0f;
    p->voc_rate = 3.0f;
    p->voc_eq[0] = p->voc_eq[1] = p->voc_eq[2] = p->voc_eq[3] = 0;
}

void cdsp_panic(cdsp_t *d)
{
    uint32_t i, k;
    for (i = 0u; i < CDSP_VOICES; i++) {
        cdsp_voice_t *v = &d->v[i];
        v->req_gate = 0u;
        v->lag_gate = 0u;
        v->lag_pending = 0u;
        v->env = 0.0f;
        v->gate_smooth = 0.0f;
        v->tilt_lp = 0.0f;
        v->chest_lp = 0.0f;
        v->noise_hp = 0.0f;
        v->noise_lp = 0.0f;
        v->noise_prev = 0.0f;
        for (k = 0u; k < 4u; k++) {
            v->fm[k].ic1eq = 0.0f;
            v->fm[k].ic2eq = 0.0f;
        }
        d->telem[i].env = 0.0f;
        d->telem[i].gated = 0u;
    }
    if (d->pool) {
        zero_floats(d->pool->ap1_l, CDSP_AP1_LEN);
        zero_floats(d->pool->ap1_r, CDSP_AP1_LEN);
        zero_floats(d->pool->ap2_l, CDSP_AP2_LEN);
        zero_floats(d->pool->ap2_r, CDSP_AP2_LEN);
        zero_floats(d->pool->fdn0, CDSP_FDN0_LEN);
        zero_floats(d->pool->fdn1, CDSP_FDN1_LEN);
        zero_floats(d->pool->fdn2, CDSP_FDN2_LEN);
        zero_floats(d->pool->fdn3, CDSP_FDN3_LEN);
        zero_floats(d->pool->chor_l, CDSP_CHOR_LEN);
        zero_floats(d->pool->chor_r, CDSP_CHOR_LEN);
    }
    for (i = 0u; i < 4u; i++)
        d->fdn_lp[i] = 0.0f;
    d->dc_x_l = d->dc_y_l = d->dc_x_r = d->dc_y_r = 0.0f;
}

void cdsp_init(cdsp_t *d, cdsp_pool_t *pool, uint32_t seed)
{
    uint32_t i, k;
    static const float INIT_MIDI[CDSP_VOICES] = {48.0f, 55.0f, 60.0f, 64.0f};

    d->pool = pool;
    d->rng = seed ? seed : 0xC401A771u;
    d->ctrl_rem = 0u;
    d->gain_now = 0.0f;
    d->ap1_i = d->ap2_i = 0u;
    d->chor_i = 0u;
    d->rev_lfo = 0.0f;
    d->chor_lfo = 0.0f;
    for (i = 0u; i < 4u; i++) {
        d->fdn_i[i] = 0u;
        d->fdn_lp[i] = 0.0f;
    }

    cdsp_default_params(&d->p);
    d->s_vowel = d->p.vowel;
    d->s_stretch = d->p.stretch;
    d->s_breath = d->p.breath;
    d->s_head = d->p.head_size;
    d->s_rev_mix = d->p.rev_mix;
    d->s_width = d->p.width;
    d->s_bend = d->p.pitch_bend;

    for (i = 0u; i < CDSP_VOICES; i++) {
        cdsp_voice_t *v = &d->v[i];
        v->req_note = (int8_t)INIT_MIDI[i];
        v->req_gate = 0u;
        v->req_enabled = 1u;
        v->req_vel = 0.8f;
        v->req_vowel_mod = 0.0f;
        v->req_stretch_mod = 0.0f;
        v->req_vib_mod = 0.0f;
        v->req_pitch_mod = 0.0f;
        v->lag_note = v->req_note;
        v->lag_gate = 0u;
        v->lag_vel = 0.8f;
        v->lag_ticks = 0u;
        v->lag_pending = 0u;
        v->cur_midi = INIT_MIDI[i];
        v->tgt_midi = INIT_MIDI[i];
        v->cur_vel = 0.8f;
        v->env = 0.0f;
        v->gate_smooth = 0.0f;
        v->phase1 = (float)i * 0.23f;
        v->phase2 = (float)i * 0.37f + 0.19f;
        for (k = 0u; k < CDSP_XTRA; k++) {
            float ph = (float)(k + 1u) * 0.381966f + (float)i * 0.11f;
            v->xph[k] = ph - (float)(int)ph;
        }
        v->tilt_lp = 0.0f;
        v->chest_lp = 0.0f;
        v->noise_hp = 0.0f;
        v->noise_lp = 0.0f;
        v->noise_prev = 0.0f;
        v->vib_phase = (float)i * 0.27f;
        v->vib_ramp = 0.0f;
        v->drift_cur = 0.0f;
        v->drift_tgt = 0.0f;
        v->shimmer_cur = 1.0f;
        v->shimmer_tgt = 1.0f;
        v->drift_timer = (uint16_t)(40u + i * 37u);
        v->initialized = 0u;
        for (k = 0u; k < 4u; k++) {
            v->fm[k].ic1eq = 0.0f;
            v->fm[k].ic2eq = 0.0f;
            svf_set_target(&v->fm[k], VOWEL_TBL[i][3].f[k], VOWEL_TBL[i][3].bw[k], VOWEL_TBL[i][3].g[k], 1);
        }
        d->telem[i].env = 0.0f;
        d->telem[i].pitch_norm = 0.4f;
        d->telem[i].vowel_eff = d->p.vowel;
        d->telem[i].stretch_eff = 0.0f;
        d->telem[i].vib_sig = 0.0f;
        d->telem[i].gated = 0u;
        d->telem[i].enabled = 1u;
    }

    voc_init(&d->voc);
    d->s_voc = 0.0f;
    d->mod = 0;
    cdsp_panic(d);
}

void cdsp_set_modulator(cdsp_t *d, const float *mono) { d->mod = mono; }

void cdsp_set_params(cdsp_t *d, const cdsp_params_t *p)
{
    d->p.vowel = fm_clampf(p->vowel, 0.0f, 1.0f);
    d->p.stretch = fm_clampf(p->stretch, 0.0f, 1.0f);
    d->p.glide_ms = fm_clampf(p->glide_ms, 0.0f, 600.0f);
    d->p.breath = fm_clampf(p->breath, 0.0f, 1.0f);
    d->p.head_size = fm_clampf(p->head_size, 0.72f, 1.38f);
    d->p.attack_ms = fm_clampf(p->attack_ms, 8.0f, 800.0f);
    d->p.release_ms = fm_clampf(p->release_ms, 30.0f, 2200.0f);
    d->p.choir_lag_ms = fm_clampf(p->choir_lag_ms, 0.0f, 120.0f);
    d->p.vib_depth = fm_clampf(p->vib_depth, 0.0f, 1.0f);
    d->p.vib_rate_hz = fm_clampf(p->vib_rate_hz, 2.0f, 8.5f);
    d->p.humanize = fm_clampf(p->humanize, 0.0f, 1.0f);
    d->p.vib_delay_s = fm_clampf(p->vib_delay_s, 0.0f, 1.5f);
    d->p.rev_mix = fm_clampf(p->rev_mix, 0.0f, 1.0f);
    d->p.rev_size = fm_clampf(p->rev_size, 0.0f, 1.0f);
    d->p.rev_damp = fm_clampf(p->rev_damp, 0.0f, 1.0f);
    d->p.width = fm_clampf(p->width, 0.0f, 1.0f);
    {
        uint32_t i;
        for (i = 0u; i < CDSP_VOICES; i++)
            d->p.kind[i] = p->kind[i] < CDSP_NKINDS ? p->kind[i] : 0u;
    }
    d->p.size = p->size < 1u ? 1u : p->size > CDSP_MAX_SIZE ? CDSP_MAX_SIZE : p->size;
    d->p.voc_src = p->voc_src;
    d->p.voc_shift = p->voc_shift < -12 ? -12 : p->voc_shift > 12 ? 12 : p->voc_shift;
    d->p.voc_mix = fm_clampf(p->voc_mix, 0.0f, 1.0f);
    d->p.voc_drive = fm_clampf(p->voc_drive, 0.0f, 2.0f);
    d->p.voc_rate = fm_clampf(p->voc_rate, 0.5f, 16.0f);
    {
        uint32_t k;
        for (k = 0u; k < VOC_EQS; k++)
            d->p.voc_eq[k] = p->voc_eq[k] < -VOC_EQ_MAX ? -VOC_EQ_MAX : p->voc_eq[k] > VOC_EQ_MAX ? VOC_EQ_MAX : p->voc_eq[k];
    }
    d->p.pitch_bend = fm_clampf(p->pitch_bend, -2.0f, 2.0f);
}

void cdsp_set_voice(cdsp_t *d, uint32_t slot, int32_t midi_note, uint8_t gate,
                    uint8_t enabled, uint8_t vel, int use_lag)
{
    cdsp_voice_t *v;
    float vf;
    int changed;
    if (slot >= CDSP_VOICES)
        return;
    v = &d->v[slot];
    v->req_enabled = enabled ? 1u : 0u;
    if (!enabled)
        gate = 0u;
    vf = vel ? fm_clampf((float)vel * (1.0f / 127.0f), 0.05f, 1.0f) : 0.0f;

    if (midi_note < 0)
        midi_note = v->req_note;
    if (midi_note < 24) midi_note = 24;
    if (midi_note > 103) midi_note = 103;

    changed = (gate != v->lag_gate) || (gate && (int8_t)midi_note != v->lag_note);
    v->lag_note = (int8_t)midi_note;
    v->lag_gate = gate ? 1u : 0u;
    if (gate)
        v->lag_vel = vf;

    if (use_lag && slot < 3u && d->p.choir_lag_ms > 1.0f && changed) {
        float lms = d->p.choir_lag_ms * VOICE_LAG_FRAC[slot];
        /* Releases follow slightly faster than attacks so stops stay musical. */
        if (!gate)
            lms *= 0.55f;
        uint32_t ticks = (uint32_t)(lms * 0.001f * CDSP_SR / (float)CDSP_CTRL_DIV);
        if (ticks == 0u)
            ticks = 1u;
        v->lag_ticks = (uint16_t)ticks;
        v->lag_pending = 1u;
    } else {
        v->lag_pending = 0u;
        v->lag_ticks = 0u;
        if (gate && !v->req_gate && v->env < 0.015f) {
            /* Starting from silence: snap pitch to avoid swooping from an old unrelated chord. */
            v->cur_midi = (float)midi_note;
            v->vib_ramp = 0.0f;
            v->initialized = 1u;
        } else if (gate && fm_fabsf((float)midi_note - v->tgt_midi) >= 2.0f) {
            v->vib_ramp *= 0.35f; /* dip vibrato slightly on melodic leaps */
        }
        v->req_note = (int8_t)midi_note;
        v->req_gate = gate ? 1u : 0u;
        v->tgt_midi = (float)midi_note;
        if (gate)
            v->req_vel = vf;
    }
}

void cdsp_set_voice_expr(cdsp_t *d, uint32_t slot, float vowel_mod, float stretch_mod,
                         float vib_mod, float pitch_mod)
{
    cdsp_voice_t *v;
    if (slot >= CDSP_VOICES)
        return;
    v = &d->v[slot];
    v->req_vowel_mod = fm_clampf(vowel_mod, -1.0f, 1.0f);
    v->req_stretch_mod = fm_clampf(stretch_mod, -1.0f, 1.0f);
    v->req_vib_mod = fm_clampf(vib_mod, 0.0f, 1.0f);
    v->req_pitch_mod = fm_clampf(pitch_mod, -2.0f, 2.0f);
}

/* Interpolate 4 formants for a voice across MM (closed hum) and OO..OH..AH..EH..EE. */
static void update_voice_formants(cdsp_t *d, uint32_t idx, float f0,
                                  float vowel_eff, float stretch_eff, int snap)
{
    /* A man sings with the bass or tenor vowels, a woman with the alto or soprano ones; a child's vocal tract is
     * about a fifth shorter than a woman's. With 2 men below 2 women this is the original quartet. */
    static const float MAN_HEAD[CDSP_VOICES]   = {1.00f, 1.00f, 0.95f, 0.93f};
    static const float WOMAN_HEAD[CDSP_VOICES] = {1.05f, 1.08f, 1.00f, 1.00f};
    static const float KID_HEAD[CDSP_VOICES]   = {1.20f, 1.27f, 1.23f, 1.25f};
    uint32_t kind = d->p.kind[idx];
    const vowel_def_t *tbl = VOWEL_TBL[kind == CDSP_MAN ? (idx == 0u ? 0u : 1u) : kind == CDSP_WOMAN ? (idx == 3u ? 3u : 2u) : 3u];
    float pos = fm_clampf(vowel_eff, 0.0f, 1.0f) * 4.0f; /* 0..4 -> indices 1..5 */
    int i0 = (int)pos;
    float frac = pos - (float)i0;
    const vowel_def_t *va, *vb, *vm;
    float head = d->s_head * (kind == CDSP_MAN ? MAN_HEAD[idx] : kind == CDSP_WOMAN ? WOMAN_HEAD[idx] : KID_HEAD[idx]);
    /* Curve stretch so even moderate openness sounds articulate and high stretch belts brightly. */
    float open = fm_clampf(stretch_eff, 0.0f, 1.0f);
    float open_v = fm_sqrtf(open);
    uint32_t k;

    if (i0 >= 4) {
        i0 = 4;
        frac = 0.0f;
    }
    vm = &tbl[0];
    va = &tbl[1 + i0];
    vb = &tbl[1 + (i0 < 4 ? i0 + 1 : 4)];

    for (k = 0u; k < 4u; k++) {
        float fv = lerpf(va->f[k], vb->f[k], frac);
        float bwv = lerpf(va->bw[k], vb->bw[k], frac);
        float gv = lerpf(va->g[k], vb->g[k], frac);

        float fc = lerpf(vm->f[k], fv, open_v) * head;
        float bw = lerpf(vm->bw[k], bwv, open_v) * (0.85f + 0.15f * head);
        float gn = lerpf(vm->g[k], gv, open_v);

        /* Subtle jaw drop widens F1 upward as mouth stretches wide. */
        if (k == 0u) {
            fc *= (0.90f + 0.18f * open);
            /* Aggiustamento (real choral/opera vowel modification when pitch rises near F1). */
            if (f0 * 1.06f > fc && f0 < 1050.0f)
                fc = lerpf(fc, f0 * 1.06f, 0.65f);
        } else if (k >= 2u) {
            /* Singer's formant rings stronger when pushing volume / stretching wide. */
            gn *= (0.55f + 0.65f * open);
        }

        svf_set_target(&d->v[idx].fm[k], fc, bw, gn, snap);
    }
}

static void control_step(cdsp_t *d, cdsp_vctrl_t vc[CDSP_VOICES])
{
    uint32_t i;
    const float ctrl_dt = (float)CDSP_CTRL_DIV / CDSP_SR;
    float glide_c, atk_c, rel_c;

    /* Smooth global UI parameters (~18 ms time constant). */
    d->s_vowel += (d->p.vowel - d->s_vowel) * 0.055f;
    d->s_stretch += (d->p.stretch - d->s_stretch) * 0.055f;
    d->s_breath += (d->p.breath - d->s_breath) * 0.055f;
    d->s_head += (d->p.head_size - d->s_head) * 0.045f;
    d->s_rev_mix += (d->p.rev_mix - d->s_rev_mix) * 0.040f;
    d->s_width += (d->p.width - d->s_width) * 0.045f;
    d->s_bend += (d->p.pitch_bend - d->s_bend) * 0.18f;
    d->s_voc += (d->p.voc_mix - d->s_voc) * 0.05f;
    if (d->s_voc < 0.002f && d->p.voc_mix <= 0.0f) d->s_voc = 0.0f;
    voc_set_shift(&d->voc, d->p.voc_shift);
    voc_set_eq(&d->voc, d->p.voc_eq);

    glide_c = d->p.glide_ms <= 2.0f ? 1.0f : ms_to_coeff_ctrl(d->p.glide_ms);
    atk_c = ms_to_coeff_samp(d->p.attack_ms);
    rel_c = ms_to_coeff_samp(d->p.release_ms);

    for (i = 0u; i < CDSP_VOICES; i++) {
        cdsp_voice_t *v = &d->v[i];
        float v_glide = (i == 3u) ? glide_c : glide_c * 0.72f; /* backing voices glide slightly creamier */
        float vib_depth_eff, vib_sig, midi_eff, f0, det_cents, det_ratio;
        float vowel_eff, stretch_eff, effort, tilt_hz, pan, ang;
        const int kid = d->p.kind[i] == CDSP_KID;
        const float steady = 1.0f - 0.9f * d->s_voc;    /* a vocoder holds its pitch like a machine */

        /* Staggered Auto-Choir lag commit. */
        if (v->lag_pending) {
            if (v->lag_ticks > 1u) {
                v->lag_ticks--;
            } else {
                v->lag_pending = 0u;
                v->lag_ticks = 0u;
                if (v->lag_gate && !v->req_gate && v->env < 0.015f) {
                    v->cur_midi = (float)v->lag_note;
                    v->vib_ramp = 0.0f;
                    v->initialized = 1u;
                } else if (v->lag_gate && fm_fabsf((float)v->lag_note - v->tgt_midi) >= 2.0f) {
                    v->vib_ramp *= 0.40f;
                }
                v->req_note = v->lag_note;
                v->req_gate = v->lag_gate;
                v->tgt_midi = (float)v->lag_note;
                if (v->lag_gate)
                    v->req_vel = v->lag_vel;
            }
        }

        /* Pitch glide & velocity smoothing. */
        if (!v->initialized) {
            v->cur_midi = v->tgt_midi;
            v->initialized = 1u;
        } else {
            v->cur_midi += (v->tgt_midi - v->cur_midi) * v_glide;
        }
        v->cur_vel += (v->req_vel - v->cur_vel) * 0.08f;

        /* Slow organic human pitch drift & amplitude shimmer (~2.8 Hz random targets). */
        if (v->drift_timer == 0u) {
            v->drift_timer = (uint16_t)(340u + (rng_next(&d->rng) & 255u));
            v->drift_tgt = rng_bipolar(&d->rng) * (0.11f * d->p.humanize); /* up to +-11 cents */
            v->shimmer_tgt = 1.0f + rng_bipolar(&d->rng) * (0.045f * d->p.humanize);
        } else {
            v->drift_timer--;
        }
        v->drift_cur += (v->drift_tgt - v->drift_cur) * 0.012f;
        v->shimmer_cur += (v->shimmer_tgt - v->shimmer_cur) * 0.014f;

        /* Delayed-onset vibrato per singer. */
        if (v->req_gate) {
            float ramp_step = d->p.vib_delay_s <= 0.02f ? 1.0f : (ctrl_dt / d->p.vib_delay_s);
            v->vib_ramp = fm_minf(1.0f, v->vib_ramp + ramp_step);
        } else {
            v->vib_ramp = fm_maxf(0.0f, v->vib_ramp - ctrl_dt * 1.4f);
        }
        v->vib_phase += d->p.vib_rate_hz * VOICE_VIB_MUL[i] * ctrl_dt;
        if (v->vib_phase >= 1.0f)
            v->vib_phase -= 1.0f;

        vib_depth_eff = fm_clampf(d->p.vib_depth + v->req_vib_mod * 0.85f, 0.0f, 1.35f);
        vib_sig = fm_sin_turns(v->vib_phase) * v->vib_ramp * v->vib_ramp * vib_depth_eff * steady;
        if (kid) vib_sig *= 0.22f;      /* children sing straight */

        midi_eff = v->cur_midi + d->s_bend + v->req_pitch_mod + v->drift_cur * steady * (kid ? 1.7f : 1.0f) + vib_sig * 0.44f;
        f0 = 440.0f * fm_exp2f((midi_eff - 69.0f) * (1.0f / 12.0f));
        f0 = fm_clampf(f0, 32.0f, 2200.0f);

        /* Subtle double-tracking detune scaled by ensemble width (+-0..11 cents). */
        det_cents = (0.025f + 0.095f * d->s_width) * VOICE_DET_SIGN[i]
                    + v->drift_cur * -0.35f;
        det_ratio = fm_exp2f(det_cents * (1.0f / 12.0f));

        vc[i].inc1 = f0 * (1.0f / CDSP_SR);
        vc[i].inc2 = (f0 * det_ratio) * (1.0f / CDSP_SR);
        vc[i].det_mix = d->s_width * 0.42f;

        /* More singers behind the mouth: each a little out of tune, wandering at a pace of its own. */
        vc[i].nx = 2u * (d->p.size - 1u);
        vc[i].xnorm = 1.0f;
        if (vc[i].nx) {
            static const float X_CENTS[CDSP_XTRA] = {11.0f, -13.0f, 19.0f, -8.0f, 6.0f, -21.0f};
            uint32_t k;
            for (k = 0u; k < vc[i].nx; k++) {
                float w = fm_sin_turns(v->vib_phase + (float)k * 0.29f + 0.4f) * vib_sig * 9.0f
                        + X_CENTS[k] * (0.75f + 0.25f * fm_sin_turns(d->chor_lfo * (float)(k + 1u) + (float)i * 0.21f));
                vc[i].xinc[k] = f0 * (1.0f + w * 0.00057779f) * (1.0f / CDSP_SR);
            }
            vc[i].xnorm = 1.0f / fm_sqrtf(1.0f + 0.62f * (float)vc[i].nx);
        }

        /* Effective vowel & mouth stretch (pressure lifts stretch smoothly). */
        vowel_eff = fm_clampf(d->s_vowel + v->req_vowel_mod, 0.0f, 1.0f);
        stretch_eff = fm_clampf(d->s_stretch + v->req_stretch_mod, 0.0f, 1.0f);
        /* Note envelope subtly relaxes stretch into closed lips as voice fades to silence. */
        effort = fm_clampf(stretch_eff * (0.45f + 0.55f * v->cur_vel), 0.0f, 1.0f);

        update_voice_formants(d, i, f0, vowel_eff, stretch_eff, 0);

        /* Glottal spectral tilt lowpass: closed/soft -> 420 Hz warm, belted -> 3800 Hz vivid. */
        tilt_hz = 420.0f + effort * effort * 3380.0f;
        vc[i].tilt_c = 1.0f - fm_expf(-FM_TWO_PI * tilt_hz * (1.0f / CDSP_SR));
        vc[i].effort = effort;
        vc[i].breath_g = d->s_breath * (0.045f + 0.145f * (0.35f + 0.65f * stretch_eff)) * (kid ? 1.6f : 1.0f);
        vc[i].chest = kid ? 0.25f : 1.0f;
        vc[i].lvl = kid ? 1.75f : d->p.kind[i] == CDSP_MAN && i >= 2u ? 1.25f : 1.0f;     /* no kind drowns another */

        /* Backing voices have slightly gentler attack so chords bloom around the lead. */
        vc[i].env_tgt = v->req_gate ? (v->cur_vel * (0.72f + 0.36f * stretch_eff)) : 0.0f;
        vc[i].env_c = v->req_gate ? (i == 3u ? atk_c : atk_c * 0.72f) : rel_c;
        vc[i].shim = v->shimmer_cur * VOICE_MIX_GAIN[i];

        /* Equal-power-ish stereo pan scaled by width. */
        pan = VOICE_PAN[i] * (0.20f + 0.80f * d->s_width);
        ang = (pan + 1.0f) * (0.25f * FM_PI);
        vc[i].pan_l = fm_cosf(ang);
        vc[i].pan_r = fm_sinf(ang);

        /* Telemetry snapshot for mouth_gfx. */
        d->telem[i].env = fm_clampf(v->env * 1.15f, 0.0f, 1.0f);
        d->telem[i].pitch_norm = fm_clampf((v->cur_midi - VOICE_MIDI_LO[i])
                                           / (VOICE_MIDI_HI[i] - VOICE_MIDI_LO[i]),
                                           0.0f, 1.0f);
        d->telem[i].vowel_eff = vowel_eff;
        d->telem[i].stretch_eff = stretch_eff;
        if (d->s_voc > 0.01f)       /* the mouths speak with the vocoder */
            d->telem[i].stretch_eff = lerpf(stretch_eff, 0.04f + 0.96f * d->voc.level, d->s_voc);
        d->telem[i].kind = d->p.kind[i];
        d->telem[i].vib_sig = fm_clampf(vib_sig, -1.0f, 1.0f);
        d->telem[i].gated = v->req_gate;
        d->telem[i].enabled = v->req_enabled;
    }
}

void cdsp_render(cdsp_t *d, int32_t *lr, uint32_t n, uint32_t master_q12)
{
    cdsp_vctrl_t *vc = d->vc;
    uint32_t i = 0u, v_idx, k;
    cdsp_pool_t *pl = d->pool;
    float master_tgt = (float)master_q12 * (1.0f / 4096.0f) * 7600000.0f;

    /* Jot's per-line FDN feedback law for uniform RT60 across all 4 delay lengths.
     * rev_size 0..1 -> RT60 0.45 s (intimate room) .. 7.5 s (cathedral). */
    float rt60 = 0.45f * fm_exp2f(d->p.rev_size * 4.06f);
    float rev_scale = 0.64f + 0.34f * d->p.rev_size;
    float d_len0 = (float)(CDSP_FDN0_LEN - 16u) * rev_scale;
    float d_len1 = (float)(CDSP_FDN1_LEN - 16u) * rev_scale;
    float d_len2 = (float)(CDSP_FDN2_LEN - 16u) * rev_scale;
    float d_len3 = (float)(CDSP_FDN3_LEN - 16u) * rev_scale;
    float k_rt = -6.907755f / (rt60 * CDSP_SR);
    float hf0 = 0.5f * fm_minf(0.975f, fm_expf(k_rt * d_len0));
    float hf1 = 0.5f * fm_minf(0.975f, fm_expf(k_rt * d_len1));
    float hf2 = 0.5f * fm_minf(0.975f, fm_expf(k_rt * d_len2));
    float hf3 = 0.5f * fm_minf(0.975f, fm_expf(k_rt * d_len3));
    float rev_in = 1.12f - 0.32f * d->p.rev_size;
    /* 1-pole damping LP coeff inside FDN feedback (~12 kHz open .. 1.75 kHz warm stone). */
    float damp_hz = 12000.0f * fm_exp2f(-d->p.rev_damp * 2.78f);
    float damp_c = 1.0f - fm_expf(-FM_TWO_PI * damp_hz * (1.0f / CDSP_SR));
    float dry_g, wet_g, chor_wet;

    while (i < n) {
        uint32_t chunk;
        if (d->ctrl_rem == 0u) {
            control_step(d, vc);
            d->ctrl_rem = CDSP_CTRL_DIV;
        }
        chunk = n - i;
        if (chunk > d->ctrl_rem)
            chunk = d->ctrl_rem;

        dry_g = 1.0f - 0.35f * d->s_rev_mix;
        wet_g = d->s_rev_mix * 0.92f * (1.0f - 0.55f * d->s_voc);    /* words need a drier room */
        chor_wet = d->s_width * 0.28f;

        /* The singers first, a chunk at a time, then the vocoder over their raw tone, then the room. */
        const int voc_on = d->s_voc > 0.0f, sing = d->s_voc < 0.995f;
        float dry_l[CDSP_CTRL_DIV], dry_r[CDSP_CTRL_DIV], car[CDSP_CTRL_DIV], vout[CDSP_CTRL_DIV];
        for (uint32_t s = 0u; s < chunk; s++) {
            float mix_l = 0.0f, mix_r = 0.0f, raw = 0.0f;

            for (v_idx = 0u; v_idx < CDSP_VOICES; v_idx++) {
                cdsp_voice_t *v = &d->v[v_idx];
                const cdsp_vctrl_t *c = &vc[v_idx];

                v->env += (c->env_tgt - v->env) * c->env_c;
                if (v->env < 1e-5f && c->env_tgt == 0.0f) {
                    v->env = 0.0f;
                    continue;
                }

                float open1, open2, glot, nz, nz_bp, exc, tract, chest, out_v;
                v->phase1 += c->inc1;
                if (v->phase1 >= 1.0f)
                    v->phase1 -= 1.0f;
                glot = glottal_sample(v->phase1, c->inc1, c->effort, &open1);

                if (c->det_mix > 0.005f) {
                    v->phase2 += c->inc2;
                    if (v->phase2 >= 1.0f)
                        v->phase2 -= 1.0f;
                    float g2 = glottal_sample(v->phase2, c->inc2, c->effort, &open2);
                    glot = glot * (1.0f - 0.42f * c->det_mix) + g2 * (0.58f * c->det_mix);
                    open1 = 0.65f * open1 + 0.35f * open2;
                }

                if (c->nx) {
                    float op;
                    for (k = 0u; k < c->nx; k++) {
                        v->xph[k] += c->xinc[k];
                        if (v->xph[k] >= 1.0f) v->xph[k] -= 1.0f;
                        glot += glottal_sample(v->xph[k], c->xinc[k], c->effort, &op);
                    }
                    glot *= c->xnorm;
                }
                if (voc_on) {
                    float w = 2.0f * v->phase1 - 1.0f - poly_blep(v->phase1, c->inc1)
                            + 0.7f * (2.0f * v->phase2 - 1.0f - poly_blep(v->phase2, c->inc2));
                    for (k = 0u; k < c->nx; k++)
                        w += 0.6f * (2.0f * v->xph[k] - 1.0f - poly_blep(v->xph[k], c->xinc[k]));
                    if (c->det_mix <= 0.005f) {     /* (phase2 is the glottis's only with some WIDTH) */
                        v->phase2 += c->inc2;
                        if (v->phase2 >= 1.0f) v->phase2 -= 1.0f;
                    }
                    raw += w * c->xnorm * v->env * c->shim;
                    if (!sing)
                        continue;
                }

                /* Dynamic glottal tilt lowpass. */
                v->tilt_lp += (glot - v->tilt_lp) * c->tilt_c;

                /* Warm sub-fundamental chest tone (noticeable on MM/OO and Bass). */
                v->chest_lp += (glot - v->chest_lp) * 0.036f; /* ~260 Hz */

                /* Band-limited aspiration noise modulated by glottal opening. */
                nz = rng_bipolar(&d->rng);
                v->noise_hp = 0.84f * (v->noise_hp + nz - v->noise_prev); /* ~1.2 kHz HP */
                v->noise_prev = nz;
                v->noise_lp += (v->noise_hp - v->noise_lp) * 0.45f;      /* ~4.2 kHz LP */
                nz_bp = v->noise_lp * c->breath_g * (0.45f + 0.55f * open1);

                exc = v->tilt_lp + nz_bp;

                /* Parallel 4-formant bank with alternating polarity (+F1 - F2 + F3 - F4)
                 * for smooth inter-formant phase summation. */
                for (k = 0u; k < 4u; k++) {
                    v->fm[k].a1 += v->fm[k].da1;
                    v->fm[k].a2 += v->fm[k].da2;
                    v->fm[k].a3 += v->fm[k].da3;
                    v->fm[k].gain += v->fm[k].dgain;
                }
                tract = svf_bp_step(&v->fm[0], exc)
                      - svf_bp_step(&v->fm[1], exc)
                      + svf_bp_step(&v->fm[2], exc)
                      - svf_bp_step(&v->fm[3], exc);

                chest = v->chest_lp * (0.24f - 0.14f * c->effort) * c->chest;
                out_v = (tract * 1.48f + chest) * v->env * c->shim * c->lvl;

                mix_l += out_v * c->pan_l;
                mix_r += out_v * c->pan_r;
            }

            /* Scale 4-voice sum to sit comfortably around -14..-10 dBFS RMS with room to belt. */
            dry_l[s] = mix_l * 1.32f;
            dry_r[s] = mix_r * 1.32f;
            car[s] = raw;
        }

        if (voc_on) {
            voc_process(&d->voc, car, d->mod ? d->mod + i : 0, vout, chunk, d->p.voc_drive, d->p.voc_rate);
            for (uint32_t s = 0u; s < chunk; s++) {
                dry_l[s] += (vout[s] - dry_l[s]) * d->s_voc;
                dry_r[s] += (vout[s] - dry_r[s]) * d->s_voc;
            }
        }

        for (uint32_t s = 0u; s < chunk; s++, i++) {
            float mix_l = dry_l[s], mix_r = dry_r[s];

            if (pl) {
                /* Subtle modulated stereo ensemble chorus. */
                if (chor_wet > 0.002f) {
                    d->chor_lfo += 0.62f * (1.0f / CDSP_SR);
                    if (d->chor_lfo >= 1.0f) d->chor_lfo -= 1.0f;
                    float m1 = fm_sin_turns(d->chor_lfo);
                    float m2 = fm_sin_turns(d->chor_lfo + 0.33f);
                    float dl = 460.0f + m1 * 105.0f; /* ~10.4 ms +- 2.4 ms */
                    float dr = 520.0f + m2 * 105.0f;
                    float cl = delay_read_lin(pl->chor_l, CDSP_CHOR_LEN, d->chor_i, dl);
                    float cr = delay_read_lin(pl->chor_r, CDSP_CHOR_LEN, d->chor_i, dr);
                    pl->chor_l[d->chor_i] = mix_l;
                    pl->chor_r[d->chor_i] = mix_r;
                    d->chor_i = (d->chor_i + 1u) & CDSP_CHOR_MASK;
                    /* Cross-blend slightly for lush stereo spread. */
                    mix_l = mix_l * (1.0f - chor_wet * 0.45f) + (cl * 0.70f + cr * 0.30f) * chor_wet;
                    mix_r = mix_r * (1.0f - chor_wet * 0.45f) + (cr * 0.70f + cl * 0.30f) * chor_wet;
                } else {
                    pl->chor_l[d->chor_i] = mix_l;
                    pl->chor_r[d->chor_i] = mix_r;
                    d->chor_i = (d->chor_i + 1u) & CDSP_CHOR_MASK;
                }

                /* Stereo 2-stage allpass input diffuser + modulated 4-channel Hadamard FDN hall. */
                float in_l = mix_l;
                float in_r = mix_r;

                float a1l_d = pl->ap1_l[d->ap1_i];
                float a1l_y = -0.52f * in_l + a1l_d;
                pl->ap1_l[d->ap1_i] = in_l + 0.52f * a1l_y;

                float a1r_d = pl->ap1_r[d->ap1_i];
                float a1r_y = -0.52f * in_r + a1r_d;
                pl->ap1_r[d->ap1_i] = in_r + 0.52f * a1r_y;
                if (++d->ap1_i >= CDSP_AP1_LEN) d->ap1_i = 0u;

                float a2l_d = pl->ap2_l[d->ap2_i];
                float a2l_y = -0.48f * a1l_y + a2l_d;
                pl->ap2_l[d->ap2_i] = a1l_y + 0.48f * a2l_y;

                float a2r_d = pl->ap2_r[d->ap2_i];
                float a2r_y = -0.48f * a1r_y + a2r_d;
                pl->ap2_r[d->ap2_i] = a1r_y + 0.48f * a2r_y;
                if (++d->ap2_i >= CDSP_AP2_LEN) d->ap2_i = 0u;

                /* Slow quadrature modulation kills metallic comb modes on sustained vowels. */
                d->rev_lfo += 0.38f * (1.0f / CDSP_SR);
                if (d->rev_lfo >= 1.0f) d->rev_lfo -= 1.0f;
                float rl0 = fm_sin_turns(d->rev_lfo) * 7.5f;
                float rl1 = fm_sin_turns(d->rev_lfo + 0.25f) * 8.5f;

                float t0 = delay_read_lin(pl->fdn0, CDSP_FDN0_LEN, d->fdn_i[0], d_len0 + rl0);
                float t1 = delay_read_lin(pl->fdn1, CDSP_FDN1_LEN, d->fdn_i[1], d_len1 - rl0);
                float t2 = delay_read_lin(pl->fdn2, CDSP_FDN2_LEN, d->fdn_i[2], d_len2 + rl1);
                float t3 = delay_read_lin(pl->fdn3, CDSP_FDN3_LEN, d->fdn_i[3], d_len3 - rl1);

                /* Damping lowpass per channel. */
                d->fdn_lp[0] += (t0 - d->fdn_lp[0]) * damp_c;
                d->fdn_lp[1] += (t1 - d->fdn_lp[1]) * damp_c;
                d->fdn_lp[2] += (t2 - d->fdn_lp[2]) * damp_c;
                d->fdn_lp[3] += (t3 - d->fdn_lp[3]) * damp_c;

                float x0 = d->fdn_lp[0];
                float x1 = d->fdn_lp[1];
                float x2 = d->fdn_lp[2];
                float x3 = d->fdn_lp[3];

                /* Normalized 4x4 Hadamard matrix with per-line RT60 decay gains. */
                float p0 = x0 + x1;
                float m0 = x0 - x1;
                float p1 = x2 + x3;
                float m1 = x2 - x3;

                pl->fdn0[d->fdn_i[0]] = (p0 + p1) * hf0 + a2l_y * (0.58f * rev_in);
                pl->fdn1[d->fdn_i[1]] = (m0 + m1) * hf1 + a2r_y * (0.58f * rev_in);
                pl->fdn2[d->fdn_i[2]] = (p0 - p1) * hf2 + (a2l_y * 0.48f - a2r_y * 0.25f) * rev_in;
                pl->fdn3[d->fdn_i[3]] = (m0 - m1) * hf3 + (a2r_y * 0.48f - a2l_y * 0.25f) * rev_in;

                if (++d->fdn_i[0] >= CDSP_FDN0_LEN) d->fdn_i[0] = 0u;
                if (++d->fdn_i[1] >= CDSP_FDN1_LEN) d->fdn_i[1] = 0u;
                if (++d->fdn_i[2] >= CDSP_FDN2_LEN) d->fdn_i[2] = 0u;
                if (++d->fdn_i[3] >= CDSP_FDN3_LEN) d->fdn_i[3] = 0u;

                float rev_l = (t0 + t2 - t1 * 0.35f) * 0.92f;
                float rev_r = (t1 + t3 - t0 * 0.35f) * 0.92f;

                mix_l = mix_l * dry_g + rev_l * wet_g;
                mix_r = mix_r * dry_g + rev_r * wet_g;
            }

            /* DC blocker (~28 Hz HP). */
            float out_l = mix_l - d->dc_x_l + 0.996f * d->dc_y_l;
            d->dc_x_l = mix_l;
            d->dc_y_l = out_l;
            float out_r = mix_r - d->dc_x_r + 0.996f * d->dc_y_r;
            d->dc_x_r = mix_r;
            d->dc_y_r = out_r;

            /* Smooth soft-clipper guarantees bounded 24-bit output with warm compression. */
            out_l = fm_tanhf(out_l * 1.15f);
            out_r = fm_tanhf(out_r * 1.15f);

            /* Smooth MASTER pot gain to prevent clicks. */
            d->gain_now += (master_tgt - d->gain_now) * 0.004f;
            lr[2u * i] = (int32_t)(out_l * d->gain_now);
            lr[2u * i + 1u] = (int32_t)(out_r * d->gain_now);
        }

        d->ctrl_rem -= chunk;
    }

    /* Flush tiny filter/reverb states once per render block to avoid denormals. */
    for (v_idx = 0u; v_idx < CDSP_VOICES; v_idx++) {
        cdsp_voice_t *v = &d->v[v_idx];
        v->tilt_lp = fm_flush(v->tilt_lp);
        v->chest_lp = fm_flush(v->chest_lp);
        v->noise_hp = fm_flush(v->noise_hp);
        v->noise_lp = fm_flush(v->noise_lp);
        for (k = 0u; k < 4u; k++) {
            v->fm[k].ic1eq = fm_flush(v->fm[k].ic1eq);
            v->fm[k].ic2eq = fm_flush(v->fm[k].ic2eq);
        }
    }
    for (k = 0u; k < 4u; k++)
        d->fdn_lp[k] = fm_flush(d->fdn_lp[k]);
    d->dc_y_l = fm_flush(d->dc_y_l);
    d->dc_y_r = fm_flush(d->dc_y_r);
}
