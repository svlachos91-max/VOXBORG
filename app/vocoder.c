/* SPDX-License-Identifier: MIT
 * CHOIR-1 channel vocoder: see vocoder.h. */
#include "vocoder.h"
#include "fastmath.h"

#define SR 44100.0f
#define F_LO 130.0f
#define F_RATIO 1.312f          /* 130 Hz .. 7.7 kHz in 16 bands */
#define BAND_Q 2.7f             /* each of a band's two stages */
#define MIC_GAIN 27.0f
#define ROBOT_GAIN 11.5f
#define HISS_BAND 11u           /* bands from here on are fed noise when the speech hisses */

static uint32_t rnd(uint32_t *s)
{
    uint32_t x = *s;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return *s = x;
}

static void coef(voc_coef_t *c, float f)
{
    float w, al, inv;
    f = fm_clampf(f, 60.0f, 12000.0f);
    w = f * (1.0f / SR);        /* turns */
    al = fm_sin_turns(w) / (2.0f * BAND_Q);
    inv = 1.0f / (1.0f + al);
    c->b0 = al * inv;
    c->a1 = -2.0f * fm_sin_turns(w + 0.25f) * inv;
    c->a2 = (1.0f - al) * inv;
}

static float band_f(uint32_t b)
{
    float f = F_LO;
    while (b--) f *= F_RATIO;
    return f;
}

void voc_set_shift(voc_t *v, int32_t st)
{
    uint32_t b;
    float r = fm_exp2f((float)st * (1.0f / 12.0f));
    if (st == v->shift)
        return;
    v->shift = st;
    for (b = 0u; b < VOC_BANDS; b++)
        coef(&v->sy[b], band_f(b) * r);
}

/* The four knobs sit on bands 1.5, 5.5, 9.5 and 13.5; between two of them the curve is a straight line in dB. */
static float eq_gain(const int8_t db[VOC_EQS], uint32_t b)
{
    float x = fm_clampf(((float)b - 1.5f) * 0.25f, 0.0f, 3.0f), y;
    uint32_t i = x >= 2.0f ? 2u : (uint32_t)x;
    y = (float)db[i] + (float)(db[i + 1u] - db[i]) * (x - (float)i);
    return fm_exp2f(y * (1.0f / 6.0206f));
}

void voc_set_eq(voc_t *v, const int8_t db[VOC_EQS])
{
    uint32_t b;
    if (db[0] == v->eq_db[0] && db[1] == v->eq_db[1] && db[2] == v->eq_db[2] && db[3] == v->eq_db[3])
        return;
    for (b = 0u; b < VOC_EQS; b++)
        v->eq_db[b] = db[b];
    for (b = 0u; b < VOC_BANDS; b++)
        v->eq_to[b] = eq_gain(db, b);
}

float voc_band_level(const voc_t *v, uint32_t b)
{
    float x = v->env[b] * v->tilt[b] * v->eq[b] * (v->from_mic ? 1.0f : ROBOT_GAIN / MIC_GAIN);
    return x > 1e-6f ? fm_clampf((fm_log2f(x) + 13.0f) * (1.0f / 10.0f), 0.0f, 1.0f) : 0.0f;
}

void voc_init(voc_t *v)
{
    uint32_t b, k;
    for (b = 0u; b < VOC_BANDS; b++) {
        float f = band_f(b);
        coef(&v->an[b], f);
        v->sy[b] = v->an[b];
        for (k = 0u; k < 2u; k++)
            v->sa[b][k].s1 = v->sa[b][k].s2 = v->ss[b][k].s1 = v->ss[b][k].s2 = 0.0f;
        v->env[b] = v->tgt[b] = v->raw[b] = 0.0f;
        v->floor[b] = 0.002f;
        v->eq[b] = v->eq_to[b] = 1.0f;
        /* A sawtooth falls 6 dB an octave: lift its bands back, so consonants cut through. */
        v->tilt[b] = 0.55f + f * (1.0f / 900.0f);
        if (v->tilt[b] > 4.2f) v->tilt[b] = 4.2f;
    }
    for (k = 0u; k < VOC_EQS; k++)
        v->eq_db[k] = 0;
    v->shift = 0;
    v->pre = v->rms = v->hiss = v->level = v->talk_ph = 0.0f;
    v->agc = 4.0f;
    v->room = 0.002f;
    v->hush = 0.0f;
    v->gate = 0.0f;
    v->hold = 0u;
    v->lim = 1.0f;
    v->talk_n = 0u;
    v->rng = 0x1234567u;
    v->play = 0u;
    v->drive = 1.0f;
}

