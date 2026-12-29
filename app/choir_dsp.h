/* SPDX-License-Identifier: MIT
 * CHOIR-1 4-voice procedural vocal formant synthesizer + chorus + stereo FDN reverb.
 * Pure C99, float-only (uses fm1-base fastmath.h; zero double, zero libm, zero malloc). */
#pragma once
#include <stdint.h>
#include "vocoder.h"

#define CDSP_VOICES 4u
#define CDSP_SR 44100.0f
enum { CDSP_MAN = 0, CDSP_WOMAN = 1, CDSP_KID = 2, CDSP_NKINDS = 3 };
#define CDSP_MAX_SIZE 4u   /* singers behind each mouth */
#define CDSP_XTRA (2u * (CDSP_MAX_SIZE - 1u))
#define CDSP_CTRL_DIV 32u /* control & filter coeff update interval in samples (~0.73 ms) */

/* Delay buffer sizes (mutually prime FDN lengths + power-of-two chorus & diffusers). */
#define CDSP_AP1_LEN 211u
#define CDSP_AP2_LEN 337u
#define CDSP_FDN0_LEN 1847u
#define CDSP_FDN1_LEN 2393u
#define CDSP_FDN2_LEN 3041u
#define CDSP_FDN3_LEN 3823u
#define CDSP_CHOR_LEN 1024u /* must be power of two */
#define CDSP_CHOR_MASK (CDSP_CHOR_LEN - 1u)

/* Caller-allocated zero-init delay pool (~49 KB; place in PLAT_POOL on FM-1). */
typedef struct {
    float ap1_l[CDSP_AP1_LEN];
    float ap1_r[CDSP_AP1_LEN];
    float ap2_l[CDSP_AP2_LEN];
    float ap2_r[CDSP_AP2_LEN];
    float fdn0[CDSP_FDN0_LEN];
    float fdn1[CDSP_FDN1_LEN];
    float fdn2[CDSP_FDN2_LEN];
    float fdn3[CDSP_FDN3_LEN];
    float chor_l[CDSP_CHOR_LEN];
    float chor_r[CDSP_CHOR_LEN];
} cdsp_pool_t;

typedef struct {
    float vowel;      /* 0..1: OO (0) -> OH (0.25) -> AH (0.5) -> EH (0.75) -> EE (1.0) */
    float stretch;    /* 0..1: closed MM hum (0) -> full open mouth belt (1) */
    float glide_ms;   /* 0..600 ms portamento time constant */
    float breath;     /* 0..1: aspiration noise amount */
    float head_size;  /* 0.72..1.38: formant frequency multiplier (>1 = smaller/brighter head) */
    float attack_ms;  /* 8..800 ms */
    float release_ms; /* 30..2200 ms */
    float choir_lag_ms;/* 0..120 ms staggered backing voice follow delay (Auto-Choir) */
    float vib_depth;  /* 0..1: up to ~48 cents peak vibrato */
    float vib_rate_hz;/* 2.0..8.5 Hz */
    float humanize;   /* 0..1: pitch drift + amplitude shimmer */
    float vib_delay_s;/* 0..1.5 s vibrato onset ramp */
    float rev_mix;    /* 0..1: cathedral hall wet mix */
    float rev_size;   /* 0..1: room decay time */
    float rev_damp;   /* 0..1: high-frequency warmth/damping (higher = warmer/darker) */
    float width;      /* 0..1: ensemble doubling, chorus & stereo spread */
    float pitch_bend; /* -2..+2 semitones global bend */
    uint8_t kind[CDSP_VOICES]; /* CDSP_MAN / WOMAN / KID singing each slot */
    uint8_t size;     /* 1..CDSP_MAX_SIZE singers behind each mouth */
    uint8_t voc_src;  /* VOC_SRC_* */
    int8_t voc_shift; /* -12..+12 semitones of the vocoder's formants */
    float voc_mix;    /* 0 = choir .. 1 = vocoder only */
    float voc_drive;  /* 0..2 */
    int8_t voc_eq[VOC_EQS]; /* dB, -VOC_EQ_MAX..VOC_EQ_MAX */
    float voc_rate;   /* the talking robot's syllables a second */
} cdsp_params_t;

/* Per-voice real-time telemetry read by mouth_gfx (~60 Hz). */
typedef struct {
    float env;        /* 0..1 smoothed vocal amplitude */
    float pitch_norm; /* 0..1 normalized pitch inside voice's tessitura */
    float vowel_eff;  /* 0..1 effective vowel (with aftertouch/mod) */
    float stretch_eff;/* 0..1 effective mouth openness (0=hum/closed, 1=wide open) */
    float vib_sig;    /* -1..+1 current vibrato phase scaled by depth */
    uint8_t gated;    /* 1 if voice is currently held/latched */
    uint8_t enabled;  /* 1 if voice slot is enabled (1..4 mouth count) */
    uint8_t kind;     /* CDSP_MAN .. */
} cdsp_voice_telem_t;

typedef struct {
    float ic1eq, ic2eq;
    float a1, a2, a3, gain;
    float da1, da2, da3, dgain;
} cdsp_svf_t;

typedef struct {
    /* Requested target from main loop / harmonizer */
    int8_t req_note;
    uint8_t req_gate;
    uint8_t req_enabled;
    float req_vel;       /* 0..1 */
    float req_vowel_mod; /* -1..+1 per-voice vowel offset (aftertouch) */
    float req_stretch_mod;/* -1..+1 per-voice stretch offset */
    float req_vib_mod;   /* 0..1 extra vibrato from pressure */
    float req_pitch_mod; /* semitones per-voice bend from pressure */

    /* Staggered choir lag timer (in control ticks) */
    int8_t lag_note;
    uint8_t lag_gate;
    float lag_vel;
    uint16_t lag_ticks;
    uint8_t lag_pending;

    /* Active synthesis state */
    float cur_midi;
    float tgt_midi;
    float cur_vel;
    float env;
    float gate_smooth;
    float phase1;
    float phase2;
    float xph[CDSP_XTRA];   /* the extra singers' */
    float tilt_lp;
    float chest_lp;
    float noise_hp;
    float noise_lp;
    float noise_prev;
    float vib_phase;
    float vib_ramp;
    float drift_cur;
    float drift_tgt;
    float shimmer_cur;
    float shimmer_tgt;
    uint16_t drift_timer;
    uint8_t initialized;

    cdsp_svf_t fm[4];    /* parallel F1, F2, F3, F4 resonators */
} cdsp_voice_t;

typedef struct {
    float inc1;
    float inc2;
    float effort;
    float tilt_c;
    float breath_g;
    float env_c;
    float env_tgt;
    float shim;
    float pan_l;
    float pan_r;
    float det_mix;
    float xinc[CDSP_XTRA];
    float xnorm;
    float chest;
    float lvl;
    uint32_t nx;
} cdsp_vctrl_t;

typedef struct {
    cdsp_pool_t *pool;
    cdsp_params_t p;
    cdsp_voice_t v[CDSP_VOICES];
    cdsp_vctrl_t vc[CDSP_VOICES];
    cdsp_voice_telem_t telem[CDSP_VOICES];

    /* Smoothed global params (updated per control block) */
    float s_vowel, s_stretch, s_breath, s_head;
    float s_rev_mix, s_width, s_bend;
    float gain_now;

    voc_t voc;
    float s_voc;            /* smoothed voc_mix */
    const float *mod;       /* the next cdsp_render's speech, 0 = none */

    /* Noise RNG */
    uint32_t rng;
    uint32_t ctrl_rem;

    /* Diffuser / FDN reverb indices & damping states */
    uint32_t ap1_i, ap2_i;
    uint32_t fdn_i[4];
    float fdn_lp[4];
    float rev_lfo;

    /* Stereo chorus */
    uint32_t chor_i;
    float chor_lfo;

    /* DC blockers */
    float dc_x_l, dc_y_l;
    float dc_x_r, dc_y_r;
} cdsp_t;

void cdsp_default_params(cdsp_params_t *p);
void cdsp_init(cdsp_t *d, cdsp_pool_t *pool, uint32_t seed);
void cdsp_panic(cdsp_t *d);
void cdsp_set_params(cdsp_t *d, const cdsp_params_t *p);
/* The speech for the next cdsp_render call's n frames (-1..1), or 0: the vocoder then uses its robot. */
void cdsp_set_modulator(cdsp_t *d, const float *mono);

/* Set target state for voice slot (0=Bass, 1=Tenor, 2=Alto, 3=Soprano).
 * use_lag: 1 in Auto-Choir mode for backing voices, 0 in Free Poly mode. */
void cdsp_set_voice(cdsp_t *d, uint32_t slot, int32_t midi_note, uint8_t gate,
                    uint8_t enabled, uint8_t vel, int use_lag);

/* Set expressive modulation for a voice (typically driven by APP_TOUCH pressure). */
void cdsp_set_voice_expr(cdsp_t *d, uint32_t slot, float vowel_mod, float stretch_mod,
                         float vib_mod, float pitch_mod);

/* Render n stereo interleaved 24-bit signed frames into lr[0 .. 2*n-1]. */
void cdsp_render(cdsp_t *d, int32_t *lr, uint32_t n, uint32_t master_q12);