/* Band levels are kept as 256 steps of a third of a decibel, 84 dB in all; 0 is silence. The robot's levels are
 * brought to the microphone's scale, so a recorded voice needs no note of where it came from. */
void voc_store(const voc_t *v, uint8_t *f)
{
    uint32_t b;
    const float u = 1.0f / fm_maxf(v->drive, 0.02f), k = (v->from_mic ? 1.0f : ROBOT_GAIN / MIC_GAIN) * u;
    for (b = 0u; b < VOC_BANDS; b++) {
        float c = v->env[b] > 1e-7f ? (fm_log2f(v->env[b] * k) + 13.0f) * 18.0f : 0.0f;
        f[b] = (uint8_t)fm_clampf(c, 0.0f, 255.0f);
    }
    f[VOC_BANDS] = (uint8_t)(fm_clampf(v->hiss, 0.0f, 1.0f) * 255.0f);
    f[VOC_BANDS + 1u] = (uint8_t)(fm_clampf(v->level * u, 0.0f, 1.0f) * 255.0f);
}

static float unlog(uint8_t c) { return c ? fm_exp2f((float)c * (1.0f / 18.0f) - 13.0f) : 0.0f; }

void voc_play(voc_t *v, const uint8_t *a, const uint8_t *b, float t)
{
    uint32_t k;
    float x, y;
    for (k = 0u; k < VOC_BANDS; k++) {
        x = a ? unlog(a[k]) : 0.0f;
        y = b ? unlog(b[k]) : 0.0f;
        v->tgt[k] = x + (y - x) * t;
    }
    x = a ? (float)a[VOC_BANDS] : 0.0f;
    y = b ? (float)b[VOC_BANDS] : 0.0f;
    v->hiss = (x + (y - x) * t) * (1.0f / 255.0f);
    x = a ? (float)a[VOC_BANDS + 1u] : 0.0f;
    y = b ? (float)b[VOC_BANDS + 1u] : 0.0f;
    v->level = fm_minf((x + (y - x) * t) * (1.0f / 255.0f) * v->drive, 1.0f);
    v->play = 1u;
}

void voc_live(voc_t *v) { v->play = 0u; }

static inline float bp(const voc_coef_t *c, voc_st_t *s, float x)
{
    float y = c->b0 * x + s->s1;
    s->s1 = s->s2 - c->a1 * y;
    s->s2 = -c->b0 * x - c->a2 * y;
    return y;
}

/* The robot's speech, straight into band levels: a vowel a beat step, opened by a stop or an s. */
static void robot(voc_t *v, uint32_t n, float rate)
{
    static const float VF[6][3] = {     /* formants of OO OH AH EH EE UH */
        {330.0f, 800.0f, 2300.0f}, {480.0f, 900.0f, 2450.0f}, {720.0f, 1180.0f, 2550.0f},
        {530.0f, 1800.0f, 2550.0f}, {290.0f, 2200.0f, 3000.0f}, {600.0f, 1350.0f, 2500.0f}};
    static const float VA[3] = {1.0f, 0.75f, 0.42f};
    const float *a, *z;
    float ph, amp, mv;
    uint32_t b, k, r;

    v->talk_ph += rate * (float)n * (1.0f / SR);
    if (v->talk_ph >= 1.0f) {
        v->talk_ph -= 1.0f;
        v->talk_n = rnd(&v->rng) >> 8;
    }
    r = v->talk_n;
    ph = v->talk_ph;
    a = VF[r % 6u];
    z = VF[(r / 6u) % 6u];              /* half the syllables glide: ya, wo, ai.. */
    mv = (r & 0x1000u) ? fm_clampf((ph - 0.12f) * 2.2f, 0.0f, 1.0f) : 0.0f;
    amp = ph < 0.10f ? 0.06f : ph < 0.17f ? 0.06f + (ph - 0.10f) * 13.4f : ph < 0.72f ? 1.0f : 1.0f - (ph - 0.72f) * 2.6f;
    if ((r & 0xE000u) == 0u)
        amp *= 0.25f;                   /* a breath now and then */
    v->hiss = (r & 0x30000u) == 0u && ph < 0.13f ? 1.0f : 0.0f;
    for (b = 0u; b < VOC_BANDS; b++) {
        float f = band_f(b), g = 0.0f;
        for (k = 0u; k < 3u; k++) {
            float fc = a[k] + (z[k] - a[k]) * mv, d = (f - fc) / (60.0f + 0.13f * fc);
            g += VA[k] / (1.0f + d * d);
        }
        v->tgt[b] = g * amp * 0.062f + (b >= HISS_BAND ? v->hiss * 0.045f : 0.0f);
    }
    v->level += (fm_minf(amp * v->drive, 1.0f) - v->level) * 0.12f;
}

void voc_process(voc_t *v, const float *car, const float *mod, float *out, uint32_t n, float drive, float rate)
{
    float m[VOC_CHUNK], noise[VOC_CHUNK], lo = 1e-9f, hi = 0.0f, sum = 0.0f;
    uint32_t i, b;

    if (n > VOC_CHUNK) n = VOC_CHUNK;
    if (!n) return;
    for (i = 0u; i < n; i++) {
        out[i] = 0.0f;
        noise[i] = (float)((int32_t)(rnd(&v->rng) >> 8) - 8388608) * (0.55f / 8388608.0f);
    }
    v->drive = drive;
    if (v->play)
        mod = 0;
    if (mod) {
        /* Level the voice (a whisper far from the phone, a headset close up). The room's own noise is learnt in the
         * pauses: it neither turns the level up nor opens the gate. */
        float g0 = v->agc, dg;
        int voice;
        for (i = 0u; i < n; i++)
            sum += mod[i] * mod[i];
        sum = fm_sqrtf(sum / (float)n);
        v->rms += (sum - v->rms) * (sum > v->rms ? 0.10f : 0.0012f);
        v->hush += (sum - v->hush) * 0.03f;                 /* about 25 ms: what the floor follows */
        v->room += (v->hush - v->room) * (v->hush < v->room ? 0.02f : v->hold ? 0.00003f : 0.0006f);    /* (a long
                                                             * sung note is not the room) */
        v->room = fm_clampf(v->room, 0.0002f, 0.03f);
        voice = v->hush > 1.75f * v->room + 0.0010f;
        if (voice) {
            float g = fm_minf(0.16f / fm_maxf(v->rms, 0.004f), 24.0f);
            v->agc += (g - v->agc) * (g < v->agc ? 0.20f : 0.006f);
            v->hold = 8000u;                                /* 180 ms: word ends */
        } else {
            v->hold = v->hold > n ? v->hold - n : 0u;
        }
        v->gate += ((v->hold ? 1.0f : 0.0f) - v->gate) * (v->hold ? 0.18f : 0.012f);
        dg = (v->agc - g0) / (float)n;
        for (i = 0u; i < n; i++) {
            float x = mod[i] * (g0 + dg * (float)(i + 1u)) * drive;
            m[i] = x - 0.72f * v->pre;  /* pre-emphasis */
            v->pre = x;
        }
        sum = fm_clampf((sum * v->agc * drive - 0.02f) * 5.0f, 0.0f, 1.0f) * v->gate;
        v->level += (sum - v->level) * (sum > v->level ? 0.10f : 0.03f);
    } else if (!v->play) {
        robot(v, n, rate);
    }
    v->from_mic = mod || v->play ? 1u : 0u;

    for (b = 0u; b < VOC_BANDS; b++) {
        const voc_coef_t *sy = &v->sy[b];
        voc_st_t *q0 = &v->ss[b][0], *q1 = &v->ss[b][1];
        float e = v->env[b], g;
        float nz = b >= HISS_BAND ? v->hiss : 0.0f, cz = 1.0f - 0.7f * nz;

        v->eq[b] += (v->eq_to[b] - v->eq[b]) * 0.06f;       /* a turned knob glides: no steps in the sound */
        g = (mod || v->play ? MIC_GAIN : ROBOT_GAIN) * v->tilt[b] * v->eq[b];

        if (mod) {
            const voc_coef_t *an = &v->an[b];
            voc_st_t *p0 = &v->sa[b][0], *p1 = &v->sa[b][1];
            float up = 0.012f + 0.0015f * (float)b, dn = 0.0011f + 0.00016f * (float)b;
            float r = v->raw[b], fl = v->floor[b] * v->agc, k, want;
            /* follow the band, take the room's share out, then smooth: a band must not buzz at the speaker's pitch */
            k = fm_clampf((r - 1.5f * fl) / (r + 1e-6f) * 1.35f, 0.0f, 1.0f) * v->gate;
            for (i = 0u; i < n; i++) {
                float x = bp(an, p1, bp(an, p0, m[i])), a = x < 0.0f ? -x : x;
                r += (a - r) * (a > r ? up : dn);
                want = r * k;
                e += (want - e) * 0.010f;
                out[i] += bp(sy, q1, bp(sy, q0, car[i] * cz + noise[i] * nz)) * e * g;
            }
            v->raw[b] = fm_flush(r);
            r /= fm_maxf(v->agc, 0.1f);
            v->floor[b] += (r - v->floor[b]) * (r < v->floor[b] ? 0.02f : v->hold ? 0.00002f : 0.004f);
            if (b >= HISS_BAND) hi += e; else lo += e;
        } else {
            float t = v->tgt[b] * drive, c = v->play ? 0.009f : 0.006f;
            for (i = 0u; i < n; i++) {
                e += (t - e) * c;
                out[i] += bp(sy, q1, bp(sy, q0, car[i] * cz + noise[i] * nz)) * e * g;
            }
            v->sa[b][0].s1 = v->sa[b][0].s2 = v->sa[b][1].s1 = v->sa[b][1].s2 = 0.0f;
        }
        v->env[b] = fm_flush(e);
        q0->s1 = fm_flush(q0->s1); q0->s2 = fm_flush(q0->s2);
        q1->s1 = fm_flush(q1->s1); q1->s2 = fm_flush(q1->s2);
        if (mod) {
            v->sa[b][0].s1 = fm_flush(v->sa[b][0].s1); v->sa[b][0].s2 = fm_flush(v->sa[b][0].s2);
            v->sa[b][1].s1 = fm_flush(v->sa[b][1].s1); v->sa[b][1].s2 = fm_flush(v->sa[b][1].s2);
        }
    }
    if (mod) {
        float h = fm_clampf((hi / (lo + hi) - 0.38f) * 4.0f, 0.0f, 1.0f);
        v->hiss += (h - v->hiss) * 0.08f;
    }

    /* Limiter: loud words stay clean instead of tearing in the output's soft clipper. */
    {
        float pk = 0.0f, l0 = v->lim, t, dl;
        for (i = 0u; i < n; i++) {
            float a = out[i] < 0.0f ? -out[i] : out[i];
            if (a > pk) pk = a;
        }
        t = pk > 0.72f ? 0.72f / pk : 1.0f;
        v->lim = t < l0 ? t : l0 + (t - l0) * 0.010f;
        dl = (v->lim - l0) / (float)n;
        for (i = 0u; i < n; i++)
            out[i] *= t < l0 ? v->lim + (l0 - v->lim) * (i < 8u ? (float)(8u - i) * 0.125f : 0.0f) : l0 + dl * (float)i;
    }
}
